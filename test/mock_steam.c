int steamCalls;
__attribute__((visibility("default"))) void SteamAPI_RunCallbacks(void) { steamCalls++; }
__attribute__((visibility("default"))) void SteamAPI_RegisterCallback(void *cb, int id) { (void)cb; (void)id; }
__attribute__((visibility("default"))) void SteamAPI_UnregisterCallback(void *cb) { (void)cb; }
// 与真实 Steam 相同：第一次调用时让游戏的初始化函数把接口填进上下文，之后直接返回上下文
struct Context { void (*init)(void *); unsigned long counter; void *ctx[4]; };
__attribute__((visibility("default"))) void *SteamInternal_ContextInit(void *p) {
    struct Context *c = p;
    if (!c->counter) { c->init(c->ctx); c->counter = 1; }
    return c->ctx;
}
