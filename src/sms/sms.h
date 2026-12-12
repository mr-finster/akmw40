#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../z80/z80.h"
#include "psg.h"
#include "vdp.h"

namespace sms {
enum : uint8_t { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kB1 = 16, kB2 = 32 };

struct Machine;
struct SoundExtra {
    virtual ~SoundExtra() = default;
    virtual void line(const Machine& m, std::vector<int16_t>& audio, size_t from) = 0;
    uint8_t psg_mute = 0;
    double psg_heard = 0;
};
using CpuRunner = void (*)(Machine& m, uint64_t until);

struct Machine {
    Z80 z{};
    Vdp vdp;
    Psg psg;
    uint8_t ram[0x2000];
    std::vector<uint8_t> rom;
    uint8_t bank[3] = {0, 1, 2};
    uint8_t mapper_ctl = 0;
    uint8_t pad[2] = {0, 0};
    bool pause = false;
    bool pause_was = false;
    uint8_t io_ctl = 0xff;
    uint8_t mem_ctl = 0;
    std::vector<int16_t> audio;
    SoundExtra* sound_extra = nullptr;
    int watch_ram = -1;
    uint8_t watch_last = 0;
    std::vector<uint8_t> watch_hits;
    CpuRunner run_cpu = nullptr;
    uint64_t frame_count = 0;
    bool unseen = false;
    bool own_picture = true;

    bool load_rom(const std::vector<uint8_t>& data, std::string* err);
    void reset();
    void run_frame();
    void map();
    int rom_offset(uint16_t a) const {
        if (a < 0x400) return a;
        if (a >= 0xc000) return -1;
        return bank[a >> 14] * 0x4000 + (a & 0x3fff);
    }
    int line = 193;
    int cpu_lines_ahead = 0;
    void (*before_frame)(Machine& m, void* user) = nullptr;
    void* before_frame_user = nullptr;
};

extern Machine* g_machine;
void run_interpreter(Machine& m, uint64_t until);

}
