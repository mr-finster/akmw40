#pragma once
#include "z80.h"

inline void inc_r(Z80& c, int n) { c.r = uint8_t((c.r & 0x80) | ((c.r + n) & 0x7f)); }

inline uint16_t get_bc(const Z80& c) { return uint16_t(c.b << 8 | c.c); }
inline uint16_t get_de(const Z80& c) { return uint16_t(c.d << 8 | c.e); }
inline uint16_t get_hl(const Z80& c) { return uint16_t(c.h << 8 | c.l); }
inline uint16_t get_af(const Z80& c) { return uint16_t(c.a << 8 | c.f); }
inline void set_bc(Z80& c, uint16_t v) { c.b = uint8_t(v >> 8); c.c = uint8_t(v); }
inline void set_de(Z80& c, uint16_t v) { c.d = uint8_t(v >> 8); c.e = uint8_t(v); }
inline void set_hl(Z80& c, uint16_t v) { c.h = uint8_t(v >> 8); c.l = uint8_t(v); }
inline void set_af(Z80& c, uint16_t v) { c.a = uint8_t(v >> 8); c.f = uint8_t(v); }
inline void set_hi(uint16_t& r, uint8_t v) { r = uint16_t((r & 0x00ff) | (v << 8)); }
inline void set_lo(uint16_t& r, uint8_t v) { r = uint16_t((r & 0xff00) | v); }

inline uint8_t f_par(uint8_t v) { v ^= v >> 4; return ((0x6996 >> (v & 15)) & 1) ? 0 : FP; }
inline uint8_t f_sz53(uint8_t v) { return uint8_t((v & (FS | FY | FX)) | (v ? 0 : FZ)); }
inline uint8_t f_sz53p(uint8_t v) { return uint8_t(f_sz53(v) | f_par(v)); }

inline void push16(Z80& c, uint16_t v) {
    c.sp = uint16_t(c.sp - 1); wr8(c.sp, uint8_t(v >> 8));
    c.sp = uint16_t(c.sp - 1); wr8(c.sp, uint8_t(v));
}
inline uint16_t pop16(Z80& c) { uint16_t v = rd16(c.sp); c.sp = uint16_t(c.sp + 2); return v; }
inline uint16_t ex_sp(Z80& c, uint16_t v) { uint16_t t = rd16(c.sp); wr16(c.sp, v); c.wz = t; return t; }
inline void ex_af(Z80& c) {
    uint8_t t = c.a; c.a = c.a2; c.a2 = t;
    t = c.f; c.f = c.f2; c.f2 = t;
}
inline void ex_de_hl(Z80& c) {
    uint8_t t = c.d; c.d = c.h; c.h = t;
    t = c.e; c.e = c.l; c.l = t;
}
inline void exx(Z80& c) {
    uint8_t t;
    t = c.b; c.b = c.b2; c.b2 = t;  t = c.c; c.c = c.c2; c.c2 = t;
    t = c.d; c.d = c.d2; c.d2 = t;  t = c.e; c.e = c.e2; c.e2 = t;
    t = c.h; c.h = c.h2; c.h2 = t;  t = c.l; c.l = c.l2; c.l2 = t;
}

inline void op_add8(Z80& c, uint8_t v, unsigned cy) {
    unsigned r = c.a + v + cy;
    uint8_t r8 = uint8_t(r);
    c.f = uint8_t(f_sz53(r8) | ((c.a ^ v ^ r8) & FH) | (((c.a ^ r8) & (v ^ r8) & 0x80) >> 5) | ((r >> 8) & FC));
    c.a = r8;
}
inline uint8_t op_sub8(Z80& c, uint8_t a, uint8_t v, unsigned cy) {
    unsigned r = unsigned(a) - v - cy;
    uint8_t r8 = uint8_t(r);
    c.f = uint8_t(f_sz53(r8) | ((a ^ v ^ r8) & FH) | (((a ^ v) & (a ^ r8) & 0x80) >> 5) | FN | ((r >> 8) & FC));
    return r8;
}
inline void op_add(Z80& c, uint8_t v) { op_add8(c, v, 0); }
inline void op_adc(Z80& c, uint8_t v) { op_add8(c, v, c.f & FC); }
inline void op_sub(Z80& c, uint8_t v) { c.a = op_sub8(c, c.a, v, 0); }
inline void op_sbc(Z80& c, uint8_t v) { c.a = op_sub8(c, c.a, v, c.f & FC); }
inline void op_cp(Z80& c, uint8_t v) {
    op_sub8(c, c.a, v, 0);
    c.f = uint8_t((c.f & ~(FX | FY)) | (v & (FX | FY)));
}
inline void op_neg(Z80& c) { c.a = op_sub8(c, 0, c.a, 0); }
inline void op_and(Z80& c, uint8_t v) { c.a &= v; c.f = uint8_t(f_sz53p(c.a) | FH); }
inline void op_xor(Z80& c, uint8_t v) { c.a ^= v; c.f = f_sz53p(c.a); }
inline void op_or(Z80& c, uint8_t v) { c.a |= v; c.f = f_sz53p(c.a); }
inline uint8_t op_inc8(Z80& c, uint8_t v) {
    uint8_t r = uint8_t(v + 1);
    c.f = uint8_t((c.f & FC) | f_sz53(r) | ((r & 0x0f) ? 0 : FH) | (r == 0x80 ? FP : 0));
    return r;
}
inline uint8_t op_dec8(Z80& c, uint8_t v) {
    uint8_t r = uint8_t(v - 1);
    c.f = uint8_t((c.f & FC) | FN | f_sz53(r) | ((v & 0x0f) ? 0 : FH) | (r == 0x7f ? FP : 0));
    return r;
}

