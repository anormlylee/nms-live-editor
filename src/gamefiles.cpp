// 读游戏安装目录里的资源包（HGPAK）。文件头之后依次是：文件表、每块压缩后的长度、按 16 字节对齐的数据块。
// 每块解开后 64 KB（个别包更大），用系统自带的 LZ4 解压。0 号文件是全部文件名，每行一个
#include "gamefiles.h"

#include <compression.h>
#include <mach-o/dyld.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <vector>

namespace {
struct Entry { uint8_t hash[16]; uint64_t start, size; };
struct Head { char magic[8]; uint64_t version, files, chunks, packed, data; };
struct Close { void operator()(FILE *f) const { fclose(f); } };
constexpr uint64_t kFileMost = 256u << 20;   // 单个文件最多这么大，再大就当包坏了

struct Pak {
    std::string path;
    std::vector<Entry> files;
    std::vector<uint64_t> length, place;   // 每块的长度与位置；不压缩的包没有
    uint64_t base = 0;
    int shift = 16;

    bool read(FILE *f, uint64_t at, void *to, size_t n) const { return !fseeko(f, static_cast<off_t>(at), SEEK_SET) && fread(to, 1, n, f) == n; }

    bool open(FILE *f) {
        Head h;
        if (!read(f, 0, &h, sizeof h) || memcmp(h.magic, "HGPAK\0\0", 8) || !h.files || h.files > 1u << 20 || h.chunks > 1u << 20) return false;
        files.resize(h.files);
        length.resize(h.packed & 1 ? h.chunks : 0);
        if (fread(files.data(), sizeof(Entry), files.size(), f) != files.size()) return false;
        if (fread(length.data(), 8, length.size(), f) != length.size()) return false;
        base = files[0].start;
        uint64_t end = base, at = h.data;
        for (auto &e : files) {
            if (e.start < base || e.size > kFileMost || e.start > 1ull << 40) return false;
            end = std::max(end, e.start + e.size);
        }
        for (uint64_t n : length) { place.push_back(at); at += (n + 15) & ~15ull; }
        while (!length.empty() && end > base && ((end - base - 1) >> shift) + 1 > length.size() && shift < 24) shift++;
        return true;
    }

    bool get(FILE *f, const Entry &e, std::string &out) const {
        out.clear();
        if (!e.size) return true;
        if (length.empty()) { out.resize(e.size); return read(f, e.start, &out[0], out.size()); }
        const size_t whole = 1u << shift;
        uint64_t from = e.start - base, to = from + e.size;
        std::string raw, one(whole, 0);
        out.reserve(e.size);
        for (uint64_t c = from >> shift; c <= (to - 1) >> shift; c++) {
            if (c >= length.size() || length[c] > whole) return false;
            raw.resize(length[c]);
            if (!read(f, place[c], &raw[0], raw.size())) return false;
            size_t n = raw.size();
            if (n == whole) one = raw;
            else if (!(n = compression_decode_buffer(reinterpret_cast<uint8_t *>(&one[0]), whole, reinterpret_cast<const uint8_t *>(raw.data()), raw.size(), nullptr, COMPRESSION_LZ4_RAW))) return false;
            uint64_t start = c << shift, a = std::max(from, start), b = std::min(to, start + n);
            if (a < b) out.append(one, a - start, b - a);
        }
        return out.size() == e.size;
    }
};

struct Library {
    std::vector<std::unique_ptr<Pak>> paks;
    std::map<std::string, std::pair<const Pak *, size_t>> names;
    std::string problem;
};

// 画拦截机用得着的包。先列的优先：同一个文件可能在多个包里各有一份
const char *const kPaks[] = {"EntitySceneMBIN", "Materials", "MeshCommon", "AnimMBIN", "TexRobots", "TexSpacecraft", "TexSpace", "MetadataEtc", "Precache"};

std::string folder() {
    char p[4096];
    uint32_t n = sizeof p;
    if (_NSGetExecutablePath(p, &n)) return "";
    std::string s = p;
    size_t cut = s.rfind("/MacOS/");
    return cut == std::string::npos ? "" : s.substr(0, cut) + "/Resources/GAMEDATA/MACOSBANKS/";
}

Library *load() {
    auto *lib = new Library;   // 故意不释放：游戏退出时别的线程可能还在用
    std::string dir = folder();
    for (const char *name : kPaks) {
        auto pak = std::make_unique<Pak>();
        pak->path = dir + "NMSARC." + name + ".pak";
        std::unique_ptr<FILE, Close> f(fopen(pak->path.c_str(), "rb"));
        std::string list;
        if (!f || !pak->open(f.get()) || !pak->get(f.get(), pak->files[0], list)) { lib->problem += std::string(lib->problem.empty() ? "" : "、") + name; continue; }
        size_t i = 1;
        for (size_t a = 0; a < list.size() && i < pak->files.size(); i++) {
            size_t b = std::min(list.find('\n', a), list.size());
            std::string one = list.substr(a, b - a);
            while (!one.empty() && (one.back() == '\r' || !one.back())) one.pop_back();
            for (auto &c : one) c = c == '\\' ? '/' : static_cast<char>(tolower(c));
            lib->names.emplace(one, std::make_pair(pak.get(), i));
            a = b + 1;
        }
        lib->paks.push_back(std::move(pak));
    }
    return lib;
}
}  // namespace

bool gameFile(const std::string &name, std::string &out, std::string &why) {
    static const Library &lib = *load();
    auto it = lib.names.find(name);
    if (it == lib.names.end()) { why = "游戏文件里没有 " + name + (lib.problem.empty() ? "" : "（这些资源包打不开：" + lib.problem + "）"); return false; }
    const Pak &pak = *it->second.first;
    std::unique_ptr<FILE, Close> f(fopen(pak.path.c_str(), "rb"));
    if (f && pak.get(f.get(), pak.files[it->second.second], out)) return true;
    why = "读不出 " + name;
    return false;
}
