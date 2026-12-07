#pragma once
#include <cstdint>
#include <cstdio>
#include "frame.h"

namespace render {
inline void wing_hashes(const Frame& fr, uint64_t out[3]) {
    constexpr int kSide = 96;
    auto fnv = [](uint64_t h, const uint32_t* p, size_t n) {
        const uint8_t* b = reinterpret_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n * 4; i++) h = (h ^ b[i]) * 0x100000001b3ull;
        return h;
    };
    out[0] = out[1] = out[2] = 0xcbf29ce484222325ull;
    for (int y = kVMargin; y < kVMargin + sms::kHeight; y++) {
        const uint32_t* row = fr.canvas + size_t(y) * kCanvasW;
        out[0] = fnv(out[0], row + kMargin - kSide, kSide);
        out[1] = fnv(out[1], row + kMargin, sms::kWidth);
        out[2] = fnv(out[2], row + kMargin + sms::kWidth, kSide);
    }
}

inline void sprite_hashes(const Frame& fr, uint64_t out[2]) {
    uint64_t h[2] = {0xcbf29ce484222325ull, 0xcbf29ce484222325ull};
    auto mix = [&](int k, uint32_t v) {
        for (int i = 0; i < 4; i++) h[k] = (h[k] ^ ((v >> (8 * i)) & 255)) * 0x100000001b3ull;
    };
    auto fl = [](float v) { return uint32_t(int32_t(v * 256.0f)); };
    for (const Sprite& s : fr.sprites) {
        mix(0, uint32_t(uint16_t(s.x)) | uint32_t(uint16_t(s.y)) << 16);
        mix(0, uint32_t(s.tile) | uint32_t(s.tall) << 8 | uint32_t(s.extra) << 16);
        mix(0, fl(s.alpha));
        mix(1, fl(s.dx)), mix(1, fl(s.dy));
    }
    out[0] = h[0], out[1] = h[1];
}

inline void wing_log_line(FILE* f, long tick, uint64_t ram, const Frame& fr, bool locked) {
    uint64_t h[3], sp[2];
    wing_hashes(fr, h);
    sprite_hashes(fr, sp);
    fprintf(f, "%ld %016llx %u %d %d %d %016llx %016llx %016llx %.4f %.4f %.4f %.4f %d %d %016llx %016llx\n", tick, (unsigned long long)ram, fr.number,
            fr.cam_x, fr.cam_y, locked ? 1 : 0, (unsigned long long)h[0], (unsigned long long)h[1], (unsigned long long)h[2], fr.cam_dx,
            fr.sub_x, fr.sub_dx, fr.line_dx[kVMargin + 96], fr.wide_left, fr.wide_right, (unsigned long long)sp[0], (unsigned long long)sp[1]);
}

}
