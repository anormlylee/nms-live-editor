#include <new>
// 模拟游戏：导出与真实游戏同名的函数，用来离线测试模块、网页接口和启动程序。
#include <unistd.h>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

// 和真游戏一样自带内存分配：每个申请过内存的线程占一个座位，用完不回收。真游戏有 4096 个，坐满后会写坏内存，这里坐满就直接退出
static std::atomic<int> gSeats{0};
void *operator new(size_t n) {
    static thread_local int seat = 0;
    if (!seat && (seat = ++gSeats) > 64) { static const char why[] = "模拟游戏：内存池的线程座位坐满了\n"; write(2, why, sizeof why - 1); _exit(77); }
    void *p = malloc(n ? n : 1);
    if (!p) abort();
    return p;
}
void operator delete(void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
struct cGcNGuiLayer; struct cGcTechnology; struct cGcInventoryIndex; struct cGcInventoryStore; enum eItemPopupLayer { PL = 9 };
#define X __attribute__((visibility("default"), noinline, used))
extern "C" void SteamAPI_RunCallbacks();
extern "C" void SteamAPI_RegisterCallback(void *, int);
extern "C" void SteamAPI_UnregisterCallback(void *);
extern "C" void *SteamInternal_ContextInit(void *);
enum eInventoryChoice { IC = 99 };
enum eShipClass { SC = 99 };
enum eFrontendPage { FP = 99 };
enum eVehicleType { VT = 99 };
enum eCurve { CV = 99 };
template <unsigned long N> struct TkID { char s[N / 8]; };
template <int N, class T> struct cTkFixedString { T s[N]; };
struct cGcInventoryHandle { void *store; int choice, sub; };
struct cGcInventoryIndex { int x, y; };
struct cGcInventoryElement { char id[16]; int x, y, amount; float damage; int max, type; char a, inst, pad[6]; };
struct cGcTechnology { const char *id; int charge, choice; char gap[0x158 - 16]; void *stats; int count; char gap1[0x194 - 0x164]; int category; char gap2[0x2C6 - 0x198]; bool chargeable; char gap3[9]; };
struct cTkSeed { unsigned long long v; bool ok; };
struct Special { int x, y, t; };
struct Vec { uint32_t cap, size; void *p; };
struct alignas(8) cGcInventoryStore {
    uint64_t bits[16]; int16_t w, h, cap, pad; Vec items; char gap[0xC0 - 0x98]; Vec sp; char gap2[0x100 - 0xD0]; int grade; char rest[0x240 - 0x104];
    X int Add(cGcInventoryElement const &);
    X int GetSlotMaxStorage(cGcInventoryElement const &) const;
    X void GiveSlotTechBonus(cGcInventoryIndex const &);
    X int GetMaxCapacity(eInventoryChoice, eShipClass) const;
    X void AddSlotsWithCapacity(eInventoryChoice, int, bool, eShipClass);
    X static cGcInventoryElement CreateTechElement(cGcTechnology const &, int);
    X static bool CanInventoryStoreTechnology(eInventoryChoice, cGcTechnology const &, eShipClass);
};
static_assert(sizeof(cGcInventoryStore) == 0x240, "");
static cGcTechnology kTech[] = {{"LAUNCHER", 200, 5}, {"PROTECT", 100, 1}, {"SCAN1", 0, 1}, {"JET1", 100, 1}, {"SHIPSLOT_DMG1", 100, 5}, {"LASER", 200, 3}, {"BOLT", 100, 3}, {"VEHICLE_GUN", 100, 11}, {"SUBFUEL", 100, 11}, {"TRUCK_BODY02", 0, 11}};
static cGcInventoryStore S[22][12], T[3];   // T 是多用途工具收藏列表，手上这把的最新数据在 S[3]
static cGcInventoryStore *pick(int c, int sub) { return &S[c][(c >= 4 && c <= 6) ? (sub < 0 ? 1 : sub) : (c == 10 || c == 11) ? (sub < 0 ? 2 : sub) : 0]; }
static cGcInventoryStore *pick(cGcInventoryHandle const &h) { return h.store ? static_cast<cGcInventoryStore *>(h.store) : pick(h.choice, h.sub); }
int cGcInventoryStore::Add(cGcInventoryElement const &e) { static_cast<cGcInventoryElement *>(items.p)[items.size++] = e; return 1; }
int cGcInventoryStore::GetSlotMaxStorage(cGcInventoryElement const &e) const { return e.type == 1 ? e.max : e.type ? 10 : 9999; }
cGcInventoryElement cGcInventoryStore::CreateTechElement(cGcTechnology const &t, int n) {
    cGcInventoryElement e{}; strcpy(e.id, t.id); e.amount = n; e.max = t.charge; e.type = 1; return e; }
bool cGcInventoryStore::CanInventoryStoreTechnology(eInventoryChoice c, cGcTechnology const &t, eShipClass) { return c == t.category; }
void cGcInventoryStore::GiveSlotTechBonus(cGcInventoryIndex const &i) {   // 与真实游戏一样，只接受已开的、没有物品也没有损坏的格子
    if (i.x >= w || i.y >= h || !(bits[i.y * 1] >> i.x & 1)) return;
    auto *e = static_cast<cGcInventoryElement *>(items.p); for (uint32_t k = 0; k < items.size; k++) if (e[k].x == i.x && e[k].y == i.y) return;
    auto *p = static_cast<Special *>(sp.p); for (uint32_t k = 0; k < sp.size; k++) if (p[k].x == i.x && p[k].y == i.y && !p[k].t) return;
    auto *n = static_cast<Special *>(malloc((sp.size + 1) * 12)); if (sp.size) memcpy(n, p, sp.size * 12); n[sp.size] = {i.x, i.y, 4}; sp = {sp.size + 1, sp.size + 1, n}; }
int cGcInventoryStore::GetMaxCapacity(eInventoryChoice c, eShipClass k) const {
    if (c == 3) return cap > 28 ? cap : 28; if (c >= 4 && c <= 6) return k == 2 ? 33 : 0; if (c >= 7 && c <= 9) return k == 0 ? 45 : 0; return c == 1 ? 60 : 120; }
void cGcInventoryStore::AddSlotsWithCapacity(eInventoryChoice c, int n, bool, eShipClass k) {
    int have = 0; for (int y = 0; y < h; y++) have += __builtin_popcountll(bits[y]);
    if (have + n > cap) { int m = GetMaxCapacity(c, k); cap = have + n < m ? have + n : m; while (w * h < cap) h++; cap = w * h; }   // 真实游戏也会把容量抬到整行
    for (int y = 0; y < h; y++) for (int x = 0; x < w && n > 0; x++) if (!(bits[y] >> x & 1)) { bits[y] |= 1ull << x; n--; } }
static int dirty = 0;
struct cGcPlayerInventory {
    X void DirtyStatCacheForHandle(cGcInventoryHandle const &);
    X cGcInventoryStore *GetInventoryStoreFromChoice(eInventoryChoice, int) const;
    X int SetInventoryElement(cGcInventoryHandle const &, cGcInventoryElement const &);
    X int RemoveFromInventory(cGcInventoryHandle const &, cGcInventoryElement const &);
};
void cGcPlayerInventory::DirtyStatCacheForHandle(cGcInventoryHandle const &) { dirty++; }
cGcInventoryStore *cGcPlayerInventory::GetInventoryStoreFromChoice(eInventoryChoice c, int s) const { return pick(c, s); }
static cGcInventoryElement *find(cGcInventoryStore *s, int x, int y) {
    auto *e = static_cast<cGcInventoryElement *>(s->items.p);
    for (uint32_t i = 0; i < s->items.size; i++) if (e[i].x == x && e[i].y == y) return e + i;
    return nullptr; }
int cGcPlayerInventory::SetInventoryElement(cGcInventoryHandle const &h, cGcInventoryElement const &e) {
    if (!strcmp(e.id, "REJECT")) return 1;   // 模拟游戏拒绝放入
    auto *s = pick(h); if (auto *o = find(s, e.x, e.y)) *o = e; else s->Add(e); return 1; }
int cGcPlayerInventory::RemoveFromInventory(cGcInventoryHandle const &h, cGcInventoryElement const &e) {
    auto *s = pick(h); auto *o = find(s, e.x, e.y), *b = static_cast<cGcInventoryElement *>(s->items.p);
    if (o) { memmove(o, o + 1, (b + s->items.size - o - 1) * 48); s->items.size--; } return 1; }
struct cGcPlayerFreighterOwnership { X bool OwnsFreighter() const; };
bool cGcPlayerFreighterOwnership::OwnsFreighter() const { return !getenv("MOCK_NEWBIE"); }
struct cGcGameState { X void Update(float); X cGcPlayerFreighterOwnership *GetPlayerFreighterOwnership(int); };
cGcPlayerFreighterOwnership *cGcGameState::GetPlayerFreighterOwnership(int) { return reinterpret_cast<cGcPlayerFreighterOwnership *>(this); }
void cGcGameState::Update(float) {}
struct cGcRealityManager {
    X const void *LookupProductByID(TkID<128> const &) const;
    X const void *LookupSubstanceByID(TkID<128> const &) const;
    X const void *LookupTechnologyByID(TkID<128> const &, bool) const;
    X TkID<128> GetTechIDFromHash(TkID<128> const &) const;
    X const void *LookupProceduralTechDataByID(TkID<128> const &) const;
    X int LookupDeployTechCategoryFromProduct(TkID<128> const &);
    X const void *LookupDeployTechnologyFromProduct(TkID<128> const &, cTkSeed, bool);
};
TkID<128> cGcRealityManager::GetTechIDFromHash(TkID<128> const &i) const { TkID<128> r{}; strcpy(r.s, i.s[2] == 1 ? "LASER" : i.s[2] == 2 ? "UP_LASER1" : ""); return r; }
static bool in(const char *s, std::vector<const char *> v) { for (auto *i : v) if (!strcmp(i, s)) return true; return false; }
const void *cGcRealityManager::LookupProductByID(TkID<128> const &i) const { return in(i.s, {"CASING", "ANTIMATTER", "REJECT", "U_LASER1", "U_ODD1", "WEAP_INV_TOKEN", "SUBFUEL"}) ? this : nullptr; }
const void *cGcRealityManager::LookupSubstanceByID(TkID<128> const &i) const { return in(i.s, {"FUEL1", "LAND1", "OXYGEN"}) ? this : nullptr; }
int cGcRealityManager::LookupDeployTechCategoryFromProduct(TkID<128> const &i) { return in(i.s, {"U_LASER1", "U_ODD1"}) ? 3 : 18; }
const void *cGcRealityManager::LookupDeployTechnologyFromProduct(TkID<128> const &i, cTkSeed s, bool b) {
    if (!s.ok || b || !in(i.s, {"U_LASER1", "U_ODD1"})) return nullptr;
    static int n = 0; auto *id = static_cast<char *>(malloc(16)); snprintf(id, 16, "%s#%05llu", strcmp(i.s, "U_ODD1") ? "UP_LASER1" : "UP_ODD1", n++ < 2 ? 7 : s.v % 99999 + 1);   // 头两次故意给同一个
    return LookupTechnologyByID(*reinterpret_cast<TkID<128> *>(id), true); }
// 模块模板与生成，按真实游戏的反汇编写成；UP_ODD1 故意少一条属性，用来验证“对不上就改为随机”
struct Level { int stat; float top, bottom; int curve; bool sure; };
static Level kLevels[] = {{11, 30, 10, 2, false}, {12, 1.1f, 1.5f, 0, true}, {13, .5f, .9f, 5, false}};
struct Template { char a[0x50]; Level *levels; int n; int pad; char base[16]; int b, most, least, grade, curve; char c[0x200]; bool product; };
static_assert(offsetof(Template, curve) == 0x80 && offsetof(Template, product) == 0x284, "");
static Template kTemplate = {{}, kLevels, 3, 0, "LASER", 0, 2, 1, 3, 1, {}, false};
struct StatName { int id; const char *name; };
extern __attribute__((visibility("default"))) StatName kpacStatsTypeNameList[209]; StatName kpacStatsTypeNameList[209] = {{11, "S_DAMAGE"}, {12, "S_HEAT"}, {13, "S_RANGE"}};
__attribute__((visibility("default"), used)) char gLang[8] __asm__("__ZZN18cTkLanguageManager11GetInstanceEvE16gLanguageManager");
struct cTkLanguageManagerBase { X const char *Translate(char const *, char const *) const; };
const char *cTkLanguageManagerBase::Translate(char const *s, char const *) const { return reinterpret_cast<const char *>(this) != gLang ? "翻译对象不对" : !strncmp(s, "RUINED", 6) ? (s[strlen(s) - 1] <= (strstr(s, "LUSH") || strstr(s, "HOT") || strstr(s, "DUST") ? '4' : '3') ? "遗迹" : s) : !strcmp(s, "UI_INPUT_FRIEND_CODE_ALT") ? "请输入朋友的《No Man's Sky》好友代码（一共四组字母和数字）" : !strcmp(s, "S_DAMAGE") ? "伤害" : !strcmp(s, "S_HEAT") ? "散热" : "范围"; }
struct cTkCurveFunction { X static float Calculate(float, eCurve); };
float cTkCurveFunction::Calculate(float x, eCurve c) { return c == 1 ? x * x : c == 2 ? 1 - (1 - x) * (1 - x) : x; }
__attribute__((visibility("default"), used)) char gGcPlayerGlobals[0x2000];
const void *cGcRealityManager::LookupProceduralTechDataByID(TkID<128> const &i) const { return strncmp(i.s, "UP_", 3) ? nullptr : &kTemplate; }
static cGcTechnology *generate(const char *id) {
    struct Bonus { float v; int level, stat; };
    unsigned a = atoi(strchr(id, '#') + 1); a ^= a >> 16; a ^= 61; a *= 9; a ^= a >> 4; a *= 0x1B873593u; a ^= a >> 15;
    unsigned long long st = (unsigned long long)(a ^ __builtin_rotateright32(a, 16)) << 32 | (a > 1 ? a : 1);
    auto rnd = [&] { st = (st & 0xFFFFFFFF) * 0x5A76F899 + (st >> 32); return (unsigned)st; };
    auto cv = [](unsigned r, int c) { static const char m[] = {0, 1, 1, 1, 2, 2, 2}; return cTkCurveFunction::Calculate((float)(r / 4294967295.0), (eCurve)m[c]); };
    rnd(); rnd(); int n = 1 + (int)(kTemplate.least + cv(rnd(), kTemplate.curve) * (kTemplate.most - kTemplate.least) + .5f);
    Level *l[] = {kLevels + 1, kLevels, kLevels + 2}; if ((unsigned long long)rnd() * 2 >> 32 == 0) { Level *k = l[1]; l[1] = l[2]; l[2] = k; }
    if (strstr(id, "ODD")) n--;
    auto *b = new Bonus[4]; for (int i = 0; i < n; i++) b[i] = {l[i]->bottom + (l[i]->top - l[i]->bottom) * cv(rnd(), l[i]->curve), 4, l[i]->stat};
    auto *t = new cGcTechnology{strdup(id), 100, 3}; t->stats = b; t->count = n; t->category = 3; return t; }
const void *cGcRealityManager::LookupTechnologyByID(TkID<128> const &i, bool make) const {
    for (auto &t : kTech) if (!strcmp(t.id, i.s)) return &t;
    return make && strchr(i.s, '#') ? generate(i.s) : nullptr; }
static char gs[0x320000], sim[0x260000];
struct cGcSimulation;
struct cGcFrontendManager { X bool IsInventoryPageValidToAccess(eFrontendPage) const; };
bool cGcFrontendManager::IsInventoryPageValidToAccess(eFrontendPage) const { return true; }
struct cGcPlayerVehicleOwnership { X void *GetPrimary() const; X eVehicleType GetPrimaryType() const; X const char *GetPlayerVehicleName(eVehicleType) const; };
void *cGcPlayerVehicleOwnership::GetPrimary() const { static int v[8]; v[4] = getenv("MOCK_NEWBIE") ? 0x7FFFF : 5; return v; }
eVehicleType cGcPlayerVehicleOwnership::GetPrimaryType() const { return static_cast<eVehicleType>(2); }
const char *cGcPlayerVehicleOwnership::GetPlayerVehicleName(eVehicleType) const { return "巨像"; }
struct cGcPlayerMultitoolOwnership { X int GetNumberOfMultitools() const; X int GetPrimaryMultitoolIndex() const; X cGcInventoryStore *GetInventory(int) const; X void GetName(int, cTkFixedString<127, char> &) const; };
int cGcPlayerMultitoolOwnership::GetNumberOfMultitools() const { return 3; }
int cGcPlayerMultitoolOwnership::GetPrimaryMultitoolIndex() const { return 1; }
cGcInventoryStore *cGcPlayerMultitoolOwnership::GetInventory(int i) const { return &T[i]; }
void cGcPlayerMultitoolOwnership::GetName(int i, cTkFixedString<127, char> &o) const { snprintf(o.s, 127, "工具%d", i); }
namespace TkStd { template <int> struct DefaultConfig; struct null_stack_buffer; template <class A, int, class B> struct tk_vector;
template <class A, class B, class C> struct TkVectorExtention { uint32_t cap, size; int *p; }; }
struct cGcFrontendPageFunctions { X static void DoTechStatSection(cGcTechnology const *, cGcNGuiLayer *, eItemPopupLayer, cGcInventoryIndex, cGcInventoryStore const *); X static void GetFreighterStorageInventories(TkStd::TkVectorExtention<eInventoryChoice, TkStd::DefaultConfig<-1>, TkStd::tk_vector<eInventoryChoice, -1, TkStd::null_stack_buffer>> &); };
void cGcFrontendPageFunctions::GetFreighterStorageInventories(TkStd::TkVectorExtention<eInventoryChoice, TkStd::DefaultConfig<-1>, TkStd::tk_vector<eInventoryChoice, -1, TkStd::null_stack_buffer>> &v) {
    if (!v.p) { v.p = static_cast<int *>(malloc(64)); v.cap = 16; }
    v.p[v.size++] = 12; v.p[v.size++] = 15; }   // 建了 0 号和 3 号贮藏箱
// 程序状态：只有类型标记有用
struct __attribute__((visibility("default"))) cGcApplicationSimulationState { virtual void a(); }; void cGcApplicationSimulationState::a() {}
struct __attribute__((visibility("default"))) cGcApplicationGameModeSelectorState { virtual void a(); }; void cGcApplicationGameModeSelectorState::a() {}
struct cGcApplicationLocalLoadState { virtual void a(); }; void cGcApplicationLocalLoadState::a() {}
static cGcApplicationSimulationState playState; static cGcApplicationGameModeSelectorState menuState; static cGcApplicationLocalLoadState loadState;
struct cGcApplication { char pad[0x10]; void *state; char pad2[0x20]; void *data; X bool IsSimulationShuttingDown() const; X cGcSimulation *GetSimulation(); X cGcGameState *GetGameState(); X cGcRealityManager *GetRealityManager(); X char *GetInputManager(); X struct cGcCameraManager *GetCameraManager(); X struct cGcHUDManager *GetHUDManager(); };
bool cGcApplication::IsSimulationShuttingDown() const { return false; }
cGcGameState *cGcApplication::GetGameState() { return reinterpret_cast<cGcGameState *>(gs); }
cGcSimulation *cGcApplication::GetSimulation() { return reinterpret_cast<cGcSimulation *>(sim); }
cGcRealityManager *cGcApplication::GetRealityManager() { return reinterpret_cast<cGcRealityManager *>(gs); }
__attribute__((visibility("default"), used)) cGcApplication gApplication;
// 输入管理器：0x38 是“键盘文字输入中”，0x1F0 起是待处理字符列表（容量、个数、数据）。容量故意给小，测试分几帧放完
static char gInput[0x400]; static uint32_t gChars[4];
char *cGcApplication::GetInputManager() { return gInput; }
struct cGcPlayerShipOwnership { X bool HasValidShip(int) const; X eShipClass GetPlayerShipClass(int) const; X void GetPlayerShipName(cTkFixedString<127, char> &, int) const; };
bool cGcPlayerShipOwnership::HasValidShip(int i) const { return i < 2; }
eShipClass cGcPlayerShipOwnership::GetPlayerShipClass(int) const { return static_cast<eShipClass>(2); }
void cGcPlayerShipOwnership::GetPlayerShipName(cTkFixedString<127, char> &o, int i) const { strcpy(o.s, i ? "晨\"星" : "远行者"); }
enum eStatsType { ST = 999 };
void cGcFrontendPageFunctions::DoTechStatSection(cGcTechnology const *, cGcNGuiLayer *, eItemPopupLayer, cGcInventoryIndex, cGcInventoryStore const *) {}
struct cGcProductData;
struct cGcPlayerState { X int GetNumBuildable(const cGcProductData &) const; X unsigned AwardUnits(int); X unsigned AwardNanites(int); X unsigned AwardSpecials(int); unsigned give(int at, int n) { auto &v = *reinterpret_cast<unsigned *>(reinterpret_cast<char *>(this) + at); if (n) v = 777; return v; } X bool IsReadableStat(eStatsType, float) const; X void GetStatBonusText(float, eStatsType, eStatsType, bool, bool, cTkFixedString<512, char> &) const; X bool RepairTechnology(eInventoryChoice, cGcInventoryIndex const &, bool, bool, bool); X cGcPlayerShipOwnership *GetPlayerShipOwnership(); X void Update(float); X bool IsInventoryFull(eInventoryChoice); X int GetCurrentInventorySubIndexForChoice(eInventoryChoice) const; };
cGcPlayerShipOwnership *cGcPlayerState::GetPlayerShipOwnership() { return reinterpret_cast<cGcPlayerShipOwnership *>(gs); }
void cGcPlayerState::Update(float) {}
unsigned cGcPlayerState::AwardUnits(int n) { return give(0x894, n); }   // 传非 0 会变成 777，用来发现误记“累计赚取”的写法
unsigned cGcPlayerState::AwardNanites(int n) { return give(0x898, n); }
unsigned cGcPlayerState::AwardSpecials(int n) { return give(0x89C, n); }
bool cGcPlayerState::IsReadableStat(eStatsType, float) const { return true; }
void cGcPlayerState::GetStatBonusText(float v, eStatsType t, eStatsType, bool, bool, cTkFixedString<512, char> &o) const { snprintf(o.s, 512, t == 11 ? "+%.0f" : "%+.0f%%", t == 11 ? v : (v - 1) * 100); }
bool cGcPlayerState::RepairTechnology(eInventoryChoice c, cGcInventoryIndex const &i, bool free, bool, bool kit) {   // 只认当前装备，与真实游戏一致
    if (this != reinterpret_cast<cGcPlayerState *>(gs + 0xAAD0) || !free || kit) return false;
    auto *s = pick(c, -1); auto *e = find(s, i.x, i.y); if (!e) return false;
    e->damage = 0; auto *p = static_cast<Special *>(s->sp.p);
    for (uint32_t k = 0; k < s->sp.size; k++) if (p[k].x == i.x && p[k].y == i.y && p[k].t == 3) { reinterpret_cast<cGcPlayerInventory *>(gs)->RemoveFromInventory({nullptr, c, -1}, *e); return true; }
    return true; }
int cGcPlayerState::GetCurrentInventorySubIndexForChoice(eInventoryChoice) const { return 1; }
bool cGcPlayerState::IsInventoryFull(eInventoryChoice) { return false; }
// Steam 工具接口：第 20、21、22 格是弹手柄键盘、结果长度、取结果，与真实 SDK 相同。不在大屏幕模式时弹不出来
struct ISteamUtils {
#define PAD(n) virtual void pad##n() {}
    PAD(0) PAD(1) PAD(2) PAD(3) PAD(4) PAD(5) PAD(6) PAD(7) PAD(8) PAD(9) PAD(10) PAD(11) PAD(12) PAD(13) PAD(14) PAD(15) PAD(16) PAD(17) PAD(18) PAD(19)
    virtual bool ShowGamepadTextInput(int, int, const char *, uint32_t, const char *) { return false; }
    virtual uint32_t GetEnteredGamepadTextLength() { return 0; }
    virtual bool GetEnteredGamepadTextInput(char *, uint32_t) { return false; }
};
static ISteamUtils *gUtils = new ISteamUtils;
struct SteamContext { void (*init)(void *); unsigned long counter; void *ctx[4]; };
X inline ISteamUtils *SteamUtils() {
    static SteamContext s_CallbackCounterAndContext = {[](void *c) { *static_cast<ISteamUtils **>(c) = gUtils; }, 0, {}};
    return *static_cast<ISteamUtils **>(SteamInternal_ContextInit(&s_CallbackCounterAndContext));
}
// 热点：假行星按同样的网格放热点，每格 2 个；测试脚本用同一套算式逐格穷举来核对。玩家位置和朝向从 here 文件读
struct cTkVector3 { typedef float V __attribute__((vector_size(16))); V v; };
struct cTkBigPos { cTkVector3 a, b; };
struct cGcCameraManager { struct M { cTkVector3 m[5]; }; X M GetActiveHeadMatrix() const; X cTkVector3 GetNormalisedScreenPos(cTkBigPos const &) const; };
struct cGcSolarSystem { X unsigned long GetUA() const; };
struct cGcGalacticVoxelCoordinate; struct cGcGalaxyVoxelAttributesData; struct cGcGalaxyStarAttributesData;
struct cGcGalaxyAttributeGenerator { X static cTkVector3 GetStarSystemSunRotationAxis(unsigned long);
    X static void ClassifyVoxel(cGcGalacticVoxelCoordinate const &, cGcGalaxyVoxelAttributesData &); X static void ClassifyStarSystem(unsigned long, cGcGalaxyStarAttributesData &); };
struct cGcBinoculars { X void UpdateMineralViewUI(cGcNGuiLayer *); };
void cGcBinoculars::UpdateMineralViewUI(cGcNGuiLayer *) {}
namespace TkStd { template <class T, int N> struct stack_buffer {}; template <class T, int N, class A> struct tk_vector { T own[16]; uint32_t cap, size; T *ptr; }; }
enum eLinkNetworkType { LN = 99 }; enum eHotspotType { HT = 99 };
struct cGcRegionHotspots {
    struct sHotspot { cTkVector3 dir; float r, gap[3]; int type, grade; float yield, extra, size, handle[3]; };
    typedef TkStd::tk_vector<sHotspot, -1, TkStd::stack_buffer<sHotspot, 16>> List;
    X static cTkVector3 GetSphericalPolarCoord(cTkVector3 const &, cTkVector3 const &);
    X static char *GetHotspotsTable();
    X static void GetNearbyHotspots(unsigned long, cTkVector3 const &, List &);
    X static void GenerateHotspotsForPole(unsigned long, float, int, int, List &);
    X static TkID<128> GetHotpotSubstanceID(eLinkNetworkType, eHotspotType, unsigned long);
};
alignas(16) static char kSys[0x524000], kSpots[0x400]; static float kHere[6] = {0, 65536, 0, 0, 0, 1};   // 相对行星中心的位置、朝向
static const int kWorld = 2;   // 离玩家最近的是第 3 颗行星，中心在 (5000, -300, 70) + 1024 的整数倍
static cGcCameraManager kEyes;
cGcCameraManager *cGcApplication::GetCameraManager() { return &kEyes; }
cGcCameraManager::M cGcCameraManager::GetActiveHeadMatrix() const {
    float *h = kHere; M o{}; cTkVector3::V back{-h[3], -h[4], -h[5]}, up{h[0], h[1], h[2]};
    o.m[0].v = {up[1] * back[2] - up[2] * back[1], up[2] * back[0] - up[0] * back[2], up[0] * back[1] - up[1] * back[0]};
    o.m[0].v /= __builtin_sqrtf(o.m[0].v[0] * o.m[0].v[0] + o.m[0].v[1] * o.m[0].v[1] + o.m[0].v[2] * o.m[0].v[2]); o.m[2].v = back;
    o.m[3].v = {h[0] + 5000 - 4096, h[1] - 300, h[2] + 70}; o.m[4].v = {4096, 0, 0}; return o; }
cTkVector3 cGcCameraManager::GetNormalisedScreenPos(cTkBigPos const &p) const { M o = GetActiveHeadMatrix(); auto d = (p.a.v - o.m[3].v) * o.m[0].v; return {{.5f + (d[0] + d[1] + d[2]) / 200, .5f, 0, 0}}; }
unsigned long cGcSolarSystem::GetUA() const { return 0x20BE0002804D0Eul & 0xFFFFFFFFFFFFFul; }
cTkVector3 cGcGalaxyAttributeGenerator::GetStarSystemSunRotationAxis(unsigned long) { return {{0, 1, 0, 0}}; }
cTkVector3 cGcRegionHotspots::GetSphericalPolarCoord(cTkVector3 const &, cTkVector3 const &p) { float r = sqrtf(p.v[0] * p.v[0] + p.v[1] * p.v[1] + p.v[2] * p.v[2]); return {{r, acosf(p.v[1] / r), atan2f(p.v[0], p.v[2]), 0}}; }
char *cGcRegionHotspots::GetHotspotsTable() { *reinterpret_cast<float *>(kSpots + 0x360) = 900; for (int b = 0; b < 17; b++) strcpy(kSpots + b * 32, "GAS3"), strcpy(kSpots + b * 32 + 16, "OXYGEN"); return kSpots; }
void cGcRegionHotspots::GenerateHotspotsForPole(unsigned long ua, float r, int i, int j, List &l) {
    double t0 = i * M_PI / int(r * M_PI / 900 + .5), n = r * sin(t0) * 2 * M_PI / 900;
    for (int k = 0; k < 2; k++) {
        unsigned h = (i * 7919u + j * 104729u + k * 31u + unsigned(ua >> 52)) * 2654435761u; h ^= h >> 15;
        double t = t0 + ((h & 255) / 255. - .5) * .9 * 900 / r, p = n > 0 ? (j + ((h >> 8 & 255) / 255. - .5) * .9) * 2 * M_PI / n : 0; sHotspot s{};
        s.dir.v = {float(sin(t) * sin(p)), float(cos(t)), float(sin(t) * cos(p)), 0}; s.r = r; s.type = 1 << (h >> 16) % 5; s.grade = (h >> 20) % 4; s.size = 80 + (h >> 24) % 100;
        l.ptr[l.size++] = s; } }
void cGcRegionHotspots::GetNearbyHotspots(unsigned long ua, cTkVector3 const &, List &l) { GenerateHotspotsForPole(ua, (ua >> 40 & 0xFFF) == 0x0BE ? 65536 : 98304, 50, 1, l); }
TkID<128> cGcRegionHotspots::GetHotpotSubstanceID(eLinkNetworkType n, eHotspotType t, unsigned long) { TkID<128> o{}; if (n == 1 && t < 32) strcpy(o.s, t == 2 ? "EX_BLUE" : t == 4 ? "CAVE1" : t == 8 ? "SAND1" : "GAS1"); return o; }
// 按编号现算的星球：普通星系是第 1 到 0x200 号（高度不是 2 的星区只到 60 号），紫色星系是 0x3E9 到 0x3ED 号，每个星系 4 颗
// 行星生成分成若干步，每一步都要先换成那一步的种子，否则结果作废；各项结果由编号打乱得出，测试里用同一公式核对
struct cTkClassPointer { void *p; uint32_t hash; bool own; ~cTkClassPointer() {} };
struct cGcSolarSystemData { char raw[0x25E0]; X static cTkClassPointer ClassPointerCreate(); };
struct cGcGalaxyVoxelAttributesData { X void SetDefaults(); }; struct cGcGalaxyStarAttributesData { X void SetDefaults(); };
struct cGcGalaxyAttributesAtAddress { char raw[0x770]; }; struct cGcPlanetGenerationInputData { int index; char rest[0x54]; };
struct PlanetGenerationQuery { char name[0x80]; int biome, sub; char ids[3][16]; char rest[0x170 - 0xB8]; }; struct cGcPlanetGenerationWonderQuery;
struct cGcFrontendPagePortalRunes { X static bool CheckUAIsValid(unsigned long, unsigned long &, bool, bool); };
enum eGenerationSeed : int;
struct cGcPlanetData { char raw[0x3AE0]; X void SetDefaults(); template <class T> T &at(int o) { return *reinterpret_cast<T *>(raw + o); } };
struct cGcGalacticVoxelCoordinate { short x, z, y; bool ok; };
struct cGcPlanetGenerator {
    X void GenerateQueryInfo(PlanetGenerationQuery &, cGcPlanetGenerationInputData const &, unsigned long, bool); X void ReseedTo(cGcPlanetData &, eGenerationSeed);
    X void GenerateBasics(cGcPlanetData &, int, unsigned long const &, bool); X void GenerateWeather(cGcPlanetData &, int, unsigned long); X void GenerateScreenFilter(cGcPlanetData &, unsigned long);
    X void GenerateSubstances(cGcPlanetData &, unsigned long); X void GenerateTerrainSetting(cGcPlanetData &); X void GenerateTerrain(cGcPlanetData &); X void GenerateColourPalettes(cGcPlanetData &);
    X void GenerateSky(cGcPlanetData &); X void GenerateWater(cGcPlanetData &, bool); X cTkVector3 DeriveWaterColour(int); X void GenerateInfo(cGcPlanetData &); X void GenerateInhabitants(cGcPlanetData &);
    char raw[0xC10]; };
struct cGcWonderUtils {
    X static void GenerateSystemDataFromDiscovery(unsigned long const &, cGcSolarSystemData &, cGcGalaxyAttributesAtAddress &);
    X static void GenerateSystemAndPlanetDataFromDiscovery(unsigned long const &, cGcSolarSystemData &, cGcGalaxyAttributesAtAddress &, int &, cGcPlanetGenerationWonderQuery &); };
// 拦截机外观：定位点一步会用掉若干个随机数，多少由星系决定；要求在随机数串的第 10 个之后调用、列表事先清空、不碰游戏那份生成器，
// 行星数不含附加的，避让范围是这个星系全部行星（含附加的）的位置和一倍半半径
struct cGcSolarSystemGenerator { struct GenerationData { void *a; cGcSolarSystemData *d; void *b; };
    X void GenerateLocators(GenerationData &); X void GenerateInfomap(GenerationData &); X void Generate(cTkSeed const &, cGcGalaxyAttributesAtAddress const &, GenerationData &); char raw[0x6D0]; };
void cGcSolarSystemGenerator::GenerateInfomap(GenerationData &) { abort(); } void cGcSolarSystemGenerator::Generate(cTkSeed const &, cGcGalaxyAttributesAtAddress const &, GenerationData &) { abort(); }
static void roll(unsigned &w, unsigned &c, int n) { while (n--) { unsigned long t = (unsigned long)w * 0x5A76F899u + c; w = unsigned(t); c = unsigned(t >> 32); } }
static void dice(unsigned long s, unsigned &w, unsigned &c) { unsigned lo = unsigned(s), hi = unsigned(s >> 32); w = lo > 1 ? lo : 1; c = hi ^ lo ^ (lo >> 16 | lo << 16); }
static int spotsOf(unsigned long s) { return (s >> 40 & 0xFFF) >= 0x3E9 ? 28 : 180 + (unsigned(s) * 7u ^ unsigned(s >> 40)) % 1700; }
void cGcSolarSystemGenerator::GenerateLocators(GenerationData &g) { unsigned long s = *reinterpret_cast<unsigned long *>(g.d->raw + 0x2480); unsigned w, c, *r = reinterpret_cast<unsigned *>(raw + 0x510); dice(s, w, c); roll(w, c, 10);
    if (raw == kSys + 0x523740 || r[0] != w || r[1] != c || *reinterpret_cast<int *>(raw + 0x504)) abort();
    int all = 4, extra = *reinterpret_cast<int *>(g.d->raw + 0x2548); char *ball = *reinterpret_cast<char **>(raw + 0x6B8); static const float size[] = {195072, 147456, 96768, 23040, 784896};
    if (extra != int(s >> 40) % 3 || *reinterpret_cast<int *>(g.d->raw + 0x2544) != all - extra || *reinterpret_cast<int *>(raw + 0x6B4) != all) abort();
    for (int i = 0; i < all; i++, ball += 32) if (memcmp(ball, g.d->raw + 0x20C0 + i * 16, 16) || *reinterpret_cast<float *>(ball + 16) != size[*reinterpret_cast<int *>(g.d->raw + 0x2180 + i * 0x58 + 0x40)]) abort();
    roll(r[0], r[1], spotsOf(s)); *reinterpret_cast<int *>(raw + 0x504) = 40; }
cTkClassPointer cGcSolarSystemData::ClassPointerCreate() { return {new cGcSolarSystemData{}, 1, true}; }
void cGcGalaxyVoxelAttributesData::SetDefaults() {} void cGcGalaxyStarAttributesData::SetDefaults() {}
static unsigned many(unsigned long ua) { return (ua >> 24 & 0xFF) == 2 ? 0x201 : 61; }
bool cGcFrontendPagePortalRunes::CheckUAIsValid(unsigned long ua, unsigned long &to, bool, bool plain) { to = ua; unsigned lo = unsigned(ua), hi = unsigned(ua >> 32), n = hi >> 8 & 0xFFF; if (!plain) abort(); if (n < many(ua)) return true;
    unsigned r = (lo > 1 ? lo : 1) * 0x5A76F899u + (hi ^ lo ^ (lo >> 16 | lo << 16)); to = (ua & 0xF000FFFFFFFFFFul) | (unsigned long)r * many(ua) >> 32 << 40; return false; }
struct cGcGalaxyMapUI { X static void GenerateGalaxyName(int, bool, cTkFixedString<127, char> &, cTkFixedString<127, char> &); };
void cGcGalaxyMapUI::GenerateGalaxyName(int i, bool fancy, cTkFixedString<127, char> &a, cTkFixedString<127, char> &b) { if (fancy) abort(); snprintf(a.s, 127, i ? "Galaxy%d" : "欧几里得", i); snprintf(b.s, 127, i ? "星河%d" : "欧几里得", i); }
static int starOf(unsigned long ua) { unsigned n = ua >> 40 & 0xFFF; return n >= 0x3E9 ? 4 : (n * 7 + (ua & 0xFF)) % 4; }
static unsigned mix(unsigned long ua, int salt) { unsigned h = (unsigned(ua) ^ unsigned(ua >> 32) * 31u ^ salt * 0x9E3779B9u) * 2654435761u; return h ^ h >> 15; }
void cGcGalaxyAttributeGenerator::ClassifyVoxel(cGcGalacticVoxelCoordinate const &c, cGcGalaxyVoxelAttributesData &a) { if (!c.ok) abort(); int *p = reinterpret_cast<int *>(reinterpret_cast<char *>(&a) + 0x78); p[0] = 5; p[1] = 0x3E9; }
void cGcGalaxyAttributeGenerator::ClassifyStarSystem(unsigned long ua, cGcGalaxyStarAttributesData &a) { *reinterpret_cast<int *>(reinterpret_cast<char *>(&a) + 0x6A0) = starOf(ua); }
void cGcWonderUtils::GenerateSystemDataFromDiscovery(unsigned long const &ua, cGcSolarSystemData &d, cGcGalaxyAttributesAtAddress &a) {
    *reinterpret_cast<int *>(d.raw + 0x2544) = 4; *reinterpret_cast<int *>(a.raw + 0x750) = starOf(ua); *reinterpret_cast<int *>(d.raw + 0x2534) = mix(ua & 0xFFFFFFFFFFFFFul, 13) % 8;
    *reinterpret_cast<unsigned long *>(d.raw + 0x2480) = ua & 0xFFFFFFFFFFFFFul; d.raw[0x2488] = 1; *reinterpret_cast<int *>(d.raw + 0x2548) = int((ua & 0xFFFFFFFFFFFFFul) >> 40) % 3;   // 简化版：行星数已含附加的，不填避让范围
    for (int i = 0; i < 16; i++) *reinterpret_cast<float *>(d.raw + 0x20C0 + i * 4) = float(mix(ua, 40 + i) % 1000000);
    for (int i = 0; i < 4; i++) { unsigned long me = (ua & 0xFFFFFFFFFFFFFul) | (unsigned long)(i + 1) << 52; char *in = d.raw + 0x2180 + i * 0x58; *reinterpret_cast<int *>(in) = i; *reinterpret_cast<unsigned long *>(in + 0x20) = me * 3; in[0x28] = 1;
        *reinterpret_cast<int *>(in + 0x30) = starOf(ua) == 4 && i == 0 ? 14 : mix(me, 1) % 8; *reinterpret_cast<int *>(in + 0x34) = 1 + mix(me, 2) % 27; *reinterpret_cast<int *>(in + 0x40) = mix(me, 3) % 4; *reinterpret_cast<int *>(in + 0x48) = starOf(ua); in[0x4D] = mix(me, 4) % 4 == 0; } }
void cGcPlanetData::SetDefaults() { memset(raw, 0, sizeof raw); }
static cGcPlanetData *kNow; static int kStep = -1;
static struct { void *list; int n; char gap[4]; } kSkies[19]; static char kSkyRows[3][0xE0];
static unsigned long worldOf(cGcPlanetData &d, int step) { if (kNow != &d || kStep != step) abort(); return d.at<unsigned long>(0x3220) / 3; }
#define STEP(n) if (reinterpret_cast<char *>(this) == kSys + 0x522B30) abort(); unsigned long me = worldOf(d, n)
void cGcPlanetGenerator::ReseedTo(cGcPlanetData &d, eGenerationSeed n) { if (!d.raw[0x3228]) abort(); kNow = &d; kStep = n;
    unsigned long me = d.at<unsigned long>(0x3220) / 3; *reinterpret_cast<unsigned *>(raw + 0xBA4) = mix(me, 30 + n), *reinterpret_cast<unsigned *>(raw + 0xBA8) = mix(me, 60 + n); }
void cGcPlanetGenerator::GenerateInfo(cGcPlanetData &) { abort(); }
void cGcPlanetGenerator::GenerateBasics(cGcPlanetData &d, int, unsigned long const &ua, bool) { STEP(0); if (ua != me) abort(); d.at<int>(0x34CC + 0x18) = 9; d.at<int>(0x34CC + 0x30) = mix(me, 5) % 4; d.at<int>(0x3528) = mix(me, 12) % 8; }
void cGcPlanetGenerator::GenerateInhabitants(cGcPlanetData &) { abort(); }
void cGcPlanetGenerator::GenerateWeather(cGcPlanetData &d, int, unsigned long) { STEP(12); d.at<int>(0x1E48) = mix(me, 6) % 4; d.at<int>(0x1E40) = mix(me, 7) % 4; }
void cGcPlanetGenerator::GenerateScreenFilter(cGcPlanetData &d, unsigned long) { STEP(12); d.at<int>(0x1E44) = mix(me, 8) % 84; }
void cGcPlanetGenerator::GenerateSubstances(cGcPlanetData &d, unsigned long) { STEP(19); (void)me; }
void cGcPlanetGenerator::GenerateTerrainSetting(cGcPlanetData &d) { STEP(4); d.at<int>(0x32CC) = mix(me, 9) % 31; }
void cGcPlanetGenerator::GenerateTerrain(cGcPlanetData &d) { STEP(4); d.at<float>(0x3178) = mix(me, 10) % 2 ? 30.f : 0.f; }
void cGcPlanetGenerator::GenerateColourPalettes(cGcPlanetData &d) { STEP(2); for (int k : {0, 2, 7}) for (int c = 0; c < 3; c++) d.at<float>(k * 0x70 + c * 4) = (mix(me, 20 + k) >> (8 * c) & 255) / 255.f; }
void cGcPlanetGenerator::GenerateSky(cGcPlanetData &d) { STEP(13); d.at<int>(0x1E34) = mix(me, 11) % 3; }
void cGcPlanetGenerator::GenerateWater(cGcPlanetData &d, bool) { STEP(17); d.at<int>(0x3518) = mix(me, 12) % 3; d.at<int>(0x351C) = mix(me, 13) % 4; }
cTkVector3 cGcPlanetGenerator::DeriveWaterColour(int n) { return {{n == 0 ? 1.f : 0.f, n == 1 ? 1.f : 0.f, n == 2 ? 1.f : 0.f, 1}}; }
void cGcWonderUtils::GenerateSystemAndPlanetDataFromDiscovery(unsigned long const &, cGcSolarSystemData &, cGcGalaxyAttributesAtAddress &, int &, cGcPlanetGenerationWonderQuery &) {}
void cGcPlanetGenerator::GenerateQueryInfo(PlanetGenerationQuery &q, cGcPlanetGenerationInputData const &in, unsigned long ua, bool) {
    if (reinterpret_cast<char *>(this) != kSys + 0x522B30) abort();
    snprintf(q.name, sizeof q.name, "World %lX/%d", ua, in.index); q.biome = *reinterpret_cast<int const *>(reinterpret_cast<char const *>(&in) + 0x30); q.sub = *reinterpret_cast<int const *>(reinterpret_cast<char const *>(&in) + 0x34);
    if (getenv("HOME") && !access((std::string(getenv("HOME")) + "/wrong").c_str(), 0)) q.sub++;   // 模拟游戏更新后算法变了
    char *o = reinterpret_cast<char *>(&q); *reinterpret_cast<int *>(o + 0x168) = mix(ua, 6) % 4; o[0x120] = mix(ua, 10) % 2; *reinterpret_cast<int *>(o + 0x134) = mix(ua, 9) % 31;
    strcpy(q.ids[0], "EX_YELLOW"); strcpy(q.ids[1], "CAVE1"); strcpy(q.ids[2], "ASTEROID1"); }
static void look() { FILE *f = fopen((std::string(getenv("HOME") ?: ".") + "/here").c_str(), "r"); if (!f) return;
    float h[6]; int n; if (fscanf(f, "%d %f %f %f %f %f %f", &n, h, h + 1, h + 2, h + 3, h + 4, h + 5) == 7) memcpy(kHere, h, sizeof h), *reinterpret_cast<int *>(kSys + 0x5196D0) = n; fclose(f); }
static void solve() { unsigned long s = 0x20BE0002804D0Eul & 0xFFFFFFFFFFFFFul & 0xFFFFFFFFFFFFFul; unsigned w, c; dice(s, w, c); bool odd = getenv("HOME") && !access((std::string(getenv("HOME")) + "/odd").c_str(), 0);
    roll(w, c, 10 + spotsOf(s) + 3 + 84 + (odd ? 2 : 0)); unsigned long lo, hi; roll(w, c, 1); lo = w; roll(w, c, 1); hi = w; unsigned long v = (hi << 32 | lo) ^ hi >> 1; v *= 0x64DD81482CBD31D7ul; v ^= v >> 33; v *= 0xE36AA5C613612997ul; v ^= v >> 33;
    *reinterpret_cast<unsigned long *>(kSys + 0x2480) = s; kSys[0x2488] = 1; *reinterpret_cast<unsigned long *>(kSys + 0x2490) = v; kSys[0x2498] = 1; }
static void solar() { for (int i = 0; i < 3; i++) { float *c = reinterpret_cast<float *>(kSkyRows[i] + 0x70); c[i] = .5f; } for (auto &k : kSkies) k = {kSkyRows, 3, {}}; kSkies[2].n = 0; *reinterpret_cast<void **>(kSys + 0x522B30 + 0x518) = kSkies;
    *reinterpret_cast<int *>(kSys + 0x2544) = 5; *reinterpret_cast<int *>(kSys + 0x5196D0) = kWorld;
    float c[4] = {5000, -300, 70, 0}; memcpy(kSys + kWorld * 0xD9170 + 0xDA300, c, 16); *reinterpret_cast<char **>(sim + 0x25E0A0) = kSys; }
// 输入组件：开头是 Steam 的 714 号回调对象，指向组件自己；0x678 是等待状态，0xDFC 表示改用游戏自己的键盘
struct GamepadTextInputDismissed_t { bool submitted; uint32_t length, app; };
struct cGcFrontendTextInput {
    void *vt; uint8_t flags; int id; cGcFrontendTextInput *obj; void (cGcFrontendTextInput::*fn)(GamepadTextInputDismissed_t *);
    char gap[0x678 - 0x28]; int state; char gap2[0xDFC - 0x67C]; bool own; int no;
    cGcFrontendTextInput(int n) : vt(nullptr), flags(0), id(714), obj(this), fn(&cGcFrontendTextInput::OnTextInputReceived), state(0), own(true), no(n) { SteamAPI_RegisterCallback(this, 714); }
    ~cGcFrontendTextInput() { SteamAPI_UnregisterCallback(this); }
    void Start(bool friends) {   // 标题像游戏那样只留 63 字节；Steam 不接就用自己的键盘，和聊天框一样把 0x38 设成 1
        char title[64] = "重命名飞船";
        if (friends) strncpy(title, reinterpret_cast<cTkLanguageManagerBase *>(gLang)->Translate("UI_INPUT_FRIEND_CODE_ALT", nullptr), 63), title[63] = 0;
        state = 0; own = !SteamUtils()->ShowGamepadTextInput(0, 0, title, friends ? 19 : 42, friends ? "" : "旧名字"); state = 1;
        if (own) gInput[0x38] = 1;
    }
    X void OnTextInputReceived(GamepadTextInputDismissed_t *e);
};
static_assert(offsetof(cGcFrontendTextInput, state) == 0x678 && offsetof(cGcFrontendTextInput, own) == 0xDFC, "");
// 收到结果后把“组件编号:确认与否:文字”追加到 typed 文件，测试读它
void cGcFrontendTextInput::OnTextInputReceived(GamepadTextInputDismissed_t *e) {
    char text[256] = {0};
    if (e->submitted) SteamUtils()->GetEnteredGamepadTextInput(text, sizeof text);
    state = 2;
    FILE *f = fopen((std::string(getenv("HOME") ?: ".") + "/typed").c_str(), "a");
    if (f) { fprintf(f, "%d:%d:%s\n", no, e->submitted, text); fclose(f); }
}
static cGcFrontendTextInput gNaming(1), gOther(2), *gGone = new cGcFrontendTextInput(3);
struct cTkUserServiceSteam { int n; X void Update(float); };
void cTkUserServiceSteam::Update(float) { SteamAPI_RunCallbacks(); n++; }
X void crashHandlerLike(volatile int *n) { for (int i = 0; i < 4; i++) { SteamAPI_RunCallbacks(); ++*n; } }
// 像游戏那样每帧把待处理字符转成 UTF-8 收下，聊天框里攒下的文字写到 chat 文件，测试读它
static void takeChars() {
    static std::string got; auto &count = *reinterpret_cast<uint32_t *>(gInput + 0x1F4);
    if (!count) return;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t c = gChars[i];
        if (c < 0x80) got += char(c);
        else if (c < 0x800) got += char(0xC0 | c >> 6), got += char(0x80 | (c & 0x3F));
        else if (c < 0x10000) got += char(0xE0 | c >> 12), got += char(0x80 | (c >> 6 & 0x3F)), got += char(0x80 | (c & 0x3F));
        else got += char(0xF0 | c >> 18), got += char(0x80 | (c >> 12 & 0x3F)), got += char(0x80 | (c >> 6 & 0x3F)), got += char(0x80 | (c & 0x3F));
    }
    count = 0;
    FILE *f = fopen((std::string(getenv("HOME") ?: ".") + "/chat").c_str(), "w");
    if (f) { fputs(got.c_str(), f); fclose(f); }
}
static void put(int c, int s, const char *id, int x, int y, int n, int max, int type) {
    cGcInventoryElement e{}; strcpy(e.id, id); e.x = x; e.y = y; e.amount = n; e.max = max; e.type = type; e.inst = 1; pick(c, s)->Add(e); }
