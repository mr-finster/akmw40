#include "gfx.h"

namespace gfx {

bool have_sdlgpu() { return false; }

Device* make_sdlgpu_device(void*, const char*, bool, std::string* err) {
    if (err) *err = "built without SDL_GPU";
    return nullptr;
}

}
