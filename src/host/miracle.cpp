#include <cstdlib>
#include "miracle.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include "ak_syms.h"

namespace game::miracle {

namespace {

constexpr int kRows = 12, kCols = 16;
constexpr int kLayoutBank = 8;
constexpr int kEntityRoom = 0x14a;

struct Rng {
    uint64_t s;
    uint32_t next() {
        uint64_t z = (s += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return uint32_t((z ^ (z >> 31)) >> 16);
    }
    int range(int lo, int hi) { return lo + int(next() % uint32_t(hi - lo + 1)); }
};

struct Rom {
    const std::vector<uint8_t>& d;
    int off(int bank, uint16_t addr) const { return (bank & 0x0f) * 0x4000 + (addr & 0x3fff); }
    uint8_t at(int o) const { return o >= 0 && size_t(o) < d.size() ? d[size_t(o)] : 0; }
    uint16_t w(int o) const { return uint16_t(at(o) | at(o + 1) << 8); }
};

bool unpack(const Rom& r, int o, std::vector<uint8_t>& out) {
    out.clear();
    for (int guard = 0; guard < 400; guard++) {
        const uint8_t a = r.at(o);
        if (a == 0) return out.size() == size_t(kRows * kCols);
        if (a & 0x80) {
            for (int i = 0; i < (a & 0x7f); i++) out.push_back(r.at(o + 1 + i));
            o += 1 + (a & 0x7f);
        } else {
            out.insert(out.end(), a, r.at(o + 1));
            o += 2;
        }
        if (out.size() > size_t(kRows * kCols)) return false;
    }
    return false;
}

void pack(const uint8_t* s, int n, std::vector<uint8_t>& out) {
    int i = 0;
    while (i < n) {
        int run = 1;
        while (i + run < n && s[i + run] == s[i] && run < 0x7f) run++;
        if (run >= 3) {
            out.push_back(uint8_t(run));
            out.push_back(s[i]);
            i += run;
            continue;
        }
        int j = i;
        while (j < n && j - i < 0x7f && !(j + 2 < n && s[j] == s[j + 1] && s[j] == s[j + 2])) j++;
        out.push_back(uint8_t(0x80 | (j - i)));
        out.insert(out.end(), s + i, s + j);
        i = j;
    }
    out.push_back(0);
}

struct Ent {
    uint8_t type, y, x, param;
};

struct Source {
    int level = 0, bank = 0, screens = 0;
    uint16_t meta = 0;
    int desc = 0;
    std::vector<uint8_t> grid;
    std::vector<std::vector<Ent>> ents;
    std::vector<uint8_t> first_list, last_list;
    std::vector<uint8_t> solid;
    std::vector<uint8_t> tiles;
    std::vector<uint8_t> flags;
    std::vector<uint16_t> words;
    std::vector<std::vector<uint8_t>> lists;
    int cols() const { return screens * kCols; }
    uint8_t at(int r, int c) const { return grid[size_t(r) * size_t(cols()) + size_t(c)]; }
    bool same(int a, int b) const {
        for (int r = 0; r < kRows; r++)
            if (at(r, a) != at(r, b)) return false;
        return true;
    }
    bool floor(int c) const {
        for (int r = kRows / 2; r < kRows; r++)
            if (solid[at(r, c)]) return true;
        return false;
    }
};

int special_len(uint8_t c, uint8_t next) { return (c & 0x01) ? 5 : (c & 0x02) ? 2 : (c & 0x04) ? 5 : 2 + next; }

std::vector<uint8_t> raw_list(const Rom& r, int o) {
    std::vector<uint8_t> v;
    for (int guard = 0; guard < 8; guard++) {
        const uint8_t c = r.at(o);
        if (!(c & 0x80)) break;
        const int n = special_len(c, r.at(o + 1));
        for (int i = 0; i < n; i++) v.push_back(r.at(o + i));
        o += n;
    }
    const int n = r.at(o);
    for (int i = 0; i < 1 + 4 * n; i++) v.push_back(r.at(o + i));
    return v;
}

size_t plain_at(const std::vector<uint8_t>& v) {
    size_t i = 0;
    while (i < v.size() && (v[i] & 0x80)) i += size_t(special_len(v[i], i + 1 < v.size() ? v[i + 1] : 0));
    return i;
}

void strip_banned(std::vector<uint8_t>& v) {
    const size_t q = plain_at(v);
    if (q >= v.size()) return;
    std::vector<uint8_t> keep;
    int n = 0;
    for (int e = 0; e < v[q] && q + 4 + 4 * size_t(e) < v.size(); e++) {
        const uint8_t* p = &v[q + 1 + 4 * size_t(e)];
        if ((p[0] == 0x51 && p[3] == 0) || (p[0] == 0x52 && p[3] == 1)) continue;
        keep.insert(keep.end(), p, p + 4);
        n++;
    }
    const size_t tail = q + 1 + 4 * size_t(v[q]);
    std::vector<uint8_t> out(v.begin(), v.begin() + long(q));
    out.push_back(uint8_t(n));
    out.insert(out.end(), keep.begin(), keep.end());
    if (tail < v.size()) out.insert(out.end(), v.begin() + long(tail), v.end());
    v = out;
}

bool kind_flies(int t) {
    return t == 0x20 || t == 0x36 || t == 0x2d || t == 0x33 || t == 0x4f || t == 0x23 || t == 0x2e || t == 0x35 || t == 0x30 || t == 0x34 ||
           t == 0x31 || t == 0x32 || t == 0x3d || (t >= 0x40 && t <= 0x43);
}

bool ends_level(int t) { return (t >= 0x1c && t <= 0x1f) || t == 0x43 || t == 0x44 || (t >= 0x46 && t <= 0x48) || (t >= 0x50 && t <= 0x52); }
bool is_boss(int t) { return (t >= 0x25 && t <= 0x28) || t == 0x49 || t == 0x4a; }
bool is_ghost_entry(int t) { return t == 0x63; }
bool not_creature(int t) {
    static const bool old = std::getenv("AK_BOSS_POOL_OLD") != nullptr;
    static const bool k63_old = std::getenv("AK_KAVE63_OLD") != nullptr;
    return ends_level(t) || (!old && is_boss(t)) || (!k63_old && is_ghost_entry(t));
}
template <class V> bool crowds(const V& es, int x, int y) {
    static const bool old = std::getenv("AK_STACK_OLD") != nullptr;
    if (old) return false;
    for (const auto& e : es)
        if (std::abs(int(e.x) - x) < 16 && std::abs(int(e.y) - y) < 16) return true;
    return false;
}
void flames_apart(std::vector<std::vector<uint8_t>>& lists) {
    static const bool old = std::getenv("AK_RING_FLAME_OLD") != nullptr;
    if (old) return;
    std::vector<int> standing;
    for (size_t k = 0; k < lists.size(); k++) {
        const std::vector<uint8_t>& v = lists[k];
        const size_t o = plain_at(v);
        for (int i = 0; o < v.size() && i < v[o] && o + 4 + 4 * size_t(i) < v.size() + 1; i++)
            if (v[o + 1 + 4 * size_t(i)] == 0x57) standing.push_back(int(k) * 256 + v[o + 3 + 4 * size_t(i)]);
    }
    if (standing.empty()) return;
    for (size_t k = 0; k < lists.size(); k++) {
        std::vector<uint8_t>& v = lists[k];
        const size_t o = plain_at(v);
        if (o >= v.size()) continue;
        std::vector<uint8_t> keep;
        for (int i = 0; i < v[o] && o + 4 + 4 * size_t(i) < v.size() + 1; i++) {
            const uint8_t* e = &v[o + 1 + 4 * size_t(i)];
            bool near = false;
            for (int sx : standing) near |= e[0] == 0x3d && std::abs(int(k) * 256 + e[2] - sx) < 64;
            if (!near) keep.insert(keep.end(), e, e + 4);
        }
        if (keep.size() / 4 == v[o]) continue;
        v.resize(o);
        v.push_back(uint8_t(keep.size() / 4));
        v.insert(v.end(), keep.begin(), keep.end());
    }
}
bool on_one(const std::vector<uint8_t>& v, int x, int y) {
    std::vector<Ent> es;
    for (int i = 0; !v.empty() && i < v[0] && size_t(4 + 4 * i) < v.size(); i++) es.push_back({v[size_t(1 + 4 * i)], v[size_t(2 + 4 * i)], v[size_t(3 + 4 * i)], v[size_t(4 + 4 * i)]});
    return crowds(es, x, y);
}
bool shaft_room(const std::vector<std::vector<uint8_t>>& lists, int k, const std::vector<uint8_t>* cur = nullptr) {
    static const bool cap_old = std::getenv("AK_SCREEN_CAP_OLD") != nullptr;
    if (cap_old) return true;
    auto n = [&](int kk) {
        if (kk == k && cur) return int((*cur)[0]);
        if (kk < 0 || kk >= int(lists.size()) || lists[size_t(kk)].empty()) return 0;
        const size_t o = plain_at(lists[size_t(kk)]);
        return o < lists[size_t(kk)].size() ? int(lists[size_t(kk)][o]) : 0;
    };
    return n(k) < 6 && n(k) + n(k - 1) < 10 && n(k) + n(k + 1) < 10;
}

bool is_frog(int t) { return t == 0x2f || t == 0x37; }

bool is_storm(int t) { return t == 0x40 || t == 0x41; }
struct StormClouds {
    std::vector<std::pair<int, int>> at;
    bool crowded(int x, int y) const {
        static const bool old = std::getenv("AK_STORM_STACK_OLD") != nullptr;
        if (old) return false;
        for (const auto& [cx, cy] : at)
            if (std::abs(cx - x) < 120 && std::abs(cy - y) < 192) return true;
        return false;
    }
    void add_list(const std::vector<uint8_t>& v, int x0, int y0) {
        const size_t o = plain_at(v);
        for (int i = 0; o < v.size() && i < v[o] && o + 4 + 4 * size_t(i) < v.size() + 1; i++)
            if (is_storm(v[o + 1 + 4 * size_t(i)])) at.push_back({x0 + v[o + 3 + 4 * size_t(i)], y0 + v[o + 2 + 4 * size_t(i)]});
    }
};
template <class Solid> bool hop_clear(Solid solid, int x, int y) {
    for (int r = std::max(0, y - 36) / 16; r <= (y - 1) / 16; r++)
        for (int c = x / 16; c <= (x + 15) / 16; c++)
            if (solid(r, c)) return false;
    return true;
}

int stand_gap(const std::vector<int>& g) {
    std::map<int, int> n;
    for (int v : g) n[v]++;
    int best = 0, cnt = 0;
    for (auto& [v, k] : n)
        if (k > cnt) best = v, cnt = k;
    return best >= 1 && best <= 24 && cnt * 10 >= int(g.size()) * 6 ? best : 0;
}

std::vector<std::pair<size_t, size_t>> list_space(const Rom& r) {
    constexpr int kLevels = 17;
    auto spans = [&](int l, std::vector<std::pair<size_t, size_t>>& out) {
        const uint16_t et = r.w(int(sym::rom_entitiesDescriptorsPointers) + 2 * (l - 1));
        int n = 80;
        for (int m = 1; m <= kLevels + 1; m++) {
            const uint16_t o2 = r.w(int(sym::rom_entitiesDescriptorsPointers) + 2 * (m - 1));
            if (o2 > et) n = std::min(n, (o2 - et) / 2);
        }
        out.push_back({size_t(r.off(2, et)), size_t(r.off(2, et)) + 2 * size_t(n)});
        for (int i = 0; i < n; i++) {
            const int o = r.off(2, r.w(r.off(2, uint16_t(et + 2 * i))));
            out.push_back({size_t(o), size_t(o) + raw_list(r, o).size()});
        }
    };
    std::vector<std::vector<std::pair<size_t, size_t>>> all(kLevels + 1);
    for (int l = 1; l <= kLevels; l++) spans(l, all[size_t(l)]);
    std::vector<std::pair<size_t, size_t>> got;
    for (int l = 1; l <= kLevels; l++) {
        size_t lo = ~size_t(0), hi = 0;
        for (size_t i = 1; i < all[size_t(l)].size(); i++) lo = std::min(lo, all[size_t(l)][i].first), hi = std::max(hi, all[size_t(l)][i].second);
        if (lo >= hi || lo < size_t(2 * 0x4000) || hi > size_t(3 * 0x4000 - kEntityRoom)) continue;
        bool shared = false;
        for (int m = 1; m <= kLevels && !shared; m++)
            if (m != l)
                for (const auto& [a, b] : all[size_t(m)]) shared |= a < hi && b > lo;
        if (!shared) got.push_back({lo, hi});
    }
    return got;
}

size_t list_put(std::vector<std::pair<size_t, size_t>>& space, size_t n) {
    for (auto& [a, b] : space)
        if (b - a >= n) {
            a += n;
            return a - n;
        }
    return 0;
}

int wall_in_boxes(std::vector<uint8_t>& g, int cols, int r0, int r1, const std::vector<uint8_t>& solid, const std::vector<uint8_t>& flags) {
    auto at = [&](int y, int x) -> uint8_t& { return g[size_t(y) * size_t(cols) + size_t(x)]; };
    auto breaks = [&](int b) { return solid[size_t(b)] && (flags[size_t(b)] & 6) == 6; };
    int n = 0;
    for (int y = r0; y <= r1; y++)
        for (int x = 0; x < cols; x++) {
            const int b = at(y, x);
            if (!solid[size_t(b)] || flags[size_t(b)] != 7) continue;
            int hard_b = -1;
            bool open = false;
            for (int d : {-1, 1}) {
                for (int xx = x + d; xx >= 0 && xx < cols; xx += d) {
                    const int bb = at(y, xx);
                    if (!solid[size_t(bb)]) {
                        open = true;
                        break;
                    }
                    if (!breaks(bb)) {
                        if (hard_b < 0) hard_b = bb;
                        break;
                    }
                }
                if (open) break;
            }
            if (!open && hard_b >= 0) at(y, x) = uint8_t(hard_b), n++;
        }
    return n;
}

bool read_source(const Rom& r, int level, Source& s, std::string* err, int row_of = -1) {
    s.level = level;
    s.desc = r.w(int(sym::rom_LevelDescriptorPointerTable) + 2 * (level - 1));
    const int d = s.desc;
    s.bank = r.at(d) & 0x0f;
    const uint16_t layout = r.w(d + 1);
    s.screens = r.at(d + 7) + 1;
    s.meta = r.w(d + 10);
    const bool castle = row_of >= 0 && r.at(d + 8) != 0;
    if ((r.at(d + 8) != 0 && !castle) || s.screens < 2 || s.screens > 32) {
        if (err) *err = "level " + std::to_string(level) + " isn't one row of screens";
        return false;
    }
    const uint16_t row = r.w(r.off(s.bank, uint16_t(layout + 2 * (castle ? row_of : 0))));
    if (castle) {
        const uint16_t next = r.w(r.off(s.bank, uint16_t(layout + 2 * (row_of + 1))));
        if (next > row && (next - row) / 2 >= 2 && (next - row) / 2 < s.screens) s.screens = (next - row) / 2;
        if (level == 3 && row_of == 0 && s.screens > 3) s.screens--;
    }
    std::vector<std::vector<uint8_t>> scrs;
    for (int k = 0; k < s.screens; k++) {
        std::vector<uint8_t> scr;
        if (!unpack(r, r.off(s.bank, r.w(r.off(s.bank, uint16_t(row + 2 * k)))), scr)) {
            if (castle && k >= 2) break;
            if (err) *err = "level " + std::to_string(level) + ": screen " + std::to_string(k) + " didn't unpack";
            return false;
        }
        scrs.push_back(std::move(scr));
    }
    s.screens = int(scrs.size());
    s.grid.assign(size_t(kRows) * size_t(s.cols()), 0);
    for (int k = 0; k < s.screens; k++)
        for (int y = 0; y < kRows; y++)
            for (int x = 0; x < kCols; x++) s.grid[size_t(y) * size_t(s.cols()) + size_t(k * kCols + x)] = scrs[size_t(k)][size_t(y * kCols + x)];
    s.solid.assign(256, 0);
    s.flags.assign(256, 0);
    s.tiles.assign(256, 0);
    s.words.assign(256 * 4, 0);
    for (int b = 0; b < 256; b++) {
        const int p = r.off(5, r.w(r.off(5, uint16_t(s.meta + 2 * b))));
        for (int i = 0; i < 4; i++) {
            s.words[size_t(b * 4 + i)] = r.w(p + 2 * i);
            s.solid[size_t(b)] |= (r.w(p + 2 * i) & 0x8000) ? 1 : 0;
            s.tiles[size_t(b)] |= (r.w(p + 2 * i) & 0x8000) ? uint8_t(1 << i) : 0;
            s.flags[size_t(b)] = std::max<uint8_t>(s.flags[size_t(b)], uint8_t(r.w(p + 2 * i) >> 13));
        }
    }
    const bool lake = castle && (level == 3 || level == 5 || level == 9);
    if (castle && !lake) {
        s.ents.assign(size_t(s.cols()), {});
        for (int k = 0; k < s.screens; k++) s.lists.push_back({0});
        s.first_list = s.last_list = {0};
        return true;
    }
    const uint16_t et = r.w(int(sym::rom_entitiesDescriptorsPointers) + 2 * (level - 1));
    const int first = lake ? row_of * (r.at(d + 7) + 1) + (level == 3 && row_of == 1 ? r.at(d + 7) + 1 - s.screens : 0) : 0;
    int own = 1 << 30;
    for (int l = 1; l <= 18; l++) {
        const uint16_t o2 = r.w(int(sym::rom_entitiesDescriptorsPointers) + 2 * (l - 1));
        if (o2 > et) own = std::min(own, (o2 - et) / 2);
    }
    s.ents.assign(size_t(s.cols()), {});
    for (int k = 0; k < s.screens; k++) {
        if (first + k >= own) {
            s.lists.push_back({0});
            if (k == s.screens - 1) s.last_list = {0};
            continue;
        }
        const int o = r.off(2, r.w(r.off(2, uint16_t(et + 2 * (first + k)))));
        std::vector<uint8_t> v = raw_list(r, o);
        if (v.empty() && lake) {
            s.lists.push_back({0});
            if (k == 0) s.first_list = {0};
            if (k == s.screens - 1) s.last_list = {0};
            continue;
        }
        if (v.empty()) {
            if (err) *err = "level " + std::to_string(level) + ": screen " + std::to_string(k) + "'s enemies unread";
            return false;
        }
        s.lists.push_back(v);
        if (k == 0) s.first_list = v;
        if (k == s.screens - 1) s.last_list = v;
        size_t i = 0;
        i = plain_at(v);
        if (i >= v.size()) continue;
        const int n = v[i];
        for (int e = 0; e < n && i + 4 + 4 * size_t(e) < v.size() + 0; e++) {
            const Ent en{v[i + 1 + 4 * e], v[i + 2 + 4 * e], v[i + 3 + 4 * e], v[i + 4 + 4 * e]};
            s.ents[size_t(k * kCols + en.x / 16)].push_back(en);
        }
    }
    return true;
}

}

const std::vector<int>& source_levels() {
    static const std::vector<int> v = {2, 4, 6, 7, 8, 10, 15};
    return v;
}

namespace {
const std::vector<int>& arena_levels() {
    static const std::vector<int> v = {2, 6, 7, 8, 10, 15};
    return v;
}

std::vector<int> stage_round(uint32_t seed, int round, const std::vector<int>& from = source_levels()) {
    std::vector<int> v = from;
    const int n = int(v.size());
    Rng rng{uint64_t(seed) * 0x9e3779b97f4a7c15ull + uint64_t(round) + 1};
    for (int i = n - 1; i > 0; i--) std::swap(v[size_t(i)], v[size_t(rng.range(0, i))]);
    if (round > 0) {
        const std::vector<int> p = stage_round(seed, round - 1, from);
        auto late = [&](int l) { return l == p[size_t(n - 1)] || l == p[size_t(n - 2)]; };
        for (int i = 0; i < 2; i++)
            if (late(v[size_t(i)]))
                for (int j = 2; j < n; j++)
                    if (!late(v[size_t(j)])) {
                        std::swap(v[size_t(i)], v[size_t(j)]);
                        break;
                    }
    }
    return v;
}

int arena_land_level(uint32_t seed, int index) {
    const int n = int(arena_levels().size());
    return stage_round(seed, index / n, arena_levels())[size_t(index % n)];
}
}

int stage_level(uint32_t seed, int index) {
    static const bool nurari_first = std::getenv("AK_NURARI_FIRST") && atoi(std::getenv("AK_NURARI_FIRST")) != 0;
    if (index == 0 && nurari_first) return 4;
    const int n = int(source_levels().size());
    return stage_round(seed, index / n)[size_t(index % n)];
}

int arena_level(uint32_t seed) {
    const int theme = int(seed % 4);
    if (theme == 2) return seed / 4 % 2 ? 16 : 11;
    static const int kWater[3] = {3, 5, 9};
    if (theme == 3) return kWater[seed / 4 % 3];
    return arena_land_level(seed, int(seed % 7));
}

int interlude_level(uint32_t seed, int index) {
    static const int lv[] = {3, 5, 9};
    bool prev = false;
    int got = 0;
    for (int i = 2; i <= index; i++) {
        uint64_t z = (uint64_t(seed) << 32 | uint32_t(i)) + 0x9e3779b97f4a7c15ull;
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        z ^= z >> 31;
        const bool water = !prev && z % 4 == 0;
        if (i == index) got = water ? ((z >> 20) & 1 ? 9 : lv[(z >> 8) % 3]) : 0;
        prev = water;
    }
    return got;
}

int boat_below(int screens) { return std::max(16, screens); }

bool boat_stage(uint32_t seed, int index) {
    if (interlude_level(seed, index) != 9) return false;
    uint64_t z = (uint64_t(seed) << 32 | uint32_t(index)) + 0x9e3779b97f4a7c15ull;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    z ^= z >> 31;
    if (const char* e = std::getenv("AK_BOAT")) return atoi(e) != 0;
    return ((z >> 21) & 3) != 0;
}

int run_level(uint32_t seed, int index) {
    const int l = interlude_level(seed, index);
    return l ? l : vertical_stage(seed, index) ? 1 : castle_stage(seed, index) ? 11 : leftward_stage(seed, index) ? 13 : stage_level(seed, index);
}

int arena_narrow = 0;

Flow flow(const std::vector<uint8_t>& solid, const std::vector<uint8_t>& deadly, int R, int C, int start_at) {
    Flow f;
    auto S = [&](int r, int c) { return r >= 0 && r < R && c >= 0 && c < C && solid[size_t(r * C + c)]; };
    auto surf = [&](int r, int c) { return r >= 1 && S(r, c) && !S(r - 1, c) && !deadly[size_t(r * C + c)]; };
    auto stand = [&](int r, int c) { return r >= 2 && surf(r, c) && !S(r - 2, c); };
    for (int r = 4; r < R; r++)
        for (int c = 0; c < C; c++) {
            if (!surf(r, c)) continue;
            if (S(r - 2, c)) f.crawl++, f.crawl_at.push_back(r * C + c);
            else if (S(r - 3, c)) f.low++;
        }
    const size_t N = size_t(R * C);
    std::vector<uint8_t> can(N, 0);
    for (int r = 0; r < R; r++)
        for (int c = 0; c < C; c++) can[size_t(r * C + c)] = stand(r, c) ? 1 : 0;
    std::vector<std::pair<int, int>> moves;
    int start = -1, fr = -1;
    for (int r0 = 1; r0 < R; r0++)
        for (int c0 = 0; c0 < C; c0++) {
            if (!can[size_t(r0 * C + c0)]) continue;
            if (r0 > fr || (r0 == fr && std::abs(c0 - C / 2) < std::abs(start % C - C / 2))) fr = r0, start = r0 * C + c0;
            for (int dx = -5; dx <= 5; dx++)
                for (int r2 = std::max(1, r0 - 3); r2 < R; r2++) {
                    const int c2 = c0 + dx;
                    if (dx == 0 || c2 < 0 || c2 >= C || !can[size_t(r2 * C + c2)]) continue;
                    if (r2 < r0 && std::abs(dx) > 4) continue;
                    const int top = std::min(r0, r2) - 1;
                    bool clear = true;
                    for (int x = std::min(c0, c2) + 1; x < std::max(c0, c2) && clear; x++) clear = !S(top, x) && !S(top - 1, x);
                    if (!clear && r2 >= r0 && std::abs(dx) >= 2) {
                        clear = !S(r0 - 3, c0) && !S(r0 - 4, c0);
                        for (int x = std::min(c0, c2) + 1; x < std::max(c0, c2) && clear; x++) clear = !S(top - 1, x) && !S(top - 2, x) && !S(top - 3, x);
                    }
                    for (int k = 1; r2 < r0 && k <= r0 - r2 && clear; k++) clear = !S(r0 - 2 - k, c0);
                    for (int y = r0 - 1; r2 > r0 && y < r2 && clear; y++) clear = !S(y, c2);
                    if (!clear) continue;
                    moves.push_back({r0 * C + c0, r2 * C + c2});
                }
        }
    auto index = [&](bool back, std::vector<int>& first, std::vector<int>& to) {
        first.assign(N + 1, 0);
        for (const auto& m : moves) first[size_t(back ? m.second : m.first) + 1]++;
        for (size_t i = 0; i < N; i++) first[i + 1] += first[i];
        to.resize(moves.size());
        std::vector<int> at(first.begin(), first.end() - 1);
        for (const auto& m : moves) to[size_t(at[size_t(back ? m.second : m.first)]++)] = back ? m.first : m.second;
    };
    auto flood = [&](bool back) {
        std::vector<int> first, to;
        index(back, first, to);
        std::vector<int> v(N, 0), q;
        if (start >= 0) v[size_t(start)] = 1, q.push_back(start);
        for (size_t i = 0; i < q.size(); i++)
            for (int k = first[size_t(q[i])]; k < first[size_t(q[i]) + 1]; k++)
                if (const int nx = to[size_t(k)]; !v[size_t(nx)]) v[size_t(nx)] = 1, q.push_back(nx);
        return v;
    };
    if (start_at >= 0) start = start_at;
    f.seen = flood(false);
    const std::vector<int> back = flood(true);
    for (int r = 4; r < R; r++)
        for (int c = 0; c < C; c++) {
            if (!can[size_t(r * C + c)]) continue;
            if (!f.seen[size_t(r * C + c)]) f.unreached++, f.unreached_at.push_back(r * C + c);
            else if (!back[size_t(r * C + c)]) f.trap++, f.trap_at.push_back(r * C + c);
        }
    return f;
}


namespace {
struct VMap {
    int R = 0, C = 0;
    std::vector<int> b;
    std::vector<uint8_t> solid, flags, tiles;
    int at(int r, int c) const { return r >= 0 && r < R && c >= 0 && c < C ? b[size_t(r * C + c)] : -1; }
};
thread_local bool walk_gentle = false;
void foot_walk(const VMap& m, bool castle, bool shaft, bool leftward, int ladder, int start_r, int start_c, std::vector<uint8_t>& seen,
               std::vector<uint8_t>& broken, bool punch = true, std::vector<uint8_t>* drops = nullptr, int stop_c = -1,
               std::vector<int>* low_steps = nullptr);
struct FootTrap {
    int r = -1, c = -1;
    int far_r = -1, far_c = -1;
};
std::vector<FootTrap> foot_traps(const VMap& m, bool leftward, const std::vector<uint8_t>& drops, int far_c, int max_n);

struct WalkerEnd {
    bool stuck = false;
    int sunk = 0, x = 0, y = 0, xs = 0;
};
template <class F>
WalkerEnd play_walker(F solid_px, int x0, int y0, bool leftward, int PW, int PH) {
    WalkerEnd w;
    int x = x0 << 8, y = y0 << 8, xs = leftward ? 0x60 : -0x60, ys = 0, fall = 0x30, front = leftward ? 14 : 2;
    const int kFrames = 1800, kWin = 240;
    std::vector<int> xh;
    bool gone = false;
    for (int f = 0; f < kFrames && !gone; f++) {
        const int X = x >> 8, Y = y >> 8;
        if (solid_px(X + front, Y + 1) || solid_px(X + front, Y + 9)) {
            xs = -xs, front = xs < 0 ? 2 : 14;
        } else if (solid_px(X + (front ^ 12), Y + 17)) {
            fall = 0x30, ys = 0;
        } else {
            fall += 0x10, ys = fall;
        }
        x += xs, y += ys;
        if (x < 0 || (x >> 8) >= PW - 16 || (y >> 8) >= PH || (leftward ? (x >> 8) > x0 + 255 : (x >> 8) < x0 - 255)) gone = true;
        if (ys == 0 && fall == 0x30) {
            const int d = (y >> 8) & 15;
            if (d >= 1 && d <= 7) y = ((y >> 8) - d) << 8;
        }
        const int X2 = x >> 8, Y2 = y >> 8;
        if (ys == 0 && solid_px(X2 + 2, Y2 + 13) && solid_px(X2 + 13, Y2 + 13)) w.sunk++;
        xh.push_back(X2);
    }
    if (!gone && int(xh.size()) >= kWin) {
        const auto [lo, hi] = std::minmax_element(xh.end() - kWin, xh.end());
        w.stuck = *hi - *lo <= 12;
    }
    w.x = x >> 8, w.y = y >> 8, w.xs = xs;
    return w;
}
}

bool castle_stage(uint32_t seed, int index) {
    if (index < 2) return false;
    const int base = index / 12 * 12;
    uint64_t z = (uint64_t(seed) << 32 | uint32_t(base)) + 0x2545f4914f6cdd1dull;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    z ^= z >> 31;
    const int start = 4 + int(z % 3);
    auto other = [&](int i) { return i >= 0 && (interlude_level(seed, i) || vertical_stage(seed, i)); };
    for (int pass = 0; pass < 3; pass++)
        for (int d = 0; d <= (pass < 2 ? 3 : 7); d++)
            for (int o : {start + d, start - d}) {
                const int i = base + o;
                if ((d == 0 && o != start + d) || o < 0 || o > 11 || i < 2 || other(i)) continue;
                if (pass == 0 && (other(i - 1) || other(i + 1))) continue;
                return index == i;
            }
    return false;
}

bool leftward_stage(uint32_t seed, int index) {
    if (std::getenv("AK_LEFTWARD")) return index > 0 && !interlude_level(seed, index) && !vertical_stage(seed, index) && stage_level(seed, index) != 7;
    if (index < 2 || interlude_level(seed, index) || vertical_stage(seed, index) || castle_stage(seed, index) || stage_level(seed, index) == 7) return false;
    uint64_t z = (uint64_t(seed) << 32 | uint32_t(index)) + 0x1d8e4e27c47d124full;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    z ^= z >> 31;
    return z % 6 == 0;
}

bool vertical_stage(uint32_t seed, int index) {
    if (index < 1) return false;
    bool prev = false, got = false;
    for (int i = 1; i <= index; i++) {
        uint64_t z = (uint64_t(seed) << 32 | uint32_t(i)) + 0x5851f42d4c957f2dull;
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        z ^= z >> 31;
        const bool v = !prev && z % 5 == 0 && interlude_level(seed, i) == 0;
        if (i == index) got = v;
        prev = v;
    }
    return got;
}

namespace {
bool shaft_foot_old() {
    static const bool old = std::getenv("AK_SHAFT_FOOT_OLD") != nullptr;
    return old;
}
constexpr int kFootRow = 10;
void shaft_foot_blocks(std::vector<std::vector<uint8_t>>& made, int N, int rock, bool box, const std::vector<uint8_t>& solid, uint32_t seed, int index) {
    if (shaft_foot_old()) return;
    Rng fr{uint64_t(seed) * 0xd1342543de82ef95ull ^ uint64_t(index + 1) * 0x9e3779b97f4a7c15ull ^ 0xf007ull};
    const int g = kFootRow;
    for (int k = 0; k < 2 && (rock >= 0 || box); k++) {
        std::vector<uint8_t>& sc = made[size_t(N + k)];
        const int x0 = k ? 1 : 2, x1 = k ? 6 : 13;
        const int kind = fr.range(0, 2), w = kind == 2 ? fr.range(3, 4) : fr.range(1, 3), ht = kind == 2 ? 1 : fr.range(1, 2);
        const int x = fr.range(x0, x1 - w + 1), y = kind == 2 ? 6 : g - ht;
        bool ok = true;
        for (int xx = std::max(0, x - 1); xx <= std::min(kCols - 1, x + w) && ok; xx++) {
            ok = solid[sc[size_t(g * kCols + xx)]];
            for (int yy = std::max(0, y - 3); yy < g && ok; yy++) ok = !solid[sc[size_t(yy * kCols + xx)]];
        }
        if (!ok) continue;
        const int star = box && (rock < 0 || fr.range(0, 2)) ? fr.range(0, w * ht - 1) : -1;
        for (int i = 0; i < w * ht; i++) sc[size_t((y + i / w) * kCols + x + i % w)] = uint8_t(rock < 0 || i == star ? 3 : rock);
    }
}
void shaft_foot_creatures(const std::vector<std::vector<uint8_t>>& made, std::vector<std::vector<uint8_t>>& lists, int N, const std::vector<uint8_t>& solid,
                          const std::vector<std::array<uint8_t, 4>>& flyers, const std::vector<std::array<uint8_t, 4>>& walkers,
                          const std::vector<int>& walk_gap, uint32_t seed, int index) {
    if (shaft_foot_old()) return;
    Rng fr{uint64_t(seed) * 0xd1342543de82ef95ull ^ uint64_t(index + 1) * 0x9e3779b97f4a7c15ull ^ 0xc4ea7ull};
    const int g = kFootRow;
    std::vector<std::array<uint8_t, 4>> who;
    for (const auto& e : walkers)
        if (e[0] != 0x2c && walk_gap[e[0]] > 0) who.push_back(e);
    const bool walk = !who.empty();
    if (!walk) who = flyers;
    std::vector<uint8_t>& v = lists[size_t(N)];
    const std::vector<uint8_t>& sc = made[size_t(N)];
    for (int n = index >= 5 ? 2 : 1, t = 0; n > 0 && t < 60 && !who.empty(); t++) {
        const auto& e = who[size_t(fr.range(0, int(who.size()) - 1))];
        const int x = fr.range(4, 13), y = walk ? 16 * g - walk_gap[e[0]] : 16 * fr.range(6, 8);
        const int up = is_frog(e[0]) ? 5 : 3;
        bool clear = y >= 8;
        for (int xx = x - 1; xx <= x + 1 && clear; xx++)
            for (int yy = g - up; yy < g && clear; yy++) clear = !solid[sc[size_t(yy * kCols + xx)]];
        if (e[0] == 0x57 && v[0] > 0 && v[1] == 0x57) continue;
        if (!clear || on_one(v, x * 16, y) || !shaft_room(lists, N)) continue;
        v[0]++;
        for (uint8_t b : {e[0], uint8_t(y), uint8_t(x * 16), e[3]}) v.push_back(b);
        n--;
    }
}
void flames_off_boxes(const std::vector<uint8_t>& sc, std::vector<uint8_t>& v, const std::vector<uint8_t>& solid, const std::vector<uint8_t>& flg, bool room) {
    static const bool old = std::getenv("AK_BOX_FLAME_OLD") != nullptr;
    if (old || v.empty() || sc.size() < size_t(kRows * kCols)) return;
    const size_t q = plain_at(v);
    if (q >= v.size()) return;
    auto at = [&](int y, int x) { return int(sc[size_t(y * kCols + x)]); };
    for (int e = v[q] - 1; e >= 0; e--) {
        const size_t o = q + 1 + 4 * size_t(e);
        if (o + 3 >= v.size() || v[o] != 0x57) continue;
        const int fy = (v[o + 1] + 16) / 16, fx = (v[o + 2] + 8) / 16;
        if (fy >= kRows || fx >= kCols || (at(fy, fx) != 2 && at(fy, fx) != 3)) continue;
        if (room && fy >= 4 && fy <= 8 && fx >= 4 && fx <= kCols - 5) {
            bool ok = true, floor = true;
            for (int xx = fx - 3; xx <= fx + 3; xx++) ok = ok && solid[size_t(at(0, xx))], floor = floor && solid[size_t(at(kRows - 1, xx))];
            const int cy = std::min(fy, floor ? 6 : 4);
            ok = ok && fy - cy <= 2;
            for (int f = 0; f < v[q] && ok; f++) {
                const size_t u = q + 1 + 4 * size_t(f);
                if (f != e && u + 3 < v.size() && (v[u] == 0x3d || v[u] == 0x57)) ok = std::abs(int(v[u + 2]) - fx * 16) >= 80;
            }
            if (ok) {
                v[o] = 0x3d, v[o + 1] = uint8_t(cy * 16), v[o + 2] = uint8_t(fx * 16);
                continue;
            }
        }
        int by = -1, bx = -1, bd = 1 << 20;
        for (int y = 5; y < kRows; y++)
            for (int x = 4; x < kCols - 4; x++) {
                bool ok = true;
                for (int xx = x - 1; xx <= x + 1 && ok; xx++) {
                    ok = solid[size_t(at(y, xx))] && flg[size_t(at(y, xx))] == 4;
                    for (int yy = y - 4; yy < y && ok; yy++) ok = !solid[size_t(at(yy, xx))] && flg[size_t(at(yy, xx))] <= 1;
                }
                for (int xx = x - 2; xx <= x + 2 && ok && room; xx++) ok = solid[size_t(at(kRows - 1, xx))] && solid[size_t(at(0, xx))];
                for (int yy = std::max(0, y - 3); yy <= std::min(kRows - 1, y) && ok; yy++)
                    for (int xx = x - 2; xx <= x + 2 && ok; xx++) ok = at(yy, xx) != 2 && at(yy, xx) != 3;
                for (int f = 0; f < v[q] && ok; f++) {
                    const size_t u = q + 1 + 4 * size_t(f);
                    if (f != e && u + 3 < v.size()) ok = std::abs(int(v[u + 2]) - x * 16) >= 48 || std::abs(int(v[u + 1]) - (y * 16 - 16)) >= 48;
                }
                const int d = std::abs(y - fy) + std::abs(x - fx);
                if (ok && d < bd) bd = d, by = y, bx = x;
            }
        if (by >= 0) v[o + 1] = uint8_t(by * 16 - 16), v[o + 2] = uint8_t(bx * 16);
        else v.erase(v.begin() + long(o), v.begin() + long(o + 4)), v[q]--;
    }
}
constexpr size_t kNoCol = 0x30, kNoScreen = 0x50;

void fit_lists(std::vector<std::vector<uint8_t>>& lists, const std::vector<int>& own, size_t room) {
    auto total = [&]() {
        size_t t = 0;
        for (size_t i = 0; i < lists.size(); i++)
            if (own.empty() || !own[i]) t += lists[i].size();
        return t;
    };
    while (total() > room) {
        int best = -1, most = 0;
        for (size_t i = 0; i < lists.size(); i++) {
            if (!own.empty() && own[i]) continue;
            const size_t o = plain_at(lists[i]);
            if (o < lists[i].size() && lists[i][o] > most) most = lists[i][o], best = int(i);
        }
        if (best < 0) break;
        std::vector<uint8_t>& v = lists[size_t(best)];
        const size_t o = plain_at(v);
        v[o]--;
        const size_t at = o + 1 + 4 * size_t(v[o]);
        v.erase(v.begin() + long(at), v.begin() + long(at + 4));
    }
}

void shaft_breakables(std::vector<int>& g, int y0, int y1, int bg, int rock, bool box, const std::vector<uint8_t>& solid, Rng& rng) {
    if (rock < 0 && !box) return;
    auto G = [&](int y, int x) -> int& { return g[size_t(y * kCols + x)]; };
    auto open = [&](int ya, int xa, int yb, int xb) {
        for (int y = ya; y <= yb; y++)
            for (int x = xa; x <= xb; x++)
                if (y < y0 || y >= y1 || x < 0 || x >= kCols || G(y, x) != bg) return false;
        return true;
    };
    auto piece = [&]() { return rock >= 0 && (!box || rng.range(0, 3)) ? rock : 3; };
    for (int k0 = y0; k0 < y1; k0 += kRows) {
        const int k1 = std::min(y1, k0 + kRows);
        for (int n = rng.range(2, 3), t = 0; n > 0 && t < 40; t++) {
            const int kind = rng.range(0, 2);
            if (kind == 0) {
                const int w = rng.range(2, 3), h = rng.range(1, 2), x = rng.range(2, kCols - 2 - w), y = rng.range(k0 + 2, k1 - 2 - h);
                if (!open(y - 2, x - 1, y + h, x + w)) continue;
                const int star = box && rng.range(0, 1) ? rng.range(0, w * h - 1) : -1;
                for (int i = 0; i < w * h; i++) G(y + i / w, x + i % w) = i == star ? 3 : piece();
            } else if (kind == 1) {
                const int y = rng.range(k0 + 3, k1 - 3);
                int xa = -1, xb = -1;
                for (int x = 0; x < kCols; x++)
                    if (G(y, x) == bg) {
                        if (xa < 0) xa = x;
                        xb = x;
                    } else if (xa >= 0)
                        break;
                if (xa < 0 || xb - xa < 5 || !open(y - 2, xa, y + 2, xb)) continue;
                const int gap = rng.range(xa + 1, xb - 2);
                for (int x = xa; x <= xb; x++)
                    if (x < gap || x > gap + 1) G(y, x) = piece();
            } else {
                const int x = rng.range(2, kCols - 4), w = rng.range(1, 2);
                int y = -1;
                for (int yy = k0 + 2; yy < k1 - 1 && y < 0; yy++) {
                    bool on = true;
                    for (int xx = x - 1; xx <= x + w && on; xx++) on = G(yy, xx) == bg && solid[size_t(G(yy + 1, xx))] && G(yy + 1, xx) != 2 && G(yy + 1, xx) != 3;
                    if (on && open(yy - 3, x - 1, yy, x + w)) y = yy;
                }
                if (y < 0) continue;
                const int h = rng.range(1, 2);
                for (int yy = y; yy > y - h; yy--)
                    for (int xx = x; xx < x + w; xx++) G(yy, xx) = piece();
            }
            n--;
        }
    }
}

bool make_vertical_biome(std::vector<uint8_t>& rom, uint32_t seed, int index, int B, Stage* out, std::string* err) {
    const Rom r{rom};
    Source s;
    if (!read_source(r, B, s, err, B == 17 ? 0 : -1)) return false;
    constexpr int L = 1;
    const int d = r.w(int(sym::rom_LevelDescriptorPointerTable) + 2 * (L - 1));
    auto flag = [&](int b) { return int(s.flags[size_t(b)]); };
    std::vector<int> cnt(256, 0);
    for (int c = 0; c < s.cols(); c++)
        for (int y = 0; y < kRows; y++) cnt[s.at(y, c)]++;
    std::vector<int> topc(256, 0);
    for (int c = 0; c < s.cols(); c++)
        for (int y = 3; y <= 8; y++)
            if (!s.solid[s.at(y, c)] && !flag(s.at(y, c))) topc[s.at(y, c)]++;
    int bg = int(std::max_element(topc.begin(), topc.end()) - topc.begin());
    std::vector<uint8_t> groundb(256, 0);
    {
        std::vector<uint8_t> seen(size_t(kRows * s.cols()), 0);
        std::vector<int> st;
        for (int c = 0; c < s.cols(); c++)
            if (s.solid[s.at(kRows - 1, c)]) st.push_back((kRows - 1) * s.cols() + c), seen[size_t((kRows - 1) * s.cols() + c)] = 1;
        while (!st.empty()) {
            const int i = st.back();
            st.pop_back();
            const int b = s.at(i / s.cols(), i % s.cols());
            if (flag(b) < 4 || flag(b) == 4 || flag(b) == 5) groundb[size_t(b)] = 1;
            for (int dj : {-1, 1, -s.cols(), s.cols()}) {
                const int j = i + dj;
                if (j < 0 || j >= kRows * s.cols() || (std::abs(dj) == 1 && j / s.cols() != i / s.cols()) || seen[size_t(j)]) continue;
                const int b2 = s.at(j / s.cols(), j % s.cols());
                if (!s.solid[size_t(b2)] || (flag(b2) & 2) || b2 == 1 || b2 == 2 || b2 == 3) continue;
                seen[size_t(j)] = 1, st.push_back(j);
            }
        }
    }
    std::vector<int> H(256 * 256, 0), V(256 * 256, 0);
    for (int y = 0; y < kRows; y++)
        for (int c = 0; c < s.cols(); c++) {
            if (c + 1 < s.cols()) H[size_t(s.at(y, c) * 256 + s.at(y, c + 1))]++;
            if (y + 1 < kRows) V[size_t(s.at(y, c) * 256 + s.at(y + 1, c))]++;
        }
    int fillb = -1, topb = -1;
    {
        std::vector<int> fc(256, 0), tc(256, 0);
        std::vector<int> sc(256, 0);
        for (int y = 1; y < kRows; y++)
            for (int c = 0; c < s.cols(); c++) {
                const int b = s.at(y, c);
                if (!groundb[size_t(b)]) continue;
                if (groundb[size_t(s.at(y - 1, c))] && (y + 1 >= kRows || groundb[size_t(s.at(y + 1, c))])) fc[size_t(b)]++;
                if (s.at(y - 1, c) == bg) tc[size_t(b)]++;
            }
        for (int b = 0; b < 256; b++) sc[size_t(b)] = fc[size_t(b)] - 2 * tc[size_t(b)];
        fillb = int(std::max_element(sc.begin(), sc.end()) - sc.begin());
        topb = int(std::max_element(tc.begin(), tc.end()) - tc.begin());
        if (!fc[size_t(fillb)]) fillb = topb;
        if (!tc[size_t(topb)]) topb = fillb;
    }
    const bool have_box = flag(3) == 7 && flag(2) == 7 && s.solid[3];
    const bool have_bag = flag(10) == 2 && cnt[10] > 0;
    std::vector<int> by_air(256, 0);
    for (int y = 0; y < kRows; y++)
        for (int c = 0; c < s.cols(); c++)
            if (s.at(y, c) == bg)
                for (int dy = -1; dy <= 1; dy++)
                    for (int dc = -1; dc <= 1; dc++)
                        if (y + dy >= 0 && y + dy < kRows && c + dc >= 0 && c + dc < s.cols()) by_air[s.at(y + dy, c + dc)]++;
    int rockb = -1;
    for (int b = 4; b < 256; b++)
        if (b != 10 && s.solid[size_t(b)] && flag(b) == 6 && cnt[size_t(b)] > 0 && by_air[size_t(b)] > 0 && (rockb < 0 || cnt[size_t(b)] > cnt[size_t(rockb)])) rockb = b;
    int capb = -1;
    {
        std::vector<int> cc2(256, 0);
        for (int y = 1; y < kRows; y++)
            for (int c = 1; c + 1 < s.cols(); c++) {
                const int b = s.at(y, c);
                if (!s.solid[size_t(b)] || s.tiles[size_t(b)] != 0xf || (flag(b) & 3) || b == fillb || b == topb) continue;
                if (s.solid[s.at(y - 1, c)] || !(s.at(y, c - 1) == bg || s.at(y, c + 1) == bg)) continue;
                cc2[size_t(b)]++;
            }
        const int best = int(std::max_element(cc2.begin(), cc2.end()) - cc2.begin());
        if (cc2[size_t(best)] >= 2) capb = best;
        if (B == 8) capb = -1;
    }
    if (std::getenv("AK_CAP_DEBUG")) fprintf(stderr, "caps shaft look %d: %d\n", B, capb);
    struct Stamp {
        int w, h;
        std::vector<int> b;
    };
    std::vector<Stamp> clouds;
    {
        std::vector<uint8_t> seen(size_t(kRows * s.cols()), 0);
        for (int y = 0; y < 5; y++)
            for (int c = 0; c < s.cols(); c++) {
                const int i0 = y * s.cols() + c, b0 = s.at(y, c);
                if (seen[size_t(i0)] || b0 == bg || s.solid[size_t(b0)] || flag(b0)) continue;
                std::vector<int> st{i0}, cells;
                seen[size_t(i0)] = 1;
                while (!st.empty()) {
                    const int i = st.back();
                    st.pop_back();
                    cells.push_back(i);
                    for (int dj : {-1, 1, -s.cols(), s.cols()}) {
                        const int j = i + dj;
                        if (j < 0 || j >= kRows * s.cols() || (std::abs(dj) == 1 && j / s.cols() != i / s.cols()) || seen[size_t(j)]) continue;
                        const int b2 = s.at(j / s.cols(), j % s.cols());
                        if (b2 == bg || s.solid[size_t(b2)] || flag(b2)) continue;
                        seen[size_t(j)] = 1, st.push_back(j);
                    }
                }
                int y0 = kRows, x0 = 1 << 20, y1 = 0, x1 = 0;
                for (int i : cells) y0 = std::min(y0, i / s.cols()), x0 = std::min(x0, i % s.cols()), y1 = std::max(y1, i / s.cols()), x1 = std::max(x1, i % s.cols());
                const int w = x1 - x0 + 1, h = y1 - y0 + 1;
                if (w > 4 || h > 2 || y1 >= 5) continue;
                bool alone = true;
                for (int i : cells)
                    for (int dj : {-1, 1, -s.cols(), s.cols()}) {
                        const int j = i + dj;
                        if (j < 0 || j >= kRows * s.cols() || (std::abs(dj) == 1 && j / s.cols() != i / s.cols())) continue;
                        if (std::find(cells.begin(), cells.end(), j) == cells.end() && s.at(j / s.cols(), j % s.cols()) != bg) alone = false;
                    }
                if (!alone) continue;
                Stamp sp{w, h, std::vector<int>(size_t(w * h), bg)};
                for (int i : cells) sp.b[size_t((i / s.cols() - y0) * w + i % s.cols() - x0)] = s.at(i / s.cols(), i % s.cols());
                clouds.push_back(sp);
            }
    }
    std::vector<std::array<uint8_t, 4>> flyers, walkers;
    std::vector<std::vector<int>> gaps(256), perch(256);
    for (int c = 0; c < s.cols(); c++)
        for (const Ent& e : s.ents[size_t(c)]) {
            int g = -1, p = -1;
            for (int y = (int(e.y) + 8) / 16; y < kRows && g < 0; y++)
                if (y >= 0 && s.solid[s.at(y, c)]) g = y * 16 - int(e.y);
            for (int y = (int(e.y) + 8) / 16; y < kRows && p < 0; y++)
                if (y >= 0 && int(s.at(y, c)) != bg) p = y * 16 - int(e.y);
            gaps[e.type].push_back(g), perch[e.type].push_back(p);
        }
    std::vector<int> walk_gap(256, 0);
    for (int c = 0; c < s.cols(); c++)
        for (const Ent& e : s.ents[size_t(c)]) {
            if ((std::getenv("AK_SHAFT_ENDS_OLD") ? is_boss(e.type) && !std::getenv("AK_BOSS_POOL_OLD") : not_creature(e.type))) continue;
            walk_gap[e.type] = stand_gap(gaps[e.type]);
            if (!walk_gap[e.type] && !kind_flies(e.type))
                walk_gap[e.type] = e.type == 0x25 ? 48 : e.type == 0x2a ? 24 : stand_gap(perch[e.type]) ? stand_gap(perch[e.type]) : 16;
            (walk_gap[e.type] ? walkers : flyers).push_back({e.type, e.y, e.x, e.param});
            if (std::getenv("AK_SHAFT_WHO")) fprintf(stderr, "shaft look %d: %02x y %d gap %d %s\n", B, e.type, e.y, walk_gap[e.type], walk_gap[e.type] ? "walks" : "flies");
        }
    constexpr int N = 10, RS = N * kRows, W2 = 3 * kCols;
    Rng rng{(uint64_t(seed) << 26) ^ 0xb10eull ^ uint64_t(index) * 0x9e3779b97f4a7c15ull ^ uint64_t(B)};
    std::vector<std::vector<uint8_t>> made;
    std::vector<int> g, bot;
    int tries = 0;
    bool found = false;
    for (; tries < 40 && !found; tries++) {
        g.assign(size_t(RS * kCols), bg);
        std::vector<uint8_t> m(size_t(RS * kCols), 0);
        bot.assign(size_t(kRows * W2), bg);
        std::vector<uint8_t> mb(size_t(kRows * W2), 0);
        for (int y = 7; y < kRows; y++)
            for (int x = 0; x < kCols; x++) m[size_t(y * kCols + x)] = x < 5 || x >= 11;
        static const bool shaft_old = std::getenv("AK_SHAFT_OLD") != nullptr;
        if (!shaft_old) {
            auto M = [&](int y, int x) -> uint8_t& { return m[size_t(y * kCols + x)]; };
            auto ledge = [&](int y, int x0, int w, bool taper) {
                for (int x = x0; x < x0 + w; x++)
                    if (x >= 0 && x < kCols) M(y, x) = 1;
                if (taper && w >= 3)
                    for (int x = x0 + 1; x < x0 + w - 1; x++)
                        if (x >= 0 && x < kCols) M(y + 1, x) = 1;
            };
            int last_kind = -1;
            for (int k = 1; k < N - 1; k++) {
                const int y0 = k * kRows, y1 = y0 + kRows;
                int kind = rng.range(0, 4);
                if (kind == last_kind) kind = (kind + rng.range(1, 4)) % 5;
                if (k == 1 && kind == 4) kind = 0;
                last_kind = kind;
                int wl = 1, wr = 1, next = y0;
                const int cw = rng.range(5, 7), cx = rng.range(3, kCols - 3 - cw);
                for (int y = y0; y < y1; y++) {
                    if (y >= next) next = y + rng.range(2, 4), wl = rng.range(0, 3) ? 1 : 2, wr = rng.range(0, 3) ? 1 : 2;
                    int l = wl, rr = wr;
                    if (kind == 3) {
                        const int in = std::min(y - y0, y1 - 1 - y);
                        const int t = std::min(in, 3);
                        l = std::max(l, std::min(cx, wl + t * cx / 3)), rr = std::max(rr, std::min(kCols - cx - cw, wr + t * (kCols - cx - cw) / 3));
                    }
                    for (int x = 0; x < kCols; x++) M(y, x) = x < l || x >= kCols - rr;
                }
                switch (kind) {
                case 0: {
                    bool left = rng.range(0, 1);
                    for (int y = y0 + rng.range(1, 3); y < y1 - 2; y += rng.range(4, 5), left = !left) {
                        const int w = rng.range(5, 8);
                        ledge(y, left ? 0 : kCols - w, w, true);
                    }
                    break;
                }
                case 1: {
                    int side = rng.range(0, 2);
                    for (int y = y0 + rng.range(1, 3); y < y1 - 2; y += rng.range(4, 6)) {
                        const int w = rng.range(4, 7);
                        const int x = side == 0 ? rng.range(2, 4) : side == 1 ? (kCols - w) / 2 + rng.range(-1, 1) : kCols - 2 - w - rng.range(0, 2);
                        ledge(y, x, w, true);
                        if (w <= 5 && rng.range(0, 1)) {
                            const int w2 = rng.range(3, 4), x2 = side == 2 ? rng.range(2, 3) : kCols - 2 - w2 - rng.range(0, 1);
                            if (std::abs(x2 - x) > w + 1 && y + 2 < y1 - 1) ledge(y + 2, x2, w2, true);
                        }
                        side = (side + rng.range(1, 2)) % 3;
                    }
                    break;
                }
                case 2: {
                    bool left = rng.range(0, 1);
                    int w = 3;
                    for (int y = y0 + rng.range(1, 2); y < y1 - 2; y += 3) {
                        ledge(y, left ? 0 : kCols - w, w, false);
                        w += 2;
                        if (w > 8) w = 3, left = !left, y += 1;
                    }
                    break;
                }
                case 3: {
                    bool left = rng.range(0, 1);
                    for (int y = y0 + 4; y < y1 - 3; y += 3, left = !left) {
                        int edge = -1;
                        if (left) {
                            for (int x = 0; x < kCols && M(y, x); x++) edge = x;
                            if (edge >= 0) ledge(y, edge + 1, rng.range(1, 2), false);
                        } else {
                            for (int x = kCols - 1; x >= 0 && M(y, x); x--) edge = x;
                            if (edge >= 0) { const int w = rng.range(1, 2); ledge(y, edge - w, w, false); }
                        }
                    }
                    break;
                }
                default: {
                    for (int n = rng.range(1, 2), t = 0; n > 0 && t < 10; t++) {
                        const int y = rng.range(y0 + 3, y1 - 3), x = rng.range(3, kCols - 5), w = rng.range(2, 3);
                        bool ok = true;
                        for (int yy = y - 3; yy <= y + 3 && ok; yy++)
                            for (int xx = x - 1; xx <= x + w && ok; xx++) ok = !M(yy, xx) || xx < 2 || xx >= kCols - 2;
                        if (ok) ledge(y, x, w, false), n--;
                    }
                    break;
                }
                }
            }
        } else {
        int wl = 3, wr = 3, next = kRows + 2;
        for (int y = kRows; y < (N - 1) * kRows; y++) {
            if (y >= next) {
                next = y + rng.range(2, 5);
                wl = std::clamp(wl + rng.range(-1, 1), 1, 4), wr = std::clamp(wr + rng.range(-1, 1), 1, 4);
            }
            for (int x = 0; x < kCols; x++) m[size_t(y * kCols + x)] = x < wl || x >= kCols - wr;
        }
        }
        for (int y = kRows + 3; y < (N - 1) * kRows - 4 && shaft_old; y += rng.range(5, 8)) {
            const int w = rng.range(3, 5), x = rng.range(2, kCols - 2 - w);
            bool ok = true;
            for (int yy = y - 2; yy <= y + 3 && ok; yy++)
                for (int xx = x - 1; xx <= x + w && ok; xx++) ok = !m[size_t(yy * kCols + xx)];
            if (!ok) continue;
            for (int xx = x; xx < x + w; xx++) m[size_t(y * kCols + xx)] = 1;
            for (int xx = x + 1; xx < x + w - 1; xx++) m[size_t((y + 1) * kCols + xx)] = 1;
        }
        for (int y = 0; y < kRows; y++)
            for (int x = 0; x < W2; x++) {
                const bool floor = y >= 10, lw = x == 0 && y < 10, rw = x == W2 - 1;
                const bool shaft_r = x >= kCols - 2 && x < kCols && y < 7;
                mb[size_t(y * W2 + x)] = floor || lw || rw || shaft_r || (x < 2 && y < 10);
            }
        auto choose = [&](std::vector<int>& G, const std::vector<uint8_t>& MM, int RR, int CC) {
            for (int y = 0; y < RR; y++)
                for (int x = 0; x < CC; x++) {
                    if (!MM[size_t(y * CC + x)]) continue;
                    const int Lb = x > 0 ? G[size_t(y * CC + x - 1)] : -1, U = y > 0 ? G[size_t((y - 1) * CC + x)] : bg;
                    const bool ropen = x + 1 < CC && !MM[size_t(y * CC + x + 1)], dopen = y + 1 < RR && !MM[size_t((y + 1) * CC + x)];
                    double tot = 0;
                    std::vector<std::pair<double, int>> cand;
                    for (int t = 0; t < 256; t++) {
                        if (!groundb[size_t(t)]) continue;
                        double wgt = (Lb >= 0 ? H[size_t(Lb * 256 + t)] + 0.02 : 1.0) * (V[size_t(U * 256 + t)] + 0.02);
                        if (ropen) wgt *= H[size_t(t * 256 + bg)] > 0 ? 1 : 0.01;
                        if (dopen) wgt *= V[size_t(t * 256 + bg)] > 0 ? 1 : 0.01;
                        cand.push_back({wgt, t});
                        tot += wgt;
                    }
                    int pick = cand.empty() ? bg : cand.back().second;
                    double q = (rng.next() % 1000000) / 1000000.0 * tot;
                    for (auto& [wgt, t] : cand)
                        if ((q -= wgt) <= 0) {
                            pick = t;
                            break;
                        }
                    G[size_t(y * CC + x)] = pick;
                }
        };
        (void)choose;
        auto plain = [&](std::vector<int>& G, const std::vector<uint8_t>& MM, int RR, int CC) {
            for (int y = 0; y < RR; y++)
                for (int x = 0; x < CC; x++)
                    if (MM[size_t(y * CC + x)]) G[size_t(y * CC + x)] = (y == 0 || MM[size_t((y - 1) * CC + x)]) ? fillb : topb;
        };
        plain(g, m, RS, kCols);
        plain(bot, mb, kRows, W2);
        if (capb >= 0) {
            auto caps = [&](std::vector<int>& G, const std::vector<uint8_t>& MM, int RR, int CC) {
                for (int y = 1; y < RR; y++)
                    for (int x = 0; x < CC; x++) {
                        if (!MM[size_t(y * CC + x)] || MM[size_t((y - 1) * CC + x)]) continue;
                        const bool lo = x > 0 && !MM[size_t(y * CC + x - 1)], ro = x + 1 < CC && !MM[size_t(y * CC + x + 1)];
                        if (lo || ro) G[size_t(y * CC + x)] = capb;
                    }
            };
            caps(g, m, RS, kCols);
            caps(bot, mb, kRows, W2);
        }
        for (int y = 0; y < kRows; y++)
            for (int x = 0; x < kCols; x++) g[size_t(((N - 1) * kRows + y) * kCols + x)] = bot[size_t(y * W2 + x)];
        auto open_at = [&](int y, int x, int h, int w) {
            for (int yy = y - 1; yy <= y + h; yy++)
                for (int xx = x - 1; xx <= x + w; xx++)
                    if (yy < kRows || yy >= (N - 1) * kRows || xx < 0 || xx >= kCols || g[size_t(yy * kCols + xx)] != bg) return false;
            return true;
        };
        if (!shaft_old) shaft_breakables(g, kRows, (N - 1) * kRows, bg, rockb, have_box, s.solid, rng);
        if (!shaft_old)
            for (int k = 1; k < N - 1; k++) {
                auto top_at = [&](int yy, int xx) {
                    return xx >= 1 && xx < kCols - 1 && g[size_t(yy * kCols + xx)] == bg && g[size_t((yy - 1) * kCols + xx)] == bg &&
                           g[size_t((yy - 2) * kCols + xx)] == bg && s.solid[size_t(g[size_t((yy + 1) * kCols + xx)])] && m[size_t((yy + 1) * kCols + xx)];
                };
                std::vector<int> spots;
                for (int y = k * kRows + 1; y < (k + 1) * kRows - 1; y++)
                    for (int x = 2; x < kCols - 2; x++)
                        if (top_at(y, x) && top_at(y, x - 1) && top_at(y, x + 1)) spots.push_back(y * kCols + x);
                for (int n = rng.range(2, 3); n > 0 && !spots.empty(); n--) {
                    const size_t pick = size_t(rng.range(0, int(spots.size()) - 1));
                    const int y = spots[pick] / kCols, x = spots[pick] % kCols;
                    spots.erase(spots.begin() + long(pick));
                    if (!top_at(y, x) || !top_at(y, x - 1) || !top_at(y, x + 1)) continue;
                    if (have_bag && rng.range(0, 3) == 0) {
                        g[size_t(y * kCols + x)] = 10;
                    } else if (have_box) {
                        int w = rng.range(1, 3);
                        while (w > 1 && !top_at(y, x + w)) w--;
                        for (int i = 0; i < w; i++) g[size_t(y * kCols + x + i)] = w >= 2 && i == w / 2 && rng.range(0, 2) == 0 ? 2 : 3;
                    }
                }
            }
        for (int y = kRows + 2; y < (N - 1) * kRows - 3; y += rng.range(3, 6)) {
            const int roll = rng.range(0, 9);
            if (roll < 4 && have_box) {
                const int n = rng.range(2, 3), x = rng.range(2, kCols - 2 - n);
                if (open_at(y, x, 1, n))
                    for (int k = 0; k < n; k++) g[size_t(y * kCols + x + k)] = k == n / 2 && rng.range(0, 1) ? 2 : 3;
            } else if (roll < 8 && have_bag) {
                const int x = rng.range(3, kCols - 5);
                const int w = rng.range(0, 1) ? 2 : 1;
                if (open_at(y, x, 1, w))
                    for (int k = 0; k < w; k++) g[size_t(y * kCols + x + k)] = 10;
            } else if (!clouds.empty()) {
                const Stamp& st = clouds[size_t(rng.range(0, int(clouds.size()) - 1))];
                const int x = rng.range(1, std::max(1, kCols - 1 - st.w));
                if (open_at(y, x, st.h, st.w))
                    for (int yy = 0; yy < st.h; yy++)
                        for (int xx = 0; xx < st.w; xx++)
                            if (st.b[size_t(yy * st.w + xx)] != bg) g[size_t((y + yy) * kCols + x + xx)] = st.b[size_t(yy * st.w + xx)];
            }
        }
        std::vector<uint8_t> so(size_t(RS * kCols)), de(size_t(RS * kCols), 0);
        for (int i = 0; i < RS * kCols; i++) so[size_t(i)] = s.solid[size_t(g[size_t(i)])];
        const Flow f = flow(so, de, RS, kCols, 7 * kCols + 2);
        bool reach = false;
        for (int x = 0; x < kCols && !reach; x++) reach = f.seen[size_t((RS - 2) * kCols + x)] != 0;
        if (std::getenv("AK_VERT_DEBUG")) fprintf(stderr, "vertical (level %d's look) try %d: %s\n", B, tries, reach ? "down" : "stuck");
        if (!reach) continue;
        made.assign(size_t(N + 2), std::vector<uint8_t>(size_t(kRows * kCols)));
        for (int y = 0; y < RS; y++)
            for (int x = 0; x < kCols; x++) made[size_t(y / kRows)][size_t((y % kRows) * kCols + x)] = uint8_t(g[size_t(y * kCols + x)]);
        for (int k = 0; k < 2; k++)
            for (int y = 0; y < kRows; y++)
                for (int x = 0; x < kCols; x++) made[size_t(N + k)][size_t(y * kCols + x)] = uint8_t(bot[size_t(y * W2 + (k + 1) * kCols + x)]);
        found = true;
    }
    if (!found) {
        if (err) *err = "no shaft came together";
        return false;
    }
    std::vector<uint8_t> bk(0x4000, 0);
    const uint16_t base = 0x8000;
    auto put16 = [&](size_t o, uint16_t v) { bk[o] = uint8_t(v & 0xff), bk[o + 1] = uint8_t(v >> 8); };
    size_t at = 0x60;
    std::vector<uint16_t> sa(size_t(N + 2));
    shaft_foot_blocks(made, N, rockb, have_box, s.solid, seed, index);
    for (auto& sc : made) wall_in_boxes(sc, kCols, 0, kRows - 1, s.solid, s.flags);
    for (int k = 0; k < N + 2; k++) {
        std::vector<uint8_t> p;
        pack(made[size_t(k)].data(), kRows * kCols, p);
        sa[size_t(k)] = uint16_t(base + at);
        std::copy(p.begin(), p.end(), bk.begin() + long(at));
        at += p.size();
    }
    const size_t lb = 0x0a, lt = 0x10, ls = 0x16;
    put16(0, uint16_t(base + lb)), put16(2, uint16_t(base + lt));
    put16(4, uint16_t(base + ls)), put16(6, uint16_t(base + kNoCol)), put16(8, uint16_t(base + kNoCol));
    for (int k = 0; k <= N + 2; k++) put16(kNoCol + 2 * size_t(k), uint16_t(base + kNoScreen));
    put16(lb, sa[N - 1]), put16(lb + 2, sa[N]), put16(lb + 4, sa[N + 1]);
    put16(lt, sa[0]), put16(lt + 2, sa[0]), put16(lt + 4, sa[1]);
    for (int k = 0; k < N; k++) put16(ls + 2 * size_t(k), sa[size_t(k)]);
    constexpr int NL = 12;
    std::vector<std::vector<uint8_t>> lists(NL, std::vector<uint8_t>{0});
    static const bool storm_shaft_old = std::getenv("AK_STORM_SHAFT_OLD") != nullptr;
    if (!storm_shaft_old) flyers.erase(std::remove_if(flyers.begin(), flyers.end(), [](const auto& f) { return is_storm(f[0]); }), flyers.end());
    static const bool ring_shaft_old = std::getenv("AK_RING_SHAFT_OLD") != nullptr;
    if (!ring_shaft_old) flyers.erase(std::remove_if(flyers.begin(), flyers.end(), [](const auto& f) { return f[0] == 0x3d; }), flyers.end());
    bool guests = false;
    if (flyers.empty() && walkers.empty() && std::getenv("AK_EMPTY_SHAFT_OLD") == nullptr) {
        const uint16_t et1 = r.w(int(sym::rom_entitiesDescriptorsPointers) + 2 * (L - 1));
        for (int i = 1; i <= 8; i++) {
            const std::vector<uint8_t> v = raw_list(r, r.off(2, r.w(r.off(2, uint16_t(et1 + 2 * i)))));
            const size_t q1 = plain_at(v);
            for (int e = 0; q1 < v.size() && e < v[q1]; e++) {
                const uint8_t* p1 = &v[q1 + 1 + 4 * size_t(e)];
                if (kind_flies(p1[0]) && !is_storm(p1[0]) && p1[0] != 0x3d) flyers.push_back({p1[0], p1[1], p1[2], p1[3]}), guests = true;
            }
        }
    }
    StormClouds storm;
    for (int k = 1; k <= 8 && !flyers.empty(); k++)
        for (int n = rng.range(1 + index / 6, 2 + index / 3), t = 0; n > 0 && t < 40; t++) {
            const auto& fy = flyers[size_t(rng.range(0, int(flyers.size()) - 1))];
            const int x = rng.range(3, 12), y = rng.range(2, 8);
            if (made[size_t(k)][size_t(y * kCols + x)] != bg) continue;
            if (!shaft_room(lists, k)) break;
            if (on_one(lists[size_t(k)], x * 16, y * 16)) continue;
            if (is_storm(fy[0])) {
                if (storm.crowded(x * 16, k * 192 + y * 16)) continue;
                storm.at.push_back({x * 16, k * 192 + y * 16});
            }
            lists[size_t(k)][0]++;
            for (uint8_t v : {fy[0], uint8_t(y * 16), uint8_t(x * 16), fy[3]}) lists[size_t(k)].push_back(v);
            n--;
        }
    for (int k = 1; k <= 8 && !walkers.empty(); k++)
        for (int n = rng.range(flyers.empty() ? 1 : index / 6, 2 + index / 4), t = 0; n > 0 && t < 40; t++) {
            const auto* wp = &walkers[size_t(rng.range(0, int(walkers.size()) - 1))];
            const int x = rng.range(3, 12), y = rng.range(3, kRows - 1);
            static const bool shaft_plant_old = std::getenv("AK_SHAFT_PLANT_OLD") != nullptr;
            if (!shaft_plant_old && (*wp)[0] == 0x2c) {
                std::vector<const std::array<uint8_t, 4>*> on_foot;
                for (const auto& w : walkers)
                    if (w[0] == 0x3e) on_foot.push_back(&w);
                if (on_foot.empty()) continue;
                wp = on_foot[size_t(x + y) % on_foot.size()];
            }
            const auto& wk = *wp;
            const std::vector<uint8_t>& sc = made[size_t(k)];
            if (!s.solid[sc[size_t(y * kCols + x)]]) continue;
            bool clear = true;
            for (int k2 = 1; k2 <= std::max(is_frog(wk[0]) && !std::getenv("AK_INSIDE_OLD") ? 4 : 2, (walk_gap[wk[0]] + 15) / 16) && clear; k2++) clear = y - k2 >= 0 && sc[size_t((y - k2) * kCols + x)] == bg;
            if (!clear) continue;
            const int ey = 16 * y - walk_gap[wk[0]];
            if (ey < 8) continue;
            if (!shaft_room(lists, k)) break;
            if (on_one(lists[size_t(k)], x * 16, ey)) continue;
            lists[size_t(k)][0]++;
            for (uint8_t v : {wk[0], uint8_t(ey), uint8_t(x * 16), wk[3]}) lists[size_t(k)].push_back(v);
            n--;
        }
    lists[NL - 1] = {0x84, 0x44, 0x80, 0xa0, 0x00, 0x00};
    for (int k = 1; k <= 8; k++) flames_off_boxes(made[size_t(k)], lists[size_t(k)], s.solid, s.flags, false);
    shaft_foot_creatures(made, lists, N, s.solid, flyers, walkers, walk_gap, seed, index);
    int shaft_float = 0;
    std::string first_float;
    for (int k = 1; k <= 8; k++) {
        const std::vector<uint8_t>& v = lists[size_t(k)];
        for (int e = 0; e < v[0]; e++) {
            const uint8_t* p = &v[1 + 4 * size_t(e)];
            if (kind_flies(p[0])) continue;
            const int fr = (p[1] + walk_gap[p[0]]) / 16, x = p[2] / 16;
            if (fr >= kRows || !s.solid[made[size_t(k)][size_t(fr * kCols + x)]])
                if (!shaft_float++) first_float = "kind " + std::to_string(p[0]) + " screen " + std::to_string(k) + " x " + std::to_string(p[2]) + " y " + std::to_string(p[1]);
        }
    }
    const int e0 = 3 * 0x4000 - kEntityRoom;
    const uint16_t ea = uint16_t(0x8000 + (e0 & 0x3fff));
    size_t q = size_t(e0) + 2 * NL;
    for (auto& v : lists) strip_banned(v);
    fit_lists(lists, {}, size_t(kEntityRoom) - 2 * NL);
    for (int i = 0; i < NL; i++) {
        const uint16_t pv = uint16_t(ea + (q - size_t(e0)));
        std::copy(lists[size_t(i)].begin(), lists[size_t(i)].end(), rom.begin() + long(q));
        q += lists[size_t(i)].size();
        rom[size_t(e0) + 2 * size_t(i)] = uint8_t(pv & 0xff), rom[size_t(e0) + 2 * size_t(i) + 1] = uint8_t(pv >> 8);
    }
    std::copy(bk.begin(), bk.end(), rom.begin() + long(kLayoutBank) * 0x4000);
    rom[size_t(d)] = uint8_t(0x80 | kLayoutBank);
    rom[size_t(d) + 1] = uint8_t(base & 0xff), rom[size_t(d) + 2] = uint8_t(base >> 8);
    rom[size_t(d) + 3] = uint8_t((base + 4) & 0xff), rom[size_t(d) + 4] = uint8_t((base + 4) >> 8);
    rom[size_t(d) + 10] = uint8_t(s.meta & 0xff), rom[size_t(d) + 11] = uint8_t(s.meta >> 8);
    const size_t ep = size_t(sym::rom_entitiesDescriptorsPointers) + 2 * size_t(L - 1);
    rom[ep] = uint8_t(ea & 0xff), rom[ep + 1] = uint8_t(ea >> 8);
    for (uint32_t t : {uint32_t(sym::rom_tilesetLoadersPointers), uint32_t(sym::rom_levelPalettesPointers), uint32_t(sym::rom_spriteTilesLoadersPointers),
                       uint32_t(sym::rom_paletteUpdatersPointers), uint32_t(sym::rom_levelTileUpdatersPointers),
                       uint32_t(sym::rom_levelMainTilesetPointers)}) {
        if (guests && t == uint32_t(sym::rom_spriteTilesLoadersPointers)) continue;
        rom[t + 2 * size_t(L - 1)] = rom[t + 2 * size_t(B - 1)];
        rom[t + 2 * size_t(L - 1) + 1] = rom[t + 2 * size_t(B - 1) + 1];
    }
    rom[size_t(sym::rom_levelSongs) - 1 + size_t(L)] = rom[size_t(sym::rom_levelSongs) - 1 + size_t(B)];
    rom[size_t(sym::rom_levelQuestionMarkBoxIndexes) - 1 + size_t(L)] = rom[size_t(sym::rom_levelQuestionMarkBoxIndexes) - 1 + size_t(B)];
    if (out) {
        out->level = L;
        out->screens = N + 2;
        out->joins = N;
        out->floating = shaft_float, out->first_floating = first_float;
        out->summary = "level " + std::to_string(B) + "'s look down Mt Eternal's shaft, " + std::to_string(N) + " screens (made in " + std::to_string(tries) +
                       (tries == 1 ? " try" : " tries") + "), out across the bottom to the rice ball";
    }
    return true;
}
}

int shaft_look(uint32_t seed, int index) {
    static const int kLook[8] = {1, 2, 6, 7, 8, 10, 15, 17};
    auto same = [](int a, int b) { return a == b || (a <= 2 && b <= 2); };
    std::vector<int> had;
    int got = 1;
    for (int i = 1; i <= index; i++) {
        if (!vertical_stage(seed, i)) continue;
        std::vector<int> nb;
        for (int j : {i - 2, i - 1, i + 1, i + 2})
            if (j >= 0 && !interlude_level(seed, j) && !vertical_stage(seed, j)) nb.push_back(castle_stage(seed, j) ? 11 : stage_level(seed, j));
        std::vector<int> ok;
        for (int pass = 0; pass < 2 && ok.empty(); pass++) {
            if (pass) had.clear();
            for (int l : kLook) {
                bool fine = true;
                for (int b : nb) fine = fine && !same(l, b);
                for (int h : had) fine = fine && !same(l, h);
                if (fine) ok.push_back(l);
            }
        }
        if (ok.empty()) ok.assign(kLook, kLook + 8);
        const uint32_t hh = (seed * 2246822519u) ^ (uint32_t(i + 7) * 3266489917u);
        got = ok[size_t((hh ^ (hh >> 15)) % ok.size())];
        had.push_back(got);
    }
    return got;
}

namespace {
bool make_vertical(std::vector<uint8_t>& rom, uint32_t seed, int index, Stage* out, std::string* err) {
    {
        const int force = std::getenv("AK_SHAFT_LOOK") ? atoi(std::getenv("AK_SHAFT_LOOK")) : -1;
        const int look = force > 0 ? force : shaft_look(seed, index);
        if (look > 1) {
            if (make_vertical_biome(rom, seed, index, look, out, err)) return true;
            if (std::getenv("AK_VERT_DEBUG")) fprintf(stderr, "vertical: the other look failed (%s): Mt Eternal's\n", err ? err->c_str() : "");
        }
    }
    const Rom r{rom};
    constexpr int L = 1;
    const int d = r.w(int(sym::rom_LevelDescriptorPointerTable) + 2 * (L - 1));
    const int bank = r.at(d) & 0x0f;
    const uint16_t lay2 = r.w(d + 3), meta = r.w(d + 10);
    std::vector<uint8_t> solid(256, 0), flg(256, 0);
    for (int b = 0; b < 256; b++) {
        const int p = r.off(5, r.w(r.off(5, uint16_t(meta + 2 * b))));
        for (int i = 0; i < 4; i++) {
            const uint16_t v = r.w(p + 2 * i);
            solid[size_t(b)] |= (v & 0x8000) ? 1 : 0;
            flg[size_t(b)] = std::max<uint8_t>(flg[size_t(b)], uint8_t(v >> 13));
        }
    }
    constexpr int N = 10, RS = N * kRows;
    std::vector<uint16_t> sp(N);
    std::vector<std::vector<uint8_t>> scr(N);
    const uint16_t col0 = r.w(r.off(bank, lay2));
    for (int k = 0; k < N; k++) {
        sp[size_t(k)] = r.w(r.off(bank, uint16_t(col0 + 2 * k)));
        if (!unpack(r, r.off(bank, sp[size_t(k)]), scr[size_t(k)])) {
            if (err) *err = "Mt Eternal's shaft didn't unpack";
            return false;
        }
    }
    static const char* lake_s = std::getenv("AK_SHAFT_LAKE");
    const uint32_t lh = (seed * 2654435761u) ^ (uint32_t(index + 3) * 2246822519u);
    bool lake = lake_s ? atoi(lake_s) != 0 : ((lh ^ (lh >> 13)) >> 4) % 2 == 0 && !shaft_foot_old();
    std::vector<std::vector<uint8_t>> tail(2);
    if (lake) {
        const uint16_t rowp = r.w(r.off(bank, r.w(d + 1)));
        for (int k = 0; k < 2; k++) lake = lake && unpack(r, r.off(bank, r.w(r.off(bank, uint16_t(rowp + 2 * (k + 1))))), tail[size_t(k)]);
    }
    auto S = [&](int y, int x) -> int { return scr[size_t(y / kRows)][size_t((y % kRows) * kCols + x)]; };
    std::vector<int> cnt(256, 0);
    for (int y = 0; y < RS; y++)
        for (int x = 0; x < kCols; x++) cnt[size_t(S(y, x))]++;
    int bg = -1;
    for (int b = 0; b < 256; b++)
        if (!solid[size_t(b)] && flg[size_t(b)] == 0 && cnt[size_t(b)] && (bg < 0 || cnt[size_t(b)] > cnt[size_t(bg)])) bg = b;
    std::vector<uint8_t> wallm(size_t(RS * kCols), 0);
    {
        std::vector<int> st;
        for (int y = 0; y < RS; y++)
            for (int x : {0, kCols - 1})
                if (solid[size_t(S(y, x))]) wallm[size_t(y * kCols + x)] = 1, st.push_back(y * kCols + x);
        while (!st.empty()) {
            const int i = st.back();
            st.pop_back();
            for (int dj : {-1, 1, -kCols, kCols}) {
                const int j = i + dj;
                if (j < 0 || j >= RS * kCols || (std::abs(dj) == 1 && j / kCols != i / kCols)) continue;
                if (!wallm[size_t(j)] && solid[size_t(S(j / kCols, j % kCols))] && !(flg[size_t(S(j / kCols, j % kCols))] & 2))
                    wallm[size_t(j)] = 1, st.push_back(j);
            }
        }
    }
    std::vector<int> H(256 * 256, 0), V(256 * 256, 0);
    std::vector<uint8_t> wallb(256, 0);
    for (int y = 0; y < RS; y++)
        for (int x = 0; x < kCols; x++) {
            const int b = S(y, x);
            if (wallm[size_t(y * kCols + x)] && y < (N - 1) * kRows) wallb[size_t(b)] = 1;
            if (x + 1 < kCols) H[size_t(b * 256 + S(y, x + 1))]++;
            if (y + 1 < RS) V[size_t(b * 256 + S(y + 1, x))]++;
        }
    struct Stamp {
        int w, h;
        std::vector<int> b;
        bool solid_;
    };
    std::vector<Stamp> isl, clouds;
    {
        std::vector<uint8_t> seen(size_t(RS * kCols), 0);
        for (int i = 0; i < RS * kCols; i++) {
            const int b0 = S(i / kCols, i % kCols);
            if (seen[size_t(i)] || wallm[size_t(i)] || b0 == bg) continue;
            std::vector<int> st{i}, cells;
            seen[size_t(i)] = 1;
            while (!st.empty()) {
                const int j = st.back();
                st.pop_back();
                cells.push_back(j);
                for (int dj : {-1, 1, -kCols, kCols}) {
                    const int k2 = j + dj;
                    if (k2 < 0 || k2 >= RS * kCols || (std::abs(dj) == 1 && k2 / kCols != j / kCols)) continue;
                    if (seen[size_t(k2)] || wallm[size_t(k2)] || S(k2 / kCols, k2 % kCols) == bg) continue;
                    seen[size_t(k2)] = 1, st.push_back(k2);
                }
            }
            int y0 = RS, x0 = kCols, y1 = 0, x1 = 0;
            bool any_solid = false, special = false;
            for (int j : cells) {
                y0 = std::min(y0, j / kCols), x0 = std::min(x0, j % kCols), y1 = std::max(y1, j / kCols), x1 = std::max(x1, j % kCols);
                const int b = S(j / kCols, j % kCols);
                any_solid |= solid[size_t(b)] != 0;
                special |= b == 1 || b == 2 || b == 3 || b == 10 || (flg[size_t(b)] & 2);
            }
            const int w = x1 - x0 + 1, h = y1 - y0 + 1;
            if (special || w > 7 || h > 4 || y0 / kRows != y1 / kRows) continue;
            Stamp sp2{w, h, std::vector<int>(size_t(w * h), bg), any_solid};
            for (int j : cells) sp2.b[size_t((j / kCols - y0) * w + j % kCols - x0)] = S(j / kCols, j % kCols);
            (any_solid ? isl : clouds).push_back(sp2);
        }
    }
    auto wall_w = [&](int y, bool right) {
        int n = 0;
        for (int x = 0; x < kCols; x++) {
            const int xx = right ? kCols - 1 - x : x;
            if (!wallm[size_t(y * kCols + xx)]) break;
            n++;
        }
        return n;
    };
    const int y0g = kRows, y1g = (N - 1) * kRows;
    int floor_top = -1, floor_fill = -1;
    {
        double bt = 0, bf = 0;
        for (int t = 0; t < 256; t++) {
            if (!wallb[size_t(t)] || t == bg) continue;
            const double top = double(V[size_t(bg * 256 + t)]) * H[size_t(t * 256 + t)], fill = double(H[size_t(t * 256 + t)]) * V[size_t(t * 256 + t)];
            if (top > bt) bt = top, floor_top = t;
            if (fill > bf) bf = fill, floor_fill = t;
        }
        if (floor_fill < 0) floor_top = -1;
        if (std::getenv("AK_VERT_DEBUG")) fprintf(stderr, "vertical: floor top %d, fill %d\n", floor_top, floor_fill);
    }
    Rng rng{(uint64_t(seed) << 24) ^ 0x5ea7ull ^ uint64_t(index) * 0x9e3779b97f4a7c15ull};
    std::vector<std::vector<uint8_t>> made;
    constexpr int W2 = 3 * kCols;
    std::vector<int> bot;
    int tries = 0;
    bool found = false;
    for (; tries < 40 && !found; tries++) {
        std::vector<int> g(size_t(RS * kCols));
        for (int y = 0; y < RS; y++)
            for (int x = 0; x < kCols; x++) g[size_t(y * kCols + x)] = S(y, x);
        std::vector<uint8_t> m(size_t(RS * kCols), 0);
        int wl = std::max(1, wall_w(y0g - 1, false)), wr = std::max(1, wall_w(y0g - 1, true));
        const int wl1 = lake ? std::max(1, wall_w(y1g, false)) : 2, wr1 = lake ? std::max(1, wall_w(y1g, true)) : 2;
        int next = y0g + rng.range(2, 4);
        static const bool shaft_old_mt = std::getenv("AK_SHAFT_OLD") != nullptr;
        if (!shaft_old_mt) {
            auto M = [&](int y, int x) -> uint8_t& { return m[size_t(y * kCols + x)]; };
            auto shelf = [&](int y, int x0, int w, bool taper) {
                for (int x = std::max(0, x0); x < std::min(kCols, x0 + w); x++) M(y, x) = 1;
                if (taper && w >= 3)
                    for (int x = std::max(0, x0 + 1); x < std::min(kCols, x0 + w - 1); x++) M(y + 1, x) = 1;
            };
            for (int y = y0g; y < y1g; y++)
                for (int x = 0; x < kCols; x++) g[size_t(y * kCols + x)] = bg;
            int last_kind = -1;
            for (int y0 = y0g; y0 < y1g; y0 += kRows) {
                const int y1 = std::min(y1g, y0 + kRows);
                int kind = rng.range(0, 3);
                if (kind == last_kind) kind = (kind + rng.range(1, 3)) % 4;
                if (y0 == y0g && kind == 3) kind = 0;
                last_kind = kind;
                const int cw = rng.range(5, 7), cx = rng.range(3, kCols - 3 - cw);
                int a = 1, b = 1, nx = y0;
                for (int y = y0; y < y1; y++) {
                    if (y >= nx) nx = y + rng.range(2, 4), a = rng.range(0, 3) ? 1 : 2, b = rng.range(0, 3) ? 1 : 2;
                    int l = a, rr = b;
                    if (y >= y1g - 4) l = std::max(l, wl1), rr = std::max(rr, wr1);
                    if (kind == 2) {
                        const int t = std::min(3, std::min(y - y0, y1 - 1 - y));
                        l = std::max(l, std::min(cx, a + t * cx / 3)), rr = std::max(rr, std::min(kCols - cx - cw, b + t * (kCols - cx - cw) / 3));
                    }
                    for (int x = 0; x < kCols; x++) M(y, x) = x < l || x >= kCols - rr;
                }
                if (kind == 0) {
                    bool left = rng.range(0, 1);
                    for (int y = y0 + rng.range(1, 3); y < y1 - 3; y += rng.range(4, 5), left = !left) {
                        const int w = rng.range(5, 8);
                        shelf(y, left ? 0 : kCols - w, w, true);
                    }
                } else if (kind == 1) {
                    bool left = rng.range(0, 1);
                    int w = 3;
                    for (int y = y0 + rng.range(1, 2); y < y1 - 3; y += 3) {
                        shelf(y, left ? 0 : kCols - w, w, false);
                        w += 2;
                        if (w > 8) w = 3, left = !left, y += 1;
                    }
                } else if (kind == 2) {
                    bool left = rng.range(0, 1);
                    for (int y = y0 + 4; y < y1 - 3; y += 3, left = !left) {
                        int edge = -1;
                        if (left) {
                            for (int x = 0; x < kCols && M(y, x); x++) edge = x;
                            if (edge >= 0) shelf(y, edge + 1, rng.range(1, 2), false);
                        } else {
                            for (int x = kCols - 1; x >= 0 && M(y, x); x--) edge = x;
                            if (edge >= 0) { const int w = rng.range(1, 2); shelf(y, edge - w, w, false); }
                        }
                    }
                }
            }
        } else
        for (int y = y0g; y < y1g; y++) {
            if (y >= next) {
                next = y + rng.range(2, 5);
                if (y > y1g - 10) wl += wl < wl1 ? 1 : wl > wl1 ? -1 : 0, wr += wr < wr1 ? 1 : wr > wr1 ? -1 : 0;
                else {
                    wl = std::clamp(wl + rng.range(-1, 1), 1, 4), wr = std::clamp(wr + rng.range(-1, 1), 1, 4);
                    if (kCols - wl - wr < 8) (rng.range(0, 1) ? wl : wr)--;
                }
            }
            for (int x = 0; x < kCols; x++) {
                g[size_t(y * kCols + x)] = bg;
                m[size_t(y * kCols + x)] = x < wl || x >= kCols - wr;
            }
        }
        for (int y = y0g; y < y1g; y++)
            for (int x = 0; x < kCols; x++) {
                if (!m[size_t(y * kCols + x)]) continue;
                {
                    auto wm = [&](int yy, int xx) { return xx < 0 || xx >= kCols || yy < y0g - 1 || yy >= y1g || m[size_t(yy * kCols + xx)] || g[size_t(yy * kCols + xx)] != bg; };
                    const bool inside = wm(y - 1, x) && wm(y + 1, x) && wm(y, x - 1) && wm(y, x + 1) && wm(y - 1, x - 1) && wm(y - 1, x + 1) &&
                                        wm(y + 1, x - 1) && wm(y + 1, x + 1);
                    if (floor_fill >= 0 && (inside || ((x == 0 || x == kCols - 1) && wm(y - 1, x) && wm(y + 1, x)))) {
                        g[size_t(y * kCols + x)] = floor_fill;
                        continue;
                    }
                }
                const int Lb = x > 0 ? g[size_t(y * kCols + x - 1)] : -1, U = g[size_t((y - 1) * kCols + x)];
                const bool rmask = x + 1 < kCols && m[size_t(y * kCols + x + 1)], dmask = m[size_t((y + 1) * kCols + x)] || y + 1 >= y1g;
                double tot = 0;
                std::vector<std::pair<double, int>> cand;
                for (int t = 0; t < 256; t++) {
                    if (!wallb[size_t(t)]) continue;
                    double wgt = (Lb >= 0 ? H[size_t(Lb * 256 + t)] : 1) * double(V[size_t(U * 256 + t)] + 0.01);
                    if (x + 1 < kCols && !rmask) wgt *= H[size_t(t * 256 + bg)] > 0 ? 1 : 0.001;
                    if (!dmask) wgt *= V[size_t(t * 256 + bg)] > 0 ? 1 : 0.001;
                    if (wgt <= 0) continue;
                    cand.push_back({wgt, t});
                    tot += wgt;
                }
                int pick = wallb[size_t(U)] ? U : -1;
                if (tot > 0) {
                    double q = (rng.next() % 1000000) / 1000000.0 * tot;
                    for (auto& [wgt, t] : cand)
                        if ((q -= wgt) <= 0) {
                            pick = t;
                            break;
                        }
                    if (pick < 0) pick = cand.back().second;
                }
                if (pick < 0)
                    for (int t = 0; t < 256 && pick < 0; t++)
                        if (wallb[size_t(t)]) pick = t;
                g[size_t(y * kCols + x)] = pick;
            }
        auto open_at = [&](int y, int x, int h, int w) {
            for (int yy = y - 1; yy <= y + h; yy++)
                for (int xx = x - 1; xx <= x + w; xx++)
                    if (yy < y0g || yy >= y1g || xx < 0 || xx >= kCols || g[size_t(yy * kCols + xx)] != bg) return false;
            return true;
        };
        for (int y = y0g + 3; y < y1g - 4; y += rng.range(4, 7)) {
            const int roll = rng.range(0, 9);
            if (roll < 5 && !isl.empty()) {
                const Stamp& st = isl[size_t(rng.range(0, int(isl.size()) - 1))];
                for (int t = 0; t < 6; t++) {
                    const int x = rng.range(1, kCols - 1 - st.w);
                    if (!open_at(y, x, st.h, st.w)) continue;
                    for (int yy = 0; yy < st.h; yy++)
                        for (int xx = 0; xx < st.w; xx++)
                            if (st.b[size_t(yy * st.w + xx)] != bg) g[size_t((y + yy) * kCols + x + xx)] = st.b[size_t(yy * st.w + xx)];
                    break;
                }
            } else if (roll < 7) {
                const int n = rng.range(2, 4), x = rng.range(2, kCols - 2 - n);
                if (open_at(y, x, 1, n))
                    for (int k = 0; k < n; k++) g[size_t(y * kCols + x + k)] = k == n / 2 && rng.range(0, 1) ? 2 : 3;
            } else if (roll < 8) {
                int x0 = -1;
                for (int x = 0; x < kCols; x++)
                    if (g[size_t(y * kCols + x)] == bg && x0 < 0) x0 = x;
                int x1 = x0;
                while (x1 + 1 < kCols && g[size_t(y * kCols + x1 + 1)] == bg) x1++;
                if (x0 >= 0 && x1 - x0 >= 5) {
                    const int gap = rng.range(x0 + 1, x1 - 2);
                    for (int x = x0; x <= x1; x++)
                        if ((x < gap || x > gap + 1) && g[size_t((y - 1) * kCols + x)] == bg) g[size_t(y * kCols + x)] = 3;
                }
            } else {
                const int x = rng.range(3, kCols - 4);
                if (open_at(y, x, 1, 1)) g[size_t(y * kCols + x)] = 10;
            }
        }
        if (!shaft_old_mt) {
            int rock1 = -1;
            for (int b = 4; b < 256; b++)
                if (b != 10 && solid[size_t(b)] && flg[size_t(b)] == 6 && cnt[size_t(b)] > 0 && (rock1 < 0 || cnt[size_t(b)] > cnt[size_t(rock1)])) rock1 = b;
            shaft_breakables(g, y0g, y1g, bg, rock1, true, solid, rng);
        }
        for (int y = y0g + 1; y < y1g - 3; y += rng.range(3, 6)) {
            if (clouds.empty() || rng.range(0, 2) == 0) continue;
            const Stamp& st = clouds[size_t(rng.range(0, int(clouds.size()) - 1))];
            const int x = rng.range(1, std::max(1, kCols - 1 - st.w));
            if (!open_at(y, x, st.h, st.w)) continue;
            for (int yy = 0; yy < st.h; yy++)
                for (int xx = 0; xx < st.w; xx++)
                    if (st.b[size_t(yy * st.w + xx)] != bg) g[size_t((y + yy) * kCols + x + xx)] = st.b[size_t(yy * st.w + xx)];
        }
        bot.assign(size_t(kRows * W2), bg);
        if (lake) {
            for (int y = 0; y < kRows; y++)
                for (int x = 0; x < W2; x++)
                    bot[size_t(y * W2 + x)] = x < kCols ? S(y1g + y, x) : tail[size_t(x / kCols - 1)][size_t(y * kCols + x % kCols)];
        } else {
            std::vector<uint8_t> mb(size_t(kRows * W2), 0);
            for (int y = 0; y < kRows; y++)
                for (int x = 0; x < W2; x++) {
                    const bool floor = y >= 10, rw = x == W2 - 1, lw = x < 2 && y < 10;
                    const bool shaft_r = x >= kCols - 2 && x < kCols && y < 7;
                    mb[size_t(y * W2 + x)] = floor || rw || lw || shaft_r;
                }
            for (int y = 0; y < kRows; y++)
                for (int x = 0; x < W2; x++) {
                    if (!mb[size_t(y * W2 + x)]) continue;
                    if (y >= 10 && floor_top >= 0) {
                        bot[size_t(y * W2 + x)] = mb[size_t((y - 1) * W2 + x)] ? floor_fill : floor_top;
                        continue;
                    }
                    {
                        auto wm = [&](int yy, int xx) { return xx < 0 || xx >= W2 || yy >= kRows || (yy < 0 ? xx < kCols && g[size_t((y1g - 1) * kCols + xx)] != bg : mb[size_t(yy * W2 + xx)] != 0); };
                        const bool inside = wm(y - 1, x) && wm(y + 1, x) && wm(y, x - 1) && wm(y, x + 1) && wm(y - 1, x - 1) && wm(y - 1, x + 1) &&
                                            wm(y + 1, x - 1) && wm(y + 1, x + 1);
                        if (floor_fill >= 0 && (inside || ((x == 0 || x == W2 - 1) && wm(y - 1, x) && wm(y + 1, x)))) {
                            bot[size_t(y * W2 + x)] = floor_fill;
                            continue;
                        }
                    }
                    const int Lb = x > 0 ? bot[size_t(y * W2 + x - 1)] : -1;
                    const int U = y > 0 ? bot[size_t((y - 1) * W2 + x)] : x < kCols ? g[size_t((y1g - 1) * kCols + x)] : bg;
                    const bool ropen = x + 1 < W2 && !mb[size_t(y * W2 + x + 1)], dopen = y + 1 < kRows && !mb[size_t((y + 1) * W2 + x)];
                    double tot = 0;
                    std::vector<std::pair<double, int>> cand;
                    for (int t = 0; t < 256; t++) {
                        if (!wallb[size_t(t)]) continue;
                        double wgt = (Lb >= 0 ? H[size_t(Lb * 256 + t)] + 0.02 : 1.0) * (V[size_t(U * 256 + t)] + 0.02);
                        if (ropen) wgt *= H[size_t(t * 256 + bg)] > 0 ? 1 : 0.001;
                        if (dopen) wgt *= V[size_t(t * 256 + bg)] > 0 ? 1 : 0.001;
                        cand.push_back({wgt, t});
                        tot += wgt;
                    }
                    int pick = cand.empty() ? bg : cand.back().second;
                    double q = (rng.next() % 1000000) / 1000000.0 * tot;
                    for (auto& [wgt, t] : cand)
                        if ((q -= wgt) <= 0) {
                            pick = t;
                            break;
                        }
                    bot[size_t(y * W2 + x)] = pick;
                }
            for (int y = 0; y < kRows; y++)
                for (int x = 0; x < kCols; x++) g[size_t((y1g + y) * kCols + x)] = bot[size_t(y * W2 + x)];
        }
        std::vector<uint8_t> so(size_t(RS * kCols)), de(size_t(RS * kCols));
        for (int i = 0; i < RS * kCols; i++) {
            const int b = g[size_t(i)];
            so[size_t(i)] = solid[size_t(b)], de[size_t(i)] = flg[size_t(b)] == 3;
        }
        int start = -1;
        for (int y = 5; y < kRows && start < 0; y++)
            if (so[size_t(y * kCols + 2)] && !so[size_t((y - 1) * kCols + 2)]) start = y * kCols + 2;
        const Flow f = flow(so, de, RS, kCols, start);
        bool reach = false;
        for (int x = 0; x < kCols && !reach; x++) reach = f.seen[size_t((RS - 2) * kCols + x)] != 0;
        if (lake)
            for (int i = y1g * kCols; i < RS * kCols && !reach; i++) reach = f.seen[size_t(i)] != 0;
        if (std::getenv("AK_VERT_DEBUG")) fprintf(stderr, "vertical try %d: %s\n", tries, reach ? "down" : "stuck");
        if (!reach) continue;
        made.assign(size_t(N + 2), std::vector<uint8_t>(size_t(kRows * kCols)));
        for (int y = 0; y < RS; y++)
            for (int x = 0; x < kCols; x++) made[size_t(y / kRows)][size_t((y % kRows) * kCols + x)] = uint8_t(g[size_t(y * kCols + x)]);
        for (int k = 0; k < 2; k++)
            for (int y = 0; y < kRows; y++)
                for (int x = 0; x < kCols; x++) made[size_t(N + k)][size_t(y * kCols + x)] = uint8_t(bot[size_t(y * W2 + (k + 1) * kCols + x)]);
        found = true;
    }
    if (!found) {
        if (err) *err = "no shaft came together";
        return false;
    }
    std::vector<uint8_t> bk(0x4000, 0);
    const uint16_t base = 0x8000;
    auto put16 = [&](size_t o, uint16_t v) { bk[o] = uint8_t(v & 0xff), bk[o + 1] = uint8_t(v >> 8); };
    size_t at = 0x60;
    std::vector<uint16_t> sa(size_t(N + 2));
    if (!lake) {
        int rock1 = -1;
        for (int b = 4; b < 256; b++)
            if (b != 10 && solid[size_t(b)] && flg[size_t(b)] == 6 && cnt[size_t(b)] > 0 && (rock1 < 0 || cnt[size_t(b)] > cnt[size_t(rock1)])) rock1 = b;
        shaft_foot_blocks(made, N, rock1, true, solid, seed, index);
    }
    if (std::getenv("AK_ETERNAL_GHOST_OLD") == nullptr && solid[8] && flg[8] == 5) {
        Rng gt{uint64_t(seed) * 0x9e3779b97f4a7c15ull ^ uint64_t(index + 1) * 0x94d049bb133111ebull ^ 0x9057ull};
        auto at_b = [&](int y, int x) -> uint8_t& { return made[size_t(y / kRows)][size_t((y % kRows) * kCols + x)]; };
        auto ground = [&](int y, int x) { const int b = at_b(y, x); return solid[size_t(b)] && flg[size_t(b)] == 4; };
        std::vector<std::pair<int, int>> spots;
        for (int y = kRows + 3; y < (N - 1) * kRows; y++)
            for (int x = 1; x + 1 < kCols; x++) {
                bool ok = true;
                for (int xx = x - 1; xx <= x + 1 && ok; xx++) {
                    ok = ground(y, xx);
                    for (int yy = y - 3; yy < y && ok; yy++) ok = at_b(yy, xx) == bg;
                }
                if (ok) spots.emplace_back(y, x);
            }
        if (!spots.empty()) {
            const auto [y, x] = spots[size_t(gt.range(0, int(spots.size()) - 1))];
            at_b(y, x) = 8;
        }
        if (std::getenv("AK_ETERNAL_GHOST")) fprintf(stderr, "eternal ghost: seed %u stage %d shaft spots %zu\n", seed, index + 1, spots.size());
    }
    for (size_t k = 0; k < made.size() - (lake ? 3 : 0); k++) wall_in_boxes(made[k], kCols, 0, kRows - 1, solid, flg);
    for (int k = 0; k < N + 2; k++) {
        const std::vector<uint8_t>& s2 = made[size_t(k)];
        std::vector<uint8_t> p;
        pack(s2.data(), kRows * kCols, p);
        sa[size_t(k)] = uint16_t(base + at);
        std::copy(p.begin(), p.end(), bk.begin() + long(at));
        at += p.size();
    }
    const size_t lb = 0x0a, lt = 0x10, ls = 0x16;
    put16(0, uint16_t(base + lb)), put16(2, uint16_t(base + lt));
    put16(4, uint16_t(base + ls)), put16(6, uint16_t(base + kNoCol)), put16(8, uint16_t(base + kNoCol));
    for (int k = 0; k <= N + 2; k++) put16(kNoCol + 2 * size_t(k), uint16_t(base + kNoScreen));
    put16(lb, sa[N - 1]), put16(lb + 2, sa[N]), put16(lb + 4, sa[N + 1]);
    put16(lt, sa[0]), put16(lt + 2, sa[0]), put16(lt + 4, sa[1]);
    for (int k = 0; k < N; k++) put16(ls + 2 * size_t(k), sa[size_t(k)]);
    const uint16_t et = r.w(int(sym::rom_entitiesDescriptorsPointers) + 2 * (L - 1));
    constexpr int NL = 12;
    std::vector<std::vector<uint8_t>> lists(NL);
    std::vector<int> own(NL, 1);
    std::vector<std::array<uint8_t, 4>> birds;
    for (int i = 1; i <= 8; i++) {
        const std::vector<uint8_t> v = raw_list(r, r.off(2, r.w(r.off(2, uint16_t(et + 2 * i)))));
        const size_t q = plain_at(v);
        for (int e = 0; q < v.size() && e < v[q]; e++)
            if (kind_flies(v[q + 1 + 4 * size_t(e)]))
                birds.push_back({v[q + 1 + 4 * size_t(e)], v[q + 2 + 4 * size_t(e)], v[q + 3 + 4 * size_t(e)], v[q + 4 + 4 * size_t(e)]});
    }
    if (!lake) {
        own[9] = own[10] = own[11] = 0;
        lists[9] = lists[10] = {0};
        lists[11] = {0x84, 0x44, 0x80, 0xa0, 0x00, 0x00};
    }
    if (!std::getenv("AK_STORM_SHAFT_OLD")) birds.erase(std::remove_if(birds.begin(), birds.end(), [](const auto& f) { return is_storm(f[0]); }), birds.end());
    StormClouds storm;
    for (int k = 1; k <= 8 && !birds.empty(); k++) {
        own[size_t(k)] = 0;
        std::vector<uint8_t> v{0};
        for (int n = rng.range(1 + index / 6, 2 + index / 3), t = 0; n > 0 && t < 40; t++) {
            const auto& bd = birds[size_t(rng.range(0, int(birds.size()) - 1))];
            const int x = rng.range(2, 13), y = rng.range(2, 9);
            if (made[size_t(k)][size_t(y * kCols + x)] != bg) continue;
            if (!shaft_room(lists, k, &v)) break;
            if (on_one(v, x * 16, y * 16)) continue;
            if (is_storm(bd[0])) {
                if (storm.crowded(x * 16, k * 192 + y * 16)) continue;
                storm.at.push_back({x * 16, k * 192 + y * 16});
            }
            v[0]++;
            v.push_back(bd[0]), v.push_back(uint8_t(y * 16)), v.push_back(uint8_t(x * 16)), v.push_back(bd[3]);
            n--;
        }
        lists[size_t(k)] = v;
    }
    if (!lake) shaft_foot_creatures(made, lists, N, solid, birds, {}, std::vector<int>(256, 0), seed, index);
    const int e0 = 3 * 0x4000 - kEntityRoom;
    const uint16_t ea = uint16_t(0x8000 + (e0 & 0x3fff));
    size_t q = size_t(e0) + 2 * NL;
    for (int i = 0; i < NL; i++)
        if (!own[size_t(i)]) strip_banned(lists[size_t(i)]);
    fit_lists(lists, own, size_t(kEntityRoom) - 2 * NL);
    for (int i = 0; i < NL; i++) {
        uint16_t pv;
        if (own[size_t(i)]) pv = r.w(r.off(2, uint16_t(et + 2 * i)));
        else {
            pv = uint16_t(ea + (q - size_t(e0)));
            std::copy(lists[size_t(i)].begin(), lists[size_t(i)].end(), rom.begin() + long(q));
            q += lists[size_t(i)].size();
        }
        rom[size_t(e0) + 2 * size_t(i)] = uint8_t(pv & 0xff), rom[size_t(e0) + 2 * size_t(i) + 1] = uint8_t(pv >> 8);
    }
    std::copy(bk.begin(), bk.end(), rom.begin() + long(kLayoutBank) * 0x4000);
    rom[size_t(d)] = uint8_t(0x80 | kLayoutBank);
    rom[size_t(d) + 1] = uint8_t(base & 0xff), rom[size_t(d) + 2] = uint8_t(base >> 8);
    rom[size_t(d) + 3] = uint8_t((base + 4) & 0xff), rom[size_t(d) + 4] = uint8_t((base + 4) >> 8);
    const size_t ep = size_t(sym::rom_entitiesDescriptorsPointers) + 2 * size_t(L - 1);
    rom[ep] = uint8_t(ea & 0xff), rom[ep + 1] = uint8_t(ea >> 8);
    if (out) {
        out->level = L;
        out->screens = N + 2;
        out->joins = N;
        out->summary = "level 1 tiles, down a shaft of " + std::to_string(N) + " screens (made in " + std::to_string(tries) + (tries == 1 ? " try" : " tries") +
                       (lake ? "), out across its lake to the rice ball" : "), out across a dry bottom to the rice ball");
    }
    return true;
}
}

namespace {
bool make_castle(std::vector<uint8_t>& rom, uint32_t seed, int index, Stage* out, std::string* err, int L = 16) {
    const Rom r{rom};
    const int ladder_b = L == 11 ? 0xe2 : 0x52;
    int ball_k = -1;
    std::array<uint8_t, 4> ball_e{};
    struct BallRoom {
        int k = 0, rr = 0, cc = 0;
        std::vector<std::pair<int, int>> spots;
        int pr = 0, pc = 0;
    };
    std::vector<BallRoom> ball_rooms;
    int ball_pick = -1;
    bool boxes_go = false;
    static const bool dnew = std::getenv("AK_CASTLE_DESIGN_OLD") == nullptr;
    const int d = r.w(int(sym::rom_LevelDescriptorPointerTable) + 2 * (L - 1));
    const int bank = r.at(d) & 0x0f;
    const uint16_t lay = r.w(d + 1), meta = r.w(d + 10);
    const int oxc = r.at(d + 7);
    std::vector<uint8_t> solid(256, 0), flg(256, 0), tiles(256, 0);
    for (int b = 0; b < 256; b++) {
        const int p = r.off(5, r.w(r.off(5, uint16_t(meta + 2 * b))));
        for (int i = 0; i < 4; i++) {
            const uint16_t v = r.w(p + 2 * i);
            solid[size_t(b)] |= (v & 0x8000) ? 1 : 0;
            tiles[size_t(b)] |= (v & 0x8000) ? uint8_t(1 << i) : 0;
            flg[size_t(b)] = std::max<uint8_t>(flg[size_t(b)], uint8_t(v >> 13));
        }
    }
    if (const char* e = std::getenv("AK_CASTLE_BLOCKS"))
        for (int b = 0; b < 256; b++)
            if (atoi(e) == L) fprintf(stderr, "castle %d block %02x solid %d flag %d tiles %x\n", L, b, solid[size_t(b)], flg[size_t(b)], tiles[size_t(b)]);
    auto cls = [&](int b) { return flg[size_t(b)] == 3 ? 3 : solid[size_t(b)] ? 1 : flg[size_t(b)] >= 2 ? 2 : 0; };
    struct Room {
        uint16_t ptr = 0;
        std::vector<uint8_t> b;
        int list = -1;
        std::array<std::vector<int>, 4> e;
        bool water = false;
    };
    std::vector<Room> rooms;
    int drawbridge = -1, door = -1, janken = -1;
    const uint16_t et = r.w(int(sym::rom_entitiesDescriptorsPointers) + 2 * (L - 1));
    int janken_list = -1;
    int nlists = 1 << 20;
    for (int l = 1; l <= 18; l++) {
        const uint16_t o2 = r.w(int(sym::rom_entitiesDescriptorsPointers) + 2 * (l - 1));
        if (o2 > et) nlists = std::min(nlists, (o2 - et) / 2);
    }
    nlists = std::min(nlists, 80);
    for (int i = 0; i < nlists && L == 16; i++) {
        const int o = r.off(2, r.w(r.off(2, uint16_t(et + 2 * i))));
        if (r.at(o) == 0x84 && r.at(o + 1) == 0x1c) janken_list = i;
    }
    const int entry_row = r.at(d + 6), orows = r.at(d + 8) + 1;
    int janken_r = -1, janken_c = -1;
    std::vector<int> room_at(size_t(11 * (oxc + 1)), -1);
    for (int row = 0; row < std::min(orows, 11); row++)
        for (int col = 0; col <= oxc; col++) {
            const uint16_t ptr = r.w(r.off(bank, uint16_t(r.w(r.off(bank, uint16_t(lay + 2 * row))) + 2 * col)));
            const int list = row * oxc + col;
            int have = -1;
            for (int i = 0; i < int(rooms.size()); i++)
                if (rooms[size_t(i)].ptr == ptr) have = i;
            if (have < 0) {
                Room rm;
                rm.ptr = ptr;
                if (!unpack(r, r.off(bank, ptr), rm.b)) continue;
                rm.list = list;
                for (int y = 0; y < kRows; y++) rm.e[0].push_back(cls(rm.b[size_t(y * kCols)])), rm.e[1].push_back(cls(rm.b[size_t(y * kCols + kCols - 1)]));
                for (int x = 0; x < kCols; x++) rm.e[2].push_back(cls(rm.b[size_t(x)])), rm.e[3].push_back(cls(rm.b[size_t((kRows - 1) * kCols + x)]));
                for (uint8_t b : rm.b) rm.water |= cls(b) == 2;
                rooms.push_back(rm);
                have = int(rooms.size()) - 1;
            }
            if (row == entry_row && col == 0) drawbridge = have;
            if (row == entry_row && col == 1) door = have;
            if (list == janken_list) janken = have, rooms[size_t(have)].list = list, janken_r = row, janken_c = col;
            room_at[size_t(row * (oxc + 1) + col)] = have;
        }
    const int exit_room = janken_r > 0 ? room_at[size_t((janken_r - 1) * (oxc + 1) + janken_c)] : -1;
    if (std::getenv("AK_JANKEN_ROOMS") && janken_r > 0) {
        const int ex = room_at[size_t((janken_r - 1) * (oxc + 1) + janken_c)];
        for (int which : {ex, janken}) {
            fprintf(stderr, "room %d (list %d):\n", which, which >= 0 ? rooms[size_t(which)].list : -1);
            if (which < 0) continue;
            for (int y = 0; y < kRows; y++) {
                for (int x = 0; x < kCols; x++) fprintf(stderr, "%02x ", rooms[size_t(which)].b[size_t(y * kCols + x)]);
                fputc('\n', stderr);
            }
        }
    }
    if (L != 16) janken = door;
    if (drawbridge < 0 || door < 0 || janken < 0) {
        if (err) *err = "Janken's Castle's rooms weren't where they were looked for";
        return false;
    }
    std::vector<int> cnt(256, 0);
    for (const Room& rm : rooms)
        for (uint8_t b : rm.b) cnt[b]++;
    int bg = -1, wall = -1, brk = -1, spike = -1;
    for (int b = 0; b < 256; b++) {
        if (!cnt[size_t(b)]) continue;
        if (!solid[size_t(b)] && flg[size_t(b)] == 0 && (bg < 0 || cnt[size_t(b)] > cnt[size_t(bg)])) bg = b;
        if (solid[size_t(b)] && flg[size_t(b)] == 4 && (wall < 0 || cnt[size_t(b)] > cnt[size_t(wall)])) wall = b;
        if (solid[size_t(b)] && (flg[size_t(b)] == 6 || flg[size_t(b)] == 7) && b > 3 && (brk < 0 || cnt[size_t(b)] > cnt[size_t(brk)])) brk = b;
    }
    {
        std::vector<int> fl(256, 0);
        for (const Room& rm : rooms)
            for (int i = kCols; i < (kRows - 1) * kCols; i++) {
                const int b = rm.b[size_t(i)];
                if (flg[size_t(b)] != 3) continue;
                if (solid[size_t(rm.b[size_t(i + kCols)])] && !solid[size_t(rm.b[size_t(i - kCols)])]) fl[size_t(b)]++;
            }
        for (int b = 0; b < 256; b++)
            if (fl[size_t(b)] && (spike < 0 || fl[size_t(b)] > fl[size_t(spike)])) spike = b;
        static const bool pool_old = std::getenv("AK_CASTLE_POOL_OLD") != nullptr;
        if (L == 16 && !pool_old && flg[0x54] == 3 && !solid[0x54]) spike = 0x54;
    }
    int cspike = -1;
    {
        std::vector<int> cl(256, 0);
        for (const Room& rm : rooms)
            for (int i = kCols; i < (kRows - 1) * kCols; i++) {
                const int b = rm.b[size_t(i)];
                if (flg[size_t(b)] != 3 || (L == 11 && (b == 0xe5 || b == 0xe6))) continue;
                if (solid[size_t(rm.b[size_t(i - kCols)])] && !solid[size_t(rm.b[size_t(i + kCols)])]) cl[size_t(b)]++;
            }
        for (int b = 0; b < 256; b++)
            if (cl[size_t(b)] >= 3 && b != spike && (cspike < 0 || cl[size_t(b)] > cl[size_t(cspike)])) cspike = b;
    }
    const int bagb = !solid[10] && flg[10] == 2 ? 10 : -1;
    if (bg < 0 || wall < 0) {
        if (err) *err = "Janken's Castle's blocks weren't found";
        return false;
    }
    int water_b = -1, water_top = -1;
    {
        std::vector<int> wc(256, 0), wt(256, 0);
        for (const Room& rm : rooms)
            for (int i = 0; i < kRows * kCols; i++) {
                const int b = rm.b[size_t(i)];
                if (solid[size_t(b)] || flg[size_t(b)] != 1) continue;
                const int x = i % kCols;
                if (x == 0 || x == kCols - 1 || flg[size_t(rm.b[size_t(i - 1)])] != 1 || flg[size_t(rm.b[size_t(i + 1)])] != 1) continue;
                const int up = i >= kCols ? rm.b[size_t(i - kCols)] : bg;
                (flg[size_t(up)] != 1 ? wt : wc)[size_t(b)]++;
            }
        for (int b = 0; b < 256; b++) {
            if (wc[size_t(b)] && (water_b < 0 || wc[size_t(b)] > wc[size_t(water_b)])) water_b = b;
            if (wt[size_t(b)] && (water_top < 0 || wt[size_t(b)] > wt[size_t(water_top)])) water_top = b;
        }
        if (water_top < 0) water_top = water_b;
    }
    struct Deco {
        int w, h;
        std::vector<int> b;
        int anchor = 0;
    };
    std::vector<Deco> decos;
    for (const Room& rm : rooms) {
        if (&rm == &rooms[size_t(drawbridge)]) continue;
        std::vector<uint8_t> seen(size_t(kRows * kCols), 0);
        for (int i = 0; i < kRows * kCols; i++) {
            const int b0 = rm.b[size_t(i)];
            if (seen[size_t(i)] || b0 == bg || solid[size_t(b0)] || flg[size_t(b0)] != 0) continue;
            std::vector<int> st{i}, cells;
            seen[size_t(i)] = 1;
            while (!st.empty()) {
                const int j = st.back();
                st.pop_back();
                cells.push_back(j);
                for (int dj : {-1, 1, -kCols, kCols}) {
                    const int k = j + dj;
                    if (k < 0 || k >= kRows * kCols || (std::abs(dj) == 1 && k / kCols != j / kCols)) continue;
                    const int bk2 = rm.b[size_t(k)];
                    if (seen[size_t(k)] || bk2 == bg || solid[size_t(bk2)] || flg[size_t(bk2)] != 0) continue;
                    seen[size_t(k)] = 1, st.push_back(k);
                }
            }
            int y0 = kRows, x0 = kCols, y1 = 0, x1 = 0;
            for (int j : cells) y0 = std::min(y0, j / kCols), x0 = std::min(x0, j % kCols), y1 = std::max(y1, j / kCols), x1 = std::max(x1, j % kCols);
            const int w = x1 - x0 + 1, h = y1 - y0 + 1;
            if (w > 3 || h > 3 || int(cells.size()) != w * h) continue;
            Deco dc{w, h, std::vector<int>(size_t(w * h), bg)};
            for (int j : cells) dc.b[size_t((j / kCols - y0) * w + j % kCols - x0)] = rm.b[size_t(j)];
            {
                bool chain = false;
                for (int b : dc.b) chain |= (L == 11 && b == 0xe4) || (L == 16 && (b == 0x58 || b == 0x59));
                if (chain) continue;
            }
            {
                bool over = y0 > 0, under = y1 + 1 < kRows;
                for (int x = x0; x <= x1; x++) {
                    over = over && solid[size_t(rm.b[size_t((y0 - 1) * kCols + x)])];
                    under = under && solid[size_t(rm.b[size_t((y1 + 1) * kCols + x)])];
                }
                dc.anchor = over ? 1 : under ? 2 : 0;
            }
            bool dup = false;
            for (const Deco& o : decos) dup |= o.b == dc.b;
            if (!dup) decos.push_back(dc);
        }
    }
    if (std::getenv("AK_CASTLE_DECOS"))
        for (const Deco& dc : decos) {
            fprintf(stderr, "castle %d deco %dx%d anchor %d:", L, dc.w, dc.h, dc.anchor);
            for (int b : dc.b) fprintf(stderr, " %02x", b);
            fputc('\n', stderr);
        }
    struct Who {
        uint8_t type, y, param;
        int gap = 0;
    };
    std::vector<Who> who;
    std::vector<std::vector<int>> gaps(256);
    static const bool item_new = std::getenv("AK_CASTLE_ITEM_OLD") == nullptr;
    static const bool walkrun_new = std::getenv("AK_CASTLE_WALKRUN_OLD") == nullptr;
    static const bool shower_new = std::getenv("AK_CASTLE_SHOWER_OLD") == nullptr;
    for (int i = 0; i < nlists; i++) {
        const int o = r.off(2, r.w(r.off(2, uint16_t(et + 2 * i))));
        const std::vector<uint8_t> v = raw_list(r, o);
        const size_t q = plain_at(v);
        if (q >= v.size()) continue;
        const int lr = i / std::max(1, oxc), lc = i % std::max(1, oxc);
        const int ri = lr < 11 && lc <= oxc ? room_at[size_t(lr * (oxc + 1) + lc)] : -1;
        for (int e = 0; e < v[q] && q + 4 + 4 * size_t(e) < v.size() + 1; e++) {
            Who wh{v[q + 1 + 4 * size_t(e)], v[q + 2 + 4 * size_t(e)], v[q + 4 + 4 * size_t(e)]};
            if (std::getenv("AK_WHO")) fprintf(stderr, "who L%d list %d (room %d,%d ri %d): %02x y %02x x %02x p %02x\n", L, i, lr, lc, ri, wh.type, wh.y, v[q + 3 + 4 * size_t(e)], wh.param);
            if (wh.type == 0x10 || wh.type == 0x11 || wh.type == 0x12 || wh.type == 0x13 || wh.type == 0x14 || wh.type == 0x15 || wh.type == 0x16 ||
                wh.type == 0x17 || wh.type == 0x51 || (is_boss(wh.type) && !std::getenv("AK_BOSS_POOL_OLD")))
                continue;
            if (dnew && item_new && wh.type == 0x52) continue;
            const int ex = v[q + 3 + 4 * size_t(e)] / 16;
            if (ri >= 0 && ex < kCols) {
                int g = -1;
                for (int y = (wh.y + 8) / 16; y < kRows && g < 0; y++)
                    if (y >= 0 && solid[size_t(rooms[size_t(ri)].b[size_t(y * kCols + ex)])]) g = y * 16 - int(wh.y);
                gaps[wh.type].push_back(g);
            }
            who.push_back(wh);
        }
    }
    for (Who& wh : who) {
        wh.gap = stand_gap(gaps[wh.type]);
        if (!wh.gap && !kind_flies(wh.type)) wh.gap = 16;
    }
    int foot3e = 16;
    for (const Who& wh : who)
        if (wh.type == 0x3e && wh.gap) foot3e = std::max(16, wh.gap);
    static const bool weed_new = std::getenv("AK_CASTLE_WEED_OLD") == nullptr;
    auto water_only = [&](int t) { return t == 0x2c && L == 16; };
    auto is_wet = [&](int b) { return !solid[size_t(b)] && flg[size_t(b)] == 1 && b != bg; };
    static const bool spikes_new = std::getenv("AK_CASTLE_SPIKES_OLD") == nullptr;
    const int ladder_k = L == 11 ? 0xe2 : 0x52;
    auto beat_deadly = [&](const std::vector<uint8_t>& m, int f, int x) {
        if (f < 1 || f >= kRows || x < 0 || x >= kCols) return false;
        auto ok = [&](int xx) { return xx >= 0 && xx < kCols && solid[size_t(m[size_t(f * kCols + xx)])] && !solid[size_t(m[size_t((f - 1) * kCols + xx)])]; };
        if (!ok(x)) return false;
        int a = x, b = x;
        while (ok(a - 1)) a--;
        while (ok(b + 1)) b++;
        for (int xx = a; xx <= b; xx++) {
            const int t = m[size_t((f - 1) * kCols + xx)];
            if (flg[size_t(t)] == 3 && t != ladder_k) return true;
        }
        if (b - a + 1 < 4)
            for (int xx : {a - 1, b + 1}) {
                if (xx < 0 || xx >= kCols) continue;
                for (int yy = f - 1; yy < kRows; yy++) {
                    const int t = m[size_t(yy * kCols + xx)];
                    if (flg[size_t(t)] == 3 && t != ladder_k) return true;
                    if (solid[size_t(t)]) break;
                }
            }
        return false;
    };
    auto walks = [&](int t) { return !kind_flies(t) && t != 0x2c && !is_frog(t) && !(t >= 0x10 && t <= 0x17) && !ends_level(t) && !is_boss(t); };
    auto walk_run = [&](const std::vector<uint8_t>& m, int f, int x) {
        auto ok = [&](int xx) {
            if (f < 1 || f >= kRows || xx < 0 || xx >= kCols) return false;
            const int b = m[size_t(f * kCols + xx)];
            return solid[size_t(b)] && flg[size_t(b)] == 4 && !solid[size_t(m[size_t((f - 1) * kCols + xx)])];
        };
        if (!ok(x)) return 0;
        int a = x, b = x;
        while (ok(a - 1)) a--;
        while (ok(b + 1)) b++;
        return b - a + 1;
    };
    std::vector<int> traps;
    for (int i = 0; i < int(rooms.size()); i++) {
        const Room& rm = rooms[size_t(i)];
        if (i == drawbridge || (L == 16 && (i == door || i == janken)) || i == exit_room || rm.list < 0) continue;
        const std::vector<uint8_t> v = raw_list(r, r.off(2, r.w(r.off(2, uint16_t(et + 2 * rm.list)))));
        const size_t q = plain_at(v);
        bool trap = false, cell = false;
        const bool wet = rm.water && L == 16;
        for (int e = 0; q < v.size() && e < v[q] && q + 4 + 4 * size_t(e) < v.size() + 1; e++) {
            const uint8_t t = v[q + 1 + 4 * size_t(e)];
            trap |= t == 0x10 || t == 0x11 || t == 0x12 || t == 0x13 || t == 0x15 || t == 0x16 || t == 0x17;
            cell |= t == 0x51;
        }
        int spikes = 0;
        for (int y = 1; y <= 10; y++)
            for (int x = 1; x < kCols - 1; x++) spikes += flg[size_t(rm.b[size_t(y * kCols + x)])] == 3;
        if (cell || (!trap && !wet && spikes < 6)) continue;
        bool dry = true;
        static const bool wet_old = std::getenv("AK_WET_DOORS_OLD") != nullptr;
        for (int y = 7; y <= 10 && dry && L == 16; y++)
            for (int x : {1, 2, kCols - 3, kCols - 2}) {
                const int b = rm.b[size_t(y * kCols + x)];
                dry = dry && cls(b) != 2 && (wet_old || solid[size_t(b)] || flg[size_t(b)] != 1);
            }
        if (!dry) continue;
        traps.push_back(i);
        if (std::getenv("AK_CASTLE_TRAPS")) fprintf(stderr, "castle %d: the game's room %d (list %d) a trap room%s, %d spikes\n", L, i, rm.list, wet ? ", water" : "", spikes);
    }
    std::vector<std::vector<uint8_t>> tmpl;
    for (int i = 0; i < int(rooms.size()); i++) {
        const Room& rm = rooms[size_t(i)];
        if (i == drawbridge || i == door || i == janken || i == exit_room || rm.water) continue;
        std::vector<uint8_t> t(size_t(kRows * kCols), uint8_t(bg));
        int filled = 0;
        for (int y = 1; y <= 10; y++)
            for (int x = 1; x < kCols - 1; x++) {
                int b = rm.b[size_t(y * kCols + x)];
                if ((L == 11 && (b == 0xe4 || b == 0xe5 || b == 0xe6)) || (L == 16 && (b == 0x58 || b == 0x59))) b = bg;
                if (!solid[size_t(b)] && flg[size_t(b)] != 0 && flg[size_t(b)] != 3) b = bg;
                t[size_t(y * kCols + x)] = uint8_t(b);
                filled += solid[size_t(b)] ? 1 : 0;
            }
        if (filled < 6 || filled > 70) continue;
        tmpl.push_back(t);
    }
    if (std::getenv("AK_CASTLE_TRAPS")) fprintf(stderr, "castle %d: %zu rooms of its own to lay out from\n", L, tmpl.size());
    std::vector<std::vector<uint8_t>> vaults;
    for (int i = 0; i < int(rooms.size()) && dnew && bagb >= 0; i++) {
        const Room& rm = rooms[size_t(i)];
        bool wet = false;
        for (uint8_t b : rm.b) wet |= !solid[b] && flg[b] == 1 && b != bg;
        if (i == drawbridge || i == door || i == janken || i == exit_room || wet) continue;
        std::vector<uint8_t> t(size_t(kRows * kCols), uint8_t(bg));
        int bags = 0, filled = 0;
        for (int y = 1; y <= 10; y++)
            for (int x = 1; x < kCols - 1; x++) {
                int b = rm.b[size_t(y * kCols + x)];
                if ((L == 11 && (b == 0xe4 || b == 0xe5)) || (L == 16 && (b == 0x58 || b == 0x59))) b = bg;
                if (!solid[size_t(b)] && flg[size_t(b)] == 1) b = bg;
                bags += b == bagb;
                filled += solid[size_t(b)] ? 1 : 0;
                t[size_t(y * kCols + x)] = uint8_t(b);
            }
        if (bags >= 2 && filled <= 80) vaults.push_back(t);
    }
    if (std::getenv("AK_CASTLE_TRAPS")) fprintf(stderr, "castle %d: %zu treasure rooms of its own\n", L, vaults.size());
    Rng rng{(uint64_t(seed) << 20) ^ 0xca571eull ^ uint64_t(index)};
    int P = 0, R = 0, gr = 0, gc = 0;
    std::vector<std::vector<uint8_t>> cb;
    std::vector<std::vector<uint8_t>> lists;
    int floaters = 0;
    int chk_empty = 0, chk_weed = 0;
    int chk_spike_runs = 0, chk_spike_rooms = 0, chk_way_rooms = 0, chk_frogs = 0;
    int chk_items = 0, chk_walk_short = 0, chk_walk_box = 0;
    bool found = false;
    std::string route;
    int way = 0;
    int tries = 0;
    for (; tries < 60 && !found; tries++) {
        int showers = 0;
        P = L == 16 ? 6 : rng.range(4, 5), R = L == 16 ? 5 : 4;
        const int W = P + 2;
        std::vector<uint8_t> link(size_t(R * W * 4), 0);
        auto L4 = [&](int rr, int cc, int dir) -> uint8_t& { return link[size_t((rr * W + cc) * 4 + dir)]; };
        auto join = [&](int r0, int c0, int r1, int c1) {
            if (c1 == c0 + 1) L4(r0, c0, 1) = L4(r1, c1, 0) = 1;
            if (c1 == c0 - 1) L4(r0, c0, 0) = L4(r1, c1, 1) = 1;
            if (r1 == r0 + 1) L4(r0, c0, 3) = L4(r1, c1, 2) = 1;
            if (r1 == r0 - 1) L4(r0, c0, 2) = L4(r1, c1, 3) = 1;
        };
        std::vector<std::pair<int, int>> path;
        {
            std::vector<std::pair<int, int>> best;
            std::vector<std::vector<std::pair<int, int>>> near;
            std::vector<std::vector<std::pair<int, int>>> cands;
            const size_t lo = L == 16 ? 13 : size_t(std::max(6, P * R / 2)), hi = L == 16 ? 18 : size_t(P * R * 2 / 3);
            for (int walk = 0; walk < 3000; walk++) {
                std::vector<std::pair<int, int>> pth{{1, 2}};
                std::vector<uint8_t> in(size_t(R * W), 0);
                in[size_t(1 * W + 1)] = in[size_t(1 * W + 2)] = 1;
                const int jc = L == 16 ? rng.range(3, P) : -1;
                if (jc > 0) in[size_t(jc)] = 1;
                auto free_round = [&](int r2, int c2) {
                    int k = 0;
                    for (auto [er, ec] : {std::pair{0, 1}, {0, -1}, {1, 0}, {-1, 0}}) {
                        const int r3 = r2 + er, c3 = c2 + ec;
                        k += r3 >= 0 && r3 < R && c3 >= 1 && c3 <= P && !in[size_t(r3 * W + c3)];
                    }
                    return k;
                };
                for (;;) {
                    const auto [rr, cc] = pth.back();
                    std::vector<std::pair<int, int>> nb;
                    int fewest = 9;
                    const bool came_up = pth.size() >= 2 && pth[pth.size() - 2].first == rr + 1;
                    for (auto [dr, dc] : {std::pair{0, 1}, {0, -1}, {1, 0}, {-1, 0}}) {
                        const int r2 = rr + dr, c2 = cc + dc;
                        if (r2 < 0 || r2 >= R || c2 < 1 || c2 > P || in[size_t(r2 * W + c2)] || (dr == -1 && came_up)) continue;
                        fewest = std::min(fewest, free_round(r2, c2));
                    }
                    for (auto [dr, dc] : {std::pair{0, 1}, {0, -1}, {1, 0}, {-1, 0}}) {
                        const int r2 = rr + dr, c2 = cc + dc;
                        if (r2 < 0 || r2 >= R || c2 < 1 || c2 > P || in[size_t(r2 * W + c2)]) continue;
                        if (dr == -1 && came_up) continue;
                        if (free_round(r2, c2) > fewest && rng.range(0, 1)) continue;
                        nb.push_back({r2, c2});
                        if (dr == 0) nb.push_back({r2, c2});
                    }
                    if (nb.empty()) break;
                    const auto nx = nb[size_t(rng.range(0, int(nb.size()) - 1))];
                    in[size_t(nx.first * W + nx.second)] = 1;
                    pth.push_back(nx);
                }
                auto on_path = [&](int r0, int c0) {
                    for (const auto& q : pth)
                        if (q.first == r0 && q.second == c0) return true;
                    return false;
                };
                for (size_t n = lo; dnew && n <= std::min(hi, pth.size()) && cands.size() < 6000; n++) {
                    const auto a = pth[n - 1], b = pth[n - 2];
                    bool ok = a.first == b.first;
                    if (L == 16) {
                        ok = ok && a.second == b.second + 1 && a.first == 1;
                        for (size_t k = 0; k < n && ok; k++) ok = !(pth[k].first == 0 && pth[k].second == a.second);
                    }
                    if (ok) cands.emplace_back(pth.begin(), pth.begin() + long(n));
                }
                if (L == 16)
                    while (pth.size() >= 2 && !(pth.back().first == pth[pth.size() - 2].first && pth.back().second == pth[pth.size() - 2].second + 1 &&
                                                 pth.back().first == 1 && !on_path(0, pth.back().second)))
                        pth.pop_back();
                else
                    while (pth.size() >= 2 && pth.back().first != pth[pth.size() - 2].first) pth.pop_back();
                if (pth.size() + 2 >= best.size() && std::find(near.begin(), near.end(), pth) == near.end()) near.push_back(pth);
                if (pth.size() > best.size()) best = pth;
            }
            std::vector<std::vector<std::pair<int, int>>> pick;
            for (const auto& q : near)
                if (q.size() + 2 >= best.size()) pick.push_back(q);
            path = pick.empty() ? best : pick[size_t(rng.range(0, int(pick.size()) - 1))];
            if (dnew && !cands.empty()) {
                auto ups = [](const std::vector<std::pair<int, int>>& q) {
                    int v = 0;
                    for (size_t k = 1; k < q.size(); k++) v += q[k].first != q[k - 1].first;
                    return v;
                };
                std::vector<size_t> good;
                for (int slack = 0; slack < 8 && good.empty(); slack++)
                    for (size_t k = 0; k < cands.size(); k++)
                        if (std::abs(ups(cands[k]) - int(0.4 * double(cands[k].size() - 1) + 0.5)) <= slack) good.push_back(k);
                auto offs = [&](const std::vector<std::pair<int, int>>& q) {
                    auto in_q = [&](int r0, int c0) {
                        for (const auto& e : q)
                            if (e.first == r0 && e.second == c0) return true;
                        return (r0 == 1 && c0 == 1) || (L == 16 && r0 == 0 && c0 == q.back().second);
                    };
                    std::vector<int> fr;
                    for (size_t i = 1; i + 1 < q.size(); i++) {
                        const int r0 = q[i].first, c0 = q[i].second;
                        const bool u = q[i - 1].first == r0 - 1 || q[i + 1].first == r0 - 1, dd = q[i - 1].first == r0 + 1 || q[i + 1].first == r0 + 1;
                        if (u == dd || (dd && q[i + 1].first != r0 + 1)) continue;
                        for (int sd : {-1, 1}) {
                            const int c1 = c0 + sd;
                            if (c1 >= 1 && c1 <= P && !in_q(r0, c1) && std::find(fr.begin(), fr.end(), r0 * W + c1) == fr.end()) fr.push_back(r0 * W + c1);
                        }
                    }
                    return std::min(int(fr.size()), L == 16 ? 4 : 3);
                };
                int best_offs = 0;
                for (size_t k : good) best_offs = std::max(best_offs, offs(cands[k]));
                std::vector<size_t> good2;
                for (size_t k : good)
                    if (offs(cands[k]) >= best_offs) good2.push_back(k);
                good = good2;
                path = cands[good[size_t(rng.range(0, int(good.size()) - 1))]];
            }
            if (std::getenv("AK_CASTLE_PATH")) fprintf(stderr, "castle walks: %zu near the longest (%zu)\n", pick.size(), best.size());
            if (L == 16 && std::getenv("AK_FINALE_SHORT")) path = {{1, 2}};
        }
        if (path.size() < 4 && !(L == 16 && std::getenv("AK_FINALE_SHORT"))) continue;
        join(1, 1, 1, 2);
        for (size_t i = 0; i + 1 < path.size(); i++) join(path[i].first, path[i].second, path[i + 1].first, path[i + 1].second);
        gr = path.back().first, gc = path.back().second;
        if (std::getenv("AK_CASTLE_PATH")) { fprintf(stderr, "castle path seed %u:", seed); for (auto& q : path) fprintf(stderr, " %d,%d", q.first, q.second); fprintf(stderr, "\n"); }
        way = int(path.size()) + 1;
        std::vector<int> pidx(size_t(R * W), -1);
        std::vector<uint8_t> sidek(size_t(R * W), 0);
        std::vector<std::pair<int, int>> sides;
        std::vector<int> side_of(size_t(R * W), -1);
        std::vector<uint8_t> narrow(size_t(R * W), 0);
        if (dnew) {
            for (size_t i = 0; i < path.size(); i++) pidx[size_t(path[i].first * W + path[i].second)] = int(i);
            std::vector<uint8_t> used(size_t(R * W), 0);
            for (const auto& q : path) used[size_t(q.first * W + q.second)] = 1;
            used[size_t(1 * W + 1)] = 1;
            if (L == 16 && gr >= 1) used[size_t((gr - 1) * W + gc)] = 1;
            std::vector<std::pair<int, int>> from;
            for (size_t i = 1; i + 1 < path.size(); i++) {
                const int r0 = path[i].first, c0 = path[i].second;
                if (L4(r0, c0, 2) == L4(r0, c0, 3) || (L4(r0, c0, 3) && path[i + 1].first != r0 + 1)) continue;
                for (int sd : {-1, 1})
                    if (c0 + sd >= 1 && c0 + sd <= P && !L4(r0, c0, sd < 0 ? 0 : 1)) from.push_back({int(i), sd});
            }
            for (int i = int(from.size()) - 1; i > 0; i--) std::swap(from[size_t(i)], from[size_t(rng.range(0, i))]);
            const int want = L == 16 ? 4 : 3;
            for (const auto& [i, sd] : from) {
                if (int(sides.size()) >= want) break;
                const int r0 = path[size_t(i)].first, c0 = path[size_t(i)].second, c1 = c0 + sd;
                if (used[size_t(r0 * W + c1)]) continue;
                join(r0, c0, r0, c1);
                if (L4(r0, c0, 3)) narrow[size_t(r0 * W + c0)] = 1;
                used[size_t(r0 * W + c1)] = 1, sidek[size_t(r0 * W + c1)] = 1, side_of[size_t(r0 * W + c1)] = i;
                sides.push_back({r0, c1});
                const int c2 = c1 + sd;
                if (c2 >= 1 && c2 <= P && !used[size_t(r0 * W + c2)] && rng.range(0, 2) == 0) {
                    join(r0, c1, r0, c2);
                    used[size_t(r0 * W + c2)] = 1, sidek[size_t(r0 * W + c1)] = 2, sidek[size_t(r0 * W + c2)] = 1, side_of[size_t(r0 * W + c2)] = i;
                    sides.push_back({r0, c2});
                }
            }
        }
        std::vector<int8_t> turn(size_t(R * W), -1);
        for (size_t i = 0; i + 2 < path.size(); i++)
            if (path[i + 1].first == path[i].first - 1) turn[size_t(path[i].first * W + path[i].second)] = path[i + 2].second > path[i + 1].second ? 1 : 0;
        cb.assign(size_t(R * W), std::vector<uint8_t>(size_t(kRows * kCols), uint8_t(wall)));
        lists.assign(size_t(R * W), std::vector<uint8_t>{0});
        floaters = 0;
        int dropped_n = 0;
        int spike_traps = 0;
        std::array<int, 256> placed_k{};
        int placed_all = 0;
        (void)dropped_n;
        (void)spike_traps;
        std::vector<uint8_t> used_trap(rooms.size(), 0), used_tmpl(tmpl.size(), 0), used_vault(vaults.size(), 0);
        std::array<int, 32> kind_n{};
        int last_kind = -1;
        std::vector<uint8_t> shower_at(size_t(R * W), 0);
        std::vector<uint8_t> no_stand(size_t(R * W), 0);
        for (int rr = 0; rr < R; rr++)
            for (int cc = 1; cc <= P; cc++) {
                std::vector<uint8_t>& m = cb[size_t(rr * W + cc)];
                auto B = [&](int y, int x) -> uint8_t& { return m[size_t(y * kCols + x)]; };
                for (int y = 1; y <= 10; y++)
                    for (int x = 1; x < kCols - 1; x++) B(y, x) = uint8_t(bg);
                const bool l = L4(rr, cc, 0) || (rr == 1 && cc == 1), rt = L4(rr, cc, 1), up = L4(rr, cc, 2), dn = L4(rr, cc, 3);
                if (l) for (int y = (rr == 1 && cc == 1) ? 6 : 8; y <= 10; y++) B(y, 0) = uint8_t(bg);
                if (rt) for (int y = 8; y <= 10; y++) B(y, kCols - 1) = uint8_t(bg);
                const int tn = turn[size_t(rr * W + cc)];
                const bool flip = !(rr == 1 && cc == 1) && (tn >= 0 ? tn == 1 : ((unsigned(rr * 7 + cc * 3) + unsigned(seed)) & 1u) != 0);
                auto X = [&](int x) { return flip ? kCols - 1 - x : x; };
                if (dn)
                    for (int x = 3; x <= 12; x++)
                        if (!narrow[size_t(rr * W + cc)] || (x >= 6 && x <= 9)) B(11, X(x)) = uint8_t(bg);
                if (up) {
                    for (int x = 3; x <= 12; x++) B(0, X(x)) = uint8_t(bg);
                    static const int kLedge[5][3] = {{10, 2, 3}, {8, 4, 6}, {6, 8, 10}, {4, 12, 14}, {2, 3, 9}};
                    if (tn >= 0) {
                        for (const auto& lg : kLedge)
                            for (int x = lg[1]; x <= lg[2]; x++) B(lg[0], X(x)) = uint8_t(wall);
                        if (std::getenv("AK_CASTLE_TRAPS")) fprintf(stderr, "castle room %d,%d: stair\n", rr, cc);
                    }
                }
                const bool goal = rr == gr && cc == gc, door_room = rr == 1 && cc == 1;
                const int pi = pidx[size_t(rr * W + cc)], sk = sidek[size_t(rr * W + cc)];
                const double tt = pi >= 0 ? double(pi) / std::max(1, int(path.size()) - 1)
                                          : side_of[size_t(rr * W + cc)] >= 0 ? double(side_of[size_t(rr * W + cc)]) / std::max(1, int(path.size()) - 1) : 0.0;
                const bool off_way = dnew && pi < 0 && sk == 0 && !door_room;
                const bool set_piece = dnew && pi >= 1 && pi == int(path.size()) - 2;
                auto room_back_ok = [&](int from_c) {
                    auto sol = [&](int y, int x) { return y >= 0 && y < kRows && x >= 0 && x < kCols && solid[size_t(m[size_t(y * kCols + x)])]; };
                    auto block = [&](int y, int x) { return sol(y, x) && !(flg[size_t(m[size_t(y * kCols + x)])] & 2); };
                    auto bad = [&](int y, int x) {
                        if (y < 0 || x < 0 || x >= kCols || block(y, x)) return true;
                        const int b = y < kRows ? m[size_t(y * kCols + x)] : -1;
                        return b >= 0 && b != ladder_b && !sol(y, x) && flg[size_t(b)] == 3;
                    };
                    auto stand = [&](int y, int x) { return y >= 2 && y < kRows && x >= 0 && x < kCols && sol(y, x) && !bad(y - 1, x) && !bad(y - 2, x); };
                    auto reach = [&](int from) {
                        std::vector<uint8_t> seen(size_t(kRows * kCols), 0);
                        std::vector<int> q;
                        if (stand(from / kCols, from % kCols)) seen[size_t(from)] = 1, q.push_back(from);
                        for (size_t i = 0; i < q.size(); i++) {
                            const int r0 = q[i] / kCols, c0 = q[i] % kCols;
                            auto add = [&](int y, int x) {
                                if (stand(y, x) && !seen[size_t(y * kCols + x)]) seen[size_t(y * kCols + x)] = 1, q.push_back(y * kCols + x);
                            };
                            for (int sd : {-1, 1}) {
                                const int c1 = c0 + sd;
                                if (c1 >= 0 && c1 < kCols && !bad(r0 - 1, c1) && !bad(r0 - 2, c1)) {
                                    if (stand(r0, c1)) add(r0, c1);
                                    else if (!sol(r0, c1)) {
                                        int f = r0;
                                        while (f < kRows && !sol(f, c1) && !bad(f, c1)) f++;
                                        if (f < kRows && sol(f, c1)) add(f, c1);
                                    }
                                }
                                int run = 0;
                                for (int x = c0; x > 0 && x < kCols - 1 && stand(r0, x); x -= sd) run++;
                                const int most = run >= 3 ? 5 : run == 2 ? 4 : 3;
                                for (int dx = 1; dx <= most; dx++) {
                                    const int c2 = c0 + sd * dx;
                                    if (c2 < 0 || c2 >= kCols) break;
                                    for (int r2 = r0 - 3; r2 <= r0 + 4; r2++) {
                                        if (!stand(r2, c2) || (r2 < r0 && dx > 3) || (dx == 1 && r2 == r0)) continue;
                                        const int top = std::min(r0, r2) - 3;
                                        bool ok = true;
                                        for (int k = r0 - 3; k >= top && ok; k--) ok = !bad(k, c0);
                                        for (int x = c0; x != c2 + sd && ok; x += sd)
                                            for (int y = top; y <= top + 1 && ok; y++) ok = !bad(y, x);
                                        if (ok) add(r2, c2);
                                    }
                                }
                            }
                        }
                        return q;
                    };
                    const int home = (kRows - 1) * kCols + from_c;
                    const std::vector<int> all = reach(home);
                    if (all.empty()) return false;
                    for (int i : all) {
                        const std::vector<int> back = reach(i);
                        if (std::find(back.begin(), back.end(), home) == back.end()) return false;
                    }
                    return true;
                };
                (void)room_back_ok;
                if (off_way) {
                    m.assign(size_t(kRows * kCols), uint8_t(wall));
                    continue;
                }
                if (!goal && !door_room) {
                    for (int n = rng.range(1, 3); n > 0 && !decos.empty(); n--) {
                        const Deco& dc = decos[size_t(rng.range(0, int(decos.size()) - 1))];
                        const int y0 = dc.anchor == 1 ? 1 : dc.anchor == 2 ? 11 - dc.h : rng.range(2, 6 - dc.h + 1), x0 = rng.range(2, kCols - 3 - dc.w);
                        bool ok = true;
                        for (int y = y0 - 1; y <= y0 + dc.h && ok; y++)
                            for (int x = x0 - 1; x <= x0 + dc.w && ok; x++) {
                                const bool held = (dc.anchor == 1 && y == y0 - 1) || (dc.anchor == 2 && y == y0 + dc.h);
                                ok = held ? (x < x0 || x >= x0 + dc.w || solid[size_t(B(y, x))]) : B(y, x) == bg;
                            }
                        if (ok)
                            for (int y = 0; y < dc.h; y++)
                                for (int x = 0; x < dc.w; x++) B(y0 + y, x0 + x) = uint8_t(dc.b[size_t(y * dc.w + x)]);
                    }
                    bool shower_here = false;
                    if (L == 16 && !up && !dn && (l || rt) && showers < (dnew ? 2 : 3) &&
                        (dnew ? l && rt && pi >= 0 && (set_piece ? rng.range(0, 1) == 0 : rng.range(0, 4) == 0) : rng.range(0, 3) == 0)) {
                        shower_here = true;
                        for (int x = 1; x <= 11 && shower_here; x++) shower_here = B(1, x) == bg && solid[size_t(B(0, x))];
                    }
                    if (shower_here) shower_at[size_t(rr * W + cc)] = 1;
                    const bool flood = false;
                    if (flood) {
                        for (int y = 6; y <= 10; y++)
                            for (int x = 0; x < kCols; x++)
                                if (B(y, x) == bg) B(y, x) = uint8_t(y == 6 ? water_top : water_b);
                    }
                    if (dn && !up && !shower_here) {
                        if (rng.range(0, 2)) {
                            const int x0 = rng.range(5, 7);
                            for (int x = x0; x < x0 + 4; x++) B(7, x) = uint8_t(wall);
                            B(6, x0 + rng.range(1, 2)) = 2;
                        }
                        if (rng.range(0, 1)) {
                            const bool lw = rng.range(0, 1) != 0;
                            for (int x = 1; x <= 3; x++) B(5, lw ? x : kCols - 1 - x) = uint8_t(wall);
                            B(4, lw ? 2 : kCols - 3) = 3;
                        }
                    }
                    int real_here = -1;
                    int kind_of = -1;
                    if (!up && !dn && !flood && !shower_here) {
                        const int blk = brk >= 0 && rng.range(0, 1) ? brk : wall;
                        auto bar = [&](int row, int x0, int x1, int b) {
                            for (int x = x0; x <= x1; x++)
                                if (B(row, x) == bg) B(row, x) = uint8_t(b);
                        };
                        auto crossable = [&]() {
                            std::vector<uint8_t> so(size_t(kRows * kCols)), de(size_t(kRows * kCols));
                            for (int i = 0; i < kRows * kCols; i++) {
                                const int b = m[size_t(i)];
                                so[size_t(i)] = solid[size_t(b)] && !(flg[size_t(b)] & 2), de[size_t(i)] = flg[size_t(b)] == 3;
                            }
                            auto across = [&](int from, int to_c) {
                                const Flow f = flow(so, de, kRows, kCols, (kRows - 1) * kCols + from);
                                for (int y = 1; y < kRows; y++)
                                    for (int x : {to_c, to_c + (to_c < kCols / 2 ? 1 : -1)})
                                        if (f.seen[size_t(y * kCols + x)]) return true;
                                return false;
                            };
                            return across(1, kCols - 2) && across(kCols - 2, 1);
                        };
                        int up_most = 3;
                        bool bricks_hard = false;
                        auto walkable = [&]() {
                            if (std::getenv("AK_TRAP_WALK_OLD")) return true;
                            for (int i = 0; i < kRows * kCols && L == 16; i++)
                                if (!solid[size_t(m[size_t(i)])] && (flg[size_t(m[size_t(i)])] == 1 || flg[size_t(m[size_t(i)])] == 2)) return true;
                            auto sol = [&](int y, int x) { return y >= 0 && y < kRows && x >= 0 && x < kCols && solid[size_t(m[size_t(y * kCols + x)])]; };
                            auto block = [&](int y, int x) { return sol(y, x) && (bricks_hard || !(flg[size_t(m[size_t(y * kCols + x)])] & 2)); };
                            const int ladder_b = L == 11 ? 0xe2 : 0x52;
                            auto bad = [&](int y, int x) {
                                if (y < 0 || x < 0 || x >= kCols || block(y, x)) return true;
                                const int b = y < kRows ? m[size_t(y * kCols + x)] : -1;
                                return b >= 0 && b != ladder_b && !sol(y, x) && flg[size_t(b)] == 3;
                            };
                            auto stand = [&](int y, int x) { return y >= 2 && y < kRows && x >= 0 && x < kCols && sol(y, x) && !bad(y - 1, x) && !bad(y - 2, x); };
                            auto go = [&](int from_c, int to_c) {
                                std::vector<uint8_t> seen(size_t(kRows * kCols), 0);
                                std::vector<int> q;
                                if (stand(kRows - 1, from_c)) seen[size_t((kRows - 1) * kCols + from_c)] = 1, q.push_back((kRows - 1) * kCols + from_c);
                                for (size_t i = 0; i < q.size(); i++) {
                                    const int r0 = q[i] / kCols, c0 = q[i] % kCols;
                                    if (c0 == to_c && r0 == kRows - 1) return true;
                                    auto add = [&](int y, int x) {
                                        if (stand(y, x) && !seen[size_t(y * kCols + x)]) seen[size_t(y * kCols + x)] = 1, q.push_back(y * kCols + x);
                                    };
                                    for (int s : {-1, 1}) {
                                        const int c1 = c0 + s;
                                        if (c1 >= 0 && c1 < kCols && !bad(r0 - 1, c1) && !bad(r0 - 2, c1)) {
                                            if (stand(r0, c1)) add(r0, c1);
                                            else if (!sol(r0, c1)) {
                                                int f = r0;
                                                while (f < kRows && !sol(f, c1) && !bad(f, c1)) f++;
                                                if (f < kRows && sol(f, c1)) add(f, c1);
                                            }
                                        }
                                        int run = 0;
                                        for (int x = c0; x > 0 && x < kCols - 1 && stand(r0, x); x -= s) run++;
                                        const int most = run >= 3 ? 5 : run == 2 ? 4 : 3;
                                        for (int dx = 1; dx <= most; dx++) {
                                            const int c2 = c0 + s * dx;
                                            if (c2 < 0 || c2 >= kCols) break;
                                            for (int r2 = r0 - up_most; r2 <= r0 + 4; r2++) {
                                                if (!stand(r2, c2) || (r2 < r0 && dx > 3) || (dx == 1 && r2 == r0)) continue;
                                                const int top = std::min(r0, r2) - 3;
                                                bool ok = true;
                                                for (int k = r0 - 3; k >= top && ok; k--) ok = !bad(k, c0);
                                                for (int x = c0; x != c2 + s && ok; x += s)
                                                    for (int y = top; y <= top + 1 && ok; y++) ok = !bad(y, x);
                                                if (ok) add(r2, c2);
                                            }
                                        }
                                    }
                                }
                                return false;
                            };
                            int dir = 0;
                            for (size_t i = 0; i < path.size(); i++)
                                if (path[i].first == rr && path[i].second == cc) {
                                    const int pc = i ? path[i - 1].second : 1;
                                    dir = pc < cc ? 1 : pc > cc ? -1 : 0;
                                }
                            const bool lr = dir < 0 || go(1, kCols - 2), rl = dir > 0 || go(kCols - 2, 1);
                            if (std::getenv("AK_TRAP_WALK_DEBUG")) fprintf(stderr, "trap walk: room %d,%d (way %+d) left to right %d, right to left %d\n", rr, cc, dir, int(lr), int(rl));
                            return lr && rl;
                        };
                        const std::vector<uint8_t> before = m;
                        auto pick_kind = [&]() {
                            std::vector<std::pair<int, int>> w;
                            const bool late = tt >= 0.4;
                            auto add = [&](int k, int wt) {
                                if (wt > 0 && k != last_kind && kind_n[size_t(k)] < (k == 4 ? 3 : 2)) w.push_back({k, wt});
                            };
                            bool tm = false;
                            for (uint8_t u : used_tmpl) tm |= !u;
                            add(4, tm ? 4 : 0);
                            add(8, late ? 1 : 3), add(11, late ? 1 : 2), add(16, late ? 1 : 2), add(12, late ? 1 : 2);
                            add(18, L == 16 ? 3 : 2), add(19, 2), add(21, late ? 2 : 1);
                            add(9, late ? 2 : 1), add(15, late ? 3 : 0), add(20, late ? 3 : 1), add(17, late ? 3 : 1);
                            add(13, L == 11 && late ? 3 : 0), add(10, 1);
                            int sum = 0;
                            for (auto& [k, wt] : w) sum += wt;
                            if (!sum) return rng.range(8, 16);
                            int x = rng.range(0, sum - 1);
                            for (auto& [k, wt] : w)
                                if ((x -= wt) < 0) return k;
                            return 8;
                        };
                        kind_of = dnew ? (off_way ? (tmpl.empty() ? 2 : 4) : pick_kind()) : rng.range(2, 16);
                        bool laid = false;
                        std::vector<int> tr = traps;
                        for (int i = int(tr.size()) - 1; i > 0; i--) std::swap(tr[size_t(i)], tr[size_t(rng.range(0, i))]);
                        if (dnew) {
                            std::vector<int> fresh;
                            for (int ti : tr)
                                if (!used_trap[size_t(ti)]) fresh.push_back(ti);
                            tr = fresh;
                            if (sk || off_way || (!set_piece && rng.range(0, 99) >= 15 + int(50 * tt))) tr.clear();
                        } else if (tr.empty() || rng.range(0, 99) >= 80) tr.clear();
                        if (dnew && sk == 1) {
                            const int from_c = l ? 1 : kCols - 2;
                            std::vector<int> order;
                            for (int i = 0; i < int(vaults.size()); i++)
                                if (!used_vault[size_t(i)]) order.push_back(i);
                            for (int i = int(order.size()) - 1; i > 0; i--) std::swap(order[size_t(i)], order[size_t(rng.range(0, i))]);
                            if (order.size() > 3) order.resize(3);
                            if (rng.range(0, 2) == 0) order.clear();
                            for (int vi : order) {
                                if (laid) break;
                                for (int mir = 0; mir < 2 && !laid; mir++) {
                                    const std::vector<uint8_t>& t = vaults[size_t(vi)];
                                    for (int y = 1; y <= 10; y++)
                                        for (int x = 1; x < kCols - 1; x++) B(y, x) = t[size_t(y * kCols + (mir ? kCols - 1 - x : x))];
                                    for (int y = 7; y <= 10; y++)
                                        for (int x : {from_c, from_c + (l ? 1 : -1)}) B(y, x) = uint8_t(bg);
                                    if (room_back_ok(from_c)) laid = true, used_vault[size_t(vi)] = 1;
                                    else m = before;
                                }
                            }
                            if (!laid) {
                                for (int y = 1; y <= 10; y++)
                                    for (int x = 1; x < kCols - 1; x++) B(y, x) = uint8_t(bg);
                                const int vb = brk >= 0 ? brk : wall;
                                auto XX = [&](int x) { return l ? x : kCols - 1 - x; };
                                for (int y = 6; y <= 10; y++)
                                    for (int x = 10; x <= 13; x++) B(y, XX(x)) = uint8_t(vb);
                                for (int y = 8; y <= 10; y++)
                                    for (int x = 11; x <= 12; x++) B(y, XX(x)) = uint8_t(bagb >= 0 ? bagb : bg);
                                B(5, XX(11)) = 3, B(5, XX(12)) = 2;
                                if (rng.range(0, 1)) B(10, XX(7)) = uint8_t(wall), B(10, XX(8)) = uint8_t(wall), B(9, XX(8)) = uint8_t(wall);
                                if (spike >= 0 && tt > 0.4 && rng.range(0, 1)) B(10, XX(5)) = uint8_t(spike);
                                if (!room_back_ok(from_c)) B(10, XX(5)) = uint8_t(bg);
                                laid = true;
                            }
                            kind_of = 30;
                            tr.clear();
                        }
                        for (const int ti : tr) {
                            if (laid) break;
                            const Room& rm = rooms[size_t(ti)];
                            for (int y = 1; y <= 10; y++)
                                for (int x = 1; x < kCols - 1; x++) B(y, x) = rm.b[size_t(y * kCols + x)];
                            for (int y = 8; y <= 10 && dnew; y++)
                                for (int x : {1, 2, kCols - 3, kCols - 2})
                                    if (solid[size_t(B(y, x))] && (flg[size_t(B(y, x))] == 6 || flg[size_t(B(y, x))] == 7)) B(y, x) = uint8_t(bg);
                            bool cleared = false;
                            if (dnew) up_most = 2, bricks_hard = true;
                            if (!crossable() || !walkable()) {
                                for (int y = 7; y <= 10; y++)
                                    for (int x : {1, 2, kCols - 3, kCols - 2}) B(y, x) = uint8_t(bg);
                                cleared = true;
                            }
                            bool walks = crossable() && walkable();
                            up_most = 3, bricks_hard = false;
                            static const bool crusher_cross_old = std::getenv("AK_CRUSHER_CROSS_OLD") != nullptr;
                            if (walks && !crusher_cross_old && !up && !dn) {
                                const std::vector<uint8_t> cv = raw_list(r, r.off(2, r.w(r.off(2, uint16_t(et + 2 * rm.list)))));
                                const size_t cq = plain_at(cv);
                                for (int e = 0; cq < cv.size() && e < cv[cq] && cq + 4 + 4 * size_t(e) < cv.size() + 1; e++)
                                    if (cv[cq + 1 + 4 * size_t(e)] == 0x12 || cv[cq + 1 + 4 * size_t(e)] == 0x13) walks = false;
                            }
                            if (walks) {
                                laid = true, kind_of = 4, real_here = ti;
                                used_trap[size_t(ti)] = 1;
                                const std::vector<uint8_t> v = raw_list(r, r.off(2, r.w(r.off(2, uint16_t(et + 2 * rm.list)))));
                                const size_t q = plain_at(v);
                                std::vector<uint8_t>& lv = lists[size_t(rr * W + cc)];
                                for (int e = 0; q < v.size() && e < v[q] && q + 4 + 4 * size_t(e) < v.size() + 1; e++) {
                                    const uint8_t* p = &v[q + 1 + 4 * size_t(e)];
                                    if (p[0] == 0x51) continue;
                                    if (cleared && (p[0] == 0x16 || p[0] == 0x17) && (p[2] / 16 <= 3 || p[2] / 16 >= kCols - 4)) continue;
                                    if (p[0] >= 0x11 && p[0] <= 0x17 && p[0] != 0x15 && std::getenv("AK_TRAPS_STILL")) continue;
                                    lv[0]++, lv.insert(lv.end(), p, p + 4);
                                }
                                if (std::getenv("AK_CASTLE_TRAPS")) fprintf(stderr, "castle room %d,%d: the game's trap room %d\n", rr, cc, ti);
                            } else {
                                if (std::getenv("AK_CASTLE_TRAPS")) fprintf(stderr, "castle room %d,%d: the game's trap room %d not crossable\n", rr, cc, ti);
                                m = before;
                            }
                        }
                        for (int att = 0; att < (dnew && !off_way ? 4 : 1) && !laid; att++) {
                            if (att) kind_of = pick_kind();
                            if (kind_of < 4) continue;
                            switch (kind_of) {
                            case 4: case 5: case 6: case 7:
                                if (!tmpl.empty()) {
                                    int ti = rng.range(0, int(tmpl.size()) - 1);
                                    if (dnew && !off_way) {
                                        std::vector<int> fr;
                                        for (int i = 0; i < int(tmpl.size()); i++)
                                            if (!used_tmpl[size_t(i)]) fr.push_back(i);
                                        if (fr.empty()) break;
                                        ti = fr[size_t(rng.range(0, int(fr.size()) - 1))];
                                        used_tmpl[size_t(ti)] = 1;
                                    }
                                    const std::vector<uint8_t>& t = tmpl[size_t(ti)];
                                    const bool mir = rng.range(0, 1) != 0;
                                    for (int y = 1; y <= 10; y++)
                                        for (int x = 1; x < kCols - 1; x++) B(y, x) = t[size_t(y * kCols + (mir ? kCols - 1 - x : x))];
                                    for (int y = 7; y <= 10; y++)
                                        for (int x : {1, 2, kCols - 3, kCols - 2}) B(y, x) = uint8_t(bg);
                                    laid = true;
                                }
                                break;
                            case 8: {
                                int tall = -1, th = 0;
                                for (int x = 4; x <= 11; x += rng.range(2, 3)) {
                                    const int hh = rng.range(1, 2);
                                    for (int y = 10; y > 10 - hh; y--) B(y, x) = uint8_t(wall);
                                    if (hh > th) th = hh, tall = x;
                                }
                                if (tall >= 0 && B(10 - th - 3, tall) == bg) B(10 - th - 3, tall) = 2;
                                laid = true;
                                break;
                            }
                            case 9: {
                                if (spike < 0) break;
                                const int p0 = rng.range(6, 7), pw = rng.range(2, 3);
                                for (int x = 4; x <= 11; x++) {
                                    const bool pit = x >= p0 && x < p0 + pw;
                                    B(10, x) = uint8_t(pit ? spike : wall);
                                    B(9, x) = uint8_t(pit ? bg : wall);
                                }
                                B(5, rng.range(5, 10)) = 2;
                                laid = true;
                                break;
                            }
                            case 10: {
                                if (brk < 0) break;
                                const int x0 = rng.range(6, 8);
                                for (int y = 1; y <= 10; y++) B(y, x0) = uint8_t(brk);
                                bar(6, 2, 4, wall), bar(6, 11, 13, wall);
                                B(5, 3) = 3, B(5, 12) = 2;
                                laid = true;
                                break;
                            }
                            case 11: {
                                for (int k = 0; k < 4; k++) bar(10 - k, 3 + k, 12 - k, k ? blk : wall);
                                B(4, rng.range(7, 8)) = 2;
                                laid = true;
                                break;
                            }
                            case 13: {
                                if (L != 11 || spike < 0) break;
                                for (int x = 1; x < kCols - 1; x++)
                                    if (x >= 4 && x <= 11) B(10, x) = uint8_t(spike);
                                for (int x = 3; x <= 12; x += 3) bar(8, x, x + 1 < kCols - 1 ? x + 1 : x, wall);
                                laid = true;
                                break;
                            }
                            case 14: {
                                if (brk < 0) break;
                                const int x0 = rng.range(5, 7);
                                for (int y = 6; y <= 10; y++)
                                    for (int x = x0; x < x0 + 4; x++) B(y, x) = uint8_t(brk);
                                B(8, x0 + 1) = 2, B(8, x0 + 2) = 3, B(9, x0 + 1) = 3, B(9, x0 + 2) = 2;
                                bar(5, x0, x0 + 3, wall);
                                laid = true;
                                break;
                            }
                            case 15: {
                                if (spike < 0) break;
                                for (int x = 3; x <= 12; x++) B(10, x) = uint8_t(spike);
                                for (int x : {5, 6, 9, 10}) B(10, x) = uint8_t(wall), B(9, x) = uint8_t(wall);
                                B(6, 8) = 2;
                                laid = true;
                                break;
                            }
                            case 16: {
                                const bool lw = rng.range(0, 1) != 0;
                                auto XX = [&](int x) { return lw ? x : kCols - 1 - x; };
                                for (int x = 3; x <= 11; x++) B(6, XX(x)) = uint8_t(x == 7 && brk >= 0 ? brk : wall);
                                for (int x = 4; x <= 10; x += 3) B(5, XX(x)) = uint8_t(x == 7 ? 2 : 3);
                                bar(8, XX(12) < XX(13) ? XX(12) : XX(13), XX(12) < XX(13) ? XX(13) : XX(12), wall);
                                laid = true;
                                break;
                            }
                            case 17: {
                                const bool pool = L == 16 && !solid[0x55] && flg[0x55] == 3 && flg[0x56] == 3 && flg[0x57] == 3;
                                if (!pool && spike < 0) break;
                                for (int x = 3; x <= 12; x++) B(9, x) = B(10, x) = uint8_t(wall);
                                int pits = 0;
                                for (int x = rng.range(4, 5); x <= 10 && pits < 3;) {
                                    const int w = std::min(rng.range(2, 3), 12 - x);
                                    if (w < 2) break;
                                    for (int k = x; k < x + w; k++) {
                                        if (pool) B(9, k) = 0x55, B(10, k) = 0x56, B(11, k) = 0x57;
                                        else B(9, k) = uint8_t(bg), B(10, k) = uint8_t(spike);
                                    }
                                    if (bagb >= 0 && rng.range(0, 2) == 0) B(6, x + w / 2) = uint8_t(bagb);
                                    x += w + rng.range(1, 2), pits++;
                                }
                                laid = pits > 0;
                                break;
                            }
                            case 18: {
                                int h = 0;
                                for (int x = 3; x <= 12; x++) {
                                    h = std::clamp(h + rng.range(-1, 1), 0, 2);
                                    for (int y = 10; y > 10 - h; y--) B(y, x) = uint8_t(wall);
                                }
                                for (int x = 2; x <= 13; x++) {
                                    const int ch = rng.range(0, 4) < 2 ? 0 : rng.range(1, 3);
                                    for (int y = 1; y <= ch; y++) B(y, x) = uint8_t(wall);
                                }
                                for (int k = rng.range(1, 2), t2 = 0; k > 0 && t2 < 10 && bagb >= 0; t2++) {
                                    const int x = rng.range(4, 11), y = rng.range(5, 6);
                                    if (B(y, x) == bg && B(y - 1, x) == bg) B(y, x) = uint8_t(bagb), k--;
                                }
                                laid = true;
                                break;
                            }
                            case 19: {
                                const bool lw = rng.range(0, 1) != 0;
                                auto XX = [&](int x) { return lw ? x : kCols - 1 - x; };
                                for (int x = 1; x <= 5; x++) B(6, XX(x)) = uint8_t(wall);
                                if (L == 11) {
                                    B(6, XX(6)) = 0xe3;
                                    for (int y = 7; y <= 10; y++) B(y, XX(6)) = uint8_t(ladder_b);
                                } else
                                    for (int y = 6; y <= 10; y++) B(y, XX(6)) = uint8_t(ladder_b);
                                if (bagb >= 0) B(5, XX(2)) = uint8_t(bagb), B(5, XX(4)) = uint8_t(bagb);
                                B(5, XX(3)) = 3;
                                laid = true;
                                break;
                            }
                            case 20: {
                                if (spike < 0) break;
                                for (int x = 3; x <= 12; x++) B(10, x) = uint8_t(spike);
                                int best_top = 11, best_x = -1;
                                for (int x = 3 + rng.range(1, 2); x + 1 <= 12;) {
                                    const int top = rng.range(8, 9);
                                    for (int k = x; k <= x + 1; k++)
                                        for (int y = top; y <= 10; y++) B(y, k) = uint8_t(wall);
                                    if (top < best_top) best_top = top, best_x = x;
                                    x += 2 + rng.range(1, 2);
                                }
                                if (best_x >= 0 && bagb >= 0) B(best_top - 4, best_x) = uint8_t(bagb);
                                laid = true;
                                break;
                            }
                            case 21: {
                                if (cspike < 0) break;
                                for (int x = 2; x <= 13; x++)
                                    if (solid[size_t(B(0, x))]) B(1, x) = uint8_t(cspike);
                                const int x0 = rng.range(5, 7);
                                for (int x = x0; x < x0 + 4; x++) B(8, x) = uint8_t(brk >= 0 ? brk : wall);
                                B(7, x0 + rng.range(1, 2)) = 2;
                                if (bagb >= 0) B(10, x0 + 1) = uint8_t(bagb), B(10, x0 + 2) = uint8_t(bagb);
                                laid = true;
                                break;
                            }
                            default: {
                                const bool lw = rng.range(0, 1) != 0;
                                auto XX = [&](int x) { return lw ? x : kCols - 1 - x; };
                                for (int x = 1; x <= 6; x++) B(5, XX(x)) = uint8_t(wall);
                                for (int x = 2; x <= 5; x++) B(4, XX(x)) = uint8_t(x == 4 ? 2 : 3);
                                bar(8, XX(9) < XX(10) ? XX(9) : XX(10), XX(9) < XX(10) ? XX(10) : XX(9), wall);
                                laid = true;
                                break;
                            }
                            }
                            if (dnew && kind_of == 4) up_most = 2, bricks_hard = true;
                            if (laid && (!crossable() || (dnew && !walkable()))) m = before, laid = false;
                            up_most = 3, bricks_hard = false;
                            if (laid && dnew) kind_n[size_t(kind_of)]++, last_kind = kind_of;
                            if (laid && dnew && std::getenv("AK_CASTLE_TRAPS")) fprintf(stderr, "castle room %d,%d: layout %d\n", rr, cc, kind_of);
                        }
                        if (!laid) switch (rng.range(0, 3)) {
                        case 0:
                            bar(8, 3, 5, blk), bar(8, 10, 12, blk), bar(5, 6, 9, blk);
                            B(4, rng.range(6, 9)) = 2;
                            break;
                        case 1:
                            bar(10, 5, 10, wall), bar(9, 6, 9, blk), bar(8, 7, 8, blk);
                            B(7, rng.range(7, 8)) = 2;
                            break;
                        case 2:
                            bar(10, 4, 4, wall), bar(9, 4, 4, wall), bar(10, 11, 11, wall), bar(9, 11, 11, wall);
                            bar(6, 6, 9, blk);
                            B(5, rng.range(6, 9)) = 2;
                            break;
                        default:
                            bar(8, 2, 4, blk), bar(6, 6, 9, blk), bar(8, 11, 13, blk);
                            B(5, 7) = 2, B(7, 3) = 3, B(7, 12) = 3;
                            break;
                        }
                        auto keep_if = [&](const std::vector<uint8_t>& was) {
                            if (!crossable() || (real_here >= 0 && !walkable())) m = was;
                        };
                        if (cspike >= 0 && !(dnew && sk == 1) && (dnew ? rng.range(0, 99) < 25 + int(60 * tt) : (L == 16 || rng.range(0, 3)))) {
                            const std::vector<uint8_t> was = m;
                            const int x0 = rng.range(2, 9), n = rng.range(2, 5);
                            for (int x = x0; x < x0 + n && x < kCols - 2; x++) {
                                bool clear = solid[size_t(B(0, x))] && B(1, x) == bg;
                                for (int y = 2; y <= 7 && clear; y++) clear = B(y, x) == bg;
                                if (clear) B(1, x) = uint8_t(cspike);
                            }
                            keep_if(was);
                        }
                        if (spike >= 0 && !(dnew && sk == 1) && (dnew ? rng.range(0, 99) < 20 + int(60 * tt) : (L == 16 || rng.range(0, 2)))) {
                            const std::vector<uint8_t> was = m;
                            const int x0 = rng.range(4, 10), n = rng.range(2, 3);
                            bool ok = true;
                            for (int x = x0; x < x0 + n && ok; x++)
                                for (int y = 7; y <= 10 && ok; y++) ok = B(y, x) == bg;
                            for (int x = x0 - 2; x < x0 + n + 2 && ok && dnew; x++)
                                for (int y = 6; y <= 10 && ok; y++)
                                    if (x >= 0 && x < kCols) ok = !(solid[size_t(B(y, x))] && (flg[size_t(B(y, x))] == 6 || flg[size_t(B(y, x))] == 7));
                            if (ok)
                                for (int x = x0; x < x0 + n; x++) B(10, x) = uint8_t(spike), B(11, x) = uint8_t(wall);
                            keep_if(was);
                        }
                        if (spikes_new && dnew && spike >= 0 && pi >= 0 && real_here < 0 && kind_of != 13 && kind_of != 15 && kind_of != 17 && kind_of != 20) {
                            Rng srng{(uint64_t(seed) << 24) ^ 0x5b1c35ull ^ (uint64_t(index) << 8) ^ uint64_t(rr * 16 + cc) ^ (uint64_t(tries) << 44)};
                            int want = 1 + (srng.range(0, 99) < int(70 * tt) + (L == 16 ? 20 : 0)) + (L == 16 && tt > 0.6 && srng.range(0, 1));
                            const int want0 = want;
                            for (int t = 0; t < 40 && want > 0; t++) {
                                const int w = srng.range(1, tt > 0.5 || L == 16 ? 3 : 2), s0 = srng.range(4, 11 - w + 1), f = srng.range(0, 2) ? kRows - 1 : srng.range(5, kRows - 2);
                                bool ok = s0 - 2 >= 2 && s0 + w + 1 <= kCols - 3 && f >= 5;
                                for (int x = s0 - 2; x <= s0 + w + 1 && ok; x++) {
                                    ok = solid[size_t(B(f, x))] && flg[size_t(B(f, x))] == 4;
                                    const int top = x >= s0 - 1 && x <= s0 + w ? f - 3 : f - 2;
                                    for (int y = top; y <= f - 1 && ok; y++) ok = B(y, x) == bg;
                                }
                                for (int x = s0 - 1; x <= s0 + w && ok; x++) ok = solid[size_t(B(0, x))] != 0;
                                for (int x = s0 - 3; x <= s0 + w + 2 && ok; x++)
                                    for (int y = f - 5; y <= f - 1 && ok; y++)
                                        if (x >= 0 && x < kCols && y >= 0) ok = !(solid[size_t(B(y, x))] && (flg[size_t(B(y, x))] == 6 || flg[size_t(B(y, x))] == 7));
                                if (!ok) continue;
                                const std::vector<uint8_t> was = m;
                                bool deep = true;
                                for (int x = s0; x < s0 + w; x++) deep = deep && (f == kRows - 1 || solid[size_t(B(f + 1, x))]);
                                if (!deep) continue;
                                for (int x = s0; x < s0 + w; x++) B(f, x) = uint8_t(spike);
                                if (!crossable() || !walkable()) {
                                    m = was;
                                    if (std::getenv("AK_SPIKE_DEBUG")) fprintf(stderr, "spike trap: room %d,%d f %d x %d w %d not crossed\n", rr, cc, f, s0, w);
                                    continue;
                                }
                                want--, spike_traps++;
                            }
                            if (std::getenv("AK_SPIKE_DEBUG")) fprintf(stderr, "spike room: %d,%d kind %d placed %d\n", rr, cc, kind_of, want0 - want);
                        }
                        if (bagb >= 0)
                            for (int k = dnew ? (sk == 1 ? 0 : rng.range(0, 1)) : rng.range(1, 3), t = 0; k > 0 && t < 20; t++) {
                                const int x = rng.range(2, kCols - 3), y = rng.range(3, 8);
                                if (B(y, x) != bg) continue;
                                int under = -1;
                                for (int yy = y + 1; yy <= y + 4 && yy < kRows && under < 0; yy++)
                                    if (B(yy, x) != bg) under = yy;
                                if (under < 0 || !solid[size_t(B(under, x))] || flg[size_t(B(under, x))] == 3) continue;
                                B(y, x) = uint8_t(bagb), k--;
                            }
                        for (int k = dnew ? (sk == 1 ? 0 : rng.range(0, 1)) : rng.range(1, 2), t = 0; k > 0 && t < 20; t++) {
                            const std::vector<uint8_t> was = m;
                            const int x = rng.range(3, kCols - 4), y = rng.range(3, 9);
                            if (B(y, x) != bg || B(y - 1, x) != bg || B(y - 2, x) != bg || !solid[size_t(B(y + 1, x))] || flg[size_t(B(y + 1, x))] == 3) continue;
                            B(y, x) = uint8_t(rng.range(0, 2) ? 3 : 2);
                            keep_if(was);
                            if (m != was) k--;
                        }
                    }
                    if (L == 11 && !up && !dn && !flood && real_here < 0 && !off_way) {
                        int placed = 0, last = -9;
                        std::vector<int> cols;
                        for (int x = 2; x <= kCols - 3; x++) cols.push_back(x);
                        for (int i = int(cols.size()) - 1; i > 0; i--) std::swap(cols[size_t(i)], cols[size_t(rng.range(0, i))]);
                        for (int x : cols) {
                            if (placed >= 4 || (placed >= 2 && kind_of != 13) || std::abs(x - last) < 3 || !solid[size_t(B(0, x))]) continue;
                            if (dnew && (kind_of == 17 || kind_of == 18 || kind_of == 20)) continue;
                            int ledge = -1;
                            for (int y = 1; y < kRows && ledge < 0; y++)
                                if (B(y, x) != bg) ledge = y;
                            if (ledge < 5 || ledge > 9 || B(ledge, x) != wall) continue;
                            B(1, x) = 0xe4, B(2, x) = 0xe5;
                            std::vector<uint8_t>& lv = lists[size_t(rr * W + cc)];
                            lv[0]++;
                            for (uint8_t v : {uint8_t(0x10), uint8_t(2 * 16 - 8), uint8_t(x * 16), uint8_t(rng.range(0x08, 0x50))}) lv.push_back(v);
                            placed++, last = x;
                        }
                        if (std::getenv("AK_CASTLE_TRAPS")) fprintf(stderr, "castle room %d,%d: %d crushers%s\n", rr, cc, placed, (l || rt) ? " on the way" : "");
                    }
                    if (shower_here) {
                        for (int y = 1; y < kRows - 1; y++)
                            for (int x = 1; x < kCols - 1; x++)
                                if (B(y, x) != bg && !solid[size_t(B(y, x))] && flg[size_t(B(y, x))] == 0) B(y, x) = uint8_t(bg);
                        for (int x = 1; x <= 11; x++) B(1, x) = 0x59;
                        std::vector<uint8_t>& lv = lists[size_t(rr * W + cc)];
                        lv[0]++;
                        for (uint8_t v : {uint8_t(0x15), uint8_t(0x20), uint8_t(0x14), uint8_t(0x16)}) lv.push_back(v);
                        showers++;
                        if (std::getenv("AK_CASTLE_TRAPS")) fprintf(stderr, "castle room %d,%d: the shower on the way\n", rr, cc);
                    }
                    if (dnew && (up || dn) && tn < 0 && !door_room && !goal)
                        for (int sd : {0, 1}) {
                            int th = rng.range(0, 2);
                            for (int y = 1; y <= 6; y++) {
                                th = std::clamp(th + rng.range(-1, 1), 0, 2);
                                for (int k = 1; k <= th; k++) {
                                    const int x = sd ? kCols - 1 - k : k;
                                    if (B(y, x) == bg) B(y, x) = uint8_t(wall);
                                }
                                if (th == 0 && y >= 3 && y <= 5 && bagb >= 0 && rng.range(0, 5) == 0 && B(y + 1, sd ? kCols - 2 : 1) == wall)
                                    B(y, sd ? kCols - 2 : 1) = uint8_t(bagb);
                            }
                        }
                    const int kind = (!up && !dn) ? 5 : rng.range(0, 4);
                    const int fx = X(rng.range(2, 3)) ;
                    if (kind == 0 && spike >= 0 && !dn) {
                        const int x0 = rng.range(3, 9);
                        bool ok = true;
                        for (int x = x0; x < x0 + 3 && ok; x++) ok = B(10, x) == bg && B(9, x) == bg && B(8, x) == bg && B(7, x) == bg;
                        for (int x = x0 - 2; x < x0 + 5 && ok && dnew; x++)
                            for (int y = 6; y <= 10 && ok; y++)
                                if (x >= 0 && x < kCols) ok = !(solid[size_t(B(y, x))] && (flg[size_t(B(y, x))] == 6 || flg[size_t(B(y, x))] == 7));
                        if (ok)
                            for (int x = x0; x < x0 + 3; x++) B(11, x) = uint8_t(spike);
                    } else if (kind == 1) {
                        const int x0 = rng.range(4, 11), hh = rng.range(1, 2);
                        bool ok = true;
                        for (int y = 10 - hh - 2; y <= 10 && ok; y++) ok = B(y, x0) == bg;
                        if (ok)
                            for (int y = 10; y > 10 - hh; y--) B(y, x0) = uint8_t(brk >= 0 && rng.range(0, 1) ? brk : wall);
                    } else if (kind == 2 && brk >= 0) {
                        const int x0 = rng.range(3, 9);
                        bool ok = true;
                        for (int x = x0; x < x0 + 3 && ok; x++)
                            for (int y = 6; y <= 10 && ok; y++) ok = B(y, x) == bg;
                        if (ok)
                            for (int x = x0; x < x0 + 3; x++) B(7, x) = uint8_t(x == x0 + 1 ? 2 : brk);
                    }
                    (void)fx;
                    if (spikes_new && dnew && spike >= 0 && pi >= 0 && sk == 0 && (up || dn) && !shower_here) {
                        Rng srng{(uint64_t(seed) << 24) ^ 0x5b1c36ull ^ (uint64_t(index) << 8) ^ uint64_t(rr * 16 + cc) ^ (uint64_t(tries) << 44)};
                        const bool dropped_in = up && tn < 0;
                        static const bool pithole_new = std::getenv("AK_CASTLE_PITHOLE_OLD") == nullptr;
                        int want = 1 + (srng.range(0, 99) < int(50 * tt) + (L == 16 ? 15 : 0));
                        const int want0 = want;
                        for (int t = 0; t < 40 && want > 0; t++) {
                            const int w = srng.range(1, tt > 0.5 || L == 16 ? 3 : 2), s0 = srng.range(4, 11 - w + 1), f = srng.range(0, 2) ? kRows - 1 : srng.range(5, kRows - 2);
                            bool ok = s0 - 2 >= 2 && s0 + w + 1 <= kCols - 3 && f >= 5;
                            for (int x = s0 - 2; x <= s0 + w + 1 && ok; x++) {
                                ok = solid[size_t(B(f, x))] && flg[size_t(B(f, x))] == 4;
                                const int top = x >= s0 - 1 && x <= s0 + w ? f - 3 : f - 2;
                                for (int y = top; y <= f - 1 && ok; y++) ok = B(y, x) == bg;
                            }
                            if (dropped_in)
                                for (int x = s0 - 1; x <= s0 + w && ok; x++) ok = solid[size_t(B(0, x))] != 0;
                            for (int x = std::max(1, s0 - 3); x <= std::min(kCols - 2, s0 + w + 2) && ok && pithole_new; x++)
                                ok = solid[size_t(B(kRows - 1, x))] || flg[size_t(B(kRows - 1, x))] == 3;
                            for (int x = std::max(0, s0 - 4); x <= std::min(kCols - 1, s0 + w + 3) && ok; x++) ok = B(f, x) != spike;
                            for (int x = s0 - 3; x <= s0 + w + 2 && ok; x++)
                                for (int y = f - 5; y <= f - 1 && ok; y++)
                                    if (x >= 0 && x < kCols && y >= 0) ok = !(solid[size_t(B(y, x))] && (flg[size_t(B(y, x))] == 6 || flg[size_t(B(y, x))] == 7));
                            for (int x = s0; x < s0 + w && ok; x++) ok = f == kRows - 1 || solid[size_t(B(f + 1, x))];
                            if (!ok) continue;
                            for (int x = s0; x < s0 + w; x++) B(f, x) = uint8_t(spike);
                            want--, spike_traps++;
                        }
                        if (std::getenv("AK_SPIKE_DEBUG")) fprintf(stderr, "spike updn: %d,%d up %d dn %d climb %d placed %d\n", rr, cc, int(up), int(dn), int(tn >= 0), want0 - want);
                    }
                    const bool through = up || dn || shower_here;
                    const int busy = L == 16 ? 6 : index / 4;
                    const int be = std::max(1, int(std::max(busy, 2) * (0.7 + 0.9 * tt) + 0.5));
                    const int n_new = !dnew ? 0 : off_way ? 0 : sk == 1 ? 1 + (tt > 0.5) : through ? rng.range(1, 1 + be / 3) : rng.range(1 + be / 2, 2 + be / 2 + (L == 16 && tt > 0.5));
                    if (kind_of == 13 || kind_of == 15 || kind_of == 17 || kind_of == 20 || real_here >= 0) no_stand[size_t(rr * W + cc)] = 1;
                    for (int n = std::getenv("AK_CASTLE_NOENEMY") || shower_here ? 0 : dnew ? n_new : through ? rng.range(std::max(1, busy / 2), 1 + busy / 2) : rng.range(1 + busy / 2, 3 + busy / 2 + (L == 16)), t = 0;
                         n > 0 && t < 120 && !who.empty(); t++) {
                        const Who& wh = who[size_t(rng.range(0, int(who.size()) - 1))];
                        if (dnew && placed_all >= 4) {
                            int own = 0;
                            for (const Who& o : who) own += o.type == wh.type;
                            if (double(placed_k[wh.type]) / placed_all > double(own) / double(who.size()) + 0.12) continue;
                        }
                        const bool floor_ok = dnew && up != dn && tn < 0 && !shower_here;
                        if (((through && !floor_ok) || kind_of == 13 || kind_of == 15 || kind_of == 17 || kind_of == 20 || real_here >= 0) && wh.gap) continue;
                        const int x = rng.range(3, 12);
                        int ey = wh.y, row = (wh.y + 8) / 16;
                        const bool wet_only = weed_new && dnew && water_only(wh.type);
                        if (wet_only) {
                            bool any_wet = false;
                            for (int i = 0; i < kRows * kCols && !any_wet; i++) any_wet = is_wet(m[size_t(i)]);
                            if (!any_wet) continue;
                        }
                        if (wh.gap) {
                            std::vector<int> fl;
                            for (int f = 2; f < kRows; f++) {
                                const int top = f * 16 - wh.gap;
                                if (top < 16 || !solid[size_t(B(f, x))]) continue;
                                bool open = true;
                                if (wet_only)
                                    for (int y = top / 16; y < f && open; y++) open = y >= 1 && is_wet(B(y, x));
                                else
                                    for (int y = top / 16 - 1; y < f && open; y++) open = y >= 1 && B(y, x) == bg;
                                if (open) fl.push_back(f);
                            }
                            if (fl.empty()) continue;
                            const int f = fl[size_t(rng.range(0, int(fl.size()) - 1))];
                            ey = f * 16 - wh.gap, row = ey / 16;
                        }
                        if (wet_only && (!wh.gap || row < 1 || row > 10 || !is_wet(B(row, x)))) continue;
                        if (!wet_only && (row < 1 || row > 10 || B(row, x) != bg || (!wh.gap && row + 1 < kRows && B(row + 1, x) != bg))) continue;
                        if (spikes_new && dnew && wh.gap && walks(wh.type) && beat_deadly(m, (ey + wh.gap) / 16, x)) continue;
                        if (walkrun_new && dnew && wh.type == 0x3e && walk_run(m, (ey + foot3e) / 16, x) < 3) continue;
                        if (row >= 9) {
                            bool lw = false, rw = false;
                            for (int c = 1; c < x; c++) lw |= solid[size_t(B(10, c))] != 0;
                            for (int c = x + 1; c < kCols - 1; c++) rw |= solid[size_t(B(10, c))] != 0;
                            if (lw && rw) continue;
                        }
                        std::vector<uint8_t>& lv = lists[size_t(rr * W + cc)];
                        lv[0]++;
                        lv.push_back(wh.type), lv.push_back(uint8_t(ey)), lv.push_back(uint8_t(x * 16)), lv.push_back(wh.param);
                        n--, placed_k[wh.type]++, placed_all++;
                    }
                }
                wall_in_boxes(m, kCols, 1, kRows - 2, solid, flg);
                if (!goal) {
                    const int ladder = L == 11 ? 0xe2 : 0x52;
                    static const bool cap_old = std::getenv("AK_LADDER_CAP_OLD") != nullptr;
                    const int cap = L == 11 ? 0xe3 : cap_old ? -1 : 0x51;
                    if (L == 16 && !cap_old)
                        for (int x = 1; x < kCols - 1; x++)
                            for (int y = 2; y < kRows - 4; y++) {
                                if (B(y, x) != cap) continue;
                                bool high = false;
                                for (int xx = std::max(1, x - 4); xx <= std::min(kCols - 2, x + 4) && !high; xx++) {
                                    int k = kRows - 2;
                                    while (k > y && xx != x && solid[size_t(B(k, xx))] && flg[size_t(B(k, xx))] == 4) k--;
                                    high = k <= kRows - 6 && !solid[size_t(B(k, xx))];
                                }
                                bool clear = high;
                                for (int k = y + 1; k < kRows - 1 && clear; k++) clear = B(k, x) == bg || B(k, x) == ladder;
                                for (int k = y + 1; k < kRows - 1 && clear; k++) B(k, x) = uint8_t(ladder);
                            }
                    for (int x = 0; x < kCols; x++)
                        for (int y = 1; y < kRows - 1; y++) {
                            if (B(y, x) != ladder) continue;
                            int b = y;
                            while (b + 1 < kRows - 1 && B(b + 1, x) == ladder) b++;
                            const bool capped = cap >= 0 && y - 1 >= 1 && B(y - 1, x) == cap;
                            const int t = capped ? y - 1 : y;
                            const bool top_open = t - 1 >= 1 && !solid[size_t(B(t - 1, x))] && B(t - 1, x) != ladder;
                            const bool foot = solid[size_t(B(b + 1, x))] || b >= kRows - 4;
                            bool leads = false;
                            for (int k = t; k < b && !leads; k++)
                                for (int xx : {x - 1, x + 1})
                                    if (xx >= 1 && xx <= kCols - 2 && solid[size_t(B(k, xx))] && B(k, xx) != ladder && B(k, xx) != cap) leads = true;
                            for (int xx = std::max(1, x - 4); xx <= std::min(kCols - 2, x + 4) && !leads && !cap_old; xx++)
                                for (int k = t; k <= kRows - 5 && !leads; k++)
                                    leads = xx != x && solid[size_t(B(k, xx))] && flg[size_t(B(k, xx))] == 4 && !solid[size_t(B(k - 1, xx))] &&
                                            B(k - 1, xx) != ladder && solid[size_t(B(k + 1, xx))] && solid[size_t(B(kRows - 2, xx))];
                            if (!(top_open && foot && b > y && leads))
                                for (int k = t; k <= b; k++) B(k, x) = uint8_t(bg);
                            y = b;
                        }
                    if (cap >= 0 && !cap_old)
                        for (int x = 0; x < kCols; x++)
                            for (int y = 1; y < kRows - 1; y++)
                                if (B(y, x) == cap && B(y + 1, x) != ladder) B(y, x) = uint8_t(bg);
                }
                if (const char* rd = std::getenv("AK_ROOM_DUMP"); rd && atoi(rd) == rr * 10 + cc) {
                    for (int y = 0; y < kRows; y++) {
                        for (int x = 0; x < kCols; x++) fprintf(stderr, "%02x%c", B(y, x), solid[size_t(B(y, x))] ? '#' : B(y, x) == bg ? '.' : '~');
                        fprintf(stderr, "  (room %d,%d)\n", rr, cc);
                    }
                }
                {
                    std::vector<uint8_t>& lv = lists[size_t(rr * W + cc)];
                    const size_t q = plain_at(lv);
                    if (q < lv.size()) {
                        std::vector<uint8_t> keep;
                        int n = 0;
                        for (int e = 0; e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                            const uint8_t* en = &lv[q + 1 + 4 * size_t(e)];
                            int gp = 0;
                            for (const Who& wh : who)
                                if (wh.type == en[0]) gp = wh.gap;
                            uint8_t keep_y = en[1];
                            if (gp && !std::getenv("AK_INSIDE_OLD")) {
                                auto body_in = [&](int y) {
                                    for (int yy = std::max(0, y / 16); yy <= (y + gp - 1) / 16; yy++)
                                        for (int xx = en[2] / 16; xx <= (en[2] + 15) / 16; xx++)
                                            if (yy < kRows && xx < kCols && solid[size_t(B(yy, xx))]) return true;
                                    return false;
                                };
                                int y = en[1], lifts = 0;
                                while (y >= 16 && body_in(y) && lifts < 2) y -= 16, lifts++;
                                if (body_in(y)) continue;
                                if (is_frog(en[0]) && !hop_clear([&](int rr, int cc) { return rr < kRows && cc < kCols && solid[size_t(B(rr, cc))]; }, en[2], y)) continue;
                                keep_y = uint8_t(y);
                            } else
                                keep_y = en[1];
                            const int f = (keep_y + gp) / 16, x = en[2] / 16;
                            if (gp && (f >= kRows || x >= kCols || !solid[size_t(B(f, x))])) {
                                if (std::getenv("AK_CASTLE_TRAPS")) fprintf(stderr, "castle room %d,%d: %02x at %d,%d stood on nothing, taken out\n", rr, cc, en[0], en[2], en[1]);
                                continue;
                            }
                            keep.insert(keep.end(), {en[0], keep_y, en[2], en[3]}), n++;
                        }
                        const size_t tail = q + 1 + 4 * size_t(lv[q]);
                        std::vector<uint8_t> out(lv.begin(), lv.begin() + long(q));
                        out.push_back(uint8_t(n));
                        out.insert(out.end(), keep.begin(), keep.end());
                        if (tail < lv.size()) out.insert(out.end(), lv.begin() + long(tail), lv.end());
                        lv = out;
                        if (dnew) {
                            const size_t q2 = plain_at(lv);
                            if (q2 < lv.size()) {
                                std::vector<std::array<uint8_t, 4>> all, kept;
                                for (int e = 0; e < lv[q2] && q2 + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                                    const uint8_t* en = &lv[q2 + 1 + 4 * size_t(e)];
                                    all.push_back({en[0], en[1], en[2], en[3]});
                                }
                                auto trap_part = [](uint8_t t) { return t >= 0x10 && t <= 0x17; };
                                for (int pass = 0; pass < 2; pass++)
                                    for (const auto& en : all) {
                                        if (trap_part(en[0]) != (pass == 0)) continue;
                                        if (pass == 1) {
                                            if (kept.size() >= 6) { dropped_n++; continue; }
                                            bool lap = false;
                                            for (const auto& k2 : kept) lap |= std::abs(int(k2[1]) - int(en[1])) < 16 && std::abs(int(k2[2]) - int(en[2])) < 16;
                                            bool rock = false;
                                            if (kind_flies(en[0]))
                                                for (int yy = en[1] / 16; yy <= (en[1] + 15) / 16 && yy < kRows; yy++)
                                                    for (int xx = en[2] / 16; xx <= (en[2] + 15) / 16 && xx < kCols; xx++) rock |= solid[size_t(B(yy, xx))] != 0;
                                            if (lap || rock) { dropped_n++; continue; }
                                        }
                                        kept.push_back(en);
                                    }
                                const size_t tail2 = q2 + 1 + 4 * size_t(lv[q2]);
                                std::vector<uint8_t> o2(lv.begin(), lv.begin() + long(q2));
                                o2.push_back(uint8_t(kept.size()));
                                for (const auto& k2 : kept) o2.insert(o2.end(), k2.begin(), k2.end());
                                if (tail2 < lv.size()) o2.insert(o2.end(), lv.begin() + long(tail2), lv.end());
                                lv = o2;
                            }
                        }
                    }
                }
                if (goal && L == 16) {
                    const int o = r.off(2, r.w(r.off(2, uint16_t(et + 2 * janken_list))));
                    lists[size_t(rr * W + cc)] = raw_list(r, o);
                } else if (goal)
                    lists[size_t(rr * W + cc)] = {0x84, 0x44, 0x90, 0x80, 0x00, 0x00};
                if (const char* e = std::getenv("AK_CASTLE_BALL_AT"); e && L == 11 && atoi(e) == rr * 10 + cc) lists[size_t(rr * W + cc)] = {0x84, 0x44, 0x90, 0x80, 0x00, 0x00};
                if (door_room && L == 11 && std::getenv("AK_CRUSHER_TEST")) {
                    for (int x = 6; x <= 12; x++) B(8, x) = uint8_t(wall);
                    for (int x : {7, 11}) {
                        B(1, x) = 0xe4, B(2, x) = 0xe5;
                        std::vector<uint8_t>& lv = lists[size_t(rr * W + cc)];
                        lv[0]++;
                        for (uint8_t v : {uint8_t(0x10), uint8_t(2 * 16 - 8), uint8_t(x * 16), uint8_t(0x08)}) lv.push_back(v);
                    }
                }
            }
        cb[size_t(1 * W)] = rooms[size_t(drawbridge)].b;
        {
            const int o = r.off(2, r.w(r.off(2, uint16_t(et + 2 * rooms[size_t(drawbridge)].list))));
            lists[size_t(1 * W)] = raw_list(r, o);
        }
        if (L == 16 && exit_room >= 0 && gr >= 1) {
            cb[size_t(gr * W + gc)] = rooms[size_t(janken)].b;
            cb[size_t((gr - 1) * W + gc)] = rooms[size_t(exit_room)].b;
            const int o = r.off(2, r.w(r.off(2, uint16_t(et + 2 * rooms[size_t(exit_room)].list))));
            lists[size_t((gr - 1) * W + gc)] = raw_list(r, o);
        }
        auto wet_at = [&](const std::vector<uint8_t>& m, int y, int x16, int gp) {
            const int f = (y + gp) / 16, x = x16 / 16;
            if (f < 1 || f >= kRows || x < 0 || x >= kCols || !solid[size_t(m[size_t(f * kCols + x)])]) return false;
            for (int yy = std::max(0, y / 16); yy < f; yy++)
                if (!is_wet(m[size_t(yy * kCols + x)])) return false;
            return y / 16 < f;
        };
        if (dnew) {
            auto trap_part = [](uint8_t t) { return t >= 0x10 && t <= 0x17; };
            auto gap_of = [&](int t) {
                for (const Who& wh : who)
                    if (wh.type == t) return wh.gap;
                return 0;
            };
            auto ents = [&](int k) {
                std::vector<std::array<uint8_t, 4>> v;
                const std::vector<uint8_t>& lv = lists[size_t(k)];
                const size_t q = plain_at(lv);
                for (int e = 0; q < lv.size() && e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                    const uint8_t* en = &lv[q + 1 + 4 * size_t(e)];
                    v.push_back({en[0], en[1], en[2], en[3]});
                }
                return v;
            };
            auto set_ents = [&](int k, const std::vector<std::array<uint8_t, 4>>& v) {
                std::vector<uint8_t>& lv = lists[size_t(k)];
                const size_t q = plain_at(lv);
                if (q >= lv.size()) return;
                const size_t tail = q + 1 + 4 * size_t(lv[q]);
                std::vector<uint8_t> o(lv.begin(), lv.begin() + long(q));
                o.push_back(uint8_t(v.size()));
                for (const auto& e : v) o.insert(o.end(), e.begin(), e.end());
                if (tail < lv.size()) o.insert(o.end(), lv.begin() + long(tail), lv.end());
                lv = o;
            };
            auto creature = [&](uint8_t t) { return !trap_part(t) && !ends_level(t) && !is_boss(t); };
            auto clear_of = [&](const std::vector<std::array<uint8_t, 4>>& v, int y, int x, size_t skip) {
                for (size_t i = 0; i < v.size(); i++)
                    if (i != skip && std::abs(int(v[i][1]) - y) < 24 && std::abs(int(v[i][2]) - x) < 24) return false;
                return true;
            };
            if (weed_new)
                for (int rr = 0; rr < R; rr++)
                    for (int cc = 0; cc < W; cc++) {
                        const std::vector<uint8_t>& m = cb[size_t(rr * W + cc)];
                        std::vector<std::array<uint8_t, 4>> v = ents(rr * W + cc);
                        bool changed = false;
                        for (size_t i = 0; i < v.size(); i++) {
                            if (!water_only(v[i][0])) continue;
                            const int gp = std::max(8, gap_of(v[i][0]));
                            if (wet_at(m, v[i][1], v[i][2], gp)) continue;
                            std::vector<std::pair<int, int>> spots;
                            for (int f = 2; f < kRows; f++)
                                for (int x = 1; x < kCols - 1; x++) {
                                    const int y = f * 16 - gp;
                                    if (y >= 16 && wet_at(m, y, x * 16, gp) && clear_of(v, y, x * 16, i)) spots.push_back({y, x * 16});
                                }
                            changed = true;
                            if (spots.empty()) {
                                v.erase(v.begin() + long(i)), i--;
                                continue;
                            }
                            const auto& sp = spots[size_t(rng.range(0, int(spots.size()) - 1))];
                            v[i][1] = uint8_t(sp.first), v[i][2] = uint8_t(sp.second);
                        }
                        if (changed) set_ents(rr * W + cc, v);
                    }
            for (int k = 0; k < R * W && item_new; k++) {
                if ((k / W == gr && k % W == gc) || (L == 16 && k / W == gr - 1 && k % W == gc)) continue;
                std::vector<std::array<uint8_t, 4>> v = ents(k);
                const size_t n0 = v.size();
                v.erase(std::remove_if(v.begin(), v.end(), [](const std::array<uint8_t, 4>& e) { return e[0] == 0x52; }), v.end());
                if (v.size() != n0) set_ents(k, v);
            }
            static const bool ball_reach_old = std::getenv("AK_BALL_REACH_OLD") != nullptr;
            ball_rooms.clear();
            if (L == 11 && !std::getenv("AK_CASTLE_TELEPATHY_OLD")) {
                bool first = true;
                for (int j = 0; j < index && first; j++) first = !castle_stage(seed, j);
                for (int step = 0; first && step < int(path.size()) && (ball_reach_old ? ball_k < 0 : true); step++) {
                    const int mid = int(path.size()) / 2, at = mid + ((step & 1) ? -(step + 1) / 2 : step / 2);
                    if (at < 1 || at >= int(path.size()) - 1) continue;
                    const int k = path[size_t(at)].first * W + path[size_t(at)].second;
                    const std::vector<uint8_t>& m = cb[size_t(k)];
                    std::vector<std::array<uint8_t, 4>> v = ents(k);
                    if (v.size() >= 6) continue;
                    std::vector<std::pair<int, int>> spots;
                    for (int f = 3; f < kRows; f++)
                        for (int x = 2; x < kCols - 2; x++) {
                            if (!solid[size_t(m[size_t(f * kCols + x)])] || flg[size_t(m[size_t(f * kCols + x)])] != 4) continue;
                            bool open = true;
                            for (int yy = f - 2; yy < f && open; yy++) open = !solid[size_t(m[size_t(yy * kCols + x)])] && !is_wet(m[size_t(yy * kCols + x)]);
                            if (open && clear_of(v, f * 16 - 16, x * 16, size_t(-1))) spots.push_back({f * 16 - 16, x * 16});
                        }
                    if (spots.empty()) continue;
                    if (ball_reach_old) {
                        const auto& sp = spots[size_t(rng.range(0, int(spots.size()) - 1))];
                        ball_k = k, ball_e = {0x52, uint8_t(sp.first), uint8_t(sp.second), 1};
                        continue;
                    }
                    if (ball_pick < 0) ball_pick = rng.range(0, int(spots.size()) - 1);
                    ball_rooms.push_back({k, path[size_t(at)].first, path[size_t(at)].second, spots, path[size_t(at - 1)].first, path[size_t(at - 1)].second});
                }
            }
            for (int rr = 0; rr < R && shower_new && L == 16 && brk >= 0; rr++)
                for (int cc = 1; cc <= P; cc++) {
                    const int k = rr * W + cc, pi = pidx[size_t(k)];
                    bool sh = shower_at[size_t(k)] != 0;
                    for (const auto& e : ents(k)) sh |= e[0] == 0x15;
                    if (!sh || pi < 0 || pi + 1 >= int(path.size()) || path[size_t(pi + 1)].first != rr) continue;
                    const bool right = path[size_t(pi + 1)].second > cc;
                    const int door_x = right ? kCols - 1 : 0, in_x = right ? kCols - 2 : 1;
                    std::vector<uint8_t>& m = cb[size_t(k)];
                    static const bool edge_old = std::getenv("AK_SHOWER_EDGE_OLD") != nullptr;
                    std::vector<std::array<uint8_t, 4>> v = ents(k);
                    for (size_t i = 0; i < v.size() && !edge_old; i++) {
                        if (v[i][0] != 0x15) continue;
                        static const bool n30_old = std::getenv("AK_SHOWER_30_OLD") != nullptr;
                        const uint8_t nx = right ? 4 : 20, nn = right || n30_old ? 30 : 29;
                        if (std::getenv("AK_SHOWER_EDGE"))
                            fprintf(stderr, "shower edge: try %d seed %u stage %d room %d,%d out %s: x %d n %d -> x %d n %d\n", tries, seed, index + 1, rr, cc, right ? "right" : "left", v[i][2], v[i][3], nx, nn);
                        v[i][2] = nx, v[i][3] = nn;
                        set_ents(k, v);
                        for (int y = 0; y < 3; y++) {
                            bool heads = false;
                            for (int x = 1; x < kCols - 1; x++) heads |= m[size_t(y * kCols + x)] == 0x59;
                            if (!heads) continue;
                            static const bool head_old = std::getenv("AK_SHOWER_HEAD_OLD") != nullptr;
                            for (int x = 1; x < kCols - 1; x++) {
                                if (m[size_t(y * kCols + x)] == 0x59) continue;
                                if (!head_old && m[size_t(y * kCols + x)] != bg) continue;
                                m[size_t(y * kCols + x)] = 0x59;
                                for (int yy = y + 1; yy < kRows - 1 && m[size_t(yy * kCols + x)] == wall && head_old; yy++) m[size_t(yy * kCols + x)] = uint8_t(bg);
                            }
                        }
                        break;
                    }
                    for (int y = 1; y < kRows - 1; y++)
                        if (!solid[size_t(m[size_t(y * kCols + door_x)])] && m[size_t(y * kCols + in_x)] == bg) m[size_t(y * kCols + in_x)] = uint8_t(brk);
                }
            for (int rr = 0; rr < R && walkrun_new; rr++)
                for (int cc = 1; cc <= P; cc++) {
                    const int k = rr * W + cc;
                    if (no_stand[size_t(k)]) continue;
                    std::vector<std::array<uint8_t, 4>> v = ents(k);
                    const std::vector<uint8_t>& m = cb[size_t(k)];
                    const int gp = foot3e;
                    bool changed = false;
                    for (size_t i = 0; i < v.size(); i++) {
                        if (v[i][0] != 0x3e || walk_run(m, (v[i][1] + gp) / 16, (v[i][2] + 8) / 16) >= 3) continue;
                        std::vector<std::pair<int, int>> spots;
                        for (int f = 3; f < kRows; f++)
                            for (int x = 3; x <= kCols - 4; x++) {
                                if (walk_run(m, f, x) < 3 || m[size_t((f - 2) * kCols + x)] != bg || m[size_t((f - 1) * kCols + x)] != bg) continue;
                                if (spikes_new && beat_deadly(m, f, x)) continue;
                                const int y = f * 16 - gp;
                                if (y >= 16 && clear_of(v, y, x * 16, i)) spots.push_back({y, x * 16});
                            }
                        changed = true;
                        if (spots.empty()) {
                            v.erase(v.begin() + long(i)), i--;
                            continue;
                        }
                        Rng wrng{(uint64_t(seed) << 24) ^ 0x3e3eull ^ (uint64_t(index) << 8) ^ uint64_t(k * 8 + int(i)) ^ (uint64_t(tries) << 44)};
                        const auto sp = spots[size_t(wrng.range(0, int(spots.size()) - 1))];
                        v[i][1] = uint8_t(sp.first), v[i][2] = uint8_t(sp.second);
                    }
                    if (changed) set_ents(k, v);
                }
            static const bool empty_old = std::getenv("AK_CASTLE_EMPTY_OLD") != nullptr;
            std::vector<const Who*> walkers;
            for (const Who& wh : who)
                if (wh.type == 0x3e && wh.gap > 0) walkers.push_back(&wh);
            for (int rr = 0; rr < R && !empty_old && !walkers.empty(); rr++)
                for (int cc = 1; cc <= P; cc++) {
                    const int k = rr * W + cc;
                    const bool door_room = rr == 1 && cc == 1, goal = rr == gr && cc == gc;
                    const bool on = pidx[size_t(k)] >= 0 || sidek[size_t(k)] != 0;
                    if (!on || door_room || no_stand[size_t(k)] || goal || shower_at[size_t(k)] || (L == 16 && rr == gr - 1 && cc == gc)) continue;
                    std::vector<std::array<uint8_t, 4>> v = ents(k);
                    bool any = false, shower = false;
                    for (const auto& e : v) any |= creature(e[0]), shower |= e[0] == 0x15;
                    if (any || shower) continue;
                    const int n0 = int(v.size()), nl = int(ents(k - 1).size()), nr = cc + 1 < W ? int(ents(k + 1).size()) : 0;
                    if (n0 >= 6 || n0 + nl >= 10 || n0 + nr >= 10) continue;
                    const std::vector<uint8_t>& m = cb[size_t(k)];
                    auto Bk = [&](int y, int x) { return int(m[size_t(y * kCols + x)]); };
                    bool hole = false;
                    for (int x = 1; x < kCols - 1; x++) hole |= !solid[size_t(Bk(0, x))];
                    const int pi = pidx[size_t(k)], above = rr >= 1 ? pidx[size_t(k - W)] : -1;
                    const bool climb = hole && !(pi >= 1 && above == pi - 1);
                    const Who& wh = *walkers[size_t(rng.range(0, int(walkers.size()) - 1))];
                    std::vector<std::pair<int, int>> spots, spots2;
                    for (int f = 2; f < kRows; f++)
                        for (int x = door_room ? 5 : 4; x <= 11; x++) {
                            auto floor_ok = [&](int xx) { return xx >= 1 && xx < kCols - 1 && solid[size_t(Bk(f, xx))] && flg[size_t(Bk(f, xx))] == 4 && Bk(f - 1, xx) == bg && f - 2 >= 1 && Bk(f - 2, xx) == bg; };
                            if (!floor_ok(x)) continue;
                            int a = x, b = x;
                            while (floor_ok(a - 1)) a--;
                            while (floor_ok(b + 1)) b++;
                            if (b - a + 1 < 3) continue;
                            bool bad = false;
                            for (int xx = a - 1; xx <= b + 1 && !bad; xx++)
                                for (int yy = f - 2; yy <= f && !bad; yy++)
                                    if (xx >= 0 && xx < kCols && (b - a + 1 < 4 || (xx >= a && xx <= b)))
                                        bad = flg[size_t(Bk(yy, xx))] == 3 && Bk(yy, xx) != ladder_b;
                            if (b - a + 1 < 4)
                                for (int xx : {a - 1, b + 1}) {
                                    if (xx < 0 || xx >= kCols) continue;
                                    for (int yy = f; yy < kRows && !bad; yy++) {
                                        const int bk = Bk(yy, xx);
                                        if (flg[size_t(bk)] == 3 && bk != ladder_b) bad = true;
                                        else if (solid[size_t(bk)]) break;
                                    }
                                }
                            if (climb) bad = bad || f != kRows - 1 || b - a + 1 < 4;
                            bool open_drop = false;
                            if (hole && !climb && !bad) {
                                bool roof = false;
                                roof = true;
                                for (int xx = a; xx <= b && roof; xx++) {
                                    bool r1 = false;
                                    for (int yy = 1; yy < f - 2 && !r1; yy++) r1 = solid[size_t(Bk(yy, xx))] != 0;
                                    roof = r1;
                                }
                                open_drop = !roof;
                                bad = !roof && f != kRows - 1;
                            }
                            if (!bad && f == kRows - 1 && b - a < 5) {
                                bool lw = false, rw = false;
                                for (int c = 1; c < a; c++) lw |= solid[size_t(Bk(10, c))] != 0;
                                for (int c = b + 1; c < kCols - 1; c++) rw |= solid[size_t(Bk(10, c))] != 0;
                                bad = lw && rw;
                            }
                            if (spikes_new && beat_deadly(m, f, x)) bad = true;
                            const int y = f * 16 - wh.gap;
                            if (bad || y < 16 || !clear_of(v, y, x * 16, size_t(-1))) continue;
                            (open_drop ? spots2 : spots).push_back({y, x * 16});
                        }
                    if (spots.empty()) spots = spots2;
                    bool floor_hole = false;
                    for (int x = 1; x < kCols - 1; x++) floor_hole |= !solid[size_t(Bk(kRows - 1, x))];
                    if (spots.empty() && floor_hole)
                        for (int side = 0; side < 2; side++) {
                            const int wx = side ? kCols - 1 : 0;
                            if (!solid[size_t(Bk(8, wx))] || !solid[size_t(Bk(9, wx))] || !solid[size_t(Bk(10, wx))]) continue;
                            for (int x : side ? std::array<int, 2>{kCols - 3, kCols - 2} : std::array<int, 2>{1, 2}) {
                                const int f = kRows - 1;
                                bool ok = solid[size_t(Bk(f, x))] && flg[size_t(Bk(f, x))] == 4 && Bk(f - 1, x) == bg && Bk(f - 2, x) == bg;
                                for (int xx = x - 1; xx <= x + 1 && ok; xx++)
                                    for (int yy = f - 2; yy <= f && ok; yy++) ok = flg[size_t(Bk(yy, xx))] != 3 || Bk(yy, xx) == ladder_b;
                                if (spikes_new && beat_deadly(m, f, x)) ok = false;
                                if (walkrun_new && walk_run(m, f, x) < 3) ok = false;
                                const int y = f * 16 - wh.gap;
                                if (ok && y >= 16 && clear_of(v, y, x * 16, size_t(-1))) spots.push_back({y, x * 16});
                            }
                        }
                    if (spots.empty()) continue;
                    const auto& sp = spots[size_t(rng.range(0, int(spots.size()) - 1))];
                    v.push_back({wh.type, uint8_t(sp.first), uint8_t(sp.second), wh.param});
                    set_ents(k, v);
                }
        }
        const int sx0 = r.at(int(sym::rom_startingPositions) + 2 * (L - 1)), sy0 = r.at(int(sym::rom_startingPositions) + 2 * (L - 1) + 1);
        auto castle_walk = [&](const std::vector<std::pair<int, int>>& marks, std::vector<uint8_t>& got) {
            const int MR = R * kRows, MC = W * kCols;
            VMap vm;
            vm.R = MR, vm.C = MC, vm.solid = solid, vm.flags = flg, vm.tiles = tiles;
            vm.b.assign(size_t(MR * MC), -1);
            for (int rr = 0; rr < R; rr++)
                for (int cc = 0; cc < W; cc++)
                    for (int y = 0; y < kRows; y++)
                        for (int x = 0; x < kCols; x++) vm.b[size_t((rr * kRows + y) * MC + cc * kCols + x)] = cb[size_t(rr * W + cc)][size_t(y * kCols + x)];
            for (const auto& [y, x] : marks) vm.b[size_t(y * MC + x)] = spike;
            std::vector<uint8_t> seen, broken;
            foot_walk(vm, true, false, false, ladder_b, kRows + std::min(kRows - 1, (sy0 + 24) / 16), sx0 / 16, seen, broken);
            got.assign(size_t(R * W), 0);
            for (int i = 0; i < MR * MC; i++)
                if (seen[size_t(i)]) got[size_t((i / MC / kRows) * W + (i % MC) / kCols)] = 1;
            if (!got[size_t(gr * W + gc)]) return false;
            for (const auto& [sr, sc] : sides) {
                std::vector<int> at;
                for (int y = 0; y < kRows; y++)
                    for (int x = 1; x < kCols - 1; x++)
                        if (seen[size_t((sr * kRows + y) * MC + sc * kCols + x)]) at.push_back(y * kCols + x);
                if (at.empty()) continue;
                const bool dl = L4(sr, sc, 0) != 0;
                int far = at[0];
                for (int i : at)
                    if (dl ? i % kCols > far % kCols : i % kCols < far % kCols) far = i;
                std::vector<uint8_t> seen2, broken2;
                foot_walk(vm, true, false, false, ladder_b, sr * kRows + far / kCols, sc * kCols + far % kCols, seen2, broken2);
                bool g2 = false;
                for (int y = 0; y < kRows && !g2; y++)
                    for (int x = 0; x < kCols && !g2; x++) g2 = seen2[size_t((gr * kRows + y) * MC + gc * kCols + x)] != 0;
                if (!g2) return false;
            }
            return true;
        };
        static const bool frogs_new = std::getenv("AK_CASTLE_FROGS_OLD") == nullptr;
        static const bool frogwalk_new = std::getenv("AK_CASTLE_FROGWALK_OLD") == nullptr;
        if (dnew && frogs_new) {
            const Who* frog = nullptr;
            for (const Who& wh : who)
                if (wh.type == 0x2f && wh.gap > 0) frog = &wh;
            for (int rr = 0; rr < R && frog; rr++)
                for (int cc = 1; cc <= P; cc++) {
                    const int k = rr * W + cc;
                    const bool door_room = rr == 1 && cc == 1, goal = rr == gr && cc == gc;
                    const int pi = pidx[size_t(k)], sk = sidek[size_t(k)];
                    if ((pi < 0 && sk == 0) || door_room || goal || no_stand[size_t(k)] || shower_at[size_t(k)] || (L == 16 && rr == gr - 1 && cc == gc)) continue;
                    std::vector<uint8_t>& lv = lists[size_t(k)];
                    const size_t q = plain_at(lv);
                    if (q >= lv.size()) continue;
                    bool shower = false;
                    for (int e = 0; e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) shower |= lv[q + 1 + 4 * size_t(e)] == 0x15;
                    if (shower) continue;
                    const double tt = pi >= 0 ? double(pi) / std::max(1, int(path.size()) - 1)
                                              : side_of[size_t(k)] >= 0 ? double(side_of[size_t(k)]) / std::max(1, int(path.size()) - 1) : 0.0;
                    Rng frng{(uint64_t(seed) << 24) ^ 0xf206ull ^ (uint64_t(index) << 8) ^ uint64_t(rr * 16 + cc) ^ (uint64_t(tries) << 44)};
                    int want = (frng.range(0, 99) < 25 + int(45 * tt) + (L == 16 ? 20 : 0)) + (L == 16 && tt > 0.5 && frng.range(0, 2) == 0);
                    if (walkrun_new && !want) {
                        bool any = false;
                        for (int e = 0; e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                            const uint8_t t = lv[q + 1 + 4 * size_t(e)];
                            any |= !(t >= 0x10 && t <= 0x17) && !ends_level(t) && !is_boss(t);
                        }
                        if (!any) want = 1;
                    }
                    if (!want) continue;
                    const std::vector<uint8_t>& m = cb[size_t(k)];
                    auto Bk = [&](int y, int x) { return int(m[size_t(y * kCols + x)]); };
                    bool hole = false;
                    for (int x = 1; x < kCols - 1; x++) hole |= !solid[size_t(Bk(0, x))];
                    const int above = rr >= 1 ? pidx[size_t(k - W)] : -1;
                    const bool climb = hole && !(pi >= 1 && above == pi - 1);
                    std::vector<std::pair<int, int>> spots;
                    for (int f = 2; f < kRows; f++)
                        for (int x = 3; x <= kCols - 4; x++) {
                            if (!solid[size_t(Bk(f, x))] || flg[size_t(Bk(f, x))] != 4) continue;
                            if (climb && f != kRows - 1) continue;
                            if (walkrun_new && walk_run(m, f, x) < (frogwalk_new ? 3 : 2)) continue;
                            const int y = f * 16 - frog->gap;
                            if (y < 16 || !hop_clear([&](int r2, int c2) { return r2 < kRows && c2 < kCols && solid[size_t(Bk(r2, c2))]; }, x * 16, y)) continue;
                            bool ok = true;
                            for (int yy = std::max(1, (y - 36) / 16); yy < f && ok; yy++) ok = Bk(yy, x) == bg;
                            for (int yy = 0; yy < f && ok; yy++) ok = flg[size_t(Bk(yy, x))] != 3;
                            for (int xx = x - 1; xx <= x + 1 && ok; xx++) ok = solid[size_t(Bk(0, xx))] != 0 || !hole;
                            for (int xx = x - 2; xx <= x + 2 && ok; xx++)
                                for (int yy = f - 1; yy <= std::min(kRows - 1, f + 1) && ok; yy++) ok = flg[size_t(Bk(yy, xx))] != 3 || Bk(yy, xx) == ladder_k;
                            if (ok) spots.push_back({y, x * 16});
                        }
                    for (int t = 0; t < 20 && want > 0 && !spots.empty(); t++) {
                        std::vector<std::array<uint8_t, 4>> v;
                        {
                            const size_t q2 = plain_at(lv);
                            for (int e = 0; e < lv[q2] && q2 + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                                const uint8_t* en = &lv[q2 + 1 + 4 * size_t(e)];
                                v.push_back({en[0], en[1], en[2], en[3]});
                            }
                        }
                        auto n_of = [&](int kk) {
                            if (kk < 0 || kk >= R * W) return 0;
                            const std::vector<uint8_t>& l2 = lists[size_t(kk)];
                            const size_t o = plain_at(l2);
                            return o < l2.size() ? int(l2[o]) : 0;
                        };
                        const int n0 = int(v.size()), nl = n_of(k - 1), nr = cc + 1 < W ? n_of(k + 1) : 0;
                        if (n0 >= 6 || n0 + nl >= 10 || n0 + nr >= 10) break;
                        const auto sp = spots[size_t(frng.range(0, int(spots.size()) - 1))];
                        bool clear = true;
                        for (const auto& e : v) clear = clear && !(std::abs(int(e[1]) - sp.first) < 24 && std::abs(int(e[2]) - sp.second) < 24);
                        if (!clear) continue;
                        const size_t q2 = plain_at(lv);
                        const size_t tail = q2 + 1 + 4 * size_t(lv[q2]);
                        lv.insert(lv.begin() + long(tail), {frog->type, uint8_t(sp.first), uint8_t(sp.second), frog->param});
                        lv[q2]++;
                        want--;
                    }
                }
        }
        static const bool seam_new = std::getenv("AK_CASTLE_SEAM_OLD") == nullptr;
        if (dnew && seam_new)
            for (int rr = 0; rr + 1 < R; rr++)
                for (int cc = 1; cc <= P; cc++) {
                    std::vector<uint8_t>& u = cb[size_t(rr * W + cc)];
                    std::vector<uint8_t>& d = cb[size_t((rr + 1) * W + cc)];
                    if (u.size() < size_t(kRows * kCols) || d.size() < size_t(kRows * kCols)) continue;
                    auto U = [&](int y, int x) -> uint8_t& { return u[size_t(y * kCols + x)]; };
                    auto wall_of = [&](const std::vector<uint8_t>& m, int y) {
                        int best = -1, n = 0;
                        for (int x = 0; x < kCols; x++) {
                            const int b = m[size_t(y * kCols + x)];
                            int c = 0;
                            for (int xx = 0; xx < kCols; xx++) c += m[size_t(y * kCols + xx)] == b;
                            if (solid[size_t(b)] && flg[size_t(b)] == 4 && c > n) best = b, n = c;
                        }
                        return best;
                    };
                    const int wu = wall_of(u, kRows - 1), wd = wall_of(d, 0);
                    int nd = 0, nu = 0, no = 0;
                    for (int x = 0; x < kCols; x++) {
                        uint8_t &a = U(kRows - 1, x), &b = d[size_t(x)];
                        if (b == bg && solid[size_t(a)] && wd >= 0) b = uint8_t(wd), nd++;
                        else if (a == bg && solid[size_t(b)] && wu >= 0) a = uint8_t(wu), nu++;
                    }
                    auto hole = [&](int x) { return U(kRows - 1, x) == bg && d[size_t(x)] == bg; };
                    auto over = [&](int x) { return solid[size_t(U(kRows - 2, x))] || solid[size_t(U(kRows - 3, x))]; };
                    int clear = 0;
                    for (int x = 0; x < kCols; x++) clear += hole(x) && !over(x);
                    for (int way : {1, -1})
                        for (int x = way > 0 ? 1 : kCols - 2; x >= 1 && x <= kCols - 2; x += way)
                            if (clear >= 3 && wu >= 0 && wd >= 0 && hole(x) && over(x) && !hole(x - way))
                                U(kRows - 1, x) = uint8_t(wu), d[size_t(x)] = uint8_t(wd), no++;
                    for (int x = 1; x < kCols - 1; x++) {
                        if (!hole(x) || !over(x)) continue;
                        no++;
                        for (int y : {kRows - 2, kRows - 3})
                            if (solid[size_t(U(y, x))]) U(y, x) = uint8_t(bg);
                    }
                    if ((nd || nu || no) && std::getenv("AK_SEAM_DEBUG")) {
                        fprintf(stderr, "seam: seed %u L %d stage %d room %d,%d and under: ceiling %d floor %d over %d\n", unsigned(seed), L, index + 1, rr, cc, nd, nu, no);
                    }
                }
        static const bool entry_new = std::getenv("AK_CASTLE_ENTRY_OLD") == nullptr;
        static const int entry_side = std::getenv("AK_ENTRY_SIDE") ? atoi(std::getenv("AK_ENTRY_SIDE")) : 5;
        if (dnew && entry_new)
            for (int k = 0; k < R * W; k++) {
                const int rr = k / W, cc = k % W;
                if (cc < 1 || (rr == gr && cc == gc) || (L == 16 && rr == gr - 1 && cc == gc)) continue;
                std::vector<uint8_t>& lv = lists[size_t(k)];
                const size_t q = plain_at(lv);
                if (q >= lv.size() || !lv[q]) continue;
                const std::vector<uint8_t>& m = cb[size_t(k)];
                if (m.size() < size_t(kRows * kCols)) continue;
                auto Bk = [&](int y, int x) { return int(m[size_t(y * kCols + x)]); };
                auto open = [&](int y, int x) { return !solid[size_t(Bk(y, x))]; };
                auto near_way = [&](int y, int x, int reach, int hr) {
                    for (int yy = std::max(0, y - 3); yy <= std::min(kRows - 1, y + 2); yy++)
                        if ((x < reach && open(yy, 0)) || (x >= kCols - reach && open(yy, kCols - 1))) return true;
                    for (int xx = std::max(1, x - hr); xx <= std::min(kCols - 2, x + hr); xx++)
                        if ((y >= kRows - 5 && open(kRows - 1, xx) && flg[size_t(Bk(kRows - 1, xx))] != 3) || (y <= 7 && open(0, xx))) return true;
                    return false;
                };
                auto under_hole = [&](int y, int x) {
                    for (int xx = std::max(1, x - 1); xx <= std::min(kCols - 2, x + 1); xx++) {
                        bool clear = true;
                        for (int yy = 0; yy < y && clear; yy++) clear = open(yy, xx);
                        if (clear) return true;
                    }
                    return false;
                };
                auto fly_under = [&](int y) {
                    for (int xx = 1; xx < kCols - 1; xx++) {
                        bool clear = true;
                        for (int yy = 0; yy < y && clear; yy++) clear = open(yy, xx);
                        if (clear) return true;
                    }
                    return false;
                };
                std::vector<uint8_t> keep;
                int n = 0, moved = 0;
                for (int e = 0; e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                    uint8_t en[4] = {lv[q + 1 + 4 * size_t(e)], lv[q + 2 + 4 * size_t(e)], lv[q + 3 + 4 * size_t(e)], lv[q + 4 + 4 * size_t(e)]};
                    const bool trap = (en[0] >= 0x10 && en[0] <= 0x17) || ends_level(en[0]) || is_boss(en[0]) || en[0] == 0x52 || en[0] == 0x57 || en[0] == 0x3d || en[0] == 0x2c;
                    const int x0 = (en[2] + 8) / 16, y0 = std::min(kRows - 1, (en[1] + 8) / 16);
                    const bool near0 = !trap && (near_way(y0, x0, entry_side, 2) || (kind_flies(en[0]) && fly_under(y0)));
                    if (near0 || (!trap && under_hole(y0, x0))) {
                        int best = 1 << 20, by = -1, bx = -1;
                        const Who* frog = nullptr;
                        for (const Who& wh : who)
                            if (is_frog(wh.type) && wh.gap > 0) frog = &wh;
                        const uint8_t was = en[0];
                        for (int go = 0; go < 2 && by < 0; go++) {
                            if (go && (!near0 || !frog || is_frog(was) || (!kind_flies(was) && (n > 0 || e + 1 < lv[q])))) break;
                            if (go) en[0] = frog->type, en[3] = frog->param;
                            int gap = 0;
                            for (const Who& wh : who)
                                if (wh.type == en[0]) gap = wh.gap;
                            for (int lvl = 0; lvl < (near0 ? 2 : 1) && by < 0; lvl++) {
                                const int reach = entry_side, hr = lvl ? 1 : 2;
                                if (near0 && !go && !near_way(y0, x0, reach, hr) && (gap || !fly_under(y0))) { by = en[1], bx = en[2]; break; }
                                for (int x = 2; x <= kCols - 3; x++)
                                    for (int y = 1; y < kRows - 1; y++) {
                                        int ey = y * 16;
                                        if (gap) {
                                            const int fl = y + 1;
                                            ey = fl * 16 - gap;
                                            if (ey < (is_frog(en[0]) ? 52 : 16) || open(fl, x) || flg[size_t(Bk(fl, x))] != 4) continue;
                                            bool ok = true;
                                            for (int yy = std::max(1, is_frog(en[0]) ? (ey - 36) / 16 : ey / 16 - 1); yy < fl && ok; yy++) ok = Bk(yy, x) == bg;
                                            if (!ok || (en[0] == 0x3e && walk_run(m, fl, x) < 3) || (walks(en[0]) && beat_deadly(m, fl, x))) continue;
                                        } else if (Bk(y, x) != bg || Bk(y + 1, x) != bg || Bk(y - 1, x) != bg)
                                            continue;
                                        if (near_way((ey + 8) / 16, x, reach, hr)) continue;
                                        bool ok = true;
                                        for (int j = 0; j < lv[q] && ok; j++)
                                            if (j != e && q + 4 + 4 * size_t(j) < lv.size() + 1)
                                                ok = std::abs(int(lv[q + 2 + 4 * size_t(j)]) - ey) >= 24 || std::abs(int(lv[q + 3 + 4 * size_t(j)]) - x * 16) >= 24;
                                        if (!ok) continue;
                                        const bool under = under_hole((ey + 8) / 16, x);
                                        if ((under && !near0) || (!gap && fly_under((ey + 8) / 16))) continue;
                                        const int d = std::abs(x * 16 - int(en[2])) + 2 * std::abs(ey - int(en[1])) + (under ? 1024 : 0);
                                        if (d < best) best = d, by = ey, bx = x * 16;
                                    }
                            }
                        }
                        if (std::getenv("AK_ENTRY_DEBUG"))
                            fprintf(stderr, "entry: seed %u L %d stage %d room %d,%d: %02x at %d,%d -> %d,%d\n", unsigned(seed), L, index + 1, rr, cc, was, en[2], en[1], bx, by);
                        if (by < 0 && near0) { moved++; continue; }
                        if (by >= 0) en[1] = uint8_t(by), en[2] = uint8_t(bx), moved++;
                        if (by >= 0) lv[q + 1 + 4 * size_t(e)] = en[0], lv[q + 4 + 4 * size_t(e)] = en[3], lv[q + 2 + 4 * size_t(e)] = en[1], lv[q + 3 + 4 * size_t(e)] = en[2];
                    }
                    keep.insert(keep.end(), en, en + 4), n++;
                }
                if (!moved) continue;
                const size_t tail = q + 1 + 4 * size_t(lv[q]);
                std::vector<uint8_t> o(lv.begin(), lv.begin() + long(q));
                o.push_back(uint8_t(n));
                o.insert(o.end(), keep.begin(), keep.end());
                if (tail < lv.size()) o.insert(o.end(), lv.begin() + long(tail), lv.end());
                lv = o;
            }
        auto flame_near = [&](const std::vector<uint8_t>& m, int y, int x, int reach) {
            auto open = [&](int yy, int xx) { return !solid[size_t(m[size_t(yy * kCols + xx)])]; };
            for (int yy = std::max(0, y - 2 - reach); yy <= std::min(kRows - 1, y + 2 + reach); yy++)
                if ((x <= 4 + reach && open(yy, 0)) || (x >= kCols - 5 - reach && open(yy, kCols - 1))) return true;
            for (int xx = std::max(0, x - 2 - reach); xx <= std::min(kCols - 1, x + 2 + reach); xx++)
                if ((open(kRows - 1, xx) && y >= kRows - 6 - reach) || (open(0, xx) && y <= 4 + reach)) return true;
            return false;
        };
        if (dnew && walkrun_new) {
            const Who* fl = nullptr;
            for (const Who& wh : who)
                if (wh.type == 0x57 && wh.gap > 0) fl = &wh;
            for (int rr = 0; rr < R && fl; rr++)
                for (int cc = 1; cc <= P; cc++) {
                    const int k = rr * W + cc;
                    const int pi = pidx[size_t(k)], sk = sidek[size_t(k)];
                    if ((pi < 0 && sk == 0) || (rr == 1 && cc == 1) || (rr == gr && cc == gc) || no_stand[size_t(k)] || shower_at[size_t(k)] || (L == 16 && rr == gr - 1 && cc == gc)) continue;
                    std::vector<uint8_t>& lv = lists[size_t(k)];
                    const size_t q = plain_at(lv);
                    if (q >= lv.size() || lv[q] >= 6) continue;
                    bool any = false;
                    for (int e = 0; e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                        const uint8_t t = lv[q + 1 + 4 * size_t(e)];
                        any |= !(t >= 0x10 && t <= 0x17 && t != 0x15) && !ends_level(t) && !is_boss(t);
                        any |= t == 0x15;
                    }
                    if (any) continue;
                    auto n_of = [&](int kk) {
                        if (kk < 0 || kk >= R * W) return 0;
                        const std::vector<uint8_t>& l2 = lists[size_t(kk)];
                        const size_t o = plain_at(l2);
                        return o < l2.size() ? int(l2[o]) : 0;
                    };
                    if (int(lv[q]) + n_of(k - 1) >= 10 || (cc + 1 < W && int(lv[q]) + n_of(k + 1) >= 10)) continue;
                    const std::vector<uint8_t>& m = cb[size_t(k)];
                    auto Bk = [&](int y, int x) { return int(m[size_t(y * kCols + x)]); };
                    bool hole = false;
                    for (int x = 1; x < kCols - 1; x++) hole |= !solid[size_t(Bk(0, x))];
                    const int above = rr >= 1 ? pidx[size_t(k - W)] : -1;
                    const bool climb = hole && !(pi >= 1 && above == pi - 1);
                    std::vector<std::pair<int, int>> spots;
                    for (int f = 3; f < kRows; f++)
                        for (int x = 3; x <= kCols - 4; x++) {
                            if (!solid[size_t(Bk(f, x))] || flg[size_t(Bk(f, x))] != 4 || Bk(f - 1, x) != bg || Bk(f - 2, x) != bg) continue;
                            if (climb && f != kRows - 1) continue;
                            bool ok = true;
                            for (int xx = x - 1; xx <= x + 1 && ok; xx++) ok = solid[size_t(Bk(0, xx))] != 0 || !hole;
                            for (int xx = x - 2; xx <= x + 2 && ok; xx++)
                                for (int yy = f - 2; yy <= std::min(kRows - 1, f + 1) && ok; yy++) ok = flg[size_t(Bk(yy, xx))] != 3 || Bk(yy, xx) == ladder_k;
                            if (ok && walk_run(m, f, x) < 3) ok = false;
                            const int y = f * 16 - fl->gap;
                            if (ok && y >= 16 && !(entry_new && flame_near(m, std::min(kRows - 1, (y + 8) / 16), x, 0))) spots.push_back({y, x * 16});
                        }
                    if (spots.empty()) continue;
                    Rng qrng{(uint64_t(seed) << 24) ^ 0xf1a57ull ^ (uint64_t(index) << 8) ^ uint64_t(rr * 16 + cc) ^ (uint64_t(tries) << 44)};
                    const auto sp = spots[size_t(qrng.range(0, int(spots.size()) - 1))];
                    const size_t tail = q + 1 + 4 * size_t(lv[q]);
                    lv.insert(lv.begin() + long(tail), {fl->type, uint8_t(sp.first), uint8_t(sp.second), fl->param});
                    lv[q]++;
                }
        }
        static const bool flamespk_new = std::getenv("AK_CASTLE_FLAMESPK_OLD") == nullptr;
        if (dnew && spikes_new)
            for (int rr = 0; rr < R; rr++)
                for (int cc = 1; cc <= P; cc++) {
                    const int k = rr * W + cc;
                    if (no_stand[size_t(k)] || (rr == gr && cc == gc) || (L == 16 && rr == gr - 1 && cc == gc)) continue;
                    std::vector<uint8_t>& lv = lists[size_t(k)];
                    const size_t q = plain_at(lv);
                    if (q >= lv.size()) continue;
                    std::vector<uint8_t> keep;
                    int n = 0;
                    for (int e = 0; e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                        const uint8_t* en = &lv[q + 1 + 4 * size_t(e)];
                        int gp = 0;
                        for (const Who& wh : who)
                            if (wh.type == en[0]) gp = wh.gap;
                        if (flamespk_new && en[0] == 0x57 && gp) {
                            const std::vector<uint8_t>& m = cb[size_t(k)];
                            const int f = (en[1] + gp) / 16, x = en[2] / 16;
                            bool near = false;
                            for (int xx = std::max(0, x - 2); xx <= std::min(kCols - 1, x + 2) && !near; xx++)
                                for (int yy = std::max(0, f - 2); yy <= std::min(kRows - 1, f + 1) && !near; yy++) {
                                    const int t = m[size_t(yy * kCols + xx)];
                                    near = flg[size_t(t)] == 3 && t != ladder_k;
                                }
                            if (near && beat_deadly(m, f, x)) continue;
                            keep.insert(keep.end(), en, en + 4), n++;
                            continue;
                        }
                        if (gp && walks(en[0]) && beat_deadly(cb[size_t(k)], (en[1] + gp) / 16, en[2] / 16)) continue;
                        if (walkrun_new && en[0] == 0x3e && walk_run(cb[size_t(k)], (en[1] + foot3e) / 16, (en[2] + 8) / 16) < 3) continue;
                        keep.insert(keep.end(), en, en + 4), n++;
                    }
                    if (n == lv[q]) continue;
                    const size_t tail = q + 1 + 4 * size_t(lv[q]);
                    std::vector<uint8_t> o(lv.begin(), lv.begin() + long(q));
                    o.push_back(uint8_t(n));
                    o.insert(o.end(), keep.begin(), keep.end());
                    if (tail < lv.size()) o.insert(o.end(), lv.begin() + long(tail), lv.end());
                    lv = o;
                }
        static const bool entry_flame_new = std::getenv("AK_CASTLE_ENTRY_FLAME_OLD") == nullptr;
        if (dnew && entry_flame_new)
            for (int k = 0; k < R * W; k++) {
                std::vector<uint8_t>& lv = lists[size_t(k)];
                const size_t q = plain_at(lv);
                if (q >= lv.size() || !lv[q]) continue;
                const std::vector<uint8_t>& m = cb[size_t(k)];
                if (m.size() < size_t(kRows * kCols)) continue;
                auto Bk = [&](int y, int x) { return int(m[size_t(y * kCols + x)]); };
                std::vector<uint8_t> keep;
                int n = 0;
                for (int e = 0; e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                    const uint8_t* en = &lv[q + 1 + 4 * size_t(e)];
                    if (en[0] == 0x57 || en[0] == 0x3d) {
                        const int reach = en[0] == 0x3d ? 2 : 0;
                        const int x = (en[2] + 8) / 16, y = std::min(kRows - 1, (en[1] + 8) / 16);
                        bool bad = false;
                        for (int yy = std::max(0, y - 2 - reach); yy <= std::min(kRows - 1, y + 2 + reach) && !bad; yy++) {
                            if (x <= 4 + reach && !solid[size_t(Bk(yy, 0))]) bad = true;
                            if (x >= kCols - 5 - reach && !solid[size_t(Bk(yy, kCols - 1))]) bad = true;
                        }
                        const bool side = bad;
                        for (int xx = std::max(0, x - 2 - reach); xx <= std::min(kCols - 1, x + 2 + reach) && !bad; xx++)
                            if ((!solid[size_t(Bk(kRows - 1, xx))] && y >= kRows - 6 - reach) || (!solid[size_t(Bk(0, xx))] && y <= 4 + reach)) bad = true;
                        if (bad && std::getenv("AK_ENTRY_FLAME_DEBUG")) {
                            fprintf(stderr, "  flame %02x at %d,%d (%s)\n", en[0], x, y, side ? "side" : "hole");
                            for (int yy = 0; yy < kRows; yy++) {
                                for (int xx = 0; xx < kCols; xx++) fputc(xx == x && yy == y ? 'F' : solid[size_t(Bk(yy, xx))] ? '#' : '.', stderr);
                                fputc('\n', stderr);
                            }
                        }
                        if (bad) continue;
                    }
                    keep.insert(keep.end(), en, en + 4), n++;
                }
                if (n == lv[q]) continue;
                if (std::getenv("AK_ENTRY_FLAME_DEBUG")) fprintf(stderr, "entry flame: seed %u L %d room %d,%d: %d out\n", unsigned(seed), L, k / W, k % W, int(lv[q]) - n);
                const size_t tail = q + 1 + 4 * size_t(lv[q]);
                std::vector<uint8_t> o(lv.begin(), lv.begin() + long(q));
                o.push_back(uint8_t(n));
                o.insert(o.end(), keep.begin(), keep.end());
                if (tail < lv.size()) o.insert(o.end(), lv.begin() + long(tail), lv.end());
                lv = o;
            }
        chk_empty = chk_weed = chk_spike_runs = chk_spike_rooms = chk_way_rooms = chk_frogs = chk_items = chk_walk_short = chk_walk_box = 0;
        for (int rr = 0; rr < R; rr++)
            for (int cc = 0; cc < W; cc++) {
                const int k = rr * W + cc;
                const std::vector<uint8_t>& lv = lists[size_t(k)];
                const std::vector<uint8_t>& m = cb[size_t(k)];
                const size_t q = plain_at(lv);
                bool any = false;
                for (int e = 0; q < lv.size() && e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                    const uint8_t* en = &lv[q + 1 + 4 * size_t(e)];
                    any |= !(en[0] >= 0x10 && en[0] <= 0x17) && !ends_level(en[0]) && !is_boss(en[0]);
                    chk_frogs += is_frog(en[0]) && cc >= 1;
                    if (en[0] == 0x52 && cc >= 1 && !(rr == gr && cc == gc) && !(L == 16 && rr == gr - 1 && cc == gc)) chk_items++;
                    if (en[0] == 0x3e && cc >= 1 && !no_stand[size_t(k)]) {
                        const int f = (en[1] + foot3e) / 16, x = (en[2] + 8) / 16;
                        const int b = f < kRows && x < kCols ? m[size_t(f * kCols + x)] : 0;
                        const bool box = f < kRows && x < kCols && solid[size_t(b)] && flg[size_t(b)] != 4;
                        if (box) chk_walk_box++;
                        else if (walk_run(m, f, x) < 3) chk_walk_short++;
                        if ((box || walk_run(m, f, x) < 3) && std::getenv("AK_CHECK_WALKRUN")) fprintf(stderr, "walker on %s: seed %u stage %d room %d,%d x %d y %d\n", box ? "a box" : "a short run", seed, index + 1, rr, cc, en[2], en[1]);
                    }
                    if (en[0] == 0x2c && L == 16) {
                        int gp = 8;
                        for (const Who& wh : who)
                            if (wh.type == 0x2c) gp = std::max(8, wh.gap);
                        if (!wet_at(m, en[1], en[2], gp)) {
                            chk_weed++;
                            if (std::getenv("AK_CHECK_WEED")) fprintf(stderr, "weed out of water: seed %u stage %d room %d,%d x %d y %d\n", seed, index + 1, rr, cc, en[2], en[1]);
                        }
                    }
                }
                const bool on = cc >= 1 && (pidx[size_t(k)] >= 0 || sidek[size_t(k)] != 0) && !(rr == 1 && cc == 1);
                if (cc >= 1 && pidx[size_t(k)] >= 0 && spike >= 0) {
                    int runs = 0;
                    for (int y = 1; y < kRows; y++)
                        for (int x = 0; x < kCols; x++)
                            if (m[size_t(y * kCols + x)] == spike && (y == kRows - 1 || solid[size_t(m[size_t((y + 1) * kCols + x)])]) && (x == 0 || m[size_t(y * kCols + x - 1)] != spike)) runs++;
                    chk_way_rooms++, chk_spike_runs += runs, chk_spike_rooms += runs > 0;
                }
                if (on && !any && !(rr == gr && cc == gc) && !shower_at[size_t(k)] && !(L == 16 && rr == gr - 1 && cc == gc)) {
                    chk_empty++;
                    if (std::getenv("AK_CHECK_EMPTY")) fprintf(stderr, "room with no creature: seed %u stage %d room %d,%d (%s)\n", seed, index + 1, rr, cc, sidek[size_t(k)] != 0 ? "side" : "way");
                }
            }
        if (L == 16 && std::getenv("AK_CASTLE_POOLS"))
            for (int rr = 0; rr < R; rr++)
                for (int cc = 0; cc < W; cc++)
                    for (int y = 1; y < kRows; y++)
                        for (int x = 0; x < kCols; x++) {
                            const std::vector<uint8_t>& m = cb[size_t(rr * W + cc)];
                            const int up = m[size_t((y - 1) * kCols + x)];
                            if (m[size_t(y * kCols + x)] == 0x57 && up != 0x56 && up != 0x57)
                                fprintf(stderr, "pool: seed %u stage %d room %d,%d y %d x %d alone\n", seed, index + 1, rr, cc, y, x);
                        }
        const int MR = R * kRows, MC = W * kCols;
        std::vector<uint8_t> so(size_t(MR * MC), 1), de(size_t(MR * MC), 0);
        for (int rr = 0; rr < R; rr++)
            for (int cc = 0; cc < W; cc++)
                for (int y = 0; y < kRows; y++)
                    for (int x = 0; x < kCols; x++) {
                        const size_t i = size_t((rr * kRows + y) * MC + cc * kCols + x);
                        const int b = cb[size_t(rr * W + cc)][size_t(y * kCols + x)];
                        so[i] = solid[size_t(b)] && !(flg[size_t(b)] & 2), de[i] = flg[size_t(b)] == 3;
                    }
        int start = -1;
        for (int x = 1; x < kCols - 1 && start < 0; x++) {
            const int c2 = kCols + x, r2 = kRows + 11;
            if (so[size_t(r2 * MC + c2)] && !so[size_t((r2 - 1) * MC + c2)] && !so[size_t((r2 - 2) * MC + c2)]) start = r2 * MC + c2;
        }
        const Flow f = flow(so, de, MR, MC, start);
        int reached = 0, rooms_n = 0;
        bool reach = false;
        for (int rr = 0; rr < R; rr++)
            for (int cc = 1; cc <= P; cc++) {
                bool any = false;
                for (int y = 0; y < kRows && !any; y++)
                    for (int x = 0; x < kCols && !any; x++) any = f.seen[size_t((rr * kRows + y) * MC + cc * kCols + x)] != 0;
                reached += any, rooms_n++;
                if (rr == gr && cc == gc) reach = any;
            }
        if (std::getenv("AK_CASTLE_DEBUG"))
            fprintf(stderr, "castle try %d: %dx%d, Janken at %d,%d: %d of %d rooms got to; the door's room: right %d up %d down %d\n", tries, P, R, gr, gc, reached,
                    rooms_n, L4(1, 1, 1), L4(1, 1, 2), L4(1, 1, 3));
        if (std::getenv("AK_CASTLE_MAP") && tries == atoi(std::getenv("AK_CASTLE_MAP"))) {
            for (int y = 0; y < MR; y++) {
                for (int x = 0; x < MC; x++) {
                    const size_t i = size_t(y * MC + x);
                    fputc(int(i) == start ? 'S' : f.seen[i] ? 'o' : de[i] ? '^' : so[i] ? '#' : '.', stderr);
                }
                fputc('\n', stderr);
            }
        }
        if (!reach) continue;
        {
            VMap vm;
            vm.R = MR, vm.C = MC, vm.solid = solid, vm.flags = flg, vm.tiles = tiles;
            vm.b.assign(size_t(MR * MC), -1);
            for (int rr = 0; rr < R; rr++)
                for (int cc = 0; cc < W; cc++)
                    for (int y = 0; y < kRows; y++)
                        for (int x = 0; x < kCols; x++) vm.b[size_t((rr * kRows + y) * MC + cc * kCols + x)] = cb[size_t(rr * W + cc)][size_t(y * kCols + x)];
            const int sx = r.at(int(sym::rom_startingPositions) + 2 * (L - 1)), sy = r.at(int(sym::rom_startingPositions) + 2 * (L - 1) + 1);
            std::vector<uint8_t> seen, broken;
            foot_walk(vm, true, false, false, ladder_b, kRows + std::min(kRows - 1, (sy + 24) / 16), sx / 16, seen, broken);
            bool got = false;
            for (int y = 0; y < kRows && !got; y++)
                for (int x = 0; x < kCols && !got; x++) got = seen[size_t((gr * kRows + y) * MC + gc * kCols + x)] != 0;
            if (std::getenv("AK_CASTLE_DEBUG")) fprintf(stderr, "castle try %d: %s on foot\n", tries, got ? "got through" : "not got through");
            if (!got) continue;
            bool out_ok = true;
            for (const auto& [sr, sc] : sides) {
                std::vector<int> at;
                for (int y = 0; y < kRows; y++)
                    for (int x = 1; x < kCols - 1; x++)
                        if (seen[size_t((sr * kRows + y) * MC + sc * kCols + x)]) at.push_back(y * kCols + x);
                if (at.empty()) continue;
                const bool dl = L4(sr, sc, 0) != 0;
                int far = at[0];
                for (int i : at)
                    if (dl ? i % kCols > far % kCols : i % kCols < far % kCols) far = i;
                const std::vector<int> pick{far};
                for (int i : pick) {
                    std::vector<uint8_t> seen2, broken2;
                    foot_walk(vm, true, false, false, ladder_b, sr * kRows + i / kCols, sc * kCols + i % kCols, seen2, broken2);
                    bool g2 = false;
                    for (int y = 0; y < kRows && !g2; y++)
                        for (int x = 0; x < kCols && !g2; x++) g2 = seen2[size_t((gr * kRows + y) * MC + gc * kCols + x)] != 0;
                    if (!g2) {
                        out_ok = false;
                        if (std::getenv("AK_CASTLE_DEBUG")) fprintf(stderr, "castle try %d: stuck in side room %d,%d from %d,%d\n", tries, sc, sr, i / kCols, i % kCols);
                        break;
                    }
                }
                if (!out_ok) break;
            }
            if (!out_ok) continue;
            {
                VMap v2 = vm;
                for (int& b : v2.b)
                    if (b == 2 || b == 3) b = bg;
                auto ends = [&](const VMap& v2, int r0, int c0, std::vector<uint8_t>* where) {
                    std::vector<uint8_t> s2, b2;
                    foot_walk(v2, true, false, false, ladder_b, r0, c0, s2, b2);
                    bool e = false;
                    for (int y = 0; y < kRows && !e; y++)
                        for (int x = 0; x < kCols && !e; x++) e = s2[size_t((gr * kRows + y) * MC + gc * kCols + x)] != 0;
                    if (where) *where = std::move(s2);
                    return e;
                };
                std::vector<uint8_t> w2;
                boxes_go = ends(v2, kRows + std::min(kRows - 1, (sy + 24) / 16), sx / 16, &w2);
                for (int rr = 0; rr < R && boxes_go; rr++)
                    for (int cc = 0; cc < W && boxes_go; cc++) {
                        if (rr == gr && cc == gc) continue;
                        int lo = -1, hi = -1;
                        for (int y = 0; y < kRows; y++)
                            for (int x = 1; x < kCols - 1; x++)
                                if (w2[size_t((rr * kRows + y) * MC + cc * kCols + x)]) lo = y * kCols + x, hi = hi < 0 ? lo : hi;
                        for (int i : {lo, hi})
                            if (i >= 0 && boxes_go && !ends(v2, rr * kRows + i / kCols, cc * kCols + i % kCols, nullptr))
                                boxes_go = !ends(vm, rr * kRows + i / kCols, cc * kCols + i % kCols, nullptr);
                    }
            }
            static const bool ball_easy_old = std::getenv("AK_BALL_EASY_OLD") != nullptr;
            for (int pass = ball_easy_old ? 1 : 0; pass < 2 && ball_k < 0; pass++)
                for (const BallRoom& br : ball_rooms) {
                    std::vector<uint8_t> easy(size_t(MR * MC), 0);
                    for (int y = kRows - 1, n = 0; pass == 0 && y >= 0 && n < 3; y--)
                        for (int x = 1; x < kCols - 1 && n < 3; x++) {
                            const int rr = br.pr * kRows + y, cc = br.pc * kCols + x;
                            if (!seen[size_t(rr * MC + cc)] || easy[size_t(rr * MC + cc)]) continue;
                            std::vector<uint8_t> s2, b2;
                            walk_gentle = true;
                            foot_walk(vm, true, false, false, ladder_b, rr, cc, s2, b2);
                            walk_gentle = false;
                            for (size_t i = 0; i < easy.size(); i++) easy[i] |= s2[i];
                            n++;
                        }
                    std::vector<std::pair<int, int>> ok;
                    const std::vector<uint8_t>& bm = cb[size_t(br.k)];
                    for (const auto& sp : br.spots) {
                        const int f = sp.first / 16 + 1, x = sp.second / 16;
                        const size_t at = size_t((br.rr * kRows + f) * MC + br.cc * kCols + x);
                        if (!seen[at] || (pass == 0 && !easy[at])) continue;
                        if (flg[size_t(bm[size_t((f - 1) * kCols + x)])] == 3 || flg[size_t(bm[size_t((f - 2) * kCols + x)])] == 3) continue;
                        ok.push_back(sp);
                    }
                    for (size_t i = 0; i < ok.size() && ball_k < 0; i++) {
                        const auto& sp = ok[(size_t(std::max(0, ball_pick)) + i) % ok.size()];
                        bool on = pass != 0;
                        if (!on) {
                            std::vector<uint8_t> s2, b2;
                            foot_walk(vm, true, false, false, ladder_b, br.rr * kRows + sp.first / 16 + 1, br.cc * kCols + sp.second / 16, s2, b2);
                            for (int y = 0; y < kRows && !on; y++)
                                for (int x = 0; x < kCols && !on; x++) on = s2[size_t((gr * kRows + y) * MC + gc * kCols + x)] != 0;
                        }
                        if (on) ball_k = br.k, ball_e = {0x52, uint8_t(sp.first), uint8_t(sp.second), 1};
                    }
                    if (ball_k >= 0) break;
                }
            if (std::getenv("AK_BALL_DEBUG")) fprintf(stderr, "ball: seed %u room %d at y %d x %d\n", seed, ball_k, ball_k >= 0 ? ball_e[1] : 0, ball_k >= 0 ? ball_e[2] : 0);
            if (std::getenv("AK_CASTLE_DEBUG") && !ball_rooms.empty())
                fprintf(stderr, "castle try %d: the Telepathy Ball %s\n", tries, ball_k >= 0 ? "placed where the walk got to" : "left out: no place got to");
        }
        found = true;
        static const bool fill2_new = std::getenv("AK_CASTLE_FILL2_OLD") == nullptr;
        if (dnew && fill2_new) {
            const Who *bat = nullptr, *frog = nullptr;
            for (const Who& wh : who) {
                if (!bat && wh.type == 0x20 && kind_flies(wh.type)) bat = &wh;
                if (!frog && wh.type == 0x2f && wh.gap > 0) frog = &wh;
            }
            auto& walk_rooms = castle_walk;
            std::vector<uint8_t> got0;
            bool walked0 = false;
            auto n_of = [&](int kk) {
                if (kk < 0 || kk >= R * W) return 0;
                const std::vector<uint8_t>& l2 = lists[size_t(kk)];
                const size_t o = plain_at(l2);
                return o < l2.size() ? int(l2[o]) : 0;
            };
            for (int rr = 0; rr < R; rr++)
                for (int cc = 1; cc <= P; cc++) {
                    const int k = rr * W + cc;
                    const int pi = pidx[size_t(k)], sk = sidek[size_t(k)];
                    if ((pi < 0 && sk == 0) || (rr == 1 && cc == 1) || (rr == gr && cc == gc) || no_stand[size_t(k)] || shower_at[size_t(k)] || (L == 16 && rr == gr - 1 && cc == gc)) continue;
                    std::vector<uint8_t>& lv = lists[size_t(k)];
                    const size_t q = plain_at(lv);
                    if (q >= lv.size() || lv[q] >= 6) continue;
                    bool any = false;
                    std::vector<std::pair<int, int>> taken;
                    for (int e = 0; e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                        const uint8_t t = lv[q + 1 + 4 * size_t(e)];
                        any |= !(t >= 0x10 && t <= 0x17) && !ends_level(t) && !is_boss(t);
                        any |= t == 0x15;
                        taken.push_back({lv[q + 2 + 4 * size_t(e)], lv[q + 3 + 4 * size_t(e)]});
                    }
                    if (any) continue;
                    if (int(lv[q]) + n_of(k - 1) >= 10 || (cc + 1 < W && int(lv[q]) + n_of(k + 1) >= 10)) continue;
                    auto apart = [&](int y, int x) {
                        for (const auto& [ty, tx] : taken)
                            if (std::abs(ty - y) < 24 && std::abs(tx - x) < 24) return false;
                        return true;
                    };
                    const std::vector<uint8_t>& m = cb[size_t(k)];
                    auto Bk = [&](int y, int x) { return int(m[size_t(y * kCols + x)]); };
                    auto S = [&](int y, int x) { return solid[size_t(Bk(y, x))] != 0; };
                    std::vector<uint8_t> prot(size_t(kRows * kCols), 0);
                    for (int side = 0; side < 2; side++) {
                        const int hr = side ? kRows - 1 : 0;
                        for (int x = 1; x < kCols - 1; x++) {
                            if (S(hr, x)) continue;
                            int h1 = x;
                            while (h1 + 1 < kCols - 1 && !S(hr, h1 + 1)) h1++;
                            const int c0 = std::max(0, x - 1), c1 = std::min(kCols - 1, h1 + 1);
                            for (int c = c0; c <= c1; c++)
                                for (int y = 0; y < kRows; y++) {
                                    bool p2 = h1 - x + 1 < 4 || (side ? y >= kRows - 4 : y <= 3);
                                    if (!side && !p2) {
                                        int land = kRows;
                                        for (int yy = 1; yy < kRows && land == kRows; yy++)
                                            if (S(yy, std::clamp(c, x, h1))) land = yy;
                                        p2 = y >= (entry_new ? 0 : land - 3) && y < land;
                                    }
                                    if (p2) prot[size_t(y * kCols + c)] = 1;
                                }
                            x = h1;
                        }
                    }
                    int door[2][2] = {{kRows, -1}, {kRows, -1}};
                    for (int s = 0; s < 2; s++)
                        for (int y = 1; y < kRows - 1; y++)
                            if (!S(y, s ? kCols - 1 : 0)) door[s][0] = std::min(door[s][0], y), door[s][1] = std::max(door[s][1], y);
                    auto by_door = [&](int y0, int y1, int a, int b) {
                        for (int s = 0; s < 2; s++)
                            if (door[s][1] >= 0 && y1 >= door[s][0] - 2 && y0 <= door[s][1] && (s ? b >= kCols - (entry_new ? entry_side : 4) : a <= (entry_new ? entry_side : 4) - 1)) return true;
                        return false;
                    };
                    Rng xrng{(uint64_t(seed) << 24) ^ 0xf11e2ull ^ (uint64_t(index) << 8) ^ uint64_t(rr * 16 + cc) ^ (uint64_t(tries) << 44)};
                    std::array<uint8_t, 4> put{};
                    bool placed = false;
                    if (bat) {
                        std::vector<std::pair<int, int>> spots;
                        for (int rw = 1; rw + 1 < kRows - 1; rw++)
                            for (int x = 2; x <= kCols - 3; x++) {
                                auto open = [&](int xx) {
                                    return xx >= 0 && xx < kCols && !S(rw, xx) && !S(rw + 1, xx) && flg[size_t(Bk(rw, xx))] != 3 && flg[size_t(Bk(rw + 1, xx))] != 3;
                                };
                                if (!open(x)) continue;
                                int a = x, b = x;
                                while (open(a - 1)) a--;
                                while (open(b + 1)) b++;
                                if (a < 1 || b > kCols - 2 || !S(rw, a - 1) || !S(rw, b + 1) || b - a + 1 < 4 || x == a || x == b) continue;
                                bool ok = !by_door(rw, rw + 1, a, b);
                                for (int xx = a; xx <= b && ok; xx++) ok = !prot[size_t(rw * kCols + xx)] && !prot[size_t((rw + 1) * kCols + xx)];
                                const int y = rw * 16 + 8;
                                if (ok && apart(y, x * 16)) spots.push_back({y, x * 16});
                            }
                        if (!spots.empty()) {
                            const auto sp = spots[size_t(xrng.range(0, int(spots.size()) - 1))];
                            put = {bat->type, uint8_t(sp.first), uint8_t(sp.second), bat->param};
                            placed = true;
                        }
                    }
                    if (!placed && frog && spike >= 0) {
                        std::vector<std::pair<int, int>> spots;
                        for (int f = 2; f < kRows; f++)
                            for (int x = 1; x <= kCols - 2; x++) {
                                if (!S(f, x) || flg[size_t(Bk(f, x))] != 4 || walk_run(m, f, x) < 2) continue;
                                const int y = f * 16 - frog->gap;
                                if (y < 16 || !hop_clear([&](int r2, int c2) { return r2 < kRows && c2 < kCols && S(r2, c2); }, x * 16, y)) continue;
                                bool ok = !by_door(std::max(0, (y - 36) / 16), f, x, x);
                                for (int yy = std::max(0, (y - 36) / 16); yy < f && ok; yy++) ok = !prot[size_t(yy * kCols + x)];
                                for (int yy = std::max(1, (y - 36) / 16); yy < f && ok; yy++) ok = Bk(yy, x) == bg;
                                for (int yy = 0; yy < f && ok; yy++) ok = flg[size_t(Bk(yy, x))] != 3;
                                for (int xx = std::max(0, x - 2); xx <= std::min(kCols - 1, x + 2) && ok; xx++)
                                    for (int yy = f - 1; yy <= std::min(kRows - 1, f + 1) && ok; yy++) ok = flg[size_t(Bk(yy, xx))] != 3 || Bk(yy, xx) == ladder_k;
                                if (ok && apart(y, x * 16)) spots.push_back({f, x});
                            }
                        for (int t = 0; t < 6 && !spots.empty() && !placed; t++) {
                            const int i = xrng.range(0, int(spots.size()) - 1);
                            const auto [f, x] = spots[size_t(i)];
                            spots.erase(spots.begin() + i);
                            const int y = f * 16 - frog->gap;
                            std::vector<std::pair<int, int>> marks;
                            const int Y0 = rr * kRows, X0 = cc * kCols;
                            for (int xx = x - 1; xx <= x + 1; xx++)
                                if (xx >= 0 && xx < kCols && S(f, xx) && !S(f - 1, xx)) marks.push_back({Y0 + f - 1, X0 + xx});
                            for (int yy = std::max(0, (y - 36) / 16); yy < f - 1; yy++) marks.push_back({Y0 + yy, X0 + x});
                            if (!walked0) walk_rooms({}, got0), walked0 = true;
                            std::vector<uint8_t> got;
                            bool ok = walk_rooms(marks, got);
                            for (size_t j = 0; j < got.size() && ok; j++) ok = got[j] || !got0[j];
                            if (!ok) continue;
                            put = {frog->type, uint8_t(y), uint8_t(x * 16), frog->param};
                            placed = true;
                        }
                    }
                    if (!placed) {
                        if (std::getenv("AK_CASTLE_FILL2")) {
                            fprintf(stderr, "fill2: seed %u stage %d room %d,%d: none\n", seed, index + 1, rr, cc);
                            if (std::getenv("AK_CASTLE_FILL2") == std::string("2"))
                                for (int y = 0; y < kRows; y++) {
                                    for (int x = 0; x < kCols; x++) fputc(S(y, x) ? (flg[size_t(Bk(y, x))] == 4 ? '#' : 'B') : flg[size_t(Bk(y, x))] == 3 ? '^' : Bk(y, x) == bg ? '.' : ',', stderr);
                                    fputc('\n', stderr);
                                }
                        }
                        continue;
                    }
                    const size_t tail = q + 1 + 4 * size_t(lv[q]);
                    lv.insert(lv.begin() + long(tail), put.begin(), put.end());
                    lv[q]++;
                    chk_empty--;
                    chk_frogs += is_frog(put[0]);
                    if (std::getenv("AK_CASTLE_FILL2")) fprintf(stderr, "fill2: seed %u stage %d room %d,%d: %02x x %d y %d\n", seed, index + 1, rr, cc, put[0], put[2], put[1]);
                }
        }
        static const bool ghosts_new = std::getenv("AK_CASTLE_GHOSTS_OLD") == nullptr;
        if (dnew && ghosts_new && solid[8] && flg[8] == 5) {
            Rng gt{uint64_t(seed) * 0x9e3779b97f4a7c15ull ^ uint64_t(index + 1) * 0x2545f4914f6cdd1dull ^ 0x6057ull};
            struct Spot { int k, x; };
            std::vector<Spot> spots;
            const int f = kRows - 1;
            std::vector<int> ks;
            for (size_t i = 1; i + 1 < path.size(); i++)
                if (path[i + 1].first >= path[i].first && !(path[i].first == 1 && path[i].second == 1)) ks.push_back(path[i].first * W + path[i].second);
            for (const auto& q : sides) ks.push_back(q.first * W + q.second);
            for (const int k : ks) {
                if (no_stand[size_t(k)] || shower_at[size_t(k)]) continue;
                const std::vector<uint8_t>& m = cb[size_t(k)];
                if (m.size() < size_t(kRows * kCols)) continue;
                auto Bk = [&](int y, int x) { return int(m[size_t(y * kCols + x)]); };
                auto open = [&](int y, int x) { return !solid[size_t(Bk(y, x))]; };
                for (int x = 4; x < kCols - 4; x++) {
                    bool ok = true;
                    for (int xx = x - 1; xx <= x + 1 && ok; xx++) {
                        ok = !open(f, xx) && flg[size_t(Bk(f, xx))] == 4;
                        for (int y = f - 3; y < f && ok; y++) ok = Bk(y, xx) == bg;
                    }
                    for (int xx = std::max(1, x - 2); xx <= std::min(kCols - 2, x + 2) && ok; xx++) {
                        for (int y = f - 3; y <= f && ok; y++) ok = flg[size_t(Bk(y, xx))] != 3;
                    }
                    const std::vector<uint8_t>& lv = lists[size_t(k)];
                    const size_t q = plain_at(lv);
                    for (int e = 0; q < lv.size() && e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() && ok; e++)
                        ok = std::abs(int(lv[q + 3 + 4 * size_t(e)]) - x * 16) >= 24 || lv[q + 2 + 4 * size_t(e)] < 96;
                    if (ok) spots.push_back({k, x});
                }
            }
            for (int i = int(spots.size()) - 1; i > 0; i--) std::swap(spots[size_t(i)], spots[size_t(gt.range(0, i))]);
            std::vector<Spot> put;
            const int want = gt.range(4, 6);
            for (int most = 1; most <= 3 && int(put.size()) < want; most++)
                for (const Spot& sp : spots) {
                    if (int(put.size()) >= want) break;
                    int here = 0;
                    bool near = false;
                    for (const Spot& u : put) here += u.k == sp.k, near |= u.k == sp.k && std::abs(u.x - sp.x) < 2;
                    if (here >= most || near) continue;
                    put.push_back(sp);
                }
            for (const Spot& sp : put) {
                cb[size_t(sp.k)][size_t(f * kCols + sp.x)] = 8;
                if (std::getenv("AK_CASTLE_GHOSTS")) fprintf(stderr, "ghost tile: seed %u stage %d L%d room %d,%d x %d\n", seed, index + 1, L, sp.k / W, sp.k % W, sp.x);
            }
            if (std::getenv("AK_CASTLE_GHOSTS")) fprintf(stderr, "ghost tiles: seed %u stage %d L%d: %zu of %d, spots %zu, rooms %zu\n", seed, index + 1, L, put.size(), want, spots.size(), path.size());
        }
        for (size_t k = 0; k < cb.size() && k < lists.size(); k++) flames_off_boxes(cb[k], lists[k], solid, flg, true);
        static const bool hall_bare = std::getenv("AK_HALL_BARE") != nullptr;
        if (dnew && L == 11 && !hall_bare) {
            Rng ht{uint64_t(seed) * 0x9e3779b97f4a7c15ull ^ uint64_t(index + 1) * 0xd6e8feb86659fd93ull ^ 0x4a11ull};
            const size_t hk = size_t(W + 1);
            std::vector<uint8_t>& m = cb[hk];
            bool bare = plain_at(lists[hk]) == 0 && !lists[hk].empty() && lists[hk][0] == 0;
            for (int y = 1; y < kRows - 1 && bare; y++)
                for (int x = 2; x < kCols - 2 && bare; x++) bare = m[size_t(y * kCols + x)] == bg;
            if (bare) {
                auto row = [&](int y, int x0, int x1, int b) {
                    for (int x = x0; x <= x1; x++) m[size_t(y * kCols + x)] = uint8_t(b);
                };
                const int wall = m[0], rock = 16, bag = 10;
                std::array<uint8_t, 4> who{0x3e, 160, 144, 1};
                switch (ht.range(0, 3)) {
                case 0:
                    row(8, 4, 6, wall), row(5, 8, 11, wall), row(4, 9, 9, 2), row(4, 10, 10, 3), row(4, 11, 11, bag);
                    break;
                case 1:
                    row(8, 3, 4, wall), row(6, 6, 9, wall), row(5, 8, 8, 3), row(8, 11, 12, wall), row(7, 11, 12, bag);
                    who = {0x20, 24, 144, 0};
                    break;
                case 2:
                    row(7, 5, 9, rock), row(7, 7, 7, 2), row(4, 11, 13, wall), row(3, 12, 13, bag);
                    who = {0x2f, 160, 160, 0};
                    break;
                default:
                    row(9, 6, 7, wall), row(10, 6, 7, wall), row(8, 6, 7, bag), row(5, 9, 11, 3), row(5, 10, 10, 2);
                    who[2] = 160;
                }
                lists[hk] = {1, who[0], who[1], who[2], who[3]};
            }
        }
        if (dnew && !std::getenv("AK_POCKETS_OLD")) {
            int brick = -1;
            for (const auto& room : cb)
                for (uint8_t b : room)
                    if (brick < 0 && solid[size_t(b)] && flg[size_t(b)] == 6) brick = b;
            const int gk = gr * W + gc;
            static const bool pocket_walk = std::getenv("AK_POCKET_WALK_OLD") == nullptr;
            std::vector<uint8_t> stood, broke;
            std::vector<std::vector<std::pair<int, uint8_t>>> let(size_t(R * W));
            bool did = true;
            for (int phase = 0; phase < (pocket_walk ? 4 : 1) && did; phase++) {
            did = false;
            if (pocket_walk) {
                VMap vm;
                vm.R = R * kRows, vm.C = W * kCols, vm.solid = solid, vm.flags = flg, vm.tiles = tiles;
                vm.b.assign(size_t(vm.R * vm.C), -1);
                for (int i = 0; i < vm.R * vm.C; i++)
                    vm.b[size_t(i)] = cb[size_t(i / vm.C / kRows * W + i % vm.C / kCols)][size_t(i / vm.C % kRows * kCols + i % vm.C % kCols)];
                foot_walk(vm, true, false, false, L == 11 ? 0xe2 : 0x52, kRows + std::min(kRows - 1, (sy0 + 24) / 16), sx0 / 16, stood, broke);
            }
            for (int k = 0; k < R * W; k++) {
                if (k == gk || (L == 16 && k == (gr - 1) * W + gc) || shower_at[size_t(k)]) continue;
                auto cell = [&](int y, int x) { return size_t((k / W * kRows + y) * W * kCols + k % W * kCols + x); };
                auto at = [&](int y, int x) -> uint8_t& { return cb[size_t(k)][size_t(y * kCols + x)]; };
                auto open = [&](int y, int x) { const uint8_t b = at(y, x); return !solid[b] || (flg[b] >= 6 && (!pocket_walk || broke[cell(y, x)])) || b == 2 || b == 3; };
                std::vector<int> seen_empty(size_t(kRows * kCols), 0);
                for (int round = 0; round < 8; round++) {
                    std::vector<int> part = seen_empty, st;
                    auto fill = [&](int from, int id) {
                        int n = 0;
                        st.assign(1, from), part[size_t(from)] = id;
                        while (!st.empty()) {
                            const int i = st.back(), y = i / kCols, x = i % kCols;
                            st.pop_back(), n++;
                            for (const auto& q : {std::pair{y - 1, x}, {y + 1, x}, {y, x - 1}, {y, x + 1}})
                                if (q.first >= 0 && q.second >= 0 && q.first < kRows && q.second < kCols && !part[size_t(q.first * kCols + q.second)] && open(q.first, q.second))
                                    part[size_t(q.first * kCols + q.second)] = id, st.push_back(q.first * kCols + q.second);
                        }
                        return n;
                    };
                    bool any = false;
                    for (int i = 0; i < kRows * kCols; i++) {
                        const int y = i / kCols, x = i % kCols;
                        if ((y == 0 || x == 0 || y == kRows - 1 || x == kCols - 1) && open(y, x)) {
                            any = true;
                            if (!part[size_t(i)]) fill(i, 1);
                        }
                    }
                    if (!any) break;
                    for (int i = 0; i < (kRows - 1) * kCols && pocket_walk; i++)
                        if (stood[cell(i / kCols + 1, i % kCols)] && !part[size_t(i)] && open(i / kCols, i % kCols)) fill(i, 1);
                    int pocket = 0;
                    for (int i = 0; i < kRows * kCols && !pocket; i++)
                        if (!part[size_t(i)] && open(i / kCols, i % kCols) && [&] {
                                const int n = fill(i, 2);
                                bool air = pocket_walk && n >= 3;
                                for (int q = 0; q < kRows * kCols && air; q++) air = part[size_t(q)] != 2 || at(q / kCols, q % kCols) == bg;
                                return n >= 6 || air;
                            }()) pocket = 1;
                        else if (part[size_t(i)] == 2 && !pocket)
                            for (int& q : part)
                                if (q == 2) q = 3;
                    if (!pocket) break;
                    bool holds = pocket_walk;
                    for (int i = 0; i < kRows * kCols && !holds; i++) {
                        const uint8_t b = at(i / kCols, i % kCols);
                        holds = part[size_t(i)] == 2 && b != bg && (b == 2 || b == 3 || flg[b] >= 6 || flg[b] == 2);
                    }
                    {
                        const std::vector<uint8_t>& v = lists[size_t(k)];
                        const size_t o = v.empty() ? 0 : plain_at(v);
                        for (int i = 0; o < v.size() && i < v[o] && !holds; i++) {
                            const size_t e = o + 1 + 4 * size_t(i);
                            holds = e + 3 < v.size() && part[size_t(std::min(kRows - 1, (v[e + 1] + 8) / 16) * kCols + std::min(kCols - 1, (v[e + 2] + 8) / 16))] == 2;
                        }
                    }
                    if (!holds) {
                        for (int i = 0; i < kRows * kCols; i++)
                            if (part[size_t(i)] == 2) seen_empty[size_t(i)] = 3;
                        continue;
                    }
                    int by = -1, bx = -1, bw = 0;
                    did = true;
                    for (int y = kRows - 2; y >= 2 && by < 0 && brick >= 0 && phase == 0; y--)
                        for (int w = 1; w <= 2 && by < 0; w++)
                            for (int x = 1; x + w < kCols - 0 && by < 0; x++) {
                                bool ok = x - 1 >= 0 && x + w < kCols;
                                for (int yy = y - 1; yy <= y && ok; yy++) {
                                    const int a = part[size_t(yy * kCols + x - 1)], b = part[size_t(yy * kCols + x + w)];
                                    ok = (a == 1 && b == 2) || (a == 2 && b == 1);
                                    for (int q = 0; q < w && ok; q++) ok = solid[at(yy, x + q)] && flg[at(yy, x + q)] == 4;
                                }
                                if (ok) by = y, bx = x, bw = w;
                            }
                    if (std::getenv("AK_POCKETS")) fprintf(stderr, "pocket: seed %u L%d room %d,%d %s row %d col %d\n", seed, L, k / W, k % W, by < 0 ? "left shut" : "let into at", by, bx);
                    if (by >= 0) {
                        for (int yy = by - 1; yy <= by; yy++)
                            for (int q = 0; q < bw; q++) {
                                let[size_t(k)].push_back({yy * kCols + bx + q, at(yy, bx + q)});
                                at(yy, bx + q) = uint8_t(brick);
                                if (pocket_walk) broke[cell(yy, bx + q)] = 1;
                            }
                        continue;
                    }
                    for (const auto& q : let[size_t(k)])
                        if (!broke.empty() && !broke[cell(q.first / kCols, q.first % kCols)]) at(q.first / kCols, q.first % kCols) = q.second;
                    std::vector<uint8_t>& v = lists[size_t(k)];
                    const size_t o = v.empty() ? 0 : plain_at(v);
                    for (int i = o < v.size() ? int(v[o]) - 1 : -1; i >= 0; i--) {
                        const size_t e = o + 1 + 4 * size_t(i);
                        if (e + 3 < v.size() && part[size_t(std::min(kRows - 1, (v[e + 1] + 8) / 16) * kCols + std::min(kCols - 1, (v[e + 2] + 8) / 16))] == 2) v.erase(v.begin() + long(e), v.begin() + long(e + 4)), v[o]--;
                    }
                    for (bool more = pocket_walk; more;) {
                        more = false;
                        for (int i = 0; i < kRows * kCols; i++) {
                            const int y = i / kCols, x = i % kCols;
                            const uint8_t b = at(y, x);
                            if (part[size_t(i)] || !solid[b] || flg[b] < 6 || broke[cell(y, x)]) continue;
                            if ((y > 0 && part[size_t(i - kCols)] == 2) || (y < kRows - 1 && part[size_t(i + kCols)] == 2) || (x > 0 && part[size_t(i - 1)] == 2) || (x < kCols - 1 && part[size_t(i + 1)] == 2))
                                part[size_t(i)] = 2, more = true;
                        }
                    }
                    for (int i = 0; i < kRows * kCols; i++)
                        if (part[size_t(i)] == 2) at(i / kCols, i % kCols) = uint8_t(wall);
                }
            }
            }
        }
        if (dnew && !std::getenv("AK_GAPS_OLD")) {
            const int MC = W * kCols, MR = R * kRows;
            const auto walk = [&](std::vector<uint8_t>& sn) {
                VMap vm;
                vm.R = MR, vm.C = MC, vm.solid = solid, vm.flags = flg, vm.tiles = tiles;
                vm.b.assign(size_t(MR * MC), -1);
                for (int i = 0; i < MR * MC; i++)
                    vm.b[size_t(i)] = cb[size_t(i / MC / kRows * W + i % MC / kCols)][size_t(i / MC % kRows * kCols + i % MC % kCols)];
                std::vector<uint8_t> bk;
                foot_walk(vm, true, false, false, L == 11 ? 0xe2 : 0x52, kRows + std::min(kRows - 1, (sy0 + 24) / 16), sx0 / 16, sn, bk);
            };
            std::vector<uint8_t> sn, s2;
            walk(sn);
            for (int k = 0; k < R * W; k++) {
                if (k == gr * W + gc || (L == 16 && k == (gr - 1) * W + gc) || shower_at[size_t(k)] || (pidx[size_t(k)] < 0 && sidek[size_t(k)] == 0)) continue;
                auto at = [&](int y, int x) -> uint8_t& { return cb[size_t(k)][size_t(y * kCols + x)]; };
                auto open = [&](int y, int x) { return !solid[at(y, x)] && flg[at(y, x)] != 3; };
                auto plain = [&](int y, int x) { return solid[at(y, x)] && flg[at(y, x)] == 4; };
                auto got = [&](const std::vector<uint8_t>& v) {
                    int n = 0;
                    for (int y = 0; y < kRows; y++)
                        for (int x = 0; x < kCols; x++) n += v[size_t((k / W * kRows + y) * MC + k % W * kCols + x)] != 0;
                    return n;
                };
                int miss = 0;
                for (int y = 2; y < kRows; y++)
                    for (int x = 1; x < kCols - 1; x++)
                        miss += plain(y, x) && open(y - 1, x) && open(y - 2, x) && !sn[size_t((k / W * kRows + y) * MC + k % W * kCols + x)];
                if (miss < 2) continue;
                for (int y = kRows - 2; y >= 2; y--)
                    for (int x = 1; x < kCols - 1; x++) {
                        if (!open(y, x) || !plain(y - 1, x) || !plain(y + 1, x) || !open(y, x - 1) || !open(y, x + 1)) continue;
                        const bool low = y + 2 < kRows && plain(y + 2, x);
                        uint8_t& b = at(low ? y + 1 : y - 1, x);
                        const uint8_t was = b;
                        b = uint8_t(bg);
                        walk(s2);
                        if (got(s2) >= got(sn) + 2) {
                            sn = s2;
                            if (std::getenv("AK_POCKETS")) fprintf(stderr, "gap: seed %u L%d room %d,%d opened at row %d col %d\n", seed, L, k / W, k % W, y, x);
                        } else {
                            b = was;
                        }
                    }
                auto local = [&](int r0, int c0, std::vector<uint8_t>& v) {
                    VMap vm;
                    vm.R = kRows, vm.C = kCols, vm.solid = solid, vm.flags = flg, vm.tiles = tiles;
                    vm.b.assign(cb[size_t(k)].begin(), cb[size_t(k)].end());
                    std::vector<uint8_t> bk;
                    foot_walk(vm, true, false, false, L == 11 ? 0xe2 : 0x52, r0, c0, v, bk);
                    return int(std::count_if(v.begin(), v.end(), [](uint8_t q) { return q != 0; }));
                };
                auto left_out = [&](const std::vector<uint8_t>& v) {
                    int n = 0;
                    for (int y = 2; y < kRows; y++)
                        for (int x = 1; x < kCols - 1; x++) n += plain(y, x) && open(y - 1, x) && open(y - 2, x) && !v[size_t(y * kCols + x)];
                    return n;
                };
                int from = -1, across = 0;
                for (int i = 0; i < kRows * kCols; i++)
                    if (sn[size_t((k / W * kRows + i / kCols) * MC + k % W * kCols + i % kCols)]) from = i;
                for (int x = 3; x < kCols - 3; x++) across += open(kRows - 1, x);
                if (from < 0 || across >= 8) continue;
                std::vector<uint8_t> v0, v1, v2;
                const int n0 = local(from / kCols, from % kCols, v0), out0 = left_out(v0);
                if (out0 < 4 || !v0[size_t(from)]) continue;
                int best = -1, most = std::max(3, out0 / 2) - 1;
                for (int y = kRows - 2; y >= 4; y--)
                    for (int x = 1; x < kCols - 1; x++) {
                        if (!plain(y, x) || (!open(y, x - 1) && !open(y, x + 1) && !open(y - 1, x) && !open(y + 1, x))) continue;
                        uint8_t& b = at(y, x);
                        const uint8_t was = b;
                        b = uint8_t(bg);
                        const int more = local(from / kCols, from % kCols, v1) - n0;
                        bool back = more > most;
                        for (int i = 0; i < kRows * kCols && back; i++)
                            if (v1[size_t(i)] && !v0[size_t(i)]) local(i / kCols, i % kCols, v2), back = v2[size_t(from)] != 0;
                        if (back) best = y * kCols + x, most = more;
                        b = was;
                    }
                if (best < 0) continue;
                const uint8_t was = at(best / kCols, best % kCols);
                at(best / kCols, best % kCols) = uint8_t(bg);
                walk(s2);
                if (got(s2) > got(sn)) {
                    sn = s2;
                    if (std::getenv("AK_POCKETS")) fprintf(stderr, "way in: seed %u L%d room %d,%d opened at row %d col %d\n", seed, L, k / W, k % W, best / kCols, best % kCols);
                } else {
                    at(best / kCols, best % kCols) = was;
                }
            }
        }
        static const bool easy_old = std::getenv("AK_CASTLE_EASY") != nullptr;
        if (dnew && !easy_old) {
            Rng xt{uint64_t(seed) * 0x9e3779b97f4a7c15ull ^ uint64_t(index + 1) * 0xe7037ed1a0b428dbull ^ 0x4a4dull};
            const int ladder = L == 11 ? 0xe2 : 0x52;
            const int hang = flg[L == 11 ? 0xe5 : 0x53] == 3 && !solid[L == 11 ? 0xe5 : 0x53] ? (L == 11 ? 0xe5 : 0x53) : -1;
            auto pool = [&](int b) { return L == 16 && b >= 0x55 && b <= 0x57; };
            auto deadly = [&](int b) { return !solid[size_t(b)] && flg[size_t(b)] == 3 && b != ladder; };
            struct Rm { int k; bool climb, pinned; };
            std::vector<Rm> rk;
            int all = 0, sp = 0, cr = 0;
            auto count = [&](int k) {
                all++;
                for (uint8_t b : cb[size_t(k)]) sp += deadly(b) && !pool(b);
                const std::vector<uint8_t>& v = lists[size_t(k)];
                const size_t q = v.empty() ? 0 : plain_at(v);
                if (q < v.size()) cr += v[q];
            };
            for (size_t i = 0; i < path.size(); i++) {
                const int k = path[i].first * W + path[i].second;
                count(k);
                if (i + 1 >= path.size() || shower_at[size_t(k)] || (L == 16 && k == (gr - 1) * W + gc)) continue;
                rk.push_back({k, path[i + 1].first < path[i].first || turn[size_t(k)] >= 0, no_stand[size_t(k)] != 0});
            }
            for (const auto& q : sides) {
                const int k = q.first * W + q.second;
                count(k);
                if (!shower_at[size_t(k)]) rk.push_back({k, false, no_stand[size_t(k)] != 0});
            }
            int need_sp = int(all * (L == 16 ? 2.3 : 2.2)) - sp, need_cr = int(all * (L == 16 ? 2.3 : 1.9)) - cr;
            const std::vector<std::vector<uint8_t>> cb0 = cb, lists0 = lists;
            std::vector<uint8_t> changed(cb.size(), 0);
            auto B = [&](int k, int y, int x) -> uint8_t& { return cb[size_t(k)][size_t(y * kCols + x)]; };
            auto plain = [&](int k, int y, int x) { const int b = B(k, y, x); return solid[size_t(b)] && flg[size_t(b)] == 4; };
            auto air = [&](int k, int y0, int y1, int x0, int x1) {
                for (int y = y0; y <= y1; y++)
                    for (int x = x0; x <= x1; x++)
                        if (y < 0 || x < 0 || x >= kCols || B(k, y, x) != bg) return false;
                return true;
            };
            auto ents_in = [&](int k) {
                std::vector<std::array<int, 3>> e;
                const std::vector<uint8_t>& v = lists[size_t(k)];
                const size_t q = v.empty() ? 0 : plain_at(v);
                for (int i = 0; q < v.size() && i < v[q] && q + 4 + 4 * size_t(i) < v.size(); i++)
                    e.push_back({v[q + 1 + 4 * size_t(i)], v[q + 3 + 4 * size_t(i)], v[q + 2 + 4 * size_t(i)]});
                return e;
            };
            auto near_ent = [&](int k, int x, int y, int dx, int dy) {
                for (const auto& e : ents_in(k))
                    if (std::abs(e[1] - x) < dx && std::abs(e[2] - y) < dy) return true;
                return false;
            };
            struct At { int r, a, w, y; };
            auto shuffled = [&](std::vector<At> v) {
                for (int i = int(v.size()) - 1; i > 0; i--) std::swap(v[size_t(i)], v[size_t(xt.range(0, i))]);
                return v;
            };
            auto spikes_in = [&](int k) {
                int n = 0;
                for (uint8_t b : cb[size_t(k)]) n += deadly(b) && !pool(b);
                return n;
            };
            const int f0 = kRows - 1;
            auto pit_ok = [&](const Rm& r, int a, int w) {
                if (r.pinned || a < 4 || a + w > 12) return false;
                int fresh = 0;
                for (int x = a; x < a + w; x++) {
                    if (B(r.k, f0, x) != spike && !plain(r.k, f0, x)) return false;
                    fresh += B(r.k, f0, x) != spike;
                }
                for (int x : {a - 2, a - 1, a + w, a + w + 1})
                    if (!plain(r.k, f0, x) || !air(r.k, f0 - 2, f0 - 1, x, x)) return false;
                if (!fresh || spikes_in(r.k) + fresh > 8 || !air(r.k, f0 - (w == 2 ? 4 : 5), f0 - 1, a - 1, a + w)) return false;
                for (int x = std::max(0, a - 4); x <= std::min(kCols - 1, a + w + 3); x++)
                    if ((x < a || x >= a + w) && !solid[size_t(B(r.k, f0, x))]) return false;
                for (int x = a - 1; x <= a + w; x++)
                    if (!solid[size_t(B(r.k, 0, x))]) return false;
                for (int x = std::max(1, a - 3); x <= std::min(kCols - 2, a + w + 2); x++)
                    if (!solid[size_t(B(r.k, f0, x))] && !deadly(B(r.k, f0, x))) return false;
                for (const auto& e : ents_in(r.k))
                    if (std::abs(e[1] - (16 * a + 8 * w - 8)) < 8 * w + 16 && std::abs(e[2] - 160) < 40 && e[0] != 0x3e && !is_frog(e[0]) && e[0] != 0x57) return false;
                return true;
            };
            auto clear_floor = [&](const Rm& r, int a, int w) {
                std::vector<uint8_t>& v = lists[size_t(r.k)];
                const size_t q = v.empty() ? 0 : plain_at(v);
                for (int i = q < v.size() ? int(v[q]) - 1 : -1; i >= 0; i--) {
                    const size_t o = q + 1 + 4 * size_t(i);
                    if (o + 3 >= v.size() || std::abs(int(v[o + 2]) - (16 * a + 8 * w - 8)) >= 8 * w + 16 || std::abs(int(v[o + 1]) - 160) >= 40) continue;
                    v.erase(v.begin() + long(o), v.begin() + long(o + 4)), v[q]--, need_cr++;
                }
            };
            auto hung_ok = [&](const Rm& r, int a, int w, int y, bool met) {
                if (r.pinned || r.climb || a < 3 || a + w > 13 || spikes_in(r.k) + w > 8 || !air(r.k, y, y + 3, a, a + w - 1)) return false;
                for (int x = a; x < a + w; x++)
                    if (!plain(r.k, y - 1, x)) return false;
                for (int x = a - 2; x <= a + w + 1; x++)
                    if (!solid[size_t(B(r.k, 0, x))] || (!solid[size_t(B(r.k, f0, x))] && !deadly(B(r.k, f0, x)))) return false;
                int under = 0;
                for (int x = a; x < a + w; x++)
                    for (int yy = y + 4; yy <= std::min(f0, y + 6); yy++)
                        if (solid[size_t(B(r.k, yy, x))]) {
                            under++;
                            break;
                        }
                return (!met || under * 2 >= w) && !near_ent(r.k, 16 * a + 8 * w - 8, 16 * y, 8 * w + 24, 40);
            };
            std::vector<At> pits, hung, high;
            for (int i = 0; i < int(rk.size()); i++) {
                for (int w = 2; w <= 4; w++)
                    for (int a = 4; a + w <= 12; a++)
                        if (pit_ok(rk[size_t(i)], a, w)) pits.push_back({i, a, w, f0});
                for (int y = 1; y <= 6; y++)
                    for (int w = 2; w <= 4; w++)
                        for (int a = 3; a + w <= 13; a++)
                            {
                                if (hang >= 0 && hung_ok(rk[size_t(i)], a, w, y, true)) hung.push_back({i, a, w, y});
                                else if (hang >= 0 && y == 1 && hung_ok(rk[size_t(i)], a, w, y, false)) high.push_back({i, a, w, y});
                            }
            }
            pits = shuffled(pits), hung = shuffled(hung), high = shuffled(high);
            for (size_t p = 0, h = 0; need_sp > 0 && spike >= 0 && (p < pits.size() || h < hung.size());) {
                const bool pit = p < pits.size() && (h >= hung.size() || xt.range(0, 3));
                const At q = pit ? pits[p++] : hung[h++];
                const Rm& r = rk[size_t(q.r)];
                if (pit ? !pit_ok(r, q.a, q.w) : !hung_ok(r, q.a, q.w, q.y, true)) continue;
                if (pit) clear_floor(r, q.a, q.w);
                for (int x = q.a; x < q.a + q.w; x++) {
                    need_sp -= !deadly(B(r.k, q.y, x));
                    B(r.k, q.y, x) = uint8_t(pit ? spike : hang);
                }
                changed[size_t(r.k)] = 1;
            }
            for (size_t h = 0; need_sp > 0 && h < high.size(); h++) {
                const At q = high[h];
                const Rm& r = rk[size_t(q.r)];
                if (!hung_ok(r, q.a, q.w, q.y, false)) continue;
                for (int x = q.a; x < q.a + q.w; x++) B(r.k, q.y, x) = uint8_t(hang), need_sp--;
                changed[size_t(r.k)] = 1;
            }
            auto room_for = [&](const Rm& r) {
                const std::vector<uint8_t>& v = lists[size_t(r.k)];
                const size_t q = v.empty() ? 0 : plain_at(v);
                return !r.climb && !r.pinned && q < v.size() && v[q] < 3;
            };
            auto stand = [&](int k, int f, int x) { return x > 0 && x < kCols - 1 && plain(k, f, x) && air(k, f - 2, f - 1, x, x); };
            auto walk_ok = [&](const Rm& r, int x, int f) {
                if (!room_for(r) || !stand(r.k, f, x)) return false;
                int a = x, b = x;
                while (stand(r.k, f, a - 1)) a--;
                while (stand(r.k, f, b + 1)) b++;
                if (b - a + 1 < (f == f0 ? 6 : 3) || (f == f0 && (x < 6 || x > 9)) || (f != f0 && x != (a + b) / 2)) return false;
                for (int xx = std::max(0, f == f0 ? x - 3 : a - 1); xx <= std::min(kCols - 1, f == f0 ? x + 3 : b + 1); xx++)
                    if (!solid[size_t(B(r.k, 0, xx))] && (f == f0 || f < 7)) return false;
                return !near_ent(r.k, 16 * x, 16 * f - 16, 48, 40);
            };
            auto ring_ok = [&](const Rm& r, int x, int y) {
                if (!room_for(r) || B(r.k, y, x) != bg) return false;
                bool floor = true;
                int open = 0;
                for (int xx = x - 3; xx <= x + 3; xx++) {
                    if (!solid[size_t(B(r.k, 0, xx))]) return false;
                    floor = floor && (solid[size_t(B(r.k, f0, xx))] || deadly(B(r.k, f0, xx)));
                }
                for (int yy = y - 2; yy <= y + 2; yy++)
                    for (int xx = x - 2; xx <= x + 2; xx++) open += !solid[size_t(B(r.k, yy, xx))];
                if (open < 17 || (!floor && y > 4)) return false;
                for (const auto& o : ents_in(r.k))
                    if ((o[0] == 0x3d || o[0] == 0x57) && std::abs(o[1] - 16 * x) < 80) return false;
                return !near_ent(r.k, 16 * x, 16 * y, 40, 32);
            };
            auto flame_ok = [&](const Rm& r, int x) {
                if (!room_for(r) || !air(r.k, f0 - 4, f0 - 1, x - 2, x + 2)) return false;
                for (int xx = x - 3; xx <= x + 3; xx++)
                    if (!plain(r.k, f0, xx) || !solid[size_t(B(r.k, 0, xx))]) return false;
                return !near_ent(r.k, 16 * x, 160, 56, 48);
            };
            std::vector<At> walks, rings, flames;
            for (int i = 0; i < int(rk.size()); i++) {
                for (int f = 4; f <= f0; f++)
                    for (int x = 2; x < kCols - 2; x++)
                        if (walk_ok(rk[size_t(i)], x, f)) walks.push_back({i, x, f == f0 ? 1 : 0, f});
                for (int y = 3; y <= 6; y++)
                    for (int x = 5; x <= 10; x++)
                        if (ring_ok(rk[size_t(i)], x, y)) rings.push_back({i, x, 0, y});
                for (int x = 5; x <= 10; x++)
                    if (flame_ok(rk[size_t(i)], x)) flames.push_back({i, x, 0, f0});
            }
            walks = shuffled(walks), rings = shuffled(rings), flames = shuffled(flames);
            std::stable_partition(walks.begin(), walks.end(), [](const At& q) { return q.w == 0; });
            size_t n[3] = {0, 0, 0};
            const std::vector<At>* of[3] = {&walks, &rings, &flames};
            while (need_cr > 0 && (n[0] < walks.size() || n[1] < rings.size() || n[2] < flames.size())) {
                const int roll = xt.range(0, 9);
                int kind = roll < 5 ? 0 : roll < 8 ? 1 : 2;
                while (n[kind] >= of[kind]->size()) kind = (kind + 1) % 3;
                const At q = (*of[kind])[n[kind]];
                n[kind]++;
                const Rm& r = rk[size_t(q.r)];
                if (kind == 0 ? !walk_ok(r, q.a, q.y) : kind == 1 ? !ring_ok(r, q.a, q.y) : !flame_ok(r, q.a)) continue;
                std::vector<uint8_t>& v = lists[size_t(r.k)];
                const size_t o = plain_at(v);
                const int type = kind == 0 ? 0x3e : kind == 1 ? 0x3d : 0x57, y = kind == 1 ? 16 * q.y : 16 * q.y - 16;
                v.insert(v.begin() + long(o + 1 + 4 * size_t(v[o])), {uint8_t(type), uint8_t(y), uint8_t(16 * q.a), uint8_t(kind == 0 ? 1 : 0)});
                v[o]++, need_cr--;
            }
            const int MR = R * kRows, MC = W * kCols;
            const int sx = r.at(int(sym::rom_startingPositions) + 2 * (L - 1)), sy = r.at(int(sym::rom_startingPositions) + 2 * (L - 1) + 1);
            auto through = [&]() {
                VMap vm;
                vm.R = MR, vm.C = MC, vm.solid = solid, vm.flags = flg, vm.tiles = tiles;
                vm.b.assign(size_t(MR * MC), -1);
                for (int rr = 0; rr < R; rr++)
                    for (int cc = 0; cc < W; cc++)
                        for (int y = 0; y < kRows; y++)
                            for (int x = 0; x < kCols; x++) vm.b[size_t((rr * kRows + y) * MC + cc * kCols + x)] = B(rr * W + cc, y, x);
                for (int pass = 0; pass < (boxes_go ? 2 : 1); pass++) {
                    if (pass)
                        for (int& b : vm.b)
                            if (b == 2 || b == 3) b = bg;
                    auto ends = [&](int r0, int c0, std::vector<uint8_t>* where) {
                        std::vector<uint8_t> s2, b2;
                        foot_walk(vm, true, false, false, ladder_b, r0, c0, s2, b2);
                        bool e = false;
                        for (int y = 0; y < kRows && !e; y++)
                            for (int x = 0; x < kCols && !e; x++) e = s2[size_t((gr * kRows + y) * MC + gc * kCols + x)] != 0;
                        if (where) *where = std::move(s2);
                        return e;
                    };
                    std::vector<uint8_t> w;
                    if (!ends(kRows + std::min(kRows - 1, (sy + 24) / 16), sx / 16, &w)) return false;
                    for (size_t k = 0; k < changed.size(); k++) {
                        if (!changed[k]) continue;
                        const int rr = int(k) / W, cc = int(k) % W;
                        int lo = -1, hi = -1;
                        for (int y = 0; y < kRows; y++)
                            for (int x = 1; x < kCols - 1; x++)
                                if (w[size_t((rr * kRows + y) * MC + cc * kCols + x)]) lo = y * kCols + x, hi = hi < 0 ? lo : hi;
                        if (lo < 0) return false;
                        for (int i : {lo, hi})
                            if (!ends(rr * kRows + i / kCols, cc * kCols + i % kCols, nullptr)) return false;
                    }
                }
                return true;
            };
            int back = 0;
            for (size_t k = 0; !through() && k <= changed.size(); k++) {
                while (k < changed.size() && !changed[k]) k++;
                if (k >= changed.size()) break;
                cb[k] = cb0[k], lists[k] = lists0[k], changed[k] = 0, back++;
            }
            if (std::getenv("AK_CASTLE_HARD")) fprintf(stderr, "castle harder: seed %u stage %d L%d rooms %d, spikes short %d, creatures short %d, rooms put back %d\n", seed, index + 1, L, all, need_sp, need_cr, back);
        }
        if (std::getenv("AK_CASTLE_REACH")) {
            const int MR = R * kRows, MC = W * kCols;
            VMap vm;
            vm.R = MR, vm.C = MC, vm.solid = solid, vm.flags = flg, vm.tiles = tiles;
            vm.b.assign(size_t(MR * MC), -1);
            for (int i = 0; i < MR * MC; i++)
                vm.b[size_t(i)] = cb[size_t(i / MC / kRows * W + i % MC / kCols)][size_t(i / MC % kRows * kCols + i % MC % kCols)];
            std::vector<uint8_t> sn, bk;
            foot_walk(vm, true, false, false, L == 11 ? 0xe2 : 0x52, kRows + std::min(kRows - 1, (sy0 + 24) / 16), sx0 / 16, sn, bk);
            for (int k = 0; k < R * W; k++) {
                fprintf(stderr, "reach %u %d %d %d %d %d %d ", seed, index + 1, L, k / W, k % W, pidx[size_t(k)], sidek[size_t(k)]);
                for (int i = 0; i < kRows * kCols; i++) {
                    const size_t g = size_t((k / W * kRows + i / kCols) * MC + k % W * kCols + i % kCols);
                    const int b = vm.b[g];
                    fprintf(stderr, "%c%c", b == (L == 11 ? 0xe2 : 0x52) ? 'H' : solid[size_t(b)] ? "##?^#Gbo"[flg[size_t(b)]] : b == bg ? '.' : "::?^::bo"[flg[size_t(b)]], sn[g] ? '1' : '0');
                }
                fprintf(stderr, "\n");
            }
        }
        if (std::getenv("AK_CASTLE_SIDES"))
            { fprintf(stderr, "castle sides L%d seed %u: %zu\n", L, seed, sides.size()); for (const auto& q : sides) fprintf(stderr, "castle side %d %d%s\n", q.second, q.first, sidek[size_t(q.first * W + q.second)] == 1 ? " end" : ""); }
        {
            char ln[96];
            route = std::to_string(L) + "\nhall 1 1 0 0 255 191\n";
            for (size_t i = 0; i < path.size(); i++) {
                if (i > 0 && path[i].first == path[i - 1].first - 1) {
                    const int pr = path[i - 1].first, pc = path[i - 1].second, tn = turn[size_t(pr * W + pc)];
                    if (tn >= 0) {
                        static const int kLedge[5][3] = {{10, 2, 3}, {8, 4, 6}, {6, 8, 10}, {4, 12, 14}, {2, 3, 9}};
                        const bool flip = !(pr == 1 && pc == 1) && tn == 1;
                        for (const auto& lg : kLedge) {
                            const int a = flip ? kCols - 1 - lg[2] : lg[1], b = flip ? kCols - 1 - lg[1] : lg[2];
                            snprintf(ln, sizeof ln, "ledge%d %d %d %d %d %d %d\n", lg[0], pc, pr, 16 * a - 6, 16 * lg[0] - 32, 16 * (b + 1) + 4, 16 * lg[0] - 18);
                            route += ln;
                        }
                    }
                }
                if (i + 1 < path.size() || L == 16) snprintf(ln, sizeof ln, "room%zu %d %d 0 0 255 191\n", i, path[i].second, path[i].first);
                else snprintf(ln, sizeof ln, "goal %d %d 122 136 134 160\n", path[i].second, path[i].first);
                route += ln;
            }
            if (L == 16) {
                const int c0 = path.back().second, r0 = path.back().first;
                const char* steps[] = {"his_match %d %d 0 0 255 191 C215 1\n", "won %d %d 0 0 255 191 C3BA 14\n",
                                       "his_head_hit_once %d %d 120 96 180 160 C3A2 1\n", "his_head_hit_twice %d %d 120 96 180 160 C3A2 2\n",
                                       "his_fight_won %d %d 0 0 255 191 C3BA 15\n", "his_ladder %d %d 0 0 255 191 C3BA 20\n"};
                for (const char* st : steps) snprintf(ln, sizeof ln, st, c0, r0), route += ln;
                snprintf(ln, sizeof ln, "up_it %d %d 0 0 255 191\n", c0, r0 - 1), route += ln;
            }
        }
        if (const char* rf = std::getenv("AK_CASTLE_ROUTE"))
            if (FILE* fr = fopen(rf, "wx")) {
                fputs(route.c_str(), fr);
                fclose(fr);
            }
    }
    if (!found) {
        if (err) *err = "no castle came together";
        return false;
    }
    const int W = P + 2, xc = W - 1, yc = xc;
    const std::vector<uint8_t> filler(size_t(kRows * kCols), uint8_t(wall));
    std::vector<uint8_t> bk(0x4000, 0);
    const uint16_t base = 0x8000;
    const uint16_t rows_t = base, cols_t = uint16_t(base + 2 * (yc + 1));
    size_t at = 2 * size_t(yc + 1) + 2 * size_t(W);
    auto put16 = [&](size_t o, uint16_t v) { bk[o] = uint8_t(v & 0xff), bk[o + 1] = uint8_t(v >> 8); };
    const size_t rowlists = at;
    at += 2 * size_t(yc + 1) * size_t(W);
    const size_t collists = at;
    at += 2 * size_t(W) * size_t(yc + 1);
    std::vector<std::vector<uint8_t>> scr_of(size_t((yc + 1) * W));
    for (int rr = 0; rr <= yc; rr++)
        for (int cc = 0; cc < W; cc++) scr_of[size_t(rr * W + cc)] = rr < R ? cb[size_t(rr * W + cc)] : filler;
    std::vector<std::vector<uint8_t>> packed_scr;
    std::vector<uint16_t> packed_at, where(size_t((yc + 1) * W), 0);
    for (size_t i = 0; i < scr_of.size(); i++) {
        int have = -1;
        for (size_t m = 0; m < packed_scr.size(); m++)
            if (packed_scr[m] == scr_of[i]) have = int(m);
        if (have < 0) {
            std::vector<uint8_t> p;
            pack(scr_of[i].data(), kRows * kCols, p);
            if (at + p.size() > bk.size()) {
                if (err) *err = "the castle's rooms don't fit a bank";
                return false;
            }
            packed_scr.push_back(scr_of[i]);
            packed_at.push_back(uint16_t(base + at));
            std::copy(p.begin(), p.end(), bk.begin() + long(at));
            at += p.size();
            have = int(packed_scr.size()) - 1;
        }
        where[i] = packed_at[size_t(have)];
    }
    for (int rr = 0; rr <= yc; rr++) {
        put16(size_t(rows_t - base) + 2 * size_t(rr), uint16_t(base + rowlists + 2 * size_t(rr * W)));
        for (int cc = 0; cc < W; cc++) put16(rowlists + 2 * size_t(rr * W + cc), where[size_t(rr * W + cc)]);
    }
    for (int cc = 0; cc < W; cc++) {
        put16(size_t(cols_t - base) + 2 * size_t(cc), uint16_t(base + collists + 2 * size_t(cc * (yc + 1))));
        for (int rr = 0; rr <= yc; rr++) put16(collists + 2 * size_t(cc * (yc + 1) + rr), where[size_t(rr * W + cc)]);
    }
    const int nl = (yc + 1) * xc + 1;
    const int e0 = 3 * 0x4000 - kEntityRoom;
    const uint16_t ea = uint16_t(0x8000 + (e0 & 0x3fff));
    auto list_at = [&](int i) -> std::vector<uint8_t> {
        const int rr = i / xc, cc = i % xc;
        if (rr < R && cc >= 1) return lists[size_t(rr * W + cc)];
        if (cc == 0 && rr < R && rr == 1) return lists[size_t(rr * W)];
        return {0};
    };
    auto list_out = [&](int i) {
        std::vector<uint8_t> v = list_at(i);
        if (!(L == 16 && i / xc == gr - 1 && i % xc == gc)) strip_banned(v);
        if (ball_k >= 0 && i / xc < R && i % xc >= 1 && (i / xc) * W + i % xc == ball_k) {
            const size_t q = plain_at(v);
            if (q < v.size() && v[q] < 9) {
                const size_t tail = q + 1 + 4 * size_t(v[q]);
                v.insert(v.begin() + long(std::min(tail, v.size())), ball_e.begin(), ball_e.end());
                v[q]++;
            }
        }
        return v;
    };
    std::vector<std::vector<uint8_t>> made;
    std::vector<uint16_t> made_at;
    static const uint8_t kCrown[14] = {4, 0x64, 0, 0, 8, 8, 1, 0x88, 9, 0x89, 1, 0x8a, 9, 0x8b};
    for (int i = 0; i < nl; i++) {
        const std::vector<uint8_t> v = list_out(i);
        if (std::find(made.begin(), made.end(), v) == made.end()) made.push_back(v);
    }
    std::vector<std::pair<size_t, size_t>> space;
    space.push_back({size_t(e0) + 2 * size_t(nl) + (L == 16 ? sizeof kCrown : 0), size_t(3 * 0x4000)});
    for (const auto& sp : list_space(r)) space.push_back(sp);
    if (space[0].first > space[0].second) {
        if (err) *err = "the castle's enemies don't fit";
        return false;
    }
    uint16_t crown_desc = 0;
    {
        for (const auto& v : made) {
            const size_t q = list_put(space, v.size());
            if (!q) {
                if (err) *err = "the castle's enemies don't fit";
                return false;
            }
            made_at.push_back(uint16_t(0x8000 + (q & 0x3fff)));
            std::copy(v.begin(), v.end(), rom.begin() + long(q));
        }
        if (L == 16) {
            const size_t q = size_t(e0) + 2 * size_t(nl);
            crown_desc = uint16_t(ea + (q - size_t(e0)));
            std::copy(std::begin(kCrown), std::end(kCrown), rom.begin() + long(q));
        }
        for (int i = 0; i < nl; i++) {
            const std::vector<uint8_t> v = list_out(i);
            const size_t m = size_t(std::find(made.begin(), made.end(), v) - made.begin());
            rom[size_t(e0) + 2 * size_t(i)] = uint8_t(made_at[m] & 0xff), rom[size_t(e0) + 2 * size_t(i) + 1] = uint8_t(made_at[m] >> 8);
        }
    }
    std::copy(bk.begin(), bk.end(), rom.begin() + long(kLayoutBank) * 0x4000);
    rom[size_t(d)] = uint8_t(0x80 | kLayoutBank);
    rom[size_t(d) + 1] = uint8_t(rows_t & 0xff), rom[size_t(d) + 2] = uint8_t(rows_t >> 8);
    rom[size_t(d) + 3] = uint8_t(cols_t & 0xff), rom[size_t(d) + 4] = uint8_t(cols_t >> 8);
    rom[size_t(d) + 5] = 1, rom[size_t(d) + 6] = 1;
    rom[size_t(d) + 7] = uint8_t(xc), rom[size_t(d) + 8] = uint8_t(yc);
    rom[size_t(d) + 9] = 0x80;
    if (L == 16) {
        for (int i = 0; i < 7; i++) rom[size_t(sym::rom_craggLakeMetatileDeletes) + size_t(i)] = 0;
        rom[size_t(sym::rom_craggLakeMetatileDeletes) + 7] = 0xff;
    } else {
        for (int i = 0; i < 5; i++) rom[size_t(sym::rom_radactianCastleMetatileDeletes) + size_t(i)] = 0;
        rom[size_t(sym::rom_radactianCastleMetatileDeletes) + 5] = 0xff;
    }
    const size_t ep = size_t(sym::rom_entitiesDescriptorsPointers) + 2 * size_t(L - 1);
    rom[ep] = uint8_t(ea & 0xff), rom[ep + 1] = uint8_t(ea >> 8);
    floaters = 0;
    for (int rr = 0; rr < R; rr++)
        for (int cc = 1; cc <= P; cc++) {
            const std::vector<uint8_t>& lv = lists[size_t(rr * W + cc)];
            const std::vector<uint8_t>& m = cb[size_t(rr * W + cc)];
            const size_t q = plain_at(lv);
            for (int e = 0; q < lv.size() && e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                const uint8_t* en = &lv[q + 1 + 4 * size_t(e)];
                int gp = 0;
                for (const Who& wh : who)
                    if (wh.type == en[0]) gp = wh.gap;
                const int f = (en[1] + gp) / 16, x = en[2] / 16;
                if (gp && (f >= kRows || x >= kCols || !solid[size_t(m[size_t(f * kCols + x)])])) floaters++;
            }
        }
    if (L == 16 && !std::getenv("AK_JANKEN_OLD")) {
        const size_t st = size_t(sym::rom_opponentSettings) + 12;
        const size_t at = size_t(rom[st] | rom[st + 1] << 8);
        Rng jt{uint64_t(seed) * 0x9e3779b97f4a7c15ull ^ uint64_t(index + 1) * 0xa0761d6478bd642full ^ 0x7a2ull};
        uint8_t hands[32];
        const int first = jt.range(0, 2);
        for (int i = 0; i < 32; i++) hands[i] = uint8_t((first + i) % 3);
        for (int i = 31; i > 0; i--) std::swap(hands[i], hands[jt.range(0, i)]);
        if (at + 32 <= 0x8000) std::copy(hands, hands + 32, rom.begin() + long(at));
    }
    if (out) {
        out->level = L;
        out->screens = P * R;
        out->joins = P * R;
        out->castle = L;
        out->floating = floaters;
        out->empty_rooms = chk_empty, out->dry_weed = chk_weed;
        out->frogs = chk_frogs, out->items = chk_items, out->walk_short = chk_walk_short, out->walk_box = chk_walk_box;
        out->spike_runs = chk_spike_runs, out->spike_rooms = chk_spike_rooms, out->way_rooms = chk_way_rooms;
        out->crown_desc = crown_desc;
        out->route = route;
        out->boxes_go = boxes_go;
        out->room_boxes.clear();
        static const bool bags_back = std::getenv("AK_BAGS_BACK") != nullptr;
        if ((boxes_go || !bags_back) && W <= 8 && R <= 6) {
            out->room_boxes.resize(48);
            for (int rr = 0; rr < R; rr++)
                for (int cc = 0; cc < W; cc++)
                    for (int want : {boxes_go ? 2 : -1, boxes_go ? 3 : -1, bags_back ? -1 : 10})
                        for (int i = 0; i < kRows * kCols; i++) {
                            std::vector<uint8_t>& rb = out->room_boxes[size_t(rr * 8 + cc)];
                            if (scr_of[size_t(rr * W + cc)][size_t(i)] == want && rb.size() < 15) rb.push_back(uint8_t(i));
                        }
        }
        if (std::getenv("AK_BOXES_DEBUG")) {
            fprintf(stderr, "boxes: seed %u stage %d go %d", seed, index + 1, boxes_go ? 1 : 0);
            for (size_t k = 0; k < out->room_boxes.size(); k++) {
                if (!out->room_boxes[k].empty()) fprintf(stderr, " | %d,%d:", int(k % 8), int(k / 8));
                for (uint8_t i : out->room_boxes[k]) fprintf(stderr, " %02x%s", i, scr_of[k / 8 * size_t(W) + k % 8][i] == 2 ? "?" : "");
            }
            fputc('\n', stderr);
        }
        out->summary = "level " + std::to_string(L) + " tiles, a castle of " + std::to_string(P) + " x " + std::to_string(R) + " rooms, " + std::to_string(way) + " on the way through (made in " + std::to_string(tries) +
                       (tries == 1 ? " try" : " tries") + (L == 16 ? "), Janken the Great's room at " : "), the rice ball's room at ") + std::to_string(gc) + "," + std::to_string(gr);
    }
    return true;
}
}

namespace {
void mirror_blocks(std::vector<uint8_t>& rom, uint16_t meta, const std::vector<uint8_t>& grid, int& turned, int& unturned) {
    constexpr size_t B5 = 5 * 0x4000;
    auto w = [&](size_t o) { return uint16_t(rom[o] | rom[o + 1] << 8); };
    auto at = [&](uint16_t p) { return B5 + (p & 0x3fff); };
    const size_t ta = at(meta), tb = B5 + 0x200;
    std::vector<uint8_t> useA(0x4000, 0), useB(0x4000, 0);
    for (int i = 0; i < 256; i++) {
        for (size_t k = 0; k < 8; k++) useA[(at(w(ta + 2 * size_t(i))) - B5 + k) & 0x3fff] = 1;
        for (size_t k = 0; k < 8; k++) useB[(at(w(tb + 2 * size_t(i))) - B5 + k) & 0x3fff] = 1;
    }
    std::vector<std::pair<size_t, size_t>> free;
    for (size_t o = 0x400; o < 0x4000;) {
        if (useB[o] && !useA[o]) {
            size_t e = o;
            while (e < 0x4000 && useB[e] && !useA[e]) e++;
            free.push_back({o, e});
            o = e;
        } else o++;
    }
    {
        size_t e = 0x4000;
        while (e > 0x400 && rom[B5 + e - 1] == 0xff && !useA[e - 1]) e--;
        if (0x4000 - e >= 8) free.push_back({e, 0x4000});
    }
    std::vector<uint8_t> used(256, 0);
    for (uint8_t b : grid) used[b] = 1;
    std::vector<uint16_t> ptr(256);
    for (int i = 0; i < 256; i++) ptr[size_t(i)] = w(ta + 2 * size_t(i));
    for (int i = 0; i < 256; i++) {
        if (!used[size_t(i)]) continue;
        const size_t o = at(ptr[size_t(i)]);
        uint8_t m[8];
        const uint16_t ws[4] = {w(o), w(o + 2), w(o + 4), w(o + 6)};
        if (i < 0x22 && (((ws[0] | ws[1] | ws[2] | ws[3]) & 0xe000) || ((ws[0] & 0x1ff) == (ws[1] & 0x1ff) && (ws[2] & 0x1ff) == (ws[3] & 0x1ff))))
            continue;
        const uint16_t mw[4] = {uint16_t(ws[1] ^ 0x200), uint16_t(ws[0] ^ 0x200), uint16_t(ws[3] ^ 0x200), uint16_t(ws[2] ^ 0x200)};
        for (int k = 0; k < 4; k++) m[2 * k] = uint8_t(mw[k] & 0xff), m[2 * k + 1] = uint8_t(mw[k] >> 8);
        if (std::equal(m, m + 8, rom.begin() + long(o))) continue;
        bool got = false;
        for (int j = 0; j < 256 && !got; j++) {
            const size_t oj = at(w(ta + 2 * size_t(j)));
            if (std::equal(m, m + 8, rom.begin() + long(oj))) ptr[size_t(i)] = uint16_t(0x8000 | (oj - B5)), got = true;
        }
        for (auto& f : free)
            if (!got && f.second - f.first >= 8) {
                std::copy(m, m + 8, rom.begin() + long(B5 + f.first));
                ptr[size_t(i)] = uint16_t(0x8000 | f.first);
                f.first += 8, got = true;
            }
        got ? turned++ : unturned++;
    }
    for (int i = 0; i < 256; i++) rom[tb + 2 * size_t(i)] = uint8_t(ptr[size_t(i)] & 0xff), rom[tb + 2 * size_t(i) + 1] = uint8_t(ptr[size_t(i)] >> 8);
}
}

bool make_stage(std::vector<uint8_t>& rom, uint32_t seed, int index, Stage* out, std::string* err, bool arena, int water_level, bool finale) {
    if (rom.size() < size_t(kLayoutBank + 1) * 0x4000) {
        if (err) *err = "the ROM image has no room past 128 KB";
        return false;
    }
    if (finale && !arena && !std::getenv("AK_CASTLE_ROW")) return make_castle(rom, seed, index, out, err);
    if (!finale && !arena && water_level == 0 && vertical_stage(seed, index)) return make_vertical(rom, seed, index, out, err);
    if (!finale && !arena && water_level == 0 && (castle_stage(seed, index) || std::getenv("AK_CASTLE_STAGE"))) return make_castle(rom, seed, index, out, err, 11);
    Rng rng{(uint64_t(seed) << 20) ^ uint64_t(index) * 0x2545f4914f6cdd1dull};
    const std::vector<int>& lv = source_levels();
    const int theme = arena ? int(seed % 4) : 0;
    const int castle = theme == 2 ? (seed / 4 % 2 ? 16 : 11) : finale ? 16 : 0;
    const int style = [&] {
        if (const char* e = std::getenv("AK_STYLE")) return atoi(e);
        const uint32_t hh = (seed * 0x9e3779b1u) ^ (uint32_t(index) * 0x85ebca6bu) ^ 0xc2b2ae35u;
        const int st = int(((hh ^ (hh >> 16)) * 0x27d4eb2du >> 28) % 4);
        return st == 1 && (arena ? arena_land_level(seed, index) : stage_level(seed, index)) == 7 ? 2 : st;
    }();
    static const int kWater[3] = {3, 5, 9};
    int water = theme == 3 ? kWater[seed / 4 % 3] : 0;
    if (const char* e = getenv("AK_ARENA_WATER"); e && arena) water = atoi(e);
    if (!arena && water_level) water = water_level;
    const bool boat = !arena && !castle && !finale && water_level == 9 && boat_stage(seed, index);
    int level = castle ? castle : water ? water : arena ? arena_land_level(seed, index) : stage_level(seed, index);
    if (const char* e = getenv("AK_ARENA_LEVEL"); e && arena && !castle && !water) level = atoi(e);
    const bool walled = false;
    int wall_a = -1, wall_b = -1;
    (void)lv;
    const Rom r{rom};
    Source s;
    if (!read_source(r, level, s, err, castle ? int(seed / 8 % 3) + 1 : water ? (water == 3 ? 0 : 1) : -1)) return false;
    const bool nurari = level == 4 && !arena && !water && !castle;
    if (nurari) s.solid[0x7d] = 1, s.tiles[0x7d] = 0xf;

    const int SC = s.cols();
    auto flag = [&](int b) { return int(s.flags[size_t(b)]); };
    auto invisible = [&](int b, int bgb) {
        for (int i = 0; i < 4; i++) {
            const int t = s.words[size_t(b * 4 + i)] & 0x1ff;
            bool in_bg = false;
            for (int k = 0; k < 4; k++) in_bg |= t == (s.words[size_t(bgb * 4 + k)] & 0x1ff);
            if (!in_bg) return false;
        }
        return true;
    };
    std::vector<int> cnt(256, 0);
    for (int c = 0; c < SC; c++)
        for (int r = 0; r < 4; r++) cnt[s.at(r, c)]++;
    const int bg = int(std::max_element(cnt.begin(), cnt.end()) - cnt.begin());
    std::vector<uint8_t> terr(size_t(kRows) * size_t(SC), 0);
    {
        std::vector<int> st;
        for (int c = 0; c < SC; c++)
            if (s.solid[s.at(kRows - 1, c)]) terr[size_t((kRows - 1) * SC + c)] = 1, st.push_back((kRows - 1) * SC + c);
        while (!st.empty()) {
            const int i = st.back();
            st.pop_back();
            const int r = i / SC, c = i % SC;
            const int nb[4][2] = {{r - 1, c}, {r + 1, c}, {r, c - 1}, {r, c + 1}};
            for (auto& n : nb)
                if (n[0] >= 0 && n[0] < kRows && n[1] >= 0 && n[1] < SC && !terr[size_t(n[0] * SC + n[1])] &&
                    s.solid[s.at(n[0], n[1])] && !(flag(s.at(n[0], n[1])) & 2) &&
                    (!nurari || s.at(n[0], n[1]) == 0x7d || s.at(n[0], n[1]) == 0x7e || s.at(n[0], n[1]) == 0x8f))
                    terr[size_t(n[0] * SC + n[1])] = 1, st.push_back(n[0] * SC + n[1]);
        }
    }
    std::vector<int> ground, pitb;
    std::vector<int> freq(256, 0);
    int pit_row = kRows;
    for (int r = 0; r < kRows; r++)
        for (int c = 0; c < SC; c++) {
            const int b = s.at(r, c);
            freq[size_t(b)]++;
            if (r >= kRows - 3 && !s.solid[size_t(b)] && flag(b) == 3) {
                if (std::find(pitb.begin(), pitb.end(), b) == pitb.end()) pitb.push_back(b);
                pit_row = std::min(pit_row, r);
            }
        }
    std::vector<uint16_t> H(65536, 0), V(65536, 0);
    for (int r = 0; r < kRows; r++)
        for (int c = 0; c < SC; c++) {
            if (c + 1 < SC) H[size_t(s.at(r, c) * 256 + s.at(r, c + 1))]++;
            if (r + 1 < kRows) V[size_t(s.at(r, c) * 256 + s.at(r + 1, c))]++;
        }
    auto top_of = [&](int c) {
        int r = kRows - 1;
        while (r >= 0 && terr[size_t(r * SC + c)]) r--;
        return r == kRows - 1 ? kRows : r + 1;
    };
    struct SrcPit {
        int c0, w, top;
    };
    std::vector<SrcPit> src_pits;
    for (int c = 1; c < SC - 1;) {
        if (top_of(c) < kRows) {
            c++;
            continue;
        }
        int e = c;
        while (e < SC && top_of(e) >= kRows) e++;
        if (e < SC && top_of(c - 1) < kRows && top_of(e) < kRows)
            src_pits.push_back({c, e - c, std::min(top_of(c - 1), top_of(e))});
        c = e + 1;
    }
    auto pot_col = [&](int c) {
        const int k = c / kCols;
        return water == 3 && k < int(s.lists.size()) && !s.lists[size_t(k)].empty() && s.lists[size_t(k)][0] == 0x82;
    };
    struct Chunk {
        int c0, w, hl, hr, top;
    };
    std::vector<Chunk> chunks;
    if (!arena) {
        auto door_col = [&](int c) {
            for (int r = 0; r < kRows; r++)
                if (flag(s.at(r, c)) == 3 && !s.solid[s.at(r, c)] && r < top_of(c)) return true;
            return false;
        };
        auto level_end = [&](int c) { return c >= 1 && c + 1 < SC && top_of(c) < kRows && top_of(c) == top_of(c - 1) && top_of(c) == top_of(c + 1); };
        static const int widths[] = {4, 6, 8, 10, 12, 16};
        for (int c0 = kCols; c0 < SC - kCols; c0++) {
            if (!level_end(c0)) continue;
            for (int w : widths) {
                const int c1 = c0 + w - 1;
                if (c1 >= SC - kCols || !level_end(c1)) continue;
                bool ok = true, any = false;
                int top = kRows;
                for (int c = c0; c <= c1 && ok; c++) {
                    if (door_col(c) || pot_col(c)) ok = false;
                    if (top_of(c) != top_of(c0) || top_of(c) >= kRows) any = true;
                    for (int r = 0; r < kRows; r++)
                        if (s.at(r, c) != bg) {
                            top = std::min(top, r);
                            if (r < top_of(c) && r >= top_of(c) - 6) any = true;
                        }
                }
                if (ok && any) chunks.push_back({c0, w, top_of(c0), top_of(c1), top});
            }
        }
    }
    std::vector<int> tops(16, 0);
    int max_gap = 0;
    for (int c = 0, run = 0; c < SC; c++) {
        const int t = top_of(c);
        if (t >= kRows - 1 && !(t == kRows - 1 && s.solid[s.at(kRows - 1, c)] && top_of(c) < pit_row)) run++;
        else run = 0;
        if (t < kRows) tops[size_t(t)]++;
        max_gap = std::max(max_gap, run);
    }
    const int floor0 = int(std::max_element(tops.begin(), tops.end()) - tops.begin());
    if (std::getenv("AK_INVIS_DEBUG")) {
        fprintf(stderr, "level %d invisible solid blocks:", level);
        for (int b = 0; b < 256; b++)
            if (b != bg && s.solid[size_t(b)] && s.tiles[size_t(b)] == 0xf && invisible(b, bg)) fprintf(stderr, " %02x", b);
        fprintf(stderr, "\n");
    }
    bool flat_level = false;
    if (!arena && !water) {
        int n_top = 0, on_floor = 0;
        for (int c = 0; c < SC; c++) {
            const int t = top_of(c);
            if (t < kRows) n_top++, on_floor += t == floor0;
        }
        flat_level = n_top > 0 && on_floor * 20 >= n_top * 19;
        if (std::getenv("AK_FLAT_DEBUG")) fprintf(stderr, "level %d: %d of %d columns at the floor (%d): %s\n", level, on_floor, n_top, floor0, flat_level ? "flat" : "not");
    }
    {
        std::vector<int> fc(256, 0);
        for (int r = floor0; r < kRows; r++)
            for (int c = 0; c < SC; c++)
                if (terr[size_t(r * SC + c)]) fc[size_t(s.at(r, c))]++;
        for (int b = 0; b < 256; b++)
            if (fc[size_t(b)] >= 4 && !(flag(b) & 3) && !invisible(b, bg)) ground.push_back(b);
        if (ground.empty())
            for (int b = 0; b < 256; b++)
                if (fc[size_t(b)] > 0) ground.push_back(b);
        if (nurari) ground.erase(std::remove_if(ground.begin(), ground.end(), [](int b) { return b != 0x7e && b != 0x7d; }), ground.end());
    }
    std::vector<int> obj(size_t(kRows) * size_t(SC), -1);
    struct ObjBox {
        int c0, c1, r0, r1;
        bool grounded;
    };
    std::vector<ObjBox> objs;
    {
        std::vector<uint8_t> in_ground(256, 0);
        for (int b : ground) in_ground[size_t(b)] = 1;
        auto deco_src = [&](int b) {
            if (b == bg) return false;
            if (!s.solid[size_t(b)]) return int(s.flags[size_t(b)]) <= 1;
            return !in_ground[size_t(b)] && (int(s.flags[size_t(b)]) & 2) == 0;
        };
        for (int r0 = 0; r0 < kRows; r0++)
            for (int c0 = 0; c0 < SC; c0++) {
                if (obj[size_t(r0 * SC + c0)] >= 0 || !deco_src(s.at(r0, c0))) continue;
                const int id = int(objs.size());
                ObjBox bx{c0, c0, r0, r0, false};
                std::vector<std::pair<int, int>> st{{r0, c0}};
                obj[size_t(r0 * SC + c0)] = id;
                while (!st.empty()) {
                    auto [r, c] = st.back();
                    st.pop_back();
                    bx.c0 = std::min(bx.c0, c), bx.c1 = std::max(bx.c1, c), bx.r0 = std::min(bx.r0, r), bx.r1 = std::max(bx.r1, r);
                    if ((r + 1 < kRows && s.solid[size_t(s.at(r + 1, c))]) || r == 0) bx.grounded = true;
                    const int nb[4][2] = {{r - 1, c}, {r + 1, c}, {r, c - 1}, {r, c + 1}};
                    for (auto& n : nb)
                        if (n[0] >= 0 && n[0] < kRows && n[1] >= 0 && n[1] < SC && obj[size_t(n[0] * SC + n[1])] < 0 && deco_src(s.at(n[0], n[1])))
                            obj[size_t(n[0] * SC + n[1])] = id, st.push_back({n[0], n[1]});
                }
                objs.push_back(bx);
            }
    }
    std::vector<int> cp_keep;
    int cp_c0 = 0, cp_c1 = -1, cp_r0 = 0, cp_r1 = -1;
    auto copy_window = [&](int sc0, int sc1, int sr0, int sr1, bool whole = false) {
        cp_c0 = sc0, cp_c1 = sc1, cp_r0 = sr0, cp_r1 = sr1;
        const int W = sc1 - sc0 + 1, Hh = sr1 - sr0 + 1;
        cp_keep.assign(size_t(std::max(0, W * Hh)), 1);
        if (W <= 0 || Hh <= 0 || whole) return;
        std::vector<int> seen(size_t(W * Hh), 0);
        for (int r = sr0; r <= sr1; r++)
            for (int c = sc0; c <= sc1; c++) {
                const int i0 = (r - sr0) * W + (c - sc0), id0 = obj[size_t(r * SC + c)];
                if (id0 < 0 || seen[size_t(i0)]) continue;
                std::vector<int> part{i0}, st{i0};
                seen[size_t(i0)] = 1;
                bool on = false, stands = false, cut_small = false;
                while (!st.empty()) {
                    const int i = st.back();
                    st.pop_back();
                    const int rr = sr0 + i / W, cc = sc0 + i % W, id = obj[size_t(rr * SC + cc)];
                    const ObjBox& bx = objs[size_t(id)];
                    if (bx.grounded) stands = true;
                    if (bx.c1 - bx.c0 < 6 && (bx.c0 < sc0 || bx.c1 > sc1 || bx.r0 < sr0 || bx.r1 > sr1)) cut_small = true;
                    if (rr + 1 <= sr1 && s.solid[size_t(s.at(rr + 1, cc))]) on = true;
                    const int nb[4][2] = {{rr - 1, cc}, {rr + 1, cc}, {rr, cc - 1}, {rr, cc + 1}};
                    for (auto& n : nb) {
                        if (n[0] < sr0 || n[0] > sr1 || n[1] < sc0 || n[1] > sc1) continue;
                        const int j = (n[0] - sr0) * W + (n[1] - sc0);
                        if (!seen[size_t(j)] && obj[size_t(n[0] * SC + n[1])] >= 0) seen[size_t(j)] = 1, st.push_back(j), part.push_back(j);
                    }
                }
                if (cut_small || (stands && !on))
                    for (int i : part) cp_keep[size_t(i)] = 0;
            }
        auto edge_ok = [&](int b, bool left) { return left ? H[size_t(bg * 256 + b)] != 0 : H[size_t(b * 256 + bg)] != 0; };
        for (int side = 0; side < 2; side++) {
            const bool left = side == 0;
            std::vector<int> ids;
            for (int r = sr0; r <= sr1; r++) {
                const int id = obj[size_t(r * SC + (left ? sc0 : sc1))];
                if (id >= 0 && std::find(ids.begin(), ids.end(), id) == ids.end() &&
                    (left ? objs[size_t(id)].c0 < sc0 : objs[size_t(id)].c1 > sc1))
                    ids.push_back(id);
            }
            for (int id : ids) {
                int x = left ? sc0 : sc1;
                for (; left ? x <= sc1 : x >= sc0; x += left ? 1 : -1) {
                    bool clean = true, any = false;
                    for (int r = sr0; r <= sr1; r++)
                        if (obj[size_t(r * SC + x)] == id) any = true, clean = clean && edge_ok(s.at(r, x), left);
                    if (!any || clean) break;
                }
                for (int r = sr0; r <= sr1; r++)
                    for (int c = left ? sc0 : x + 1; left ? c < x : c <= sc1; c++)
                        if (obj[size_t(r * SC + c)] == id) cp_keep[size_t((r - sr0) * W + (c - sc0))] = 0;
            }
        }
    };
    auto copied = [&](int r, int c, int, int, int, int) -> int {
        if (c >= cp_c0 && c <= cp_c1 && r >= cp_r0 && r <= cp_r1 && obj[size_t(r * SC + c)] >= 0 &&
            !cp_keep[size_t((r - cp_r0) * (cp_c1 - cp_c0 + 1) + (c - cp_c0))])
            return bg;
        return s.at(r, c);
    };
    const int gap_max = std::clamp(max_gap, 2, 4);
    const int kSkull = 1, kQ = 2, kStar = 3, kBag = 10, kRock = 16;
    const bool have_box = flag(kStar) == 7 && flag(kQ) == 7 && flag(kSkull) == 7 && s.solid[kStar];
    const bool have_bag = flag(kBag) == 2 && (freq[kBag] > 0 || nurari) && !water;
    const bool have_rock = flag(kRock) == 6 && s.solid[kRock] && freq[kRock] > 0;
    struct Stamp {
        std::vector<std::array<int, 3>> cells;
        int h = 0, w = 0;
        bool sits = false, solid = false;
    };
    std::vector<Stamp> standing, floating;
    {
        std::vector<uint8_t> seen(terr.size(), 0);
        for (int r = 0; r < kRows; r++)
            for (int c = 0; c < SC; c++) {
                const size_t i0 = size_t(r * SC + c);
                const int b0 = s.at(r, c);
                if (seen[i0] || terr[i0] || b0 == bg) continue;
                std::vector<int> st{int(i0)}, cells;
                seen[i0] = 1;
                bool bad = false;
                while (!st.empty()) {
                    const int i = st.back();
                    st.pop_back();
                    cells.push_back(i);
                    const int y = i / SC, x = i % SC;
                    for (int dy = -1; dy <= 1; dy++)
                        for (int dx = -1; dx <= 1; dx++) {
                            const int yy = y + dy, xx = x + dx;
                            if (yy < 0 || yy >= kRows || xx < 0 || xx >= SC) continue;
                            const size_t j = size_t(yy * SC + xx);
                            if (seen[j] || terr[j] || s.at(yy, xx) == bg) continue;
                            seen[j] = 1;
                            st.push_back(int(j));
                        }
                }
                Stamp sp;
                int y0 = kRows, x0 = SC, y1 = 0, x1 = 0;
                for (int i : cells) y0 = std::min(y0, i / SC), x0 = std::min(x0, i % SC), y1 = std::max(y1, i / SC), x1 = std::max(x1, i % SC);
                for (int i : cells) {
                    const int b = s.at(i / SC, i % SC);
                    if (flag(b)) bad = true;
                    sp.solid |= s.solid[size_t(b)] != 0;
                    if (i / SC + 1 < kRows && terr[size_t(i + SC)]) sp.sits = true;
                    sp.cells.push_back({i / SC - y0, i % SC - x0, b});
                }
                sp.h = y1 - y0 + 1, sp.w = x1 - x0 + 1;
                if (pot_col(x0) || pot_col(x1)) bad = true;
                if (nurari)
                    for (int i : cells) bad |= s.at(i / SC, i % SC) >= 0x81 && s.at(i / SC, i % SC) <= 0x8e;
                if (bad || sp.w > 8 || sp.h > 7) continue;
                if (sp.sits && !sp.solid) {
                    bool flat = true;
                    for (int x = x0; x <= x1; x++) flat &= y1 + 1 < kRows && terr[size_t((y1 + 1) * SC + x)];
                    if (flat) standing.push_back(sp);
                } else if (!sp.sits && !sp.solid && y1 <= 5 && sp.h <= 3) {
                    bool part_of_standing = false;
                    for (int i : cells) {
                        const int id = obj[size_t(i)];
                        if (id >= 0 && objs[size_t(id)].grounded) part_of_standing = true;
                    }
                    if (!part_of_standing) floating.push_back(sp);
                }
            }
    }
    int shop = -1;
    for (int c = 0; c < SC && shop < 0; c++)
        for (int r = 0; r < kRows - 3; r++)
            if (flag(s.at(r, c)) == 3 && !s.solid[s.at(r, c)]) shop = c / kCols;

    if (ground.empty()) {
        if (err) *err = "level " + std::to_string(level) + " has no ground joined to its floor";
        return false;
    }
    const int tier = std::min(4, 1 + index / 2);
    const bool leftward = !arena && !finale && !castle && !water && leftward_stage(seed, index);
    const bool with_shop = !arena && !castle && !leftward && index > 0 && shop >= 0;
    const int mid = 9 + rng.range(0, 5) + std::min(index, 8) / 2;
    const int screens = arena ? 3 : 1 + mid + 1 + 1;
    const int C = screens * kCols;
    std::vector<int> fix(size_t(kRows) * size_t(C), -1), mat(size_t(kRows) * size_t(C), 0);
    auto F = [&](int r, int c) -> int& { return fix[size_t(r * C + c)]; };
    auto M = [&](int r, int c) -> int& { return mat[size_t(r * C + c)]; };
    std::vector<std::vector<uint8_t>> lists(static_cast<size_t>(screens));
    const int gen1 = arena || castle || water ? C : C - kCols;
    if (with_shop) {
        copy_window(shop * kCols, shop * kCols + kCols - 1, 0, kRows - 1, true);
        for (int r = 0; r < kRows; r++)
            for (int x = 0; x < kCols; x++) F(r, x) = copied(r, shop * kCols + x, shop * kCols, shop * kCols + kCols - 1, 0, kRows - 1);
        lists[0] = s.lists[size_t(shop)];
    }
    if (!arena && !castle && !water) {
        copy_window(SC - kCols, SC - 1, 0, kRows - 1, true);
        for (int r = 0; r < kRows; r++)
            for (int x = 0; x < kCols; x++) F(r, gen1 + x) = copied(r, SC - kCols + x, SC - kCols, SC - 1, 0, kRows - 1);
        lists[size_t(screens - 1)] = s.lists[size_t(s.screens - 1)];
        if (std::getenv("AK_END_LIST")) {
            fprintf(stderr, "end list level %d:", level);
            for (uint8_t b : lists[size_t(screens - 1)]) fprintf(stderr, " %02x", b);
            fprintf(stderr, "\n");
        }
    }
    auto fixed_top = [&](int c) {
        int r = kRows - 1;
        while (r >= 0 && F(r, c) >= 0 && s.solid[size_t(F(r, c))]) r--;
        return r == kRows - 1 ? floor0 : r + 1;
    };
    if (!arena && !std::getenv("AK_EARLY_MAN_OLD"))
        for (int sc = 0; sc + 1 < screens; sc++) {
            std::vector<uint8_t>& l = lists[size_t(sc)];
            if (l.empty() || (l[0] & 0x80)) continue;
            std::vector<uint8_t> v = {0};
            for (int i = 0; i < l[0] && 1 + 4 * i + 3 < int(l.size()); i++) {
                const uint8_t* e = &l[size_t(1 + 4 * i)];
                if (e[0] == 0x50 || (e[0] >= 0x46 && e[0] <= 0x48)) continue;
                v.insert(v.end(), e, e + 4), v[0]++;
            }
            if (v[0] != l[0]) l = v;
        }
    if (!arena) {
        std::vector<uint8_t>& last = lists[size_t(screens - 1)];
        static const bool saint_old = std::getenv("AK_SAINT_OLD") != nullptr;
        if (!saint_old && !last.empty()) {
            const size_t q = plain_at(last);
            if (q < last.size()) {
                bool ball = false, saint = false;
                int saint_x = 0xc0;
                for (size_t i = 0; i < q; i += size_t(special_len(last[i], i + 1 < last.size() ? last[i + 1] : 0)))
                    ball |= last[i] == 0x84 && i + 1 < last.size() && last[i + 1] == 0x44;
                std::vector<uint8_t> keep;
                for (int i = 0; i < last[q] && q + 4 + 4 * size_t(i) < last.size() + 1; i++) {
                    const uint8_t* e = &last[q + 1 + 4 * size_t(i)];
                    if (e[0] == 0x45) {
                        saint = true, saint_x = e[2];
                        continue;
                    }
                    ball |= e[0] == 0x44;
                    keep.insert(keep.end(), e, e + 4);
                }
                if (saint) {
                    std::vector<uint8_t> v(last.begin(), last.begin() + long(q));
                    if (!ball) {
                        const int c = gen1 + std::clamp(saint_x / 16, 1, kCols - 2);
                        v.insert(v.begin(), {0x84, 0x44, uint8_t(std::clamp(16 * fixed_top(c) - 40, 16, 0xa0)), uint8_t(saint_x), 0x00});
                    }
                    v.push_back(uint8_t(keep.size() / 4));
                    v.insert(v.end(), keep.begin(), keep.end());
                    last = v;
                }
            }
        }
        if (!last.empty() && !(last[0] & 0x80)) {
            const int n = last[0];
            bool man = false;
            int man_x = 0xc0;
            std::vector<uint8_t> keep;
            for (int i = 0; i < n && 1 + 4 * i + 3 < int(last.size()); i++) {
                const uint8_t* e = &last[size_t(1 + 4 * i)];
                if (e[0] == 0x50 || e[0] == 0x53) man = true, man_x = e[2];
                if (e[0] == 0x53 || e[0] == 0x4f) continue;
                if (e[0] == 0x50 || e[0] == 0x46 || e[0] == 0x47 || e[0] == 0x48) continue;
                keep.insert(keep.end(), e, e + 4);
            }
            bool ball = false;
            for (size_t i = 0; i + 3 < keep.size(); i += 4) ball |= keep[i] == 0x44;
            if (man && ball) {
                std::vector<uint8_t> v = {uint8_t(keep.size() / 4)};
                v.insert(v.end(), keep.begin(), keep.end());
                last = v;
            } else if (man) {
                const int c = gen1 + std::clamp(man_x / 16, 1, kCols - 2);
                std::vector<uint8_t> v = {0x84, 0x44, uint8_t(std::clamp(16 * fixed_top(c) - 40, 16, 0xa0)), uint8_t(man_x), 0x00,
                                          uint8_t(keep.size() / 4)};
                v.insert(v.end(), keep.begin(), keep.end());
                last = v;
            }
        }
        if (last.size() >= 5 && last[0] == 0x84 && last[1] >= 0x1d && last[1] <= 0x1f) {
            const int c = gen1 + std::clamp(int(last[3]) / 16, 1, kCols - 2);
            const int top = fixed_top(c);
            last[1] = 0x44;
            last[2] = uint8_t(std::clamp(16 * top - 40, 16, 0xa0));
            last[4] = 0;
        }
        if (finale) {
            const int c = C - kCols + 12;
            last = {0x84, 0x1c, uint8_t(std::clamp(16 * fixed_top(c) - 8, 16, 0xa8)), 0xc0, 0x01, 0};
        }
        if (water) last = {0x84, 0x44, 0x14, uint8_t(16 * (kCols / 2) + 8), 0x00, 0};
    }
    std::vector<int> h(size_t(C), floor0);
    std::vector<uint8_t> pit(size_t(C), 0), flat(size_t(C), 0);
    std::vector<int> under(size_t(C), kRows);
    struct MadePit {
        int c, w, floor;
    };
    std::vector<MadePit> made_pits;
    struct Isle {
        int c0, w, top, depth;
    };
    std::vector<Isle> isles;
    bool arena_isles = false;
    struct GShape {
        int kind, c, w, floor;
    };
    std::vector<GShape> gshapes;
    std::vector<uint8_t> shaped(size_t(C), 0);
    std::vector<uint8_t> in_chunk(size_t(C), 0);
    std::vector<std::vector<Ent>> chunk_ents(static_cast<size_t>(screens));
    int nfeat = 0, nchunk = 0;
    const int end_h = arena || gen1 >= C ? floor0 : fixed_top(gen1);
    {
        int c = 0, cur = floor0;
        if (arena) {
            const int half = rng.range(8, 9) - (arena_narrow ? 2 : 0), dip = rng.range(0, 1) * 0, a = C / 2 - half, b = C / 2 + half;
            for (int k = 0; k < C; k++) {
                const bool off = k < a || k >= b;
                h[size_t(k)] = off ? kRows : floor0 - (dip && (k < a + 4 || k >= b - 4) ? 1 : 0);
                pit[size_t(k)] = off;
                flat[size_t(k)] = !off;
                if (!off) under[size_t(k)] = walled ? kRows - 1 : h[size_t(k)] + std::min(k - a, b - 1 - k);
            }
            if (walled) wall_a = a - 1, wall_b = b;
            if (!walled && castle != 16 && level != 7 && level != 8 && rng.range(0, 2) > 0) {
                const int side = rng.range(0, 1) ? 1 : -1, k0 = C / 2 + side * rng.range(3, 5) - (side < 0 ? 1 : 0);
                for (int k = k0; k < k0 + 2; k++) h[size_t(k)] = kRows, pit[size_t(k)] = 1, flat[size_t(k)] = 0, under[size_t(k)] = kRows;
            }
            c = C;
        }
        int t_chunk = 34, t_pit = 56, t_shape0 = 84, t_shape1 = 96, isle_odds = 3;
        if (!arena && !water && !castle && index > 0) {
            if (style == 1) t_chunk = 15, t_pit = 72, t_shape0 = 90, t_shape1 = 96, isle_odds = 1;
            if (style == 2) t_chunk = 20, t_pit = 35, t_shape0 = 55, t_shape1 = 96;
            if (style == 3) t_chunk = 25, t_pit = 45, t_shape0 = 85, t_shape1 = 92;
        }
        const int g0 = kCols, g1 = gen1 - 4, span = std::max(1, g1 - g0);
        const int climax_c = g0 + span * rng.range(60, 74) / 100;
        bool climax_done = arena, last_chunk = false;
        const int base = floor0;
        std::vector<std::pair<int, int>> used_src;
        auto run = [&](int len, int ht, bool flat_too) {
            for (int k = 0; k < len && c < g1; k++) h[size_t(c)] = ht, flat[size_t(c)] = flat_too || k > 0, c++;
        };
        auto place_chunk = [&](bool biggest) {
            std::vector<int> cand;
            for (int i = 0; i < int(chunks.size()); i++) {
                const Chunk& ch = chunks[size_t(i)];
                if (c + ch.w + 4 >= g1) continue;
                bool overlap = false;
                for (auto& u : used_src) overlap |= ch.c0 < u.second && u.first < ch.c0 + ch.w;
                if (!overlap) cand.push_back(i);
            }
            if (cand.empty()) return false;
            if (biggest) std::stable_sort(cand.begin(), cand.end(), [&](int a, int b) { return chunks[size_t(a)].w > chunks[size_t(b)].w; });
            for (int tries = 0; tries < 12 && tries < int(cand.size()); tries++) {
                const Chunk& ch = chunks[size_t(cand[size_t(biggest ? tries : rng.range(0, int(cand.size()) - 1))])];
                int dv = cur - ch.hl;
                if (ch.top + dv < 1 || ch.hr + dv < 4 || ch.hr + dv > floor0) {
                    if (ch.hl < cur - 2 || ch.hr < 4 || ch.hr > floor0) continue;
                    dv = 0;
                }
                copy_window(ch.c0, ch.c0 + ch.w - 1, std::max(0, -dv), std::min(kRows - 1, kRows - 1 - dv));
                static const bool water_pit_old = std::getenv("AK_WATER_PIT_OLD") != nullptr;
                if (water && !water_pit_old) {
                    bool hole = false;
                    for (int k = 0; k < ch.w && !hole; k++) {
                        const int rs = kRows - 1 - dv, sc = ch.c0 + k;
                        const int b = rs < 0 ? bg : rs >= kRows ? s.at(kRows - 1, sc) : copied(rs, sc, ch.c0, ch.c0 + ch.w - 1, std::max(0, -dv), std::min(kRows - 1, kRows - 1 - dv));
                        hole = b < 0 || !s.solid[size_t(b)];
                    }
                    if (hole) continue;
                }
                for (int k = 0; k < ch.w; k++) {
                    const int sc = ch.c0 + k, dc = c + k;
                    for (int r = 0; r < kRows; r++) {
                        const int rs = r - dv;
                        F(r, dc) = rs < 0 ? bg : rs >= kRows ? s.at(kRows - 1, sc) : copied(rs, sc, ch.c0, ch.c0 + ch.w - 1, std::max(0, -dv), std::min(kRows - 1, kRows - 1 - dv));
                    }
                    const int t = top_of(sc);
                    h[size_t(dc)] = t >= kRows ? kRows : std::clamp(t + dv, 0, kRows - 1);
                    pit[size_t(dc)] = t >= kRows;
                    in_chunk[size_t(dc)] = 1;
                    for (const Ent& e : s.ents[size_t(sc)]) {
                        const int y = int(e.y) + 16 * dv;
                        if (y >= 8 && y <= 176 && !not_creature(e.type)) chunk_ents[size_t(dc / kCols)].push_back({e.type, uint8_t(y), uint8_t((dc % kCols) * 16 + (e.x & 15)), e.param});
                    }
                }
                used_src.push_back({ch.c0, ch.c0 + ch.w});
                c += ch.w;
                cur = ch.hr + dv;
                nfeat++, nchunk++;
                run(3, cur, true);
                return true;
            }
            return false;
        };
        auto place_pit = [&](int w, bool isle) {
            if (isle) isles.push_back({c + 2, w - 4, cur, 3});
            for (int k = 0; k < w; k++) h[size_t(c + k)] = kRows, pit[size_t(c + k)] = 1;
            made_pits.push_back({c, w, cur});
            c += w;
            run(3, cur, true);
        };
        while (c < C) {
            if (F(0, c) >= 0) {
                h[size_t(c)] = cur = fixed_top(c);
                c++;
                continue;
            }
            if (c < kCols || c >= g1) {
                h[size_t(c)] = c >= g1 ? end_h : floor0;
                cur = h[size_t(c)];
                flat[size_t(c)] = 1;
                c++;
                continue;
            }
            const float pr = float(c - g0) / float(span);
            if (pr < 0.12f) {
                if (rng.range(0, 2) == 0 && cur > 5 && !flat_level) cur -= 1;
                run(rng.range(4, 7), cur, flat_level);
                continue;
            }
            if (!climax_done && c >= climax_c) {
                climax_done = true;
                run(2, cur, true);
                if (!water && index > 0 && c + gap_max + 12 < g1 && rng.range(0, 1)) {
                    const int wide = rng.range(7, 9);
                    place_pit(flat_level ? std::min(gap_max, 1 + tier) : wide, !flat_level);
                    continue;
                }
                if (!chunks.empty() && place_chunk(true)) {
                    last_chunk = true;
                    continue;
                }
                if (!water && c + gap_max + 6 < g1) place_pit(std::min(gap_max, 1 + tier), false);
                continue;
            }
            if (pr > 0.88f) {
                if (cur < base) cur = std::min(base, cur + rng.range(1, 2));
                if (flat_level && end_h < cur) cur = std::max(end_h, cur - 2);
                run(rng.range(3, 6), cur, false);
                continue;
            }
            const int pick = rng.range(0, 99);
            if (!chunks.empty() && !last_chunk && pick < t_chunk) {
                if (place_chunk(false)) {
                    last_chunk = true;
                    continue;
                }
            }
            last_chunk = false;
            if (pick < t_chunk) {
                run(rng.range(3, 5), cur, true);
                continue;
            }
            if (pick < t_pit && !water && c + gap_max + 5 < g1) {
                const bool isle = index > 0 && c + gap_max + 10 < g1 && rng.range(0, isle_odds) == 0 && !flat_level;
                const int wmax = std::min(gap_max, 1 + tier) - (pr < 0.4f ? 1 : 0);
                if (style == 1 && isle && c + 22 < g1 && cur >= 6) {
                    run(1, cur, true);
                    const int c0 = c;
                    int x = c0 + 3, last = c0 + 3;
                    for (int n = rng.range(2, 4); n > 0; n--) {
                        if (x > c0 + 3 && x + 4 + 2 + 3 + 1 >= g1) break;
                        const int iw = rng.range(3, 4), top = std::clamp(cur - rng.range(0, 2), 4, cur);
                        isles.push_back({x, iw, top, 2});
                        last = x + iw;
                        x = last + rng.range(2, 3);
                    }
                    const int w = last + 2 - c0;
                    for (int k = 0; k < w; k++) h[size_t(c0 + k)] = kRows, pit[size_t(c0 + k)] = 1;
                    made_pits.push_back({c0, w, cur});
                    c = c0 + w;
                    run(3, cur, true);
                } else
                    place_pit(isle ? rng.range(7, 9) : rng.range(2, std::max(2, wmax)), isle);
            } else if (water && pick < 80 && c + 8 < g1) {
                const int up = rng.range(2, 4), wid = rng.range(3, 6), top = std::max(5, cur - up);
                for (int k = 0; k < wid + 2 && c < g1; k++)
                    h[size_t(c)] = k == 0 || k == wid + 1 ? std::max(top, cur - 1) : top, flat[size_t(c)] = 0, c++;
            } else if (!water && !castle && !flat_level && pick >= t_shape0 && pick < t_shape1 && cur >= 7 && c + 16 < g1) {
                const int kind = rng.range(0, 3), w = kind == 0 ? rng.range(7, 10) : kind == 2 ? rng.range(8, 10) : rng.range(6, 8);
                run(2, cur, true);
                gshapes.push_back({kind, c, w, cur});
                for (int k = 0; k < w; k++) h[size_t(c)] = kind == 0 ? cur : cur - 3, flat[size_t(c)] = 0, shaped[size_t(c)] = 1, c++;
                run(3, cur, true);
            } else if (pick < t_shape0) {
                if (cur <= base - 2 || (cur < base && rng.range(0, 1))) cur = std::min(base, cur + rng.range(1, 2));
                else cur = std::max(4, cur - (rng.range(0, 3) ? 1 : 2));
                if (nurari) cur = base;
                run(rng.range(4, 8), cur, false);
            } else {
                run(rng.range(4, 7), cur, true);
            }
        }
        for (int c2 = arena ? 0 : gen1 - 5; c2 > 4 && h[size_t(c2)] < kRows && h[size_t(c2)] - h[size_t(c2 + 1)] > 2; c2--) h[size_t(c2)] = h[size_t(c2 + 1)] + 2;
    }
    if (water && !arena && C > 8) {
        static const int kShore[4] = {8, 5, 2, 0};
        for (int k = 0; k < 4; k++) {
            const int c = C - 4 + k;
            if (F(0, c) >= 0) continue;
            h[size_t(c)] = std::min(h[size_t(c)], kShore[k]), pit[size_t(c)] = 0, flat[size_t(c)] = 0, under[size_t(c)] = kRows;
        }
    }
    for (int c = 0; c < C; c++) {
        if (F(0, c) >= 0) continue;
        for (int r = 0; r < kRows; r++) {
            if (pit[size_t(c)]) M(r, c) = 0;
            else M(r, c) = r >= h[size_t(c)] && r <= under[size_t(c)] ? 1 : 0;
            if (M(r, c) == 0) F(r, c) = bg;
        }
    }
    for (const MadePit& mp : made_pits) {
        if (src_pits.empty()) break;
        int best = 1 << 30;
        std::vector<const SrcPit*> pick;
        for (const SrcPit& sp : src_pits) {
            const int d = std::abs(sp.w - mp.w);
            if (d < best) best = d, pick.clear();
            if (d == best) pick.push_back(&sp);
        }
        const SrcPit& sp = *pick[size_t(rng.range(0, int(pick.size()) - 1))];
        for (int k = 0; k < mp.w; k++) {
            const int c = mp.c + k;
            if (c < 0 || c >= C || (F(0, c) >= 0 && !pit[size_t(c)])) continue;
            const int sc = sp.w == 1 ? sp.c0 : k == 0 ? sp.c0 : k == mp.w - 1 ? sp.c0 + sp.w - 1 : sp.c0 + 1 + (k - 1) % std::max(1, sp.w - 2);
            for (int r = 0; r < kRows; r++) {
                const int rs = std::min(kRows - 1, r - (mp.floor - sp.top));
                F(r, c) = rs < sp.top ? bg : s.at(rs, sc);
            }
        }
    }

    int isle_mode = 0;
    auto isles_high_l = [&](int mid) { return Isle{mid - 5, 3, floor0 - 5, 1}; };
    auto isles_high_r = [&](int mid) { return Isle{mid + 2, 3, floor0 - 5, 1}; };
    if (arena && !castle && rng.range(0, 3) == 0) {
        int fa = -1, fb = -1;
        for (int k = 0; k < C; k++)
            if (!pit[size_t(k)]) fb = k + 1, fa = fa < 0 ? k : fa;
        const int f = floor0, mid = C / 2, half = (fb - fa) / 2;
        if (fa >= 0 && half >= 5) {
            isle_mode = rng.range(0, 1) && half >= 6 ? 1 : 2;
            if (isle_mode == 1) {
                for (int k = 0; k < C; k++)
                    if (!pit[size_t(k)] && h[size_t(k)] == f - 1) h[size_t(k)] = f, M(f - 1, k) = 0, F(f - 1, k) = bg;
                for (int k = fa; k < fb; k++)
                    if (pit[size_t(k)]) {
                        h[size_t(k)] = f, pit[size_t(k)] = 0, flat[size_t(k)] = 1, under[size_t(k)] = f + std::min(k - fa, fb - 1 - k);
                        for (int r = f; r <= under[size_t(k)] && r < kRows; r++) M(r, k) = 1, F(r, k) = -1;
                    }
                const int w = half >= 8 ? 5 : 3;
                isles.push_back({fa + 1, w, f - 4, 2});
                isles.push_back({fb - 1 - w, w, f - 4, 2});
                isles.push_back({mid - 2, 4, f - 7, 1});
            } else {
                for (int k = 0; k < C; k++) {
                    h[size_t(k)] = kRows, pit[size_t(k)] = 1, flat[size_t(k)] = 0, under[size_t(k)] = kRows;
                    for (int r = 0; r < kRows; r++)
                        if (F(r, k) < 0 || M(r, k) == 1) M(r, k) = 0, F(r, k) = bg;
                }
                const int w = half >= 8 ? 5 : 4;
                isles.push_back({fa, w, f, 3});
                isles.push_back({fb - w, w, f, 3});
                isles.push_back({mid - 2, 4, f - 2, 3});
                isles.push_back(rng.range(0, 1) ? isles_high_l(mid) : isles_high_r(mid));
            }
            arena_isles = true;
            if (std::getenv("AK_KINDS_DEBUG")) fprintf(stderr, "arena islands mode %d (level %d)\n", isle_mode, level);
        }
    }
    for (const Isle& is : isles)
        for (int d = 0; d < is.depth; d++) {
            const int r = is.top + d;
            if (r < 1 || r >= kRows) continue;
            for (int k = d; k < is.w - d; k++) {
                const int c = is.c0 + k;
                if (c < 0 || c >= C) continue;
                F(r, c) = -1;
                M(r, c) = 1;
            }
        }
    {
        std::vector<uint8_t> near(shaped);
        for (int c = 0; c < C; c++)
            if (shaped[size_t(c)])
                for (int d = -2; d <= 2; d++)
                    if (c + d >= 0 && c + d < C) near[size_t(c + d)] = 1;
        shaped.swap(near);
    }
    std::vector<uint8_t> lip(size_t(kRows) * size_t(C), 0);
    std::vector<uint8_t> rnd(size_t(kRows) * size_t(C), 0);
    for (const Isle& is : isles)
        for (int k = 0; k < is.w; k++)
            if (is.top >= 0 && is.top < kRows && is.c0 + k >= 0 && is.c0 + k < C) lip[size_t(is.top * C + is.c0 + k)] = 1;
    for (const GShape& g : gshapes) {
        const int roof = g.floor - 3;
        if (g.kind == 0) {
            for (int d = 0; d < 3; d++) {
                const int r = roof - d;
                if (r < 1 || (d == 2 && g.w < 8)) break;
                for (int k = d; k < g.w - d; k++) F(r, g.c + k) = -1, M(r, g.c + k) = 1;
            }
            for (int k = 0; k < g.w; k++) lip[size_t(roof * C + g.c + k)] = 1;
        } else {
            const int cw = g.w >= 8 ? 3 : 2;
            for (int k = 0; k < g.w; k++) {
                const bool cave = ((g.kind == 1 || g.kind == 2) && k < cw) || ((g.kind == 2 || g.kind == 3) && k >= g.w - cw);
                if (!cave) continue;
                for (int r = roof + 1; r < g.floor; r++) M(r, g.c + k) = 0, F(r, g.c + k) = bg;
                lip[size_t(roof * C + g.c + k)] = 1;
            }
        }
    }
    std::vector<int> blk = fix;
    int seams = 0;
    auto cands = [&](int r, int c) -> const std::vector<int>& {
        thread_local std::vector<int> one(1);
        if (blk[size_t(r * C + c)] >= 0) {
            one[0] = blk[size_t(r * C + c)];
            return one;
        }
        return M(r, c) == 2 ? pitb : ground;
    };
    std::vector<uint8_t> top_only(256, 0);
    {
        std::vector<int> open_up(256, 0), shut_up(256, 0);
        for (int r = 1; r < kRows; r++)
            for (int c = 0; c < SC; c++) {
                const int b = s.at(r, c);
                (!s.solid[size_t(s.at(r - 1, c))] ? open_up : shut_up)[size_t(b)]++;
            }
        for (int b = 0; b < 256; b++) top_only[size_t(b)] = open_up[size_t(b)] > 0 && shut_up[size_t(b)] * 2 < open_up[size_t(b)];
    }
    for (int r = 0; r < kRows; r++)
        for (int c = 0; c < C; c++) {
            if (blk[size_t(r * C + c)] >= 0) continue;
            const std::vector<int>& cs0 = M(r, c) == 2 ? pitb : ground;
            std::vector<int> cs_under;
            const int Uc = r > 0 ? blk[size_t((r - 1) * C + c)] : -1;
            if (Uc >= 0 && Uc != bg && s.solid[size_t(Uc)]) {
                for (int t : cs0)
                    if (!top_only[size_t(t)]) cs_under.push_back(t);
            }
            const std::vector<int>& cs = !cs_under.empty() ? cs_under : cs0;
            const int L = c > 0 ? blk[size_t(r * C + c - 1)] : -1, U = r > 0 ? blk[size_t((r - 1) * C + c)] : -1;
            auto fits = [&](int t, bool look) {
                if (L >= 0 && !H[size_t(L * 256 + t)]) return false;
                if (U >= 0 && !V[size_t(U * 256 + t)]) return false;
                if (look) {
                    if (c + 1 < C) {
                        bool any = false;
                        for (int x : cands(r, c + 1)) any |= H[size_t(t * 256 + x)] != 0;
                        if (!any) return false;
                    }
                    if (r + 1 < kRows) {
                        bool any = false;
                        for (int x : cands(r + 1, c)) any |= V[size_t(t * 256 + x)] != 0;
                        if (!any) return false;
                    }
                }
                return true;
            };
            std::vector<int> ok;
            for (int t : cs)
                if (fits(t, true)) ok.push_back(t);
            if (ok.empty()) {
                seams++;
                for (int t : cs)
                    if (fits(t, false)) ok.push_back(t);
            }
            if (ok.empty()) ok = cs;
            if (ok.empty()) ok.push_back(bg);
            double tot = 0;
            std::vector<double> wt;
            for (int t : ok) {
                const double w = (L >= 0 ? H[size_t(L * 256 + t)] + 0.05 : 1.0) * (U >= 0 ? V[size_t(U * 256 + t)] + 0.05 : 1.0) *
                                 std::pow(freq[size_t(t)] + 1.0, 0.25);
                wt.push_back(w);
                tot += w;
            }
            double pick = (rng.next() % 1000000) / 1000000.0 * tot;
            size_t k = 0;
            while (k + 1 < ok.size() && pick > wt[k]) pick -= wt[k++];
            blk[size_t(r * C + c)] = ok[k];
        }
    auto B = [&](int r, int c) -> int& { return blk[size_t(r * C + c)]; };
    auto free_ = [&](int r, int c, int hh, int ww) {
        for (int y = r; y < r + hh; y++)
            for (int x = c; x < c + ww; x++)
                if (y < 0 || y >= kRows || x < 0 || x >= C || fix[size_t(y * C + x)] != bg || B(y, x) != bg) return false;
        return true;
    };
    auto deco_blk = [&](int b) { return b >= 0 && b != bg && !s.solid[size_t(b)] && flag(b) <= 1; };
    auto beside_ok = [&](const Stamp& sp, int r0, int c0) {
        for (const auto& q : sp.cells) {
            if (!deco_blk(q[2])) continue;
            for (int d : {-1, 1}) {
                const int r = r0 + q[0], x = c0 + q[1] + d;
                if (r < 0 || r >= kRows || x < 0 || x >= C) continue;
                bool own = false;
                for (const auto& q2 : sp.cells) own |= q2[0] == q[0] && q2[1] == q[1] + d;
                const int nb = B(r, x);
                if (!own && deco_blk(nb) && !H[size_t(d < 0 ? nb * 256 + q[2] : q[2] * 256 + nb)]) return false;
            }
        }
        return true;
    };
    std::vector<uint8_t> kept(size_t(C), 0);
    for (int c = 0; c < C; c++) kept[size_t(c)] = (with_shop && c < kCols) || c >= gen1 || in_chunk[size_t(c)];

    std::vector<uint8_t> dweller(256, 0);
    std::vector<Ent> forest_ents;
    std::vector<int> forest_px;
    if (level == 8 && !arena && !water && !castle) {
        int canopy = 0;
        for (int r = 0; r < kRows; r++) {
            int n = 0;
            for (int c = 0; c < SC; c++) n += obj[size_t(r * SC + c)] >= 0;
            if (n * 4 >= SC * 3) canopy = r + 1;
            else break;
        }
        if (canopy > 0 && canopy < kRows - 3) {
            int per = 0, base = -1;
            double best = 0;
            for (int p = 2; p <= 16; p++) {
                int same = 0, all = 0;
                for (int c = kCols; c + p < SC - kCols; c++)
                    for (int r = 0; r < canopy; r++) all++, same += s.at(r, c) == s.at(r, c + p);
                const double m = all ? double(same) / all : 0;
                if (m > best + 0.01) best = m, per = p;
            }
            auto under_clear = [&](int c) {
                for (int x = c - 1; x <= c + 1; x++)
                    for (int r = canopy; r < std::min(kRows, canopy + 2); r++)
                        if (x >= 0 && x < SC && obj[size_t(r * SC + x)] >= 0) return false;
                return true;
            };
            for (int c = kCols; c + per < SC - kCols && base < 0 && per > 0; c++) {
                bool whole = true;
                for (int k = 0; k < per && whole; k++) {
                    whole = under_clear(c + k);
                    for (int r = 0; r < canopy && whole; r++) whole = obj[size_t(r * SC + c + k)] >= 0 && s.at(r, c + k) == s.at(r, c + k + per);
                }
                if (whole) base = c;
            }
            if (per > 0 && base >= 0) {
                for (int c = 0; c < C; c++) {
                    int src = -1;
                    if (with_shop && c < kCols) src = shop * kCols + c;
                    else if (c >= gen1 && !water) src = SC - kCols + (c - gen1);
                    for (int r = 0; r < canopy; r++) {
                        if (B(r, c) != bg) continue;
                        if (src >= 0) {
                            if (obj[size_t(r * SC + src)] >= 0) B(r, c) = s.at(r, src);
                        } else {
                            B(r, c) = s.at(r, base + (c % per));
                        }
                    }
                }
                struct Tree {
                    int c0, w, g, t0, t1;
                    std::vector<std::array<int, 3>> cells;
                    std::vector<Ent> ents;
                };
                std::vector<Tree> trees;
                std::vector<uint8_t> trunk(size_t(SC), 0);
                for (int c = kCols; c < SC - kCols; c++) {
                    const int g = top_of(c);
                    if (g >= kRows || g <= canopy + 2) continue;
                    bool all = true;
                    for (int r = canopy; r < g && all; r++) all = obj[size_t(r * SC + c)] >= 0;
                    trunk[size_t(c)] = all;
                }
                for (int c = kCols; c < SC - kCols; c++) {
                    if (!trunk[size_t(c)] || trunk[size_t(c - 1)]) continue;
                    int t1 = c;
                    while (t1 + 1 < SC - kCols && trunk[size_t(t1 + 1)]) t1++;
                    const int g = top_of(c);
                    bool level_ground = true;
                    for (int x = c; x <= t1; x++) level_ground &= top_of(x) == g;
                    if (!level_ground) continue;
                    std::vector<int> ra(size_t(kRows), c), rb(size_t(kRows), t1);
                    int a = c, b = t1;
                    for (int r = canopy; r < g; r++) {
                        for (int x = t1; x + 1 <= t1 + 4 && x + 1 < SC - kCols && !trunk[size_t(x + 1)] && obj[size_t(r * SC + x + 1)] >= 0;)
                            if (H[size_t(s.at(r, ++x) * 256 + bg)]) rb[size_t(r)] = x;
                        for (int x = c; x - 1 >= c - 4 && x - 1 >= kCols && !trunk[size_t(x - 1)] && obj[size_t(r * SC + x - 1)] >= 0;)
                            if (H[size_t(bg * 256 + s.at(r, --x))]) ra[size_t(r)] = x;
                        a = std::min(a, ra[size_t(r)]), b = std::max(b, rb[size_t(r)]);
                    }
                    Tree t{0, b - a + 1, g, c - a, t1 - a, {}, {}};
                    for (int r = canopy; r < g; r++)
                        for (int x = ra[size_t(r)]; x <= rb[size_t(r)]; x++)
                            if (obj[size_t(r * SC + x)] >= 0) t.cells.push_back({r, x - a, s.at(r, x)});
                    for (int x = a; x <= b; x++)
                        for (const Ent& e : s.ents[size_t(x)])
                            if (int(e.y) + 16 < 16 * g - 24 && !(is_boss(e.type) && !std::getenv("AK_BOSS_POOL_OLD"))) {
                                dweller[e.type] = 1;
                                t.ents.push_back({e.type, e.y, uint8_t((x - a) * 16 + (e.x & 15)), e.param});
                            }
                    trees.push_back(t);
                    c = t1;
                }
                int last = kCols;
                for (int c = kCols + 1; c < gen1 - 6 && !trees.empty(); c++) {
                    if (c - last < 4 || rng.range(0, 3) == 0) continue;
                    const Tree& t = trees[size_t(rng.range(0, int(trees.size()) - 1))];
                    if (c + t.w >= gen1 - 2) break;
                    const int g2 = h[size_t(c + t.t0)];
                    bool ok = g2 < kRows && g2 > canopy + 2 && std::abs(g2 - t.g) <= 3;
                    for (int x = t.t0; x <= t.t1 && ok; x++) ok = !pit[size_t(c + x)] && !kept[size_t(c + x)] && h[size_t(c + x)] == g2;
                    for (int x = 0; x < t.w && ok; x++) ok = !kept[size_t(c + x)];
                    const int dv = g2 - t.g;
                    for (const auto& q : t.cells) {
                        const int y = q[0] + dv;
                        if (!ok) break;
                        if (y < canopy || y >= g2) continue;
                        ok = B(y, c + q[1]) == bg || B(y, c + q[1]) == q[2];
                    }
                    if (!ok) continue;
                    for (const auto& q : t.cells) {
                        const int y = q[0] + dv;
                        if (y >= canopy && y < g2) B(y, c + q[1]) = q[2];
                    }
                    if (dv > 0)
                        for (int x = t.t0; x <= t.t1; x++) {
                            int top_blk = -1;
                            for (const auto& q : t.cells)
                                if (q[1] == x && q[0] == canopy) top_blk = q[2];
                            for (int y = canopy; y < canopy + dv && top_blk >= 0; y++)
                                if (B(y, c + x) == bg) B(y, c + x) = top_blk;
                        }
                    for (const Ent& e : t.ents)
                        if (rng.range(0, 1) == 0) {
                            const int px = c * 16 + e.x, y = int(e.y) + 16 * dv;
                            if (y >= 8 && y <= 176) forest_ents.push_back({e.type, uint8_t(y), uint8_t(px & 0xff), e.param}), forest_px.push_back(px);
                            if (y >= 8 && y <= 176) chunk_ents[size_t((px / 16) / kCols)].push_back({e.type, uint8_t(y), uint8_t(((px / 16) % kCols) * 16 + (px & 15)), e.param});
                        }
                    last = c + t.w;
                    c = last;
                    nfeat++;
                }
            }
        }
        for (size_t k = 0; k < chunk_ents.size(); k++) {
            auto& v = chunk_ents[k];
            v.erase(std::remove_if(v.begin(), v.end(), [&](const Ent& e) {
                        if (!dweller[e.type]) return false;
                        const int px = int(k) * kCols * 16 + e.x;
                        for (size_t n = 0; n < forest_ents.size(); n++)
                            if (forest_px[n] == px && forest_ents[n].y == e.y && forest_ents[n].type == e.type) return false;
                        return true;
                    }),
                    v.end());
        }
    }

    if (arena) {
        std::vector<int> kinds;
        for (int t = 0; t < 256; t++)
            if (t != kSkull && t != kQ && t != kStar && t != bg && s.solid[size_t(t)] && (flag(t) == 6 || flag(t) == 7) && freq[size_t(t)] > 0 && !invisible(t, bg))
                kinds.push_back(t);
        if (kinds.empty()) {
            int best = -1;
            for (int t = 0; t < 256; t++)
                if (t != bg && s.solid[size_t(t)] && !invisible(t, bg) && (best < 0 || freq[size_t(t)] > freq[size_t(best)])) best = t;
            if (best >= 0) kinds.push_back(best);
        }
        const int k1 = kinds.empty() ? -1 : kinds[size_t(rng.range(0, int(kinds.size()) - 1))];
        const int k2 = kinds.empty() ? -1 : kinds[size_t(rng.range(0, int(kinds.size()) - 1))];
        if (std::getenv("AK_KINDS_DEBUG")) {
            fprintf(stderr, "arena kinds (level %d):", level);
            for (int t : kinds) fprintf(stderr, " %02x(f%d t%x)", t, flag(t), s.tiles[size_t(t)]);
            fprintf(stderr, "\n");
        }
        int hard = -1;
        {
            std::vector<int> cnt2(256, 0);
            for (int c = 0; c < SC; c++)
                for (int r = 0; r < kRows; r++) {
                    const int b = s.at(r, c);
                    if (b == bg || s.tiles[size_t(b)] != 0xf || flag(b) != 4 || invisible(b, bg)) continue;
                    if (std::find(ground.begin(), ground.end(), b) != ground.end()) continue;
                    if (r < top_of(c)) cnt2[size_t(b)]++;
                }
            const int best = int(std::max_element(cnt2.begin(), cnt2.end()) - cnt2.begin());
            if (cnt2[size_t(best)] >= 3) hard = best;
            if (std::getenv("AK_KINDS_DEBUG")) fprintf(stderr, "arena hard %02x\n", best);
            if (hard < 0) {
                for (int b : ground)
                    if (s.tiles[size_t(b)] == 0xf && flag(b) == 4 && !invisible(b, bg)) {
                        hard = b;
                        break;
                    }
            }
        }
        const int f = floor0, mid = C / 2;
        struct Bar {
            int dr, dc, w, h;
        };
        const int shape_f = f;
        auto put = [&](const Bar& q) {
            const int roll = rng.range(0, 9);
            const int kind = hard >= 0 && (q.h == 0 ? roll < 7 : roll < 3) ? hard : roll < 8 ? k1 : k2;
            if (kind < 0) return;
            const int dc = arena_narrow ? (q.dc * 3) / 4 : q.dc, w = arena_narrow ? std::max(1, (q.w * 3 + 2) / 4) : q.w;
            const int lo = arena_narrow ? mid - 6 : 0, hi = arena_narrow ? mid + 6 : C;
            const int r0 = shape_f - q.dr, r1 = q.h ? r0 + q.h - 1 : f - 1;
            auto near_pit = [&](int x, int d) {
                for (int k = x - d; k <= x + d; k++)
                    if (k >= 0 && k < C && pit[size_t(k)] && k > mid - 10 && k < mid + 10) return true;
                return false;
            };
            (void)near_pit;
            for (int r = r0; r <= r1; r++)
                for (int x = mid + dc; x < mid + dc + w; x++) {
                    if (r >= 1 && x >= lo && x < hi && x >= 0 && x < C && B(r, x) == bg) B(r, x) = kind, rnd[size_t(r * C + x)] = 1;
                }
        };
        static const std::vector<std::vector<Bar>> kShapes = {
            {{3, -6, 3, 1}, {3, 3, 3, 1}, {6, -2, 4, 1}},
            {{3, -7, 4, 1}, {5, -1, 2, 1}, {3, 3, 4, 1}, {7, -6, 2, 1}, {7, 4, 2, 1}},
            {{1, -3, 6, 0}, {2, -2, 4, 0}, {3, -1, 2, 0}, {3, -8, 2, 1}, {3, 6, 2, 1}},
            {{1, -8, 1, 0}, {2, -7, 1, 0}, {3, -6, 1, 0}, {5, -3, 6, 1},
             {3, 5, 1, 0}, {2, 6, 1, 0}, {1, 7, 1, 0}},
            {{3, -7, 3, 1}, {5, -2, 4, 1}, {3, 4, 3, 1}, {8, -1, 2, 1}},
            {{1, -4, 1, 0}, {1, 3, 1, 0}, {3, -8, 3, 1}, {3, 5, 3, 1}, {5, -2, 4, 1}},
        };
        static const std::vector<Bar> kWithIsles = {{2, -1, 2, 0}};
        if (arena_isles && isle_mode == 1)
            for (const Bar& q : kWithIsles) put(q);
        else if (arena_isles)
            for (const Isle& is : isles) {
                const int dc = is.c0 + is.w / 2 - 1 - C / 2;
                put({floor0 - is.top + 3, arena_narrow ? (dc * 4) / 3 : dc, 2, 1});
            }
        else {
            int pick = rng.range(0, int(kShapes.size()) - 1);
            if (arena_narrow && pick == 3) pick = rng.range(0, 1) ? 2 : 5;
            const std::vector<Bar>& sh = kShapes[size_t(pick)];
            int fa = 0, fb = C;
            while (fa < C && pit[size_t(fa)]) fa++;
            while (fb > fa && pit[size_t(fb - 1)]) fb--;
            bool clash = false;
            for (const Bar& q : sh) {
                const int dc = arena_narrow ? (q.dc * 3) / 4 : q.dc, w = arena_narrow ? std::max(1, (q.w * 3 + 2) / 4) : q.w;
                if (q.h > 0 && q.dr > 4) continue;
                const int d = q.h == 0 ? 1 : 2;
                for (int x = mid + dc - d; x < mid + dc + w + d; x++)
                    if (x >= fa && x < fb && pit[size_t(x)]) clash = true;
            }
            if (clash)
                for (int k = std::max(fa, 1); k < fb; k++) {
                    if (!pit[size_t(k)]) continue;
                    int src = k - 1;
                    while (src > 0 && pit[size_t(src)]) src--;
                    for (int r = 0; r < kRows; r++) B(r, k) = B(r, src), M(r, k) = M(r, src);
                    pit[size_t(k)] = 0, h[size_t(k)] = h[size_t(src)], under[size_t(k)] = under[size_t(src)];
                }
            for (const Bar& q : sh) put(q);
        }
        if (have_box) {
            std::vector<std::pair<int, int>> tops;
            for (int r = 4; r < kRows; r++)
                for (int x = 0; x < C; x++)
                    if (B(r, x) != bg && M(r, x) == 0 && B(r - 1, x) == bg) tops.emplace_back(r, x);
            for (size_t k = tops.size(); k > 1; k--) std::swap(tops[k - 1], tops[size_t(rng.range(0, int(k) - 1))]);
            std::stable_partition(tops.begin(), tops.end(), [&](const std::pair<int, int>& q) {
                return (q.second > 0 && B(q.first, q.second - 1) == bg) || (q.second + 1 < C && B(q.first, q.second + 1) == bg);
            });
            const int nq = rng.range(3, 4);
            for (size_t k = 0; k < tops.size() && int(k) < 1 + nq; k++) {
                const int r = tops[k].first, x = tops[k].second;
                B(r, x) = k == 0 ? kSkull : kQ;
                if (k == 0) continue;
                for (int dx : {-1, 1}) {
                    const int x2 = x + dx;
                    bool open = x2 >= 0 && x2 < C && k1 >= 0;
                    for (int y = r - 2; y <= r + 2 && open; y++) open = y < 0 || y >= kRows || (B(y, x2) == bg && M(y, x2) == 0);
                    if (open && rng.range(0, 2) > 0) B(r, x2) = k1;
                }
            }
        }
        for (bool again = true; again;) {
            again = false;
            auto solid_b = [&](int r, int c) { return r >= 0 && r < kRows && c >= 0 && c < C && (M(r, c) == 1 || (B(r, c) != bg && s.solid[size_t(B(r, c))])); };
            for (int r = 3; r < kRows; r++)
                for (int c = 0; c < C; c++)
                    if (solid_b(r, c) && !solid_b(r - 1, c) && solid_b(r - 2, c) && M(r - 2, c) == 0) B(r - 2, c) = bg, again = true;
        }
        if (castle) {
            std::vector<int> fl;
            for (int c = C / 2 - 7; c <= C / 2 + 6; c++)
                if (c > 0 && c + 1 < C && !pit[size_t(c)] && h[size_t(c)] < kRows && h[size_t(c)] >= 1 && M(h[size_t(c)], c) == 1 &&
                    B(h[size_t(c)] - 1, c) == bg && std::abs(c - (C / 2 - 1)) > 1 && std::abs(c - C / 2) > 1)
                    fl.push_back(c);
            for (int i = int(fl.size()) - 1; i > 0; i--) std::swap(fl[size_t(i)], fl[size_t(rng.range(0, i))]);
            std::vector<int> used;
            auto far_from = [&](int c, int d) {
                for (int u : used)
                    if (std::abs(u - c) < d) return false;
                return true;
            };
            int traps = 0;
            for (int c : fl)
                if (traps < 2 && far_from(c, 4)) B(h[size_t(c)], c) = 8, used.push_back(c), traps++;
            {
                const int spike = castle == 16 ? 0x54 : 0xe6;
                for (int c : fl) {
                    const int r = h[size_t(c)];
                    if (!far_from(c, 3) || !far_from(c + 1, 3) || h[size_t(c + 1)] != r || pit[size_t(c + 1)] || B(r - 1, c + 1) != bg) continue;
                    if (r < 3 || B(r - 2, c) != bg || B(r - 2, c + 1) != bg) continue;
                    B(r - 1, c) = B(r - 1, c + 1) = spike;
                    used.push_back(c), used.push_back(c + 1);
                    break;
                }
            }
            {
                std::vector<int> starts;
                for (int k0 = C / 2 - 8; k0 <= C / 2 + 6; k0++)
                    if (k0 + 2 < C / 2 - 1 || k0 > C / 2) starts.push_back(k0);
                for (int i = int(starts.size()) - 1; i > 0; i--) std::swap(starts[size_t(i)], starts[size_t(rng.range(0, i))]);
                static const bool trap_old = std::getenv("AK_ARENA_TRAP_OLD") != nullptr;
                for (int k0 : starts) {
                    if (!out) break;
                    if (!trap_old && k0 + 2 > C / 2 + 7) continue;
                    const int r = h[size_t(k0)];
                    if (r < 3 || r >= kRows) continue;
                    bool ok = true;
                    for (int k = k0; k < k0 + 3 && ok; k++)
                        ok = k > 0 && k < C && !pit[size_t(k)] && h[size_t(k)] == r && far_from(k, 1) && B(r - 1, k) == bg && M(r, k) == 1;
                    if (!ok) continue;
                    int bc = -1;
                    for (int cand : {k0 + 4, k0 - 2, k0 + 5, k0 - 3})
                        if (cand > 0 && cand < C && !pit[size_t(cand)] && h[size_t(cand)] == r && B(r - 1, cand) == bg && B(r - 2, cand) == bg &&
                            far_from(cand, 1)) {
                            bc = cand;
                            break;
                        }
                    if (bc < 0) continue;
                    B(r - 1, bc) = 0x09;
                    out->trap_c0 = k0, out->trap_w = 3, out->trap_r = r, out->button_r = r - 1, out->button_c = bc;
                    for (int k = k0; k < k0 + 3; k++) used.push_back(k);
                    used.push_back(bc);
                    break;
                }
            }
            if (castle == 11) {
                int n = 0;
                std::vector<int> cols;
                for (int c = C / 2 - 8; c <= C / 2 + 7; c++)
                    if (c > 0 && c < C && !pit[size_t(c)] && h[size_t(c)] < kRows && std::abs(c - C / 2) > 1 && c != C / 2 - 2) cols.push_back(c);
                for (int i = int(cols.size()) - 1; i > 0; i--) std::swap(cols[size_t(i)], cols[size_t(rng.range(0, i))]);
                for (int c : cols) {
                    if (n >= 2 || !far_from(c, 3)) continue;
                    bool clear = true;
                    for (int r = 0; r < 5 && clear; r++) clear = B(r, c) == bg;
                    if (!clear) continue;
                    B(0, c) = 0xe4, B(1, c) = 0xe5;
                    used.push_back(c), n++;
                }
                if (std::getenv("AK_KINDS_DEBUG")) fprintf(stderr, "arena crushers %d of %d floor columns\n", n, int(cols.size()));
            }
            if (castle == 16) {
                const int x0 = C / 2 - 2 + rng.range(-4, 3);
                for (int x = x0; x < x0 + 3; x++) B(1, x) = 0x59;
            }
        }
        if (level == 7 || level == 8) {
            const int top = level == 7 ? 0xbe : 0xdf, body = level == 7 ? 0xbf : 0xe0;
            const int side = rng.range(0, 1) ? 1 : -1;
            for (int tries = 0; tries < 6; tries++) {
                const int k0 = side > 0 ? C / 2 + rng.range(1, 3) : C / 2 - 4 - rng.range(0, 2);
                const int r = h[size_t(k0)];
                bool ok = r + 1 < kRows;
                for (int k = k0; k < k0 + 3 && ok; k++)
                    ok = !pit[size_t(k)] && h[size_t(k)] == r && under[size_t(k)] >= r + 1 && B(r - 1, k) == bg && M(r, k) == 1;
                for (int k = k0 - 1; k <= k0 + 3 && ok; k++)
                    for (int y = r - 5; y < r && ok; y++) ok = y < 0 || (k >= 0 && k < C && M(y, k) == 0 && B(y, k) == bg);
                if (!ok) continue;
                for (int k = k0; k < k0 + 3; k++) B(r, k) = top, B(r + 1, k) = body;
                break;
            }
        }
        {
            auto build = [&](std::vector<uint8_t>& so, std::vector<uint8_t>& de) {
                so.assign(size_t(kRows * C), 0), de.assign(size_t(kRows * C), 0);
                for (int r = 0; r < kRows; r++)
                    for (int c = 0; c < C; c++) {
                        const int b = B(r, c);
                        so[size_t(r * C + c)] = M(r, c) == 1 || (b != bg && s.solid[size_t(b)]);
                        de[size_t(r * C + c)] = b != bg && flag(b) == 3;
                    }
            };
            auto ours = [&](int r, int c) { return r >= 0 && r < kRows && c >= 0 && c < C && M(r, c) == 0 && B(r, c) != bg && flag(B(r, c)) != 3; };
            std::vector<uint8_t> so, de;
            int fixed = 0;
            static const bool no_fix = std::getenv("AK_NO_FLOWFIX") != nullptr;
            for (int round = 0; round < 12 && !no_fix; round++) {
                build(so, de);
                const Flow f = flow(so, de, kRows, C);
                int n = 0;
                for (int at : f.crawl_at) {
                    if (ours(at / C - 2, at % C)) B(at / C - 2, at % C) = bg, n++;
                    else if (ours(at / C, at % C)) B(at / C, at % C) = bg, n++;
                }
                for (int at : f.trap_at) {
                    const int r = at / C, c = at % C;
                    bool done = false;
                    for (int y = r - 2; y >= r - 4 && !done; y--)
                        if (ours(y, c)) B(y, c) = bg, done = true, n++;
                    for (int dc : {-1, 1})
                        for (int y = r - 1; y >= r - 4 && !done; y--)
                            if (ours(y, c + dc) && (y == 0 || !ours(y - 1, c + dc))) B(y, c + dc) = bg, done = true, n++;
                }
                static const bool isle_old = std::getenv("AK_ISLE_ROOF_OLD") != nullptr;
                for (int at : f.unreached_at)
                    if (ours(at / C, at % C)) B(at / C, at % C) = bg, n++;
                if (n == 0 && !isle_old)
                    for (int at : f.unreached_at)
                        for (int r = at / C, c = at % C, y = r - 2; y >= r - 4; y--)
                            if (ours(y, c)) {
                                B(y, c) = bg, n++;
                                break;
                            }
                fixed += n;
                if (n && std::getenv("AK_FLOW_DEBUG"))
                    fprintf(stderr, "flow fix round %d: %d (crawl %d, trap %d, unreached %d)\n", round, n, f.crawl, f.trap, f.unreached);
                if (n == 0) break;
            }
            build(so, de);
            if (out) out->flow = flow(so, de, kRows, C), out->flow.fixed = fixed;
        }
        if (const char* e = std::getenv("AK_BLOCK_ROW")) {
            int x = C / 2 - 8;
            for (const char* q = e; *q && x < C;) {
                B(2, x++) = int(strtol(q, nullptr, 16));
                while (*q && *q != ',') q++;
                if (*q == ',') q++;
            }
        }
    }
    int next_ok = 0;
    int last_kind[7] = {-100, -100, -100, -100, -100, -100, -100};
    int sblk = -1;
    if (!arena && !water && !castle) {
        std::vector<int> kinds;
        for (int t = 0; t < 256; t++)
            if (t != kSkull && t != kQ && t != kStar && t != bg && s.solid[size_t(t)] && s.tiles[size_t(t)] == 0xf && (flag(t) == 6 || flag(t) == 7) &&
                freq[size_t(t)] > 0 && !invisible(t, bg))
                kinds.push_back(t);
        if (!kinds.empty()) sblk = kinds[size_t(rng.range(0, int(kinds.size()) - 1))];
        else {
            std::vector<int> cnt2(256, 0);
            for (int c = 0; c < SC; c++)
                for (int r = 0; r < kRows; r++) {
                    const int b = s.at(r, c);
                    if (b == bg || s.tiles[size_t(b)] != 0xf || flag(b) != 4 || invisible(b, bg)) continue;
                    if (std::find(ground.begin(), ground.end(), b) != ground.end()) continue;
                    if (r < top_of(c)) cnt2[size_t(b)]++;
                }
            const int best = int(std::max_element(cnt2.begin(), cnt2.end()) - cnt2.begin());
            if (cnt2[size_t(best)] >= 3) sblk = best;
            for (size_t i = 0; sblk < 0 && i < ground.size(); i++)
                if (s.tiles[size_t(ground[i])] == 0xf && s.solid[size_t(ground[i])]) sblk = ground[i];
        }
    }
    struct SBar {
        int dr, dc, w, h, fill;
    };
    struct SShape {
        int foot;
        std::vector<SBar> bars;
    };
    static const std::vector<SShape> kStructs = {
        {6, {{3, 1, 4, 1, 0}, {3, 2, 1, 1, 1}}},
        {8, {{3, 0, 3, 1, 0}, {6, 4, 3, 1, 0}, {7, 5, 1, 1, 3}}},
        {6, {{2, 0, 1, 0, 0}, {2, 4, 1, 0, 0}, {3, 0, 5, 1, 0}, {4, 2, 1, 1, 2}}},
        {8, {{1, 0, 1, 0, 0}, {2, 1, 1, 0, 0}, {3, 3, 4, 1, 0}, {6, 4, 2, 1, 1}}},
        {8, {{3, 0, 2, 1, 0}, {3, 5, 2, 1, 0}, {5, 3, 1, 1, 3}}},
    };
    auto try_struct = [&](int c, int t) {
        if (sblk < 0) return 0;
        std::vector<int> order(kStructs.size());
        for (int i = 0; i < int(order.size()); i++) order[size_t(i)] = i;
        for (int i = int(order.size()) - 1; i > 0; i--) std::swap(order[size_t(i)], order[size_t(rng.range(0, i))]);
        for (int oi : order) {
            const SShape& sh = kStructs[size_t(oi)];
            if (c + sh.foot >= gen1 - 4) continue;
            bool ok = true;
            for (const SBar& q : sh.bars) {
                const int r0 = t - q.dr, r1 = q.h ? r0 + q.h - 1 : t - 1;
                if (r0 < 2 || ((q.fill == 1 || q.fill == 2) && (r0 < 4 || !have_box)) || (q.fill == 3 && !have_bag)) ok = false;
                for (int x = c + q.dc; x < c + q.dc + q.w && ok; x++) {
                    if (kept[size_t(x)] || shaped[size_t(x)]) ok = false;
                    else if (q.h == 0) ok = !pit[size_t(x)] && h[size_t(x)] == t;
                    else ok = r1 < h[size_t(x)] - 2;
                }
                if (ok && !free_(r0 - 1, c + q.dc, r1 - r0 + 2, q.w)) ok = false;
                if (!ok) break;
            }
            if (oi == 2 && (c < 1 || c + 5 >= C || (h[size_t(c - 1)] > t && h[size_t(c + 5)] < t) || pit[size_t(c - 1)] || pit[size_t(c + 5)])) ok = false;
            if (!ok) continue;
            for (const SBar& q : sh.bars) {
                const int r0 = t - q.dr, r1 = q.h ? r0 + q.h - 1 : t - 1;
                const int b = q.fill == 1 ? kQ : q.fill == 2 ? kStar : q.fill == 3 ? kBag : sblk;
                for (int r = r0; r <= r1; r++)
                    for (int x = c + q.dc; x < c + q.dc + q.w; x++) B(r, x) = b, rnd[size_t(r * C + x)] = q.fill == 0;
            }
            return sh.foot;
        }
        return 0;
    };
    int nstruct = 0;
    auto far_from = [&](int kind, int c) { return c - last_kind[kind] >= kCols; };
    for (int c = kCols + 2; !arena && c < gen1 - 6; c++) {
        if (kept[size_t(c)] || pit[size_t(c)] || shaped[size_t(c)] || c < next_ok) continue;
        if (pit[size_t(c - 1)] || pit[size_t(c - 2)]) continue;
        const int t = h[size_t(c)];
        const int c_before = c;
        int run = 0;
        while (c + run < gen1 && !pit[size_t(c + run)] && !kept[size_t(c + run)] && !shaped[size_t(c + run)] && h[size_t(c + run)] == t && run < 6) run++;
        const int roll = rng.range(0, 99);
        if (roll >= (style == 3 ? 50 : 62) && roll < (style == 3 ? 86 : 78) && far_from(5, c)) {
            if (const int w = try_struct(c, t)) {
                last_kind[5] = c, c += w, nstruct++, nfeat++;
            }
        } else if (roll >= 40 && roll < 66 && !standing.empty()) {
            const int want = rng.range(0, 2) ? rng.range(1, 3) : 1;
            for (int n = 0, tries = 0; n < want && tries < 6; tries++) {
                const Stamp& sp = standing[size_t(rng.range(0, int(standing.size()) - 1))];
                bool okp = c + sp.w < gen1;
                for (int x = 0; x < sp.w && okp; x++) okp = !pit[size_t(c + x)] && h[size_t(c + x)] == t && !kept[size_t(c + x)] && !shaped[size_t(c + x)];
                if (!okp || !free_(t - sp.h, c, sp.h, sp.w) || !beside_ok(sp, t - sp.h, c)) continue;
                for (auto& q : sp.cells) B(t - sp.h + q[0], c + q[1]) = q[2];
                c += sp.w + rng.range(0, 1), n++;
            }
        } else if (roll < 10 && have_box && run >= 3 && far_from(0, c) && free_(t - 4, c, 1, 3)) {
            last_kind[0] = c;
            static const int rows[][3] = {{kStar, kQ, kStar}, {kStar, kStar, kStar}, {kQ, kSkull, kQ}, {kStar, kSkull, kStar}};
            const auto& rw = rows[rng.range(0, 3)];
            for (int k = 0; k < 3; k++) B(t - 4, c + k) = rw[k];
            c += 3, nfeat++;
        } else if (roll < 16 && have_rock && flat[size_t(c)] && c + 3 < gen1 && far_from(1, c) && free_(t - 4, c, 4, 1)) {
            last_kind[1] = c;
            const int hh = std::min(4, rng.range(2, 2 + tier));
            for (int k = 1; k <= hh && t - k >= 1; k++) B(t - k, c) = kRock;
            c += 2, nfeat++;
        } else if (roll < 20 && have_rock && have_box && run >= 4 && far_from(2, c) && free_(t - 3, c, 3, 4)) {
            last_kind[2] = c;
            for (int y = t - 3; y < t; y++)
                for (int x = c; x < c + 4; x++) B(y, x) = kRock;
            const int inside = rng.range(0, 3);
            B(t - 2, c + 1) = inside == 1 && have_bag ? kBag : inside == 2 ? kStar : kQ;
            if (inside == 1 && have_bag) B(t - 2, c + 2) = kBag;
            if (inside == 2) B(t - 2, c + 2) = kQ;
            c += 5, nfeat++;
        } else if (roll < 25 && have_box && run >= 5 && far_from(3, c) && free_(t - 3, c, 3, 5)) {
            last_kind[3] = c;
            const int hs[5] = {1, 2, 3, 2, 1};
            for (int x = 0; x < 5; x++)
                for (int k = 1; k <= hs[x]; k++) B(t - k, c + x) = kStar;
            c += 6, nfeat++;
        } else if (roll < 30 && !standing.empty()) {
            const Stamp& sp = standing[size_t(rng.range(0, int(standing.size()) - 1))];
            bool okp = c + sp.w < gen1;
            for (int x = 0; x < sp.w && okp; x++) okp = !pit[size_t(c + x)] && h[size_t(c + x)] == t && !kept[size_t(c + x)] && !shaped[size_t(c + x)];
            if (okp && free_(t - sp.h, c, sp.h, sp.w) && beside_ok(sp, t - sp.h, c)) {
                for (auto& q : sp.cells) B(t - sp.h + q[0], c + q[1]) = q[2];
                c += sp.w;
            }
        } else if (roll >= 78 && roll < 86 && have_box && run >= 5 && t >= 8 && far_from(6, c) && free_(t - 7, c, 7, 6)) {
            last_kind[6] = c;
            B(t - 3, c) = B(t - 3, c + 1) = kStar;
            B(t - 5, c + 3) = B(t - 5, c + 4) = kStar;
            B(t - 6, c + 4) = have_bag && rng.range(0, 1) ? kBag : kQ;
            c += 6, nfeat++;
        } else if (roll < 36 && have_bag && far_from(4, c) && free_(t - rng.range(2, 4), c, 1, 1)) {
            last_kind[4] = c;
            for (int y = t - 4; y <= t - 2; y++)
                if (free_(y, c, 1, 1)) {
                    B(y, c) = kBag;
                    break;
                }
        }
        bool placed = c != c_before;
        for (int y = 0; y < kRows && !placed; y++) placed = B(y, c_before) != bg && fix[size_t(y * C + c_before)] == bg;
        next_ok = c + (placed ? rng.range(2, 5) : rng.range(1, 2));
    }
    for (const GShape& g : gshapes) {
        const int roof = g.floor - 3;
        int top = roof;
        if (g.kind == 0) top = std::max(1, roof - (g.w >= 8 ? 2 : 1));
        if (have_bag) {
            const int cw = g.w >= 8 ? 3 : 2;
            const int bc = g.kind == 0 ? g.c + g.w / 2 : g.kind == 3 ? g.c + g.w - cw : g.c + cw - 1;
            if (rng.range(0, 3) > 0 && B(g.floor - 1, bc) == bg) B(g.floor - 1, bc) = kBag;
        }
        const int t0 = g.c + (g.kind == 0 && g.w >= 8 ? 3 : 1) + (g.kind == 0), t1 = g.c + g.w - 1 - (g.kind == 0 && g.w >= 8 ? 3 : 1) - (g.kind == 0);
        bool put = false;
        for (int tries = 0; tries < 4 && !put && !standing.empty(); tries++) {
            const Stamp& sp = standing[size_t(rng.range(0, int(standing.size()) - 1))];
            if (sp.w > t1 - t0 + 1 || top - sp.h < 1) continue;
            const int x0 = t0 + rng.range(0, t1 - t0 + 1 - sp.w);
            if (!free_(top - sp.h, x0, sp.h, sp.w) || !beside_ok(sp, top - sp.h, x0)) continue;
            for (auto& q : sp.cells) B(top - sp.h + q[0], x0 + q[1]) = q[2];
            put = true;
        }
        if (!put && have_box && top >= 3 && rng.range(0, 1) && free_(top - 3, (t0 + t1) / 2, 1, 1)) B(top - 3, (t0 + t1) / 2) = kQ;
        nfeat++;
    }
    for (int c = 6; !arena && c < gen1 - 6; c++)
        if (pit[size_t(c)] && !pit[size_t(c - 1)] && have_box && rng.range(0, 2) == 0) {
            const int t = h[size_t(c - 1)] - 3;
            if (t >= 2 && free_(t, c, 1, 2)) B(t, c) = B(t, c + 1) = kStar;
        } else if (pit[size_t(c)] && !pit[size_t(c - 1)] && have_bag && rng.range(0, 1) == 0) {
            int w = 0;
            while (c + w < gen1 && pit[size_t(c + w)]) w++;
            const int t = h[size_t(c - 1)];
            if (w < 2 || w > 5 || c + w >= gen1 || h[size_t(c + w)] < t - 1) continue;
            for (int k = 0; k < w; k++) {
                const int r = t - (k == 0 || k == w - 1 ? 2 : 3);
                if (r >= 2 && free_(r, c + k, 1, 1)) B(r, c + k) = kBag;
            }
            c += w;
        }
    if (have_bag && !arena && !castle && !water && SC > 0) {
        int have = 0;
        for (int y = 0; y < kRows; y++)
            for (int x = 0; x < gen1; x++) have += B(y, x) == kBag || fix[size_t(y * C + x)] == kBag;
        const int want = int(double(freq[kBag]) * double(kCols) / double(SC) * double(gen1) / double(kCols) + 0.5);
        for (int tries = 0; have < want && tries < 600 && gen1 - 4 > kCols; tries++) {
            const int c = rng.range(kCols, gen1 - 4);
            const int t = h[size_t(c)];
            const int n = std::min(want - have, rng.range(0, 2) ? 1 : rng.range(2, 3));
            const int r = t - rng.range(2, 4);
            if (r < 2) continue;
            bool ok = true;
            for (int k = 0; k < n && ok; k++)
                ok = c + k < gen1 && !pit[size_t(c + k)] && !kept[size_t(c + k)] && h[size_t(c + k)] == t && free_(r, c + k, t - r, 1);
            ok = ok && free_(r - 1, c - 1, 1, n + 2) && free_(r, c - 1, 1, 1) && free_(r, c + n, 1, 1);
            if (!ok) continue;
            for (int k = 0; k < n; k++) B(r, c + k) = kBag;
            have += n;
        }
    }
    {
        const int slot = water ? kCols / 3 : kCols / 2;
        int last_r = -1;
        for (int c0 = 0; c0 + 2 < C && !floating.empty() && !castle; c0 += slot) {
            if (rng.range(0, 9) < 3) continue;
            const Stamp& sp = floating[size_t(rng.range(0, int(floating.size()) - 1))];
            const int c = std::min(C - sp.w - 1, c0 + rng.range(0, std::max(0, slot - sp.w)));
            int r = water ? rng.range(3, 6) : rng.range(0, 3);
            if (r == last_r) r = water ? (r == 6 ? 3 : r + 1) : (r == 3 ? 0 : r + 1);
            bool solidish = false;
            for (auto& q : sp.cells) solidish |= q[2] == kBag || (q[2] != bg && s.solid[size_t(q[2])]);
            if (solidish && !water) {
                int top = kRows;
                for (int x = std::max(0, c); x < std::min(C, c + sp.w); x++) top = std::min(top, pit[size_t(x)] ? kRows : h[size_t(x)]);
                if (top >= kRows) continue;
                r = top - sp.h - rng.range(2, 3);
                if (r < 1) continue;
            }
            bool okp = c >= 0;
            for (int x = c; x < c + sp.w && okp; x++) okp = !kept[size_t(x)];
            if (okp && free_(r, c, sp.h, sp.w) && beside_ok(sp, r, c)) {
                for (auto& q : sp.cells) B(r + q[0], c + q[1]) = q[2];
                last_r = r;
            }
        }
    }

    struct Pool {
        Ent e;
        int top;
        bool stands;
        int pit_off = -1;
    };
    std::vector<Pool> pool;
    std::vector<uint8_t> stands_kind(256, 0);
    for (int c = kCols; c < SC - kCols; c++)
        for (const Ent& e : s.ents[size_t(c)]) {
            const int fr = (int(e.y) + 16) / 16;
            const bool st = fr >= 0 && fr < kRows && s.solid[size_t(s.at(fr, c))];
            if (st) stands_kind[e.type] = 1;
            if (dweller[e.type] || not_creature(e.type)) continue;
            pool.push_back({e, top_of(c), st});
            if (e.type == 0x2c)
                for (int r = std::max(0, int(e.y) / 16); r < kRows && pool.back().pit_off < 0; r++)
                    if (s.at(r, c) != bg && flag(s.at(r, c)) == 3) pool.back().pit_off = int(e.y) - 16 * r;
        }
    auto lake_kind = [](int t) { return t == 0x23 || t == 0x2e || t == 0x35 || t == 0x30 || t == 0x34 || t == 0x31 || t == 0x32; };
    auto drawn_here = [&](int t) {
        const bool fish = t == 0x30 || t == 0x34, killer = t == 0x2e || t == 0x35, horse = t == 0x31 || t == 0x32, merman = t == 0x23;
        switch (level) {
        case 3: return fish || killer || horse;
        case 5: return fish || killer;
        case 9: return fish || merman;
        default: return fish;
        }
    };
    if (water) {
        pool.clear();
        for (int lake : {3, 5, 9})
            for (int row : {0, 1}) {
                Source ls;
                std::string e2;
                if (!read_source(r, lake, ls, &e2, row)) continue;
                for (int c = 0; c < ls.cols(); c++)
                    for (const Ent& e : ls.ents[size_t(c)])
                        if (lake_kind(e.type) && drawn_here(e.type)) pool.push_back({e, kRows, false});
            }
        for (auto& v : chunk_ents)
            v.erase(std::remove_if(v.begin(), v.end(), [&](const Ent& e) { return !(lake_kind(e.type) && drawn_here(e.type)) && !(level == 3 && e.type == 0x3e); }),
                    v.end());
    }
    if (!with_shop) lists[0] = {0};
    StormClouds storm;
    for (int k = 0; k < screens; k++) {
        storm.add_list(lists[size_t(k)], k * 256, 0);
        if (lists[size_t(k)].empty())
            for (const Ent& e : chunk_ents[size_t(k)])
                if (is_storm(e.type)) storm.at.push_back({k * 256 + e.x, e.y});
    }
    std::vector<int> placed_kind(256, 0), share_n(256, 0);
    int placed_all = 0;
    int owed = 0;
    static const bool carry_old = std::getenv("AK_KIND_MIX_OLD") || std::getenv("AK_FILL_OLD");
    for (const Pool& q : pool) share_n[q.e.type]++;
    for (int k = 0; k < screens; k++) {
        if (!lists[size_t(k)].empty()) continue;
        std::vector<Ent> es = chunk_ents[size_t(k)];
        static const bool piece_feet_old = std::getenv("AK_PIECE_FEET_OLD") != nullptr;
        if (!piece_feet_old && !water && !arena)
            es.erase(std::remove_if(es.begin(), es.end(),
                                    [&](const Ent& e) {
                                        if (kind_flies(e.type) || dweller[e.type]) return false;
                                        const int c = k * kCols + e.x / 16, fr = (int(e.y) + 16) / 16;
                                        auto sol = [&](int cc) {
                                            if (fr < 0 || fr >= kRows || cc < 0 || cc >= C) return false;
                                            const int b = B(fr, cc);
                                            return M(fr, cc) == 1 || (b >= 0 && b != bg && s.solid[size_t(b)]);
                                        };
                                        return !sol(c) && !((e.x & 15) && sol(c + 1));
                                    }),
                     es.end());
        const int most = water ? std::min(8, 4 + index / 2) : std::min(7, 3 + index / 2);
        int want = k == 0 || arena ? 0 : rng.range(std::min(2 + index / 4, most), most);
        if (!carry_old && want > 0) want += owed;
        const int target = want;
        static const bool cap_old = std::getenv("AK_SCREEN_CAP_OLD") != nullptr;
        if (!cap_old && !arena) {
            auto count = [&](int kk) {
                if (kk < 0 || kk >= screens || lists[size_t(kk)].empty()) return 0;
                const size_t o = plain_at(lists[size_t(kk)]);
                return o < lists[size_t(kk)].size() ? int(lists[size_t(kk)][o]) : 0;
            };
            const int lim = std::max(0, std::min({6, 10 - count(k - 1), 10 - count(k + 1)}));
            if (int(es.size()) > lim) es.resize(size_t(lim));
            want = std::min(want, lim);
        }
        static const bool mix_old = std::getenv("AK_KIND_MIX_OLD") != nullptr;
        static const bool fill_old = mix_old || std::getenv("AK_FILL_OLD") != nullptr;
        std::vector<uint8_t> failed_here(256, 0);
        const Pool* held = nullptr;
        int held_tries = 0;
        for (int tries = 0; tries < (mix_old ? 150 : fill_old ? 300 : 1000) && int(es.size()) < want && !pool.empty(); tries++) {
            if (!mix_old && held && ++held_tries > (fill_old ? 24 : 40)) {
                const int failed = held->e.type;
                held = nullptr;
                if (!fill_old) failed_here[size_t(failed)] = 1;
                std::vector<const Pool*> under;
                for (const Pool& q : pool)
                    if (q.e.type != failed && !failed_here[q.e.type] && placed_kind[q.e.type] * int(pool.size()) < share_n[q.e.type] * (placed_all + 1)) under.push_back(&q);
                if (under.empty()) {
                    want--;
                    continue;
                }
                held = under[size_t(rng.range(0, int(under.size()) - 1))], held_tries = 1;
            }
            if (!mix_old && !held) {
                if (fill_old) held = &pool[size_t(rng.range(0, int(pool.size()) - 1))];
                else {
                    held = &pool[size_t(rng.range(0, int(pool.size()) - 1))];
                    if (failed_here[held->e.type]) {
                        held = nullptr, want--;
                        continue;
                    }
                }
                held_tries = 1;
            }
            const Pool& p = mix_old ? pool[size_t(rng.range(0, int(pool.size()) - 1))] : *held;
            const bool stands = p.stands && (mix_old || !kind_flies(p.e.type));
            const int x = rng.range(1, kCols - 2), c = k * kCols + x;
            if ((pit[size_t(c)] && (fill_old || p.e.type != 0x2c)) || c < 8) continue;
            const int dy = p.top < kRows && h[size_t(c)] < kRows ? 16 * (h[size_t(c)] - p.top) : 0;
            int y = int(p.e.y) + dy;
            if (!fill_old && p.e.type == 0x2c) {
                if (water || p.pit_off < 0 || c < 1 || c + 1 >= C || !pit[size_t(c - 1)] || !pit[size_t(c + 1)]) continue;
                int g = -1;
                for (int r = 1; r < kRows && g < 0; r++)
                    if (B(r, c) >= 0 && B(r, c) != bg) g = r;
                if (g < 0 || flag(B(g, c)) != 3) continue;
                y = 16 * g + p.pit_off;
                bool one = false;
                for (const Ent& e : es) one |= e.type == 0x2c && std::abs(int(e.x) - (x * 16 + (p.e.x & 15))) < 80;
                if (one || y < 16 || y > 176 || crowds(es, x * 16 + (p.e.x & 15), y)) continue;
                es.push_back({p.e.type, uint8_t(y), uint8_t(x * 16 + (p.e.x & 15)), p.e.param});
                held = nullptr, placed_kind[p.e.type]++, placed_all++;
                continue;
            }
            if (water && (p.e.type == 0x30 || p.e.type == 0x34 || p.e.type == 0x2e || p.e.type == 0x35)) {
                const int top = h[size_t(c)] < kRows ? h[size_t(c)] : kRows;
                if (top - 2 >= 4) y = 16 * rng.range(3, top - 2);
            }
            if (stands) {
                auto under_ok = [&](int yy) {
                    const int fr = (yy + 16) / 16;
                    if (fr < 1 || fr >= kRows) return false;
                    const int b = B(fr, c);
                    return M(fr, c) == 1 || (b != bg && s.solid[size_t(b)]);
                };
                int yy = y;
                while (yy <= 176 && !under_ok(yy)) yy += 16;
                if (yy > 176) continue;
                y = yy;
            }
            if (y < 8 || y > 176) continue;
            if (is_frog(p.e.type) && !std::getenv("AK_INSIDE_OLD") && !hop_clear([&](int rr, int cc) { cc += k * kCols; if (rr >= kRows || cc >= C) return false; const int b = B(rr, cc); return M(rr, cc) == 1 || (b != bg && s.solid[size_t(b)]); },
                                                x * 16 + (p.e.x & 15), y))
                continue;
            const int r = y / 16;
            auto open_cell = [&](int rr, int cc) {
                const int b = B(rr, cc);
                return b == bg || (!fill_old && M(rr, cc) != 1 && b >= 0 && !s.solid[size_t(b)] && flag(b) <= 1);
            };
            if (r < 0 || r >= kRows || !open_cell(r, c)) continue;
            if (p.top < kRows && int(p.e.y) + 16 >= 16 * p.top - 8) {
                bool room = h[size_t(c)] < kRows;
                for (int cc = c - 2; cc <= c + 2 && room; cc++)
                    room = cc >= 0 && cc < C && !pit[size_t(cc)] && h[size_t(cc)] == h[size_t(c)] && h[size_t(c)] >= 1 &&
                           open_cell(h[size_t(c)] - 1, cc) && (!kept[size_t(cc)] || !fill_old);
                if (!room) continue;
            }
            {
                const int fr = (y + 16) / 16;
                auto solid_cell = [&](int rr, int cc) {
                    if (rr < 0 || rr >= kRows || cc < 0 || cc >= C) return false;
                    const int b = B(rr, cc);
                    return M(rr, cc) == 1 || (b != bg && s.solid[size_t(b)]);
                };
                if (fr < kRows && solid_cell(fr, c)) {
                    bool ok = true;
                    const int reach = is_frog(p.e.type) ? 1 : 2;
                    for (int cc = c - reach; cc <= c + reach; cc++)
                        if (cc != c) ok = ok && solid_cell(fr, cc) && !solid_cell(fr - 1, cc);
                    static const bool on_box_old = std::getenv("AK_ON_BOX_OLD") != nullptr;
                    for (int cc = c - reach; cc <= c + reach && ok && !on_box_old; cc++)
                        if (cc >= 0 && cc < C && M(fr, cc) != 1 && B(fr, cc) >= 0 && B(fr, cc) != bg && s.solid[size_t(B(fr, cc))] && (flag(B(fr, cc)) & 6) == 6) ok = false;
                    if (!ok) continue;
                }
            }
            static const bool grass_old = std::getenv("AK_GRASS_OLD") != nullptr;
            if (nurari && !grass_old && (mix_old || !kind_flies(p.e.type)) && (y + 16) % 16 == 0 && (y + 16) / 16 < kRows && M((y + 16) / 16, c) == 1) y += 8;
            if (crowds(es, x * 16 + (p.e.x & 15), y)) continue;
            static const bool fly_in_old = std::getenv("AK_FLY_IN_OLD") != nullptr;
            if (kind_flies(p.e.type) && !fly_in_old) {
                const int px = x * 16 + (p.e.x & 15);
                bool in = false;
                for (int ty = (y + 1) / 8; ty <= (y + 14) / 8 && !in; ty++)
                    for (int tx = (px + 1) / 8; tx <= (px + 14) / 8 && !in; tx++) {
                        const int rr = ty / 2, cc = k * kCols + tx / 2;
                        if (rr < 0 || rr >= kRows || cc >= C || tx / 2 >= kCols) continue;
                        const int b = B(rr, cc);
                        in = M(rr, cc) == 1 || (b >= 0 && b != bg && (s.tiles[size_t(b)] >> ((ty & 1) * 2 + (tx & 1)) & 1));
                    }
                if (in) continue;
            }
            if (is_storm(p.e.type)) {
                const int sx = k * 256 + x * 16 + (p.e.x & 15);
                if (storm.crowded(sx, y)) continue;
                storm.at.push_back({sx, y});
            }
            es.push_back({p.e.type, uint8_t(y), uint8_t(x * 16 + (p.e.x & 15)), p.e.param});
            held = nullptr, placed_kind[p.e.type]++, placed_all++;
        }
        if (!carry_old && target > 0) owed = std::min(6, std::max(0, target - int(es.size())));
        std::vector<uint8_t>& v = lists[size_t(k)];
        v.push_back(uint8_t(es.size()));
        for (const Ent& e : es) v.insert(v.end(), {e.type, e.y, e.x, e.param});
    }
    const int joins = nfeat;
    std::vector<uint8_t> grid(size_t(kRows) * size_t(C));
    for (size_t i = 0; i < grid.size(); i++) grid[i] = uint8_t(blk[i] < 0 ? bg : blk[i]);
    if (water && !arena)
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < C - 4; c++) grid[size_t(r) * size_t(C) + size_t(c)] = uint8_t(bg);
    if (water == 3 && !arena && screens >= 6) {
        std::vector<int> pots;
        for (int k = 0; k < s.screens; k++)
            if (!s.lists[size_t(k)].empty() && s.lists[size_t(k)][0] == 0x82) pots.push_back(k);
        int k = -1;
        for (int d = 0; d < screens && k < 0 && !pots.empty(); d++)
            for (int kk : {screens * 2 / 3 + d, screens * 2 / 3 - d}) {
                if (k >= 0 || kk < 2 || kk >= screens - 1) continue;
                bool ok = true;
                for (int c = kk * kCols; c < (kk + 1) * kCols && ok; c++) ok = !kept[size_t(c)];
                if (ok) k = kk;
            }
        if (k >= 0) {
            const int k0 = pots[size_t(rng.range(0, int(pots.size()) - 1))];
            for (int rr = 3; rr < kRows; rr++)
                for (int x = 0; x < kCols; x++) grid[size_t(rr) * size_t(C) + size_t(k * kCols + x)] = uint8_t(s.at(rr, k0 * kCols + x));
            lists[size_t(k)] = s.lists[size_t(k0)];
            for (int x = 0; x < kCols; x++) kept[size_t(k * kCols + x)] = 1;
            if (out) out->octopus = 1;
        }
    }
    if (level == 7 && !arena && !castle && !water && s.solid[3] && s.solid[4] && !std::getenv("AK_PINK_STAR"))
        for (uint8_t& b : grid)
            if (b == 4) b = 3;
    if (water && !arena && s.solid[0x16] && s.solid[0x19] && s.solid[0x1a] && !std::getenv("AK_NO_HANGING")) {
        Rng hr{uint64_t(seed) * 2654435761u + uint64_t(index) * 40503u + 9u};
        auto open_to = [&](int c, int rows) {
            for (int r = 0; r < rows; r++) {
                const int b = grid[size_t(r) * size_t(C) + size_t(c)];
                if (b != bg && (s.solid[size_t(b)] || flag(b) > 1)) return false;
            }
            return true;
        };
        int hung = 0;
        const char* first = std::getenv("AK_HANGING_AT");
        for (int c = first ? atoi(first) : kCols + hr.range(4, 12); c + 10 < C - kCols - 4;) {
            const int most = std::min(6, 5 + index / 6);
            const int w = hr.range(0, 3) == 0 ? hr.range(7, 9) : hr.range(3, 6);
            const bool soft = s.solid[0x11] && w >= 4 && w < 7 && hr.range(0, 2) == 0;
            int D = hr.range(4, most);
            bool ok = false;
            for (; D >= 4 && !ok; D--) {
                ok = true;
                for (int x = c - 2; x < c + w + 2 && ok; x++) ok = open_to(x, D + 4);
                for (int x = c; x < c + w && ok; x++)
                    for (int r = 0; r < D && ok; r++) ok = grid[size_t(r) * size_t(C) + size_t(x)] == bg;
                if (ok) break;
            }
            if (!ok) {
                c++;
                continue;
            }
            const bool hill = w == 6 || (w == 5 && hr.range(0, 1) == 0);
            for (int r = 0; r < D; r++) {
                const int in = hill && r == D - 1 ? 1 : 0;
                const bool corner = r == D - 1 || (hill && r == D - 2);
                for (int x = in; x < w - in; x++) {
                    int b = 0x16;
                    if (corner && x == in) b = 0x1a;
                    else if (corner && x == w - 1 - in) b = 0x19;
                    else if (soft && !corner && r > 0 && x > 0 && x < w - 1) b = 0x11;
                    grid[size_t(r) * size_t(C) + size_t(c + x)] = uint8_t(b);
                }
            }
            for (int k = c / kCols; k <= (c + w) / kCols && k < screens; k++) {
                std::vector<uint8_t>& v = lists[size_t(k)];
                const size_t o = v.empty() ? 0 : plain_at(v);
                for (size_t e = o + 1; o < v.size() && e + 3 < v.size() && e < o + 1 + 4 * size_t(v[o]); e += 4) {
                    const int x0 = k * 256 + v[e + 2];
                    if (x0 + 16 > c * 16 && x0 < (c + w) * 16 && v[e + 1] < D * 16) v[e + 1] = uint8_t(D * 16 + 16);
                }
            }
            hung++;
            c += w + hr.range(12, 24);
        }
        if (std::getenv("AK_HANGING_DEBUG")) fprintf(stderr, "hanging: seed %u stage %d level %d screens %d rocks %d\n", seed, index + 1, level, screens, hung);
    }
    static const bool top_swim_old = std::getenv("AK_TOP_SWIM_OLD") != nullptr;
    if (water && !arena && !top_swim_old) {
        Rng tr{uint64_t(seed) * 0x9e3779b97f4a7c15ull ^ uint64_t(index + 1) * 0xbf58476d1ce4e5b9ull ^ 0xf154ull};
        const int big = drawn_here(0x2e) ? 0x2e : drawn_here(0x23) ? 0x23 : 0x30;
        auto count = [&](int k) {
            if (k < 0 || k >= int(lists.size()) || lists[size_t(k)].empty()) return 0;
            const size_t o = plain_at(lists[size_t(k)]);
            return o < lists[size_t(k)].size() ? int(lists[size_t(k)][o]) : 0;
        };
        int put = 0, moved = 0;
        for (int k = 1; k + 1 < screens; k++) {
            std::vector<uint8_t>& v = lists[size_t(k)];
            const size_t o = plain_at(v);
            if (o >= v.size()) continue;
            const bool full = count(k) >= 6 || count(k) + count(k - 1) >= 10 || count(k) + count(k + 1) >= 10;
            int t = tr.range(0, 1) ? big : 0x30, from = -1;
            if (full) {
                for (int e = 0; e < v[o]; e++) {
                    const uint8_t* p = &v[o + 1 + 4 * size_t(e)];
                    if ((p[0] == 0x30 || p[0] == big) && p[1] >= 80 && (from < 0 || (p[0] == t && v[o + 1 + 4 * size_t(from)] != t))) from = e;
                }
                if (from < 0) continue;
                t = v[o + 1 + 4 * size_t(from)];
            }
            for (int tries2 = 0; tries2 < 24; tries2++) {
                const int x = tr.range(1, kCols - 3), y = t == 0x23 ? 48 + 8 * tr.range(0, 1) : t == 0x2e ? 28 : 8 + 2 * tr.range(0, 1);
                bool ok = true;
                for (int c = k * kCols + x - 1; c <= k * kCols + x + 2 && ok; c++)
                    for (int rr = 0; rr <= (y + (t == 0x2e ? 40 : 24)) / 16 && ok; rr++) ok = c < C && grid[size_t(rr) * size_t(C) + size_t(c)] == bg;
                for (int e = 0; e < v[o] && ok; e++) {
                    if (e == from) continue;
                    const uint8_t* p = &v[o + 1 + 4 * size_t(e)];
                    ok = std::abs(int(p[2]) - x * 16) >= 32 || std::abs(int(p[1]) - y) >= 32;
                }
                if (!ok) continue;
                if (from >= 0) {
                    v[o + 2 + 4 * size_t(from)] = uint8_t(y), v[o + 3 + 4 * size_t(from)] = uint8_t(x * 16), moved++;
                    break;
                }
                const uint8_t e4[4] = {uint8_t(t), uint8_t(y), uint8_t(x * 16), 0};
                v.insert(v.begin() + long(o + 1 + 4 * size_t(v[o])), e4, e4 + 4);
                v[o]++, put++;
                break;
            }
        }
        if (std::getenv("AK_TOP_SWIM")) fprintf(stderr, "top: seed %u stage %d level %d screens %d put %d moved %d\n", seed, index + 1, level, screens, put, moved);
    }
    static const bool roots_old = std::getenv("AK_ROOTS_OLD") != nullptr;
    if (level == 8 && !arena && !castle && !water && !roots_old)
        for (int r = 1; r + 1 < kRows; r++)
            for (int c = 0; c < C; c++) {
                auto at = [&](int x) -> uint8_t& { return grid[size_t(r) * size_t(C) + size_t(x)]; };
                const int b = at(c);
                if ((b != 0xdd && b != 0xdc) || s.solid[size_t(grid[size_t(r + 1) * size_t(C) + size_t(c)])]) continue;
                const int foot = b == 0xdd ? c + 1 : c - 1, other = b == 0xdd ? c + 2 : c - 2;
                at(c) = uint8_t(bg);
                if (foot < 0 || foot >= C || at(foot) != 0xdb) continue;
                at(foot) = 0xd1;
                if (other >= 0 && other < C && at(other) == (b == 0xdd ? 0xdc : 0xdd)) at(other) = uint8_t(bg);
            }
    static const bool high_flame_old = std::getenv("AK_HIGH_FLAME_OLD") != nullptr;
    if (!high_flame_old && !castle)
        for (std::vector<uint8_t>& v : lists) {
            const size_t q = v.empty() ? 0 : plain_at(v);
            for (size_t e = q + 1; q < v.size() && e + 3 < v.size() && e < q + 1 + 4 * size_t(v[q]); e += 4)
                if (v[e] == 0x3d && v[e + 1] < 32) v[e + 1] = 32;
        }
    const uint32_t hsg = (seed * 0x2c1b3c6du) ^ (uint32_t(index + 3) * 0x297a2d39u);
    const bool flown_g = !with_shop && index > 0 && style == 1 && ((hsg ^ (hsg >> 11)) & 1);
    static const bool eternal_ghost_old = std::getenv("AK_ETERNAL_GHOST_OLD") != nullptr;
    if ((level == 1 || level == 2) && !water && !arena && !castle && !boat && !flown_g && !eternal_ghost_old && s.solid[8] && flag(8) == 5) {
        Rng gt{uint64_t(seed) * 0x9e3779b97f4a7c15ull ^ uint64_t(index + 1) * 0x94d049bb133111ebull ^ 0x9057ull};
        std::vector<std::pair<int, int>> spots;
        for (int pass = 0; pass < 3 && spots.empty(); pass++) {
        const int side = pass ? 1 : 2, air = pass ? 3 : 4, away = pass == 0 ? 48 : pass == 1 ? 32 : 16;
        for (int c = 2 * kCols; c < C - 2 * kCols; c++)
            for (int r = 5; r < kRows; r++) {
                const int b = grid[size_t(r) * size_t(C) + size_t(c)];
                if (b == bg || !s.solid[size_t(b)]) continue;
                bool ok = flag(b) == 4;
                for (int x = c - side; x <= c + side && ok; x++) {
                    ok = !kept[size_t(x)] && grid[size_t(r) * size_t(C) + size_t(x)] == b;
                    for (int rr = r - air; rr < r && ok; rr++) ok = grid[size_t(rr) * size_t(C) + size_t(x)] == bg;
                }
                for (int k = c / kCols - 1; k <= c / kCols + 1 && ok; k++) {
                    if (k < 0 || k >= int(lists.size()) || lists[size_t(k)].empty()) continue;
                    const std::vector<uint8_t>& v = lists[size_t(k)];
                    const size_t q = plain_at(v);
                    for (size_t e = q + 1; q < v.size() && e + 3 < v.size() && e < q + 1 + 4 * size_t(v[q]) && ok; e += 4)
                        ok = std::abs(k * 256 + int(v[e + 2]) - c * 16) >= away;
                }
                if (ok) spots.emplace_back(r, c);
                break;
            }
        }
        if (!spots.empty()) {
            const auto [r, c] = spots[size_t(gt.range(0, int(spots.size()) - 1))];
            grid[size_t(r) * size_t(C) + size_t(c)] = 8;
        }
        if (std::getenv("AK_ETERNAL_GHOST")) fprintf(stderr, "eternal ghost: seed %u stage %d level %d spots %zu\n", seed, index + 1, level, spots.size());
    }
    if (!arena || walled) {
        std::vector<int> under(256, 0);
        for (int r = 0; r < kRows; r++)
            for (int c = 0; c < SC; c++) {
                const int b = s.at(r, c);
                if (terr[size_t(r * SC + c)] && r > top_of(c) && s.solid[size_t(b)] && !(flag(b) & 2) && s.tiles[size_t(b)] == 0xf) under[size_t(b)]++;
            }
        const int wall = int(std::max_element(under.begin(), under.end()) - under.begin());
        if (under[size_t(wall)] > 0 && !arena) {
            const int c = C - 1;
            int top = kRows - 1;
            while (top > 0 && s.solid[grid[size_t(top) * size_t(C) + size_t(c)]]) top--;
            int inv = -1;
            for (int b = 0; b < 256 && inv < 0; b++)
                if (b != bg && s.solid[size_t(b)] && s.tiles[size_t(b)] == 0xf && invisible(b, bg)) inv = b;
            const bool ride = with_shop || style == 1 || boat;
            if (top > 3)
                for (int r = 0; r <= top; r++) {
                    uint8_t& g = grid[size_t(r) * size_t(C) + size_t(c)];
                    if (!ride) {
                        if (inv >= 0 && g == bg) g = uint8_t(inv);
                        continue;
                    }
                    if (inv < 0) g = uint8_t(wall);
                    else if (g == bg || r >= top - 4) g = uint8_t(inv);
                }
        }
        if (under[size_t(wall)] > 0 && walled)
            for (int c : {wall_a, wall_b})
                if (c >= 0 && c < C)
                    for (int r = 0; r < kRows; r++) grid[size_t(r) * size_t(C) + size_t(c)] = uint8_t(wall);
    }

    {
        std::vector<int> roofed;
        for (int c = 0; c < SC; c++)
            if (s.at(0, c) != bg && s.solid[size_t(s.at(0, c))]) roofed.push_back(c);
        if (!water && !castle && int(roofed.size()) * 2 > SC) {
            size_t j = 0;
            for (int c = 0; c < C; c++) {
                if (grid[size_t(c)] != bg || kept[size_t(c)]) {
                    j++;
                    continue;
                }
                const int sc = roofed[j++ % roofed.size()];
                int below = kRows;
                for (int r = 0; r < kRows; r++) {
                    const int b = grid[size_t(r) * size_t(C) + size_t(c)];
                    if (b != bg && (s.solid[size_t(b)] || flag(b) == 3)) {
                        below = r;
                        break;
                    }
                }
                for (int r = 0; r < 4 && s.at(r, sc) != bg && (r == 0 || r < below - 4); r++) {
                    uint8_t& g = grid[size_t(r) * size_t(C) + size_t(c)];
                    if (g != bg) break;
                    if (arena && !s.solid[size_t(s.at(r, sc))] && flag(s.at(r, sc)) == 2) break;
                    g = uint8_t(s.at(r, sc));
                }
            }
            auto gref = [&](int r, int c) -> uint8_t& { return grid[size_t(r) * size_t(C) + size_t(c)]; };
            auto hung = [&](int b) { return b != bg && !s.solid[size_t(b)] && flag(b) <= 1; };
            for (bool again = true; again;) {
                again = false;
                for (int c = 0; c < C; c++)
                    for (int r = 1; r < 4 && !kept[size_t(c)]; r++) {
                        const int b = gref(r, c);
                        if (!hung(b)) continue;
                        const bool bad = (c > 0 && (hung(gref(r, c - 1)) || gref(r, c - 1) == bg) && !H[size_t(gref(r, c - 1) * 256 + b)]) ||
                                         (c + 1 < C && (hung(gref(r, c + 1)) || gref(r, c + 1) == bg) && !H[size_t(b * 256 + gref(r, c + 1))]);
                        if (!bad) continue;
                        for (int y = r; y < 4 && hung(gref(y, c)); y++) gref(y, c) = uint8_t(bg);
                        again = true;
                    }
            }
        }
    }
    if (arena) {
        int gone = 0;
        for (uint8_t& g : grid) {
            if (g == bg) continue;
            if (g == kStar && have_box) g = uint8_t(kQ), gone++;
            else if (!s.solid[size_t(g)] && flag(g) == 2) g = uint8_t(bg), gone++;
        }
        if (gone && std::getenv("AK_ARENA_BAGS")) fprintf(stderr, "arena %u (level %d): %d bags/star boxes taken out\n", seed, level, gone);
    }
    std::vector<uint8_t> in_standing(256, 0), in_floating(256, 0);
    for (int r = 0; r < kRows; r++)
        for (int c = 0; c < SC; c++) {
            const int id = obj[size_t(r * SC + c)];
            if (id >= 0) (objs[size_t(id)].grounded ? in_standing : in_floating)[size_t(s.at(r, c))] = 1;
        }
    {
        std::vector<uint8_t> in_ground(256, 0);
        for (int b : ground) in_ground[size_t(b)] = 1;
        auto at = [&](int r, int c) -> uint8_t& { return grid[size_t(r) * size_t(C) + size_t(c)]; };
        auto deco = [&](int b) { return b != bg && !s.solid[size_t(b)] && flag(b) <= 1; };
        auto piece = [&](int b) { return b != bg && !s.solid[size_t(b)]; };
        std::vector<uint8_t> seen(size_t(kRows) * size_t(C), 0);
        for (int r0 = 1; r0 < kRows; r0++)
            for (int c0 = 0; c0 < C; c0++) {
                if (seen[size_t(r0 * C + c0)] || !deco(at(r0, c0))) continue;
                std::vector<std::pair<int, int>> st{{r0, c0}}, cells;
                seen[size_t(r0 * C + c0)] = 1;
                bool on = false, standing_kind = false;
                while (!st.empty()) {
                    auto [r, c] = st.back();
                    st.pop_back();
                    cells.push_back({r, c});
                    if (in_standing[at(r, c)] && !in_floating[at(r, c)]) standing_kind = true;
                    if (r == 0 || r + 1 >= kRows || s.solid[at(r + 1, c)] || s.solid[at(r - 1, c)]) on = true;
                    const int nb[4][2] = {{r - 1, c}, {r + 1, c}, {r, c - 1}, {r, c + 1}};
                    for (auto& n : nb)
                        if (n[0] >= 0 && n[0] < kRows && n[1] >= 0 && n[1] < C && !seen[size_t(n[0] * C + n[1])] && piece(at(n[0], n[1])))
                            seen[size_t(n[0] * C + n[1])] = 1, st.push_back({n[0], n[1]});
                }
                if (on || !standing_kind) continue;
                int bottom = 0;
                for (auto [r, c] : cells) bottom = std::max(bottom, r);
                std::vector<int> cols;
                for (auto [r, c] : cells)
                    if (r == bottom) cols.push_back(c);
                bool ok = true;
                for (int c : cols) {
                    int g = bottom + 1;
                    while (g < kRows && at(g, c) == bg) g++;
                    ok = ok && g < kRows && g - bottom - 1 <= 2 && s.solid[at(g, c)] && in_ground[at(g, c)];
                }
                if (!ok) continue;
                for (int c : cols) {
                    int g = bottom + 1;
                    while (at(g, c) == bg) g++;
                    const uint8_t top = at(g, c), fill = g + 1 < kRows && s.solid[at(g + 1, c)] ? at(g + 1, c) : top;
                    for (int r = bottom + 1; r < g; r++) at(r, c) = fill;
                    at(bottom + 1, c) = top;
                    if (g > bottom + 1) at(g, c) = fill;
                }
            }
    }
    if (!arena && !water) {
        auto G2 = [&](int r, int c) -> uint8_t& { return grid[size_t(r) * size_t(C) + size_t(c)]; };
        auto hard = [&](int r, int c) {
            if (r < 0) return false;
            if (r >= kRows || c < 0 || c >= C) return true;
            const int b = G2(r, c);
            return s.solid[size_t(b)] && !(flag(b) & 2);
        };
        auto stand = [&](int r, int c) {
            return r >= 1 && r < kRows && c >= 0 && c < C && s.solid[size_t(G2(r, c))] && !hard(r - 1, c) && !hard(r - 2, c);
        };
        for (int attempt = 0; attempt < 24; attempt++) {
            std::vector<uint8_t> seen(size_t(kRows) * size_t(C), 0);
            std::vector<std::pair<int, int>> q;
            for (int c = 0; c < 4; c++)
                for (int r = 1; r < kRows; r++)
                    if (stand(r, c)) seen[size_t(r * C + c)] = 1, q.push_back({r, c});
            int best_c = -1, best_r = kRows - 1;
            bool done = false;
            for (size_t qi = 0; qi < q.size() && !done; qi++) {
                const auto [r, c] = q[qi];
                if (c > best_c) best_c = c, best_r = r;
                if (c >= C - kCols) done = true;
                for (int dx = -5; dx <= 5; dx++) {
                    if (dx == 0) continue;
                    const int c2 = c + dx;
                    if (c2 < 0 || c2 >= C) continue;
                    for (int r2 = std::max(1, r - 3); r2 < kRows; r2++) {
                        if (seen[size_t(r2 * C + c2)] || !stand(r2, c2)) continue;
                        if (r2 >= r && std::abs(dx) > 5) continue;
                        if (r2 < r && std::abs(dx) > 4) continue;
                        const int top = std::min(r, r2) - (r2 < r ? 3 : 1);
                        bool clear = true;
                        for (int x = std::min(c, c2) + 1; x < std::max(c, c2) && clear; x++)
                            clear = !hard(top, x) && !hard(top - 1, x);
                        for (int k = 1; r2 < r && k <= r - r2 && clear; k++) clear = !hard(r - 2 - k, c);
                        if (!clear) continue;
                        seen[size_t(r2 * C + c2)] = 1, q.push_back({r2, c2});
                    }
                }
            }
            if (done) break;
            if (out) out->carved++;
            for (int x = best_c + 1; x <= std::min(C - 1, best_c + 5); x++)
                for (int r = best_r - 1; r >= std::max(0, best_r - 3); r--)
                    if (hard(r, x) && !((with_shop && x < kCols) || x >= gen1) && !(r > 0 && G2(r - 1, x) != bg && !s.solid[G2(r - 1, x)]))
                        G2(r, x) = uint8_t(bg);
            if (attempt == 23 && out) out->blocked++;
            if (attempt == 23 && std::getenv("AK_BLOCK_DEBUG")) fprintf(stderr, "blocked at column %d row %d of %d (gen1 %d)\n", best_c, best_r, C, gen1);
        }
    }
    if (!castle && !water) {
        std::vector<uint8_t> in_ground(256, 0);
        for (int b : ground) in_ground[size_t(b)] = 1;
        std::vector<int> left(256, 0), right(256, 0);
        for (int r = 1; r < kRows; r++)
            for (int c = 1; c + 1 < SC; c++) {
                const int b = s.at(r, c);
                if (b == bg || !s.solid[size_t(b)] || s.tiles[size_t(b)] != 0xf || (flag(b) & 3) != 0 || in_ground[size_t(b)] || s.at(r - 1, c) != bg) continue;
                if (s.at(r, c - 1) == bg) left[size_t(b)]++;
                if (s.at(r, c + 1) == bg) right[size_t(b)]++;
            }
        auto best = [&](const std::vector<int>& n) {
            int k = -1;
            for (int b = 0; b < 256; b++)
                if (n[size_t(b)] >= 2 && (k < 0 || n[size_t(b)] > n[size_t(k)])) k = b;
            return k;
        };
        int cap_l = best(left), cap_r = best(right);
        if (cap_l < 0 || cap_r < 0) cap_l = cap_r = cap_l >= 0 ? cap_l : cap_r;
        if (level == 8) cap_l = cap_r = -1;
        if (nurari) cap_l = cap_r = -1;
        if (std::getenv("AK_CAP_DEBUG")) fprintf(stderr, "caps level %d: %d %d\n", level, cap_l, cap_r);
        if (cap_l >= 0) {
            auto at = [&](int r, int c) -> uint8_t& { return grid[size_t(r) * size_t(C) + size_t(c)]; };
            auto sky = [&](int r, int c) { return c >= 0 && c < C && at(r, c) == bg; };
            std::vector<std::pair<std::pair<int, int>, int>> put;
            for (int r = 1; r < kRows; r++)
                for (int c = 0; c < C; c++) {
                    const int b = at(r, c);
                    const bool mine = rnd[size_t(r * C + c)] && b != kQ && b != kStar && b != kSkull && b != kBag && s.solid[size_t(b)] && flag(b) != 3;
                    if ((!in_ground[size_t(b)] && !mine) || at(r - 1, c) != bg) continue;
                    if (kept[size_t(c)]) continue;
                    if (r + 1 < kRows && !s.solid[at(r + 1, c)] && !lip[size_t(r * C + c)] && !mine) {
                        if (std::getenv("AK_CAP_DEBUG") && (sky(r, c - 1) || sky(r, c + 1))) fprintf(stderr, "cap skipped level %d at %d,%d block %02x under %02x\n", level, r, c, b, at(r + 1, c));
                        continue;
                    }
                    const bool l = sky(r, c - 1), rr = sky(r, c + 1);
                    if (l && rr) put.push_back({{r, c}, cap_l == cap_r ? cap_l : -1});
                    else if (l) put.push_back({{r, c}, cap_l});
                    else if (rr) put.push_back({{r, c}, cap_r});
                }
            for (auto& [rc, b] : put)
                if (b >= 0) at(rc.first, rc.second) = uint8_t(b);
        }
    }
    if (std::getenv("AK_FIND_KIND")) {
        const int want = int(strtol(std::getenv("AK_FIND_KIND"), nullptr, 16));
        for (int k = 0; k < screens; k++) {
            const std::vector<uint8_t>& v = lists[size_t(k)];
            const size_t o = plain_at(v);
            for (int i = 0; o < v.size() && i < v[o] && o + 4 + 4 * size_t(i) < v.size() + 1; i++)
                if (v[o + 1 + 4 * size_t(i)] == want) fprintf(stderr, "kind %02x: level %d screen %d of %d x %02x y %02x\n", want, level, k, screens, v[o + 3 + 4 * size_t(i)], v[o + 2 + 4 * size_t(i)]);
        }
    }
    if (!arena && !water && !castle) {
        auto GW = [&](int y, int x) -> uint8_t& { return grid[size_t(y) * size_t(C) + size_t(x)]; };
        VMap vm;
        vm.R = kRows, vm.C = C, vm.solid = s.solid, vm.flags = s.flags, vm.tiles = s.tiles;
        const int sx = r.at(int(sym::rom_startingPositions) + 2 * (level - 1)), sy = r.at(int(sym::rom_startingPositions) + 2 * (level - 1) + 1);
        if (!std::getenv("AK_NOTCH_OLD")) {
            auto at = [&](int y, int x) -> uint8_t& { return grid[size_t(y) * size_t(C) + size_t(x)]; };
            auto plain_solid = [&](int b) { return s.solid[size_t(b)] && (flag(b) & 3) == 0 && b != kQ && b != kStar && b != kSkull && b != kBag; };
            auto reach = [&]() {
                vm.b.assign(grid.begin(), grid.end());
                std::vector<uint8_t> seen, broken;
                foot_walk(vm, false, false, false, -1, std::min(kRows - 1, (sy + 24) / 16), sx / 16, seen, broken);
                int far = -1;
                for (int i = 0; i < kRows * C; i++)
                    if (seen[size_t(i)]) far = std::max(far, i % C);
                return far;
            };
            int far0 = -2;
            for (int c = 1; c + 1 < C; c++) {
                if ((with_shop && c < kCols) || c >= gen1) continue;
                std::vector<std::pair<int, uint8_t>> put;
                for (int y = kRows - 2; y >= 1; y--) {
                    if (at(y, c) != bg || s.solid[at(y - 1, c)]) continue;
                    if (!s.solid[at(y + 1, c)] || !s.solid[at(y, c - 1)] || !s.solid[at(y, c + 1)]) continue;
                    const int under = at(y + 1, c), left = at(y, c - 1), right = at(y, c + 1);
                    const int b = plain_solid(under) ? under : plain_solid(left) ? left : plain_solid(right) ? right : -1;
                    if (b < 0) continue;
                    put.push_back({y, at(y, c)});
                    at(y, c) = uint8_t(b);
                }
                if (put.empty()) continue;
                if (far0 == -2) {
                    for (auto& [y, was] : put) std::swap(at(y, c), was);
                    far0 = reach();
                    for (auto& [y, was] : put) std::swap(at(y, c), was);
                }
                const int far1 = reach();
                const bool back = far1 < far0;
                if (back)
                    for (auto& [y, was] : put) at(y, c) = was;
                else if (out) out->notches += int(put.size());
                if (std::getenv("AK_NOTCH_DEBUG"))
                    fprintf(stderr, "notch %s: level %d col %d (x %d), %zu deep, walk to col %d (was %d)\n", back ? "put back" : "filled", level, c, c * 16, put.size(), far1, far0);
            }
        }
        if (!std::getenv("AK_PIT_ROOF_OLD")) {
            auto pit = [&](int y, int x) { return !s.solid[GW(y, x)] && flag(GW(y, x)) == 3; };
            auto reach = [&]() {
                vm.b.assign(grid.begin(), grid.end());
                std::vector<uint8_t> seen, broken;
                foot_walk(vm, false, false, false, -1, std::min(kRows - 1, (sy + 24) / 16), sx / 16, seen, broken);
                int far = -1;
                for (int i = 0; i < kRows * C; i++)
                    if (seen[size_t(i)]) far = std::max(far, i % C);
                return far;
            };
            for (int y = 4; y < kRows; y++)
                for (int x = 1; x + 1 < C; x++) {
                    if (!pit(y, x) || pit(y, x - 1) || pit(y - 1, x)) continue;
                    int w = 0;
                    while (x + w < C && pit(y, x + w)) w++;
                    if (w < 2 || w > 5 || x + w >= C || !s.solid[GW(y, x - 1)] || !s.solid[GW(y, x + w)]) continue;
                    int rim = y;
                    bool ground = true;
                    for (int xx : {x - 1, x + w}) {
                        int top = y;
                        while (top > 1 && s.solid[GW(top - 1, xx)]) top--;
                        rim = std::min(rim, top);
                        for (int q = y; q < kRows; q++) ground = ground && s.solid[GW(q, xx)];
                    }
                    if (y - rim > 4 || (style == 1 && !ground)) continue;
                    const std::vector<uint8_t> was(grid.begin(), grid.end());
                    bool cut = false;
                    for (int xx = x - 1; xx <= x + w; xx++) {
                        if ((with_shop && xx < kCols) || xx >= gen1) continue;
                        for (int yy = std::max(1, rim - (w == 2 ? 3 : 4)); yy < rim; yy++) {
                            if (!s.solid[GW(yy, xx)]) continue;
                            bool hung = false;
                            for (int q = yy + 1; q < y && !hung; q++) hung = !s.solid[GW(q, xx)];
                            if (!hung) continue;
                            GW(yy, xx) = uint8_t(bg);
                            cut = true;
                            for (int q = yy + 1; q < y && GW(q, xx) != bg && !s.solid[GW(q, xx)] && flag(GW(q, xx)) <= 1; q++) GW(q, xx) = uint8_t(bg);
                        }
                    }
                    if (!cut) continue;
                    const int far1 = reach();
                    std::vector<uint8_t> now(grid.begin(), grid.end());
                    std::copy(was.begin(), was.end(), grid.begin());
                    if (far1 >= reach()) std::copy(now.begin(), now.end(), grid.begin());
                }
        }
        bool force = false;
        int low_last = -1, low_ext = 0, low_up = 0;
        for (int attempt = 0; attempt < 12; attempt++) {
            vm.b.assign(grid.begin(), grid.end());
            std::vector<uint8_t> seen, broken, drops;
            std::vector<int> low;
            static const bool low_old = std::getenv("AK_LOW_STEP_OLD") || std::getenv("AK_LOW_STEP_NOFIX");
            foot_walk(vm, false, false, false, -1, std::min(kRows - 1, (sy + 24) / 16), sx / 16, seen, broken, true, &drops, -1, low_old ? nullptr : &low);
            int far_c = -1, far_r = kRows - 1;
            for (int i = 0; i < kRows * C; i++)
                if (seen[size_t(i)] && i % C > far_c) far_c = i % C, far_r = i / C;
            if (far_c < 0) break;
            if (leftward && far_c >= C - kCols) {
                VMap tv = vm;
                for (int r = 0; r < kRows; r++) std::reverse(tv.b.begin() + long(r) * C, tv.b.begin() + long(r + 1) * C);
                int near_c = C, near_r = kRows - 1;
                for (const bool punch : {true, false}) {
                    std::vector<uint8_t> tseen, tbroken;
                    foot_walk(tv, false, false, true, -1, std::min(kRows - 1, (sy + 24) / 16), C - 1 - sx / 16, tseen, tbroken, punch);
                    for (int i = 0; i < kRows * C; i++)
                        if (tseen[size_t(i)] && i % C < near_c) near_c = i % C, near_r = i / C;
                    if (near_c < kCols) break;
                }
                if (near_c >= kCols && near_c < C) far_c = C - 1 - near_c, far_r = near_r;
            }
            bool opened = false;
            if (far_c >= C - kCols) {
                const std::vector<FootTrap> traps = foot_traps(vm, false, drops, C - kCols, 1);
                if (traps.empty() && !low.empty()) {
                    const int lr = low[0] / C, lc = low[0] % C;
                    if (out) out->low_steps++;
                    if (std::getenv("AK_TRAP_DEBUG")) fprintf(stderr, "low step: level %d row %d col %d\n", level, lr, lc);
                    static const bool roof_old = std::getenv("AK_LOW_ROOF_OLD") != nullptr;
                    auto grow = [&]() {
                        if (low_ext < 4) low_ext++;
                        else if (lr - 4 - low_up > 0) low_up++;
                        else return false;
                        return true;
                    };
                    if (roof_old || low[0] != low_last) low_ext = 0, low_up = 0;
                    else grow();
                    low_last = low[0];
                    for (;;) {
                        for (int x = std::max(0, lc - 3 - low_ext); x <= std::min(C - 1, lc + 3 + low_ext); x++)
                            for (int y = lr - 4 - low_up; y <= lr - 3; y++)
                                if (y >= 0 && s.solid[GW(y, x)] && !((with_shop && x < kCols) || x >= gen1)) {
                                    bool hung = false;
                                    for (int yy = y + 1; yy < kRows && !hung; yy++)
                                        hung = !s.solid[GW(yy, x)] || ((low_ext || low_up) && (flag(GW(yy, x)) & 6) == 6);
                                    if (!hung) continue;
                                    GW(y, x) = uint8_t(bg);
                                    opened = true;
                                    for (int yy = y + 1; yy < kRows && GW(yy, x) != bg && !s.solid[GW(yy, x)] && flag(GW(yy, x)) <= 1; yy++) GW(yy, x) = uint8_t(bg);
                                }
                        if (opened || roof_old || !grow()) break;
                    }
                    if (opened) {
                        if (out) out->carved++;
                        continue;
                    }
                }
                if (traps.empty()) break;
                const FootTrap& t = traps[0];
                if (out) out->traps++;
                if (std::getenv("AK_TRAP_DEBUG"))
                    fprintf(stderr, "trap: level %d row %d col %d, out no further than row %d col %d\n", level, t.r, t.c, t.far_r, t.far_c);
                auto hung = [&](int y, int x) {
                    for (int yy = y + 1; yy < kRows; yy++)
                        if (!s.solid[GW(yy, x)]) return true;
                    return false;
                };
                for (int x = std::min(t.c, t.far_c); x <= std::min(C - 1, std::max(t.c, t.far_c) + 1); x++)
                    for (int y = std::max(t.r, t.far_r) - 1; y >= std::max(0, std::min(t.r, t.far_r) - 3); y--)
                        if (s.solid[GW(y, x)] && hung(y, x) && !((with_shop && x < kCols) || x >= gen1) &&
                            !(y > 0 && GW(y - 1, x) != bg && !s.solid[GW(y - 1, x)] && !(y > 1 && s.solid[GW(y - 2, x)]))) {
                            GW(y, x) = uint8_t(bg);
                            opened = true;
                            for (int yy = y + 1; yy < kRows && GW(yy, x) != bg && !s.solid[GW(yy, x)] && flag(GW(yy, x)) <= 1; yy++) GW(yy, x) = uint8_t(bg);
                        }
                if (opened) {
                    if (out) out->carved++;
                    continue;
                }
                far_c = t.far_c, far_r = t.far_r;
            }
            if (out) out->carved++;
            for (int x = attempt ? far_c : far_c + 1; x <= std::min(C - 1, far_c + 5); x++)
                for (int y = far_r - 1; y >= std::max(0, far_r - 3); y--)
                    if (s.solid[GW(y, x)] && !((with_shop && x < kCols) || x >= gen1) &&
                        (force || !(y > 0 && GW(y - 1, x) != bg && !s.solid[GW(y - 1, x)] && !(y > 1 && s.solid[GW(y - 2, x)])))) {
                        GW(y, x) = uint8_t(bg);
                        opened = true;
                        for (int yy = y + 1; yy < kRows && GW(yy, x) != bg && !s.solid[GW(yy, x)] && flag(GW(yy, x)) <= 1; yy++) GW(yy, x) = uint8_t(bg);
                        if (force)
                            for (int yy = y - 1; yy >= 0 && GW(yy, x) != bg && !s.solid[GW(yy, x)] && flag(GW(yy, x)) <= 1; yy--) GW(yy, x) = uint8_t(bg);
                    }
            if (!opened) force = true;
            if (attempt == 11 && out) out->blocked++;
        }
    }
    auto plant_in_pit = [&](int c, int y) {
        for (int r = std::max(0, (y + 8) / 16); r <= std::min(kRows - 1, (y + 8) / 16 + 1); r++)
            if (c >= 0 && c < C && flag(grid[size_t(r) * size_t(C) + size_t(c)]) == 3) return true;
        return false;
    };
    {
        auto solid_at_g = [&](int r, int c) { return r >= 0 && r < kRows && c >= 0 && c < C && s.solid[size_t(grid[size_t(r) * size_t(C) + size_t(c)])]; };
        for (int k = 0; k < screens; k++) {
            std::vector<uint8_t>& v = lists[size_t(k)];
            if (v.empty()) continue;
            const size_t o = plain_at(v);
            if (o >= v.size()) continue;
            std::vector<uint8_t> keep;
            const int n = v[o];
            for (int i = 0; i < n && o + 1 + 4 * size_t(i) + 3 < v.size(); i++) {
                uint8_t e[4];
                std::memcpy(e, &v[o + 1 + 4 * size_t(i)], 4);
                static const bool fill_old2 = std::getenv("AK_KIND_MIX_OLD") || std::getenv("AK_FILL_OLD");
                if (!fill_old2 && e[0] == 0x2c && k > 0 && k < screens - 1 && plant_in_pit(k * kCols + e[2] / 16, e[1])) {
                    keep.insert(keep.end(), e, e + 4);
                    continue;
                }
                {
                    const int c = k * kCols + e[2] / 16;
                    int y = e[1];
                    while (y >= 16 && solid_at_g((y + 8) / 16, c)) y -= 16;
                    e[1] = uint8_t(y);
                }
                const bool own_end = k == screens - 1 && !arena && !castle && !water;
                if (!kind_flies(e[0]) && !own_end && (e[2] & 15) && !std::getenv("AK_STEP_OLD")) {
                    const int c1 = k * kCols + (e[2] + 15) / 16;
                    bool in = false;
                    for (int r = e[1] / 16; r <= (e[1] + 15) / 16; r++) in |= solid_at_g(r, c1);
                    if (in) e[2] = uint8_t(e[2] & ~15);
                }
                static const bool drop_feet_old = std::getenv("AK_DROP_FEET_OLD") != nullptr;
                if (!kind_flies(e[0]) && !own_end) {
                    const int c = k * kCols + e[2] / 16, c2 = drop_feet_old ? c + ((e[2] & 15) >= 8 ? 1 : -1) : c + ((e[2] & 15) ? 1 : 0);
                    int y = e[1];
                    auto ok = [&](int yy) {
                        const int fr = (yy + 16) / 16;
                        const bool branch = dweller[e[0]] && fr >= 0 && fr < kRows && c < C && grid[size_t(fr) * size_t(C) + size_t(c)] != bg;
                        return branch || solid_at_g(fr, c) || solid_at_g(fr, c2);
                    };
                    while (y <= 176 && !ok(y)) y += 16;
                    if (y > 176) continue;
                    static const bool grass_old2 = std::getenv("AK_GRASS_OLD") != nullptr;
                    if (nurari && !grass_old2 && (y + 16) % 16 == 0 && (y + 16) / 16 < kRows && grid[size_t((y + 16) / 16) * size_t(C) + size_t(c)] == 0x7e) y += 8;
                    e[1] = uint8_t(y);
                    if (is_frog(e[0]) && !std::getenv("AK_INSIDE_OLD") && !hop_clear([&](int rr, int cc) { return solid_at_g(rr, k * kCols + cc); }, e[2], y)) continue;
                }
                {
                    std::vector<Ent> kept_es;
                    for (size_t q = 0; q + 3 < keep.size(); q += 4) kept_es.push_back({keep[q], keep[q + 1], keep[q + 2], keep[q + 3]});
                    if (crowds(kept_es, e[2], e[1])) continue;
                }
                keep.insert(keep.end(), e, e + 4);
            }
            v.resize(o);
            v.push_back(uint8_t(keep.size() / 4));
            v.insert(v.end(), keep.begin(), keep.end());
        }
    }
    static const bool keep_holes = getenv("AK_KEEP_HOLES") != nullptr;
    if (!arena && !water && !keep_holes) {
        auto GA = [&](int r, int c) -> uint8_t& { return grid[size_t(r) * size_t(C) + size_t(c)]; };
        for (int c = 0; c < C; c++) {
            if (s.solid[GA(kRows - 1, c)]) continue;
            bool deadly = false;
            for (int r = kRows - 3; r < kRows; r++) deadly |= flag(GA(r, c)) == 3;
            if (deadly) continue;
            bool filled = false;
            if (!src_pits.empty()) {
                const SrcPit& sp = src_pits[size_t(c) % src_pits.size()];
                const int sc = sp.w <= 2 ? sp.c0 + (c & 1) % sp.w : sp.c0 + 1 + c % (sp.w - 2);
                for (int r = kRows - 3; r < kRows; r++) {
                    const int b = s.at(r, sc);
                    if (flag(b) == 3 && !s.solid[GA(r, c)]) GA(r, c) = uint8_t(b), filled = true;
                }
            }
            if (!filled) {
                for (int d = 1; d < C && !filled; d++)
                    for (int nc : {c - d, c + d}) {
                        if (filled || nc < 0 || nc >= C || !s.solid[GA(kRows - 1, nc)]) continue;
                        for (int r = kRows - 1; r >= 0 && s.solid[GA(r, nc)] && !s.solid[GA(r, c)]; r--) GA(r, c) = GA(r, nc);
                        filled = true;
                    }
            }
        }
    }
    if (out) {
        out->floating = out->cut = out->buried = out->on_box = 0;
        out->first_floating.clear(), out->floating_at.clear(), out->first_cut.clear(), out->first_buried.clear(), out->first_on_box.clear();
        auto G = [&](int r, int c) { return int(grid[size_t(r) * size_t(C) + size_t(c)]); };
        auto solid_g = [&](int r, int c) { return r >= 0 && r < kRows && c >= 0 && c < C && s.solid[size_t(G(r, c))]; };
        auto grass = [&](int r, int c) { return nurari && r >= 0 && r < kRows && c >= 0 && c < C && (G(r, c) == 0x7e || G(r, c) == 0x7d); };
        for (int k = 0; k < screens; k++) {
            const std::vector<uint8_t>& v = lists[size_t(k)];
            if (v.empty()) continue;
            size_t o = plain_at(v);
            if (o >= v.size()) continue;
            const int n = v[o];
            for (int i = 0; i < n && o + 1 + 4 * size_t(i) + 3 < v.size(); i++) {
                const uint8_t* e = &v[o + 1 + 4 * size_t(i)];
                if (kind_flies(e[0]) || (k == screens - 1 && !arena && !castle && !water)) continue;
                const int c = k * kCols + e[2] / 16, fr = (int(e[1]) + 16) / 16;
                if (e[0] == 0x2c && plant_in_pit(c, e[1])) continue;
                {
                    const int c1 = k * kCols + (e[2] + 15) / 16;
                    bool in = false;
                    for (int r = e[1] / 16; r <= (e[1] + 15) / 16; r++)
                        for (int cc : {c, c1})
                            in |= solid_g(r, cc) && !(grass(r, cc) && e[1] <= 168);
                    if (in && !out->buried++)
                        out->first_buried = "kind " + std::to_string(e[0]) + " at screen " + std::to_string(k) + " x " + std::to_string(e[2]) + " y " + std::to_string(e[1]);
                    if (in && std::getenv("AK_BURIED_DEBUG")) {
                        fprintf(stderr, "buried %02x level %d screen %d x %d y %d\n", e[0], level, k, e[2], e[1]);
                        for (int r = std::max(0, e[1] / 16 - 2); r < std::min(kRows, e[1] / 16 + 3); r++) {
                            fprintf(stderr, "  row %2d:", r);
                            for (int x = c - 2; x <= c1 + 2; x++) fprintf(stderr, " %s", x >= 0 && x < C && s.solid[size_t(G(r, x))] ? "#" : ".");
                            fprintf(stderr, "%s\n", r == e[1] / 16 ? " <- body" : "");
                        }
                    }
                }
                const bool branch = dweller[e[0]] && fr >= 0 && fr < kRows && c < C && G(fr, c) != bg;
                static const bool float_check_old = std::getenv("AK_FLOAT_CHECK_OLD") != nullptr;
                const int c2 = float_check_old ? c + ((e[2] & 15) >= 8 ? 1 : -1) : c + ((e[2] & 15) ? 1 : 0);
                for (int cc : {c, c2})
                    if (fr >= 0 && fr < kRows && cc >= 0 && cc < C && s.solid[size_t(G(fr, cc))] && (flag(G(fr, cc)) & 6) == 6) {
                        char at[64];
                        snprintf(at, sizeof at, "%s%02x screen %d x %d y %d", out->on_box++ ? ", " : "", e[0], k, e[2], e[1]);
                        out->first_on_box += at;
                        break;
                    }
                const bool on_grass = (grass(fr, c) || grass(fr, c2)) && e[1] >= 152;
                const bool over_grass = (grass(fr, c) || grass(fr, c2)) && e[1] < 152;
                if (!branch && ((!solid_g(fr, c) && !solid_g(fr, c2) && !on_grass) || over_grass)) {
                    if (std::getenv("AK_FLOAT_DEBUG"))
                        for (int r = 3; r < kRows; r++) {
                            fprintf(stderr, "float %02x row %2d:", e[0], r);
                            for (int x = c - 3; x <= c + 3; x++) fprintf(stderr, " %02x%s", x >= 0 && x < C ? G(r, x) : 0, x >= 0 && x < C && s.solid[size_t(G(r, x))] ? "#" : (x >= 0 && x < C && G(r, x) == bg ? "." : "o"));
                            fprintf(stderr, "%s\n", r == fr ? " <- feet" : "");
                        }
                    {
                        char at[64];
                        int gap = 0;
                        while (fr + gap / 16 < kRows && !solid_g(fr + gap / 16, c) && !solid_g(fr + gap / 16, c2)) gap += 16;
                        snprintf(at, sizeof at, "%s%02x screen %d x %d y %d over %d", out->floating ? ", " : "", e[0], k, e[2], e[1], fr + gap / 16 < kRows ? gap : -1);
                        out->floating_at += at;
                    }
                    if (!out->floating++) {
                        char hx[8];
                        out->first_floating = "kind " + std::to_string(e[0]) + " at screen " + std::to_string(k) + " x " + std::to_string(e[2]) + " y " + std::to_string(e[1]) + ", list";
                        for (uint8_t b : v) snprintf(hx, sizeof hx, " %02x", b), out->first_floating += hx;
                    }
                }
            }
        }
        auto deco = [&](int b) { return b != bg && !s.solid[size_t(b)] && flag(b) <= 1; };
        std::vector<uint8_t> seen(size_t(kRows) * size_t(C), 0);
        for (int r0 = 0; r0 < kRows; r0++)
            for (int c0 = 0; c0 < C; c0++) {
                if (seen[size_t(r0 * C + c0)] || !deco(G(r0, c0))) continue;
                std::vector<std::pair<int, int>> st{{r0, c0}};
                seen[size_t(r0 * C + c0)] = 1;
                bool on = false, standing_kind = false;
                while (!st.empty()) {
                    auto [r, c] = st.back();
                    st.pop_back();
                    const int b = G(r, c);
                    if (in_standing[size_t(b)] && !in_floating[size_t(b)]) standing_kind = true;
                    if (r + 1 >= kRows || r == 0 || solid_g(r + 1, c) || (G(r - 1, c) != bg && !deco(G(r - 1, c)))) on = true;
                    const int nb[4][2] = {{r - 1, c}, {r + 1, c}, {r, c - 1}, {r, c + 1}};
                    for (auto& n : nb)
                        if (n[0] >= 0 && n[0] < kRows && n[1] >= 0 && n[1] < C && !seen[size_t(n[0] * C + n[1])] && deco(G(n[0], n[1])))
                            seen[size_t(n[0] * C + n[1])] = 1, st.push_back({n[0], n[1]});
                }
                if (standing_kind && !on)
                    if (!out->cut++) out->first_cut = "screen " + std::to_string(c0 / kCols) + " col " + std::to_string(c0 % kCols) + " row " + std::to_string(r0) + " (block " + std::to_string(G(r0, c0)) + ")";
            }
        out->holes = 0, out->first_hole.clear();
        for (int c = 0; c < C && !water; c++) {
            if (solid_g(kRows - 1, c)) continue;
            bool deadly = false;
            for (int r = kRows - 3; r < kRows; r++) deadly |= flag(G(r, c)) == 3;
            if (!deadly && !out->holes++) out->first_hole = "screen " + std::to_string(c / kCols) + " col " + std::to_string(c % kCols) + " (block " + std::to_string(G(kRows - 1, c)) + ")";
        }
        out->water_holes = 0, out->first_water_hole.clear();
        for (int c = kCols; c < C - 2 * kCols && water; c++) {
            if (!solid_g(kRows - 1, c) && !out->water_holes++) out->first_water_hole = "screen " + std::to_string(c / kCols) + " col " + std::to_string(c % kCols) + " (block " + std::to_string(G(kRows - 1, c)) + ")";
        }
    }

    if (!std::getenv("AK_FLAME_ROOM_OLD") && !arena && !water && !castle) {
        auto solid_at = [&](int r, int c) { return r >= 0 && r < kRows && c >= 0 && c < C && s.solid[size_t(grid[size_t(r) * size_t(C) + size_t(c)])]; };
        for (int k = 0; k < screens; k++) {
            std::vector<uint8_t>& v = lists[size_t(k)];
            const size_t o = plain_at(v);
            if (o >= v.size()) continue;
            std::vector<uint8_t> keep;
            for (int i = 0; i < v[o] && o + 4 + 4 * size_t(i) < v.size() + 1; i++) {
                const uint8_t* e = &v[o + 1 + 4 * size_t(i)];
                bool room = true;
                if (e[0] == 0x57) {
                    const int c = k * kCols + e[2] / 16, fr = (e[1] + 16) / 16;
                    for (int cc = c - 2; cc <= c + 2 && room; cc++)
                        for (int r = fr - 4; r <= fr - 2 && room; r++) room = r < 0 || !solid_at(r, cc);
                }
                if (room) keep.insert(keep.end(), e, e + 4);
            }
            if (keep.size() / 4 == v[o]) continue;
            v.resize(o);
            v.push_back(uint8_t(keep.size() / 4));
            v.insert(v.end(), keep.begin(), keep.end());
        }
    }

    if (leftward) {
        for (int r = 0; r < kRows; r++) std::reverse(grid.begin() + long(r) * C, grid.begin() + long(r + 1) * C);
        std::reverse(lists.begin(), lists.end());
        for (auto& v : lists) {
            auto mx = [](uint8_t x) { return uint8_t((15 - x / 16) * 16 + x % 16); };
            size_t i = 0;
            while (i < v.size() && (v[i] & 0x80)) {
                if ((v[i] & 0x05) && i + 3 < v.size()) v[i + 3] = mx(v[i + 3]);
                i += size_t(special_len(v[i], i + 1 < v.size() ? v[i + 1] : 0));
            }
            if (i < v.size())
                for (int e = 0; e < v[i] && i + 4 + 4 * size_t(e) < v.size() + 1; e++) {
                    uint8_t& x = v[i + 3 + 4 * size_t(e)];
                    x = x <= 240 && !std::getenv("AK_MIRROR_OLD") ? uint8_t(240 - x) : mx(x);
                }
        }
    }
    if (!leftward && !arena && !std::getenv("AK_LEFT_EDGE_OLD"))
        for (auto& v : lists) {
            const size_t q = plain_at(v);
            if (q >= v.size()) continue;
            std::vector<uint8_t> out(v.begin(), v.begin() + long(q) + 1);
            out[q] = 0;
            for (int e = 0; e < v[q] && q + 4 + 4 * size_t(e) < v.size() + 1; e++) {
                const uint8_t* p = &v[q + 1 + 4 * size_t(e)];
                if (p[2] < 16) continue;
                out.insert(out.end(), p, p + 4), out[q]++;
            }
            const size_t tail = q + 1 + 4 * size_t(v[q]);
            if (tail < v.size()) out.insert(out.end(), v.begin() + long(tail), v.end());
            v = out;
        }

    std::vector<uint8_t> bank(0x4000, 0);
    const uint32_t hs0 = (seed * 0x2c1b3c6du) ^ (uint32_t(index + 3) * 0x297a2d39u);
    const bool flown0 = !arena && !water && !castle && !with_shop && index > 0 && style == 1 && ((hs0 ^ (hs0 >> 11)) & 1);
    static const bool shop_lane_old = std::getenv("AK_SHOP_LANE_OLD") != nullptr;
    const bool sells_copter = !shop_lane_old && (level == 6 || level == 10);
    const bool shop_sky = !arena && !water && !castle && with_shop && index > 0 && (style == 1 || sells_copter);
    if (shop_sky)
        for (int c = 0; c < C - 1; c++)
            for (int r = 0; r <= 2; r++)
                if (s.solid[size_t(grid[size_t(r) * size_t(C) + size_t(c)])]) grid[size_t(r) * size_t(C) + size_t(c)] = uint8_t(bg);
    if (flown0 || std::getenv("AK_FLOWN"))
        for (int c = 0; c < C; c++)
            for (int r = 0; r <= 2; r++)
                if (s.solid[size_t(grid[size_t(r) * size_t(C) + size_t(c)])]) grid[size_t(r) * size_t(C) + size_t(c)] = uint8_t(bg);
    wall_in_boxes(grid, C, 0, kRows - 1, s.solid, s.flags);
    if (!flown0 && !water && !castle && !arena) {
        if (out) out->high = 0, out->first_high.clear();
        auto G = [&](int r, int c) -> uint8_t& { return grid[size_t(r) * size_t(C) + size_t(c)]; };
        auto hard = [&](int r, int c) {
            if (r < 0) return false;
            if (r >= kRows || c < 0 || c >= C) return true;
            const int b = G(r, c);
            return s.solid[size_t(b)] && !(flag(b) & 2);
        };
        auto stand = [&](int r, int c) {
            return r >= 1 && r < kRows && c >= 0 && c < C && s.solid[size_t(G(r, c))] && !hard(r - 1, c) && !hard(r - 2, c);
        };
        std::vector<uint8_t> seen(size_t(kRows) * size_t(C), 0);
        std::vector<std::pair<int, int>> q;
        for (int c : {0, 1, 2, 3, C - 4, C - 3, C - 2, C - 1})
            for (int r = 1; r < kRows; r++)
                if (c >= 0 && c < C && !seen[size_t(r * C + c)] && stand(r, c)) seen[size_t(r * C + c)] = 1, q.push_back({r, c});
        for (size_t qi = 0; qi < q.size(); qi++) {
            const auto [r, c] = q[qi];
            for (int dx = -5; dx <= 5; dx++) {
                const int c2 = c + dx;
                if (dx == 0 || c2 < 0 || c2 >= C) continue;
                for (int r2 = std::max(1, r - 3); r2 < kRows; r2++) {
                    if (seen[size_t(r2 * C + c2)] || !stand(r2, c2)) continue;
                    if (r2 < r && std::abs(dx) > 4) continue;
                    const int top = std::min(r, r2) - (r2 < r ? 3 : 1);
                    bool clear = true;
                    for (int x = std::min(c, c2) + 1; x < std::max(c, c2) && clear; x++) clear = !hard(top, x) && !hard(top - 1, x);
                    for (int k = 1; r2 < r && k <= r - r2 && clear; k++) clear = !hard(r - 2 - k, c);
                    if (clear) seen[size_t(r2 * C + c2)] = 1, q.push_back({r2, c2});
                }
            }
        }
        for (int r = 0; r < kRows; r++)
            for (int c = 0; c < C; c++) {
                const int b = G(r, c);
                const bool bag = b == kBag || (!s.solid[size_t(b)] && flag(b) == 2);
                if (b != kQ && b != kStar && !bag) continue;
                bool ok = false;
                for (int y = r + 1; y <= r + 5 && y < kRows && !ok; y++)
                    for (int x = std::max(0, c - 3); x <= std::min(C - 1, c + 3) && !ok; x++) ok = seen[size_t(y * C + x)];
                if (ok) continue;
                if (out && !out->high++)
                    out->first_high = "screen " + std::to_string(c / kCols) + " col " + std::to_string(c % kCols) + " row " + std::to_string(r) + " (block " + std::to_string(b) + ")";
                const int up = r > 0 ? int(G(r - 1, c)) : bg;
                G(r, c) = uint8_t(!bag && r > 0 && s.solid[size_t(up)] && up != kQ && up != kStar && up != kSkull ? up : bg);
            }
    }
    if (!arena && !water && !castle && !std::getenv("AK_WALKER_FIX_OLD")) {
        auto G = [&](int y, int x) -> uint8_t& { return grid[size_t(y) * size_t(C) + size_t(x)]; };
        const int PW = C * 16, PH = kRows * 16;
        auto mask = [&](int b) {
            const int t = s.tiles[size_t(b)];
            return leftward && b >= 0x22 ? ((t & 1) << 1) | ((t & 2) >> 1) | ((t & 4) << 1) | ((t & 8) >> 1) : t;
        };
        auto solid_px = [&](int px, int py) {
            if (px < 0 || px >= PW || py < 0 || py >= PH) return false;
            return ((mask(G(py / 16, px / 16)) >> (((py >> 3) & 1) * 2 + ((px >> 3) & 1))) & 1) != 0;
        };
        auto plain_solid = [&](int b) { return s.solid[size_t(b)] && s.tiles[size_t(b)] == 0xf && (flag(b) & 3) == 0 && b != kQ && b != kStar && b != kSkull && b != kBag; };
        int ground = -1;
        {
            std::vector<int> n(256, 0);
            for (int c = 0; c < C; c++)
                if (plain_solid(G(kRows - 1, c))) n[G(kRows - 1, c)]++;
            for (int b = 0; b < 256; b++)
                if (n[size_t(b)] && (ground < 0 || n[size_t(b)] > n[size_t(ground)])) ground = b;
        }
        const int wsx = r.at(int(sym::rom_startingPositions) + 2 * (level - 1)), wsy = r.at(int(sym::rom_startingPositions) + 2 * (level - 1) + 1);
        auto reach = [&]() {
            VMap vm;
            vm.R = kRows, vm.C = C, vm.solid = s.solid, vm.flags = s.flags, vm.tiles = s.tiles;
            vm.b.assign(grid.begin(), grid.end());
            std::vector<uint8_t> seen, broken;
            foot_walk(vm, false, false, false, -1, std::min(kRows - 1, (wsy + 24) / 16), wsx / 16, seen, broken);
            int far = -1;
            for (int i = 0; i < kRows * C; i++)
                if (seen[size_t(i)]) far = std::max(far, i % C);
            return far;
        };
        auto covered = [&](int y, int x) {
            for (int k = 0; k < screens; k++) {
                const std::vector<uint8_t>& v = lists[size_t(k)];
                const size_t o = plain_at(v);
                for (int i = 0; o < v.size() && i < v[o] && o + 4 + 4 * size_t(i) < v.size() + 1; i++) {
                    const int ex = k * 256 + v[o + 3 + 4 * size_t(i)], ey = v[o + 2 + 4 * size_t(i)];
                    if (x * 16 < ex + 16 && x * 16 + 16 > ex && y * 16 < ey + 16 && y * 16 + 16 > ey) return true;
                }
            }
            return false;
        };
        static const bool dbg = std::getenv("AK_NOTCH_DEBUG") != nullptr;
        int far0 = -2;
        for (int pass = 0; pass < 4; pass++) {
            bool changed = false;
            for (int k = 0; k < screens; k++) {
                std::vector<uint8_t>& v = lists[size_t(k)];
                const size_t o = plain_at(v);
                for (int i = 0; o < v.size() && i < v[o] && o + 4 + 4 * size_t(i) < v.size() + 1; i++) {
                    const size_t e = o + 1 + 4 * size_t(i);
                    if (v[e] != 0x54) continue;
                    const int x0 = k * 256 + v[e + 2], y0 = v[e + 1];
                    WalkerEnd we = play_walker(solid_px, x0, y0, leftward, PW, PH);
                    if (!we.stuck && we.sunk < 60) continue;
                    changed = true;
                    std::vector<std::pair<int, uint8_t>> put;
                    bool ok = false;
                    for (int round = 0; round < 4 && !leftward && pass < 3 && ground >= 0; round++) {
                        bool any = false;
                        for (int x = we.x / 16; x <= (we.x + 15) / 16 && x < C; x++) {
                            if ((with_shop && x < kCols) || x >= gen1 || x < 1) continue;
                            for (int y = std::min(kRows - 2, (we.y + 15) / 16); y >= std::max(1, (we.y + 15) / 16); y--) {
                                if (G(y, x) != bg || covered(y, x)) continue;
                                const int under = G(y + 1, x), left = G(y, x - 1), right = x + 1 < C ? G(y, x + 1) : -1;
                                const int b = plain_solid(under) ? under : plain_solid(left) ? left : right >= 0 && plain_solid(right) ? right : ground;
                                put.push_back({y * C + x, G(y, x)});
                                G(y, x) = uint8_t(b);
                                any = true;
                            }
                        }
                        if (!any) break;
                        we = play_walker(solid_px, x0, y0, leftward, PW, PH);
                        if (!we.stuck && we.sunk < 60) {
                            ok = true;
                            break;
                        }
                    }
                    if (ok) {
                        if (far0 == -2) {
                            for (auto& [cell, was] : put) std::swap(grid[size_t(cell)], was);
                            far0 = reach();
                            for (auto& [cell, was] : put) std::swap(grid[size_t(cell)], was);
                        }
                        ok = reach() >= far0;
                    }
                    if (!ok)
                        for (auto it = put.rbegin(); it != put.rend(); ++it) grid[size_t(it->first)] = it->second;
                    if (dbg)
                        fprintf(stderr, "walker %s: level %d from x %d y %d, ends x %d y %d, %zu blocks\n", ok ? "trap filled" : "taken out", level, x0, y0, we.x, we.y, ok ? put.size() : size_t(0));
                    if (ok) {
                        if (out) out->walker_fills += int(put.size());
                        continue;
                    }
                    v.erase(v.begin() + long(e), v.begin() + long(e) + 4);
                    v[o]--;
                    i--;
                    if (out) out->walker_drops++;
                }
            }
            if (!changed) break;
        }
    }
    const uint16_t base = 0x8000;
    Source surf;
    std::vector<int> surf_of;
    size_t row0_at = 0, row1_at = 2, cols_at = 0;
    if (boat) {
        if (!read_source(r, 9, surf, err, 0)) return false;
        const int ns = surf.screens;
        surf_of.resize(size_t(screens));
        for (int k = 0; k < screens; k++)
            surf_of[size_t(k)] = k >= screens - 2 ? ns - (screens - k) : k < ns - 2 ? k : 2 + (k - (ns - 2)) % (ns - 4);
        row0_at = 4, row1_at = row0_at + 2 * size_t(screens), cols_at = row1_at + 2 * size_t(screens);
    }
    size_t at = boat ? cols_at + 6 * size_t(screens) : 2 + 2 * size_t(screens);
    auto put_at = [&](size_t o, size_t v) { bank[o] = uint8_t((base + v) & 0xff), bank[o + 1] = uint8_t((base + v) >> 8); };
    if (boat) put_at(0, row0_at), put_at(2, row1_at);
    else put_at(0, 2);
    auto put_screen = [&](const uint8_t* scr) -> long {
        std::vector<uint8_t> p;
        pack(scr, kRows * kCols, p);
        if (at + p.size() > bank.size()) {
            if (err) *err = "the stage's layout is too big for a bank";
            return -1;
        }
        std::copy(p.begin(), p.end(), bank.begin() + long(at));
        at += p.size();
        return long(at - p.size());
    };
    for (int k = 0; k < screens; k++) {
        uint8_t scr[kRows * kCols];
        for (int y = 0; y < kRows; y++)
            for (int x = 0; x < kCols; x++) scr[y * kCols + x] = grid[size_t(y) * size_t(C) + size_t(k * kCols + x)];
        const long o = put_screen(scr);
        if (o < 0) return false;
        put_at(row1_at + 2 * size_t(k), size_t(o));
    }
    if (boat) {
        std::vector<long> surf_put(size_t(surf.screens), -1);
        for (int k = 0; k < screens; k++) {
            const int j = surf_of[size_t(k)];
            if (surf_put[size_t(j)] < 0) {
                uint8_t scr[kRows * kCols];
                for (int y = 0; y < kRows; y++)
                    for (int x = 0; x < kCols; x++) scr[y * kCols + x] = surf.grid[size_t(y) * size_t(surf.cols()) + size_t(j * kCols + x)];
                surf_put[size_t(j)] = put_screen(scr);
                if (surf_put[size_t(j)] < 0) return false;
            }
            put_at(row0_at + 2 * size_t(k), size_t(surf_put[size_t(j)]));
            const size_t pair = cols_at + 2 * size_t(screens) + 4 * size_t(k);
            put_at(cols_at + 2 * size_t(k), pair);
            bank[pair] = bank[row0_at + 2 * size_t(k)], bank[pair + 1] = bank[row0_at + 2 * size_t(k) + 1];
            bank[pair + 2] = bank[row1_at + 2 * size_t(k)], bank[pair + 3] = bank[row1_at + 2 * size_t(k) + 1];
        }
    }
    std::vector<std::vector<uint8_t>> surf_lists;
    const int kBoatBelow = boat_below(screens);
    if (boat) {
        const int ed9 = r.w(int(sym::rom_entitiesDescriptorsPointers) + 2 * 8);
        for (int k = 0; k < kBoatBelow; k++) {
            std::vector<uint8_t> v{0};
            const bool last = k == screens - 1;
            if (k < screens && (surf_of[size_t(k)] < surf.screens - 1 || last)) {
                const uint16_t p = r.w(int(r.off(2, uint16_t(ed9 + 2 * surf_of[size_t(k)]))));
                const size_t o = size_t(r.off(2, p));
                size_t e = o;
                while (last && (r.at(int(e)) == 0x84 || r.at(int(e)) == 0x81)) e += 5;
                const int n = r.at(int(e));
                if (n < 16 && (n > 0 || e > o)) v.assign(rom.begin() + long(o), rom.begin() + long(e) + 1 + 4 * n);
            }
            surf_lists.push_back(v);
        }
    }

    const std::vector<std::pair<size_t, size_t>> room_for = list_space(r);
    size_t room = size_t(kEntityRoom);
    for (const auto& [a, b] : room_for) room += b - a;
    size_t need = 2 * size_t(screens);
    for (auto& v : lists) need += v.size() + 8;
    for (auto& v : surf_lists) need += v.size() + 10;
    for (int k = screens - 2; need > room && k >= 1; k = k > 1 ? k - 1 : screens - 2) {
        std::vector<uint8_t>& v = lists[size_t(k)];
        const size_t o = plain_at(v);
        if (o < v.size() && v[o] > 0) {
            v[o]--;
            v.resize(v.size() - 4);
            need -= 4;
        }
        bool any = false;
        for (int q = 1; q < screens - 1; q++) {
            const size_t oq = plain_at(lists[size_t(q)]);
            any |= oq < lists[size_t(q)].size() && lists[size_t(q)][oq] > 0;
        }
        if (!any) break;
    }
    if (need > room) {
        if (err) *err = "the stage's enemies don't fit";
        return false;
    }

    flames_apart(lists);
    for (auto& v : lists) strip_banned(v);
    std::copy(bank.begin(), bank.end(), rom.begin() + long(kLayoutBank) * 0x4000);
    const int e0 = 3 * 0x4000 - kEntityRoom;
    const uint16_t ea = uint16_t(0x8000 + (e0 & 0x3fff));
    if (!leftward) {
        const int below = boat ? kBoatBelow : 0;
        std::vector<std::pair<size_t, size_t>> space{{size_t(e0) + 2 * size_t(screens + below), size_t(3 * 0x4000)}};
        space.insert(space.end(), room_for.begin(), room_for.end());
        auto put_list = [&](int idx, const std::vector<uint8_t>& v) {
            const size_t q = list_put(space, v.size());
            if (!q) return false;
            const uint16_t p = uint16_t(0x8000 + (q & 0x3fff));
            rom[size_t(e0) + 2 * size_t(idx)] = uint8_t(p & 0xff);
            rom[size_t(e0) + 2 * size_t(idx) + 1] = uint8_t(p >> 8);
            std::copy(v.begin(), v.end(), rom.begin() + long(q));
            return true;
        };
        for (int k = 0; k < below; k++)
            if (!put_list(k, surf_lists[size_t(k)])) {
                if (err) *err = "the stage's enemies don't fit";
                return false;
            }
        for (int k = 0; k < screens; k++)
            if (!put_list(below + k, lists[size_t(k)])) {
                if (err) *err = "the stage's enemies don't fit";
                return false;
            }
    } else {
        const int F = screens - 1;
        auto idx = [&](int k) { return (k - (F - 7)) & 0x7f; };
        for (;;) {
            std::vector<uint8_t> taken(size_t(kEntityRoom), 0);
            bool fits = true;
            for (int k = 0; k < screens; k++)
                for (int b = 0; b < 2; b++) {
                    const size_t o = 2 * size_t(idx(k)) + size_t(b);
                    if (o >= taken.size()) fits = false;
                    else taken[o] = 1;
                }
            std::vector<size_t> at_(size_t(screens), 0);
            constexpr size_t kFar = size_t(1) << 30;
            std::vector<std::pair<size_t, size_t>> far = room_for;
            for (int k = 0; k < screens && fits; k++) {
                const size_t n = lists[size_t(k)].size();
                if (const size_t q = list_put(far, n)) {
                    at_[size_t(k)] = kFar | q;
                    continue;
                }
                bool got = false;
                for (size_t o = 0; o + n <= taken.size() && !got; o++) {
                    bool free_ = true;
                    for (size_t j = 0; j < n && free_; j++) free_ = !taken[o + j];
                    if (free_) {
                        for (size_t j = 0; j < n; j++) taken[o + j] = 1;
                        at_[size_t(k)] = o, got = true;
                    }
                }
                fits = got;
            }
            if (fits) {
                for (int k = 0; k < screens; k++) {
                    const bool far_ = at_[size_t(k)] & kFar;
                    const size_t q = far_ ? at_[size_t(k)] & ~kFar : size_t(e0) + at_[size_t(k)];
                    const uint16_t p = uint16_t(0x8000 + (q & 0x3fff));
                    rom[size_t(e0) + 2 * size_t(idx(k))] = uint8_t(p & 0xff);
                    rom[size_t(e0) + 2 * size_t(idx(k)) + 1] = uint8_t(p >> 8);
                    std::copy(lists[size_t(k)].begin(), lists[size_t(k)].end(), rom.begin() + long(q));
                }
                break;
            }
            bool cut = false;
            for (int k = screens - 2; k >= 1 && !cut; k--) {
                std::vector<uint8_t>& v = lists[size_t(k)];
                const size_t o = plain_at(v);
                if (o < v.size() && v[o] > 0) v[o]--, v.resize(v.size() - 4), cut = true;
            }
            if (!cut) {
                if (err) *err = "the stage's enemies don't fit (right to left)";
                return false;
            }
        }
    }
    const int slot = leftward ? 13 : level;
    const size_t d = leftward ? size_t(r.w(int(sym::rom_LevelDescriptorPointerTable) + 2 * (slot - 1))) : size_t(s.desc);
    int turned = 0, unturned = 0;
    if (leftward) {
        mirror_blocks(rom, s.meta, grid, turned, unturned);
        rom[d + 10] = uint8_t(0x8200 & 0xff), rom[d + 11] = uint8_t(0x8200 >> 8);
        rom[d + 5] = uint8_t(screens), rom[d + 6] = 0, rom[d + 8] = 0;
        rom[d + 9] = 0x04;
        for (uint32_t t : {uint32_t(sym::rom_tilesetLoadersPointers), uint32_t(sym::rom_levelPalettesPointers), uint32_t(sym::rom_spriteTilesLoadersPointers),
                           uint32_t(sym::rom_paletteUpdatersPointers), uint32_t(sym::rom_levelTileUpdatersPointers),
                       uint32_t(sym::rom_levelMainTilesetPointers)}) {
            rom[t + 2 * size_t(slot - 1)] = rom[t + 2 * size_t(level - 1)];
            rom[t + 2 * size_t(slot - 1) + 1] = rom[t + 2 * size_t(level - 1) + 1];
        }
        rom[size_t(sym::rom_levelSongs) - 1 + size_t(slot)] = rom[size_t(sym::rom_levelSongs) - 1 + size_t(level)];
        rom[size_t(sym::rom_levelSpawnStates) - 1 + size_t(slot)] = 0;
        const size_t sp = size_t(sym::rom_startingPositions) + 2 * size_t(level - 1), sq = size_t(sym::rom_startingPositions) + 2 * size_t(slot - 1);
        rom[sq] = uint8_t(0xf0 - rom[sp]), rom[sq + 1] = rom[sp + 1];
        if (const char* e = std::getenv("AK_LEFT_START")) rom[d + 5] = uint8_t(atoi(e));
        if (std::getenv("AK_LEFT_DEBUG"))
            fprintf(stderr, "leftward: level %d slot %d tileset %02x%02x palette %02x%02x\n", level, slot, rom[sym::rom_tilesetLoadersPointers + 2 * size_t(slot - 1) + 1],
                    rom[sym::rom_tilesetLoadersPointers + 2 * size_t(slot - 1)], rom[sym::rom_levelPalettesPointers + 2 * size_t(slot - 1) + 1], rom[sym::rom_levelPalettesPointers + 2 * size_t(slot - 1)]);
    }
    rom[d] = uint8_t(0x80 | kLayoutBank);
    rom[d + 1] = uint8_t(base & 0xff), rom[d + 2] = uint8_t(base >> 8);
    rom[d + 3] = uint8_t((base + (boat ? cols_at : 0)) & 0xff), rom[d + 4] = uint8_t((base + (boat ? cols_at : 0)) >> 8);
    rom[d + 7] = uint8_t(screens - 1);
    if (arena) rom[d + 5] = 2;
    if (castle || water) rom[d + 6] = 0, rom[d + 8] = 0;
    if (boat) rom[d + 8] = 1;
    const size_t ep = size_t(sym::rom_entitiesDescriptorsPointers) + 2 * size_t(slot - 1);
    rom[ep] = uint8_t(ea & 0xff), rom[ep + 1] = uint8_t(ea >> 8);
    if (boat) rom[size_t(sym::rom_levelSpawnStates) - 1 + size_t(level)] = 0x01;
    if (water && !boat) {
        rom[size_t(sym::rom_levelSpawnStates) - 1 + size_t(level)] = 0;
        const uint32_t h = (seed * 2654435761u) ^ (uint32_t(index + 1) * 2246822519u) ^ (arena ? 0x5bd1e995u : 0u);
        const bool other = ((h ^ (h >> 13)) % 4) == 0;
        rom[size_t(sym::rom_levelSongs) - 1 + size_t(level)] = rom[size_t(sym::rom_levelSongs) - 1 + size_t(other ? 5 : 3)];
    }
    const uint32_t hs = (seed * 0x2c1b3c6du) ^ (uint32_t(index + 3) * 0x297a2d39u);
    const bool flown = !arena && !water && !castle && !with_shop && index > 0 && style == 1 && ((hs ^ (hs >> 11)) & 1);
    if (flown || std::getenv("AK_FLOWN")) {
        rom[size_t(sym::rom_levelSpawnStates) - 1 + size_t(slot)] = 0x09;
        if (!std::getenv("AK_FLOWN_SONG_OLD")) rom[size_t(sym::rom_levelSongs) - 1 + size_t(slot)] = 0x88;
    }
    if (!arena && !water && !castle) rom[size_t(sym::rom_levelQuestionMarkBoxIndexes) - 1 + size_t(slot)] = uint8_t(1 + ((hs >> 7) % 3));

    if (out) {
        out->level = slot;
        out->screens = screens;
        out->joins = joins;
        out->water = water;
        out->enemies = 0, out->kinds.clear();
        for (const auto& v : lists) {
            size_t i = 0;
            i = plain_at(v);
            if (i >= v.size()) continue;
            for (int e = 0; e < v[i] && i + 4 + 4 * size_t(e) < v.size() + 0; e++) {
                out->enemies++;
                char hx[4];
                snprintf(hx, sizeof hx, "%02x", v[i + 1 + 4 * size_t(e)]);
                if (out->kinds.find(hx) == std::string::npos) out->kinds += std::string(out->kinds.empty() ? "" : " ") + hx;
            }
        }
        out->boat_width = boat ? screens - 1 : 0;
        out->summary = "level " + std::to_string(level) + " tiles, " + std::to_string(screens) + " screens, " +
                       std::to_string(joins) + " features (" + std::to_string(nchunk) + " set pieces of the level's " +
                       std::to_string(chunks.size()) + ")" + (with_shop ? ", a shop" : "") +
                       (seams ? ", " + std::to_string(seams) + " seams" : "") + (isles.empty() ? "" : ", " + std::to_string(isles.size()) + " islands") +
                       (nstruct ? ", " + std::to_string(nstruct) + " structures" : "") +
                       (gshapes.empty() ? "" : ", " + std::to_string(gshapes.size()) + " shapes") +
                       (!arena && !water && !castle && index > 0 && style ? std::string(style == 1 ? ", the sky" : style == 2 ? ", caves" : ", a fort") : "") + (flown ? ", by peticopter" : "") + (boat ? ", by boat" : "") +
                       (leftward ? ", right to left in the Swamp's place (" + std::to_string(turned) + " blocks turned, " + std::to_string(unturned) + " not)" : "");
        if (arena) {
            out->start_screen = 1;
            out->cols8 = 2 * C;
            out->solid8.assign(size_t(2 * kRows) * size_t(2 * C), 0);
            for (int r = 0; r < kRows; r++)
                for (int c = 0; c < C; c++)
                    for (int i = 0; i < 4; i++)
                        if (s.tiles[grid[size_t(r) * size_t(C) + size_t(c)]] & (1 << i))
                            out->solid8[size_t(2 * r + i / 2) * size_t(2 * C) + size_t(2 * c + i % 2)] = 1;
            out->blocks = grid;
            out->castle = castle;
            out->water = water;
            for (int i = 0; i < 4; i++) out->open_words[i] = s.words[size_t(bg * 4 + i)];
            out->walker = castle ? 1 : -1, out->bats = castle != 0;
            for (int c = 0; c < SC && !castle; c++)
                for (const Ent& e : s.ents[size_t(c)]) {
                    if (e.type == 0x3e && out->walker < 0) out->walker = e.param ? 1 : 0;
                    if (e.type == 0x20) out->bats = true;
                }
            {
                const int p = r.off(5, r.w(r.off(5, uint16_t(s.meta + 2 * 0x59))));
                for (int i = 0; i < 4; i++) out->pipe_words[i] = uint16_t(r.w(p + 2 * (i % 2)));
            }
            for (int k = 0; k < 2; k++) {
                const int p = r.off(5, r.w(r.off(5, uint16_t(s.meta + 2 * (k ? 0xe5 : 0xe4)))));
                for (int i = 0; i < 4; i++) (k ? out->head_words : out->chain_words)[i] = uint16_t(r.w(p + 2 * i));
            }
            {
                const int p = r.off(5, r.w(r.off(5, uint16_t(s.meta + 2 * 0x56))));
                for (int i = 0; i < 4; i++) out->water_words[i] = uint16_t(r.w(p + 2 * i));
            }
            const int box_ids[3] = {kStar, kQ, kSkull};
            for (int k = 0; k < 3; k++) {
                const int p = r.off(5, r.w(r.off(5, uint16_t(s.meta + 2 * box_ids[k]))));
                for (int i = 0; i < 4; i++) out->box_words[k][i] = uint16_t(r.w(p + 2 * i));
            }
            out->floor_y = kRows * 16;
            for (int k = 0; k < C; k++)
                if (!pit[size_t(k)]) out->floor_y = std::min(out->floor_y, 16 * h[size_t(k)]);
        }
    }
    return true;
}

namespace {
void foot_walk(const VMap& m, bool castle, bool shaft, bool leftward, int ladder, int start_r, int start_c, std::vector<uint8_t>& seen,
               std::vector<uint8_t>& broken, bool punch, std::vector<uint8_t>* drops, int stop_c, std::vector<int>* low_steps) {
    broken.assign(size_t(m.R * m.C), 0);
    auto breakable = [&](int b) { return b >= 0 && m.solid[size_t(b)] && (m.flags[size_t(b)] & 6) == 6; };
    auto is_ladder = [&](int rr, int cc) { return ladder >= 0 && m.at(rr, cc) == ladder; };
    auto hard = [&](int rr, int cc) {
        if (rr < 0) return castle || shaft;
        const int b = m.at(rr, cc);
        if (b < 0) return true;
        if (!m.solid[size_t(b)]) return false;
        return !(breakable(b) && broken[size_t(rr * m.C + cc)]);
    };
    auto deadly = [&](int rr, int cc) {
        const int b = m.at(rr, cc);
        if (b < 0 || m.solid[size_t(b)] || m.flags[size_t(b)] != 3 || is_ladder(rr, cc)) return false;
        if (castle || shaft) return true;
        for (int y = rr; y < m.R; y++) {
            const int bb = m.at(y, cc);
            if (bb < 0 || m.solid[size_t(bb)] || m.flags[size_t(bb)] != 3) return false;
            if (y % kRows >= kRows - 3) return true;
        }
        return false;
    };
    const int N = m.R * m.C;
    std::vector<uint8_t> brk_behind(size_t(m.C), 0);
    for (int c = 0; c < m.C; c++)
        for (int d = 1; d <= 8 && !brk_behind[size_t(c)]; d++) {
            const int x = leftward ? c + d : c - d;
            if (x < 0 || x >= m.C) break;
            for (int rr = 0; rr < m.R && !brk_behind[size_t(c)]; rr++) brk_behind[size_t(c)] = breakable(m.at(rr, x));
        }
        auto half = [&](int rr, int cc, int part) {
            if (rr < 0) return castle || shaft;
            const int b = m.at(rr, cc);
            if (b < 0) return true;
            if (breakable(b) && broken[size_t(rr * m.C + cc)]) return false;
            return (m.tiles[size_t(b)] & (part ? 0x0c : 0x03)) != 0;
        };
        auto full = [&](int rr, int cc) { return cc >= 0 && cc < m.C && rr < m.R && !half(rr, cc, 0) && !half(rr, cc, 1) && !deadly(rr, cc); };
        auto head = [&](int rr, int cc) { return cc >= 0 && cc < m.C && rr < m.R && !half(rr, cc, 1) && !deadly(rr, cc); };
        auto floorc = [&](int rr, int cc) {
            if (rr < 0 || rr >= m.R || cc < 0 || cc >= m.C) return false;
            const int b = m.at(rr, cc);
            return ((b >= 0 && m.solid[size_t(b)] && hard(rr, cc)) || (is_ladder(rr, cc) && !is_ladder(rr - 1, cc))) && !deadly(rr, cc) &&
                   !is_ladder(rr - 1, cc);
        };
        auto standc = [&](int rr, int cc) { return floorc(rr, cc) && full(rr - 1, cc) && head(rr - 2, cc); };
        static const bool no_crawl = std::getenv("AK_CRAWL_OK") == nullptr;
        auto lowc = [&](int rr, int cc) { return no_crawl ? standc(rr, cc) : floorc(rr, cc) && full(rr - 1, cc); };
        auto rise_col = [&](int cc, int ft, int r_bot) {
            for (int y = ft - 1; y <= r_bot; y++)
                if (!full(y, cc)) return false;
            return head(ft - 2, cc);
        };
        auto can_move = [&](int r0, int c0, int r2, int c2) {
            const int s = c2 > c0 ? 1 : -1, dx = std::abs(c2 - c0), dy = r0 - r2, k = dy < 0 ? -dy : 0;
            if (dx == 0 || dy > 4 || dx > (dy == 4 ? 2 : dy == 3 ? 5 : dy >= 0 ? 7 : std::min(9, 7 + k / 2))) return false;
            if (walk_gentle && (dy > 2 || dx > 4)) return false;
            if (dy == 4 && !(standc(r0, c0 - s) && full(r0 - 1, c0 - s))) return false;
            if (dy < 0 && dx <= std::min(7, 2 + k)) {
                bool ok = true;
                int f = r0;
                static const bool fall_old = std::getenv("AK_WALK_FALL_OLD") != nullptr;
                for (int i = 1; i < dx && ok; i++) {
                    const int was = f;
                    f = r0 + (k * i) / dx;
                    ok = rise_col(c0 + i * s, fall_old ? f : was, f - 1);
                }
                if (ok && rise_col(c2, f, r2 - 1)) return true;
            }
            for (int j = std::max(0, dy); j <= std::max(3, dy); j++) {
                if (j == 0 && dx > 3) continue;
                const int ft = r0 - j;
                for (int n = 0; n <= std::min(3, dx - 1); n++) {
                    bool ok = true;
                    for (int i = 0; i <= n && ok; i++) {
                        const int x = c0 + i * s, hi = (j * (i + 1) + n) / (n + 1);
                        ok = rise_col(x, r0 - hi, r0 - 1);
                    }
                    for (int x = c0 + (n + 1) * s; ok && x != c2; x += s) ok = rise_col(x, ft, ft - 1);
                    if (ok && n + 1 <= dx) ok = rise_col(c2, ft, r2 - 1);
                    if (ok) return true;
                }
            }
            return false;
        };
        const bool one_way = !castle && !shaft;
        constexpr int kBack = 9;
        {
            std::vector<uint8_t> sn(size_t(N) * kBack, 0), any(size_t(N), 0), made(size_t(N), 0), punched(size_t(N), 0);
            std::vector<std::vector<int>> dest(static_cast<size_t>(N));
            std::vector<std::pair<int, int>> q;
            bool stop = false;
            if (drops) drops->assign(size_t(N), 0);
            auto push = [&](int rr, int cc, int behind) {
                const size_t k = size_t(rr * m.C + cc) * kBack + size_t(behind);
                if (!sn[k]) sn[k] = 1, any[size_t(rr * m.C + cc)] = 1, q.push_back({rr * m.C + cc, behind});
                if (stop_c >= 0 && (leftward ? cc <= stop_c : cc >= stop_c)) stop = true;
            };
            for (int rr = std::max(0, start_r - 2); rr < m.R; rr++)
                if (lowc(rr, start_c)) {
                    push(rr, start_c, 0);
                    break;
                } else if (!full(rr, start_c) && rr > start_r)
                    break;
            std::vector<int> newly;
            for (size_t i = 0; i < q.size() && !stop; i++) {
                const int rr = q[i].first / m.C, cc = q[i].first % m.C, behind = q[i].second;
                const int furthest = leftward ? cc - behind : cc + behind;
                auto go = [&](int r2, int c2) {
                    int fur = furthest;
                    if (one_way) {
                        fur = leftward ? std::min(fur, c2) : std::max(fur, c2);
                        const int edge = leftward ? std::min(m.C - 1, std::min(fur, m.C - 1 - 8) + 8) : std::max(0, std::max(fur, 8) - 8);
                        if ((!leftward && c2 < edge) || (leftward && c2 > edge)) return;
                    }
                    if (drops && r2 > rr) (*drops)[size_t(r2 * m.C + c2)] = 1;
                    static const bool walk_trap_old = std::getenv("AK_WALK_TRAP_OLD") != nullptr;
                    if (drops && one_way && !walk_trap_old && brk_behind[size_t(c2)]) (*drops)[size_t(r2 * m.C + c2)] = 1;
                    push(r2, c2, one_way ? std::min(kBack - 1, std::abs(fur - c2)) : 0);
                };
                const int at = rr * m.C + cc;
                if (!made[size_t(at)]) {
                    made[size_t(at)] = 1;
                    auto add = [&](int r2, int c2) { dest[size_t(at)].push_back(r2 * m.C + c2); };
                    const bool up = standc(rr, cc);
                    if (up)
                        for (int c2 = std::max(0, cc - 9); c2 <= std::min(m.C - 1, cc + 9); c2++)
                            for (int r2 = std::max(0, rr - 4); r2 < std::min(m.R, rr + 16); r2++)
                                if (c2 != cc && standc(r2, c2) && can_move(rr, cc, r2, c2)) add(r2, c2);
                    for (int s : {-1, 1}) {
                        const int c2 = cc + s;
                        if (c2 < 0 || c2 >= m.C || !full(rr - 1, c2)) continue;
                        if (lowc(rr, c2)) {
                            add(rr, c2);
                            continue;
                        }
                        if (floorc(rr, c2) || !full(rr, c2)) continue;
                        int f = rr + 1;
                        while (f < m.R && full(f, c2) && !floorc(f, c2)) f++;
                        if (f < m.R && lowc(f, c2)) add(f, c2);
                        const int c3 = c2 + s;
                        if (c3 < 0 || c3 >= m.C) continue;
                        for (int y = rr; y < m.R && full(y - 1, c3); y++)
                            if (floorc(y, c3)) {
                                if (y > rr && lowc(y, c3)) add(y, c3);
                                break;
                            }
                    }
                    if (is_ladder(rr - 1, cc)) {
                        int t = rr - 1;
                        while (is_ladder(t - 1, cc)) t--;
                        for (int y = t; y <= rr; y++)
                            for (int s : {-1, 1})
                                if (standc(y, cc + s)) add(y, cc + s);
                        if (standc(t, cc)) add(t, cc);
                    }
                    if (is_ladder(rr, cc)) {
                        int b = rr;
                        while (is_ladder(b + 1, cc)) b++;
                        for (int y = rr + 1; y <= b + 1; y++)
                            for (int s : {-1, 1})
                                if (standc(y, cc + s)) add(y, cc + s);
                        if (standc(b + 1, cc)) add(b + 1, cc);
                    }
                }
                for (int d : dest[size_t(at)]) go(d / m.C, d % m.C);
                if (punched[size_t(at)]) continue;
                static const bool punch_edge_old = std::getenv("AK_PUNCH_EDGE_OLD") != nullptr;
                if (one_way && !punch_edge_old && behind > 6) continue;
                punched[size_t(at)] = 1;
                newly.clear();
                int k = 0;
                if (standc(rr, cc))
                    for (int hr = 0; hr < 7; hr++) {
                        const int row = rr - 2 - (hr + 1) / 2;
                        if (half(row, cc, hr % 2 == 0 ? 0 : 1) || deadly(row, cc)) break;
                        k++;
                    }
                const int top_y = 16 * rr - 12 - 8 * k;
                for (int y = top_y >= 0 ? top_y / 16 : -1; y <= rr - 1; y++)
                    for (int s : {-1, 1}) {
                        const int b = m.at(y, cc + s);
                        if (punch && y >= 0 && breakable(b) && !broken[size_t(y * m.C + cc + s)]) broken[size_t(y * m.C + cc + s)] = 1, newly.push_back(cc + s);
                    }
                if (standc(rr, cc))
                    for (int s : {-1, 1}) {
                        const int x = cc + s;
                        if (x < 0 || x >= m.C || !full(rr - 1, x) || !head(rr - 2, x)) continue;
                        int ka = 0;
                        for (int hr = 0; hr < 7; hr++) {
                            const int row = rr - 2 - (hr + 1) / 2;
                            if (half(row, x, hr % 2 == 0 ? 0 : 1) || deadly(row, x)) break;
                            ka++;
                        }
                        for (int y = std::max(0, (16 * rr - 12 - 8 * ka) / 16); y <= rr - 1; y++) {
                            const int b = m.at(y, x + s);
                            if (punch && breakable(b) && !broken[size_t(y * m.C + x + s)]) broken[size_t(y * m.C + x + s)] = 1, newly.push_back(x + s);
                        }
                    }
                for (int x : newly)
                    for (int c2 = std::max(0, x - 10); c2 <= std::min(m.C - 1, x + 10); c2++)
                        for (int r2 = 0; r2 < m.R; r2++) {
                            const size_t j = size_t(r2 * m.C + c2);
                            made[j] = 0, dest[j].clear(), punched[j] = 0;
                            if (any[j])
                                for (int bk = 0; bk < kBack; bk++)
                                    if (sn[j * kBack + size_t(bk)]) q.push_back({int(j), bk});
                        }
            }
            seen = any;
        }
        if (low_steps && !castle && !shaft) {
            low_steps->clear();
            const int s = leftward ? -1 : 1;
            for (int i = 0; i < N; i++) {
                if (!seen[size_t(i)]) continue;
                const int rr = i / m.C, cc = i % m.C, c2 = cc + s;
                if (c2 < 0 || c2 >= m.C || !standc(rr, cc)) continue;
                bool can = false;
                if (standc(rr - 1, c2) && !breakable(m.at(rr - 1, c2))) {
                    for (int k = 0; k <= 3 && !can; k++) {
                        const int x = cc - k * s;
                        if (x < 0 || x >= m.C || !standc(rr, x)) break;
                        can = can_move(rr, x, rr - 1, c2);
                    }
                } else {
                    if (floorc(rr, c2) || !full(rr - 1, c2) || standc(rr - 1, c2)) continue;
                    bool drop = false;
                    for (int y = rr; y < m.R && !drop; y++)
                        if (floorc(y, c2)) drop = lowc(y, c2);
                        else if (!full(y, c2)) break;
                    if (drop) continue;
                    for (int k = 0; k <= 3 && !can; k++) {
                        const int x = cc - k * s;
                        if (x < 0 || x >= m.C || !standc(rr, x)) break;
                        for (int x2 = c2 + s; x2 != cc + 10 * s && x2 >= 0 && x2 < m.C && !can; x2 += s)
                            for (int y2 = std::max(0, rr - 2); y2 < m.R && !can; y2++)
                                can = standc(y2, x2) && can_move(rr, x, y2, x2);
                    }
                }
                if (!can) low_steps->push_back(i);
            }
        }
        if (const char* e = std::getenv("AK_MOVE_DEBUG")) {
            int a0, b0, a2, b2;
            if (sscanf(e, "%d,%d,%d,%d", &a0, &b0, &a2, &b2) == 4)
                fprintf(stderr, "move %d,%d -> %d,%d: %d (stand %d %d, seen %d %d)\n", a0, b0, a2, b2, can_move(a0, b0, a2, b2) ? 1 : 0, standc(a0, b0) ? 1 : 0, standc(a2, b2) ? 1 : 0,
                        seen[size_t(a0 * m.C + b0)], seen[size_t(a2 * m.C + b2)]);
        }
}

std::vector<FootTrap> foot_traps(const VMap& m, bool leftward, const std::vector<uint8_t>& drops, int far_c, int max_n) {
    std::vector<FootTrap> out;
    std::vector<uint8_t> seen, broken, done(size_t(m.R * m.C), 0);
    for (int i = 0; i < m.R * m.C && int(out.size()) < max_n; i++) {
        if (i >= int(drops.size()) || !drops[size_t(i)] || done[size_t(i)]) continue;
        const int r0 = i / m.C, c0 = i % m.C;
        const int want = leftward ? std::max(far_c, c0 - kCols) : std::min(far_c, c0 + kCols);
        if (leftward ? c0 <= want : c0 >= want) continue;
        foot_walk(m, false, false, leftward, -1, r0, c0, seen, broken, true, nullptr, want);
        if (!seen[size_t(i)]) continue;
        FootTrap t;
        bool out_of_it = false;
        for (int j = 0; j < m.R * m.C; j++) {
            if (!seen[size_t(j)]) continue;
            const int cc = j % m.C;
            if (leftward ? cc <= want : cc >= want) out_of_it = true;
            if (t.far_c < 0 || (leftward ? cc < t.far_c : cc > t.far_c)) t.far_c = cc, t.far_r = j / m.C;
        }
        if (out_of_it) continue;
        for (int j = 0; j < m.R * m.C; j++)
            if (seen[size_t(j)]) done[size_t(j)] = 1;
        t.r = r0, t.c = c0;
        out.push_back(t);
    }
    return out;
}
}

StageDump* stage_dump = nullptr;

Verdict check_stage(const std::vector<uint8_t>& rom, const Stage& st) {
    Verdict v;
    const Rom r{rom};
    const int L = st.level;
    if (L < 1 || L > 18) {
        v.ok = false, v.why = "no level";
        return v;
    }
    const int d = r.w(int(sym::rom_LevelDescriptorPointerTable) + 2 * (L - 1));
    const int bank = r.at(d) & 0x0f;
    const uint16_t lay = r.w(d + 1), colt = r.w(d + 3), meta = r.w(d + 10);
    const int W = r.at(d + 7) + 1, H = r.at(d + 8) + 1;
    const bool shaft = L == 1, castle = st.castle != 0, boat = st.boat_width > 0, water = st.water != 0 && !castle;
    const bool flown = !water && !castle && !shaft && r.at(int(sym::rom_levelSpawnStates) - 1 + L) == 0x09;
    const bool leftward = L == 13;
    v.kind = castle ? (L == 16 ? "finale" : "castle") : shaft ? "shaft" : boat ? "boat" : water ? "water" : flown ? "flown" : leftward ? "leftward" : "land";
    VMap m;
    m.solid.assign(256, 0), m.flags.assign(256, 0), m.tiles.assign(256, 0);
    for (int b = 0; b < 256; b++) {
        const int p = r.off(5, r.w(r.off(5, uint16_t(meta + 2 * b))));
        for (int i = 0; i < 4; i++) {
            const uint16_t w = r.w(p + 2 * i);
            m.solid[size_t(b)] |= (w & 0x8000) ? 1 : 0;
            m.tiles[size_t(b)] |= (w & 0x8000) ? uint8_t(1 << i) : 0;
            m.flags[size_t(b)] = std::max<uint8_t>(m.flags[size_t(b)], uint8_t(w >> 13));
        }
    }
    auto row_scr = [&](int rr, int cc) { return r.w(r.off(bank, uint16_t(r.w(r.off(bank, uint16_t(lay + 2 * rr))) + 2 * cc))); };
    struct Placed {
        int sr, sc;
        uint16_t ptr;
        int list;
    };
    std::vector<Placed> placed;
    int SR = 1, SCN = W, first_row = 0;
    if (shaft) {
        SR = H, SCN = 3;
        const uint16_t col0 = r.w(r.off(bank, colt));
        for (int k = 0; k < H; k++) placed.push_back({k, 0, r.w(r.off(bank, uint16_t(col0 + 2 * k))), k});
        for (int cc = 1; cc < 3; cc++) placed.push_back({H - 1, cc, row_scr(0, cc), H - 1 + cc});
    } else if (castle) {
        SR = H;
        for (int rr = 0; rr < H; rr++)
            for (int cc = 0; cc < W; cc++) placed.push_back({rr, cc, row_scr(rr, cc), rr * (W - 1) + cc});
    } else {
        first_row = boat ? 1 : 0;
        for (int cc = 0; cc < W; cc++)
            placed.push_back({0, cc, row_scr(first_row, cc), boat ? boat_below(W) + cc : leftward ? ((cc - (W - 1 - 7)) & 0x7f) : cc});
    }
    m.R = SR * kRows, m.C = SCN * kCols;
    m.b.assign(size_t(m.R * m.C), -1);
    std::vector<uint8_t> scr;
    for (const Placed& p : placed) {
        if (!unpack(r, r.off(bank, p.ptr), scr)) {
            if (v.ok) v.ok = false, v.why = "screen " + std::to_string(p.sr) + "," + std::to_string(p.sc) + " doesn't unpack";
            if (!stage_dump) return v;
            continue;
        }
        for (int y = 0; y < kRows; y++)
            for (int x = 0; x < kCols; x++) m.b[size_t((p.sr * kRows + y) * m.C + p.sc * kCols + x)] = scr[size_t(y * kCols + x)];
    }
    if (stage_dump) {
        stage_dump->R = m.R, stage_dump->C = m.C, stage_dump->b = m.b, stage_dump->meta = meta, stage_dump->things.clear();
        stage_dump->words.assign(1024, 0);
        for (int b = 0; b < 256; b++) {
            const int p = r.off(5, r.w(r.off(5, uint16_t(meta + 2 * b))));
            for (int i = 0; i < 4; i++) stage_dump->words[size_t(4 * b + i)] = r.w(p + 2 * i);
        }
    }
    if (stage_dump) {
        stage_dump->kind = v.kind, stage_dump->lists.clear();
        const uint16_t et0 = r.w(int(sym::rom_entitiesDescriptorsPointers) + 2 * (L - 1));
        for (const Placed& p : placed) stage_dump->lists.push_back({p.sr, p.sc, p.list, raw_list(r, r.off(2, r.w(r.off(2, uint16_t(et0 + 2 * p.list)))))});
    }
    if (!v.ok) return v;
    const uint16_t et = r.w(int(sym::rom_entitiesDescriptorsPointers) + 2 * (L - 1));
    int goal_r = -1, goal_c = -1, goal_kind = 0;
    for (const Placed& p : placed) {
        const std::vector<uint8_t> lv = raw_list(r, r.off(2, r.w(r.off(2, uint16_t(et + 2 * p.list)))));
        for (size_t i = 0; i + 4 < lv.size() && (lv[i] & 0x80); i += size_t(special_len(lv[i], lv[i + 1]))) {
            if (lv[i] != 0x84 || (lv[i + 1] != 0x44 && lv[i + 1] != 0x1c)) continue;
            goal_kind = lv[i + 1], goal_r = p.sr * kRows + (lv[i + 2] + 8) / 16, goal_c = p.sc * kCols + (lv[i + 3] + 8) / 16;
        }
        const size_t q = plain_at(lv);
        for (int e = 0; q < lv.size() && e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++)
            if ((lv[q + 1 + 4 * size_t(e)] == 0x44 || (lv[q + 1 + 4 * size_t(e)] == 0x25 && &p == (leftward ? &placed.front() : &placed.back()))) && !goal_kind)
                goal_kind = 0x44, goal_r = p.sr * kRows + (lv[q + 2 + 4 * size_t(e)] + 8) / 16, goal_c = p.sc * kCols + (lv[q + 3 + 4 * size_t(e)] + 8) / 16;
    }
    if (goal_kind == 0) {
        v.ok = false, v.why = "no end in its lists:";
        for (const Placed& p : placed) {
            const std::vector<uint8_t> lv = raw_list(r, r.off(2, r.w(r.off(2, uint16_t(et + 2 * p.list)))));
            if (lv.empty() || (!(lv[0] & 0x80) && &p != &placed.back())) continue;
            v.why += " screen " + std::to_string(p.sc) + ":";
            for (uint8_t x : lv) v.why += " " + std::to_string(x);
        }
        return v;
    }
    {
        const Placed* end_p = castle ? nullptr : leftward ? &placed.front() : &placed.back();
        int ends = 0;
        for (const Placed& p : placed) {
            const std::vector<uint8_t> lv = raw_list(r, r.off(2, r.w(r.off(2, uint16_t(et + 2 * p.list)))));
            auto stray = [&](int kind, int x, int y) {
                if (std::getenv("AK_CHECK_ENDS")) fprintf(stderr, "end %02x: screen %d,%d (list %d) x %d y %d%s\n", kind, p.sr, p.sc, p.list, x, y, &p == end_p ? " (the end's screen)" : "");
                if ((!end_p || &p == end_p) && ends++ == 0) return;
                if (v.stray_ends++ < 4) {
                    char buf[80];
                    snprintf(buf, sizeof buf, " %02x@screen %d,%d x %d y %d", kind, p.sr, p.sc, x, y);
                    v.stray_at += buf;
                }
            };
            for (size_t i = 0; i + 4 < lv.size() && (lv[i] & 0x80); i += size_t(special_len(lv[i], lv[i + 1])))
                if (lv[i] == 0x84 && (lv[i + 1] == 0x44 || (lv[i + 1] >= 0x1c && lv[i + 1] <= 0x1f))) stray(lv[i + 1], lv[i + 3], lv[i + 2]);
            const size_t q = plain_at(lv);
            for (int e = 0; q < lv.size() && e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                const int kind = lv[q + 1 + 4 * size_t(e)];
                if (kind == 0x43 || kind == 0x44 || (kind >= 0x1c && kind <= 0x1f) || kind == 0x50) stray(kind, lv[q + 3 + 4 * size_t(e)], lv[q + 2 + 4 * size_t(e)]);
            }
        }
    }
    for (const Placed& p : placed) {
        const std::vector<uint8_t> lv = raw_list(r, r.off(2, r.w(r.off(2, uint16_t(et + 2 * p.list)))));
        const size_t q = plain_at(lv);
        for (int e = 0; q < lv.size() && e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
            const int kind = lv[q + 1 + 4 * size_t(e)], y = lv[q + 2 + 4 * size_t(e)], x = lv[q + 3 + 4 * size_t(e)];
            if (stage_dump) stage_dump->things.push_back({p.sr, p.sc, kind, x, y});
            if (kind == 0x44 || kind == 0x1c) continue;
            if (kind_flies(kind) || kind == 0x2c || (kind >= 0x10 && kind <= 0x17) || kind == 0x51) continue;
            bool in = false;
            const int tall = kind == 0x25 ? 48 : 16;
            for (int ty = (y + 1) / 8; ty <= (y + tall - 2) / 8 && !in; ty++)
                for (int tx = (x + 1) / 8; tx <= (x + 14) / 8 && !in; tx++) {
                    const int rr = p.sr * kRows + ty / 2, cc = p.sc * kCols + tx / 2;
                    if (ty / 2 >= kRows || tx / 2 >= kCols) continue;
                    const int b = m.at(rr, cc);
                    in = b >= 0 && (m.tiles[size_t(b)] >> ((ty & 1) * 2 + (tx & 1)) & 1);
                }
            if (!in && (kind == 0x2f || kind == 0x37))
                for (int ty = std::max(0, (y - 36) / 8); ty < (y + 1) / 8 && !in; ty++)
                    for (int tx = (x + 1) / 8; tx <= (x + 14) / 8 && !in; tx++) {
                        if (ty / 2 >= kRows || tx / 2 >= kCols) continue;
                        const int b = m.at(p.sr * kRows + ty / 2, p.sc * kCols + tx / 2);
                        in = b >= 0 && (m.tiles[size_t(b)] >> ((ty & 1) * 2 + (tx & 1)) & 1);
                    }
            if (!in) continue;
            if (std::getenv("AK_CHECK_INSIDE_MAP")) {
                fprintf(stderr, "kind %02x x %d y %d, screen %d,%d:\n", kind, x, y, p.sr, p.sc);
                for (int ty = std::max(0, y / 8 - 4); ty <= std::min(2 * kRows - 1, y / 8 + 5); ty++) {
                    for (int tx = x / 8 - 6; tx <= x / 8 + 7; tx++) {
                        const int cc = p.sc * kCols + (tx < 0 ? -1 : tx / 2), b = m.at(p.sr * kRows + ty / 2, cc);
                        const bool sol = b >= 0 && (m.tiles[size_t(b)] >> ((ty & 1) * 2 + (tx & 1)) & 1);
                        const bool box = tx >= x / 8 && tx <= (x + 15) / 8 && ty >= y / 8 && ty <= (y + 15) / 8;
                        fputc(box ? (sol ? 'X' : 'o') : sol ? '#' : '.', stderr);
                    }
                    fputc('\n', stderr);
                }
            }
            if (v.inside++ < 4) {
                char buf[64];
                snprintf(buf, sizeof buf, " %02x@screen %d,%d x %d y %d", kind, p.sr, p.sc, x, y);
                v.inside_at += buf;
            }
        }
    }
    if (!castle && !shaft && !water && SR == 1) {
        const int PW = m.C * 16, PH = m.R * 16;
        auto solid_px = [&](int px, int py) {
            if (px < 0 || px >= PW || py < 0 || py >= PH) return false;
            const int b = m.at(py / 16, px / 16);
            return b >= 0 && (m.tiles[size_t(b)] >> (((py >> 3) & 1) * 2 + ((px >> 3) & 1)) & 1) != 0;
        };
        static const bool list_w = std::getenv("AK_CHECK_WALKERS") != nullptr;
        for (const Placed& p : placed) {
            const std::vector<uint8_t> lv = raw_list(r, r.off(2, r.w(r.off(2, uint16_t(et + 2 * p.list)))));
            const size_t q = plain_at(lv);
            for (int e = 0; q < lv.size() && e < lv[q] && q + 4 + 4 * size_t(e) < lv.size() + 1; e++) {
                if (lv[q + 1 + 4 * size_t(e)] != 0x54) continue;
                const int y0 = lv[q + 2 + 4 * size_t(e)], x0 = p.sc * 256 + lv[q + 3 + 4 * size_t(e)];
                {
                    const int dir = leftward ? 1 : 0;
                    v.walkers++;
                    const WalkerEnd we = play_walker(solid_px, x0, y0, leftward, PW, PH);
                    const bool stuck = we.stuck;
                    const int sunk = we.sunk, x = we.x << 8, y = we.y << 8, xs = we.xs;
                    if (sunk >= 60) v.walker_sunk++;
                    if (stuck) v.walker_stuck++;
                    if ((stuck || sunk >= 60) && v.walker_stuck + v.walker_sunk <= 4) {
                        char buf[96];
                        snprintf(buf, sizeof buf, " %s%s@x %d y %d going %s (ends x %d y %d)", stuck ? "stuck" : "", sunk >= 60 ? "sunk" : "", x0, y0, dir ? "right" : "left", x >> 8, y >> 8);
                        v.walker_at += buf;
                    }
                    if (list_w && (stuck || sunk >= 60)) {
                        const int ex = x >> 8, ey = y >> 8;
                        int a = ex + 8, b = ex + 8;
                        while (a > 0 && !solid_px(a - 1, ey + 9)) a--;
                        while (b < PW && !solid_px(b, ey + 9)) b++;
                        fprintf(stderr, "walker %s%s: from x %d y %d going %s, ends x %d y %d (x speed %d), room %d wide\n", stuck ? "stuck" : "", sunk >= 60 ? " sunk" : "", x0, y0,
                                dir ? "right" : "left", x >> 8, y >> 8, xs, b - a);
                        for (int ty = std::max(0, ey / 8 - 4); ty <= std::min(PH / 8 - 1, ey / 8 + 4); ty++) {
                            fprintf(stderr, "  %3d ", ty * 8);
                            for (int tx = ex / 8 - 6; tx <= ex / 8 + 8; tx++) {
                                const bool sol = solid_px(tx * 8, ty * 8);
                                const bool box = tx * 8 + 8 > ex && tx * 8 < ex + 16 && ty * 8 + 8 > ey && ty * 8 < ey + 16;
                                fputc(box ? (sol ? 'X' : 'o') : sol ? '#' : '.', stderr);
                            }
                            fputc('\n', stderr);
                        }
                    }
                }
            }
        }
    }
    const int sx = r.at(int(sym::rom_startingPositions) + 2 * (L - 1)), sy = r.at(int(sym::rom_startingPositions) + 2 * (L - 1) + 1);
    const int open_c = std::max(0, r.at(d + 5) - 1), open_r = castle ? r.at(d + 6) : 0;
    const int start_c = (castle || shaft ? 0 : open_c) * kCols + sx / 16, start_r = (castle ? open_r * kRows : 0) + std::min(kRows - 1, (sy + 24) / 16);
    const int ladder = L == 11 ? 0xe2 : L == 16 ? 0x52 : -1;
    std::vector<uint8_t> broken(size_t(m.R * m.C), 0);
    auto breakable = [&](int b) { return b >= 0 && m.solid[size_t(b)] && (m.flags[size_t(b)] & 6) == 6; };
    auto is_ladder = [&](int rr, int cc) { return ladder >= 0 && m.at(rr, cc) == ladder; };
    auto hard = [&](int rr, int cc) {
        if (rr < 0) return castle || shaft;
        const int b = m.at(rr, cc);
        if (b < 0) return true;
        if (!m.solid[size_t(b)]) return false;
        return !(breakable(b) && broken[size_t(rr * m.C + cc)]);
    };
    auto deadly = [&](int rr, int cc) {
        const int b = m.at(rr, cc);
        if (b < 0 || m.solid[size_t(b)] || m.flags[size_t(b)] != 3 || is_ladder(rr, cc)) return false;
        if (castle || shaft) return true;
        for (int y = rr; y < m.R; y++) {
            const int bb = m.at(y, cc);
            if (bb < 0 || m.solid[size_t(bb)] || m.flags[size_t(bb)] != 3) return false;
            if (y % kRows >= kRows - 3) return true;
        }
        return false;
    };
    auto open = [&](int rr, int cc) { return cc >= 0 && cc < m.C && !hard(rr, cc) && !deadly(rr, cc) && rr < m.R; };
    const int N = m.R * m.C;
    auto goal_near = [&](int rr, int cc, int reach_up) {
        if (std::abs(cc - goal_c) > 1) return false;
        return goal_r <= rr && goal_r >= rr - reach_up;
    };
    std::vector<uint8_t> seen;
    bool reached = false;
    int far_r = -1, far_c = -1;
    if (water || flown) {
        auto swim = [&](int sz, int from_scr) {
            auto fits = [&](int rr, int cc) {
                for (int y = 0; y < sz; y++)
                    for (int x = 0; x < sz; x++)
                        if (!open(rr + y, cc + x) || rr + y < 0) return false;
                return true;
            };
            std::vector<uint8_t> sn(size_t(N), 0);
            std::vector<int> q;
            for (int y = 0; y < (boat ? 3 : kRows); y++)
                for (int x = 0; x < kCols; x++) {
                    const int rr = boat ? y : std::clamp(sy / 16 + y - 1, 0, m.R - 1), cc = boat ? from_scr * kCols + x : std::clamp(start_c - 1 + x, 0, m.C - 1);
                    if ((boat || (std::abs(rr - sy / 16) <= 1 && std::abs(cc - start_c) <= 1)) && fits(rr, cc) && !sn[size_t(rr * m.C + cc)])
                        sn[size_t(rr * m.C + cc)] = 1, q.push_back(rr * m.C + cc);
                }
            bool got = false;
            for (size_t i = 0; i < q.size(); i++) {
                const int rr = q[i] / m.C, cc = q[i] % m.C;
                for (int y = 0; y < sz; y++)
                    for (int x = 0; x < sz; x++) got |= std::abs(rr + y - goal_r) <= 1 && std::abs(cc + x - goal_c) <= 1;
                if (cc > far_c) far_c = cc, far_r = rr;
                const int nb[4][2] = {{rr - 1, cc}, {rr + 1, cc}, {rr, cc - 1}, {rr, cc + 1}};
                for (auto& n : nb)
                    if (n[0] >= 0 && n[0] < m.R && n[1] >= 0 && n[1] < m.C && !sn[size_t(n[0] * m.C + n[1])] && fits(n[0], n[1]))
                        sn[size_t(n[0] * m.C + n[1])] = 1, q.push_back(n[0] * m.C + n[1]);
            }
            return got;
        };
        reached = swim(1, 0);
        v.tight = reached && !swim(2, 0);
        for (int sc = 1; boat && reached && sc < W; sc++)
            if (!swim(1, sc)) {
                reached = false;
                v.why = "a crash over screen " + std::to_string(sc) + ": ";
            }
    } else {
        std::vector<uint8_t> drops;
        std::vector<int> low;
        int got_fc = -1;
        for (const bool punch : {true, false}) {
            foot_walk(m, castle, shaft, leftward, ladder, start_r, start_c, seen, broken, punch, &drops, -1, punch ? &low : nullptr);
            auto full = [&](int rr, int cc) {
                if (cc < 0 || cc >= m.C || rr >= m.R) return false;
                if (rr < 0) return !(castle || shaft);
                const int b = m.at(rr, cc);
                return b >= 0 && !deadly(rr, cc) && (!m.solid[size_t(b)] || (breakable(b) && broken[size_t(rr * m.C + cc)]));
            };
            int fr = -1, fc = -1;
            for (int i = 0; i < N; i++) {
                if (!seen[size_t(i)]) continue;
                const int rr = i / m.C, cc = i % m.C;
                if ((leftward ? cc < fc || fc < 0 : cc > fc)) fc = cc, fr = rr;
                int up = 0;
                while (up < 5 && full(rr - 1 - up, cc)) up++;
                if (goal_kind == 0x1c ? (std::abs(cc - goal_c) <= 4 && std::abs(rr - goal_r) <= 2) : goal_near(rr, cc, std::max(up, 1))) reached = true;
            }
            if (punch) far_c = fc, far_r = fr;
            got_fc = fc;
            if (reached) break;
        }
        if (!reached && shaft && m.R > kRows) {
            const int top = m.R - kRows, sb = m.at(top, 1);
            if (sb >= 0 && !m.solid[size_t(sb)] && m.flags[size_t(sb)] == 1) {
                std::vector<uint8_t> sn(size_t(N), 0);
                std::vector<int> q;
                for (int i = top * m.C; i < N; i++)
                    if (seen[size_t(i)]) sn[size_t(i)] = 1, q.push_back(i);
                for (size_t i = 0; i < q.size() && !reached; i++) {
                    const int rr = q[i] / m.C, cc = q[i] % m.C;
                    reached = std::abs(rr - goal_r) <= 1 && std::abs(cc - goal_c) <= 1;
                    const int nb[4][2] = {{rr - 1, cc}, {rr + 1, cc}, {rr, cc - 1}, {rr, cc + 1}};
                    for (auto& n : nb) {
                        if (n[0] < top || n[0] >= m.R || n[1] < 0 || n[1] >= m.C || sn[size_t(n[0] * m.C + n[1])]) continue;
                        const int b = m.at(n[0], n[1]);
                        if (b < 0 || (m.solid[size_t(b)] && !breakable(b))) continue;
                        sn[size_t(n[0] * m.C + n[1])] = 1, q.push_back(n[0] * m.C + n[1]);
                    }
                }
            }
        }
        if (reached && !castle && !shaft) {
            const int far_on = goal_c < 0 ? got_fc : leftward ? std::max(got_fc, goal_c + 1) : std::min(got_fc, goal_c - 1);
            const std::vector<FootTrap> traps = foot_traps(m, leftward, drops, far_on, 1);
            if (!traps.empty()) {
                const FootTrap& t = traps[0];
                char buf[200];
                snprintf(buf, sizeof buf, "a trap: fallen into at row %d col %d (screen %d), from there no further than row %d col %d; ", t.r, t.c, t.c / kCols, t.far_r, t.far_c);
                v.why += buf, v.trap = true;
                reached = false;
                far_c = t.far_c, far_r = t.far_r;
            }
        }
        if (reached && !castle && !shaft && !low.empty() && !std::getenv("AK_LOW_STEP_OLD")) {
            const int lr = low[0] / m.C, lc = low[0] % m.C;
            char buf[200];
            snprintf(buf, sizeof buf, "a step up or a pit under a low roof: from row %d col %d (screen %d), %zu such; ", lr, lc, lc / kCols, low.size());
            v.why += buf, v.trap = true;
            reached = false;
        }
    }
    v.ok = reached;
    if (!reached && !v.trap) {
        char buf[200];
        snprintf(buf, sizeof buf, "the end (%s at row %d col %d, screen %d) not got to: furthest row %d col %d (screen %d), from row %d col %d",
                 goal_kind == 0x1c ? "Janken" : "rice ball", goal_r, goal_c, goal_c / kCols, far_r, far_c, far_c >= 0 ? far_c / kCols : -1, start_r, start_c);
        v.why += buf;
    }
    if (!castle && !shaft && !water && m.R >= 12 && m.C >= 16) {
        const int top = m.R - 12;
        auto tsol = [&](int px, int py) {
            if (py < 0) return false;
            if (py >= 192 || px < 0 || px >= m.C * 16) return true;
            const int b = m.at(top + py / 16, px / 16);
            if (b < 0) return true;
            return ((m.tiles[size_t(b)] >> (((py & 15) >> 3) * 2 + ((px & 15) >> 3))) & 1) != 0;
        };
        auto lava = [&](int px, int py) { return py >= 0 && py < 192 && px >= 0 && px < m.C * 16 && deadly(top + py / 16, px / 16); };
        std::string at;
        if (std::getenv("AK_RESPAWN_DEBUG")) {
            fprintf(stderr, "respawn debug: R %d C %d top %d\n", m.R, m.C, top);
            for (int py = 0; py < 192; py += 8) {
                fprintf(stderr, "%3d ", py);
                for (int px = 0; px < 64; px += 8) fputc(tsol(px, py) ? '#' : '.', stderr);
                fprintf(stderr, "  blocks %d,%d tiles %x\n", m.at(top + py / 16, 1), m.at(top + py / 16, 1) >= 0 ? m.solid[size_t(m.at(top + py / 16, 1))] : -1, m.at(top + py / 16, 1) >= 0 ? m.tiles[size_t(m.at(top + py / 16, 1))] : 0);
            }
        }
        for (int sc = 0; sc + 256 <= m.C * 16; sc += 8) {
            bool found = false, bad = false;
            int fx = 0, fy = 0;
            for (int x0 = 16; x0 < 0x60 && !found; x0 += 8) {
                const int x = sc + x0;
                for (int y = 16; y <= 0x90; y += 8) {
                    bool clear = true;
                    for (int dy = 0; dy < 24 && clear; dy += 8) clear = !tsol(x, y + dy);
                    if (!clear) continue;
                    if (tsol(x, y + 25) && tsol(x + 8, y + 25)) { found = true, fx = x, fy = y; break; }
                }
            }
            if (!found) bad = true;
            else {
                for (int dy = 0; dy < 24 && !bad; dy += 8)
                    for (int dx = 0; dx < 16 && !bad; dx += 8) bad = tsol(fx + dx + (dx ? 7 : 0), fy + dy) || tsol(fx + dx, fy + dy);
                bad = bad || lava(fx, fy + 25) || lava(fx + 8, fy + 25) || lava(fx, fy + 12) || lava(fx + 15, fy + 12);
            }
            if (bad) {
                v.respawn_bad++;
                if (v.respawn_bad <= 3) at += " scroll " + std::to_string(sc) + (found ? " (at " + std::to_string(fx) + "," + std::to_string(fy) + ")" : " (none)");
            }
        }
        v.respawn_at = at;
    }
    if (const char* e = std::getenv("AK_VERIFY_MAP"); e && atoi(e) == 1 + int(!v.ok)) {
        for (int rr = 0; rr < m.R; rr++) {
            for (int cc = 0; cc < m.C; cc++) {
                const int b = m.at(rr, cc);
                const size_t i = size_t(rr * m.C + cc);
                fputc(rr == goal_r && cc == goal_c ? 'G' : rr == start_r && cc == start_c ? 'S' : !seen.empty() && seen[i] ? 'o' : b < 0 ? ' ' : is_ladder(rr, cc) ? 'H' : deadly(rr, cc) ? '^' : breakable(b) ? (broken[i] ? 'x' : '%') : m.solid[size_t(b)] ? '#' : '.', stderr);
            }
            fputc('\n', stderr);
        }
        if (const char* hx = std::getenv("AK_VERIFY_HEX"))
            for (int rr = 0; rr < m.R; rr++) {
                for (int cc = atoi(hx); cc < std::min(m.C, atoi(hx) + 24); cc++) {
                    const int b = m.at(rr, cc);
                    fprintf(stderr, "%c%02x%d%x", !seen.empty() && seen[size_t(rr * m.C + cc)] ? '*' : ' ', b & 0xff, b < 0 ? 9 : m.flags[size_t(b)], b < 0 ? 0 : m.tiles[size_t(b)]);
                }
                fputc('\n', stderr);
            }
    }
    return v;
}

bool thing_flies(int t) { return kind_flies(t); }

}
