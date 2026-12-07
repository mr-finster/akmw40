#pragma once
#include <cstring>
#include <vector>
#include "../sms/sms.h"

namespace engine {

struct VdpCore {
    uint8_t vram[0x4000];
    uint8_t cram[32];
    uint8_t reg[16];
    uint16_t addr;
    uint8_t code, latch, readbuf, status, line_counter, vscroll_latched;
    bool second, line_irq;

    void save(const sms::Vdp& v) {
        memcpy(vram, v.vram, sizeof vram);
        memcpy(cram, v.cram, sizeof cram);
        memcpy(reg, v.reg, sizeof reg);
        addr = v.addr; code = v.code; latch = v.latch; readbuf = v.readbuf; status = v.status;
        line_counter = v.line_counter; vscroll_latched = v.vscroll_latched; second = v.second; line_irq = v.line_irq;
    }
    void load(sms::Vdp& v) const {
        memcpy(v.vram, vram, sizeof vram);
        memcpy(v.cram, cram, sizeof cram);
        memcpy(v.reg, reg, sizeof reg);
        v.addr = addr; v.code = code; v.latch = latch; v.readbuf = readbuf; v.status = status;
        v.line_counter = line_counter; v.vscroll_latched = vscroll_latched; v.second = second; v.line_irq = line_irq;
    }
};

struct State {
    Z80 z;
    uint8_t ram[0x2000];
    uint8_t bank[3], mapper_ctl;
    bool io = false;
    VdpCore vdp;
    sms::Psg psg;
    uint8_t io_ctl, mem_ctl;

    void save(const sms::Machine& m) {
        z = m.z;
        memcpy(ram, m.ram, sizeof ram);
        memcpy(bank, m.bank, sizeof bank);
        mapper_ctl = m.mapper_ctl;
        io = false;
    }
    void save_io(const sms::Machine& m) {
        vdp.save(m.vdp);
        psg = m.psg;
        io_ctl = m.io_ctl;
        mem_ctl = m.mem_ctl;
        io = true;
    }
    void restore(sms::Machine& m) const {
        m.z = z;
        memcpy(m.ram, ram, sizeof ram);
        if (memcmp(m.bank, bank, sizeof bank)) {
            memcpy(m.bank, bank, sizeof bank);
            m.map();
        }
        m.mapper_ctl = mapper_ctl;
        if (io) {
            vdp.load(m.vdp);
            m.psg = psg;
            m.io_ctl = io_ctl;
            m.mem_ctl = mem_ctl;
        }
    }
};

struct IoGuard {
    IoGuard(sms::Machine& m, State& s, std::vector<uint16_t>* log = nullptr);
    ~IoGuard();
};

}
