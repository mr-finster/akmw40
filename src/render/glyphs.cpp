#include "glyphs.h"
#include <algorithm>
#include <atomic>
#include <unordered_map>
#include <vector>
#include "glyphs_cjk.h"

namespace render::glyph {

namespace {

std::vector<G> g_slots;
std::unordered_map<uint32_t, int> g_latin;
std::unordered_map<uint32_t, int> g_cjk[4];
int g_gen = 0;
std::atomic<int> g_variant{-1};
std::atomic<bool> g_turkish{false};

enum Mark { kNone, kAcute, kGrave, kCirc, kCaron, kTilde, kDiaer, kRing, kBreve, kDot, kCedilla, kOgonek, kStroke };
const char* const kAbove[][2] = {
    {"", ""},
    {"...##..", "..##..."},
    {"..##...", "...##.."},
    {"..###..", ".##.##."},
    {".##.##.", "..###.."},
    {".##..##", "##..##."},
    {".##.##.", ".##.##."},
    {"..###..", "..#.#.."},
    {".#...#.", "..###.."},
    {"...##..", "...##.."},
    {"...##..", "..##..."},
    {"....##.", ".....##"},
    {"...##..", "..##..."},
};

struct Compose {
    uint32_t cp;
    uint32_t base;
    Mark mark;
};
const Compose kCompose[] = {
    {0xC0, 'A', kGrave},  {0xC1, 'A', kAcute},  {0xC2, 'A', kCirc},   {0xC3, 'A', kTilde},  {0xC4, 'A', kDiaer},
    {0xC5, 'A', kRing},   {0xC7, 'C', kCedilla}, {0xC8, 'E', kGrave}, {0xC9, 'E', kAcute},  {0xCA, 'E', kCirc},
    {0xCB, 'E', kDiaer},  {0xCC, 'I', kGrave},  {0xCD, 'I', kAcute},  {0xCE, 'I', kCirc},   {0xCF, 'I', kDiaer},
    {0xD1, 'N', kTilde},  {0xD2, 'O', kGrave},  {0xD3, 'O', kAcute},  {0xD4, 'O', kCirc},   {0xD5, 'O', kTilde},
    {0xD6, 'O', kDiaer},  {0xD9, 'U', kGrave},  {0xDA, 'U', kAcute},  {0xDB, 'U', kCirc},   {0xDC, 'U', kDiaer},
    {0xDD, 'Y', kAcute},  {0x104, 'A', kOgonek}, {0x106, 'C', kAcute}, {0x10C, 'C', kCaron}, {0x118, 'E', kOgonek},
    {0x11A, 'E', kCaron}, {0x11E, 'G', kBreve}, {0x130, 'I', kDot},   {0x141, 'L', kStroke}, {0x143, 'N', kAcute},
    {0x147, 'N', kCaron}, {0x158, 'R', kCaron}, {0x15A, 'S', kAcute}, {0x15E, 'S', kCedilla}, {0x160, 'S', kCaron},
    {0x162, 'T', kCedilla}, {0x164, 'T', kCaron}, {0x16E, 'U', kRing}, {0x170, 'U', kDiaer}, {0x178, 'Y', kDiaer},
    {0x179, 'Z', kAcute}, {0x17B, 'Z', kDot},   {0x17D, 'Z', kCaron},  {0x100, 'A', kDot},   {0x102, 'A', kBreve},
    {0x108, 'C', kCirc},  {0x10A, 'C', kDot},   {0x10E, 'D', kCaron},  {0x110, 'D', kStroke}, {0x112, 'E', kDot},
    {0x116, 'E', kDot},   {0x11C, 'G', kCirc},  {0x122, 'G', kCedilla}, {0x124, 'H', kCirc},  {0x12A, 'I', kDot},
    {0x134, 'J', kCirc},  {0x136, 'K', kCedilla}, {0x139, 'L', kAcute}, {0x13D, 'L', kCaron}, {0x145, 'N', kCedilla},
    {0x150, 'O', kDiaer}, {0x154, 'R', kAcute}, {0x156, 'R', kCedilla}, {0x15C, 'S', kCirc},  {0x16A, 'U', kDot},
    {0x16C, 'U', kBreve}, {0x172, 'U', kOgonek}, {0x174, 'W', kCirc},  {0x176, 'Y', kCirc},
    {0x401, 'E', kDiaer}, {0x419, 0x418, kBreve},
};

struct Drawn {
    uint32_t cp;
    const char* rows[7];
};
const Drawn kDrawn[] = {
    {0xB7, {"........", "........", "...##...", "...##...", "........", "........", "........"}},
    {0x2022, {"........", "..####..", "..####..", "..####..", "..####..", "........", "........"}},
    {0x25C6, {"...#....", "..###...", ".#####..", "#######.", ".#####..", "..###...", "...#...."}},
    {0x2605, {"...#....", "...#....", "#######.", ".#####..", "..###...", ".##.##..", "#.....#."}},
    {0x411, {"#######.", "##......", "##......", "######..", "##...##.", "##...##.", "######.."}},
    {0x413, {"#######.", "##......", "##......", "##......", "##......", "##......", "##......"}},
    {0x414, {"..####..", ".##.##..", ".##.##..", ".##.##..", ".##.##..", "#######.", "##...##."}},
    {0x416, {"##.#.##.", "##.#.##.", ".#####..", "..###...", ".#####..", "##.#.##.", "##.#.##."}},
    {0x417, {".#####..", "##...##.", ".....##.", "..####..", ".....##.", "##...##.", ".#####.."}},
    {0x418, {"##...##.", "##..###.", "##.####.", "#######.", "####.##.", "###..##.", "##...##."}},
    {0x41B, {"..#####.", ".##..##.", ".##..##.", ".##..##.", ".##..##.", ".##..##.", "##...##."}},
    {0x41F, {"#######.", "##...##.", "##...##.", "##...##.", "##...##.", "##...##.", "##...##."}},
    {0x423, {"##...##.", "##...##.", "##...##.", ".######.", ".....##.", "##...##.", ".#####.."}},
    {0x424, {"...#....", ".#####..", "##.#.##.", "##.#.##.", "##.#.##.", ".#####..", "...#...."}},
    {0x426, {"##..##..", "##..##..", "##..##..", "##..##..", "##..##..", "#######.", ".....##."}},
    {0x427, {"##...##.", "##...##.", "##...##.", ".######.", ".....##.", ".....##.", ".....##."}},
    {0x428, {"##.#.##.", "##.#.##.", "##.#.##.", "##.#.##.", "##.#.##.", "##.#.##.", "#######."}},
    {0x429, {"##.#.##.", "##.#.##.", "##.#.##.", "##.#.##.", "##.#.##.", "########", "......##"}},
    {0x42A, {"###.....", ".##.....", ".##.....", ".#####..", ".##..##.", ".##..##.", ".#####.."}},
    {0x42B, {"##....##", "##....##", "##....##", "####..##", "##.##.##", "##.##.##", "####..##"}},
    {0x42C, {"##......", "##......", "##......", "######..", "##...##.", "##...##.", "######.."}},
    {0x42D, {".#####..", "##...##.", ".....##.", "..#####.", ".....##.", "##...##.", ".#####.."}},
    {0x42E, {"##..###.", "##.##.##", "##.##.##", "####.###", "##.##.##", "##.##.##", "##..###."}},
    {0x42F, {".######.", "##...##.", "##...##.", ".######.", "..##.##.", ".##..##.", "##...##."}},
};

void ink(G& g) {
    g.ix0 = 16, g.ix1 = -1, g.iy0 = 16, g.iy1 = -16;
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++)
            if (g.rows[r] >> (15 - c) & 1) {
                g.ix0 = int8_t(std::min<int>(g.ix0, c)), g.ix1 = int8_t(std::max<int>(g.ix1, c));
                g.iy0 = int8_t(std::min<int>(g.iy0, r - 4)), g.iy1 = int8_t(std::max<int>(g.iy1, r - 4));
            }
}

int add(const G& g) {
    g_slots.push_back(g);
    ink(g_slots.back());
    return int(g_slots.size()) - 1;
}

G from8(const uint8_t rows[8]) {
    G g{};
    for (int r = 0; r < 8; r++) g.rows[r + 4] = uint16_t(rows[r] << 8);
    g.adv = 9;
    return g;
}

void put(G& g, int row, const char* art) {
    for (int c = 0; art[c] && c < 16; c++)
        if (art[c] == '#') g.rows[row + 4] |= uint16_t(0x8000 >> c);
}

}

