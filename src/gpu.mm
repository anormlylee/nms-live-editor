// GPU 搜索：和快速搜索一样由星系编号算外观，只是交给显卡，一次扫一整个银河。单独一个程序，由模块启动，算的时候不占游戏的内存和线程，出错也不会连累游戏。
// 用法：nmsgpu 起点 第几步 第几个星区 找紫色 找别的颜色 几个银河 样子的筛法 颜色的筛法 [每步只算多少个星区]
//   起点是“银河号 << 32 | 星区”的十六进制。先一个银河一个银河地找紫色星系，全找完再找别的颜色；每个银河都从起点那个星区的编号往后数，绕一圈
// 输出，一行一条：H 星系 种子…（可能合条件的，要交给游戏核对）；Z 第几步 第几个星区 每秒算多少个（到这里为止都算完了）；D 全部算完；E 出错的原因
// 输入：p 先停下，g 接着算，f 满速，h 只用一半；读到结尾就退出，所以游戏退出时它也跟着退出
// 另一种用法：nmsgpu seed 从哪里试起 样子的筛法 颜色的筛法 [格子]。只要外观种子，不管宇宙里有没有。从给的数（十六进制）往后一个个试，不会重复。
//   给了格子（web/nms.js 的 aimer 编的）就不从那里试，改试格子上的：它们已经合颜色和头几个部件，一个顶几千上万个
//   输出 S 种子…（可能合条件的，每批最多给几颗，要交给面板准确核对）；T 一共试了几个 每秒试几个；E 出错的原因。一直试到被叫停；O 格子上的试完了
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cmath>
#include <poll.h>
#include <unistd.h>

#include "looks.h"

static const char *kHead = R"(
#include <metal_stdlib>
using namespace metal;
constant uint A=0x5A76F899u; constant ulong M=0x5A76F898FFFFFFFFul;
struct D{uint v,c;};
inline void go(thread D&d){uint lo=d.v*A,hi=mulhi(d.v,A),n=lo+d.c;d.c=hi+(n<lo);d.v=n;}
inline void skip(thread D&d,uint n){for(;n;n--)go(d);}
inline D sow(ulong s){uint lo=uint(s),hi=uint(s>>32);return D{lo?lo:1u,hi^lo^rotate(lo,16u)};}
inline ulong blend(uint lo,uint hi){ulong v=ulong(hi)<<32|(lo^(hi>>1));v*=0x64DD81482CBD31D7ul;v^=v>>33;v*=0xE36AA5C613612997ul;return v^v>>33;}
inline ulong leap(ulong s,ulong f,ulong g){ulong r=s*f-mulhi(s,g)*M;return r>=M?r-M:r;}
)";
static const char *kTail = R"(
struct P{uint first,galaxy,most,lone,steps,from;ulong f,g;};
struct Hit{uint row,at;};
inline void keep(device atomic_uint*n,device Hit*o,uint row,uint at){uint k=atomic_fetch_add_explicit(n,1,memory_order_relaxed);if(k<CAP)o[k]=Hit{row,at};}
kernel void purple(constant P&p[[buffer(0)]],device atomic_uint*n[[buffer(1)]],device Hit*o[[buffer(2)]],device const ulong*T[[buffer(3)]],uint2 at[[thread_position_in_grid]]){
  D d=sow(ulong(p.galaxy)<<32|(p.first+at.x));uint x=d.c>>8&2047u;ulong base=leap(ulong(d.c&~(2047u<<8))<<32|d.v,p.f,p.g);
  for(uint i=p.from;i<=p.most;i++){ulong s=base+T[x^i];s=s>=M?s-M:s;D e{uint(s),uint(s>>32)};uint a=e.v;go(e);if(fits(a,e.v))keep(n,o,at.x,i<<16);}}
kernel void plain(constant P&p[[buffer(0)]],device atomic_uint*n[[buffer(1)]],device Hit*o[[buffer(2)]],uint2 at[[thread_position_in_grid]]){
  uint i=at.y<p.most?at.y+1:p.lone;D d=sow(ulong(i<<8|p.galaxy)<<32|(p.first+at.x));ulong s=leap(ulong(d.c)<<32|d.v,p.f,p.g);D e{uint(s),uint(s>>32)};uint a=e.v;
  for(uint k=0;k<p.steps;k++){go(e);if(fits(a,e.v))keep(n,o,at.x,i<<16|k);a=e.v;}}
