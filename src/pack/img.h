#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace packgen {

struct Img {
    int w = 0, h = 0;
    std::vector<uint8_t> px;
    Img() = default;
    Img(int w_, int h_) : w(w_), h(h_), px(size_t(w_) * h_ * 4, 0) {}
    uint8_t* at(int x, int y) { return &px[(size_t(y) * w + x) * 4]; }
    const uint8_t* at(int x, int y) const { return &px[(size_t(y) * w + x) * 4]; }
    bool empty() const { return w == 0 || h == 0; }
    uint32_t rgb(int x, int y) const {
        const uint8_t* p = at(x, y);
        return uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2];
    }
    void set_rgb(int x, int y, uint32_t c) {
        uint8_t* p = at(x, y);
        p[0] = uint8_t(c >> 16), p[1] = uint8_t(c >> 8), p[2] = uint8_t(c);
    }
    void set(int x, int y, uint32_t c, uint8_t a) {
        set_rgb(x, y, c);
        at(x, y)[3] = a;
    }
    Img crop(int x0, int y0, int x1, int y1) const {
        x0 = std::clamp(x0, 0, w), x1 = std::clamp(x1, x0, w), y0 = std::clamp(y0, 0, h), y1 = std::clamp(y1, y0, h);
        Img o(x1 - x0, y1 - y0);
        for (int y = y0; y < y1; y++) std::copy(at(x0, y), at(x0, y) + size_t(x1 - x0) * 4, o.at(0, y - y0));
        return o;
    }
};

using Mask = std::vector<uint8_t>;
using Grid = std::vector<int>;

constexpr int DAC[8] = {0, 52, 87, 116, 144, 172, 206, 255};
inline int dac_level(int v) {
    int best = 0;
    for (int i = 1; i < 8; i++)
        if (std::abs(DAC[i] - v) < std::abs(DAC[best] - v)) best = i;
    return best;
}
inline int snap(double v) {
    int best = 0;
    double bd = std::fabs(double(DAC[0]) - v);
    for (int i = 1; i < 8; i++) {
        const double d = std::fabs(double(DAC[i]) - v);
        if (d < bd) bd = d, best = i;
    }
    return DAC[best];
}
inline uint32_t rgb3(int r, int g, int b) { return uint32_t(r) << 16 | uint32_t(g) << 8 | uint32_t(b); }
inline long pyround(double v) { return long(std::nearbyint(v)); }

struct Lv {
    int r = 0, g = 0, b = 0;
    int operator[](int i) const { return i == 0 ? r : i == 1 ? g : b; }
    int& operator[](int i) { return i == 0 ? r : i == 1 ? g : b; }
    bool operator==(const Lv& o) const { return r == o.r && g == o.g && b == o.b; }
    bool operator!=(const Lv& o) const { return !(*this == o); }
    bool operator<(const Lv& o) const { return r != o.r ? r < o.r : g != o.g ? g < o.g : b < o.b; }
};
inline uint32_t lv_rgb(Lv m) { return rgb3(DAC[m.r], DAC[m.g], DAC[m.b]); }

inline uint32_t sms_rgb(int c) {
    static const int lv[4] = {0, 85, 170, 255};
    return rgb3(lv[c & 3], lv[(c >> 2) & 3], lv[(c >> 4) & 3]);
}
inline int sms_of_rgb(uint32_t rgb) {
    const int r = int(rgb >> 16) & 255, g = int(rgb >> 8) & 255, b = int(rgb) & 255;
    auto lvl = [](int v) { return v == 0 ? 0 : v == 85 ? 1 : v == 170 ? 2 : v == 255 ? 3 : -1; };
    const int a = lvl(r), bb = lvl(g), c = lvl(b);
    if (a < 0 || bb < 0 || c < 0) return -1;
    return a | bb << 2 | c << 4;
}

bool write_png_img(const std::string& path, const Img& im, bool alpha = true);

}
