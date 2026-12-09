#include "packgen.h"
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <thread>
#include <unordered_map>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#endif
#include "backdrops.h"
#include "dumps.h"
#include "enhance.h"
#include "map_edits.h"
#include "pyrand.h"
#include "render/artpack.h"

namespace packgen {

namespace {

using Px64 = std::array<uint32_t, 64>;
struct Variant {
    Px64 px;
    uint64_t first;
    uint64_t count;
};
struct Votes {
    std::unordered_map<uint64_t, std::vector<Variant>> by_key;
    void add(uint64_t key, const Px64& px, uint64_t order) {
        auto& v = by_key[key];
        for (Variant& x : v)
            if (x.px == px) {
                x.count++;
                x.first = std::min(x.first, order);
                return;
            }
        v.push_back({px, order, 1});
    }
};

uint64_t pair_rank(const std::string& dir) {
    static const char* order[] = {"l1", "l10", "l11", "l12", "l13", "l14", "l15", "l16", "l17", "l2", "l3", "l4", "l5", "l6", "l7", "l8", "l9",
                                  "shop", "map1", "map10", "map11", "map12", "map13", "map14", "map15", "map16", "map17", "map2", "map3",
                                  "map4", "map5", "map6", "map7", "map8", "map9"};
    for (size_t i = 0; i < sizeof order / sizeof order[0]; i++)
        if (dir == order[i]) return i;
    return 1000;
}

uint32_t pack_px(const uint8_t* p) {
    const int al = p[3];
    if (al >= 128) return uint32_t(al) << 24 | uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2];
    return al == 1 ? 0x01000000u : 0u;
}

enum CurtainPart { kLight, kBody, kShade, kDeep, kTrim };
const uint32_t kCurtain[5] = {0x90cece, 0x74acac, 0x579090, 0x347474, 0xffce00};
const CurtainPart kFold[8] = {kShade, kBody, kBody, kLight, kLight, kBody, kBody, kShade};
const uint64_t kDoorKa[3] = {0x8f1f34c3d3d00b9eull, 0xd00403325bf70547ull, 0x3874475764052a39ull};
bool door_ka(uint64_t ka) { return ka == kDoorKa[0] || ka == kDoorKa[1] || ka == kDoorKa[2]; }
int curtain_in(uint32_t rgb) {
    return rgb == 0x00ffff ? kBody : rgb == 0x00cece ? kShade : rgb == 0x00acac ? kDeep : -1;
}
int curtain_out(uint32_t rgb) {
    return rgb == 0x00ceff ? kLight : rgb == 0x00acff ? kBody : rgb == 0x0090ce ? kShade : rgb == 0x3474ce || rgb == 0x5757ac ? kDeep : -1;
}
int curtains(std::map<uint64_t, Px64>& chosen, const std::vector<Dump>& shops, const std::set<uint64_t>& door) {
    if (getenv("AK_CURTAIN_OLD")) return 0;
    const uint32_t kCyan = 0x00ffff, kWall = 0xaa5500;
    struct Place {
        const Dump* d;
        int x0, y0, hf, vf;
    };
    std::map<uint64_t, std::vector<Place>> place;
    for (const Dump& d : shops)
        for (const BgTile& t : d.tiles) {
            bool cyan = false;
            for (int j = 0; j < 8 && !cyan; j++)
                for (int i = 0; i < 8 && !cyan; i++) cyan = d.img.rgb(t.c * 8 + i, t.r * 8 + j) == kCyan;
            if (cyan) place[t.kp].push_back({&d, t.c * 8, t.r * 8, t.hf, t.vf});
        }
    int n = 0;
    for (auto& [key, where] : place) {
        auto it = chosen.find(key);
        if (it == chosen.end()) continue;
        bool edge[64], wall[64];
        std::fill_n(edge, 64, true), std::fill_n(wall, 64, false);
        for (const Place& p : where)
            for (int ty = 0; ty < 8; ty++)
                for (int tx = 0; tx < 8; tx++) {
                    const int sx = p.x0 + (p.hf ? 7 - tx : tx), sy = p.y0 + (p.vf ? 7 - ty : ty);
                    bool e = false, w = false;
                    const int dd[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                    for (auto& q : dd) {
                        const int nx = sx + q[0], ny = sy + q[1];
                        if (nx < 0 || nx >= 256 || ny < 0 || ny >= 224) {
                            e = true;
                            continue;
                        }
                        const uint32_t c = p.d->img.rgb(nx, ny);
                        e |= c != kCyan;
                        w |= c == kWall && q[1] == 0;
                    }
                    edge[ty * 8 + tx] &= e;
                    wall[ty * 8 + tx] |= w;
                }
        for (int i = 0; i < 64; i++) {
            uint32_t& v = it->second[size_t(i)];
            int part = (v >> 24) >= 128 ? curtain_in(v & 0xffffff) : -1;
            if (part < 0) continue;
            if (edge[i] && wall[i]) part = kTrim;
            else if (part == kBody) part = kFold[i % 8];
            v = 0xff000000u | kCurtain[part];
        }
        n++;
    }
    for (uint64_t key : door) {
        auto it = chosen.find(key);
        if (it == chosen.end() || place.count(key)) continue;
        for (uint32_t& v : it->second) {
            const int part = (v >> 24) >= 128 ? curtain_out(v & 0xffffff) : -1;
            if (part >= 0) v = 0xff000000u | kCurtain[part];
        }
        n++;
    }
    return n;
}

const int LV4[4] = {0, 85, 170, 255};
uint32_t md3(double r, double g, double b) { return rgb3(snap(r), snap(g), snap(b)); }
Img soften(const Img& img, bool wrap) {
    const int h = img.h, w = img.w;
    Img out = img;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (img.at(x, y)[3] == 0) continue;
            double acc[3] = {0, 0, 0};
            int n = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int yy = y + dy, xx = x + dx;
                    if (wrap) yy = ((yy % h) + h) % h, xx = ((xx % w) + w) % w;
                    else if (!(yy >= 0 && yy < h && xx >= 0 && xx < w)) continue;
                    if (img.at(xx, yy)[3] > 0) {
                        for (int k = 0; k < 3; k++) acc[k] += double(img.at(xx, yy)[k]);
                        n++;
                    }
                }
            const uint8_t* a = img.at(x, y);
            out.set_rgb(x, y, md3(a[0] * 0.5 + acc[0] / n * 0.5, a[1] * 0.5 + acc[1] / n * 0.5, a[2] * 0.5 + acc[2] / n * 0.5));
        }
    return out;
}
void indices(const uint8_t* pat, int idx[8][8]) {
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            int c = 0;
            for (int k = 0; k < 4; k++) c |= ((pat[y * 4 + k] >> (7 - x)) & 1) << k;
            idx[y][x] = c;
        }
}
Img tile_of(const Img& pic, int c, int r, int hf, int vf) {
    Img t(8, 8);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            const int sx = c * 8 + (hf ? 7 - x : x), sy = r * 8 + (vf ? 7 - y : y);
            std::copy(pic.at(sx, sy), pic.at(sx, sy) + 4, t.at(x, y));
        }
    return t;
}

std::string hex16(uint64_t k) {
    char b[24];
    snprintf(b, sizeof b, "%016llx", (unsigned long long)k);
    return b;
}

Mask at_(const Mask& m, int H, int W, int dy, int dx, bool fill) {
    Mask o(m.size(), fill);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const int yy = y + dy, xx = x + dx;
            if (yy >= 0 && yy < H && xx >= 0 && xx < W) o[size_t(y) * W + x] = m[size_t(yy) * W + xx];
        }
    return o;
}
Grid components(const Mask& m, int H, int W, bool eight, std::vector<int>& sizes) {
    Grid lab(m.size(), -1);
    sizes.clear();
    std::vector<std::pair<int, int>> st;
    static const int nb4[8][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {-1, 1}, {1, -1}, {1, 1}};
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            if (!m[size_t(y) * W + x] || lab[size_t(y) * W + x] >= 0) continue;
            const int n = int(sizes.size());
            st.assign(1, {y, x});
            lab[size_t(y) * W + x] = n;
            int k = 0;
            while (!st.empty()) {
                auto [cy, cx] = st.back();
                st.pop_back();
                k++;
                for (int d = 0; d < (eight ? 8 : 4); d++) {
                    const int yy = cy + nb4[d][0], xx = cx + nb4[d][1];
                    if (yy >= 0 && yy < H && xx >= 0 && xx < W && m[size_t(yy) * W + xx] && lab[size_t(yy) * W + xx] < 0) {
                        lab[size_t(yy) * W + xx] = n;
                        st.push_back({yy, xx});
                    }
                }
            }
            sizes.push_back(k);
        }
    return lab;
}

