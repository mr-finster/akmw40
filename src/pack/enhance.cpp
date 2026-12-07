#include "enhance.h"
#include <map>
#include <set>
#include "pyrand.h"
#include <cstddef>
#include <cstdlib>

namespace packgen {

namespace {

const int SMS_TO_MD[4] = {0, 2, 5, 7};

struct E {
    int h, w;
    size_t n() const { return size_t(h) * w; }
    template <class T>
    std::vector<T> shifted(const std::vector<T>& m, int dy, int dx, T fill) const {
        std::vector<T> o(n(), fill);
        const int x0 = std::max(0, dx), x1 = std::min(w, w + dx);
        if (x1 <= x0) return o;
        for (int y = 0; y < h; y++) {
            const int sy = y - dy;
            if (sy < 0 || sy >= h) continue;
            std::copy(&m[size_t(sy) * w + (x0 - dx)], &m[size_t(sy) * w + (x1 - dx)], &o[size_t(y) * w + x0]);
        }
        return o;
    }
    Grid edge(const Grid& m, int dy, int dx) const {
        Grid o(n());
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                o[size_t(y) * w + x] = m[size_t(std::clamp(y + dy, 0, h - 1)) * w + std::clamp(x + dx, 0, w - 1)];
        return o;
    }
    Mask opening(const Mask& m, int k) const {
        const int nw = (w + 63) / 64;
        std::vector<uint64_t> b(size_t(h) * nw, 0), t(b.size()), u(b.size());
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                if (m[size_t(y) * w + x]) b[size_t(y) * nw + x / 64] |= uint64_t(1) << (x & 63);
        const uint64_t lastmask = (w & 63) ? (uint64_t(1) << (w & 63)) - 1 : ~uint64_t(0);
        auto setbit = [&](uint64_t* row, int x) { row[x / 64] |= uint64_t(1) << (x & 63); };
        auto shift_row = [&](const uint64_t* src, uint64_t* dst, int s, bool fill) {
            if (s > 0) {
                for (int i = 0; i < nw; i++) dst[i] = (src[i] >> s) | (i + 1 < nw ? src[i + 1] << (64 - s) : 0);
                if (fill)
                    for (int x = std::max(0, w - s); x < w; x++) setbit(dst, x);
            } else {
                const int a = -s;
                for (int i = 0; i < nw; i++) dst[i] = (src[i] << a) | (i > 0 ? src[i - 1] >> (64 - a) : 0);
                if (fill)
                    for (int x = 0; x < std::min(a, w); x++) setbit(dst, x);
            }
            dst[nw - 1] &= lastmask;
        };
        std::vector<uint64_t> tmp(static_cast<size_t>(nw), 0);
        for (int y = 0; y < h; y++) {
            uint64_t* row = &t[size_t(y) * nw];
            const uint64_t* src = &b[size_t(y) * nw];
            for (int i = 0; i < nw; i++) row[i] = src[i];
            for (int d = 1; d < k; d++) {
                shift_row(src, tmp.data(), d, true);
                for (int i = 0; i < nw; i++) row[i] &= tmp[size_t(i)];
            }
        }
        for (int y = 0; y < h; y++)
            for (int i = 0; i < nw; i++) {
                uint64_t v = t[size_t(y) * nw + i];
                for (int d = 1; d < k; d++)
                    if (y + d < h) v &= t[size_t(y + d) * nw + i];
                u[size_t(y) * nw + i] = v;
            }
        for (int y = 0; y < h; y++) {
            uint64_t* row = &t[size_t(y) * nw];
            const uint64_t* src = &u[size_t(y) * nw];
            for (int i = 0; i < nw; i++) row[i] = src[i];
            for (int d = 1; d < k; d++) {
                shift_row(src, tmp.data(), -d, false);
                for (int i = 0; i < nw; i++) row[i] |= tmp[size_t(i)];
            }
        }
        Mask o(n(), 0);
        for (int y = 0; y < h; y++)
            for (int i = 0; i < nw; i++) {
                uint64_t v = t[size_t(y) * nw + i];
                for (int d = 1; d < k; d++)
                    if (y - d >= 0) v |= t[size_t(y - d) * nw + i];
                while (v) {
                    const int bit = __builtin_ctzll(v);
                    v &= v - 1;
                    const int x = i * 64 + bit;
                    if (x < w && m[size_t(y) * w + x]) o[size_t(y) * w + x] = 1;
                }
            }
        return o;
    }
    Mask opening_all(const Grid& sms, int k) const {
        const int nw = (w + 63) / 64;
        const uint64_t last = (w & 63) ? (uint64_t(1) << (w & 63)) - 1 : ~uint64_t(0);
        std::vector<uint64_t> valid(size_t(h) * nw, 0), eqr(valid.size(), 0), eqd(valid.size(), 0), hk(valid.size()), u(valid.size()),
            d(valid.size());
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const int c = sms[size_t(y) * w + x];
                const uint64_t bit = uint64_t(1) << (x & 63);
                const size_t wi = size_t(y) * nw + x / 64;
                if (c >= 0) valid[wi] |= bit;
                if (x + 1 >= w || sms[size_t(y) * w + x + 1] == c) eqr[wi] |= bit;
                if (y + 1 < h && sms[size_t(y + 1) * w + x] == c) eqd[wi] |= bit;
            }
        auto from_right = [&](const uint64_t* r, int i, int s2) {
            uint64_t v = r[i] >> s2;
            if (i + 1 < nw) v |= r[i + 1] << (64 - s2);
            else v |= ~uint64_t(0) << (((w - 1) & 63) + 1 - s2 > 63 ? 63 : ((w - 1) & 63) + 1 - s2);
            return v;
        };
        (void)from_right;
        for (int y = 0; y < h; y++) {
            const uint64_t* er = &eqr[size_t(y) * nw];
            for (int i = 0; i < nw; i++) {
                uint64_t v = valid[size_t(y) * nw + i];
                for (int j = 0; j < k - 1; j++) {
                    uint64_t sh = j == 0 ? er[i] : (er[i] >> j) | (i + 1 < nw ? er[i + 1] << (64 - j) : 0);
                    if (i == nw - 1 && j > 0) {
                        const int lastx = (w - 1) & 63;
                        for (int t = 0; t < j; t++)
                            if (lastx - t >= 0) sh |= uint64_t(1) << (lastx - t);
                    }
                    v &= sh;
                }
                hk[size_t(y) * nw + i] = v;
            }
        }
        for (int y = 0; y < h; y++)
            for (int i = 0; i < nw; i++) {
                uint64_t v = hk[size_t(y) * nw + i];
                for (int j = 1; j < k && y + j < h; j++) v &= hk[size_t(y + j) * nw + i] & eqd[size_t(y + j - 1) * nw + i];
                u[size_t(y) * nw + i] = v;
            }
        for (int y = 0; y < h; y++)
            for (int i = 0; i < nw; i++) {
                uint64_t v = 0;
                const uint64_t* r = &u[size_t(y) * nw];
                for (int j = 0; j < k; j++) v |= j == 0 ? r[i] : (r[i] << j) | (i > 0 ? r[i - 1] >> (64 - j) : 0);
                d[size_t(y) * nw + i] = v & (i == nw - 1 ? last : ~uint64_t(0));
            }
        Mask o(n(), 0);
        for (int y = 0; y < h; y++)
            for (int i = 0; i < nw; i++) {
                uint64_t v = 0;
                for (int j = 0; j < k && y - j >= 0; j++) v |= d[size_t(y - j) * nw + i];
                while (v) {
                    const int bit = __builtin_ctzll(v);
                    v &= v - 1;
                    o[size_t(y) * w + i * 64 + bit] = 1;
                }
            }
        return o;
    }
    Mask run_of(const Mask& m, int axis) const {
        Mask o(n(), 0);
        auto at = [&](int y, int x) -> bool { return y >= 0 && y < h && x >= 0 && x < w && m[size_t(y) * w + x]; };
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (!m[size_t(y) * w + x]) continue;
                auto s = [&](int k) { return axis == 0 ? at(y + k, x) : at(y, x + k); };
                o[size_t(y) * w + x] = (s(-2) && s(-1)) || (s(-1) && s(1)) || (s(1) && s(2));
            }
        return o;
    }
};

