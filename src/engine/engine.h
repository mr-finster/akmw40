#pragma once
#include <cstdint>
#include <cstdio>
#include "../sms/sms.h"
#include "../z80/z80ops.h"
#include "cost.h"

namespace engine {
struct LineClock {
    uint64_t until = 0;
    int ended = 0;
    void start(uint64_t u) {
        until = u;
        ended = 0;
    }
    void tick(uint64_t cyc) {
        if (cyc >= until) {
            ended++;
            until = (cyc / sms::kCyclesPerLine + 1) * sms::kCyclesPerLine;
        }
    }
};
extern LineClock g_clock;
extern bool g_broken;

struct Ctx {
    sms::Machine& m;
    Z80& z;

    void tick() { g_clock.tick(z.cyc); }
    bool stop();
    bool call_to(uint16_t target, uint16_t ret, uint16_t frame);
    void jump_to(uint16_t target, uint16_t frame);

    void pay(const Cost& b, bool taken = false) {
        z.cyc += b.cyc + (taken ? b.taken : 0);
        inc_r(z, b.r);
        tick();
    }
};

using Fn = void (*)(Ctx&);

struct Override {
    const char* name;
    uint32_t rom;
    uint16_t addr;
    Fn fn;
};

extern const Override kOverrides[];
extern const int kOverrideCount;

void configure(const char* spec);
void configure_from_env();
bool any_enabled();
void init(size_t rom_size);
const Override* at(int rom, uint16_t addr);

void run(sms::Machine& m, uint64_t until);
void run_verify(sms::Machine& m, uint64_t until);
uint64_t verify_report(FILE* f);

bool safe(const sms::Machine& m, int ended, bool io);

void run_routine(sms::Machine& m, uint16_t addr, bool replacements, int frame = -1);

constexpr int kRetireAfter = 16;
bool note(int i, bool stood);

struct Stats {
    uint64_t runs = 0;
    uint64_t rolled_back = 0;
    uint64_t retired = 0;
};
extern Stats stats;
void print_stats(FILE* f);

}
