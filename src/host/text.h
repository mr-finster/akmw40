#pragma once
#include "i18n.h"

namespace tr {

namespace ids {
enum : uint16_t {
#define T(id, english) id,
#include "lang/en.inc"
#undef T
	COUNT_
};
}

#define T(id, english) inline constexpr text id{ ids::id };
#include "lang/en.inc"
#undef T

int plural(long n);

void apply(lang l);

}
