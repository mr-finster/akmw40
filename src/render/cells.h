#pragma once
#include <cstdint>
#include "frame.h"

namespace render {
void cell_grid(const Frame& f, int& ox, int& oy);
uint64_t cell_hash(const uint32_t* canvas, int w, int h, int x, int y);
inline uint64_t cell_hash(const Frame& f, int x, int y) { return cell_hash(f.canvas, kCanvasW, kCanvasH, x, y); }

}
