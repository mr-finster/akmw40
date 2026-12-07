#pragma once
#include <cstdint>

namespace engine {
enum Flow : uint8_t {
    kSeq,
    kJump,
    kCondJump,
    kDjnz,
    kCall,
    kCondCall,
    kRet,
    kCondRet,
    kJumpInd,
    kRepeat,
    kOther,
};

struct Cost {
    uint32_t rom;
    uint16_t addr;
    uint16_t cyc;
    uint8_t taken;
    uint8_t r;
    uint16_t next;
    uint16_t target;
    Flow flow;
};

}
