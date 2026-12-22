#include <SDL3/SDL.h>
#if defined(_WIN32) || defined(__ANDROID__)
#include <SDL3/SDL_main.h>
#endif
#ifdef _WIN32
extern "C" __declspec(dllimport) unsigned __stdcall timeBeginPeriod(unsigned);
#endif
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <cstring>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "../engine/hooks.h"
#include "../pack/packgen.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
EM_ASYNC_JS(void, web_next_frame, (), {
  await new Promise(function (r) {
    var M = Module;
    var go = function (t) {
      if (M.akPrevT) {
        var g = M.akGaps || (M.akGaps = []);
        g.push(t - M.akPrevT); if (g.length > 40) g.shift();
        if (g.length === 40 && ((M.akGapN = (M.akGapN | 0) + 1) % 20) === 0) {
          var old = M.ENV.AK_WEB_HZ_MEDIAN_OLD === '1';
          var s = g.slice().sort(function (x, y) { return x - y; }), hz = 1000 / s[old ? 20 : 10];
          var rates = [30, 40, 45, 48, 50, 60, 72, 75, 90, 100, 120, 144, 165, 170, 180, 200, 240, 360];
          var best = rates.reduce(function (x, y) { return Math.abs(y - hz) < Math.abs(x - hz) ? y : x; });
          var slower = !old && M.akScreenHz && best < M.akScreenHz;
          var sure = !slower || M.akSlowerSeen === best;
          M.akSlowerSeen = slower ? best : 0;
          if (Math.abs(best - hz) < best * 0.04 && best !== M.akScreenHz && sure) {
            M.akScreenHz = best;
            M.akSkipMax = Math.max(1, Math.floor(best / 60 + 0.25));
            M.akSkip = 0;
          }
        }
      }
      if (M.akScreenHz) {
        var want = M.ENV.AK_WEB_HALF_OLD === '1' || M.akHalf ? (M.akSkipMax || 1) : 1;
        if (want !== M.akSkip) {
          M.akSkip = want, M.akHz = M.akScreenHz / want;
          console.log('the screen: ' + M.akScreenHz + ' Hz, the game drawn at ' + M.akHz + ' a second');
        }
      }
      M.akPrevT = t;
      if (M.akSkip > 1 && M.akGoT && t - M.akGoT < (M.akSkip - 0.5) * 1000 / M.akScreenHz) { requestAnimationFrame(go); return; }
      M.akGoT = t;
      M.akRafT = t;
      r();
    };
    requestAnimationFrame(go);
  });
});
EM_JS(double, web_hz, (), { return Module.akHz || 0; });
EM_JS(double, web_screen_hz, (), { return Module.akScreenHz || 0; });
EM_JS(void, web_set_half, (int h), { Module.akHalf = h ? 1 : 0; });
EM_JS(double, web_raf_ms, (), { return Module.akRafT || 0; });
EM_JS(int, web_res_load, (int h), {
  try { var v = JSON.parse(localStorage.getItem('akmw_res') || 'null'); if (v && Math.abs(v.h - h) <= h * 0.15) return (v.cap | 0) + (v.half ? 256 : 0); } catch (e) {}
  return 0;
});
EM_JS(void, web_res_save, (int cap, int h, int half), { try { localStorage.setItem('akmw_res', JSON.stringify({ cap: cap, h: h, half: half })); } catch (e) {} });
EM_JS(void, web_trace, (int ran, int live), { (Module.akTrace || (Module.akTrace = [])).push([Module.akRafT || 0, ran, live]); });
EM_JS(void, web_vibrate, (int ms), { try { if (navigator.vibrate) navigator.vibrate(ms); } catch (e) {} });
EM_JS(int, web_touch_clear, (), { var n = Module.akTouchClear | 0; Module.akTouchClear = 0; return n; });
EM_JS(void, web_pick_rom, (), { if (Module.akPickRom) Module.akPickRom(); });
EM_JS(void, web_sync, (), { if (Module.akSync) Module.akSync(); });
EM_JS(void, web_rom_loaded, (), { if (Module.akRomLoaded) Module.akRomLoaded(); });
EM_JS(void, web_no_rom, (), { if (Module.akNoRom) Module.akNoRom(); });
#else
static double web_raf_ms() { return 0; }
static double web_screen_hz() { return 0; }
static void web_set_half(int) {}
static int web_res_load(int) { return 0; }
static void web_res_save(int, int, int) {}
#endif

#ifdef __APPLE__
extern "C" void* objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void* pool);
struct FramePool {
    void* p = objc_autoreleasePoolPush();
    ~FramePool() { objc_autoreleasePoolPop(p); }
};
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread/qos.h>
static void keep_awake() {
    void* pool = objc_autoreleasePoolPush();
    Class pi = (Class)objc_getClass("NSProcessInfo");
    Class str = (Class)objc_getClass("NSString");
    if (pi && str) {
        const SEL s_info = sel_registerName("processInfo"), s_begin = sel_registerName("beginActivityWithOptions:reason:");
        id info = reinterpret_cast<id (*)(Class, SEL)>(objc_msgSend)(pi, s_info);
        id why = reinterpret_cast<id (*)(Class, SEL, const char*)>(objc_msgSend)(str, sel_registerName("stringWithUTF8String:"),
                                                                                 "the game is running (its sound and timing)");
        const uint64_t opts = (0x00FFFFFFull & ~(1ull << 20)) | 0xFF00000000ull;
        if (info && why && class_respondsToSelector(object_getClass(info), s_begin)) {
            id act = reinterpret_cast<id (*)(id, SEL, uint64_t, id)>(objc_msgSend)(info, s_begin, opts, why);
            if (act) reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(act, sel_registerName("retain"));
        }
    }
    objc_autoreleasePoolPop(pool);
}
#include <dlfcn.h>
static std::string translocated_from(const std::string& base, bool* translocated) {
    *translocated = base.find("/AppTranslocation/") != std::string::npos;
    const size_t at = base.rfind(".app/");
    if (!*translocated || at == std::string::npos) return "";
    const std::string app = base.substr(0, at + 4);
    void* cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY);
    void* sec = dlopen("/System/Library/Frameworks/Security.framework/Security", RTLD_LAZY);
    if (!cf || !sec) return "";
    using Ref = const void*;
    using CreateUrl = Ref (*)(Ref, const unsigned char*, long, unsigned char);
    using UrlPath = unsigned char (*)(Ref, unsigned char, unsigned char*, long);
    using Release = void (*)(Ref);
    using Original = Ref (*)(Ref, Ref*);
    const auto create = reinterpret_cast<CreateUrl>(dlsym(cf, "CFURLCreateFromFileSystemRepresentation"));
    const auto path_of = reinterpret_cast<UrlPath>(dlsym(cf, "CFURLGetFileSystemRepresentation"));
    const auto release = reinterpret_cast<Release>(dlsym(cf, "CFRelease"));
    const auto original = reinterpret_cast<Original>(dlsym(sec, "SecTranslocateCreateOriginalPathForURL"));
    if (!create || !path_of || !release || !original) return "";
    Ref url = create(nullptr, reinterpret_cast<const unsigned char*>(app.data()), long(app.size()), 1);
    if (!url) return "";
    Ref err = nullptr;
    Ref orig = original(url, &err);
    release(url);
    if (err) release(err);
    if (!orig) return "";
    char buf[4096] = {};
    const bool ok = path_of(orig, 1, reinterpret_cast<unsigned char*>(buf), sizeof buf - 1) != 0;
    release(orig);
    std::string p = ok ? std::string(buf) : std::string();
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    const size_t slash = p.rfind('/');
    if (p.empty() || slash == std::string::npos || p.find("/AppTranslocation/") != std::string::npos) return "";
    return p.substr(0, slash + 1);
}
static void mac_power(int* thermal, int* low_power) {
    *thermal = *low_power = -1;
    void* pool = objc_autoreleasePoolPush();
    if (Class pi = (Class)objc_getClass("NSProcessInfo")) {
        id info = reinterpret_cast<id (*)(Class, SEL)>(objc_msgSend)(pi, sel_registerName("processInfo"));
        const SEL s_th = sel_registerName("thermalState"), s_lp = sel_registerName("isLowPowerModeEnabled");
        if (info && class_respondsToSelector(object_getClass(info), s_th))
            *thermal = int(reinterpret_cast<long (*)(id, SEL)>(objc_msgSend)(info, s_th));
        if (info && class_respondsToSelector(object_getClass(info), s_lp))
            *low_power = reinterpret_cast<BOOL (*)(id, SEL)>(objc_msgSend)(info, s_lp) ? 1 : 0;
    }
    objc_autoreleasePoolPop(pool);
}
#else
static void keep_awake() {}
struct FramePool {};
static void mac_power(int* thermal, int* low_power) { *thermal = *low_power = -1; }
#endif
static double cpu_check_ms() {
    const uint64_t t0 = SDL_GetPerformanceCounter();
    volatile uint32_t sink = 0;
    uint32_t x = 2463534242u;
    for (int i = 0; i < 150000; i++) x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    sink = x;
    (void)sink;
    return double(SDL_GetPerformanceCounter() - t0) * 1000.0 / double(SDL_GetPerformanceFrequency());
}
static std::string cpu_clock_words() {
    static const bool old = getenv("AK_CPU_CHECK_OLD") && atoi(getenv("AK_CPU_CHECK_OLD")) != 0;
    if (old) return "";
    char b[160];
    snprintf(b, sizeof b, ", core check %.2f ms", cpu_check_ms());
    std::string s = b;
#ifdef _WIN32
    struct PPI { unsigned long Number, MaxMhz, CurrentMhz, MhzLimit, MaxIdleState, CurrentIdleState; };
    using Fn = long(__stdcall*)(int, void*, unsigned long, void*, unsigned long);
    static Fn fn = [] {
        SDL_SharedObject* h = SDL_LoadObject("powrprof.dll");
        return h ? reinterpret_cast<Fn>(SDL_LoadFunction(h, "CallNtPowerInformation")) : nullptr;
    }();
    std::vector<PPI> p(size_t(std::max(1, SDL_GetNumLogicalCPUCores())));
    if (fn && fn(11, nullptr, 0, p.data(), (unsigned long)(p.size() * sizeof(PPI))) == 0) {
        unsigned long cur = ~0ul, mx = 0, lim = ~0ul;
        for (const PPI& q : p) cur = std::min(cur, q.CurrentMhz), mx = std::max(mx, q.MaxMhz), lim = std::min(lim, q.MhzLimit);
        snprintf(b, sizeof b, ", cores %lu MHz (most %lu, limit %lu)", cur, mx, lim);
        s += b;
    }
#endif
    return s;
}
#include "../render/gfx.h"
#include "../render/gl.h"
#include "../render/renderer.h"
#include "mac_diag.h"
#include "../render/wing_hash.h"
#include "../rt/rec.h"
#include "game.h"
#include "build_worker.h"
#include "win_sched.h"
#include "menu_sfx.h"
#include "msgtext.h"
#include "../render/romfont.h"
#include "menu.h"
#include "icons.h"
#include "settings.h"
#include "controls.h"
#include "safe_file.h"
#include "sound_cushion.h"
#include "web_sound.h"
#include "ff_sound.h"
#include "png.h"
#include "text.h"
#include "win_size.h"
#include "ak_syms.h"

