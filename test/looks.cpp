// 核对 src/looks.h。参数是样子的筛法和颜色的筛法，没有的写 -；标准输入每行一个十六进制的外观种子，合条件的回 1。
// 有第三个参数时输入是星系编号，回这个星系可能的外观种子里合条件的那些
#include "../src/looks.h"
#include <cstdio>
#include <cstring>
int main(int n, char **a) {
    auto text = [](const char *t) { return std::string(strcmp(t, "-") ? t : ""); };
    const Filter filter(text(a[1]), text(a[2]));
    if (!filter.ok()) return puts("读不懂"), 2;
    for (int k : {0, 1, 100, 125}) if (Leap(k).seed(0x3E900E9F6D6DE) != Dice(0x3E900E9F6D6DE).skip(k).seed()) return puts("跳步算错"), 3;
    const Guess guess;
    for (unsigned long long v; scanf("%llx", &v) == 1;) {
        if (n < 4) { printf("%d\n", filter.fits(v)); continue; }
        guess.each(v, filter, [](uint64_t seed) { printf("%016llX ", static_cast<unsigned long long>(seed)); });
        puts("");
    }
}