// 测试用：执行命令文件里的动作，做完删掉文件。use 扣数量（扣光就清空格子），swap 换成别的物品，state 切换程序状态
static void tryPlace(int, int, int, int, int, const char *);
static int gSwim = 0;   // 按着的升降键：-1 下潜，1 上浮
static void obey() {
    static std::string path = std::string(getenv("HOME") ?: ".") + "/cmd"; FILE *f = fopen(path.c_str(), "r"); if (!f) return;
    char op[16], id[16]; int c, s, x, y, n; auto *inv = reinterpret_cast<cGcPlayerInventory *>(gs);
    while (fscanf(f, "%15s %d %d %d %d %d %15s", op, &c, &s, &x, &y, &n, id) == 7) {
        if (!strcmp(op, "type")) { (n == 1 ? gNaming : gOther).Start(n == 3); continue; }
        if (!strcmp(op, "leave")) { gOther.state = 0; continue; }   // 退出好友码页面：放掉输入组件，但不清 0x38
        if (!strcmp(op, "chat")) { gInput[0x38] = n; continue; }
        if (!strcmp(op, "state")) { gApplication.state = n == 0 ? static_cast<void *>(&playState) : n == 1 ? static_cast<void *>(&loadState) : static_cast<void *>(&menuState); continue; }
        if (!strcmp(op, "swim")) { gSwim = n; continue; }
        if (!strcmp(op, "place")) { tryPlace(c, s, x, y, n, id); continue; }
        auto *e = find(pick(c, s), x, y); if (!e) continue;
        if (!strcmp(op, "swap")) { strncpy(e->id, id, 16); e->amount = n; }
        else if ((e->amount -= n) <= 0) inv->RemoveFromInventory({nullptr, c, s}, *e); }
    fclose(f); unlink(path.c_str()); }