namespace {

const char* kTitle = "Alex Kidd in Miracle World";
const float kAspects[] = {4.0f / 3, 0, 16.0f / 10, 16.0f / 9, 21.0f / 9, 32.0f / 9};
constexpr float kArenaAspect = 16.0f / 9;
std::string caps(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
std::string aspect_name(int i) {
    static const char* kRatios[] = {"", "", "16:10", "16:9", "21:9", "32:9"};
    return i == 0 ? std::string(tr::V_ASPECT_OFF) : i == 1 ? std::string(tr::V_ASPECT_AUTO) : kRatios[std::clamp(i, 0, 5)];
}
std::string smooth_name(int i) { return i == 0 ? tr::OFF : i == 1 ? tr::AUTO : tr::ON; }
std::string on_off(bool on) { return on ? tr::ON : tr::OFF; }
void system_box(tr::text t, tr::with w, SDL_Window* win) {
    std::string m = tr::fill(t, w);
#ifdef __linux__
    if (tr::cjk()) m = tr::fill(std::string(tr::get(t, tr::lang::en)), w) + "\n\n" + m;
#endif
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, kTitle, m.c_str(), win);
}

struct Shader {
    std::string name;
    int index;
};

struct App {
    SDL_Window* win = nullptr;
    SDL_GLContext gl = nullptr;
    std::unique_ptr<gfx::Device> dev;
    double gpu_ms_mid = -1, gpu_ms_95 = -1;
    render::ArtPack art;
    render::ArtPack art_hd;
    const render::ArtPack* chosen_art() const { return ren.art_failed() ? nullptr : picked_art(); }
    const render::ArtPack* picked_art() const {
        if (set.art == 2 && !art_hd.empty()) return &art_hd;
        if (set.art >= 1 && !art.empty()) return &art;
        if (set.art >= 1 && !art_hd.empty()) return &art_hd;
        return nullptr;
    }
    SDL_AudioStream* audio = nullptr;
    SDL_AudioDeviceID audio_dev = 0;
    SDL_AudioStream* sfx_audio = nullptr;
    uint64_t now_ms() const { return rec.on ? uint64_t(double(rec.frame) * 1000 / rec.hz) : SDL_GetTicks(); }
    uint64_t quit_at = 0;
    bool quit_iris = false;
    void quit_soon(bool iris = false, bool from_menu = false) {
        if (quit_at) return;
        static const bool old = getenv("AK_QUIT_IRIS_OLD") && atoi(getenv("AK_QUIT_IRIS_OLD")) != 0;
        if (iris && reset_fx == 0 && loaded && (!old || (chosen_art() && !from_menu))) {
            quit_iris = true, reset_fx = 1, reset_fx_t0 = now_ms();
            reset_x = old ? 28 : 128, reset_y = old ? 134 : 96;
            menu.open = false;
            quit_at = reset_fx_t0 + kIrisMs + 150;
            return;
        }
        quit_at = now_ms() + 260;
    }
    struct Rec {
        bool on = false;
        FILE* video = nullptr;
        std::string path;
        std::vector<int16_t> audio;
        size_t game_pos = 0;
        long frame = 0, frames = 0;
        double hz = 60;
        double present_a = 0, present_b = 0, sim_s = 0;
        uint32_t present_rng = 12345;
        long game_frames = 0;
        size_t game_samples = 0;
        gfx::Texture* tex = nullptr;
        std::vector<std::pair<long, int>> script;
        std::vector<int> hold;
        std::vector<std::pair<long, std::string>> acts;
        bool held[SDL_SCANCODE_COUNT] = {};
        int held_until[SDL_SCANCODE_COUNT] = {};
        bool merged[SDL_SCANCODE_COUNT] = {};
        SDL_JoystickID pad[2] = {};
        SDL_Joystick* pad_js[2] = {};
        std::vector<SDL_JoystickID> pad_ids;
        std::vector<std::pair<long, int>> pad_up;
    } rec;
    static void rec_mix(std::vector<int16_t>& out, size_t at, const int16_t* s, size_t n) {
        if (out.size() < at + n) out.resize(at + n, 0);
        for (size_t i = 0; i < n; i++) out[at + i] = int16_t(std::clamp(int(out[at + i]) + int(s[i]), -32768, 32767));
    }
    bool key_tap[SDL_SCANCODE_COUNT] = {};
    bool btn_tap[4][SDL_GAMEPAD_BUTTON_COUNT] = {};
    bool any_tap = false;
    static bool tap_old() {
        static const bool o = getenv("AK_TAP_OLD") && atoi(getenv("AK_TAP_OLD")) != 0;
        return o;
    }
    void clear_taps() {
        if (!any_tap) return;
        std::fill_n(key_tap, SDL_SCANCODE_COUNT, false);
        for (auto& b : btn_tap) std::fill_n(b, SDL_GAMEPAD_BUTTON_COUNT, false);
        any_tap = false;
    }
    const bool* keys() const {
        const bool* k = SDL_GetKeyboardState(nullptr);
        if (rec.script.empty() && !touch.any && !any_tap) return k;
        Rec& r = const_cast<Rec&>(rec);
        for (int i = 0; i < SDL_SCANCODE_COUNT; i++) r.merged[i] = k[i] || r.held[i] || touch.held[i] > 0 || key_tap[i];
        return r.merged;
    }
    bool pad_btn(SDL_Gamepad* g, int b) const {
        if (SDL_GetGamepadButton(g, SDL_GamepadButton(b))) return true;
        if (!any_tap || b < 0 || b >= SDL_GAMEPAD_BUTTON_COUNT) return false;
        for (int i = 0; i < 4; i++)
            if (pads[i] == g) return btn_tap[i][b];
        return false;
    }
    static constexpr SDL_KeyboardID kTouchKeyboard = 0x70c4;
    struct Touch {
        bool on = false, any = false;
        int held[SDL_SCANCODE_COUNT] = {};
        std::map<SDL_FingerID, std::vector<int>> fingers;
        float pad_x = 0, pad_y = 0, pad_r = 0;
        float btn[6][4] = {};
    } touch;
    struct TouchMap { SDL_Scancode sc[6] = {}; std::string name[6]; };
    int touch_screen() {
        const int gs = loaded ? game.m.ram[sym::v_gameState & 0x1fff] & 0x0f : -1;
        if (active_menu()) return 1;
        if (lobby.open) return 2;
        if (run_setup.open) return 3;
        if (!loaded) return 4;
        if (!game.arena.on() && gs <= sym::STATE_TITLE_FROM_DEMO) return front >= 0 ? 6 : 5;
        if (gs == sym::STATE_MAP) return 7;
        if (gs == sym::STATE_TEXT_BOX) return 8;
        return 0;
    }
    int touch_screen_was = -1;
    uint64_t touch_screen_since = 0;
    void touch_screen_tick() {
        if (const int sc = touch_screen(); sc != touch_screen_was) touch_screen_was = sc, touch_screen_since = SDL_GetTicksNS();
    }
    TouchMap touch_map() {
        const int gs = loaded ? game.m.ram[sym::v_gameState & 0x1fff] & 0x0f : -1;
        const auto Z = SDL_SCANCODE_Z, X = SDL_SCANCODE_X, Esc = SDL_SCANCODE_ESCAPE, Ent = SDL_SCANCODE_RETURN;
        const std::string ok = caps(tr::MSG_OK), back = caps(tr::BACK), menu = caps(tr::BIND_MENU);
        if (active_menu()) return {{Z, X, Esc, Ent}, {ok, back, back, ok}};
        if (lobby.open || run_setup.open) return {{Z, Esc, Esc, Ent}, {ok, back, back, caps(tr::START)}};
        if (!loaded) return {{Ent, Ent, Esc, Ent}, {ok, ok, menu, ok}};
        if (!game.arena.on() && gs <= sym::STATE_TITLE_FROM_DEMO) return {{Z, X, Esc, Ent}, {ok, ok, menu, ok}};
        if (gs == sym::STATE_MAP) return {{Z, X, Esc, Ent}, {ok, ok, menu, caps(tr::M_RESUME)}};
        if (gs == sym::STATE_TEXT_BOX) return {{Z, X, Esc, Ent}, {ok, ok, menu, caps(tr::BIND_PAUSE)}};
        const auto P = SDL_Scancode(set.key[Settings::kPunch] & 511), J = SDL_Scancode(set.key[Settings::kJump] & 511);
        const bool sw = set.swap_buttons[0] != 0;
        TouchMap tm{{P, J, Esc, Ent}, {caps(sw ? tr::BIND_JUMP : tr::BIND_PUNCH), caps(sw ? tr::BIND_PUNCH : tr::BIND_JUMP), menu, caps(tr::BIND_PAUSE)}};
        if (!game.arena.on()) {
            tm.sc[4] = SDL_Scancode(set.key[Settings::kRewind] & 511), tm.name[4] = "<<";
            tm.sc[5] = SDL_Scancode(set.key[Settings::kFast] & 511), tm.name[5] = ">>";
        }
        return tm;
    }
    void touch_layout(int w, int h) {
        const float u0 = float(std::min(w, h)) * 0.13f, u = u0 * float(std::clamp(set.touch_size, 50, 150)) / 100.0f;
        const float ub = std::min(u, u0);
        float il = 0, ir = 0, ib = 0;
        static const bool safe_old = getenv("AK_TOUCH_SAFE_OLD") != nullptr;
        if (!safe_old && win) {
            SDL_Rect sa{};
            int ww = 0, wh = 0;
            SDL_GetWindowSize(win, &ww, &wh);
            if (ww > 0 && wh > 0 && SDL_GetWindowSafeArea(win, &sa) && sa.w > 0 && sa.h > 0) {
                const float sx = float(w) / float(ww), sy = float(h) / float(wh);
                il = std::max(0.0f, float(sa.x) * sx), ir = std::max(0.0f, float(ww - sa.x - sa.w) * sx);
                ib = std::max(0.0f, float(wh - sa.y - sa.h) * sy);
            }
        }
        touch.pad_r = u * 1.45f, touch.pad_x = il + u * 0.35f + touch.pad_r, touch.pad_y = float(h) - ib - u * 0.35f - touch.pad_r;
        const float b = u * 1.25f;
        auto at = [&](int i, float x, float y, float bw, float bh) { touch.btn[i][0] = x, touch.btn[i][1] = y, touch.btn[i][2] = bw, touch.btn[i][3] = bh; };
        at(0, float(w) - ir - u * 0.35f - b * 2.2f, float(h) - ib - u * 0.35f - b, b, b);
        at(1, float(w) - ir - u * 0.35f - b, float(h) - ib - u * 0.35f - b * 1.9f, b, b);
        const float my = h > w ? touch.pad_y - touch.pad_r * 1.25f - u * 0.9f : float(h) - ib - ub * 0.75f;
        at(2, float(w) / 2 - ub * 1.9f, my, ub * 1.6f, ub * 0.55f);
        at(3, float(w) / 2 + ub * 0.3f, my, ub * 1.6f, ub * 0.55f);
        float ty = ub * 0.35f;
        if (const render::Frame::Hud* hn = set.hud ? hud_now() : nullptr; hn && !hn->time.empty() && ren.out_h > 0) {
            const float kd = hud_dot(ren);
            const float t0 = float(ren.out_y) + 4 * kd, t1 = t0 + 26 * kd;
            if (ty < t1 && ty + ub * 0.55f > t0) ty = t1 + ub * 0.2f;
        }
        at(4, il + ub * 0.35f, ty, ub * 1.2f, ub * 0.55f);
        at(5, il + ub * 0.35f + ub * 1.4f, ty, ub * 1.2f, ub * 0.55f);
    }
    SDL_Haptic* phone_haptic = nullptr;
    bool phone_haptic_tried = false;
    void phone_vibrate(float strength, int ms) {
        static const bool old = getenv("AK_VIBRATE_OLD") && atoi(getenv("AK_VIBRATE_OLD")) != 0;
        if (old || !touch.on || !set.rumble[0] || ms <= 0) return;
        static const bool log = getenv("AK_VIBRATE_LOG") != nullptr;
        if (log) SDL_Log("vibrate %.2f %d ms", strength, ms);
#if defined(__EMSCRIPTEN__)
        (void)strength;
        web_vibrate(ms);
#elif defined(__ANDROID__)
        if (!phone_haptic_tried) {
            phone_haptic_tried = true;
            if (SDL_InitSubSystem(SDL_INIT_HAPTIC)) {
                int n = 0;
                if (SDL_HapticID* ids = SDL_GetHaptics(&n)) {
                    for (int i = 0; i < n && !phone_haptic; i++) {
                        const char* nm = SDL_GetHapticNameForID(ids[i]);
                        if (nm && std::string(nm) == "VIBRATOR_SERVICE") phone_haptic = SDL_OpenHaptic(ids[i]);
                    }
                    SDL_free(ids);
                }
                if (phone_haptic && !SDL_InitHapticRumble(phone_haptic)) SDL_CloseHaptic(phone_haptic), phone_haptic = nullptr;
            }
            SDL_Log("phone vibration: %s", phone_haptic ? "the phone's motor" : "none");
        }
        if (phone_haptic) SDL_PlayHapticRumble(phone_haptic, std::clamp(strength, 0.05f, 1.0f), uint32_t(ms));
#else
        (void)strength;
#endif
    }
    void touch_key(int sc, bool down) {
        int& n = touch.held[sc];
        const bool was = n > 0;
        n = std::max(0, n + (down ? 1 : -1));
        if (down && !was) phone_vibrate(0.3f, 12);
        if (was == (n > 0)) return;
        SDL_Event e{};
        e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP, e.key.scancode = SDL_Scancode(sc);
        e.key.key = SDL_GetKeyFromScancode(SDL_Scancode(sc), 0, false), e.key.down = down;
        e.key.windowID = SDL_GetWindowID(win), e.key.which = kTouchKeyboard, e.key.timestamp = SDL_GetTicksNS();
        SDL_PushEvent(&e);
    }
    std::vector<int> touch_keys_at(float x, float y) {
        std::vector<int> ks;
        const float dx = x - touch.pad_x, dy = y - touch.pad_y, d = std::hypot(dx, dy);
        if (d <= touch.pad_r * 1.25f) {
            if (d < touch.pad_r * 0.18f) return ks;
            const float a = std::atan2(dy, dx) * 57.29578f;
            if (a > -67.5f && a < 67.5f) ks.push_back(SDL_SCANCODE_RIGHT);
            if (a > 22.5f && a < 157.5f) ks.push_back(SDL_SCANCODE_DOWN);
            if (a > 112.5f || a < -112.5f) ks.push_back(SDL_SCANCODE_LEFT);
            if (a > -157.5f && a < -22.5f) ks.push_back(SDL_SCANCODE_UP);
            return ks;
        }
        const TouchMap tm = touch_map();
        for (int i = 0; i < 6; i++) {
            if (!tm.sc[i]) continue;
            const float* r = touch.btn[i], m = r[3] * 0.2f;
            if (x >= r[0] - m && x < r[0] + r[2] + m && y >= r[1] - m && y < r[1] + r[3] + m) ks.push_back(tm.sc[i]);
        }
        return ks;
    }
    void on_finger(const SDL_TouchFingerEvent& e) {
#ifdef __EMSCRIPTEN__
        static const bool here = !(getenv("AK_TOUCH") && atoi(getenv("AK_TOUCH")) == 0);
        if (!here) return;
#endif
        if (!touch.on && e.type == SDL_EVENT_FINGER_DOWN) touch.on = true;
        if (!touch.on) return;
        int pw = 1, ph = 1;
        SDL_GetWindowSizeInPixels(win, &pw, &ph);
        touch_layout(pw, ph);
        std::vector<int>& was = touch.fingers[e.fingerID];
        std::vector<int> now;
        if (e.type == SDL_EVENT_FINGER_DOWN || e.type == SDL_EVENT_FINGER_MOTION) now = touch_keys_at(e.x * float(pw), e.y * float(ph));
        auto arrow = [](int k) { return k == SDL_SCANCODE_UP || k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_RIGHT; };
        if (e.type == SDL_EVENT_FINGER_MOTION && !was.empty() && !now.empty() && !arrow(was[0])) return;
        for (int k : now) if (std::find(was.begin(), was.end(), k) == was.end()) touch_key(k, true);
        for (int k : was) if (std::find(now.begin(), now.end(), k) == now.end()) touch_key(k, false);
        if (now.empty()) touch.fingers.erase(e.fingerID); else was = now;
        touch.any = false;
        for (int n : touch.held) touch.any |= n > 0;
    }
    void touch_off() {
        if (!touch.on) return;
        for (auto& [f, ks] : touch.fingers) for (int k : ks) touch_key(k, false);
        touch.fingers.clear(), touch.on = touch.any = false;
    }
    uint32_t touch_a(uint32_t c) const {
        const int op = std::clamp(set.touch_opacity, 20, 100);
        return (c & 0xffffff00u) | uint32_t(std::lround(float(c & 0xff) * float(op) / 100.0f));
    }
    void touch_span(int w, int h, float x0, float x1, float y, uint32_t c) {
        if (x1 <= x0) return;
        const float a = float(c & 0xff);
        auto px = [&](float x, float cover) {
            if (cover > 0.02f) ren.draw_rect(w, h, x, y, 1, 1, (c & 0xffffff00u) | uint32_t(std::lround(a * std::min(1.0f, cover))));
        };
        const float l = std::ceil(x0), r = std::floor(x1);
        if (r < l) return px(std::floor(x0), x1 - x0);
        px(l - 1, l - x0);
        if (r > l) ren.draw_rect(w, h, l, y, r - l, 1, c);
        px(r, x1 - r);
    }
    void touch_disc(int w, int h, float cx, float cy, float r, float r_in, uint32_t c) {
        for (float y = std::floor(cy - r); y < cy + r; y += 1) {
            const float m = y + 0.5f - cy, wo = std::sqrt(std::max(0.0f, r * r - m * m));
            const float wi = std::fabs(m) < r_in ? std::sqrt(r_in * r_in - m * m) : 0.0f;
            if (wi <= 0) touch_span(w, h, cx - wo, cx + wo, y, c);
            else touch_span(w, h, cx - wo, cx - wi, y, c), touch_span(w, h, cx + wi, cx + wo, y, c);
        }
    }
    void touch_pill(int w, int h, const float* b, uint32_t c) {
        const float r = b[3] / 2, cy = b[1] + r, l = b[0] + r, rr = b[0] + b[2] - r;
        for (float y = std::floor(b[1]); y < b[1] + b[3]; y += 1) {
            const float m = y + 0.5f - cy, wo = std::sqrt(std::max(0.0f, r * r - m * m));
            touch_span(w, h, l - wo, rr + wo, y, c);
        }
    }
    void draw_touch(int w, int h, float k) {
        if (!touch.on) return;
        touch_layout(w, h);
        const float ring = std::max(2.0f, std::round(float(std::min(w, h)) / 300.0f));
        const float r = touch.pad_r, cx = touch.pad_x, cy = touch.pad_y, arm = r * 0.30f, reach = r * 0.82f;
        touch_disc(w, h, cx, cy, r, 0, touch_a(0x0000004c));
        touch_disc(w, h, cx, cy, r, r - ring, touch_a(0xffffff40));
        ren.draw_rect(w, h, cx - arm, cy - reach, arm * 2, reach * 2, touch_a(0xffffff2a));
        ren.draw_rect(w, h, cx - reach, cy - arm, reach - arm, arm * 2, touch_a(0xffffff2a));
        ren.draw_rect(w, h, cx + arm, cy - arm, reach - arm, arm * 2, touch_a(0xffffff2a));
        auto lit = [&](SDL_Scancode sc, float x, float y, float ww, float hh) { if (touch.held[sc] > 0) ren.draw_rect(w, h, x, y, ww, hh, touch_a(0xffffff50)); };
        lit(SDL_SCANCODE_UP, cx - arm, cy - reach, arm * 2, reach - arm);
        lit(SDL_SCANCODE_DOWN, cx - arm, cy + arm, arm * 2, reach - arm);
        lit(SDL_SCANCODE_LEFT, cx - reach, cy - arm, reach - arm, arm * 2);
        lit(SDL_SCANCODE_RIGHT, cx + arm, cy - arm, reach - arm, arm * 2);
        const TouchMap tm = touch_map();
        auto fit = [&](int i) {
            const float room = (i < 2 ? 0.68f : 0.72f) * touch.btn[i][2], one = render::Renderer::text_width(tm.name[i], 1.0f);
            return std::clamp(std::floor(room / std::max(1.0f, one) + (i < 2 ? 0.35f : 0.0f)), 1.0f, std::max(2.0f, std::floor(k)));
        };
        const float tk_round = std::min(fit(0), fit(1)), tk_bar = std::min(fit(2), fit(3));
        const float tk_small = tm.sc[4] ? std::min(fit(4), fit(5)) : 1.0f;
        for (int i = 0; i < 6; i++) {
            if (!tm.sc[i]) continue;
            const float* b = touch.btn[i];
            const bool down = touch.held[tm.sc[i]] > 0;
            if (i < 2) {
                const float br = b[2] / 2, bx = b[0] + br, by = b[1] + br;
                touch_disc(w, h, bx, by, br, 0, down ? touch_a(0xffffff60) : touch_a(0x0000004c));
                touch_disc(w, h, bx, by, br, br - ring, down ? touch_a(0xffffffc0) : touch_a(0xffffff50));
            } else {
                touch_pill(w, h, b, down ? touch_a(0xffffff70) : touch_a(0xffffff2e));
            }
            const float tk = i < 2 ? tk_round : i < 4 ? tk_bar : tk_small, tw = render::Renderer::text_width(tm.name[i], tk);
            ren.draw_text(w, h, {std::round(b[0] + (b[2] - tw) / 2), std::round(b[1] + (b[3] - 7 * tk) / 2), tk, touch_a(0xffffffe0), tm.name[i]});
        }
    }
    void rec_script() {
        for (int sc = 0; sc < SDL_SCANCODE_COUNT; sc++)
            if (rec.held[sc] && rec.frame >= rec.held_until[sc]) {
                rec.held[sc] = false;
                SDL_Event e{};
                e.type = SDL_EVENT_KEY_UP, e.key.scancode = SDL_Scancode(sc), e.key.key = SDL_GetKeyFromScancode(SDL_Scancode(sc), 0, false);
                e.key.down = false, e.key.windowID = SDL_GetWindowID(win);
                SDL_PushEvent(&e);
            }
        for (size_t i = 0; i < rec.script.size(); i++)
            if (const auto& [f, sc] = rec.script[i]; f == rec.frame) {
                if (rec.hold[i] > 0) rec.held[sc] = true, rec.held_until[sc] = int(f + rec.hold[i]);
                SDL_Event e{};
                e.type = SDL_EVENT_KEY_DOWN, e.key.scancode = SDL_Scancode(sc), e.key.key = SDL_GetKeyFromScancode(SDL_Scancode(sc), 0, false);
                e.key.down = true, e.key.windowID = SDL_GetWindowID(win);
                SDL_PushEvent(&e);
                if (rec.hold[i] == 0) e.type = SDL_EVENT_KEY_UP, e.key.down = false, SDL_PushEvent(&e);
            }
        for (const auto& [f, act] : rec.acts) {
            if (f != rec.frame) continue;
            SDL_Event e{};
            if (act.compare(0, 6, "Click=") == 0) {
                float x = 0, y = 0;
                sscanf(act.c_str() + 6, "%fx%f", &x, &y);
                e.type = SDL_EVENT_MOUSE_BUTTON_DOWN, e.button.button = SDL_BUTTON_LEFT, e.button.down = true, e.button.clicks = 1;
                e.button.x = x, e.button.y = y, e.button.windowID = SDL_GetWindowID(win);
                SDL_PushEvent(&e);
                e.type = SDL_EVENT_MOUSE_BUTTON_UP, e.button.down = false;
                SDL_PushEvent(&e);
            } else if (act.compare(0, 5, "Drop=") == 0) {
                e.type = SDL_EVENT_DROP_FILE, e.drop.data = act.c_str() + 5, e.drop.windowID = SDL_GetWindowID(win);
                SDL_PushEvent(&e);
            } else if (act.compare(0, 4, "Pad=") == 0 || act.compare(0, 5, "Pad2=") == 0) {
                const int n = act[3] == '2' ? 1 : 0;
                if (!rec.pad[n]) {
                    SDL_VirtualJoystickDesc d;
                    SDL_INIT_INTERFACE(&d);
                    d.type = SDL_JOYSTICK_TYPE_GAMEPAD, d.naxes = SDL_GAMEPAD_AXIS_COUNT, d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
                    d.name = n ? "script pad 2" : "script pad";
                    rec.pad[n] = SDL_AttachVirtualJoystick(&d);
                    rec.pad_js[n] = SDL_OpenJoystick(rec.pad[n]);
                    if (rec.pad[n]) rec.pad_ids.push_back(rec.pad[n]);
                    for (int ax : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER})
                        if (rec.pad_js[n]) SDL_SetJoystickVirtualAxis(rec.pad_js[n], ax, SDL_JOYSTICK_AXIS_MIN);
                }
                const size_t st = act.rfind('*');
                const std::string bn = act.substr(size_t(n ? 5 : 4), st - size_t(n ? 5 : 4));
                const int hold = st == std::string::npos ? 4 : std::max(1, atoi(act.c_str() + st + 1));
                const SDL_GamepadButton b = SDL_GetGamepadButtonFromString(bn.c_str());
                const SDL_GamepadAxis ax = SDL_GetGamepadAxisFromString(bn.c_str());
                if (rec.pad_js[n] && b != SDL_GAMEPAD_BUTTON_INVALID) {
                    SDL_SetJoystickVirtualButton(rec.pad_js[n], b, true);
                    rec.pad_up.push_back({f + hold, int(b) + 100 * n});
                } else if (rec.pad_js[n] && (ax == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || ax == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) {
                    SDL_SetJoystickVirtualAxis(rec.pad_js[n], ax, SDL_JOYSTICK_AXIS_MAX);
                    rec.pad_up.push_back({f + hold, 50 + int(ax) + 100 * n});
                }
            } else if (act.compare(0, 7, "Unplug=") == 0) {
                const int n = act[7] == '2' ? 1 : 0;
                if (rec.pad[n]) {
                    SDL_CloseJoystick(rec.pad_js[n]);
                    SDL_DetachVirtualJoystick(rec.pad[n]);
                    rec.pad[n] = 0, rec.pad_js[n] = nullptr;
                }
            }
        }
        for (auto& [t, b] : rec.pad_up)
            if (t == rec.frame && rec.pad_js[b / 100]) {
                if (b % 100 >= 50) SDL_SetJoystickVirtualAxis(rec.pad_js[b / 100], b % 100 - 50, SDL_JOYSTICK_AXIS_MIN);
                else SDL_SetJoystickVirtualButton(rec.pad_js[b / 100], b % 100, false);
            }
    }
    void menu_sound(menu_sfx::Id id) {
        const std::vector<int16_t>& c = menu_sfx::clip(id);
        if (rec.on && !c.empty()) {
            rec_mix(rec.audio, size_t(rec.frame) * 800 * 2, c.data(), c.size());
            static const char* const kName[] = {"slide", "select", "back", "change"};
            fprintf(stderr, "menu sound: %s at refresh %ld\n", kName[id], rec.frame);
        }
        if (!sfx_audio || c.empty()) return;
        SDL_ClearAudioStream(sfx_audio);
        SDL_PutAudioStreamData(sfx_audio, c.data(), int(c.size() * sizeof(int16_t)));
    }
    cushion::Cushion snd;
    static void SDLCALL on_audio_short(void* self, SDL_AudioStream* st, int additional, int) {
        int16_t ramp[2 * cushion::kFade];
        App* app = static_cast<App*>(self);
        const bool was_live = app->snd.live;
        if (const int n = app->snd.on_short(additional / 4, ramp)) {
            if (was_live) app->audio_short++;
            SDL_PutAudioStreamData(st, ramp, n * 4);
        }
    }
    std::atomic<int> audio_short{0};
#ifdef __EMSCRIPTEN__
    websound::Out web_out;
    int web_out_state = 0;
    void web_sound_step() {
        if (!web_out_state || !audio) return;
        const int st = websound::page_state();
        if (st == web_out_state) return;
        web_out_state = st;
        if (st == 2) {
            web_out.start(audio, sfx_audio);
            SDL_Log("sound: on its own thread (the page's worklet, %d Hz)", web_out.rate);
            return;
        }
        if (st > 0) return;
        web_out.stop();
        web_out_state = 0;
        const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, 48000};
        audio_dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
        if (!audio_dev || !SDL_BindAudioStream(audio_dev, audio)) {
            SDL_Log("sound: %s", SDL_GetError());
            return;
        }
        if (sfx_audio && !SDL_BindAudioStream(audio_dev, sfx_audio)) SDL_Log("menu sounds: %s", SDL_GetError());
        SDL_ResumeAudioDevice(audio_dev);
        SDL_Log("sound: the page's worklet didn't start; the browser's older sound, run between the frames");
    }
#endif
    double frame_ms = 0;
    int scale_cap = getenv("AK_SCENE_4X_OLD") && atoi(getenv("AK_SCENE_4X_OLD")) != 0 ? 8 : 4;
    int cap_late_runs = 0;
    int cap_miss_runs = 0;
    int scale_cap8 = 8;
    struct WebRes {
        int cap = 0;
        int loops = 0, missed = 0;
        double busy = 0;
        double draw = 0;
        double build = 0;
        double t0 = 0;
        float hz = 0;
        double healthy = 0;
        double up_wait = 20;
        bool trying = false;
        double try_t = 0;
        double loop_t = 0;
        double wall = 0;
        bool half = false;
        bool trying_full = false;
        bool loaded = false;
        int saved = 0;
    } web_res;
    std::unique_ptr<game::BuildWorker> worker;
    bool worker_want = false;
    render::Frame::Hud worker_hud;
    bool worker_hud_ok = false;
    bool worker_ahead[2] = {false, false};
    int wa_frames = 0, wa_late = 0;
    uint64_t wa_since = 0;
    int wb_frames = 0, wb_late = 0;
    bool ahead_forced = false;
    int wb_secs = 10;
    bool wb_dropped = false;
    uint64_t wb_since = 0;
    bool ahead_now() const { return worker_ahead[chosen_art() ? 1 : 0]; }
    std::string pic_key;
    bool shown_new = false;
    int st_raf_missed = 0;
    int st_missed = 0, st_ran0 = 0, st_ran2 = 0, st_late_pic = 0, st_waited = 0;
    int st_frames = 0;
    bool was_hidden = false;
    double st_span = 0;
    int st_pics = 0;
    struct MissMeter {
        double span = 0, wait_sum = 0, wait_max = 0;
        int pics = 0, skipped = 0, late = 0;
        void add(double dt, bool skip, bool lt, double wait) {
            span += dt, pics++, skipped += skip, late += lt, wait_sum += wait, wait_max = std::max(wait_max, wait);
        }
        long refs(double hz) const { return std::lround(span * hz); }
        int repeated(double hz) const { return std::max(0, int(refs(hz)) - pics); }
        double rate(double hz) const { return refs(hz) > 0 ? double(repeated(hz)) / double(refs(hz)) : 0.0; }
    };
    MissMeter wa_meter, ahead_before, ahead_meter;
    bool ahead_trial = false, ahead_vetoed = false;
    double ahead_trial_t = 0;
    bool scale_trial = false, scale_steps_off = false;
    bool scale_trial8 = false, scale_steps_off8 = false;
    int low_cap = 0, low_n = 0, low_healthy = 0, low_up_need = SpeedSteps::up_need_base(), low_try_prev = 0, low_try_held = 0;
    unsigned low_hist = 0;
    bool low_try = false, low_few = false;
    bool fif_auto = false, fif_trial = false, fif_done = false;
    int fif_runs = 0;
    double fif_before = 0;
    double st_hold_until = 0;
    int scale_trial_prev = 8;
    double scale_trial_rep = 0, scale_trial_late = 0;
    double scale_trial_pps = 0;
    double scale_trial_speed = 1, scale_trial_x4 = 0;
    struct SpeedSteps {
        unsigned hist = 0;
        int n = 0;
        int up_to = 0;
        int healthy = 0;
        static int up_need_base() { return getenv("AK_TEST_UP_NEED") ? std::max(1, atoi(getenv("AK_TEST_UP_NEED"))) : 36; }
        int up_need = up_need_base();
        int up_held = 0;
        int up_miss = 0;
        bool up_try = false, up_off = false;
        bool up_quick = false, up_quick_try = false;
        const char* up_quick_why = "";
        double put_back_t[2] = {-1e9, -1e9};
    } speed_steps[2];
    bool scale_recheck = false, scale_trial_full = false;
    int scale_recheck_small = 3, scale_recheck_n = 0, scale_recheck_short = 0;
    bool p_unshown = false, unfocused = false;
    double up_try_t = 0;
    double trial_t = 0, recheck_t = 0, test_unf_cap = 0;
    double p_span = 0;
    int p_n = 0, p_over = 0, p_frames = 0, p_capped = 0, p_missed = 0;
    int play_settle = 1;
    struct ProbeCfg {
        int fif;
        bool late;
        int ahead;
        double hold;
    };
    std::vector<ProbeCfg> probe_cfgs;
    std::vector<std::vector<MissMeter>> probe_res;
    std::vector<std::vector<std::map<int, double>>> probe_stage;
    int probe_i = -1, probe_round = 0, probe_rounds = 4, probe_slot = 0;
    bool probe_done = false;
    double probe_t = 0, probe_secs = 5;
    double probe_counted5 = 0;
    std::map<std::string, double> probe_why;
    double hold_ms = 0;
    int fif0 = 0;
    bool probe_ahead_forced = false, probe_ahead[2] = {false, false};
    std::string probe_path() const { return data_dir + "/pace_probe.txt"; }
    void probe_start() {
        fif0 = dev->frames_in_flight();
        const bool gpu = fif0 > 0, w = worker != nullptr;
        if (const char* e = getenv("AK_PACE_PROBE_SECS")) probe_secs = std::clamp(atof(e), 2.0, 120.0);
        if (const char* e = getenv("AK_PACE_PROBE_ROUNDS")) probe_rounds = std::clamp(atoi(e), 1, 20);
        auto add = [&](int fif, bool late, int ahead, double hold) {
            if ((!gpu && (fif != fif0 || late)) || (!w && ahead)) return;
            for (const ProbeCfg& c : probe_cfgs)
                if (c.fif == fif && c.late == late && c.ahead == ahead && c.hold == hold) return;
            probe_cfgs.push_back({fif, late, ahead, hold});
        };
        add(fif0, false, 0, 0);
        add(fif0, false, 1, 0);
        add(2, false, 0, 0), add(1, false, 0, 0);
        add(3, true, 0, 0), add(2, true, 0, 0);
        add(fif0, false, 0, 3);
        add(2, false, 1, 0);
        probe_res.assign(probe_cfgs.size(), std::vector<MissMeter>(size_t(probe_rounds)));
        probe_stage.assign(probe_cfgs.size(), std::vector<std::map<int, double>>(size_t(probe_rounds)));
        probe_ahead_forced = ahead_forced, probe_ahead[0] = worker_ahead[0], probe_ahead[1] = worker_ahead[1];
        SDL_Log("pace probe: %zu ways, %d rounds, %.0f s each a round (about %.0f s of play or attract demo in all, the title "
                "between not counted): leave it on the attract demo, or play",
                probe_cfgs.size(), probe_rounds, probe_secs, double(probe_cfgs.size()) * probe_rounds * (probe_secs + 1));
        probe_apply(0);
        probe_report();
    }
    int probe_way(int slot) const {
        const int n = int(probe_cfgs.size());
        return (slot % n + slot / n) % n;
    }
    void probe_apply(int slot) {
        probe_slot = slot, probe_round = slot / int(probe_cfgs.size()), probe_i = probe_way(slot), probe_t = 0, ahead_trial = false;
        const ProbeCfg& c = probe_cfgs[size_t(probe_i)];
        if (c.fif > 0 && c.fif != dev->frames_in_flight()) dev->set_frames_in_flight(c.fif);
        dev->set_acquire_late(c.late);
        hold_ms = c.hold;
        ahead_forced = true, worker_ahead[0] = worker_ahead[1] = c.ahead != 0;
    }
    static std::string probe_name(const ProbeCfg& c) {
        char b[160];
        snprintf(b, sizeof b, "frames in flight %s, picture asked for %s, second core %s, hold %.0f ms",
                 c.fif > 0 ? std::to_string(c.fif).c_str() : "-", c.late ? "late" : "early", c.ahead ? "a frame ahead" : "waited for",
                 c.hold);
        return b;
    }
    void probe_loop(double dt, const char* why, bool skip, bool lt, double wait, int stage = -1) {
        if (probe_i < 0 || dt <= 0) return;
        if (why) {
            probe_why[why] += dt;
            return;
        }
        probe_t += dt;
        if (probe_t <= 1.0) {
            probe_why["settling after a change"] += dt;
            return;
        }
        probe_counted5 += dt;
        MissMeter& m = probe_res[size_t(probe_i)][size_t(probe_round)];
        m.add(dt, skip, lt, wait);
        if (stage >= 0) probe_stage[size_t(probe_i)][size_t(probe_round)][stage] += dt;
        if (m.span < probe_secs) return;
        if (probe_slot + 1 < int(probe_cfgs.size()) * probe_rounds) {
            probe_apply(probe_slot + 1);
            return;
        }
        probe_i = -1, probe_done = true;
        if (fif0 > 0 && dev->frames_in_flight() != fif0) dev->set_frames_in_flight(fif0);
        dev->set_acquire_late(getenv("AK_ACQUIRE_LATE") && atoi(getenv("AK_ACQUIRE_LATE")) != 0);
        hold_ms = 0;
        ahead_forced = probe_ahead_forced, worker_ahead[0] = probe_ahead[0], worker_ahead[1] = probe_ahead[1];
        probe_report();
    }
    void probe_five() {
        if (probe_i < 0) return;
        std::string why;
        for (const auto& [k, v] : probe_why) {
            char b[96];
            snprintf(b, sizeof b, "%s%s %.1f s", why.empty() ? "" : ", ", k.c_str(), v);
            why += b;
        }
        SDL_Log("pace probe: way %d (%s) round %d of %d: %.1f s counted in the last 5 s%s%s", probe_i + 1,
                probe_name(probe_cfgs[size_t(probe_i)]).c_str(), probe_round + 1, probe_rounds, probe_counted5,
                why.empty() ? "" : "; not counting: ", why.c_str());
        probe_report(why);
        probe_counted5 = 0, probe_why.clear();
    }
    void probe_report(const std::string& why = "") {
        const double hz = double(refresh);
        std::string t;
        char b[512];
        snprintf(b, sizeof b, "pace probe: %.2f Hz, window's picture %dx%d, %s; %d rounds of %.0f s of play a way (the first second after "
                 "each change not counted)\n", hz, ren.out_w, ren.out_h, dev->driver(), probe_rounds, probe_secs);
        t += b;
        if (probe_done) {
            t += "done\n";
        } else {
            int counted = 0;
            for (const auto& r : probe_res)
                for (const MissMeter& m : r) counted += m.pics > 0;
            snprintf(b, sizeof b, "running: way %d, round %d of %d, %d slots of %zu with something counted%s%s\n", probe_i + 1,
                     probe_round + 1, probe_rounds, counted, probe_cfgs.size() * size_t(probe_rounds),
                     counted == 0 ? " (not counting yet)" : "", why.empty() ? "" : ("; last 5 s not counting: " + why).c_str());
            t += b;
        }
        t += "\nway  in flight  asked  second core    hold  refreshes  no new picture  (median of rounds)  skipped  late  wait avg  wait max  "
             "no new picture each round\n";
        std::vector<double> all_rates;
        for (const auto& r : probe_res)
            for (const MissMeter& m : r)
                if (m.pics > 0) all_rates.push_back(m.rate(hz));
        std::sort(all_rates.begin(), all_rates.end());
        const double run_med = all_rates.empty() ? 0 : all_rates[all_rates.size() / 2];
        const double spike = std::max(3 * run_med, run_med + 0.02);
        int spikes = 0;
        int best = -1;
        double best_med = 0, best_rate = 0;
        auto stage_of = [&](size_t i, size_t r) {
            int k = -1;
            double most = 0;
            for (const auto& [st, sec] : probe_stage[i][r])
                if (sec > most) k = st, most = sec;
            char sb[16] = "  ";
            if (k >= 1000) snprintf(sb, sizeof sb, "d%-2d", k - 1000);
            else if (k >= 0) snprintf(sb, sizeof sb, "L%-2d", k);
            return std::string(sb);
        };
        for (size_t i = 0; i < probe_cfgs.size(); i++) {
            const ProbeCfg& c = probe_cfgs[i];
            MissMeter all;
            std::vector<double> rates;
            std::string each;
            for (size_t r = 0; r < probe_res[i].size(); r++) {
                const MissMeter& m = probe_res[i][r];
                if (m.pics == 0) {
                    each += "  -";
                    continue;
                }
                all.span += m.span, all.pics += m.pics, all.skipped += m.skipped, all.late += m.late, all.wait_sum += m.wait_sum;
                all.wait_max = std::max(all.wait_max, m.wait_max);
                rates.push_back(m.rate(hz));
                const bool out = m.repeated(hz) >= 3 && m.rate(hz) > spike;
                spikes += out;
                snprintf(b, sizeof b, " %2d/%ld%s %s", m.repeated(hz), m.refs(hz), out ? "!" : " ", stage_of(i, r).c_str());
                each += b;
            }
            std::sort(rates.begin(), rates.end());
            const double med = rates.empty() ? 0 : rates.size() % 2 ? rates[rates.size() / 2]
                                                                     : 0.5 * (rates[rates.size() / 2 - 1] + rates[rates.size() / 2]);
            if (!rates.empty() && (best < 0 || med < best_med || (med == best_med && all.rate(hz) < best_rate)))
                best = int(i), best_med = med, best_rate = all.rate(hz);
            snprintf(b, sizeof b, "%3zu  %-9s  %-5s  %-13s  %2.0f ms  %9ld  %5d (%4.1f%%)  (%4.1f%%)           %7d  %4d  %5.1f ms  %5.1f ms %s\n",
                     i + 1, c.fif > 0 ? std::to_string(c.fif).c_str() : "-", c.late ? "late" : "early",
                     c.ahead ? "a frame ahead" : "waited for", c.hold, all.refs(hz), all.repeated(hz), 100 * all.rate(hz), 100 * med,
                     all.skipped, all.late, all.wait_sum / std::max(1, all.pics), all.wait_max, each.c_str());
            t += b;
        }
        if (best >= 0) {
            snprintf(b, sizeof b, "\nfewest refreshes with no new picture (by the median of its rounds): way %d (%s)\n", best + 1,
                     probe_name(probe_cfgs[size_t(best)]).c_str());
            t += b;
        }
        t += "(each round: misses/refreshes, ! far above the run's usual, then where: dN the attract demo, LN play; N the level's byte)\n";
        if (spikes > 0) {
            snprintf(b, sizeof b, "%d slot%s marked ! (over %.1f%%, the run's usual %.1f%%): most likely something outside the game; "
                     "the medians rank the ways\n", spikes, spikes == 1 ? "" : "s", 100 * spike, 100 * run_med);
            t += b;
        }
        if (FILE* f = fopen(probe_path().c_str(), "w")) fputs(t.c_str(), f), fclose(f);
        if (probe_done) {
            size_t p = 0;
            while (p < t.size()) {
                const size_t e = t.find('\n', p);
                if (e > p) SDL_Log("%s", t.substr(p, e == std::string::npos ? std::string::npos : e - p).c_str());
                p = e == std::string::npos ? t.size() : e + 1;
            }
            SDL_Log("pace probe done: %s", probe_path().c_str());
            if (!(getenv("AK_PACE_PROBE_STAY") && atoi(getenv("AK_PACE_PROBE_STAY")) != 0)) {
                SDL_Log("pace probe: quitting (AK_PACE_PROBE_STAY=1 to stay)");
                running = false;
            }
        }
    }
    int st_repeated() const {
        return std::max(0, int(std::lround(st_span * double(refresh))) - st_pics);
    }
    bool st_pending = false;
    int worker_sync = 0;
    uint32_t pic_number = 0;
    bool pic_known = false;
    int32_t pic_span = 0;
    int rec_late = 0, rec_miss = 0;
    int rec_jolt = 0;
    double rec_jolt_a = 0, rec_jolt_b = 0;
    long sub_ref = -1;
    bool rec_hold() const {
        return rec.on && worker && ahead_now() && worker_sync == 0 && (sub_ref == rec.frame || (rec_late > 0 && rec.frame % rec_late == 0));
    }
    void show_built() { ren.set_frame(*game.cur, game.m.own_picture ? game.m.vdp.fb : nullptr, &game.m.vdp.rec); }
    void pump_worker() {
        if (!worker || rec_hold()) return;
        const uint32_t* fb = nullptr;
        const sms::FrameRecord* fr_rec = nullptr;
        if (const render::Frame* fr = worker->take(&fb, &fr_rec)) {
            shown_new = true;
            pic_span = pic_known ? int32_t(fr->number - pic_number) : 0;
            pic_number = fr->number, pic_known = true;
            ren.set_frame(*fr, game.m.own_picture ? fb : nullptr, fr_rec);
            if (static FILE* wl = getenv("AK_WING_LOG") ? fopen(getenv("AK_WING_LOG"), "w") : nullptr; wl)
                render::wing_log_line(wl, rec.frame, 0, *fr, fr->map != nullptr), fflush(wl);
            worker_hud = fr->hud, worker_hud_ok = true;
            if (start_cover && submits > cover_from) start_cover = false;
        }
        if (worker_want && !worker->busy()) worker->submit(game), worker_want = false, submits++, sub_ref = rec.frame;
    }
    bool start_cover = false;
    uint64_t submits = 0, cover_from = 0;
    const render::Frame::Hud* hud_now() const {
        if (worker) return worker_hud_ok ? &worker_hud : nullptr;
        return game.cur ? &game.cur->hud : nullptr;
    }
    int skipped_builds = 0;
    void clear_audio() {
        SDL_LockAudioStream(audio);
        SDL_ClearAudioStream(audio);
        snd.on_clear();
        SDL_UnlockAudioStream(audio);
    }
    bool no_picture = false;
    bool hidden = false;
    double wait_ms = 0;
    int last_ran = 0, last_due = 0;
    double last_dt = 0;
    FILE* pace_log = nullptr;
    char pace_row[256] = {};
    int64_t link_seen = -1, link_vsyncs = -1;
    double link_phase = -1;
    void pace_end(double events_ms, double game_ms, double worker_ms, double draw_ms) {
        if (!pace_log || !pace_row[0]) return;
        const SDL_WindowFlags wf = SDL_GetWindowFlags(win);
        const bool play = loaded && !active_menu() && !dialog_open && !lobby.open && !run_setup.open && !hidden && !pack_making;
        fprintf(pace_log, "%s,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d,%d,%d,%d,%d,%d,%lld,%.3f,%d,%.3f,%.3f,%d\n", pace_row, events_ms, game_ms, worker_ms, draw_ms,
                std::max(0.0, events_ms + game_ms + draw_ms - worker_ms - wait_ms), dev ? dev->frames_in_flight() : 0,
                worker && ahead_now() ? 1 : 0, clock_pace ? 1 : 0, play ? 1 : 0, game.m.ram[sym::v_gameState & 0x1fff],
                is_fullscreen() ? 1 : 0, (wf & SDL_WINDOW_INPUT_FOCUS) ? 1 : 0, (long long)link_vsyncs, link_phase,
                ren.scene_scale_used, slew, pic_hz(), pace_new ? 1 : 0);
        pace_row[0] = 0;
    }
    render::Renderer ren;
    game::Game game;
    Settings set;
    std::string data_dir, settings_path;
    float rom_btn[4] = {};
    bool portable = false;
    std::string own_rom_dir;
    std::vector<Shader> shaders;
    Menu menu, shader_menu, picture_menu, display_menu, sound_menu, controls_menu;
    Menu pack_menu;
    Menu msg_menu;
    std::deque<std::string> msgs;
    bool msg_keys_held = false;
    int capture = -1, capture_player = 0;
    Lobby lobby;
    RunSetup run_setup;
    int arena_dev[4] = {-1, -1, -1, -1};
    std::vector<Menu*> menu_stack;
    SDL_Gamepad* pads[4] = {nullptr, nullptr, nullptr, nullptr};
    uint64_t pad_press_ms[4] = {};
    bool running = true, loaded = false, fast = false;
    bool fast_shown = false;
    static inline std::atomic<bool> dialog_open{false};
    static inline std::mutex pending_mu;
    static inline std::string pending_rom;
    std::string toast;
    uint64_t toast_until = 0;
    double acc = 0;
    bool input_held = false;
    bool held_block = false, blk_pause = false;
    uint8_t blk_p1 = 0, blk_p2 = 0, blk_ap[4] = {};
    int front = -1;
    int front_last = 0;
    int last_dev = 0;
    bool cursor_shown = true;
    uint8_t front_prev = 0xff;
    bool front_prev_pause = true;
    int inject = 0;
    int reset_pending = 0;
    uint64_t last = 0;
    uint32_t frames_drawn = 0;
    double fps = 0, fps_t = 0;
    int fps_n = 0;
    float refresh = 60;

