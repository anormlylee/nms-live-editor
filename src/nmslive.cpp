// 修改模块：随游戏启动加载，在游戏每帧更新时执行读写，并在本机开一个网页面板。
// 改动都调用游戏自己的函数完成；只有去掉格子标记（增压、损坏）没有公开的函数，直接从标记列表里删掉那一条。
#include <arpa/inet.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <bitset>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "gamefiles.h"
#include "looks.h"
#include "textinput.h"

#define API __attribute__((visibility("default")))
extern "C" void SteamAPI_RunCallbacks() __attribute__((weak_import));
extern "C" void SteamAPI_RegisterCallback(void *, int) __attribute__((weak_import));
extern "C" void SteamAPI_UnregisterCallback(void *) __attribute__((weak_import));
extern "C" void *SteamInternal_ContextInit(void *) __attribute__((weak_import));

// ---------------------------------------------------------------- 日志
static void say(const char *fmt, ...) {
    static std::mutex m;
    std::lock_guard<std::mutex> g(m);
    static FILE *f = [] {
        const char *p = getenv("NMS_LIVE_LOG");
        std::string d = p ? p : std::string(getenv("HOME") ?: "") + "/Library/Logs/nms-live-editor.log";
        return fopen(d.c_str(), "a");
    }();
    if (!f) return;
    time_t t = time(nullptr);
    struct tm tm;
    localtime_r(&t, &tm);
    fprintf(f, "%02d:%02d:%02d [模块] ", tm.tm_hour, tm.tm_min, tm.tm_sec);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fflush(f);
}

// ---------------------------------------------------------------- 游戏数据布局（苹果芯片版）
struct Handle { void *store; int32_t choice, sub; };
struct Element {
    char id[16];
    int32_t x, y, amount;
    float damage;
    int32_t max, type;       // 类型：0 原料，1 科技，2 产品
    uint8_t autoAdded, installed, pad[6];
};
static_assert(sizeof(Handle) == 16 && sizeof(Element) == 48, "布局不符");
struct RawId { char s[16]; };
struct Special { int32_t x, y, type; };
struct Vec { uint32_t cap, size; void *ptr; };

struct Store {
    char *p;
    template <class T> T &at(int o) const { return *reinterpret_cast<T *>(p + o); }
    int width() const { return at<int16_t>(0x80); }
    int height() const { return at<int16_t>(0x82); }
    int capacity() const { return at<int16_t>(0x84); }
    const Vec &items() const { return at<Vec>(0x88); }
    const Vec &specials() const { return at<Vec>(0xC0); }
    int grade() const { return at<int32_t>(0x100); }
    const char *name() const { return p + 0x104; }   // 贮藏箱的自定义名称，最长 256 字节
    bool valid(int x, int y) const { return at<uint64_t>(y * 8) >> x & 1; }
    int opened() const {   // 已开的格子数
        int n = 0;
        for (int y = 0; y < height(); y++)
            for (int x = 0; x < width(); x++) n += valid(x, y);
        return n;
    }
    bool marked(int x, int y, int type) const {   // 标记类型：4 增压，0 格子损坏，3 被损坏的零件占住
        auto *v = static_cast<Special *>(specials().ptr);
        for (uint32_t i = 0; i < specials().size; i++)
            if (v[i].x == x && v[i].y == y && v[i].type == type) return true;
        return false;
    }
    bool sane() const {
        return width() > 0 && width() <= 16 && height() > 0 && height() <= 16 && items().size <= 256 &&
               specials().size <= 256 && (!items().size || items().ptr) && (!specials().size || specials().ptr);
    }
    Element *find(int x, int y) const {
        auto *e = static_cast<Element *>(items().ptr);
        for (uint32_t i = 0; i < items().size; i++)
            if (e[i].x == x && e[i].y == y) return e + i;
        return nullptr;
    }
};

static struct {
    void *app;
    char *(*gameState)(void *);
    void *(*reality)(void *);
    char *(*store)(void *, int, int);
    int (*setElement)(void *, const Handle *, const Element *);
    int (*removeElement)(void *, const Handle *, const Element *);
    int (*slotMax)(void *, const Element *);
    Element (*createTech)(const void *, int);
    bool (*canStoreTech)(int, const void *, int);
    RawId (*packedTech)(const void *, const char *);   // 由打包科技的压缩编号还原出科技编号，认不出时全为 0
    const void *(*moduleData)(void *, const char *);  // 升级模块的属性范围
    float (*curve)(float, int);
    const char *playerGlobals;
    struct { int stat; const char *name; } *statNames;   // 属性名称表，共 kStats 条
    void *language;
    const char *(*translate)(const void *, const char *, const char *);
    bool (*statShown)(const void *, int, float);         // 游戏界面是否显示这条属性
    void (*statText)(const void *, float, int, int, bool, bool, char *);   // 生成“+25%”这类文字
    int (*moduleCategory)(void *, const char *);     // 升级模块装上后属于哪一类科技；装不了的物品返回 18
    const void *(*moduleTech)(void *, const char *, uint64_t, bool, bool);   // 按随机种子把升级模块变成属性随机的科技，与游戏里安装时相同
    void (*giveBonus)(void *, const int32_t *);      // 给空格子加增压标记
    int (*maxCapacity)(const void *, int, int);      // 当前等级最多能开多少格
    void (*addSlots)(void *, int, int, bool, int);   // 从左上角起依次加开格子，需要时加大栏位
    bool (*repairTech)(void *, int, const int32_t *, bool, bool, bool);   // 修好当前使用的装备里的科技；第一个开关为真时不扣材料
    void (*dirtyStats)(void *, const Handle *);      // 通知游戏重算科技加成
    const void *(*product)(void *, const char *);
    const void *(*substance)(void *, const char *);
    const void *(*technology)(void *, const char *, bool);
    void *(*shipOwnership)();
    bool (*hasShip)(void *, int);
    int (*shipClass)(void *, int);
    void (*shipName)(void *, char *, int);
    void *(*freighterOwnership)(void *, int);
    bool (*ownsFreighter)(void *);
    void (*freighterStorage)(Vec *);          // 货船页当前显示的贮藏箱
    int (*toolCount)(void *);
    int (*toolPrimary)(void *);
    char *(*toolStore)(void *, int);
    void (*toolName)(void *, int, char *);
    char *(*simulation)(void *);
    bool (*pageValid)(void *, int);           // 游戏物品界面是否显示某个标签
    void *(*vehiclePrimary)(void *);
    int (*vehicleType)(void *);
    const char *(*vehicleName)(void *, int);
    unsigned (*award[3])(void *, int);   // 发放货币、纳米星团、水银
    char *playState, *menuState;   // 两种程序状态的类型标记：正在游玩、选存档界面
    char *steamUpdate;       // 每帧更新所在的函数
} G;
static const int kMoney = 0x894;   // 玩家数据里三种货币的位置，依次是货币、纳米星团、水银，都是无符号 32 位
static const int kState = 0x10;    // 程序对象里“当前状态”的位置
static const int kStats = 209, kStatBase = 0x18C, kStatFlag = 0x2CF;   // 后两个是科技资料里显示属性时用到的位置
static const int kAnyShipClass = 12, kChargeable = 0x2C6, kCategory = 0x194, kNoCategory = 18;   // 中间两个是科技资料里“需要充能”和“类别”的位置
static int gPlayerOffset = 0xAAD0, gInventoryOffset = 0x8F8, gToolOffset = 0x2AFCF0, gVehicleOffset = 0xDF160;
static std::string gProblem;   // 非空表示与当前游戏版本不兼容，停用读写
static std::atomic<uint64_t> gFrames{0}, gThread{0}, gThreadChanges{0};

// ---------------------------------------------------------------- 兼容性自检
static bool contains(const void *fn, int words, uint32_t want) {
    auto *w = static_cast<const uint32_t *>(fn);
    for (int i = 0; i < words; i++)
        if (w[i] == want) return true;
    return false;
}

// 找出“存档状态 + 偏移”这对相邻指令：add x8, x0, #高位, lsl #12；add x0, x8, #低位
static int pairOffset(const void *fn, int words) {
    auto *w = static_cast<const uint32_t *>(fn);
    for (int i = 0; i + 1 < words; i++)
        if ((w[i] & 0xFFC003FF) == 0x91400008 && (w[i + 1] & 0xFFC003FF) == 0x91000100)
            return (w[i] >> 10 & 0xFFF) << 12 | (w[i + 1] >> 10 & 0xFFF);
    return -1;
}

static void resolve() {
    std::string missing;
    auto get = [&](auto &out, const char *name) {
        void *p = dlsym(RTLD_DEFAULT, name);
        if (!p) missing += std::string(missing.empty() ? "" : "、") + name;
        out = reinterpret_cast<std::remove_reference_t<decltype(out)>>(p);
        return p;
    };
    void *gsUpdate, *psUpdate, *isFull, *add, *subIndex, *statPage, *quitting;
    get(G.app, "gApplication");
    get(G.gameState, "_ZN14cGcApplication12GetGameStateEv");
    get(G.reality, "_ZN14cGcApplication17GetRealityManagerEv");
    get(G.store, "_ZNK18cGcPlayerInventory27GetInventoryStoreFromChoiceE16eInventoryChoicei");
    get(G.setElement, "_ZN18cGcPlayerInventory19SetInventoryElementERK18cGcInventoryHandleRK19cGcInventoryElement");
    get(G.removeElement, "_ZN18cGcPlayerInventory19RemoveFromInventoryERK18cGcInventoryHandleRK19cGcInventoryElement");
    get(G.slotMax, "_ZNK17cGcInventoryStore17GetSlotMaxStorageERK19cGcInventoryElement");
    get(G.createTech, "_ZN17cGcInventoryStore17CreateTechElementERK13cGcTechnologyi");
    get(G.packedTech, "_ZNK17cGcRealityManager17GetTechIDFromHashERK4TkIDILm128EE");
    get(G.moduleData, "_ZNK17cGcRealityManager28LookupProceduralTechDataByIDERK4TkIDILm128EE");
    get(G.curve, "_ZN16cTkCurveFunction9CalculateEf6eCurve");
    get(G.playerGlobals, "gGcPlayerGlobals");
    get(G.statNames, "kpacStatsTypeNameList");
    get(G.language, "_ZZN18cTkLanguageManager11GetInstanceEvE16gLanguageManager");
    get(G.translate, "_ZNK22cTkLanguageManagerBase9TranslateEPKcS1_");
    get(G.statShown, "_ZNK14cGcPlayerState14IsReadableStatE10eStatsTypef");
    get(G.statText, "_ZNK14cGcPlayerState16GetStatBonusTextEf10eStatsTypeS0_bbR14cTkFixedStringILi512EcE");
    get(statPage, "_ZN24cGcFrontendPageFunctions17DoTechStatSectionEPK13cGcTechnologyP12cGcNGuiLayer15eItemPopupLayer17cGcInventoryIndexPK17cGcInventoryStore");
    get(G.moduleCategory, "_ZN17cGcRealityManager35LookupDeployTechCategoryFromProductERK4TkIDILm128EE");
    get(G.moduleTech, "_ZN17cGcRealityManager33LookupDeployTechnologyFromProductERK4TkIDILm128EE7cTkSeedb");
    get(G.canStoreTech, "_ZN17cGcInventoryStore27CanInventoryStoreTechnologyE16eInventoryChoiceRK13cGcTechnology10eShipClass");
    get(G.giveBonus, "_ZN17cGcInventoryStore17GiveSlotTechBonusERK17cGcInventoryIndex");
    get(G.maxCapacity, "_ZNK17cGcInventoryStore14GetMaxCapacityE16eInventoryChoice10eShipClass");
    get(G.addSlots, "_ZN17cGcInventoryStore20AddSlotsWithCapacityE16eInventoryChoiceib10eShipClass");
    get(G.repairTech, "_ZN14cGcPlayerState16RepairTechnologyE16eInventoryChoiceRK17cGcInventoryIndexbbb");
    get(G.dirtyStats, "_ZN18cGcPlayerInventory23DirtyStatCacheForHandleERK18cGcInventoryHandle");
    get(G.product, "_ZNK17cGcRealityManager17LookupProductByIDERK4TkIDILm128EE");
    get(G.substance, "_ZNK17cGcRealityManager19LookupSubstanceByIDERK4TkIDILm128EE");
    get(G.technology, "_ZNK17cGcRealityManager20LookupTechnologyByIDERK4TkIDILm128EEb");
    get(G.shipOwnership, "_ZN14cGcPlayerState22GetPlayerShipOwnershipEv");
    get(G.hasShip, "_ZNK22cGcPlayerShipOwnership12HasValidShipEi");
    get(G.shipClass, "_ZNK22cGcPlayerShipOwnership18GetPlayerShipClassEi");
    get(G.shipName, "_ZNK22cGcPlayerShipOwnership17GetPlayerShipNameER14cTkFixedStringILi127EcEi");
    get(G.freighterOwnership, "_ZN12cGcGameState27GetPlayerFreighterOwnershipEi");
    get(G.ownsFreighter, "_ZNK27cGcPlayerFreighterOwnership13OwnsFreighterEv");
    get(G.freighterStorage, "_ZN24cGcFrontendPageFunctions30GetFreighterStorageInventoriesERN5TkStd17TkVectorExtentionI16eInventoryChoiceNS0_13DefaultConfigILin1EEENS0_9tk_vectorIS2_Lin1ENS0_17null_stack_bufferEEEEE");
    get(G.toolCount, "_ZNK27cGcPlayerMultitoolOwnership21GetNumberOfMultitoolsEv");
    get(G.toolPrimary, "_ZNK27cGcPlayerMultitoolOwnership24GetPrimaryMultitoolIndexEv");
    get(G.toolStore, "_ZNK27cGcPlayerMultitoolOwnership12GetInventoryEi");
    get(G.toolName, "_ZNK27cGcPlayerMultitoolOwnership7GetNameEiR14cTkFixedStringILi127EcE");
    get(G.simulation, "_ZN14cGcApplication13GetSimulationEv");
    get(G.pageValid, "_ZNK18cGcFrontendManager28IsInventoryPageValidToAccessE13eFrontendPage");
    get(G.vehiclePrimary, "_ZNK25cGcPlayerVehicleOwnership10GetPrimaryEv");
    get(G.vehicleType, "_ZNK25cGcPlayerVehicleOwnership14GetPrimaryTypeEv");
    get(G.vehicleName, "_ZNK25cGcPlayerVehicleOwnership20GetPlayerVehicleNameE12eVehicleType");
    get(G.award[0], "_ZN14cGcPlayerState10AwardUnitsEi");
    get(G.award[1], "_ZN14cGcPlayerState12AwardNanitesEi");
    get(G.award[2], "_ZN14cGcPlayerState13AwardSpecialsEi");
    get(G.playState, "_ZTV29cGcApplicationSimulationState");
    get(G.menuState, "_ZTV35cGcApplicationGameModeSelectorState");
    get(quitting, "_ZNK14cGcApplication24IsSimulationShuttingDownEv");
    get(subIndex, "_ZNK14cGcPlayerState36GetCurrentInventorySubIndexForChoiceE16eInventoryChoice");
    get(G.steamUpdate, "_ZN19cTkUserServiceSteam6UpdateEf");
    get(gsUpdate, "_ZN12cGcGameState6UpdateEf");
    get(psUpdate, "_ZN14cGcPlayerState6UpdateEf");
    get(isFull, "_ZN14cGcPlayerState15IsInventoryFullE16eInventoryChoice");
    get(add, "_ZN17cGcInventoryStore3AddERK19cGcInventoryElement");
    if (!missing.empty()) { gProblem = "游戏里找不到这些函数：" + missing; return; }
    if (getenv("NMS_LIVE_MOCK")) return;   // 模拟游戏没有真实指令可核对

    // 从游戏指令里现取两个偏移，游戏更新后若只是位置移动可自动适应
    gPlayerOffset = gInventoryOffset = -1;
    auto *w = static_cast<const uint32_t *>(gsUpdate);
    for (int i = 2; i < 0x700 / 4; i++) {
        if (w[i] >> 26 != 0x25) continue;                                        // bl
        int32_t d = static_cast<int32_t>(w[i] << 6) >> 6;
        if (w + i + d != psUpdate) continue;
        for (int k = i - 4; k < i; k++)
            if (k >= 0 && (w[k] & 0xFFE0001F) == 0x52800008) gPlayerOffset = w[k] >> 5 & 0xFFFF;  // mov w8, #偏移
        break;
    }
    w = static_cast<const uint32_t *>(isFull);
    for (int i = 0; i < 10 && gInventoryOffset < 0; i++)
        if ((w[i] & 0xFFC003FF) == 0x91000000) gInventoryOffset = w[i] >> 10 & 0xFFF;             // add x0, x0, #偏移
    if (gPlayerOffset < 0 || gInventoryOffset < 0) { gProblem = "玩家数据的位置对不上"; return; }

    // 栏位结构：宽、高、物品个数、物品列表、单件大小，任何一项不符就停用
    if (!contains(add, 0x2D4 / 4, 0x79C00000 | 0x80 / 2 << 10 | 19 << 5 | 9) ||
        !contains(add, 0x2D4 / 4, 0x79C00000 | 0x82 / 2 << 10 | 19 << 5 | 10) ||
        !contains(add, 0x2D4 / 4, 0xB9400000 | 0x8C / 4 << 10 | 19 << 5 | 8) ||
        !contains(add, 0x2D4 / 4, 0xF9400000 | 0x90 / 8 << 10 | 19 << 5 | 9) ||
        !contains(reinterpret_cast<void *>(G.setElement), 0x164 / 4, 0x91000000 | 0x30 << 10 | 23 << 5 | 23))
        gProblem = "栏位数据结构已变化";
    // 增压标记列表的位置和类型，以及容量、等级的位置
    void *gb = reinterpret_cast<void *>(G.giveBonus), *mc = reinterpret_cast<void *>(G.maxCapacity);
    if (!contains(gb, 0xA8 / 4, 0x91000000 | 0xC0 << 10 | 19 << 5) || !contains(gb, 0xA8 / 4, 0x52800000 | 4 << 5 | 8) ||
        !contains(gb, 0xA8 / 4, 0xB9400000 | 0x8C / 4 << 10 | 19 << 5 | 8) ||
        !contains(mc, 0xDC / 4, 0x79C00000 | 0x84 / 2 << 10 | 19 << 5 | 8) ||
        !contains(mc, 0xDC / 4, 0xB9800000 | 0x100 / 4 << 10 | 19 << 5 | 9))
        gProblem = "增压或扩格的数据结构已变化";
    if (!contains(reinterpret_cast<void *>(G.createTech), 0xAC / 4, 0x39400000 | kChargeable << 10 | 20 << 5 | 9) ||
        !contains(reinterpret_cast<void *>(G.canStoreTech), 0x20 / 4, 0xB9800000 | kCategory / 4 << 10 | 1 << 5 | 21) ||
        !contains(reinterpret_cast<void *>(G.repairTech), 0x544 / 4, 0xB9000000 | 0x1C / 4 << 10 | 31))
        gProblem = "科技的数据结构已变化";

    if (!contains(statPage, 0x6A0 / 4, 0x52800000 | kStats << 5 | 9) || !contains(statPage, 0x6A0 / 4, 0xB9400000 | kStatBase / 4 << 10 | 20 << 5 | 2) ||
        !contains(statPage, 0x6A0 / 4, 0x39400000 | kStatFlag << 10 | 20 << 5 | 3))
        gProblem = "属性显示的数据结构已变化";

    for (int i = 0; i < 3; i++)
        if (!contains(reinterpret_cast<void *>(G.award[i]), 0x2C / 4, 0xB9400000 | (kMoney / 4 + i) << 10 | 8)) gProblem = "货币的位置对不上";

    if (!contains(quitting, 0x10 / 4, 0xF9400000 | kState / 8 << 10 | 8)) gProblem = "程序状态的位置对不上";

    gToolOffset = pairOffset(subIndex, 0x64 / 4);
    void *pv = reinterpret_cast<void *>(G.pageValid);
    gVehicleOffset = pairOffset(pv, 0xA4 / 4);
    if (gToolOffset < 0) gProblem = "多用途工具的位置对不上";
    if (gVehicleOffset < 0 || !contains(pv, 0xA4 / 4, 0xB9400000 | 0x10 / 4 << 10 | 8) ||
        !contains(pv, 0xA4 / 4, 0x91400000 | 0x258 << 10 | 8) ||
        !contains(pv, 0xA4 / 4, 0xF9400000 | 0x7770 / 8 << 10 | 8 << 5 | 8))
        gProblem = "载具的位置对不上";
}

// ---------------------------------------------------------------- 在游戏线程里执行的任务
struct Job {
    std::function<std::string()> fn;
    std::string out;
    bool done = false, cancelled = false;
};
static std::mutex gJobLock;
static std::condition_variable gJobDone;
static std::deque<std::shared_ptr<Job>> gJobs;
static std::atomic<int> gPending{0};

static bool runOnGame(std::function<std::string()> fn, std::string &out) {
    auto j = std::make_shared<Job>();
    j->fn = std::move(fn);
    std::unique_lock<std::mutex> l(gJobLock);
    gJobs.push_back(j);
    gPending++;
    if (!gJobDone.wait_for(l, std::chrono::seconds(4), [&] { return j->done; })) {
        j->cancelled = true;
        return false;
    }
    out = std::move(j->out);
    return true;
}

static void pump() {
    if (!gPending.load(std::memory_order_relaxed)) return;
    std::lock_guard<std::mutex> l(gJobLock);   // 执行期间持锁，超时的任务不会再被执行
    while (!gJobs.empty()) {
        auto j = gJobs.front();
        gJobs.pop_front();
        gPending--;
        if (j->cancelled) continue;
        j->out = j->fn();
        j->done = true;
    }
    gJobDone.notify_all();
}

// ---------------------------------------------------------------- 读取
static std::string quote(const char *s, size_t n) {
    std::string r = "\"";
    for (size_t i = 0; i < n && s[i]; i++) {
        unsigned char c = s[i];
        if (c == '"' || c == '\\') { r += '\\'; r += c; }
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); r += b; }
        else r += c;
    }
    return r + "\"";
}
static std::string quote(const std::string &s) { return quote(s.data(), s.size()); }
static std::string fail(const std::string &m) { return "{\"ok\":false,\"error\":" + quote(m) + "}"; }

// 从装备上拆下来的科技会打包成物品，编号是压缩过的：首字节大于 0x7F，前 6 个字节是二进制，后面是“#五位数”。
// 二进制没法当文字传给网页，所以写成 ^ 加十六进制；其他编号原样
static bool isPack(const char *id) { return id[0] & 0x80; }
static std::string textId(const char *id) {
    std::string s(id, strnlen(id, 16)), r = "^";
    if (!isPack(id)) return s;
    char b[4];
    for (size_t i = 0; i < 6 && i < s.size(); i++) { snprintf(b, sizeof b, "%02x", s[i] & 0xFF); r += b; }
    return s.size() > 6 ? r + s.substr(6) : r;
}
// 打包的是哪个科技；属性随机的升级模块带上原来的五位数
static std::string packTech(const char *id) {
    void *rm = G.reality(G.app);
    RawId t = G.packedTech(rm, id);
    std::string s(t.s, strnlen(t.s, 16));
    if (!s.empty() && G.moduleData(rm, t.s)) s += textId(id).substr(13);
    return s;
}

static char *inventory() {
    if (!*reinterpret_cast<void **>(static_cast<char *>(G.app) + 0x38)) return nullptr;
    return G.gameState(G.app) + gPlayerOffset + gInventoryOffset;
}

static uint32_t *money() { return reinterpret_cast<uint32_t *>(G.gameState(G.app) + gPlayerOffset + kMoney); }
static void *tools() { return G.gameState(G.app) + gToolOffset; }
static void *vehicles() { return G.gameState(G.app) + gVehicleOffset; }
static bool techOnly(int c) { return c == 1 || c == 3 || c == 5 || c == 8 || c == 11; }

static bool hasFreighter() {
    void *f = G.freighterOwnership(G.gameState(G.app), 0);
    return f && G.ownsFreighter(f);
}
// 与游戏里的载具标签同一条件：当前选用的载具已经召唤出来，并且所在环境能用载具
static bool hasVehicle() {
    auto *v = static_cast<char *>(G.vehiclePrimary(vehicles()));
    if (*reinterpret_cast<uint32_t *>(v + 0x10) == 0x7FFFF) return false;
    if (!*reinterpret_cast<void **>(G.simulation(G.app) + 0x258000 + 0x7770)) return false;   // 正在切换场景
    return G.pageValid(nullptr, 2);
}
// 货船页当前显示的贮藏箱，由游戏自己按“建了哪些、是否在范围内”算出
static std::vector<int> storages() {
    std::vector<int> r;
    if (!hasFreighter()) return r;
    static Vec v{};   // 内存由游戏分配，反复使用同一块
    v.size = 0;
    G.freighterStorage(&v);
    for (uint32_t i = 0; i < v.size && i < 64; i++) {
        int c = static_cast<int *>(v.ptr)[i];
        if (c >= 12 && c <= 21) r.push_back(c);
    }
    return r;
}

// 按“栏位编号 + 子编号”找到栏位；只认游戏物品界面里会出现的栏位。返回空串表示找到了
static std::string locate(char *inv, int choice, int sub, Handle &h, Store &s) {
    h = {nullptr, choice, sub};
    if (choice == 3) {   // 子编号是第几把多用途工具
        if (sub < 0 || sub >= 6 || sub >= G.toolCount(tools())) return "没有这把多用途工具";
        // 手上这把的数据在玩家身上，其余的在收藏列表里
        if (sub == G.toolPrimary(tools())) h = {nullptr, 3, -1};
        else h = {G.toolStore(tools(), sub), -1, -1};
    } else if (choice >= 4 && choice <= 6) {
        if (sub < 0 || sub >= 12 || !G.hasShip(G.shipOwnership(), sub)) return "这个飞船位没有飞船";
    } else if (choice == 10 || choice == 11) {
        if (!hasVehicle() || sub != G.vehicleType(vehicles())) return "这辆载具现在没有召唤出来";
    } else if (sub != -1 || choice < 0 || choice > 21) {
        return "栏位参数不对";
    } else if (choice >= 12) {
        bool found = false;
        for (int c : storages()) found |= c == choice;
        if (!found) return "这个贮藏箱现在不可用";
    } else if (choice >= 7 && !hasFreighter()) {
        return "还没有货船";
    }
    s.p = h.store ? static_cast<char *>(h.store) : G.store(inv, h.choice, h.sub);
    return s.p && s.sane() ? "" : "栏位数据不正常，没有修改";
}

static int shipClassOf(int choice, int sub) {
    if (choice >= 4 && choice <= 6) return G.shipClass(G.shipOwnership(), sub);
    return choice >= 7 && choice <= 9 ? 0 : kAnyShipClass;   // 0 是货船
}

// 游戏允许开到多少格；0 表示游戏里这种栏位不能扩展
static int slotLimit(Store s, int choice, int sub) {
    if (choice < 0 || choice > 9 || !s.opened()) return 0;
    alignas(16) char t[0x240];   // 在副本上把容量清零再问，否则多用途工具会把现有容量也算作上限
    memcpy(t, s.p, sizeof t);
    Store{t}.at<int16_t>(0x84) = 0;
    return G.maxCapacity(t, choice, shipClassOf(choice, sub));
}

// 游戏认为这个科技要不要充能。不用充能的科技也有数量和上限，但没有意义
static bool chargeable(const Element &e) {
    static std::map<std::string, bool> known;
    std::string id(e.id, strnlen(e.id, 16));
    auto i = known.find(id);
    if (i != known.end()) return i->second;
    auto *t = static_cast<const char *>(G.technology(G.reality(G.app), e.id, true));
    return t ? known[id] = t[kChargeable] != 0 : false;
}

// ---------------------------------------------------------------- 锁定数量
struct Lock {
    int choice, sub;
    Element e;      // 锁定的物品，数量就是要保持的数量
    bool verify;    // 离开过游玩画面或栏位暂时不可用：回来后先确认还是原来那件
    int times;      // 锁定后补满过几次，解除时写进日志
};
static std::vector<Lock> gLocks;   // 只在游戏线程里读写

static Lock *lockAt(int choice, int sub, int x, int y) {
    for (auto &l : gLocks)
        if (l.choice == choice && l.sub == sub && l.e.x == x && l.e.y == y) return &l;
    return nullptr;
}
static bool unlock(int choice, int sub, int x, int y, const char *why) {
    Lock *l = lockAt(choice, sub, x, y);
    if (!l) return false;
    say("解除锁定 栏位%d/%d (%d,%d) %s：%s，共补满 %d 次", choice, sub, x, y, textId(l->e.id).c_str(), why, l->times);
    gLocks.erase(gLocks.begin() + (l - gLocks.data()));
    return true;
}
static bool inState(const char *type) {
    auto *now = *reinterpret_cast<char ***>(static_cast<char *>(G.app) + kState);
    return now && *now == type + 0x10;
}
static char *playing() {   // 正在游玩时返回背包；菜单、读档、星图和死亡画面里返回空
    char *inv = inState(G.playState) ? inventory() : nullptr;
    if (!inv) return nullptr;
    Store suit{G.store(inv, 0, -1)};
    return suit.p && suit.sane() && suit.width() >= 2 ? inv : nullptr;
}
// 把锁定的格子补满。返回空串表示正常，否则是必须解除锁定的原因
static std::string refill(char *inv, Lock &l) {
    Handle h;
    Store s;
    if (!locate(inv, l.choice, l.sub, h, s).empty()) { l.verify = true; return ""; }   // 比如离货船太远，先放着
    int x = l.e.x, y = l.e.y;
    if (x >= s.width() || y >= s.height() || !s.valid(x, y)) return "格子已经不在了";
    Element *cur = s.find(x, y);
    bool same = cur && cur->type == l.e.type && !memcmp(cur->id, l.e.id, 16);
    if (same && !l.verify && cur->amount >= l.e.amount) return "";
    if (cur && !same) return "格子里换成了别的物品";
    if (!cur && l.verify) return "回来后格子里已经没有这件物品";
    l.verify = false;
    Element e = cur ? *cur : l.e;   // 用光后格子会被游戏清空，按原样放回
    int cap = G.slotMax(s.p, &e);
    if (cap > e.amount || !cur) {
        if (cap > 0) e.amount = cap;
        G.setElement(inv, &h, &e);
        cur = s.find(x, y);
        if (!cur || memcmp(cur->id, e.id, 16) || cur->amount < e.amount) return "游戏没有接受补满";
        l.times++;
    }
    l.e = *cur;
    return "";
}
static void keepLocked() {   // 每帧执行
    if (gLocks.empty() || !gProblem.empty()) return;
    if (inState(G.menuState)) {   // 回到选存档界面：下一个进的可能是别的存档
        say("回到选存档界面，解除全部 %zu 处锁定", gLocks.size());
        gLocks.clear();
        return;
    }
    char *inv = playing();
    for (size_t i = 0; i < gLocks.size();) {
        Lock &l = gLocks[i];
        std::string why;
        if (inv) why = refill(inv, l);
        else l.verify = true;
        if (why.empty()) i++;
        else unlock(l.choice, l.sub, l.e.x, l.e.y, why.c_str());
    }
}

