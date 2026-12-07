#include "artpack.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace render {

namespace {
uint64_t fnv(const uint8_t* p, size_t n, uint64_t h) {
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}
uint32_t mix(uint32_t a, uint32_t b, uint32_t c) {
    uint32_t h = a * 0x9e3779b1u ^ b * 0x85ebca77u ^ c * 0xc2b2ae3du;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    return h ^ (h >> 15);
}
}

uint64_t tile_key(const uint8_t* pattern, const uint8_t* cram16) {
    uint16_t used = 0;
    for (int py = 0; py < 8; py++)
        for (int px = 0; px < 8; px++) {
            int ci = 0;
            for (int k = 0; k < 4; k++) ci |= ((pattern[py * 4 + k] >> (7 - px)) & 1) << k;
            used |= uint16_t(1u << ci);
        }
    uint8_t pal[16];
    for (int i = 0; i < 16; i++) pal[i] = (used >> i) & 1 ? cram16[i] & 63 : 0;
    return fnv(pal, 16, fnv(pattern, 32, 1469598103934665603ull));
}

uint64_t pattern_key(const uint8_t* pattern) {
    return fnv(pattern, 32, 0x84222325cbf29ce4ull);
}

bool ArtPack::load(const std::string& path, std::string* err) {
    index_.clear();
    pixels_.clear();
    materials_.clear();
    backdrops_.clear();
    cache_level_ = -1 << 30;
    has_remap_ = false;
    scale_ = 1;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        if (err) *err = "no art pack " + path;
        return false;
    }
    auto fail = [&](const char* why) {
        fclose(f);
        index_.clear();
        pixels_.clear();
        materials_.clear();
        backdrops_.clear();
        has_remap_ = false;
        scale_ = 1;
        if (err) *err = path + ": " + why;
        return false;
    };
    char magic[4];
    uint32_t n = 0, remap = 0, nmat = 0;
    if (fread(magic, 1, 4, f) != 4 || fread(&n, 4, 1, f) != 1 || fread(&remap, 4, 1, f) != 1) return fail("not an art pack");
    const bool v3 = !memcmp(magic, "AKP3", 4), v2 = v3 || !memcmp(magic, "AKP2", 4);
    if (!v2 && memcmp(magic, "AKP1", 4)) return fail("not an art pack");
    if (v2 && fread(&nmat, 4, 1, f) != 1) return fail("cut short");
    if (v3) {
        uint32_t sc = 0;
        if (fread(&sc, 4, 1, f) != 1) return fail("cut short");
        if (sc != 1 && sc != 2) return fail("a scale that isn't 1 or 2");
        scale_ = int(sc);
    }
    const size_t tpx = size_t(64) * scale_ * scale_;
    if (remap) {
        if (fread(remap_, 4, 64, f) != 64) return fail("cut short");
        has_remap_ = true;
    }
    if (n > 1u << 20 || nmat > 4096) return fail("too big");
    materials_.resize(nmat);
    for (Material& m : materials_) {
        uint32_t d[3];
        if (fread(d, 4, 3, f) != 3 || !d[0] || !d[1] || d[0] > 4096 || d[1] > 4096) return fail("a bad material");
        m.w = int(d[0]), m.h = int(d[1]), m.cell = (d[2] & 0xffff) ? int(d[2] & 0xffff) : 32;
        m.blend = !(d[2] & 0x80000000u);
        m.flow = int(int8_t((d[2] >> 16) & 255));
        m.px.resize(size_t(m.w) * m.h);
        if (fread(m.px.data(), 4, m.px.size(), f) != m.px.size()) return fail("cut short");
    }
    for (uint32_t i = 0; i < n; i++) {
        uint64_t key;
        uint32_t kind = 0, cnt = 1;
        if (fread(&key, 8, 1, f) != 1) return fail("cut short");
        if (v2 && (fread(&kind, 4, 1, f) != 1 || fread(&cnt, 4, 1, f) != 1)) return fail("cut short");
        if (kind == 1) {
            if (cnt >= nmat) return fail("a key for a material that isn't there");
            index_[key] = {1, cnt, 1};
            continue;
        }
        if (!cnt || cnt > 64) return fail("a bad tile");
        const size_t at = pixels_.size();
        pixels_.resize(at + size_t(cnt) * tpx);
        if (fread(&pixels_[at], 4, size_t(cnt) * tpx, f) != size_t(cnt) * tpx) return fail("cut short");
        index_[key] = {0, uint32_t(at), cnt};
    }
    uint32_t nbd = 0;
    const size_t got = v3 ? fread(&nbd, 1, 4, f) : 0;
    if (got != 0 && got != 4) return fail("cut short");
    if (got == 4) {
        const bool bd2 = (nbd & 0x80000000u) != 0, bd3 = (nbd & 0x40000000u) != 0, bd4 = (nbd & 0x20000000u) != 0;
        nbd &= 0x1fffffffu;
        if (nbd > 64) return fail("too many backdrops");
        backdrops_.resize(nbd);
        for (Backdrop& b : backdrops_) {
            uint32_t d[2];
            if (fread(d, 4, 2, f) != 2 || d[1] > 16) return fail("a bad backdrop");
            b.cram = uint8_t(d[0] & 63);
            b.level = uint8_t((d[0] >> 8) & 255);
            b.fill = (d[0] >> 16) & 1;
            if (bd2 && (fread(b.tint, 4, 3, f) != 3 || fread(&b.tint_amount, 4, 1, f) != 1 ||
                        fread(&b.glow, 4, 1, f) != 1))
                return fail("cut short");
            if (bd3 && (fread(&b.fx, 4, 1, f) != 1 || fread(&b.fx_density, 4, 1, f) != 1 ||
                        fread(&b.fx_a, 4, 1, f) != 1 || fread(&b.fx_b, 4, 1, f) != 1))
                return fail("cut short");
            if (bd4 && fread(&b.field, 4, 1, f) != 1) return fail("cut short");
            b.layers.resize(d[1]);
            for (Layer& l : b.layers) {
                uint32_t wh[2];
                int32_t top;
                float fxy[2];
                if (fread(wh, 4, 2, f) != 2 || fread(&top, 4, 1, f) != 1 || fread(fxy, 4, 2, f) != 2 ||
                    fread(&l.flags, 4, 1, f) != 1 || !wh[0] || !wh[1] || wh[0] > 2048 || wh[1] > 1024)
                    return fail("a bad backdrop layer");
                l.w = int(wh[0]), l.h = int(wh[1]), l.top = top, l.fx = fxy[0], l.fy = fxy[1];
                if (bd2 && (fread(&l.dx, 4, 1, f) != 1 || fread(&l.dy, 4, 1, f) != 1)) return fail("cut short");
                l.px.resize(size_t(l.w) * l.h);
                if (fread(l.px.data(), 4, l.px.size(), f) != l.px.size()) return fail("cut short");
                l.row_kind.assign(size_t(l.h), 0);
                for (int y = 0; y < l.h; y++) {
                    int shown = 0;
                    for (int x = 0; x < l.w; x++) shown += (l.px[size_t(y) * l.w + x] >> 24) > 0x80;
                    l.row_kind[size_t(y)] = uint8_t(shown == 0 ? 0 : shown == l.w ? 2 : 1);
                }
            }
        }
    }
    fclose(f);
    return true;
}

