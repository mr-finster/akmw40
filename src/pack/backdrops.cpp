#include "backdrops.h"
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstddef>
#include <map>
#include <set>
#include "pyrand.h"

namespace packgen {

namespace {

const int LAND = 8, HEAT = 16, SHADE = 32, NOTINT = 64, SCREEN = 256, FARWATER = 512;
const int SKY = 0x30, LAKE = 0x38, CAVE = 0x01, FOREST = 0x04, HALL = 0x25, NIGHT = 0x20;
const int HALLS17 = 33, TABLET = 32;
const double PARALLAX = 2.5;

struct C3 {
    double r = 0, g = 0, b = 0;
    double operator[](int i) const { return i == 0 ? r : i == 1 ? g : b; }
};
using Col = C3;

Lv levels_of(C3 c) {
    auto lv = [](double v) {
        int best = 0;
        double bd = std::fabs(DAC[0] - v);
        for (int i = 1; i < 8; i++) {
            const double d = std::fabs(DAC[i] - v);
            if (d < bd) bd = d, best = i;
        }
        return best;
    };
    return {lv(c.r), lv(c.g), lv(c.b)};
}
uint32_t md(C3 c) { return rgb3(snap(c.r), snap(c.g), snap(c.b)); }
C3 rgbc(uint32_t c) { return {double(c >> 16), double((c >> 8) & 255), double(c & 255)}; }
C3 mixc(C3 a, C3 b, double t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
uint32_t lvrgb(Lv m) { return lv_rgb(m); }

bool alpha_any(const Img& a) {
    for (size_t i = 3; i < a.px.size(); i += 4)
        if (a.px[i]) return true;
    return false;
}
Img trim(const Img& a) {
    int x0 = a.w, y0 = a.h, x1 = -1, y1 = -1;
    for (int y = 0; y < a.h; y++)
        for (int x = 0; x < a.w; x++)
            if (a.at(x, y)[3] > 0) x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    if (x1 < 0) return a;
    return a.crop(x0, y0, x1 + 1, y1 + 1);
}
Img cut(const Img& im, int x0, int y0, int x1, int y1, const uint32_t* far = nullptr) {
    uint32_t f;
    if (far) {
        f = *far;
    } else {
        std::map<uint32_t, int> n;
        for (int y = 0; y < im.h; y++)
            for (int x = 0; x < im.w; x++) n[im.rgb(x, y)]++;
        int best = -1;
        f = 0;
        for (auto& [c, k] : n)
            if (k > best) best = k, f = c;
    }
    Img a = im.crop(x0, y0, x1, y1);
    for (int y = 0; y < a.h; y++)
        for (int x = 0; x < a.w; x++)
            if (a.rgb(x, y) == f) std::fill(a.at(x, y), a.at(x, y) + 4, 0);
    return a;
}
Img tint(const Img& a, C3 toward, double t) {
    Img out = a;
    for (int y = 0; y < a.h; y++)
        for (int x = 0; x < a.w; x++) {
            uint8_t* p = out.at(x, y);
            if (p[3] == 0) continue;
            p[0] = uint8_t(snap(double(p[0]) * (1 - t) + toward.r * t));
            p[1] = uint8_t(snap(double(p[1]) * (1 - t) + toward.g * t));
            p[2] = uint8_t(snap(double(p[2]) * (1 - t) + toward.b * t));
        }
    return out;
}
Mask despeckle(const Mask& m0, int h, int w, int smallest = 4) {
    Mask m = m0, seen(m0.size(), 0);
    std::vector<std::pair<int, int>> part, st;
    for (int y0 = 0; y0 < h; y0++)
        for (int x0 = 0; x0 < w; x0++) {
            if (!m[size_t(y0) * w + x0] || seen[size_t(y0) * w + x0]) continue;
            part.clear();
            st.assign(1, {y0, x0});
            seen[size_t(y0) * w + x0] = 1;
            while (!st.empty()) {
                auto [y, x] = st.back();
                st.pop_back();
                part.push_back({y, x});
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        const int ny = y + dy, nx = x + dx;
                        if (ny >= 0 && ny < h && nx >= 0 && nx < w && m[size_t(ny) * w + nx] && !seen[size_t(ny) * w + nx]) {
                            seen[size_t(ny) * w + nx] = 1;
                            st.push_back({ny, nx});
                        }
                    }
            }
            if (int(part.size()) < smallest)
                for (auto [y, x] : part) m[size_t(y) * w + x] = 0;
        }
    return m;
}
Img silhouette(const Img& piece0, C3 colour, bool halve = true, double t = 0.62) {
    const Img piece = trim(piece0);
    Img src;
    if (halve) {
        const int h = piece.h / 2, w = piece.w / 2;
        src = Img(w, h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                std::vector<std::array<long, 4>> solid;
                for (int k = 0; k < 4; k++) {
                    const uint8_t* p = piece.at(2 * x + (k & 1), 2 * y + (k >> 1));
                    if (p[3] > 0) solid.push_back({p[0], p[1], p[2], p[3]});
                }
                if (solid.size() < 2) continue;
                std::vector<uint64_t> hs;
                for (auto& c : solid) hs.push_back(pyhash_tuple(c.data(), 4));
                const std::vector<size_t> order = pyset_order_of(hs, [&](size_t a, size_t b) { return solid[a] == solid[b]; });
                size_t best = order[0];
                auto key = [&](size_t i) {
                    int cnt = 0;
                    for (auto& c : solid) cnt += c == solid[i];
                    return std::make_pair(cnt, -(solid[i][0] * 3 + solid[i][1] * 6 + solid[i][2]));
                };
                for (size_t i : order)
                    if (key(i) > key(best)) best = i;
                uint8_t* q = src.at(x, y);
                for (int k = 0; k < 4; k++) q[k] = uint8_t(solid[best][size_t(k)]);
            }
    } else {
        src = piece;
    }
    const int h = src.h, w = src.w;
    Mask m0(size_t(h) * w);
    for (int i = 0; i < h * w; i++) m0[size_t(i)] = src.px[size_t(i) * 4 + 3] > 0;
    Mask m = despeckle(m0, h, w);
    for (int x = 0; x < w; x++) {
        std::vector<int> ys;
        for (int y = 0; y < h; y++)
            if (m[size_t(y) * w + x]) ys.push_back(y);
        for (size_t i = 0; i + 1 < ys.size(); i++) {
            const int a = ys[i], b = ys[i + 1];
            if (1 < b - a && b - a <= 4)
                for (int y = a + 1; y < b; y++) {
                    m[size_t(y) * w + x] = 1;
                    std::copy(src.at(x, a), src.at(x, a) + 4, src.at(x, y));
                }
        }
    }
    {
        Grid lab(m.size(), -1);
        std::vector<int> sizes;
        std::vector<std::pair<int, int>> st;
        for (int y0 = 0; y0 < h; y0++)
            for (int x0 = 0; x0 < w; x0++) {
                if (!m[size_t(y0) * w + x0] || lab[size_t(y0) * w + x0] >= 0) continue;
                const int k = int(sizes.size());
                st.assign(1, {y0, x0});
                lab[size_t(y0) * w + x0] = k;
                int n = 0;
                while (!st.empty()) {
                    auto [y, x] = st.back();
                    st.pop_back();
                    n++;
                    const int q[4][2] = {{y + 1, x}, {y - 1, x}, {y, x + 1}, {y, x - 1}};
                    for (auto& p : q)
                        if (p[0] >= 0 && p[0] < h && p[1] >= 0 && p[1] < w && m[size_t(p[0]) * w + p[1]] && lab[size_t(p[0]) * w + p[1]] < 0) {
                            lab[size_t(p[0]) * w + p[1]] = k;
                            st.push_back({p[0], p[1]});
                        }
                }
                sizes.push_back(n);
            }
        if (!sizes.empty()) {
            int big = 0;
            for (int i = 1; i < int(sizes.size()); i++)
                if (sizes[size_t(i)] > sizes[size_t(big)]) big = i;
            for (size_t i = 0; i < m.size(); i++) m[i] = lab[i] == big;
        }
    }
    bool anym = false;
    for (uint8_t v : m) anym |= v;
    if (anym) {
        std::map<uint32_t, int> cnt;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const uint8_t* p = src.at(x, y);
                if (m[size_t(y) * w + x] && p[0] * 3 + p[1] * 6 + p[2] >= 400) cnt[src.rgb(x, y)]++;
            }
        if (!cnt.empty()) {
            uint32_t common = 0;
            int best = -1;
            for (auto& [c, k] : cnt)
                if (k > best) best = k, common = c;
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    const uint8_t* p = src.at(x, y);
                    if (m[size_t(y) * w + x] && p[0] * 3 + p[1] * 6 + p[2] < 400) src.set_rgb(x, y, common);
                }
        }
    }
    Img out = tint(src, colour, t);
    for (int i = 0; i < h * w; i++)
        if (!m[size_t(i)]) std::fill(&out.px[size_t(i) * 4], &out.px[size_t(i) * 4] + 4, 0);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (!m[size_t(y) * w + x]) continue;
            if (!m[size_t(y) * w + ((x - 1 + w) % w)] && !m[size_t(y) * w + ((x + 1) % w)] && x + 1 < w)
                std::copy(out.at(x, y), out.at(x, y) + 4, out.at(x + 1, y));
        }
    return out;
}
std::vector<Lv> staircase(Lv a, Lv b) {
    int d[3] = {b.r - a.r, b.g - a.g, b.b - a.b};
    int n = std::abs(d[0]) + std::abs(d[1]) + std::abs(d[2]);
    std::vector<Lv> out = {a};
    int done[3] = {0, 0, 0};
    for (int s = 0; s < n; s++) {
        int best = 0;
        bool have = false;
        double lag = 0;
        for (int i = 0; i < 3; i++) {
            if (done[i] == std::abs(d[i])) continue;
            const double behind = (done[i] + 0.5) / std::abs(d[i]);
            if (!have || behind < lag) best = i, lag = behind, have = true;
        }
        done[best]++;
        a[best] += d[best] > 0 ? 1 : -1;
        out.push_back(a);
    }
    return out;
}
const double B2[2][2] = {{0.125, 0.625}, {0.875, 0.375}};
struct Pt {
    int row;
    C3 c;
};
Img bands(const std::vector<Pt>& points, int height, int width = 8) {
    std::vector<std::pair<Lv, double>> keys;
    for (size_t i = 0; i + 1 < points.size(); i++) {
        const int y0 = std::max(0, points[i].row), y1 = std::min(height, points[i + 1].row);
        std::vector<Lv> steps = staircase(levels_of(points[i].c), levels_of(points[i + 1].c));
        if (!keys.empty() && steps[0] == keys.back().first) steps.erase(steps.begin());
        if (steps.empty()) continue;
        const int span = std::max(1, y1 - y0);
        for (size_t k = 0; k < steps.size(); k++) keys.push_back({steps[k], y0 + double(span) * double(k) / double(steps.size())});
    }
    if (keys.empty()) keys.push_back({levels_of(points[0].c), 0});
    Img out(width, height);
    for (int y = 0; y < height; y++) {
        int i = 0;
        for (int j = 0; j < int(keys.size()); j++)
            if (keys[size_t(j)].second <= y || j == 0) i = j;
        for (int x = 0; x < width; x++) out.set(x, y, lvrgb(keys[size_t(i)].first), 255);
        for (size_t j = 1; j < keys.size(); j++) {
            const double e = keys[j].second;
            if (e - 1 <= y && y < e + 1 && e > keys[j - 1].second + 2) {
                const uint32_t ca = lvrgb(keys[j - 1].first), cb = lvrgb(keys[j].first);
                for (int x = 0; x < width; x++) out.set_rgb(x, y, 0.5 > B2[y % 2][x % 2] ? cb : ca);
            }
        }
    }
    return out;
}
Img sky_bands(const std::vector<Pt>& points, int height = 224, int width = 8, double h0 = 4.0, double r = 1.25, int hidden = 0) {
    std::vector<Lv> cols;
    for (size_t i = 0; i + 1 < points.size(); i++) {
        std::vector<Lv> st = staircase(levels_of(points[i].c), levels_of(points[i + 1].c));
        if (!cols.empty() && !st.empty() && st[0] == cols.back()) st.erase(st.begin());
        cols.insert(cols.end(), st.begin(), st.end());
    }
    if (cols.empty()) cols.push_back(levels_of(points[0].c));
    int horizon = height;
    {
        int mn = 1 << 30;
        for (const Pt& p : points)
            if (levels_of(p.c) == cols.back()) mn = std::min(mn, p.row);
        horizon = std::min(height, mn);
    }
    std::vector<int> rows(size_t(height), -1);
    int y = horizon;
    for (int y2 = horizon; y2 < height; y2++) rows[size_t(y2)] = int(cols.size()) - 1;
    double hb = h0;
    struct Edge {
        int y;
        Lv above, below;
        int n;
    };
    std::vector<Edge> edges;
    for (int i = int(cols.size()) - 1; i > 0; i--) {
        const int n = std::max(2, int(pyround(hb)));
        for (int k = 0; k < n; k++) {
            y--;
            if (y >= 0) rows[size_t(y)] = i;
        }
        edges.push_back({y, cols[size_t(i - 1)], cols[size_t(i)], n});
        hb *= r;
    }
    for (int y2 = 0; y2 < std::max(0, y); y2++) rows[size_t(y2)] = 0;
    static const bool top_old = getenv("AK_SKY_TOP_OLD") != nullptr;
    if (hidden > 0 && !top_old) {
        Edge* e = nullptr;
        for (Edge& g : edges)
            if (g.y > 0 && g.y < height) e = &g;
        if (e && e->y - hidden <= 20) {
            const int below = rows[size_t(e->y)];
            for (int y2 = 0; y2 < e->y; y2++) rows[size_t(y2)] = below;
            e->n = 0;
        }
    }
    Img out(width, height);
    for (int y2 = 0; y2 < height; y2++) {
        const Lv c = rows[size_t(y2)] >= 0 ? cols[size_t(rows[size_t(y2)])] : cols[0];
        for (int x = 0; x < width; x++) out.set(x, y2, lvrgb(c), 255);
    }
    for (const Edge& e : edges) {
        if (e.n < 5 || e.y <= 0) continue;
        const uint32_t ca = lvrgb(e.above), cb = lvrgb(e.below);
        for (int yy : {e.y - 1, e.y})
            if (yy >= 0 && yy < height)
                for (int x = 0; x < width; x++) out.set_rgb(x, yy, 0.5 > B2[yy % 2][x % 2] ? cb : ca);
    }
    return out;
}
Img tall(const Img& piece0, int height) {
    const Img piece = trim(piece0);
    const int h = piece.h;
    if (h >= height) return piece;
    const int mid = h / 2;
    Img out(piece.w, height);
    for (int y = 0; y < height; y++) {
        const int sy = y < mid ? y : y < mid + (height - h) ? mid : y - (height - h);
        std::copy(piece.at(0, sy), piece.at(0, sy) + size_t(piece.w) * 4, out.at(0, y));
    }
    return out;
}
Img strip(const std::vector<Img>& pieces, int width, int height, uint64_t seed, int g0 = 0, int g1 = 24, double sink = 0.0) {
    static const bool seam_old = getenv("AK_STRIP_SEAM_OLD") != nullptr;
    NpRng rng(seed);
    Img out(width, height);
    int x = 0, end = 0;
    while (x < width) {
        const Img& p = pieces[size_t(rng.integers(0, int64_t(pieces.size())))];
        const int h = p.h, w = p.w;
        const int d = sink != 0.0 ? int(rng.integers(0, int(h * sink) + 1)) : 0;
        const int qh = d ? h - d : h;
        if (!seam_old && g0 > 0 && x > 0 && x + w + g0 > width) {
            if (width - end - w < 2 * g0) break;
            x = width - g0 - w;
        }
        end = x + w;
        for (int dx = 0; dx < w; dx++)
            for (int y = 0; y < qh; y++) {
                const uint8_t* c = p.at(dx, y);
                if (c[3] > 0) std::copy(c, c + 4, out.at((x + dx) % width, height - qh + y));
            }
        x += w + int(rng.integers(g0, g1 + 1));
    }
    return out;
}
Img ground(int width, int k, C3 colour, int depth = 56) {
    const Lv top = levels_of(colour), bottom = levels_of(mixc(colour, {0, 0, 0}, 0.18));
    const std::vector<Lv> cols = staircase(top, bottom);
    depth = std::max(k, depth);
    Img g(width, depth);
    int y = 0;
    double h = 1.0;
    for (size_t i = 0; i < cols.size(); i++) {
        const int n = i + 1 < cols.size() ? std::max(1, int(pyround(h))) : depth;
        for (int yy = y; yy < std::min(depth, y + n); yy++)
            for (int x = 0; x < width; x++) g.set(x, yy, lvrgb(cols[i]), 255);
        y += n;
        h *= 1.45;
        if (y >= depth) break;
    }
    for (int yy = y; yy < depth; yy++)
        for (int x = 0; x < width; x++) g.set(x, yy, lvrgb(cols.back()), 255);
    return g;
}
Img water(int height, int width, C3 top, C3 deep) { return bands({{0, top}, {height, deep}}, height, width); }
Img vcat(const Img& a, const Img& b) {
    Img o(a.w, a.h + b.h);
    std::copy(a.px.begin(), a.px.end(), o.px.begin());
    std::copy(b.px.begin(), b.px.end(), o.px.begin() + ptrdiff_t(a.px.size()));
    return o;
}
Img specks(int width, int height, uint64_t seed, int n, const std::vector<C3>& colours) {
    NpRng rng(seed);
    Img out(width, height);
    for (int i = 0; i < n; i++) {
        const int x = int(rng.integers(0, width)), y = int(rng.integers(0, height));
        out.set(x, y, md(colours[size_t(rng.integers(0, int64_t(colours.size())))]), 255);
    }
    return out;
}
Img clean(const Img& px) {
    const int h = px.h, w = px.w;
    Mask m(size_t(h) * w);
    int on = 0;
    for (int i = 0; i < h * w; i++) m[size_t(i)] = px.px[size_t(i) * 4 + 3] > 0, on += m[size_t(i)];
    if (on == h * w || on == 0) return px;
    Mask lone(m.size(), 0);
    int nl = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (!m[size_t(y) * w + x]) continue;
            int n = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    if (!dy && !dx) continue;
                    const int yy = y + dy, xx = x + dx;
                    if (yy >= 0 && yy < h && xx >= 0 && xx < w) n += m[size_t(yy) * w + xx];
                }
            if (n == 0) lone[size_t(y) * w + x] = 1, nl++;
        }
    if (nl > 0.5 * on) return px;
    Img out = px;
    for (int i = 0; i < h * w; i++)
        if (lone[size_t(i)]) std::fill(&out.px[size_t(i) * 4], &out.px[size_t(i) * 4] + 4, 0);
    for (int i = 0; i < h * w; i++) m[size_t(i)] = out.px[size_t(i) * 4 + 3] > 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (!m[size_t(y) * w + x]) continue;
            if (!m[size_t(y) * w + (x - 1 + w) % w] && !m[size_t(y) * w + (x + 1) % w])
                std::copy(out.at(x, y), out.at(x, y) + 4, out.at((x + 1) % w, y));
        }
    return out;
}
Img crescent(int width = 320, int height = 64, int cx = 150, int cy = 30, int r = 11) {
    Img out(width, height);
    const uint32_t body = md({255, 255, 172}), edge = md({206, 206, 116}), rim = md({255, 255, 230});
    const int ox = cx + 5, oy = cy - 3, ro = r - 1;
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            const double d = std::pow(double((x - cx) * (x - cx) + (y - cy) * (y - cy)), 0.5);
            const double dd = std::pow(double((x - ox) * (x - ox) + (y - oy) * (y - oy)), 0.5);
            if (d > r + 0.3 || dd < ro) continue;
            uint32_t c = body;
            if (dd < ro + 1.5) c = edge;
            else if (d > r - 1.2 && x < cx) c = rim;
            out.set(x, y, c, 255);
        }
    if (cx - 3 >= 0 && cx - 3 < width && cy - 11 >= 0 && cy - 11 < height) out.set(cx - 3, cy - 11, edge, 255);
    return out;
}
BLayer layer(const Img& px, int top, double fx, double fy, int flags = 0, double dx = 0.0, double dy = 0.0) {
    if (flags & 1) fy = 0.0;
    BLayer l;
    l.px = px, l.top = top, l.fx = std::min(0.9, fx * PARALLAX), l.fy = std::min(0.9, fy * PARALLAX), l.flags = flags, l.dx = dx, l.dy = dy;
    return l;
}
Img spire(const Img& a, uint64_t seed) {
    Img out = a;
    const int h = out.h, w = out.w;
    NpRng rng(seed);
    const double lean = rng.uniform(-0.2, 0.2);
    for (int y = 0; y < h; y++) {
        const double k = std::min(1.0, y / (h * 0.45));
        const double half_w = std::max(1.0, k * w / 2 + rng.uniform(-1.2, 1.2));
        const double c = w / 2.0 + lean * (h - y) * 0.12;
        for (int x = 0; x < w; x++)
            if (std::fabs(x + 0.5 - c) > half_w) std::fill(out.at(x, y), out.at(x, y) + 4, 0);
    }
    return out;
}
BLayer bake(const BLayer& lay, const double* tint3, double amount) {
    if (!amount) return lay;
    if (lay.flags & (1 | NOTINT)) return lay;
    const double t[3] = {tint3[0] * 255, tint3[1] * 255, tint3[2] * 255};
    BLayer o = lay;
    for (size_t i = 0; i < o.px.px.size(); i += 4) {
        if (o.px.px[i + 3] == 0) continue;
        for (int k = 0; k < 3; k++) o.px.px[i + size_t(k)] = uint8_t(snap(double(o.px.px[i + size_t(k)]) * (1 - amount) + t[k] * amount));
    }
    return o;
}
Img castle_wall(const std::vector<Lv>& faces) {
    const int W = 1024, n = int(faces.size());
    Img out(W, 224);
    for (int y = 0; y < 224; y++) {
        const int course = y / 8;
        const int band = std::min(n - 1, std::max(0, (course * 8 - 16 + 4) * n / 192));
        const Lv face = faces[size_t(band)];
        auto up = [](int v) { return v ? std::min(7, v + 1) : 0; };
        auto down = [](int v) { return std::max(0, v - 1); };
        auto wear = [](int v) { return v ? std::max(1, v - 1) : 0; };
        const Lv hi{up(face.r), up(face.g), up(face.b)}, dark{down(face.r), down(face.g), down(face.b)};
        const Lv worn{wear(face.r), wear(face.g), wear(face.b)};
        const int k = y % 8, start = y % 16 < 8 ? 8 : 0;
        for (int x = 0; x < W; x++) {
            const int j = ((x - start) % 16 + 16) % 16;
            const int bx = (x - start) >= 0 ? (x - start) / 16 : -((start - x + 15) / 16);
            uint32_t h = uint32_t(int64_t(bx) * 374761393LL + int64_t(course) * 668265263LL);
            h = (h ^ (h >> 13)) * 1274126177u;
            const bool weathered = band > 0 && (h ^ (h >> 16)) % 9 == 0;
            const Lv c = k == 7 || j == 15 ? Lv{0, 0, 0} : k == 6 || j == 14 ? dark : k == 0 ? (weathered ? face : hi)
                                                                                           : (weathered ? worn : face);
            out.set_rgb(x, y, lv_rgb(c));
            out.at(x, y)[3] = 255;
        }
    }
    return out;
}
Img carve(const Img& piece) {
    const int h = piece.h, w = piece.w;
    Img out(w + 2, h + 2);
    Mask mm(size_t(h + 2) * (w + 2), 0);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) mm[size_t(y + 1) * (w + 2) + x + 1] = piece.at(x, y)[3] > 0;
    const uint32_t body = md({0, 0, 70}), lit = md({52, 87, 172}), shade = md({0, 0, 30});
    auto M = [&](int y, int x) { return y >= 0 && y < h + 2 && x >= 0 && x < w + 2 && mm[size_t(y) * (w + 2) + x]; };
    for (int y = 0; y < h + 2; y++)
        for (int x = 0; x < w + 2; x++) {
            const bool on = M(y, x), up = M(y - 1, x), lf = M(y, x - 1), dn = M(y + 1, x), rt = M(y, x + 1);
            if (on) out.set(x, y, (!up || !lf) ? shade : body, 255);
            else if ((up || lf) && !(dn || rt)) out.set(x, y, lit, 255);
        }
    return out;
}

