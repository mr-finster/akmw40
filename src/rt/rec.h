#pragma once
#include <cstdint>
#include "../sms/sms.h"
#include "../z80/z80ops.h"

using BlockFn = void (*)(Z80& c);
struct RecBlock {
    uint32_t rom;
    uint16_t addr;
    BlockFn fn;
};

extern const RecBlock rec_blocks[];
extern const int rec_block_count;
extern const char rec_rom_sha1[];

namespace rt {

struct Stats {
    uint64_t blocks = 0, interp_blocks = 0;
    uint64_t missed_new = 0;
};
extern Stats stats;

void init(size_t rom_size);
bool is_block_start(int rom, uint16_t addr);
void run_rec(sms::Machine& m, uint64_t until);
void step_block(sms::Machine& m);
void halt_wait(sms::Machine& m, uint64_t until);
void run_interp_blocks(sms::Machine& m, uint64_t until);
void dump_missed(const char* path);

}