    std::thread pack_th;
    packgen::Progress pack_prog;
    std::atomic<bool> pack_done{false};
    bool pack_making = false, pack_tried = false, pack_ok = false;
    std::string pack_err, pack_out;
    uint64_t pack_t0 = 0;
    bool pack_asked = false;
    void start_pack(bool asked = false) {
        pack_tried = true, pack_asked = asked;
        if (const char* e = getenv("AK_MAKEPACK"); e && e[0] == '0') return;
        std::vector<uint8_t> raw;
        if (data_dir.empty() || game::read_rom(set.rom, raw) != game::RomRead::ok) return;
        std::vector<uint8_t> rom = game::fit_rom(raw);
        pack_out = data_dir + "alexkidd16.pack";
        SDL_Log("16-bit art: making %s from %s", pack_out.c_str(), set.rom.c_str());
        pack_making = true, pack_done = false, pack_t0 = SDL_GetTicks();
        msgtext::hold_english(true);
        pack_th = std::thread([this, rom = std::move(rom)] {
            packgen::Options po;
            po.threads = int(std::clamp(std::thread::hardware_concurrency(), 2u, 8u));
            pack_ok = packgen::make(rom, pack_out, pack_prog, po, &pack_err);
            pack_done = true;
        });
    }
    static constexpr const char* kBuildId =
#ifdef AK_BUILD_ID
        AK_BUILD_ID;
#else
        "local";
#endif
    static bool pack_stale(const std::string& path) {
        std::vector<uint8_t> id;
        return game::read_file(path + ".id", id) && std::string(id.begin(), id.end()) != kBuildId;
    }
    void write_pack_id() const {
        if (FILE* f = safe_file::open(pack_out + ".id")) {
            if (fputs(kBuildId, f) >= 0) safe_file::done(f, pack_out + ".id");
            else fclose(f), std::remove((pack_out + ".id.tmp").c_str());
        }
    }
    void poll_pack() {
        if (!pack_making || !pack_done) return;
        pack_th.join();
        pack_making = false;
        msgtext::hold_english(false);
        std::string e;
        if (worker) worker->wait();
        const bool ok = pack_ok && art.load(pack_out, &e);
        if (ok) write_pack_id();
        SDL_Log("16-bit art: %s in %.0f s%s%s", ok ? "made" : "not made", (SDL_GetTicks() - pack_t0) / 1000.0, ok ? "" : ": ",
                ok ? "" : (pack_ok ? e : pack_err).c_str());
        if (!ok) say(tr::SAY_PACK_FAILED);
        if (set.pack_ask != (ok ? 0 : 1)) set.pack_ask = ok ? 0 : 1, save_settings();
        game.reset();
        acc = 0;
        if (!rom_after_pack.empty()) {
            std::lock_guard<std::mutex> lk(pending_mu);
            pending_rom.swap(rom_after_pack);
            rom_after_pack.clear();
        }
    }
    std::string rom_after_pack;
    void stop_pack() {
        if (!pack_th.joinable()) return;
        pack_prog.cancel = true;
        pack_th.join();
        pack_making = false;
        msgtext::hold_english(false);
        if (pack_done && pack_ok) write_pack_id();
    }
    bool pack_want = false;
    void first_pack() {
        pack_tried = true;
        if (const char* e = getenv("AK_MAKEPACK"); e && e[0] == '0') return;
        if (set.pack_ask == 2) {
            SDL_Log("16-bit art: no pack, not made at a start (said not now: Picture, Art makes it)");
            return;
        }
        const bool room = pack_room();
        if (!room) SDL_Log("16-bit art: %s can't keep a pack (not writable, or under 16 MB free): asked first", data_dir.c_str());
        if (set.pack_ask == 1 || !room) return open_pack_menu(true);
        start_pack();
    }
    bool pack_room() const {
        const std::string probe = data_dir + ".alexkidd_write_test";
        FILE* f = fopen(probe.c_str(), "wb");
        bool ok = f && fputc('1', f) != EOF;
        if (f) ok = fclose(f) == 0 && ok;
        remove(probe.c_str());
        std::error_code ec;
        const std::filesystem::space_info sp = std::filesystem::space(std::filesystem::path(data_dir), ec);
        return ok && (ec || sp.available >= (uintmax_t(16) << 20));
    }
    bool pack_menu_start = false;
    void open_pack_menu(bool at_start) {
        pack_menu_start = at_start;
        pack_menu.title = tr::PACK_ASK_TITLE;
        pack_menu.footer = tr::KEYS_MENU;
        const std::string where = std::string(tr::M_PICTURE) + " > " + std::string(tr::ART);
        pack_menu.text = at_start ? std::string(tr::PACK_ASK_FAILED) + "\n\n" + std::string(tr::PACK_ASK_TIME) + "\n\n" +
                                        tr::fill(tr::PACK_ASK_LATER, {{"where", where}})
                                  : std::string(tr::PACK_ASK_TIME);
        pack_menu.items = {
            {tr::PACK_ASK_YES, nullptr, nullptr, [this] {
                 set.pack_ask = 0, save_settings();
                 pack_menu.open = false, menu.open = false;
                 pack_want = true;
             }},
            {tr::PACK_ASK_NO, nullptr, nullptr, [this] { pack_not_now(); }},
        };
        pack_menu.sel = 0;
        pack_menu.open = true;
        SDL_Log("16-bit art: asked whether to make it%s", at_start ? " (at a start)" : "");
    }
    void pack_not_now() {
        if (pack_menu_start && set.pack_ask != 2) set.pack_ask = 2, save_settings();
        pack_menu.open = false;
        SDL_Log("16-bit art: not now");
    }
    bool shaders_wait() {
#ifdef __EMSCRIPTEN__
        return loaded && !ren.art_ready() && !ren.art_failed();
#else
        return false;
#endif
    }
    void draw_shaders_progress(int w, int h, float k) {
        ren.draw_rect(w, h, 0, 0, float(w), float(h), 0x000000ff);
        auto centred = [&](float y, float size, uint32_t c, const std::string& t) {
            const float fit = (float(w) - 8 * k) / std::max(1.0f, render::Renderer::text_width(t, 1.0f));
            size = std::max(1.0f, std::floor(std::min(size, fit)));
            ren.draw_text(w, h, {std::round((w - render::Renderer::text_width(t, size)) / 2), std::round(y), size, c, t});
        };
        centred(h * 0.30f, k * 1.5f, 0xffffffff, caps(kTitle));
        centred(h * 0.42f, k, 0xffff55ff, tr::SHADERS_PREPARING);
        float secs = 0;
        const double frac = std::clamp(double(ren.art_progress(&secs)), 0.0, 1.0);
        const float bw = std::min(w * 0.6f, 400 * k), bh = 10 * k, bx = (w - bw) / 2, by = h * 0.58f;
        ren.draw_rect(w, h, bx - k, by - k, bw + 2 * k, bh + 2 * k, 0xffffffff);
        ren.draw_rect(w, h, bx, by, bw, bh, 0x000000ff);
        ren.draw_rect(w, h, bx + k, by + k, float(std::floor((bw - 2 * k) * frac)), bh - 2 * k, 0x0055aaff);
        char b[64];
        snprintf(b, sizeof b, "%d%%   %d:%02d", int(frac * 100), int(secs) / 60, int(secs) % 60);
        centred(by + bh + 8 * k, k, 0xffffffff, b);
    }
    void draw_pack_progress(int w, int h, float k) {
        ren.draw_rect(w, h, 0, 0, float(w), float(h), 0x000000ff);
        auto centred = [&](float y, float size, uint32_t c, const std::string& t) {
            const float fit = (float(w) - 8 * k) / std::max(1.0f, render::Renderer::text_width(t, 1.0f));
            size = std::max(1.0f, std::floor(std::min(size, fit)));
            ren.draw_text(w, h, {std::round((w - render::Renderer::text_width(t, size)) / 2), std::round(y), size, c, t});
        };
        centred(h * 0.30f, k * 1.5f, 0xffffffff, caps(kTitle));
        centred(h * 0.42f, k, 0xffff55ff, tr::PACK_MAKING);
        if (!pack_asked) centred(h * 0.42f + 14 * k, k, 0xa0a8b8ff, tr::PACK_ONCE);
        const double frac = std::clamp(double(pack_prog.done.load()) / std::max(1, pack_prog.total.load()), 0.0, 1.0);
        const float bw = std::min(w * 0.6f, 400 * k), bh = 10 * k, bx = (w - bw) / 2, by = h * 0.58f;
        ren.draw_rect(w, h, bx - k, by - k, bw + 2 * k, bh + 2 * k, 0xffffffff);
        ren.draw_rect(w, h, bx, by, bw, bh, 0x000000ff);
        ren.draw_rect(w, h, bx + k, by + k, float(std::floor((bw - 2 * k) * frac)), bh - 2 * k, 0x0055aaff);
        const int secs = int((SDL_GetTicks() - pack_t0) / 1000);
        char b[64];
        snprintf(b, sizeof b, "%d%%   %d:%02d", int(frac * 100), secs / 60, secs % 60);
        centred(by + bh + 8 * k, k, 0xffffffff, b);
    }
    void rumble_step() {
        game.m.watch_ram = sym::v_soundControl;
        std::vector<uint8_t> hits;
        hits.swap(game.m.watch_hits);
        if (static const bool log = getenv("AK_VIBRATE_LOG") != nullptr; log && !hits.empty())
            for (uint8_t h : hits) SDL_Log("rumble: sound %02x (touch %d, rumble %d)", h, int(touch.on), int(set.rumble[0]));
        bool any = touch.on && set.rumble[0];
        for (int i = 0; i < 4; i++) any |= pads[i] && set.rumble[player_of(i)];
        if (!any) return;
        struct R { uint8_t id; float lo, hi; int ms; };
        static const R kR[] = {
            {0x89, 0.90f, 0.60f, 450},
            {0x95, 1.00f, 0.80f, 700},
            {0xAC, 0.70f, 0.60f, 260},
            {0x93, 0.60f, 0.40f, 300},
            {0x9E, 0.60f, 0.30f, 260},
            {0xA4, 0.50f, 0.70f, 180},
            {0x8B, 0.40f, 0.50f, 120},
            {0xA3, 0.40f, 0.60f, 120},
            {0x8C, 0.35f, 0.50f, 90},
            {0x8A, 0.25f, 0.35f, 70},
            {0xAA, 0.30f, 0.50f, 150}, {0xAB, 0.30f, 0.50f, 150},
            {0x92, 0.30f, 0.20f, 120},
            {0x8F, 0.20f, 0.40f, 150},
            {0x9B, 0.20f, 0.10f, 200},
            {0x8E, 0.10f, 0.30f, 50},
        };
        const R* best = nullptr;
        for (uint8_t h : hits)
            for (const R& r : kR)
                if (r.id == h && (!best || r.lo + r.hi > best->lo + best->hi)) best = &r;
        if (!best) return;
        for (int i = 0; i < 4; i++)
            if (pads[i] && set.rumble[player_of(i)])
                SDL_RumbleGamepad(pads[i], uint16_t(best->lo * 65535), uint16_t(best->hi * 65535), uint32_t(best->ms));
        const float ph = std::max(best->lo, best->hi);
#ifdef __EMSCRIPTEN__
        phone_vibrate(ph, int(float(best->ms) * (0.4f + 0.6f * ph)));
#else
        phone_vibrate(ph, best->ms);
#endif
    }
    void say(const std::string& s) {
        toast = s;
        toast_until = SDL_GetTicks() + 2500;
    }
    std::string state_path() const { return data_dir + "quicksave.state"; }
    void save_settings() {
        set.keep_preset(), set.save(settings_path);
#ifdef __EMSCRIPTEN__
        web_sync();
#endif
    }
    std::string gpu_marker;
    int gpu_marker_shown = 0;
    void gpu_marker_done(const char* why) {
        if (gpu_marker.empty()) return;
        SDL_RemovePath(gpu_marker.c_str());
        SDL_Log("graphics: gpu-start.crashed removed (%s)", why);
        gpu_marker.clear();
    }
    bool fs_win_on = false, fs_win_max = false;
    SDL_Rect fs_win_was{};
    bool fs_borderless() const {
#ifdef _WIN32
        constexpr bool kWin = true;
#else
        constexpr bool kWin = false;
#endif
        static const bool old = getenv("AK_FS_BORDERLESS_OLD") && atoi(getenv("AK_FS_BORDERLESS_OLD")) != 0;
        static const bool force = getenv("AK_FS_BORDERLESS") && atoi(getenv("AK_FS_BORDERLESS")) != 0;
        return !old && !set.fullscreen_exclusive && (force || kWin);
    }
    bool is_fullscreen() const { return fs_win_on || (win && (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != 0); }
    void set_fullscreen(bool on) {
        SDL_Rect b{};
        if (on && !fs_win_on && fs_borderless() && SDL_GetDisplayBounds(SDL_GetDisplayForWindow(win), &b)) {
            if (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) SDL_SetWindowFullscreen(win, false), SDL_SyncWindow(win);
            fs_win_max = (SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED) != 0;
            if (fs_win_max) SDL_RestoreWindow(win), SDL_SyncWindow(win);
            SDL_GetWindowPosition(win, &fs_win_was.x, &fs_win_was.y);
            SDL_GetWindowSize(win, &fs_win_was.w, &fs_win_was.h);
            SDL_SetWindowBordered(win, false);
            SDL_SetWindowPosition(win, b.x, b.y);
            SDL_SetWindowSize(win, b.w, b.h + 1);
            SDL_SyncWindow(win);
            fs_win_on = true;
            SDL_Log("fullscreen: a borderless window, %dx%d at %d,%d (fullscreen_exclusive=1 for the system's own)", b.w, b.h + 1, b.x, b.y);
        } else if (!on && fs_win_on) {
            SDL_SetWindowBordered(win, true);
            if (fs_win_was.w > 0) SDL_SetWindowSize(win, fs_win_was.w, fs_win_was.h), SDL_SetWindowPosition(win, fs_win_was.x, fs_win_was.y);
            if (fs_win_max) SDL_MaximizeWindow(win);
            SDL_SyncWindow(win);
            fs_win_on = false;
            SDL_Log("fullscreen: off (the borderless window back to %dx%d)", fs_win_was.w, fs_win_was.h);
        } else if (!fs_win_on) {
            SDL_SetWindowFullscreen(win, on);
            if (on) SDL_Log("fullscreen: the system's own");
        }
    }
    bool relabel = false;
    void apply_language() {
        tr::choice c;
        tr::choice_from(set.language, c);
        tr::apply(tr::resolve(c));
    }

    bool smooth_on() const {
        int k = 1;
        pic_rate(&k);
        if (k != 1) return false;
        return set.smooth == 2 || (set.smooth == 1 && refresh >= 90);
    }
    static bool fps_old() {
        static const bool old = getenv("AK_FPS_MENU_OLD") && atoi(getenv("AK_FPS_MENU_OLD")) != 0;
        return old;
    }
    double pic_rate(int* k = nullptr) const {
        if (k) *k = 1;
        const double s = refresh;
        if (fps_old() || !set.vsync || set.fps != 60 || s < 60.5) return s;
        const double n = std::round(s / 60.0);
        if (n >= 2 && std::fabs(s / n - 60.0) < 0.3) {
            if (k) *k = int(n);
            return s / n;
        }
        if (k) *k = 0;
        return 60.0;
    }
    double pic_hz() const { return pic_rate(); }
    std::vector<int> fps_choices() const {
        std::vector<int> c;
        if (refresh >= 60.5) c.push_back(60);
        c.push_back(0);
        return c;
    }
    int fps_index(const std::vector<int>& c) const { return c.size() == 2 && set.fps == 60 ? 0 : int(c.size()) - 1; }
    static std::string hz_text(double hz) {
        char b[32];
        if (std::fabs(hz - std::round(hz)) < 0.05) snprintf(b, sizeof b, "%d", int(std::lround(hz)));
        else snprintf(b, sizeof b, "%.2f", hz);
        return b;
    }
    std::string fps_value() const {
        if (fps_old()) return std::string(set.vsync ? tr::V_SCREENS : tr::V_UNLIMITED);
        const std::vector<int> c = fps_choices();
        const int v = c[size_t(fps_index(c))];
        if (v == 60 || std::fabs(refresh - 60.0) < 0.5) return tr::fill(tr::V_FPS_ORIGINAL, {{"n", "60"}});
        return tr::fill(tr::V_FPS_SCREEN, {{"n", hz_text(refresh)}});
    }
    void fps_step(int d) {
        if (fps_old()) {
            set.vsync ^= 1;
            if (!dev->set_vsync(set.vsync)) SDL_GL_SetSwapInterval(set.vsync);
            return;
        }
        const std::vector<int> c = fps_choices();
        const int n = int(c.size());
        if (n < 2) return;
        set.fps = c[size_t((fps_index(c) + (d < 0 ? -1 : 1) + n) % n)];
    }
    std::string fps_words() const {
        int k = 1;
        const double e = pic_rate(&k);
        char b[160];
        if (!set.vsync) snprintf(b, sizeof b, "unlimited (vsync off)");
        else if (k == 1) snprintf(b, sizeof b, "the screen's, %.2f a second%s", e, fps_old() ? " (AK_FPS_MENU_OLD)" : "");
        else if (k >= 2) snprintf(b, sizeof b, "60 (original) chosen, %.2f a second: a new picture every %d refreshes of %.2f Hz, the game's whole frames", e, k, double(refresh));
        else snprintf(b, sizeof b, "60 (original) chosen on %.2f Hz: each frame's picture on the first refresh after its time (%.2f refreshes each), the game's whole frames",
                      double(refresh), double(refresh) / 60.0);
        return b;
    }
    bool pk_live = false, pk_kept = false;
    bool art_gpu_said = false;
    int loop_r = -1, pk_w = 0, pk_h = 0, pk_k = -2, pk_new5 = 0;
    uint32_t pk_num = 0;
    float pk_t = 1;
    double pk_acc = 0;
    bool pic_tick() {
        int k = 1;
        pic_rate(&k);
        if (k != pk_k) {
            if (pk_k != -2 || k != 1) SDL_Log("frame rate: %s", fps_words().c_str());
            pk_k = k, pk_acc = 0;
        }
        if (k == 1 || !pk_live || hidden) {
            pk_acc = 0;
            return true;
        }
        if (!fast) {
            if (!pic_known) return true;
            return pic_number != pk_num;
        }
        const double r = loop_r >= 0 ? double(loop_r) : last_dt * double(refresh);
        pk_acc += r * 60.0 / double(refresh);
        if (pk_acc < 1 - 1e-6) return false;
        pk_acc = std::fmod(pk_acc + 1e-6, 1.0);
        return true;
    }
    double frame_step(double* slack = nullptr) const {
        if (slack) *slack = 0;
        if (const int n = locked_n()) {
            if (slack) *slack = 0.5 / refresh;
            return n / double(refresh);
        }
        return 1.0 / game::kFrameRate;
    }
    int locked_n() const {
        if (!set.vsync || refresh < 50 || clock_pace) return 0;
        const double n = std::round(refresh / game::kFrameRate);
        return n >= 1 && n <= 8 && std::fabs(refresh / n - game::kFrameRate) < game::kFrameRate * 0.005 ? int(n) : 0;
    }
    double ref_rem = 0;
    int ref_phase = 0;
    int pq_owed = 0;
    double pq_wait_before = -1;
    int queue_count(int r, double dt) {
        static const bool on = getenv("AK_PACE_QUEUE") && atoi(getenv("AK_PACE_QUEUE")) != 0;
        const double w_last = wait_ms, w_before = pq_wait_before;
        pq_wait_before = wait_ms;
        if (!on) return r;
        const int owed = pq_owed;
        pq_owed = 0;
        if (r == 0 && owed > 0) return 1;
        const double ref_ms = 1000.0 / std::max(1.0f, refresh);
        if (r == 2 && w_before >= 0.25 * ref_ms && w_last < 0.1 * ref_ms && dt * 1000.0 - w_last > 0.5 * ref_ms) {
            pq_owed = 1;
            return 1;
        }
        return r;
    }
    double slew = 0;
    bool half_now() const {
        static const bool on = getenv("AK_HALF_BUILD") && atoi(getenv("AK_HALF_BUILD")) == 1;
        if (!on || !worker || set.smooth == 0) return false;
        int k = 1;
        pic_rate(&k);
        return k == 1;
    }
    void slew_count(int r) {
        static const bool on = !(getenv("AK_PACE_SLEW_OLD") && atoi(getenv("AK_PACE_SLEW_OLD")) != 0) &&
                               !(getenv("AK_PACE_SLEW") && atoi(getenv("AK_PACE_SLEW")) == 0);
        static const double rate = getenv("AK_PACE_SLEW_RATE") ? std::clamp(atof(getenv("AK_PACE_SLEW_RATE")), 0.001, 1.0) : 0.05;
        if (!on || !smooth_on()) return void(slew = 0);
        if (r <= 2) slew = std::clamp(slew + double(r - 1), 0.0, 1.0);
        if (r != 2) slew = std::max(0.0, slew - rate);
    }
    int count_refreshes(double dt) {
        const double x = dt * double(refresh);
        int r = std::max(0, int(std::floor(x + 0.5)));
        ref_rem = 0.98 * ref_rem + 0.02 * (x - double(r));
        if (ref_rem > 0.5) r++, ref_rem -= 1;
        else if (ref_rem < -0.5 && r > 0) r--, ref_rem += 1;
        return r;
    }
    bool clock_pace = false;
    double pq_x = 0, pq_err = 0, pq_dev = 0;
    int pq_n = 0, pq_far = 0, pq_runs = 0, pace_switches = 0;
    void pq_reset() { pq_x = pq_err = pq_dev = 0, pq_n = pq_far = 0; }
    void watch_presents(double dt) {
        static const bool old = getenv("AK_PACE_FALLBACK_OLD") && atoi(getenv("AK_PACE_FALLBACK_OLD")) != 0;
        if (old) return;
        const double x = dt * double(refresh);
        const double e = x - std::round(x);
        pq_x += x, pq_err += std::fabs(e), pq_dev += e, pq_n++;
        if (std::fabs(e) > 0.25) pq_far++;
        if (!clock_pace && std::fabs(pq_dev) > 3) {
            set_clock_pace(true, "the refreshes counted off the clock by more than 3");
            return;
        }
        if (pq_x < double(refresh) || pq_n < 20) return;
        const double mean = pq_err / pq_n;
        const bool spread = mean > 0.2 && pq_far * 10 > pq_n * 4;
        const bool whole = mean < 0.1 && std::fabs(pq_dev) < 1;
        char why[128];
        snprintf(why, sizeof why, "presents %.2f of a refresh off whole ones on average, %d of %d over a quarter", mean, pq_far, pq_n);
        pq_runs = (clock_pace ? whole : spread) ? pq_runs + 1 : 0;
        pq_reset();
        if (pq_runs >= 2) set_clock_pace(!clock_pace, why);
    }
    void set_clock_pace(bool on, const char* why) {
        clock_pace = on, pq_runs = 0, pace_switches++;
        pq_reset();
        acc = 0, ref_rem = 0, ref_phase = 0, slew = 0;
        SDL_Log("pacing: %s (%s, the screen at %.2f Hz)", on ? "by the clock: the presents aren't held to the screen's refreshes"
                                                            : "by the screen's refreshes again", why, double(refresh));
    }
    float aspect(int w, int h) const {
        if (set.widescreen == 1) return std::clamp(float(w) / std::max(h, 1), 4.0f / 3, 32.0f / 9);
        return kAspects[std::clamp(set.widescreen, 0, 5)];
    }

    void find_shaders() {
        shaders.clear();
        for (int i = 0; i < render::kBuiltinShaderCount; i++) shaders.push_back({render::kBuiltinShaders[i].name, i});
    }
    void apply_shader() {
        auto it = std::find_if(shaders.begin(), shaders.end(), [&](const Shader& s) { return s.name == set.shader; });
        if (it == shaders.end()) {
            set.shader = shaders[0].name;
            it = shaders.begin();
        }
        std::string err;
        if (!ren.set_shader(it->index, &err)) {
            say(tr::fill(tr::SAY_SHADER_BAD, {{"name", caps(it->name)}}));
            SDL_Log("shader %s: %s", it->name.c_str(), err.c_str());
            set.shader = shaders[0].name;
            ren.set_shader(0, &err);
        }
        for (auto& p : ren.params()) {
            auto f = set.shader_params.find(set.shader + "/" + p.name);
            if (f != set.shader_params.end()) p.value = std::clamp(f->second, p.min, p.max);
        }
    }
    void step_shader(int dir) {
        int i = 0;
        for (size_t k = 0; k < shaders.size(); k++)
            if (shaders[k].name == set.shader) i = int(k);
        i = (i + dir + int(shaders.size())) % int(shaders.size());
        set.shader = shaders[i].name;
        apply_shader();
    }

    void use_rom_font() {
        const std::vector<uint8_t>& r = game.m.rom;
        static uint8_t f[64 * 8];
        if (r.size() > sym::rom_tiles_numbers + 43 * 8) ren.set_rom_font(&r[sym::rom_oneBppCharacters], &r[sym::rom_tiles_numbers]);
        else if (render::rom_text_font(r, f)) ren.set_rom_font(f, f + 16 * 8);
    }

    void open_rom(const std::string& path) {
        std::vector<uint8_t> rom;
        std::string err, inner;
        if (pack_making) {
            static const bool old = getenv("AK_PACK_DROP_OLD") && atoi(getenv("AK_PACK_DROP_OLD")) != 0;
            if (old) return;
            rom_after_pack = path;
            SDL_Log("ROM: %s kept to open once the 40 Year art is made", path.c_str());
            say(tr::PACK_MAKING);
            return;
        }
        if (const game::RomRead rr = game::read_rom(path, rom, &inner); rr != game::RomRead::ok) {
            const std::string m = game::rom_read_message(rr, path);
            SDL_Log("ROM: not taken: %s", m.c_str());
            msgs.push_back(m);
            return;
        }
        if (!inner.empty()) SDL_Log("ROM: %s from %s", inner.c_str(), path.c_str());
        game.food_dir = data_dir;
        if (worker) worker->wait();
        bool burger = false;
        const bool new_food = game.keep_food(rom, &burger);
        if (game.load(rom, &err)) {
            menu_sfx::make(game.m);
            if (new_food && burger) say(tr::SAY_BURGER);
            lobby.open = run_setup.open = false, front = -1, want_front = false, input_held = true;
            loaded = true, play_settle = 1;
#ifdef __EMSCRIPTEN__
            web_rom_loaded();
#endif
            use_rom_font();
            set.rom = keep_rom(path, rom, inner);
            save_settings();
            acc = 0;
            return;
        }
        if (new_food && burger) {
            SDL_Log("ROM: its hamburger kept, the ROM not taken: %s", err.c_str());
            msgs.push_back(tr::ROM_BURGER_KEPT);
            return;
        }
        SDL_Log("ROM: not taken: %s", err.c_str());
        msgs.push_back(err);
    }
    std::string keep_rom(const std::string& path, const std::vector<uint8_t>& rom, const std::string& inner = "") {
        if (!portable) return path;
        const std::string dir = data_dir + "roms";
        if (path.compare(0, dir.size(), dir) == 0) return path;
        const std::string& from = inner.empty() ? path : inner;
        std::string name = from.substr(from.find_last_of("/\\") + 1);
        if (name.empty()) name = "alexkidd.sms";
        const std::string copy = dir + "/" + name;
        SDL_CreateDirectory(dir.c_str());
        if (FILE* f = fopen(copy.c_str(), "wb")) {
            const bool ok = fwrite(rom.data(), 1, rom.size(), f) == rom.size();
            if (fclose(f) == 0 && ok) {
                SDL_Log("ROM: kept a copy in %s", copy.c_str());
                return copy;
            }
            SDL_RemovePath(copy.c_str());
        }
        return path;
    }
    void ask_rom() {
        if (dialog_open) return;
#ifdef __EMSCRIPTEN__
        SDL_Log("ROM: the page's file picker asked to open");
        web_pick_rom();
        return;
#endif
        dialog_open = true;
        SDL_Log("ROM: the file picker asked to open");
        static std::string names[2];
        names[0] = tr::ROM_FILTER, names[1] = tr::ROM_FILTER_ALL;
        static SDL_DialogFileFilter filters[2];
        filters[0] = {names[0].c_str(), "sms;SMS;zip;ZIP"}, filters[1] = {names[1].c_str(), "*"};
        SDL_ShowOpenFileDialog(
            [](void*, const char* const* files, int) {
                std::lock_guard<std::mutex> lk(pending_mu);
                if (!files) SDL_Log("ROM: the file picker failed: %s (drop the ROM on the window, or put it in a roms folder)", SDL_GetError());
                if (files && files[0]) pending_rom = files[0];
                dialog_open = false;
            },
#ifdef __ANDROID__
            nullptr, win, nullptr, 0, nullptr, false);
#else
            nullptr, win, filters, 2, nullptr, false);
#endif
    }

    void build_menu() {
        auto sub = [this](const std::string& label, Menu& m, int icon) {
            MenuItem it{label + "  >", nullptr, nullptr, [this, &m] { open_sub(m); }};
            it.icon = icon;
            return it;
        };
        auto back = [](Menu& m) { return MenuItem{tr::BACK, nullptr, nullptr, [&m] { m.open = false; }}; };
        auto icon = [](MenuItem it, int id) { it.icon = id; return it; };
        menu.title = caps(kTitle);
        menu.icons = true;
        menu.footer = tr::KEYS_MENU;
        menu.items = {
            icon({tr::M_RESUME, nullptr, nullptr, [this] { menu.open = false; }}, icons::kAlex),
            [&] { MenuItem it = sub(tr::M_PICTURE, picture_menu, icons::kPowder); it.action = [this] { picture_menu.tab = set.enhanced, picture_menu.sel = 0; open_sub(picture_menu); }; return it; }(),
            sub(tr::M_SCREEN, display_menu, icons::kCopter),
            sub(tr::M_SOUND, sound_menu, icons::kCapB),
            sub(tr::M_CONTROLS, controls_menu, icons::kRing),
            icon({tr::M_LANGUAGE,
                  [this] {
                      tr::choice c;
                      tr::choice_from(set.language, c);
                      return c.automatic() ? tr::fill(tr::LANG_AUTO_IS, {{"lang", tr::info(tr::current()).name}}) : tr::choice_name(c);
                  },
                  [this](int d) {
                      if (pack_making) return;
                      tr::choice c;
                      tr::choice_from(set.language, c);
                      set.language = tr::choice_key(tr::step(c, d < 0 ? -1 : 1));
                      apply_language();
                      relabel = true;
                  },
                  nullptr},
                 icons::kCapA),
            icon({tr::M_SAVE_STATE, nullptr, nullptr, [this] { quick_save(); menu.open = false; }}, icons::kBag),
            icon({tr::M_LOAD_STATE, nullptr, nullptr, [this] { quick_load(); menu.open = false; }}, icons::kRice),
            icon({tr::M_REWIND, [this] { return on_off(set.rewind); }, [this](int) { set.rewind ^= 1; }, nullptr}, icons::kCane),
            icon({tr::M_BACK_TO_TITLE, nullptr, nullptr, [this] { start_reset(); menu.open = false; }}, icons::kCrown),
            icon({tr::M_QUIT, nullptr, nullptr, [this] { quit_soon(true, true); }}, icons::kGhost),
        };

        picture_menu.title = tr::M_PICTURE;
        picture_menu.footer = std::string(tr::PIC_TAB_HINT) + "  " + menu.footer;
        picture_menu.tabs = {tr::V_ORIGINAL, tr::V_REMASTERED};
        picture_menu.items = {
            {tr::ART,
             [this] {
                 if (art.empty() && art_hd.empty()) return std::string(tr::V_ORIGINAL_NO_PACK);
                 const int v = pv(0);
                 const bool hd = v == 2 ? !art_hd.empty() : art.empty();
                 return std::string(v == 0 ? tr::V_8BIT : hd ? tr::V_40_YEAR_2X : tr::V_40_YEAR);
             },
             [this](int d) {
                 if (art.empty() && art_hd.empty()) {
                     if (!pack_making && loaded) open_pack_menu(false);
                     return;
                 }
                 int& v = pv(0);
                 for (int i = 0; i < 3; i++) {
                     v = (v + (d < 0 ? 2 : 1)) % 3;
                     if (v == 0 || (v == 1 && !art.empty()) || (v == 2 && !art_hd.empty())) break;
                 }
             },
             nullptr},
            {tr::WIDESCREEN, [this] { return aspect_name(pv(1)); }, [this](int d) { pv(1) = (pv(1) + d + 6) % 6; }, nullptr},
            {tr::SMOOTH, [this] {
                 const int v = pv(2);
                 return v == 1 ? std::string(refresh >= 90 && pic_hz() >= 90 ? tr::V_AUTO_ON : tr::V_AUTO_OFF) : smooth_name(v);
             },
             [this](int d) { pv(2) = (pv(2) + d + 3) % 3; }, nullptr},
            {tr::SHADOWS_3D, [this] { return on_off(pv(3)); }, [this](int) { pv(3) = pv(3) ? 0 : 1; }, nullptr},
            {tr::HUD, [this] { return on_off(pv(4)); }, [this](int) { pv(4) ^= 1; }, nullptr},
            {tr::M_SHAKE, [this] { return on_off(pv(5)); }, [this](int) { pv(5) ^= 1; }, nullptr},
            {tr::PIC_USE, [this] { return picture_menu.tab == set.enhanced ? std::string(tr::PIC_IN_USE) : std::string(); },
             [this](int) { if (picture_menu.tab != set.enhanced) art_pending = 1; }, nullptr},
            {tr::FOOD, [this] { return std::string(set.food ? tr::V_HAMBURGER : tr::V_RICE_BALL); }, [this](int) { set.food ^= 1, icons::show_food(set.food); }, nullptr,
             [this] { return icons::get(set.food ? icons::kFoodBurger : icons::kFoodRice); }},
            {tr::SHADER, [this] { return caps(set.shader); }, [this](int d) { step_shader(d); }, nullptr},
            {std::string(tr::SHADER_SETTINGS) + "  >", nullptr, nullptr, [this] { open_shader_menu(); }},
            back(picture_menu),
        };

        display_menu.title = tr::M_SCREEN;
        display_menu.footer = menu.footer;
        display_menu.items = {
            {tr::FULLSCREEN, [this] { return on_off(set.fullscreen); },
             [this](int) {
                 set.fullscreen ^= 1, set.fullscreen_chosen = 1;
                 set_fullscreen(set.fullscreen != 0);
             },
             nullptr},
            {tr::INTEGER_SCALING, [this] { return on_off(set.integer_scale); },
             [this](int) { set.integer_scale ^= 1; }, nullptr},
            {tr::FRAME_RATE, [this] { return fps_value(); }, [this](int d) { fps_step(d); }, nullptr},
            {tr::SHOW_FPS, [this] { return on_off(set.show_fps); },
             [this](int) { set.show_fps ^= 1; }, nullptr},
            {tr::RUN_TIMER, [this] { return on_off(set.timer); }, [this](int) { set.timer ^= 1; }, nullptr},
            {tr::SEED, [this] { return on_off(set.show_seed); }, [this](int) { set.show_seed ^= 1; }, nullptr},
            back(display_menu),
        };
#ifdef __ANDROID__
        display_menu.items.insert(display_menu.items.begin() + 1,
            {tr::GRAPHICS_API, [this] {
                 const std::string name = set.gfx_gl ? "OpenGL ES" : "Vulkan";
                 return (set.gfx_gl != 0) == (gl != nullptr) ? name : tr::fill(tr::V_NEXT_START, {{"name", name}});
             },
             [this](int) { set.gfx_gl ^= 1; }, nullptr});
#endif
        if (fs_borderless() || set.fullscreen_exclusive)
            display_menu.items.insert(display_menu.items.begin() + 1,
                {tr::FULLSCREEN_MODE, [this] { return std::string(fs_borderless() ? tr::V_BORDERLESS : tr::V_FS_STANDARD); },
                 [this](int) {
                     const bool was = is_fullscreen();
                     if (was) set_fullscreen(false);
                     set.fullscreen_exclusive = fs_borderless() ? 1 : 0;
                     if (was) set_fullscreen(true);
                 },
                 nullptr});

        sound_menu.title = tr::M_SOUND;
        sound_menu.footer = menu.footer;
        sound_menu.items = {
            {tr::VOLUME, [this] { return std::to_string(set.volume) + "%"; },
             [this](int d) {
                 set.volume = std::clamp(set.volume + d * 10, 0, 100);
                 SDL_SetAudioStreamGain(audio, set.volume / 100.0f);
                 if (sfx_audio) SDL_SetAudioStreamGain(sfx_audio, set.volume / 100.0f);
             },
             nullptr},
            {tr::MUSIC, [this] { return std::string(set.fm ? tr::V_MUSIC_FM : tr::V_MUSIC_PSG); },
             [this](int) { set.fm ^= 1; }, nullptr},
            back(sound_menu),
        };

        controls_menu.title = tr::M_CONTROLS;
        controls_menu.footer = std::string(tr::PIC_TAB_HINT) + "  " + menu.footer;
        controls_menu.tabs = {"P1", "P2", "P3", "P4"};
        controls_menu.tight = true;
        controls_menu.items.clear();
        controls_menu.items.push_back({tr::CONTROLLER, [this] {
                                           const int p = controls_menu.tab;
                                           SDL_Gamepad* g = pad_of(p);
                                           std::string n = g && SDL_GetGamepadName(g) ? SDL_GetGamepadName(g) : "";
                                           if (n.size() > 20) n = n.substr(0, 17) + "...";
                                           if (!g) n = tr::PAD_NONE;
                                           return p == 0 ? std::string(tr::KEYBOARD) + " | " + n : n;
                                       },
                                       nullptr, nullptr});
        controls_menu.items.push_back({tr::PUNCH_JUMP,
                                       [this] { return std::string(set.swap_buttons[controls_menu.tab] ? tr::V_SWAPPED : tr::V_STANDARD); },
                                       [this](int) { set.swap_buttons[controls_menu.tab & 3] ^= 1; }, nullptr});
        controls_menu.items.push_back({tr::M_RUMBLE, [this] { return on_off(set.rumble[controls_menu.tab & 3]); },
                                       [this](int) { set.rumble[controls_menu.tab & 3] ^= 1; }, nullptr});
        ctl_row0 = 3;
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
        const bool touch_rows = true;
#else
        const bool touch_rows = getenv("AK_TOUCH_MENU") != nullptr;
#endif
        if (touch_rows) {
            controls_menu.items.push_back({tr::TOUCH_SIZE, [this] { return std::to_string(set.touch_size) + "%"; },
                                           [this](int d) { set.touch_size = std::clamp(set.touch_size + d * 10, 50, 150); }, nullptr});
            controls_menu.items.push_back({tr::TOUCH_OPACITY, [this] { return std::to_string(set.touch_opacity) + "%"; },
                                           [this](int d) { set.touch_opacity = std::clamp(set.touch_opacity + d * 10, 20, 100); }, nullptr});
            ctl_row0 = 5;
        }
        for (int b : controls::rows(binds_old()))
            controls_menu.items.push_back({"",
                                           [this, b] {
                                               const int p = controls_menu.tab & 3;
                                               if (capture == b && capture_player == p) return std::string(p == 0 ? tr::PRESS_EITHER : tr::PRESS_BUTTON);
                                               const std::string btn = controls::button_name(set.padb[p][b]);
                                               return p == 0 ? key_name(set.key[b]) + " | " + btn : btn;
                                           },
                                           nullptr, [this, b] { capture = b, capture_player = controls_menu.tab & 3; }});
        controls_menu.items.push_back({tr::RESET_CONTROLS, nullptr, nullptr, [this] {
                                           const int p = controls_menu.tab & 3;
                                           for (int b = 0; b < Settings::kBinds; b++) {
                                               set.padb[p][b] = Settings::kDefPad[b];
                                               if (p == 0) set.key[b] = Settings::kDefKey[b];
                                           }
                                           set.swap_buttons[p] = 0, set.rumble[p] = 1, set.pad_place[p] = false;
                                       }});
        controls_menu.items.push_back(back(controls_menu));
        controls_labels();

    }
    int ctl_row0 = 3;
    void controls_labels() {
        const std::vector<int> rows = controls::rows(binds_old());
        if (controls_menu.items.size() < size_t(ctl_row0) + rows.size()) return;
        const bool swap = set.swap_buttons[controls_menu.tab & 3] != 0;
        for (size_t i = 0; i < rows.size(); i++) controls_menu.items[ctl_row0 + i].label = controls::name(controls::label_of(rows[i], swap));
    }