kernel void roll(constant ulong&first[[buffer(0)]],device atomic_uint*n[[buffer(1)]],device Hit*o[[buffer(2)]],uint at[[thread_position_in_grid]]){
  for(uint i=0;i<64u;i++){ulong s=first+(ulong(at)<<6|i);if(fits(uint(s),uint(s>>32)))keep(n,o,at,i);}}
struct G{ulong first;uint big,pad;};
inline ulong add(ulong a,ulong b){ulong s=a+b;return s>=M?s-M:s;}
kernel void walk(constant G&g[[buffer(0)]],device atomic_uint*n[[buffer(1)]],device Hit*o[[buffer(2)]],device const ulong*mid[[buffer(3)]],device const ulong*big[[buffer(4)]],device const ulong*small[[buffer(5)]],uint at[[thread_position_in_grid]]){
  ulong t=(g.first>>6)+at;uint far=uint(t>>6);ulong s=add(mid[far/g.big],big[far%g.big]);device const ulong*d=small+(uint(t&63u)<<6);
  for(uint i=0;i<64u;i++){ulong x=add(s,d[i]);if(uint(x)&&fits(D{uint(x),uint(x>>32)}))keep(n,o,at,i);}}
)";
struct Params { uint32_t first, galaxy, most, lone, steps, from; uint64_t f, g; };
struct Hit { uint32_t row, at; };
enum { CAP = 1 << 20, AHEAD = 3 };
static const uint32_t kPurpleMost = 1064, kUsualMost = 640;   // 真游戏里紫色星系最大是 1064 号，别的颜色见过的最大是 597 号，再放宽些
static const uint64_t kAll = 1ull << 32;                      // 一个银河的星区编号共这么多

static void put(const std::string &s) {
    for (size_t at = 0; at < s.size();) {
        const ssize_t n = write(1, s.data() + at, s.size() - at);
        if (n <= 0) _exit(0);
        at += n;
    }
}
static int fail(const std::string &why) { put("E " + why + "\n"); return 1; }

// 编好、装上显卡程序，不成就是空的
static id<MTLComputePipelineState> ready(id<MTLDevice> card, id<MTLLibrary> lib, NSString *name) { NSError *e = nil; return [card newComputePipelineStateWithFunction:[lib newFunctionWithName:name] error:&e]; }
static id<MTLLibrary> compile(id<MTLDevice> card, const Filter &filter) {
    MTLCompileOptions *how = [MTLCompileOptions new];
    how.preprocessorMacros = @{@"CAP": @(CAP)};
    #pragma clang diagnostic ignored "-Wdeprecated-declarations"
    how.fastMathEnabled = NO;
    NSError *e = nil;
    return [card newLibraryWithSource:@((kHead + filter.metal() + kTail).c_str()) options:how error:&e];
}
// 有吩咐就照办，停着的时候等在这里。返回假说明启动它的程序已经退了
static bool heed(bool &held, double &duty) {
    for (pollfd in{0, POLLIN, 0}; held || poll(&in, 1, 0) > 0;) {
        char c;
        if (read(0, &c, 1) != 1) return false;
        if (c == 'p') held = true;
        if (c == 'g') held = false;
        if (c == 'f') duty = 1;
        if (c == 'h') duty = .5;
    }
    return true;
}