Lv md_of_sms(int c) {
    Lv m{SMS_TO_MD[c & 3], SMS_TO_MD[(c >> 2) & 3], SMS_TO_MD[(c >> 4) & 3]};
    if (m == Lv{0, 0, 7}) m.g = 2;
    else if (m == Lv{0, 7, 0}) m.r = 2, m.b = 1;
    else if (m == Lv{0, 5, 0}) m.r = 1;
    else if (m == Lv{0, 0, 5}) m.g = 1;
    return m;
}
double luma(Lv m) { return 0.299 * DAC[m.r] + 0.587 * DAC[m.g] + 0.114 * DAC[m.b]; }
Lv lighter(Lv m) {
    const int top = std::max({m.r, m.g, m.b});
    if (top == 7) {
        int order[3] = {0, 1, 2};
        std::stable_sort(order, order + 3, [&](int a, int b) { return m[a] > m[b]; });
        Lv o = m;
        o[order[1]] = std::min(7, o[order[1]] + 1);
        return o;
    }
    Lv o;
    for (int i = 0; i < 3; i++) o[i] = (m[i] > 0 || top == 0) ? std::min(7, m[i] + 1) : 0;
    return o;
}
Lv darker(Lv m) {
    Lv o;
    for (int i = 0; i < 3; i++) o[i] = m[i] > 0 ? std::max(m[i] > 1 ? 1 : 0, m[i] - 1) : 0;
    return o;
}
Lv step(Lv m, int t) {
    for (int k = 0; k < std::abs(t); k++) {
        const Lv nx = t > 0 ? lighter(m) : darker(m);
        if (std::max({nx.r, nx.g, nx.b}) == 0 && std::max({m.r, m.g, m.b}) > 0) break;
        m = nx;
    }
    return m;
}
Lv toward(Lv m, Lv to) {
    int maxd = 0;
    for (int i = 0; i < 3; i++) maxd = std::max(maxd, std::abs(m[i] - to[i]));
    Lv o;
    for (int i = 0; i < 3; i++) {
        const int v = m[i], t = to[i];
        const int sg = (t > v) - (t < v);
        const int a = (std::abs(t - v) >= 2 || maxd < 2) ? 1 : 0;
        const int b = int(pyround(std::abs(t - v) * 0.34));
        o[i] = v + sg * std::max(a, b);
    }
    return o;
}

void unique_counts(const Grid& v, const Mask* sel, std::vector<int>& vals, std::vector<int>& counts) {
    std::map<int, int> c;
    for (size_t i = 0; i < v.size(); i++)
        if (!sel || (*sel)[i]) c[v[i]]++;
    vals.clear(), counts.clear();
    for (auto& [k, n] : c) vals.push_back(k), counts.push_back(n);
}
int argmax_first(const std::vector<int>& a) {
    int b = 0;
    for (int i = 1; i < int(a.size()); i++)
        if (a[size_t(i)] > a[size_t(b)]) b = i;
    return b;
}

int biggest(const Mask& m0, int h, int w) {
    Mask m = m0;
    int best = 0;
    std::vector<std::pair<int, int>> st;
    for (int y0 = 0; y0 < h; y0++)
        for (int x0 = 0; x0 < w; x0++) {
            if (!m[size_t(y0) * w + x0]) continue;
            m[size_t(y0) * w + x0] = 0;
            st.assign(1, {y0, x0});
            int n = 0;
            while (!st.empty()) {
                auto [y, x] = st.back();
                st.pop_back();
                n++;
                const int q[4][2] = {{y - 1, x}, {y + 1, x}, {y, x - 1}, {y, x + 1}};
                for (auto& p : q)
                    if (p[0] >= 0 && p[0] < h && p[1] >= 0 && p[1] < w && m[size_t(p[0]) * w + p[1]]) {
                        m[size_t(p[0]) * w + p[1]] = 0;
                        st.push_back({p[0], p[1]});
                    }
            }
            best = std::max(best, n);
        }
    return best;
}

struct Blobs {
    Mask g;
    std::vector<double> nx, ny;
    Grid lab;
};

Blobs blobs(const E& E_, const Grid& sms, const std::set<int>& skip) {
    const int h = E_.h, w = E_.w;
    const size_t n = E_.n();
    uint64_t skipm = 0;
    for (int c : skip)
        if (c >= 0 && c < 64) skipm |= uint64_t(1) << c;
    Grid lab(n, -1);
    Mask ok(n), core(n, 0);
    for (size_t i = 0; i < n; i++) ok[i] = sms[i] >= 0 && !((skipm >> sms[i]) & 1);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const size_t i = size_t(y) * w + x;
            if (!ok[i]) continue;
            const int c = sms[i];
            core[i] = y > 0 && y + 1 < h && x > 0 && x + 1 < w && sms[i - size_t(w)] == c && sms[i + size_t(w)] == c && sms[i - 1] == c &&
                      sms[i + 1] == c;
            if (core[i]) lab[i] = int(i);
        }
    auto edge = [&](size_t p, size_t q) { return core[p] && core[q] && sms[p] == sms[q]; };
    auto nbrs = [&](size_t p, size_t* q) {
        const int y = int(p) / w, x = int(p) % w;
        int k = 0;
        if (y > 0) q[k++] = p - size_t(w);
        if (y + 1 < h) q[k++] = p + size_t(w);
        if (x > 0) q[k++] = p - 1;
        if (x + 1 < w) q[k++] = p + 1;
        return k;
    };
    std::vector<uint8_t> emask(n, 0);
    const ptrdiff_t off[4] = {-ptrdiff_t(w), ptrdiff_t(w), -1, 1};
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const size_t p = size_t(y) * w + x;
            if (!core[p]) continue;
            uint8_t e = 0;
            if (y > 0 && edge(p, p - size_t(w))) e |= 1;
            if (y + 1 < h && edge(p, p + size_t(w))) e |= 2;
            if (x > 0 && edge(p, p - 1)) e |= 4;
            if (x + 1 < w && edge(p, p + 1)) e |= 8;
            emask[p] = e;
        }
    {
        std::vector<size_t> changed, next;
        for (size_t i = 0; i < n; i++)
            if (core[i]) changed.push_back(i);
        Grid nw = lab;
        std::vector<uint8_t> mark(n, 0);
        for (int round = 0; round < 48 && !changed.empty(); round++) {
            next.clear();
            for (size_t p : changed) {
                const int lp = lab[size_t(p)];
                for (uint8_t e = emask[p]; e; e &= uint8_t(e - 1)) {
                    const size_t qj = size_t(ptrdiff_t(p) + off[__builtin_ctz(e)]);
                    if (lp <= nw[qj]) continue;
                    nw[qj] = lp;
                    if (!mark[qj]) mark[qj] = 1, next.push_back(qj);
                }
            }
            for (size_t qq : next) lab[qq] = nw[qq], mark[qq] = 0;
            changed.swap(next);
        }
    }
    std::vector<int> badl;
    for (size_t p = 0; p < n; p++)
        for (uint8_t e = emask[p]; e; e &= uint8_t(e - 1)) {
            const size_t qj = size_t(ptrdiff_t(p) + off[__builtin_ctz(e)]);
            if (lab[qj] != lab[p]) badl.push_back(lab[p]), badl.push_back(lab[qj]);
        }
    for (int round = 0; round < 2; round++) {
        Grid nw = lab;
        size_t q[4];
        for (size_t p = 0; p < n; p++) {
            if (lab[p] >= 0 || !ok[p]) continue;
            const int k = nbrs(p, q);
            for (int j = 0; j < k; j++)
                if (sms[q[j]] == sms[p]) nw[p] = std::max(nw[p], lab[q[j]]);
        }
        lab.swap(nw);
    }
    std::vector<int> id(n, -1);
    struct St {
        int cnt = 0, y0, y1 = -1, x0, x1 = -1;
        bool good = false;
    };
    std::vector<St> st;
    for (size_t i = 0; i < n; i++) {
        const int l = lab[i];
        if (l < 0) continue;
        if (id[size_t(l)] < 0) {
            id[size_t(l)] = int(st.size());
            St s0;
            s0.y0 = h, s0.x0 = w;
            st.push_back(s0);
        }
        St& s = st[size_t(id[size_t(l)])];
        const int y = int(i) / w, x = int(i) % w;
        s.cnt++;
        s.y0 = std::min(s.y0, y), s.y1 = std::max(s.y1, y), s.x0 = std::min(s.x0, x), s.x1 = std::max(s.x1, x);
    }
    for (St& s : st) {
        const int bh = s.y1 - s.y0 + 1, bw = s.x1 - s.x0 + 1, c = s.cnt;
        s.good = c >= 12 && c <= 160 && bh >= 4 && bh <= 20 && bw >= 4 && bw <= 20 && s.y0 > 0 && s.x0 > 0 && s.y1 < h - 1 && s.x1 < w - 1 &&
                 c * 2 >= bh * bw && c * 20 < bh * bw * 19;
    }
    for (int b : badl) {
        const size_t l = b >= 0 ? size_t(b) : n - 1;
        if (id[l] >= 0) st[size_t(id[l])].good = false;
    }
    Blobs o;
    o.g.assign(n, 0), o.nx.assign(n, NAN), o.ny.assign(n, NAN), o.lab.assign(n, -1);
    for (size_t i = 0; i < n; i++) {
        const int l = lab[i];
        if (l < 0) continue;
        const St& s = st[size_t(id[size_t(l)])];
        if (!s.good) continue;
        const int y = int(i) / w, x = int(i) % w;
        o.g[i] = 1;
        o.ny[i] = (double(y) - double(s.y0 + s.y1) / 2.0) / std::max(1.0, double(s.y1 - s.y0) / 2.0);
        o.nx[i] = (double(x) - double(s.x0 + s.x1) / 2.0) / std::max(1.0, double(s.x1 - s.x0) / 2.0);
        o.lab[i] = l;
    }
    return o;
}

