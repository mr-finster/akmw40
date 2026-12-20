#include "gl.h"

namespace gl {
#define AKGL_DEF(ret, name, args) ret(AKGL_APIENTRY* name) args = nullptr;
AKGL_FUNCS(AKGL_DEF)
AKGL_OPT_FUNCS(AKGL_DEF)
#undef AKGL_DEF

#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
extern "C" void glDrawBuffers(GLsizei, const GLenum*);
extern "C" void glClearDepthf(float);
static void web_draw_buffer(GLenum b) { glDrawBuffers(1, &b); }
static void web_clear_depth(double d) { glClearDepthf(float(d)); }
static void* web_stand_in(const char* name) {
    if (!__builtin_strcmp(name, "glDrawBuffer")) return reinterpret_cast<void*>(&web_draw_buffer);
    if (!__builtin_strcmp(name, "glClearDepth")) return reinterpret_cast<void*>(&web_clear_depth);
    return nullptr;
}
#endif

bool load(GetProc get, const char** missing) {
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
#define AKGL_GET(name) (web_stand_in(#name) ? web_stand_in(#name) : get(#name))
#else
#define AKGL_GET(name) get(#name)
#endif
#define AKGL_LOAD(ret, name, args)                                   \
    name = reinterpret_cast<ret(AKGL_APIENTRY*) args>(AKGL_GET(name)); \
    if (!name) {                                                     \
        if (missing) *missing = #name;                               \
        return false;                                                \
    }
    AKGL_FUNCS(AKGL_LOAD)
#undef AKGL_LOAD
#define AKGL_LOAD_OPT(ret, name, args) name = reinterpret_cast<ret(AKGL_APIENTRY*) args>(get(#name));
    AKGL_OPT_FUNCS(AKGL_LOAD_OPT)
#undef AKGL_LOAD_OPT
    return true;
}
}
