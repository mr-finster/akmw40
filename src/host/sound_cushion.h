#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>

namespace cushion {

constexpr int kRate = 48000;
constexpr float kNormal = kRate * 0.030f;
constexpr float kBump = kRate * 0.025f;
constexpr float kMax = kRate * 0.080f;
constexpr float kEase = 0.002f;
constexpr int kFade = kRate / 200;
constexpr float kHidden = kRate * 0.060f;

struct Cushion {
    int16_t last[2] = {0, 0};
    bool dry = true;
    float target = kNormal;
    float floor = kNormal;
    std::atomic<bool> live{false};

    int on_short(int need, int16_t* out) {
        if (need <= 0 || dry) return 0;
        dry = true;
        for (int i = 0; i < kFade; i++) {
            const float g = float(kFade - 1 - i) / kFade;
            out[2 * i] = int16_t(last[0] * g), out[2 * i + 1] = int16_t(last[1] * g);
        }
        last[0] = last[1] = 0;
        return kFade;
    }

    void on_clear() { dry = true, live = false, last[0] = last[1] = 0; }
    void on_pause() { live = false; }

    struct Put {
        int pad;
        float ratio;
    };
    Put on_put(int queued, int16_t* s, int n, int frame) {
        Put p{0, 1.0f};
        if (n <= 0) return p;
        if (dry) {
            const float next = float(queued + n - frame);
            if (live) target = std::min(std::max(target + kBump, next), kMax);
            target = std::max(target, floor);
            p.pad = std::max(0, int(target - next));
            const int f = std::min(n, kFade);
            for (int i = 0; i < f; i++) {
                const float g = float(i + 1) / (kFade + 1);
                s[2 * i] = int16_t(s[2 * i] * g), s[2 * i + 1] = int16_t(s[2 * i + 1] * g);
            }
            dry = false;
        } else {
            target = std::max(floor, target - n * kEase);
        }
        const float q = float(queued + p.pad);
        p.ratio = std::clamp(1.0f + 0.02f * (q - target) / target, 0.99f, 1.01f);
        last[0] = s[2 * n - 2], last[1] = s[2 * n - 1];
        live = true;
        return p;
    }
};

}