bool make_tablet(const Dump& d, const uint32_t* remap_rgb, Img& out_img, std::vector<uint64_t>& keys, std::string* err) {
    const int H = d.img.h, W = d.img.w;
    const uint8_t* cram = d.cram;
    uint32_t sms[16];
    for (int i = 0; i < 16; i++) sms[i] = sms_rgb(cram[i]);
    Grid idx(size_t(H) * W, -1);
    for (int i = 15; i >= 0; i--)
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                if (d.img.rgb(x, y) == sms[i]) idx[size_t(y) * W + x] = i;
    for (int v : idx)
        if (v < 0) return *err = "tablet: the picture isn't in its palette", false;
    auto lvc = [](uint32_t c) { return Lv{dac_level(int(c >> 16) & 255), dac_level(int(c >> 8) & 255), dac_level(int(c) & 255)}; };
    auto base = [&](int i) { return lvc(remap_rgb[cram[i] & 63]); };
    auto find = [&](int c) {
        for (int i = 0; i < 16; i++)
            if ((cram[i] & 63) == c) return i;
        return -1;
    };
    const int BG = 0, BLACK = find(0x00), FACE = find(0x2A), SIDE = find(0x25);
    if (std::min({BLACK, FACE, SIDE}) < 0) return *err = "tablet: the dump isn't the Hirotta Stone's close-up", false;
    const size_t N = size_t(H) * W;
    auto I = [&](int y, int x) { return size_t(y) * W + x; };
    Mask bg(N), black(N), face(N), side(N), sign(N);
    for (size_t i = 0; i < N; i++) {
        bg[i] = idx[i] == BG, black[i] = idx[i] == BLACK, face[i] = idx[i] == FACE, side[i] = idx[i] == SIDE;
        sign[i] = !(bg[i] || black[i] || face[i] || side[i]);
    }
    std::vector<int> gsz, bsz;
    const Grid glab = components(face, H, W, false, gsz);
    Mask checker(N, 0), face_open(N);
    for (size_t i = 0; i < N; i++) checker[i] = glab[i] >= 0 && gsz[size_t(glab[i])] < 16;
    for (size_t i = 0; i < N; i++) face_open[i] = face[i] && !checker[i];
    const Grid blab = components(black, H, W, true, bsz);
    std::vector<uint8_t> outer(bsz.size(), 0);
    Mask near(N);
    for (size_t i = 0; i < N; i++) near[i] = bg[i] || side[i];
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            const Mask nb = at_(near, H, W, dy, dx, false);
            for (size_t i = 0; i < N; i++)
                if (black[i] && nb[i]) outer[size_t(blab[i])] = 1;
        }
    Mask sign_line(N), stone_line(N), fill(N);
    for (size_t i = 0; i < N; i++) {
        sign_line[i] = black[i] && blab[i] >= 0 && !outer[size_t(std::max(blab[i], 0))];
        stone_line[i] = black[i] && !sign_line[i];
        fill[i] = sign[i] || checker[i];
    }
    const Lv g0 = base(FACE);
    std::map<int, Lv> STONE = {{-3, {2, 2, 3}}, {-2, {3, 3, 4}}, {-1, {4, 4, 4}}, {0, g0}, {1, {6, 6, 5}}, {2, {7, 7, 6}}};
    const Lv s0 = base(SIDE);
    std::map<int, Lv> SIDE_R = {{1, {3, 3, 6}}, {0, s0}, {-1, {1, 1, 4}}, {-2, {1, 1, 3}}};
    const Lv WALL_DARK{1, 1, 2}, WALL_LIT{6, 6, 5};
    auto gold = [&](int i, int t) {
        const Lv b = base(i);
        if (t == 0) return b;
        if (t > 0) return Lv{std::min(7, b.r + t), std::min(7, b.g + t), std::min(7, b.b + 2 * t)};
        return Lv{std::max(0, b.r - (b.r >= 6 ? 1 : 2) * -t), std::max(0, b.g + 2 * t), std::max(0, b.b + t)};
    };
    auto rgbl = [](Lv m) { return rgb3(DAC[std::clamp(m.r, 0, 7)], DAC[std::clamp(m.g, 0, 7)], DAC[std::clamp(m.b, 0, 7)]); };
    std::vector<uint32_t> out(N);
    for (size_t i = 0; i < N; i++) out[i] = rgbl(base(idx[i]));
    Mask solid(N);
    for (size_t i = 0; i < N; i++) solid[i] = face[i] || fill[i] || sign_line[i];
    auto edge_dist = [&](int sx, int sy) {
        Grid dd(N, 0);
        for (int k = 6; k >= 1; k--) {
            const Mask a = at_(solid, H, W, sy * k, 0, false), b = at_(solid, H, W, 0, sx * k, false), c = at_(solid, H, W, sy * k, sx * k, false);
            for (size_t i = 0; i < N; i++)
                if (!a[i] || !b[i] || !c[i]) dd[i] = k;
        }
        return dd;
    };
    const Grid tl = edge_dist(-1, -1), br = edge_dist(1, 1);
    int ymin = H, xmin = W;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if (solid[I(y, x)]) ymin = std::min(ymin, y), xmin = std::min(xmin, x);
    int spanmax = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if (solid[I(y, x)]) spanmax = std::max(spanmax, y - ymin + x - xmin);
    const double span = double(spanmax);
    Grid shade(N);
    {
        const double cuts[3] = {0.24 * span, 0.60 * span, 0.88 * span};
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const double diag = double((y - ymin) + (x - xmin));
                const bool chk2 = ((y + x) & 1) != 0;
                int band = 1;
                for (double c : cuts)
                    if (diag > c + 1 || (std::fabs(diag - c) <= 1 && chk2)) band--;
                const size_t i = I(y, x);
                int bevel = 0;
                if (tl[i] == 1) bevel += 2;
                if (tl[i] == 2 || tl[i] == 3) bevel += 1;
                if (br[i] == 1) bevel -= 2;
                if (br[i] == 2 || br[i] == 3) bevel -= 1;
                shade[i] = std::clamp(band + bevel, -3, 2);
            }
    }
    PyRandom rng(11);
    Mask clear = face_open;
    for (int dy = -3; dy <= 3; dy++)
        for (int dx = -3; dx <= 3; dx++) {
            const Mask s = at_(face_open, H, W, dy, dx, false);
            for (size_t i = 0; i < N; i++) clear[i] = clear[i] && s[i];
        }
    Grid marks(N, 0);
    std::vector<std::pair<int, int>> placed, cand;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if (clear[I(y, x)]) cand.push_back({y, x});
    rng.shuffle(cand);
    for (auto [y, x] : cand) {
        if (placed.size() >= 16) break;
        bool close = false;
        for (auto [py, px] : placed) close |= std::abs(y - py) < 14 && std::abs(x - px) < 14;
        if (close) continue;
        placed.push_back({y, x});
        const int kind = int(placed.size()) % 3;
        if (kind == 0) {
            const int pit[6][3] = {{0, 0, -2}, {0, 1, -2}, {1, 0, -1}, {1, 1, 1}, {1, 2, 1}, {2, 1, 1}};
            for (auto& p : pit) marks[I(y + p[0], x + p[1])] = p[2];
        } else if (kind == 1) {
            const int cr[5][2] = {{0, 0}, {1, 1}, {2, 1}, {3, 2}, {4, 3}};
            for (auto& p : cr) {
                marks[I(y + p[0], x + p[1])] = -1;
                if (!marks[I(y + p[0], x + p[1] + 1)]) marks[I(y + p[0], x + p[1] + 1)] = 1;
            }
        } else {
            const int ch[3][3] = {{0, 0, -1}, {0, 1, -1}, {1, 1, 1}};
            for (auto& p : ch) marks[I(y + p[0], x + p[1])] = p[2];
        }
    }
    for (size_t i = 0; i < N; i++)
        if (marks[i] != 0) shade[i] = std::clamp(shade[i] + marks[i], -3, 2);
    for (auto& [t, c] : STONE)
        for (size_t i = 0; i < N; i++)
            if (face_open[i] && shade[i] == t) out[i] = rgbl(c);
    Mask sl(N);
    for (size_t i = 0; i < N; i++) sl[i] = solid[i] || stone_line[i];
    Grid up_face(N, 0), down_out(N, 0);
    for (int k = 1; k < 6; k++) {
        const Mask a = at_(sl, H, W, -k, 0, false), b = at_(side, H, W, -k, 0, false);
        for (size_t i = 0; i < N; i++)
            if (up_face[i] == 0 && a[i] && !b[i]) up_face[i] = k;
    }
    for (int k = 1; k < 6; k++) {
        const Mask a = at_(side, H, W, k, 0, true);
        for (size_t i = 0; i < N; i++)
            if (down_out[i] == 0 && !a[i]) down_out[i] = k;
    }
    {
        Grid sd(N, 0);
        const Mask r1 = at_(side, H, W, 0, 1, true);
        for (size_t i = 0; i < N; i++) {
            if (side[i] && up_face[i] == 2) sd[i] = 1;
            if (side[i] && down_out[i] == 1) sd[i] = -1;
            if (side[i] && down_out[i] == 1 && !r1[i]) sd[i] = -2;
        }
        for (auto& [t, c] : SIDE_R)
            for (size_t i = 0; i < N; i++)
                if (side[i] && sd[i] == t) out[i] = rgbl(c);
    }
    {
        const Mask fu = at_(fill, H, W, -1, 0, false), fl = at_(fill, H, W, 0, -1, false), ful = at_(fill, H, W, -1, -1, false);
        const Mask fd = at_(fill, H, W, 1, 0, false), fr = at_(fill, H, W, 0, 1, false), fdr = at_(fill, H, W, 1, 1, false);
        const Mask fu2 = at_(fill, H, W, -2, 0, false), fl2 = at_(fill, H, W, 0, -2, false), ful2 = at_(fill, H, W, -2, -2, false);
        Mask by_face(N, 0);
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                const Mask s = at_(face_open, H, W, dy, dx, false);
                for (size_t i = 0; i < N; i++) by_face[i] |= s[i];
            }
        Mask lit_wall(N), dark_wall(N);
        for (size_t i = 0; i < N; i++) {
            const bool above = fu[i] || fl[i] || ful[i], below = fd[i] || fr[i] || fdr[i];
            const bool thick = (fu[i] && fu2[i]) || (fl[i] && fl2[i]) || (ful[i] && ful2[i]);
            lit_wall[i] = sign_line[i] && above && !below && thick && by_face[i];
            dark_wall[i] = sign_line[i] && !lit_wall[i];
            if (lit_wall[i]) out[i] = rgbl(WALL_LIT);
            if (dark_wall[i]) out[i] = rgbl(WALL_DARK);
        }
        Mask dl(N);
        for (size_t i = 0; i < N; i++) dl[i] = sign_line[i] && !lit_wall[i];
        const Mask a1 = at_(dl, H, W, -1, 0, false), a2 = at_(dl, H, W, 0, -1, false), b1 = at_(lit_wall, H, W, 1, 0, false),
                   b2 = at_(lit_wall, H, W, 0, 1, false);
        for (int i = 0; i < 16; i++) {
            bool any = false;
            for (size_t j = 0; j < N; j++) any |= idx[j] == i && sign[j];
            if (!any) continue;
            for (size_t j = 0; j < N; j++) {
                if (!(idx[j] == i && sign[j])) continue;
                const bool tl_line = a1[j] || a2[j], br_line = b1[j] || b2[j];
                out[j] = rgbl(gold(i, 0));
                if (tl_line) out[j] = rgbl(gold(i, -1));
                if (br_line && !tl_line) out[j] = rgbl(gold(i, 1));
            }
        }
    }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            if (!checker[I(y, x)]) continue;
            std::vector<std::pair<int, int>> cnt;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    const int yy = y + dy, xx = x + dx;
                    if (!(yy >= 0 && yy < H && xx >= 0 && xx < W && sign[I(yy, xx)])) continue;
                    const int v = idx[I(yy, xx)];
                    bool found = false;
                    for (auto& c : cnt)
                        if (c.first == v) c.second++, found = true;
                    if (!found) cnt.push_back({v, 1});
                }
            int best = -1, bi = 0;
            for (auto& c : cnt)
                if (c.second > best) best = c.second, bi = c.first;
            const int i = cnt.empty() ? find(0x0F) : bi;
            out[I(y, x)] = rgbl(gold(i, -1));
        }
    for (const BgTile& t : d.tiles) {
        bool all_bg = true;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) all_bg &= idx[I(t.r * 8 + y, t.c * 8 + x)] == BG;
        if (all_bg || std::find(keys.begin(), keys.end(), t.kp) != keys.end()) continue;
        keys.push_back(t.kp);
    }
    out_img = Img(W, H);
    for (size_t i = 0; i < N; i++) out_img.set(int(i % W), int(i / W), out[i], 255);
    return true;
}

