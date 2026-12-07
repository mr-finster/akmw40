#pragma once
#include <cstdint>
#include <vector>

namespace sms {

struct Psg {
    uint16_t tone[3] = {0, 0, 0};
    uint8_t noise = 0;
    uint8_t vol[4] = {15, 15, 15, 15};
    uint8_t latched = 0;
    uint16_t counter[4] = {0, 0, 0, 0};
    uint8_t out[4] = {1, 1, 1, 1};
    uint16_t lfsr = 0x8000;
    uint8_t stereo = 0xff;

    double clock_frac = 0;
    int rate = 48000;
    double acc[2] = {0, 0};
    int acc_n = 0;

    void reset();
    void settle(int host_rate);
    void write(uint8_t v);
    void run(int cpu_cycles, std::vector<int16_t>& samples, uint8_t mute = 0, double* heard = nullptr);

    int sub = 0;
    double sample_pos = 0;
};

}