static std::string dumpStore(Store s, int choice, int sub, const std::string &name) {
    char b[256];
    snprintf(b, sizeof b, ",\"choice\":%d,\"sub\":%d,\"tech\":%s,\"w\":%d,\"h\":%d,\"cap\":%d,\"grade\":%d,\"limit\":%d,\"slots\":[",
             choice, sub, techOnly(choice) ? "true" : "false", s.width(), s.height(), s.capacity(), s.grade(), slotLimit(s, choice, sub));
    std::string r = "{\"name\":" + quote(name) + b;
    for (int y = 0; y < s.height(); y++)
        for (int x = 0; x < s.width(); x++) r += s.valid(x, y) ? (r.back() == '[' ? "1" : ",1") : (r.back() == '[' ? "0" : ",0");
    r += "],\"special\":[";
    auto *sp = static_cast<Special *>(s.specials().ptr);
    for (uint32_t i = 0; i < s.specials().size; i++) {
        snprintf(b, sizeof b, "%s[%d,%d,%d]", i ? "," : "", sp[i].x, sp[i].y, sp[i].type);
        r += b;
    }
    r += "],\"items\":[";
    auto *e = static_cast<Element *>(s.items().ptr);
    for (uint32_t i = 0; i < s.items().size; i++) {
        snprintf(b, sizeof b, ",\"x\":%d,\"y\":%d,\"amount\":%d,\"max\":%d,\"type\":%d,\"damage\":%.3f,\"installed\":%s,\"charge\":%s,\"locked\":%s}",
                 e[i].x, e[i].y, e[i].amount, e[i].max, e[i].type, e[i].damage == e[i].damage ? e[i].damage : 0.f,
                 e[i].installed ? "true" : "false", e[i].type == 1 && e[i].max > 0 && chargeable(e[i]) ? "true" : "false",
                 lockAt(choice, sub, e[i].x, e[i].y) ? "true" : "false");
        r += (i ? ",{\"id\":" : "{\"id\":") + quote(textId(e[i].id)) + (isPack(e[i].id) ? ",\"pack\":" + quote(packTech(e[i].id)) : "") + b;
    }
    return r + "]}";
}

static std::string readState() {
    char *inv = inventory();
    if (!inv) return fail("游戏还没初始化完");
    Store suit{G.store(inv, 0, -1)};
    if (!suit.p || !suit.sane()) return fail("玩家背包数据不正常，已停止读取");
    if (suit.width() < 2) return fail("还没有进入存档");
    std::string r = "{\"ok\":true,\"groups\":[";
    typedef std::vector<std::pair<int, std::string>> Kinds;
    auto group = [&](const std::string &key, const std::string &name, const Kinds &ks, int sub, bool current) {
        std::string stores;
        for (auto &k : ks) {
            Handle h;
            Store s;
            int n = k.first >= 12 ? -1 : sub;
            if (!locate(inv, k.first, n, h, s).empty() || (!s.capacity() && !s.items().size)) continue;
            stores += (stores.empty() ? "" : ",") + dumpStore(s, k.first, n, k.second);
        }
        if (stores.empty()) return;
        if (r.back() != '[') r += ",";
        r += "{\"key\":\"" + key + "\",\"name\":" + quote(name) + ",\"current\":" + (current ? "true" : "false") +
             ",\"stores\":[" + stores + "]}";
    };
    // 顺序与游戏物品界面的标签一致
    group("suit", "外骨骼背包", {{0, "主栏位"}, {2, "货舱"}, {1, "科技"}}, -1, true);
    void *own = G.shipOwnership();
    char *now = G.store(inv, 4, -1);   // 传 -1 时游戏返回当前使用的飞船
    for (int i = 0; i < 12; i++) {
        if (!G.hasShip(own, i)) continue;
        char nm[256] = {0};
        G.shipName(own, nm, i);
        nm[126] = 0;
        group("ship" + std::to_string(i), nm[0] ? nm : "飞船 " + std::to_string(i + 1),
              {{4, "主栏位"}, {6, "货舱"}, {5, "科技"}}, i, G.store(inv, 4, i) == now);
    }
    for (int i = 0, n = G.toolCount(tools()); i < n && i < 6; i++) {
        char nm[256] = {0};
        G.toolName(tools(), i, nm);
        nm[126] = 0;
        group("tool" + std::to_string(i), nm[0] ? nm : "多用途工具 " + std::to_string(i + 1), {{3, "科技"}}, i,
              i == G.toolPrimary(tools()));
    }
    if (hasVehicle()) {
        int t = G.vehicleType(vehicles());
        const char *nm = G.vehicleName(vehicles(), t);
        group("vehicle", nm && *nm ? nm : "载具", {{10, "主栏位"}, {11, "科技"}}, t, true);
    }
    if (hasFreighter()) {
        Kinds ks = {{7, "主栏位"}, {9, "货舱"}, {8, "科技"}};
        for (int c : storages()) {
            Store s{G.store(inv, c, -1)};
            std::string nm(s.name(), strnlen(s.name(), 255));
            ks.push_back({c, nm.empty() || nm == "BLD_STORAGE_NAME" ? "贮藏箱 " + std::to_string(c - 12) : nm});
        }
        group("freighter", "货船", ks, -1, true);
    }
    r += "],\"money\":[";
    for (int i = 0; i < 3; i++) r += (i ? "," : "") + std::to_string(money()[i]);
    return r + "],\"locks\":true}";
}

// ---------------------------------------------------------------- 物品能放在哪里
typedef std::map<std::string, std::string> Args;
static bool num(const Args &a, const char *k, int &v);

// 同一编号可能既是物品又是科技，所以按栏位类型决定先查哪一张表。返回：0 不存在，1 能放，T 是科技但不能装这里，P 是物品但不能放这里，M 是能装在这里的升级模块
static char fits(void *rm, const char *id, int choice, int cls, int *type = nullptr, const void **tech = nullptr) {
    bool sub = G.substance(rm, id), item = sub || G.product(rm, id);
    const void *t = item && !techOnly(choice) ? nullptr : G.technology(rm, id, false);
    if (type) *type = t ? 1 : sub ? 0 : 2;
    if (tech) *tech = t;
    if (t && G.canStoreTech(choice, t, cls)) return '1';
    if (!item) return t ? 'T' : '0';
    if (!techOnly(choice)) return '1';
    int cat = sub ? kNoCategory : G.moduleCategory(rm, id);
    if (cat < 0 || cat >= kNoCategory) return 'P';
    alignas(8) char like[0x300] = {0};   // 游戏只看类别，所以不必真的生成一个科技
    memcpy(like + kCategory, &cat, 4);
    return G.canStoreTech(choice, like, cls) ? 'M' : 'P';
}

static std::string listFits(const Args &a, const std::vector<std::string> &ids) {
    int choice, sub;
    if (!num(a, "choice", choice) || !num(a, "sub", sub)) return fail("栏位参数不对");
    char *inv = inventory();
    if (!inv) return fail("游戏还没初始化完");
    Store suit{G.store(inv, 0, -1)};
    if (!suit.p || !suit.sane() || suit.width() < 2) return fail("还没有进入存档");
    Handle h;
    Store s;
    std::string why = locate(inv, choice, sub, h, s), r;
    if (!why.empty()) return fail(why);
    int cls = choice >= 4 && choice <= 6 ? shipClassOf(choice, sub) : kAnyShipClass;
    void *rm = G.reality(G.app);
    for (auto &i : ids) {
        char id[16] = {0};
        memcpy(id, i.data(), i.size() < 15 ? i.size() : 15);
        r += i.size() > 15 ? '0' : fits(rm, id, choice, cls);
    }
    return "{\"ok\":true,\"rolls\":true,\"fits\":\"" + r + "\"}";
}

// ---------------------------------------------------------------- 升级模块的最高属性
// 模块的属性完全由编号末尾的五位数决定。这里照游戏 GenerateProceduralTechnology 的算法把十万个数都算一遍，对每种属性各挑出它最高的那些；
// 装之前再和游戏真正生成的数值逐条核对，对不上就不用。
struct StatRoll { int stat; float value, good; };   // good：1 是这条属性的上限，0 是下限
struct ModuleRoll { int n; StatRoll s[4]; };
template <class T> static T peek(const void *p, int at) { T v; memcpy(&v, static_cast<const char *>(p) + at, sizeof v); return v; }

static ModuleRoll rollModule(void *rm, const char *d, int skip, uint32_t number) {
    uint32_t a = (number ^ number >> 16 ^ 0x3D) * 9;
    a = (a ^ a >> 4) * 0x1B873593;
    a ^= a >> 15;
    uint32_t lo = a > 1 ? a : 1, hi = a ^ (a >> 16 | a << 16);
    auto next = [&] { uint64_t r = static_cast<uint64_t>(lo) * 0x5A76F899 + hi; lo = static_cast<uint32_t>(r); hi = r >> 32; return lo; };
    auto unit = [&] { return static_cast<float>(next() * (1.0 / 4294967295.0)); };
    const char *curves = peek<const char *>(rm, 0) + 0xD174;
    while (skip-- > 0) next();
    int grade = peek<int>(d, 0x7C);
    bool lucky = grade >= 4 && grade <= 6 && peek<int>(G.playerGlobals, 0x1024) > static_cast<int>(static_cast<uint64_t>(next()) * 100 >> 32);
    float t = G.curve(unit(), curves[peek<int>(d, 0x80)]);
    int most = peek<int>(d, 0x74), least = peek<int>(d, 0x78);
    float want = fmaf(static_cast<float>(most) - static_cast<float>(least), lucky ? 1 : t, static_cast<float>(least));
    int n = static_cast<int>(want + copysignf(.5f, want));

    const char *level = peek<const char *>(d, 0x50), *sure[32], *maybe[32];
    int total = peek<int>(d, 0x58), ns = 0, nm = 0;
    for (int i = 0; i < total; i++) (level[i * 0x14 + 0x10] == 1 ? sure[ns++] : maybe[nm++]) = level + i * 0x14;
    for (uint64_t i = nm; i >= 2; i--) std::swap(maybe[i - 1], maybe[next() * i >> 32]);
    n = std::min({ns + n, ns + nm, 4});
    ModuleRoll r{std::max(n, 0), {}};
    for (int i = 0; i < r.n; i++) {
        const char *l = i < ns ? sure[i] : maybe[i - ns];
        int c = peek<int>(l, 0xC);
        float v = G.curve(unit(), curves[c]), top = peek<float>(l, 4), bottom = peek<float>(l, 8);
        if (lucky) { float u = unit(); v = c < 5 ? fmaf(u, .15f, .85f) : fmaf(u, .14f, .01f); }
        r.s[i] = {peek<int>(l, 0), fmaf(top - bottom, v, bottom), top == bottom ? 1 : c > 3 ? 1 - v : v};   // 大于 3 的是“越小越好”的属性
    }
    return r;
}

// 同一种升级模块（编号 # 前面相同）的资料
struct Kind { std::string name; const char *d; const void *sample; int skip; };
struct Pick { int stat; float value, good; std::string text; std::vector<int> numbers; };   // 某种属性最高的那些编号，从好到差

static bool moduleKind(void *rm, const char *id, Kind &k) {
    for (int i = 0; i < 4; i++) {   // 有的物品每次会变成不同种类的模块，这种没法挑
        uint64_t seed = static_cast<uint64_t>(arc4random()) << 32 | arc4random();
        const void *t = G.moduleTech(rm, id, seed, true, false);
        if (!t) return false;
        Element e = G.createTech(t, -1);
        std::string n(e.id, strnlen(e.id, 16));
        size_t cut = n.find('#');
        if (cut == std::string::npos || n.size() - cut != 6 || (i && n.substr(0, cut) != k.name)) return false;
        k.name = n.substr(0, cut);
        k.sample = t;
    }
    alignas(8) char pre[16] = {0};
    memcpy(pre, k.name.data(), k.name.size());
    k.d = static_cast<const char *>(G.moduleData(rm, pre));
    auto *base = k.d ? G.technology(rm, k.d + 0x60, false) : nullptr;
    if (!base || peek<int>(k.d, 0x58) < 1 || peek<int>(k.d, 0x58) > 32 || !peek<void *>(k.d, 0x50)) return false;
    k.skip = peek<int>(base, kCategory) == 6 || k.d[0x284] ? 0 : 2;
    return true;
}

static std::string statText(const Kind &k, const ModuleRoll &r, int stat, float value) {
    bool timed = false;   // 与游戏界面相同：带这两种属性的科技按秒显示
    for (int i = 0; i < r.n; i++) timed |= r.s[i].stat == 0x45 || r.s[i].stat == 0x48;
    timed &= stat >= 0x46 && stat <= 0x4A && stat != 0x47;
    char out[512] = {0};
    G.statText(G.gameState(G.app) + gPlayerOffset, value, stat, peek<int>(k.sample, kStatBase), k.sample && static_cast<const char *>(k.sample)[kStatFlag], timed, out);
    return std::string(out, strnlen(out, sizeof out));
}

static std::string statName(int stat) {
    for (int i = 0; i < kStats; i++)
        if (G.statNames[i].stat == stat && G.statNames[i].name) {
            const char *t = G.translate(G.language, G.statNames[i].name, nullptr);
            return t && *t ? t : G.statNames[i].name;
        }
    return "属性 " + std::to_string(stat);
}

static const std::vector<Pick> &modulePicks(void *rm, const Kind &k) {
    static std::map<std::string, std::vector<Pick>> known;
    auto &v = known[k.name];
    if (!v.empty()) return v;
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < peek<int>(k.d, 0x58); i++) {   // 按资料里的顺序排
        int stat = peek<int>(peek<const char *>(k.d, 0x50), i * 0x14);
        if (std::none_of(v.begin(), v.end(), [&](const Pick &p) { return p.stat == stat; })) v.push_back({stat, 0, -1, "", {}});
    }
    auto each = [&](auto fn) {
        for (int i = 0; i < 100000; i++) {
            ModuleRoll r = rollModule(rm, k.d, k.skip, i);
            for (int j = 0; j < r.n; j++)
                for (auto &p : v)
                    if (p.stat == r.s[j].stat) fn(i, r, r.s[j], p);
        }
    };
    each([&](int, const ModuleRoll &r, const StatRoll &s, Pick &p) {
        if (s.good > p.good) p.good = s.good, p.value = s.value, p.text = statText(k, r, s.stat, s.value);
    });
    struct Near { int number, n; float sum; };
    std::map<int, std::vector<Near>> near;
    each([&](int i, const ModuleRoll &r, const StatRoll &s, Pick &p) {
        // 游戏里显示的数字同样是最高，就算并列，再比其余属性
        if (s.good < p.good - .01f || (s.value != p.value && statText(k, r, s.stat, s.value) != p.text)) return;
        float sum = 0;
        for (int j = 0; j < r.n; j++) sum += r.s[j].good;
        near[p.stat].push_back({i, r.n, sum});
    });
    for (auto &p : v) {
        auto &c = near[p.stat];
        size_t keep = std::min<size_t>(c.size(), 100);   // 同一栏里不装两个一模一样的，所以多留几个备用
        std::partial_sort(c.begin(), c.begin() + keep, c.end(), [](const Near &a, const Near &b) { return a.n != b.n ? a.n > b.n : a.sum != b.sum ? a.sum > b.sum : a.number < b.number; });
        for (size_t i = 0; i < keep; i++) p.numbers.push_back(c[i].number);
    }
    v.erase(std::remove_if(v.begin(), v.end(), [](const Pick &p) { return p.numbers.empty(); }), v.end());
    say("模块 %s：%zu 种属性，挑选用时 %d 毫秒", k.name.c_str(), v.size(), static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));
    return v;
}

static std::string rollId(const Kind &k, int number) {
    char n[8];
    snprintf(n, sizeof n, "#%05d", number);
    return k.name + n;
}

static bool hasTwin(Store s, const std::string &id, int x, int y) {
    auto *e = static_cast<Element *>(s.items().ptr);
    for (uint32_t i = 0; i < s.items().size; i++)
        if (std::string(e[i].id, strnlen(e[i].id, 16)) == id && (e[i].x != x || e[i].y != y)) return true;
    return false;
}

// 让游戏生成这个编号的科技，数值和算出来的逐条相同才返回
static const void *checkedModule(void *rm, const Kind &k, int number) {
    alignas(8) char id[16] = {0};
    std::string name = rollId(k, number);
    if (name.size() > 16) return nullptr;
    memcpy(id, name.data(), name.size());
    const void *t = G.technology(rm, id, true);
    ModuleRoll want = rollModule(rm, k.d, k.skip, number);
    auto *real = t ? peek<const char *>(t, 0x158) : nullptr;
    bool same = real && peek<int>(t, 0x160) == want.n;
    for (int i = 0; same && i < want.n; i++)
        same = peek<int>(real, i * 12 + 8) == want.s[i].stat && fabsf(peek<float>(real, i * 12) - want.s[i].value) <= 1e-4f * std::max(1.f, fabsf(want.s[i].value));
    if (!same) say("模块 %s 算出的属性与游戏不一致，不提供属性选择", name.c_str());
    return same ? t : nullptr;
}

static const void *moduleByRoll(void *rm, const Kind &k, const std::string &roll, Store s, int x, int y) {
    if (hasTwin(s, roll, x, y)) return nullptr;
    for (auto &p : modulePicks(rm, k))
        for (int n : p.numbers)
            if (rollId(k, n) == roll) return checkedModule(rm, k, n);
    return nullptr;
}

// 列出一种升级模块能提供的每种属性，以及让它最高时整个模块的全部属性
static std::string listRolls(const Args &a) {
    int choice, sub, x, y;
    auto idIt = a.find("id");
    if (!num(a, "choice", choice) || !num(a, "sub", sub) || !num(a, "x", x) || !num(a, "y", y)) return fail("栏位参数不对");
    if (idIt == a.end() || idIt->second.empty() || idIt->second.size() > 15) return fail("物品编号不对");
    char *inv = inventory();
    if (!inv) return fail("游戏还没初始化完");
    Store suit{G.store(inv, 0, -1)};
    if (!suit.p || !suit.sane() || suit.width() < 2) return fail("还没有进入存档");
    Handle h;
    Store s;
    std::string why = locate(inv, choice, sub, h, s), out;
    if (!why.empty()) return fail(why);
    char id[16] = {0};
    memcpy(id, idIt->second.data(), idIt->second.size());
    void *rm = G.reality(G.app);
    if (fits(rm, id, choice, choice >= 4 && choice <= 6 ? shipClassOf(choice, sub) : kAnyShipClass) != 'M') return fail("这里装不了这个升级模块");
    Kind k;
    if (!moduleKind(rm, id, k)) return "{\"ok\":true,\"options\":[]}";
    auto &picks = modulePicks(rm, k);
    for (auto &p : picks) {
        if (!G.statShown(G.gameState(G.app) + gPlayerOffset, p.stat, p.value)) continue;
        auto n = std::find_if(p.numbers.begin(), p.numbers.end(), [&](int i) { return !hasTwin(s, rollId(k, i), x, y); });
        if (n == p.numbers.end()) continue;
        if (!checkedModule(rm, k, *n)) return "{\"ok\":true,\"options\":[]}";
        ModuleRoll r = rollModule(rm, k.d, k.skip, *n);
        std::stable_partition(r.s, r.s + r.n, [&](const StatRoll &v) { return v.stat == p.stat; });   // 选中的属性放最前
        std::string rows;
        for (int i = 0; i < r.n; i++) {
            if (!G.statShown(G.gameState(G.app) + gPlayerOffset, r.s[i].stat, r.s[i].value)) continue;
            std::string text = statText(k, r, r.s[i].stat, r.s[i].value), top;
            for (auto &q : picks) if (q.stat == r.s[i].stat) top = q.text;
            rows += (rows.empty() ? "[" : ",[") + quote(statName(r.s[i].stat)) + "," + quote(text) + "," + quote(top) + "]";
        }
        out += (out.empty() ? "{\"roll\":" : ",{\"roll\":") + quote(rollId(k, *n)) + ",\"stats\":[" + rows + "]}";
    }
    return "{\"ok\":true,\"options\":[" + out + "]}";
}

// ---------------------------------------------------------------- 修改
static bool num(const Args &a, const char *k, int &v) {
    auto i = a.find(k);
    if (i == a.end() || i->second.empty()) return false;
    char *end;
    long n = strtol(i->second.c_str(), &end, 10);
    if (*end || n < INT32_MIN || n > INT32_MAX) return false;
    v = static_cast<int>(n);
    return true;
}

static std::string edit(const Args &a, bool removing) {
    int choice, sub, x, y;
    if (!num(a, "choice", choice) || !num(a, "sub", sub) || !num(a, "x", x) || !num(a, "y", y))
        return fail("栏位参数不对");
    char *inv = inventory();
    if (!inv) return fail("游戏还没初始化完");
    Store suit{G.store(inv, 0, -1)};
    if (!suit.p || !suit.sane() || suit.width() < 2) return fail("还没有进入存档");
    Handle h;
    Store s;
    std::string why = locate(inv, choice, sub, h, s);
    if (!why.empty()) return fail(why);
    if (x < 0 || y < 0 || x >= s.width() || y >= s.height() || !s.valid(x, y)) return fail("这个格子还没解锁");

    Element *cur = s.find(x, y), old{};
    if (cur) old = *cur;
    // 面板提交时带上它看到的旧编号；中途在游戏里挪动过物品就拒绝，避免改错
    auto seen = a.find("seen");
    std::string curId = cur ? textId(old.id) : "";
    if (seen != a.end() && seen->second != curId) return fail("格子里的物品已经变了，请看最新画面再改");

    if (removing) {
        if (!cur) return fail("格子本来就是空的");
        G.removeElement(inv, &h, &old);
        if (s.find(x, y)) return fail("游戏没有移除这件物品");
        unlock(choice, sub, x, y, "在面板里移除了物品");
        say("移除 栏位%d/%d (%d,%d) %s x%d", choice, sub, x, y, curId.c_str(), old.amount);
        return "{\"ok\":true}";
    }

    auto idIt = a.find("id");
    if (idIt == a.end() || idIt->second.empty() || idIt->second.size() > 15) return fail("物品编号不对");
    int amount = 0;
    bool hasAmount = num(a, "amount", amount);
    Element e{};
    if (cur && curId == idIt->second) {
        if (old.type == 1 && (old.max <= 0 || !chargeable(old))) return fail("这个科技不需要充能，没有数量可改");
        if (!hasAmount || amount < (old.type == 1 ? 0 : 1)) return fail("数量不对");
        if (lockAt(choice, sub, x, y)) return fail("这一格的数量已锁定，解除锁定后才能改");
        e = old;
        int cap = old.type == 1 ? old.max : G.slotMax(s.p, &old);
        e.amount = cap > 0 && amount > cap ? cap : amount;
    } else {
        char id[16] = {0};
        memcpy(id, idIt->second.data(), idIt->second.size());
        void *rm = G.reality(G.app);
        int cls = choice >= 4 && choice <= 6 ? shipClassOf(choice, sub) : kAnyShipClass, type;
        const void *t;
        char ok = fits(rm, id, choice, cls, &type, &t);
        if (ok == '0') return fail("当前游戏版本里没有这个物品编号");
        if (ok == 'P') return fail("这是物品，不是科技，请放到主栏位或货舱");
        if (ok == 'T') return fail(techOnly(choice) ? "这个科技不能装在这里" : "这是科技，请装到对应的科技栏");
        auto roll = a.find("roll");
        if (roll != a.end()) {   // 指定了哪一个：必须是刚才列给用户的那些之一
            Kind k;
            if (ok != 'M' || !moduleKind(rm, id, k) || !(t = moduleByRoll(rm, k, roll->second, s, x, y))) return fail("这个属性组合已不能用，请重新选择属性");
            ok = '1'; type = 1;
        }
        if (type == 1 || ok == 'M') {
            for (int n = 0; n < 20; n++) {
                uint64_t seed = static_cast<uint64_t>(arc4random()) << 32 | arc4random();
                if (ok == 'M' && !(t = G.moduleTech(rm, id, seed, true, false))) return fail("游戏没有生成这个升级模块");
                e = G.createTech(t, -1);
                bool twin = false;   // 随机到同一栏里已有的那个就重来
                for (uint32_t i = 0; i < s.items().size; i++) twin |= !memcmp(static_cast<Element *>(s.items().ptr)[i].id, e.id, 16);
                if (ok != 'M' || !twin) break;
            }
            if (e.max > 0) e.amount = e.max;
            e.x = x; e.y = y;
            e.damage = 0;
            e.installed = 1;
        } else {
            if (!hasAmount || amount < 1) return fail("数量不对");
            memcpy(e.id, id, 16);
            e.type = type;
            e.x = x; e.y = y;
            e.installed = 1;
            e.max = G.slotMax(s.p, &e);
            if (e.max <= 0) return fail("游戏不允许这件物品堆叠在这里");
            e.amount = amount > e.max ? e.max : amount;
        }
        if (cur) {
            G.removeElement(inv, &h, &old);
            if (s.find(x, y)) return fail("游戏没有移除原来的物品");
        }
    }
    G.setElement(inv, &h, &e);
    Element *now = s.find(x, y);
    if (!now || memcmp(now->id, e.id, 16)) {
        if (cur && !now) G.setElement(inv, &h, &old);   // 放不进去就把原物品放回
        return fail(cur && s.find(x, y) ? "游戏拒绝放入，已恢复原物品" : "游戏拒绝放入这个格子");
    }
    say("修改 栏位%d/%d (%d,%d) %s x%d -> %s x%d", choice, sub, x, y, cur ? curId.c_str() : "空", old.amount, textId(now->id).c_str(), now->amount);
    std::string r = "{\"ok\":true,\"amount\":" + std::to_string(now->amount);
    return r + "}";
}

static void unmark(Store s, int x, int y, int type) {
    Vec &v = s.at<Vec>(0xC0);
    auto *p = static_cast<Special *>(v.ptr);
    uint32_t n = 0;
    for (uint32_t i = 0; i < v.size; i++)
        if (p[i].type != type || p[i].x != x || p[i].y != y) p[n++] = p[i];
    v.size = n;
}

static bool setBoost(Store s, int x, int y, bool on) {
    if (s.marked(x, y, 4) == on) return true;
    if (on) {
        // 游戏只肯给空格子加增压；在“没有物品”的副本上调用，再把标记列表放回来，物品不受影响
        alignas(16) char t[0x240];
        memcpy(t, s.p, sizeof t);
        Store{t}.at<Vec>(0x88).size = 0;
        int32_t at[2] = {x, y};
        G.giveBonus(t, at);
        s.at<Vec>(0xC0) = Store{t}.at<Vec>(0xC0);
        return s.marked(x, y, 4);
    }
    unmark(s, x, y, 4);
    return true;
}

static bool broken(Store s, int x, int y) {
    Element *e = s.find(x, y);
    return s.marked(x, y, 0) || s.marked(x, y, 3) || (e && e->type == 1 && e->damage > 0);
}

static bool repairAt(char *inv, const Handle &h, Store s, int choice, int x, int y) {
    int32_t at[2] = {x, y};
    unmark(s, x, y, 0);
    Element *e = s.find(x, y);
    if (e && e->type == 1 && (e->damage > 0 || s.marked(x, y, 3))) {
        Element fix = *e;
        if (G.store(inv, choice, -1) == s.p) G.repairTech(inv - gInventoryOffset, choice, at, true, false, false);
        else if (s.marked(x, y, 3)) G.removeElement(inv, &h, &fix);   // 占位的损坏零件，修好就是清走它
        else { fix.damage = 0; G.setElement(inv, &h, &fix); }
    }
    unmark(s, x, y, 3);
    return !broken(s, x, y);
}

// 货币：kind=0 货币、1 纳米星团、2 水银，value=改成多少
static std::string setMoney(const Args &a) {
    int kind;
    auto v = a.find("value");
    if (!num(a, "kind", kind) || kind < 0 || kind > 2) return fail("货币种类不对");
    if (v == a.end() || v->second.empty() || v->second.size() > 10 || v->second.find_first_not_of("0123456789") != std::string::npos || strtoull(v->second.c_str(), nullptr, 10) > UINT32_MAX)
        return fail("数量要在 0 到 4294967295 之间");
    char *inv = inventory();
    if (!inv) return fail("游戏还没初始化完");
    Store suit{G.store(inv, 0, -1)};
    if (!suit.p || !suit.sane() || suit.width() < 2) return fail("还没有进入存档");
    uint32_t want = static_cast<uint32_t>(strtoull(v->second.c_str(), nullptr, 10)), old = money()[kind];
    money()[kind] = want;
    G.award[kind](G.gameState(G.app) + gPlayerOffset, 0);   // 发放 0：让游戏刷新显示和统计，又不计入“累计赚取”
    if (money()[kind] != want) return fail("游戏没有接受这个数量");
    static const char *const names[] = {"货币", "纳米星团", "水银"};
    say("修改 %s %u -> %u", names[kind], old, want);
    return "{\"ok\":true,\"value\":" + std::to_string(want) + "}";
}

