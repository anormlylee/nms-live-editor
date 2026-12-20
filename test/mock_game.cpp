// 模拟游戏：导出与真实游戏同名的函数，用来离线测试模块、网页接口和启动程序。
#include <unistd.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define X __attribute__((visibility("default"), noinline, used))
extern "C" void SteamAPI_RunCallbacks();
enum eInventoryChoice { IC = 99 };
enum eShipClass { SC = 99 };
template <unsigned long N> struct TkID { char s[N / 8]; };
template <int N, class T> struct cTkFixedString { T s[N]; };
struct cGcInventoryHandle { void *store; int choice, sub; };
struct cGcInventoryElement { char id[16]; int x, y, amount; float damage; int max, type; char a, inst, pad[6]; };
struct cGcTechnology { const char *id; int charge, choice; };
struct Special { int x, y, t; };
struct Vec { uint32_t cap, size; void *p; };
struct alignas(8) cGcInventoryStore {
    uint64_t bits[16]; int16_t w, h, cap, pad; Vec items; char gap[0xC0 - 0x98]; Vec sp; char gap2[0x100 - 0xD0]; int grade; char rest[0x240 - 0x104];
    X int Add(cGcInventoryElement const &);
    X int GetSlotMaxStorage(cGcInventoryElement const &) const;
    X static cGcInventoryElement CreateTechElement(cGcTechnology const &, int);
    X static bool CanInventoryStoreTechnology(eInventoryChoice, cGcTechnology const &, eShipClass);
};
static_assert(sizeof(cGcInventoryStore) == 0x240, "");
static cGcTechnology kTech[] = {{"LAUNCHER", 200, 5}, {"PROTECT", 100, 1}, {"SCAN1", 0, 1}};
static cGcInventoryStore S[10][12];
static cGcInventoryStore *pick(int c, int sub) { return &S[c][(c >= 4 && c <= 6) ? (sub < 0 ? 1 : sub) : 0]; }
int cGcInventoryStore::Add(cGcInventoryElement const &e) { static_cast<cGcInventoryElement *>(items.p)[items.size++] = e; return 1; }
int cGcInventoryStore::GetSlotMaxStorage(cGcInventoryElement const &e) const { return e.type == 1 ? e.max : e.type ? 10 : 9999; }
cGcInventoryElement cGcInventoryStore::CreateTechElement(cGcTechnology const &t, int n) {
    cGcInventoryElement e{}; strcpy(e.id, t.id); e.amount = n; e.max = t.charge; e.type = 1; return e; }
bool cGcInventoryStore::CanInventoryStoreTechnology(eInventoryChoice c, cGcTechnology const &t, eShipClass) { return c == t.choice; }
struct cGcPlayerInventory {
    X cGcInventoryStore *GetInventoryStoreFromChoice(eInventoryChoice, int) const;
    X int SetInventoryElement(cGcInventoryHandle const &, cGcInventoryElement const &);
    X int RemoveFromInventory(cGcInventoryHandle const &, cGcInventoryElement const &);
};
cGcInventoryStore *cGcPlayerInventory::GetInventoryStoreFromChoice(eInventoryChoice c, int s) const { return pick(c, s); }
static cGcInventoryElement *find(cGcInventoryStore *s, int x, int y) {
    auto *e = static_cast<cGcInventoryElement *>(s->items.p);
    for (uint32_t i = 0; i < s->items.size; i++) if (e[i].x == x && e[i].y == y) return e + i;
    return nullptr; }
int cGcPlayerInventory::SetInventoryElement(cGcInventoryHandle const &h, cGcInventoryElement const &e) {
    if (!strcmp(e.id, "REJECT")) return 1;   // 模拟游戏拒绝放入
    auto *s = pick(h.choice, h.sub); if (auto *o = find(s, e.x, e.y)) *o = e; else s->Add(e); return 1; }
int cGcPlayerInventory::RemoveFromInventory(cGcInventoryHandle const &h, cGcInventoryElement const &e) {
    auto *s = pick(h.choice, h.sub); auto *o = find(s, e.x, e.y), *b = static_cast<cGcInventoryElement *>(s->items.p);
    if (o) { memmove(o, o + 1, (b + s->items.size - o - 1) * 48); s->items.size--; } return 1; }
