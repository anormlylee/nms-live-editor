// 不靠游戏，直接从星系编号算拦截机的外观，先把样子不对的筛掉。
// 外观种子是“按星系编号起头的随机数，跳过若干个后取两个”。紫色星系跳过的个数固定，可以一步跳到；普通星系的因行星位置而变，要把可能的都试一遍。
// 筛出来的都要再交给游戏核对
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

struct Dice {   // 游戏的随机数
    uint32_t value, carry;
    explicit Dice(uint64_t seed) {
        const uint32_t low = static_cast<uint32_t>(seed), high = static_cast<uint32_t>(seed >> 32);
        value = std::max(1u, low), carry = high ^ low ^ (low >> 16 | low << 16);
    }
    Dice(uint32_t v, uint32_t c) : value(v), carry(c) {}
    uint32_t next() {
        const uint64_t t = static_cast<uint64_t>(value) * 0x5A76F899u + carry;
        carry = t >> 32;
        return value = static_cast<uint32_t>(t);
    }
    Dice &skip(int n) { while (n-- > 0) next(); return *this; }
    uint64_t seed() { const uint64_t low = next(); return blend(low, next()); }
    static uint64_t blend(uint64_t low, uint64_t high) {
        uint64_t v = (high << 32 | low) ^ high >> 1;
        v = v * 0x64DD81482CBD31D7u, v ^= v >> 33;
        v = v * 0xE36AA5C613612997u;
        return v ^ v >> 33;
    }
};

// 一步跳过 steps 个随机数再取种子。这种随机数每走一步，等于把“进位和数值连成的 64 位数”乘以乘数、对固定的数取余
class Leap {
    static constexpr uint64_t kMul = 0x5A76F899u, kMod = (kMul << 32) - 1;
    uint64_t far = 1;
    static uint64_t times(uint64_t a, uint64_t b) { return static_cast<unsigned __int128>(a) * b % kMod; }
public:
    uint64_t power() const { return far; }
    static uint64_t ratio(uint64_t power) { return static_cast<uint64_t>((static_cast<unsigned __int128>(power) << 64) / kMod); }   // 显卡没有 128 位的数，取余要靠它
    static uint64_t spread(uint64_t x, uint64_t power) { return times(x << 40, power); }   // 星系号落在进位的第 8 位起，先各算好，用时相加
    explicit Leap(int steps) { for (int i = 0; i <= steps; i++) far = times(far, kMul); }
    // 跳过 steps 个之后的那一个，value 就是它的值
    Dice dice(uint64_t seed) const {
        const Dice d(seed);
        const uint64_t s = times((static_cast<uint64_t>(d.carry) << 32 | d.value) % kMod, far);
        return {static_cast<uint32_t>(s), static_cast<uint32_t>(s >> 32)};
    }
    uint64_t seed(uint64_t system) const {
        Dice d = dice(system);
        const uint64_t low = d.value;
        return Dice::blend(low, d.next());
    }
};

