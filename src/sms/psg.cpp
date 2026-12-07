#include "psg.h"
#include <cmath>

namespace sms {

static const double kPsgClock = 3579545.0 / 16.0;

void Psg::reset() {
    *this = Psg{};
}

void Psg::settle(int host_rate) {
    for (uint16_t& t : tone) t &= 0x3ff;
    noise &= 7;
    for (uint8_t& v : vol) v &= 15;
    latched &= 7;
    for (uint16_t& c : counter) c &= 0x3ff;
    for (uint8_t& o : out) o &= 1;
    if (!lfsr) lfsr = 0x8000;
    rate = host_rate;
    if (!std::isfinite(clock_frac) || clock_frac < 0 || clock_frac > 1) clock_frac = 0;
    for (double& a : acc)
        if (!std::isfinite(a) || std::fabs(a) > 1e9) a = 0;
    if (acc_n < 0 || acc_n > 1 << 20) acc_n = 0, acc[0] = acc[1] = 0;
    if (sub < 0 || sub >= 16) sub = 0;
    if (!std::isfinite(sample_pos) || sample_pos < 0 || sample_pos > 64) sample_pos = 0;
}

void Psg::write(uint8_t v) {
    if (v & 0x80) {
        latched = (v >> 4) & 7;
        const int ch = latched >> 1;
        if (latched & 1) vol[ch] = v & 15;
        else if (ch < 3) tone[ch] = (tone[ch] & 0x3f0) | (v & 15);
        else {
            noise = v & 7;
            lfsr = 0x8000;
        }
        return;
    }
    const int ch = latched >> 1;
    if (latched & 1) vol[ch] = v & 15;
    else if (ch < 3) tone[ch] = (tone[ch] & 15) | ((v & 0x3f) << 4);
    else {
        noise = v & 7;
        lfsr = 0x8000;
    }
}

void Psg::run(int cpu_cycles, std::vector<int16_t>& samples, uint8_t mute, double* heard) {
    static float table[16];
    static bool init = false;
    if (!init) {
        for (int i = 0; i < 15; i++) table[i] = float(std::pow(10.0, -0.1 * i) * 8000.0);
        table[15] = 0;
        init = true;
    }
    const double clocks_per_sample = kPsgClock / rate;
    sub += cpu_cycles;
    while (sub >= 16) {
        sub -= 16;
        for (int ch = 0; ch < 3; ch++) {
            if (counter[ch]) counter[ch]--;
            if (!counter[ch]) {
                counter[ch] = tone[ch];
                out[ch] ^= 1;
            }
        }
        if (counter[3]) counter[3]--;
        if (!counter[3]) {
            const int r = noise & 3;
            counter[3] = r == 3 ? tone[2] : (0x10 << r);
            out[3] ^= 1;
            if (out[3]) {
                const int fb = (noise & 4) ? ((lfsr & 1) ^ ((lfsr >> 3) & 1)) : (lfsr & 1);
                lfsr = (lfsr >> 1) | (fb << 15);
            }
        }
        float s = 0, cut = 0;
        for (int ch = 0; ch < 3; ch++) {
            const bool high = tone[ch] <= 1 || out[ch];
            const float tone_o = high ? table[vol[ch]] : -table[vol[ch]];
            s += tone_o;
            if (mute >> ch & 1) cut += tone_o;
        }
        const float noise_o = (lfsr & 1) ? table[vol[3]] : -table[vol[3]];
        s += noise_o;
        if (mute & 8) cut += noise_o;
        acc[0] += s;
        if (heard) *heard += double(s) - double(cut);
        acc_n++;
        sample_pos += 1.0;
        if (sample_pos >= clocks_per_sample) {
            sample_pos -= clocks_per_sample;
            const double v = (heard ? *heard : acc[0]) / acc_n;
            acc[0] = 0;
            if (heard) *heard = 0;
            acc_n = 0;
            const int16_t o = int16_t(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            samples.push_back(o);
            samples.push_back(o);
        }
    }
}

}