    void open_sub(Menu& m) {
        m.open = true;
        m.sel = 0;
        menu_stack.push_back(&m);
    }
    void open_shader_menu() {
        shader_menu.title = tr::fill(tr::SHADER_TITLE, {{"name", caps(set.shader)}});
        shader_menu.footer = tr::KEYS_BACK;
        shader_menu.items.clear();
        shader_menu.sel = 0;
        for (size_t i = 0; i < ren.params().size(); i++) {
            shader_menu.items.push_back(
                {caps(ren.params()[i].desc),
                 [this, i] {
                     char b[32];
                     snprintf(b, sizeof b, "%.2f", ren.params()[i].value);
                     return std::string(b);
                 },
                 [this, i](int d) {
                     render::ShaderParam& p = ren.params()[i];
                     p.value = std::clamp(p.value + d * p.step, p.min, p.max);
                     set.shader_params[set.shader + "/" + p.name] = p.value;
                 },
                 nullptr});
        }
        if (shader_menu.items.empty()) shader_menu.items.push_back({tr::SHADER_NONE, nullptr, nullptr, nullptr});
        shader_menu.items.push_back({tr::BACK, nullptr, nullptr, [this] { shader_menu.open = false; }});
        open_sub(shader_menu);
    }
    void quick_save() {
        if (!loaded) return;
        if (pack_making) return say(tr::PACK_MAKING);
        if (game.arena.on()) return say(tr::SAY_STATE_ARENA);
        std::string err;
        const bool ok = game.save_state(state_path(), &err);
#ifdef __EMSCRIPTEN__
        if (ok && !(getenv("AK_WEB_SAVE_SYNC_OLD") && atoi(getenv("AK_WEB_SAVE_SYNC_OLD")) != 0)) web_sync();
#endif
        say(ok ? std::string(tr::SAY_STATE_SAVED) : err);
    }
    double restart_t = -1e9;
    double draw_from = 0;
    static bool loop_busy() {
#ifdef __EMSCRIPTEN__
        return false;
#else
        static const bool old = getenv("AK_RES_BUSY_OLD") && atoi(getenv("AK_RES_BUSY_OLD")) != 0;
        return !old;
#endif
    }
    void web_res_step(double t_end) {
        static const bool old = getenv("AK_WEB_RES_OLD") && atoi(getenv("AK_WEB_RES_OLD")) != 0;
        static const bool log = getenv("AK_WEB_RES_LOG") != nullptr;
        WebRes& w = web_res;
        int wh = 0;
        SDL_GetWindowSizeInPixels(win, nullptr, &wh);
        static const bool keep_old = getenv("AK_WEB_RES_KEEP_OLD") && atoi(getenv("AK_WEB_RES_KEEP_OLD")) != 0;
        if (!w.loaded && !old && !keep_old) {
            const int v = web_res_load(wh);
            static const bool half_old = getenv("AK_WEB_RES_HALF_KEEP_OLD") && atoi(getenv("AK_WEB_RES_HALF_KEEP_OLD")) != 0;
            w.loaded = true, w.cap = v & 255, w.half = half_old && (v & 256) != 0, w.saved = half_old || !(v & 256) ? v : -1;
            if (w.half) web_set_half(1);
            if (w.cap > 0 || w.half) SDL_Log("as learnt last time: %s%s", w.cap > 0 ? ("the picture at " + std::to_string(w.cap) + "x at most").c_str() : "",
                           w.half ? (w.cap > 0 ? ", half the screen's rate" : "half the screen's rate") : "");
        }
        if (const int v = w.cap + (w.half ? 256 : 0); v != w.saved && !keep_old) web_res_save(w.cap, wh, w.half ? 1 : 0), w.saved = v;
        const double rt = web_raf_ms() / 1000.0;
        const double t = rt > 0 ? rt : double(SDL_GetTicksNS()) / 1e9;
        const double prev = w.loop_t;
        w.loop_t = t;
        const double wall_prev = w.wall;
        w.wall = double(SDL_GetTicksNS()) / 1e9;
        if (old || prev <= 0 || wall_prev <= 0 || refresh < 20) return;
        static const bool focus_old = getenv("AK_WEB_RES_FOCUS_OLD") && atoi(getenv("AK_WEB_RES_FOCUS_OLD")) != 0;
        const bool away = !focus_old && (unfocused || t - prev >= 0.25 || (w.hz > 0 && w.hz != refresh));
        w.hz = refresh;
        if (!pk_live || hidden || fast || away) { w.loops = w.missed = 0, w.busy = w.draw = w.build = 0, w.t0 = t; return; }
        const double ideal = 1.0 / refresh, dt = t - prev;
        const int miss = std::clamp(int(std::lround(dt / ideal)) - 1, 0, 8);
        w.loops++, w.missed += miss, w.busy += std::max(0.0, t_end - wall_prev);
        if (worker) w.build += worker->last_ms();
        if (w.t0 <= 0) w.t0 = t;
        if (t - w.t0 < (w.trying ? 4.0 : 2.0)) return;
        const double rate = double(w.missed) / double(w.loops + w.missed), busy = w.busy / w.loops / ideal, drawn = w.draw / w.loops / ideal;
        static const bool build_old = getenv("AK_WEB_RES_BUILD_OLD") && atoi(getenv("AK_WEB_RES_BUILD_OLD")) != 0;
        const double build_ms = w.build / w.loops;
        const bool cpu_build = !build_old && build_ms > 0.75 * 1000.0 / 60.0;
        const bool gpu = (busy < 0.6 || (drawn > 0.4 && !loop_busy())) && !cpu_build;
        const int s = ren.scene_scale_used;
        if (log) SDL_Log("web res: %d loops, %.1f%% of refreshes missed, the loop's own work %.0f%% of one, builds %.1f ms, scene %dx, cap %d%s", w.loops,
                         100 * rate, 100 * busy, build_ms, s, w.cap, w.trying ? " (trying)" : "");
        const bool fast_screen = web_screen_hz() >= 100;
        if (w.trying && w.trying_full) {
            w.trying = w.trying_full = false;
            if (rate > 0.03) {
                w.half = true, web_set_half(1), w.up_wait = std::min(300.0, w.up_wait * 2);
                SDL_Log("half the screen's rate again: %.0f%% of its refreshes missed at its full rate; tried again in %.0f s", 100 * rate,
                        w.up_wait);
            } else w.up_wait = 20, SDL_Log("the screen's full rate kept");
            w.healthy = 0;
        } else if (w.trying) {
            w.trying = false;
            if (rate > 0.03 && w.cap > 1 && !cpu_build) {
                w.cap--, w.up_wait = std::min(300.0, w.up_wait * 2);
                SDL_Log("picture back to %dx: %.0f%% of the screen's refreshes missed at %dx; tried again in %.0f s", w.cap, 100 * rate,
                        w.cap + 1, w.up_wait);
            } else w.up_wait = 20, SDL_Log("picture at %dx kept", s);
            w.healthy = 0;
        } else if (rate > 0.08 && gpu && fast_screen && !w.half) {
            w.half = true, web_set_half(1), w.healthy = 0;
            SDL_Log("half the screen's rate: %.0f%% of its refreshes missed (the loop's own work %.0f%% of a refresh, %.0f%% drawing: "
                    "the GPU short)", 100 * rate, 100 * busy, 100 * drawn);
        } else if (rate > 0.08 && gpu && s > 1) {
            w.cap = s - 1, w.healthy = 0;
            SDL_Log("picture at %dx: %.0f%% of the screen's refreshes missed at %dx (the loop's own work %.0f%% of a refresh, %.0f%% "
                    "drawing: the GPU short)", w.cap, 100 * rate, s, 100 * busy, 100 * drawn);
        } else if ((w.cap > 0 || w.half) && rate < 0.01) {
            w.healthy += t - w.t0;
            if (w.healthy >= w.up_wait) {
                static const bool top_old = getenv("AK_WEB_RES_TOP_OLD") && atoi(getenv("AK_WEB_RES_TOP_OLD")) != 0;
                const int top = std::min(chosen_art() ? scale_cap : scale_cap8, scene_most());
                if (w.cap > 0 && !top_old && (w.cap >= top || s < w.cap)) w.cap = 0, SDL_Log("picture at its full size (%dx) kept", s);
                if (w.cap > 0) {
                    w.cap++, w.trying = true, w.healthy = 0;
                    if (w.cap > 8) w.cap = 0;
                    SDL_Log("picture at %dx tried again", w.cap);
                } else if (!w.half) {
                    w.healthy = 0;
                } else {
                    w.half = false, web_set_half(0), w.trying = w.trying_full = true, w.healthy = 0;
                    SDL_Log("the screen's full rate tried again");
                }
            }
        } else if (rate >= 0.01) w.healthy = 0;
        w.loops = w.missed = 0, w.busy = w.draw = w.build = 0, w.t0 = t;
    }
    void scale_trial_restart(const char* why) {
        static const bool old = getenv("AK_TRIAL_RESTART_OLD") && atoi(getenv("AK_TRIAL_RESTART_OLD")) != 0;
        if (old || (!scale_trial && !speed_steps[0].up_try && !speed_steps[1].up_try)) return;
        if (play_settle < 1) SDL_Log("%s: the scene's size trial starts again after this stretch", why);
        play_settle = std::max(play_settle, 1);
        restart_t = double(SDL_GetTicks()) / 1000.0;
        for (SpeedSteps& ss : speed_steps) ss.up_held = ss.up_miss = 0;
    }
    void quick_load(const std::string& from = "") {
        if (!loaded) return;
        if (pack_making) return say(tr::PACK_MAKING);
        if (game.arena.on()) return say(tr::SAY_STATE_ARENA);
        std::string err;
        const bool ok = game.load_state(from.empty() ? state_path() : from, &err);
        say(ok ? std::string(tr::SAY_STATE_LOADED) : err);
        if (ok) lobby.open = run_setup.open = false, front = -1, want_front = false, inject = 0;
        play_settle = 1;
    }
    static bool is_state_file(const char* p) {
        const size_t n = p ? strlen(p) : 0;
        if (n <= 6) return false;
        std::string e(p + n - 6);
        for (char& c : e) c = (char)tolower((unsigned char)c);
        return e == ".state";
    }

    bool rewind_held() const {
        const bool* k = keys();
        if (!binds_old()) {
            if (key_down(k, Settings::kRewind)) return true;
            for (int n = 0; n < 4; n++)
                if (pads[n] && pad_down(pads[n], Settings::kRewind, false, n)) return true;
            return false;
        }
        for (int sc : {SDL_SCANCODE_C, SDL_SCANCODE_L, SDL_SCANCODE_R})
            if (k[sc] && key_owner(sc) < 0) return true;
        for (SDL_Gamepad* g : pads)
            if (g && (SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16000 || SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16000))
                return true;
        return false;
    }
    bool fast_held() const {
        const bool* k = keys();
        if (binds_old()) return k[SDL_SCANCODE_TAB];
        if (key_down(k, Settings::kFast)) return true;
        for (int n = 0; n < 4 && !game.arena.on(); n++)
            if (pads[n] && pad_down(pads[n], Settings::kFast, false, n)) return true;
        return false;
    }
    bool fast_allowed() const {
        static const bool old = getenv("AK_FF_TITLE_OLD") && atoi(getenv("AK_FF_TITLE_OLD")) != 0;
        if (old || game.arena.on()) return true;
        return (game.m.ram[sym::v_gameState & 0x1fff] & 0x0f) > 2;
    }

    std::vector<uint8_t> movie;
    long movie_from = -1;
    int64_t movie_base = -1;
    void read_pads(uint8_t& p1, uint8_t& p2, bool& pause) {
        const bool* k = keys();
        p1 = key_bits(false), p2 = 0;
        pause = key_down(k, Settings::kPause);
        if (rec.on && movie_from >= 0 && rec.frame >= movie_from) {
            if (movie_base < 0) movie_base = int64_t(game.m.vdp.rec.frame);
            const int64_t at = int64_t(game.m.vdp.rec.frame) - movie_base;
            if (at >= 0 && size_t(at) < movie.size()) p1 = movie[size_t(at)] & 0x3f, pause = (movie[size_t(at)] & 0x80) != 0;
        }
        int lead = -1;
        for (int i = 0; i < 4 && lead < 0; i++) if (pads[i]) lead = i;
        for (int n = 0; n < 4; n++)
            if (SDL_Gamepad* g = pads[n]) {
                const bool as_p1 = n == 0 || (n == lead && !pads[0]);
                if (!as_p1 && n != 1) continue;
                (as_p1 ? p1 : p2) |= pad_bits(g, false, n);
                if (pad_down(g, Settings::kPause, false, n) && !pause) {
                    pause = true;
                    if (!pause_was) SDL_Log("pause pressed: P%d's controller (%s)", n + 1, SDL_GetGamepadName(g) ? SDL_GetGamepadName(g) : "?");
                }
            }
        if (pause && !pause_was && key_down(k, Settings::kPause)) SDL_Log("pause pressed: the keyboard");
        pause_was = pause;
    }
    bool pause_was = false;
    void pad_unplugged(int slot, SDL_JoystickID id) {
        static const bool old = getenv("AK_PAD_PAUSE_OLD") && atoi(getenv("AK_PAD_PAUSE_OLD")) != 0;
        if (old || !running || slot < 0 || slot > 3 || !pads[slot] || !pad_press_ms[slot]) return;
        bool feeds = false;
        if (game.arena.on()) {
            for (int d : arena_dev) feeds |= d == slot + 1;
        } else {
            int lead = -1;
            for (int i = 0; i < 4 && lead < 0; i++) if (pads[i]) lead = i;
            feeds = slot == lead && (last_dev == slot + 1 || now_ms() - pad_press_ms[slot] < 60000);
        }
        if (!feeds || !loaded || dialog_open || active_menu() || run_setup.open || lobby.open || quit_at || reset_fx || reset_pending) return;
        if (!game.arena.on() && (game.m.ram[sym::v_gameState & 0x1fff] & 0x0f) <= 2) return;
        if (rec.on && (movie_from >= 0 || std::find(rec.pad_ids.begin(), rec.pad_ids.end(), id) == rec.pad_ids.end())) return;
        menu.open = true, menu_sound(menu_sfx::kSelect);
        SDL_Log("controller unplugged in play (%s, P%d's place): the menu opened", SDL_GetGamepadName(pads[slot]) ? SDL_GetGamepadName(pads[slot]) : "?",
                slot + 1);
    }
    int player_of(int slot) const { return slot >= 0 && slot < 4 && pads[slot] ? slot : -1; }
    SDL_Gamepad* pad_of(int player) const { return player >= 0 && player < 4 ? pads[player] : nullptr; }
    static std::string key_name(int sc) {
        const char* n = SDL_GetScancodeName(SDL_Scancode(sc));
        return n && *n ? std::string(n) : "?";
    }
    static bool binds_old() {
        static const bool o = getenv("AK_BINDS_OLD") && atoi(getenv("AK_BINDS_OLD")) != 0;
        return o;
    }
    int key_owner(int sc) const { return Settings::owner(set.key, sc, binds_old()); }
    int pad_owner(int pl, int btn) const { return Settings::owner(set.padb[pl & 3], btn, binds_old()); }
    static const int* key_alts(int b) {
        static const int alt[Settings::kBinds][3] = {{SDL_SCANCODE_W}, {SDL_SCANCODE_S}, {SDL_SCANCODE_A}, {SDL_SCANCODE_D},
                                                     {SDL_SCANCODE_J}, {SDL_SCANCODE_K, SDL_SCANCODE_SPACE}, {SDL_SCANCODE_P}, {SDL_SCANCODE_L},
                                                     {SDL_SCANCODE_L, SDL_SCANCODE_R}, {}, {SDL_SCANCODE_F9, SDL_SCANCODE_GRAVE}, {}, {}, {}};
        return alt[b];
    }
    bool key_down(const bool* k, int b) const {
        if (k[set.key[b] & 511]) return true;
        if (set.key[b] != Settings::kDefKey[b]) return false;
        for (int i = 0; i < 3; i++)
            if (const int a = key_alts(b)[i]; a && k[a] && key_owner(a) < 0) return true;
        return false;
    }
    bool key_hit(int sc, int b) const {
        if (sc == set.key[b]) return true;
        if (set.key[b] != Settings::kDefKey[b]) return false;
        for (int i = 0; i < 3; i++)
            if (const int a = key_alts(b)[i]; a && a == sc && key_owner(a) < 0) return true;
        return false;
    }
    static bool nintendo_pad(SDL_Gamepad* g) { return g && SDL_GetGamepadButtonLabel(g, SDL_GAMEPAD_BUTTON_EAST) == SDL_GAMEPAD_BUTTON_LABEL_A; }
    static int by_label(SDL_Gamepad* g, int btn) {
        if (!nintendo_pad(g)) return btn;
        switch (btn) {
        case SDL_GAMEPAD_BUTTON_SOUTH: return SDL_GAMEPAD_BUTTON_EAST;
        case SDL_GAMEPAD_BUTTON_EAST: return SDL_GAMEPAD_BUTTON_SOUTH;
        case SDL_GAMEPAD_BUTTON_WEST: return SDL_GAMEPAD_BUTTON_NORTH;
        case SDL_GAMEPAD_BUTTON_NORTH: return SDL_GAMEPAD_BUTTON_WEST;
        default: return btn;
        }
    }
    bool pad_held(SDL_Gamepad* g, int btn) const {
        if (btn < 0) return false;
        if (btn == Settings::kPadLT || btn == Settings::kPadRT) {
            const int t = btn == Settings::kPadRT;
            if (!binds_old())
                for (int i = 0; i < 4; i++)
                    if (pads[i] == g) return trig_down[i][t];
            return SDL_GetGamepadAxis(g, t ? SDL_GAMEPAD_AXIS_RIGHT_TRIGGER : SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16000;
        }
        return pad_btn(g, btn);
    }
    int pad_button(SDL_Gamepad* g, int b, int pl) const {
        pl &= 3;
        const bool def = set.padb[pl][b] == Settings::kDefPad[b];
        return set.pad_place[pl] && !def ? set.padb[pl][b] : by_label(g, set.padb[pl][b]);
    }
    bool pad_is(SDL_Gamepad* g, int btn, int b, int pl) const {
        if (btn == pad_button(g, b, pl)) return true;
        return b == Settings::kArt && set.padb[pl & 3][b] == Settings::kDefPad[b] && btn == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER &&
               pad_owner(pl, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) < 0;
    }
    bool pad_down(SDL_Gamepad* g, int b, bool arena, int pl) const {
        pl &= 3;
        (void)arena;
        const bool def = set.padb[pl][b] == Settings::kDefPad[b];
        if (pad_held(g, pad_button(g, b, pl))) return true;
        if (b <= Settings::kRight) {
            const int ax = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX), ay = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
            if ((b == Settings::kUp && ay < -16000) || (b == Settings::kDown && ay > 16000) || (b == Settings::kLeft && ax < -16000) ||
                (b == Settings::kRight && ax > 16000))
                return true;
        }
        if (!def) return false;
        if (b == Settings::kPunch) return pad_owner(pl, SDL_GAMEPAD_BUTTON_EAST) < 0 && pad_btn(g, by_label(g, SDL_GAMEPAD_BUTTON_EAST));
        if (b == Settings::kJump)
            return pad_owner(pl, SDL_GAMEPAD_BUTTON_NORTH) < 0 && pad_btn(g, by_label(g, SDL_GAMEPAD_BUTTON_NORTH));
        return false;
    }
    uint8_t pad_bits(SDL_Gamepad* g, bool arena, int pl) const {
        bool down[Settings::kBinds] = {};
        for (int b = 0; b < Settings::kRewind; b++)
            down[b] = b != Settings::kPause && (arena || b != Settings::kThird) && pad_down(g, b, arena, pl);
        return controls::bits(down, arena, set.swap_buttons[pl & 3] != 0);
    }

    void finish_title_intro() {
        sms::Machine& m = game.m;
        const uint16_t a0 = sym::v_soundControl & 0x1fff, a1 = (sym::v_soundEffectsChannels + 3 * 32) & 0x1fff;
        std::vector<uint8_t> snd(m.ram + a0, m.ram + a1);
        const sms::Psg psg = m.psg;
        for (int k = 0; k < 1500; k++) {
            const uint8_t s = m.ram[sym::v_gameState & 0x1fff];
            if ((s & 0x0f) > 1 || game.title_opening_done()) break;
            m.pad[0] = m.pad[1] = 0;
            m.pause = false;
            m.run_frame();
        }
        std::copy(snd.begin(), snd.end(), m.ram + a0);
        m.psg = psg;
        m.audio.clear();
        game.sound_restart();
        game.settle_title_logo();
    }
    bool want_front = false;
    void front_step(uint8_t& p1, uint8_t& p2, bool& pause) {
        const uint8_t st = game.m.ram[sym::v_gameState & 0x1fff];
        const bool on_title = (st & 0x80) && (st & 0x0f) <= 1;
        const bool title_any = (st & 0x0f) <= 1;
        const uint8_t both = uint8_t(p1 | p2);
        const uint8_t press = uint8_t(both & ~front_prev);
        const bool pz = pause && !front_prev_pause;
        front_prev = both;
        front_prev_pause = pause;
        if (title_any && !on_title && ((press & (sms::kB1 | sms::kB2)) || pz)) want_front = true;
        if ((st & 0x0f) == 2 && ((press & (sms::kB1 | sms::kB2)) || pz)) want_front = true;
        if (on_title && inject == 0) {
            if (front < 0) {
                if ((press & (sms::kB1 | sms::kB2)) || pz || want_front) {
                    if ((press & (sms::kB1 | sms::kB2)) || pz) menu_sound(menu_sfx::kSelect);
                    front = 0, want_front = false;
                    game.options.front_menu = -1;
                    finish_title_intro();
                }
            } else {
                if (press & (sms::kLeft | sms::kUp)) front = (front + render::kModeCount - 1) % render::kModeCount, menu_sound(menu_sfx::kSlide);
                if (press & (sms::kRight | sms::kDown)) front = (front + 1) % render::kModeCount, menu_sound(menu_sfx::kSlide);
                if ((press & (sms::kB1 | sms::kB2)) || pz) menu_sound(menu_sfx::kSelect), pick_mode(front);
            }
            if (front >= 0 || (press & (sms::kB1 | sms::kB2)) || pz) {
                p1 = p2 = 0;
                pause = false;
            }
            if (front >= 0) {
                game.m.ram[sym::v_introTimer & 0x1fff] = 0xd0;
                game.m.ram[(sym::v_introTimer + 1) & 0x1fff] = 0x01;
            }
        } else if (!on_title) {
            front = -1;
            inject = 0;
        }
        if (title_any && inject == 0) {
            p1 &= uint8_t(~(sms::kB1 | sms::kB2)), p2 &= uint8_t(~(sms::kB1 | sms::kB2));
            pause = false;
        }
        if (inject > 0) {
            p1 |= sms::kB1;
            inject--;
        }
        game.options.front_menu = front >= 0 ? front : (run_setup.open || lobby.open) ? front_last : -1;
    }
    void pick_mode(int i) {
        front_last = i;
        switch (i) {
        case 0:
            game.end_run();
            front = -1, inject = 4;
            break;
        case 1:
            run_setup.open = true;
            run_setup.seed = uint32_t(SDL_GetPerformanceCounter() % 1000000);
            run_setup.length = set.run_length, run_setup.interludes = set.run_interludes != 0, run_setup.lives = set.run_lives;
            run_setup.sel = RunSetup::kStart, run_setup.editing = false, run_setup.digit = 5;
            front = -1;
            break;
        case 2:
            lobby.open = true;
            for (int& d : lobby.dev) d = -1;
            lobby.dev[0] = last_dev;
            lobby.bots = std::clamp(set.arena_bots, 0, 3);
            lobby.lives = std::clamp(set.arena_lives, 1, 9);
            lobby.enemies = set.arena_enemies != 0;
            lobby.target = std::clamp(set.arena_target, 1, 99);
            lobby.cpu_level = set.arena_cpu, lobby.time = set.arena_time, lobby.stage = set.arena_stage, lobby.teams = set.arena_teams;
            lobby.sel = Lobby::kStart;
            front = -1;
            break;
        case 3: menu.open = true; break;
        default: quit_soon(true); break;
        }
    }

    enum LobbyAct { LUp, LDown, LLeft, LRight, LPress, LStart, LBack };
    std::vector<Lobby::Dev> lobby_devices() const {
        std::vector<Lobby::Dev> v = {{0, "Z", "ESC", "ENTER"}};
        auto label = [](SDL_GamepadButtonLabel l, const char* other) -> std::string {
            switch (l) {
            case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
            case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
            case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
            case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
            case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "CROSS";
            case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return "CIRCLE";
            case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return "SQUARE";
            case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return "TRIANGLE";
            default: return other;
            }
        };
        for (int i = 0; i < 4; i++) {
            SDL_Gamepad* g = pads[i];
            if (!g) continue;
            const SDL_GamepadType t = SDL_GetGamepadType(g);
            const char* start = (t == SDL_GAMEPAD_TYPE_PS4 || t == SDL_GAMEPAD_TYPE_PS5) ? "OPTIONS"
                                : t == SDL_GAMEPAD_TYPE_XBOXONE                        ? "MENU"
                                : (t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR)
                                    ? "PLUS"
                                    : "START";
            v.push_back({i + 1, label(SDL_GetGamepadButtonLabel(g, SDL_GamepadButton(by_label(g, SDL_GAMEPAD_BUTTON_SOUTH))), "A"),
                         label(SDL_GetGamepadButtonLabel(g, SDL_GamepadButton(by_label(g, SDL_GAMEPAD_BUTTON_EAST))), "B"), start});
        }
        return v;
    }

    void lobby_act(int dev, LobbyAct a) {
        auto change = [&](int dir) {
            if (lobby.sel == Lobby::kBots) lobby.bots = std::clamp(lobby.bots + dir, 0, lobby.free_places());
            if (lobby.sel == Lobby::kLevel) lobby.cpu_level = std::clamp(lobby.cpu_level + dir, 0, 2);
            if (lobby.sel == Lobby::kMode) lobby.step_mode(dir);
            if (lobby.sel == Lobby::kStage) lobby.stage = (lobby.stage + dir + game::arena::Arena::kStages) % game::arena::Arena::kStages;
            if (lobby.sel == Lobby::kTeams) lobby.teams = (lobby.teams + dir + 4) % 4;
            if (lobby.sel == Lobby::kEnemies) lobby.enemies = !lobby.enemies;
            if (lobby.sel == Lobby::kTarget) lobby.target = std::clamp(lobby.target + dir, 1, 99);
        };
        if ((a == LLeft || a == LRight) && lobby.sel < Lobby::kStart) menu_sound(menu_sfx::kChange);
        switch (a) {
        case LUp: lobby.sel = (lobby.sel + Lobby::kRows - 1) % Lobby::kRows; break;
        case LDown: lobby.sel = (lobby.sel + 1) % Lobby::kRows; break;
        case LLeft: change(-1); break;
        case LRight: change(1); break;
        case LPress:
            menu_sound(lobby.place_of(dev) < 0 || lobby.sel == Lobby::kStart ? menu_sfx::kSelect : lobby.sel == Lobby::kBack ? menu_sfx::kBack : menu_sfx::kChange);
            if (lobby.place_of(dev) < 0) lobby.join(dev);
            else if (lobby.sel == Lobby::kStart) lobby_start();
            else if (lobby.sel == Lobby::kBack) lobby.open = false, front = front_last;
            else change(1);
            break;
        case LStart: menu_sound(menu_sfx::kSelect), lobby_start(); break;
        case LBack:
            menu_sound(menu_sfx::kBack);
            if (lobby.place_of(dev) > 0) lobby.leave(dev);
            else lobby.open = false, front = front_last;
            break;
        }
    }
    void lobby_start() {
        game::arena::Who who[4];
        int bots = lobby.bots, n = 0;
        for (int i = 0; i < 4; i++) {
            if (lobby.dev[i] >= 0) who[i] = game::arena::Who::Human, n++;
            else if (bots > 0) who[i] = game::arena::Who::Cpu, bots--, n++;
            else who[i] = game::arena::Who::Off;
        }
        if (n < 2) {
            say(tr::SAY_TWO_PLAYERS);
            return;
        }
        if (lobby.teams) {
            game.arena.teams = lobby.teams;
            bool side[2] = {};
            for (int i = 0; i < 4; i++)
                if (who[i] != game::arena::Who::Off) side[game.arena.team_of(i)] = true;
            if (!side[0] || !side[1]) {
                say(tr::SAY_TEAMS);
                return;
            }
        }
        for (int i = 0; i < 4; i++) arena_dev[i] = lobby.dev[i];
        set.arena_bots = lobby.bots, set.arena_lives = lobby.lives, set.arena_enemies = lobby.enemies ? 1 : 0, set.arena_target = lobby.target;
        set.arena_cpu = lobby.cpu_level, set.arena_time = lobby.time, set.arena_stage = lobby.stage, set.arena_teams = lobby.teams;
        save_settings();
        game.arena.lives = lobby.time ? 3 : lobby.lives;
        game.arena.target = lobby.target;
        game.arena.cpu_level = lobby.cpu_level, game.arena.time_limit = lobby.time * 60, game.arena.stage = lobby.stage;
        game.arena.teams = lobby.teams;
        game.arena.narrow = !set.widescreen;
        game.arena.enemies = lobby.enemies;
        game.arena.shake = set.shake != 0;
        std::string err;
        const char* seed_env = getenv("AK_ARENA_SEED");
        const uint32_t seed = seed_env ? uint32_t(strtoul(seed_env, nullptr, 10)) : uint32_t(SDL_GetPerformanceCounter() % 1000000);
        if (game.start_arena(seed, who, &err)) {
            lobby.open = false;
            front = -1;
            input_held = true;
            say(tr::SAY_ARENA);
        } else {
            say(err);
        }
    }
    void run_act(LobbyAct a) {
        RunSetup& r = run_setup;
        if (r.editing) {
            menu_sound(a == LUp || a == LDown ? menu_sfx::kChange : a == LStart || a == LPress ? menu_sfx::kSelect : a == LBack ? menu_sfx::kBack : menu_sfx::kCount);
            switch (a) {
            case LUp: r.step_digit(1); break;
            case LDown: r.step_digit(-1); break;
            case LLeft: r.digit = (r.digit + 5) % 6; break;
            case LRight: r.digit = (r.digit + 1) % 6; break;
            case LStart: r.editing = false, run_start(); break;
            default: r.editing = false; break;
            }
            return;
        }
        auto change = [&](int dir) {
            if (r.sel == RunSetup::kLength) r.step_length(dir);
            if (r.sel == RunSetup::kLives) r.lives = std::clamp(r.lives + dir, 1, 9);
        };
        switch (a) {
        case LUp: r.sel = (r.sel + RunSetup::kRows - 1) % RunSetup::kRows; break;
        case LDown: r.sel = (r.sel + 1) % RunSetup::kRows; break;
        case LLeft:
        case LRight:
            if (r.sel == RunSetup::kLength || r.sel == RunSetup::kLives) menu_sound(menu_sfx::kChange);
            change(a == LLeft ? -1 : 1);
            break;
        case LPress:
            menu_sound(r.sel == RunSetup::kSeed || r.sel == RunSetup::kStart ? menu_sfx::kSelect : r.sel == RunSetup::kBack ? menu_sfx::kBack : menu_sfx::kChange);
            if (r.sel == RunSetup::kSeed) r.editing = true;
            else if (r.sel == RunSetup::kNew) r.seed = uint32_t(SDL_GetPerformanceCounter() % 1000000);
            else if (r.sel == RunSetup::kStart) run_start();
            else if (r.sel == RunSetup::kBack) r.open = false, front = front_last;
            else change(1);
            break;
        case LStart: menu_sound(menu_sfx::kSelect), run_start(); break;
        case LBack: menu_sound(menu_sfx::kBack), r.open = false, front = front_last; break;
        }
    }
    void run_start() {
        game::Game::RunOptions o;
        o.length = run_setup.length, o.interludes = run_setup.interludes, o.lives = run_setup.lives;
        set.run_length = o.length, set.run_interludes = o.interludes ? 1 : 0, set.run_lives = o.lives;
        save_settings();
        game.start_run(run_setup.seed, false, o);
        run_setup.open = false;
        start_cover = true, cover_from = submits;
        front = -1, inject = 4;
        input_held = true;
        say(tr::fill(tr::SAY_RUN_SEED, {{"seed", std::to_string(run_setup.seed)}}));
    }

    int pad_dev(SDL_JoystickID id) const {
        for (int i = 0; i < 4; i++)
            if (pads[i] && SDL_GetGamepadID(pads[i]) == id) return i + 1;
        return -1;
    }

    uint8_t key_bits(bool arena) const {
        const bool* k = keys();
        bool down[Settings::kBinds] = {};
        for (int b = 0; b < Settings::kRewind; b++) down[b] = b != Settings::kPause && (arena || b != Settings::kThird) && key_down(k, b);
        return controls::bits(down, arena, set.swap_buttons[0] != 0);
    }
    void read_arena_pads(uint8_t out[4]) {
        uint8_t dev_bits[5] = {key_bits(true), 0, 0, 0, 0};
        for (int i = 0; i < 4; i++)
            if (pads[i]) dev_bits[i + 1] = pad_bits(pads[i], true, player_of(i));
        for (int i = 0; i < 4; i++) out[i] = arena_dev[i] >= 0 && arena_dev[i] <= 4 ? dev_bits[arena_dev[i]] : 0;
    }

    bool menu_was_open = false;
    Menu* active_menu() {
        if (!msg_menu.open && !msgs.empty()) {
            msg_menu.title = caps(kTitle);
            msg_menu.text = msgs.front();
            msg_menu.text_room = 400;
            msg_menu.centre = true;
            msg_menu.footer.clear();
            msg_menu.items = {{tr::MSG_OK, nullptr, nullptr, [this] { msg_menu.open = false; }}};
            msg_menu.sel = 0;
            msg_menu.open = true;
            msgs.pop_front();
        }
        if (msg_menu.open) return &msg_menu;
        if (pack_menu.open) return &pack_menu;
        if (menu.open && !menu_was_open) menu.sel = 0;
        menu_was_open = menu.open;
        while (!menu_stack.empty() && !menu_stack.back()->open) menu_stack.pop_back();
        if (menu_stack.empty() && menu.open) menu_stack.push_back(&menu);
        if (!menu.open) {
            for (Menu* m : menu_stack) m->open = false;
            menu_stack.clear();
        }
        if (capture >= 0 && (menu_stack.empty() || menu_stack.back() != &controls_menu || controls_menu.tab != capture_player)) capture = -1;
        return menu_stack.empty() ? nullptr : menu_stack.back();
    }
    void menu_key(Menu::Key k) {
        Menu* m = active_menu();
        if (!m) return;
        if (!m->items.empty()) {
            const MenuItem& it = m->items[size_t(m->sel)];
            if ((k == Menu::Left || k == Menu::Right) && it.change) menu_sound(menu_sfx::kChange);
            if ((k == Menu::TabPrev || k == Menu::TabNext) && !m->tabs.empty()) menu_sound(menu_sfx::kChange);
            if (k == Menu::Select) menu_sound(it.action ? menu_sfx::kSelect : menu_sfx::kChange);
        }
        if (k == Menu::Back) menu_sound(menu_sfx::kBack);
        if (m == &pack_menu && k == Menu::Back) return pack_not_now();
        if (m == &msg_menu && (k == Menu::Select || k == Menu::Back)) msg_keys_held = true;
        m->key(k);
        if (m == &controls_menu) controls_labels();
        save_settings();
    }

