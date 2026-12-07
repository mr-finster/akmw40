#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>
#include "z80ops.h"
extern "C" {
#include "../third_party/z80/z80.h"
uint8_t sz_get_f(z80* z);
void sz_set_f(z80* z, uint8_t v);
void sz_irq(z80* z, uint8_t data);
void sz_nmi(z80* z);
}

ZBus zbus;

struct Mem {
    uint8_t m[65536];
    std::vector<uint16_t> writes;
    std::vector<std::pair<uint16_t, uint8_t>> outs;
    std::vector<uint16_t> ins;
    void clear_logs() { writes.clear(); outs.clear(); ins.clear(); }
};
static Mem* cur;
static uint8_t port_val(uint8_t p) { return uint8_t((p * 167 + 89) ^ (p >> 3)); }
static void our_wslow(uint16_t a, uint8_t v) { cur->m[a] = v; cur->writes.push_back(a); }
static uint8_t our_in(uint16_t p) { cur->ins.push_back(p); return port_val(uint8_t(p)); }
static void our_out(uint16_t p, uint8_t v) { cur->outs.push_back({p, v}); }
static void use(Mem& m) {
    cur = &m;
    for (int i = 0; i < 64; i++) { zbus.rpage[i] = m.m + i * 1024; zbus.wpage[i] = nullptr; }
    zbus.wslow = our_wslow; zbus.in = our_in; zbus.out = our_out;
}

static uint8_t sz_rd(void* u, uint16_t a) { return ((Mem*)u)->m[a]; }
static void sz_wr(void* u, uint16_t a, uint8_t v) { ((Mem*)u)->m[a] = v; ((Mem*)u)->writes.push_back(a); }
static uint8_t sz_in(z80*, uint8_t p) { return port_val(p); }
static void sz_out(z80* z, uint8_t p, uint8_t v) { ((Mem*)z->userdata)->outs.push_back({p, v}); }

static void to_sz(const Z80& s, z80* z, Mem* m) {
    memset(z, 0, sizeof *z);
    z->read_byte = sz_rd; z->write_byte = sz_wr; z->port_in = sz_in; z->port_out = sz_out; z->userdata = m;
    z->a = s.a; z->b = s.b; z->c = s.c; z->d = s.d; z->e = s.e; z->h = s.h; z->l = s.l;
    sz_set_f(z, s.f);
    z->a_ = s.a2; z->f_ = s.f2; z->b_ = s.b2; z->c_ = s.c2; z->d_ = s.d2; z->e_ = s.e2; z->h_ = s.h2; z->l_ = s.l2;
    z->ix = s.ix; z->iy = s.iy; z->sp = s.sp; z->pc = s.pc; z->mem_ptr = s.wz; z->i = s.i; z->r = s.r;
    z->iff1 = s.iff1; z->iff2 = s.iff2; z->interrupt_mode = s.im; z->halted = s.halted;
}
static Z80 from_sz(z80* z) {
    Z80 s{};
    s.a = z->a; s.b = z->b; s.c = z->c; s.d = z->d; s.e = z->e; s.h = z->h; s.l = z->l; s.f = sz_get_f(z);
    s.a2 = z->a_; s.f2 = z->f_; s.b2 = z->b_; s.c2 = z->c_; s.d2 = z->d_; s.e2 = z->e_; s.h2 = z->h_; s.l2 = z->l_;
    s.ix = z->ix; s.iy = z->iy; s.sp = z->sp; s.pc = z->pc; s.wz = z->mem_ptr; s.i = z->i; s.r = z->r;
    s.iff1 = z->iff1; s.iff2 = z->iff2; s.im = z->interrupt_mode; s.halted = z->halted; s.cyc = z->cyc;
    return s;
}

struct Excl {
    uint8_t fmask = 0xff;
    bool wz = true, cyc = true, iff1 = true, im = true, r = true, a = true;
};