// 锁定：on=1 锁定一格并立刻补满，on=0 解除
static std::string setLock(const Args &a) {
    int choice, sub, x, y, on;
    if (!num(a, "choice", choice) || !num(a, "sub", sub) || !num(a, "x", x) || !num(a, "y", y)) return fail("栏位参数不对");
    if (!num(a, "on", on) || (on != 0 && on != 1)) return fail("锁定参数不对");
    if (!on) return unlock(choice, sub, x, y, "在面板里解除") ? "{\"ok\":true}" : fail("这一格没有锁定");
    char *inv = playing();
    if (!inv) return fail("现在不在游玩画面，回到游戏里再锁定");
    if (techOnly(choice)) return fail("科技栏不能锁定数量");
    Handle h;
    Store s;
    std::string why = locate(inv, choice, sub, h, s);
    if (!why.empty()) return fail(why);
    if (x < 0 || y < 0 || x >= s.width() || y >= s.height() || !s.valid(x, y)) return fail("这个格子还没解锁");
    Element *cur = s.find(x, y);
    if (!cur) return fail("空格子不能锁定");
    if (cur->type == 1) return fail("科技不能锁定数量");
    auto seen = a.find("seen");
    if (seen != a.end() && seen->second != textId(cur->id)) return fail("格子里的物品已经变了，请看最新画面再改");
    if (!lockAt(choice, sub, x, y)) {
        int old = cur->amount;
        Lock l{choice, sub, *cur, true, 0};   // true：第一次一定会按上限补满
        why = refill(inv, l);
        if (!why.empty()) return fail(why);
        l.times = 0;
        gLocks.push_back(l);
        say("锁定 栏位%d/%d (%d,%d) %s x%d -> x%d", choice, sub, x, y, textId(l.e.id).c_str(), old, l.e.amount);
    }
    return "{\"ok\":true,\"amount\":" + std::to_string(lockAt(choice, sub, x, y)->e.amount) + "}";
}

// 修复：给出 x、y 修一格，all=1 修整栏，不扣材料。增压：on=1/0，给出 x、y 改一格，all=1 改整栏。扩格：count=几格，或 all=1 开到上限
static std::string tune(const Args &a, const std::string &op) {
    int choice, sub, x = 0, y = 0, on = 0, count = 0, all = 0;
    if (!num(a, "choice", choice) || !num(a, "sub", sub)) return fail("栏位参数不对");
    num(a, "all", all);
    char *inv = inventory();
    if (!inv) return fail("游戏还没初始化完");
    Store suit{G.store(inv, 0, -1)};
    if (!suit.p || !suit.sane() || suit.width() < 2) return fail("还没有进入存档");
    Handle h;
    Store s;
    std::string why = locate(inv, choice, sub, h, s);
    if (!why.empty()) return fail(why);

    if (op == "repair") {
        if (!all && (!num(a, "x", x) || !num(a, "y", y) || x < 0 || y < 0 || x >= s.width() || y >= s.height())) return fail("栏位参数不对");
        if (!all && !broken(s, x, y)) return fail("这一格没有损坏");
        int fixed = 0, left = 0;
        for (int j = 0; j < s.height(); j++)
            for (int i = 0; i < s.width(); i++)
                if ((all || (i == x && j == y)) && broken(s, i, j)) (repairAt(inv, h, s, choice, i, j) ? fixed : left)++;
        G.dirtyStats(inv, &h);
        say("修复 栏位%d/%d：修好 %d 处，没修好 %d 处", choice, sub, fixed, left);
        if (!fixed) return fail(left ? "游戏没有接受这次修复" : "没有需要修复的地方");
        return "{\"ok\":true,\"count\":" + std::to_string(fixed) + ",\"skipped\":" + std::to_string(left) + "}";
    }
    if (op == "expand") {
        int limit = slotLimit(s, choice, sub), before = s.opened();
        if (!limit) return fail("游戏里这种栏位不能扩展");
        if (before >= limit) return fail("已经开到上限 " + std::to_string(limit) + " 格");
        if (!all && (!num(a, "count", count) || count < 1)) return fail("格数不对");
        if (all || count > limit - before) count = limit - before;
        G.addSlots(s.p, choice, count, false, shipClassOf(choice, sub));
        int now = s.opened();
        if (now <= before) return fail("游戏没有加开格子");
        say("扩格 栏位%d/%d %d -> %d，上限 %d", choice, sub, before, now, limit);
        return "{\"ok\":true,\"count\":" + std::to_string(now) + "}";
    }

    if (!techOnly(choice)) return fail("只有科技栏能设增压");
    if (!num(a, "on", on) || (on != 0 && on != 1)) return fail("增压参数不对");
    int was = 0, skipped = 0, now = 0;
    for (int j = 0; j < s.height(); j++)
        for (int i = 0; i < s.width(); i++) was += s.valid(i, j) && s.marked(i, j, 4);
    if (!all) {
        if (!num(a, "x", x) || !num(a, "y", y) || x < 0 || y < 0 || x >= s.width() || y >= s.height() || !s.valid(x, y))
            return fail("这个格子还没解锁");
        if (on && s.marked(x, y, 0)) return fail("这个格子损坏了，修好后才能设增压");
        if (!setBoost(s, x, y, on)) return fail("游戏没有接受这次增压修改");
    } else if (on) {
        for (int j = 0; j < s.height(); j++)
            for (int i = 0; i < s.width(); i++)
                if (s.valid(i, j)) skipped += s.marked(i, j, 0) || !setBoost(s, i, j, true);
    } else {   // 连同还没开的格子一起清掉，否则以后扩格时又会冒出来
        Vec &v = s.at<Vec>(0xC0);
        auto *p = static_cast<Special *>(v.ptr);
        uint32_t n = 0;
        for (uint32_t i = 0; i < v.size; i++)
            if (p[i].type != 4) p[n++] = p[i];
        v.size = n;
    }
    G.dirtyStats(inv, &h);
    for (int j = 0; j < s.height(); j++)
        for (int i = 0; i < s.width(); i++) now += s.valid(i, j) && s.marked(i, j, 4);
    say("增压 栏位%d/%d %s：%d -> %d 格，跳过 %d", choice, sub, all ? "整栏" : ("(" + std::to_string(x) + "," + std::to_string(y) + ")").c_str(), was, now, skipped);
    return "{\"ok\":true,\"count\":" + std::to_string(now) + ",\"skipped\":" + std::to_string(skipped) + "}";
}

// ---------------------------------------------------------------- 找热点
// 行星上的热点（电磁、矿物、气体）只由行星编号和网格编号决定：每 900 单位一格，每格 1 到 3 个。
// 这里按网格逐格请游戏自己生成，列出玩家周围一定范围内的全部热点；只读，不改动任何东西。
// 也可以用传送门的 12 个符文指定别的星球：游戏自己就会按编号现算没去过的星球，用来给星图和任务查资料。
typedef float V4 __attribute__((vector_size(16)));
struct Hotspot { V4 dir; float planet, gap[3]; int32_t type, grade; float yield, extra, size, handle[3]; };   // 类型是位标记：1 电磁，2、4、8 矿物，16、32 气体
static_assert(sizeof(Hotspot) == 0x40, "布局不符");
struct HotspotList { Hotspot own[16]; uint32_t cap, size; Hotspot *ptr; };
struct Matrix { V4 right, up, at, pos, offset; };   // 真实位置是 pos + offset
static_assert(sizeof(Matrix) == 0x50 && offsetof(HotspotList, cap) == 0x400, "布局不符");
static struct {
    void *(*cameras)(void *);
    Matrix (*camera)(const void *);
    V4 (*screen)(const void *, const V4 *);                  // 某个位置落在屏幕哪里
    uint64_t (*system)(const void *);                        // 当前星系的编号
    V4 (*axis)(uint64_t);                                    // 星系转轴，网格以它为南北极
    V4 (*polar)(const V4 *, const V4 *);                     // 结果依次是半径、与北极的夹角、经度
    char *(*table)();
    void (*near)(uint64_t, const V4 *, HotspotList *);
    void (*cell)(uint64_t, float, int, int, HotspotList *);
    RawId (*kind)(int, int, uint64_t);                       // 某类热点在这颗行星上产什么
} H;
struct ClassPtr { void *ptr; uint32_t hash; bool own; ~ClassPtr() {} };   // 有析构函数才会像游戏那样由调用方给出存放返回值的位置
static struct {
    bool (*valid)(uint64_t, uint64_t *, bool, bool);         // 传送门用的地址检查，不对时给出改正后的地址
    ClassPtr (*make)();                                      // 新建一份空的星系资料
    void (*voxel)(void *), (*star)(void *);                  // 星区、恒星属性的初始化
    void (*describe)(const uint64_t *, void *, void *);      // 由编号生成星系资料
    void (*planet)(void *, void *, const void *, uint64_t, bool);   // 由星系资料生成某颗行星的概况
} F;
static std::string gHotProblem = "还没检查";   // 非空时只停用找热点，不影响别的功能
static std::string gFarProblem = "还没检查";   // 非空时只停用按符文查别的星球
static const int kGenerator = 0x522B30, kInputs = 0x2180, kInputSize = 0x58, kStarAttributes = 0xB0;   // 行星生成器、各行星的生成参数
static const int kFarBiome = 0x80, kFarMinerals = 0x88;      // 行星概况：开头是名字，这里是生态和三种矿物
static const int kSystem = 0x60A0, kPlanets = 0x2544, kNearest = 0x16D0, kPlanetSize = 0xD9170, kPlanetPos = 0xA300, kSpacing = 0x360;
static const int kMostRange = 60000;

static void checkFar() {
    std::string lost;
    auto get = [&](auto &out, const char *name) {
        void *p = dlsym(RTLD_DEFAULT, name);
        if (!p) lost = "游戏里找不到按编号生成星球的函数";
        out = reinterpret_cast<std::remove_reference_t<decltype(out)>>(p);
    };
    void *both;
    get(F.valid, "_ZN26cGcFrontendPagePortalRunes14CheckUAIsValidEmRmbb");
    get(F.make, "_ZN18cGcSolarSystemData18ClassPointerCreateEv");
    get(F.voxel, "_ZN28cGcGalaxyVoxelAttributesData11SetDefaultsEv");
    get(F.star, "_ZN27cGcGalaxyStarAttributesData11SetDefaultsEv");
    get(F.describe, "_ZN14cGcWonderUtils31GenerateSystemDataFromDiscoveryERKmR18cGcSolarSystemDataR28cGcGalaxyAttributesAtAddress");
    get(F.planet, "_ZN18cGcPlanetGenerator17GenerateQueryInfoER21PlanetGenerationQueryRK28cGcPlanetGenerationInputDatamb");
    get(both, "_ZN14cGcWonderUtils40GenerateSystemAndPlanetDataFromDiscoveryERKmR18cGcSolarSystemDataR28cGcGalaxyAttributesAtAddressRiR30cGcPlanetGenerationWonderQuery");
    gFarProblem = lost;
    if (!lost.empty() || getenv("NMS_LIVE_MOCK")) return;
    // 生成器的位置、每颗行星生成参数的位置和大小；概况里生态和三种矿物的位置
    const uint32_t from[] = {0x91400000 | (kGenerator >> 12) << 10 | 8 << 5 | 8, 0x91000000 | (kGenerator & 0xFFF) << 10 | 8 << 5, 0x52800000 | kInputSize << 5 | 9, 0x52800000 | kInputs << 5 | 10};
    for (uint32_t v : from)
        if (!contains(both, 0x7C / 4, v)) gFarProblem = "星系资料的位置对不上";
    const uint32_t to[] = {0x29000000 | kFarBiome / 4 << 15 | 9 << 10 | 19 << 5 | 8, 0x3C800000 | kFarMinerals << 12 | 19 << 5, 0x3C800000 | (kFarMinerals + 16) << 12 | 19 << 5, 0x3C800000 | (kFarMinerals + 32) << 12 | 19 << 5};
    for (uint32_t v : to)
        if (!contains(reinterpret_cast<void *>(F.planet), 0x10FC / 4, v)) gFarProblem = "星球概况的位置对不上";
}

static void checkHotspots() {
    std::string lost;
    auto get = [&](auto &out, const char *name) {
        void *p = dlsym(RTLD_DEFAULT, name);
        if (!p) lost = "游戏里找不到热点相关的函数";
        out = reinterpret_cast<std::remove_reference_t<decltype(out)>>(p);
    };
    void *view;
    get(H.cameras, "_ZN14cGcApplication16GetCameraManagerEv");
    get(H.camera, "_ZNK16cGcCameraManager19GetActiveHeadMatrixEv");
    get(H.screen, "_ZNK16cGcCameraManager22GetNormalisedScreenPosERK9cTkBigPos");
    get(H.system, "_ZNK14cGcSolarSystem5GetUAEv");
    get(H.axis, "_ZN27cGcGalaxyAttributeGenerator28GetStarSystemSunRotationAxisEm");
    get(H.polar, "_ZN17cGcRegionHotspots22GetSphericalPolarCoordERK10cTkVector3S2_");
    get(H.table, "_ZN17cGcRegionHotspots16GetHotspotsTableEv");
    get(H.near, "_ZN17cGcRegionHotspots17GetNearbyHotspotsEmRK10cTkVector3RN5TkStd9tk_vectorINS_8sHotspotELin1ENS3_12stack_bufferIS5_Li16EEEEE");
    get(H.cell, "_ZN17cGcRegionHotspots23GenerateHotspotsForPoleEmfiiRN5TkStd9tk_vectorINS_8sHotspotELin1ENS0_12stack_bufferIS2_Li16EEEEE");
    get(H.kind, "_ZN17cGcRegionHotspots20GetHotpotSubstanceIDE16eLinkNetworkType12eHotspotTypem");
    get(view, "_ZN13cGcBinoculars19UpdateMineralViewUIEP12cGcNGuiLayer");
    gHotProblem = lost;
    if (!lost.empty() || getenv("NMS_LIVE_MOCK")) return;
    // 分析面甲显示经纬度的那段代码：场景 -> 星系 -> 离玩家最近的行星和它的位置
    const uint32_t want[] = {0x91400000 | 0x258 << 10 | 8, 0xF9400000 | kSystem / 8 << 10 | 8 << 5 | 8, 0x91400000 | 0x518 << 10 | 8 << 5 | 9,
                             0xB9400000 | kNearest / 4 << 10 | 9 << 5 | 9, 0xB9400000 | kPlanets / 4 << 10 | 8 << 5 | 8, 0x52800000 | (kPlanetSize & 0xFFFF) << 5 | 10,
                             0x72A00000 | (kPlanetSize >> 16) << 5 | 10, 0x91400000 | 0xD0 << 10 | 8 << 5 | 9, 0x3DC00000 | kPlanetPos / 16 << 10 | 9 << 5};
    for (uint32_t v : want)
        if (!contains(view, 0x300 / 4, v)) gHotProblem = "行星数据的位置对不上";
    // 网格间距，以及热点的产地、种类、等级、产量在结构里的位置
    void *near = reinterpret_cast<void *>(H.near), *make = dlsym(RTLD_DEFAULT, "_ZN17cGcRegionHotspots15GenerateHotspotEmfiiR14cTkPersonalRNGRNS_8sHotspotE");
    if (!make || !contains(near, 0x49C / 4, 0xBD400000 | kSpacing / 4 << 10 | 8 << 5) || !contains(make, 0x358 / 4, 0xB9000000 | 0x20 / 4 << 10 | 19 << 5 | 9) ||
        !contains(make, 0x358 / 4, 0xB9000000 | 0x24 / 4 << 10 | 19 << 5 | 8) || !contains(make, 0x358 / 4, 0xBD000000 | 0x30 / 4 << 10 | 19 << 5 | 5) ||
        !contains(make, 0x358 / 4, 0xBD000000 | 0x10 / 4 << 10 | 19 << 5 | 8))
        gHotProblem = "热点数据结构已变化";
}

