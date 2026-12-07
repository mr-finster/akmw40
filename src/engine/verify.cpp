#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "../rt/rec.h"
#include "engine.h"
#include "hooks.h"
#include "state.h"

namespace engine {

struct Check {
    uint64_t checked = 0, mismatched = 0, deferred = 0, loose = 0;
};
static std::vector<Check> checks;
static int reports = 0;
static constexpr int kMaxReports = 40;

enum : uint32_t {
    kA = 1 << 0, kFlags = 1 << 1, kCarry = 1 << 2, kZero = 1 << 3,
    kB = 1 << 4, kC = 1 << 5, kD = 1 << 6, kE = 1 << 7, kH = 1 << 8, kL = 1 << 9,
    kIX = 1 << 10, kIY = 1 << 11,
    kAll = (1 << 12) - 1,
};
static const char* reg_names[] = {"a", "f", "carry", "zero", "b", "c", "d", "e", "h", "l", "ix", "iy"};

static uint32_t reg_diffs(const Z80& a, const Z80& b) {
    uint32_t d = 0;
    if (a.a != b.a) d |= kA;
    if (a.f != b.f) d |= kFlags;
    if ((a.f ^ b.f) & FC) d |= kCarry;
    if ((a.f ^ b.f) & FZ) d |= kZero;
    if (a.b != b.b) d |= kB;
    if (a.c != b.c) d |= kC;
    if (a.d != b.d) d |= kD;
    if (a.e != b.e) d |= kE;
    if (a.h != b.h) d |= kH;
    if (a.l != b.l) d |= kL;
    if (a.ix != b.ix) d |= kIX;
    if (a.iy != b.iy) d |= kIY;
    return d;
}

static uint8_t reg_value(const Z80& z, int bit) {
    switch (bit) {
    case 0: return z.a;
    case 1: case 2: case 3: return z.f;
    case 4: return z.b;
    case 5: return z.c;
    case 6: return z.d;
    case 7: return z.e;
    case 8: return z.h;
    case 9: return z.l;
    }
    return 0;
}

static std::string compare(const sms::Machine& m, const State& orig, const State& repl, const std::vector<uint16_t>& pa,
                           const std::vector<uint16_t>& pb, const State& entry, uint32_t exact, uint32_t* loose) {
    char buf[256];
    std::string out;
    auto add = [&](const char* s) {
        if (!out.empty()) out += "; ";
        out += s;
    };
    const Z80 &a = orig.z, &b = repl.z;
    if (a.pc != b.pc) { snprintf(buf, sizeof buf, "pc %04x vs %04x", a.pc, b.pc); add(buf); }
    if (a.sp != b.sp) { snprintf(buf, sizeof buf, "sp %04x vs %04x", a.sp, b.sp); add(buf); }
    if (a.cyc != b.cyc) {
        snprintf(buf, sizeof buf, "cycles +%llu vs +%llu", (unsigned long long)(a.cyc - entry.z.cyc),
                 (unsigned long long)(b.cyc - entry.z.cyc));
        add(buf);
    }
    if (a.wz != b.wz) { snprintf(buf, sizeof buf, "wz %04x vs %04x", a.wz, b.wz); add(buf); }
    if (a.r != b.r) { snprintf(buf, sizeof buf, "r %02x vs %02x (from %02x)", a.r, b.r, entry.z.r); add(buf); }
    const uint8_t sa[] = {a.a2, a.f2, a.b2, a.c2, a.d2, a.e2, a.h2, a.l2, a.i, a.iff1, a.iff2, a.im, a.halted};
    const uint8_t sb[] = {b.a2, b.f2, b.b2, b.c2, b.d2, b.e2, b.h2, b.l2, b.i, b.iff1, b.iff2, b.im, b.halted};
    if (memcmp(sa, sb, sizeof sa)) add("the shadow registers, I or the interrupt state");
    const uint32_t d = reg_diffs(a, b);
    for (int i = 0; i < 12; i++)
        if ((d & exact) & (1u << i)) {
            if (i == 10 || i == 11)
                snprintf(buf, sizeof buf, "%s %04x vs %04x", reg_names[i], i == 10 ? a.ix : a.iy, i == 10 ? b.ix : b.iy);
            else
                snprintf(buf, sizeof buf, "%s %02x vs %02x", reg_names[i], reg_value(a, i), reg_value(b, i));
            add(buf);
        }
    *loose = d & ~exact;
    int shown = 0;
    for (int i = 0; i < 0x2000; i++)
        if (orig.ram[i] != repl.ram[i]) {
            if (shown++ < 6) {
                snprintf(buf, sizeof buf, "RAM %04x %02x vs %02x (was %02x)", 0xc000 + i, orig.ram[i], repl.ram[i], entry.ram[i]);
                add(buf);
            }
        }
    if (shown > 6) { snprintf(buf, sizeof buf, "(%d RAM bytes in all)", shown); add(buf); }
    if (memcmp(orig.bank, repl.bank, sizeof orig.bank) || orig.mapper_ctl != repl.mapper_ctl) add("the paging");
    if (pa.size() != pb.size() || (!pa.empty() && memcmp(pa.data(), pb.data(), pa.size() * sizeof pa[0]))) {
        snprintf(buf, sizeof buf, "port writes (%zu vs %zu)", pa.size(), pb.size());
        add(buf);
    }
    if (orig.io && repl.io) {
        const VdpCore &va = orig.vdp, &vb = repl.vdp;
        if (memcmp(va.vram, vb.vram, sizeof va.vram)) add("VRAM");
        if (memcmp(va.cram, vb.cram, sizeof va.cram)) add("CRAM");
        if (memcmp(va.reg, vb.reg, sizeof va.reg)) add("VDP registers");
        if (va.addr != vb.addr || va.code != vb.code || va.latch != vb.latch || va.second != vb.second ||
            va.readbuf != vb.readbuf || va.status != vb.status || va.line_irq != vb.line_irq)
            add("the VDP's address, latch or status");
        if (memcmp(&orig.psg, &repl.psg, sizeof orig.psg) || orig.io_ctl != repl.io_ctl || orig.mem_ctl != repl.mem_ctl)
            add("the PSG or I/O control");
    }
    (void)m;
    return out;
}

static int verify_one(sms::Machine& m, const Override& o, uint64_t until) {
    Z80& z = m.z;
    static State entry, orig, repl;
    static std::vector<uint16_t> pa, pb;
    if (checks.size() != size_t(kOverrideCount)) checks.resize(size_t(kOverrideCount));
    const int index = int(&o - kOverrides);
    Check& ck = checks[size_t(index)];
    entry.save(m);
    const uint16_t pc = z.pc;
    pa.clear();
    g_broken = false;
    g_clock.start(until);
    hooks_trial_begin();
    {
        IoGuard guard(m, entry, &pa);
        z.ei_delay = 0;
        run_routine(m, pc, false);
    }
    const bool orig_broken = g_broken;
    hooks_trial_end(!orig_broken && safe(m, g_clock.ended, entry.io));
    const int orig_ended = g_clock.ended;
    orig.save(m);
    if (entry.io) orig.save_io(m);
    if (orig_broken || !safe(m, orig_ended, entry.io)) {
        entry.restore(m);
        ck.deferred++;
        note(index, false);
        rt::step_block(m);
        return 0;
    }
    entry.restore(m);
    pb.clear();
    g_broken = false;
    g_clock.start(until);
    hooks_trial_begin();
    {
        IoGuard guard(m, entry, &pb);
        Ctx c{m, z};
        z.ei_delay = 0;
        o.fn(c);
    }
    const bool repl_broken = g_broken;
    hooks_trial_end(false);
    const int repl_ended = g_clock.ended;
    repl.save(m);
    if (entry.io) {
        repl.save_io(m);
        if (!orig.io) {
            orig.vdp = entry.vdp;
            orig.psg = entry.psg;
            orig.io_ctl = entry.io_ctl;
            orig.mem_ctl = entry.mem_ctl;
            orig.io = true;
        }
    }
    uint32_t loose = 0;
    note(index, true);
    std::string diff = compare(m, orig, repl, pa, pb, entry, kAll, &loose);
    if (repl_ended != orig_ended) {
        char buf[80];
        snprintf(buf, sizeof buf, "line runs ended %d vs %d", orig_ended, repl_ended);
        diff = buf + (diff.empty() ? "" : "; " + diff);
    }
    if (repl_broken) diff = "a routine it called didn't return as a routine does" + (diff.empty() ? "" : "; " + diff);
    ck.checked++;
    if (loose) ck.loose++;
    if (!diff.empty()) {
        ck.mismatched++;
        if (reports++ < kMaxReports) {
            const Z80& e = entry.z;
            fprintf(stderr,
                    "engine: MISMATCH frame %llu, %s (ix %04x iy %04x af %02x%02x bc %02x%02x de %02x%02x hl %02x%02x sp %04x"
                    " line %d), original vs replacement: %s\n",
                    (unsigned long long)m.frame_count, o.name, e.ix, e.iy, e.a, e.f, e.b, e.c, e.d, e.e, e.h, e.l, e.sp,
                    m.line, diff.c_str());
        }
    }
    orig.restore(m);
    if (orig_ended > 0) m.cpu_lines_ahead = orig_ended - 1;
    return orig_ended;
}

void run_verify(sms::Machine& m, uint64_t until) {
    Z80& z = m.z;
    if (m.cpu_lines_ahead > 0) {
        m.cpu_lines_ahead--;
        return;
    }
    while (z.cyc < until) {
        if (m.vdp.irq() && z80_irq(z)) continue;
        if (z.halted) {
            rt::halt_wait(m, until);
            continue;
        }
        if (const Override* o = at(m.rom_offset(z.pc), z.pc)) {
            if (verify_one(m, *o, until) > 0) return;
            continue;
        }
        rt::step_block(m);
    }
}

uint64_t verify_report(FILE* f) {
    uint64_t bad = 0, checked = 0, deferred = 0;
    int routines = 0;
    for (int i = 0; i < kOverrideCount && size_t(i) < checks.size(); i++) {
        const Check& c = checks[size_t(i)];
        if (!c.checked && !c.deferred) continue;
        if (c.checked) routines++;
        checked += c.checked;
        deferred += c.deferred;
        bad += c.mismatched;
        if (c.mismatched || getenv("AK_ENGINE_REPORT"))
            fprintf(f, "  %-40s checked %10llu  mismatches %llu  deferred %llu\n", kOverrides[i].name,
                    (unsigned long long)c.checked, (unsigned long long)c.mismatched, (unsigned long long)c.deferred);
    }
    fprintf(f, "engine: %d routines checked, %llu calls compared, %llu deferred (an interrupt or the frame's end came "
               "inside: the original ran)\n", routines, (unsigned long long)checked, (unsigned long long)deferred);
    return bad;
}

}