static std::string diff(const Z80& x, const Z80& y, const Excl& e, bool cmp_ei = false) {
    std::string s;
    char buf[96];
#define CMP(fld, w) if (x.fld != y.fld) { snprintf(buf, sizeof buf, " " #fld ":%0" #w "x/%0" #w "x", unsigned(x.fld), unsigned(y.fld)); s += buf; }
    if (e.a) CMP(a, 2)
    CMP(b, 2) CMP(c, 2) CMP(d, 2) CMP(e, 2) CMP(h, 2) CMP(l, 2)
    CMP(a2, 2) CMP(f2, 2) CMP(b2, 2) CMP(c2, 2) CMP(d2, 2) CMP(e2, 2) CMP(h2, 2) CMP(l2, 2)
    CMP(ix, 4) CMP(iy, 4) CMP(sp, 4) CMP(pc, 4) CMP(i, 2) CMP(iff2, 1) CMP(halted, 1)
    if (e.r) CMP(r, 2)
    if (e.wz) CMP(wz, 4)
    if (e.cyc) CMP(cyc, 1)
    if (e.iff1) CMP(iff1, 1)
    if (e.im) CMP(im, 1)
    if (cmp_ei) CMP(ei_delay, 1)
#undef CMP
    if ((x.f ^ y.f) & e.fmask) { snprintf(buf, sizeof buf, " f:%02x/%02x", x.f, y.f); s += buf; }
    return s;
}

static std::mt19937_64 rng(12345);
static uint8_t rb() { return uint8_t(rng()); }

static Z80 rand_state() {
    Z80 s{};
    s.a = rb(); s.f = rb(); s.b = rb(); s.c = rb(); s.d = rb(); s.e = rb(); s.h = rb(); s.l = rb();
    s.a2 = rb(); s.f2 = rb(); s.b2 = rb(); s.c2 = rb(); s.d2 = rb(); s.e2 = rb(); s.h2 = rb(); s.l2 = rb();
    s.ix = uint16_t(rng()); s.iy = uint16_t(rng()); s.sp = uint16_t(rng()); s.pc = uint16_t(rng());
    s.wz = uint16_t(rng()); s.i = rb(); s.r = rb();
    s.iff1 = rb() & 1; s.iff2 = rb() & 1; s.im = uint8_t(rng() % 3);
    switch (rng() % 8) {
    case 0: s.b = 0; s.c = 1; break;
    case 1: s.b = 1; break;
    case 2: s.b = 0; break;
    }
    return s;
}

static Mem base, mA, mB;
static void restore(Mem& m, uint16_t pc) {
    for (uint16_t a : m.writes) m.m[a] = base.m[a];
    for (int i = 0; i < 8; i++) m.m[uint16_t(pc + i)] = base.m[uint16_t(pc + i)];
    m.clear_logs();
}

static const char* GN[] = {"", "cb", "ed", "dd", "fd", "ddcb", "fdcb"};

static void classify(const uint8_t* m, uint16_t pc, int& g, int& op, int& off) {
    off = 0;
    auto at = [&](int i) { return m[uint16_t(pc + off + i)]; };
    while ((at(0) == 0xdd || at(0) == 0xfd) && (at(1) == 0xdd || at(1) == 0xfd || at(1) == 0xed) && off < 8) off++;
    uint8_t b0 = at(0);
    if (b0 == 0xcb) { g = 1; op = at(1); }
    else if (b0 == 0xed) { g = 2; op = at(1); }
    else if (b0 == 0xdd || b0 == 0xfd) {
        if (at(1) == 0xcb) { g = b0 == 0xdd ? 5 : 6; op = at(3); }
        else { g = b0 == 0xdd ? 3 : 4; op = at(1); }
    } else { g = 0; op = b0; }
}