// 由编号取一颗没去过的星球：名字和五种产物。结果留着，换搜索条件时不用重算
struct FarPlanet { uint64_t code; std::string name; RawId kinds[5]; };
static bool systemExists(uint64_t system);
// 哪个银河：不带 galaxy 就是玩家所在的，带就是 0 到 255，比游戏里说的“第几个”小 1
static std::string readGalaxy(char *sys, const Args &a, uint64_t &galaxy) {
    galaxy = H.system(sys) >> 32 & 0xFF;
    if (!a.count("galaxy")) return "";
    int n = -1;
    if (!num(a, "galaxy", n) || n < 0 || n > 255) return "没有这个银河系，编号要在 1 到 256 之间";
    galaxy = n;
    return "";
}
static std::string readRunes(uint64_t galaxy, const std::string &runes, uint64_t &code) {
    if (!gFarProblem.empty()) return "与当前游戏版本不兼容，按符文查星球已停用：" + gFarProblem;
    uint64_t v = 0;
    for (char c : runes) {
        if (!isxdigit(static_cast<unsigned char>(c))) return "符文地址不正确";
        v = v << 4 | (c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
    }
    if (runes.size() != 12) return "符文要正好 12 个";
    // 符文依次是星球 1 位、星系 3 位、星区 8 位；游戏编号在星系和星区之间多两位银河号。与传送门一样，0 号当作 1 号
    const uint64_t system = std::max<uint64_t>(1, v >> 32 & 0xFFF) << 40 | galaxy << 32 | (v & 0xFFFFFFFF);
    code = system | std::max<uint64_t>(1, v >> 44) << 52;
    return systemExists(system) ? "" : "这个地址上没有星系，请核对第 2 到第 12 个符文";
}
static std::string describePlanet(char *sys, uint64_t galaxy, const std::string &runes, FarPlanet &out) {
    static FarPlanet last;
    uint64_t code;
    std::string bad = readRunes(galaxy, runes, code);
    if (!bad.empty()) return bad;
    if (last.code == code) { out = last; return ""; }
    const int planet = code >> 52;
    static void *data = F.make().ptr;
    alignas(16) static char attributes[0x1000], about[0x1000];   // 实际用 0x770 和 0x170 字节；游戏自己也是反复使用同一份
    if (!data) return "没有取到星系资料";
    memset(attributes, 0, sizeof attributes);
    F.voxel(attributes);
    F.star(attributes + kStarAttributes);
    F.describe(&code, data, attributes);
    int planets = *reinterpret_cast<int *>(static_cast<char *>(data) + kPlanets);
    if (planets < 1 || planets > 8) return "星系资料不正常，已停止读取";
    if (planet > planets) return "这个星系只有 " + std::to_string(planets) + " 颗星球，第 1 个符文要在前 " + std::to_string(planets) + " 个里选（1 到 " + std::to_string(planets) + "）";
    F.planet(sys + kGenerator, about, static_cast<char *>(data) + kInputs + (planet - 1) * kInputSize, code, false);
    unsigned biome = *reinterpret_cast<unsigned *>(about + kFarBiome);
    if (biome > 16) return "星球资料不正常，已停止读取";
    out.code = code;
    out.name.assign(about, strnlen(about, 127));
    memcpy(out.kinds, about + kFarMinerals, 3 * sizeof(RawId));          // 2、4、8 三种矿物
    memcpy(out.kinds + 3, H.table() + biome * 32, 2 * sizeof(RawId));   // 16、32 两种气体，按生态查表
    last = out;
    return "";
}

// 不带 range 只给行星、位置和朝向；带 range 再列出范围内的热点。带 planet（12 个符文）时查那颗星球，以 at（纬度,经度）为中心
static std::string findHotspots(const Args &a) {
    if (!gHotProblem.empty()) return fail("与当前游戏版本不兼容，找热点已停用：" + gHotProblem);
    if (!playing()) return fail("还没有进入存档，或者正在加载");
    char *sys = *reinterpret_cast<char **>(G.simulation(G.app) + 0x258000 + kSystem);
    if (!sys) return fail("还没有进入存档");
    auto runes = a.find("planet");
    const bool away = runes != a.end();
    uint64_t code;
    V4 pos, look{}, right{};
    FarPlanet there{};
    if (away) {
        uint64_t galaxy;
        std::string bad = readGalaxy(sys, a, galaxy);
        if (bad.empty()) bad = describePlanet(sys, galaxy, runes->second, there);
        if (!bad.empty()) return fail(bad);
        code = there.code;
        auto at = a.find("at");
        double lat = 0, lon = 0;
        if (at != a.end() && (sscanf(at->second.c_str(), "%lf,%lf", &lat, &lon) != 2 || !(fabs(lat) <= 90) || !(fabs(lon) <= 360))) return fail("中心坐标不正确，纬度在 -90 到 90 之间，经度在 -180 到 180 之间");
        lat *= M_PI / 180, lon *= M_PI / 180;
        pos = V4{static_cast<float>(cos(lat) * sin(lon)), static_cast<float>(sin(lat)), static_cast<float>(cos(lat) * cos(lon)), 0} * 65536;
        pos[3] = 1;
    } else {
        int planet = *reinterpret_cast<int *>(sys + 0x518000 + kNearest), planets = *reinterpret_cast<int *>(sys + kPlanets);
        if (planet < 0 || planet >= planets || planets > 16) return fail("附近没有行星，降落或靠近后再查");
        code = (H.system(sys) & 0xFFFFFFFFFFFFFull) | static_cast<uint64_t>(planet + 1) << 52;
        void *eyes = H.cameras(G.app);
        Matrix m = H.camera(eyes);
        pos = m.pos + (m.offset - *reinterpret_cast<V4 *>(sys + static_cast<int64_t>(planet) * kPlanetSize + 0xD0000 + kPlanetPos));
        look = -m.at;
        pos[3] = 1;
        // 左右以屏幕为准：正前方偏“右”一点的位置，应该落在正前方的右边
        V4 ahead[2] = {m.pos + look * 100, m.offset}, aside[2] = {ahead[0] + m.right * 20, m.offset};
        right = H.screen(eyes, aside)[0] < H.screen(eyes, ahead)[0] ? -m.right : m.right;
    }
    float height = sqrtf(pos[0] * pos[0] + pos[1] * pos[1] + pos[2] * pos[2]);
    if (!(height > 1000 && height < 1e7f)) return fail("行星位置不正常，已停止读取");

    alignas(16) HotspotList list;
    list.cap = 16;
    list.size = 0;
    list.ptr = list.own;
    H.near(code, &pos, &list);
    if (!list.size || list.size > list.cap) return fail("这颗行星没有热点");
    const float r = list.ptr[0].planet, gap = *reinterpret_cast<float *>(H.table() + kSpacing);
    if (!(r > 1000 && r < 1e7f && gap > 100 && gap < 1e5f)) return fail("热点数据不正常，已停止读取");
    if (away) pos *= r / height, height = r;

    char b[320];
    snprintf(b, sizeof b, "{\"ok\":true,\"planet\":\"%014llX\",\"radius\":%.0f,\"pos\":[%.1f,%.1f,%.1f],\"look\":[%.4f,%.4f,%.4f],\"right\":[%.4f,%.4f,%.4f],\"kinds\":{", static_cast<unsigned long long>(code), r,
             pos[0], pos[1], pos[2], look[0], look[1], look[2], right[0], right[1], right[2]);
    std::string out = b;
    for (int t = 2, n = 0; t <= 32; t *= 2, n++) {
        RawId id = away ? there.kinds[n] : H.kind(1, t, code);
        out += (t > 2 ? ",\"" : "\"") + std::to_string(t) + "\":" + quote(id.s, 16);
    }
    out += "}";
    if (away) out += ",\"name\":" + quote(there.name);
    auto want = a.find("range");
    double range = want == a.end() ? 0 : atof(want->second.c_str());
    if (!(range > 0)) return out + "}";
    range = std::min<double>(range, kMostRange);

    // 只走玩家周围够得着的格子：先按纬度取几圈，再按每一圈与玩家的夹角取一段经度
    V4 axis = H.axis(code), me = H.polar(&axis, &pos);
    const double pi = M_PI, th = me[1], ph = me[2] < 0 ? me[2] + 2 * pi : me[2], reach = (range + 1.5 * gap) / r;
    const int rows = static_cast<int>(r * pi / gap + .5);
    out += ",\"list\":[";
    bool first = true;
    for (int i = std::max(0, static_cast<int>((th - reach) * rows / pi)); i <= std::min(rows, static_cast<int>((th + reach) * rows / pi) + 1); i++) {
        double t = i * pi / rows, s = sin(t) * sin(th), c = s > 1e-6 ? (cos(reach) - cos(t) * cos(th)) / s : -1;
        int count = static_cast<int>(r * sin(t) * 2 * pi / gap), low = count ? 1 : 0, high = std::max(1, count);
        int half = c <= -1 ? count + 1 : static_cast<int>((c >= 1 ? 0 : acos(c)) * count / (2 * pi)) + 2, from = static_cast<int>(ph * count / (2 * pi)) - half, steps = 2 * half + 1;
        if (steps >= high - low + 1) from = low, steps = high - low + 1;
        for (int k = 0; k < steps; k++) {
            int j = from + k;
            if (j < low) j += count;
            if (j > high) j -= count;
            list.size = 0;
            H.cell(code, r, i, j, &list);
            for (uint32_t n = 0; n < list.size && n < list.cap; n++) {
                const Hotspot &h = list.ptr[n];
                double cosine = (h.dir[0] * pos[0] + h.dir[1] * pos[1] + h.dir[2] * pos[2]) / height;
                if (acos(std::max(-1., std::min(1., cosine))) * r > range) continue;
                snprintf(b, sizeof b, "%s[%d,%d,%.0f,%.0f,%.0f,%.0f]", first ? "" : ",", h.type, h.grade, h.size, h.dir[0] * r, h.dir[1] * r, h.dir[2] * r);
                out += b;
                first = false;
            }
        }
    }
    return out + "]}";
}

// ---------------------------------------------------------------- 找行星：从起点由近到远，用游戏自己的生成步骤现算每颗行星
// 只跑筛选要用的几步，跳过很慢的地貌物件和动物；每一步的随机种子由行星种子单独推出，所以跳着跑结果也一样
struct Voxel { int16_t x, z, y; uint8_t valid; };
static struct {
    void (*voxel)(const Voxel *, void *);                    // 星区属性，含紫色星系的编号范围
    void (*star)(uint64_t, void *);                          // 恒星属性
    void (*blank)(void *);                                   // 行星资料的初始化
    void (*seed)(void *, void *, int);                       // 换成第几步的随机种子
    void (*basics)(void *, void *, int, const uint64_t *, bool);
    void (*weather)(void *, void *, int, uint64_t);
    void (*filter)(void *, void *, uint64_t);
    void (*minerals)(void *, void *, uint64_t);
    void (*relief)(void *, void *), (*ground)(void *, void *), (*colours)(void *, void *), (*sky)(void *, void *);
    void (*water)(void *, void *, bool);
    V4 (*waterColour)(void *, int);
    void *title;                                             // 起类型名的函数，只用来核对位置，不调用
} S;
static std::string gSeekProblem = "还没检查";   // 非空时只停用找行星
static const int kGeneratorSize = 0xC10, kPlanetData = 0x3AE0, kPurpleCount = 0x78, kPurpleStart = 0x7C, kStarColour = 0x6A0;
enum { pRainbow = 0x1E40, pFilter = 0x1E44, pStorm = 0x1E48, pSky = 0x1E34, pTerrainSeed = 0x2AE0, pRings = 0x2020, pSea = 0x3178, pSeed = 0x3220, pContinents = 0x32B4, pBiome = 0x32B8, pSub = 0x32BC,
       pClass = 0x32C0, pSize = 0x32C4, pStar = 0x32C8, pRelief = 0x32CC, pPrime = 0x32D0, pGuard = 0x34CC, pBuildings = 0x3528, pWater = 0x3518, pFoam = 0x351C, pIndex = 0x353C, gDice = 0xBA4, pAbandoned = 0x3ACF, pEmpty = 0x3AD0, pGas = 0x3AD1 };

static uint32_t strWord(int reg, int base, int at) { return 0xB9000000 | static_cast<uint32_t>(at / 4) << 10 | base << 5 | reg; }   // str w寄存器, [x基址, #位置]
static void checkSeek() {
    std::string lost;
    auto get = [&](auto &out, const char *name) {
        void *p = dlsym(RTLD_DEFAULT, name);
        if (!p) lost = "游戏里找不到生成行星的函数";
        out = reinterpret_cast<std::remove_reference_t<decltype(out)>>(p);
    };
    get(S.voxel, "_ZN27cGcGalaxyAttributeGenerator13ClassifyVoxelERK26cGcGalacticVoxelCoordinateR28cGcGalaxyVoxelAttributesData");
    get(S.star, "_ZN27cGcGalaxyAttributeGenerator18ClassifyStarSystemEmR27cGcGalaxyStarAttributesData");
    get(S.blank, "_ZN13cGcPlanetData11SetDefaultsEv");
    get(S.seed, "_ZN18cGcPlanetGenerator8ReseedToER13cGcPlanetData15eGenerationSeed");
    get(S.basics, "_ZN18cGcPlanetGenerator14GenerateBasicsER13cGcPlanetDataiRKmb");
    get(S.weather, "_ZN18cGcPlanetGenerator15GenerateWeatherER13cGcPlanetDataim");
    get(S.filter, "_ZN18cGcPlanetGenerator20GenerateScreenFilterER13cGcPlanetDatam");
    get(S.minerals, "_ZN18cGcPlanetGenerator18GenerateSubstancesER13cGcPlanetDatam");
    get(S.relief, "_ZN18cGcPlanetGenerator22GenerateTerrainSettingER13cGcPlanetData");
    get(S.ground, "_ZN18cGcPlanetGenerator15GenerateTerrainER13cGcPlanetData");
    get(S.colours, "_ZN18cGcPlanetGenerator22GenerateColourPalettesER13cGcPlanetData");
    get(S.sky, "_ZN18cGcPlanetGenerator11GenerateSkyER13cGcPlanetData");
    get(S.water, "_ZN18cGcPlanetGenerator13GenerateWaterER13cGcPlanetDatab");
    get(S.waterColour, "_ZN18cGcPlanetGenerator17DeriveWaterColourEi");
    get(S.title, "_ZN18cGcPlanetGenerator12GenerateInfoER13cGcPlanetData");
    gSeekProblem = !lost.empty() ? lost : gFarProblem;
    if (!gSeekProblem.empty() || getenv("NMS_LIVE_MOCK")) return;
    // 各步骤把结果写在行星资料的哪里。没有列出的位置，每次开始找时会拿游戏完整算出的结果核对
    auto need = [](const void *fn, int bytes, uint32_t v, const char *what) { if (!contains(fn, bytes / 4, v)) gSeekProblem = std::string("行星资料的位置对不上：") + what; };
    auto at = [](auto fn) { return reinterpret_cast<const void *>(fn); };
    need(at(S.basics), 0x4EC, strWord(8, 19, 0x3540), "基础");
    need(at(S.weather), 0x504, strWord(8, 20, pRainbow), "彩虹");
    need(at(S.weather), 0x504, strWord(10, 20, pStorm), "风暴");
    need(at(S.sky), 0x178, strWord(15, 1, pSky), "天空");
    need(at(S.sky), 0x178, 0xF9400000 | 0x518 / 8 << 10 | 8, "天空颜色表");
    need(at(S.water), 0x2D0, strWord(16, 19, pFoam), "浪花");
    need(at(S.seed), 0xD0, 0xB9400000 | pSeed / 4 << 10 | 1 << 5 | 10, "种子");
    need(at(S.seed), 0xD0, strWord(8, 0, gDice), "随机数");
    need(at(S.title), 0x808, 0x91000000 | gDice << 10 | 19 << 5 | 2, "类型名");
    need(at(S.voxel), 0x250, 0xFD000000 | kPurpleCount / 8 << 10 | 19 << 5, "紫色星系");
}

// 紫色星系在每个星区有单独一段编号，排在普通星系后面
static bool purpleRange(uint32_t voxel, int &from, int &to) {
    alignas(16) char about[0x400] = {};
    Voxel at{static_cast<int16_t>(static_cast<int32_t>(voxel << 20) >> 20), static_cast<int16_t>(static_cast<int32_t>(voxel << 8) >> 20), static_cast<int16_t>(static_cast<int8_t>(voxel >> 24)), 1};
    F.voxel(about);
    S.voxel(&at, about);
    int n = *reinterpret_cast<int *>(about + kPurpleCount);
    from = *reinterpret_cast<int *>(about + kPurpleStart), to = from + n;
    return n > 0 && from > 0 && to <= 0x1000;
}
static bool systemExists(uint64_t system) {   // system 是不带行星号的编号
    uint64_t fixed = 0;
    int from, to, n = system >> 40 & 0xFFF;
    if (F.valid(system | 1ull << 52, &fixed, true, true)) return true;
    return gSeekProblem.empty() && purpleRange(static_cast<uint32_t>(system), from, to) && n >= from && n < to;
}
// 星区里普通星系的最大编号。游戏遇到不存在的编号会改成“总数乘以一个 0 到 1 之间的随机数”，随机数由编号本身算出，
// 编号最高 8 位和行星号不影响别的判断，挑出让随机数最接近 1 的那一个，改正后的编号就正好是最后一个星系
static int lastSystem(uint64_t galaxy, uint32_t voxel) {
    const uint32_t k = 0x5A76F899, mix = voxel ^ (voxel >> 16 | voxel << 16), low = std::max(1u, voxel) * k;
    const uint32_t keep = 0xFFF00 | static_cast<uint32_t>(galaxy);            // 编号的高 32 位：星系号取最大的 FFF，再加银河号
    const uint32_t part = low + ((keep ^ mix) & 0xFFFFF);                     // 低 20 位是定死的，只能挑高 12 位
    const uint32_t high = ((0xFFF00000u - (part & 0xFFF00000u)) ^ (mix & 0xFFF00000u)) | keep;
    uint64_t fixed = 0;
    if (F.valid(static_cast<uint64_t>(high) << 32 | voxel, &fixed, true, true) || static_cast<uint32_t>(fixed) != voxel) return 0;
    return fixed >> 40 & 0xFFF;
}

// 颜色归类：按人眼感受的明暗、浓淡、色相划分，个别交界处的颜色单独列出
static int family(uint32_t rgb) {
    static const struct { uint32_t rgb; int family; } odd[] = {
        {0x98746E, 2}, {0xDECFC3, 2}, {0xFBA0AB, 9}, {0xCC4F27, 1}, {0x444831, 11}, {0x63382F, 2}, {0x635541, 2}, {0x6B443B, 2}, {0xAA7C30, 2}, {0xAD9284, 2}, {0x656D57, 4}, {0x96478D, 8},
        {0xA18A4B, 3}, {0xAF79A8, 9}, {0xC54E12, 1}, {0xC75C0F, 1}, {0xC93C00, 1}, {0xCC5725, 1}, {0xD24700, 1}, {0x5C3732, 2}, {0x676049, 2}, {0x695047, 2}, {0x769397, 6}, {0x809FA4, 6}};
    for (auto &o : odd) if (o.rgb == rgb) return o.family;
    double c[3];
    int most = 0;
    for (int i = 0; i < 3; i++) {
        int v = rgb >> (16 - 8 * i) & 255;
        most = std::max(most, v);
        c[i] = v / 255.;
        c[i] = c[i] <= .04045 ? c[i] / 12.92 : pow((c[i] + .055) / 1.055, 2.4);
    }
    if (most <= 16) return 10;
    double l = cbrt(.4122214708 * c[0] + .5363325363 * c[1] + .0514459929 * c[2]), m = cbrt(.2119034982 * c[0] + .6806995451 * c[1] + .1073969566 * c[2]), s = cbrt(.0883024619 * c[0] + .2817188376 * c[1] + .6299787005 * c[2]);
    double a = 1.9779984951 * l - 2.428592205 * m + .4505937099 * s, b = .0259040371 * l + .7827717662 * m - .808675766 * s, light = .2104542553 * l + .793617785 * m - .0040720468 * s;
    double hue = atan2(b, a) * 180 / M_PI;
    if (hue < 0) hue += 360;
    if (hypot(a, b) < .037) return 11;
    if (hue >= 331.55) return hue < 359.9 ? 9 : 0;
    if (hue < 35) return 0;
    if (hue < 78 && light >= .6) return 1;
    if (hue < 112.1) return hue < 70 || light < .655 ? (hue < 97.5 ? 2 : 4) : 3;
    return hue < 129.6 ? 4 : hue < 172.5 ? 5 : hue < 228 ? 6 : hue < 283 ? 7 : 8;
}
static uint32_t toRGB(const V4 &c, float scale = 1) {   // 直接用游戏里的原始数值，不做显示转换；上面的归类也是按原始数值定的
    uint32_t r = 0;
    for (int i = 0; i < 3; i++) r = r << 8 | static_cast<uint32_t>(lround(std::max(0.f, std::min(1.f, c[i] * scale)) * 255));
    return r;
}

using Wants = std::bitset<17 * 32>;
// LAND 是“生态 × 32 + 地貌编号”：同一个地貌编号在不同生态里是完全不同的东西，要连着生态一起选
enum Key { STAR, BIOME, LAND, SIZE, RELIEF, RING, STORM, WATER, GUARD, RAINBOW, FILTER, SKY, SEA, GRASS, LEAF, SAND, FOAM, TITLE, KEYS };
static const char *const kKeys[KEYS] = {"star", "biome", "land", "size", "relief", "ring", "storm", "water", "guard", "rainbow", "filter", "sky", "sea", "grass", "leaf", "sand", "foam", "title"};
struct Planet {
    uint64_t code;
    float light;             // 离起点大约多少光年
    std::string name;
    int v[KEYS];
    uint32_t rgb[5];         // 天空、水、草、叶、沙
    RawId kinds[5];
};
static const int kSeekStep = 100, kSeekMost = 1000, kSeekFar = 128, kSample = 20000;   // 找到多少颗就停：默认、最多；最远找多少个星区；拿多少颗估算条件有多苛刻
static const float kVoxelLight = 400;                // 一个星区约宽 400 光年
// 由近到远走遍星系。找行星和找拦截机各走各的，可以同时进行
struct Walk {
    uint64_t galaxy = 0;
    int x = 0, y = 0, z = 0, shell = 0, next = 0, last = -1, purple = 0, purpleEnd = 0;
    struct Spot { int16_t x, y, z; float far; };
    std::vector<Spot> ring;
    size_t at = 0;
    bool busy() const { return next <= last || purple < purpleEnd; }   // 当前星区还没走完
    bool ended() const { return !busy() && at >= ring.size() && shell >= kSeekFar; }
    float light() const { return (at && at <= ring.size() ? ring[at - 1].far : shell) * kVoxelLight; }
};
static struct : Walk {
    bool on = false, full = false;
    int id = 0;
    std::string problem, from;
    Wants want[KEYS];
    int titles[6] = {};      // 六种生态的遗迹星球各有几个类型名
    uint64_t systems = 0, planets = 0, polled = 0;
    int step = 0, limit = 0, checks = 0;
    std::vector<Planet> found;
    int sampled = 0, both[KEYS][KEYS] = {};   // 头一批行星逐项统计：同时符合第 i、j 个条件的有几颗，i 等于 j 时就是单看这一个
    bool wants(Key k, int v) const { return want[k].none() || (v >= 0 && v < static_cast<int>(want[k].size()) && want[k][v]); }
} gSeek;
alignas(16) static char gMaker[kGeneratorSize], gPlanet[0x8000];   // 行星生成器的副本：随机数状态各用各的，不影响游戏自己生成
template <class T> static T &peek(void *base, int at) { return *reinterpret_cast<T *>(static_cast<char *>(base) + at); }

// 遗迹星球（地貌编号 3）在游戏里显示的类型名，如“圣物盒”：每种生态有几个名字，游戏用第 21 步种子的第一个随机数等概率抽一个。
// 数值是“生态 × 16 + 第几个（从 0 数）”，别的星球为 -1
static int titleOf(char *g, char *d) {
    const int biome = peek<int>(d, pBiome), many = biome >= 0 && biome < 6 && peek<int>(d, pSub) == 3 ? gSeek.titles[biome] : 0;
    if (!many) return -1;
    S.seed(g, d, 21);
    const uint32_t dice = peek<uint32_t>(g, gDice) * 0x5A76F899u + peek<uint32_t>(g, gDice + 4);
    return biome * 16 + static_cast<int>(static_cast<uint64_t>(dice) * many >> 32);
}
static int titleCount(const char *kind) {   // 名字在文字表里从 1 开始连续编号；查不到时游戏原样返回传进去的编号
    int n = 0;
    for (char key[32]; n < 16; n++) {
        snprintf(key, sizeof key, "%s%d", kind, n + 1);
        if (G.translate(G.language, key, nullptr) == key) break;
    }
    return n;
}

// 把一颗行星的生成参数填进空白资料，之后各步骤才能接着算
static void loadPlanet(char *in) {
    static char blank[sizeof gPlanet];
    static bool ready = false;
    if (!ready) S.blank(blank), ready = true;
    char *d = gPlanet;
    memcpy(d, blank, kPlanetData);
    const uint64_t seed = peek<uint64_t>(in, 0x20);
    const bool seeded = peek<bool>(in, 0x28);
    peek<uint64_t>(d, pSeed) = peek<uint64_t>(d, pTerrainSeed) = seed;
    peek<bool>(d, pSeed + 8) = peek<bool>(d, pTerrainSeed + 8) = seeded;
    memcpy(d + pBiome, in + 0x30, 8);
    peek<int>(d, pClass) = peek<int>(in, 0x38);
    peek<int>(d, pSize) = peek<int>(in, 0x40);
    peek<int>(d, pStar) = peek<int>(in, 0x48);
    peek<int>(d, pIndex) = peek<int>(in, 0x3C);
    d[pPrime] = in[0x52], d[pRings] = in[0x4D], d[pContinents] = in[0x4C], d[pAbandoned] = in[0x4E], d[pEmpty] = in[0x4F], d[pGas] = in[0x50];
}
static int guardOf(char *in, uint64_t code) {   // 哨兵情况，3 是腐化
    loadPlanet(in);
    S.seed(gMaker, gPlanet, 0);
    S.basics(gMaker, gPlanet, peek<int>(in, 0x44), &code, false);
    return peek<int>(gPlanet, pGuard + 0x18 * 2);
}

// 算一颗行星，不符合条件就尽早放弃。full 为真时全部算完
static bool study(uint64_t code, char *in, Planet &p, bool full) {
    char *d = gPlanet, *g = gMaker;
    loadPlanet(in);
    auto pass = [&](Key k, int v) { p.v[k] = v; return full || gSeek.wants(k, v); };
    auto paint = [&](Key k, const V4 &c, float scale = 1) { p.rgb[k - SKY] = toRGB(c, scale); return pass(k, family(p.rgb[k - SKY])); };
    p.code = code;
    if (!pass(SIZE, peek<int>(d, pSize)) || !pass(RING, d[pRings] != 0)) return false;
    S.seed(g, d, 0);
    S.basics(g, d, peek<int>(in, 0x44), &code, false);
    if (!pass(BIOME, peek<int>(d, pBiome)) || !pass(LAND, peek<int>(d, pBiome) * 32 + peek<int>(d, pSub)) || !pass(GUARD, peek<int>(d, pGuard + 0x18 * 2))) return false;
    if (!pass(TITLE, titleOf(g, d))) return false;
    S.seed(g, d, 12);
    S.weather(g, d, peek<int>(in, 0x44), code);
    S.filter(g, d, code);
    if (!pass(STORM, peek<int>(d, pStorm)) || !pass(RAINBOW, peek<int>(d, pRainbow)) || !pass(FILTER, peek<int>(d, pFilter))) return false;
    S.seed(g, d, 13);
    S.sky(g, d);
    const int biome = peek<int>(d, pSub) == 26 ? 13 : peek<int>(d, pSub) == 25 ? 12 : peek<int>(d, pBiome), tint = peek<int>(d, pSky);
    char *table = peek<char *>(g, 0x518), *row = table + biome * 16;
    if (peek<int>(row, 8) <= 0) row = table + 0x120;
    if (biome < 0 || biome > 17 || tint < 0 || tint >= peek<int>(row, 8)) return gSeek.problem = "天空颜色表对不上", false;
    if (!paint(SKY, peek<V4>(peek<char *>(row, 0), tint * 0xE0 + 0x70))) return false;
    S.seed(g, d, 2);
    S.colours(g, d);
    if (!paint(GRASS, peek<V4>(d, 0)) || !paint(LEAF, peek<V4>(d, 0x70 * 2)) || !paint(SAND, peek<V4>(d, 0x70 * 7))) return false;
    S.seed(g, d, 19);
    S.minerals(g, d, code);
    S.seed(g, d, 4);
    S.relief(g, d);
    S.ground(g, d);
    if (!pass(RELIEF, peek<int>(d, pRelief)) || !pass(WATER, peek<float>(d, pSea) > 0)) return false;
    S.seed(g, d, 17);
    S.water(g, d, false);
    const V4 sea = S.waterColour(g, peek<int>(d, pWater));   // 原始水色很暗，按比例提亮到最亮的分量为 0.8 再归类
    const float most = std::max(sea[0], std::max(sea[1], sea[2]));
    if (!paint(SEA, sea, most > 0 ? .8f / most : 1) || !pass(FOAM, p.v[WATER] ? peek<int>(d, pFoam) : 0)) return false;
    return p.v[WATER] || full || (gSeek.want[SEA].none() && gSeek.want[FOAM].none());   // 没有水的行星不算有水色和浪花
}
// 与游戏完整算出的结果核对，顺便取名字和产物
static bool confirm(char *sys, char *in, Planet &p) {
    alignas(16) static char about[0x1000];
    memset(about, 0, 0x100);
    F.planet(sys + kGenerator, about, in, p.code, false);
    p.name.assign(about, strnlen(about, 127));
    memcpy(p.kinds, about + kFarMinerals, 3 * sizeof(RawId));
    if (p.v[BIOME] >= 0 && p.v[BIOME] <= 16) memcpy(p.kinds + 3, H.table() + p.v[BIOME] * 32, 2 * sizeof(RawId));
    const int v[][2] = {{p.v[BIOME], peek<int>(about, 0x80)}, {p.v[LAND], peek<int>(about, 0x80) * 32 + peek<int>(about, 0x84)}, {p.v[STORM], peek<int>(about, 0x168)}, {p.v[WATER], peek<uint8_t>(about, 0x120)}, {p.v[RELIEF], peek<int>(about, 0x134)}};
    for (auto &e : v)
        if (e[0] != e[1]) return gSeek.problem = "算出的行星与游戏的结果对不上（第 " + std::to_string(&e - v + 1) + " 项），已停止", false;
    return true;
}
// 头一批行星把每个条件都算一遍，好知道哪个条件最苛刻、哪两个从不同时出现
static bool tally(const Planet &p) {
    bool all = true, in[KEYS];
    for (int k = 0; k < KEYS; k++) {
        in[k] = gSeek.want[k].any() && gSeek.wants(static_cast<Key>(k), p.v[k]) && (p.v[WATER] || (k != SEA && k != FOAM));
        all &= in[k] || gSeek.want[k].none();
    }
    for (int i = 0; i < KEYS; i++) for (int j = i; in[i] && j < KEYS; j++) gSeek.both[i][j] += in[j];
    gSeek.sampled++;
    return all;
}
alignas(16) static char gAttributes[0x1000];
// 由编号生成星系资料。没成功返回空，并说明原因
static char *describe(uint64_t system, std::string &problem) {
    static void *data = F.make().ptr;
    if (!data) return problem = "没有取到星系资料", nullptr;
    memset(gAttributes, 0, sizeof gAttributes);
    F.voxel(gAttributes);
    F.star(gAttributes + kStarAttributes);
    const uint64_t code = system | 1ull << 52;
    F.describe(&code, data, gAttributes);
    const int planets = peek<int>(data, kPlanets), star = peek<int>(gAttributes, kStarAttributes + kStarColour);
    if (planets < 0 || planets > 8 || star < 0 || star > 4) return problem = "星系资料不正常，已停止", nullptr;
    return static_cast<char *>(data);
}
static void studySystem(char *sys, uint64_t system, float light) {
    if (gSeek.want[STAR].any()) {   // 先看恒星颜色，不对就不用往下算
        F.star(gAttributes + kStarAttributes);
        S.star(system, gAttributes + kStarAttributes);
        if (!gSeek.wants(STAR, peek<int>(gAttributes, kStarAttributes + kStarColour))) return;
    }
    char *data = describe(system, gSeek.problem);
    if (!data) return;
    const int planets = peek<int>(data, kPlanets), star = peek<int>(gAttributes, kStarAttributes + kStarColour);
    gSeek.systems++;
    for (int i = 0; i < planets && gSeek.problem.empty(); i++) {
        Planet p{};
        char *in = data + kInputs + i * kInputSize;
        const uint64_t me = system | static_cast<uint64_t>(i + 1) << 52;
        p.light = light, p.v[STAR] = star;
        gSeek.planets++;
        if (gSeek.checks < 12) {   // 每次开始找，先拿头几颗核对
            Planet q = p;
            study(me, in, q, true);
            if (!gSeek.problem.empty() || !confirm(sys, in, q)) return;
            gSeek.checks++;
        }
        const bool sample = gSeek.sampled < kSample;
        if (study(me, in, p, sample) && (!sample || tally(p)) && confirm(sys, in, p)) gSeek.found.push_back(p);
    }
}
static void nextShell(Walk &s) {   // 到起点距离取整后相同的星区为一圈，圈内再从近到远
    s.ring.clear(), s.at = 0;
    const int r = s.shell, inner = r ? r * r - r + 1 : 0, outer = r * r + r;   // 距离在 r 前后半格以内，平方后都是整数
    for (int x = -r; x <= r; x++)
        for (int y = -std::min(r, 254); y <= std::min(r, 254); y++) {
            const int flat = x * x + y * y;
            if (flat > outer || abs(s.x + x) > 2047 || abs(s.y + y) > 127) continue;
            for (int z = flat >= inner ? 0 : static_cast<int>(ceil(sqrt(inner - flat))); z * z + flat <= outer; z++)
                for (int side = z ? -1 : 1; side <= 1; side += 2)
                    if (abs(s.z + side * z) <= 2047) s.ring.push_back({static_cast<int16_t>(s.x + x), static_cast<int16_t>(s.y + y), static_cast<int16_t>(s.z + side * z), sqrtf(flat + z * z)});
        }
    std::sort(s.ring.begin(), s.ring.end(), [](auto &a, auto &b) { return a.far < b.far; });
}
static uint32_t voxelOf(int x, int y, int z) { return (x & 0xFFF) | (z & 0xFFF) << 12 | static_cast<uint32_t>(y & 0xFF) << 24; }
static uint64_t micros() { return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static const char *seekWait(uint64_t polled) {   // 需要先歇着的原因
    return !playing() ? "不在游戏画面里（星图、菜单或加载中），先暂停" : micros() - polled > 90000000 ? "面板已关闭" : "";
}
static void walkFrom(Walk &s, uint64_t code) {
    const uint32_t voxel = static_cast<uint32_t>(code);
    s.galaxy = code >> 32 & 0xFF;
    s.x = static_cast<int32_t>(voxel << 20) >> 20, s.z = static_cast<int32_t>(voxel << 8) >> 20, s.y = static_cast<int8_t>(voxel >> 24);
    nextShell(s);
}
// 走一步。遇到星系返回 1 并给出编号和距离；只是换了星区返回 0；走完返回 -1
static int walkOn(Walk &s, bool plain, bool purple, uint64_t &system, float &light) {
    if (s.busy()) {
        const int n = s.next <= s.last ? s.next++ : s.purple++;
        const auto &v = s.ring[s.at - 1];
        system = static_cast<uint64_t>(n) << 40 | s.galaxy << 32 | voxelOf(v.x, v.y, v.z), light = v.far * kVoxelLight;
        return 1;
    }
    if (s.at < s.ring.size()) {
        const auto &v = s.ring[s.at++];
        const uint32_t voxel = voxelOf(v.x, v.y, v.z);
        s.next = 1, s.last = plain ? lastSystem(s.galaxy, voxel) : 0;
        if (!purple || !purpleRange(voxel, s.purple, s.purpleEnd)) s.purple = s.purpleEnd = 0;
        return 0;
    }
    if (s.shell >= kSeekFar) return -1;
    s.shell++, nextShell(s);
    return 0;
}
// 起点：不带 from 就是当前星系，带就是 12 个符文，可以另带 galaxy 说明是哪个银河。返回错误说明，空表示没问题
static std::string seekStart(char *sys, const Args &a, uint64_t &code, std::string &from) {
    code = H.system(sys);
    auto runes = a.find("from");
    if (runes != a.end()) {
        uint64_t galaxy;
        std::string bad = readGalaxy(sys, a, galaxy);
        if (bad.empty()) bad = readRunes(galaxy, runes->second, code);
        if (!bad.empty()) return bad;
    }
    const uint32_t voxel = static_cast<uint32_t>(code);
    const int last = lastSystem(code >> 32 & 0xFF, voxel);
    uint64_t base = code & 0xFFFFFFFFFFull, fixed;
    if (last < 1 || !F.valid(base | static_cast<uint64_t>(last) << 40 | 1ull << 52, &fixed, true, true) || F.valid(base | static_cast<uint64_t>(last + 1) << 40 | 1ull << 52, &fixed, true, true)) return "起点星区的星系数量对不上，已停止";
    char b[16];
    snprintf(b, sizeof b, "%012llX", static_cast<unsigned long long>((code >> 52 & 0xF ? code >> 52 & 0xF : 1) << 44 | (code >> 40 & 0xFFF) << 32 | voxel));
    from = b;
    return "";
}
static uint64_t seekTime();   // 每帧最多用多少微秒
// 所有银河的名字，按游戏现在的语言；游戏里取不到名字时只回编号，面板照样能选
static std::string listGalaxies() {
    static auto *name = reinterpret_cast<void (*)(int, bool, char *, char *)>(dlsym(RTLD_DEFAULT, "_ZN14cGcGalaxyMapUI18GenerateGalaxyNameEibR14cTkFixedStringILi127EcES2_"));
    if (!playing()) return fail("还没有进入存档，或者正在加载");
    char *sys = *reinterpret_cast<char **>(G.simulation(G.app) + 0x258000 + kSystem);
    if (!sys) return fail("还没有进入存档");
    std::string out = "{\"ok\":true,\"here\":" + std::to_string(H.system(sys) >> 32 & 0xFF) + ",\"list\":[";
    for (int i = 0; i < 256 && name; i++) {
        char full[256] = {}, local[256] = {};                // 前一个是原名，后一个是游戏给当前语言的读法
        name(i, false, full, local);
        out += (i ? ",[" : "[") + quote(full, 127) + "," + quote(local, 127) + "]";
    }
    return out + "]}";
}
static void seekFrame() {   // 每帧执行，最多占用几毫秒
    auto &s = gSeek;
    if (!s.on || *seekWait(s.polled)) return;
    char *sys = *reinterpret_cast<char **>(G.simulation(G.app) + 0x258000 + kSystem);
    if (!sys) return;
    memcpy(gMaker, sys + kGenerator, sizeof gMaker);
    Wants usual = s.want[STAR];
    usual.reset(4);
    const bool plain = s.want[STAR].none() || usual.any(), purple = s.wants(STAR, 4);
    for (uint64_t begin = micros(); s.on && micros() - begin < seekTime();) {
        uint64_t system;
        float light;
        const int got = walkOn(s, plain, purple, system, light);
        if (got > 0) studySystem(sys, system, light);
        else if (got < 0) s.on = false;
        if (static_cast<int>(s.found.size()) >= s.limit) s.on = false, s.full = true;
        if (!s.problem.empty()) { s.on = false; say("找行星停止：%s", s.problem.c_str()); }
    }
}
static std::string seekState(const Args &a) {
    auto &s = gSeek;
    s.polled = micros();
    if (!gSeekProblem.empty()) return fail("与当前游戏版本不兼容，找行星已停用：" + gSeekProblem);
    auto since = a.find("since"), id = a.find("id");
    size_t from = since != a.end() && id != a.end() && atoi(id->second.c_str()) == s.id ? std::max(0, atoi(since->second.c_str())) : 0;
    char b[256];
    snprintf(b, sizeof b, "{\"ok\":true,\"id\":%d,\"on\":%s,\"full\":%s,\"systems\":%llu,\"planets\":%llu,\"light\":%.0f,\"total\":%zu,\"galaxy\":%d,\"wait\":", s.id, s.on ? "true" : "false", s.full ? "true" : "false",
             static_cast<unsigned long long>(s.systems), static_cast<unsigned long long>(s.planets), s.light(), s.found.size(), static_cast<int>(s.galaxy));
    std::string out = b + quote(s.on ? seekWait(s.polled) : "") + ",\"problem\":" + quote(s.problem) + ",\"from\":" + quote(s.from) + ",\"sample\":" + std::to_string(s.sampled) + ",\"fit\":{";
    std::string clash;
    bool some = false;
    for (int k = 0; k < KEYS; k++) {
        if (s.want[k].none()) continue;
        out += (some ? ",\"" : "\"") + std::string(kKeys[k]) + "\":" + std::to_string(s.both[k][k]), some = true;
        for (int j = k + 1; j < KEYS; j++)   // 互不相干的话本该同时出现十次以上，却一次都没有
            if (!s.both[k][j] && static_cast<double>(s.both[k][k]) * s.both[j][j] >= 10. * s.sampled && s.sampled) clash += (clash.empty() ? "[\"" : ",[\"") + std::string(kKeys[k]) + "\",\"" + kKeys[j] + "\"]";
    }
    out += "},\"clash\":[" + clash + "],\"list\":[";
    for (size_t i = from; i < s.found.size() && i < from + 200; i++) {
        const Planet &p = s.found[i];
        snprintf(b, sizeof b, "%s[\"%014llX\",%.0f,", i > from ? "," : "", static_cast<unsigned long long>(p.code), p.light);
        out += b + quote(p.name) + ",[";
        for (int k = 0; k < KEYS; k++) out += (k ? "," : "") + std::to_string(p.v[k]);
        out += "],[";
        for (int k = 0; k < 5; k++) out += (k ? "," : "") + std::to_string(p.rgb[k]);
        out += "],[";
        for (int k = 0; k < 5; k++) out += (k ? "," : "") + quote(p.kinds[k].s, 16);
        out += "]]";
    }
    return out + "]}";
}
static std::string seekSet(const Args &a) {
    auto &s = gSeek;
    if (!gSeekProblem.empty()) return fail("与当前游戏版本不兼容，找行星已停用：" + gSeekProblem);
    if (a.count("stop")) { s.on = false; return seekState(a); }
    if (!playing()) return fail("还没有进入存档，或者正在加载");
    auto enough = a.find("enough");
    const int step = enough == a.end() ? s.id && a.count("more") ? s.step : kSeekStep : atoi(enough->second.c_str());
    if (step < 1 || step > kSeekMost) return fail("找到几颗就停：请填 1 到 1000");
    if (a.count("more")) {
        if (!s.id || !s.problem.empty()) return fail("还没有开始找");
        s.step = step, s.limit = static_cast<int>(s.found.size()) + step;
        s.full = false, s.on = true;
        return seekState(a);
    }
    char *sys = *reinterpret_cast<char **>(G.simulation(G.app) + 0x258000 + kSystem);
    if (!sys) return fail("还没有进入存档");
    Wants want[KEYS];
    for (int k = 0; k < KEYS; k++) {
        auto one = a.find(kKeys[k]);
        if (one == a.end()) continue;
        for (const char *c = one->second.c_str(); *c;) {
            char *end;
            long v = strtol(c, &end, 10);
            if (end == c || v < 0 || v >= (k == LAND ? static_cast<long>(want[k].size()) : 128) || (*end && *end != ',')) return fail("筛选条件不正确");
            want[k].set(v);
            c = *end ? end + 1 : end;
        }
    }
    uint64_t code;
    std::string from, bad = seekStart(sys, a, code, from);
    if (!bad.empty()) return fail(bad);
    const int id = s.id;
    s = {};
    s.id = id;
    std::copy(want, want + KEYS, s.want);
    static const char *const kinds[6] = {"RUINEDLUSH", "RUINEDTOX", "RUINEDHOT", "RUINEDRAD", "RUINEDCOLD", "RUINEDDUST"};
    for (int k = 0; k < 6; k++) s.titles[k] = titleCount(kinds[k]);
    s.id++, s.on = true, s.step = s.limit = step, s.from = from;
    walkFrom(s, code);
    return seekState(a);
}

// ---------------------------------------------------------------- 找拦截机：坠毁的哨兵飞船
// 游戏给每个星系定一个外观种子，这个星系里坠毁的拦截机都长一个样；只有哨兵腐化的行星上才有，
// 而且那里得有这类坠毁点：无人星系，死寂、怪异、水世界和气态巨行星都没有（游戏的建筑表里密度为 0，种族为“无”时整类跳过）。
// 种子出自星系那串随机数：生成小行星时按星系编号从头开始，之后每一步用掉几个是固定的，
// 只有“行星附近的定位点”一步随行星多少、远近而变，所以这一步交给游戏自己算，其余的直接跳过
static struct {
    void (*locators)(void *, void *);
    void *make, *rocks, *race;                               // 完整生成、小行星、种族：只用来核对位置，不调用
} W;
static std::string gWreckProblem = "还没检查";   // 非空时只停用找拦截机
static const int kStars = 0x523740, kStarsSize = 0x6D0;      // 星系生成器
enum { gSpots = 0x500, gSpotCount = 0x504, gStarDice = 0x510, gBallCount = 0x6B4, gBalls = 0x6B8, dPlaces = 0x20C0, dExtra = 0x2548, dSeed = 0x2480, dSeeded = 0x2488, dWreck = 0x2490, dWrecked = 0x2498, dRace = 0x2534 };
static const int kNoRace = 7;                                // 无人星系
static const int kDiceBefore = 6 + 4;                        // 空间站、天空
static const int kDiceAfter = 3 + 2 * (21 + 21);             // 商船间隔；21 艘来往飞船和 21 艘固定飞船，每艘两个

static void checkWreck() {
    std::string lost;
    auto get = [&](auto &out, const char *name) {
        void *p = dlsym(RTLD_DEFAULT, name);
        if (!p) lost = "游戏里找不到生成星系的函数";
        out = reinterpret_cast<std::remove_reference_t<decltype(out)>>(p);
    };
    get(W.locators, "_ZN23cGcSolarSystemGenerator16GenerateLocatorsERNS_14GenerationDataE");
    get(W.make, "_ZN23cGcSolarSystemGenerator8GenerateERK7cTkSeedRK28cGcGalaxyAttributesAtAddressRNS_14GenerationDataE");
    get(W.rocks, "_ZN23cGcSolarSystemGenerator15GenerateInfomapERNS_14GenerationDataE");
    get(W.race, "_ZN18cGcPlanetGenerator19GenerateInhabitantsER13cGcPlanetData");
    gWreckProblem = !lost.empty() ? lost : gSeekProblem;
    if (!gWreckProblem.empty() || getenv("NMS_LIVE_MOCK")) return;
    auto need = [](const void *fn, int bytes, uint32_t v, const char *what) { if (!contains(fn, bytes / 4, v)) gWreckProblem = std::string("星系资料的位置对不上：") + what; };
    need(reinterpret_cast<void *>(F.describe), 0xC4, 0x91400000 | (kStars >> 12) << 10 | 8 << 5 | 8, "生成器");
    need(reinterpret_cast<void *>(F.describe), 0xC4, 0x91000000 | (kStars & 0xFFF) << 10 | 8 << 5, "生成器");
    need(reinterpret_cast<void *>(W.locators), 0xBF8, 0xB9400000 | gSpotCount / 4 << 10 | 20 << 5 | 1, "定位点");
    need(reinterpret_cast<void *>(W.locators), 0xBF8, 0xF9000000 | gStarDice / 8 << 10 | 20 << 5 | 8, "随机数");
    need(reinterpret_cast<void *>(W.locators), 0xBF8, 0xB9400000 | kPlanets / 4 << 10 | 8 << 5 | 9, "定位点的行星数");
    need(reinterpret_cast<void *>(W.locators), 0xBF8, 0xB9400000 | gBallCount / 4 << 10 | 20 << 5 | 9, "避让范围");
    need(reinterpret_cast<void *>(W.locators), 0xBF8, 0xF9400000 | gBalls / 8 << 10 | 20 << 5 | 8, "避让范围");
    need(W.make, 0x1500, 0xB9400000 | dExtra / 4 << 10 | 8 << 5 | 10, "附加行星数");
    need(W.rocks, 0x44, strWord(9, 0, gStarDice), "随机数的起点");
    need(W.make, 0x1500, 0xF9000000 | dWreck / 8 << 10 | 9 << 5 | 8, "外观种子");
    need(W.race, 0xAC, 0xB9400000 | dRace / 4 << 10 | 8 << 5 | 8, "种族");
    need(reinterpret_cast<void *>(S.basics), 0x4EC, strWord(28, 19, pBuildings), "建筑密度");
}

// 要紧接在 describe 之后调用。它是游戏的简化版生成，和完整生成有两处不同，这里补成完整生成走到这一步时的样子：
// 行星数已经加上了附加行星，而定位点只按原有的算；避让行星的范围没有填，生成器里留着的是玩家所在星系的
static const float kBall[5] = {195072, 147456, 96768, 23040, 784896};   // 各种大小的行星要避让的半径，是行星半径的一倍半
static Dice afterSpots(char *sys, char *data) {
    alignas(16) static char stars[kStarsSize];
    static char spots[16];                                   // 定位点列表是自己的，反复使用，不碰游戏那份
    memcpy(stars, sys + kStars, sizeof stars);
    memcpy(stars + gSpots, spots, sizeof spots);
    peek<int>(stars, gSpotCount) = 0;
    Dice d(peek<uint64_t>(data, dSeed));
    d.skip(kDiceBefore);
    peek<uint32_t>(stars, gStarDice) = d.value, peek<uint32_t>(stars, gStarDice + 4) = d.carry;
    alignas(16) static struct { float at[4], size, gap[3]; } balls[8];
    const int planets = peek<int>(data, kPlanets), extra = std::clamp(peek<int>(data, dExtra), 0, planets);
    for (int i = 0; i < planets; i++) memcpy(balls[i].at, data + dPlaces + i * 16, 16), balls[i].size = kBall[std::clamp(peek<int>(data, kInputs + i * kInputSize + 0x40), 0, 4)];
    peek<int>(stars, gBallCount) = planets, peek<void *>(stars, gBalls) = balls;
    void *job[3] = {nullptr, data, nullptr};
    peek<int>(data, kPlanets) = planets - extra;
    W.locators(stars, job);
    peek<int>(data, kPlanets) = planets;
    memcpy(spots, stars + gSpots, sizeof spots);
    return {peek<uint32_t>(stars, gStarDice), peek<uint32_t>(stars, gStarDice + 4)};
}

struct Wreck { uint64_t system, seed; float light; int star, planets; };   // planets 每一位对应一颗有坠毁拦截机的行星
static const size_t kWreckAhead = 1000;   // 面板没取走的超过多少艘就先等等，免得找过头
// 找多少艘都不停。最早的、面板早就取走的只留这么多（约 240 兆内存），再多就从头丢；只影响之后刷新面板时能重新取到多少
static size_t wreckKeep() { static const size_t n = getenv("NMS_LIVE_MOCK") && getenv("NMS_LIVE_KEEP") ? atoi(getenv("NMS_LIVE_KEEP")) : 10000000; return n; }
static struct : Walk {
    bool on = false;
    int id = 0;
    std::string problem, from;
    Wants star;
    uint64_t systems = 0, polled = 0;
    size_t taken = 0, dropped = 0;                           // 面板取走了多少；最早的丢掉了多少
    std::deque<Wreck> found;
    bool resumed = false;                                    // 是不是接着上次的进度找的
    bool quick = false, over = false;                        // 快速搜索：先算样子再让游戏核对；over 是已经走完
    uint64_t zones = 0;                                      // 快速搜索时算过多少个星区
    float far = 0;                                           // 快速搜索时搜到多远
    bool card = false;                                       // 用 GPU 搜索：不按远近，一个银河一个银河地扫
    int step = 0, steps = 0, galaxies = 1;                   // GPU 搜索到第几步、一共几步。先逐个银河找紫色星系，再逐个银河找别的颜色
    uint64_t row = 0;                                        // 这一步算到第几个星区，一个银河的编号共 2 的 32 次方个
    double rate = 0;                                         // 显卡每秒算多少个可能
    bool full = false;                                       // 显卡满速，否则留一半给游戏
    std::string look, paint;                                 // 交给显卡程序的筛法
    size_t total() const { return dropped + found.size(); }
} gWreck;

static uint64_t seekTime() { return gSeek.on && gWreck.on ? 3000 : 6000; }

// 快速搜索：几个线程由近到远直接从星系编号算外观，只留样子对的，按先后排好，等游戏线程来取、逐个核对。
// 紫色星系的步数固定，一步就算出来；普通星系的步数因行星位置而变，算不出是哪一个，就把可能的步数全试一遍，有一个合条件就交给游戏核对，所以不会漏。
// 线程是固定的几个，开了就一直留着，原因见 serve
struct Sweep {
    struct Hit { uint64_t system, seed; float light; };
    struct Piece {
        bool ready = false, taken = false, done = false;     // 星系数量问过游戏了；有线程在算；算完了
        int turn = 0, shell = 0;
        size_t at = 0;
        float light = 0;
        uint64_t galaxy = 0;
        std::vector<Walk::Spot> spots;
        std::vector<int> last;                               // 每个星区最大的普通星系号
        std::shared_ptr<const Filter> looks;
        std::vector<Hit> hits;
    };
    std::mutex lock;
    std::condition_variable wake;
    std::deque<std::shared_ptr<Piece>> pieces;               // 按由近到远排，最前面的先取
    std::shared_ptr<const Filter> looks;
    Walk walk;
    size_t waiting = 0;                                      // 算好了还没取走的有多少艘
    int turn = 0;
    bool on = false, ended = false, started = false, plain = false, purple = false;
    std::shared_ptr<Piece> now;                              // 正在核对的一份和核对到第几艘，只有游戏线程用
    size_t next = 0;

    std::shared_ptr<Piece> free() { for (auto &p : pieces) if (p->ready && !p->taken) return p; return nullptr; }
    bool room() const { return !ended && pieces.size() < (plain ? 128 : 1024) && (waiting < 20000 || pieces.empty()); }
    void cut() {                                             // 从走法里切下一份
        if (walk.at >= walk.ring.size()) {
            if (walk.shell >= kSeekFar) { ended = true; return; }
            walk.shell++, nextShell(walk);
            return;
        }
        auto p = std::make_shared<Piece>();
        const size_t to = std::min<size_t>(walk.at + (plain ? 1 : 64), walk.ring.size());
        p->spots.assign(walk.ring.begin() + walk.at, walk.ring.begin() + to);
        p->turn = turn, p->shell = walk.shell, p->at = walk.at = to, p->light = p->spots.back().far * kVoxelLight, p->galaxy = walk.galaxy, p->looks = looks;
        p->ready = !plain, p->last.assign(p->spots.size(), 0);
        pieces.push_back(p);
    }
    static void study(const Piece &p, bool purple, const Guess &guess, std::vector<Hit> &hits) {
        for (size_t i = 0; i < p.spots.size(); i++) {
            const auto &v = p.spots[i];
            const uint64_t voxel = p.galaxy << 32 | voxelOf(v.x, v.y, v.z);
            auto check = [&](uint64_t n) {
                const uint64_t system = n << 40 | voxel;
                guess.each(system, *p.looks, [&](uint64_t seed) { hits.push_back({system, seed, v.far * kVoxelLight}); });
            };
            for (uint64_t n = 1; n <= static_cast<uint64_t>(p.last[i]); n++) check(n);
            if (purple) for (uint64_t n = Guess::kPurple; n < Guess::kPurpleEnd; n++) check(n);
        }
    }
    void work() {
        pthread_setname_np("nms-live-sweep");
        pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0); // 让着游戏
        const Guess guess;
        std::unique_lock<std::mutex> l(lock);
        for (;;) {
            wake.wait(l, [&] { return on && (free() || room()); });
            auto p = free();
            if (!p) { cut(); continue; }
            p->taken = true;
            const bool violet = purple;
            l.unlock();
            std::vector<Hit> hits;
            study(*p, violet, guess, hits);
            l.lock();
            p->hits = std::move(hits), p->done = true;
            if (p->turn == turn) waiting += p->hits.size();
        }
    }
    void start(const Walk &from, std::shared_ptr<const Filter> with, bool usual, bool violet) {
        std::lock_guard<std::mutex> l(lock);
        turn++, pieces.clear(), waiting = 0, walk = from, looks = std::move(with), plain = usual, purple = violet, ended = false, on = true, now = nullptr, next = 0;
        if (!started) for (int n = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 4, 1, 4); n > 0; n--) std::thread([this] { work(); }).detach();
        started = true;
        wake.notify_all();
    }
    void go(bool yes) { std::lock_guard<std::mutex> l(lock); on = yes; wake.notify_all(); }
    // 取下一份来核对，顺便替后面的问游戏每个星区有几个普通星系。没有算好的就返回假；全部走完时 all 为真。拿不到锁就等下一帧，不让游戏停下来等
    bool take(bool &all) {
        std::unique_lock<std::mutex> l(lock, std::try_to_lock);
        if (!l) return false;
        bool more = false;
        int asked = 0;
        for (auto &p : pieces) {
            if (p->ready) continue;
            if (asked++ >= 16) break;
            for (size_t i = 0; i < p->spots.size(); i++) p->last[i] = lastSystem(p->galaxy, voxelOf(p->spots[i].x, p->spots[i].y, p->spots[i].z));
            p->ready = more = true;
        }
        const bool got = !pieces.empty() && pieces.front()->done;
        if (got) now = pieces.front(), next = 0, pieces.pop_front(), waiting -= now->hits.size();
        else all = ended && pieces.empty();
        if (got || more) wake.notify_all();
        return got;
    }
};
static Sweep &gSweep = *new Sweep;   // 故意不释放：游戏退出时线程可能还在用

