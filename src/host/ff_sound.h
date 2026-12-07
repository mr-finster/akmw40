#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace ffsound {

constexpr int kSpeed = 4;

inline bool old() {
    static const bool o = getenv("AK_FF_SOUND_OLD") != nullptr;
    return o;
}

inline void squeeze(std::vector<int16_t>& s, int n) {
    const size_t in = s.size() / 2;
    if (in == 0 || n <= 1) return;
    const size_t out = std::max<size_t>(1, in / size_t(n));
    for (size_t k = 0; k < out; k++) {
        int l = 0, r = 0, c = 0;
        for (size_t j = k * in / out; j < (k + 1) * in / out; j++) l += s[2 * j], r += s[2 * j + 1], c++;
        c = std::max(c, 1);
        s[2 * k] = int16_t(l / c * 7 / 8), s[2 * k + 1] = int16_t(r / c * 7 / 8);
    }
    s.resize(2 * out);
}

}