static Excl exclusions(int g, int op) {
    Excl e;
    if (g == 2) {
        int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
        if (op == 0x57 || op == 0x5f) e.fmask = uint8_t(~(FX | FY));
        if (x == 1 && z == 0) e.fmask = uint8_t(~(FX | FY));
        if (x == 1 && (z == 0 || z == 1) && y != 7) e.wz = false;
        if (x == 2 && y >= 4 && z == 2) { e.fmask = FZ; e.wz = false; }
        if (x == 2 && y >= 4 && z == 3) { e.fmask = FZ; if (y & 1) e.wz = false; }
        if (op == 0xb1 || op == 0xb9) e.wz = false;
        if (op == 0x4d) e.iff1 = false;
        if (op == 0x4e || op == 0x6e) e.im = false;
        if (op == 0xbb) e.cyc = false;
    }
    if (g == 0 && (op == 0x18 || op == 0xdb)) e.wz = false;
    if ((g == 3 || g == 4) && (op == 0x22 || op == 0x2a || op == 0xe9)) e.wz = false;
    if ((g == 3 || g == 4) && (op == 0x18 || op == 0xdb)) e.wz = false;
    return e;
}

static bool port_hi_ok(int g, int op, const Z80& s, const Mem& m) {
    int want;
    if ((g == 0 || g == 3 || g == 4) && (op == 0xd3 || op == 0xdb)) want = s.a;
    else if (g == 2 && ((op & 0xc6) == 0x40 || (op & 0xe7) == 0xa2)) want = s.b;
    else if (g == 2 && (op & 0xe7) == 0xa3) want = uint8_t(s.b - 1);
    else return m.outs.empty() && m.ins.empty();
    for (auto& o : m.outs) if ((o.first >> 8) != want) return false;
    for (auto p : m.ins) if ((p >> 8) != want) return false;
    return true;
}

static long fails_total;
static int fail_shown[7][256];
static void report(const char* what, int g, int op, const uint8_t* bytes, const std::string& d) {
    fails_total++;
    if (fail_shown[g][op]++ < 3)
        printf("MISMATCH %s [%s %02x] bytes %02x %02x %02x %02x %02x: ours/theirs%s\n", what, GN[g], op, bytes[0],
               bytes[1], bytes[2], bytes[3], bytes[4], d.c_str());
}

static std::string mem_diff(const Mem& a, const Mem& b) {
    std::string s;
    char buf[64];
    auto chk = [&](uint16_t x) {
        if (a.m[x] != b.m[x] && s.size() < 200) { snprintf(buf, sizeof buf, " mem[%04x]:%02x/%02x", x, a.m[x], b.m[x]); s += buf; }
    };
    for (auto x : a.writes) chk(x);
    for (auto x : b.writes) chk(x);
    if (a.outs.size() != b.outs.size()) s += " out-count";
    else
        for (size_t i = 0; i < a.outs.size(); i++)
            if (uint8_t(a.outs[i].first) != uint8_t(b.outs[i].first) || a.outs[i].second != b.outs[i].second) {
                snprintf(buf, sizeof buf, " out%zu:%02x=%02x/%02x=%02x", i, uint8_t(a.outs[i].first), a.outs[i].second,
                         uint8_t(b.outs[i].first), b.outs[i].second);
                s += buf;
            }
    return s;
}

static void fresh_base() {
    for (auto& x : base.m) x = rb();
    memcpy(mA.m, base.m, sizeof base.m);
    memcpy(mB.m, base.m, sizeof base.m);
}