std::vector<Lv> items_shade(const std::vector<Lv>& L, int h, int w) {
    std::vector<Lv> out = L;
    auto at = [&](int y, int x) { return (y >= 0 && y < h && x >= 0 && x < w) ? L[size_t(y) * w + x] : Lv{0, 0, 0}; };
    auto outl = [](Lv m) { return std::max({m.r, m.g, m.b}) <= 1; };
    auto luma = [](Lv m) { return 0.299 * DAC[m.r] + 0.587 * DAC[m.g] + 0.114 * DAC[m.b]; };
    auto warm = [](Lv m) {
        const int top = std::max({m.r, m.g, m.b});
        if (top < 7) {
            const int r2 = (m.r > 0 || (m.g == 0 && m.b == 0)) ? std::min(7, m.r + 1) : 0;
            const int g2 = (m.g > 0 || (m.r == 0 && m.b == 0)) ? std::min(7, m.g + 1) : 0;
            return Lv{r2, g2, m.b};
        }
        if (m.r == 7 && m.g == 7) return Lv{7, 7, std::min(7, m.b + 1)};
        return Lv{std::min(7, m.r + 1), std::min(7, m.g + 1), m.b};
    };
    auto cool = [](Lv m) {
        if (std::max({m.r, m.g, m.b}) <= 1) return m;
        const int b2 = m.b > std::max(m.r, m.g) ? std::max(0, m.b - 1) : m.b;
        return Lv{std::max(0, m.r - 1), std::max(0, m.g - 1), b2};
    };
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const Lv c = L[size_t(y) * w + x];
            if (outl(c)) continue;
            const Lv u = at(y - 1, x), d = at(y + 1, x), l = at(y, x - 1), r = at(y, x + 1);
            const Lv diag[4] = {at(y - 1, x - 1), at(y - 1, x + 1), at(y + 1, x - 1), at(y + 1, x + 1)};
            const Lv n4[4] = {u, d, l, r};
            bool done = false;
            for (const Lv& xx : n4) {
                if (outl(xx) || xx == c) continue;
                int k = 0, ol = 0;
                for (const Lv& j : n4) k += j == xx, ol += (j != xx && outl(j));
                if (k < 2 || k + ol < 3 || std::fabs(luma(xx) - luma(c)) > 90) continue;
                bool in_diag = false;
                for (const Lv& q : diag) in_diag |= q == c;
                if (in_diag) {
                    out[size_t(y) * w + x] = Lv{(c.r + xx.r + 1) / 2, (c.g + xx.g + 1) / 2, (c.b + xx.b + 1) / 2};
                    done = true;
                    break;
                }
            }
            if (done) continue;
            const Lv ul = diag[0], ur = diag[1], dl = diag[2], dr = diag[3];
            const bool body = (c == r && c == d && c == dr) || (c == l && c == d && c == dl) || (c == r && c == u && c == ur) ||
                              (c == l && c == u && c == ul);
            if (!body) continue;
            Lv& o = out[size_t(y) * w + x];
            if (luma(c) >= 200) {
                const bool tv = c == u && c == at(y - 2, x), th = c == l && c == at(y, x - 2);
                if ((c != d && tv) || (c != r && th)) o = Lv{std::max(0, c.r - 1), std::max(0, c.g - 1), std::max(0, c.b - 1)};
                continue;
            }
            if (c != u) {
                const bool rim = outl(u), rl = c == l && c != ul, rr = c == r && c != ur;
                o = (rim && rl && rr && c == d && c == at(y + 2, x)) ? warm(warm(c)) : warm(c);
                continue;
            }
            const bool deep = c == u && c == at(y - 2, x);
            if (c != d) {
                const bool corner = outl(d) && (outl(l) || outl(r));
                o = ((deep && c == at(y - 3, x)) || corner) ? cool(cool(c)) : cool(c);
                continue;
            }
            if (deep && c != at(y + 2, x) && (d == at(y + 1, x - 1) || d == at(y + 1, x + 1))) o = cool(c);
        }
    return out;
}