inline void op_rlca(Z80& c) {
    c.a = uint8_t(c.a << 1 | c.a >> 7);
    c.f = uint8_t((c.f & (FS | FZ | FP)) | (c.a & (FX | FY | FC)));
}
inline void op_rrca(Z80& c) {
    uint8_t cy = c.a & 1;
    c.a = uint8_t(c.a >> 1 | c.a << 7);
    c.f = uint8_t((c.f & (FS | FZ | FP)) | (c.a & (FX | FY)) | cy);
}
inline void op_rla(Z80& c) {
    uint8_t cy = c.a >> 7;
    c.a = uint8_t(c.a << 1 | (c.f & FC));
    c.f = uint8_t((c.f & (FS | FZ | FP)) | (c.a & (FX | FY)) | cy);
}
inline void op_rra(Z80& c) {
    uint8_t cy = c.a & 1;
    c.a = uint8_t(c.a >> 1 | (c.f & FC) << 7);
    c.f = uint8_t((c.f & (FS | FZ | FP)) | (c.a & (FX | FY)) | cy);
}
inline void op_daa(Z80& c) {
    uint8_t a = c.a, corr = 0, cy = c.f & FC, h;
    if ((c.f & FH) || (a & 0x0f) > 9) corr = 0x06;
    if (cy || a > 0x99) { corr |= 0x60; cy = FC; }
    if (c.f & FN) { h = ((c.f & FH) && (a & 0x0f) < 6) ? FH : 0; a = uint8_t(a - corr); }
    else { h = ((a & 0x0f) > 9) ? FH : 0; a = uint8_t(a + corr); }
    c.a = a;
    c.f = uint8_t(f_sz53p(a) | h | (c.f & FN) | cy);
}
inline void op_cpl(Z80& c) {
    c.a = uint8_t(~c.a);
    c.f = uint8_t((c.f & (FS | FZ | FP | FC)) | FH | FN | (c.a & (FX | FY)));
}
inline void op_scf(Z80& c) { c.f = uint8_t((c.f & (FS | FZ | FP)) | FC | (c.a & (FX | FY))); }
inline void op_ccf(Z80& c) {
    c.f = uint8_t(((c.f & (FS | FZ | FP)) | ((c.f & FC) ? FH : FC) | (c.a & (FX | FY))));
}

#define Z80_ROT(name, expr, cyexpr) \
    inline uint8_t op_##name(Z80& c, uint8_t v) { \
        uint8_t cy = uint8_t(cyexpr), r = uint8_t(expr); \
        c.f = uint8_t(f_sz53p(r) | cy); \
        return r; \
    }
Z80_ROT(rlc, v << 1 | v >> 7, v >> 7)
Z80_ROT(rrc, v >> 1 | v << 7, v & 1)
Z80_ROT(rl, v << 1 | (c.f & FC), v >> 7)
Z80_ROT(rr, v >> 1 | (c.f & FC) << 7, v & 1)
Z80_ROT(sla, v << 1, v >> 7)
Z80_ROT(sra, v >> 1 | (v & 0x80), v & 1)
Z80_ROT(sll, v << 1 | 1, v >> 7)
Z80_ROT(srl, v >> 1, v & 1)
#undef Z80_ROT

inline void op_bit(Z80& c, int n, uint8_t v, uint8_t xy) {
    uint8_t m = uint8_t(v & (1 << n));
    c.f = uint8_t((c.f & FC) | FH | (xy & (FX | FY)) | (m ? (m & FS) : (FZ | FP)));
}