// 建造表：位置与真实游戏相同，内容自己编。每帧把几个部件的字段写到 parts 文件，测试读它
struct cGcBaseBuildingEntry; struct cGcBaseBuildingObject; struct cGcBaseBuildingPlayerPlacement; struct cTkContactPoint; struct BaseIndex { int n; };
namespace TkStd { template <int N> struct DefaultConfig; struct null_stack_buffer; template <class T, int N, class B> class tk_vector; template <class T, class C, class V> class TkVectorExtention; }
struct cGcBaseBuildingManager {
    struct sDeletedBaseObject;
    char data[0x200];
    X void UpdatePlacementMode(cGcBaseBuildingPlayerPlacement &, float); X const cGcProductData *GetProduct(const cGcBaseBuildingEntry &) const;
    __attribute__((visibility("default"))) static cGcBaseBuildingManager mBaseBuildingManager;
    X void Construct(); X int CanGenerallyBuildObject(const cGcBaseBuildingEntry *, const cTkVector3 &); X bool CheckPlacementAllowed(cGcBaseBuildingPlayerPlacement &);
    X bool CheckSurfacePlacementRules(cGcBaseBuildingPlayerPlacement &, const cTkContactPoint &) const;
    X void DeleteBaseBuildingObject(cGcBaseBuildingObject *, TkStd::TkVectorExtention<sDeletedBaseObject, TkStd::DefaultConfig<-1>, TkStd::tk_vector<sDeletedBaseObject, -1, TkStd::null_stack_buffer>> &);
};
cGcBaseBuildingManager cGcBaseBuildingManager::mBaseBuildingManager;
enum eInvalidPlacementReason { kNone };
struct cGcBaseBuildingPlayerPlacement { struct sInvalidPlacementMetadata; char data[0x590]; X void UpdateLoadPlaceholder(); X void SetValidPosition(bool, eInvalidPlacementReason, sInvalidPlacementMetadata &); };
struct BaseObjectLimits { X void UpdateLimits(const cGcBaseBuildingEntry *, const cTkBigPos &, BaseIndex); };
void cGcBaseBuildingManager::Construct() {} static int gVerdict, gGeneral = 0x1A, gStuff = 1; static bool gFree, gEmpty;   // 摆放判定测试用：这次的原因、这里能不能建、材料够几份、是否免材料、是否没走到判定
int cGcBaseBuildingManager::CanGenerallyBuildObject(const cGcBaseBuildingEntry *, const cTkVector3 &) { return gGeneral; }
bool cGcBaseBuildingManager::CheckPlacementAllowed(cGcBaseBuildingPlayerPlacement &) { return data[0]; } bool cGcBaseBuildingManager::CheckSurfacePlacementRules(cGcBaseBuildingPlayerPlacement &, const cTkContactPoint &) const { return data[0]; }
void cGcBaseBuildingManager::DeleteBaseBuildingObject(cGcBaseBuildingObject *, TkStd::TkVectorExtention<sDeletedBaseObject, TkStd::DefaultConfig<-1>, TkStd::tk_vector<sDeletedBaseObject, -1, TkStd::null_stack_buffer>> &) { data[0]++; }
void cGcBaseBuildingPlayerPlacement::UpdateLoadPlaceholder() {} void BaseObjectLimits::UpdateLimits(const cGcBaseBuildingEntry *, const cTkBigPos &, BaseIndex) {}
static const struct { const char *id, *group, *sub; bool hull; } kMadeParts[] = {{"T_WALL", "BASIC", "WALLS", 0}, {"CUBEROOM", "ROOMS", "ROOMSCUBE", 0}, {"S_CONTAINER1", "FREIGHT_LEGACY", "FREIGHTERLEGACY", 0},
    {"DECAL_1", "WALL_ART", "WALLDECALS", 0}, {"GARAGE_B", "PLANET_TECH", "PLANETEXOCRAFT", 0}, {"B_COK_A", "BIGGS_CORE", "BIGGS_COCKPIT", 1}, {"TELEPORTER_F", "BASE_TECH", "TECHTEMINALS", 0}, {"NEW_PART", "", "", 0}, {"BASE_FLAG", "BASIC", "OTHER", 0},
    {"BUILD_REFINER2", "BASE_TECH", "TECHTECH", 0}, {"CONTAINER0", "BASE_TECH", "TECHSTORAGE", 0}, {"PLANTPOT", "BASE_TECH", "TECHFARMING", 0}, {"BUILDLANDINGPAD", "BASE_TECH", "TECHTECH", 0},
    {"RADIOPLANT", "FURNITURE", "FARM", 0}, {"U_BIOGENERATOR", "POWER", "POWERSUB", 0}, {"U_GENERATOR_S", "POWER", "POWERSUB", 0}, {"U_SILO_S", "POWER", "POWERINDUSTRY", 0}, {"U_PARAGON", "PLANET_TECH", "PLANETPORTABLE", 0}};
