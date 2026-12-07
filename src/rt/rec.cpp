#include "rec.h"
#include <cstdio>
#include <map>
#include <vector>

namespace rt {

Stats stats;
static std::vector<const RecBlock*> table;
static std::map<std::pair<int, uint16_t>, uint64_t> missed;

void init(size_t rom_size) {
    table.assign(rom_size, nullptr);
    for (int i = 0; i < rec_block_count; i++)
        if (rec_blocks[i].rom < rom_size) table[rec_blocks[i].rom] = &rec_blocks[i];
}

static inline const RecBlock* lookup(const sms::Machine& m, uint16_t pc) {
    const int off = m.rom_offset(pc);
    if (off < 0 || size_t(off) >= table.size()) return nullptr;
    const RecBlock* b = table[off];
    return b && b->addr == pc ? b : nullptr;
}

bool is_block_start(int rom, uint16_t addr) {
    if (rom < 0 || size_t(rom) >= table.size()) return false;
    return table[rom] && table[rom]->addr == addr;
}

static void interp_block(sms::Machine& m, bool record) {
    Z80& z = m.z;
    if (record) {
        auto key = std::make_pair(m.rom_offset(z.pc), z.pc);
        if (key.first >= 0 && missed[key]++ == 0) stats.missed_new++;
    }
    stats.interp_blocks++;
    for (;;) {
        const bool ends = z80_ends_block(z.pc);
        z80_step(z);
        if (ends || z.halted) return;
        if (lookup(m, z.pc)) return;
    }
}

void halt_wait(sms::Machine& m, uint64_t until) {
    Z80& z = m.z;
    while (z.cyc < until) {
        z.cyc += 4;
        z.r = (z.r & 0x80) | ((z.r + 1) & 0x7f);
    }
}

void step_block(sms::Machine& m) {
    if (const RecBlock* b = lookup(m, m.z.pc)) {
        stats.blocks++;
        b->fn(m.z);
    } else {
        interp_block(m, true);
    }
}

void run_rec(sms::Machine& m, uint64_t until) {
    Z80& z = m.z;
    while (z.cyc < until) {
        if (m.vdp.irq() && z80_irq(z)) continue;
        if (z.halted) {
            halt_wait(m, until);
            continue;
        }
        if (const RecBlock* b = lookup(m, z.pc)) {
            stats.blocks++;
            b->fn(z);
        } else {
            interp_block(m, true);
        }
    }
}

void run_interp_blocks(sms::Machine& m, uint64_t until) {
    Z80& z = m.z;
    while (z.cyc < until) {
        if (m.vdp.irq() && z80_irq(z)) continue;
        if (z.halted) {
            halt_wait(m, until);
            continue;
        }
        interp_block(m, false);
    }
}

void dump_missed(const char* path) {
    FILE* f = fopen(path, "w");
    if (!f) return;
    for (auto& [k, n] : missed) fprintf(f, "%05x %04x %llu\n", k.first, k.second, (unsigned long long)n);
    fclose(f);
}

}