void mkdirs(const std::string& p) {
    for (size_t i = 1; i <= p.size(); i++)
        if (i == p.size() || p[i] == '/' || p[i] == '\\') {
#ifdef _WIN32
            _mkdir(p.substr(0, i).c_str());
#else
            mkdir(p.substr(0, i).c_str(), 0777);
#endif
        }
}

struct HallPillar {
    uint64_t key;
    int x0;
};
const HallPillar kHallPillar[6] = {{0x28ed5bb6e917eddbull, 0}, {0xc76f106ebf3cda98ull, 8}, {0x50b7f25830a95613ull, 0},
                                   {0xb09e5054ecbffa90ull, 8}, {0xa0dbdc75939c1da8ull, 0}, {0x5f1b6c13e79db4daull, 8}};
const uint64_t kHallStairs[3] = {0xc39a717a4a71bddaull, 0x4402e65ae302b7b7ull, 0x2b9e47e65a1577f2ull};
const int kHallLight[12] = {0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 5};
struct HallRamp {
    uint32_t c;
    Lv lv[8];
};
const HallRamp kHallGold[4] = {
    {0xffffaa, {{7, 6, 2}, {7, 7, 3}, {7, 7, 4}, {7, 7, 5}, {7, 7, 6}, {7, 7, 6}}},
    {0xffff00, {{7, 5, 0}, {7, 6, 0}, {7, 7, 1}, {7, 7, 2}, {7, 7, 3}, {7, 7, 4}}},
    {0xffaa00, {{6, 4, 0}, {7, 5, 0}, {7, 5, 0}, {7, 6, 1}, {7, 6, 1}, {7, 6, 2}}},
    {0xaa5500, {{4, 2, 0}, {5, 2, 0}, {5, 3, 0}, {5, 3, 0}, {6, 3, 0}, {6, 4, 0}}},
};
const HallRamp kHallStep[3] = {
    {0xff5500, {{7, 4, 1}, {7, 3, 0}, {7, 2, 0}, {7, 2, 0}, {7, 2, 0}, {7, 2, 0}, {6, 1, 0}, {5, 1, 0}}},
    {0xaa0000, {{4, 0, 0}, {4, 0, 0}, {4, 0, 0}, {4, 0, 0}, {4, 0, 0}, {4, 0, 0}, {4, 0, 0}, {4, 0, 0}}},
    {0x550000, {{2, 0, 0}, {2, 0, 0}, {2, 0, 0}, {2, 0, 0}, {2, 0, 0}, {2, 0, 0}, {3, 0, 0}, {4, 1, 0}}},
};
bool hall14_key(uint64_t k) {
    for (const HallPillar& p : kHallPillar)
        if (p.key == k) return true;
    for (uint64_t s : kHallStairs)
        if (s == k) return true;
    return false;
}
Img hall14_tile(uint64_t k, const Img& src) {
    int x0 = -1;
    for (const HallPillar& p : kHallPillar)
        if (p.key == k) x0 = p.x0;
    Img out(8, 8);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            const uint32_t c = src.rgb(x, y);
            const Lv* lv = nullptr;
            if (x0 >= 0) {
                const int p = x0 + x;
                for (const HallRamp& r : kHallGold)
                    if (r.c == c) lv = &r.lv[kHallLight[std::min(p, 23 - p)]];
            } else {
                for (const HallRamp& r : kHallStep)
                    if (r.c == c) lv = &r.lv[y];
            }
            const uint32_t o = lv ? lv_rgb(*lv) : lv_rgb(Lv{dac_level(int(c >> 16)), dac_level(int(c >> 8) & 255), dac_level(int(c) & 255)});
            out.set(x, y, o, 255);
        }
    return out;
}

}

