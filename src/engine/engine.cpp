#include "engine.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "../rt/rec.h"
#include "hooks.h"
#include "state.h"

namespace engine {

Stats stats;
LineClock g_clock;
bool g_broken = false;
static std::vector<const Override*> table;
static std::vector<uint8_t> enabled;
static std::vector<uint32_t> stood, gave_up;
static bool any_on = false, configured = false;

void configure(const char* spec) {
    std::string s = spec ? spec : "";
    any_on = false;
    configured = true;
    enabled.assign(size_t(kOverrideCount), 0);
    for (int i = 0; i < kOverrideCount; i++) {
        bool on = false;
        if (s == "1" || s == "on" || s == "all") on = true;
        else if (!s.empty() && s != "0" && s != "off") {
            size_t p = 0;
            while (p <= s.size()) {
                size_t q = s.find(',', p);
                if (q == std::string::npos) q = s.size();
                if (q - p == strlen(kOverrides[i].name) && s.compare(p, q - p, kOverrides[i].name) == 0) on = true;
                p = q + 1;
            }
        }
        enabled[size_t(i)] = on;
        any_on |= on;
    }
    if (!table.empty()) init(table.size());
}

void configure_from_env() {
    if (!configured) configure(getenv("AK_ENGINE"));
}
bool any_enabled() { return any_on; }

void init(size_t rom_size) {
    table.assign(rom_size, nullptr);
    stood.assign(size_t(kOverrideCount), 0);
    gave_up.assign(size_t(kOverrideCount), 0);
    if (enabled.size() != size_t(kOverrideCount)) enabled.assign(size_t(kOverrideCount), 0);
    for (int i = 0; i < kOverrideCount; i++) {
        const Override& o = kOverrides[i];
        if (!enabled[size_t(i)] || o.rom >= rom_size) continue;
        if (!rt::is_block_start(int(o.rom), o.addr)) {
            fprintf(stderr, "engine: %s isn't at a block of the recompiled code (%05x %04x): left off\n", o.name, o.rom,
                    o.addr);
            continue;
        }
        table[o.rom] = &o;
    }
}

const Override* at(int rom, uint16_t addr) {
    if (rom < 0 || size_t(rom) >= table.size()) return nullptr;
    const Override* o = table[size_t(rom)];
    return o && o->addr == addr ? o : nullptr;
}

static inline const Override* at_pc(const sms::Machine& m) { return at(m.rom_offset(m.z.pc), m.z.pc); }

bool note(int i, bool ok) {
    if (ok) {
        stood[size_t(i)]++;
        return true;
    }
    if (++gave_up[size_t(i)] >= kRetireAfter && stood[size_t(i)] == 0) {
        table[kOverrides[i].rom] = nullptr;
        stats.retired++;
        return false;
    }
    return true;
}

static sms::Machine* guard_m = nullptr;
static State* guard_s = nullptr;
static std::vector<uint16_t>* guard_log = nullptr;
static void (*real_out)(uint16_t, uint8_t) = nullptr;
static uint8_t (*real_in)(uint16_t) = nullptr;

static void guarded_out(uint16_t port, uint8_t v) {
    if (!guard_s->io) guard_s->save_io(*guard_m);
    if (guard_log) guard_log->push_back(uint16_t(uint8_t(port) << 8 | v));
    real_out(port, v);
}
static uint8_t guarded_in(uint16_t port) {
    if (!guard_s->io) guard_s->save_io(*guard_m);
    return real_in(port);
}

IoGuard::IoGuard(sms::Machine& m, State& s, std::vector<uint16_t>* log) {
    guard_m = &m;
    guard_s = &s;
    guard_log = log;
    real_out = zbus.out;
    real_in = zbus.in;
    zbus.out = guarded_out;
    zbus.in = guarded_in;
}
IoGuard::~IoGuard() {
    zbus.out = real_out;
    zbus.in = real_in;
    guard_s = nullptr;
    guard_log = nullptr;
}

static bool io_touched() { return guard_s && guard_s->io; }

bool Ctx::stop() {
    if (g_broken) return true;
    if (g_clock.ended && !safe(m, g_clock.ended, io_touched())) g_broken = true;
    return g_broken;
}

void run_routine(sms::Machine& m, uint16_t addr, bool replacements, int frame) {
    Z80& z = m.z;
    z.pc = addr;
    const uint16_t sp0 = frame >= 0 ? uint16_t(frame) : z.sp;
    Ctx c{m, z};
    while (z.sp <= sp0) {
        if (z.halted || c.stop()) {
            g_broken = true;
            return;
        }
        if (replacements)
            if (const Override* o = at_pc(m)) {
                o->fn(c);
                continue;
            }
        rt::step_block(m);
        c.tick();
    }
}

bool Ctx::call_to(uint16_t target, uint16_t ret, uint16_t frame) {
    push16(z, ret);
    tick();
    const uint16_t sp = z.sp;
    run_routine(m, target, true);
    if (g_broken) return true;
    if (z.sp != uint16_t(sp + 2) || z.pc != ret) {
        run_routine(m, z.pc, true, frame);
        return true;
    }
    return false;
}

void Ctx::jump_to(uint16_t target, uint16_t frame) { run_routine(m, target, true, frame); }

bool safe(const sms::Machine& m, int ended, bool io) {
    if (ended == 0) return true;
    if (m.vdp.reg[0] & 0x10) return false;
    const int L = m.line, last = L + ended;
    if (io) return false;
    if (L <= 192) return last <= 192;
    if (m.pause && !m.pause_was && last > 261) return false;
    return last <= 262 + 192;
}

void run(sms::Machine& m, uint64_t until) {
    Z80& z = m.z;
    static State before;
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
        if (const Override* o = at_pc(m)) {
            before.save(m);
            g_broken = false;
            g_clock.start(until);
            hooks_trial_begin();
            {
                IoGuard guard(m, before);
                Ctx c{m, z};
                z.ei_delay = 0;
                o->fn(c);
            }
            const bool ok = !g_broken && safe(m, g_clock.ended, before.io);
            hooks_trial_end(ok);
            note(int(o - kOverrides), ok);
            if (!ok) {
                before.restore(m);
                stats.rolled_back++;
                rt::step_block(m);
            } else {
                stats.runs++;
                if (g_clock.ended > 0) {
                    m.cpu_lines_ahead = g_clock.ended - 1;
                    return;
                }
            }
            continue;
        }
        rt::step_block(m);
    }
}

void print_stats(FILE* f) {
    int on = 0, used = 0;
    for (int i = 0; i < kOverrideCount; i++) {
        on += enabled.size() > size_t(i) && enabled[size_t(i)];
        used += stood.size() > size_t(i) && stood[size_t(i)] > 0;
    }
    fprintf(f, "engine: %d routines on, %d of them ran; %llu runs, %llu put back for the original (an interrupt or the "
               "frame's end due), %llu routines retired (gave up %d times, never stood)\n",
            on, used, (unsigned long long)stats.runs, (unsigned long long)stats.rolled_back,
            (unsigned long long)stats.retired, kRetireAfter);
}

}