inline uint16_t op_add16(Z80& c, uint16_t a, uint16_t b) {
    uint32_t r = uint32_t(a) + b;
    c.f = uint8_t((c.f & (FS | FZ | FP)) | (((a ^ b ^ r) >> 8) & FH) | ((r >> 8) & (FX | FY)) | (r >> 16));
    c.wz = uint16_t(a + 1);
    return uint16_t(r);
}
inline uint16_t op_adc16(Z80& c, uint16_t a, uint16_t b) {
    uint32_t r = uint32_t(a) + b + (c.f & FC);
    uint16_t r16 = uint16_t(r);
    c.f = uint8_t(((r16 >> 8) & (FS | FX | FY)) | (r16 ? 0 : FZ) | (((a ^ b ^ r) >> 8) & FH) |
                  (((a ^ r) & (b ^ r) & 0x8000) >> 13) | (r >> 16));
    c.wz = uint16_t(a + 1);
    return r16;
}
inline uint16_t op_sbc16(Z80& c, uint16_t a, uint16_t b) {
    uint32_t r = uint32_t(a) - b - (c.f & FC);
    uint16_t r16 = uint16_t(r);
    c.f = uint8_t(((r16 >> 8) & (FS | FX | FY)) | (r16 ? 0 : FZ) | (((a ^ b ^ r) >> 8) & FH) |
                  (((a ^ b) & (a ^ r) & 0x8000) >> 13) | FN | ((r >> 16) & FC));
    c.wz = uint16_t(a + 1);
    return r16;
}

inline void op_rld(Z80& c) {
    uint16_t hl = get_hl(c);
    uint8_t v = rd8(hl);
    wr8(hl, uint8_t(v << 4 | (c.a & 0x0f)));
    c.a = uint8_t((c.a & 0xf0) | v >> 4);
    c.f = uint8_t((c.f & FC) | f_sz53p(c.a));
    c.wz = uint16_t(hl + 1);
}
inline void op_rrd(Z80& c) {
    uint16_t hl = get_hl(c);
    uint8_t v = rd8(hl);
    wr8(hl, uint8_t(c.a << 4 | v >> 4));
    c.a = uint8_t((c.a & 0xf0) | (v & 0x0f));
    c.f = uint8_t((c.f & FC) | f_sz53p(c.a));
    c.wz = uint16_t(hl + 1);
}

inline uint8_t op_in_c(Z80& c) {
    uint16_t bc = get_bc(c);
    uint8_t v = port_in(bc);
    c.f = uint8_t((c.f & FC) | f_sz53p(v));
    c.wz = uint16_t(bc + 1);
    return v;
}

inline void op_ldi(Z80& c, int dir) {
    uint16_t hl = get_hl(c), de = get_de(c), bc = uint16_t(get_bc(c) - 1);
    uint8_t v = rd8(hl);
    wr8(de, v);
    set_hl(c, uint16_t(hl + dir)); set_de(c, uint16_t(de + dir)); set_bc(c, bc);
    uint8_t n = uint8_t(v + c.a);
    c.f = uint8_t((c.f & (FS | FZ | FC)) | (n & FX) | ((n << 4) & FY) | (bc ? FP : 0));
}
inline void op_cpi(Z80& c, int dir) {
    uint16_t hl = get_hl(c), bc = uint16_t(get_bc(c) - 1);
    uint8_t v = rd8(hl), r = uint8_t(c.a - v), h = (c.a ^ v ^ r) & FH;
    uint8_t n = uint8_t(r - (h ? 1 : 0));
    set_hl(c, uint16_t(hl + dir)); set_bc(c, bc);
    c.wz = uint16_t(c.wz + dir);
    c.f = uint8_t((c.f & FC) | FN | h | (r & FS) | (r ? 0 : FZ) | (n & FX) | ((n << 4) & FY) | (bc ? FP : 0));
}
inline void blk_io_flags(Z80& c, uint8_t v, unsigned k) {
    c.f = uint8_t(f_sz53(c.b) | ((v & 0x80) ? FN : 0) | (k > 255 ? (FH | FC) : 0) | f_par(uint8_t((k & 7) ^ c.b)));
}
inline void op_ini(Z80& c, int dir) {
    uint16_t bc = get_bc(c), hl = get_hl(c);
    uint8_t v = port_in(bc);
    c.wz = uint16_t(bc + dir);
    c.b = uint8_t(c.b - 1);
    wr8(hl, v);
    set_hl(c, uint16_t(hl + dir));
    blk_io_flags(c, v, unsigned(v) + uint8_t(c.c + dir));
}
inline void op_outi(Z80& c, int dir) {
    uint16_t hl = get_hl(c);
    uint8_t v = rd8(hl);
    c.b = uint8_t(c.b - 1);
    uint16_t bc = get_bc(c);
    port_out(bc, v);
    c.wz = uint16_t(bc + dir);
    set_hl(c, uint16_t(hl + dir));
    blk_io_flags(c, v, unsigned(v) + c.l);
}