// 用 GPU 搜索：算的活交给单独的程序 build/nmsgpu（见 src/gpu.mm），这里只管开关它、收它挑出来的星系。
// 不放在游戏进程里算，是为了不占游戏内存池的线程座位（见 serve），显卡程序出错也不会连累游戏。只有游戏线程用，读管道从不等待
struct Card {
    pid_t pid = 0;
    int in = -1, out = -1;                                   // 往它的输入写，从它的输出读
    bool held = false;
    std::string text;
    size_t at = 0;
    std::vector<pid_t> gone;                                 // 已经叫停、等着收尾的
    void stop() {
        if (in >= 0) close(in);
        if (out >= 0) close(out);
        if (pid) kill(pid, SIGKILL), gone.push_back(pid);
        pid = 0, in = out = -1, held = false, text.clear(), at = 0;
    }
    void tidy() { gone.erase(std::remove_if(gone.begin(), gone.end(), [](pid_t p) { return waitpid(p, nullptr, WNOHANG) != 0; }), gone.end()); }
    bool start(const std::vector<std::string> &args) {
        stop();
        const std::string path = std::string(getenv("NMS_LIVE_ROOT") ?: ".") + "/build/nmsgpu", home = std::string("HOME=") + (getenv("HOME") ?: "/");
        int to[2], from[2];
        if (pipe(to)) return false;
        if (pipe(from)) { close(to[0]), close(to[1]); return false; }
        std::vector<char *> argv{const_cast<char *>(path.c_str())};
        for (auto &a : args) argv.push_back(const_cast<char *>(a.c_str()));
        argv.push_back(nullptr);
        char *env[] = {const_cast<char *>(home.c_str()), nullptr};   // 不带游戏的环境变量，免得它也载入这个模块
        posix_spawn_file_actions_t act;
        posix_spawnattr_t attr;
        posix_spawn_file_actions_init(&act), posix_spawnattr_init(&attr);
        posix_spawn_file_actions_adddup2(&act, to[0], 0), posix_spawn_file_actions_adddup2(&act, from[1], 1), posix_spawn_file_actions_addopen(&act, 2, "/dev/null", O_WRONLY, 0);
        sigset_t none, all;
        sigemptyset(&none), sigfillset(&all);
        posix_spawnattr_setsigmask(&attr, &none), posix_spawnattr_setsigdefault(&attr, &all);
        posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);   // 游戏打开的文件一个也不传给它
        const int bad = posix_spawn(&pid, path.c_str(), &act, &attr, argv.data(), env);
        posix_spawn_file_actions_destroy(&act), posix_spawnattr_destroy(&attr);
        close(to[0]), close(from[1]), in = to[1], out = from[0];
        if (bad) { pid = 0, stop(); return false; }
        for (int fd : {in, out}) fcntl(fd, F_SETFD, FD_CLOEXEC), fcntl(fd, F_SETFL, O_NONBLOCK);
        fcntl(in, F_SETNOSIGPIPE, 1);                        // 它要是先退了，写过去不能把游戏带倒
        return true;
    }
    void tell(char c) { if (in >= 0 && write(in, &c, 1) != 1) {} }   // 写不进去说明它退了，读的时候会知道
    void hold(bool yes) { if (yes != held) tell(yes ? 'p' : 'g'), held = yes; }
    // 取一行。返回 1 有；0 暂时没有；-1 它已经退出
    int line(std::string &l) {
        for (bool tried = false;; tried = true) {
            const size_t end = text.find('\n', at);
            if (end != std::string::npos) { l.assign(text, at, end - at), at = end + 1; return 1; }
            if (tried || out < 0) return out < 0 ? -1 : 0;
            text.erase(0, at), at = 0;
            char b[32768];
            const ssize_t n = read(out, b, sizeof b);
            if (n > 0) text.append(b, n);
            else if (n == 0 || (errno != EAGAIN && errno != EINTR)) return -1;
        }
    }
};
static Card gCard;

// 种子计算（GPU 加速）：另开一份 build/nmsgpu 随机试外观种子，和坐标搜索互不打断。不读也不改游戏，挑出来的由面板准确核对
struct Forge {
    Card card;
    int id = 0;
    bool on = false, aimed = false, over = false;            // aimed：按面板给的格子倒着算，一个顶很多个
    uint64_t tries = 0, polled = 0;
    double rate = 0;
    std::string problem;
    std::vector<std::string> seeds;                          // 面板一颗颗核对，核对过一颗合的就会叫停，所以只留最早的一些
};
static Forge gForge;
static void forgeFrame() {
    auto &s = gForge;
    if (!s.card.gone.empty()) s.card.tidy();
    if (!s.on) return;
    if (micros() - s.polled > 90000000) { s.on = false, s.card.stop(); return; }   // 面板关了。开着但在后台时，浏览器一分钟才让它动一次
    std::string l;
    for (int n = 0; n < 200; n++) {
        const int got = s.card.line(l);
        if (!got) return;
        unsigned long long tries;
        if (got > 0 && l[0] == 'T' && sscanf(l.c_str() + 1, "%llu %lf", &tries, &s.rate) == 2) { s.tries = tries; continue; }
        if (got > 0 && l[0] == 'S') {
            for (size_t at = 2; at + 16 <= l.size() && s.seeds.size() < 20000; at += 17) s.seeds.push_back(l.substr(at, 16));
            continue;
        }
        if (got > 0 && l == "O") { s.on = false, s.over = true, s.card.stop(); return; }   // 这批格子试完了，面板会换一批再来
        s.problem = "GPU 计算停了：" + (got > 0 && l[0] == 'E' && l.size() > 2 ? l.substr(2) : std::string("显卡程序自己退出了")), say("%s", s.problem.c_str());
        s.on = false, s.card.stop();
        return;
    }
}
static std::string forgeSeeds(const Args &a, bool set) {
    auto &s = gForge;
    int since = 0, id = -1;
    num(a, "since", since);
    const bool known = num(a, "id", id);
    if (set && !(a.count("stop") && known && id != s.id)) {  // 叫停要说是哪一次的，免得把刚开始的新一次停掉
        auto text = [&](const char *key) { auto i = a.find(key); return i == a.end() ? std::string() : i->second; };
        s.card.stop();
        s.on = false;
        if (!a.count("stop")) {
            const std::string look = text("quick"), paint = text("paint");
            if (look.empty() && paint.empty()) return fail("要先选样子或颜色");
            if (!Filter(look, paint).ok()) return fail("样子的条件读不懂，请刷新面板再试");
            const std::string grid = text("grid");
            if (grid.find_first_not_of("0123456789abcdefABCDEF.,+-") != std::string::npos) return fail("样子的条件读不懂，请刷新面板再试");
            s.id++, s.aimed = !grid.empty(), s.over = false, s.tries = 0, s.rate = 0, s.problem.clear(), s.seeds.clear();
            uint64_t first;
            arc4random_buf(&first, sizeof first);
            char from[24];
            snprintf(from, sizeof from, "%llX", static_cast<unsigned long long>(first));
            std::vector<std::string> ask{"seed", from, look, paint};
            if (s.aimed) ask.push_back(grid);
            if (!s.card.start(ask)) return fail("GPU 程序打不开，请重新编译或改用不加速的");
            if (text("full") == "1") s.card.tell('f');
            s.on = true;
        }
    }
    s.polled = micros();
    const size_t from = id == s.id ? std::min<size_t>(std::max(0, since), s.seeds.size()) : 0, to = std::min(s.seeds.size(), from + 500);
    char b[200];
    snprintf(b, sizeof b, "{\"ok\":true,\"id\":%d,\"on\":%s,\"aimed\":%s,\"over\":%s,\"tries\":%llu,\"rate\":%.0f,\"next\":%zu,\"problem\":", s.id, s.on ? "true" : "false", s.aimed ? "true" : "false", s.over ? "true" : "false", static_cast<unsigned long long>(s.tries), s.rate, to);
    std::string out = b + quote(s.problem) + ",\"seeds\":[";
    for (size_t i = from; i < to; i++) out += (i > from ? ",\"" : "\"") + s.seeds[i] + "\"";
    return out + "]}";
}