// 格子：aimer 编的，用逗号隔开。先是几维，再是一批落在正中间的状态和每条短边对应的状态（十六进制），最后是每条短边在各维上多长（一格是小步子能走的整个范围）。
// 小步子分两级，范围加起来正好一格，随便哪三个相加都不出界。短的那级范围取到刚好够挑，长的那级走剩下的，这样加出来散得匀，很少重复
struct Grid {
    enum { MID = 256, SMALL = 4096 };
    static constexpr uint64_t kMod = (0x5A76F899ull << 32) - 1;
    std::vector<uint64_t> mid, big, small;
    explicit Grid(const std::string &text) {
        const char *c = text.c_str();
        char *end;
        bool good = true;
        auto next = [&](bool whole, uint64_t &v, double &d) {
            if (!good) return;
            if (whole) v = strtoull(c, &end, 16); else d = strtod(c, &end);
            good = end != c && (*end == ',' || !*end) && (whole ? v < kMod : std::isfinite(d)), c = *end ? end + 1 : end;
        };
        uint64_t n = 0;
        double none = 0;
        next(true, n, none);
        if (!good || n < 1 || n > 12) return;
        std::vector<uint64_t> middle(MID), from(n);
        std::vector<std::vector<double>> edge(n, std::vector<double>(n)), turn(n, std::vector<double>(n));
        for (auto &v : middle) next(true, v, none);
        for (auto &v : from) next(true, v, none);
        for (auto &r : edge) for (auto &v : r) next(false, n, v);
        if (!good || *c) return;
        n = from.size();
        auto left = edge;
        double room = 1;                                     // 一格里有几个格点的倒数
        for (size_t i = 0; i < n; i++) turn[i][i] = 1;
        for (size_t i = 0; i < n; i++) {
            size_t p = i;
            for (size_t r = i; r < n; r++) if (fabs(left[r][i]) > fabs(left[p][i])) p = r;
            std::swap(left[i], left[p]), std::swap(turn[i], turn[p]);
            const double d = left[i][i];
            room *= fabs(d);
            if (!(fabs(d) > 1e-30)) return;
            for (size_t k = 0; k < n; k++) left[i][k] /= d, turn[i][k] /= d;
            for (size_t r = 0; r < n; r++) if (const double f = left[r][i]; r != i) for (size_t k = 0; k < n; k++) left[r][k] -= f * left[i][k], turn[r][k] -= f * turn[i][k];
        }
        if (!(room < 1. / SMALL / 64)) return;
        const double near = pow(4 * SMALL * room, 1. / n);
        auto pick = [&](double wide) {                       // 随便取一个不出这么宽的格点
            for (int guard = 0; guard < 10000; guard++) {
                std::vector<double> want(n), at(n);
                for (auto &w : want) w = (arc4random_uniform(1u << 30) * 0x1p-30 - .5) * wide;
                __int128 sum = 0;
                for (size_t i = 0; i < n; i++) {
                    double k = 0;
                    for (size_t j = 0; j < n; j++) k += want[j] * turn[j][i];
                    k = round(k);
                    for (size_t j = 0; j < n; j++) at[j] += k * edge[i][j];
                    sum = (sum + static_cast<__int128>(k) * from[i]) % kMod;
                }
                if (std::all_of(at.begin(), at.end(), [&](double v) { return fabs(v) <= wide / 2; })) return static_cast<uint64_t>(sum < 0 ? sum + kMod : sum);
            }
            return uint64_t{0};
        };
        for (int i = 0; i < SMALL; i++) small.push_back(pick(near));
        for (int i = 0, most = static_cast<int>(std::min(65536., 1 / room / SMALL / 16)); i < most; i++) big.push_back(pick(1 - near));
        mid = middle;
    }
    bool ok() const { return !mid.empty(); }
    uint64_t many() const { return static_cast<uint64_t>(mid.size()) * big.size() * small.size(); }
    uint64_t at(uint64_t i) const { const uint64_t far = i / SMALL; return ((mid[far / big.size()] + big[far % big.size()]) % kMod + small[i % SMALL]) % kMod; }
};

