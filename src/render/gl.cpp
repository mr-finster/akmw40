#include "gl.h"

namespace gl {
#define AKGL_DEF(ret, name, args) ret(AKGL_APIENTRY* name) args = nullptr;
AKGL_FUNCS(AKGL_DEF)
#undef AKGL_DEF

bool load(GetProc get, const char** missing) {
#define AKGL_LOAD(ret, name, args)                                   \
    name = reinterpret_cast<ret(AKGL_APIENTRY*) args>(get(#name));   \
    if (!name) {                                                     \
        if (missing) *missing = #name;                               \
        return false;                                                \
    }
    AKGL_FUNCS(AKGL_LOAD)
#undef AKGL_LOAD
    return true;
}
}