static long run_ops(int iters) {
    long n = 0;
    static long per[7][256];
    for (int g = 0; g < 7; g++)
        for (int op = 0; op < 256; op++) {
            if (g == 0 && (op == 0xcb || op == 0xed || op == 0xdd || op == 0xfd)) continue;
            if ((g == 3 || g == 4) && op == 0xcb) continue;
            for (int it = 0; it < iters; it++) {
                if ((n & 255) == 0) fresh_base();
                n++;
                Z80 s = rand_state();
                uint8_t* m = mA.m;
                uint8_t bytes[8];
                for (int i = 0; i < 8; i++) bytes[i] = rb();
                switch (g) {
                case 0: bytes[0] = uint8_t(op); break;
                case 1: bytes[0] = 0xcb; bytes[1] = uint8_t(op); break;
                case 2: bytes[0] = 0xed; bytes[1] = uint8_t(op); break;
                case 3: case 4: bytes[0] = g == 3 ? 0xdd : 0xfd; bytes[1] = uint8_t(op); break;
                default: bytes[0] = g == 5 ? 0xdd : 0xfd; bytes[1] = 0xcb; bytes[3] = uint8_t(op); break;
                }
                for (int i = 0; i < 8; i++) mA.m[uint16_t(s.pc + i)] = mB.m[uint16_t(s.pc + i)] = bytes[i];
                if (rng() % 4 == 0) s.a = m[get_hl(s)];
                int eg, eop, off;
                classify(m, s.pc, eg, eop, off);
                per[eg][eop]++;
                Excl ex = exclusions(eg, eop);
                if (off && eg == 2 && eop == 0x5f) { ex.a = false; ex.fmask = uint8_t(~(FS | FZ | FX | FY)); }
                if (eop == 0xd3 && (eg == 0 || eg == 3 || eg == 4) && m[uint16_t(s.pc + off + (eg ? 2 : 1))] == 0xff) ex.wz = false;
                if (off && eg == 2 && eop == 0x4f) ex.r = false;

                z80 zz;
                to_sz(s, &zz, &mB);
                z80_step(&zz);
                Z80 theirs = from_sz(&zz);

                Z80 ours = s;
                use(mA);
                for (int k = 0; k <= off; k++) z80_step(ours);
                Z80 cmp = ours;
                if (ours.halted) cmp.pc = uint16_t(cmp.pc + 1);
                std::string d = diff(cmp, theirs, ex);
                bool is_ei = (eg == 0 || eg == 3 || eg == 4) && eop == 0xfb;
                if (ours.ei_delay != is_ei) d += " ei_delay";
                d += mem_diff(mA, mB);
                if (!port_hi_ok(eg, eop, s, mA)) d += " port-high-byte";
                if (!d.empty()) report("step", eg, eop, bytes, d);
                restore(mA, s.pc);
                restore(mB, s.pc);
            }
        }
    int missing = 0;
    for (int g = 0; g < 7; g++)
        for (int op = 0; op < 256; op++) {
            bool want = !(g == 0 && (op == 0xcb || op == 0xed || op == 0xdd || op == 0xfd)) &&
                        !((g == 3 || g == 4) && (op == 0xcb || op == 0xdd || op == 0xfd || op == 0xed));
            if (want && per[g][op] < iters / 2) missing++;
        }
    printf("step vs superzazu: %ld cases, %d opcodes under-covered\n", n, missing);
    return n;
}

