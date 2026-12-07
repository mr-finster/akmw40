#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include "ak_syms.h"

namespace render {

inline bool rom_text_font(const std::vector<uint8_t>& rom, uint8_t out[64 * 8]) {
    size_t o = sym::rom_tiles_4bppCharacters;
    uint8_t t[64 * 32] = {};
    for (int plane = 0; plane < 4; plane++) {
        size_t de = size_t(plane);
        for (int guard = 0; guard < 4096; guard++) {
            if (o >= rom.size()) return false;
            const uint8_t a = rom[o++];
            if (a == 0) break;
            const int n = a & 0x7f;
            for (int i = 0; i < n; i++) {
                if (o >= rom.size()) return false;
                if (de < sizeof t) t[de] = rom[o];
                if (a & 0x80) o++;
                de += 4;
            }
            if (!(a & 0x80)) o++;
        }
    }
    for (int g = 0; g < 64; g++)
        for (int r = 0; r < 8; r++) {
            uint8_t row = 0;
            const uint8_t* b = &t[g * 32 + r * 4];
            for (int x = 0; x < 8; x++) {
                const int c = ((b[0] >> (7 - x)) & 1) | ((b[1] >> (7 - x)) & 1) << 1 | ((b[2] >> (7 - x)) & 1) << 2 |
                              ((b[3] >> (7 - x)) & 1) << 3;
                if (c == 1) row |= uint8_t(0x80 >> x);
            }
            out[g * 8 + r] = row;
        }
    return true;
}

inline const uint8_t* rom_glyph(const uint8_t font[64 * 8], char ch) {
    int c = (unsigned char)ch;
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c < 32 || c > 95 || c == ' ') return nullptr;
    return font + (c - 32) * 8;
}

}
