#include "sms.h"
#include <cstring>

ZBus zbus;

namespace sms {

Machine* g_machine = nullptr;

static void wslow(uint16_t a, uint8_t v) {
    Machine& m = *g_machine;
    if (a < 0xc000) return;
    m.ram[a & 0x1fff] = v;
    if (a >= 0xfffc) {
        const int nb = int(m.rom.size() / 0x4000);
        switch (a) {
        case 0xfffc: m.mapper_ctl = v; break;
        case 0xfffd: m.bank[0] = v % nb; m.map(); break;
        case 0xfffe: m.bank[1] = v % nb; m.map(); break;
        case 0xffff: m.bank[2] = v % nb; m.map(); break;
        }
    }
}

static uint8_t port_in(uint16_t port) {
    Machine& m = *g_machine;
    const uint8_t p = uint8_t(port);
    switch (p & 0xc1) {
    case 0x40: return m.vdp.vcounter();
    case 0x41: return m.vdp.hcounter(int(m.z.cyc % kCyclesPerLine));
    case 0x80: return m.vdp.read_data();
    case 0x81: return m.vdp.read_control();
    case 0xc0: {
        const uint8_t a = (m.pad[0] & 0x3f) | ((m.pad[1] & 3) << 6);
        return uint8_t(~a);
    }
    case 0xc1: {
        uint8_t b = uint8_t(~((m.pad[1] >> 2) & 0x0f)) & 0x0f;
        b |= 0x10 | 0x20;
        if ((m.io_ctl & 0x02) || (m.io_ctl & 0x20)) b |= 0x40;
        if ((m.io_ctl & 0x08) || (m.io_ctl & 0x80)) b |= 0x80;
        return b;
    }
    }
    return 0xff;
}

static void port_out(uint16_t port, uint8_t v) {
    Machine& m = *g_machine;
    const uint8_t p = uint8_t(port);
    switch (p & 0xc1) {
    case 0x00: m.mem_ctl = v; break;
    case 0x01: m.io_ctl = v; break;
    case 0x40:
    case 0x41: m.psg.write(v); break;
    case 0x80: m.vdp.write_data(v); break;
    case 0x81: m.vdp.write_control(v); break;
    }
}

bool Machine::load_rom(const std::vector<uint8_t>& data, std::string* err) {
    if (data.size() < 0x8000 || data.size() % 0x4000) {
        if (err) *err = "not a Master System ROM (size)";
        return false;
    }
    rom = data;
    return true;
}

void Machine::map() {
    for (int p = 0; p < 64; p++) {
        const uint16_t a = uint16_t(p << 10);
        if (a >= 0xc000) {
            zbus.rpage[p] = ram + (a & 0x1c00);
            zbus.wpage[p] = p == 63 ? nullptr : ram + (a & 0x1c00);
        } else {
            zbus.rpage[p] = rom.data() + rom_offset(a);
            zbus.wpage[p] = nullptr;
        }
    }
}

void Machine::reset() {
    g_machine = this;
    memset(ram, 0, sizeof ram);
    bank[0] = 0; bank[1] = 1; bank[2] = 2 % (rom.size() / 0x4000);
    mapper_ctl = 0;
    io_ctl = 0xff;
    mem_ctl = 0;
    pause_was = false;
    zbus.wslow = wslow;
    zbus.in = port_in;
    zbus.out = port_out;
    map();
    z80_reset(z);
    vdp.reset();
    psg.reset();
    line = 0;
    cpu_lines_ahead = 0;
    pause = false;
    pad[0] = pad[1] = 0;
    frame_count = 0;
    audio.clear();
}

void Machine::run_frame() {
    g_machine = this;
    if (before_frame) before_frame(*this, before_frame_user);
    map();
    for (;;) {
        if (line == 0 && pause && !pause_was) z80_nmi(z);
        if (line == 0) pause_was = pause;
        const bool done = vdp.start_line(line, !unseen && own_picture);
        const uint64_t until = (z.cyc / kCyclesPerLine + 1) * kCyclesPerLine;
        run_cpu(*this, until);
        const size_t from = audio.size();
        if (sound_extra) psg.run(kCyclesPerLine, audio, sound_extra->psg_mute, &sound_extra->psg_heard);
        else if (!unseen) psg.run(kCyclesPerLine, audio);
        if (sound_extra) sound_extra->line(*this, audio, from);
        if (watch_ram >= 0) {
            const uint8_t v = ram[watch_ram & 0x1fff];
            if (v && v != watch_last) watch_hits.push_back(v);
            watch_last = v;
        }
        if (++line == kLines) line = 0;
        if (done) break;
    }
    frame_count++;
}

void run_interpreter(Machine& m, uint64_t until) {
    Z80& z = m.z;
    while (z.cyc < until) {
        if (m.vdp.irq() && z80_irq(z)) continue;
        z80_step(z);
    }
}

}
