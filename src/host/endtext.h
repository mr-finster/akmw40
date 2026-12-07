#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace sms {
struct Machine;
}

namespace endtext {

constexpr int kCells = 28;

void apply(const std::vector<uint8_t>& pristine);
void frame(sms::Machine& m);
void rom_copied();
void rom_copied(sms::Machine& m);
void reset(sms::Machine& m);
uint8_t state_tag(const sms::Machine& m);
void restore(sms::Machine& m, uint8_t tag);

std::vector<uint8_t> encode(const std::string& story, const std::string& the_end);
size_t room();

struct Cell {
    uint8_t row, col;
    bool wide;
    uint32_t cp;
};
void shown(const sms::Machine& m, std::vector<Cell>& out);
void set_shown_override(const std::vector<Cell>* cells);

}