// 只算外观种子。试的是混合成种子之前的那个 64 位数，它和种子一一对应，所以挨着往后数就行，混合以后自然是散的
static int seeds(uint64_t first, const Filter &filter, const Grid *grid) {
    enum { GIVE = 32 };                                      // 一批最多给几颗，常见的样子一批能合几百万颗，用不着
    id<MTLDevice> card = MTLCreateSystemDefaultDevice();
    if (!card) return fail("没有能用的显卡");
    id<MTLLibrary> lib = compile(card, filter);
    if (!lib) return fail("显卡程序编不出来");
    id<MTLComputePipelineState> pipe = ready(card, lib, grid ? @"walk" : @"roll");
    if (!pipe) return fail("显卡程序装不上");
    id<MTLCommandQueue> queue = [card newCommandQueue];
    id<MTLBuffer> count = [card newBufferWithLength:4 options:0], hits = [card newBufferWithLength:CAP * sizeof(Hit) options:0];
    id<MTLBuffer> mid = nil, big = nil, small = nil;
    if (grid) {
        auto give = [&](const std::vector<uint64_t> &v) { return [card newBufferWithBytes:v.data() length:v.size() * 8 options:0]; };
        mid = give(grid->mid), big = give(grid->big), small = give(grid->small), first = 0;
    }
    bool held = false;
    double duty = .5;
    uint64_t tries = 0;
    for (uint32_t wide = 1 << 18;;) @autoreleasepool {           // 一批派多少个线程，每个连试 64 颗
        if (grid && !(wide = static_cast<uint32_t>(std::min<uint64_t>(wide, (grid->many() - first) >> 6)))) { put("O\n"); return 0; }
        const double since = CFAbsoluteTimeGetCurrent();
        *static_cast<uint32_t *>(count.contents) = 0;
        id<MTLCommandBuffer> job = [queue commandBuffer];
        id<MTLComputeCommandEncoder> e = [job computeCommandEncoder];
        [e setComputePipelineState:pipe];
        const struct { uint64_t first; uint32_t big, pad; } from{first, grid ? static_cast<uint32_t>(grid->big.size()) : 0, 0};
        [e setBytes:&from length:sizeof from atIndex:0];
        if (grid) [e setBuffer:mid offset:0 atIndex:3], [e setBuffer:big offset:0 atIndex:4], [e setBuffer:small offset:0 atIndex:5];
        [e setBuffer:count offset:0 atIndex:1];
        [e setBuffer:hits offset:0 atIndex:2];
        [e dispatchThreads:MTLSizeMake(wide, 1, 1) threadsPerThreadgroup:MTLSizeMake(pipe.threadExecutionWidth, 1, 1)];
        [e endEncoding];
        [job commit];
        [job waitUntilCompleted];
        if (job.status != MTLCommandBufferStatusCompleted) return fail("显卡算到一半出错了");
        const double each = job.GPUEndTime - job.GPUStartTime;
        const Hit *h = static_cast<const Hit *>(hits.contents);
        const uint32_t many = std::min<uint32_t>(*static_cast<uint32_t *>(count.contents), CAP);
        std::string out;
        char b[64];
        for (uint32_t i = 0, kept = 0; i < many && kept < GIVE; i++) {
            const uint64_t v = first + (static_cast<uint64_t>(h[i].row) << 6 | h[i].at), x = grid ? grid->at(v) : 0, lo = static_cast<uint32_t>(x);
            const uint64_t seed = grid ? ((x >> 32) ^ lo ^ (lo >> 16 | (lo << 16 & 0xFFFFFFFF))) << 32 | lo : Dice::blend(static_cast<uint32_t>(v), static_cast<uint32_t>(v >> 32));
            if (!filter.fits(seed)) continue;                // 显卡挑出来的，用处理器再判断一遍
            snprintf(b, sizeof b, "%s%016llX", kept++ ? " " : "S ", static_cast<unsigned long long>(seed)), out += b;
        }
        if (!out.empty()) out += "\n";
        first += static_cast<uint64_t>(wide) << 6, tries += static_cast<uint64_t>(wide) << 6;
        if (duty < 1) usleep(static_cast<useconds_t>(std::min(1., each * (1 / duty - 1)) * 1e6));
        snprintf(b, sizeof b, "T %llu %.0f\n", static_cast<unsigned long long>(tries), 64. * wide / std::max(1e-6, CFAbsoluteTimeGetCurrent() - since));
        put(out + b);
        if (each > 0) wide = static_cast<uint32_t>(std::clamp(wide * std::clamp(.03 / each, .5, 8.), 4096., 268435456.)) & ~255u;   // 一批几十毫秒，免得画面卡住
        if (!heed(held, duty)) return 0;
    }
}