// 面板按零件表和点选的样子编好的筛法，用点隔开的整数：一张表先写几组；每组先写几选一，再逐个写选项：
// -1 是抽中就不合；n（0 起）是可以，它下面有 n 张表但都不用看；-2-n 是可以，后面紧跟着要看的 n 张表
class Looks {
    struct List;
    struct Option { bool dead = false; int skip = 0; std::vector<List> kids; };
    struct List { std::vector<std::vector<Option>> groups; };
    List root;
    bool good = false;
    static bool read(const char *&c, int &v) {
        char *end;
        const long n = strtol(c, &end, 10);
        if (end == c || n < -64 || n > 64 || (*end && *end != '.')) return false;
        v = static_cast<int>(n), c = *end ? end + 1 : end;
        return true;
    }
    static bool parse(const char *&c, List &l, int depth, int &left) {
        int n, many, v;
        if (depth > 16 || !read(c, n) || n < 0) return false;
        l.groups.resize(n);
        for (auto &g : l.groups) {
            if (!read(c, many) || many < 1 || (left -= many) < 0) return false;
            g.resize(many);
            for (auto &o : g) {
                if (!read(c, v)) return false;
                if (v == -1) o.dead = true;
                else if (v >= 0) o.skip = v;
                else {
                    o.kids.resize(-2 - v);
                    for (auto &k : o.kids) if (!parse(c, k, depth + 1, left)) return false;
                }
            }
        }
        return true;
    }
    static bool fits(const List &l, uint64_t seed) {
        struct Later { const List *list; uint32_t low, high; } later[64];   // 先看这张表自己合不合，合了再往下算，省下大半工夫
        int n = 0;
        Dice d(seed);
        for (auto &g : l.groups) {
            const Option &o = g[static_cast<uint64_t>(d.next()) * g.size() >> 32];
            if (o.dead) return false;
            if (o.skip) d.skip(2 * o.skip);
            for (auto &k : o.kids) {
                const uint32_t low = d.next(), high = d.next();
                if (k.groups.empty()) continue;
                if (n < 64) later[n++] = {&k, low, high};
                else if (!fits(k, Dice::blend(low, high))) return false;
            }
        }
        for (int i = 0; i < n; i++) if (!fits(*later[i].list, Dice::blend(later[i].low, later[i].high))) return false;
        return true;
    }
    // 同一张表写成显卡程序里的一个函数，判断和 fits 完全一样。返回函数的编号。最上面那张表收的是起头的随机数，不是种子
    static int write(const List &l, std::string &out, int &made, bool top = false) {
        std::string keep, body, last;
        int kept = 0;
        for (auto &g : l.groups) {
            body += "  go(d);";
            const std::string pick = "mulhi(d.v," + std::to_string(g.size()) + "u)";
            const bool plain = std::all_of(g.begin(), g.end(), [&](const Option &o) { return o.dead || (o.kids.empty() && !o.skip); });
            if (plain && std::none_of(g.begin(), g.end(), [](const Option &o) { return o.dead; })) { body += "\n"; continue; }
            body += "switch(" + pick + "){";
            for (size_t i = 0; i < g.size(); i++) {
                const Option &o = g[i];
                if (o.dead) continue;                        // 没写到的都算不合
                body += "case " + std::to_string(i) + "u:";
                if (o.skip) body += "skip(d," + std::to_string(2 * o.skip) + "u);";
                for (auto &k : o.kids) {
                    if (k.groups.empty()) { body += "go(d);go(d);"; continue; }
                    const std::string n = std::to_string(kept++), f = std::to_string(write(k, out, made));
                    keep += "  uint2 k" + n + "=0;bool h" + n + "=false;\n";
                    body += "go(d);k" + n + ".x=d.v;go(d);k" + n + ".y=d.v;h" + n + "=true;";
                    last += "  if(h" + n + "&&!look" + f + "(k" + n + ".x,k" + n + ".y))return false;\n";
                }
                body += "break;";
            }
            body += "default:return false;}\n";
        }
        out += "inline bool look" + std::to_string(made) + (top ? "(D d){\n" : "(uint a,uint b){D d=sow(blend(a,b));\n") + keep + body + last + "  return true;}\n";
        return made++;
    }
public:
    explicit Looks(const std::string &text) { const char *c = text.c_str(); int left = 4000; good = parse(c, root, 0, left) && !*c && !root.groups.empty(); }
    bool ok() const { return good; }
    bool fits(uint64_t seed) const { return fits(root, seed); }
    std::string metal() const { std::string out; int made = 0; const int f = write(root, out, made, true); return out + "inline bool looks(D d){return look" + std::to_string(f) + "(d);}\n"; }
};