    void menu_why_key(const SDL_KeyboardEvent& e) {
        const char* kb = SDL_GetKeyboardNameForID(e.which);
        SDL_Log("menu opened: the key %s (keyboard %u, %s)", SDL_GetKeyName(e.key), unsigned(e.which), kb && *kb ? kb : "unnamed");
    }
    void menu_why_pad(const SDL_GamepadButtonEvent& e) {
        SDL_Gamepad* g = SDL_GetGamepadFromID(e.which);
        const char* b = SDL_GetGamepadStringForButton(SDL_GamepadButton(e.button));
        SDL_Log("menu opened: the button %s on %s", b ? b : "?", g && SDL_GetGamepadName(g) ? SDL_GetGamepadName(g) : "?");
    }
    void on_key(const SDL_KeyboardEvent& e) {
        touch_screen_tick();
        if (e.which == kTouchKeyboard && e.down && e.timestamp < touch_screen_since) return;
        const SDL_Keycode key = e.key;
        if (active_menu() && capture >= 0) {
            if (e.repeat) return;
            const int sc = int(e.scancode);
            const bool keys = capture_player == 0;
            const bool own = binds_old() && (sc == SDL_SCANCODE_GRAVE || sc == SDL_SCANCODE_TAB || (sc >= SDL_SCANCODE_F6 && sc <= SDL_SCANCODE_F9));
            if (key != SDLK_ESCAPE && keys &&
                (sc <= 0 || sc >= 512 || sc == SDL_SCANCODE_F || own || (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F5) ||
                 (sc >= SDL_SCANCODE_F10 && sc <= SDL_SCANCODE_F12)))
                return;
            if (key != SDLK_ESCAPE && keys) {
                Settings::assign(set.key, capture, sc, binds_old());
                static const bool esc_old = getenv("AK_ESC_SWAP_OLD") != nullptr;
                for (int o = 0; !esc_old && o < Settings::kBinds; o++)
                    if (o != capture && set.key[o] == SDL_SCANCODE_ESCAPE && Settings::live(o, binds_old()) &&
                        Settings::owner(set.key, Settings::kDefKey[o], binds_old()) < 0)
                        set.key[o] = Settings::kDefKey[o];
            }
            capture = -1;
            save_settings();
            return;
        }
        if ((key == SDLK_RETURN && (e.mod & SDL_KMOD_ALT)) || key == SDLK_F11 ||
            (key == SDLK_F && !(e.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)))) {
            set.fullscreen ^= 1, set.fullscreen_chosen = 1;
            set_fullscreen(set.fullscreen != 0);
            save_settings();
            return;
        }
        if (run_setup.open && !active_menu()) {
            if (key >= SDLK_0 && key <= SDLK_9 && !run_setup.editing) {
                run_setup.type(int(key - SDLK_0)), run_setup.sel = RunSetup::kSeed;
                return;
            }
            if (key >= SDLK_KP_1 && key <= SDLK_KP_0 && !run_setup.editing) {
                run_setup.type(key == SDLK_KP_0 ? 0 : int(key - SDLK_KP_1) + 1), run_setup.sel = RunSetup::kSeed;
                return;
            }
            if (key == SDLK_BACKSPACE && run_setup.sel == RunSetup::kSeed && !run_setup.editing) {
                run_setup.seed /= 10;
                return;
            }
            switch (key) {
            case SDLK_UP: case SDLK_W: run_act(LUp); break;
            case SDLK_DOWN: case SDLK_S: run_act(LDown); break;
            case SDLK_LEFT: case SDLK_A: run_act(LLeft); break;
            case SDLK_RIGHT: case SDLK_D: run_act(LRight); break;
            case SDLK_Z: case SDLK_X: case SDLK_J: case SDLK_K: case SDLK_SPACE: if (!e.repeat) run_act(LPress); break;
            case SDLK_RETURN: if (!e.repeat) run_act(run_setup.sel == RunSetup::kStart || run_setup.editing ? LStart : LPress); break;
            case SDLK_ESCAPE: case SDLK_BACKSPACE: if (!e.repeat) run_act(LBack); break;
            }
            return;
        }
        if (lobby.open && !active_menu()) {
            switch (key) {
            case SDLK_UP: case SDLK_W: lobby_act(0, LUp); break;
            case SDLK_DOWN: case SDLK_S: lobby_act(0, LDown); break;
            case SDLK_LEFT: case SDLK_A: lobby_act(0, LLeft); break;
            case SDLK_RIGHT: case SDLK_D: lobby_act(0, LRight); break;
            case SDLK_Z: case SDLK_X: case SDLK_J: case SDLK_K: case SDLK_SPACE: if (!e.repeat) lobby_act(0, LPress); break;
            case SDLK_RETURN: if (!e.repeat) lobby_act(0, LStart); break;
            case SDLK_ESCAPE: case SDLK_BACKSPACE: if (!e.repeat) lobby_act(0, LBack); break;
            }
            return;
        }
        if (active_menu()) {
            switch (key) {
            case SDLK_UP: menu_key(Menu::Up); break;
            case SDLK_DOWN: menu_key(Menu::Down); break;
            case SDLK_LEFT: menu_key(Menu::Left); break;
            case SDLK_RIGHT: menu_key(Menu::Right); break;
            case SDLK_RETURN: case SDLK_SPACE: case SDLK_Z: menu_key(Menu::Select); break;
            case SDLK_ESCAPE: case SDLK_BACKSPACE: case SDLK_X: menu_key(Menu::Back); break;
            case SDLK_Q: case SDLK_PAGEUP: menu_key(Menu::TabPrev); break;
            case SDLK_E: case SDLK_PAGEDOWN: menu_key(Menu::TabNext); break;
            }
            return;
        }
        if (!binds_old()) {
            const int sc = int(e.scancode);
            bool own = true;
            if (key == SDLK_ESCAPE || key_hit(sc, Settings::kMenu)) menu.open = true, menu_sound(menu_sfx::kSelect), menu_why_key(e);
            else if (key_hit(sc, Settings::kArt)) toggle_art();
            else if (key_hit(sc, Settings::kSave)) quick_save();
            else if (key_hit(sc, Settings::kLoad)) quick_load();
            else own = false;
            if (own) {
                save_settings();
                return;
            }
        }
        switch (key) {
        case SDLK_ESCAPE: menu.open = true, menu_sound(menu_sfx::kSelect), menu_why_key(e); break;
        case SDLK_F2: step_shader(1); say(tr::fill(tr::SAY_SHADER, {{"name", caps(set.shader)}})); break;
        case SDLK_F3: set.fx = set.fx ? 0 : 1; say(tr::fill(tr::SAY_SETTING, {{"setting", tr::SHADOWS_3D}, {"value", on_off(set.fx)}})); break;
        case SDLK_F4: set.widescreen = (set.widescreen + 1) % 6; say(tr::fill(tr::SAY_SETTING, {{"setting", tr::WIDESCREEN}, {"value", aspect_name(set.widescreen)}})); break;
        case SDLK_F5: set.smooth = (set.smooth + 1) % 3; say(tr::fill(tr::SAY_SETTING, {{"setting", tr::SMOOTH}, {"value", smooth_name(set.smooth)}})); break;
        case SDLK_F6: if (!binds_old()) return; toggle_art(); break;
        case SDLK_F9:
        case SDLK_GRAVE: if (!binds_old()) return; toggle_art(); break;
        case SDLK_F7: if (!binds_old()) return; quick_save(); break;
        case SDLK_F8: if (!binds_old()) return; quick_load(); break;
        case SDLK_F10: set.show_fps ^= 1; break;
        default: return;
        }
        save_settings();
    }
    void on_pad_button(const SDL_GamepadButtonEvent& e) {
        if (active_menu() && capture >= 0) {
            const bool old = binds_old();
            if (old && (e.button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || e.button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) return;
            if (e.button != SDL_GAMEPAD_BUTTON_GUIDE && (e.button != SDL_GAMEPAD_BUTTON_BACK || (!old && capture == Settings::kMenu))) {
                SDL_Gamepad* g = SDL_GetGamepadFromID(e.which);
                int* pb = set.padb[capture_player & 3];
                if (set.pad_place[capture_player & 3]) {
                    for (int b = 0; b < Settings::kBinds; b++)
                        if (pb[b] != Settings::kDefPad[b]) pb[b] = by_label(g, pb[b]);
                    set.pad_place[capture_player & 3] = false;
                }
                Settings::assign(pb, capture, by_label(g, e.button), binds_old());
            }
            capture = -1;
            save_settings();
            return;
        }
        SDL_GamepadButtonEvent e2 = e;
        e2.button = Uint8(by_label(SDL_GetGamepadFromID(e.which), e.button));
        on_pad_named(e2);
    }
    void on_pad_named(const SDL_GamepadButtonEvent& e) {
        if (!loaded && !dialog_open && !active_menu() && (e.button == SDL_GAMEPAD_BUTTON_SOUTH || e.button == SDL_GAMEPAD_BUTTON_START)) {
            ask_rom();
            return;
        }
        if (run_setup.open && !active_menu()) {
            switch (e.button) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: run_act(LUp); break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: run_act(LDown); break;
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT: run_act(LLeft); break;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: run_act(LRight); break;
            case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_WEST: run_act(LPress); break;
            case SDL_GAMEPAD_BUTTON_START: run_act(LStart); break;
            case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_BACK: run_act(LBack); break;
            }
            return;
        }
        if (lobby.open && !active_menu()) {
            const int d = pad_dev(e.which);
            if (d < 0) return;
            switch (e.button) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: lobby_act(d, LUp); break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: lobby_act(d, LDown); break;
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT: lobby_act(d, LLeft); break;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: lobby_act(d, LRight); break;
            case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_WEST: lobby_act(d, LPress); break;
            case SDL_GAMEPAD_BUTTON_START: lobby_act(d, LStart); break;
            case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_BACK: lobby_act(d, LBack); break;
            }
            return;
        }
        if (active_menu()) {
            switch (e.button) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: menu_key(Menu::Up); break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: menu_key(Menu::Down); break;
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT: menu_key(Menu::Left); break;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: menu_key(Menu::Right); break;
            case SDL_GAMEPAD_BUTTON_SOUTH: menu_key(Menu::Select); break;
            case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_BACK: case SDL_GAMEPAD_BUTTON_GUIDE: menu_key(Menu::Back); break;
            case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: menu_key(Menu::TabPrev); break;
            case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: menu_key(Menu::TabNext); break;
            }
            return;
        }
        if (binds_old()) {
            if (e.button == SDL_GAMEPAD_BUTTON_BACK || e.button == SDL_GAMEPAD_BUTTON_GUIDE) menu.open = true, menu_sound(menu_sfx::kSelect), menu_why_pad(e);
            if (e.button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || e.button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) toggle_art();
            return;
        }
        SDL_Gamepad* g = SDL_GetGamepadFromID(e.which);
        const int pl = player_of(pad_dev(e.which) - 1);
        if (!g || pl < 0) return;
        const int btn = by_label(g, e.button);
        if (e.button == SDL_GAMEPAD_BUTTON_GUIDE || pad_is(g, btn, Settings::kMenu, pl)) menu.open = true, menu_sound(menu_sfx::kSelect), menu_why_pad(e);
        else if (pad_is(g, btn, Settings::kArt, pl)) toggle_art();
        else if (game.arena.on()) return;
        else if (pad_is(g, btn, Settings::kSave, pl)) quick_save();
        else if (pad_is(g, btn, Settings::kLoad, pl)) quick_load();
    }
    bool trig_down[4][2] = {};
    void on_trigger(const SDL_GamepadAxisEvent& e) {
        if (binds_old() || (e.axis != SDL_GAMEPAD_AXIS_LEFT_TRIGGER && e.axis != SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) return;
        const int d = pad_dev(e.which);
        if (d < 1) return;
        const int t = e.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
        bool& on = trig_down[d - 1][t];
        if (on) {
            on = e.value >= 8000;
            return;
        }
        if (e.value <= 16000) return;
        on = true;
        last_dev = d;
        SDL_GamepadButtonEvent b{};
        b.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN, b.which = e.which, b.down = true;
        b.button = Uint8(t ? Settings::kPadRT : Settings::kPadLT);
        if (!loaded || dialog_open) return;
        on_pad_button(b);
    }
    int art_pending = 0;
    uint64_t dissolve_t0 = 0;
    static constexpr uint64_t kIrisMs = 500, kBlackMs = 100, kTitleInMs = 300;
    int reset_fx = 0;
    uint64_t reset_fx_t0 = 0;
    bool reset_black = false;
    float reset_x = 128, reset_y = 96;
    void start_reset() {
        const uint8_t st = game.m.ram[sym::v_gameState & 0x1fff];
        if (!loaded || !chosen_art() || (st & 0x0f) <= 1) {
            reset_pending = 1;
            return;
        }
        reset_x = 128, reset_y = 96;
        if ((st & 0x0f) == 10 && !game.arena.on())
            reset_x = float(game.m.ram[(sym::v_alex_xPos + 1) & 0x1fff]) + 4, reset_y = float(game.m.ram[(sym::v_alex_yPos + 1) & 0x1fff]) + 12;
        reset_x = std::clamp(reset_x, 24.0f, 232.0f), reset_y = std::clamp(reset_y, 24.0f, 168.0f);
        reset_fx = 1, reset_fx_t0 = now_ms();
    }
    void reset_to_title() {
        game.end_run();
        game.reset();
        sms::Machine& m = game.m;
        const uint16_t a0 = sym::v_soundControl & 0x1fff, a1 = (sym::v_soundEffectsChannels + 3 * 32) & 0x1fff;
        std::vector<uint8_t> snd(m.ram + a0, m.ram + a1);
        sms::Psg psg = m.psg;
        bool heard = false;
        auto before_frame = [&] {
            if (heard) return;
            std::copy(m.ram + a0, m.ram + a1, snd.begin());
            psg = m.psg;
        };
        auto after_frame = [&](size_t from) {
            for (size_t i = from; i < m.audio.size() && !heard; i++) heard = std::abs(int(m.audio[i])) > 64;
        };
        int on = 0;
        for (int k = 0; k < 400 && on < 4; k++) {
            m.pad[0] = m.pad[1] = 0;
            m.pause = false;
            game.build = false;
            before_frame();
            const size_t from = m.audio.size();
            game.frame(0, 0, false);
            after_frame(from);
            const uint8_t s = m.ram[sym::v_gameState & 0x1fff];
            bool shown = false;
            for (int y = 0; y < sms::kHeight; y++) shown |= (m.vdp.rec.line[y].reg[1] & 0x40) != 0;
            on = (s & 0x0f) <= 1 && shown ? on + 1 : 0;
        }
        game.build = !worker;
        m.audio.clear();
        clear_audio();
        if (worker) {
            worker_want = true, pump_worker(), worker->wait(), pump_worker();
            if (worker->busy()) worker->wait(), pump_worker();
        } else {
            before_frame();
            game.frame(0, 0, false);
            after_frame(0);
            m.audio.clear();
            show_built();
        }
        if (heard) {
            std::copy(snd.begin(), snd.end(), m.ram + a0);
            m.psg = psg;
            game.sound_restart();
        }
        last = SDL_GetPerformanceCounter();
    }
    int& pv(int i) {
        if (picture_menu.tab == set.enhanced) {
            int* live[] = {&set.art, &set.widescreen, &set.smooth, &set.fx, &set.hud, &set.shake};
            return *live[i];
        }
        return set.pre[picture_menu.tab & 1][i];
    }
    uint64_t badge_t0 = 0;
    void toggle_art() { art_pending = 1; }
    void apply_art_toggle() {
        set.keep_preset();
        set.use_preset(set.enhanced ^ 1);
        save_settings();
        dissolve_t0 = badge_t0 = now_ms();
    }

    void set_spawn(bool wide) {
        if (engine::patches_chosen()) return;
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(win, &w, &h);
        const float side = (192.0f * aspect(w, h) - 256.0f) / 2;
        engine::hooks::spawn_window = wide ? std::clamp(int(std::lround(side)) + 21, 48, 224) : 0;
        engine::set_patch("spawn", wide || engine::hooks::spawn_busy());
    }

    void picture_options() {
        game.options.widescreen = set.widescreen != 0;
        game.arena.narrow = !set.widescreen;
        game.options.art = chosen_art();
        game.options.hud = set.hud != 0;
        game.options.show_seed = set.show_seed != 0;
        render::g_shake_on = set.shake != 0;
        game.options.death_shake = render::g_shake_on;
        game.options.shadows = set.fx != 0;
        game.view_w = view_width();
    }
    std::string picture_key() const {
        return std::to_string(chosen_art() != nullptr) + std::to_string(set.widescreen) + std::to_string(set.hud) + std::to_string(set.fx) +
               std::to_string(set.food) + std::to_string(set.art) + "|" + set.language;
    }
    std::string look_key() {
        return std::to_string(chosen_art() != nullptr) + std::to_string(set.widescreen) + std::to_string(set.hud) + std::to_string(set.fx) +
               std::to_string(set.art) + std::to_string(set.show_seed) + "," + std::to_string(view_width()) + "|" + set.language;
    }
    std::string built_key;
    void run_frames() {
        const uint64_t now = SDL_GetPerformanceCounter();
        if (const int64_t lc = pace_log ? macdiag::link_count() : -1; lc >= 0) {
            link_vsyncs = link_seen >= 0 ? lc - link_seen : -1, link_seen = lc, link_phase = macdiag::link_phase_ms();
        }
        double dt = double(now - last) / double(SDL_GetPerformanceFrequency());
#ifdef __EMSCRIPTEN__
        {
            static const bool raf_old = getenv("AK_WEB_RAF_DT_OLD") && atoi(getenv("AK_WEB_RAF_DT_OLD")) != 0;
            static double raf_last = 0;
            const double rt = web_raf_ms();
            if (!raf_old && !rec.on && rt > 0 && raf_last > 0 && rt > raf_last && rt - raf_last < 1000) dt = (rt - raf_last) / 1000.0;
            raf_last = rt;
        }
#endif
        if (rec.on) dt = (rec_miss > 0 && rec.frame % rec_miss == rec_miss - 1 ? 2.0 : 1.0) / rec.hz;
        if (rec.on && rec_jolt > 0 && rec.frame > 0 && rec.frame % rec_jolt == rec_jolt - 1) dt = rec_jolt_a / 1000.0;
        if (rec.on && rec_jolt > 0 && rec.frame > 0 && rec.frame % rec_jolt == 0) dt = rec_jolt_b / 1000.0;
        if (rec.on && rec.present_a > 0) {
            rec.present_rng = rec.present_rng * 1664525u + 1013904223u;
            dt = (rec.present_a + (rec.present_b - rec.present_a) * double(rec.present_rng >> 8) / double(1u << 24)) / 1000.0;
        }
        last = now;
        fast_shown = false;
        pk_live = false, loop_r = -1;
        if (!loaded || active_menu() || dialog_open || lobby.open || run_setup.open || reset_fx == 1) {
            acc = 0;
            ref_rem = 0, ref_phase = 0;
            last_ran = 0, last_due = 0, last_dt = dt;
            snd.on_pause();
            if (loaded && game.settle_title_logo()) {
                if (worker) worker_want = true, pump_worker();
                else show_built();
            }
            if (loaded && reset_fx == 0 && look_key() != built_key) {
                built_key = look_key();
                picture_options();
                game.picture_words();
                if (worker) worker_want = true, pump_worker();
                else game.build_picture(), show_built();
            }
            input_held = true, held_block = false;
            clear_taps();
            return;
        }
        pk_live = true;
        if (dt > 0.25) dt = 0.25;
        if (rec.on) rec.sim_s += dt;
        fast = fast_held() && fast_allowed();
        fast_shown = fast;
        static const bool ff_pic_old = (getenv("AK_FF_PICTURE_OLD") && atoi(getenv("AK_FF_PICTURE_OLD")) != 0) ||
                                       (getenv("AK_FF_EVERY_OLD") && atoi(getenv("AK_FF_EVERY_OLD")) != 0);
        const bool ff_every = fast && !ff_pic_old && (!worker || worker->last_ms() < 4.0);
        if (set.vsync && !fast && !hidden && refresh >= 50) watch_presents(dt);
        double slack = 0;
        const double step = frame_step(&slack);
        acc += fast ? dt * ffsound::kSpeed : dt;
        const int lock_n = fast || hidden ? 0 : locked_n();
        const int cap = fast ? 8 : hidden || (low_cap > 0 && low_few) ? 15 : 4;
        int due = 0;
        if (lock_n) {
            const int r = queue_count(count_refreshes(dt), dt);
            loop_r = r;
            slew_count(r);
            ref_phase += r;
            due = ref_phase / lock_n;
            ref_phase %= lock_n;
            acc = 0;
        } else if (set.vsync && !fast && !hidden && refresh >= 50 && !clock_pace) {
            const int r = queue_count(count_refreshes(dt), dt);
            loop_r = r;
            ref_phase = 0, slew = 0;
            acc += double(r) / double(refresh) - dt;
            if (acc < 0) acc = 0;
        } else {
            ref_rem = 0, ref_phase = 0, slew = 0;
        }
        int ran = 0;
        while ((lock_n ? ran < due : acc >= step - slack) && ran < cap) {
            uint8_t p1, p2;
            bool pause;
            read_pads(p1, p2, pause);
            uint8_t ap[4] = {};
            const bool arena_read = game.arena.on();
            if (arena_read) read_arena_pads(ap);
            clear_taps();
            static const bool held_old = getenv("AK_HELD_OLD") && atoi(getenv("AK_HELD_OLD")) != 0;
            if (held_old) {
                if (input_held) {
                    if (p1 || p2 || pause || ap[0] || ap[1] || ap[2] || ap[3]) p1 = p2 = 0, pause = false, std::fill_n(ap, 4, uint8_t(0));
                    else input_held = false;
                }
            } else {
                constexpr uint8_t kButtons = sms::kB1 | sms::kB2;
                if (input_held && !held_block)
                    held_block = true, blk_p1 = p1 & kButtons, blk_p2 = p2 & kButtons, blk_pause = pause,
                    std::transform(ap, ap + 4, blk_ap, [](uint8_t v) { return uint8_t(v & kButtons); });
                if (held_block) {
                    blk_p1 &= p1, blk_p2 &= p2, blk_pause = blk_pause && pause;
                    for (int i = 0; i < 4; i++) blk_ap[i] &= ap[i];
                    p1 &= uint8_t(~blk_p1), p2 &= uint8_t(~blk_p2), pause = pause && !blk_pause;
                    for (int i = 0; i < 4; i++) ap[i] &= uint8_t(~blk_ap[i]);
                    if (!blk_p1 && !blk_p2 && !blk_pause && !blk_ap[0] && !blk_ap[1] && !blk_ap[2] && !blk_ap[3]) held_block = false, input_held = false;
                }
            }
            if (reset_pending) {
                if (input_held && reset_pending++ < 60) break;
                reset_pending = 0;
                game.end_run();
                game.reset();
                clear_audio();
            }
            if (const bool want = active_menu() != nullptr; want != cursor_shown) {
                if (want) SDL_ShowCursor();
                else SDL_HideCursor();
                cursor_shown = want;
            }
            front_step(p1, p2, pause);
            if (game.arena.on()) {
                if (arena_read) std::copy(ap, ap + 4, game.arena_pads);
                else read_arena_pads(game.arena_pads);
                p1 = p2 = 0, pause = false;
            }
            picture_options();
            built_key = look_key();
            game.arena.shake = set.shake != 0;
            game.show_timer = set.timer != 0;
            game.rewind_on = set.rewind != 0;
            game.food = set.food;
            game.set_fm(set.fm != 0);
            set_spawn(game.options.widescreen);
            const bool more = lock_n ? ran + 1 < due : acc - step >= step - slack;
            game.build = !worker && (!more || ran + 1 >= cap || ff_every);
            if (ff_every && worker && worker_want) worker->wait(), pump_worker();
            const uint64_t g0 = SDL_GetPerformanceCounter();
            if (rewind_held() && game.can_rewind() && !active_menu()) game.rewind_step(2);
            else game.frame(p1, p2, pause);
            frame_ms += double(SDL_GetPerformanceCounter() - g0) * 1000.0 / double(SDL_GetPerformanceFrequency());
            if (ff_every && worker) worker_want = true, pump_worker();
            if (!game.build && !worker) skipped_builds++;
            game.build = !worker;
            if (!lock_n) acc -= step;
            ran++;
            rec.game_frames++;
        }
        if (acc >= step) acc = std::fmod(acc, step);
        last_ran = ran, last_dt = dt, last_due = due;
        if (ran && worker) {
            if (!half_now() || (game.m.vdp.rec.frame & 1) == 0) worker_want = true;
            pump_worker();
        } else if (ran) {
            show_built(), start_cover = false;
            pic_span = pic_known ? int32_t(game.cur->number - pic_number) : 0;
            pic_number = game.cur->number, pic_known = true;
        }
        std::vector<int16_t>& s = game.m.audio;
        rec.game_samples += s.size() / 2;
        if (rec.on && !s.empty()) {
            rec.game_pos = std::max(rec.game_pos, size_t(rec.frame > 0 ? rec.frame - 1 : 0) * 800 * 2);
            rec_mix(rec.audio, rec.game_pos, s.data(), s.size()), rec.game_pos += s.size();
        }
        if (!s.empty()) {
            if (fast && ffsound::old()) {
                clear_audio();
            } else {
                if (fast) ffsound::squeeze(s, ffsound::kSpeed);
                SDL_LockAudioStream(audio);
                snd.floor = hidden ? cushion::kHidden : cushion::kNormal;
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
                constexpr float kTooDeep = 1.5f;
                const float slack = 1024;
#else
                constexpr float kTooDeep = 4;
                const float slack = 0;
#endif
                if (SDL_GetAudioStreamQueued(audio) / 4 > snd.target * kTooDeep + slack) SDL_ClearAudioStream(audio), snd.on_clear();
                const int n = int(s.size() / 2);
                const cushion::Cushion::Put p = snd.on_put(SDL_GetAudioStreamQueued(audio) / 4, s.data(), n,
                                                           int(cushion::kRate * step));
                SDL_SetAudioStreamFrequencyRatio(audio, p.ratio);
                if (p.pad) {
                    const std::vector<int16_t> pad(2 * size_t(p.pad), 0);
                    SDL_PutAudioStreamData(audio, pad.data(), p.pad * 4);
                }
                SDL_PutAudioStreamData(audio, s.data(), n * 4);
                SDL_UnlockAudioStream(audio);
            }
            s.clear();
        }
    }

    float view_aspect(int w, int h) const {
        float a = set.widescreen ? aspect(w, h) : 4.0f / 3;
        if (game.arena.on() && set.widescreen) a = std::max(a, kArenaAspect);
        return a;
    }
    int view_width() const {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(win, &w, &h);
        if (w <= 0 || h <= 0) return 256;
        return int(std::clamp(std::round(192.0f * view_aspect(w, h)), 256.0f, float(render::kCanvasW)));
    }

    struct ShotSeq {
        bool on = false, done = false, now = false;
        uint32_t start = 0;
        int count = 0, taken = 0, g0 = -1, g1 = -1, y0 = 0, y1 = 0;
        std::string dir;
        std::vector<std::pair<uint32_t, float>> meta;
        std::vector<std::vector<uint32_t>> rec_pics;
        int rec_w = 0;
    } seq;
    void shot_seq_begin(int h) {
        seq.now = false;
        if (!seq.on || seq.done || !pic_known || pic_number < seq.start || seq.taken >= seq.count) return;
        seq.now = true;
        seq.y0 = 0, seq.y1 = h;
        if (seq.g0 >= 0 && ren.out_h > 0) {
            seq.y0 = std::clamp(ren.out_y + int(std::floor(seq.g0 * ren.out_h / 192.0)), 0, h);
            seq.y1 = std::clamp(ren.out_y + int(std::ceil((seq.g1 + 1) * ren.out_h / 192.0)), seq.y0, h);
        }
        if (!rec.on) dev->set_capture(true, seq.y0, seq.y1);
    }
    void shot_seq_end(uint32_t num, float t) {
        if (!seq.now) return;
        if (!rec.on) dev->set_capture(false, 0, 0);
        else if (std::vector<uint32_t> px; rec.tex && dev->read(rec.tex, px)) {
            const int y0 = std::min(seq.y0, rec.tex->h), y1 = std::clamp(seq.y1, y0, rec.tex->h);
            seq.rec_pics.emplace_back(px.begin() + size_t(y0) * rec.tex->w, px.begin() + size_t(y1) * rec.tex->w);
            seq.rec_w = rec.tex->w;
        }
        seq.meta.push_back({num, t});
        if (++seq.taken < seq.count) return;
        seq.done = true;
        std::vector<std::vector<uint32_t>> pics;
        int cw = 0, ch = 0;
        if (!rec.on) dev->captured(pics, &cw, &ch);
        else pics = std::move(seq.rec_pics), cw = seq.rec_w, ch = seq.y1 - seq.y0;
        std::error_code ec;
        std::filesystem::create_directories(seq.dir, ec);
        int ww = 0, wh = 0;
        SDL_GetWindowSizeInPixels(win, &ww, &wh);
        if (FILE* f = fopen((seq.dir + "/seq.txt").c_str(), "w")) {
            fprintf(f, "window %d %d rows %d %d picture %d %d %d %d view_w %d scene %d %d %d driver %s refresh %.3f art %d shader %s\n", cw,
                    wh, seq.y0, seq.y0 + ch, ren.out_x, ren.out_y, ren.out_w, ren.out_h, view_width(), ren.scene_scale_used,
                    ren.scene_w, ren.scene_h, dev->driver(), double(refresh), chosen_art() ? 16 : 8,
                    set.shader.empty() ? "none" : set.shader.c_str());
            for (size_t i = 0; i < pics.size() && i < seq.meta.size(); i++) fprintf(f, "%zu %u %.4f\n", i, seq.meta[i].first, double(seq.meta[i].second));
            fclose(f);
        }
        for (size_t i = 0; i < pics.size(); i++) {
            if (pics[i].size() != size_t(cw) * size_t(ch)) {
                SDL_Log("AK_SHOT_SEQ: picture %zu skipped (the window's size changed)", i);
                continue;
            }
            for (uint32_t& q : pics[i]) q = (q & 0xff00ff00u) | ((q >> 16) & 0xffu) | ((q & 0xffu) << 16);
            char name[64];
            snprintf(name, sizeof name, "/seq_%05zu.png", i);
            write_png(seq.dir + name, pics[i].data(), cw, ch);
        }
        SDL_Log("AK_SHOT_SEQ: %zu pictures (%dx%d, window rows %d-%d) in %s", pics.size(), cw, ch, seq.y0, seq.y0 + ch - 1, seq.dir.c_str());
    }

    bool pace_new = true;
    void pace_line(int lock_n, float t, bool fresh) {
        pace_new = fresh;
        if (static const bool pace = getenv("AK_PACE_LOG") != nullptr; pace && loaded) {
            if (!pace_log) {
                const std::string path = data_dir + "/pace_log.csv";
                pace_log = fopen(path.c_str(), "w");
                if (pace_log) {
                    SDL_Log("pace log: %s", path.c_str());
                    fprintf(pace_log, "ms,dt_ms,refresh,vsync,lock_n,due,ran,ref_phase,ref_rem,t,smooth,wait_ms,scroll,"
                                      "events_ms,game_ms,worker_ms,draw_ms,own_ms,fif,ahead,clock,play,state,fullscreen,focus,"
                                      "vsyncs,phase_ms,scale,slew,pic_hz,new\n");
                }
            }
            if (pace_log) {
                const double ms = double(SDL_GetPerformanceCounter()) * 1000.0 / double(SDL_GetPerformanceFrequency());
                const int sc = game.m.ram[sym::v_horizontalScroll & 0x1fff] | game.m.ram[(sym::v_horizontalScroll + 1) & 0x1fff] << 8;
                snprintf(pace_row, sizeof pace_row, "%.3f,%.3f,%.2f,%d,%d,%d,%d,%d,%.3f,%.3f,%d,%.2f,%d", ms, last_dt * 1000.0,
                         double(refresh), set.vsync, lock_n, last_due, last_ran, ref_phase, ref_rem, double(t), smooth_on() ? 1 : 0,
                         wait_ms, sc);
            }
        }
    }
    int scene_most() {
        static const bool need_old = getenv("AK_SCENE_NEED_OLD") && atoi(getenv("AK_SCENE_NEED_OLD")) != 0;
        if (need_old || set.integer_scale) return 8;
        if (set.shader != "sharp") return 8;
        const render::ArtPack* na = chosen_art();
        static const bool one_old = getenv("AK_SCENE_ONE_OLD") && atoi(getenv("AK_SCENE_ONE_OLD")) != 0;
        if (!one_old && !na && set.fx == 0 && set.smooth == 0 && !half_now()) return 1;
        return std::max(na ? na->scale() : 1, 2);
    }
    void draw() {
        int w, h;
        SDL_GetWindowSizeInPixels(win, &w, &h);
        if (seq.on) shot_seq_begin(h);
        const bool tick = pic_tick();
        int pk = 1;
        pic_rate(&pk);
        dev->set_keep(pk != 1);
        const uint64_t w0 = SDL_GetPerformanceCounter();
        gfx::Texture* pic = hidden ? nullptr : dev->begin_frame(&w, &h);
        no_picture = pic == nullptr;
        if (rec.on) {
            if (!rec.tex) rec.tex = dev->texture(w, h, gfx::Format::RGBA8, gfx::kTarget | gfx::kSampled);
            pic = rec.tex, w = rec.tex->w, h = rec.tex->h, no_picture = false;
        }
        wait_ms = (SDL_GetPerformanceCounter() - w0) * 1000.0 / double(SDL_GetPerformanceFrequency());
        if (hold_ms > 0 && pic) SDL_DelayPrecise(Uint64(hold_ms * 1e6));
        if (!tick && pk != 1 && pk_kept && pic && w == pk_w && h == pk_h && (rec.on || dev->keeps())) {
            pace_line(fast ? 0 : locked_n(), pk_t, false);
            draw_end(pk_num, pk_t, false);
            return;
        }
        render::View v;
        v.enhanced = true;
        v.aspect = view_aspect(w, h);
        const double step = frame_step();
        const int lock_n = fast ? 0 : locked_n();
        v.t = !(smooth_on() || half_now()) ? 1.0f
              : lock_n     ? std::min(1.0f, float(ref_phase + 1) / float(lock_n))
                           : float(std::clamp(acc / step, 0.0, 1.0));
        static const int t_old = getenv("AK_T_OLD") ? atoi(getenv("AK_T_OLD")) : 0;
        if (t_old == 2 && smooth_on() && worker && pic_known && !fast) {
            const uint32_t behind = game.m.vdp.rec.frame - pic_number;
            if (behind <= 2) {
                const double one = lock_n ? 1.0 / lock_n : std::min(1.0, 1.0 / (std::max(1.0f, refresh) * step));
                v.t = float(std::clamp(double(v.t) - (ahead_now() ? one : 0.0) + double(behind), 0.0, 1.0));
            }
        } else if ((smooth_on() || half_now()) && pic_known && !fast && !t_old) {
            const int32_t behind = int32_t(game.m.vdp.rec.frame - pic_number);
            const double one = lock_n ? 1.0 / lock_n : std::min(1.0, 1.0 / (std::max(1.0f, refresh) * step));
            const double later = worker && ahead_now() ? one : 0.0;
            if (pic_span >= 1 && pic_span <= 8 && behind >= 0 && behind <= 8) {
                double lag = 1.0 - double(v.t) + later - double(behind);
                if (half_now()) lag += 1.0;
                if (slew > 0) lag = std::max(lag, std::min(lag + slew / (std::max(1.0f, refresh) * step), double(pic_span)));
                v.t = float(std::clamp(1.0 - lag / pic_span, 0.0, 1.0 + 0.5 / pic_span));
            } else {
                v.t = 1.0f;
            }
        }
        if (static const bool ff_old = getenv("AK_FF_PICTURE_OLD") && atoi(getenv("AK_FF_PICTURE_OLD")) != 0; fast && !ff_old) v.t = 1.0f;
        v.sub_px = set.smooth != 0;
        pace_line(lock_n, v.t, true);
        v.fx = render::Fx3d(set.fx);
        if (const render::ArtPack* ca = chosen_art()) v.scale = render::scene_scale(h, scale_cap, ca->scale());
        else if (scale_cap8 < 8) v.scale = scale_cap8;
        if (web_res.cap > 0) v.scale = std::min(v.scale > 0 ? v.scale : 8, web_res.cap);
        if (low_cap > 0) v.scale = std::min(v.scale > 0 ? v.scale : 8, low_cap);
        if (const int most = scene_most(); most < 8) v.scale = std::min(v.scale > 0 ? v.scale : 8, most);
        v.strength = 0.5f;
        v.integer_scale = set.integer_scale != 0;
        v.snap = art_pending != 0;
        if (reset_fx == 1) {
            const float t = std::min(1.0f, float(now_ms() - reset_fx_t0) / float(kIrisMs));
            v.iris = 1 - t * t * (3 - 2 * t), v.iris_x = reset_x, v.iris_y = reset_y;
            if (t >= 1) v.iris = 0;
        } else if (reset_fx == 2) {
            const uint64_t dt = now_ms() - reset_fx_t0;
            v.snap_black = reset_black, reset_black = false;
            v.dissolve = dt < kBlackMs ? 0.0f : float(dt - kBlackMs) / float(kTitleInMs);
            if (dt >= kBlackMs + kTitleInMs) reset_fx = 0, v.dissolve = 2;
        } else if (dissolve_t0 && !art_pending) {
            const uint64_t dt = now_ms() - dissolve_t0;
            if (dt < 200) v.dissolve = float(dt) / 200.0f;
            else dissolve_t0 = 0;
        }
        ren.draw(pic, v, frames_drawn++);
        if (start_cover) ren.draw_rect(w, h, 0, 0, float(w), float(h), 0x000000ff);
        if (art_pending) art_pending = 0, apply_art_toggle();
        hud_min = std::max(1.0f, std::floor(float(std::min(w, h)) / 360.0f));
        if (const render::Frame::Hud* hn = loaded && reset_fx != 1 ? hud_now() : nullptr; hn && (set.hud || hn->end_on || hn->count >= 0 || !hn->banner.empty())) draw_hud(ren, w, h, *hn, fast_shown);
        if (const render::Frame::Hud* hn = loaded && reset_fx != 1 ? hud_now() : nullptr) draw_marks(ren, w, h, *hn);
        if (reset_fx == 1 && !quit_iris && now_ms() - reset_fx_t0 >= kIrisMs) reset_to_title(), reset_fx = 2, reset_fx_t0 = now_ms(), reset_black = true;
        const float k0 = std::clamp(std::min(float(h) / 360.0f, h > w ? float(w) / 360.0f : 1e9f), 1.5f, 4.0f);
        const float k = h > w ? std::max(1.0f, std::floor(k0)) : k0;
        if (pack_making) draw_pack_progress(w, h, k);
        else if (shaders_wait()) draw_shaders_progress(w, h, k);
        if (!loaded) {
            const float room = float(w) - 8 * k;
            auto lines = [&](const std::string& t) {
                std::vector<std::string> out;
                std::string cur;
                size_t i = 0;
                while (i <= t.size()) {
                    const size_t j = std::min(t.find(' ', i), t.size());
                    const std::string word = t.substr(i, j - i);
                    const std::string next = cur.empty() ? word : cur + " " + word;
                    if (!cur.empty() && render::Renderer::text_width(next, k) > room) out.push_back(cur), cur = word;
                    else cur = next;
                    i = j + 1;
                }
                out.push_back(cur);
                if (out.size() == 2) {
                    float best = 1e9f;
                    for (size_t p = t.find(' '); p != std::string::npos; p = t.find(' ', p + 1)) {
                        const float m = std::max(render::Renderer::text_width(t.substr(0, p), k), render::Renderer::text_width(t.substr(p + 1), k));
                        if (m <= room && m < best) best = m, out = {t.substr(0, p), t.substr(p + 1)};
                    }
                }
                return out;
            };
            auto put = [&](const std::string& t, float y, uint32_t c) {
                const float tk = render::Renderer::text_width(t, k) <= room ? k : std::max(1.0f, std::floor(room / std::max(1.0f, render::Renderer::text_width(t, 1.0f))));
                ren.draw_text(w, h, {std::round((w - render::Renderer::text_width(t, tk)) / 2), y, tk, c, t});
            };
            const std::vector<std::string> la = lines(tr::ROM_CHOOSE), lb = lines(tr::ROM_WHICH);
            for (size_t i = 0; i < la.size(); i++) put(la[i], h / 2 - 12 * k - float(la.size() - 1 - i) * 11 * k, 0xffffffff);
            for (size_t i = 0; i < lb.size(); i++) put(lb[i], h / 2 + 2 * k + float(i) * 11 * k, 0xa0a8b8ff);
            const float below = float(lb.size() - 1) * 11 * k;
            float mx = 0, my = 0;
            SDL_GetMouseState(&mx, &my);
            int ww = 1, wh = 1;
            SDL_GetWindowSize(win, &ww, &wh);
            mx *= float(w) / float(std::max(1, ww)), my *= float(h) / float(std::max(1, wh));
            const float* rb = rom_btn;
            const bool over = mx >= rb[0] && mx < rb[0] + rb[2] && my >= rb[1] && my < rb[1] + rb[3];
            draw_button(ren, w, h, w / 2.0f, h / 2 + 22 * k + below, k, tr::ROM_OPEN, over, rom_btn);
            if (!own_rom_dir.empty()) {
                const size_t at = own_rom_dir.find("Android/");
                std::string shown = at == std::string::npos ? own_rom_dir : own_rom_dir.substr(at);
                if (!shown.empty() && shown.back() == '/') shown.pop_back();
                std::string t = tr::ROM_FOLDER;
                if (const size_t q = t.find("{path}"); q != std::string::npos) t.replace(q, 6, shown);
                const std::vector<std::string> lc = lines(t);
                for (size_t i = 0; i < lc.size(); i++) put(lc[i], h / 2 + 40 * k + below + float(i) * 11 * k, 0xa0a8b8ff);
            }
        }
        if (front >= 0 && !v.enhanced) {
            const std::string t = "< " + game.options.mode_word[front & 7] + " >";
            const float tw = render::Renderer::text_width(t, k);
            ren.draw_rect(w, h, (w - tw) / 2 - 6 * k, h * 0.84f - 3 * k, tw + 12 * k, 14 * k, 0x000000c0);
            ren.draw_text(w, h, {(w - tw) / 2, h * 0.84f, k, 0xffffffff, t});
        }
        if (lobby.open) {
            lobby.devs = lobby_devices();
            lobby.draw(ren, w, h);
        }
        if (run_setup.open) run_setup.draw(ren, w, h);
        if (relabel) {
            relabel = false;
            build_menu();
            save_settings();
        }
        if (Menu* m = active_menu()) m->draw(ren, w, h);
        else if (badge_t0 && SDL_GetTicks() - badge_t0 < 1500) {
            const float bk = std::clamp(std::min(float(h) / 360.0f, h > w ? float(w) / 360.0f : 1e9f), 1.5f, 4.0f);
            const render::ArtPack* p = chosen_art();
            std::string line = !p ? tr::V_8BIT : p == &art_hd ? tr::V_40_YEAR_2X : tr::V_40_YEAR;
            line += set.widescreen ? std::string(" ★ ") + std::string(tr::WIDESCREEN) : std::string(" ★ 4:3");
            if (set.fx) line += std::string(" ★ ") + std::string(tr::SHADOWS_3D);
            const float age = float(SDL_GetTicks() - badge_t0);
            draw_badge(ren, w, h, std::round(bk), set.enhanced ? tr::V_REMASTERED : tr::V_ORIGINAL, line, age < 1000 ? 1.f : (1500 - age) / 500);
        }
        if (set.show_fps) {
            char b[64];
            snprintf(b, sizeof b, "%.0f", fps);
            const std::string t = tr::fill(tr::N_FPS, {{"n", b}});
            ren.draw_rect(w, h, 4, 4, render::Renderer::text_width(t, k) + 8, 10 * k, 0x00000090);
            ren.draw_text(w, h, {8, 4 + k, k, 0x80ff80ff, t});
        }
        if (SDL_GetTicks() < toast_until) {
            const float tw = render::Renderer::text_width(toast, k);
            ren.draw_rect(w, h, (w - tw) / 2 - 8, h - 24 * k, tw + 16, 12 * k, 0x000000b0);
            ren.draw_text(w, h, {(w - tw) / 2, h - 22 * k, k, 0xffffffff, toast});
        }
        draw_touch(w, h, k);
        ren.finish();
        pk_num = pic_number, pk_t = v.t, pk_w = w, pk_h = h, pk_kept = pk != 1 && pic && pk_live;
        draw_end(pic_number, v.t, true);
    }
    void draw_end(uint32_t num, float t, bool fresh) {
        const bool pic = !no_picture;
        if (rec.on && rec.tex) {
            std::vector<uint32_t> px;
            if (!rec.video) {
                const std::string cmd = "ffmpeg -v error -y -f rawvideo -pix_fmt rgba -s " + std::to_string(rec.tex->w) + "x" +
                                        std::to_string(rec.tex->h) + " -r " + std::to_string(int(rec.hz)) + " -i - -c:v libx264 -pix_fmt yuv420p -crf 18 '" + rec.path + ".mp4'";
                rec.video = popen(cmd.c_str(), "w");
            }
            if (rec.video && dev->read(rec.tex, px)) fwrite(px.data(), 4, px.size(), rec.video);
        }
        dev->end_frame();
        if (seq.on) shot_seq_end(num, t);
        if (!gl && !hidden && pic && !rec.on && dev->acquire_ms() >= 0) wait_ms = dev->acquire_ms();
        if (gl && !hidden) {
            const uint64_t s0 = SDL_GetPerformanceCounter();
            SDL_GL_SwapWindow(win);
#ifdef __EMSCRIPTEN__
            static const bool web_finish = getenv("AK_WEB_FINISH") && atoi(getenv("AK_WEB_FINISH")) != 0;
            if (set.vsync && web_finish) dev->finish();
#else
            if (set.vsync) dev->finish();
#endif
            wait_ms += (SDL_GetPerformanceCounter() - s0) * 1000.0 / double(SDL_GetPerformanceFrequency());
        }
        if (rec.on && rec_jolt > 0) wait_ms = rec.frame % rec_jolt == rec_jolt - 2 ? 0.0 : 800.0 / rec.hz;
        static const double gpu_ns_px = getenv("AK_TEST_GPU_NS_PX") ? atof(getenv("AK_TEST_GPU_NS_PX")) : 0.0;
        static const double gpu_ns_s = getenv("AK_TEST_GPU_NS_PX") && strchr(getenv("AK_TEST_GPU_NS_PX"), ':')
                                           ? atof(strchr(getenv("AK_TEST_GPU_NS_PX"), ':') + 1) : 0.0;
        if (gpu_ns_px > 0 && !hidden && pic && (gpu_ns_s <= 0 || double(SDL_GetTicks()) / 1000.0 < gpu_ns_s)) {
            const uint64_t ns = uint64_t(gpu_ns_px * double(ren.scene_w) * double(ren.scene_h));
            SDL_DelayPrecise(ns), wait_ms += double(ns) / 1e6;
        }
        static const double cap_fps0 = getenv("AK_TEST_FPS_CAP") ? atof(getenv("AK_TEST_FPS_CAP")) : 0.0;
        const double cap_fps = test_unf_cap > 0 ? test_unf_cap : cap_fps0;
        if (cap_fps > 0 && !hidden) {
            static uint64_t next_ns = 0;
            const uint64_t now_ns = SDL_GetTicksNS();
            if (next_ns > now_ns) SDL_DelayPrecise(next_ns - now_ns), wait_ms += double(next_ns - now_ns) / 1e6;
            next_ns = std::max(next_ns, now_ns) + uint64_t(1e9 / cap_fps);
        }
        if (fresh) fps_n++;
        if (fresh && !gpu_marker.empty() && ++gpu_marker_shown >= 180) gpu_marker_done("180 pictures shown");
        if (fresh && pk_live) pk_new5++;
        const double now_s = SDL_GetTicks() / 1000.0;
        if (now_s - fps_t >= 0.5) {
            fps = fps_n / (now_s - fps_t);
            fps_n = 0;
            fps_t = now_s;
        }
    }
};

}