static long run_irq(int iters) {
    long n = 0;
    for (int it = 0; it < iters; it++) {
        if ((it & 255) == 0) fresh_base();
        Z80 s = rand_state();
        int kind = it % 3;
        s.halted = (rng() & 1) || kind == 0;
        if (s.halted) mA.m[s.pc] = mB.m[s.pc] = 0x76;
        if (kind == 1 && s.im == 2) {
            uint16_t v = uint16_t((s.i << 8) | 0xff);
            auto near = [&](uint16_t a) { return uint16_t(a - uint16_t(s.sp - 2)) < 2; };
            if (near(v) || near(uint16_t(v + 1))) { restore(mA, s.pc); restore(mB, s.pc); continue; }
        }
        n++;
        z80 zz;
        Z80 t = s;
        if (s.halted) t.pc = uint16_t(t.pc + 1);
        to_sz(t, &zz, &mB);
        Z80 ours = s;
        use(mA);
        Excl ex;
        if (kind == 0) { z80_step(&zz); z80_step(ours); }
        else if (kind == 1) { sz_irq(&zz, 0xff); z80_irq(ours); if (s.im == 0) ex.cyc = ex.r = false; }
        else { sz_nmi(&zz); z80_nmi(ours); }
        Z80 theirs = from_sz(&zz);
        Z80 cmp = ours;
        if (ours.halted) cmp.pc = uint16_t(cmp.pc + 1);
        std::string d = diff(cmp, theirs, ex) + mem_diff(mA, mB);
        if (!d.empty()) {
            uint8_t b[5] = {uint8_t(kind), s.im, s.iff1, s.halted, 0};
            report(kind == 0 ? "halt" : kind == 1 ? "irq" : "nmi", 0, 0, b, d);
        }
        restore(mA, s.pc);
        restore(mB, s.pc);
    }
    Z80 s{};
    use(mA);
    mA.m[0x100] = 0xfb; mA.m[0x101] = 0x00;
    s.pc = 0x100; s.sp = 0x8000; s.im = 1;
    z80_step(s);
    bool ok = z80_irq(s) == 0 && s.iff1;
    z80_step(s);
    ok = ok && z80_irq(s) == 13 && s.pc == 0x38 && rd16(0x7ffe) == 0x102;
    s.pc = 0x200; mA.m[0x200] = 0x76; s.iff1 = s.iff2 = 1; s.sp = 0x8000;
    z80_step(s);
    ok = ok && s.halted && s.pc == 0x200 && z80_step(s) == 4 && s.pc == 0x200;
    ok = ok && z80_irq(s) == 13 && !s.halted && rd16(0x7ffe) == 0x201;
    if (!ok) { printf("MISMATCH ei/halt sequence\n"); fails_total++; }
    restore(mA, 0x100); restore(mA, 0x200);
    memcpy(mA.m, base.m, sizeof base.m);
    printf("halt/irq/nmi vs superzazu: %ld cases (+ ei/halt sequence)\n", n);
    return n;
}

struct RecCase {
    void (*fn)(Z80&);
    uint16_t addr;
    uint8_t len, bytes[4];
    int cycles, ends;
    const char* text;
};
#include "z80_rec_cases.inc"

static long run_rec(int states) {
    long n = 0;
    int ncase = int(sizeof rec_cases / sizeof rec_cases[0]);
    for (int k = 0; k < ncase; k++) {
        const RecCase& rc = rec_cases[k];
        for (int it = 0; it < states; it++) {
            if ((n & 255) == 0) fresh_base();
            n++;
            Z80 s = rand_state();
            s.pc = rc.addr;
            s.ei_delay = rng() & 1;
            for (int i = 0; i < 4; i++) mA.m[uint16_t(rc.addr + i)] = mB.m[uint16_t(rc.addr + i)] = rc.bytes[i];
            if (rng() % 4 == 0) s.a = mA.m[get_hl(s)];
            Z80 x = s, y = s;
            use(mA);
            bool ends = z80_ends_block(rc.addr);
            z80_step(x);
            use(mB);
            y.ei_delay = 0;
            y.pc = uint16_t(rc.addr + rc.len);
            rc.fn(y);
            y.cyc += rc.cycles;
            Excl all;
            std::string d = diff(x, y, all, true);
            if (x.f != y.f) d += " f";
            if (x.r != y.r) d += " r";
            if (mA.outs != mB.outs) d += " outs";
            if (mA.ins != mB.ins) d += " ins";
            d += mem_diff(mA, mB);
            if (ends != bool(rc.ends)) d += " ends_block";
            if (!d.empty()) {
                fails_total++;
                if (fail_shown[0][k & 255]++ < 2) printf("MISMATCH rec %04x %s: interp/snippet%s\n", rc.addr, rc.text, d.c_str());
            }
            restore(mA, rc.addr);
            restore(mB, rc.addr);
        }
    }
    printf("snippets vs interpreter: %d cases x %d states = %ld\n", ncase, states, n);
    return n;
}

int main(int argc, char** argv) {
    int iters = argc > 1 ? atoi(argv[1]) : 2000;
    run_ops(iters);
    run_irq(iters * 30);
    memset(fail_shown, 0, sizeof fail_shown);
    run_rec(iters / 20 > 0 ? iters / 20 : 1);
    printf("%s: %ld mismatches\n", fails_total ? "FAIL" : "PASS", fails_total);
    return fails_total ? 1 : 0;
}
