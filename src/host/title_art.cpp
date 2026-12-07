#include "title_art.h"
#include "seal.h"
#include "title_sealed.h"

namespace title_art {

namespace {
render::TitleArt g_art;
bool g_ok = false;

bool unlz(const std::vector<uint8_t>& in, std::vector<uint8_t>& out, size_t want) {
    out.clear();
    out.reserve(want);
    for (size_t i = 0; i < in.size();) {
        const uint8_t t = in[i++];
        if (t & 0x80) {
            if (i + 2 > in.size()) return false;
            const size_t n = size_t(t & 0x7f) + 3, d = size_t(in[i]) | size_t(in[i + 1]) << 8;
            i += 2;
            if (d == 0 || d > out.size()) return false;
            for (size_t k = 0; k < n; k++) out.push_back(out[out.size() - d]);
        } else {
            const size_t n = size_t(t) + 1;
            if (i + n > in.size()) return false;
            out.insert(out.end(), in.begin() + long(i), in.begin() + long(i + n));
            i += n;
        }
        if (out.size() > want) return false;
    }
    return out.size() == want;
}
}

bool unseal(const std::vector<uint8_t>& rom) {
    g_ok = false;
    g_art = render::TitleArt{};
    if (!title_sealed::kHave) return false;
    const std::vector<uint8_t> block = seal::unscramble(title_sealed::kData, sizeof title_sealed::kData, rom);
    if (seal::tagged_sha1("check:", block) != title_sealed::kCheck) return false;
    std::vector<uint8_t> raw;
    if (!unlz(block, raw, title_sealed::kRawSize)) return false;
    static const int kSets[10][2] = {{0, 0}, {0, 1}, {1, 0}, {1, 1}, {2, 0}, {2, 1}, {3, 0}, {3, 1}, {4, 0}, {4, 1}};
    size_t i = 0;
    for (const auto& s : kSets)
        for (int p = 0; p < 5; p++) {
            const int w = render::kTitlePanel[p][2] - render::kTitlePanel[p][0];
            const int h = render::kTitlePanel[p][3] - render::kTitlePanel[p][1];
            if (i >= raw.size()) return false;
            const int n = raw[i++];
            if (i + size_t(n) * 3 + size_t(w * h) > raw.size()) return false;
            uint32_t pal[256] = {};
            for (int c = 0; c < n; c++, i += 3) pal[c] = uint32_t(raw[i]) << 16 | uint32_t(raw[i + 1]) << 8 | raw[i + 2];
            std::vector<uint32_t>& px = g_art.px[s[0]][s[1]][p];
            px.resize(size_t(w * h));
            for (int k = 0; k < w * h; k++) px[size_t(k)] = pal[raw[i++]];
        }
    g_ok = i == raw.size();
    if (!g_ok) g_art = render::TitleArt{};
    return g_ok;
}

const render::TitleArt* get() { return g_ok ? &g_art : nullptr; }

}