// 先算几个早已核对过的星系（后四个在别的银河），再拿所在星系核对：游戏进星系时已经完整算过一遍，和我们跳着算的应当一样
static std::string proveWreck(char *sys, uint64_t from) {   // from 是起点所在的银河
    const uint64_t here = H.system(sys) & 0xFFFFFFFFFFFFFull;
    if (peek<uint8_t>(sys, dSeeded) != 1 || peek<uint8_t>(sys, dWrecked) != 1 || peek<uint64_t>(sys, dSeed) != here) return "读不到当前星系的外观种子，请换个星系再试";
    std::string problem;
    static const uint64_t known[][2] = {{0x08B0000809D0C, 0xB607D156408EFA6F}, {0x1AD00FE801D0E, 0x1F458792BC70744A}, {0x18300FF801D09, 0x8963864A0216282E},
                                        {0x08B0100809D0C, 0xADE828948AE42D5F}, {0x0BE0902804D0E, 0x2593066C2833B050}, {0x18305FF801D09, 0xDB77E560EB929765}, {0x0BEFF02804D0E, 0x710F1C2769F45A8F}};
    if (!getenv("NMS_LIVE_MOCK"))
        for (auto &k : known) {
            if (k[0] >> 32 & 0xFF && from == (here >> 32 & 0xFF)) continue;   // 要去别的银河找才核对那边的
            char *data = describe(k[0], problem);
            if (!data) return problem;
            const uint64_t got = afterSpots(sys, data).skip(kDiceAfter).seed();
            if (got == k[1]) continue;
            say("拦截机外观对不上：已知星系 %013llX，应为 %016llX，算成 %016llX", static_cast<unsigned long long>(k[0]), static_cast<unsigned long long>(k[1]), static_cast<unsigned long long>(got));
            return "算出的外观与已知的答案对不上，可能是游戏更新了，已停止";
        }
    char *data = describe(here, problem);
    if (!data) return problem;
    const Dice d = afterSpots(sys, data);
    const uint64_t real = peek<uint64_t>(sys, dWreck);
    if (Dice(d).skip(kDiceAfter).seed() == real) return "";
    int off = -1;                                            // 记下差几个，便于排查
    for (int n = 0; n < 4000 && off < 0; n++) if (Dice(d).skip(n).seed() == real) off = n;
    say("拦截机外观对不上：星系 %013llX，应为 %016llX，实际隔 %d 个（按 %d 个算的）", static_cast<unsigned long long>(here), static_cast<unsigned long long>(real), off, kDiceAfter);
    return "算出的外观与游戏里当前星系的对不上，已停止";
}
static bool wrecksOn(char *in, uint64_t code) {   // 这颗行星上有没有坠毁的拦截机
    if (guardOf(in, code) != 3) return false;
    const int buildings = peek<int>(gPlanet, pBuildings);     // 少、中、多、半怪异才有；死寂、怪异、水世界、气态巨行星没有
    return (buildings >= 1 && buildings <= 3) || buildings == 5;
}
static void wreckFrame() {
    auto &s = gWreck;
    if (!gCard.gone.empty()) gCard.tidy();
    if (!s.on) return;
    const bool wait = *seekWait(s.polled);
    if (s.card) gCard.hold(wait);
    if (wait) return;
    char *sys = *reinterpret_cast<char **>(G.simulation(G.app) + 0x258000 + kSystem);
    if (!sys) return;
    memcpy(gMaker, sys + kGenerator, sizeof gMaker);
    Wants usual = s.star;
    usual.reset(4);
    const bool plain = s.star.none() || usual.any(), purple = s.star.none() || s.star[4];
    // 让游戏算出这个星系，有坠毁点就记下。expect 是快速搜索时算出的几种可能的外观种子，都和游戏的对不上就不要
    auto look = [&](uint64_t system, float light, const std::vector<uint64_t> *expect) {
        char *data = describe(system, s.problem);
        if (data) {
            const int star = peek<int>(gAttributes, kStarAttributes + kStarColour), planets = peek<int>(data, kPlanets);
            s.systems++;
            int bad = 0;
            if ((s.star.none() || s.star[star]) && peek<int>(data, dRace) != kNoRace)
                for (int i = 0; i < planets; i++) bad |= wrecksOn(data + kInputs + i * kInputSize, system | static_cast<uint64_t>(i + 1) << 52) << i;
            if (bad) {
                const uint64_t seed = afterSpots(sys, data).skip(kDiceAfter).seed();
                if (!expect || std::find(expect->begin(), expect->end(), seed) != expect->end()) s.found.push_back({system, seed, light, star, bad});
            }
        }
        while (s.found.size() > wreckKeep() && s.dropped < s.taken) s.found.pop_front(), s.dropped++;
        if (!s.problem.empty()) { s.on = false; say("找拦截机停止：%s", s.problem.c_str()); }
    };
    for (uint64_t begin = micros(); s.on && s.total() < s.taken + kWreckAhead && micros() - begin < seekTime();) {
        if (s.card) {
            std::string l;
            const int got = gCard.line(l);
            if (!got) return;
            const char *c = l.c_str() + 1;
            char *end;
            if (got > 0 && l[0] == 'H') {
                const uint64_t system = strtoull(c, &end, 16);
                std::vector<uint64_t> seeds;
                while (*end) { c = end; const uint64_t seed = strtoull(c, &end, 16); if (end == c) break; seeds.push_back(seed); }
                const uint32_t v = static_cast<uint32_t>(system);
                const float x = (static_cast<int32_t>(v << 20) >> 20) - s.x, z = (static_cast<int32_t>(v << 8) >> 20) - s.z, y = static_cast<int8_t>(v >> 24) - s.y;
                if (systemExists(system)) look(system, (system >> 32 & 0xFF) == s.galaxy ? sqrtf(x * x + y * y + z * z) * kVoxelLight : -1, &seeds);   // 别的银河谈不上多远，记成 -1
                continue;
            }
            unsigned long long row;
            int step;
            if (got > 0 && l[0] == 'Z' && sscanf(c, "%d %llu %lf", &step, &row, &s.rate) == 3) {
                s.zones += (static_cast<uint64_t>(step - s.step) << 32) + row - s.row, s.step = step, s.row = row;
                continue;
            }
            if (got > 0 && l[0] == 'D') s.step = s.steps, s.row = 0, s.over = true;
            else s.problem = "GPU 搜索停了：" + (got > 0 && l[0] == 'E' && l.size() > 2 ? l.substr(2) : std::string("显卡程序自己退出了")) + "。可以点“接着找”，或改用不加速的坐标搜索", say("%s", s.problem.c_str());
            s.on = false, gCard.stop();
            return;
        }
        if (s.quick) {
            auto &w = gSweep;
            if (!w.now) {
                bool all = false;
                if (!w.take(all)) { if (all) s.on = false, s.over = true; return; }
            }
            if (w.next < w.now->hits.size()) {
                const auto &hits = w.now->hits;              // 同一个星系可能有几种步数都合条件，只让游戏算一次
                const uint64_t system = hits[w.next].system;
                std::vector<uint64_t> seeds;
                const float light = hits[w.next].light;
                for (; w.next < hits.size() && hits[w.next].system == system; w.next++) seeds.push_back(hits[w.next].seed);
                if (systemExists(system)) look(system, light, &seeds);
                continue;
            }
            s.shell = w.now->shell, s.at = w.now->at, s.far = w.now->light, s.zones += w.now->spots.size(), w.now = nullptr;
            continue;
        }
        uint64_t system;
        float light;
        const int got = walkOn(s, plain, purple, system, light);
        if (got < 0) s.on = false;
        if (got > 0) look(system, light, nullptr);
    }
}
static std::string wreckState(const Args &a) {
    auto &s = gWreck;
    s.polled = micros();
    if (!gWreckProblem.empty()) return fail("与当前游戏版本不兼容，找拦截机已停用：" + gWreckProblem);
    int since = 0, id = -1;
    num(a, "since", since), num(a, "id", id);
    const size_t from = id == s.id ? std::max(0, since) : 0;
    s.taken = std::min(from, s.total());
    const size_t first = std::max(s.taken, s.dropped);       // 这次从第几艘给起
    char b[480];
    snprintf(b, sizeof b, "{\"ok\":true,\"id\":%d,\"on\":%s,\"systems\":%llu,\"light\":%.0f,\"total\":%zu,\"first\":%zu,\"end\":%s,\"resumed\":%s,\"quick\":%s,\"zones\":%llu,\"mark\":\"%d,%zu,%llu\",\"galaxy\":%d,\"wait\":", s.id, s.on ? "true" : "false", static_cast<unsigned long long>(s.systems), s.quick ? s.far : s.light(), s.total(), first, (s.quick ? s.over : s.ended()) ? "true" : "false", s.resumed ? "true" : "false",
             s.quick ? "true" : "false", static_cast<unsigned long long>(s.zones), s.shell, s.busy() ? s.at - 1 : s.at, static_cast<unsigned long long>(s.quick ? s.zones : s.systems), static_cast<int>(s.galaxy));
    std::string out = b;
    if (s.card) {                                            // 进度另记：第几步、这一步算到第几个星区；card 是现在在扫哪个银河、是不是在找紫色、这个银河扫了几成、一共几步
        const int step = std::min(s.step, s.steps - 1), violet = s.star.none() || s.star[4] ? s.galaxies : 0;
        snprintf(b, sizeof b, "{\"ok\":true,\"id\":%d,\"on\":%s,\"systems\":%llu,\"light\":0,\"total\":%zu,\"first\":%zu,\"end\":%s,\"resumed\":%s,\"quick\":true,\"zones\":%llu,\"mark\":\"%d,%llu,%llu\",\"galaxy\":%d,\"card\":{\"galaxy\":%d,\"purple\":%s,\"part\":%.4f,\"step\":%d,\"steps\":%d,\"rate\":%.0f},\"wait\":", s.id, s.on ? "true" : "false", static_cast<unsigned long long>(s.systems), s.total(), first, s.over ? "true" : "false", s.resumed ? "true" : "false", static_cast<unsigned long long>(s.zones),
                 s.step, static_cast<unsigned long long>(s.row), static_cast<unsigned long long>(s.zones), static_cast<int>(s.galaxy), static_cast<int>(s.galaxy + step % s.galaxies) & 0xFF, step < violet ? "true" : "false", s.over ? 1. : s.row * 0x1p-32, step + 1, s.steps, s.rate);
        out = b;
    }
    out += quote(s.on ? seekWait(s.polled) : "") + ",\"problem\":" + quote(s.problem) + ",\"from\":" + quote(s.from) + ",\"list\":[";
    for (size_t i = first; i < s.total() && i < first + 1000; i++) {   // 编号、距离、外观种子、恒星颜色、哪几颗行星上有
        const Wreck &w = s.found[i - s.dropped];
        snprintf(b, sizeof b, "%s[\"%014llX\",%.0f,\"%016llX\",%d,%d]", i > first ? "," : "", static_cast<unsigned long long>(w.system), w.light, static_cast<unsigned long long>(w.seed), w.star, w.planets);
        out += b;
    }
    return out + "]}";
}
static bool runCard() {   // 从记着的进度开始用 GPU 搜索
    auto &s = gWreck;
    char from[24];
    snprintf(from, sizeof from, "%llX", static_cast<unsigned long long>(s.galaxy << 32 | voxelOf(s.x, s.y, s.z)));
    Wants usual = s.star;
    usual.reset(4);
    if (!gCard.start({from, std::to_string(s.step), std::to_string(s.row), s.star.none() || s.star[4] ? "1" : "0", s.star.none() || usual.any() ? "1" : "0", std::to_string(s.galaxies), s.look, s.paint})) return false;
    if (s.full) gCard.tell('f');
    return true;
}
static std::string wreckSet(const Args &a) {
    auto &s = gWreck;
    if (!gWreckProblem.empty()) return fail("与当前游戏版本不兼容，找拦截机已停用：" + gWreckProblem);
    if (a.count("stop")) { s.on = false; if (s.card) gCard.hold(true); else if (s.quick) gSweep.go(false); return wreckState(a); }
    if (a.count("full") && !a.count("start")) { s.full = a.at("full") == "1"; if (s.card) gCard.tell(s.full ? 'f' : 'h'); return wreckState(a); }
    if (!playing()) return fail("还没有进入存档，或者正在加载");
    if (a.count("more")) {
        if (!s.id || (!s.problem.empty() && !s.card)) return fail("还没有开始找");
        s.problem.clear();
        if (s.quick ? s.over : s.ended()) return fail(s.card ? "要找的银河系已经全部扫完" : "已经找遍了起点周围 5 万光年");
        s.on = true;
        if (s.card) { if (gCard.pid) gCard.hold(false); else if (!runCard()) return s.on = false, fail("GPU 搜索程序打不开"); }
        else if (s.quick) gSweep.go(true);
        return wreckState(a);
    }
    char *sys = *reinterpret_cast<char **>(G.simulation(G.app) + 0x258000 + kSystem);
    if (!sys) return fail("还没有进入存档");
    Wants star;
    auto one = a.find("star");
    if (one != a.end())
        for (char c : one->second) {
            if (c == ',') continue;
            if (c < '0' || c > '4') return fail("恒星颜色不正确");
            star.set(c - '0');
        }
    std::shared_ptr<const Filter> looks;                      // 带着筛法就是快速搜索，另带 card 就是用 GPU 搜索
    auto text = [&](const char *key) { auto i = a.find(key); return i == a.end() ? std::string() : i->second; };
    if (a.count("quick") || a.count("paint")) {
        looks = std::make_shared<const Filter>(text("quick"), text("paint"));
        if (!looks->ok()) return fail("样子的条件读不懂，请刷新面板再试");
    }
    const bool card = a.count("card");
    if (card && !looks) return fail("用 GPU 搜索要先选样子或颜色");
    const int galaxies = text("card") == "1" ? 1 : 256;       // 1 是只找这个银河系，否则一个接一个找遍
    Wants plain = star;
    plain.reset(4);
    const int steps = galaxies * ((star.none() || star[4]) + (star.none() || plain.any()));
    int shell = 0;
    unsigned long long at = 0, seen = 0;
    auto mark = a.find("mark");                              // 上次的进度：第几圈、圈里第几个星区、看过多少个星系
    const bool marked = mark != a.end();
    if (marked && (sscanf(mark->second.c_str(), "%d,%llu,%llu", &shell, &at, &seen) != 3 || shell < 0 || (card ? shell >= steps || at >> 32 : shell > kSeekFar) || !a.count("from"))) return fail("上次的进度读不懂，请重新找");
    uint64_t code;
    std::string from, bad = seekStart(sys, a, code, from);
    if (bad.empty()) bad = proveWreck(sys, code >> 32 & 0xFF);
    if (!bad.empty()) return fail(bad);
    const int id = s.id;
    gSweep.go(false), gCard.stop();
    s = {};
    s.id = id + 1, s.on = true, s.from = from, s.star = star, s.quick = looks != nullptr;
    walkFrom(s, code);
    if (card) {
        s.card = true, s.galaxies = galaxies, s.steps = steps, s.full = text("full") == "1", s.look = text("quick"), s.paint = text("paint");
        if (marked) s.resumed = true, s.step = shell, s.row = at, s.zones = seen;
        if (!runCard()) return s.on = false, fail("GPU 搜索程序打不开，请重新编译或改用不加速的坐标搜索");
        return wreckState(a);
    }
    if (marked) {                                            // 从上次那个星区重新走起，少量星系会再看一遍，但不会漏
        s.resumed = true, (s.quick ? s.zones : s.systems) = seen;
        if (shell) s.shell = shell, nextShell(s);
        s.at = std::min<size_t>(at, s.ring.size());
        if (s.quick) s.far = s.light();
    }
    if (s.quick) {
        Wants usual = star;
        usual.reset(4);
        gSweep.start(s, looks, star.none() || usual.any(), star.none() || star[4]);
    }
    return wreckState(a);
}

// ---------------------------------------------------------------- 中文输入
// 游戏的命名框先请 Steam 弹手柄键盘（大屏幕模式里那个），Steam 不弹才改用游戏自己的键盘输入；
// 后者不接系统输入法，还每帧把英文以外的字符删掉。这里替 Steam 接下“弹键盘”和“取结果”：
// 弹出原生输入小窗，确认后像 Steam 一样通知游戏“输入结束”，游戏按 UTF-8 收下，这条路上没有过滤。
struct TextDismissed { bool submitted; uint32_t length, app; };   // Steam 的 GamepadTextInputDismissed_t
static const int kTextCallback = 714, kTextWaiting = 0x678, kTextOwnKeyboard = 0xDFC;
static const int kShowSlot = 0xA0 / 8, kLengthSlot = 0xA8 / 8, kResultSlot = 0xB0 / 8;
static std::string gTextProblem = "还没检查";   // 非空时不接管，命名照旧走游戏自己的键盘输入
static std::mutex gTextLock;
static std::vector<char *> gTextInputs;   // 登记过“输入结束”回调的对象；游戏里回调对象就是输入组件本身
static std::string gTyped;                // 最近一次小窗给出的文字，游戏取结果时读它
static int gTypedState;                   // 0 没有新结果，1 确认，2 取消
static void (*gTextReceived)(void *, TextDismissed *);   // 游戏收到“输入结束”时的处理函数
static void *gUtilsContext;               // 游戏取 Steam 工具接口用的那份上下文
static void *gUtilsTable[2 + 96];         // Steam 工具接口虚表的副本，换掉了其中三格
static int gTextIdle;                     // 小窗开着、游戏却没有在等的帧数
static int gPanelFor;                     // 小窗正在为谁打字：0 没开，1 命名框，2 聊天框（只在主线程读写）

// 聊天框不走 Steam，用游戏自己的键盘输入：游戏把按键字符按 C 区域设置逐个转成字节，汉字在这一步就丢了，
// 转出来的高位字节还会被当成单独的字符。这里把小窗打出的字按字符编码直接放进游戏的“待处理字符”列表，
// 游戏随后自己转成 UTF-8 交给聊天框，聊天框对多字节的字不做过滤。
static const int kKeyboardText = 0x38;    // 输入管理器里“键盘文字输入中”；命名框已改走 Steam，这里只剩聊天框会设
static const int kCharCap = 0x1F0, kCharCount = 0x1F4, kCharData = 0x1F8;   // 待处理字符列表：容量、个数、数据
static std::string gChatProblem = "还没检查";
static char *(*gInputManager)(void *);
static std::string gChatTyped;            // 小窗刚给出、还没开始放进列表的文字
static std::u32string gChatPending;       // 还没放进列表的字，列表满了就等下一帧（只在游戏线程读写）
static bool gChatOpen;
static bool gOwnTyping;                 // 这次键盘输入是命名框那类组件在用（输好友码），不是聊天框

// 只认游戏的输入组件：714 号回调、对象指向自己、处理函数是“收到输入结束”
static bool textInput(char *p) {
    return *reinterpret_cast<int *>(p + 0xC) == kTextCallback && *reinterpret_cast<char **>(p + 0x10) == p &&
           *reinterpret_cast<void **>(p + 0x18) == reinterpret_cast<void *>(gTextReceived) && !*reinterpret_cast<int64_t *>(p + 0x20);
}
static void my_RegisterCallback(void *cb, int id) {
    SteamAPI_RegisterCallback(cb, id);
    if (id != kTextCallback) return;
    std::lock_guard<std::mutex> g(gTextLock);
    gTextInputs.push_back(static_cast<char *>(cb));
}
static void my_UnregisterCallback(void *cb) {
    SteamAPI_UnregisterCallback(cb);
    std::lock_guard<std::mutex> g(gTextLock);
    gTextInputs.erase(std::remove(gTextInputs.begin(), gTextInputs.end(), cb), gTextInputs.end());
}

static void typedDone(bool ok, const char *text) {   // 小窗关闭时，在主线程
    gPanelFor = 0;
    std::lock_guard<std::mutex> g(gTextLock);
    gTyped = ok ? text : "";
    gTypedState = ok ? 1 : 2;
}
struct TextAsk { std::string title, text; int max; };
static void askText(void *p) {
    std::unique_ptr<TextAsk> a(static_cast<TextAsk *>(p));
    if (const char *t = getenv("NMS_LIVE_TEXT_AUTO")) return typedDone(true, t);   // 离线测试：不弹窗，直接给出这段文字
    gPanelFor = 1;
    textShow(a->title.c_str(), a->text.c_str(), a->max, typedDone);
}

static void chatDone(bool ok, const char *text) {
    gPanelFor = 0;
    say(ok ? "聊天框确认输入，%zu 字节" : "聊天框取消输入", strlen(text));
    std::lock_guard<std::mutex> g(gTextLock);
    if (ok) gChatTyped += text;
}
static void askChat() {
    if (const char *t = getenv("NMS_LIVE_TEXT_AUTO")) return chatDone(true, t);
    const char *title = G.translate ? G.translate(G.language, "UI_TEXT_CHAT_INPUT", nullptr) : nullptr;
    gPanelFor = 2;
    textShow(title && *title && strcmp(title, "UI_TEXT_CHAT_INPUT") ? title : "聊天", "", 80, chatDone);
}
static std::u32string decodeUtf8(const std::string &s) {
    std::u32string r;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        int n = c < 0x80 ? 1 : c >> 5 == 6 ? 2 : c >> 4 == 14 ? 3 : c >> 3 == 30 ? 4 : 0;
        if (!n || i + n > s.size()) { i++; continue; }   // 坏字节跳过
        char32_t v = n == 1 ? c : c & (0x7F >> n);
        for (int k = 1; k < n; k++) v = v << 6 | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        if (v >= 0x20 && v != 0x7F) r += v;   // 不放控制字符，免得被当成按键
        i += n;
    }
    return r;
}

// 正在用游戏自己的键盘打字的输入组件。只有放行的好友码会这样，它和聊天框共用“键盘文字输入中”
static bool ownKeyboard() {
    std::lock_guard<std::mutex> g(gTextLock);
    for (char *p : gTextInputs)
        if (textInput(p) && *reinterpret_cast<int *>(p + kTextWaiting) == 1 && p[kTextOwnKeyboard]) return true;
    return false;
}

// 每帧：聊天框刚打开就弹小窗；小窗给出文字后，能放多少放多少，剩下的下一帧接着放
static void chatFrame() {
    if (!gChatProblem.empty() || !gTextProblem.empty()) return;
    char *im = gInputManager(G.app);
    if (!im) return;
    bool open = im[kKeyboardText] == 1, was = gChatOpen;
    gOwnTyping = open && (gOwnTyping || ownKeyboard());   // 退出好友码页面时游戏先放掉组件、后清标记，所以要记到标记清掉为止
    open = open && !gOwnTyping;
    gChatOpen = open;
    if (!open) {
        if (pthread_main_np() && gPanelFor == 2 && textVisible()) textCancel();   // 聊天框在游戏里关掉了
        gChatPending.clear();
        std::lock_guard<std::mutex> g(gTextLock);
        gChatTyped.clear();
        return;
    }
    if (!was && pthread_main_np()) askChat();
    {
        std::lock_guard<std::mutex> g(gTextLock);
        if (!gChatTyped.empty()) gChatPending += decodeUtf8(gChatTyped), gChatTyped.clear();
    }
    if (gChatPending.empty()) return;
    uint32_t &count = *reinterpret_cast<uint32_t *>(im + kCharCount), cap = *reinterpret_cast<uint32_t *>(im + kCharCap);
    auto *data = *reinterpret_cast<uint32_t **>(im + kCharData);
    if (!data || count > cap || cap > 0x10000) { say("待处理字符列表不正常，放弃这次聊天输入"); gChatPending.clear(); return; }
    size_t n = 0;
    while (count < cap && n < gChatPending.size()) data[count++] = gChatPending[n++];
    gChatPending.erase(0, n);
    if (gChatPending.empty()) say("聊天框文字已全部交给游戏");
}
// 好友码只有字母和数字，不需要输入法，留给游戏自己的输入框。按游戏的文字编号认，换语言也认得；游戏只留标题的前 63 字节
static bool friendCode(const char *title) {
    static const char key[] = "UI_INPUT_FRIEND_CODE_ALT";
    const char *t = G.translate && title ? G.translate(G.language, key, nullptr) : nullptr;
    return t && *t && strcmp(t, key) && !strncmp(title, t, 63);
}
static bool my_ShowText(void *, int, int, const char *title, uint32_t max, const char *text) {
    if (friendCode(title)) return say("输入好友码，不弹小窗，用游戏自己的输入框"), false;
    say("游戏请求输入文字：%s，最多 %u 字", title ? title : "", max);
    auto *a = new TextAsk{title ? title : "", text ? text : "", static_cast<int>(max)};
    if (pthread_main_np()) askText(a);
    else dispatch_async_f(dispatch_get_main_queue(), a, askText);
    return true;
}
static uint32_t my_TextLength(void *) {
    std::lock_guard<std::mutex> g(gTextLock);
    return static_cast<uint32_t>(gTyped.size() + 1);
}
static bool my_TextResult(void *, char *out, uint32_t n) {
    if (!out || !n) return false;
    std::lock_guard<std::mutex> g(gTextLock);
    size_t k = std::min<size_t>(gTyped.size(), n - 1);
    while (k && k < gTyped.size() && (static_cast<unsigned char>(gTyped[k]) & 0xC0) == 0x80) k--;   // 放不下时不切开一个字
    memcpy(out, gTyped.data(), k);
    out[k] = 0;
    return true;
}

// 读一段内存，读不了就返回假，不会崩
static bool peekMemory(const void *at, void *out, size_t n) {
    mach_vm_size_t got = 0;
    return mach_vm_read_overwrite(mach_task_self(), reinterpret_cast<mach_vm_address_t>(at), n, reinterpret_cast<mach_vm_address_t>(out), &got) == KERN_SUCCESS && got == n;
}
static bool writable(const void *at) {
    mach_vm_address_t a = reinterpret_cast<mach_vm_address_t>(at);
    mach_vm_size_t size;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t obj;
    return mach_vm_region(mach_task_self(), &a, &size, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&info), &count, &obj) == KERN_SUCCESS &&
           a <= reinterpret_cast<mach_vm_address_t>(at) && (info.protection & VM_PROT_WRITE);
}

// 把游戏用的 Steam 工具接口换成改过三格的虚表副本，其余各格原样不动。Steam 重建接口后再接一次
static void hookSteamUtils() {
    auto **ctx = static_cast<void ***>(SteamInternal_ContextInit(gUtilsContext));
    void **obj = ctx ? *ctx : nullptr;
    if (!obj) return;
    void **vt = static_cast<void **>(*obj);
    if (vt == gUtilsTable + 2) return;
    size_t n = sizeof gUtilsTable / sizeof *gUtilsTable;   // 虚表多长不知道，能读多少读多少，至少要够到第三格
    while (n > kResultSlot + 3 && !peekMemory(vt - 2, gUtilsTable, n * sizeof(void *))) n -= 8;
    if (n <= kResultSlot + 3 || !writable(obj)) {
        gTextProblem = "Steam 接口不能接管";
        say("中文输入停用：%s", gTextProblem.c_str());
        return;
    }
    gUtilsTable[2 + kShowSlot] = reinterpret_cast<void *>(my_ShowText);
    gUtilsTable[2 + kLengthSlot] = reinterpret_cast<void *>(my_TextLength);
    gUtilsTable[2 + kResultSlot] = reinterpret_cast<void *>(my_TextResult);
    *obj = gUtilsTable + 2;
    say("已接管 Steam 文字输入");
}

// 核对游戏与 Steam 的相关指令，对不上就不接管
static void checkText() {
    void *start = dlsym(RTLD_DEFAULT, "_ZN20cGcFrontendTextInput5StartERK14cTkFixedStringILi64EcES3_bj");
    void *update = dlsym(RTLD_DEFAULT, "_ZN20cGcFrontendTextInput6UpdateEv");
    void *make = dlsym(RTLD_DEFAULT, "_ZN20cGcFrontendTextInputC2Ev");
    gTextReceived = reinterpret_cast<decltype(gTextReceived)>(dlsym(RTLD_DEFAULT, "_ZN20cGcFrontendTextInput19OnTextInputReceivedEP27GamepadTextInputDismissed_t"));
    gUtilsContext = dlsym(RTLD_DEFAULT, "_ZZ10SteamUtilsvE27s_CallbackCounterAndContext");
    if (!SteamAPI_RegisterCallback || !SteamAPI_UnregisterCallback || !SteamInternal_ContextInit) { gTextProblem = "找不到 Steam 接口"; return; }
    if (!gTextReceived || !gUtilsContext) { gTextProblem = "游戏里找不到输入相关的函数"; return; }
    gTextProblem.clear();
    if (getenv("NMS_LIVE_MOCK")) return;   // 模拟游戏没有真实指令可核对
    if (!start || !update || !make) { gTextProblem = "游戏里找不到输入相关的函数"; return; }
    // Steam 自己的转接函数：取出虚表某一格再跳过去，由此确认三格的位置
    auto slot = [](const char *name, int s) {
        auto *w = static_cast<const uint32_t *>(dlsym(RTLD_DEFAULT, name));
        for (int i = 0; w && i < 3; i++)
            if ((w[i] & 0xFFFFFFE0) == (0xF9400100 | s << 10)) return true;   // ldr xN, [x8, #格位]
        return false;
    };
    if (!slot("SteamAPI_ISteamUtils_ShowGamepadTextInput", kShowSlot) || !slot("SteamAPI_ISteamUtils_GetEnteredGamepadTextLength", kLengthSlot) ||
        !slot("SteamAPI_ISteamUtils_GetEnteredGamepadTextInput", kResultSlot))
        gTextProblem = "Steam 文字输入接口的位置对不上";
    // 游戏：开始输入时调第 0xA0 格；不弹 Steam 键盘时记下“用自己的键盘”和“正在等”；收到结束时调第 0xB0 格取 256 字节
    else if (!contains(start, 0x140 / 4, 0xF9405108) || !contains(start, 0x140 / 4, 0xB9067A68) || !contains(start, 0x140 / 4, 0x3937F274) ||
             !contains(update, 0x50 / 4, 0xB9467808) || !contains(update, 0x50 / 4, 0x3977F008) ||
             !contains(reinterpret_cast<void *>(gTextReceived), 0x60 / 4, 0x39400028) || !contains(reinterpret_cast<void *>(gTextReceived), 0x60 / 4, 0xF9405908) ||
             !contains(reinterpret_cast<void *>(gTextReceived), 0x60 / 4, 0x52802002) ||
             !contains(make, 0x60 / 4, 0x52805941) || !contains(make, 0x60 / 4, 0xA9012000))   // 登记 714 号回调，回调对象指向自己
        gTextProblem = "游戏的输入组件已变化";
}

static void checkChat() {
    gInputManager = reinterpret_cast<decltype(gInputManager)>(dlsym(RTLD_DEFAULT, "_ZN14cGcApplication15GetInputManagerEv"));
    if (!gInputManager || !G.app) { gChatProblem = "游戏里找不到输入管理器"; return; }
    gChatProblem.clear();
    if (getenv("NMS_LIVE_MOCK")) return;
    void *im = dlsym(RTLD_DEFAULT, "_ZN15cTkInputManager6UpdateEf"), *dm = dlsym(RTLD_DEFAULT, "_ZN21cTkInputDeviceManager6UpdateEf");
    void *chat = dlsym(RTLD_DEFAULT, "_ZN16cGcTextChatInput6UpdateEf");
    if (!im || !dm || !chat) { gChatProblem = "游戏里找不到聊天输入相关的函数"; return; }
    // 设备管理器在输入管理器后 8 字节；它每帧读列表的个数和数据、拼成文字；聊天框读这段文字，并设“键盘文字输入中”
    if (!contains(im, 0x40 / 4, 0x91002000) || !contains(dm, 0x480 / 4, 0xB941EE68) || !contains(dm, 0x480 / 4, 0xF940FA74) ||
        !contains(dm, 0x480 / 4, 0x91084261) || !contains(chat, 0x400 / 4, 0x39C8BC08) || !contains(chat, 0x400 / 4, 0x3900E015))
        gChatProblem = "游戏的聊天输入已变化";
}

static bool waitingForSteam(char *p) { return *reinterpret_cast<int *>(p + kTextWaiting) == 1 && !p[kTextOwnKeyboard]; }

static void textFrame() {   // 每帧执行，在游戏线程
    if (!gTextProblem.empty()) return;
    hookSteamUtils();
    if (!gTextProblem.empty()) return;
    std::vector<char *> waiting;
    int state;
    uint32_t length;
    {
        std::lock_guard<std::mutex> g(gTextLock);
        for (char *p : gTextInputs)
            if (textInput(p) && waitingForSteam(p)) waiting.push_back(p);
        state = gTypedState;
        gTypedState = 0;
        length = static_cast<uint32_t>(gTyped.size() + 1);
    }
    if (state) {
        static uint32_t app = getenv("SteamAppId") ? static_cast<uint32_t>(atoi(getenv("SteamAppId"))) : 275850;
        TextDismissed e{state == 1, length, app};
        for (char *p : waiting) gTextReceived(p, &e);
        say("%s输入，交给 %zu 个输入组件", state == 1 ? "确认" : "取消", waiting.size());
    }
    // 小窗还开着、游戏却已经不等了（比如用手柄退出了页面），就关掉
    if (pthread_main_np() && gPanelFor == 1 && textVisible()) {
        gTextIdle = waiting.empty() ? gTextIdle + 1 : 0;
        if (gTextIdle > 30) textCancel();
    } else gTextIdle = 0;
}

// ---------------------------------------------------------------- 基地建造互通
// 每种部件能摆在哪、能否缩放换色、数量上限，都写在游戏开局载入的建造表里，用到时直接读表，所以改表立刻生效。
// 首次打开时留一份原表，每次都从原表算起，关掉就逐字节还原。只改内存，不动游戏文件，重启游戏即恢复。
// 哪些部件要例外、大致放开到什么程度，参考了 Beyond Base Building 模组的取舍；规则是自己写的，没有用它的数据
static char *gBuildManager;
static std::string gBuildProblem = "还没检查";   // 非空时只停用建造互通
static const int kBuildTable = 0x60, kParts = 0x1C8, kPartSize = 0x2B8, kPartId = 0x208, kPartGroups = 0x1E8, kPartGroupSize = 0x28;
static const int kFirstFlag = 0x28C, kLastFlag = 0x2AF, kHull = 0x28E;   // 一排开关；kHull 表示护卫舰的舰体结构件
static const int kColours = 0x1D8, kMaterials = 0x1A8, kPartColours = 0x58, kPartMaterials = 0x118;   // 默认配色组、默认材质组；部件自己的
static const int kPlanetLimit = 0x274, kRegionLimit = 0x278;
static const int kDecoration = 0x258, kBiome = 0x24C, kReach = 0x20, kHotspot = 0x4C, kRate = 0x50, kStore = 0x54;   // 装饰类型（0 普通）、生态（16 任意）、连接距离、依赖的热点、产量、储量
static const int kLinks = 0x38, kLinkSize = 0x48, kLinkReach = 0x20, kLinkRate = 0x3C;   // 依赖的连接（比如作物要连水电）；每条里的距离、产量
static const int kFar = 0x47C35000;   // 小数 100000
// keep 里是保持原样的部件：末尾带 * 表示这样开头的都算，@ 表示舰体结构件，# 后面是菜单里的小类；写了 only 就只管这些部件
struct BuildRule { int kind, at, size, value; const char *keep, *only = nullptr; };
#define OUTPOST "SUMMON_GARAGE GARAGE_*"
#define NUMBERED "S_CONTAINER* FRE_ROOM_STORE* B_WALL_CARG* NPC* FRE_ROOM_NPC* SET_LZ SET_LZ_SHIPBUIL SET_BYTEBEAT DECALPATH BUILDLANDINGPAD S_LANDINGZONE " \
                 "CREATURE_FARM CREATURE_FEED POWERLINE_HIDER EXPD_CUBE_06 BLD_MINI_BIOFRI BLD_MAPTUBE GARAGE_FLOAT TELEPORTER_F @"