void bricks_texture(const E& E_, const Grid& sms, Img& out, const Lv* md, const std::set<int>& keep, int back) {
    const int h = E_.h, w = E_.w;
    Mask seen(E_.n(), 0);
    std::set<int> cols;
    for (size_t i = 0; i < E_.n(); i++)
        if (sms[i] >= 0 && sms[i] != back) cols.insert(sms[i]);
    std::vector<std::pair<int, int>> st, pts;
    for (int c : cols) {
        if (keep.count(c) || luma(md[c]) < 60 || luma(md[c]) >= 235) continue;
        auto m = [&](int y, int x) { return sms[size_t(y) * w + x] == c; };
        for (int y0 = 0; y0 < h; y0++)
            for (int x0 = 0; x0 < w; x0++) {
                if (!m(y0, x0) || seen[size_t(y0) * w + x0]) continue;
                st.assign(1, {y0, x0});
                pts.clear();
                seen[size_t(y0) * w + x0] = 1;
                while (!st.empty() && pts.size() <= 260) {
                    auto [y, x] = st.back();
                    st.pop_back();
                    pts.push_back({y, x});
                    const int q[4][2] = {{y + 1, x}, {y - 1, x}, {y, x + 1}, {y, x - 1}};
                    for (auto& p : q)
                        if (p[0] >= 0 && p[0] < h && p[1] >= 0 && p[1] < w && m(p[0], p[1]) && !seen[size_t(p[0]) * w + p[1]]) {
                            seen[size_t(p[0]) * w + p[1]] = 1;
                            st.push_back({p[0], p[1]});
                        }
                }
                if (pts.size() > 240) continue;
                int ya = h, yb = -1, xa = w, xb = -1;
                for (auto [y, x] : pts) ya = std::min(ya, y), yb = std::max(yb, y), xa = std::min(xa, x), xb = std::max(xb, x);
                const int bw = xb - xa + 1, bh = yb - ya + 1;
                if (!(6 <= bw && bw <= 24 && 3 <= bh && bh <= 10 && bw > bh) || double(pts.size()) < 0.85 * bw * bh) continue;
                std::vector<int> ring;
                if (yb + 1 < h)
                    for (int x = xa; x <= xb; x++) ring.push_back(sms[size_t(yb + 1) * w + x]);
                if (xb + 1 < w)
                    for (int y = ya; y <= yb; y++) ring.push_back(sms[size_t(y) * w + xb + 1]);
                if (ring.empty()) continue;
                std::map<int, int> rc;
                for (int v : ring) rc[v]++;
                int mort = 0, mc = -1;
                for (auto& [v, k] : rc)
                    if (k > mc) mort = v, mc = k;
                if (mort < 0 || mort == back || double(mc) < 0.6 * double(ring.size()) || luma(md[mort]) >= luma(md[c])) continue;
                int v = ((xa / 8) % 2) + 2 * ((ya / 4) % 4);
                v = (v + c) % 8;
                static const int tones[8] = {0, -1, 0, 1, 0, -1, 0, 0};
                const int tone = tones[v];
                std::vector<std::pair<int, int>> pits, chip;
                if (bw >= 8 && bh >= 4) {
                    static const double spots[8][2] = {{0.25, 0.5}, {0.7, 0.3}, {0.45, 0.7}, {0.15, 0.3}, {0.6, 0.6}, {0.8, 0.5}, {0.35, 0.4}, {0.55, 0.5}};
                    std::vector<int> ks;
                    switch (v) {
                    case 0: ks = {v}; break;
                    case 1: ks = {v, (v + 3) % 8}; break;
                    case 2: break;
                    case 3: ks = {v}; break;
                    case 4: ks = {(v + 5) % 8}; break;
                    case 5: ks = {v, (v + 1) % 8}; break;
                    case 6: break;
                    default: ks = {v}; break;
                    }
                    for (int k : ks) {
                        const double fx = spots[k][0], fy = spots[k][1];
                        const int px = xa + 2 + int(fx * (bw - 5));
                        const int py = ya + 2 + int(fy * std::max(0, bh - 4));
                        pits.push_back({py, px}), pits.push_back({py, px + 1});
                    }
                }
                if (bw >= 8 && bh >= 4 && v % 2 == 0) {
                    static const double cf[4] = {0.2, 0.55, 0.75, 0.35};
                    const int cx = xa + 2 + int(cf[v / 2] * (bw - 5));
                    chip = {{ya + 1, cx}, {ya + 1, cx + 1}};
                }
                auto cur_of = [&](int y, int x) {
                    const uint8_t* p = out.at(x, y);
                    return Lv{dac_level(p[0]), dac_level(p[1]), dac_level(p[2])};
                };
                for (auto [y, x] : pts)
                    if (tone) out.set_rgb(x, y, lv_rgb(step(cur_of(y, x), tone)));
                std::vector<std::pair<std::pair<int, int>, int>> marks;
                for (auto q : pits) marks.push_back({q, -1});
                for (auto q : chip) marks.push_back({q, 1});
                for (auto& [q, t] : marks) {
                    const int y = q.first, x = q.second;
                    if (ya < y && y < yb && xa < x && x < xb && m(y, x)) out.set_rgb(x, y, lv_rgb(step(cur_of(y, x), t)));
                }
            }
    }
}