#ifdef __EMSCRIPTEN__
extern "C" EMSCRIPTEN_KEEPALIVE void ak_web_rom(const char* path) {
    std::lock_guard<std::mutex> lk(App::pending_mu);
    App::pending_rom = path;
}
#endif

static bool steam_deck() {
    static const bool on = [] {
        if (const char* e = getenv("AK_DECK"); e && *e) return atoi(e) != 0;
#ifdef __linux__
        for (const char* v : {"SteamDeck", "SteamOS"})
            if (const char* e = getenv(v); e && atoi(e) != 0) return true;
        if (getenv("SteamGamepadUI")) return true;
        if (FILE* f = fopen("/etc/os-release", "r")) {
            char line[256];
            bool steamos = false;
            while (fgets(line, sizeof line, f))
                if (!strncmp(line, "ID=steamos", 10) || !strncmp(line, "ID=\"steamos\"", 12)) steamos = true;
            fclose(f);
            if (steamos) return true;
        }
#endif
        return false;
    }();
    return on;
}

int main(int argc, char** argv) {
#ifdef _WIN32
    if (!(getenv("AK_TIMER_RES_OLD") && atoi(getenv("AK_TIMER_RES_OLD")) != 0)) timeBeginPeriod(1);
    winsched::process();
#endif
    std::string rom_arg;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if ((a == "--rom") && i + 1 < argc) rom_arg = argv[++i];
        else if (a == "--interp") {
        } else if (a[0] != '-') rom_arg = a;
    }
#ifdef __APPLE__
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    const bool front_old = getenv("AK_FRONT_OLD") && atoi(getenv("AK_FRONT_OLD")) != 0;
    const bool in_bundle = argc > 0 && argv[0] && strstr(argv[0], ".app/Contents/MacOS/") != nullptr;
    const bool front_ask = !front_old && !in_bundle;
    if (front_ask) SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "0");
#endif
#ifdef __EMSCRIPTEN__
    SDL_SetHint(SDL_HINT_EMSCRIPTEN_ASYNCIFY, "0");
#endif
#ifdef __ANDROID__
    if (!(getenv("AK_ANDROID_ORIENT_OLD") && atoi(getenv("AK_ANDROID_ORIENT_OLD")) != 0))
        SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
    const bool init_old = getenv("AK_AUDIO_INIT_OLD") && atoi(getenv("AK_AUDIO_INIT_OLD")) != 0;
    if (!SDL_Init(init_old ? SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD : SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        if (!init_old) system_box(tr::GFX_FAILED, {{"why", SDL_GetError()}}, nullptr);
        return 1;
    }
    std::string sdl_off;
    if (!init_old) {
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) sdl_off += std::string("no sound (") + SDL_GetError() + ") ";
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) sdl_off += std::string("no controllers (") + SDL_GetError() + ")";
    }
    keep_awake();
#ifdef __APPLE__
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
    auto app = std::make_unique<App>();
    App& a = *app;
#ifdef __ANDROID__
    a.touch.on = true;
#endif
    if (const char* t = getenv("AK_TOUCH"); t && atoi(t) == 1) a.touch.on = true;
    for (int i = 1; i < argc; i++)
        if (std::string(argv[i]) == "--interp") a.game.use_rec = false;

    const std::string base = SDL_GetBasePath() ? SDL_GetBasePath() : "";
    auto has_portable = [](const std::string& dir) {
        FILE* f = fopen((dir + "portable.txt").c_str(), "r");
        if (f) fclose(f);
        return f != nullptr;
    };
    std::string portable_dir = has_portable(base) ? base : std::string();
    if (portable_dir.empty()) {
        const size_t app = base.rfind(".app/");
        const size_t slash = app == std::string::npos ? std::string::npos : base.rfind('/', app);
        if (slash != std::string::npos && has_portable(base.substr(0, slash + 1))) portable_dir = base.substr(0, slash + 1);
    }
    bool translocated = false;
    std::string beside_app;
#ifdef __APPLE__
    beside_app = translocated_from(base, &translocated);
    if (portable_dir.empty() && !beside_app.empty() && has_portable(beside_app)) portable_dir = beside_app;
#endif
    if (!portable_dir.empty()) {
        const std::string probe = portable_dir + ".alexkidd_write_test";
        FILE* f = fopen(probe.c_str(), "wb");
        const bool ok = f && fputc('1', f) != EOF;
        if (f) fclose(f);
        remove(probe.c_str());
        if (!ok) {
            fprintf(stderr, "portable.txt: %s can't be written, the data folder is the user's own\n", portable_dir.c_str());
            portable_dir.clear();
        }
    }
    if (!portable_dir.empty()) {
        a.data_dir = portable_dir;
        a.portable = true;
    } else {
        char* pref = SDL_GetPrefPath("mr-finster", "alexkidd-recomp");
        a.data_dir = pref ? pref : base;
        SDL_free(pref);
    }
#ifdef __EMSCRIPTEN__
    a.data_dir = "/data/", a.portable = false;
#endif
    {
        std::string log_dir = a.data_dir;
#ifdef __ANDROID__
        if (!getenv("AK_ANDROID_LOG_OLD"))
            if (const char* e = SDL_GetAndroidExternalStoragePath()) log_dir = std::string(e) + "/";
#endif
        static FILE* logf = fopen((log_dir + "alexkidd.log").c_str(), "w");
        static SDL_LogOutputFunction def = SDL_GetDefaultLogOutputFunction();
        if (logf)
            SDL_SetLogOutputFunction(
                [](void*, int cat, SDL_LogPriority pri, const char* msg) {
                    fprintf(logf, "%8.2f  %s\n", double(SDL_GetTicks()) / 1000.0, msg);
                    fflush(logf);
                    if (def) def(nullptr, cat, pri, msg);
                },
                nullptr);
        SDL_Log("Alex Kidd recomp, data folder %s%s", a.data_dir.c_str(), a.portable ? " (portable)" : "");
        SDL_Log("system: %d logical CPUs, %d MB RAM, %s", SDL_GetNumLogicalCPUCores(), SDL_GetSystemRAM(), SDL_GetPlatform());
        if (!sdl_off.empty()) SDL_Log("SDL: %s: the game goes on without", sdl_off.c_str());
    }
    if (translocated && !beside_app.empty())
        SDL_Log("macOS runs the app from a translocated copy (%s); its folder as put there: %s%s", base.c_str(), beside_app.c_str(),
                a.portable && a.data_dir == beside_app ? " (portable.txt there)" : "");
    else if (translocated) {
        SDL_Log("macOS runs the app from a translocated copy (%s) and where it was put can't be found: portable.txt and "
                "roms beside it aren't seen. Move the AlexKidd folder out of Downloads (to Applications or Documents) "
                "with Finder, then open it again", base.c_str());
        a.say("macOS runs this from a temporary copy: move the AlexKidd folder out of Downloads");
        a.toast_until = SDL_GetTicks() + 12000;
    }
    a.settings_path = a.data_dir + "settings.ini";
    a.set.load(a.settings_path);
    if (a.set.low_gpu_cap > 0 && !std::getenv("AK_LOW_KEEP_OLD") && !(getenv("AK_LOW_STEP_OLD") && atoi(getenv("AK_LOW_STEP_OLD")) != 0))
        a.low_cap = a.set.low_gpu_cap, a.low_few = true;
    if (!App::fps_old() && !a.set.vsync) a.set.vsync = 1, a.set.fps = 0;
#ifdef __ANDROID__
    if (!a.set.fullscreen_chosen) a.set.fullscreen = 1;
#endif
    if (!a.set.fullscreen_chosen && steam_deck()) {
        a.set.fullscreen = 1;
        SDL_Log("SteamOS or the Steam Deck: fullscreen by default (AK_DECK=0: not)");
    }
    icons::show_food(a.set.food);
    {
        std::vector<std::pair<std::string, std::string>> locs;
        int n = 0;
        if (SDL_Locale** v = SDL_GetPreferredLocales(&n)) {
            for (int i = 0; i < n; i++)
                if (v[i] && v[i]->language) locs.push_back({v[i]->language, v[i]->country ? v[i]->country : ""});
            SDL_free(v);
        }
        tr::set_system_locales(locs);
        a.apply_language();
    }
    for (int hd = 0; hd < 2; hd++) {
        render::ArtPack& pack = hd ? a.art_hd : a.art;
        const char* name = hd ? "alexkidd16hd.pack" : "alexkidd16.pack";
        for (const std::string& p : {base + name, a.data_dir + name}) {
            if (App::pack_stale(p)) continue;
            std::string e;
            if (pack.load(p, &e)) {
                SDL_Log("16-bit art: %s (%zu tiles, %zu materials, %dx%s)", p.c_str(), pack.tiles(), pack.materials(),
                        pack.scale(), pack.has_remap() ? ", a palette" : "");
                break;
            }
        }
    }

    std::string err;
    const char* want = getenv("AK_GFX");
    int win_w0 = 1280, win_h0 = 720;
    if (const char* e = getenv("AK_WINDOW"); e && sscanf(e, "%dx%d", &win_w0, &win_h0) != 2) win_w0 = 1280, win_h0 = 720;
#ifdef _WIN32
    constexpr bool kWinScale = true;
#else
    constexpr bool kWinScale = false;
#endif
    if (kWinScale && !getenv("AK_WINDOW") && !(getenv("AK_WIN_SCALE_OLD") && atoi(getenv("AK_WIN_SCALE_OLD")) != 0)) {
        const SDL_DisplayID d = SDL_GetPrimaryDisplay();
        const float cs = d ? SDL_GetDisplayContentScale(d) : 0.0f;
        SDL_Rect ub{};
        if (!d || !SDL_GetDisplayUsableBounds(d, &ub)) ub = {};
        const winsize::Size ws = winsize::first_window(1280, 720, cs, ub.w, ub.h);
        win_w0 = ws.w, win_h0 = ws.h;
        SDL_Log("first window %dx%d (the display's scale %.2f, usable area %dx%d)", win_w0, win_h0, double(cs), ub.w, ub.h);
    }
    const std::string gpu_marker = a.data_dir + "gpu-start.crashed";
#ifdef _WIN32
    constexpr bool kMarkerHere = true;
#else
    constexpr bool kMarkerHere = false;
#endif
    const bool use_marker = !want && !(getenv("AK_GPU_MARKER_OLD") && atoi(getenv("AK_GPU_MARKER_OLD")) != 0) &&
                            (kMarkerHere || (getenv("AK_GPU_MARKER") && atoi(getenv("AK_GPU_MARKER")) != 0));
    bool gpu_crashed_before = false;
    if (use_marker) {
        size_t n = 0;
        if (void* d = SDL_LoadFile(gpu_marker.c_str(), &n)) {
            const std::string b(static_cast<const char*>(d), n);
            SDL_free(d);
            if (b == App::kBuildId) {
                gpu_crashed_before = true;
                SDL_Log("graphics: the GPU (SDL_GPU) crashed the game starting before (%s is there): OpenGL; delete it to try the GPU again",
                        gpu_marker.c_str());
            } else {
                SDL_RemovePath(gpu_marker.c_str());
                SDL_Log("graphics: another build's gpu-start.crashed (%s): deleted, the GPU tried again", b.c_str());
            }
        }
    }
#ifdef __EMSCRIPTEN__
    const bool want_gl = true;
#else
#ifdef __ANDROID__
    const bool want_gl = (want && !strcmp(want, "opengl")) || gpu_crashed_before || a.set.gfx_gl != 0;
#else
    const bool want_gl = (want && !strcmp(want, "opengl")) || gpu_crashed_before;
#endif
#endif
    const SDL_WindowFlags dpi = getenv("AK_LOW_DPI") && atoi(getenv("AK_LOW_DPI")) != 0 ? 0 : SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (!want_gl && gfx::have_sdlgpu()) {
        a.win = SDL_CreateWindow(kTitle, win_w0, win_h0, SDL_WINDOW_RESIZABLE | dpi);
        if (a.win) {
            if (use_marker && SDL_SaveFile(gpu_marker.c_str(), App::kBuildId, strlen(App::kBuildId))) a.gpu_marker = gpu_marker;
            a.dev.reset(gfx::make_sdlgpu_device(a.win, want, a.set.vsync != 0, &err));
            if (a.dev && !a.ren.init(a.dev.get(), &err)) {
                a.ren.shutdown();
                a.dev.reset();
            }
            if (!a.dev) {
                a.gpu_marker_done("SDL_GPU refused cleanly");
                SDL_Log("SDL_GPU: %s: OpenGL instead", err.c_str());
                SDL_DestroyWindow(a.win);
                a.win = nullptr;
            }
        }
    }
    if (!a.dev) {
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#endif
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
#ifdef __EMSCRIPTEN__
        if (!(getenv("AK_WEB_CANVAS_OLD") && atoi(getenv("AK_WEB_CANVAS_OLD")) != 0))
            SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0), SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0), SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
        constexpr SDL_WindowFlags kPage = SDL_WINDOW_FILL_DOCUMENT;
#else
        constexpr SDL_WindowFlags kPage = 0;
#endif
        a.win = SDL_CreateWindow(kTitle, win_w0, win_h0, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | dpi | kPage);
        if (!a.win || !(a.gl = SDL_GL_CreateContext(a.win))) {
            system_box(tr::GFX_FAILED, {{"why", SDL_GetError()}}, nullptr);
            return 1;
        }
        SDL_GL_MakeCurrent(a.win, a.gl);
        const char* missing = nullptr;
        if (!gl::load([](const char* n) { return (void*)SDL_GL_GetProcAddress(n); }, &missing) ||
            !(a.dev.reset(gfx::make_gl_device(&err)), a.dev) || !a.ren.init(a.dev.get(), &err)) {
            if (missing) system_box(tr::GFX_NO_GL, {{"what", missing}}, a.win);
            else SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, kTitle, err.c_str(), a.win);
            return 1;
        }
        if (!SDL_GL_SetSwapInterval(a.set.vsync ? 1 : 0) && a.set.vsync) SDL_GL_SetSwapInterval(1);
    }
    SDL_Log("graphics: %s", a.dev->driver());
    if (a.gl) {
        const char* r = reinterpret_cast<const char*>(gl::glGetString(GL_RENDERER));
        const char* v = reinterpret_cast<const char*>(gl::glGetString(GL_VERSION));
        SDL_Log("graphics: %s, %s", r ? r : "?", v ? v : "?");
    }
    {
        const int sv = SDL_GetVersion();
        SDL_Log("SDL %d.%d.%d (%s), video %s", SDL_VERSIONNUM_MAJOR(sv), SDL_VERSIONNUM_MINOR(sv), SDL_VERSIONNUM_MICRO(sv), SDL_GetRevision(),
                SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?");
    }
    if (getenv("AK_PACE_LOG") || getenv("AK_DISPLAY_INFO")) {
        macdiag::display_info(a.win, "at the start");
        if (getenv("AK_PACE_LOG") && !macdiag::link_start(a.win)) SDL_Log("display link: none (not a Mac, or not found)");
    }
#ifdef __EMSCRIPTEN__
    render::Renderer::pass_timer_allowed = true;
#endif
    if (SDL_GetNumLogicalCPUCores() >= 2 && !getenv("AK_ONE_CORE")) {
        a.worker = std::make_unique<game::BuildWorker>();
        SDL_Log("pictures built on a second core");
        if (const char* e = getenv("AK_AHEAD")) a.worker_ahead[0] = a.worker_ahead[1] = atoi(e) != 0, a.ahead_forced = true;
    }
    if (getenv("AK_ACQUIRE_LATE") && atoi(getenv("AK_ACQUIRE_LATE")) != 0) a.dev->set_acquire_late(true);
    if (getenv("AK_PACE_PROBE") && atoi(getenv("AK_PACE_PROBE")) != 0) a.probe_start();
    if (const SDL_DisplayMode* dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(a.win))) {
        if (dm->refresh_rate > 0) a.refresh = dm->refresh_rate;
        SDL_Log("display: %dx%d at %.2f Hz, scale %.2f", dm->w, dm->h, double(dm->refresh_rate), double(dm->pixel_density));
    }
    if (const char* e = getenv("AK_TEST_HZ"); e && atof(e) >= 30) a.refresh = float(atof(e));
#ifdef __APPLE__
    a.fif_auto = !getenv("AK_FRAMES_IN_FLIGHT") && !(getenv("AK_MAC_FIF2_OLD") && atoi(getenv("AK_MAC_FIF2_OLD")) != 0) &&
                 a.dev->frames_in_flight() == 2 && a.refresh >= 90;
#elif defined(_WIN32)
    a.fif_auto = !getenv("AK_FRAMES_IN_FLIGHT") && !(getenv("AK_WIN_FIF2_OLD") && atoi(getenv("AK_WIN_FIF2_OLD")) != 0) &&
                 a.dev->frames_in_flight() == 2 && a.refresh >= 90;
#endif
    {
        int pw = 0, ph = 0, ww = 0, wh = 0;
        SDL_GetWindowSize(a.win, &ww, &wh);
        SDL_GetWindowSizeInPixels(a.win, &pw, &ph);
        SDL_Log("window: %dx%d points, %dx%d pixels (density %.2f)", ww, wh, pw, ph, double(SDL_GetWindowPixelDensity(a.win)));
    }
    if (const char* fs = getenv("AK_FULLSCREEN")) a.set_fullscreen(atoi(fs) != 0);
    else if (a.set.fullscreen) a.set_fullscreen(true);
#ifdef __APPLE__
    if (front_ask) SDL_RaiseWindow(a.win);
    double front_t0 = front_ask ? double(SDL_GetTicks()) / 1000.0 : -1.0, front_next = 0.0;
    int front_asks = 0;
    bool front_said = !front_ask;
#endif
    if (const char* e = getenv("AK_WINDOW")) {
        int ww = 0, wh = 0;
        if (sscanf(e, "%dx%d", &ww, &wh) == 2 && ww > 0 && wh > 0) SDL_SetWindowSize(a.win, ww, wh), SDL_SyncWindow(a.win);
    }

    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "512");
    const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, 48000};
#ifdef __EMSCRIPTEN__
    const bool web_audio_old = getenv("AK_WEB_AUDIO_OLD") && atoi(getenv("AK_WEB_AUDIO_OLD")) != 0;
    if (const int rate = web_audio_old ? 0 : a.web_out.open(); rate > 0) {
        const SDL_AudioSpec out{SDL_AUDIO_F32, 2, rate};
        a.audio = SDL_CreateAudioStream(&spec, &out);
        if (a.audio && !SDL_SetAudioStreamGetCallback(a.audio, App::on_audio_short, &a)) {
            SDL_Log("sound: %s", SDL_GetError());
            SDL_DestroyAudioStream(a.audio), a.audio = nullptr;
        }
        if (a.audio) {
            SDL_SetAudioStreamGain(a.audio, a.set.volume / 100.0f);
            if ((a.sfx_audio = SDL_CreateAudioStream(&spec, &out))) SDL_SetAudioStreamGain(a.sfx_audio, a.set.volume / 100.0f);
            a.web_out_state = 1;
        }
    }
    if (!a.web_out_state) {
#endif
    a.audio_dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    if (a.audio_dev) a.audio = SDL_CreateAudioStream(&spec, &spec);
    if (a.audio && (!SDL_SetAudioStreamGetCallback(a.audio, App::on_audio_short, &a) || !SDL_BindAudioStream(a.audio_dev, a.audio))) {
        SDL_Log("sound: %s", SDL_GetError());
        SDL_DestroyAudioStream(a.audio), a.audio = nullptr;
    }
    if (!a.audio && a.audio_dev) SDL_CloseAudioDevice(a.audio_dev), a.audio_dev = 0;
    if (a.audio) {
        SDL_SetAudioStreamGain(a.audio, a.set.volume / 100.0f);
        SDL_ResumeAudioDevice(a.audio_dev);
        if ((a.sfx_audio = SDL_CreateAudioStream(&spec, &spec))) {
            if (SDL_BindAudioStream(a.audio_dev, a.sfx_audio)) SDL_SetAudioStreamGain(a.sfx_audio, a.set.volume / 100.0f);
            else SDL_Log("menu sounds: %s", SDL_GetError()), SDL_DestroyAudioStream(a.sfx_audio), a.sfx_audio = nullptr;
        }
    }
#ifdef __EMSCRIPTEN__
    }
#endif

    if (const char* r = getenv("AK_RECORD")) a.rec.on = true, a.rec.path = r;
    if (const char* q = getenv("AK_SHOT_SEQ")) {
        unsigned st = 0;
        int n = 0, used = 0;
        if (sscanf(q, "%u:%d%n", &st, &n, &used) >= 2 && n > 0) {
            a.seq.on = true, a.seq.start = st, a.seq.count = n;
            a.seq.dir = q[used] == ':' ? std::string(q + used + 1) : a.data_dir + "shot_seq";
            if (const char* r = getenv("AK_SHOT_SEQ_ROWS")) sscanf(r, "%d:%d", &a.seq.g0, &a.seq.g1);
            if (a.seq.g1 < a.seq.g0) a.seq.g0 = a.seq.g1 = -1;
            SDL_Log("AK_SHOT_SEQ: %d pictures from game frame %u into %s", n, st, a.seq.dir.c_str());
        }
    }
    if (const char* n = getenv("AK_RECORD_FRAMES")) a.rec.frames = atol(n);
    if (const char* n = getenv("AK_REC_HZ"); n && a.rec.on && atof(n) >= 30) a.rec.hz = atof(n), a.refresh = float(a.rec.hz);
    if (const char* e = getenv("AK_REC_LATE"); e && a.rec.on) a.rec_late = atoi(e);
    if (const char* e = getenv("AK_REC_MISS"); e && a.rec.on) a.rec_miss = atoi(e);
    if (const char* e = getenv("AK_REC_JOLT"); e && a.rec.on && sscanf(e, "%d:%lf:%lf", &a.rec_jolt, &a.rec_jolt_a, &a.rec_jolt_b) != 3)
        a.rec_jolt = 0;
    if (const char* e = getenv("AK_REC_PRESENT"); e && a.rec.on) {
        a.rec.present_a = a.rec.present_b = atof(e);
        if (const char* d = strchr(e + 1, '-')) a.rec.present_b = atof(d + 1);
    }
    if (const char* e = getenv("AK_MOVIE"); e && a.rec.on) {
        const std::string v = e;
        const size_t c = v.rfind(':');
        if (c != std::string::npos && game::read_file(v.substr(0, c), a.movie)) a.movie_from = atol(v.c_str() + c + 1);
    }
    if (const char* s = getenv("AK_SCRIPT")) {
        for (const char* q = s; *q;) {
            const char* c = strchr(q, ':');
            const char* e = strchr(q, ',');
            if (!c || (e && c > e)) break;
            std::string name(c + 1, e ? size_t(e - c - 1) : strlen(c + 1));
            int hold = 4;
            if (const size_t st = name.find('*'); st != std::string::npos && st > 0) hold = std::max(0, atoi(name.c_str() + st + 1)), name.resize(st);
            const SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
            if (name.compare(0, 4, "Pad=") == 0 || name.compare(0, 5, "Pad2=") == 0)
                a.rec.acts.push_back({atol(q), name + "*" + std::to_string(hold)});
            else if (name.compare(0, 6, "Click=") == 0 || name.compare(0, 5, "Drop=") == 0 || name.compare(0, 7, "Unplug=") == 0)
                a.rec.acts.push_back({atol(q), name});
            else if (sc != SDL_SCANCODE_UNKNOWN) a.rec.script.push_back({atol(q), int(sc)}), a.rec.hold.push_back(hold);
            else fprintf(stderr, "AK_SCRIPT: no key %s\n", name.c_str());
            q = e ? e + 1 : q + strlen(q);
        }
    }
    a.find_shaders();
    a.apply_shader();
    a.build_menu();

    std::vector<std::string> tries;
    if (!rom_arg.empty()) tries.push_back(rom_arg);
    if (!a.set.rom.empty()) tries.push_back(a.set.rom);
    std::string own_ext;
#ifdef __ANDROID__
    if (const char* e = SDL_GetAndroidExternalStoragePath()) own_ext = std::string(e) + "/";