struct Scenes {
    const DumpLookup& look;
    std::string err;
    std::vector<Img> clouds, hills, pines, cypress, huts, house, castle, tower, crag, weed, pillar;
    Img tree, forest_tree, roof, bricks;
    explicit Scenes(const DumpLookup& l) : look(l) {}
    const Img* bg(int level, int frame) {
        char n[32];
        snprintf(n, sizeof n, "f%05d_bg", frame);
        const Img* im = look("l" + std::to_string(level), n);
        if (!im && err.empty()) err = "backdrops: no dump of level " + std::to_string(level) + " frame " + std::to_string(frame);
        return im;
    }
    Img c(int level, int frame, int x0, int y0, int x1, int y1, const uint32_t* far = nullptr) {
        const Img* im = bg(level, frame);
        return im ? cut(*im, x0, y0, x1, y1, far) : Img(std::max(0, x1 - x0), std::max(0, y1 - y0));
    }
    bool init() {
        clouds = {c(2, 960, 30, 14, 66, 34), c(2, 960, 108, 44, 152, 66)};
        hills = {c(2, 960, 32, 108, 98, 160), c(2, 960, 112, 108, 178, 160), c(2, 960, 176, 108, 242, 160)};
        for (Img& hl : hills) {
            std::map<std::array<uint8_t, 4>, int> n;
            for (int y = 0; y < hl.h; y++)
                for (int x = 0; x < hl.w; x++) {
                    const uint8_t* p = hl.at(x, y);
                    if (p[3] > 0 && int(p[0]) > p[1]) n[{p[0], p[1], p[2], p[3]}]++;
                }
            if (n.empty()) continue;
            std::array<uint8_t, 4> v{};
            int best = -1;
            for (auto& [k, cnt] : n)
                if (cnt > best) best = cnt, v = k;
            for (int y = 0; y < hl.h; y++)
                for (int x = 0; x < hl.w; x++) {
                    uint8_t* p = hl.at(x, y);
                    if (p[3] > 0 && int(p[0]) > p[1]) std::copy(v.begin(), v.end(), p);
                }
        }
        pines = {c(4, 1200, 144, 86, 162, 160), c(4, 1200, 222, 102, 242, 160)};
        cypress = {pines[1]};
        huts = {c(6, 1200, 0, 126, 32, 160), c(6, 1200, 184, 126, 226, 160)};
        house = {c(12, 1200, 140, 46, 202, 92)};
        const uint32_t blue = 0x0000ff;
        castle = {c(14, 780, 152, 36, 224, 176, &blue)};
        tower = {c(14, 780, 224, 8, 256, 176, &blue)};
        crag = {spire(c(17, 1200, 0, 0, 32, 160), 0), spire(c(17, 1200, 224, 0, 256, 160), 1)};
        tree = c(8, 1200, 33, 0, 140, 160);
        {
            const int th = tree.h, tw = tree.w;
            for (int y = 0; y < th; y++) {
                if (y >= 48) break;
                const double half = tw / 2.0 * (0.55 + 0.45 * std::pow(std::min(1.0, (y + 4) / 30.0), 0.5));
                for (int x = 0; x < tw; x++)
                    if (std::fabs(x + 0.5 - tw / 2.0) > half) std::fill(tree.at(x, y), tree.at(x, y) + 4, 0);
            }
        }
        forest_tree = tree;
        for (const auto& [ya, yb, xa, xb] : {std::array<int, 4>{32, 48, 80, 96}, std::array<int, 4>{144, 160, 64, 112}})
            for (int y = ya; y < std::min(yb, forest_tree.h); y++)
                for (int x = 0; x < forest_tree.w; x++)
                    if (x < xa - 33 || x >= xb - 33) std::fill(forest_tree.at(x, y), forest_tree.at(x, y) + 4, 0);
        for (int y = 112; y < std::min(128, forest_tree.h); y++)
            for (int x = 63; x < forest_tree.w; x++) std::fill(forest_tree.at(x, y), forest_tree.at(x, y) + 4, 0);
        for (int y = 48; y < 64 && y + 32 < forest_tree.h; y++)
            for (int x = 63; x < std::min(107, forest_tree.w); x++) {
                const uint8_t* p = forest_tree.at(x, y);
                if (p[3] > 0) std::copy(p, p + 4, forest_tree.at(109 - x, y + 32));
            }
        Img kelp = c(3, 1200, 174, 126, 200, 175);
        for (int y = 0; y < kelp.h; y++)
            for (int x = 0; x < kelp.w; x++) {
                uint8_t* p = kelp.at(x, y);
                if (!(p[0] == 0 && p[2] == 0 && p[1] >= 170)) std::fill(p, p + 4, 0);
            }
        weed = {trim(kelp)};
        roof = c(7, 1200, 0, 0, 128, 64);
        bricks = c(11, 1200, 0, 176, 128, 192);
        pillar = {c(14, 1200, 70, 0, 98, 150)};
        return err.empty();
    }
    Img cave_roof(int w = 256) {
        const Img sil = silhouette(roof, {90, 20, 0}, false);
        const int reps = (w + sil.w - 1) / sil.w;
        const int mh = sil.h;
        auto mt = [&](int y, int x) { return x < sil.w * reps && sil.at(x % sil.w, y)[3] > 0; };
        const int solid = 64, h = solid + mh;
        Img out(w, h);
        const C3 ramp[5] = {{70, 8, 0}, {87, 15, 0}, {100, 20, 0}, {116, 30, 0}, {144, 40, 0}};
        for (int y = 0; y < h; y++) {
            const double t = y / double(h - 1);
            const uint32_t cc = md(ramp[std::min(4, int(t * 5))]);
            for (int x = 0; x < w; x++)
                if (y < solid || mt(y - solid, x)) out.set(x, y, cc, 255);
        }
        return out;
    }
    BLayer cloud_layer(int level) {
        NpRng rng(uint64_t(100 + level));
        const bool climb = level == 1;
        const int w = 640, h = climb ? 192 : 120;
        Img out(w, h);
        for (int i = 0; i < (climb ? 5 : 6); i++) {
            const Img p = trim(clouds[size_t(rng.integers(0, int64_t(clouds.size())))]);
            const int x = int(rng.integers(0, w - p.w)), y = int(rng.integers(4, h - p.h - 4));
            for (int yy = 0; yy < p.h; yy++)
                for (int xx = 0; xx < p.w; xx++)
                    if (p.at(xx, yy)[3] > 0) std::copy(p.at(xx, yy), p.at(xx, yy) + 4, out.at(x + xx, y + yy));
        }
        return layer(out, 0, 0.2, climb ? 0.2 : 0.04, climb ? 2 : 0, 0.06, 0);
    }
    std::vector<BLayer> cloud_ceiling(int level, const C3 pal[3], C3 haze, int n = 4, int horizon = 150, const Img* sky = nullptr,
                                      bool overcast = false) {
        NpRng rng(uint64_t(500 + level));
        std::vector<Img> shapes;
        for (const Img& cl : clouds) shapes.push_back(trim(cl));
        std::vector<BLayer> out;
        double y_top = 4.0;
        for (int i = 0; i < n; i++) {
            const double scale = 1.5 * std::pow(0.7, i);
            double t = 0.35 + 0.6 * i / std::max(1, n - 1);
            if (overcast) t = 0.1 + 0.35 * i / std::max(1, n - 1);
            C3 into = haze;
            if (sky) {
                const int sy = int(std::min(double(sky->h - 1), std::max(0.0, y_top + 16 + 10 * scale)));
                into = rgbc(sky->rgb(0, sy));
            }
            const C3 light = rgbc(md(mixc(pal[0], into, t))), body = rgbc(md(mixc(pal[1], into, t))), shade = rgbc(md(mixc(pal[2], into, t)));
            int ch = 0;
            for (const Img& p : shapes) ch = std::max(ch, p.h);
            std::vector<std::pair<int, std::vector<uint8_t>>> dummy;
            struct Var {
                int h, w;
                Mask on;
            };
            std::vector<Var> variants;
            for (int k = 0; k < 10; k++) {
                const double H = ch * scale * rng.uniform(0.85, 1.2);
                const int npf = int(rng.integers(2, 6));
                std::vector<std::pair<double, double>> puffs;
                double x = 0.0;
                for (int j = 0; j < npf; j++) {
                    const double mid = 1.0 - std::fabs((j - (npf - 1) / 2.0) / std::max(1.0, npf / 2.0));
                    const double r = H * (rng.uniform(0.28, 0.38) + 0.18 * mid);
                    x += r * (j ? 0.9 : 1.0);
                    puffs.push_back({x, r});
                    x += r * rng.uniform(0.55, 0.85);
                }
                double mx = -1e300, mr = -1e300;
                for (auto& [cx, r] : puffs) mx = std::max(mx, cx + r), mr = std::max(mr, r * 1.95);
                const int W = int(std::ceil(mx + 2));
                const double bottom = std::max(H * 0.95, mr + 1);
                const int ss = 4;
                const int GH = int(std::ceil(bottom + 2)) * ss, GW = W * ss;
                Mask m(size_t(GH) * GW, 0);
                auto Y = [&](int i2) { return double(i2) / ss + 0.5 / ss; };
                for (auto& [cx, r] : puffs) {
                    const double cy = bottom - r * 0.95;
                    for (int a = 0; a < GH; a++)
                        for (int b = 0; b < GW; b++) {
                            const double dx = Y(b) - cx, dy = Y(a) - cy;
                            if (dx * dx + dy * dy <= r * r) m[size_t(a) * GW + b] = 1;
                        }
                }
                const double x0 = puffs[0].first, x1 = puffs.back().first;
                for (int a = 0; a < GH; a++)
                    for (int b = 0; b < GW; b++) {
                        const double xx = Y(b), yy = Y(a);
                        if (xx >= x0 && xx <= x1 && yy >= bottom - H * 0.45 && yy <= bottom - H * 0.08) m[size_t(a) * GW + b] = 1;
                    }
                double bx = x0;
                while (bx < x1) {
                    const double br = H * rng.uniform(0.12, 0.2);
                    const double cy = bottom - H * 0.08 - br * 0.3;
                    for (int a = 0; a < GH; a++)
                        for (int b = 0; b < GW; b++) {
                            const double dx = Y(b) - bx, dy = Y(a) - cy;
                            if (dx * dx + dy * dy <= br * br) m[size_t(a) * GW + b] = 1;
                        }
                    bx += br * rng.uniform(1.4, 2.2);
                }
                const int oh = GH / ss, ow = GW / ss;
                Mask on(size_t(oh) * ow, 0);
                for (int a = 0; a < oh; a++)
                    for (int b = 0; b < ow; b++) {
                        int cnt = 0;
                        for (int i2 = 0; i2 < ss; i2++)
                            for (int j2 = 0; j2 < ss; j2++) cnt += m[size_t(a * ss + i2) * GW + b * ss + j2];
                        on[size_t(a) * ow + b] = cnt * 2 >= ss * ss;
                    }
                int r0 = oh, r1 = -1, c0 = ow, c1 = -1;
                for (int a = 0; a < oh; a++)
                    for (int b = 0; b < ow; b++)
                        if (on[size_t(a) * ow + b]) r0 = std::min(r0, a), r1 = std::max(r1, a), c0 = std::min(c0, b), c1 = std::max(c1, b);
                Var v{r1 - r0 + 1, c1 - c0 + 1, {}};
                v.on.resize(size_t(v.h) * v.w);
                for (int a = 0; a < v.h; a++)
                    for (int b = 0; b < v.w; b++) v.on[size_t(a) * v.w + b] = on[size_t(a + r0) * ow + b + c0];
                variants.push_back(v);
            }
            std::vector<Img> pieces;
            const uint32_t outline = md(mixc(body, shade, 0.5));
            for (Var& v : variants) {
                const int h = v.h, w = v.w;
                Mask on = v.on;
                for (int round = 0; round < 2; round++) {
                    Mask nw(on.size());
                    for (int y = 0; y < h; y++)
                        for (int x = 0; x < w; x++) {
                            int nb = 0;
                            for (int dy = -1; dy <= 1; dy++)
                                for (int dx = -1; dx <= 1; dx++) {
                                    if (!dy && !dx) continue;
                                    const int yy = y + dy, xx = x + dx;
                                    if (yy >= 0 && yy < h && xx >= 0 && xx < w) nb += on[size_t(yy) * w + xx];
                                }
                            const bool o = on[size_t(y) * w + x];
                            nw[size_t(y) * w + x] = (o && nb >= 3) || (!o && nb >= 6);
                        }
                    on.swap(nw);
                }
                auto O = [&](int y, int x) { return y >= 0 && y < h && x >= 0 && x < w && on[size_t(y) * w + x]; };
                Img q(w, h);
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++) {
                        if (!O(y, x)) continue;
                        const bool white = O(y - 1, x) && O(y + 1, x) && O(y, x - 1) && O(y, x + 1);
                        const bool up_white = y > 0 && O(y - 1, x) && O(y - 2, x) && O(y, x) && O(y - 1, x - 1) && O(y - 1, x + 1);
                        uint32_t col = outline;
                        if (white) col = md(body);
                        if (white && !up_white) col = md(light);
                        q.set(x, y, col, 255);
                    }
                pieces.push_back(q);
            }
            int h = 0;
            for (const Img& p : pieces) h = std::max(h, p.h);
            int g0, g1;
            if (overcast) g0 = 1, g1 = int(10 * scale) + 2;
            else g0 = int(24 * scale) + 4, g1 = int(110 * scale) + 8;
            const Img row = strip(pieces, 512, h, uint64_t(600 + level * 7 + i), g0, g1);
            const double fx = 0.55 * std::pow(0.6, i);
            out.push_back(layer(row, int(pyround(y_top)), fx, fx * 0.25, 0, 0.05 * std::pow(0.6, i), 0));
            const int hn = std::max(2, int(pyround(ch * scale * 1.15)));
            y_top = y_top + (overcast ? (hn * 0.55) : ((horizon - 24 - y_top) * 0.36 + hn * 0.2));
        }
        return out;
    }
    BLayer far_kelp(C3 colour, int horizon, uint64_t seed, double fx, const C3* floor = nullptr) {
        std::vector<Img> k;
        for (const Img& w : weed) k.push_back(tint(w, colour, 0.6));
        int h = 0;
        for (const Img& p : k) h = std::max(h, p.h);
        const Img row = strip(k, 512, h, seed, 24, 80);
        return layer(vcat(row, ground(512, 4, floor ? *floor : mixc(colour, {0, 0, 0}, 0.15))), horizon - h, fx, 0.0, LAND | 4 | HEAT | SCREEN);
    }
    bool far_volcanoes(C3 colour, int horizon, uint64_t seed, BLayer& outl) {
        NpRng rng(seed);
        const Img* src = bg(7, 280);
        if (!src) return false;
        Img im = src->crop(99, 40, 125, 64);
        for (int y = 0; y < im.h; y++)
            for (int x = 0; x < im.w; x++) {
                uint8_t* p = im.at(x, y);
                if (int(p[1]) > p[0] && p[1] >= 85) std::fill(p, p + 4, 0);
            }
        {
            const int h = im.h, w = im.w;
            Grid lab(size_t(h) * w, -1);
            std::vector<int> sizes;
            std::vector<std::pair<int, int>> st;
            for (int y0 = 0; y0 < h; y0++)
                for (int x0 = 0; x0 < w; x0++) {
                    if (!im.at(x0, y0)[3] || lab[size_t(y0) * w + x0] >= 0) continue;
                    const int k = int(sizes.size());
                    st.assign(1, {y0, x0});
                    lab[size_t(y0) * w + x0] = k;
                    int n = 0;
                    while (!st.empty()) {
                        auto [yy, xx] = st.back();
                        st.pop_back();
                        n++;
                        const int q[4][2] = {{yy + 1, xx}, {yy - 1, xx}, {yy, xx + 1}, {yy, xx - 1}};
                        for (auto& p : q)
                            if (p[0] >= 0 && p[0] < h && p[1] >= 0 && p[1] < w && im.at(p[1], p[0])[3] && lab[size_t(p[0]) * w + p[1]] < 0) {
                                lab[size_t(p[0]) * w + p[1]] = k;
                                st.push_back({p[0], p[1]});
                            }
                    }
                    sizes.push_back(n);
                }
            int big = 0;
            for (int i = 1; i < int(sizes.size()); i++)
                if (sizes[size_t(i)] > sizes[size_t(big)]) big = i;
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                    if (lab[size_t(y) * w + x] != big) std::fill(im.at(x, y), im.at(x, y) + 4, 0);
        }
        for (int y = 0; y < im.h; y++) {
            int xmin = im.w, xmax = -1;
            for (int x = 0; x < im.w; x++) {
                const uint8_t* p = im.at(x, y);
                if (p[3] > 0 && int(p[0]) + p[1] + p[2] > 120) xmin = std::min(xmin, x), xmax = std::max(xmax, x);
            }
            if (xmax < 0) continue;
            for (int x = 0; x < im.w; x++)
                if (im.at(x, y)[3] > 0 && !(x >= std::max(0, xmin - 1) && x < xmax + 2)) std::fill(im.at(x, y), im.at(x, y) + 4, 0);
        }
        im = trim(im);
        const int w = 512, h = 72;
        Img out(w, h);
        int x = int(rng.integers(10, 60));
        while (x < w) {
            const double sc = rng.uniform(1.6, 2.4);
            const int vh = int(pyround(im.h * sc));
            std::vector<double> lefts(size_t(im.h), NAN), rights(size_t(im.h), NAN);
            for (int r = 0; r < im.h; r++) {
                int mn = -1, mx = -1;
                for (int c = 0; c < im.w; c++)
                    if (im.at(c, r)[3] > 0) {
                        if (mn < 0) mn = c;
                        mx = c;
                    }
                if (mn >= 0) lefts[size_t(r)] = mn, rights[size_t(r)] = mx + 1;
            }
            std::vector<int> rows;
            for (int r = 0; r < im.h; r++)
                if (!std::isnan(lefts[size_t(r)])) rows.push_back(r);
            const double peak = (lefts[size_t(rows[0])] + rights[size_t(rows[0])]) / 2;
            for (int r = 0; r < im.h; r++) lefts[size_t(r)] = 2 * peak - rights[size_t(r)];
            double mnl = INFINITY;
            for (double v : lefts)
                if (!std::isnan(v)) mnl = std::min(mnl, v);
            const double shift = -mnl;
            double mxr = -INFINITY;
            for (int r = 0; r < im.h; r++) {
                lefts[size_t(r)] += shift, rights[size_t(r)] += shift;
                if (!std::isnan(rights[size_t(r)])) mxr = std::max(mxr, rights[size_t(r)]);
            }
            const int vw = int(pyround(mxr * sc)) + 1;
            auto interp = [&](double r, const std::vector<double>& fp) {
                const size_t n = rows.size();
                if (r <= rows[0]) return fp[size_t(rows[0])];
                if (r >= rows[n - 1]) return fp[size_t(rows[n - 1])];
                size_t j = 0;
                while (j + 1 < n && double(rows[j + 1]) <= r) j++;
                const double x0 = rows[j], x1 = rows[j + 1], y0 = fp[size_t(rows[j])], y1 = fp[size_t(rows[j + 1])];
                const double slope = (y1 - y0) / (x1 - x0);
                return slope * (r - x0) + y0;
            };
            Mask al(size_t(vh) * vw, 0);
            for (int yy = 0; yy < vh; yy++) {
                const double r = (yy + 0.5) / sc - 0.5;
                if (r < rows.front()) continue;
                const double lf = interp(r, lefts) * sc, rt = interp(r, rights) * sc;
                for (int xx = std::max(0, int(pyround(lf))); xx < std::min(vw, int(pyround(rt))); xx++) al[size_t(yy) * vw + xx] = 1;
            }
            Img v(vw, vh);
            const uint32_t base = md(colour), lit = md(mixc(colour, {255, 255, 255}, 0.12)), dark = md(mixc(colour, {0, 0, 0}, 0.15));
            for (int yy = 0; yy < vh; yy++) {
                int mn = -1, mx = -1;
                for (int xx = 0; xx < vw; xx++)
                    if (al[size_t(yy) * vw + xx]) {
                        if (mn < 0) mn = xx;
                        mx = xx;
                    }
                if (mn < 0) continue;
                const double mid = (mn + mx) / 2.0;
                for (int xx = mn; xx <= mx; xx++) {
                    if (!al[size_t(yy) * vw + xx]) continue;
                    v.set(xx, yy, xx < mid - (mx - mn) * 0.15 ? lit : xx > mid + 1 ? dark : base, 255);
                }
            }
            const int sink = int(rng.integers(0, vh * 2 / 5 + 1));
            const int kh = vh - sink;
            for (int dx = 0; dx < vw; dx++)
                for (int yy = 0; yy < kh; yy++)
                    if (v.at(dx, yy)[3] > 0) std::copy(v.at(dx, yy), v.at(dx, yy) + 4, out.at((x + dx) % w, h - kh + yy));
            x += vw + int(rng.integers(10, 90));
        }
        outl = layer(out, horizon - h, 0.05, 0.025, LAND | 4);
        return true;
    }
    BLayer far_ridge(C3 colour, int horizon, uint64_t seed) {
        std::vector<Img> ps;
        for (const Img& p : hills) {
            const Img s = silhouette(p, colour);
            Img hlf((s.w + 1) / 2, (s.h + 1) / 2);
            for (int y = 0; y < hlf.h; y++)
                for (int x = 0; x < hlf.w; x++) std::copy(s.at(2 * x, 2 * y), s.at(2 * x, 2 * y) + 4, hlf.at(x, y));
            ps.push_back(trim(hlf));
        }
        int h = 0;
        for (const Img& p : ps) h = std::max(h, p.h);
        const Img row = strip(ps, 512, h, seed, -8, 4);
        return layer(vcat(row, ground(512, 4, colour)), horizon - h, 0.07, 0.035, LAND | 4);
    }
    BLayer storm(BLayer cl, C3 haze, double t, bool has_haze) {
        Img& a = cl.px;
        const int h = a.h, w = a.w;
        Mask body(size_t(h) * w), on(size_t(h) * w);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const uint8_t* p = a.at(x, y);
                on[size_t(y) * w + x] = p[3] > 0;
                body[size_t(y) * w + x] = p[3] > 0 && int(p[0]) + p[1] + p[2] > 600;
            }
        auto B = [&](int y, int x) { return y >= 0 && y < h && body[size_t(y) * w + x]; };
        auto cc = [&](C3 v) { return has_haze ? md(mixc(v, haze, t)) : md(v); };
        const uint32_t cb = cc({172, 87, 255}), cl_ = cc({206, 144, 255}), cs = cc({116, 52, 206}), ce = cc({52, 0, 87});
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const size_t i = size_t(y) * w + x;
                const bool bd = body[i];
                const bool lit = bd && !B(y - 1, x);
                const bool shade = bd && !(B(y + 1, x) && B(y + 2, x)) && !lit;
                const bool edge = on[i] && !bd;
                if (bd) a.set_rgb(x, y, cb);
                if (lit) a.set_rgb(x, y, cl_);
                if (shade) a.set_rgb(x, y, cs);
                if (edge) a.set_rgb(x, y, ce);
            }
        return cl;
    }
    BLayer sky(C3 top = {0, 52, 206}, C3 mid = {0, 104, 255}, C3 low = {87, 164, 255}, C3 hor = {180, 220, 255}) {
        return layer(sky_bands({{0, top}, {70, mid}, {120, low}, {166, hor}, {224, hor}}, 224, 8, 4.0, 1.25, 16), -16, 0.0, 0.03, 1);
    }
    BLayer cloud_bank(int horizon, C3 haze, uint64_t seed = 1, int flags = LAND) {
        std::vector<Img> cs;
        for (const Img& x : clouds) cs.push_back(silhouette(x, mixc({255, 255, 255}, haze, 0.3)));
        int h = 0;
        for (const Img& p : cs) h = std::max(h, p.h);
        const Img row = strip(cs, 512, h, seed, 6, 40);
        return layer(row, horizon - row.h + 3, 0.03, 0.03, flags, 0.02, 0);
    }
    BLayer far_row(const std::vector<Img>& pieces, C3 colour, int horizon, uint64_t seed, double fx, int g0 = 0, int g1 = 24, int k = 6,
                   const C3* ground_colour = nullptr, bool halve = true, int extra = 0, double t = 0.62) {
        std::vector<Img> ps;
        for (const Img& p : pieces) ps.push_back(silhouette(p, colour, halve, t));
        int h = 0;
        for (const Img& p : ps) h = std::max(h, p.h);
        const Img row = strip(ps, 512, h, seed, g0, g1, 0.45);
        const Img g = ground(512, k, ground_colour ? *ground_colour : colour);
        return layer(vcat(row, g), horizon - h, fx, fx / 2, LAND | 4 | extra);
    }
    BLayer in_water(const std::vector<Img>& pieces, C3 colour, int horizon, uint64_t seed, double fx, int g0 = 0, int g1 = 24, bool halve = true) {
        std::vector<Img> ps;
        for (const Img& p : pieces) ps.push_back(silhouette(p, colour, halve));
        int h = 0;
        for (const Img& p : ps) h = std::max(h, p.h);
        return layer(strip(ps, 512, h, seed, g0, g1, 0.5), horizon - h + 1, fx, fx / 2, LAND);
    }
    bool tablet_signs(Img& out) {
        const Img* im = look("tablet", "f00950_bg");
        if (!im) return false;
        const int boxes[6][4] = {{86, 48, 106, 64}, {86, 72, 104, 88}, {110, 53, 131, 74}, {112, 80, 127, 97}, {111, 104, 129, 120}, {86, 118, 106, 138}};
        std::vector<Img> pieces;
        for (auto& b : boxes) {
            Img a = im->crop(b[0], b[1], b[2], b[3]);
            bool any = false;
            for (int y = 0; y < a.h; y++)
                for (int x = 0; x < a.w; x++) {
                    uint8_t* p = a.at(x, y);
                    const int r = p[0], g = p[1], bb = p[2];
                    const bool grey = std::abs(r - g) < 24 && std::abs(g - bb) < 24 && r > 60;
                    const bool blue = bb > 150 && r < 90 && g < 90;
                    if (grey || blue) std::fill(p, p + 4, 0);
                    else p[3] = 255, any = true;
                }
            if (any) pieces.push_back(carve(trim(a)));
        }
        if (pieces.empty()) return false;
        const int W = 256, H = 224;
        out = Img(W, H);
        int k = 0, row = 0;
        for (int y = 8; y < H; y += 44, row++)
            for (int x = 8 + (row % 2) * 32; x < W; x += 64) {
                const Img& p = pieces[size_t(k) % pieces.size()];
                k++;
                if (y + p.h > H || x + p.w > W) continue;
                for (int yy = 0; yy < p.h; yy++)
                    for (int xx = 0; xx < p.w; xx++)
                        if (p.at(xx, yy)[3] > 0) std::copy(p.at(xx, yy), p.at(xx, yy) + 4, out.at(x + xx, y + yy));
            }
        return true;
    }
};

}

