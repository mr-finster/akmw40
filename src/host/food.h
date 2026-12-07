#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sms {
struct Machine;
}

namespace game::food {

struct Swap {
    std::array<uint8_t, 32> from, to;
};

struct Set {
    bool valid = false;
    std::array<uint8_t, 96> item{};
    std::vector<uint8_t> eating;
    uint8_t top_dx = 4;
    size_t top_dx_at = 0;
};
bool read_set(const std::vector<uint8_t>& rom, Set& out);
bool is_hamburger(const Set& s);
bool save_set(const std::string& path, const Set& s);
bool load_set(const std::string& path, Set& s);
Set drawn_hamburger(const Set& rice);
void recolour_item(Set& s, uint8_t from, uint8_t to);
void centred(const Set& s, int dx[3]);
std::vector<Swap> swaps(const Set& from, const Set& to);
bool unseal(const Set& own, Set& other);
bool have_sealed();
std::vector<uint8_t> block(const Set& s);
std::vector<Swap> hamburger(const std::vector<uint8_t>& rom);
std::array<uint8_t, 96> hamburger_item();
void apply(sms::Machine& m, const std::vector<Swap>& swaps);
struct Held {
    uint16_t tile, swap;
};
void apply(sms::Machine& m, const std::vector<Swap>& swaps, std::vector<Held>& held);
void apply(uint8_t* vram, const std::vector<Swap>& swaps);

}
