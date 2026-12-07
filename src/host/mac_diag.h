#pragma once
#include <SDL3/SDL.h>
#include <cstdint>

#ifdef __APPLE__
#include <atomic>
#include <cstdio>
#include <dlfcn.h>
#include <mach/mach_time.h>
#include <objc/message.h>
#include <objc/runtime.h>
extern "C" void* objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void* pool);

namespace macdiag {
namespace detail {
template <class R, class... A>
inline R msg(id o, const char* sel, A... a) {
    return reinterpret_cast<R (*)(id, SEL, A...)>(objc_msgSend)(o, sel_registerName(sel), a...);
}
inline bool responds(id o, const char* sel) { return o && class_respondsToSelector(object_getClass(o), sel_registerName(sel)); }
inline id ns_string(const char* s) {
    Class str = (Class)objc_getClass("NSString");
    if (!str) return nullptr;
    return reinterpret_cast<id (*)(Class, SEL, const char*)>(objc_msgSend)(str, sel_registerName("stringWithUTF8String:"), s);
}
inline id metal_layer(id view, int depth) {
    if (!view || depth > 3) return nullptr;
    if (responds(view, "layer")) {
        id l = msg<id>(view, "layer");
        if (l && responds(l, "nextDrawable")) return l;
    }
    if (!responds(view, "subviews")) return nullptr;
    id subs = msg<id>(view, "subviews");
    if (!subs || !responds(subs, "count")) return nullptr;
    const unsigned long n = msg<unsigned long>(subs, "count");
    for (unsigned long i = 0; i < n && i < 16; i++)
        if (id l = metal_layer(msg<id, unsigned long>(subs, "objectAtIndex:", i), depth + 1)) return l;
    return nullptr;
}
struct CVTS {
    uint32_t version;
    int32_t videoTimeScale;
    int64_t videoTime;
    uint64_t hostTime;
    double rateScalar;
    int64_t videoRefreshPeriod;
};
struct CVT {
    int64_t timeValue;
    int32_t timeScale;
    int32_t flags;
};
using LinkCallback = int32_t (*)(void*, const CVTS*, const CVTS*, uint64_t, uint64_t*, void*);
struct LinkState {
    void* link = nullptr;
    uint32_t display = 0;
    double (*actual)(void*) = nullptr;
    CVT (*nominal)(void*) = nullptr;
    std::atomic<uint64_t> count{0}, host{0};
};
inline LinkState& link_state() {
    static LinkState s;
    return s;
}
inline int32_t on_refresh(void*, const CVTS* now, const CVTS*, uint64_t, uint64_t*, void*) {
    LinkState& s = link_state();
    if (now) s.host.store(now->hostTime, std::memory_order_relaxed);
    s.count.fetch_add(1, std::memory_order_release);
    return 0;
}
inline double host_ms(uint64_t ticks) {
    static mach_timebase_info_data_t tb = [] {
        mach_timebase_info_data_t t{};
        mach_timebase_info(&t);
        if (!t.denom) t.numer = t.denom = 1;
        return t;
    }();
    return double(ticks) * double(tb.numer) / double(tb.denom) / 1e6;
}
inline uint32_t screen_display_id(id screen) {
    if (!screen || !responds(screen, "deviceDescription")) return 0;
    id desc = msg<id>(screen, "deviceDescription");
    id key = ns_string("NSScreenNumber");
    if (!desc || !key || !responds(desc, "objectForKey:")) return 0;
    id num = msg<id, id>(desc, "objectForKey:", key);
    if (!num || !responds(num, "unsignedIntValue")) return 0;
    return msg<unsigned int>(num, "unsignedIntValue");
}
inline id window_screen(SDL_Window* win) {
    id nsw = (id)SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
    return nsw && responds(nsw, "screen") ? msg<id>(nsw, "screen") : nullptr;
}
}

inline void display_info(SDL_Window* win, const char* why) {
    using namespace detail;
    void* pool = objc_autoreleasePoolPush();
    id nsw = (id)SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
    id scr = nsw && responds(nsw, "screen") ? msg<id>(nsw, "screen") : nullptr;
    if (scr) {
        char name[160] = "?";
        if (responds(scr, "localizedName"))
            if (id s = msg<id>(scr, "localizedName"))
                if (const char* u = msg<const char*>(s, "UTF8String")) snprintf(name, sizeof name, "%s", u);
        const long maxfps = responds(scr, "maximumFramesPerSecond") ? msg<long>(scr, "maximumFramesPerSecond") : -1;
        const double mn = responds(scr, "minimumRefreshInterval") ? msg<double>(scr, "minimumRefreshInterval") : -1;
        const double mx = responds(scr, "maximumRefreshInterval") ? msg<double>(scr, "maximumRefreshInterval") : -1;
        const double gran = responds(scr, "displayUpdateGranularity") ? msg<double>(scr, "displayUpdateGranularity") : -1;
        const double bsf = responds(scr, "backingScaleFactor") ? msg<double>(scr, "backingScaleFactor") : -1;
        SDL_Log("mac screen (%s): \"%s\", display id %u, up to %ld frames a second, refresh interval %.3f to %.3f ms (%s), "
                "update granularity %.3f ms, backing scale %.1f",
                why, name, screen_display_id(scr), maxfps, mn * 1000, mx * 1000,
                mn <= 0 || mx <= 0 ? "not known" : mx > mn * 1.01 ? "variable: Adaptive-Sync or ProMotion on" : "fixed",
                gran * 1000, bsf);
    } else {
        SDL_Log("mac screen (%s): not known", why);
    }
    const unsigned long style = nsw && responds(nsw, "styleMask") ? msg<unsigned long>(nsw, "styleMask") : 0;
    id cv = nsw && responds(nsw, "contentView") ? msg<id>(nsw, "contentView") : nullptr;
    if (id l = metal_layer(cv, 0)) {
        const unsigned long drawables = responds(l, "maximumDrawableCount") ? msg<unsigned long>(l, "maximumDrawableCount") : 0;
        const int sync = responds(l, "displaySyncEnabled") ? (msg<BOOL>(l, "displaySyncEnabled") ? 1 : 0) : -1;
        const int trans = responds(l, "presentsWithTransaction") ? (msg<BOOL>(l, "presentsWithTransaction") ? 1 : 0) : -1;
        const int timeout = responds(l, "allowsNextDrawableTimeout") ? (msg<BOOL>(l, "allowsNextDrawableTimeout") ? 1 : 0) : -1;
        const int fbonly = responds(l, "framebufferOnly") ? (msg<BOOL>(l, "framebufferOnly") ? 1 : 0) : -1;
        const double scale = responds(l, "contentsScale") ? msg<double>(l, "contentsScale") : -1;
        SDL_Log("mac layer (%s): CAMetalLayer, %lu drawables, display sync %d, presents with a transaction %d, next drawable "
                "times out %d, framebuffer only %d, contents scale %.1f; window %s",
                why, drawables, sync, trans, timeout, fbonly, scale, (style & (1ul << 14)) ? "fullscreen" : "not fullscreen");
    } else {
        SDL_Log("mac layer (%s): no Metal layer found (OpenGL, or not made yet)", why);
    }
    objc_autoreleasePoolPop(pool);
}

inline bool link_start(SDL_Window* win) {
    using namespace detail;
    LinkState& s = link_state();
    if (s.link) return true;
    void* cv = dlopen("/System/Library/Frameworks/CoreVideo.framework/CoreVideo", RTLD_LAZY);
    if (!cv) return false;
    const auto create = reinterpret_cast<int32_t (*)(uint32_t, void**)>(dlsym(cv, "CVDisplayLinkCreateWithCGDisplay"));
    const auto set_cb = reinterpret_cast<int32_t (*)(void*, LinkCallback, void*)>(dlsym(cv, "CVDisplayLinkSetOutputCallback"));
    const auto start = reinterpret_cast<int32_t (*)(void*)>(dlsym(cv, "CVDisplayLinkStart"));
    s.actual = reinterpret_cast<double (*)(void*)>(dlsym(cv, "CVDisplayLinkGetActualOutputVideoRefreshPeriod"));
    s.nominal = reinterpret_cast<CVT (*)(void*)>(dlsym(cv, "CVDisplayLinkGetNominalOutputVideoRefreshPeriod"));
    if (!create || !set_cb || !start) return false;
    void* pool = objc_autoreleasePoolPush();
    s.display = screen_display_id(window_screen(win));
    objc_autoreleasePoolPop(pool);
    if (!s.display) return false;
    void* link = nullptr;
    if (create(s.display, &link) != 0 || !link) return false;
    if (set_cb(link, &on_refresh, nullptr) != 0 || start(link) != 0) return false;
    s.link = link;
    SDL_Log("display link: counting display %u's refreshes", s.display);
    return true;
}
inline int64_t link_count() {
    const detail::LinkState& s = detail::link_state();
    return s.link ? int64_t(s.count.load(std::memory_order_acquire)) : -1;
}
inline double link_phase_ms() {
    const detail::LinkState& s = detail::link_state();
    const uint64_t h = s.link ? s.host.load(std::memory_order_relaxed) : 0;
    const uint64_t now = mach_absolute_time();
    return h && now >= h ? detail::host_ms(now - h) : -1.0;
}
inline double link_actual_hz() {
    const detail::LinkState& s = detail::link_state();
    const double p = s.link && s.actual ? s.actual(s.link) : 0.0;
    return p > 0 ? 1.0 / p : 0.0;
}
inline double link_nominal_hz() {
    const detail::LinkState& s = detail::link_state();
    if (!s.link || !s.nominal) return 0.0;
    const detail::CVT t = s.nominal(s.link);
    return t.timeValue > 0 ? double(t.timeScale) / double(t.timeValue) : 0.0;
}
inline void bring_front(SDL_Window* win) {
    void* pool = objc_autoreleasePoolPush();
    if (Class c = (Class)objc_getClass("NSApplication")) {
        id app = reinterpret_cast<id (*)(Class, SEL)>(objc_msgSend)(c, sel_registerName("sharedApplication"));
        if (app && detail::responds(app, "activate")) detail::msg<void>(app, "activate");
    }
    if (id nsw = (id)SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr))
        if (detail::responds(nsw, "makeKeyAndOrderFront:")) detail::msg<void, id>(nsw, "makeKeyAndOrderFront:", (id) nullptr);
    objc_autoreleasePoolPop(pool);
}
inline const char* front_app() {
    static char name[128];
    snprintf(name, sizeof name, "not known");
    void* pool = objc_autoreleasePoolPush();
    if (Class c = (Class)objc_getClass("NSWorkspace")) {
        id ws = reinterpret_cast<id (*)(Class, SEL)>(objc_msgSend)(c, sel_registerName("sharedWorkspace"));
        id fa = ws && detail::responds(ws, "frontmostApplication") ? detail::msg<id>(ws, "frontmostApplication") : nullptr;
        id s = fa && detail::responds(fa, "localizedName") ? detail::msg<id>(fa, "localizedName") : nullptr;
        if (s)
            if (const char* u = detail::msg<const char*>(s, "UTF8String")) snprintf(name, sizeof name, "%s", u);
    }
    objc_autoreleasePoolPop(pool);
    return name;
}
}

#else

namespace macdiag {
inline void display_info(SDL_Window*, const char*) {}
inline bool link_start(SDL_Window*) { return false; }
inline int64_t link_count() { return -1; }
inline double link_phase_ms() { return -1.0; }
inline double link_actual_hz() { return 0.0; }
inline double link_nominal_hz() { return 0.0; }
inline void bring_front(SDL_Window*) {}
inline const char* front_app() { return "not known"; }
}

#endif
