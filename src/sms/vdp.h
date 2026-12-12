#pragma once
#include <cstdint>
#include <cstring>

namespace sms {

constexpr int kWidth = 256, kHeight = 192, kLines = 262;
constexpr int kCyclesPerLine = 228;

struct LineState {
    uint8_t reg[11];
    uint8_t cram[32];
    uint8_t vscroll;
};

struct FrameRecord {
    uint8_t vram[0x4000];
    LineState line[kHeight];
    uint32_t frame = 0;
};

struct Vdp {
    uint8_t vram[0x4000];
    uint8_t cram[32];
    uint8_t reg[16];
    uint16_t addr = 0;
    uint8_t code = 0;
    uint8_t latch = 0;
    bool second = false;
    uint8_t readbuf = 0;
    uint8_t status = 0;
    bool line_irq = false;
    uint8_t line_counter = 0;
    uint8_t vscroll_latched = 0;
    int line = 0;

    uint32_t fb[kWidth * kHeight];
    FrameRecord rec;
    uint32_t frames = 0;

    void reset();
    void settle();
    uint8_t read_data();
    uint8_t read_control();
    void write_data(uint8_t v);
    void write_control(uint8_t v);
    uint8_t vcounter() const;
    uint8_t hcounter(int cycle_in_line) const;

    bool start_line(int line, bool picture = true);
    bool irq() const {
        return ((status & 0x80) && (reg[1] & 0x20)) || (line_irq && (reg[0] & 0x10));
    }
    void draw_line(int y, bool picture = true);
    static uint32_t colour(uint8_t c) {
        static const uint8_t lv[4] = {0, 85, 170, 255};
        return 0xff000000u | (lv[c & 3] << 16) | (lv[(c >> 2) & 3] << 8) | lv[(c >> 4) & 3];
    }
    uint16_t name_base() const { return (reg[2] & 0x0e) << 10; }
    uint16_t sat_base() const { return (reg[5] & 0x7e) << 7; }
    uint16_t sprite_tiles() const { return (reg[6] & 0x04) << 11; }
};

void draw_recorded(const FrameRecord& rec, uint32_t* out);

}
