#pragma once
#include <cstdint>
#include <vector>

namespace sms {
struct Machine;
}

namespace menu_sfx {

enum Id { kSlide, kSelect, kBack, kChange, kCount };

void make(const sms::Machine& m);
const std::vector<int16_t>& clip(Id id);

}