#define CROPS "RADIOPLANT TOXICPLANT SNOWPLANT SACVENOMPLANT SCORCHEDPLANT POOPPLANT GRAVPLANT CREATUREPLANT BARRENPLANT LUSHPLANT PEARLPLANT NIPPLANT"
#define TO_SHIP "SUMMON_GARAGE GARAGE_B GARAGE_S GARAGE_M GARAGE_L GARAGE_MECH CONTAINER* NPC*"
#define RACE "RACE_START RACE_RAMP RACE_BOOSTER"
#define PADS "BUILDLANDINGPAD S_LANDINGZONE"
static const BuildRule kBuildRules[] = {
    {0, 0x291, 1, 1, "TELEPORTER_F U_MINIPORTAL_CV GARAGE_FREIGHT"},                       // 行星基地
    {0, 0x28F, 1, 1, "BASE_FLAG BUILDBEACON MESSAGE " OUTPOST},                            // 货船
    {0, 0x28D, 1, 1, "@ U_MINIPORTAL"},                                                    // 护卫舰舱内
    {0, 0x295, 1, 1, "TELEPORTER_F FRE_ROOM_NPC* FRE_ROOM_FLEET FRE_ROOM_SCAN FRE_ROOM_TELEPO FRE_ROOM_VEHICL"},   // 空间站基地
    {0, 0x294, 1, 1, "TELEPORTER_F"},                                                      // 空间站后区
    {0, 0x28C, 1, 1, "GARAGE_SUB"}, {0, 0x297, 1, 1, "O2_HARVESTER"},                      // 水上、水下
    {0, 0x2A8, 1, 1, "FRE_FACE_WALL FRE_FACE_DOOR_A"}, {0, 0x2A9, 1, 1, ""},               // 能放置、能悬空
    {0, 0x28F, 1, 1, "", "GARAGE_FREIGHT"}, {0, 0x293, 1, 1, "", RACE},
    {0, 0x290, 1, 1, "", "GAMETABLE"}, {0, 0x2AF, 1, 1, "", "GAMETABLE"}, {0, 0x29A, 1, 1, "", "HEATER"},   // 棋盘桌野外也能放、出现在菜单里；加热器能收回
    {0, kDecoration, 4, 0, "", "FOUNDATION BUILDPAVING BUILDPAVING_BIG BUILDPAVINGTALL MESSAGE"},   // 不必放在裸露的地面上
    {1, 0x29B, 1, 1, ""},                                                                  // 自由旋转
    {1, 0x29C, 1, 1, "BASE_FLAG #ROOMSCUBE #ROOMSMAIN #ROOMSCORRIDORS #ROOMSDOORS #FRE_CORE S_CONTAINER* U_EXTRACTOR_S U_GASEXTRACTOR FOUNDATION"},   // 自由缩放
    {1, 0x29C, 1, 1, "", "BUILDLADDER WALLFLOORLADDER FRE_ROOM_LADDER"},
    {2, 0x298, 1, 1, ""}, {2, 0x299, 1, 1, ""},                                            // 换颜色、换材质
    {3, 0x270, 4, 0, NUMBERED}, {3, 0x25C, 4, 0, NUMBERED}, {3, 0x254, 4, 0, NUMBERED},    // 每个行星基地、货船、护卫舰的上限，0 是不限
    {3, 0x270, 4, 12, "", PADS}, {3, 0x25C, 4, 0, "", PADS " TELEPORTER_F"}, {3, 0x254, 4, 0, "", PADS},   // 停机坪每个行星基地 12 个
    {3, kPlanetLimit, 4, 0, "BUILDGASHARVEST @"},
    {3, kRegionLimit, 4, 0, "BUILDHARVESTER BASECAPSULE O2_HARVESTER BUILDANTIMATTER @"},
    {4, 0x2AC, 1, 0, ""}, {4, 0x2A5, 1, 0, "#WALLDECALS #WALLPOSTERS"},                    // 拆主体时不带走附着的装饰
    {5, 0x296, 1, 1, "TELEPORTER_F"},                                                      // 空间站外面
    {6, 0x29E, 1, 0, "@"}, {6, 0x29F, 1, 0, "@"},                                          // 不查碰到别的东西、不查玩家挡着
    {7, kDecoration, 4, 0, "", CROPS}, {7, 0x290, 1, 0, "", CROPS}, {7, kBiome, 4, 16, "", CROPS},   // 作物不挑生态，只能种在基地里
    {8, 0x28F, 1, 1, "", TO_SHIP}, {8, 0x291, 1, 1, "", "GARAGE_FREIGHT"},                 // 载具平台、基地储物箱、终端机上货船，货船的载具具现器放行星
    {9, 0x29C, 1, 1, "BASE_FLAG", "#ROOMSCUBE #ROOMSMAIN #ROOMSCORRIDORS #ROOMSDOORS #FRE_CORE S_CONTAINER* U_EXTRACTOR_S U_GASEXTRACTOR FOUNDATION"},
    {10, 0x290, 1, 1, "", "M_WALL M_DOOR M_FLOOR M_RAMP M_ROOF M_ARCH"},                   // 基地外面也能建
    {11, 0x270, 4, 0, ""}, {11, 0x25C, 4, 0, ""}, {11, 0x254, 4, 0, ""}, {11, kPlanetLimit, 4, 0, ""}, {11, kRegionLimit, 4, 0, ""},   // 排在 3 后面，盖过它的例外
    {12, kDecoration, 4, 0, "", "O2_HARVESTER BUILDGASHARVEST"}, {12, 0x297, 1, 1, "", "O2_HARVESTER"},
    {13, kHotspot, 4, 0, "", "U_GENERATOR_S"}, {13, kRate, 4, 250, "", "U_GENERATOR_S"},   // 不看热点，固定按 A 级左右发电
    {14, 0x2A2, 1, 0, ""},                                                                 // 放下时不削平地形
    {15, kRate, 4, 999999, "", "AIRLCKCONNECTOR"}, {15, kReach, 4, kFar, "", "BRIDGECONNECTOR U_PARAGON"},   // 货船供电、连接距离
};
// 产量、储量乘以几倍。储量在游戏里用小数记，太大时每次加的一点会被舍掉，所以封顶
static const struct { const char *id; int at; } kTimesParts[] = {{"U_SOLAR_S", kRate}, {"U_GENERATOR_S", kRate}, {"U_BATTERY_S", kStore}, {"U_EXTRACTOR_S", kRate}, {"U_EXTRACTOR_S", kStore},
    {"U_GASEXTRACTOR", kRate}, {"U_GASEXTRACTOR", kStore}, {"U_SILO_S", kStore}};
static const int kTimesMost = 100, kStoreMost = 9999999;
static const int kBuildKinds = 16, kLoose = 6;   // kLoose：放宽摆放判定，除了改表还要改判定结果，见下一节
static std::string gBuildBackup;             // 原表
static char *gBuildFrom;                     // 原表是从哪里抄来的
static int gBuildOn, gBuildTimes = 1, gBuildParts[kBuildKinds];   // 已打开的开关；产量倍数；每个开关会改到多少种部件
static struct Link { int32_t *at; int32_t was; bool crop; } gLinks[64];   // 不在表里、由表指向的那几条连接：作物的距离、生物发电机的产量
static int gLinkCount;
static std::string gLinkLost;
static std::map<int, char *> gMoreGroups;      // 部件序号对应的新分组名单，换进表里用。游戏随时在读，所以一直留着
// 货船上打开建造菜单时，下面这几大类整类不显示，部件能摆也找不到，要另给它一个货船的分类
static const char kHidden[] = "SPACE PLANET_TECH BASE_TECH";
static void *(*gHud)(void *) = nullptr;
static void (*gMenuBuild)(char *) = nullptr;
static const int kQuickMenu = 0x1542F0, kBuildMenu = 0xAF40, kMenuNodes = 0x1C40 + 0x3C;   // 界面总管里的快捷菜单、快捷菜单里的建造菜单、建造菜单里已建好的分类条数
static std::string gMenuProblem = "还没检查";
static bool startsWith(const std::string &s, const std::string &head) { return s.compare(0, head.size(), head) == 0; }
static std::string shortId(const char *p) { return std::string(p, strnlen(p, 16)); }