static const int kMade = sizeof kMadeParts / sizeof *kMadeParts;
static char gMade[kMade][0x2B8], gWired[2][0x48];   // 作物、生物发电机依赖的连接
static void buildTable() {
    static char table[0x200], groups[kMade][0x28], colours[0x20] = "COLOUR_DEFAULT", stuff[0x20] = "MATERIAL_DEFAULT";
    for (int i = 0; i < kMade; i++) {
        auto &k = kMadeParts[i]; char *p = gMade[i]; auto set = [&](int at, int v) { memcpy(p + at, &v, 4); };
        for (int o = 0; o < 0x208; o++) p[o] = char(o * 7 + i);
        strncpy(p + 0x208, k.id, 16); strncpy(groups[i], k.group, 16); strncpy(groups[i] + 0x10, k.sub, 16);
        char *g = groups[i]; memcpy(p + 0x1E8, &g, 8); set(0x1F0, k.sub[0] ? 1 : 0); set(0x1F4, int(0xAAAAAA01));
        for (int at : {0x24C, 0x258, 0x4C, 0x40}) set(at, 0);
        if (i == 13 || i == 14) { char *w = gWired[i - 13]; float far = 5; int rate = 50; memcpy(w + 0x20, &far, 4); memcpy(w + 0x3C, &rate, 4); memcpy(p + 0x38, &w, 8); set(0x40, 1); }
        if (i == 13) { set(0x258, 5); set(0x24C, 3); p[0x290] = 1; }
        if (i == 15) { set(0x4C, 1); set(0x50, 1); }
        if (i == 16) set(0x54, 1440000);
        memset(p + 0x58, 0, 0x20); memset(p + 0x118, 0, 0x20); if (i == 1) strcpy(p + 0x58, "OWN_COLOUR");
        for (int at : {0x254, 0x25C, 0x270, 0x274, 0x278}) set(at, i ? 5 : 0);
        p[0x28E] = k.hull; p[0x291] = i % 2; p[0x2AC] = 1; p[0x2A5] = 1; p[0x2AF] = 1; p[0x29E] = p[0x29F] = 1; if (i == 7) p[0x2AF] = getenv("MOCK_ODD_PART") ? 9 : 1;
    }
    auto list = [&](int at, void *p, int n) { memcpy(table + at, &p, 8); memcpy(table + at + 8, &n, 4); };
    list(0x1C8, gMade, kMade); list(0x1D8, colours, 1); list(0x1A8, stuff, 1);
    char *t = table; memcpy(cGcBaseBuildingManager::mBaseBuildingManager.data + 0x60, &t, 8);
}
// 建造菜单：每个部件的每个分组有一份索引，游戏重建时照表里的名单重数
static char gHudData[0x1542F0 + 0xAF40 + 0x2000]; static int gRebuilt;
struct cGcQuickMenu { X void Prepare(); }; struct cGcBuildMenu { X void Prepare(); X void BuildBuildingGroups(); X int GetCorvetteComplexityLimit() const; };
struct cGcHUDManager { X void Prepare(); };
extern "C" __attribute__((visibility("default"), used)) char gGcBuildableShipGlobals[0x800] = {};
__attribute__((constructor)) static void shipMost() { *reinterpret_cast<int *>(gGcBuildableShipGlobals + 0x468) = 100; }
int cGcBuildMenu::GetCorvetteComplexityLimit() const { return *reinterpret_cast<int *>(gGcBuildableShipGlobals + 0x468); }
void cGcBuildMenu::BuildBuildingGroups() {
    int n = 2; for (auto &p : gMade) n += *reinterpret_cast<int *>(p + 0x1F0);
    *reinterpret_cast<int *>(reinterpret_cast<char *>(this) + 0x1C40 + 0x3C) = n; gRebuilt++;
}
void cGcBuildMenu::Prepare() { BuildBuildingGroups(); }
void cGcQuickMenu::Prepare() { reinterpret_cast<cGcBuildMenu *>(reinterpret_cast<char *>(this) + 0xAF40)->Prepare(); }
void cGcHUDManager::Prepare() { reinterpret_cast<cGcQuickMenu *>(reinterpret_cast<char *>(this) + 0x1542F0)->Prepare(); }
cGcHUDManager *cGcApplication::GetHUDManager() { return reinterpret_cast<cGcHUDManager *>(gHudData); }
static void dumpMenu(const std::string &to) {   // 第一行：索引条数、重建次数、护卫舰上限、作物连接距离、生物发电机产量；之后每行一个部件和它的分组
    FILE *f = fopen((to + "~").c_str(), "w"); if (!f) return;
    fprintf(f, "%d %d %d %g %d\n", *reinterpret_cast<int *>(gHudData + 0x1542F0 + 0xAF40 + 0x1C7C), gRebuilt, *reinterpret_cast<int *>(gGcBuildableShipGlobals + 0x468), double(*reinterpret_cast<float *>(gWired[0] + 0x20)), *reinterpret_cast<int *>(gWired[1] + 0x3C));
    for (auto &p : gMade) {
        char *g; memcpy(&g, p + 0x1E8, 8); fprintf(f, "%.16s", p + 0x208);
        for (int i = 0; i < *reinterpret_cast<int *>(p + 0x1F0); i++) fprintf(f, " %.16s/%.16s", g + i * 0x28, g + i * 0x28 + 16);
        fputc('\n', f);
    }
    fclose(f); rename((to + "~").c_str(), to.c_str());
}
// 摆放判定：开头照真实游戏那样先查栈再干活。why 是判定出的原因；返回预览看到的结果，并检查保存的寄存器没被弄乱
__attribute__((visibility("default"), used)) char gGcBuildingGlobals[0x1000];
extern "C" __attribute__((visibility("default"), used)) char gGcVehicleGlobals[0x1000] = {};
__attribute__((constructor)) static void divePush() { *reinterpret_cast<float *>(gGcVehicleGlobals + 0xE0C) = 18; *reinterpret_cast<float *>(gGcVehicleGlobals + 0xE18) = 13; }
__attribute__((visibility("default"), used)) void diveControl() __asm__("__ZN19cGcVehicleComponent23UpdateUnderwaterControlERK10cTkVector2RfS3_S3_f");
void diveControl() {}
__attribute__((visibility("default"), used)) void subControl() __asm__("__ZN19cGcVehicleComponent13UpdateControlEf");
void subControl() {}
// 两辆载具：0 是陆地车（水下推力为 0），1 是潜艇。升降按真实游戏的公式和参数算
static char gCar[2][0x2700], gCarData[2][0x400]; static float gSpeed = 0;
extern "C" __attribute__((visibility("default"), used)) int subCount() __asm__("__ZN16cTkComponentPoolI19cGcVehicleComponentE16GetNumComponentsEv"); int subCount() { return 2; }
extern "C" __attribute__((visibility("default"), used)) char *subAt(int) __asm__("__ZN16cTkComponentPoolI19cGcVehicleComponentE12GetComponentEi"); char *subAt(int i) { return gCar[i]; }
static float &num4(char *p, int at) { return *reinterpret_cast<float *>(p + at); }
static void swim() {
    for (int i = 0; i < 2; i++) { char *d = gCarData[i]; memcpy(gCar[i] + 0x40, &d, 8); if (!num4(d, 0x388)) num4(d, 0x388) = 22; num4(d, 0x390) = i ? 10 : 0; num4(gCar[i], 0x168C) = gSwim; }
    float top = num4(gCarData[1], 0x388), sum = 0;
    for (int n = 0; n < 60; n++) {
        float q = std::min(1.f, std::max(0.f, (gSpeed - .7f * top) / (.3f * top)));
        gSpeed += .016f * ((gSwim > 0 ? num4(gGcVehicleGlobals, 0xE18) * (1 - q) : gSwim < 0 ? -num4(gGcVehicleGlobals, 0xE0C) * std::min(1.f, 1 - std::min(0.f, q)) : 0) - .76f * gSpeed); sum += gSpeed;
    }
    std::string to = std::string(getenv("HOME") ?: ".") + "/swim"; FILE *f = fopen((to + "~").c_str(), "w");
    if (f) { fprintf(f, "%d %g %g %g", gSwim, double(gSpeed * 3.6f), double(top), double(num4(gCarData[0], 0x388))); fclose(f); rename((to + "~").c_str(), to.c_str()); }
}
int cGcPlayerState::GetNumBuildable(const cGcProductData &) const { return gStuff; }
struct cGcDifficultySettings { X bool IsCraftingFree() const; }; bool cGcDifficultySettings::IsCraftingFree() const { return gFree; }
const cGcProductData *cGcBaseBuildingManager::GetProduct(const cGcBaseBuildingEntry &) const { return reinterpret_cast<const cGcProductData *>(data); }
void cGcBaseBuildingPlayerPlacement::SetValidPosition(bool ok, eInvalidPlacementReason why, sInvalidPlacementMetadata &) { int &r = *reinterpret_cast<int *>(data + 0x368); if (ok) { r = 0x1A; data[0x36C] = 0; } else if (why < r) { r = why; data[0x36C] = 'x'; } }
extern "C" __attribute__((used, visibility("hidden"))) void judge(cGcBaseBuildingPlayerPlacement *p, char *big) {
    memset(big, 0x55, 0x1D00); if (gEmpty) return;
    *reinterpret_cast<int *>(p->data + 0x368) = 0x19; auto &m = *reinterpret_cast<cGcBaseBuildingPlayerPlacement::sInvalidPlacementMetadata *>(p->data + 0x36C);
    p->SetValidPosition(true, kNone, m); if (gVerdict != 0x1A) p->SetValidPosition(false, eInvalidPlacementReason(gVerdict), m); }