struct cGcPlayerFreighterOwnership { X bool OwnsFreighter() const; };
bool cGcPlayerFreighterOwnership::OwnsFreighter() const { return !getenv("MOCK_NO_FREIGHTER"); }
struct cGcGameState { X void Update(float); X cGcPlayerFreighterOwnership *GetPlayerFreighterOwnership(int); };
cGcPlayerFreighterOwnership *cGcGameState::GetPlayerFreighterOwnership(int) { return reinterpret_cast<cGcPlayerFreighterOwnership *>(this); }
void cGcGameState::Update(float) {}
struct cGcRealityManager {
    X const void *LookupProductByID(TkID<128> const &) const;
    X const void *LookupSubstanceByID(TkID<128> const &) const;
    X const void *LookupTechnologyByID(TkID<128> const &, bool) const;
};
static bool in(const char *s, std::vector<const char *> v) { for (auto *i : v) if (!strcmp(i, s)) return true; return false; }
const void *cGcRealityManager::LookupProductByID(TkID<128> const &i) const { return in(i.s, {"CASING", "ANTIMATTER", "REJECT"}) ? this : nullptr; }
const void *cGcRealityManager::LookupSubstanceByID(TkID<128> const &i) const { return in(i.s, {"FUEL1", "LAND1", "OXYGEN"}) ? this : nullptr; }
const void *cGcRealityManager::LookupTechnologyByID(TkID<128> const &i, bool) const { for (auto &t : kTech) if (!strcmp(t.id, i.s)) return &t; return nullptr; }
static char gs[0x30000];
struct cGcApplication { char pad[0x38]; void *data; X cGcGameState *GetGameState(); X cGcRealityManager *GetRealityManager(); };
cGcGameState *cGcApplication::GetGameState() { return reinterpret_cast<cGcGameState *>(gs); }
cGcRealityManager *cGcApplication::GetRealityManager() { return reinterpret_cast<cGcRealityManager *>(gs); }
__attribute__((visibility("default"), used)) cGcApplication gApplication;
struct cGcPlayerShipOwnership { X bool HasValidShip(int) const; X eShipClass GetPlayerShipClass(int) const; X void GetPlayerShipName(cTkFixedString<127, char> &, int) const; };
bool cGcPlayerShipOwnership::HasValidShip(int i) const { return i < 2; }
eShipClass cGcPlayerShipOwnership::GetPlayerShipClass(int) const { return static_cast<eShipClass>(2); }
void cGcPlayerShipOwnership::GetPlayerShipName(cTkFixedString<127, char> &o, int i) const { strcpy(o.s, i ? "晨\"星" : "远行者"); }
struct cGcPlayerState { X cGcPlayerShipOwnership *GetPlayerShipOwnership(); X void Update(float); X bool IsInventoryFull(eInventoryChoice); };
cGcPlayerShipOwnership *cGcPlayerState::GetPlayerShipOwnership() { return reinterpret_cast<cGcPlayerShipOwnership *>(gs); }
void cGcPlayerState::Update(float) {}
bool cGcPlayerState::IsInventoryFull(eInventoryChoice) { return false; }
struct cTkUserServiceSteam { int n; X void Update(float); };
void cTkUserServiceSteam::Update(float) { SteamAPI_RunCallbacks(); n++; }
X void crashHandlerLike(volatile int *n) { for (int i = 0; i < 4; i++) { SteamAPI_RunCallbacks(); ++*n; } }
static void put(int c, int s, const char *id, int x, int y, int n, int max, int type) {
    cGcInventoryElement e{}; strcpy(e.id, id); e.x = x; e.y = y; e.amount = n; e.max = max; e.type = type; e.inst = 1; pick(c, s)->Add(e); }
int main(int argc, char **argv) {
    for (int i = 0; i < argc; i++) printf("参数[%d]=%s\n", i, argv[i]);
    printf("附加库=%s\n", getenv("DYLD_INSERT_LIBRARIES") ?: ""); fflush(stdout);
    if (argc > 1 && !strcmp(argv[1], "exit")) return 0;
    gApplication.data = gs;
    for (auto &r : S) for (auto &s : r) { s.w = 10; s.h = 3; s.cap = 24; s.grade = 2; s.items = {256, 0, calloc(256, 48)}; for (int y = 0; y < 3; y++) s.bits[y] = y < 2 ? 0x3FF : 0xF; }
    S[6][0].cap = 0; S[6][0].bits[0] = S[6][0].bits[1] = S[6][0].bits[2] = 0;   // 没有货舱的飞船
    static Special sp[] = {{3, 0, 4}, {4, 0, 0}}; S[5][0].sp = {2, 2, sp};
    put(0, -1, "FUEL1", 0, 0, 250, 9999, 0); put(0, -1, "CASING", 1, 0, 3, 10, 2); put(1, -1, "PROTECT", 0, 0, 40, 100, 1); put(1, -1, "SCAN1", 1, 0, -1, 0, 1);
    put(4, 0, "LAND1", 0, 0, 77, 9999, 0); put(5, 0, "LAUNCHER", 0, 0, 10, 200, 1); put(4, 1, "OXYGEN", 2, 1, 5, 9999, 0); put(7, -1, "ANTIMATTER", 0, 0, 2, 10, 2);
    cTkUserServiceSteam u{}; volatile int junk = 0;
    for (;;) { u.Update(.016f); crashHandlerLike(&junk); usleep(16000); }
}