#endif
    a.own_rom_dir = own_ext;
    for (const std::string& dir : {base + "roms", a.data_dir + "roms", std::string("roms"), beside_app.empty() ? std::string() : beside_app + "roms",
                                   own_ext.empty() ? std::string() : own_ext.substr(0, own_ext.size() - 1), own_ext.empty() ? std::string() : own_ext + "roms"}) {
        if (dir.empty()) continue;
        int n = 0;
        for (const char* pat : {"*.sms", "*.zip"}) {
            char** list = SDL_GlobDirectory(dir.c_str(), pat, SDL_GLOB_CASEINSENSITIVE, &n);
            for (int i = 0; list && i < n; i++) tries.push_back(dir + "/" + list[i]);
            SDL_free(list);
        }
    }
    for (const std::string& p : tries) {
        if (p == rom_arg) {
            a.open_rom(p);
            if (a.loaded) break;
            continue;
        }
        std::vector<uint8_t> rom;
        std::string inner;
        if (game::read_rom(p, rom, &inner) != game::RomRead::ok) continue;
        std::string e;
        a.game.food_dir = a.data_dir;
        if (a.game.load(rom, &e)) {
            menu_sfx::make(a.game.m);
            a.loaded = true;
#ifdef __EMSCRIPTEN__
            web_rom_loaded();
#endif
            a.use_rom_font();
            a.set.rom = a.keep_rom(p, rom, inner);
            if (!inner.empty()) SDL_Log("ROM: %s from %s", inner.c_str(), p.c_str());
            break;
        }
    }
#ifdef __EMSCRIPTEN__
    if (!a.loaded) web_no_rom();
#endif

    a.last = SDL_GetPerformanceCounter();
    while (a.running) {
#ifndef __EMSCRIPTEN__
#ifdef __ANDROID__
        static const bool res_step = getenv("AK_ANDROID_RES_OLD") == nullptr;
#else
        static const bool res_step = getenv("AK_RES_STEP_TEST") != nullptr;
#endif
        if (res_step && a.refresh > 0 && a.refresh < 65) a.web_res_step(App::loop_busy() && a.draw_from > 0 ? a.draw_from : double(SDL_GetTicksNS()) / 1e9);
#endif
#ifdef __EMSCRIPTEN__
        const double web_t_end = double(SDL_GetTicksNS()) / 1e9;
        web_next_frame();
        a.web_sound_step();
        a.web_res_step(web_t_end);
        if (web_touch_clear() && !a.touch.fingers.empty()) {
            for (auto& [f, ks] : a.touch.fingers) for (int k : ks) a.touch_key(k, false);
            a.touch.fingers.clear(), a.touch.any = false;
        }
        if (const float hz = float(web_hz()); hz >= 30 && std::fabs(hz - a.refresh) > 0.5f) {
            a.refresh = hz, a.scale_trial_restart("the screen's rate changed");
            a.pq_reset(), a.pq_runs = 0;
        }
#endif
        a.touch_screen_tick();
        if (!a.rec.script.empty() || !a.rec.acts.empty()) a.rec_script();
        [[maybe_unused]] FramePool pool;
        const uint64_t te = SDL_GetPerformanceCounter();
        SDL_PumpEvents();
        const double pump_ms = (SDL_GetPerformanceCounter() - te) * 1000.0 / double(SDL_GetPerformanceFrequency());
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_EVENT_QUIT: a.running = false; break;
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED:
                a.on_finger(e.tfinger);
                break;
            case SDL_EVENT_KEY_DOWN:
                if (!e.key.repeat && !App::tap_old() && e.key.scancode < SDL_SCANCODE_COUNT) a.key_tap[e.key.scancode] = true, a.any_tap = true;
                if (e.key.which != App::kTouchKeyboard) a.touch_off();
                if (!e.key.repeat) a.last_dev = 0;
                if (!e.key.repeat || a.active_menu()) a.on_key(e.key);
                break;
            case SDL_EVENT_GAMEPAD_ADDED: {
                bool open = false;
                for (SDL_Gamepad* q : a.pads) open |= q && SDL_GetGamepadID(q) == e.gdevice.which;
                if (open) break;
                for (SDL_Gamepad*& p : a.pads)
                    if (!p) {
                        const uint64_t o0 = SDL_GetPerformanceCounter();
                        p = SDL_OpenGamepad(e.gdevice.which);
                        a.pad_press_ms[&p - a.pads] = 0;
                        a.trig_down[&p - a.pads][0] = a.trig_down[&p - a.pads][1] = false;
                        SDL_Log("controller connected: %s (opened in %.0f ms)", p && SDL_GetGamepadName(p) ? SDL_GetGamepadName(p) : "?",
                                (SDL_GetPerformanceCounter() - o0) * 1000.0 / double(SDL_GetPerformanceFrequency()));
                        break;
                    }
                break;
            }
            case SDL_EVENT_GAMEPAD_REMOVED:
                for (SDL_Gamepad*& p : a.pads)
                    if (p && SDL_GetGamepadID(p) == e.gdevice.which) {
                        a.pad_unplugged(int(&p - a.pads), e.gdevice.which);
                        SDL_CloseGamepad(p);
                        p = nullptr, a.pad_press_ms[&p - a.pads] = 0;
                        a.trig_down[&p - a.pads][0] = a.trig_down[&p - a.pads][1] = false;
                        int n = 0;
                        if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) {
                            for (int i = 0; i < n && !p; i++) {
                                if (ids[i] == e.gdevice.which) continue;
                                bool open = false;
                                for (SDL_Gamepad* q : a.pads) open |= q && SDL_GetGamepadID(q) == ids[i];
                                if (!open) p = SDL_OpenGamepad(ids[i]);
                            }
                            SDL_free(ids);
                        }
                    }
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                if (const int d = a.pad_dev(e.gaxis.which); d > 0 && std::abs(int(e.gaxis.value)) > 16000)
                    a.pad_press_ms[d - 1] = std::max<uint64_t>(1, a.now_ms());
                a.on_trigger(e.gaxis);
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                a.touch_off();
                if (const int d = a.pad_dev(e.gbutton.which); d > 0) {
                    a.last_dev = d, a.pad_press_ms[d - 1] = std::max<uint64_t>(1, a.now_ms());
                    if (!App::tap_old() && e.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT) a.btn_tap[d - 1][e.gbutton.button] = true, a.any_tap = true;
                }
                if (!a.loaded && !a.dialog_open && !a.active_menu() && (App::by_label(SDL_GetGamepadFromID(e.gbutton.which), e.gbutton.button) == SDL_GAMEPAD_BUTTON_SOUTH || e.gbutton.button == SDL_GAMEPAD_BUTTON_START)) {
                    a.ask_rom();
                    break;
                }
                a.on_pad_button(e.gbutton);
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (e.button.button == SDL_BUTTON_LEFT && (a.active_menu() == &a.msg_menu || (!a.loaded && !a.dialog_open))) {
                    int ww = 1, wh = 1, pw = 1, ph = 1;
                    SDL_GetWindowSize(a.win, &ww, &wh);
                    SDL_GetWindowSizeInPixels(a.win, &pw, &ph);
                    const float x = e.button.x * float(pw) / float(std::max(1, ww)), y = e.button.y * float(ph) / float(std::max(1, wh));
                    const float* r = a.rom_btn;
                    if (a.active_menu() == &a.msg_menu) {
                        if (a.msg_menu.item_at(x, y) >= 0) a.menu_key(Menu::Select);
                    } else if (!a.active_menu() && x >= r[0] && x < r[0] + r[2] && y >= r[1] && y < r[1] + r[3]) {
                        a.ask_rom();
                    }
                }
                break;
            case SDL_EVENT_DROP_FILE:
                if (e.drop.data && App::is_state_file(e.drop.data) && a.loaded) a.quick_load(e.drop.data);
                else if (e.drop.data) a.open_rom(e.drop.data);
                break;
            case SDL_EVENT_DID_ENTER_FOREGROUND:
                if (!a.loaded && !a.own_rom_dir.empty())
                    for (const std::string& dir : {a.own_rom_dir.substr(0, a.own_rom_dir.size() - 1), a.own_rom_dir + "roms"}) {
                        int n = 0;
                        for (const char* pat : {"*.sms", "*.zip"}) {
                            char** list = SDL_GlobDirectory(dir.c_str(), pat, SDL_GLOB_CASEINSENSITIVE, &n);
                            for (int i = 0; list && i < n && !a.loaded; i++) a.open_rom(dir + "/" + list[i]);
                            SDL_free(list);
                        }
                    }
                break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                a.scale_trial_restart("the window's size changed");
                break;
            case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
            case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
                a.scale_trial_restart(e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ? "fullscreen" : "out of fullscreen");
                if (const int fs = e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ? 1 : 0; a.set.fullscreen != fs && !getenv("AK_FULLSCREEN") && !a.fs_win_on)
                    a.set.fullscreen = fs, a.set.fullscreen_chosen |= steam_deck() ? 0 : 1, a.save_settings();
                if (getenv("AK_PACE_LOG") || getenv("AK_DISPLAY_INFO"))
                    macdiag::display_info(a.win, e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ? "fullscreen" : "out of fullscreen");
                break;
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
            case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
                a.scale_trial_restart(e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED ? "the window moved to another screen" : "the screen's mode changed");
                if (const SDL_DisplayMode* dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(a.win)))
                    if (dm->refresh_rate > 0) a.refresh = dm->refresh_rate;
                if (const char* t = getenv("AK_TEST_HZ"); t && atof(t) >= 30) a.refresh = float(atof(t));
                a.pq_reset(), a.pq_runs = 0;
                break;
            }
        }
        std::string chosen;
        {
            std::lock_guard<std::mutex> lk(a.pending_mu);
            chosen.swap(a.pending_rom);
        }
#ifdef __ANDROID__
        if (chosen.rfind("content://", 0) == 0) {
            size_t n = 0;
            if (void* d = SDL_LoadFile(chosen.c_str(), &n)) {
                const bool zip = n >= 2 && static_cast<const uint8_t*>(d)[0] == 'P' && static_cast<const uint8_t*>(d)[1] == 'K';
                SDL_CreateDirectory((a.data_dir + "roms").c_str());
                const std::string copy = a.data_dir + "roms/picked" + (zip ? ".zip" : ".sms");
                const bool ok = SDL_SaveFile(copy.c_str(), d, n);
                SDL_free(d);
                SDL_Log("ROM: the picked file copied to %s (%zu bytes)%s", copy.c_str(), n, ok ? "" : ": failed");
                chosen = ok ? copy : std::string();
            } else {
                SDL_Log("ROM: the picked file couldn't be read: %s", SDL_GetError());
                a.msgs.push_back(game::rom_read_message(game::RomRead::unreadable, chosen));
                chosen.clear();
            }
        }
#endif
        if (!chosen.empty()) a.open_rom(chosen);
        if (!a.loaded && !a.dialog_open && !a.active_menu()) {
            const bool* k = a.keys();
            if (!k[SDL_SCANCODE_RETURN]) a.msg_keys_held = false;
            else if (k[SDL_SCANCODE_RETURN] && !a.msg_keys_held) a.msg_keys_held = true, a.ask_rom();
        }
        if (a.loaded && a.art.empty() && !a.pack_tried) a.first_pack();
        if (a.pack_want && !a.pack_making) a.pack_want = false, a.start_pack(true);
        a.poll_pack();
        const uint64_t t0 = SDL_GetPerformanceCounter();
        a.shown_new = false;
        const bool was_pending = a.st_pending;
        a.hidden = !a.rec.on && (SDL_GetWindowFlags(a.win) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN));
        if (static const char* th = getenv("AK_TEST_HIDDEN"); th) {
            double ha = 0, hb = 0;
            const double now_s = double(SDL_GetTicks()) / 1000.0;
            if (sscanf(th, "%lf:%lf", &ha, &hb) == 2 && now_s >= ha && now_s < hb) a.hidden = true;
        }
        a.unfocused = !a.rec.on && !(SDL_GetWindowFlags(a.win) & SDL_WINDOW_INPUT_FOCUS);
        if (static const char* tu = getenv("AK_TEST_UNFOCUSED"); tu) {
            double ua = 0, ub = 0, uc = 0;
            const bool tr = strncmp(tu, "tr+", 3) == 0, rc = strncmp(tu, "rc+", 3) == 0;
            const double base = tr ? a.trial_t : rc ? a.recheck_t : 0;
            const double now_s = double(SDL_GetTicks()) / 1000.0;
            a.test_unf_cap = 0;
            if (sscanf(tu + (tr || rc ? 3 : 0), "%lf:%lf:%lf", &ua, &ub, &uc) >= 2 && (!(tr || rc) || base > 0) && now_s >= base + ua &&
                now_s < base + ub)
                a.unfocused = true, a.test_unf_cap = uc;
        }
        if (static const char* ta = getenv("AK_TEST_ART"); ta) {
            static double art_done = 0;
            if (a.up_try_t > 0 && a.up_try_t != art_done && double(SDL_GetTicks()) / 1000.0 >= a.up_try_t + atof(ta))
                art_done = a.up_try_t, a.set.art = a.set.art ? 0 : 1, SDL_Log("test: the art switched to %d", a.set.art);
        }
        if (static const char* ts = getenv("AK_TEST_STALL"); ts) {
            static double st_t = -1, st_ms = 0, st_from = -1;
            static int st_n = -1, st_left = 0;
            static const bool rel = strncmp(ts, "up+", 3) == 0 || strncmp(ts, "rc+", 3) == 0, rc = strncmp(ts, "rc+", 3) == 0;
            if (st_n < 0 && sscanf(ts + (rel ? 3 : 0), "%lf:%lf:%d", &st_t, &st_ms, &st_n) != 3) st_n = 0;
            const double rel_t = rc ? a.recheck_t : a.up_try_t;
            if (rel ? rel_t > 0 && rel_t != st_from : st_from < 0) st_from = rel ? rel_t : 0, st_left = st_n;
            if (st_left > 0 && double(SDL_GetTicks()) / 1000.0 >= st_from + st_t) {
                st_left--;
                SDL_Log("test stall: a loop held %.0f ms", st_ms);
                SDL_Delay(Uint32(st_ms));
            }
        }
        if (a.hidden != a.was_hidden) {
            a.was_hidden = a.hidden;
            SDL_Log(a.hidden ? "window not shown: pictures paused (the game and its sound go on)" : "window shown again: pictures on");
        }
#ifdef __APPLE__
        if (!front_said) {
            const double t = double(SDL_GetTicks()) / 1000.0;
            if (SDL_GetWindowFlags(a.win) & SDL_WINDOW_INPUT_FOCUS) {
                SDL_Log("front: the window in front, %.1f s after it opened (%d more asks)", t - front_t0, front_asks);
                front_said = true;
            } else if (t - front_t0 > 6.0) {
                SDL_Log("front: not in front 6 s after it opened (%d more asks); in front: %s", front_asks, macdiag::front_app());
                front_said = true;
            } else if (!a.hidden && t >= front_next) {
                macdiag::bring_front(a.win);
                SDL_RaiseWindow(a.win);
                front_asks++, front_next = t + 0.5;
            }
        }
#endif
        {
            const bool want = a.loaded && a.ren.art_failed() && a.picked_art() != nullptr;
            if (want && !a.art_gpu_said) a.say(tr::fill(tr::SAY_ART_GPU, {}));
            a.art_gpu_said = want;
        }
        {
            static const bool fb_live_old = getenv("AK_FB_LIVE_OLD") && atoi(getenv("AK_FB_LIVE_OLD")) != 0;
            a.game.m.own_picture = fb_live_old;
        }
        if (!a.pack_making && !a.shaders_wait()) a.run_frames(), a.rumble_step();
        else a.pk_live = false;
#ifdef __EMSCRIPTEN__
        if (static const bool trace = getenv("AK_WEB_TRACE") != nullptr; trace) web_trace(a.last_ran, a.pk_live ? 1 : 0);
