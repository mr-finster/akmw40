#pragma once
#include <cstdint>
#include <vector>
#include "../render/build.h"

namespace title_art {
bool unseal(const std::vector<uint8_t>& rom);
const render::TitleArt* get();

}