ArtPack::Entry ArtPack::find(const uint8_t* pattern, const uint8_t* cram16) const {
    Entry e;
    if (index_.empty()) return e;
    auto it = index_.find(tile_key(pattern, cram16));
    if (it == index_.end()) it = index_.find(pattern_key(pattern));
    if (it == index_.end()) return e;
    if (it->second.kind == 1) e.material = &materials_[it->second.at];
    else e.px = &pixels_[it->second.at], e.variants = it->second.n;
    return e;
}

uint32_t ArtPack::sample(const Material& m, int wx, int wy) const {
    if (!m.blend) {
        return m.px[size_t(((wy % m.h) + m.h) % m.h) * m.w + ((wx % m.w) + m.w) % m.w];
    }
    const float C = float(m.cell * scale_);
    const float fx = (wx + 0.5f) / C - 0.5f, fy = (wy + 0.5f) / C - 0.5f;
    const int cx = int(std::floor(fx)), cy = int(std::floor(fy));
    auto hard = [](float t) {
        t = std::fmin(std::fmax((t - 0.3f) / 0.4f, 0.0f), 1.0f);
        return t * t * (3 - 2 * t);
    };
    const float tx = hard(fx - cx), ty = hard(fy - cy);
    const float r = (mix(uint32_t(wx), uint32_t(wy), 0x51u) & 0xffff) / 65536.0f;
    int ox = 0, oy = 0;
    if (r < (1 - tx) * (1 - ty)) ox = 0, oy = 0;
    else if (r < (1 - tx) * (1 - ty) + tx * (1 - ty)) ox = 1, oy = 0;
    else if (r < (1 - tx) * (1 - ty) + tx * (1 - ty) + (1 - tx) * ty) ox = 0, oy = 1;
    else ox = 1, oy = 1;
    const uint32_t h = mix(uint32_t(cx + ox), uint32_t(cy + oy), 0xa7u);
    const int sx = ((wx + int(h % uint32_t(m.w))) % m.w + m.w) % m.w;
    const int sy = ((wy + int((h >> 16) % uint32_t(m.h))) % m.h + m.h) % m.h;
    return m.px[size_t(sy) * m.w + sx];
}

uint32_t ArtPack::pixel(const Entry& e, int x, int y, int wx, int wy) const {
    if (e.material) return sample(*e.material, wx, wy);
    if (!e.px) return 0;
    const int n = 8 * scale_;
    uint32_t v = 0;
    if (e.variants > 1) v = mix(uint32_t(wx / n), uint32_t(wy / n), 0x3du) % e.variants;
    return e.px[v * n * n + y * n + x];
}

uint32_t ArtPack::variant(const Entry& e, int wx, int wy) const {
    if (e.material || !e.px || e.variants <= 1) return 0;
    const int n = 8 * scale_;
    return mix(uint32_t(wx / n), uint32_t(wy / n), 0x3du) % e.variants;
}

uint32_t ArtPack::colour(uint8_t cram) const {
    if (has_remap_) return remap_[cram & 63] & 0xffffff;
    static const uint8_t lv[4] = {0, 85, 170, 255};
    return (lv[cram & 3] << 16) | (lv[(cram >> 2) & 3] << 8) | lv[(cram >> 4) & 3];
}

}