#endif
        a.pump_worker();
        const uint64_t tw0 = SDL_GetPerformanceCounter();
        if (a.worker && a.ahead_now() && was_pending && !a.shown_new && a.worker->busy()) {
            a.st_waited++;
            if (a.rec.on ? !a.rec_hold() && (a.worker->wait(), true) : a.worker->wait_for(6.0)) a.pump_worker();
        }
        {
            const std::string key = a.picture_key();
            if (key != a.pic_key) a.pic_key = key, a.worker_sync = 3;
        }
        if (a.worker && (!a.ahead_now() || a.worker_sync > 0)) {
            if (a.worker_sync > 0) a.worker_sync--;
            a.worker->wait(), a.pump_worker();
            if (a.worker->busy()) a.worker->wait(), a.pump_worker();
        }
        const double waited_ms = (SDL_GetPerformanceCounter() - tw0) * 1000.0 / double(SDL_GetPerformanceFrequency());
        {
            const bool play = a.loaded && !a.active_menu() && !a.pack_making;
            if (play && was_pending && !a.shown_new) a.st_late_pic++;
            if (play && a.last_ran == 0) a.st_ran0++;
            if (play && a.last_ran >= 2) a.st_ran2++;
            a.st_frames += std::max(0, a.last_ran);
            a.st_pending = a.worker && a.ahead_now() && a.last_ran > 0 && a.worker->busy();
        }
        const uint64_t t1 = SDL_GetPerformanceCounter();
        a.draw_from = double(SDL_GetTicksNS()) / 1e9;
        a.draw();
        if ((a.rec.on || !a.rec.script.empty() || !a.rec.acts.empty()) && ++a.rec.frame >= a.rec.frames && a.rec.frames > 0) a.running = false;
        if (a.quit_at && a.now_ms() >= a.quit_at) a.running = false;
        if (static const double qa = getenv("AK_QUIT_AFTER") ? atof(getenv("AK_QUIT_AFTER")) : 0.0; qa > 0 && a.running &&
                                                                                               double(SDL_GetTicks()) >= qa * 1000.0) {
            SDL_Log("AK_QUIT_AFTER: %.0f s gone, quitting", qa);
            a.running = false;
        }
        const uint64_t t2 = SDL_GetPerformanceCounter();
        {
            const double f = double(SDL_GetPerformanceFrequency());
            const double game_ms = (t1 - t0) * 1000.0 / f, draw_ms = (t2 - t1) * 1000.0 / f;
            a.web_res.draw += draw_ms / 1000.0;
            static int told = 0;
            const double events_ms = (t0 - te) * 1000.0 / f;
            a.pace_end(events_ms, game_ms, waited_ms, draw_ms);
            {
                static uint64_t last_t2 = 0;
                if (last_t2 && a.loaded && !a.active_menu() && (t2 - last_t2) * 1000.0 / f > 1500.0 / std::max(30.0, double(a.refresh))) a.st_missed++;
#ifdef __EMSCRIPTEN__
                {
                    static double last_raf = 0;
                    const double rt = web_raf_ms(), hz = web_hz() > 0 ? web_hz() : std::max(30.0, double(a.refresh));
                    if (last_raf > 0 && rt > last_raf && a.loaded && !a.active_menu() && !a.hidden && rt - last_raf < 100 &&
                        rt - last_raf > 1500.0 / hz) a.st_raf_missed++;
                    last_raf = rt;
                }
#endif
                if (last_t2 && a.loaded && !a.active_menu() && !a.hidden && !a.pack_making && a.set.vsync && a.refresh >= 50 &&
                    !a.clock_pace && (t2 - last_t2) * 1.0 / f < 0.1) {
                    const double dt = (t2 - last_t2) * 1.0 / f, hz = double(a.refresh);
                    const bool skip = dt * 1000.0 > 1500.0 / hz, lt = events_ms + game_ms + draw_ms > 1000.0 / hz + 2;
                    if (double(SDL_GetTicks()) / 1000.0 >= a.st_hold_until) a.st_span += dt, a.st_pics++;
                    if (a.worker && !a.ahead_now()) a.wa_meter.add(dt, skip, lt, a.wait_ms);
                    if (a.ahead_trial) {
                        a.ahead_trial_t += dt;
                        if (a.ahead_trial_t > 1.0) a.ahead_meter.add(dt, skip, lt, a.wait_ms);
                        if (!a.ahead_now()) a.ahead_trial = false;
                        else if (a.ahead_meter.span >= 4.0) {
                            const App::MissMeter &b = a.ahead_before, &m = a.ahead_meter;
                            a.ahead_trial = false;
                            if (m.repeated(hz) >= 3 && m.rate(hz) > b.rate(hz) * 1.5 + 0.01) {
                                a.worker_ahead[0] = a.worker_ahead[1] = false, a.ahead_vetoed = true;
                                SDL_Log("pictures waited for again: a frame ahead showed more refreshes with no new picture (%d of "
                                        "%ld, against %d of %ld waited for); not a frame ahead again this session",
                                        m.repeated(hz), m.refs(hz), b.repeated(hz), b.refs(hz));
                            } else {
                                SDL_Log("a frame ahead kept: refreshes with no new picture %d of %ld (waited for: %d of %ld)",
                                        m.repeated(hz), m.refs(hz), b.repeated(hz), b.refs(hz));
                            }
                        }
                    }
                    const uint8_t gs = a.game.m.ram[sym::v_gameState & 0x1fff] & 0x0f, lv = a.game.m.ram[sym::v_level & 0x1fff];
                    a.probe_loop(dt, gs <= 1 ? "on the title" : a.no_picture ? "no picture" : nullptr, skip, lt, a.wait_ms,
                                 gs == 2 ? 1000 + lv : lv);
                } else if (last_t2 && a.probe_i >= 0) {
                    const double dt = (t2 - last_t2) * 1.0 / f;
                    a.probe_loop(dt, !a.loaded ? "no game" : a.active_menu() ? "a menu open" : a.hidden ? "window not shown"
                                     : a.pack_making ? "making the art" : !a.set.vsync || a.refresh < 50 || a.clock_pace ? "not paced by the screen"
                                     : "a stall over 0.1 s", false, false, 0);
                }
                last_t2 = t2;
            }
            if (a.worker && a.loaded && !a.ahead_now() && !a.active_menu() && !a.ahead_forced && !a.ahead_vetoed) {
                a.wa_frames++;
                if (events_ms + game_ms + draw_ms > 1000.0 / std::max(30.0, double(a.refresh)) + 2) a.wa_late++;
                if (!a.wa_since) a.wa_since = t2;
                if ((t2 - a.wa_since) * 1.0 / f >= 2.0) {
                    if (a.wa_late * 10 > a.wa_frames) {
                        a.worker_ahead[a.chosen_art() ? 1 : 0] = true;
                        if (a.wb_dropped) a.wb_secs = std::min(a.wb_secs * 2, 160), a.wb_dropped = false;
                        SDL_Log("%s pictures built a frame ahead (late waiting for them: %d frames of %d)",
                                a.chosen_art() ? "16-bit" : "original", a.wa_late, a.wa_frames);
                        static const bool trial_old = getenv("AK_AHEAD_TRIAL_OLD") && atoi(getenv("AK_AHEAD_TRIAL_OLD")) != 0;
                        if (!trial_old && a.wa_meter.span >= 1.0)
                            a.ahead_trial = true, a.ahead_before = a.wa_meter, a.ahead_meter = {}, a.ahead_trial_t = 0;
                    }
                    a.wa_frames = a.wa_late = 0, a.wa_since = t2, a.wa_meter = {};
                }
            } else
                a.wa_frames = a.wa_late = 0, a.wa_since = 0, a.wa_meter = {};
            if (a.worker && a.loaded && a.ahead_now() && !a.active_menu() && !a.ahead_forced) {
                const double est = events_ms + std::max(0.0, game_ms - waited_ms) + (a.last_ran > 0 ? a.worker->last_ms() : 0.0) +
                                   std::max(0.0, draw_ms - a.wait_ms);
                a.wb_frames++;
                if (est > 1000.0 / std::max(30.0, double(a.refresh)) - 1) a.wb_late++;
                if (!a.wb_since) a.wb_since = t2;
                if ((t2 - a.wb_since) * 1.0 / f >= double(a.wb_secs)) {
                    if (a.wb_late * 50 < a.wb_frames) {
                        a.worker_ahead[a.chosen_art() ? 1 : 0] = false, a.wb_dropped = true;
                        SDL_Log("%s pictures waited for again (would have been late: %d frames of %d)", a.chosen_art() ? "16-bit" : "original",
                                a.wb_late, a.wb_frames);
                    }
                    a.wb_frames = a.wb_late = 0, a.wb_since = t2;
                }
            } else
                a.wb_frames = a.wb_late = 0, a.wb_since = 0;
            {
                static double sum_g = 0, sum_d = 0, max_g = 0, max_d = 0, sum_w = 0;
                static int nf = 0, over = 0;
                static uint64_t since = t2;
                {
                    static uint64_t p_last = 0;
                    static double p_prev = 0;
                    const double loop_s = p_last ? (t2 - p_last) * 1.0 / f : 0.0;
                    p_last = t2;
                    static const bool long_old = getenv("AK_STEP_LONG_OLD") && atoi(getenv("AK_STEP_LONG_OLD")) != 0;
                    static const bool speed16_old_l = getenv("AK_16BIT_SPEED_OLD") && atoi(getenv("AK_16BIT_SPEED_OLD")) != 0;
                    const bool long_ok = !long_old && !(speed16_old_l && a.chosen_art()) && loop_s < 2.0 && p_prev >= 0.25 &&
                                         p_prev >= 0.5 * loop_s;
                    p_prev = loop_s;
                    if (a.hidden || a.unfocused) a.p_unshown = true;
                    if (a.loaded && !a.active_menu() && !a.dialog_open && !a.lobby.open && !a.run_setup.open && !a.reset_fx &&
                        !a.reset_pending && !a.quit_at && !a.pack_making && !a.fast && !a.hidden && loop_s > 0 &&
                        (loop_s < 0.5 || long_ok)) {
                        a.p_span += loop_s, a.p_n++, a.p_frames += std::max(0, a.last_ran), a.p_capped += a.last_ran >= 4;
                        a.p_over += events_ms + game_ms + draw_ms > 1000.0 / std::max(30.0, double(a.refresh)) + 2;
                        a.p_missed += loop_s * 1000.0 > 1500.0 / std::max(30.0, double(a.refresh));
                    }
                }
                sum_g += game_ms, sum_d += draw_ms, sum_w += a.wait_ms, nf++;
                max_g = std::max(max_g, game_ms), max_d = std::max(max_d, draw_ms);
                if (events_ms + game_ms + draw_ms > 1000.0 / std::max(30.0, double(a.refresh)) + 2) over++;
                if ((t2 - since) * 1.0 / f >= 5.0) {
                    int ww = 0, wh = 0;
                    SDL_GetWindowSizeInPixels(a.win, &ww, &wh);
                    const render::ArtPack* art = a.chosen_art();
                    double w_avg = 0, w_max = 0;
                    const int wn = a.worker ? a.worker->took(&w_avg, &w_max) : 0;
                    int thermal = -1, low_power = -1;
                    mac_power(&thermal, &low_power);
                    const int snd_out = a.audio_short.exchange(0);
                    gfx::Device::GpuTime gt = a.dev ? a.dev->take_gpu_time() : gfx::Device::GpuTime{};
                    char gpu_s[160];
                    a.gpu_ms_mid = a.gpu_ms_95 = -1;
                    if (!gt.ms.empty()) {
                        std::sort(gt.ms.begin(), gt.ms.end());
                        const size_t n = gt.ms.size();
                        a.gpu_ms_mid = gt.ms[n / 2], a.gpu_ms_95 = gt.ms[std::min(n - 1, n * 19 / 20)];
                        snprintf(gpu_s, sizeof gpu_s, "; GPU %.1f ms a picture, 19 in 20 under %.1f, the longest %.1f (%s, %d measured)",
                                 a.gpu_ms_mid, a.gpu_ms_95, double(gt.ms.back()), gt.kind, int(n));
                    } else {
                        snprintf(gpu_s, sizeof gpu_s, "; GPU's time %s", gt.kind[0] ? "not back yet" : "not measured here");
                    }
                    SDL_Log("5 s: %d frames shown (%d late), game %.1f ms avg %.1f max (in its frames %.1f a shown frame, %d run "
                            "without a picture), drawing %.1f avg %.1f max (picture wait %.1f avg), sound ran out %d times, art %s, "
                            "window %dx%d, vsync %d, FM %d, scale cap %d, shader %s, shadows %s, second core %s (%d pictures built, %.1f ms avg %.1f max); "
                            "stutters: %d refreshes skipped, %d refreshes with no new picture (%d pictures for %ld refreshes), "
                            "%d ran no frame, %d ran 2+, %d pictures late (%d waited for); "
                            "scene %dx (%dx%d), window's picture %dx%d; paced by %s; frame rate %s, %d new pictures; %d game frames run, %s%s%s; "
                            "play %.1f s: %d pictures (%.1f a second, %d late, %d of 4 frames), the game at %.0f%% of its speed%s%s",
                            nf, over, sum_g / nf, max_g, a.frame_ms / nf, a.skipped_builds, sum_d / nf, max_d, sum_w / nf,
                            snd_out, art ? (art->scale() > 1 ? "16-bit 2x" : "16-bit") : "original", ww, wh,
                            int(a.set.vsync), int(a.set.fm), art ? a.scale_cap : a.scale_cap8, a.set.shader.empty() ? "none" : a.set.shader.c_str(),
                            a.set.fx ? "on" : "off",
                            !a.worker ? "off" : a.ahead_now() ? "a frame ahead" : "waited for", wn, w_avg, w_max,
                            a.st_missed, a.st_repeated(), a.st_pics, std::lround(a.st_span * double(a.refresh)), a.st_ran0, a.st_ran2, a.st_late_pic, a.st_waited, a.ren.scene_scale_used, a.ren.scene_w,
                            a.ren.scene_h, a.ren.out_w, a.ren.out_h,
                            !a.set.vsync || a.refresh < 50 ? "the clock (vsync off)" : a.clock_pace ? "the clock (presents not held to the screen)" : "the screen's refreshes",
                            a.fps_words().c_str(), a.pk_new5, a.st_frames, a.hidden ? "window not shown" : (SDL_GetWindowFlags(a.win) & SDL_WINDOW_INPUT_FOCUS) ? "in front" : "not in front",
                            thermal < 0 ? "" : thermal == 0 ? ", thermal nominal" : thermal == 1 ? ", thermal fair" : thermal == 2 ? ", thermal serious" : ", thermal critical",
                            low_power < 0 ? "" : low_power ? ", Low Power Mode on" : ", Low Power Mode off",
                            a.p_span, a.p_n, a.p_span > 0 ? a.p_n / a.p_span : 0.0, a.p_over, a.p_capped,
                            a.p_span > 0 ? 100.0 * a.p_frames / (game::kFrameRate * a.p_span) : 0.0, cpu_clock_words().c_str(), gpu_s);
                    a.probe_five();
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
#ifdef __EMSCRIPTEN__
                    SDL_Log("the browser's refreshes: %d missed (its own frame times; the stutters' \"skipped\" also counts the loop's own jitter)", a.st_raf_missed);
#endif
                    if (a.audio) SDL_Log("sound: %d ms queued (the cushion's target %d ms)", SDL_GetAudioStreamQueued(a.audio) / 4 * 1000 / cushion::kRate,
                                         int(a.snd.target * 1000 / cushion::kRate));
#ifdef __EMSCRIPTEN__
                    if (a.web_out.running())
                        SDL_Log("sound's own thread: %.1f ms kept ahead of the worklet, found empty %d times, the browser's own delay %.0f ms%s",
                                a.web_out.target * 1000.0 / a.web_out.rate, a.web_out.dry.exchange(0), websound::page_delay_ms(),
                                websound::page_running() ? "" : " (the page's sound not started: no touch or key yet)");
#endif
#endif
                    if (const double hz = macdiag::link_actual_hz(); hz > 0)
                        SDL_Log("display link: the screen measured at %.3f Hz (nominal %.3f, SDL says %.2f)", hz, macdiag::link_nominal_hz(),
                                double(a.refresh));
                    static const bool scale_trial_old = getenv("AK_SCALE_TRIAL_OLD") && atoi(getenv("AK_SCALE_TRIAL_OLD")) != 0;
                    const long st_refs = std::lround(a.st_span * double(a.refresh));
                    const double rep_rate = st_refs > 0 ? double(a.st_repeated()) / double(st_refs) : 0.0;
                    static const bool play_old = getenv("AK_STEP_PLAY_OLD") && atoi(getenv("AK_STEP_PLAY_OLD")) != 0;
                    static const bool resize_settle_old = getenv("AK_RESIZE_SETTLE_OLD") && atoi(getenv("AK_RESIZE_SETTLE_OLD")) != 0;
                    if (!resize_settle_old && double(SDL_GetTicks()) / 1000.0 - a.restart_t < 1.0) a.play_settle = std::max(a.play_settle, 2);
                    const bool settled = play_old || a.play_settle == 0;
                    const int sn = play_old ? nf : a.p_n, sover = play_old ? over : a.p_over;
                    const double late_rate = sn > 0 ? double(sover) / double(sn) : 0.0;
                    const double secs = (t2 - since) * 1.0 / f;
                    const double pps = play_old ? double(nf) / secs : a.p_span > 0 ? a.p_n / a.p_span : 0.0;
                    static const bool fif_old = getenv("AK_FIF_TRIAL_OLD") && atoi(getenv("AK_FIF_TRIAL_OLD")) != 0;
                    static const bool up_fif_old = getenv("AK_UP_FIF_OLD") && atoi(getenv("AK_UP_FIF_OLD")) != 0;
                    bool fif_busy = false;
                    if (a.fif_auto && !fif_old && !a.fif_done && !a.scale_trial && a.probe_i < 0 && a.loaded && !a.active_menu() &&
                        a.st_pics >= int(a.refresh) && (up_fif_old || (!a.speed_steps[0].up_try && !a.speed_steps[1].up_try))) {
                        if (!a.fif_trial) {
                            a.fif_runs = rep_rate >= 0.02 ? a.fif_runs + 1 : 0;
                            if (a.fif_runs == 1) a.fif_before = rep_rate;
                            static const bool fif_fail_old = getenv("AK_FIF_FAIL_OLD") && atoi(getenv("AK_FIF_FAIL_OLD")) != 0;
                            if (a.fif_runs >= 2 && a.dev->set_frames_in_flight(3)) {
                                a.fif_before = 0.5 * (a.fif_before + rep_rate), a.fif_trial = true, fif_busy = true, a.fif_runs = 0;
                                a.st_hold_until = double(SDL_GetTicks()) / 1000.0 + 1.0;
                                SDL_Log("frames in flight 3 tried (at 2: %.1f%% of refreshes with no new picture, two 5 s running)",
                                        100 * a.fif_before);
                            } else if (a.fif_runs >= 2 && !fif_fail_old) {
                                a.fif_done = true, a.fif_runs = 0;
                                SDL_Log("frames in flight 3 not to be had here; 2 kept");
                            }
                        } else {
                            a.fif_trial = false, a.fif_done = true, fif_busy = true;
                            if (rep_rate <= a.fif_before * 0.67) {
                                SDL_Log("frames in flight 3 kept: %.1f%% with no new picture against %.1f%% at 2", 100 * rep_rate,
                                        100 * a.fif_before);
                            } else {
                                a.dev->set_frames_in_flight(2);
                                a.st_hold_until = double(SDL_GetTicks()) / 1000.0 + 1.0;
                                SDL_Log("frames in flight back to 2: 3 showed %.1f%% with no new picture against %.1f%% at 2",
                                        100 * rep_rate, 100 * a.fif_before);
                            }
                        }
                    }
                    int& trial_cap = a.scale_trial8 ? a.scale_cap8 : a.scale_cap;
                    bool& trial_off = a.scale_trial8 ? a.scale_steps_off8 : a.scale_steps_off;
                    const char* trial_art = a.scale_trial8 ? "original" : "16-bit";
                    static const bool trial_art_old = getenv("AK_TRIAL_ART_OLD") && atoi(getenv("AK_TRIAL_ART_OLD")) != 0;
                    static const bool trial_clock_old = getenv("AK_TRIAL_CLOCK_OLD") && atoi(getenv("AK_TRIAL_CLOCK_OLD")) != 0;
                    const bool st_counts = a.set.vsync && a.refresh >= 50 && !a.clock_pace;
                    const bool st_full = a.st_pics >= int(a.refresh);
                    static const bool few_old = getenv("AK_TRIAL_FEW_OLD") && atoi(getenv("AK_TRIAL_FEW_OLD")) != 0;
                    const bool on_play = settled && a.p_span >= 1.0;
                    const bool judge = trial_clock_old ? st_full
                                       : few_old   ? (st_counts ? st_full : on_play)
                                                   : (st_counts && st_full) || on_play;
                    const double speed = a.p_span > 0 ? a.p_frames / (game::kFrameRate * a.p_span) : 1.0;
                    const double x4 = a.p_n > 0 ? double(a.p_capped) / a.p_n : 0.0;
                    static const bool focus_old = getenv("AK_STEP_FOCUS_OLD") && atoi(getenv("AK_STEP_FOCUS_OLD")) != 0;
                    static const bool recheck_old = getenv("AK_TRIAL_RECHECK_OLD") && atoi(getenv("AK_TRIAL_RECHECK_OLD")) != 0;
                    static const bool speed16_old = getenv("AK_16BIT_SPEED_OLD") && atoi(getenv("AK_16BIT_SPEED_OLD")) != 0;
                    static const bool settle_old = getenv("AK_SCALE_SETTLE_OLD") && atoi(getenv("AK_SCALE_SETTLE_OLD")) != 0;
                    auto scale_changed = [&]() {
                        if (!settle_old) a.play_settle = std::max(a.play_settle, 2);
                    };
                    static const bool trial_focus_old = getenv("AK_TRIAL_FOCUS_OLD") && atoi(getenv("AK_TRIAL_FOCUS_OLD")) != 0;
                    static const bool recheck_speed_old = getenv("AK_RECHECK_SPEED_OLD") && atoi(getenv("AK_RECHECK_SPEED_OLD")) != 0;
                    static const bool rsettle_old = getenv("AK_RECHECK_SETTLE_OLD") && atoi(getenv("AK_RECHECK_SETTLE_OLD")) != 0;
                    const bool play_judged = a.loaded && !a.active_menu() && !a.hidden && a.play_settle == 0 && a.p_span >= 2.5 &&
                                             (focus_old || !a.p_unshown);
                    const bool slow = speed < 0.85 && a.p_capped * 2 > a.p_n, whole = speed >= 0.95 && a.p_capped * 20 <= a.p_n;
                    char why[160];
                    if (!a.loaded) snprintf(why, sizeof why, "not judged: no game");
                    else if (a.active_menu()) snprintf(why, sizeof why, "not judged: a menu open");
                    else if (a.hidden) snprintf(why, sizeof why, "not judged: the window not shown");
                    else if (a.p_unshown && !focus_old) snprintf(why, sizeof why, "not judged: the window not in front or not shown for part of it");
                    else if (a.play_settle > 0) snprintf(why, sizeof why, "not judged: settling after a change of scale, a load or a resize");
                    else if (a.p_span < 2.5)
                        snprintf(why, sizeof why, "not judged: only %.1f s of play counted%s", a.p_span,
                                 a.dialog_open || a.lobby.open || a.run_setup.open ? " (a file dialog, the lobby or a run's setup open)" : "");
                    else snprintf(why, sizeof why, "judged");
                    const bool why_judged = play_judged;
                    int trial_judged = -1;
                    int recheck_kept = -1;
                    const bool tjudged = a.loaded && !a.active_menu() && settled && judge &&
                                         (trial_focus_old || ((focus_old || !a.p_unshown) && !a.hidden));
                    if (a.scale_trial && !a.scale_recheck && (trial_art_old || (art == nullptr) == a.scale_trial8)) trial_judged = tjudged;
                    if (a.scale_trial && a.loaded && !trial_art_old && (art == nullptr) != a.scale_trial8) {
                        a.scale_trial = false, trial_cap = a.scale_trial_prev;
                        if (a.scale_recheck)
                            a.scale_recheck = false,
                            SDL_Log("%s picture stays at %dx at most: the art switched while the scale before was re-checked", trial_art, trial_cap);
                        else
                            SDL_Log("%s picture back to %dx at most: the art switched while the smaller scene was tried", trial_art, trial_cap);
                        scale_changed();
                    } else if (a.scale_trial && a.scale_recheck) {
                        App::SpeedSteps& rs = a.speed_steps[a.scale_trial8 ? 0 : 1];
                        const bool rjudged = a.loaded && !a.active_menu() && !a.hidden && settled && a.p_span >= (rsettle_old ? 1.0 : 2.5) &&
                                             !a.p_unshown && (art == nullptr) == a.scale_trial8;
                        trial_judged = rjudged ? 2 : 0;
                        static const bool rmemory_old = getenv("AK_RECHECK_MEMORY_OLD") && atoi(getenv("AK_RECHECK_MEMORY_OLD")) != 0;
                        const double now_s = double(SDL_GetTicks()) / 1000.0;
                        const bool recurring = !rmemory_old && rjudged && speed >= 0.95 && now_s - rs.put_back_t[1] < 300.0;
                        static const bool rtimeout_old = getenv("AK_RECHECK_TIMEOUT_OLD") && atoi(getenv("AK_RECHECK_TIMEOUT_OLD")) != 0;
                        if (rjudged && speed >= 0.95 && !recurring) {
                            a.scale_trial = a.scale_recheck = false;
                            rs.up_to = 0, rs.healthy = 0, rs.hist = 0, rs.n = 0;
                            rs.put_back_t[1] = rs.put_back_t[0], rs.put_back_t[0] = now_s;
                            SDL_Log("%s picture back to %dx at most: at %dx again the game at %.0f%% of its speed (%.1f pictures a "
                                    "second), so the scene's size wasn't what slowed it (load from outside the game, most likely); "
                                    "steps down still allowed", trial_art, trial_cap, trial_cap, 100 * speed, pps);
                        } else if (rjudged && !recurring && !slow && ++a.scale_recheck_short < 2) {
                            SDL_Log("%s picture: at %dx again the game at %.0f%% of its speed, not slow; one more stretch there",
                                    trial_art, trial_cap, 100 * speed);
                        } else if (rjudged || ++a.scale_recheck_n >= 6) {
                            a.scale_trial = a.scale_recheck = false;
                            if (recurring) recheck_kept = a.scale_trial8 ? 0 : 1;
                            trial_cap = a.scale_recheck_small, rs.healthy = 0, rs.up_quick = !a.scale_trial_full;
                            rs.up_quick_why = "it was short of its speed at 3x too";
                            if (recurring) rs.up_quick = true, rs.up_quick_why = "the scale before put back twice in 5 minutes";
                            else if (!rjudged && !rtimeout_old) rs.up_quick = true, rs.up_quick_why = "the scale before not judged";
                            scale_changed();
                            if (recurring)
                                SDL_Log("%s picture kept at %dx at most: at %dx again the game at %.0f%% of its speed, but put back "
                                        "there twice in 5 minutes already (a load that comes and goes); %dx tried again after a "
                                        "stretch with the game whole", trial_art, trial_cap, a.scale_trial_prev, 100 * speed,
                                        a.scale_trial_prev);
                            else if (rjudged)
                                SDL_Log("%s picture kept at %dx at most: at %dx again the game at %.0f%% of its speed (%.1f pictures "
                                        "a second, %d of %d loops running 4 frames)", trial_art, trial_cap, a.scale_trial_prev,
                                        100 * speed, pps, a.p_capped, a.p_n);
                            else
                                SDL_Log("%s picture kept at %dx at most: the scale before not judged in 6 stretches%s", trial_art,
                                        trial_cap, rs.up_quick ? "; tried again after a stretch with the game whole" : "");
                        }
                    } else if (a.scale_trial && tjudged) {
                        a.scale_trial = false;
                        static const bool pps_old = getenv("AK_TRIAL_PPS_OLD") && atoi(getenv("AK_TRIAL_PPS_OLD")) != 0;
                        static const bool tspeed_old = getenv("AK_TRIAL_SPEED_OLD") && atoi(getenv("AK_TRIAL_SPEED_OLD")) != 0;
                        const bool rep_ok = trial_clock_old || (few_old ? st_counts : st_counts && st_full);
                        const bool better = (rep_ok && a.scale_trial_rep >= 0.005 && rep_rate <= a.scale_trial_rep * 0.67) ||
                                            (a.scale_trial_late >= 0.05 && late_rate <= a.scale_trial_late * 0.67) ||
                                            (!pps_old && a.scale_trial_pps > 0 && pps >= a.scale_trial_pps * 1.33) ||
                                            (!tspeed_old && a.p_span > 0 && a.scale_trial_speed < 0.95 && speed >= 0.95) ||
                                            (!tspeed_old && a.p_n > 0 && a.scale_trial_x4 >= 0.05 && x4 <= a.scale_trial_x4 * 0.67);
                        if (!better) {
                            trial_cap = a.scale_trial_prev, trial_off = true;
                            scale_changed();
                            SDL_Log("%s picture back to %dx at most: smaller didn't help (no new picture %.1f%% -> %.1f%%, late "
                                    "%.1f%% -> %.1f%%, pictures a second %.1f -> %.1f, the game %.0f%% -> %.0f%%); no more steps down "
                                    "this session", trial_art, trial_cap, 100 * a.scale_trial_rep, 100 * rep_rate, 100 * a.scale_trial_late,
                                    100 * late_rate, a.scale_trial_pps, pps, 100 * a.scale_trial_speed, 100 * speed);
                        } else if (!recheck_old && (recheck_speed_old || !(speed16_old && !a.scale_trial8))) {
                            a.scale_trial = a.scale_recheck = true, a.scale_recheck_n = a.scale_recheck_short = 0;
                            a.scale_recheck_small = trial_cap, a.scale_trial_full = speed >= 0.95;
                            trial_cap = a.scale_trial_prev;
                            if (!rsettle_old) scale_changed();
                            a.recheck_t = double(SDL_GetTicks()) / 1000.0;
                            SDL_Log("%s picture: %dx helped (pictures a second %.1f -> %.1f, the game %.0f%% -> %.0f%%); %dx re-checked "
                                    "for a stretch before it's kept", trial_art, a.scale_recheck_small, a.scale_trial_pps, pps,
                                    100 * a.scale_trial_speed, 100 * speed, trial_cap);
                        } else {
                            SDL_Log("%s picture kept smaller (no new picture %.1f%% -> %.1f%%, late %.1f%% -> %.1f%%, pictures a second "
                                    "%.1f -> %.1f, the game %.0f%% -> %.0f%%)", trial_art, 100 * a.scale_trial_rep, 100 * rep_rate,
                                    100 * a.scale_trial_late, 100 * late_rate, a.scale_trial_pps, pps, 100 * a.scale_trial_speed,
                                    100 * speed);
                        }
                    }
                    const int cap_before = a.scale_cap, cap8_before = a.scale_cap8;
                    const bool steps = !a.scale_trial && !a.scale_steps_off && a.probe_i < 0 && !fif_busy && !a.fif_trial && a.fif_runs == 0;
                    if (speed16_old && steps && art && a.loaded && !a.active_menu() && a.scale_cap > 3 && (wh + 191) / 192 > 3 &&
                        sn > 0 && settled && (play_old || a.p_span >= 2.5)) {
                        a.cap_late_runs = sover * 10 > sn ? a.cap_late_runs + 1 : 0;
                        if (a.cap_late_runs >= 2) {
                            a.scale_cap = 3, a.cap_late_runs = 0;
                            SDL_Log("16-bit picture drawn at 3x at most from now (late: %d refreshes of %d)", sover, sn);
                        }
                    }
                    static const bool adapt_old = getenv("AK_ADAPT_OLD") && atoi(getenv("AK_ADAPT_OLD")) != 0;
                    const int smissed = play_old ? a.st_missed : a.p_missed;
                    if (speed16_old && steps && a.scale_cap == cap_before && !adapt_old && art && a.loaded && !a.active_menu() && nf > 0 &&
                        a.ren.scene_scale_used > 4 && sn > 0 && settled && (play_old || a.p_span >= 2.5)) {
                        static const bool repeat_old = getenv("AK_REPEAT_ADAPT_OLD") && atoi(getenv("AK_REPEAT_ADAPT_OLD")) != 0;
                        const long refs = std::lround(a.st_span * double(a.refresh));
                        const bool repeats = !repeat_old && a.st_pics >= int(a.refresh) && a.st_repeated() * 50L >= refs;
                        a.cap_miss_runs = smissed * 100 >= sn || repeats ? a.cap_miss_runs + 1 : 0;
                        if (a.cap_miss_runs >= 2) {
                            a.cap_miss_runs = 0;
                            if (a.ren.scene_scale_used - 2 < a.scale_cap) {
                                a.scale_cap = a.ren.scene_scale_used - 2;
                                SDL_Log("16-bit picture drawn at %dx at most from now (refreshes skipped: %d of %d; with no new "
                                        "picture: %d of %ld)", a.scale_cap, smissed, sn, a.st_repeated(), refs);
                            }
                        }
                    } else
                        a.cap_miss_runs = 0;
                    static const bool step8_old = getenv("AK_8BIT_STEP_OLD") && atoi(getenv("AK_8BIT_STEP_OLD")) != 0;
                    const bool steps8 = !a.scale_trial && !a.scale_steps_off8 && a.probe_i < 0 && !fif_busy && !a.fif_trial && a.fif_runs == 0;
                    static const bool evidence_old = getenv("AK_STEP_EVIDENCE_OLD") && atoi(getenv("AK_STEP_EVIDENCE_OLD")) != 0;
                    static const bool up_old = getenv("AK_STEP_UP_OLD") && atoi(getenv("AK_STEP_UP_OLD")) != 0;
                    static const bool try_old = getenv("AK_UP_TRY_OLD") && atoi(getenv("AK_UP_TRY_OLD")) != 0;
                    static const bool up_need_old = getenv("AK_UP_NEED_OLD") && atoi(getenv("AK_UP_NEED_OLD")) != 0;
                    auto up_need_twice = [&](App::SpeedSteps& ss) {
                        ss.up_need = up_need_old ? ss.up_need * 2 : std::min(ss.up_need * 2, std::max(144, App::SpeedSteps::up_need_base()));
                    };
                    static const bool up_art_old = getenv("AK_UP_ART_OLD") && atoi(getenv("AK_UP_ART_OLD")) != 0;
                    bool back_down[2] = {false, false};
                    const char* use_s[2] = {nullptr, nullptr};
                    auto speed_rule = [&](int i, int& cap, bool shown, bool can_step) {
                        App::SpeedSteps& ss = a.speed_steps[i];
                        const char* name = i ? "16-bit" : "original";
                        if (ss.up_to && cap != 3 && !ss.up_try && !(a.scale_recheck && a.scale_trial8 == (i == 0)))
                            ss.up_to = 0, ss.healthy = 0;
                        const bool judged = shown && play_judged;
                        if (ss.up_try && !shown && !up_art_old) {
                            SDL_Log("%s picture back to 3x at most: the art switched while %dx was tried again; tried again after a "
                                    "stretch with it shown and the game whole", name, cap);
                            cap = 3, ss.up_try = false, ss.up_held = ss.up_miss = 0, back_down[i] = true;
                            ss.up_quick = ss.up_quick_try, ss.healthy = ss.up_quick ? 0 : std::max(0, ss.up_need - 1);
                            return;
                        }
                        if (ss.up_try) {
                            if (!judged) return;
                            if (try_old ? speed < 0.95 : slow || (speed < 0.95 && ++ss.up_miss >= 2)) {
                                if (try_old) {
                                    SDL_Log("%s picture back to 3x at most: at %dx again the game at %.0f%% of its speed, %d of %d loops "
                                            "running 4 frames; no more tries this session", name, cap, 100 * speed, a.p_capped, a.p_n);
                                    ss.up_off = true;
                                } else {
                                    if (!ss.up_quick_try) up_need_twice(ss);
                                    SDL_Log("%s picture back to 3x at most: at %dx again the game at %.0f%% of its speed, %d of %d loops "
                                            "running 4 frames (%s); %dx tried again after %d more stretches of 5 s with the game whole",
                                            name, cap, 100 * speed, a.p_capped, a.p_n, slow ? "slow" : "two stretches short running",
                                            cap, ss.up_need);
                                }
                                cap = 3, ss.up_try = false, back_down[i] = true, ss.healthy = 0;
                                scale_changed();
                            } else if (speed < 0.95) {
                                SDL_Log("%s picture at %dx again: the game at %.0f%% of its speed this stretch (%d of %d loops running 4 "
                                        "frames), not slow; one more short stretch running and it's back to 3x", name, cap,
                                        100 * speed, a.p_capped, a.p_n);
                            } else if (ss.up_miss = 0, ++ss.up_held >= 2) {
                                ss.up_try = false, ss.up_to = 0, ss.hist = 0, ss.n = 0;
                                if (up_need_old) {
                                    if (!ss.up_quick_try) ss.up_need *= 2;
                                } else
                                    ss.up_need = App::SpeedSteps::up_need_base();
                                SDL_Log("%s picture kept at %dx at most again (the game at %.0f%% of its speed); a step after this tried "
                                        "back up after %d stretches with the game whole", name, cap, 100 * speed, ss.up_need);
                            }
                            return;
                        }
                        const bool fif_now = fif_busy || a.fif_trial || a.fif_runs != 0;
                        if (ss.up_to && !up_old && !ss.up_off && !a.scale_trial && a.probe_i < 0 &&
                            (up_fif_old || !fif_now)) {
                            if (judged && recheck_kept != i) ss.healthy = whole ? ss.healthy + 1 : 0;
                            if (ss.healthy >= (ss.up_quick ? 1 : ss.up_need)) {
                                SDL_Log("%s picture tried at %dx at most again (%d stretches of 5 s at 3x with the game whole%s%s)", name,
                                        ss.up_to, ss.healthy, ss.up_quick ? "; soon: " : "", ss.up_quick ? ss.up_quick_why : "");
                                cap = ss.up_to, ss.up_try = true, ss.up_held = 0, ss.up_miss = 0, ss.healthy = 0;
                                ss.up_quick_try = ss.up_quick, ss.up_quick = false, a.up_try_t = double(SDL_GetTicks()) / 1000.0;
                                scale_changed();
                                return;
                            }
                        }
                        if (!can_step || !judged || a.set.integer_scale || a.ren.scene_scale_used <= 3 || cap <= 3) {
                            ss.hist = 0, ss.n = 0;
                            const bool counted_up = ss.up_to && !up_old && !ss.up_off && !a.scale_trial && a.probe_i < 0 &&
                                                    (up_fif_old || !fif_now);
                            if (!counted_up)
                                use_s[i] = a.probe_i >= 0 ? "the pacing probe running"
                                           : fif_now     ? "frames in flight being tried"
                                           : a.scale_trial ? "a trial on"
                                           : !can_step   ? "steps off"
                                           : a.set.integer_scale ? "integer scaling"
                                           : ss.up_to    ? "the step kept for the session"
                                                         : "the scene at 3x or less";
                            return;
                        }
                        ss.hist = ((ss.hist << 1) | (slow ? 1u : 0u)) & 31u, ss.n = std::min(5, ss.n + 1);
                        int slow_n = 0;
                        for (int b = 0; b < ss.n; b++) slow_n += (ss.hist >> b) & 1;
                        const bool go = evidence_old ? ss.n >= 2 && (ss.hist & 3u) == 3u : ss.n >= 5 && slow_n >= 4 && (ss.hist & 1u);
                        if (go) {
                            SDL_Log("%s picture drawn at 3x at most from now (the game at %.0f%% of its speed, %d of %d loops running 4 "
                                    "frames, %.1f pictures a second; slow %d of the last %d stretches)", name, 100 * speed, a.p_capped,
                                    a.p_n, a.p_n / a.p_span, slow_n, ss.n);
                            ss.up_to = cap, cap = 3, ss.hist = 0, ss.n = 0, ss.healthy = 0, ss.up_quick = false;
                            scale_changed();
                        }
                    };
                    if (!step8_old) speed_rule(0, a.scale_cap8, !art, steps8);
                    if (!speed16_old) speed_rule(1, a.scale_cap, art != nullptr, steps);
                    static const bool low_old = getenv("AK_LOW_STEP_OLD") && atoi(getenv("AK_LOW_STEP_OLD")) != 0;
                    if (!low_old) {
                        const App::SpeedSteps& lss = a.speed_steps[art ? 1 : 0];
                        const int sc = a.ren.scene_scale_used;
                        const bool can = !a.set.integer_scale && !a.scale_trial && !a.scale_recheck && !lss.up_try && a.probe_i < 0 &&
                                         !fif_busy && !a.fif_trial && a.fif_runs == 0;
                        const double wait_avg = nf > 0 ? sum_w / nf : 0.0;
                        const bool gpu_wait = wait_avg > 2000.0 / 60.0;
                        const char* name = art ? "16-bit" : "original";
                        if (play_judged) a.low_few = a.low_cap > 0 && pps < 18.0;
                        static const bool keep_hist_old = std::getenv("AK_LOW_KEEP_HIST_OLD") != nullptr;
                        if (!can || (!play_judged && keep_hist_old)) {
                            a.low_hist = 0, a.low_n = 0;
                        } else if (!play_judged) {
                        } else if (a.low_try) {
                            if (gpu_wait && (pps < 15.0 || (slow && speed < 0.6))) {
                                a.low_up_need = std::min(a.low_up_need * 2, std::max(144, App::SpeedSteps::up_need_base()));
                                SDL_Log("%s picture back to %dx at most: at %dx again the game at %.0f%% of its speed, %.1f pictures a "
                                        "second, %.0f ms a picture waited for; tried again after %d stretches of 5 s with the game whole",
                                        name, a.low_try_prev, sc, 100 * speed, pps, wait_avg, a.low_up_need);
                                a.low_cap = a.low_try_prev, a.low_try = false, a.low_healthy = 0, a.low_few = true;
                                scale_changed();
                            } else if (++a.low_try_held >= 2) {
                                a.low_try = false, a.low_healthy = 0, a.low_up_need = App::SpeedSteps::up_need_base();
                                if (a.low_cap > 0) SDL_Log("%s picture kept at %dx at most again", name, a.low_cap);
                                else SDL_Log("%s picture at its own size again (%dx): the very slow GPU's step undone", name, sc);
                                if (!std::getenv("AK_LOW_KEEP_OLD")) a.set.low_gpu_cap = a.low_cap, a.save_settings();
                            }
                        } else {
                            const bool very = gpu_wait && sc <= 3 && ((slow && speed < 0.6) || (a.low_cap > 0 && pps < 15.0));
                            a.low_hist = ((a.low_hist << 1) | (very ? 1u : 0u)) & 31u, a.low_n = std::min(5, a.low_n + 1);
                            int very_n = 0;
                            for (int b = 0; b < a.low_n; b++) very_n += (a.low_hist >> b) & 1;
                            static const bool fast_old = std::getenv("AK_LOW_FAST_OLD") != nullptr;
                            const bool hopeless = !keep_hist_old && pps < 5.0 && wait_avg > 200.0 && a.low_n >= 2 && (a.low_hist & 3u) == 3u;
                            const bool far_behind = !fast_old && very && pps < 8.0 && wait_avg > 100.0 &&
                                                    ((a.low_n >= 3 && (a.low_hist & 7u) == 7u) || hopeless);
                            int to = sc - 1;
                            if (far_behind) to = std::clamp(int(std::floor(sc * std::sqrt(33.0 / wait_avg))), 1, sc - 1);
                            if (sc > 1 && (far_behind || (a.low_n >= 5 && very_n >= 4 && (a.low_hist & 1u)))) {
                                a.low_cap = to, a.low_hist = 0, a.low_n = 0, a.low_healthy = 0, a.low_few = true;
                                if (!std::getenv("AK_LOW_KEEP_OLD")) a.set.low_gpu_cap = a.low_cap, a.save_settings();
                                SDL_Log("%s picture drawn at %dx at most from now: the game at %.0f%% of its speed, %.1f pictures a "
                                        "second at %dx, %.0f ms a picture waited for, %d of the last 5 judged stretches (a GPU far too "
                                        "slow for it); %dx tried again after %d stretches of 5 s with the game whole",
                                        name, a.low_cap, 100 * speed, pps, sc, wait_avg, very_n, sc, a.low_up_need);
                                scale_changed();
                            } else if (a.low_cap > 0) {
                                a.low_healthy = whole ? a.low_healthy + 1 : 0;
                                if (a.low_healthy >= a.low_up_need) {
                                    a.low_try_prev = a.low_cap, a.low_try = true, a.low_try_held = 0, a.low_healthy = 0;
                                    a.low_hist = 0, a.low_n = 0;
                                    a.low_cap = a.low_cap + 1 >= std::min(3, a.scene_most()) ? 0 : a.low_cap + 1;
                                    SDL_Log("%s picture tried at %s again (the game whole for %d stretches of 5 s at %dx)", name,
                                            a.low_cap ? (std::to_string(a.low_cap) + "x at most").c_str() : "its own size",
                                            a.low_up_need, a.low_try_prev);
                                    scale_changed();
                                }
                            }
                        }
                    }
                    if ((a.scale_cap < cap_before && !scale_trial_old && !back_down[1]) ||
                        (a.scale_cap8 < cap8_before && !scale_trial_old && !back_down[0]))
                        a.trial_t = double(SDL_GetTicks()) / 1000.0;
                    if (a.scale_cap < cap_before && !scale_trial_old && !back_down[1])
                        a.scale_trial = true, a.scale_trial8 = false, a.scale_trial_prev = cap_before, a.scale_trial_rep = rep_rate,
                        a.scale_trial_late = late_rate, a.scale_trial_pps = pps, a.scale_trial_speed = speed, a.scale_trial_x4 = x4;
                    if (a.scale_cap8 < cap8_before && !scale_trial_old && !back_down[0])
                        a.scale_trial = true, a.scale_trial8 = true, a.scale_trial_prev = cap8_before, a.scale_trial_rep = rep_rate,
                        a.scale_trial_late = late_rate, a.scale_trial_pps = pps, a.scale_trial_speed = speed, a.scale_trial_x4 = x4;
                    {
                        const int si = art ? 1 : 0;
                        const App::SpeedSteps& ss = a.speed_steps[si];
                        const int cap = art ? a.scale_cap : a.scale_cap8;
                        const bool off = art ? a.scale_steps_off : a.scale_steps_off8;
                        const bool trial_here = a.scale_trial && a.scale_trial8 == !art;
                        char cap_s[48], steps_s[200], game_s[96];
                        if (cap >= 8) snprintf(cap_s, sizeof cap_s, "no cap");
                        else snprintf(cap_s, sizeof cap_s, "capped at %dx", cap);
                        if (a.p_span > 0) snprintf(game_s, sizeof game_s, "the game at %.0f%% of its speed, %.1f pictures a second", 100 * speed, pps);
                        else snprintf(game_s, sizeof game_s, "no play counted (%d pictures shown)", nf);
                        int slow_n = 0;
                        for (int b = 0; b < ss.n; b++) slow_n += (ss.hist >> b) & 1;
                        if (a.low_try)
                            snprintf(steps_s, sizeof steps_s, "a very slow GPU's step: the scale above %dx tried again (%d of 2 stretches)",
                                     a.low_try_prev, a.low_try_held);
                        else if (a.low_cap > 0)
                            snprintf(steps_s, sizeof steps_s, "to %dx for a very slow GPU; the scale above tried again after %d of %d "
                                     "stretches with the game whole", a.low_cap, a.low_healthy, a.low_up_need);
                        else if ((art && speed16_old) || (!art && step8_old)) snprintf(steps_s, sizeof steps_s, "the old rules");
                        else if (trial_here && a.scale_recheck)
                            snprintf(steps_s, sizeof steps_s, "%dx helped; the scale before, %dx, re-checked before it's kept", a.scale_recheck_small, cap);
                        else if (trial_here) snprintf(steps_s, sizeof steps_s, "trying %dx (it was %dx)", cap, a.scale_trial_prev);
                        else if (ss.up_try)
                            snprintf(steps_s, sizeof steps_s, "trying %dx again (%d of 2 whole stretches, %d short)", cap, ss.up_held, ss.up_miss);
                        else if (ss.up_to && (up_old || ss.up_off)) snprintf(steps_s, sizeof steps_s, "stepped to %dx, kept for the session", cap);
                        else if (ss.up_to)
                            snprintf(steps_s, sizeof steps_s, "stepped to %dx; %dx tried again after %d of %d stretches with the game whole%s%s",
                                     cap, ss.up_to, ss.healthy, ss.up_quick ? 1 : ss.up_need, ss.up_quick ? " (soon: " : "",
                                     ss.up_quick ? (std::string(ss.up_quick_why) + ")").c_str() : "");
                        else if (off) snprintf(steps_s, sizeof steps_s, "off for the session (a step didn't help)");
                        else if (a.set.integer_scale) snprintf(steps_s, sizeof steps_s, "none with integer scaling");
                        else snprintf(steps_s, sizeof steps_s, "none; slow %d of the last %d judged stretches (a step on 4 of 5)", slow_n, ss.n);
                        if (trial_judged > 0) snprintf(why, sizeof why, "judged (%s)", trial_judged == 2 ? "the re-check of the scale before" : "the trial");
                        else if (trial_judged == 0 && why_judged)
                            snprintf(why, sizeof why, "not judged: %s", a.p_unshown ? "the window not in front or not shown for part of it" : "too little counted for the trial");
                        else if (trial_judged < 0 && why_judged && use_s[si])
                            snprintf(why, sizeof why, "judged, but not for a step (%s)", use_s[si]);
                        SDL_Log("5 s in short: %s, the sound ran out %d times; %s scene %dx (%s); this stretch %s%s; step down: %s",
                                game_s, snd_out, art ? "16-bit" : "original", a.ren.scene_scale_used, cap_s, why,
                                a.p_span <= 0 ? "" : slow ? " (slow)" : whole ? " (the game whole)" : " (not slow)", steps_s);
                    }
                    a.p_unshown = false;
                    a.st_raf_missed = a.st_missed = a.st_ran0 = a.st_ran2 = a.st_late_pic = a.st_waited = a.st_frames = 0;
                    a.pk_new5 = 0;
                    a.st_span = 0, a.st_pics = 0;
                    a.frame_ms = 0, a.skipped_builds = 0;
                    sum_g = sum_d = max_g = max_d = sum_w = 0, nf = over = 0, since = t2;
                    a.p_span = 0, a.p_n = a.p_over = a.p_frames = a.p_capped = a.p_missed = 0;
                    if (a.play_settle > 0) a.play_settle--;
                }
            }
            if (events_ms + game_ms + draw_ms > 100 && told < 20) {
                told++;
                SDL_Log("slow frame: events %.1f ms (the system's and the controllers' %.1f), game %.1f ms, drawing and "
                        "showing %.1f ms (picture wait %.1f ms)", events_ms, pump_ms, game_ms, draw_ms, a.wait_ms);
                if (told == 1) {
                    int n = 0;
                    if (SDL_JoystickID* ids = SDL_GetJoysticks(&n)) {
                        for (int i = 0; i < n; i++)
                            SDL_Log("controller %d: %s", i, SDL_GetJoystickNameForID(ids[i]) ? SDL_GetJoystickNameForID(ids[i]) : "?");
                        SDL_free(ids);
                    }
                }
            }
        }
        if (!a.set.vsync && !a.smooth_on()) SDL_Delay(1);
        if (a.no_picture || a.hidden) {
            int sleep_ms = 16;
            if (a.audio && a.snd.live) {
                const int queued_ms = SDL_GetAudioStreamQueued(a.audio) / 4 * 1000 / cushion::kRate;
                sleep_ms = std::clamp(queued_ms / 2, 1, 16);
            }
            SDL_WaitEventTimeout(nullptr, sleep_ms);
        }
    }
    if (a.rec.video) pclose(a.rec.video), a.rec.video = nullptr;
    if (a.rec.on) {
        SDL_Log("recorded: %ld refreshes, %.3f s of the screen's time, %ld game frames run (%.3f a second), %zu sound samples "
                "made (%.1f a second), pacing switched %d times, by the clock at the end %d",
                a.rec.frame, a.rec.sim_s, a.rec.game_frames, a.rec.game_frames / std::max(1e-9, a.rec.sim_s), a.rec.game_samples,
                a.rec.game_samples / std::max(1e-9, a.rec.sim_s), a.pace_switches, int(a.clock_pace));
        if (FILE* f = fopen((a.rec.path + ".wav").c_str(), "wb")) {
            const std::vector<int16_t>& c = a.rec.audio;
            const uint32_t bytes = uint32_t(c.size() * 2);
            auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
            auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
            fwrite("RIFF", 1, 4, f), u32(36 + bytes), fwrite("WAVEfmt ", 1, 8, f), u32(16), u16(1), u16(2), u32(48000), u32(48000 * 4), u16(4), u16(16);
            fwrite("data", 1, 4, f), u32(bytes);
            if (!c.empty()) fwrite(c.data(), 2, c.size(), f);
            fclose(f);
        }
    }
    a.stop_pack();
    a.gpu_marker_done("a quit");
    a.save_settings();
    a.ren.shutdown();
    a.dev.reset();
#ifdef __EMSCRIPTEN__
    a.web_out.stop();
#endif
    if (a.sfx_audio) SDL_DestroyAudioStream(a.sfx_audio);
    if (a.audio) SDL_DestroyAudioStream(a.audio);
    if (a.audio_dev) SDL_CloseAudioDevice(a.audio_dev);
    if (a.gl) SDL_GL_DestroyContext(a.gl);
    SDL_DestroyWindow(a.win);
    SDL_Quit();
    return 0;
}