// ---- 放宽摆放判定
// “太靠近飞船”“该位置不可用”这些写死在游戏代码里，表里没有。游戏不让改代码，所以改它的判定结果：
// 判定函数开头总要经导入表调用系统的栈检查，把那一格换成 nms_placeProbe；认出是它调的，就把它的返回地址换掉，
// 于是判定刚结束、预览变色和放下之前，先到 nms_placeAfter 看一眼。别处调用栈检查只多一次比较
extern "C" {
__attribute__((visibility("hidden"))) void *nms_placeCall, *nms_placeBack, *nms_placeReal;   // 要认的调用处（空为关闭）、判定函数原来的返回地址、真正的栈检查
__attribute__((visibility("hidden"))) char *nms_placeObject;                                  // 正在判定的摆放对象
__attribute__((visibility("hidden"))) int nms_placeWas;
__attribute__((visibility("hidden"))) void nms_placeProbe();
__attribute__((visibility("hidden"), used)) void nms_placeAfter();
}
// 真正的栈检查不改任何寄存器（只改比较标志），游戏里有的地方就靠这一点让 x17 等一直留着用，比如声音线程。
// 所以这里用到的都先存后还，再调用真正的那个。结果先写成 0x7F：判定函数没走到判定就返回时，由此知道要放回原值
asm(R"(
.text
.p2align 2
.private_extern _nms_placeProbe
.globl _nms_placeProbe
_nms_placeProbe:
    stp x16, x17, [sp, #-0x20]!
    str x30, [sp, #0x10]
    adrp x17, _nms_placeCall@PAGE
    ldr x17, [x17, _nms_placeCall@PAGEOFF]
    cmp x30, x17
    b.ne 1f
    ldr x17, [x29, #8]
    adrp x16, _nms_placeBack@PAGE
    str x17, [x16, _nms_placeBack@PAGEOFF]
    adrp x16, _nms_placeObject@PAGE
    str x1, [x16, _nms_placeObject@PAGEOFF]
    ldr w17, [x1, #0x368]
    adrp x16, _nms_placeWas@PAGE
    str w17, [x16, _nms_placeWas@PAGEOFF]
    mov w17, #0x7f
    str w17, [x1, #0x368]
    adr x17, 2f
    str x17, [x29, #8]
1:  adrp x16, _nms_placeReal@PAGE
    ldr x16, [x16, _nms_placeReal@PAGEOFF]
    blr x16
    ldr x30, [sp, #0x10]
    ldp x16, x17, [sp], #0x20
    ret
2:
    sub sp, sp, #0x20
    str x0, [sp]
    str q0, [sp, #0x10]
    bl _nms_placeAfter
    ldr q0, [sp, #0x10]
    ldr x0, [sp]
    add sp, sp, #0x20
    adrp x30, _nms_placeBack@PAGE
    ldr x30, [x30, _nms_placeBack@PAGEOFF]
    ret
)");
static const int kVerdict = 0x368, kVerdictText = 0x36C, kFine = 0x1A;   // 判定结果、提示文字，可以放
static const int kWire = 0xB40;                                          // 建造总设置里的电线最大长度
static struct {
    void **slot;                    // 导入表里栈检查那一格
    void *call;                     // 判定函数调用它之后的返回地址
    void (*fine)(void *, bool, int, void *);
    int (*allow)(void *, const void *, const void *);
    const void *(*product)(const void *, const void *);
    int (*canMake)(const void *, const void *);
    bool (*free)(const void *);
    char *settings;
    float wire;                     // 电线长度原值，0 表示没改过
} gPlace;
static std::string gLooseProblem = "还没检查";   // 非空时只停用“放宽摆放判定”

// 游戏只留下编号最小的那个原因，会盖住后面的。放开靠前的原因之前，把被盖住又不能放开的两项补查一遍：材料够不够、所有基地的总量到没到顶
static bool restFine(char *p, const void *entry, char *game) {
    auto at = [&](int o) { return *reinterpret_cast<uint32_t *>(p + o); };
    if (gPlace.allow(gBuildManager, entry, p) != kFine) return false;   // 这里本来就不许建这种部件，或者不在任何基地里
    bool moving = at(0xA4) == 2 && at(0x448) >= 0x80000 && (at(0x448) & 0x7FFFF) != 0x7FFFF;
    if (!(p[0xA1] & 1) && !moving) {
        for (int o : {0x550, 0x554, 0x558, 0x55C, 0x568, 0x56C, 0x570, 0x574, 0x578, 0x57C, 0x580, 0x584})
            if (at(o)) return false;   // 用的是另外指定的物品，材料不好核对
        const void *item = gPlace.product(gBuildManager, entry);
        if (item && !gPlace.canMake(game + 0xAAD0, item) && !gPlace.free(game + 0x311D00)) return false;
    }
    int parts = 0, weight = 0;
    char **bases = *reinterpret_cast<char ***>(game + 0x316E90);
    for (int i = 0, n = *reinterpret_cast<uint16_t *>(game + 0x316E8C); i < n; i++) {
        if (!bases[i]) continue;
        uint32_t type = *reinterpret_cast<uint32_t *>(bases[i] + 0x23C);
        if (type > 16 || !(0x1D043 >> type & 1)) continue;
        parts += *reinterpret_cast<int *>(bases[i] + 0x310);
        weight += *reinterpret_cast<int *>(bases[i] + 0x314);
    }
    return weight <= 0x5207 && parts <= 0x61A7;
}

// 原因编号：1 生态不对，0xB 超出范围，0x11 位置不可用，0x12 要对齐到部件，0x13 要放在地形上，0x14 要连着建筑，0x15 碰到东西，0x16 太靠近飞船，0x17 玩家挡着，0x19 地点无法访问。
// 其余的保留：留言信标、水上水下和数量（各有开关）、别人的基地和定居点、电网类型、材料、总量、要放在矿物上、护卫舰连接
static bool mayPlace(char *p, int why) {
    if (why != 1 && why != 0xB && why != 0x19 && !(why >= 0x11 && why <= 0x17)) return false;
    char **ref = *reinterpret_cast<char ***>(p + 0xA8), *entry = ref ? *ref : nullptr, *game = G.gameState(G.app);
    if (!entry || !game || entry[kHull]) return false;
    uint16_t base = *reinterpret_cast<uint16_t *>(p + 0x444);
    if (base != 0xFFFF) {
        char **bases = *reinterpret_cast<char ***>(game + 0x316E90);
        if (base >= *reinterpret_cast<uint32_t *>(game + 0x316E8C) || !bases[base]) return false;
        if ((*reinterpret_cast<uint32_t *>(bases[base] + 0x23C) & ~3u) == 0xC) return false;   // 护卫舰：拼错了会断开，不碰
    }
    std::string id = shortId(entry + kPartId);
    if ((id == "BASE_FLAG" || id == "SB_BEACON") && (why == 0xB || why == 0x19)) return false;   // 基地电脑只放宽飞船、玩家这类
    return why >= 0x11 || restFine(p, entry, game);
}

void nms_placeAfter() {
    char *p = nms_placeObject;
    int &why = *reinterpret_cast<int *>(p + kVerdict);
    if (why == 0x7F) why = nms_placeWas;
    else if (mayPlace(p, why)) gPlace.fine(p, true, kFine, p + kVerdictText);
}

// 找到判定函数开头调用栈检查的地方：先存好 x29、x30，再 adrp x16；ldr x16, [x16, #格]；blr x16
static void checkLoose() {
    std::string lost;
    auto get = [&](const char *name) {
        void *p = dlsym(RTLD_DEFAULT, name);
        if (!p) lost = "游戏里找不到摆放判定相关的函数";
        return p;
    };
    auto *judge = static_cast<uint32_t *>(get("_ZN22cGcBaseBuildingManager19UpdatePlacementModeER30cGcBaseBuildingPlayerPlacementf"));
    void *fine = get("_ZN30cGcBaseBuildingPlayerPlacement16SetValidPositionEb23eInvalidPlacementReasonRNS_25sInvalidPlacementMetadataE");
    void *place = get("_ZN22cGcBaseBuildingManager21CheckPlacementAllowedER30cGcBaseBuildingPlayerPlacement");
    gPlace.fine = reinterpret_cast<decltype(gPlace.fine)>(fine);
    gPlace.allow = reinterpret_cast<decltype(gPlace.allow)>(get("_ZN22cGcBaseBuildingManager23CanGenerallyBuildObjectEPK20cGcBaseBuildingEntryRK10cTkVector3"));
    gPlace.product = reinterpret_cast<decltype(gPlace.product)>(get("_ZNK22cGcBaseBuildingManager10GetProductERK20cGcBaseBuildingEntry"));
    gPlace.canMake = reinterpret_cast<decltype(gPlace.canMake)>(get("_ZNK14cGcPlayerState15GetNumBuildableERK14cGcProductData"));
    gPlace.free = reinterpret_cast<decltype(gPlace.free)>(get("_ZNK21cGcDifficultySettings14IsCraftingFreeEv"));
    gPlace.settings = static_cast<char *>(get("gGcBuildingGlobals"));
    void *real = dlsym(RTLD_DEFAULT, "__chkstk_darwin");
    gLooseProblem = !gBuildProblem.empty() ? gBuildProblem : !real ? "系统里找不到栈检查函数" : lost;
    if (!gLooseProblem.empty()) return;
    bool framed = false;
    for (int i = 0; i < 16 && !gPlace.call; i++) {
        framed = framed || (i && (judge[i] & 0xFFC003FF) == 0x910003FD && (judge[i - 1] & 0xFFC07FFF) == 0xA9007BFD && (judge[i] >> 10 & 0xFFF) == (judge[i - 1] >> 15 & 0x7F) * 8);
        if ((judge[i] & 0x9F00001F) != 0x90000010 || (judge[i + 1] & 0xFFC003FF) != 0xF9400210 || judge[i + 2] != 0xD63F0200) continue;
        int64_t pages = static_cast<int64_t>(static_cast<uint64_t>((judge[i] >> 5 & 0x7FFFF) << 2 | (judge[i] >> 29 & 3)) << 43) >> 43;
        gPlace.slot = reinterpret_cast<void **>((reinterpret_cast<intptr_t>(judge + i) & ~intptr_t(0xFFF)) + pages * 4096 + (judge[i + 1] >> 10 & 0xFFF) * 8);
        gPlace.call = judge + i + 3;
    }
    void *now = nullptr;
    if (!gPlace.call || !framed || !peekMemory(gPlace.slot, &now, 8) || now != real) { gLooseProblem = "摆放判定的开头变了"; return; }
    if (getenv("NMS_LIVE_MOCK")) return;
    auto need = [&](void *fn, int bytes, std::initializer_list<uint32_t> want, const char *what) {
        for (uint32_t v : want)
            if (!contains(fn, bytes / 4, v)) gLooseProblem = std::string(what) + "的位置对不上";
    };
    need(judge, 0x330, {0x52800328, 0xB9036A68}, "判定结果");             // 开始判定时先写 0x19
    need(fine, 0x78, {0x52800348, 0xB9036808, 0x390DB01F, 0x390FAC1F, 0xB903EC1F}, "判定结果");
    need(place, 0x11D8, {0x79488A75, 0xF9405668, 0x39428668, 0xB9444A68, 0xF942AE61, 0x9115A269}, "摆放对象");
    need(place, 0x11D8, {0x52955A08, 0x914C4408, 0x91340100}, "材料核对");
    need(place, 0x11D8, {0x914C5808, 0x795D1916, 0xF9474908, 0xB9423D09, 0x529A087A, 0x72A0003A, 0xB9431509, 0xB9431108, 0x528A40E8, 0x528C34E8}, "基地总量");
    need(place, 0x11D8, {0xBD4B42A1}, "电线长度");
}

// ---------------------------------------------------------------- 大鹦鹉螺下潜、上浮速度
// 按住下潜或上浮键时的推力是载具全局参数里的两个固定值，全游戏只有潜艇操控一处读它们；阻力与速度成正比，所以稳定速度与推力成正比。
// 上浮还受潜艇自身的最高速度限制（到七成就开始减推力），前进也用同一个上限，所以只在正在上浮的那几帧把它放开，松开就还原。
constexpr int kPush[2] = {0xE0C, 0xE18}, kDiveMost = 100000;   // 下潜、上浮
constexpr float kPushUsual[2] = {85.2f, 61.5f};   // 原值下的稳定速度（ku/小时）：下潜是实测，上浮按同一阻力算出
constexpr int kSubData = 0x40, kSubInput = 0x168C, kSubTop = 0x388, kSubThrust = 0x390;   // 载具组件里：参数表、升降输入（下潜 -1，上浮 1，已平滑）；参数表里：最高速度（米/秒）、水下推力（只有潜艇大于 0）
static float *gPush[2] = {}, gPushWas[2] = {}, gPushTo[2] = {};   // gPushTo 为 0 表示原速
static float *gTop = nullptr, gTopWas = 0;   // 正放开着的那个上限
static int (*gSubCount)() = nullptr;
static char *(*gSubAt)(int) = nullptr;
static std::string gDiveProblem = "还没核对";

static void checkDive() {
    auto *all = static_cast<char *>(dlsym(RTLD_DEFAULT, "gGcVehicleGlobals"));
    auto *fn = static_cast<uint32_t *>(dlsym(RTLD_DEFAULT, "_ZN19cGcVehicleComponent23UpdateUnderwaterControlERK10cTkVector2RfS3_S3_f"));
    void *control = dlsym(RTLD_DEFAULT, "_ZN19cGcVehicleComponent13UpdateControlEf");
    gSubCount = reinterpret_cast<decltype(gSubCount)>(dlsym(RTLD_DEFAULT, "_ZN16cTkComponentPoolI19cGcVehicleComponentE16GetNumComponentsEv"));
    gSubAt = reinterpret_cast<decltype(gSubAt)>(dlsym(RTLD_DEFAULT, "_ZN16cTkComponentPoolI19cGcVehicleComponentE12GetComponentEi"));
    if (!all || !fn || !control || !gSubCount || !gSubAt) { gDiveProblem = "找不到潜艇操控相关的位置"; return; }
    if (!getenv("NMS_LIVE_MOCK")) {
        bool same = fn[0xBC8 / 4] == 0xBD4E0F21 && fn[0xB4C / 4] == 0x91386328 && fn[0x89C / 4] == 0xF9402268 && fn[0x8A4 / 4] == 0x52807109;   // 下潜推力、上浮推力、参数表、最高速度
        if (!same || !contains(control, 0x1400 / 4, 0xBD168E60) || !contains(control, 0x1400 / 4, 0xBD439100)) { gDiveProblem = "潜艇操控的代码变了"; return; }   // 升降输入、水下推力
    }
    for (int k = 0; k < 2; k++) gPush[k] = reinterpret_cast<float *>(all + kPush[k]);
    gDiveProblem.clear();
}

static void topBack() {
    float now;
    if (gTop && peekMemory(gTop, &now, 4) && now != gTopWas) *gTop = gTopWas;
    gTop = nullptr;
}

// 每帧：正在上浮就放开最高速度，否则还原
static void riseFrame() {
    if (!(gPushTo[1] > kPushUsual[1])) { if (gTop) topBack(); return; }
    float *top = nullptr;
    for (int i = 0, n = std::min(gSubCount(), 64); i < n && !top; i++) {
        char *sub = gSubAt(i), *data = nullptr;
        float input, thrust;
        if (sub && peekMemory(sub + kSubInput, &input, 4) && input > 0.02f && peekMemory(sub + kSubData, &data, 8) && data && peekMemory(data + kSubThrust, &thrust, 4) && thrust > 0) top = reinterpret_cast<float *>(data + kSubTop);
    }
    if (top != gTop) {
        topBack();
        float was;
        if (!top || !peekMemory(top, &was, 4) || !(was > 0.1f && was < 10000) || !writable(top)) return;
        gTop = top;
        gTopWas = was;
    }
    if (gTop) *gTop = std::max(gTopWas, gPushTo[1] / 3.6f / 0.6f);
}

// speed 为 0 还原，小于 0 只查看；up 为 1 改上浮
static std::string setDive(int up, int speed) {
    if (!gDiveProblem.empty()) return fail("潜艇升降速度与当前游戏版本不兼容：" + gDiveProblem);
    for (int k = 0; k < 2 && !gPushWas[k]; k++) {
        if (!(*gPush[k] > 0.01f && *gPush[k] < 10000)) return fail("潜艇推力读出来不对，没有改动");
        gPushWas[k] = *gPush[k];
    }
    if (speed >= 0) {
        gPushTo[up] = speed;
        *gPush[up] = speed ? gPushWas[up] * (speed / kPushUsual[up]) : gPushWas[up];
        riseFrame();
    }
    char out[200];
    auto now = [](int k) { return *gPush[k] / gPushWas[k] * kPushUsual[k]; };
    snprintf(out, sizeof out, "{\"ok\":true,\"speed\":[%.0f,%.0f],\"usual\":[%s,%s]}", now(0), now(1), *gPush[0] == gPushWas[0] ? "true" : "false", *gPush[1] == gPushWas[1] ? "true" : "false");
    if (speed >= 0) say("潜艇升降速度：%s", out);
    return out;
}

// 返回空表示办好了
static std::string setLoose(bool on) {
    float &wire = *reinterpret_cast<float *>(gPlace.settings + kWire);
    if (on && *gPlace.slot != reinterpret_cast<void *>(nms_placeProbe)) {   // 只换一次，之后开关只看 nms_placeCall
        nms_placeReal = *gPlace.slot;
        mach_vm_address_t page = reinterpret_cast<mach_vm_address_t>(gPlace.slot) & ~mach_vm_address_t(vm_page_size - 1);
        bool shut = !writable(gPlace.slot);
        if (shut && mach_vm_protect(mach_task_self(), page, vm_page_size, false, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) != KERN_SUCCESS) return "系统不让接入摆放判定";
        __atomic_store_n(gPlace.slot, reinterpret_cast<void *>(nms_placeProbe), __ATOMIC_RELEASE);
        if (shut) mach_vm_protect(mach_task_self(), page, vm_page_size, false, VM_PROT_READ);
    }
    if (on && !gPlace.wire && wire > 1 && wire < 10000) gPlace.wire = wire, wire = 100000;
    if (!on && gPlace.wire) wire = gPlace.wire, gPlace.wire = 0;
    __atomic_store_n(&nms_placeCall, on ? gPlace.call : nullptr, __ATOMIC_RELEASE);
    return "";
}

static void checkBuild() {
    std::string lost;
    auto get = [&](const char *name) {
        void *p = dlsym(RTLD_DEFAULT, name);
        if (!p) lost = "游戏里找不到建造相关的函数";
        return p;
    };
    gBuildManager = static_cast<char *>(get("_ZN22cGcBaseBuildingManager20mBaseBuildingManagerE"));
    void *load = get("_ZN22cGcBaseBuildingManager9ConstructEv"), *allow = get("_ZN22cGcBaseBuildingManager23CanGenerallyBuildObjectEPK20cGcBaseBuildingEntryRK10cTkVector3");
    void *place = get("_ZN22cGcBaseBuildingManager21CheckPlacementAllowedER30cGcBaseBuildingPlayerPlacement"), *surface = get("_ZNK22cGcBaseBuildingManager26CheckSurfacePlacementRulesER30cGcBaseBuildingPlayerPlacementRK15cTkContactPoint");
    void *hold = get("_ZN30cGcBaseBuildingPlayerPlacement21UpdateLoadPlaceholderEv"), *limit = get("_ZN16BaseObjectLimits12UpdateLimitsEPK20cGcBaseBuildingEntryRK9cTkBigPos9BaseIndex");
    void *erase = get("_ZN22cGcBaseBuildingManager24DeleteBaseBuildingObjectEP21cGcBaseBuildingObjectRN5TkStd17TkVectorExtentionINS_18sDeletedBaseObjectENS2_13DefaultConfigILin1EEENS2_9tk_vectorIS4_Lin1ENS2_17null_stack_bufferEEEEE");
    gBuildProblem = lost;
    if (!lost.empty() || getenv("NMS_LIVE_MOCK")) return;
    auto need = [&](void *fn, int bytes, std::initializer_list<uint32_t> want, const char *what) {
        for (uint32_t v : want)
            if (!contains(fn, bytes / 4, v)) gBuildProblem = std::string(what) + "的位置对不上";
    };
    // 开局载入时：表的位置、条数、每条多大，默认配色和材质怎么填
    need(load, 0x9B0, {0xF9400000 | kBuildTable / 8 << 10 | 19 << 5 | 8, 0xF9400000 | kParts / 8 << 10 | 8 << 5 | 8, 0xB9400000 | (kParts + 8) / 4 << 10 | 8 << 5 | 24,
                       0x52800000 | kPartSize << 5 | 26, 0x39400000 | 0x298 << 10 | 28 << 5 | 8, 0x39400000 | 0x299 << 10 | 28 << 5 | 8, 0xF9400000 | kColours / 8 << 10 | 8 << 5 | 9,
                       0xF9400000 | kMaterials / 8 << 10 | 8 << 5 | 9, 0xF8400C00 | kPartColours << 12 | 8 << 5 | 9, 0x91000000 | kPartMaterials << 10 | 28 << 5 | 8}, "建造表");
    need(allow, 0x348, {0x39400000 | 0x28F << 10 | 20 << 5 | 9, 0x39400000 | 0x291 << 10 | 20 << 5 | 15, 0x39400000 | 0x294 << 10 | 20 << 5 | 9, 0x39400000 | 0x295 << 10 | 20 << 5 | 10,
                        0x39400000 | 0x296 << 10 | 20 << 5 | 11, 0x39400000 | 0x28D << 10 | 20 << 5 | 17}, "摆放地点");
    need(place, 0x11D8, {0x39400000 | 0x297 << 10 | 8 << 5 | 9, 0x39400000 | 0x28C << 10 | 8 << 5 | 8}, "水上水下");
    need(surface, 0x408, {0x39400000 | 0x2A8 << 10 | 24 << 5 | 8, 0x39400000 | 0x2A9 << 10 | 24 << 5 | 8}, "放置规则");
    need(hold, 0x644, {0x39400000 | 0x29C << 10 | 8 << 5 | 8}, "缩放");
    need(erase, 0x270, {0x39400000 | 0x2AC << 10 | 8 << 5 | 23}, "附着规则");
    need(limit, 0x78C, {0xB9400000 | kRegionLimit / 4 << 10 | 1 << 5 | 8, 0xB9400000 | kPlanetLimit / 4 << 10 | 1 << 5 | 8, 0x91000000 | 0x25C << 10 | 21 << 5 | 9, 0x91000000 | 0x270 << 10 | 21 << 5 | 8,
                        0x91000000 | 0x254 << 10 | 21 << 5 | 8}, "数量上限");
}

static bool keeps(const char *list, const std::string &id, const std::string &groups, bool hull) {
    for (const char *p = list; *p;) {
        size_t n = strcspn(p, " ");
        std::string w(p, n);
        if (w == "@" ? hull : w[0] == '#' ? groups.find(" " + w.substr(1) + " ") != std::string::npos : w.back() == '*' ? startsWith(id, w.substr(0, n - 1)) : w == id) return true;
        p += n + (p[n] == ' ');
    }
    return false;
}

// 按打开的开关，从原来的一条算出应有的样子。返回哪些开关改到了它
static int applyBuild(char *part, const char *was, int on, int times, const std::string &groups, const char *colours, const char *materials) {
    std::string id = shortId(was + kPartId);
    int hit = 0;
    for (auto &r : kBuildRules) {
        int32_t v = 0, to = r.value;
        memcpy(&v, was + r.at, r.size);
        if (!(on >> r.kind & 1) || v == to || keeps(r.keep, id, groups, was[kHull]) || (r.only && !keeps(r.only, id, groups, was[kHull]))) continue;
        if (r.kind == 3 && r.at == kRegionLimit && (startsWith(id, "GARAGE_") || id == "SUMMON_GARAGE" || id == "BUILDSIGNAL" || id == "BUILDBEACON" || id == "BUILDSAVE")) to = 9;   // 野外设施只放宽，不取消
        memcpy(part + r.at, &to, r.size);
        hit |= 1 << r.kind;
        // 原本不能换色、换材质的部件没有可选的一组，像游戏开局那样补上默认的
        static const char none[32] = {};
        if (r.at == 0x298 && colours && !memcmp(was + kPartColours, none, 32)) memcpy(part + kPartColours, colours, 32);
        if (r.at == 0x299 && materials && !memcmp(was + kPartMaterials, none, 32)) memcpy(part + kPartMaterials, materials, 32);
    }
    for (auto &t : kTimesParts)
        if (times > 1 && id == t.id) {
            int32_t v;
            memcpy(&v, part + t.at, 4);
            int64_t to = int64_t(v) * times;
            v = static_cast<int32_t>(t.at == kStore ? std::max<int64_t>(v, std::min<int64_t>(to, kStoreMost)) : to);
            memcpy(part + t.at, &v, 4);
        }
    return hit;
}

// 能摆上货船、但货船菜单里整类被藏起来的，返回该给它加的大类和小类；空表示不用加
struct Group { const char *top, *sub; };
static Group moreGroup(const char *part, const char *was, int on, const std::string &groups, const std::string &tops) {
    std::string id = shortId(was + kPartId);
    bool extra = keeps(TO_SHIP, id, groups, false);
    if (!(on >> (extra ? 8 : 0) & 1) || !part[0x28F] || !part[0x2AF] || was[kHull] || tops.empty()) return {};
    for (size_t i = 0, n; i < tops.size(); i += n + 1) {
        n = tops.find(' ', i) - i;
        if (!keeps(kHidden, tops.substr(i, n), "", false)) return {};
    }
    if (startsWith(id, "CONTAINER")) return {"FREIGHT_LEGACY", "FREIGHTERLEGACY"};
    if (startsWith(id, "PLANT")) return {"FREIGHTER_BIO", "FRE_PLANTS"};
    return {"FREIGHTER_TECH", "FRE_TECH_OTHER"};
}

// 游戏给每个部件的每个分组记了一份索引，分组变了就让它照自己重生时的做法重建一次
static void rebuildMenu() {
    char *hud = static_cast<char *>(gHud(G.app)), *menu = hud ? hud + kQuickMenu + kBuildMenu : nullptr;
    int32_t nodes = 0;
    if (menu && peekMemory(menu + kMenuNodes, &nodes, 4) && nodes > 1 && nodes < 100000) gMenuBuild(menu);   // 还没建过的，等游戏自己建
}

static void checkMenu() {
    auto get = [](const char *name) { return static_cast<uint32_t *>(dlsym(RTLD_DEFAULT, name)); };
    uint32_t *hud = get("_ZN13cGcHUDManager7PrepareEv"), *quick = get("_ZN12cGcQuickMenu7PrepareEv"), *menu = get("_ZN12cGcBuildMenu7PrepareEv"), *build = get("_ZN12cGcBuildMenu19BuildBuildingGroupsEv");
    gHud = reinterpret_cast<decltype(gHud)>(get("_ZN14cGcApplication13GetHUDManagerEv"));
    gMenuBuild = reinterpret_cast<decltype(gMenuBuild)>(build);
    if (!hud || !quick || !menu || !build || !gHud) { gMenuProblem = "游戏里找不到建造菜单"; return; }
    // 总管准备快捷菜单、快捷菜单准备建造菜单时，正好把各自的位置算出来：调用前两条指令要一模一样
    auto calls = [](uint32_t *fn, int words, uint32_t *to, uint32_t a, uint32_t b) {
        for (int i = 2; i < words; i++)
            if (fn[i] >> 26 == 0x25 && fn + i + (static_cast<int32_t>(fn[i] << 6) >> 6) == to) return fn[i - 2] == a && fn[i - 1] == b;
        return false;
    };
    if (!getenv("NMS_LIVE_MOCK") && !(calls(hud, 0x400, quick, 0x91400000 | (kQuickMenu >> 12) << 10 | 19 << 5 | 8, 0x91000000 | (kQuickMenu & 0xFFF) << 10 | 8 << 5) &&
        calls(quick, 0x40, menu, 0x52800000 | kBuildMenu << 5 | 8, 0x8B080260) && contains(build, 0x20, 0x52800000 | 0x1C40 << 5 | 23))) {
        gMenuProblem = "建造菜单的位置对不上";
        return;
    }
    gMenuProblem.clear();
}

// 原表里没有的问题在这里查出来，查不过就不碰它
static std::string backupBuild(char *parts, int n) {
    std::string raw(static_cast<size_t>(n) * kPartSize, 0);
    if (!peekMemory(parts, &raw[0], raw.size()) || !writable(parts) || !writable(parts + raw.size() - 1)) return "建造表读写不了";
    for (int i = 0; i < n; i++) {
        const char *p = raw.data() + i * kPartSize;
        std::string id = shortId(p + kPartId);
        bool good = !id.empty();
        for (char c : id) good = good && c > ' ' && c < 127;
        for (int k = kFirstFlag; k <= kLastFlag; k++) good = good && static_cast<unsigned char>(p[k]) < 2;
        for (int k : {0x254, 0x25C, 0x270, kPlanetLimit, kRegionLimit}) { int32_t v; memcpy(&v, p + k, 4); good = good && v >= 0 && v < 100000; }
        for (int k : {kDecoration, kBiome, kHotspot}) { int32_t v; memcpy(&v, p + k, 4); good = good && v >= 0 && v < 64; }
        int32_t groups; memcpy(&groups, p + kPartGroups + 8, 4);
        if (!good || groups < 0 || groups > 64) return "建造表的内容认不出来";
    }
    gBuildBackup.swap(raw);
    gBuildFrom = parts;
    gBuildOn = 0;
    gBuildTimes = 1;
    gMoreGroups.clear();
    gLinkCount = 0;
    gLinkLost.clear();
    for (int i = 0; i < n; i++) {
        const char *p = gBuildBackup.data() + i * kPartSize;
        std::string id = shortId(p + kPartId);
        bool crop = keeps(CROPS, id, "", false);
        if (!crop && id != "U_BIOGENERATOR") continue;
        struct { char *ptr; int32_t size; } links;
        memcpy(&links, p + kLinks, 12);
        for (int k = 0; k < links.size && k < 4 && gLinkCount < 64; k++) {
            char *at = links.ptr + k * kLinkSize + (crop ? kLinkReach : kLinkRate);
            int32_t v;
            float f;
            bool good = peekMemory(at, &v, 4) && writable(at);
            memcpy(&f, &v, 4);
            if (good && (crop ? f > 0 && f < 10000 : v > 0 && v < 100000)) gLinks[gLinkCount++] = {reinterpret_cast<int32_t *>(at), v, crop};
            else gLinkLost = crop ? "作物的水电连接距离读不出来，没有加长" : "生物发电机的产量读不出来，没有加倍";
        }
    }
    return "";
}

// on 为负时只查看
static std::string setBuild(int on, int times) {
    if (!gBuildProblem.empty()) return fail("建造互通与当前游戏版本不兼容，已停用：" + gBuildProblem);
    char *table = nullptr;
    struct { char *ptr; int32_t size; } parts{}, colours{}, materials{};
    if (!peekMemory(gBuildManager + kBuildTable, &table, 8) || !table || !peekMemory(table + kParts, &parts, 12) || !parts.ptr || parts.size < 1 || parts.size > 20000) return fail("游戏还没载入建造表，稍后再试");
    peekMemory(table + kColours, &colours, 12);
    peekMemory(table + kMaterials, &materials, 12);
    if (gBuildFrom != parts.ptr || gBuildBackup.size() != static_cast<size_t>(parts.size) * kPartSize) {   // 第一次，或者游戏重新载入过
        std::string bad = backupBuild(parts.ptr, parts.size);
        if (!bad.empty()) return fail(bad + "，没有改动任何东西");
        memset(gBuildParts, 0, sizeof gBuildParts);
    }
    if (on < 0 && times > 0) on = gBuildOn;
    if (times < 1) times = gBuildTimes;
    if (on >= 0) {
        bool loose = on >> kLoose & 1;
        std::string bad = !loose && !gPlace.wire && !nms_placeCall ? "" : !gLooseProblem.empty() ? "放宽摆放判定与当前游戏版本不兼容，已停用：" + gLooseProblem : setLoose(loose);
        if (!bad.empty()) return fail(bad + "。没有改动任何东西");
    }
    bool first = !*std::max_element(gBuildParts, gBuildParts + kBuildKinds);
    if (on >= 0 || first) {
        char usual[2][32];
        const char *paint = colours.size > 0 && peekMemory(colours.ptr, usual[0], 32) ? usual[0] : nullptr, *stuff = materials.size > 0 && peekMemory(materials.ptr, usual[1], 32) ? usual[1] : nullptr;
        bool moved = false;
        for (int i = 0; i < parts.size; i++) {
            const char *was = gBuildBackup.data() + i * kPartSize;
            struct { char *ptr; int32_t size; } g;
            memcpy(&g, was + kPartGroups, 12);
            std::string groups = " ", tops;
            for (int k = 0; k < g.size; k++) {
                char name[kPartGroupSize];
                if (peekMemory(g.ptr + k * kPartGroupSize, name, sizeof name)) groups += shortId(name + 16) + " ", tops += shortId(name) + " ";
            }
            char now[kPartSize];
            memcpy(now, was, sizeof now);
            if (first) {
                int hit = applyBuild(now, was, (1 << kBuildKinds) - 1, 1, groups, paint, stuff);
                if (moreGroup(now, was, (1 << kBuildKinds) - 1, groups, tops).top) hit |= keeps(TO_SHIP, shortId(was + kPartId), groups, false) ? 1 << 8 : 1;
                for (int k = 0; k < kBuildKinds; k++) gBuildParts[k] += hit >> k & 1;
                memcpy(now, was, sizeof now);
            }
            if (on < 0) continue;
            applyBuild(now, was, on, times, groups, paint, stuff);
            char *part = parts.ptr + i * kPartSize;
            memcpy(part + kPartColours, now + kPartColours, 32);
            memcpy(part + kPartMaterials, now + kPartMaterials, 32);
            for (auto &r : kBuildRules)
                if (memcmp(part + r.at, now + r.at, r.size)) memcpy(part + r.at, now + r.at, r.size);
            for (auto &t : kTimesParts)
                if (memcmp(part + t.at, now + t.at, 4)) memcpy(part + t.at, now + t.at, 4);
            // 表里标着这份名单不归游戏释放时才换；退回时先减条数再换回指针
            Group more = gMenuProblem.empty() && was[kPartGroups + 12] == 1 ? moreGroup(now, was, on, groups, tops) : Group{};
            char *&own = gMoreGroups[i];
            if (more.top && !own) {
                own = static_cast<char *>(calloc(g.size + 1, kPartGroupSize));
                if (!own || !peekMemory(g.ptr, own, g.size * kPartGroupSize)) return fail("建造表的分组读不出来");
                strncpy(own + g.size * kPartGroupSize, more.top, 16);
                strncpy(own + g.size * kPartGroupSize + 16, more.sub, 16);
            }
            char *list = more.top ? own : g.ptr;
            int32_t size = g.size + (more.top ? 1 : 0);
            if (memcmp(part + kPartGroups, &list, 8)) {
                if (!more.top) memcpy(part + kPartGroups + 8, &size, 4);
                memcpy(part + kPartGroups, &list, 8);
                memcpy(part + kPartGroups + 8, &size, 4);
                moved = true;
            }
        }
        if (on >= 0) {
            for (int k = 0; k < gLinkCount; k++) *gLinks[k].at = !gLinks[k].crop ? gLinks[k].was * times : on >> 7 & 1 ? 0x42C80000 : gLinks[k].was;   // 0x42C80000 是小数 100
            if (moved) rebuildMenu();
            if (on != gBuildOn || times != gBuildTimes) say("建造互通：开关 %d，产量 %d 倍", on, times);
            gBuildOn = on;
            gBuildTimes = times;
        }
    }
    std::string out = "{\"ok\":true,\"on\":" + std::to_string(gBuildOn) + ",\"total\":" + std::to_string(parts.size) + ",\"parts\":[";
    for (int k = 0; k < kBuildKinds; k++) out += (k ? "," : "") + std::to_string(gBuildParts[k]);
    return out + "],\"times\":" + std::to_string(gBuildTimes) + ",\"loose\":" + quote(gLooseProblem) + ",\"menu\":" + quote(gMenuProblem) + ",\"lost\":" + quote(gLinkLost) + "}";
}

// ---- 单艘护卫舰的部件上限
// 拼装界面每帧现读全局参数里的这个数，数量到了就不让完成。改它立刻生效，不影响已经摆好的
static int32_t *gShipLimit, gShipUsual;
static std::string gShipProblem = "还没检查";
static const int kShipLimit = 0x468, kShipMost = 100000;

static void checkShip() {
    auto *all = static_cast<char *>(dlsym(RTLD_DEFAULT, "gGcBuildableShipGlobals"));
    void *read = dlsym(RTLD_DEFAULT, "_ZNK12cGcBuildMenu26GetCorvetteComplexityLimitEv");
    if (!all || !read) { gShipProblem = "找不到护卫舰的部件上限"; return; }
    auto *at = reinterpret_cast<int32_t *>(all + kShipLimit);
    if (!getenv("NMS_LIVE_MOCK") && !contains(read, 4, 0xB9400000 | kShipLimit / 4 << 10 | 8 << 5)) { gShipProblem = "护卫舰部件上限的位置对不上"; return; }
    if (reinterpret_cast<int (*)(void *)>(read)(nullptr) != *at || *at < 1 || *at > kShipMost || !writable(at)) { gShipProblem = "护卫舰的部件上限读出来不对"; return; }   // 这个函数只读全局参数，不用菜单
    gShipLimit = at;
    gShipProblem.clear();
}

// limit 为 0 还原，小于 0 只查看
static std::string setShip(int limit) {
    if (!gShipProblem.empty()) return fail("护卫舰部件上限与当前游戏版本不兼容，已停用：" + gShipProblem);
    if (!gShipUsual) gShipUsual = *gShipLimit;   // 游戏载入参数比模块晚，所以第一次用到时才记原值
    if (limit >= 0) *gShipLimit = limit ? limit : gShipUsual, say("单艘护卫舰部件上限：%d", *gShipLimit);
    return "{\"ok\":true,\"limit\":" + std::to_string(*gShipLimit) + ",\"usual\":" + std::to_string(gShipUsual) + "}";
}

// ---------------------------------------------------------------- 本机网页服务
static int gPort = 17777;

static std::string status() {
    char b[512];
    snprintf(b, sizeof b, "{\"ok\":%s,\"frames\":%llu,\"thread\":%llu,\"threadChanges\":%llu,\"playerOffset\":%d,\"inventoryOffset\":%d,\"textInput\":%s,\"chatInput\":%s,\"error\":",
             gProblem.empty() ? "true" : "false", gFrames.load(), gThread.load(), gThreadChanges.load(), gPlayerOffset, gInventoryOffset,
             gTextProblem.empty() ? "true" : "false", gTextProblem.empty() && gChatProblem.empty() ? "true" : "false");
    return b + quote(gProblem) + "}";
}

static std::string decode(const std::string &s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
            r += static_cast<char>(strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else r += s[i] == '+' ? ' ' : s[i];
    }
    return r;
}

static bool sendAll(int fd, const std::string &s) {
    for (size_t o = 0; o < s.size();) {
        ssize_t n = write(fd, s.data() + o, s.size() - o);
        if (n <= 0) return false;
        o += n;
    }
    return true;
}

static void reply(int fd, int code, const char *type, const std::string &body) {
    char h[320];
    snprintf(h, sizeof h, "HTTP/1.1 %d X\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n"
             "X-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n", code, type, body.size());
    if (sendAll(fd, h)) sendAll(fd, body);   // 模型文件有几十兆，不和头拼在一起再抄一遍
}

// 面板上弹出的报错也写进日志，事后查得到。面板会不停刷新，同一处刷出的同一个报错只记一次，直到它恢复正常
static void noteFail(const std::string &path, bool post, const std::string &body) {
    static std::mutex m;
    static auto &last = *new std::map<std::string, std::string>;   // 故意不释放：游戏退出时别的线程可能还在用
    std::lock_guard<std::mutex> g(m);
    bool failed = !body.compare(0, 11, "{\"ok\":false");
    if (failed && (post || last[path] != body)) say("面板报错 %s：%s", path.c_str(), body.substr(0, 400).c_str());
    if (!post) last[path] = failed ? body : "";
}

static bool readFile(const char *name, std::string &b) {
    FILE *f = fopen((std::string(getenv("NMS_LIVE_ROOT") ?: ".") + "/web/" + name).c_str(), "rb");
    if (!f) return false;
    char buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) b.append(buf, n);
    fclose(f);
    return true;
}

static void serveFile(int fd, const char *name, const char *type) {
    std::string b;
    if (!readFile(name, b)) return reply(fd, 404, "text/plain", std::string("缺少文件 ") + name);
    reply(fd, 200, type, b);
}

// 画飞船要用的模型和贴图：直接从游戏安装目录里的资源包取，只读
static void serveGame(int fd, const std::string &name) {
    std::string b, why;
    if (!gameFile(name, b, why)) return reply(fd, 404, "text/plain", why);
    reply(fd, 200, "application/octet-stream", b);
}

// 物品库里的全部编号，顺序与文件一致。每条都以 [" 开头，这两个字符不会出现在别处
static std::vector<std::string> itemIds() {
    std::string b;
    std::vector<std::string> r;
    readFile("items.json", b);
    for (size_t i = b.find("[\""); i != std::string::npos; i = b.find("[\"", i + 2)) r.push_back(b.substr(i + 2, b.find('"', i + 2) - i - 2));
    return r;
}

static void handle(int fd) {
    std::string req;
    char buf[4096];
    while (req.find("\r\n\r\n") == std::string::npos && req.size() < 16384) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0) return;
        req.append(buf, n);
    }
    size_t a = req.find(' '), b = req.find(' ', a + 1);
    if (a == std::string::npos || b == std::string::npos) return;
    std::string method = req.substr(0, a), url = req.substr(a + 1, b - a - 1), head = req;
    for (auto &c : head) c = tolower(c);
    // 只接受本机网页自己发来的请求，别的网站没法借浏览器来改背包
    std::string port = std::to_string(gPort);
    if (head.find("\r\nhost: 127.0.0.1:" + port + "\r\n") == std::string::npos &&
        head.find("\r\nhost: localhost:" + port + "\r\n") == std::string::npos)
        return reply(fd, 403, "text/plain", "只允许本机访问");
    std::string path = url.substr(0, url.find('?'));
    Args args;
    for (size_t i = url.find('?'); i != std::string::npos && i + 1 < url.size();) {
        size_t e = url.find('&', i + 1);
        std::string kv = url.substr(i + 1, e == std::string::npos ? e : e - i - 1);
        size_t q = kv.find('=');
        if (q != std::string::npos) args[decode(kv.substr(0, q))] = decode(kv.substr(q + 1));
        i = e;
    }
    const char *json = "application/json";
    if (method == "GET" && path == "/") return serveFile(fd, "index.html", "text/html");
    if (method == "GET" && path == "/items.json") return serveFile(fd, "items.json", json);
    if (method == "GET" && path == "/ship.html") return serveFile(fd, "ship.html", "text/html");
    for (const char *code : {"/nms.js", "/ship.js", "/wreck.js"}) if (method == "GET" && path == code) return serveFile(fd, code + 1, "text/javascript");
    if (method == "GET" && !path.compare(0, 6, "/game/")) return serveGame(fd, path.substr(6));
    if (method == "GET" && path == "/api/status") return reply(fd, 200, json, status());
    bool set = path == "/api/set", del = path == "/api/remove", boost = path == "/api/boost", more = path == "/api/expand", mend = path == "/api/repair", cash = path == "/api/money", lock = path == "/api/lock";
    bool state = path == "/api/state", fit = path == "/api/fits", rolls = path == "/api/rolls", hot = path == "/api/hotspots", seek = path == "/api/seek", wreck = path == "/api/wreck", forge = path == "/api/forge", build = path == "/api/build", ship = path == "/api/ship", dive = path == "/api/dive", stars = path == "/api/galaxies";
    int on = -1;
    if (!(method == "GET" && (state || fit || rolls || hot || seek || wreck || forge || build || ship || dive || stars)) && !(method == "POST" && (set || del || boost || more || mend || cash || lock || seek || wreck || forge || build || ship || dive))) return reply(fd, 404, "text/plain", "没有这个地址");
    if (method == "POST" && head.find("\r\nx-nms-live: 1\r\n") == std::string::npos) return reply(fd, 403, "text/plain", "缺少面板标记");
    auto answer = [&](const std::string &body) { noteFail(path, method == "POST", body); reply(fd, 200, json, body); };
    if (!gProblem.empty()) return answer(fail("与当前游戏版本不兼容，已停用：" + gProblem));
    int times = -1, limit = -1;
    if (build && method == "POST") {
        bool has = args.count("on"), more = args.count("times");
        if ((has || !more) && (!num(args, "on", on) || on < 0 || on >= 1 << kBuildKinds)) return answer(fail("开关不对"));
        if (more && (!num(args, "times", times) || times < 1 || times > kTimesMost)) return answer(fail("倍数要在 1 到 100 之间"));
    }
    if (ship && method == "POST" && (!num(args, "limit", limit) || limit < 0 || limit > kShipMost)) return answer(fail("上限要在 1 到 100,000 之间"));
    int speed = -1, up = 0;
    if (dive && method == "POST" && (!num(args, "up", up) || up < 0 || up > 1)) return answer(fail("要说明改下潜还是上浮"));
    if (dive && method == "POST" && (!num(args, "speed", speed) || speed < 0 || speed > kDiveMost)) return answer(fail("速度只能是 0 到 " + std::to_string(kDiveMost)));
    std::string out;
    std::vector<std::string> ids;
    if (fit) ids = itemIds();
    if (!runOnGame([=] { return state ? readState() : stars ? listGalaxies() : fit ? listFits(args, ids) : rolls ? listRolls(args) : hot ? findHotspots(args) : seek ? (method == "GET" ? seekState(args) : seekSet(args)) : wreck ? (method == "GET" ? wreckState(args) : wreckSet(args)) : forge ? forgeSeeds(args, method == "POST") : build ? setBuild(on, times) : ship ? setShip(limit) : dive ? setDive(up, speed) : cash ? setMoney(args) : lock ? setLock(args) : boost || more || mend ? tune(args, path.substr(5)) : edit(args, del); }, out)) out = fail("游戏没有响应，可能正在加载或卡住了");
    answer(out);
}

static void serve() {
    pthread_setname_np("nms-live-editor");
    if (const char *p = getenv("NMS_LIVE_PORT")) gPort = atoi(p);
    int s = socket(AF_INET, SOCK_STREAM, 0), on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    sockaddr_in ad{};
    ad.sin_family = AF_INET;
    ad.sin_port = htons(gPort);
    ad.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, reinterpret_cast<sockaddr *>(&ad), sizeof ad) || listen(s, 16)) {
        say("端口 %d 打不开：%s", gPort, strerror(errno));
        close(s);
        return;
    }
    say("面板地址 http://127.0.0.1:%d", gPort);
    // 游戏的内存池给每个申请过内存的线程留一个座位，一共 4096 个，用完不回收也不检查，坐满后会写坏内存、让游戏崩溃。
    // 所以绝不能来一个请求开一个线程，只用固定几个轮流接待。浏览器会先连上占着不说话，要多备几个
    auto work = [s, on] {
        for (;;) {
            int c = accept(s, nullptr, nullptr);
            if (c < 0) { usleep(50000); continue; }
            timeval tv{5, 0};
            setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
            setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            handle(c);
            close(c);
        }
    };
    for (int i = 1; i < 12; i++) std::thread(work).detach();
    work();
}

// ---------------------------------------------------------------- 接入游戏每帧更新
static bool gActive = false;

static void onFrame() {
    uint64_t t = 0;
    pthread_threadid_np(nullptr, &t);
    if (gThread.exchange(t) != t && gFrames) gThreadChanges++;
    if (gFrames++ == 0) {
        resolve();
        say("已接入游戏，主线程=%d，玩家偏移=0x%x，背包偏移=0x%x，%s", pthread_main_np(), gPlayerOffset, gInventoryOffset,
            gProblem.empty() ? "自检通过" : ("自检未通过：" + gProblem).c_str());
        checkHotspots();
        if (!gHotProblem.empty()) say("找热点停用：%s", gHotProblem.c_str());
        checkFar();
        if (!gFarProblem.empty()) say("按符文查星球停用：%s", gFarProblem.c_str());
        checkSeek();
        if (!gSeekProblem.empty()) say("找行星停用：%s", gSeekProblem.c_str());
        checkWreck();
        if (!gWreckProblem.empty()) say("找拦截机停用：%s", gWreckProblem.c_str());
        checkBuild();
        if (!gBuildProblem.empty()) say("建造互通停用：%s", gBuildProblem.c_str());
        checkMenu();
        if (!gMenuProblem.empty()) say("货船菜单补分类停用：%s", gMenuProblem.c_str());
        checkShip();
        if (!gShipProblem.empty()) say("护卫舰部件上限停用：%s", gShipProblem.c_str());
        checkLoose();
        if (gBuildProblem.empty() && !gLooseProblem.empty()) say("放宽摆放判定停用：%s", gLooseProblem.c_str());
        checkDive();
        if (!gDiveProblem.empty()) say("潜艇升降速度停用：%s", gDiveProblem.c_str());
        checkText();
        checkChat();
        say("中文输入：命名框%s，聊天框%s", gTextProblem.empty() ? "自检通过" : ("停用（" + gTextProblem + "）").c_str(),
            gTextProblem.empty() && gChatProblem.empty() ? "自检通过" : ("停用（" + (gChatProblem.empty() ? "命名框没通过" : gChatProblem) + "）").c_str());
        std::thread(serve).detach();
    }
    pump();
    keepLocked();
    riseFrame();
    seekFrame();
    wreckFrame();
    forgeFrame();
    textFrame();
    chatFrame();
}

static void my_RunCallbacks() {
    // 崩溃处理也会调用这个接口，所以只认每帧更新函数发起的调用
    char *ret = static_cast<char *>(__builtin_return_address(0));
    SteamAPI_RunCallbacks();
    if (!gActive) return;
    static std::atomic<char *> frameCall{nullptr};   // 核实过一次后，只认这一个精确的调用点
    char *known = frameCall.load(std::memory_order_relaxed);
    if (!known && ret > G.steamUpdate && ret < G.steamUpdate + 0x1000) {
        Dl_info i;
        if (dladdr(ret, &i) && i.dli_saddr == G.steamUpdate) frameCall = known = ret;
    }
    if (ret == known) onFrame();
}

__attribute__((used, section("__DATA,__interpose"))) static struct { const void *to, *from; } gInterpose[] = {
    {reinterpret_cast<const void *>(my_RunCallbacks), reinterpret_cast<const void *>(SteamAPI_RunCallbacks)},
    {reinterpret_cast<const void *>(my_RegisterCallback), reinterpret_cast<const void *>(SteamAPI_RegisterCallback)},
    {reinterpret_cast<const void *>(my_UnregisterCallback), reinterpret_cast<const void *>(SteamAPI_UnregisterCallback)}};

__attribute__((constructor)) static void start() {
    char p[4096];
    uint32_t n = sizeof p;
    if (_NSGetExecutablePath(p, &n)) return;
    const char *b = strrchr(p, '/');
    if (!b || strcmp(b + 1, "No Man's Sky")) return;   // 游戏派生的其他进程里不做任何事
    G.steamUpdate = static_cast<char *>(dlsym(RTLD_DEFAULT, "_ZN19cTkUserServiceSteam6UpdateEf"));
    gActive = G.steamUpdate != nullptr;
    say("模块已加载，进程 %d%s", getpid(), G.steamUpdate ? "" : "，但找不到每帧更新函数，不会工作");
}