uint32_t decode(const std::string& s, size_t& i) {
    const auto b = [&](size_t k) { return k < s.size() ? uint8_t(s[k]) : uint8_t(0); };
    const uint8_t c = b(i);
    int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if (n == 0) return i++, 0xFFFD;
    uint32_t cp = n == 1 ? c : n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
    for (int k = 1; k < n; k++) {
        if ((b(i + size_t(k)) & 0xC0) != 0x80) return i++, 0xFFFD;
        cp = cp << 6 | (b(i + size_t(k)) & 0x3F);
    }
    i += size_t(n);
    return cp;
}

int normalise(uint32_t cp, uint32_t out[3]) {
    auto one = [&](uint32_t c) { out[0] = c; return 1; };
    if (cp < 0x80) {
        if (cp == 'i' && g_turkish) return one(0x130);
        return one(cp >= 'a' && cp <= 'z' ? cp - 32 : cp);
    }
    switch (cp) {
    case 0xA0: case 0x202F: case 0x2009: return one(' ');
    case 0xDF: case 0x1E9E: out[0] = out[1] = 'S'; return 2;
    case 0xC6: case 0xE6: out[0] = 'A', out[1] = 'E'; return 2;
    case 0x152: case 0x153: out[0] = 'O', out[1] = 'E'; return 2;
    case 0x131: return one('I');
    case 0x2018: case 0x2019: case 0x201A: case 0x2032: case 0xB4: return one('\'');
    case 0x201C: case 0x201D: case 0x201E: case 0xAB: case 0xBB: return one('"');
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2212: return one('-');
    case 0x2026: out[0] = out[1] = out[2] = '.'; return 3;
    case 0xD7: return one('X');
    case 0xD0: case 0xF0: return one('D');
    case 0xD8: case 0xF8: return one('O');
    case 0xFF: return one(0x178);
    case 0x192: return one('F');
    default: break;
    }
    if (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) return one(cp - 0x20);
    if (cp >= 0x100 && cp <= 0x17F) {
        if ((cp >= 0x139 && cp <= 0x148) || (cp >= 0x179 && cp <= 0x17E)) return one(cp & 1 ? cp : cp - 1);
        if (cp == 0x130 || cp == 0x178 || cp == 0x149 || cp == 0x17F) return one(cp);
        return one(cp & 1 ? cp - 1 : cp);
    }
    if (cp >= 0x430 && cp <= 0x44F) cp -= 0x20;
    else if (cp >= 0x450 && cp <= 0x45F) cp -= 0x50;
    if (cp >= 0x400 && cp <= 0x42F) {
        static const char kLike[32] = {'A', 0, 'B', 0, 0, 'E', 0, 0, 0, 0, 'K', 0, 'M', 'H', 'O', 0,
                                       'P', 'C', 'T', 0, 0, 'X', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        if (cp >= 0x410 && kLike[cp - 0x410]) return one(uint32_t(kLike[cp - 0x410]));
        if (cp == 0x405) return one('S');
        if (cp == 0x406) return one('I');
        if (cp == 0x408) return one('J');
    }
    return one(cp);
}

void build(const uint8_t ascii[95][8]) {
    g_slots.clear(), g_latin.clear();
    for (auto& m : g_cjk) m.clear();
    auto letter = [&](uint32_t c) -> G {
        if (c >= 32 && c < 127) return from8(ascii[c - 32]);
        if (auto it = g_latin.find(c); it != g_latin.end()) return g_slots[size_t(it->second)];
        return from8(ascii['?' - 32]);
    };
    for (const Drawn& d : kDrawn) {
        G g{};
        g.adv = 9;
        for (int r = 0; r < 7; r++) put(g, r, d.rows[r]);
        g_latin[d.cp] = add(g);
    }
    for (const Compose& c : kCompose) {
        G g = letter(c.base);
        const char* const* m = kAbove[c.mark];
        if (c.mark == kCedilla || c.mark == kOgonek) put(g, 7, m[0]), put(g, 8, m[1]);
        else if (c.mark == kStroke) put(g, 3, m[0]), put(g, 4, m[1]);
        else put(g, -3, m[0]), put(g, -2, m[1]);
        g_latin[c.cp] = add(g);
    }
    for (const auto& [cp, from] : {std::pair<uint32_t, char>{0xBF, '?'}, {0xA1, '!'}}) {
        G g{};
        g.adv = 9;
        const uint8_t* r = ascii[from - 32];
        int bottom = 7;
        while (bottom > 0 && !r[bottom]) bottom--;
        for (int k = 0; k <= bottom; k++) g.rows[4 + k] = uint16_t(r[bottom - k] << 8);
        g_latin[cp] = add(g);
    }
    auto cjk = [&](int v, const cjk::Glyph* t, size_t n) {
        for (size_t i = 0; i < n; i++) {
            G g{};
            g.adv = 13;
            for (int r = 0; r < 12; r++) g.rows[r + 1] = uint16_t(t[i].rows[r] << 4);
            g_cjk[v][t[i].cp] = add(g);
        }
    };
    cjk(0, cjk::k_ja, sizeof cjk::k_ja / sizeof cjk::k_ja[0]);
    cjk(1, cjk::k_ko, sizeof cjk::k_ko / sizeof cjk::k_ko[0]);
    cjk(2, cjk::k_zh_hans, sizeof cjk::k_zh_hans / sizeof cjk::k_zh_hans[0]);
    cjk(3, cjk::k_zh_hant, sizeof cjk::k_zh_hant / sizeof cjk::k_zh_hant[0]);
    g_gen++;
}

int generation() { return g_gen; }
void set_cjk(int variant) { g_variant = variant; }
void set_turkish(bool on) { g_turkish = on; }
int count() { return int(g_slots.size()); }
const G& at(int slot) { return g_slots[size_t(slot)]; }

int slot_of(uint32_t cp) {
    if (auto it = g_latin.find(cp); it != g_latin.end()) return it->second;
    static const int kOrder[4][4] = {{0, 2, 3, 1}, {1, 0, 2, 3}, {2, 3, 0, 1}, {3, 2, 0, 1}};
    const int gv = g_variant;
    for (int v : kOrder[gv >= 0 && gv < 4 ? gv : 0])
        if (auto it = g_cjk[v].find(cp); it != g_cjk[v].end()) return it->second;
    return -1;
}

float text_width(const std::string& s, float size) {
    float w = 0;
    each(s, [&](int, int slot) { w += float(slot >= 0 ? at(slot).adv : 9); });
    return w * size;
}

float text_cols(const std::string& s) { return text_width(s, 1) / 9; }

bool wide(int slot) { return slot >= 0 && slot < count() && at(slot).adv > 9; }

bool has_wide(const std::string& s) {
    bool any = false;
    each(s, [&](int, int slot) { any |= wide(slot); });
    return any;
}

bool covered(const std::string& s, std::string* missing) {
    bool ok = true;
    for (size_t i = 0; i < s.size();) {
        const size_t at = i;
        uint32_t o[3];
        const int n = normalise(decode(s, i), o);
        for (int k = 0; k < n; k++)
            if (o[k] >= 32 && !(o[k] < 127) && slot_of(o[k]) < 0) {
                ok = false;
                if (missing) *missing += s.substr(at, i - at) + " ";
            }
    }
    return ok;
}

}