bool make(const std::vector<uint8_t>& rom, const std::string& out_path, Progress& prog, const Options& opt, std::string* err) {
    const auto t_start = std::chrono::steady_clock::now();
    auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t_start).count(); };
    auto log = [&](const char* fmt, auto... a) {
        if (!opt.log) return;
        fprintf(stderr, "pack: %5.1f s: ", secs());
        fprintf(stderr, fmt, a...);
        fputc('\n', stderr);
    };
    const std::string keep = opt.keep_dir;
    const std::vector<Job> jobs = make16_jobs();
    int total = 0;
    for (const Job& j : jobs) total += j.frames;
    const int pic_work = 3300;
    prog.total = total + pic_work + 400;
    prog.done = 0;
    uint32_t remap[64];
    for (int c = 0; c < 64; c++) remap[c] = md_colour(c);
    if (!keep.empty()) {
        mkdirs(keep);
        if (FILE* f = fopen((keep + "/colours.txt").c_str(), "w")) {
            fprintf(f, "# the Master System's 64 colours as the Mega Drive's (tools/pack/enhance16.py)\n");
            for (int c = 0; c < 64; c++) fprintf(f, "%02x %06x\n", c, remap[c]);
            fclose(f);
        }
    }

    Votes votes;
    std::set<uint64_t> bg_keys;
    std::map<std::string, Img> kept;
    std::map<std::string, Dump> kept_dumps;
    std::map<uint64_t, Img> hall_src;
    std::vector<Dump> shop_dumps;
    std::set<uint64_t> door_keys;
    std::map<int, std::vector<std::array<uint8_t, 32>>> stage_crams;
    std::set<uint64_t> cloud_cand;
    std::map<uint64_t, uint64_t> cloud_kp_ka;
    struct BodyCand {
        uint64_t order;
        uint64_t kp;
        Img tile;
    };
    std::map<uint64_t, BodyCand> body_cand;
    struct BogCand {
        uint64_t order, kp;
        Img tile;
    };
    std::map<uint64_t, BogCand> bog_cand;
    struct Group {
        const char* name;
        uint32_t addr, size;
        int frames;
        std::vector<int> levels;
    };
    const std::vector<Group> groups = {{"water", 0x17853, 0x40, 4, {1, 3, 5, 9, 16, 17}}, {"swamp", 0x17953, 0x40, 4, {2, 6, 10, 13, 15}},
                                       {"lavaA", 0x17A53, 0x60, 4, {4}}, {"boil", 0x17BD3, 0x60, 4, {16}}, {"lavaB", 0x17D53, 0x60, 4, {7}}};
    std::set<uint64_t> surface;
    for (const Group& g : groups) {
        if (std::string(g.name) != "swamp" && std::string(g.name) != "water") continue;
        for (int f = 0; f < g.frames; f++)
            for (uint32_t t = 0; t < g.size / 32; t++) {
                const size_t a = g.addr + f * g.size + t * 32;
                if (a + 32 <= rom.size()) surface.insert(render::pattern_key(&rom[a]));
            }
    }
    static const std::set<std::string> want = {"l2/f00960_bg", "l4/f01200_bg", "l6/f01200_bg", "l12/f01200_bg", "l14/f00780_bg", "l14/f01200_bg",
                                               "l17/f01200_bg", "l8/f01200_bg", "l3/f01200_bg", "l9/f00840_spr", "l7/f01200_bg", "l11/f01200_bg",
                                               "l7/f00280_bg"};
    std::mutex mu;
    std::condition_variable cv;
    std::deque<Dump> queue;
    bool producing = true;
    std::atomic<int> redrawn{0};
    double enhance_s = 0;
    struct Kept {
        uint64_t h;
        Img in;
        std::shared_ptr<const Img> out;
    };
    constexpr size_t kRedrawsKept = 96;
    std::deque<Kept> kept_redraws;
    std::mutex kept_mu;
    int redraws_reused = 0;
    auto redraw = [&](const Img& im) -> std::shared_ptr<const Img> {
        uint64_t h = 1469598103934665603ull ^ (uint64_t(im.w) << 32 | uint32_t(im.h));
        for (uint8_t b : im.px) h = (h ^ b) * 1099511628211ull;
        {
            std::lock_guard<std::mutex> lk(kept_mu);
            for (const Kept& k : kept_redraws)
                if (k.h == h && k.in.w == im.w && k.in.h == im.h && k.in.px == im.px) return redraws_reused++, k.out;
        }
        auto out = std::make_shared<const Img>(enhance_bg(im));
        std::lock_guard<std::mutex> lk(kept_mu);
        kept_redraws.push_back({h, im, out});
        if (kept_redraws.size() > kRedrawsKept) kept_redraws.pop_front();
        return out;
    };
    auto consume = [&](Dump& d) {
        const uint64_t rank = pair_rank(d.dir);
        const bool in_pairs = rank < 1000 && !d.sprites;
        if (in_pairs) {
            const auto e0 = std::chrono::steady_clock::now();
            const std::shared_ptr<const Img> ep = redraw(d.img);
            const Img& e = *ep;
            const double es = std::chrono::duration<double>(std::chrono::steady_clock::now() - e0).count();
            if (!keep.empty()) {
                mkdirs(keep + "/redraw/" + d.dir);
                write_png_img(keep + "/redraw/" + d.dir + "/" + d.name + ".png", e, true);
            }
            std::lock_guard<std::mutex> lk(mu);
            enhance_s += es;
            for (size_t ti = 0; ti < d.tiles.size(); ti++) {
                const BgTile& t = d.tiles[ti];
                bg_keys.insert(t.kp);
                Px64 px;
                for (int y = 0; y < 8; y++)
                    for (int x = 0; x < 8; x++) {
                        const int sx = t.c * 8 + (t.hf ? 7 - x : x), sy = t.r * 8 + (t.vf ? 7 - y : y);
                        uint8_t p[4];
                        std::copy(e.at(sx, sy), e.at(sx, sy) + 4, p);
                        p[3] = p[3] == 1 ? 1 : 255;
                        px[size_t(y * 8 + x)] = pack_px(p);
                    }
                votes.add(t.kp, px, rank << 40 | uint64_t(d.frame) << 16 | ti);
            }
            redrawn++;
        }
    };
    std::vector<std::thread> redrawers;
    for (int t = 0; t < std::max(1, opt.threads); t++)
        redrawers.emplace_back([&] {
            for (;;) {
                Dump d;
                {
                    std::unique_lock<std::mutex> lk(mu);
                    cv.wait(lk, [&] { return !queue.empty() || !producing; });
                    if (queue.empty()) return;
                    d = std::move(queue.front());
                    queue.pop_front();
                }
                cv.notify_all();
                consume(d);
                prog.done += 1;
            }
        });
    auto take = [&](Dump& d) {
        const std::string id = d.dir + "/" + d.name;
        if (!keep.empty()) {
            mkdirs(keep + "/dump/" + d.dir);
            write_png_img(keep + "/dump/" + id + ".png", d.img, d.sprites);
            if (FILE* f = fopen((keep + "/dump/" + id + ".txt").c_str(), "w")) {
                if (!d.sprites) {
                    fprintf(f, "# cram ");
                    for (int i = 0; i < 32; i++) fprintf(f, "%02x", d.cram[i]);
                    fprintf(f, "\n# level %d\n# col row key_palette key_any hflip vflip priority\n", d.level);
                    for (const BgTile& t : d.tiles)
                        fprintf(f, "%d %d %016llx %016llx %d %d %d\n", t.c, t.r, (unsigned long long)t.kp, (unsigned long long)t.ka, t.hf, t.vf, t.pr);
                } else {
                    fprintf(f, "# x y key_palette key_any\n");
                    for (const SprTile& t : d.spr) fprintf(f, "%d %d %016llx %016llx\n", t.x, t.y, (unsigned long long)t.kp, (unsigned long long)t.ka);
                }
                fclose(f);
            }
        }
        if (want.count(id)) kept[id] = d.img;
        if (d.dir == "tablet" || d.dir == "items") kept_dumps[d.dir] = d;
        if (d.dir == "map14" && !d.sprites)
            for (const BgTile& t : d.tiles) {
                if (!hall14_key(t.kp) || hall_src.count(t.kp)) continue;
                Img im(8, 8);
                for (int y = 0; y < 8; y++)
                    for (int x = 0; x < 8; x++)
                        im.set(x, y, d.img.rgb(t.c * 8 + (t.hf ? 7 - x : x), t.r * 8 + (t.vf ? 7 - y : y)), 255);
                hall_src[t.kp] = im;
            }
        if (!d.sprites && d.dir == "shop") shop_dumps.push_back(d);
        if (!d.sprites && d.dir != "tablet" && d.dir != "items")
            for (const BgTile& t : d.tiles)
                if (door_ka(t.ka)) door_keys.insert(t.kp);
        if (!d.sprites && d.dir[0] == 'l') {
            const int lvl = atoi(d.dir.c_str() + 1);
            std::array<uint8_t, 32> c;
            std::copy(d.cram, d.cram + 32, c.begin());
            auto& v = stage_crams[lvl];
            if (std::find(v.begin(), v.end(), c) == v.end()) v.push_back(c);
            const uint64_t ord = pair_rank(d.dir) << 40 | uint64_t(d.frame) << 16;
            std::map<std::pair<int, int>, const BgTile*> grid;
            for (const BgTile& t : d.tiles) grid[{t.c, t.r}] = &t;
            for (size_t ti = 0; ti < d.tiles.size(); ti++) {
                const BgTile& t = d.tiles[ti];
                if (!surface.count(t.ka)) continue;
                auto it = grid.find({t.c, t.r + 1});
                if (it == grid.end()) continue;
                const BgTile& u = *it->second;
                if (surface.count(u.ka)) continue;
                auto bc = body_cand.find(u.ka);
                if (bc != body_cand.end() && bc->second.order <= (ord | ti)) continue;
                body_cand[u.ka] = {ord | ti, u.kp, tile_of(d.img, u.c, u.r, u.hf, u.vf)};
            }
            if (d.dir == "l10")
                for (size_t ti = 0; ti < d.tiles.size(); ti++) {
                    const BgTile& t = d.tiles[ti];
                    auto bc = bog_cand.find(t.ka);
                    if (bc != bog_cand.end() && bc->second.order <= (ord | ti)) continue;
                    const Img tl = tile_of(d.img, t.c, t.r, t.hf, t.vf);
                    std::set<uint32_t> cols;
                    for (int i = 0; i < 64; i++) cols.insert(tl.rgb(i % 8, i / 8));
                    static const std::set<uint32_t> ok = {0x00ff00, 0x00aa00, 0xaa5500, 0x550000, 0x0000ff};
                    bool sub = true;
                    for (uint32_t c : cols) sub &= ok.count(c) > 0;
                    if (!(sub && cols.count(0x00ff00) && cols.count(0x550000))) continue;
                    bog_cand[t.ka] = {ord | ti, t.kp, tl};
                }
        }
        if (!d.sprites && (d.dir[0] == 'l' || d.dir.compare(0, 3, "map") == 0)) {
            std::map<uint32_t, int> cnt;
            for (int y = 0; y < d.img.h; y++)
                for (int x = 0; x < d.img.w; x++) cnt[d.img.rgb(x, y)]++;
            uint32_t common = 0;
            int best = -1;
            for (auto& [c, k] : cnt)
                if (k > best) best = k, common = c;
            if (common == 0x0000ff)
                for (const BgTile& t : d.tiles) {
                    std::set<uint32_t> cols;
                    int white = 0, outline = 0;
                    for (int y = 0; y < 8; y++)
                        for (int x = 0; x < 8; x++) {
                            const uint32_t c = d.img.rgb(t.c * 8 + x, t.r * 8 + y);
                            cols.insert(c);
                            white += c == 0xffffff, outline += c == 0x00aaff;
                        }
                    if (!cols.count(0x0000ff) && outline > white) continue;
                    bool sub = true;
                    for (uint32_t c : cols) sub &= c == 0x0000ff || c == 0xffffff || c == 0x00aaff;
                    if (sub && !(cols.size() == 1 && cols.count(0x0000ff)) && (cols.count(0x00aaff) || (cols.size() == 1 && cols.count(0xffffff))))
                        cloud_cand.insert(t.kp), cloud_kp_ka[t.kp] = t.ka;
                }
        }
        if (d.sprites || pair_rank(d.dir) >= 1000) return;
        std::unique_lock<std::mutex> lk(mu);
        cv.wait(lk, [&] { return queue.size() < size_t(4 * std::max(1, opt.threads)); });
        queue.push_back(std::move(d));
        lk.unlock();
        cv.notify_all();
    };
    int done_frames = 0;
    bool cancelled = false;
    for (const Job& j : jobs) {
        prog.set_step("Running " + (j.dir[0] == 'l' ? "level " + j.dir.substr(1) : j.dir) + " of the game");
        log("running %s", j.dir.c_str());
        const bool ok = run_job(rom, j, take, [&](int f) {
            if (prog.cancel) return false;
            if ((f & 63) == 0) prog.done = done_frames + f + redrawn;
            return true;
        });
        if (!ok) {
            cancelled = true;
            break;
        }
        done_frames += j.frames;
    }
    {
        std::lock_guard<std::mutex> lk(mu);
        producing = false;
    }
    cv.notify_all();
    prog.set_step("Redrawing the last pictures");
    for (std::thread& t : redrawers) t.join();
    if (cancelled || prog.cancel) return *err = "cancelled", false;
    log("dumps and redraws done (%d redrawn, %d of them the same picture as one kept, %.1f s redrawing)", redrawn.load(), redraws_reused, enhance_s);
    prog.done = total + pic_work;

    prog.set_step("Painting the scenery");
    std::vector<Backdrop> backdrops;
    {
        DumpLookup look = [&](const std::string& dir, const std::string& name) -> const Img* {
            auto it = kept.find(dir + "/" + name);
            if (it != kept.end()) return &it->second;
            if (dir == "tablet") {
                auto t = kept_dumps.find("tablet");
                if (t != kept_dumps.end()) return &t->second.img;
            }
            return nullptr;
        };
        if (!make_backdrops(look, backdrops, err)) return false;
        if (!keep.empty()) {
            mkdirs(keep + "/backdrops");
            if (FILE* f = fopen((keep + "/backdrops/backdrops.txt").c_str(), "w")) {
                for (const Backdrop& b : backdrops) {
                    fprintf(f, "backdrop %02x %d %g %g %g %g %g %d %g %06x %06x %d %g\n", b.cram, b.level, b.tint[0], b.tint[1], b.tint[2], b.amount,
                            b.glow, b.fx, b.density, b.fx_a, b.fx_b, b.fill, b.field);
                    for (size_t i = 0; i < b.layers.size(); i++) {
                        const BLayer& l = b.layers[i];
                        char name[64];
                        snprintf(name, sizeof name, "b%02x_l%d_%zu.png", b.cram, b.level, i);
                        write_png_img(keep + "/backdrops/" + name, l.px, true);
                        fprintf(f, "layer %s %d %g %g %d %g %g\n", name, l.top, l.fx, l.fy, l.flags, l.dx, l.dy);
                    }
                }
                fclose(f);
            }
        }
    }
    log("scenery: %zu backdrops", backdrops.size());
    prog.done += 200;

    if (prog.cancel) return *err = "cancelled", false;
    prog.set_step("The water, slime and lava");
    std::map<uint64_t, Img> tiles;
    {
        static const uint32_t HOT[6] = {0x740000, 0xce0000, 0xff5700, 0xffac00, 0xffe657, 0xffffce};
        for (const Group& g : groups)
            for (int level : g.levels)
                for (const auto& cram : stage_crams[level])
                    for (int f = 0; f < g.frames; f++)
                        for (uint32_t t = 0; t < g.size / 32; t++) {
                            const size_t a = g.addr + f * g.size + t * 32;
                            if (a + 32 > rom.size()) continue;
                            const uint8_t* pat = &rom[a];
                            int idx[8][8];
                            indices(pat, idx);
                            std::vector<long> ins;
                            for (int y = 0; y < 8; y++)
                                for (int x = 0; x < 8; x++) ins.push_back(idx[y][x]);
                            std::vector<long> used = pyset_order(ins);
                            std::stable_sort(used.begin(), used.end(), [&](long a2, long b2) {
                                auto s = [&](long c) {
                                    const uint32_t v = sms_rgb(cram[size_t(c)]);
                                    return int(v >> 16) + int((v >> 8) & 255) + int(v & 255);
                                };
                                return s(a2) < s(b2);
                            });
                            Img img(8, 8);
                            const std::string name = g.name;
                            for (int y = 0; y < 8; y++)
                                for (int x = 0; x < 8; x++) {
                                    const int ci = idx[y][x];
                                    uint32_t c = remap[cram[size_t(ci)] & 63];
                                    if (name.compare(0, 4, "lava") == 0) {
                                        if (ci != 0) {
                                            const int rank = int(std::find(used.begin(), used.end(), ci) - used.begin());
                                            c = HOT[std::min(5, 1 + rank * 4 / std::max(1, int(used.size()) - 1))];
                                        }
                                    } else if (name == "swamp" && cram[size_t(ci)] == cram[0]) {
                                        img.set(x, y, 0, 0);
                                        continue;
                                    } else if (name == "swamp" && int(c >> 16) > int((c >> 8) & 255)) {
                                        const int sum = int(c >> 16) + int((c >> 8) & 255) + int(c & 255);
                                        c = sum < 200 ? 0x005700 : 0x349000;
                                    }
                                    img.set(x, y, md3(c >> 16, (c >> 8) & 255, c & 255), 255);
                                }
                            if (name == "swamp" || name == "water" || name == "boil") img = soften(img, false);
                            for (int half : {0, 16}) tiles[render::tile_key(pat, cram.data() + half)] = img;
                            tiles[render::pattern_key(pat)] = img;
                        }
        std::vector<std::pair<uint64_t, uint64_t>> border;
        for (auto& [ka, b] : body_cand) border.push_back({b.order, ka});
        std::sort(border.begin(), border.end());
        for (auto& [o, ka] : border) {
            const BodyCand& b = body_cand[ka];
            Img t = b.tile;
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) {
                    const uint32_t rgb = t.rgb(x, y);
                    const int cv = sms_of_rgb(rgb);
                    const uint32_t c = cv >= 0 ? remap[cv] : rgb;
                    t.set(x, y, md3(c >> 16, (c >> 8) & 255, c & 255), 255);
                }
            const Img s = soften(t, true);
            tiles[ka] = s;
            tiles[b.kp] = s;
        }
        static const uint32_t BOG[9] = {0x003400, 0x343400, 0x345700, 0x577400, 0x579000, 0x74ac00, 0x90ce34, 0xacff57, 0xceff90};
        std::vector<std::pair<uint64_t, uint64_t>> gorder;
        for (auto& [ka, b] : bog_cand) gorder.push_back({b.order, ka});
        std::sort(gorder.begin(), gorder.end());
        for (auto& [o, ka] : gorder) {
            const BogCand& b = bog_cand[ka];
            const Img& t = b.tile;
            bool sky[8][8];
            double val[8][8] = {};
            bool any_sky = false;
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) {
                    const uint32_t c = t.rgb(x, y);
                    sky[y][x] = c == 0x0000ff;
                    any_sky |= sky[y][x];
                    if (!sky[y][x]) val[y][x] = c == 0x00ff00 ? 1.0 : c == 0x00aa00 ? 0.7 : c == 0xaa5500 ? 0.4 : 0.1;
                }
            const bool body = !any_sky;
            Img out(8, 8);
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) {
                    if (sky[y][x]) continue;
                    double acc = 0.0;
                    int k = 0;
                    for (int dy = -1; dy <= 1; dy++)
                        for (int dx = -1; dx <= 1; dx++) {
                            int yy = y + dy;
                            const int xx = ((x + dx) % 8 + 8) % 8;
                            if (body) yy = ((yy % 8) + 8) % 8;
                            else if (!(yy >= 0 && yy < 8) || sky[yy][xx]) continue;
                            acc += val[yy][xx];
                            k++;
                        }
                    const double v = 0.5 * val[y][x] + 0.5 * acc / k;
                    int i = 1 + int(pyround(v * 5));
                    if (!body) {
                        int depth = 0;
                        for (int yy = 0; yy < y; yy++) depth += !sky[yy][x];
                        i += depth == 0 ? 2 : depth < 3 ? 1 : 0;
                    }
                    const uint32_t c = BOG[std::min(8, i)];
                    out.set(x, y, md3(c >> 16, (c >> 8) & 255, c & 255), 255);
                }
            tiles[ka] = out;
            tiles[b.kp] = out;
        }
        log("liquids: %zu tiles so far (%zu bodies, %zu bog)", tiles.size(), body_cand.size(), bog_cand.size());
        std::set<uint64_t> ck;
        for (uint64_t kp : cloud_cand)
            if (!tiles.count(kp)) ck.insert(kp), ck.insert(cloud_kp_ka[kp]);
        Img cl(8, 8);
        for (int i = 0; i < 64; i++) cl.set(i % 8, i / 8, 0, 1);
        for (uint64_t k : ck) tiles[k] = cl;
        log("clouds: %zu tiles", ck.size());
        auto it = kept_dumps.find("items");
        if (it == kept_dumps.end()) return *err = "the pause map wasn't dumped", false;
        const Dump& d = it->second;
        std::map<uint32_t, int> sms;
        for (int i = 0; i < 32; i++) sms[sms_rgb(d.cram[i] & 63)] = d.cram[i] & 63;
        const int y0 = 18 * 8, h = d.img.h - y0, w = d.img.w;
        std::vector<Lv> Lp(size_t(h) * w);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                auto s = sms.find(d.img.rgb(x, y0 + y));
                if (s == sms.end()) return *err = "items: a colour that isn't in the map's palette", false;
                const uint32_t c = remap[s->second];
                Lp[size_t(y) * w + x] = Lv{dac_level(int(c >> 16)), dac_level(int(c >> 8) & 255), dac_level(int(c) & 255)};
            }
        Mask solid(Lp.size()), keepm(Lp.size(), 0);
        for (size_t i = 0; i < Lp.size(); i++) solid[i] = std::max({Lp[i].r, Lp[i].g, Lp[i].b}) > 1;
        {
            Grid lab(Lp.size(), -1);
            int n = 0;
            std::vector<std::pair<int, int>> st, comp;
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    if (!solid[size_t(y) * w + x] || lab[size_t(y) * w + x] >= 0) continue;
                    st.assign(1, {y, x});
                    comp.clear();
                    lab[size_t(y) * w + x] = n;
                    while (!st.empty()) {
                        auto [cy, cx] = st.back();
                        st.pop_back();
                        comp.push_back({cy, cx});
                        for (int dy = -1; dy <= 1; dy++)
                            for (int dx = -1; dx <= 1; dx++) {
                                const int yy = cy + dy, xx = cx + dx;
                                if (yy >= 0 && yy < h && xx >= 0 && xx < w && solid[size_t(yy) * w + xx] && lab[size_t(yy) * w + xx] < 0) {
                                    lab[size_t(yy) * w + xx] = n;
                                    st.push_back({yy, xx});
                                }
                            }
                    }
                    std::set<Lv> cs;
                    for (auto [cy, cx] : comp) cs.insert(Lp[size_t(cy) * w + cx]);
                    if (cs.size() >= 2)
                        for (auto [cy, cx] : comp) keepm[size_t(cy) * w + cx] = 1;
                    n++;
                }
        }
        const std::vector<Lv> S = items_shade(Lp, h, w);
        std::set<uint64_t> made;
        for (const BgTile& t : d.tiles) {
            if (t.r < 18 || made.count(t.kp)) continue;
            const int ys = (t.r - 18) * 8, xs = t.c * 8;
            if (ys + 8 > h) continue;
            bool anyk = false, same = true;
            Lv tt[8][8];
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) {
                    const size_t i = size_t(ys + y) * w + xs + x;
                    anyk |= keepm[i] != 0;
                    tt[y][x] = keepm[i] ? S[i] : Lp[i];
                    same &= tt[y][x] == Lp[i];
                }
            if (!anyk || same) continue;
            Img im(8, 8);
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) {
                    const Lv v = tt[t.vf ? 7 - y : y][t.hf ? 7 - x : x];
                    im.set(x, y, lv_rgb(v), 255);
                }
            tiles[t.kp] = im;
            made.insert(t.kp);
        }
        log("items: %zu inventory tiles", made.size());
    }
    {
        static const char* kBrick[8] = {"SHHHHHHHHhHHHhDm", "HLLLLLLLLFLLLFsm", "HLFFFDDFFFFLFDsm", "hLFFFFFFFFFFFDsm",
                                        "hFFLFFFFFDDFFDsm", "hFDDDDDDDDDDDDdm", "Dsssssssssssssdm", "mmmmmmmmmmmmmmmm"};
        static const char kParts[] = "SHhLFDsdm";
        struct Room {
            uint64_t left, right;
            uint8_t lv[9][3];
        };
        static const Room kRooms[2] = {
            {0x5b17be4863edc551ull, 0xeb7b3f6d2c295bc2ull,
             {{7, 7, 7}, {5, 7, 7}, {3, 6, 7}, {2, 6, 7}, {0, 5, 7}, {0, 4, 6}, {0, 3, 6}, {0, 2, 5}, {0, 0, 1}}},
            {0x49268b9da6f3f863ull, 0x6e7a2aff2467e041ull,
             {{7, 7, 5}, {7, 7, 2}, {7, 6, 1}, {7, 6, 0}, {7, 5, 0}, {6, 4, 0}, {5, 3, 0}, {4, 2, 0}, {1, 0, 0}}},
        };
        static const int kDac[8] = {0, 52, 87, 116, 144, 172, 206, 255};
        for (const Room& r : kRooms)
            for (int half = 0; half < 2; half++) {
                Img im(8, 8);
                for (int y = 0; y < 8; y++)
                    for (int x = 0; x < 8; x++) {
                        const int k = int(strchr(kParts, kBrick[y][half * 8 + x]) - kParts);
                        const uint8_t* v = r.lv[k];
                        im.set(x, y, uint32_t(kDac[v[0]]) << 16 | uint32_t(kDac[v[1]]) << 8 | uint32_t(kDac[v[2]]), 255);
                    }
                tiles[half ? r.right : r.left] = im;
            }
        log("bricks17: %d tiles", 4);
    }
    if (!getenv("AK_HALL14_OLD")) {
        for (auto& [k, src] : hall_src) tiles[k] = hall14_tile(k, src);
        log("hall14: %zu tiles", hall_src.size());
    }
    if (!keep.empty()) {
        mkdirs(keep + "/liquids/tiles");
        for (auto& [k, im] : tiles) write_png_img(keep + "/liquids/tiles/" + hex16(k) + ".png", im, true);
    }
    Img tablet;
    std::vector<uint64_t> tablet_keys;
    {
        auto it = kept_dumps.find("tablet");
        if (it == kept_dumps.end()) return *err = "the Hirotta Stone's close-up wasn't dumped", false;
        if (!make_tablet(it->second, remap, tablet, tablet_keys, err)) return false;
        if (!keep.empty()) {
            mkdirs(keep + "/tablet");
            write_png_img(keep + "/tablet/tablet.png", tablet, false);
            if (FILE* f = fopen((keep + "/tablet/keys.txt").c_str(), "w")) {
                for (size_t i = 0; i < tablet_keys.size(); i++) fprintf(f, "%s%s", i ? "," : "", hex16(tablet_keys[i]).c_str());
                fprintf(f, "\n");
                fclose(f);
            }
        }
    }
    prog.done += 100;

    if (prog.cancel) return *err = "cancelled", false;
    prog.set_step("Writing the pack");
    {
        auto rim = [](uint32_t p) {
            if ((p >> 24) < 128) return false;
            const int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
            return (r >= 200 && g >= 100 && b <= 120) || (r >= 200 && g >= 200 && b >= 140);
        };
        auto goldp = [](uint32_t p) {
            const int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
            return (p >> 24) >= 128 && r >= 200 && g >= 170 && b <= 60;
        };
        int n = 0;
        for (uint64_t key : bg_keys) {
            if (tiles.count(key)) continue;
            auto vit = votes.by_key.find(key);
            if (vit == votes.by_key.end()) continue;
            std::vector<Variant> v = vit->second;
            std::sort(v.begin(), v.end(), [](const Variant& a, const Variant& b) { return a.first < b.first; });
            std::vector<Variant> nw;
            for (const Variant& x : v) {
                Px64 q = x.px;
                int golds = 0;
                for (uint32_t p : x.px) golds += goldp(p);
                if (golds >= 8) {
                    const int cs[4][2] = {{0, 0}, {7, 0}, {0, 7}, {7, 7}};
                    for (auto& c : cs) {
                        bool row = true, col = true;
                        for (int k = 0; k < 8; k++) row &= rim(x.px[size_t(c[1] * 8 + k)]), col &= rim(x.px[size_t(k * 8 + c[0])]);
                        if (row && col) q[size_t(c[1] * 8 + c[0])] = 0x01000000u, n++;
                    }
                }
                bool found = false;
                for (Variant& y : nw)
                    if (y.px == q) y.count += x.count, found = true;
                if (!found) nw.push_back({q, x.first, x.count});
            }
            vit->second = nw;
        }
        log("%d box corners rounded", n);
    }
    std::map<uint64_t, Px64> chosen;
    int conflicts = 0;
    for (auto& [key, v] : votes.by_key) {
        if (v.size() > 1) conflicts++;
        const Variant* best = nullptr;
        for (const Variant& x : v)
            if (!best || x.count > best->count || (x.count == best->count && x.first < best->first)) best = &x;
        chosen[key] = best->px;
    }
    for (auto& [k, im] : tiles) {
        Px64 px;
        for (int i = 0; i < 64; i++) px[size_t(i)] = pack_px(im.at(i % 8, i / 8));
        if (!chosen.count(k)) conflicts += 0;
        chosen[k] = px;
    }
    log("curtains: %d tiles", curtains(chosen, shop_dumps, door_keys));
    {
        int ne = 0;
        for (const MapEdit& e : kMapEdits) {
            auto kt = chosen.find(e.key), ft = chosen.find(e.from);
            if (kt == chosen.end() || ft == chosen.end()) continue;
            kt->second[size_t(e.y * 8 + e.x)] = ft->second[size_t(e.fy * 8 + e.fx)];
            ne++;
        }
        log("edits: %d of %d pixels", ne, int(sizeof(kMapEdits) / sizeof(kMapEdits[0])));
    }
    std::map<uint64_t, int> mat_keys;
    for (uint64_t k : tablet_keys) mat_keys[k] = 0;
    for (auto& [k, m] : mat_keys) chosen.erase(k);
    std::vector<uint8_t> buf;
    auto u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; i++) buf.push_back(uint8_t(v >> (8 * i)));
    };
    auto u64 = [&](uint64_t v) {
        for (int i = 0; i < 8; i++) buf.push_back(uint8_t(v >> (8 * i)));
    };
    auto f32 = [&](double v) {
        const float f = float(v);
        uint32_t b;
        memcpy(&b, &f, 4);
        u32(b);
    };
    buf.insert(buf.end(), {'A', 'K', 'P', '3'});
    u32(uint32_t(chosen.size() + mat_keys.size()));
    u32(1);
    u32(1);
    u32(1);
    for (int c = 0; c < 64; c++) u32(remap[c]);
    u32(uint32_t(tablet.w)), u32(uint32_t(tablet.h)), u32(32u | 0x80000000u);
    for (int y = 0; y < tablet.h; y++)
        for (int x = 0; x < tablet.w; x++) u32(0xff000000u | tablet.rgb(x, y));
    for (auto& [k, m] : mat_keys) u64(k), u32(1), u32(uint32_t(m));
    for (auto& [k, px] : chosen) {
        u64(k), u32(0), u32(1);
        for (uint32_t p : px) u32(p);
    }
    u32(uint32_t(backdrops.size()) | 0xe0000000u);
    auto g6 = [](double v) {
        char b[64];
        snprintf(b, sizeof b, "%g", v);
        return strtod(b, nullptr);
    };
    for (const Backdrop& b : backdrops) {
        u32(uint32_t(b.cram & 63) | uint32_t(b.level) << 8 | uint32_t(b.fill) << 16), u32(uint32_t(b.layers.size()));
        f32(g6(b.tint[0])), f32(g6(b.tint[1])), f32(g6(b.tint[2])), f32(g6(b.amount)), f32(g6(b.glow));
        u32(uint32_t(b.fx)), f32(g6(b.density)), u32(b.fx_a), u32(b.fx_b);
        f32(g6(b.field));
        for (const BLayer& l : b.layers) {
            u32(uint32_t(l.px.w)), u32(uint32_t(l.px.h)), u32(uint32_t(l.top)), f32(g6(l.fx)), f32(g6(l.fy)), u32(uint32_t(l.flags)), f32(g6(l.dx)),
                f32(g6(l.dy));
            for (int y = 0; y < l.px.h; y++)
                for (int x = 0; x < l.px.w; x++) {
                    const uint8_t* p = l.px.at(x, y);
                    u32(p[3] >= 128 ? (uint32_t(p[3]) << 24 | uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2]) : 0u);
                }
        }
    }
    const std::string tmp = out_path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return *err = "can't write " + tmp, false;
    bool wrote = fwrite(buf.data(), 1, buf.size(), f) == buf.size();
    wrote = fflush(f) == 0 && wrote;
#ifdef _WIN32
    _commit(_fileno(f));
    wrote = fclose(f) == 0 && wrote;
    if (wrote) remove(out_path.c_str());
#else
#ifndef __EMSCRIPTEN__
    fsync(fileno(f));
#endif
    wrote = fclose(f) == 0 && wrote;
#endif
    if (!wrote || rename(tmp.c_str(), out_path.c_str()) != 0) {
        remove(tmp.c_str());
        return *err = "can't write " + out_path, false;
    }
    log("%s: %zu tiles, 1 materials, %zu backdrops, a palette; %d tiles redrawn differently in different places", out_path.c_str(),
        chosen.size(), backdrops.size(), conflicts);
    prog.done = prog.total.load();
    return true;
}

}
