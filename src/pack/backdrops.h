#pragma once
#include <functional>
#include <string>
#include <vector>
#include "img.h"

namespace packgen {

struct BLayer {
    Img px;
    int top = 0;
    double fx = 0, fy = 0;
    int flags = 0;
    double dx = 0, dy = 0;
};
struct Backdrop {
    int cram = 0, level = 0;
    double tint[3] = {}, amount = 0, glow = 0;
    int fx = 0;
    double density = 0;
    uint32_t fx_a = 0, fx_b = 0;
    int fill = 0;
    double field = 1;
    std::vector<BLayer> layers;
};
using DumpLookup = std::function<const Img*(const std::string& dir, const std::string& name)>;
bool make_backdrops(const DumpLookup& dumps, std::vector<Backdrop>& out, std::string* err);

}