int main(int n, char **a) {
    @autoreleasepool {
        if ((n == 5 || n == 6) && !strcmp(a[1], "seed")) {
            const Filter filter(a[3], a[4]);
            const Grid grid(n == 6 ? a[5] : "");
            return filter.ok() && (n == 5 || grid.ok()) ? seeds(strtoull(a[2], nullptr, 16), filter, n == 6 ? &grid : nullptr) : fail("样子的条件读不懂");
        }
        if (n < 9) return fail("参数不够");
        const uint64_t origin = strtoull(a[1], nullptr, 16);
        int step = atoi(a[2]);
        uint64_t row = strtoull(a[3], nullptr, 10);
        const bool purple = atoi(a[4]), usual = atoi(a[5]);
        const int galaxies = std::clamp(atoi(a[6]), 1, 256), steps = galaxies * (purple + usual);
        const uint64_t rows = n > 9 ? std::min<uint64_t>(kAll, strtoull(a[9], nullptr, 10)) : kAll;
        const Filter filter(a[7], a[8]);
        if (!filter.ok()) return fail("样子的条件读不懂");
        double duty = .5;

        id<MTLDevice> card = MTLCreateSystemDefaultDevice();
        if (!card) return fail("没有能用的显卡");
        id<MTLLibrary> lib = compile(card, filter);
        if (!lib) return fail("显卡程序编不出来");
        id<MTLComputePipelineState> pipes[2];
        for (int i = 0; i < 2; i++) if (!(pipes[i] = ready(card, lib, i ? @"plain" : @"purple"))) return fail("显卡程序装不上");
        id<MTLCommandQueue> queue = [card newCommandQueue];
        struct { id<MTLBuffer> count, hits; id<MTLCommandBuffer> job; uint64_t row; uint32_t wide; } ring[AHEAD];
        for (auto &r : ring) r.count = [card newBufferWithLength:4 options:0], r.hits = [card newBufferWithLength:CAP * sizeof(Hit) options:0], r.job = nil;
        const Leap fixed(Guess::kFixed);
        id<MTLBuffer> spread = [card newBufferWithLength:2048 * 8 options:0];
        for (uint64_t x = 0; x < 2048; x++) static_cast<uint64_t *>(spread.contents)[x] = Leap::spread(x, fixed.power());
        std::vector<Leap> far;                               // 普通星系的每种步数，把显卡挑出来的还原成种子时用
        for (int k = Guess::kLeast; k <= Guess::kMost; k++) far.emplace_back(k);

        bool plain = false, held = false;
        uint32_t galaxy = 0, wide[2] = {1 << 22, 256};       // 一批算多少个星区，按实际用时调到几十毫秒一批，免得画面卡住
        double since = CFAbsoluteTimeGetCurrent(), rate = 0, each = 0;
        uint64_t done = 0;
        auto submit = [&](auto &r) {
            const Leap &to = plain ? far[0] : fixed;
            const Params p{static_cast<uint32_t>(origin + r.row), galaxy, plain ? kUsualMost : kPurpleMost, static_cast<uint32_t>(Guess::kPurple), static_cast<uint32_t>(far.size()), static_cast<uint32_t>(Guess::kPurple + 1), to.power(), Leap::ratio(to.power())};
            *static_cast<uint32_t *>(r.count.contents) = 0;
            r.job = [queue commandBuffer];
            id<MTLComputeCommandEncoder> e = [r.job computeCommandEncoder];
            [e setComputePipelineState:pipes[plain]];
            [e setBytes:&p length:sizeof p atIndex:0];
            [e setBuffer:r.count offset:0 atIndex:1];
            [e setBuffer:r.hits offset:0 atIndex:2];
            [e setBuffer:spread offset:0 atIndex:3];
            [e dispatchThreads:MTLSizeMake(r.wide, plain ? kUsualMost + purple : 1, 1) threadsPerThreadgroup:MTLSizeMake(pipes[plain].threadExecutionWidth, plain ? 8 : 1, 1)];
            [e endEncoding];
            [r.job commit];
        };
        std::string out;
        // 取一批的结果。合条件的太多装不下，就对半分开重算
        auto collect = [&](auto &r) {
            [r.job waitUntilCompleted];
            const bool good = r.job.status == MTLCommandBufferStatusCompleted;
            each = r.job.GPUEndTime - r.job.GPUStartTime;
            r.job = nil;
            if (!good) return false;
            const uint64_t end = r.row + r.wide;
            uint32_t part = r.wide;
            while (r.row < end) {
                uint32_t many = *static_cast<uint32_t *>(r.count.contents);
                if (many > CAP) {
                    if (r.wide == 1) return false;
                    part = r.wide = std::max(1u, r.wide / 2);
                } else {
                    Hit *h = static_cast<Hit *>(r.hits.contents);
                    std::sort(h, h + many, [](const Hit &x, const Hit &y) { return x.row != y.row ? x.row < y.row : x.at < y.at; });
                    uint64_t before = ~0ull;
                    for (uint32_t i = 0; i < many; i++) {
                        const uint64_t system = static_cast<uint64_t>(h[i].at >> 16) << 40 | static_cast<uint64_t>(galaxy) << 32 | static_cast<uint32_t>(origin + r.row + h[i].row);
                        const uint64_t seed = (plain ? far[h[i].at & 0xFFFF] : fixed).seed(system);
                        if (!filter.fits(seed)) continue;    // 显卡挑出来的，用处理器再判断一遍
                        char b[48];
                        if (system != before) snprintf(b, sizeof b, "%sH %013llX", before == ~0ull ? "" : "\n", static_cast<unsigned long long>(system)), out += b;
                        snprintf(b, sizeof b, " %016llX", static_cast<unsigned long long>(seed)), out += b;
                        before = system;
                        if (out.size() > 60000) put(out), out.clear();
                    }
                    if (before != ~0ull) out += "\n";
                    r.row += r.wide;
                    if (r.row >= end) break;
                    r.wide = static_cast<uint32_t>(std::min<uint64_t>(part, end - r.row));
                }
                submit(r);
                [r.job waitUntilCompleted];
                if (r.job.status != MTLCommandBufferStatusCompleted) return false;
                r.job = nil;
            }
            return true;
        };
        for (; step < steps; step++, row = 0) {
            plain = !purple || step >= galaxies, galaxy = ((origin >> 32) + step % galaxies) & 0xFF;
            const double many = plain ? static_cast<double>(kUsualMost + purple) * far.size() : kPurpleMost - Guess::kPurple;
            uint64_t next = row;
            for (int turn = 0; row < rows; turn = (turn + 1) % AHEAD) {
                @autoreleasepool {
                    auto &r = ring[turn];
                    if (r.job) {
                        const uint32_t took = r.wide;
                        if (!collect(r)) return fail("显卡算到一半出错了");
                        row = r.row, done += took;
                        if (each > 0) wide[plain] = static_cast<uint32_t>(std::clamp(took * std::clamp(.03 / each, .5, 2.), 256., 268435456.)) & ~255u;
                        const double now = CFAbsoluteTimeGetCurrent();
                        if (now - since > .5) rate = done * many / (now - since), since = now, done = 0;
                        char b[96];
                        snprintf(b, sizeof b, "Z %d %llu %.0f\n", step, static_cast<unsigned long long>(row), rate);
                        put(out + b), out.clear();
                        if (duty < 1) usleep(static_cast<useconds_t>(std::min(1., each * (1 / duty - 1)) * 1e6));
                    }
                    const double asked = CFAbsoluteTimeGetCurrent();
                    if (!heed(held, duty)) return 0;
                    if (CFAbsoluteTimeGetCurrent() - asked > .1) since = CFAbsoluteTimeGetCurrent(), done = 0;   // 停过，速度重新量
                    if (next < rows && (duty == 1 || !turn)) r.row = next, r.wide = static_cast<uint32_t>(std::min<uint64_t>(wide[plain], rows - next)), next += r.wide, submit(r);
                }
            }
        }
        put("D\n");
    }
}
