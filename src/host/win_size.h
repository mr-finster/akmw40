#pragma once
#include <algorithm>
#include <cmath>

namespace winsize {

struct Size {
    int w, h;
};

inline Size first_window(int base_w, int base_h, float scale, int usable_w, int usable_h) {
    const double s = std::isfinite(scale) && scale > 1.0f ? double(scale) : 1.0;
    double w = base_w * s, h = base_h * s;
    if (usable_w > 0 && usable_h > 0) {
        const double k = std::min({1.0, 0.9 * usable_w / w, 0.9 * usable_h / h});
        w *= k, h *= k;
    }
    return {std::max(1, int(std::lround(w))), std::max(1, int(std::lround(h)))};
}

}