void cave_floor(const Grid& sms, Img& out, int h, int w, int back) {
    static const bool old = getenv("AK_CAVE_FLOOR_OLD") != nullptr;
    if (old) return;
    const int hole_c = sms_of_rgb(rgb3(85, 0, 0)), rock_c = sms_of_rgb(rgb3(170, 85, 0));
    if (back != hole_c) return;
    static const Lv kRock[5] = {{3, 1, 0}, {4, 1, 0}, {5, 2, 0}, {6, 3, 0}, {7, 4, 1}};
    auto is_rock = [&](int ty, int tx) {
        if (ty * 8 + 8 > h || tx * 8 + 8 > w) return false;
        bool r = false, o = false;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                const int c = sms[size_t(ty * 8 + y) * w + tx * 8 + x];
                if (c == rock_c) r = true;
                else if (c == hole_c) o = true;
                else return false;
            }
        return r && o;
    };
    for (int ty = 0; ty < h / 8; ty += 2)
        for (int tx = 0; tx < w / 8; tx++) {
            if (!is_rock(ty, tx)) continue;
            const int rows = is_rock(ty + 1, tx) ? 16 : 8;
            bool hole[16][8], dash[16][8];
            for (int by = 0; by < rows; by++)
                for (int x = 0; x < 8; x++) hole[by][x] = sms[size_t(ty * 8 + by) * w + tx * 8 + x] == hole_c;
            for (int by = 0; by < rows; by++)
                for (int x = 0; x < 8; x++) dash[by][x] = hole[by][x] && ((x > 0 && hole[by][x - 1]) || (x < 7 && hole[by][x + 1]));
            for (int by = 0; by < rows; by++)
                for (int x = 0; x < 8; x++) {
                    if (hole[by][x]) continue;
                    int t = 0;
                    if (by > 0 && dash[by - 1][x]) t++;
                    if (by + 1 < rows && dash[by + 1][x]) t--;
                    if (by == 0) t += 2;
                    if (by >= rows - 4) t--;
                    if (by == rows - 1) t--;
                    out.set_rgb(tx * 8 + x, ty * 8 + by, lv_rgb(kRock[std::clamp(t, -2, 2) + 2]));
                }
        }
}

}