__attribute__((naked)) void cGcBaseBuildingManager::UpdatePlacementMode(cGcBaseBuildingPlayerPlacement &, float) {
    asm("stp d9, d8, [sp, #-0x50]!\n stp x28, x27, [sp, #0x10]\n stp x22, x21, [sp, #0x20]\n stp x20, x19, [sp, #0x30]\n stp x29, x30, [sp, #0x40]\n add x29, sp, #0x40\n mov w9, #0x1d10\n"
        "adrp x16, ___chkstk_darwin@GOTPAGE\n ldr x16, [x16, ___chkstk_darwin@GOTPAGEOFF]\n blr x16\n sub sp, sp, #0x1, lsl #12\n sub sp, sp, #0xd10\n"
        "mov x19, #1\n mov x20, #2\n mov x21, #3\n mov x28, #4\n fmov d8, #5.0\n mov x0, x1\n mov x1, sp\n bl _judge\n"
        "add sp, sp, #0x1, lsl #12\n add sp, sp, #0xd10\n ldp x29, x30, [sp, #0x40]\n ldp x20, x19, [sp, #0x30]\n ldp x22, x21, [sp, #0x20]\n ldp x28, x27, [sp, #0x10]\n ldp d9, d8, [sp], #0x50\n ret"); }
// 像游戏的声音线程那样，查栈前后都指望寄存器不变：x0–x17 和 x30 之外的都不许动。返回 1 表示没被弄乱
__attribute__((naked, noinline)) static int steady() {
    asm("stp x29, x30, [sp, #-0x20]!\n mov x29, sp\n mov x0, #256\n mov x1, #257\n mov x2, #258\n mov x3, #259\n mov x4, #260\n mov x5, #261\n mov x6, #262\n mov x7, #263\n mov x8, #264\n mov x10, #266\n mov x11, #267\n mov x12, #268\n mov x13, #269\n mov x14, #270\n mov x15, #271\n mov x17, #273\n mov x9, #0x3000\n fmov d0, #3.0\n"
        "adrp x16, ___chkstk_darwin@GOTPAGE\n ldr x16, [x16, ___chkstk_darwin@GOTPAGEOFF]\n str x16, [sp, #0x10]\n blr x16\n"
        " cmp x0, #256\n b.ne 1f\n cmp x1, #257\n b.ne 1f\n cmp x2, #258\n b.ne 1f\n cmp x3, #259\n b.ne 1f\n cmp x4, #260\n b.ne 1f\n cmp x5, #261\n b.ne 1f\n cmp x6, #262\n b.ne 1f\n cmp x7, #263\n b.ne 1f\n cmp x8, #264\n b.ne 1f\n cmp x10, #266\n b.ne 1f\n cmp x11, #267\n b.ne 1f\n cmp x12, #268\n b.ne 1f\n cmp x13, #269\n b.ne 1f\n cmp x14, #270\n b.ne 1f\n cmp x15, #271\n b.ne 1f\n cmp x17, #273\n b.ne 1f\n cmp x9, #3, lsl #12\n b.hi 1f\n ldr x9, [sp, #0x10]\n cmp x16, x9\n b.ne 1f\n fmov d1, #3.0\n fcmp d0, d1\n b.ne 1f\n mov x9, sp\n cmp x9, x29\n b.ne 1f\n mov w0, #1\n b 2f\n1: mov w0, #0\n2: ldp x29, x30, [sp], #0x20\n ret"); }
