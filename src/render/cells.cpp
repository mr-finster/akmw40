#include "cells.h"

namespace render {

void cell_grid(const Frame& f, int& ox, int& oy) {
    const int hs = f.hscroll[sms::kHeight / 2], vs = f.vscroll;
    ox = ((-kMargin - hs) % 16 + 16) % 16;
    oy = ((-kVMargin + vs) % 16 + 16) % 16;
}

uint64_t cell_hash(const uint32_t* canvas, int w, int ht, int x, int y) {
    if (x < 0 || y < 0 || x + 16 > w || y + 16 > ht) return 0;
    uint64_t h = 1469598103934665603ull;
    bool any = false;
    for (int j = 0; j < 16; j++)
        for (int i = 0; i < 16; i++) {
            const uint32_t c = canvas[size_t(y + j) * w + x + i];
            const uint8_t a = uint8_t(c >> 24);
            const uint32_t v = (a & kPxContent) && !(a & kPxFar) ? (c & 0xffffff) | ((a & kPxSolid) << 24) : 0;
            any |= v != 0;
            for (int k = 0; k < 4; k++) h = (h ^ ((v >> (k * 8)) & 255)) * 1099511628211ull;
        }
    return any ? h : 0;
}

}
