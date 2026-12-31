// 核对 src/looks.h。参数是样子的筛法和颜色的筛法，没有的写 -；标准输入每行一个十六进制的外观种子，合条件的回 1。
// 有第三个参数时输入是星系编号，回这个星系可能的外观种子里合条件的那些。
// 第三个参数是 card 时改为照 src/gpu.mm 的格式，用处理器算一遍同样的范围：起点 多少个星区 找紫色还是别的颜色（1、0）
#include "../src/looks.h"
#include <cstdio>
#include <cstring>
int main(int n, char **a) {
    auto text = [](const char *t) { return std::string(strcmp(t, "-") ? t : ""); };
    const Filter filter(text(a[1]), text(a[2]));
    if (!filter.ok()) return puts("读不懂"), 2;
    for (int k : {0, 1, 100, 125}) if (Leap(k).seed(0x3E900E9F6D6DE) != Dice(0x3E900E9F6D6DE).skip(k).seed()) return puts("跳步算错"), 3;
    const Guess guess;
    if (n > 6 && !strcmp(a[3], "card")) {
        const uint64_t origin = strtoull(a[4], nullptr, 16), rows = strtoull(a[5], nullptr, 10);
        const bool purple = atoi(a[6]);
        for (uint64_t r = 0; r < rows; r++)
            for (uint64_t i = purple ? 1001 : 1; i <= (purple ? 1064 : 1000); i = !purple && i == 640 ? 1000 : i + 1) {
                bool any = false;
                const uint64_t system = i << 40 | (origin >> 32) << 32 | static_cast<uint32_t>(origin + r);
                guess.each(system, filter, [&](uint64_t seed) { printf(any ? " %016llX" : "H %013llX %016llX", any ? static_cast<unsigned long long>(seed) : static_cast<unsigned long long>(system), static_cast<unsigned long long>(seed)), any = true; });
                if (any) puts("");
            }
        return 0;
    }
    for (unsigned long long v; scanf("%llx", &v) == 1;) {
        if (n < 4) { printf("%d\n", filter.fits(v)); continue; }
        guess.each(v, filter, [](uint64_t seed) { printf("%016llX ", static_cast<unsigned long long>(seed)); });
        puts("");
    }
}
