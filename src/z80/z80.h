#pragma once
#include <cstdint>
#include "bus.h"

struct Z80 {
    uint8_t a, f, b, c, d, e, h, l;
    uint8_t a2, f2, b2, c2, d2, e2, h2, l2;
    uint16_t ix, iy, sp, pc;
    uint16_t wz;
    uint8_t i, r;
    uint8_t iff1, iff2, im;
    uint8_t halted;
    uint8_t ei_delay;
    uint64_t cyc;
};

enum : uint8_t { FC = 0x01, FN = 0x02, FP = 0x04, FX = 0x08, FH = 0x10, FY = 0x20, FZ = 0x40, FS = 0x80 };

void z80_reset(Z80& c);
int z80_step(Z80& c);
bool z80_ends_block(uint16_t pc);
int z80_irq(Z80& c);
int z80_nmi(Z80& c);