// 面板按主色副色编好的筛法：先是抽到要用的调色板之前要跳过几个随机数，再是调色板 64 格各是第几号颜色，
// 然后每种涂装两个十六进制数：底色可以是哪几号、盖色可以是哪几号（第几位是 1 就可以）。涂装是第四个随机数定的，各种涂装机会一样
class Paint {
    struct Coat { uint64_t base, over; };
    int ids[64] = {};
    std::vector<Coat> coats;
    Leap leap{0};
    bool good = false;
public:
    explicit Paint(const std::string &text) {
        const char *c = text.c_str();
        char *end;
        auto read = [&](int radix, uint64_t &v) {
            if (!isxdigit(static_cast<unsigned char>(*c))) return false;
            v = strtoull(c, &end, radix);
            if (end == c || (*end && *end != '.')) return false;
            c = *end ? end + 1 : end;
            return true;
        };
        uint64_t v, w;
        if (!read(10, v) || v > 1000) return;
        leap = Leap(static_cast<int>(v));
        for (int &id : ids) { if (!read(10, v) || v > 63) return; id = static_cast<int>(v); }
        while (*c && coats.size() < 16) { if (!read(16, v) || !read(16, w)) return; coats.push_back({v, w}); }
        good = !*c && !coats.empty();
    }
    bool ok() const { return good; }
    bool fits(uint64_t seed) const {
        Dice d(seed);
        d.skip(3);
        const size_t which = static_cast<size_t>(static_cast<float>(coats.size()) * static_cast<float>(d.next() * 0x1p-32));
        if (which >= coats.size()) return true;              // 差一点点就越界的极少数，留给后面准确地判断
        const Coat &c = coats[which];
        if (!c.base || !c.over) return false;
        if (!~c.base && !~c.over) return true;
        Dice p = leap.dice(seed);
        int slot = p.value >> 29 << 3;
        slot |= p.next() >> 29;
        const int base = ids[slot];
        if (!(c.base >> base & 1)) return false;
        if (!~c.over) return true;
        slot = p.next() >> 29 << 3, slot |= p.next() >> 29;
        for (int k = 0; k < 64 && ids[slot] == base; k++) slot = (slot + 1) & 63;   // 两个颜色不会一样
        return c.over >> ids[slot] & 1;
    }
    std::string metal() const {                              // 显卡程序里的写法，判断和 fits 完全一样
        std::string out = "constant uint kSlot[64]={", base, over;
        for (int id : ids) out += std::to_string(id) + ",";
        for (auto &c : coats) base += std::to_string(c.base) + "ul,", over += std::to_string(c.over) + "ul,";
        const std::string n = std::to_string(coats.size());
        return out + "};\nconstant ulong kBase[" + n + "]={" + base + "},kOver[" + n + "]={" + over + "};\n"
            "inline bool paint(D s){D d=s;skip(d,4u);uint w=uint(" + n + ".0f*(float(d.v)*2.3283064365386963e-10f));if(w>=" + n + "u)return true;\n"
            "  ulong base=kBase[w],over=kOver[w];if(!base||!over)return false;if(!~base&&!~over)return true;\n"
            "  ulong r=leap(ulong(s.c)<<32|s.v," + std::to_string(leap.power()) + "ul," + std::to_string(Leap::ratio(leap.power())) + "ul);D p{uint(r),uint(r>>32)};\n"
            "  uint t=p.v>>29<<3;go(p);t|=p.v>>29;uint c=kSlot[t];if(!(base>>c&1ul))return false;if(!~over)return true;\n"
            "  go(p);t=p.v>>29<<3;go(p);t|=p.v>>29;for(uint k=0;k<64u&&kSlot[t]==c;k++)t=(t+1u)&63u;return over>>kSlot[t]&1ul;}\n";
    }
};

// 样子和颜色合起来的筛法，两样至少有一样
class Filter {
    std::unique_ptr<const Looks> looks;
    std::unique_ptr<const Paint> paint;
public:
    Filter(const std::string &look, const std::string &colour) {
        if (!look.empty()) looks = std::make_unique<const Looks>(look);
        if (!colour.empty()) paint = std::make_unique<const Paint>(colour);
    }
    bool ok() const { return (looks || paint) && (!looks || looks->ok()) && (!paint || paint->ok()); }
    bool fits(uint64_t seed) const { return (!looks || looks->fits(seed)) && (!paint || paint->fits(seed)); }
    std::string metal() const {
        return (looks ? looks->metal() : "") + (paint ? paint->metal() : "") + "inline bool fits(D d){return " + (looks ? "looks(d)" : "true") + (paint ? "&&paint(d)" : "") + ";}\ninline bool fits(uint a,uint b){return fits(sow(blend(a,b)));}\n";
    }
};

// 一个星系可能的外观种子里，合条件的逐个交给 found
class Guess {
public:
    static constexpr int kFixed = 125;                       // 紫色星系取外观种子前总共用掉这么多个随机数
    static constexpr int kLeast = 200, kMost = 2300;         // 普通星系的：真游戏五十多万个星系里是 273 到 2018，两头再放宽些
private:
    const Leap leap{kFixed};
public:
    static constexpr uint64_t kPurple = 1000, kPurpleEnd = 1128;   // 紫色一段的编号。每个星区最多六十几个；最前面的 1000 号步数和普通星系一样会变
    template <class F> void each(uint64_t system, const Filter &filter, F found) const {
        if (const uint64_t n = system >> 40 & 0xFFF; n > kPurple && n < kPurpleEnd) {
            const uint64_t seed = leap.seed(system);
            if (filter.fits(seed)) found(seed);
            return;
        }
        Dice d(system);
        d.skip(kLeast);
        uint64_t low = d.next();
        for (int k = kLeast; k <= kMost; k++) {
            const uint64_t high = d.next(), seed = Dice::blend(low, high);
            if (filter.fits(seed)) found(seed);
            low = high;
        }
    }
};
