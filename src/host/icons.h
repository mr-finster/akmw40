#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace icons {

enum Id : int { kNone = 0, kAlex, kBag, kRice, kRing, kBike, kCopter, kCane, kPowder, kCapA, kCapB, kCrown, kGhost, kFoodRice, kFoodBurger, kFrog, kCount };

void build(const std::vector<uint8_t>& rom);
void set_food(int which, const uint8_t* item96, const int dx[3], const std::vector<uint8_t>& rom);
void show_food(int food);
const uint32_t* get(int id);
int for_label(const std::string& label);

}