Img enhance_bg(const Img& im) {
    const int h = im.h, w = im.w;
    E E_{h, w};
    const size_t n = E_.n();
    Grid sms(n, -1);
    for (size_t i = 0; i < n; i++) {
        const uint8_t* p = &im.px[i * 4];
        if (p[3] >= 128) sms[i] = sms_of_rgb(rgb3(p[0], p[1], p[2]));
    }
    Img out = im;
    std::vector<int> vals, counts;
    auto present_of = [&] {
        std::set<int> s;
        for (int v : sms)
            if (v >= 0) s.insert(v);
        return std::vector<int>(s.begin(), s.end());
    };
    std::vector<int> present = present_of();
    if (present.empty()) return out;
    Lv md[64];
    for (int c = 0; c < 64; c++) md[c] = md_of_sms(c);
    auto L = [&](int c) { return luma(md[c]); };
    auto I = [&](int y, int x) { return size_t(y) * w + x; };
    Mask posmask(n);
    for (size_t i = 0; i < n; i++) posmask[i] = sms[i] >= 0;
    auto most_common = [&] {
        unique_counts(sms, &posmask, vals, counts);
        return vals[size_t(argmax_first(counts))];
    };
    Mask shined(n, 0);
    {
        std::set<int> skip = {most_common()};
        for (int c : present)
            if (L(c) >= 200 || L(c) < 60) skip.insert(c);
        const Mask O2pre = E_.opening_all(sms, 2);
        uint64_t has_thin = 0;
        for (size_t i = 0; i < n; i++)
            if (sms[i] >= 0 && !O2pre[i]) has_thin |= uint64_t(1) << sms[i];
        Grid trial = sms;
        Mask cand(n, 0);
        auto nb_at = [&](size_t i, int d) {
            const int y = int(i) / w, x = int(i) % w;
            switch (d) {
            case 0: return y > 0 ? sms[i - size_t(w)] : -1;
            case 1: return y + 1 < h ? sms[i + size_t(w)] : -1;
            case 2: return x > 0 ? sms[i - 1] : -1;
            default: return x + 1 < w ? sms[i + 1] : -1;
            }
        };
        std::vector<size_t> tpx;
        for (int s_ : present) {
            if (L(s_) < 200 || !((has_thin >> s_) & 1)) continue;
            tpx.clear();
            for (size_t i = 0; i < n; i++)
                if (sms[i] == s_ && !O2pre[i]) tpx.push_back(i);
            for (int c : present) {
                if (skip.count(c) || c == s_) continue;
                std::vector<size_t> k;
                for (size_t i : tpx) {
                    bool all = true, any = false;
                    for (int d = 0; d < 4; d++) {
                        const int v = nb_at(i, d);
                        all &= v == c || v == s_;
                        any |= v == c;
                    }
                    if (all && any) k.push_back(i);
                }
                if (k.size() >= 4)
                    for (size_t i : k) trial[i] = c, cand[i] = 1;
            }
        }
        if (std::find(cand.begin(), cand.end(), 1) != cand.end()) {
            const Blobs b = blobs(E_, trial, skip);
            for (size_t i = 0; i < n; i++) {
                if (!cand[i] || !b.g[i]) continue;
                const int y = int(i) / w, x = int(i) % w;
                int near = 0;
                for (int dy = -2; dy <= 2; dy++)
                    for (int dx = -2; dx <= 2; dx++) {
                        const int yy = y - dy, xx = x - dx;
                        if (yy >= 0 && yy < h && xx >= 0 && xx < w) near += cand[size_t(yy) * w + xx];
                    }
                shined[i] = near >= 3;
            }
            for (size_t i = 0; i < n; i++)
                if (shined[i]) sms[i] = trial[i];
        }
        present = present_of();
    }
    const Mask O2 = E_.opening_all(sms, 2), O3 = E_.opening_all(sms, 3), O5 = E_.opening_all(sms, 5);
    const Grid n_up = E_.edge(sms, -1, 0), n_dn = E_.edge(sms, 1, 0), n_lf = E_.edge(sms, 0, -1), n_rt = E_.edge(sms, 0, 1);
    const Grid d1 = E_.edge(sms, -1, -1), d2 = E_.edge(sms, -1, 1), d3 = E_.edge(sms, 1, -1), d4 = E_.edge(sms, 1, 1);
    Mask chk(n);
    for (size_t i = 0; i < n; i++)
        chk[i] = n_up[i] == n_dn[i] && n_up[i] == n_lf[i] && n_up[i] == n_rt[i] && n_up[i] != sms[i] && sms[i] >= 0 && n_up[i] >= 0 &&
                 d1[i] == sms[i] && d2[i] == sms[i] && d3[i] == sms[i] && d4[i] == sms[i];
    std::vector<int> blend_a(n, -1), blend_b(n, -1);
    std::vector<size_t> blend_order;
    Mask region(n, 0);
    std::map<size_t, int> speck;
    auto chk_at = [&](int y, int x) { return y >= 0 && y < h && x >= 0 && x < w && chk[I(y, x)]; };
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (!chk[I(y, x)]) continue;
            const int a = sms[I(y, x)], b = n_up[I(y, x)];
            const bool lone = !(chk_at(y - 1, x - 1) || chk_at(y - 1, x + 1) || chk_at(y + 1, x - 1) || chk_at(y + 1, x + 1));
            if (lone) {
                speck[I(y, x)] = b;
                continue;
            }
            const int q[5][2] = {{y, x}, {y - 1, x}, {y + 1, x}, {y, x - 1}, {y, x + 1}};
            for (auto& p : q) {
                const int yy = p[0], xx = p[1];
                if (yy >= 0 && yy < h && xx >= 0 && xx < w && (sms[I(yy, xx)] == a || sms[I(yy, xx)] == b)) {
                    const size_t j = I(yy, xx);
                    if (blend_a[j] < 0) blend_order.push_back(j);
                    blend_a[j] = a, blend_b[j] = b;
                    region[j] = 1;
                }
            }
        }
    std::set<int> keep;
    const int common = most_common();
    keep.insert(common);
    int darkest = present[0];
    for (int c : present)
        if (L(c) < L(darkest)) darkest = c;
    if (L(darkest) < 60) keep.insert(darkest);
    Grid up = n_up, down = n_dn, left = n_lf, right = n_rt;
    {
        std::vector<uint64_t> inside(n, 0);
        for (int ty = 0; ty < h; ty += 8)
            for (int tx = 0; tx < w; tx += 8) {
                uint64_t cs = 0;
                for (int y = ty; y < std::min(h, ty + 8); y++)
                    for (int x = tx; x < std::min(w, tx + 8); x++)
                        if (sms[I(y, x)] >= 0) cs |= uint64_t(1) << sms[I(y, x)];
                for (int y = ty; y < std::min(h, ty + 8); y++)
                    for (int x = tx; x < std::min(w, tx + 8); x++) inside[I(y, x)] = cs;
            }
        Mask field(n, 0);
        for (int ty = 0; ty < h; ty += 8)
            for (int tx = 0; tx < w; tx += 8) {
                std::map<int, int> c;
                int size = 0;
                for (int y = ty; y < std::min(h, ty + 8); y++)
                    for (int x = tx; x < std::min(w, tx + 8); x++) {
                        size++;
                        if (sms[I(y, x)] >= 0) c[sms[I(y, x)]]++;
                    }
                if (c.empty()) continue;
                int c_ = 0, best = -1;
                for (auto& [v, k] : c)
                    if (k > best) c_ = v, best = k;
                if (best * 2 < size) continue;
                const Lv g_ = md_of_sms(c_);
                if (g_.g > g_.r && g_.g > g_.b)
                    for (int y = ty; y < std::min(h, ty + 8); y++)
                        for (int x = tx; x < std::min(w, tx + 8); x++) field[I(y, x)] = sms[I(y, x)] == c_;
            }
        auto own = [&](const Grid& nb, size_t i) { return nb[i] >= 0 && ((inside[i] >> std::clamp(nb[i], 0, 63)) & 1); };
        Grid* nbs[4] = {&up, &down, &left, &right};
        for (int k = 0; k < 4; k++) {
            Grid& nb = *nbs[k];
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    const size_t i = I(y, x);
                    const bool edge = k == 0 ? y % 8 == 0 : k == 1 ? y % 8 == 7 : k == 2 ? x % 8 == 0 : x % 8 == 7;
                    if (edge && (!own(nb, i) || field[i]) && sms[i] >= 0) nb[i] = sms[i];
                }
        }
    }
    std::vector<double> lum(n, -1.0);
    for (size_t i = 0; i < n; i++)
        if (sms[i] >= 0) lum[i] = L(sms[i]);
    Mask lit(n), shade(n), bev_lit(n, 0), bev_sh(n, 0);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const size_t i = I(y, x);
            const double lup = lum[I(std::max(0, y - 1), x)], lleft = lum[I(y, std::max(0, x - 1))];
            lit[i] = (up[i] != sms[i] && lup < lum[i]) || (left[i] != sms[i] && lleft < lum[i]);
            shade[i] = (down[i] != sms[i] || right[i] != sms[i]) && !lit[i];
            if (L(darkest) < 60) {
                bev_lit[i] = up[i] == darkest || left[i] == darkest;
                bev_sh[i] = (down[i] == darkest || right[i] == darkest) && !bev_lit[i];
            }
        }
    int back = -1;
    Blobs bl;
    bl.g.assign(n, 0), bl.nx.assign(n, NAN), bl.ny.assign(n, NAN), bl.lab.assign(n, -1);
    Mask texture(n, 0), spot(n, 0);
    Grid tone_add(n, 0);
    std::map<std::tuple<int, int, int>, Lv> calm;
    std::set<int> whites, golds = {15, 11};
    back = common;
    for (int c : present)
        if (L(c) >= 230) whites.insert(c);
    {
        std::set<int> sk = keep;
        sk.insert(whites.begin(), whites.end());
        sk.insert(golds.begin(), golds.end());
        for (int c : present)
            if (L(c) >= 200 || L(c) < 60) sk.insert(c);
        bl = blobs(E_, sms, sk);
        bool any_shined = false;
        for (size_t i = 0; i < n; i++) any_shined |= shined[i];
        if (any_shined) {
            std::set<int> ids;
            for (size_t i = 0; i < n; i++)
                if (shined[i] && bl.lab[i] >= 0) ids.insert(bl.lab[i]);
            for (size_t i = 0; i < n; i++) spot[i] = bl.lab[i] >= 0 && ids.count(bl.lab[i]);
        }
        const Mask& zmask = region;
        auto op3c = [&](int c, size_t i) { return sms[i] == c && O3[i]; };
        auto thin2c = [&](int c, size_t i) { return sms[i] == c && !O2[i]; };
        auto op5c = [&](int c, size_t i) { return sms[i] == c && O5[i]; };
        for (int ty = 0; ty < h; ty += 8)
            for (int tx = 0; tx < w; tx += 8) {
                const int th = std::min(8, h - ty), tw = std::min(8, w - tx);
                auto t = [&](int y, int x) { return sms[I(ty + y, tx + x)]; };
                auto sumtile = [&](auto f) {
                    int s = 0;
                    for (int y = 0; y < th; y++)
                        for (int x = 0; x < tw; x++) s += f(y, x) ? 1 : 0;
                    return s;
                };
                const int nn = sumtile([&](int y, int x) { return t(y, x) >= 0 && t(y, x) != back; });
                if (nn < 48 || sumtile([&](int y, int x) { return bl.g[I(ty + y, tx + x)] || zmask[I(ty + y, tx + x)]; }) > 0.3 * nn) continue;
                std::set<int> kb = keep;
                kb.erase(back);
                if (sumtile([&](int y, int x) { return kb.count(t(y, x)) > 0; }) > 4) continue;
                auto solid = [&](int y, int x) { return t(y, x) >= 0 && t(y, x) != back && !keep.count(t(y, x)); };
                std::map<int, int> cmap;
                for (int y = 0; y < th; y++)
                    for (int x = 0; x < tw; x++)
                        if (solid(y, x)) cmap[t(y, x)]++;
                std::vector<int> cs, cn;
                for (auto& [v, k] : cmap) cs.push_back(v), cn.push_back(k);
                if (cs.size() < 2) continue;
                std::vector<int> sorted_cn = cn;
                std::sort(sorted_cn.begin(), sorted_cn.end());
                if (sorted_cn[sorted_cn.size() - 2] < 0.08 * nn) continue;
                const int main_ = cs[size_t(argmax_first(cn))];
                bool greens = true;
                for (int c : cs) greens &= md[c].g >= md[c].r && md[c].g > md[c].b;
                if (!greens) continue;
                const int strokes = sumtile([&](int y, int x) { return solid(y, x) && t(y, x) != main_; });
                int thin_sum = 0;
                for (int c : cs)
                    if (c != main_) thin_sum += sumtile([&](int y, int x) { return thin2c(c, I(ty + y, tx + x)) && t(y, x) == c; });
                if (thin_sum < 0.8 * strokes) continue;
                int big = 0;
                for (int c : cs)
                    if (c != main_) {
                        Mask tm(size_t(th) * tw);
                        for (int y = 0; y < th; y++)
                            for (int x = 0; x < tw; x++) tm[size_t(y) * tw + x] = t(y, x) == c;
                        big = std::max(big, biggest(tm, th, tw));
                    }
                if (big > 8) continue;
                auto solid2 = [&](int y, int x) { return t(y, x) >= 0 && t(y, x) != back; };
                int op3sum = 0;
                for (int c : cs)
                    if (c != main_) op3sum += sumtile([&](int y, int x) { return op3c(c, I(ty + y, tx + x)); });
                if (sumtile([&](int y, int x) { return op5c(main_, I(ty + y, tx + x)); }) > 0.1 * nn || op3sum > 0.1 * nn) continue;
                const int cnmax = *std::max_element(cn.begin(), cn.end());
                auto other = [&](int y, int x) { return solid2(y, x) && t(y, x) != main_; };
                bool col_all = false, row_all = false;
                for (int x = 0; x < tw; x++) {
                    bool a = true;
                    for (int y = 0; y < th; y++) a &= other(y, x);
                    col_all |= a;
                }
                for (int y = 0; y < th; y++) {
                    bool a = true;
                    for (int x = 0; x < tw; x++) a &= other(y, x);
                    row_all |= a;
                }
                if (cnmax > 0.85 * nn || col_all || row_all) continue;
                bool lines = false;
                for (int c : cs) {
                    if (c == main_) continue;
                    for (int x = 0; x < tw; x++) {
                        bool a = true;
                        for (int y = 0; y < th; y++) a &= t(y, x) == c;
                        lines |= a;
                    }
                    for (int y = 0; y < th; y++) {
                        bool a = true;
                        for (int x = 0; x < tw; x++) a &= t(y, x) == c;
                        lines |= a;
                    }
                }
                if (lines) continue;
                for (int y = 0; y < th; y++)
                    for (int x = 0; x < tw; x++) texture[I(ty + y, tx + x)] = solid2(y, x);
                std::vector<int> order(cn.size());
                for (size_t i = 0; i < order.size(); i++) order[i] = int(i);
                std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return cn[size_t(a)] < cn[size_t(b)]; });
                const int second = cs[size_t(order[order.size() - 2])];
                const int hi = L(main_) >= L(second) ? main_ : second;
                for (int c : cs) {
                    if (c == hi || whites.count(c) || keep.count(c)) continue;
                    calm[{ty / 8, tx / 8, c}] = toward(md[c], md[hi]);
                }
            }
        bool green[64] = {};
        for (int c : present) {
            const Lv g = md[c];
            green[c] = g.g > g.r && g.g > g.b && c != back && !keep.count(c);
        }
        Mask isg(n), sky(n);
        for (size_t i = 0; i < n; i++) isg[i] = sms[i] >= 0 && green[std::clamp(sms[i], 0, 63)], sky[i] = sms[i] == back;
        auto S = [&](const Mask& m, int y, int x, int dy) { return y - dy >= 0 && y - dy < h && m[I(y - dy, x)]; };
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const size_t i = I(y, x);
                const bool d1_ = S(sky, y, x, 1) && y % 8 >= 1;
                const bool d2_ = S(sky, y, x, 2) && y % 8 >= 2 && S(isg, y, x, 1);
                const bool d3_ = S(sky, y, x, 3) && y % 8 >= 3 && S(isg, y, x, 1) && S(isg, y, x, 2);
                if (isg[i] && d1_) tone_add[i] = 2;
                if (isg[i] && !d1_ && (d2_ || d3_)) tone_add[i] = 1;
            }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const size_t i = I(y, x);
                const int c = sms[i];
                const bool earth = c >= 0 && !isg[i] && !sky[i] && !texture[i] && !whites.count(c) && !golds.count(c) && !keep.count(c);
                const bool u1 = S(isg, y, x, 1) && y % 8 >= 1;
                const bool u2 = S(isg, y, x, 2) && y % 8 >= 2 && (y - 1 >= 0 ? sms[I(y - 1, x)] : -1) == c;
                if (earth && (u1 || u2)) tone_add[i] = -1;
            }
    }
    int bb[64][4];
    for (auto& v : bb) v[0] = h, v[1] = w, v[2] = -1, v[3] = -1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const int c = sms[I(y, x)];
            if (c < 0) continue;
            bb[c][0] = std::min(bb[c][0], y), bb[c][1] = std::min(bb[c][1], x), bb[c][2] = std::max(bb[c][2], y), bb[c][3] = std::max(bb[c][3], x);
        }
    for (int c : present) {
        const int wy0 = std::max(0, bb[c][0] - 2), wx0 = std::max(0, bb[c][1] - 2), wy1 = std::min(h - 1, bb[c][2] + 2), wx1 = std::min(w - 1, bb[c][3] + 2);
        const int wh = wy1 - wy0 + 1, ww = wx1 - wx0 + 1;
        const size_t ln = size_t(wh) * ww;
        auto G = [&](size_t li) { return I(wy0 + int(li) / ww, wx0 + int(li) % ww); };
        auto run_of = [&](const Mask& mk, int axis) {
            Mask o(ln, 0);
            auto at = [&](int y, int x) -> bool { return y >= 0 && y < wh && x >= 0 && x < ww && mk[size_t(y) * ww + x]; };
            for (int y = 0; y < wh; y++)
                for (int x = 0; x < ww; x++) {
                    if (!mk[size_t(y) * ww + x]) continue;
                    auto s2 = [&](int k) { return axis == 0 ? at(y + k, x) : at(y, x + k); };
                    o[size_t(y) * ww + x] = (s2(-2) && s2(-1)) || (s2(-1) && s2(1)) || (s2(1) && s2(2));
                }
            return o;
        };
        Mask m(ln);
        bool any_tex = false;
        for (size_t li = 0; li < ln; li++) {
            const size_t i = G(li);
            m[li] = sms[i] == c, any_tex |= m[li] && texture[i];
        }
        const uint32_t base = lv_rgb(md[c]);
        for (size_t li = 0; li < ln; li++)
            if (m[li]) {
                const size_t i = G(li);
                out.set_rgb(int(i % w), int(i / w), base);
            }
        if (any_tex && L(c) < 230)
            for (size_t li = 0; li < ln; li++) {
                const size_t i = G(li);
                if (m[li] && texture[i]) {
                    const int y = int(i / w), x = int(i % w);
                    auto it = calm.find({y / 8, x / 8, c});
                    const Lv col = it != calm.end() ? it->second : md[c];
                    out.set_rgb(x, y, lv_rgb(step(col, tone_add[i])));
                }
            }
        if (keep.count(c)) continue;
        auto M = [&](int y, int x) { return y >= 0 && y < wh && x >= 0 && x < ww && m[size_t(y) * ww + x]; };
        if (L(c) >= 230) {
            if (std::min({md[c].r, md[c].g, md[c].b}) < 7) continue;
            const Lv g{std::max(md[c].r - 1, 0), std::max(md[c].g - 1, 0), std::max(md[c].b - 1, 0)};
            for (int y = 0; y < wh; y++)
                for (int x = 0; x < ww; x++) {
                    if (!M(y, x)) continue;
                    const bool u_ = M(y - 1, x), d_ = M(y + 1, x), l_ = M(y, x - 1), r_ = M(y, x + 1);
                    const bool wb = (r_ && d_ && M(y + 1, x + 1)) || (l_ && d_ && M(y + 1, x - 1)) || (r_ && u_ && M(y - 1, x + 1)) ||
                                    (l_ && u_ && M(y - 1, x - 1));
                    const size_t i = I(wy0 + y, wx0 + x);
                    if (wb && (!d_ || !r_) && O3[i]) out.set_rgb(wx0 + x, wy0 + y, lv_rgb(g));
                }
            continue;
        }
        Grid tone(ln, 0);
        {
            Mask m1(ln), m2(ln);
            for (size_t li = 0; li < ln; li++) {
                const size_t i = G(li);
                const bool body = m[li] && O3[i];
                const bool bl_ = m[li] && bev_lit[i], bs_ = m[li] && bev_sh[i];
                m1[li] = (body && lit[i]) || bl_;
                m2[li] = ((body && shade[i]) || bs_) && !bl_;
            }
            const Mask r11 = run_of(m1, 1), r10 = run_of(m1, 0);
            for (size_t li = 0; li < ln; li++)
                if (m1[li] && (r11[li] || r10[li])) tone[li] = 1;
            const Mask r21 = run_of(m2, 1), r20 = run_of(m2, 0);
            for (size_t li = 0; li < ln; li++)
                if (m2[li] && (r21[li] || r20[li])) tone[li] = -1;
        }
        {
            Mask low(ln, 0);
            if (L(c) >= 60)
                for (size_t li = 0; li < ln; li++) {
                    const size_t i = G(li);
                    low[li] = m[li] && O5[i] && tone[li] == -1 && down[i] != sms[i];
                }
            const Mask rl = run_of(low, 1);
            for (size_t li = 0; li < ln; li++) low[li] = low[li] && rl[li];
            Mask above(ln, 0);
            for (int y = 0; y < wh; y++)
                for (int x = 0; x < ww; x++) {
                    const size_t li = size_t(y) * ww + x;
                    const bool lowup = y + 1 < wh && low[li + size_t(ww)];
                    above[li] = m[li] && lowup && tone[li] == 0;
                }
            for (size_t li = 0; li < ln; li++)
                if (low[li]) tone[li] = -2;
            const Mask ra = run_of(above, 1);
            for (size_t li = 0; li < ln; li++)
                if (above[li] && ra[li]) tone[li] = -1;
            Mask bc(ln);
            bool any = false;
            for (size_t li = 0; li < ln; li++) bc[li] = m[li] && bl.g[G(li)], any |= bc[li];
            if (any) {
                Grid band(ln, 0);
                for (size_t li = 0; li < ln; li++) {
                    if (!bc[li]) continue;
                    const size_t i = G(li);
                    const double lgt = -(0.55 * bl.nx[i] + 0.85 * bl.ny[i]);
                    if (lgt >= 0.62) band[li] = 1;
                    if (lgt <= -0.5) band[li] = -1;
                    if (lgt <= -1.05) band[li] = -2;
                    const double ax = bl.nx[i] + 0.17, ay = bl.ny[i] + 0.17;
                    const double sd = ax * ax + ay * ay;
                    if (spot[i] && sd <= 0.3) band[li] = 1;
                    if (spot[i] && sd <= 0.08) band[li] = 2;
                }
                for (int t : {1, -2, -1}) {
                    Mask k(ln);
                    for (size_t li = 0; li < ln; li++) k[li] = bc[li] && (t < 0 ? band[li] <= t : band[li] >= t);
                    const Mask r1 = run_of(k, 1), r0 = run_of(k, 0);
                    for (size_t li = 0; li < ln; li++) k[li] = k[li] && (r1[li] || r0[li] || band[li] == 2);
                    for (size_t li = 0; li < ln; li++) {
                        if (!bc[li] || k[li]) continue;
                        if (t == -2 && band[li] == -2) band[li] = -1;
                        else if (t == -1 && band[li] == -1) band[li] = 0;
                        else if (t == 1 && band[li] == 1) band[li] = 0;
                    }
                }
                for (size_t li = 0; li < ln; li++) {
                    if (!bc[li]) continue;
                    tone[li] = band[li] < 0 ? std::min(tone[li], band[li]) : (tone[li] < 0 ? tone[li] : std::max(tone[li], band[li]));
                }
            }
            for (size_t li = 0; li < ln; li++) {
                const size_t i = G(li);
                if (m[li] && !texture[i]) tone[li] += tone_add[i];
                if (m[li] && texture[i]) tone[li] = 0;
                tone[li] = std::clamp(tone[li], -2, 2);
            }
        }
        uint32_t cols[7];
        for (int t = -3; t <= 3; t++) cols[t + 3] = t ? lv_rgb(step(md[c], t)) : 0;
        for (size_t li = 0; li < ln; li++) {
            const int t = tone[li];
            if (!m[li] || !t || t < -3 || t > 3) continue;
            const size_t i = G(li);
            if (!texture[i]) out.set_rgb(int(i % w), int(i / w), cols[t + 3]);
        }
    }
    {
        bricks_texture(E_, sms, out, md, keep, back);
        const int dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        std::vector<Grid> nbs;
        for (auto& d : dirs) nbs.push_back(E_.shifted<int>(sms, d[0], d[1], -1));
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const size_t i = I(y, x);
                const int c = sms[i];
                if (c < 0 || c == back || texture[i]) continue;
                bool lone = true;
                for (auto& nb : nbs) lone &= nb[i] != c;
                if (!lone) continue;
                int b_ = -9, bc_ = 0;
                for (auto& nb : nbs) {
                    int k = 0;
                    for (auto& nb2 : nbs) k += nb2[i] == nb[i];
                    if (k > bc_) b_ = nb[i], bc_ = k;
                }
                if (b_ < 0 || b_ == back || bc_ < 3 || L(c) >= 230 || keep.count(c) || blend_a[i] >= 0 || speck.count(i)) continue;
                out.set_rgb(x, y, lv_rgb(toward(md[c], md[b_])));
            }
    }
    if (L(darkest) < 60) {
        auto Sm = [&](int y, int x) { return sms[I(std::clamp(y, 0, h - 1), std::clamp(x, 0, w - 1))]; };
        std::map<size_t, std::pair<double, uint32_t>> rim;
        const struct {
            int dy, dx;
            double t;
        } ds[4] = {{1, 0, 0.5}, {0, 1, 0.5}, {-1, 0, 0.3}, {0, -1, 0.3}};
        for (auto& d : ds) {
            std::vector<size_t> hits;
            std::set<int> cs;
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    if (sms[I(y, x)] != darkest) continue;
                    const int nb = Sm(y + d.dy, x + d.dx), op = Sm(y - d.dy, x - d.dx);
                    const int s1 = Sm(y + d.dx, x + d.dy), s2 = Sm(y - d.dx, x - d.dy);
                    const int beyond = Sm(y - 2 * d.dy, x - 2 * d.dx);
                    if (op == darkest && nb != darkest && nb >= 0 && s1 == darkest && s2 == darkest &&
                        (beyond == darkest || keep.count(beyond) || beyond < 0)) {
                        hits.push_back(I(y, x));
                        cs.insert(nb);
                    }
                }
            for (int c : cs) {
                if (keep.count(c)) continue;
                Lv col;
                for (int k = 0; k < 3; k++) {
                    const double a = md[darkest][k], b = md[c][k];
                    col[k] = int(pyround(a + (b - a) * d.t));
                }
                const uint32_t rgb = lv_rgb(col);
                for (size_t i : hits) {
                    const int y = int(i / w), x = int(i % w);
                    if (Sm(y + d.dy, x + d.dx) != c) continue;
                    auto it = rim.find(i);
                    if (it == rim.end() || d.t > it->second.first) rim[i] = {d.t, rgb};
                }
            }
        }
        for (auto& [i, v] : rim) out.set_rgb(int(i % w), int(i / w), v.second);
    }
    {
        const int yel = 15, ora = 11, wht = 63, blk = 0;
        auto at = [&](int y, int x) { return sms[I(std::clamp(y, 0, h - 1), std::clamp(x, 0, w - 1))]; };
        struct D {
            int c, dirs[2][2];
            uint32_t col;
        } ds[2] = {{yel, {{-1, 0}, {0, -1}}, lv_rgb({7, 7, 4})}, {ora, {{1, 0}, {0, 1}}, lv_rgb({6, 4, 0})}};
        auto isw = [&](int y, int x) { return y >= 0 && y < h && x >= 0 && x < w && sms[I(y, x)] == wht; };
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (sms[I(y, x)] != yel) continue;
                bool n[4] = {};
                for (int k = 1; k <= 12; k++)
                    n[0] |= isw(y - k, x), n[1] |= isw(y + k, x), n[2] |= isw(y, x - k), n[3] |= isw(y, x + k);
                const bool upy = y > 0 && sms[I(y - 1, x)] == yel;
                if ((n[0] || upy) && n[1] && n[2] && n[3]) out.set_rgb(x, y, lv_rgb(md[yel]));
            }
        for (auto& d : ds)
            for (auto& dd : d.dirs) {
                const int dy = dd[0], dx = dd[1];
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++)
                        if (sms[I(y, x)] == d.c && at(y + dy, x + dx) != d.c && at(y + dy, x + dx) != blk && at(y - dy, x - dx) == d.c &&
                            at(y - 2 * dy, x - 2 * dx) == wht)
                            out.set_rgb(x, y, d.col);
            }
    }
    {
        std::vector<long> ins;
        ins.push_back(common);
        if (keep.count(darkest) && darkest != common) ins.push_back(darkest);
        int bk = -1, best = 1 << 30;
        for (long c : pyset_order(ins)) {
            int cnt = 0;
            for (int v : sms) cnt += v == int(c);
            if (-cnt < best) best = -cnt, bk = int(c);
        }
        auto isb = [&](int y, int x) { return y >= 0 && y < h && x >= 0 && x < w && sms[I(y, x)] == bk; };
        auto isgold = [&](int y, int x) {
            if (y < 0 || y >= h || x < 0 || x >= w) return false;
            const int c = sms[I(y, x)];
            return c == 15 || c == 11 || c == 63;
        };
        const int corners[4][2] = {{-1, -1}, {-1, 1}, {1, -1}, {1, 1}};
        for (auto& cd : corners) {
            const int dy = cd[0], dx = cd[1];
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    const int c = sms[I(y, x)];
                    if ((c == 15 || c == 11) && isb(y + dy, x) && isb(y, x + dx) && isb(y + dy, x + dx) && isgold(y - 5 * dy, x) &&
                        isgold(y, x - 5 * dx))
                        out.at(x, y)[3] = 1;
                }
        }
    }
    for (auto& [i, b] : speck) {
        const int y = int(i / w), x = int(i % w);
        if (y > 0) {
            const uint8_t* p = out.at(x, y - 1);
            out.set_rgb(x, y, rgb3(p[0], p[1], p[2]));
        } else {
            out.set_rgb(x, y, lv_rgb(md_of_sms(b)));
        }
    }
    {
        Mask seen(n, 0);
        std::vector<size_t> comp, st;
        for (size_t start : blend_order) {
            if (seen[start]) continue;
            const int pa = blend_a[start], pb = blend_b[start];
            comp.clear();
            st.assign(1, start);
            seen[start] = 1;
            while (!st.empty()) {
                const size_t i = st.back();
                st.pop_back();
                comp.push_back(i);
                const int y = int(i / w), x = int(i % w);
                const int q[4][2] = {{y - 1, x}, {y + 1, x}, {y, x - 1}, {y, x + 1}};
                for (auto& p : q) {
                    if (p[0] < 0 || p[0] >= h || p[1] < 0 || p[1] >= w) continue;
                    const size_t j = I(p[0], p[1]);
                    if (seen[j] || blend_a[j] < 0) continue;
                    if (!((blend_a[j] == pa && blend_b[j] == pb) || (blend_a[j] == pb && blend_b[j] == pa))) continue;
                    seen[j] = 1;
                    st.push_back(j);
                }
            }
            int y0 = h, y1 = -1;
            for (size_t i : comp) y0 = std::min(y0, int(i / w)), y1 = std::max(y1, int(i / w));
            int na = 0, nb = 0;
            for (size_t i : comp) {
                const int y = int(i / w), x = int(i % w);
                if (y > 0 && blend_a[I(y - 1, x)] < 0) {
                    const int t = sms[I(y - 1, x)];
                    na += t == pa, nb += t == pb;
                }
            }
            const int first = na > nb ? pa : nb > na ? pb : (luma(md_of_sms(pa)) >= luma(md_of_sms(pb)) ? pa : pb);
            const int other = first == pa ? pb : pa;
            const Lv l1 = md_of_sms(first), l2 = md_of_sms(other);
            for (size_t i : comp) {
                const int y = int(i / w), x = int(i % w);
                const double t = y1 - y0 < 3 ? 0.5 : 0.3 + 0.45 * double(y - y0) / double(y1 - y0);
                Lv o;
                for (int k = 0; k < 3; k++) o[k] = int(pyround(l1[k] + (l2[k] - l1[k]) * t));
                out.set_rgb(x, y, lv_rgb(o));
            }
        }
    }
    {
        const int wc = 63, bcol = 0;
        Mask wm(n);
        for (size_t i = 0; i < n; i++) wm[i] = sms[i] == wc;
        const Mask op4 = E_.opening_all(sms, 4);
        Mask thin(n, 0);
        auto other = [&](int y, int x) {
            if (y < 0 || y >= h || x < 0 || x >= w) return false;
            const int v = sms[size_t(y) * w + x];
            return v != wc && v != bcol && v >= 0;
        };
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const size_t i = size_t(y) * w + x;
                if (!wm[i] || op4[i]) continue;
                bool ok = true;
                for (int dy = -1; dy <= 1 && ok; dy++)
                    for (int dx = -1; dx <= 1 && ok; dx++) ok = !other(y - dy, x - dx);
                thin[i] = ok;
            }
        bool any = false;
        for (uint8_t v : thin) any |= v;
        if (any) {
            for (size_t i = 0; i < n; i++)
                if (thin[i]) out.set_rgb(int(i % w), int(i / w), lv_rgb(md_of_sms(wc)));
            Mask near(n, 0);
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    const Mask s = E_.shifted<uint8_t>(thin, dy, dx, 0);
                    for (size_t i = 0; i < n; i++) near[i] |= s[i];
                }
            for (size_t i = 0; i < n; i++)
                if (near[i] && sms[i] == bcol) out.set_rgb(int(i % w), int(i / w), lv_rgb(md_of_sms(bcol)));
        }
    }
    {
        const int fc = sms_of_rgb(rgb3(0, 170, 0)), cc = sms_of_rgb(rgb3(255, 255, 170)), kc = sms_of_rgb(rgb3(0, 0, 0));
        size_t nf = 0, nc = 0, cnt[64] = {};
        for (int v : sms)
            if (v >= 0) cnt[v]++, nf += v == fc, nc += v == cc;
        int top = -1;
        for (int c = 0; c < 64; c++)
            if (cnt[c] && (top < 0 || cnt[c] > cnt[top])) top = c;
        if (top == kc && nc >= 500 && nf >= 500)
            for (size_t i = 0; i < n; i++)
                if (sms[i] == fc) out.set_rgb(int(i % w), int(i / w), lv_rgb(md_of_sms(fc)));
        cave_floor(sms, out, h, w, top);
    }
    return out;
}

uint32_t md_colour(int c) { return lv_rgb(md_of_sms(c)); }

}
