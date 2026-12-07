#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace sms {
struct Machine;
}

namespace msgtext {

constexpr int kMaxCells = 27, kMaxLines = 10;
constexpr int kMaxTallLines = 9;
constexpr size_t kRoom = 2965;

void apply(const std::vector<uint8_t>& pristine);
void language_changed();
void hold_english(bool on);
void set_run(bool on);

std::vector<std::string> lines_of(const std::string& text, int cells = kMaxCells);
std::vector<uint8_t> encode_text(const std::string& text);

struct Typed {
    uint8_t tile;
    uint32_t cp;
    bool wide;
};
std::vector<std::vector<Typed>> wrap_lines(const std::string& text, int cells);

void opening(sms::Machine& m, int k);
void wrote(uint16_t vram_addr);

struct Cell {
    uint16_t at;
    uint8_t row, col;
    bool wide;
    uint32_t cp;
};
struct Shown {
    bool on = false;
    uint16_t origin = 0;
    uint16_t data = 0;
    uint8_t cols = 0, rows = 0;
    const std::vector<Cell>* cells = nullptr;
};
Shown shown();
void set_shown_override(const Shown* s);

constexpr size_t kTail = 4;
void snapshot_tail(uint8_t out[kTail]);
void restore_tail(sms::Machine& m, const uint8_t* in, size_t n);
void reset();
void rom_copied(sms::Machine& m);
void frame(const sms::Machine& m);

const uint8_t* jp_glyph(uint32_t cp);

}
