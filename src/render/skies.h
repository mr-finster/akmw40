#pragma once
#include <cstdint>

namespace render {

constexpr uint64_t kSkyShared = 0x0101802100000012ull;
constexpr uint64_t sky_own(int level) {
    switch (level) {
        case 1: case 4: case 6: case 9: case 10: case 12: case 13: case 15: case 17: case 32: return 1ull << 0x30;
        case 5: return (1ull << 0x30) | (1ull << 0x38);
        case 11: case 14: return (1ull << 0x30) | (1ull << 0x25);
        case 33: case 34: case 35: return 1ull << 0x01;
        default: return 0;
    }
}
constexpr bool sky_colour(uint8_t cram, int level, bool* own = nullptr) {
    const bool o = (sky_own(level) >> (cram & 63)) & 1;
    if (own) *own = o;
    return o || ((kSkyShared >> (cram & 63)) & 1);
}

template <class T> int sky_table_differs(const T& pack) {
    for (int c = 0; c < 64; c++)
        if ((pack.shared_backdrop(uint8_t(c)) != nullptr) != (((kSkyShared >> c) & 1) != 0)) return c;
    for (int L = 1; L < 64; L++)
        for (int c = 0; c < 64; c++) {
            const auto* b = pack.backdrop(uint8_t(c), L);
            if ((b && b->level == L) != (((sky_own(L) >> c) & 1) != 0)) return L * 64 + c;
        }
    return -1;
}

}
