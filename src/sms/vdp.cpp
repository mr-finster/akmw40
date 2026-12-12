#include <cstdio>
#include <cstdlib>
#include <memory>
#include "vdp.h"

namespace sms {

void Vdp::reset() {
    memset(vram, 0, sizeof vram);
    memset(cram, 0, sizeof cram);
    memset(reg, 0, sizeof reg);
    reg[2] = 0x0e;
    reg[5] = 0x7e;
    reg[10] = 0xff;
    addr = 0; code = 0; latch = 0; second = false; readbuf = 0; status = 0;
    line_irq = false; line_counter = 0xff; vscroll_latched = 0; line = 0;
    memset(fb, 0, sizeof fb);
}

void Vdp::settle() {
    addr &= 0x3fff;
    code &= 3;
    auto flag = [](bool& f) {
        uint8_t v;
        memcpy(&v, &f, 1);
        f = v != 0;
    };
    flag(second), flag(line_irq);
    for (uint8_t& c : cram) c &= 0x3f;
    if (line < 0 || line >= kLines) line = 0;
}

uint8_t Vdp::read_data() {
    second = false;
    uint8_t v = readbuf;
    readbuf = vram[addr & 0x3fff];
    addr = (addr + 1) & 0x3fff;
    return v;
}

uint8_t Vdp::read_control() {
    second = false;
    uint8_t v = status | 0x1f;
    status = 0;
    line_irq = false;
    return v;
}

void Vdp::write_data(uint8_t v) {
    second = false;
    static const char* watch = getenv("AK_VRAM_WATCH");
    if (watch && code != 3) {
        static unsigned lo = 0, hi = 0, from = 0;
        static bool parsed = false;
        if (!parsed) sscanf(watch, "%x:%x:%u", &lo, &hi, &from), parsed = true;
        const unsigned a = addr & 0x3fff;
        if (a >= lo && a <= hi && frames >= from) fprintf(stderr, "vram write: frame %u addr %04x value %02x\n", frames, a, v);
    }
    if (code == 3) cram[addr & 0x1f] = v & 0x3f;
    else vram[addr & 0x3fff] = v;
    readbuf = v;
    addr = (addr + 1) & 0x3fff;
}

void Vdp::write_control(uint8_t v) {
    if (!second) {
        latch = v;
        addr = (addr & 0x3f00) | v;
        second = true;
        return;
    }
    second = false;
    code = v >> 6;
    addr = ((v & 0x3f) << 8) | latch;
    if (code == 0) {
        readbuf = vram[addr];
        addr = (addr + 1) & 0x3fff;
    } else if (code == 2) {
        reg[v & 0x0f] = latch;
    }
}

uint8_t Vdp::vcounter() const {
    return line <= 0xda ? uint8_t(line) : uint8_t(line - 6);
}

uint8_t Vdp::hcounter(int cycle) const {
    return uint8_t((cycle * 342 / kCyclesPerLine) >> 1);
}

bool Vdp::start_line(int y, bool picture) {
    line = y;
    if (y == 0) {
        vscroll_latched = reg[9];
        memcpy(rec.vram, vram, sizeof vram);
        rec.frame = frames;
    }
    if (y <= 192) {
        if (line_counter == 0) {
            line_counter = reg[10];
            line_irq = true;
        } else {
            line_counter--;
        }
    } else {
        line_counter = reg[10];
    }
    if (y == 193) status |= 0x80;
    if (y < kHeight) {
        LineState& ls = rec.line[y];
        memcpy(ls.reg, reg, sizeof ls.reg);
        memcpy(ls.cram, cram, sizeof ls.cram);
        ls.vscroll = vscroll_latched;
        draw_line(y, picture);
        const int row = ((y + vscroll_latched) % 224) >> 3;
        const uint16_t a = uint16_t((name_base() + row * 64) & 0x3fff);
        memcpy(rec.vram + a, vram + a, 64);
    }
    if (y == kHeight) {
        frames++;
        return true;
    }
    return false;
}

namespace {
struct Spread {
    uint64_t left[256], flip[256];
    Spread() {
        for (int b = 0; b < 256; b++) {
            uint64_t l = 0, f = 0;
            for (int px = 0; px < 8; px++) {
                l |= uint64_t((b >> (7 - px)) & 1) << (8 * px);
                f |= uint64_t((b >> px) & 1) << (8 * px);
            }
            left[b] = l, flip[b] = f;
        }
    }
};
const Spread kSpread;
constexpr bool kLittle = __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__;
inline uint64_t row8(const uint8_t* p, const uint64_t* t) { return t[p[0]] | t[p[1]] << 1 | t[p[2]] << 2 | t[p[3]] << 3; }
}

void Vdp::draw_line(int y, bool picture) {
    uint32_t* out = fb + y * kWidth;
    uint32_t backdrop = colour(cram[16 + (reg[7] & 15)]);
    if (!(reg[1] & 0x40)) {
        if (picture)
            for (int x = 0; x < kWidth; x++) out[x] = backdrop;
        return;
    }
    uint8_t bgidx[kWidth + 8];
    const uint16_t nt = name_base();
    const uint8_t hs = (reg[0] & 0x40) && y < 16 ? 0 : reg[8];
    const int fine = hs & 7;
    for (int col = 0; col < 32 && picture; col++) {
        const uint8_t vs = (reg[0] & 0x80) && col >= 24 ? 0 : vscroll_latched;
        int row = y + vs;
        if (row >= 224) row -= 224;
        const int ntcol = (col - (hs >> 3)) & 31;
        const uint16_t e = vram[nt + row / 8 * 64 + ntcol * 2] | (vram[nt + row / 8 * 64 + ntcol * 2 + 1] << 8);
        const int tile = e & 0x1ff;
        int ty = row & 7;
        if (e & 0x400) ty = 7 - ty;
        const uint64_t c8 = row8(vram + tile * 32 + ty * 4, (e & 0x200) ? kSpread.flip : kSpread.left);
        const uint8_t pal = (e & 0x800) ? 16 : 0;
        const uint8_t pri = (e & 0x1000) ? 0x80 : 0;
        uint8_t* o = bgidx + col * 8 + fine;
        constexpr uint64_t kOnes = 0x0101010101010101ull;
        const uint64_t lit = (c8 + 0x7f * kOnes) & (0x80 * kOnes);
        const uint64_t v8 = c8 | (pal ? 0x10 * kOnes : 0) | (pri ? lit : 0);
        if constexpr (kLittle) memcpy(o, &v8, 8);
        else
            for (int px = 0; px < 8; px++) o[px] = uint8_t(v8 >> (8 * px));
        if (col == 0 && fine) {
            const int ntcol0 = (31 - (hs >> 3)) & 31;
            const uint16_t e0 = vram[nt + row / 8 * 64 + ntcol0 * 2] | (vram[nt + row / 8 * 64 + ntcol0 * 2 + 1] << 8);
            int ty0 = row & 7;
            if (e0 & 0x400) ty0 = 7 - ty0;
            const uint64_t d8 = row8(vram + (e0 & 0x1ff) * 32 + ty0 * 4, (e0 & 0x200) ? kSpread.flip : kSpread.left);
            for (int px = 8 - fine; px < 8; px++) {
                const uint8_t c = uint8_t(d8 >> (8 * px));
                bgidx[px - (8 - fine)] = (c && (e0 & 0x1000) ? 0x80 : 0) | ((e0 & 0x800) ? 16 : 0) | c;
            }
        }
    }

    uint8_t spr[kWidth];
    memset(spr, 0, sizeof spr);
    const uint16_t sat = sat_base();
    const int h = (reg[1] & 0x02) ? 16 : 8;
    int count = 0;
    for (int i = 0; i < 64; i++) {
        const int sy = vram[sat + i];
        if (sy == 0xd0) break;
        int top = sy + 1;
        if (top > 240) top -= 256;
        if (y < top || y >= top + h) continue;
        if (++count > 8) {
            status |= 0x40;
            break;
        }
        int sx = vram[sat + 0x80 + i * 2];
        if (reg[0] & 0x08) sx -= 8;
        int tile = vram[sat + 0x81 + i * 2];
        if (h == 16) tile &= 0xfe;
        const int r = y - top;
        const uint64_t c8 = row8(vram + sprite_tiles() + (tile + (r >> 3)) * 32 + (r & 7) * 4, kSpread.left);
        if (!c8) continue;
        for (int px = 0; px < 8; px++) {
            const int x = sx + px;
            if (x < 0 || x >= kWidth) continue;
            const uint8_t c = uint8_t(c8 >> (8 * px));
            if (!c) continue;
            if (spr[x]) {
                status |= 0x20;
                continue;
            }
            spr[x] = 16 | c;
        }
    }

    if (!picture) return;
    uint32_t rgb[32];
    for (int i = 0; i < 32; i++) rgb[i] = colour(cram[i]);
    for (int x = 0; x < kWidth; x++) {
        const uint8_t b = bgidx[x];
        uint8_t c = (spr[x] && !((b & 0x80) && (b & 15))) ? spr[x] : (b & 31);
        out[x] = rgb[c];
    }
    if (reg[0] & 0x20)
        for (int x = 0; x < 8; x++) out[x] = backdrop;
}

void draw_recorded(const FrameRecord& rec, uint32_t* out) {
    static thread_local std::unique_ptr<Vdp> scratch;
    if (!scratch) scratch = std::make_unique<Vdp>();
    Vdp& v = *scratch;
    memcpy(v.vram, rec.vram, sizeof v.vram);
    for (int y = 0; y < kHeight; y++) {
        const LineState& ls = rec.line[y];
        memcpy(v.reg, ls.reg, sizeof ls.reg);
        memcpy(v.cram, ls.cram, sizeof v.cram);
        v.vscroll_latched = ls.vscroll;
        v.draw_line(y, true);
    }
    memcpy(out, v.fb, sizeof v.fb);
}

}
