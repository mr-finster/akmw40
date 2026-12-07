#pragma once
#include <cstdint>
#include <string>

namespace render::glyph {

struct G {
    uint16_t rows[16];
    uint8_t adv;
    int8_t ix0, ix1, iy0, iy1;
};

void build(const uint8_t ascii[95][8]);
int generation();

void set_cjk(int variant);
void set_turkish(bool on);

int count();
const G& at(int slot);

template <class F>
void each(const std::string& s, F f);

float text_width(const std::string& s, float size);
bool wide(int slot);
bool has_wide(const std::string& s);
bool covered(const std::string& s, std::string* missing = nullptr);
float text_cols(const std::string& s);

uint32_t decode(const std::string& s, size_t& i);
int slot_of(uint32_t cp);
int normalise(uint32_t cp, uint32_t out[3]);

template <class F>
void each(const std::string& s, F f) {
    for (size_t i = 0; i < s.size();) {
        uint32_t o[3];
        const int n = normalise(decode(s, i), o);
        for (int k = 0; k < n; k++) {
            if (o[k] >= 32 && o[k] < 127) f(int(o[k]), -1);
            else {
                const int g = slot_of(o[k]);
                if (g >= 0) f(0, g);
                else f('?', -1);
            }
        }
    }
}

}