bool make_backdrops(const DumpLookup& dumps, std::vector<Backdrop>& out, std::string* err) {
    Scenes S(dumps);
    if (!S.init()) return *err = S.err, false;
    const C3 haze{150, 205, 255};
    const std::map<int, C3> cloud_haze = {{5, {230, 140, 130}}, {6, {206, 150, 120}}, {10, {144, 116, 172}}, {13, {140, 170, 130}},
                                          {14, {230, 170, 150}}, {15, {230, 170, 150}}};
    const std::map<int, std::array<C3, 3>> ceiling_pal = {
        {0, {{{255, 255, 255}, {220, 235, 255}, {150, 190, 240}}}},  {5, {{{255, 220, 172}, {255, 172, 144}, {206, 116, 130}}}},
        {6, {{{206, 190, 190}, {172, 150, 160}, {130, 110, 130}}}},  {10, {{{176, 150, 206}, {136, 112, 176}, {100, 80, 146}}}},
        {13, {{{200, 220, 190}, {160, 190, 150}, {116, 150, 116}}}}, {14, {{{255, 220, 200}, {240, 180, 170}, {190, 120, 150}}}},
        {15, {{{255, 220, 200}, {240, 180, 170}, {190, 120, 150}}}}};
    struct Fx {
        int kind = 0;
        double density = 0;
        C3 a{0, 0, 0}, b{0, 0, 0};
    };
    auto add = [&](int cram, int level, std::vector<BLayer> layers, std::array<double, 3> tint = {0, 0, 0}, double amount = 0.0, double glow = 0.0,
                   Fx fx = Fx{}, int fill = 0, double field = 1.0) {
        if (cram == SKY && !fill && level < TABLET) {
            BLayer cl = S.cloud_layer(level);
            const Img& sky = layers[0].px;
            const int sy = int(std::min(double(sky.h - 1), std::max(0.0, double(cl.px.h / 2 + cl.top + 16))));
            const C3 into = rgbc(sky.rgb(0, sy));
            for (int y = 0; y < cl.px.h; y++)
                for (int x = 0; x < cl.px.w; x++) {
                    uint8_t* p = cl.px.at(x, y);
                    if (p[3] == 0) continue;
                    p[0] = uint8_t(snap(double(p[0]) * 0.75 + into.r * 0.25));
                    p[1] = uint8_t(snap(double(p[1]) * 0.75 + into.g * 0.25));
                    p[2] = uint8_t(snap(double(p[2]) * 0.75 + into.b * 0.25));
                }
            std::vector<BLayer> rest(layers.begin() + 1, layers.end());
            std::vector<BLayer> nl = {layers[0]};
            if (level == 1) {
                nl.push_back(cl);
            } else {
                auto pit = ceiling_pal.find(level);
                const auto& pal = pit != ceiling_pal.end() ? pit->second : ceiling_pal.at(0);
                auto hit = cloud_haze.find(level);
                std::vector<BLayer> ceil = S.cloud_ceiling(level, pal.data(), hit != cloud_haze.end() ? hit->second : haze, level == 10 ? 6 : 4, 150,
                                                           &layers[0].px, level == 10);
                for (auto it = ceil.rbegin(); it != ceil.rend(); ++it) nl.push_back(*it);
            }
            nl.insert(nl.end(), rest.begin(), rest.end());
            layers = nl;
        }
        Backdrop b;
        b.cram = cram, b.level = level;
        b.tint[0] = tint[0], b.tint[1] = tint[1], b.tint[2] = tint[2], b.amount = amount, b.glow = glow;
        b.fx = fx.kind, b.density = fx.density, b.fx_a = md(fx.a), b.fx_b = md(fx.b), b.fill = fill, b.field = field;
        for (const BLayer& l : layers) {
            BLayer o = bake(l, b.tint, amount);
            o.px = clean(o.px);
            b.layers.push_back(o);
        }
        out.push_back(b);
    };
    const int H = 150;
    const C3 far_green = mixc({40, 150, 70}, haze, 0.5);
    const C3 storm{144, 116, 172};
    const C3 ridge = mixc(far_green, haze, 0.55);
    add(SKY, 0, {S.sky(), S.far_ridge(ridge, H - 4, 20), S.far_row(S.hills, far_green, H, 2, 0.12, -6, 30)});
    {
        const BLayer title_sky = S.sky();
        std::vector<BLayer> L = {title_sky};
        std::vector<BLayer> ceil = S.cloud_ceiling(0, ceiling_pal.at(0).data(), haze, 4, 150, &title_sky.px);
        for (auto it = ceil.rbegin(); it != ceil.rend(); ++it) L.push_back(*it);
        L.push_back(S.far_ridge(ridge, H + 20, 20));
        L.push_back(S.far_row(S.hills, far_green, H + 26, 2, 0.12, -6, 30));
        add(0x2F, 0, L);
    }
    add(SKY, 1, {S.sky()});
    {
        const int sea_h = 140;
        std::vector<Img> isl = {S.hills[0]};
        isl.insert(isl.end(), S.pines.begin(), S.pines.end());
        add(SKY, 4,
            {S.sky(), layer(water(64, 64, {40, 130, 230}, {0, 60, 170}), sea_h, 0.18, 0.08, 4),
             S.in_water(isl, mixc({40, 140, 80}, haze, 0.5), sea_h, 3, 0.16, 40, 160)},
            {1.0, 0.9, 0.6}, 0.1);
    }
    {
        const C3 sunset{255, 172, 87};
        const BLayer sunset_sky = layer(sky_bands({{0, {52, 52, 144}}, {50, {144, 87, 172}}, {100, {230, 116, 116}}, {140, sunset}, {166, {255, 206, 116}},
                                                   {224, {255, 206, 116}}}),
                                        -16, 0.0, 0.03, 1);
        add(SKY, 5,
            {sunset_sky, S.far_row(S.hills, mixc({70, 50, 90}, sunset, 0.3), 140, 5, 0.1, -10, 6, 2),
             layer(water(64, 64, {150, 185, 230}, {130, 170, 220}), 141, 0.14, 0.07, 4 | FARWATER)},
            {1.0, 0.6, 0.45}, 0.14);
    }
    {
        const C3 ash{206, 150, 120};
        const BLayer namui_sky = layer(sky_bands({{0, {52, 52, 116}}, {60, {116, 87, 144}}, {110, {172, 116, 130}}, {150, ash}, {166, {230, 172, 130}},
                                                  {224, {230, 172, 130}}}),
                                       -16, 0.0, 0.03, 1);
        BLayer volc;
        if (!S.far_volcanoes(mixc({120, 80, 90}, ash, 0.45), H - 2, 61, volc)) return *err = S.err, false;
        const C3 gc = mixc({80, 120, 60}, ash, 0.4);
        add(SKY, 6, {namui_sky, volc, S.far_row(S.huts, mixc({230, 190, 110}, ash, 0.35), H, 7, 0.14, 16, 60, 6, &gc)}, {1.0, 0.75, 0.6}, 0.08);
    }
    {
        const C3 gc{0, 87, 172};
        add(SKY, 9,
            {S.sky(), S.far_ridge(mixc(ridge, haze, 0.3), H - 4, 29), S.far_row(S.cypress, far_green, H, 10, 0.14, -3, 4, 3, &gc),
             layer(water(64, 64, {0, 116, 206}, {0, 87, 172}), H + 1, 0.14, 0.07, LAND | 4 | FARWATER)},
            {0.45, 0.75, 1.0}, 0.1);
    }
    {
        std::vector<Img> trees = S.pines;
        trees.insert(trees.end(), S.cypress.begin(), S.cypress.end());
        const C3 gc = mixc({70, 80, 70}, storm, 0.45);
        add(SKY, 10,
            {layer(sky_bands({{0, {52, 0, 87}}, {60, {87, 52, 144}}, {120, {116, 87, 172}}, {166, storm}, {224, storm}}), -16, 0.0, 0.03, 1),
             S.storm(S.cloud_bank(H - 6, storm, 10, LAND), storm, 0.5, true),
             S.far_row(trees, mixc({60, 50, 90}, storm, 0.4), H, 11, 0.14, 30, 140, 6, &gc, true, 0, 0.85)},
            {0.45, 0.5, 0.65}, 0.12);
    }
    {
        std::vector<Img> town = S.house;
        town.insert(town.end(), S.huts.begin(), S.huts.end());
        add(SKY, 12, {S.sky(), S.far_ridge(ridge, H - 2, 32), S.far_row(town, mixc({220, 160, 100}, haze, 0.35), H, 12, 0.14, 2, 20, 6, &far_green)},
            {1.0, 0.8, 0.55}, 0.1);
    }
    {
        const C3 mist{140, 170, 130};
        const C3 gc{70, 100, 70};
        Fx fx;
        fx.kind = 4, fx.density = 1.0, fx.a = {116, 144, 116}, fx.b = {144, 172, 144};
        add(SKY, 13,
            {layer(sky_bands({{0, {52, 87, 70}}, {90, {100, 135, 110}}, {166, mist}, {224, mist}}), -16, 0.0, 0.03, 1),
             S.far_row({S.tree}, mixc({60, 90, 60}, mist, 0.45), H, 13, 0.12, 10, 40, 6, &gc, true, HEAT)},
            {0.35, 0.8, 0.25}, 0.2, 0.0, fx);
    }
    {
        const C3 dusk{230, 170, 150};
        const BLayer evening = layer(sky_bands({{0, {52, 52, 172}}, {60, {120, 90, 190}}, {110, {206, 130, 150}}, {145, {255, 190, 120}},
                                                {166, {255, 205, 150}}, {224, {255, 205, 150}}}),
                                     -16, 0.0, 0.03, 1);
        std::vector<Img> ct = S.castle;
        ct.insert(ct.end(), S.tower.begin(), S.tower.end());
        const C3 gc = mixc({110, 120, 60}, dusk, 0.4);
        const BLayer castle = S.far_row(ct, mixc({150, 90, 120}, dusk, 0.4), H, 14, 0.1, 40, 140, 6, &gc);
        add(SKY, 14, {evening, castle}, {1.0, 0.55, 0.4}, 0.16);
        add(SKY, 15, {evening, castle}, {1.0, 0.55, 0.4}, 0.16);
    }
    add(SKY, 17,
        {S.sky(), layer(water(64, 64, {60, 150, 240}, {0, 90, 200}), 146, 0.14, 0.07, 4 | FARWATER),
         S.in_water(S.crag, mixc({150, 120, 100}, haze, 0.5), 146, 17, 0.12, -4, 50)},
        {0.45, 0.75, 1.0}, 0.1);
    {
        const C3 sun{255, 128, 140};
        const C3 fl{100, 150, 210};
        Fx fx;
        fx.kind = 2, fx.density = 0.7, fx.a = {230, 200, 230}, fx.b = {255, 255, 255};
        add(LAKE, 5,
            {layer(bands({{0, {172, 200, 240}}, {80, {144, 180, 230}}, {160, {116, 160, 220}}, {224, {100, 150, 210}}}, 224), -16, 0.0, 0.05, 1),
             S.far_kelp(mixc({30, 120, 180}, sun, 0.3), 150, 5, 0.3, &fl)},
            {0.6, 0.6, 0.9}, 0.08, 0.0, fx);
    }
    {
        Fx fx;
        fx.kind = 2, fx.density = 0.7, fx.a = {172, 230, 255}, fx.b = {255, 255, 255};
        add(LAKE, 0,
            {layer(bands({{0, {116, 220, 255}}, {30, {40, 190, 255}}, {70, {0, 172, 255}}, {140, {0, 140, 230}}, {224, {0, 100, 180}}}, 224), -16, 0.0,
                   0.05, 1),
             S.far_kelp({30, 120, 180}, 150, 5, 0.3)},
            {0.25, 0.65, 1.0}, 0.14, 0.0, fx);
    }
    {
        Fx fx;
        fx.kind = 1, fx.density = 0.8, fx.a = {255, 206, 52}, fx.b = {255, 116, 0};
        add(CAVE, 0,
            {layer(bands({{0, {87, 0, 0}}, {100, {87, 5, 0}}, {170, {100, 10, 0}}, {224, {100, 15, 0}}}, 224), -16, 0.0, 0.04, 1),
             layer(S.cave_roof(), -16, 0.35, 0.12, HEAT | SHADE)},
            {1.0, 0.4, 0.0}, 0.16, 0.22, fx, 0, 0.8);
    }
    add(SKY, 7,
        {layer(sky_bands({{0, {87, 20, 0}}, {60, {116, 30, 0}}, {120, {140, 40, 0}}, {170, {206, 87, 0}}, {224, {230, 120, 20}}}, 224), -16, 0.0, 0.0,
               1)},
        {0, 0, 0}, 0.0, 0.0, Fx{}, 1);
    {
        Fx fx;
        fx.kind = 3, fx.density = 0.6, fx.a = {52, 144, 0}, fx.b = {116, 206, 52};
        add(FOREST, 0,
            {layer(bands({{0, {0, 40, 0}}, {90, {0, 87, 20}}, {170, {40, 116, 40}}, {224, {60, 130, 50}}}, 224), -16, 0.0, 0.0, 1),
             layer(strip({silhouette(S.forest_tree, {14, 55, 16}, false, 0.7)}, 320, 160, 6, 0, 30), 0, 0.3, 0.0)},
            {0.2, 0.6, 0.15}, 0.14, 0.0, fx);
    }
    {
        const BLayer wall = layer(bands({{0, {30, 30, 87}}, {120, {60, 60, 140}}, {224, {80, 76, 150}}}, 224), -16, 0.0, 0.0, 1);
        const BLayer bricks = layer(tint(S.bricks, {60, 60, 140}, 0.8), 0, 0.5, 0.5, 2);
        add(HALL, 0, {wall, bricks}, {0.4, 0.4, 0.9}, 0.12);
        add(SKY, 11, {S.sky()}, {0.4, 0.4, 0.9}, 0.06);
        add(HALL, 11, {wall, bricks}, {0.4, 0.4, 0.9}, 0.12);
        std::vector<Img> ps;
        for (const Img& p : S.pillar) ps.push_back(silhouette(tall(p, 204), {110, 100, 170}, false));
        add(HALL, 14, {wall, bricks, layer(strip(ps, 3 * (S.pillar[0].w + 90), 204, 16, 90, 90), 20, 0.3, 0.0)}, {1.0, 0.7, 0.45}, 0.12);
    }
    add(CAVE, HALLS17,
        {layer(bands({{0, {52, 0, 0}}, {100, {87, 0, 0}}, {180, {116, 20, 0}}, {224, {130, 30, 0}}}, 224), -16, 0.0, 0.0, 1),
         layer(tint(S.bricks, {87, 10, 0}, 0.9), 0, 0.5, 0.5, 2)},
        {1.0, 0.55, 0.3}, 0.1);
    add(CAVE, 34, {layer(castle_wall({{1, 1, 1}, {1, 1, 1}, {1, 2, 2}}), -16, 0.0, 0.0, 1)});
    add(CAVE, 35, {layer(castle_wall({{1, 1, 0}, {1, 1, 0}, {2, 2, 0}}), -16, 0.0, 0.0, 1)});
    {
        Img signs;
        std::vector<BLayer> L = {layer(bands({{0, {0, 0, 52}}, {40, {0, 0, 87}}, {80, {0, 0, 116}}, {112, {0, 0, 144}}, {144, {0, 0, 116}}, {184, {0, 0, 87}},
                                              {224, {0, 0, 52}}},
                                             224),
                                       -16, 0.0, 0.0, 1)};
        if (S.tablet_signs(signs)) L.push_back(layer(signs, 0, 0.0, 0.0, 2, 0.02, 0.01));
        add(SKY, TABLET, L);
    }
    add(NIGHT, 0,
        {layer(bands({{0, {0, 0, 70}}, {80, {0, 0, 130}}, {150, {30, 30, 180}}, {224, {70, 60, 200}}}, 224), -16, 0.0, 0.02, 1),
         layer(specks(256, 160, 61, 60, {{255, 255, 206}, {144, 144, 206}}), -16, 0.02, 0.02),
         layer(crescent(768), 22, 0.03, 0.02, NOTINT)},
        {0.2, 0.25, 0.75}, 0.2);
    return true;
}

}