static std::atomic<int> gUpset{0};   // 寄存器被弄乱的次数
static cGcBaseBuildingPlayerPlacement gPlacing;
static std::atomic<int> gProbes{0};
__attribute__((noinline)) static int deep(int n) { volatile char big[0x3000]; big[n] = char(n); return big[n] + (n ? deep(n - 1) : 0); }   // 别处也用到栈检查的函数
// 命令 place：部件序号、所在基地种类（-1 为不在基地）、原因、这里能不能建|材料|免材料|没走到判定|已摆好的编号、总量
static void tryPlace(int part, int type, int why, int how, int weight, const char *id) {
    static char base[0x400], *bases[2] = {base, nullptr}; static char *entry; entry = gMade[part]; char **ref = &entry; auto &d = gPlacing.data;
    memset(d, 0, sizeof d); memcpy(d + 0xA8, &ref, 8); *reinterpret_cast<uint16_t *>(d + 0x444) = type < 0 ? 0xFFFF : 0; *reinterpret_cast<int *>(d + 0x368) = 0x12;
    if (how & 16) *reinterpret_cast<int *>(d + 0xA4) = 2, *reinterpret_cast<int *>(d + 0x448) = 0x80001;
    if (how & 32) strcpy(d + 0x568, "OTHER"); if (how & 64) d[0xA1] = 1;
    *reinterpret_cast<int *>(base + 0x23C) = type < 0 ? 0 : type; *reinterpret_cast<int *>(base + 0x314) = weight; *reinterpret_cast<int *>(gs + 0x316E8C) = 2;
    char **b = bases; memcpy(gs + 0x316E90, &b, 8); gVerdict = why; gGeneral = how & 1 ? 0xB : 0x1A; gStuff = !(how & 2); gFree = how & 4; gEmpty = how & 8;
    double before = 7.5, after; asm volatile("fmov d10, %d1\n fmov %d0, d10" : "=w"(after) : "w"(before) : "d10");
    std::atomic<bool> stop{false}; std::thread busy([&] { while (!stop) gProbes += deep(6) == 21, gUpset += !steady(); });   // 同时有别的线程在查栈
    for (int i = 0; i < 200 || !gProbes; i++) { if (!(how & 8)) *reinterpret_cast<int *>(d + 0x368) = 0x19; cGcBaseBuildingManager::mBaseBuildingManager.UpdatePlacementMode(gPlacing, .016f); }
    stop = true; busy.join();
    std::string to = std::string(getenv("HOME") ?: ".") + "/placed"; FILE *f = fopen((to + "~").c_str(), "w");
    if (f) { fprintf(f, "%s %d %d %g %d %g %d", id, *reinterpret_cast<int *>(d + 0x368), d[0x36C], double(*reinterpret_cast<float *>(gGcBuildingGlobals + 0xB40)), gProbes.exchange(0) > 0, after, gUpset.exchange(0)); fclose(f); rename((to + "~").c_str(), to.c_str()); }
}
static void showParts() {
    static char seen[sizeof gMade]; static int most; int now = cGcBuildMenu().GetCorvetteComplexityLimit(); if (most == now && !memcmp(seen, gMade, sizeof seen)) return; most = now; memcpy(seen, gMade, sizeof seen);
    std::string to = std::string(getenv("HOME") ?: ".") + "/parts"; dumpMenu(std::string(getenv("HOME") ?: ".") + "/menu"); FILE *f = fopen((to + "~").c_str(), "wb"); if (f) { fwrite(gMade, 1, sizeof gMade, f); fclose(f); rename((to + "~").c_str(), to.c_str()); }
}
int main(int argc, char **argv) {
    for (int i = 0; i < argc; i++) printf("参数[%d]=%s\n", i, argv[i]);
    printf("附加库=%s\n", getenv("DYLD_INSERT_LIBRARIES") ?: ""); fflush(stdout);
    if (argc > 1 && !strcmp(argv[1], "exit")) return 0;
    gApplication.data = gs; gApplication.state = &playState;
    static char curves[0xD200]; memcpy(curves + 0xD174, "\0\1\1\1\2\2\2", 7); *reinterpret_cast<char **>(gs) = curves;
    *reinterpret_cast<void **>(sim + 0x25F770) = sim;
    solar(); buildTable(); reinterpret_cast<cGcHUDManager *>(gHudData)->Prepare(); *reinterpret_cast<float *>(gGcBuildingGlobals + 0xB40) = 200;
    auto init = [](cGcInventoryStore &s) { s.w = 10; s.h = 3; s.cap = 24; s.grade = 2; s.items = {256, 0, calloc(256, 48)}; for (int y = 0; y < 3; y++) s.bits[y] = y < 2 ? 0x3FF : 0xF; strcpy(s.rest, "BLD_STORAGE_NAME"); };
    for (auto &r : S) for (auto &s : r) init(s);
    for (auto &s : T) init(s);
    strcpy(S[15][0].rest, "矿石\"仓");
    S[6][0].cap = 0; S[6][0].bits[0] = S[6][0].bits[1] = S[6][0].bits[2] = 0;   // 没有货舱的飞船
    static Special sp[] = {{3, 0, 4}, {4, 0, 0}}; S[5][0].sp = {2, 2, sp};
    put(0, -1, "FUEL1", 0, 0, 250, 9999, 0); put(0, -1, "CASING", 1, 0, 3, 10, 2); put(1, -1, "PROTECT", 0, 0, 40, 100, 1); put(1, -1, "SCAN1", 1, 0, -1, 0, 1);
    put(4, 0, "LAND1", 0, 0, 77, 9999, 0); put(5, 0, "LAUNCHER", 0, 0, 10, 200, 1); put(4, 1, "OXYGEN", 2, 1, 5, 9999, 0); put(7, -1, "ANTIMATTER", 0, 0, 2, 10, 2);
    put(3, -1, "LASER", 0, 0, 90, 200, 1); put(10, 2, "FUEL1", 0, 0, 8, 9999, 0); put(15, -1, "LAND1", 1, 0, 33, 9999, 0);
    put(15, -1, "\x80\x84\x01\xF2\x3B\xD8#00000", 5, 0, 1, 1, 2); put(15, -1, "\x80\x80\x02\xF2\x22\xD8#00042", 6, 0, 1, 1, 2); put(15, -1, "\x80\x80\x03\xF2\x3B\xD8#00000", 7, 0, 1, 1, 2);   // 打包的科技：普通、升级模块、认不出
    for (auto &t : kTech) t.category = t.choice, t.chargeable = t.charge > 0 && strcmp(t.id, "JET1");
    put(1, -1, "JET1", 2, 0, 1, 100, 1);   // 有数量和上限，但不需要充能
    auto hurt = [](int c, int s, const char *id, int x) { put(c, s, id, x, 0, 5, 200, 1); find(pick(c, s), x, 0)->damage = 1; };
    hurt(5, 1, "LAUNCHER", 5); hurt(5, 0, "LAUNCHER", 6); hurt(4, 1, "SHIPSLOT_DMG1", 6); hurt(4, 0, "SHIPSLOT_DMG1", 8); hurt(5, 1, "LAUNCHER", 7);
    static Special b1[] = {{6, 0, 3}, {7, 0, 0}, {6, 0, 4}}, b0[] = {{8, 0, 3}}; S[4][1].sp = {3, 3, b1}; S[4][0].sp = {1, 1, b0};
    T[0].Add({"LASER", 0, 0, 11, 0, 200, 1}); T[1].Add({"LASER", 0, 0, 1, 0, 200, 1});   // T[1] 是手上这把的旧副本
    delete gGone;   // 登记后又注销的输入组件，不该再收到结果
    cTkUserServiceSteam u{}; volatile int junk = 0;
    *reinterpret_cast<uint32_t *>(gInput + 0x1F0) = 4; *reinterpret_cast<uint32_t **>(gInput + 0x1F8) = gChars;
    for (;;) { takeChars(); obey(); look(); solve(); showParts(); swim(); u.Update(.016f); crashHandlerLike(&junk); usleep(16000); }
}
