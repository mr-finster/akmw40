#include <climits>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "../engine/engine.h"
#include "../engine/hooks.h"
#include "../host/game.h"
#include "../host/build_worker.h"
#include "../render/skies.h"
#include "../host/menu_sfx.h"
#include "../host/ff_sound.h"
#include "../host/msgtext.h"
#include "../host/endtext.h"
#include "../host/png.h"
#include "../host/menu.h"
#include "../host/icons.h"
#include "../host/text.h"
#include "../host/controls.h"
#include "../render/romfont.h"
#include "../render/font.h"
#include "../render/glyphs.h"
#include "../render/prof.h"
#include "../render/wing_hash.h"
#include "../rt/rec.h"
#include "ak_syms.h"
#ifdef AK_EGL
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <memory>
#ifdef AK_SDLGPU
#include <SDL3/SDL.h>
#endif
#include "../render/gfx.h"
#include "../render/gl.h"
#include "../render/renderer.h"
#endif
#include "../render/cells.h"

namespace {

struct Poke {
    int frame, n;
    uint16_t addr;
    uint8_t val;
};

struct Press {
    int frame, n;
    uint8_t pad;
    bool pause;
    uint8_t ctl = 0;
};

std::string machine_diff(const sms::Machine& a, const sms::Machine& b) {
    char buf[200];
    for (int i = 0; i < 0x2000; i++)
        if (a.ram[i] != b.ram[i]) {
            snprintf(buf, sizeof buf, "RAM %04x %02x vs %02x (sp %04x)", 0xc000 + i, a.ram[i], b.ram[i], a.z.sp);
            return buf;
        }
    for (int i = 0; i < 0x4000; i++)
        if (a.vdp.vram[i] != b.vdp.vram[i]) {
            snprintf(buf, sizeof buf, "VRAM %04x %02x vs %02x", i, a.vdp.vram[i], b.vdp.vram[i]);
            return buf;
        }
    if (memcmp(a.vdp.cram, b.vdp.cram, sizeof a.vdp.cram)) return "CRAM";
    if (memcmp(a.vdp.reg, b.vdp.reg, sizeof a.vdp.reg) || a.vdp.addr != b.vdp.addr || a.vdp.status != b.vdp.status)
        return "the VDP's registers, address or status";
    const Z80 &x = a.z, &y = b.z;
    const uint8_t r1[] = {x.a, x.f, x.b, x.c, x.d, x.e, x.h, x.l, x.a2, x.f2, x.b2, x.c2, x.d2, x.e2, x.h2, x.l2, x.i, x.r,
                          x.iff1, x.iff2, x.im, x.halted};
    const uint8_t r2[] = {y.a, y.f, y.b, y.c, y.d, y.e, y.h, y.l, y.a2, y.f2, y.b2, y.c2, y.d2, y.e2, y.h2, y.l2, y.i, y.r,
                          y.iff1, y.iff2, y.im, y.halted};
    for (size_t i = 0; i < sizeof r1; i++)
        if (r1[i] != r2[i]) {
            snprintf(buf, sizeof buf, "Z80 register #%zu %02x vs %02x (pc %04x vs %04x, cycles %llu vs %llu)", i, r1[i], r2[i], x.pc, y.pc, (unsigned long long)x.cyc, (unsigned long long)y.cyc);
            return buf;
        }
    if (x.ix != y.ix || x.iy != y.iy || x.sp != y.sp || x.pc != y.pc || x.wz != y.wz) {
        snprintf(buf, sizeof buf, "ix/iy/sp/pc/wz %04x %04x %04x %04x %04x vs %04x %04x %04x %04x %04x", x.ix, x.iy, x.sp,
                 x.pc, x.wz, y.ix, y.iy, y.sp, y.pc, y.wz);
        return buf;
    }
    if (x.cyc != y.cyc) {
        snprintf(buf, sizeof buf, "cycles %llu vs %llu", (unsigned long long)x.cyc, (unsigned long long)y.cyc);
        return buf;
    }
    if (memcmp(a.bank, b.bank, sizeof a.bank)) return "the paging";
    if (memcmp(&a.psg, &b.psg, sizeof a.psg)) return "the PSG";
    return "";
}

uint64_t hash_machine(const sms::Machine& m) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
    };
    mix(m.ram, sizeof m.ram);
    mix(m.vdp.vram, sizeof m.vdp.vram);
    mix(m.vdp.cram, sizeof m.vdp.cram);
    mix(m.vdp.reg, sizeof m.vdp.reg);
    const Z80& z = m.z;
    const uint8_t r[] = {z.a, z.f, z.b, z.c, z.d, z.e, z.h, z.l, z.a2, z.f2, z.b2, z.c2, z.d2, z.e2, z.h2, z.l2, z.i, z.r,
                         z.iff1, z.iff2, z.im};
    mix(r, sizeof r);
    const uint16_t w[] = {z.ix, z.iy, z.sp, z.pc};
    mix(w, sizeof w);
    mix(&z.cyc, sizeof z.cyc);
    mix(m.bank, sizeof m.bank);
    return h;
}

#ifdef AK_EGL
struct Egl {
    EGLDisplay dpy = EGL_NO_DISPLAY;
    EGLContext ctx = EGL_NO_CONTEXT;
    bool init(std::string* err) {
        auto getPlatformDisplay = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
        if (getPlatformDisplay) dpy = getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        if (dpy == EGL_NO_DISPLAY) dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, nullptr, nullptr)) {
            *err = "no EGL display";
            return false;
        }
        eglBindAPI(EGL_OPENGL_API);
        const EGLint cfg_attr[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE};
        EGLConfig cfg = nullptr;
        EGLint n = 0;
        if (!eglChooseConfig(dpy, cfg_attr, &cfg, 1, &n) || n < 1) cfg = nullptr;
        const EGLint ctx_attr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
                                   EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
        ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attr);
        if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
            *err = "no GL 3.3 core context";
            return false;
        }
        const char* missing = nullptr;
        if (!gl::load([](const char* n) { return (void*)eglGetProcAddress(n); }, &missing)) {
            *err = std::string("GL function missing: ") + missing;
            return false;
        }
        return true;
    }
};
#endif

}

int g_demo_press = 0;

static const render::Frame* g_worker_frame = nullptr;
static const uint32_t* g_worker_fb = nullptr;
static game::BuildWorker& check_worker() {
    static game::BuildWorker w;
    return w;
}

static int g_rw_from = -1, g_rw_n = 0, g_rw_k = 2, g_rw_every = 0;
static long g_mv_off = 0;
static long g_r_first = LONG_MIN;
static bool fasting(int f) {
    static int from = -1, n = 0;
    static bool read = false;
    if (!read) {
        read = true;
        if (const char* e = getenv("AK_FAST")) sscanf(e, "%d:%d", &from, &n);
    }
    return from >= 0 && f >= from && f < from + n;
}
static bool g_ff_tick = false;
static bool ff_allowed(const game::Game& g) {
    static const bool old = getenv("AK_FF_TITLE_OLD") && atoi(getenv("AK_FF_TITLE_OLD")) != 0;
    if (old || g.arena.on()) return true;
    return (g.m.ram[sym::v_gameState & 0x1fff] & 0x0f) > 2;
}
static bool rewinding(int f) {
    static bool read = false;
    if (!read) {
        read = true;
        if (const char* e = getenv("AK_REWIND")) sscanf(e, "%d:%d:%d", &g_rw_from, &g_rw_n, &g_rw_k);
        if (const char* e = getenv("AK_REWIND_EVERY")) {
            g_rw_from = -1;
            if (sscanf(e, "%d:%d:%d", &g_rw_every, &g_rw_n, &g_rw_from) < 3) g_rw_from = g_rw_every;
        }
    }
    if (g_rw_from < 0 || f < g_rw_from) return false;
    if (g_rw_every > 0) return (f - g_rw_from) % g_rw_every < g_rw_n;
    return f < g_rw_from + g_rw_n;
}

static uint64_t frame_hash(const render::Frame& fr, const uint32_t* fb, std::vector<uint64_t>* parts = nullptr) {
    uint64_t h = 0xcbf29ce484222325ull;
    auto part = [&] { if (parts) parts->push_back(h), h = 0xcbf29ce484222325ull; };
    auto mix = [&](const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    };
    auto str = [&](const std::string& t) { const uint32_t n = uint32_t(t.size()); mix(&n, 4), mix(t.data(), t.size()); };
    mix(fr.canvas, sizeof fr.canvas), mix(fr.atlas, sizeof fr.atlas), mix(fb, sizeof(uint32_t) * sms::kWidth * sms::kHeight);
    mix(fr.canvas_hi.data(), fr.canvas_hi.size() * 4), mix(fr.atlas_hi.data(), fr.atlas_hi.size() * 4);
    part();
    for (const render::Sprite& sp : fr.sprites) {
        const float v[5] = {float(sp.x), float(sp.y), sp.dx, sp.dy, sp.alpha};
        const uint8_t b[5] = {sp.tile, sp.tall, sp.index, uint8_t(sp.extra), uint8_t(sp.own16)};
        mix(v, sizeof v), mix(b, sizeof b);
    }
    part();
    mix(fr.line_dx, sizeof fr.line_dx), mix(&fr.dy, sizeof fr.dy), mix(&fr.backdrop, 4);
    if (fr.black != 0) mix(&fr.black, 4);
    part();
    const int ints[11] = {fr.wide_left, fr.wide_right, fr.sprite_clip_x, fr.art_scale, fr.water_y, fr.shake_x, fr.shake_y,
                          fr.side_row, fr.bolt_layer, int(fr.valid), int(fr.megadrive)};
    mix(ints, sizeof ints);
    part();
    const float fl[6] = {fr.mix, fr.tint_mix, fr.bd_x, fr.bd_up, float(fr.bd_vertical), float(fr.by_colour)};
    mix(fl, sizeof fl), mix(fr.tint_from, sizeof fr.tint_from), mix(fr.tint_to, sizeof fr.tint_to);
    mix(fr.grade_mul, sizeof fr.grade_mul), mix(fr.grade_add, sizeof fr.grade_add), mix(fr.bolt, sizeof fr.bolt);
    const uint8_t bd[3] = {uint8_t(fr.scenery != nullptr), uint8_t(fr.above != nullptr), uint8_t(fr.below != nullptr)};
    mix(bd, sizeof bd);
    for (const auto* l : {fr.scenery, fr.above, fr.below})
        if (l) { const size_t n = l->layers.size(); mix(&n, sizeof n); }
    part();
    for (const render::Frame::Label& l : fr.labels) str(l.s), str(l.sub), mix(&l.y, 4), mix(&l.fx, 4), mix(&l.rgba, 4);
    part();
    const render::Frame::Hud& u = fr.hud;
    str(u.money), str(u.stage), str(u.time), str(u.seed), str(u.banner), str(u.end_head), str(u.clock);
    mix(&u.lives, 4), mix(&u.lives_on, 1), mix(&u.money_on, 1), mix(&u.rewind, 4), mix(&u.wins_on, 1), mix(&u.count, 4);
    part();
    mix(&u.end_on, 1), mix(&u.end_sel, 4), mix(&u.end_winner, 4), mix(&u.end_age, 4), mix(u.in, sizeof u.in), mix(u.wins, sizeof u.wins);
    part();
    mix(u.colour, sizeof u.colour), mix(&u.banner_rgba, 4);
    for (const uint32_t* p : u.portrait)
        if (p) mix(p, 24 * 32 * 4);
    mix(u.face, sizeof u.face), mix(u.bag, sizeof u.bag), mix(u.ring, sizeof u.ring), mix(u.rice, sizeof u.rice);
    mix(&u.cost_x, 4), mix(&u.cost_y, 4), mix(&u.ring_on, 1), mix(&u.stage_on, 1);
    for (int i = 0; i < 4; i++) str(u.end_stat[i][0]), str(u.end_stat[i][1]), str(u.end_title[i]);
    part();
    return h;
}

int main(int argc, char** argv) {
    tr::apply(tr::resolve(tr::choice{}));
    std::string rom_path, out = ".", missed_path, shader_path;
    int frames = 600;
    bool interp = false, lock = false, use_gl = false;
    std::string gfx_name = "opengl";
    std::vector<Press> presses;
    std::set<int> shots;
    float aspect = 16.0f / 9, strength = 0.5f, t = 1;
    int fx = 0, win_w = 1280, win_h = 720, level = 0, video_from = 0;
    const int wav_pre = getenv("AK_WAV_PRE") ? atoi(getenv("AK_WAV_PRE")) : 0;
    std::map<int, std::string> save_at;
    std::set<int> reset_at;
    int pick_f = -1, pick_m = 0, pick_inject = 0;
    uint32_t pick_seed = 1;
    int title_press = -1;
    std::string wav_path;
    std::set<int> art_toggles;
    std::vector<int16_t> wav;
    std::string stage_png;
    std::string movie_path, save_state_path, video, dump_cells, trace_path, dump_map, dump_map_art, dump_art, art_path, state_path;
    std::string dump_level;
    std::vector<Poke> pokes;
    int ride_tiles = -1;
    bool menu_test = false, invincible = false;
    std::string menu_shot;
    long miracle_seed = -1;
    bool build_worker_check = false;
    bool build_worker_live = false;
    long arena_seed = -1;
    std::string arena_who = "CCCC";
    bool arena_log = false, arena_showcase = false;
    int arena_ride = 0;
    int miracle_from = 0;
    int run_length = 0;
    int arena_check = 0;
    int miracle_check = 0;
    int front_menu = -1;
    float wipe = 2;
    int engine_mode = -1;
    bool engine_lock = false;
    std::string patch_lock;
    bool fast = false;
    int fast_warm = 2000;
    std::vector<uint16_t> peeks;
    bool bench = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                fprintf(stderr, "%s needs a value\n", a.c_str());
                exit(2);
            }
            return argv[++i];
        };
        if (a == "--rom") rom_path = next();
        else if (a == "--frames") frames = atoi(next().c_str());
        else if (a == "--interp") interp = true;
        else if (a == "--lock") lock = true;
        else if (a == "--engine") {
            engine::configure(next().c_str());
            engine_mode = 1;
        } else if (a == "--verify-engine") {
            engine::configure(next().c_str());
            engine_mode = 2;
        } else if (a == "--patch") {
            engine::configure_patches(next().c_str());
        } else if (a == "--patch-lock") {
            patch_lock = next();
            engine_lock = true;
        } else if (a == "--engine-lock") {
            engine::configure(next().c_str());
            engine_mode = 1;
            engine_lock = true;
        }
        else if (a == "--out") out = next();
        else if (a == "--missed") missed_path = next();
        else if (a == "--gl") use_gl = true;
        else if (a == "--gfx" && i + 1 < argc) gfx_name = argv[++i];
        else if (a == "--level") level = atoi(next().c_str());
        else if (a == "--front-menu") front_menu = atoi(next().c_str());
        else if (a == "--wipe") wipe = float(atof(next().c_str()));
        else if (a == "--miracle-check") miracle_check = atoi(next().c_str());
        else if (a == "--arena-check") arena_check = atoi(next().c_str());
        else if (a == "--miracle-from") miracle_from = atoi(next().c_str());
        else if (a == "--run-length") run_length = atoi(next().c_str());
        else if (a == "--arena") arena_seed = long(strtoul(next().c_str(), nullptr, 10));
        else if (a == "--arena-who") arena_who = next();
        else if (a == "--arena-log") arena_log = true;
        else if (a == "--arena-showcase") arena_showcase = true;
        else if (a == "--arena-ride") {
            const std::string r = next();
            arena_ride = r == "bike" ? 1 : r == "copter" ? 2 : r == "boat" ? 3 : 0;
        }
        else if (a == "--miracle") miracle_seed = long(strtoul(next().c_str(), nullptr, 10));
        else if (a == "--video") video = next();
        else if (a == "--wav") wav_path = next();
        else if (a == "--art-toggle") art_toggles.insert(atoi(next().c_str()));
        else if (a == "--dump-cells") dump_cells = next();
        else if (a == "--dump-art") dump_art = next();
        else if (a == "--art") art_path = next();
        else if (a == "--trace") trace_path = next();
        else if (a == "--peek") peeks.push_back(uint16_t(strtoul(next().c_str(), nullptr, 16)));
        else if (a == "--state") state_path = next();
        else if (a == "--movie") movie_path = next();
        else if (a == "--save-state") save_state_path = next();
        else if (a == "--reset-at") reset_at.insert(atoi(next().c_str()));
        else if (a == "--title-press") title_press = atoi(next().c_str());
        else if (a == "--pick") {
            unsigned sd = 1;
            if (sscanf(next().c_str(), "%d:%d:%u", &pick_f, &pick_m, &sd) >= 2) pick_seed = sd;
        }
        else if (a == "--save-at") {
            const std::string v = next();
            const size_t c = v.find(':');
            if (c != std::string::npos) save_at[atoi(v.substr(0, c).c_str())] = v.substr(c + 1);
        }
        else if (a == "--menu-test") menu_test = true;
        else if (a == "--controls-test") {
            int fails = 0;
            auto one = [](int b, bool d[Settings::kBinds]) { std::fill_n(d, int(Settings::kBinds), false), d[b] = true; };
            struct C { int ctl; bool arena, swap; uint8_t want; };
            const C kC[] = {
                {Settings::kJump, false, false, sms::kB1}, {Settings::kPunch, false, false, sms::kB2},
                {Settings::kJump, false, true, sms::kB2},  {Settings::kPunch, false, true, sms::kB1},
                {Settings::kJump, true, false, sms::kB1},  {Settings::kPunch, true, false, sms::kB2},
                {Settings::kJump, true, true, sms::kB2},   {Settings::kPunch, true, true, sms::kB1},
                {Settings::kUp, false, true, sms::kUp},    {Settings::kLeft, true, true, sms::kLeft},
                {Settings::kThird, false, false, 0},       {Settings::kThird, true, true, 0},
                {Settings::kPause, false, false, 0},       {Settings::kPause, true, false, 0},
            };
            static const char* const kName[] = {"up", "down", "left", "right", "punch", "jump", "pause", "third"};
            for (const C& c : kC) {
                bool d[Settings::kBinds];
                one(c.ctl, d);
                const uint8_t got = controls::bits(d, c.arena, c.swap);
                const bool ok = got == c.want;
                fails += !ok;
                printf("%s  %-5s %-6s %-8s -> %02x (want %02x)\n", ok ? "ok  " : "FAIL", kName[c.ctl], c.arena ? "arena" : "story",
                       c.swap ? "swapped" : "", got, c.want);
            }
            for (int arena = 0; arena < 2; arena++)
                for (int sw = 0; sw < 2; sw++)
                    for (int b : {int(Settings::kPunch), int(Settings::kJump)}) {
                        bool d[Settings::kBinds], dl[Settings::kBinds];
                        const int lab = controls::label_of(b, sw);
                        one(b, d), one(lab, dl);
                        const bool ok = controls::bits(d, arena, sw) == controls::bits(dl, arena, false);
                        fails += !ok;
                        printf("%s  row %-5s labelled %-5s %s %s\n", ok ? "ok  " : "FAIL", kName[b], kName[lab], arena ? "arena" : "story", sw ? "swapped" : "");
                    }
            static const char* const kOwn[] = {"rewind", "fast", "art", "save", "load", "menu"};
            for (int b = Settings::kRewind; b < Settings::kBinds; b++)
                for (int arena = 0; arena < 2; arena++) {
                    bool d[Settings::kBinds];
                    one(b, d);
                    const bool ok = controls::bits(d, arena, false) == 0 && controls::bits(d, arena, true) == 0;
                    fails += !ok;
                    printf("%s  %-6s %s -> no pad bit\n", ok ? "ok  " : "FAIL", kOwn[b - Settings::kRewind], arena ? "arena" : "story");
                }
            auto check = [&](bool ok, const std::string& what) {
                fails += !ok;
                printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
            };
            const int want_key[] = {6, 43, 63, 64, 65, 41}, want_pad[] = {Settings::kPadLT, Settings::kPadRT, 9, 7, 8, 4};
            for (int b = Settings::kRewind; b < Settings::kBinds; b++)
                check(Settings::kDefKey[b] == want_key[b - Settings::kRewind] && Settings::kDefPad[b] == want_pad[b - Settings::kRewind],
                      std::string("default ") + kOwn[b - Settings::kRewind] + ": key " + std::to_string(Settings::kDefKey[b]) + ", " +
                          controls::button_name(Settings::kDefPad[b]));
            {
                Settings st;
                bool same = std::equal(st.key, st.key + Settings::kBinds, Settings::kDefKey);
                for (int q = 0; q < 4; q++) same &= std::equal(st.padb[q], st.padb[q] + Settings::kBinds, Settings::kDefPad);
                check(same, "Settings' own keys and buttons are kDefKey and kDefPad");
                bool apart = true;
                for (int b = 0; b < Settings::kBinds; b++)
                    if (Settings::live(b)) apart &= Settings::owner(st.key, st.key[b]) == b && Settings::owner(st.padb[0], st.padb[0][b]) == b;
                check(apart, "the defaults: no key or button two live controls'");
                check(controls::rows(false).size() == 13 && controls::rows(true).size() == 7, "the Controls page's rows: 13 (AK_BINDS_OLD=1 7)");
            }
            {
                Settings st;
                Settings::assign(st.key, Settings::kRewind, 27);
                check(st.key[Settings::kRewind] == 27 && st.key[Settings::kJump] == 6, "rewind given X: jump takes C");
                Settings::assign(st.padb[1], Settings::kJump, Settings::kPadRT);
                check(st.padb[1][Settings::kJump] == Settings::kPadRT && st.padb[1][Settings::kFast] == 0, "P2's jump given RT: fast forward takes A");
                Settings::assign(st.key, Settings::kFast, 6);
                check(st.key[Settings::kFast] == 6 && st.key[Settings::kJump] == 43 && st.key[Settings::kThird] == 6, "fast forward given C: jump takes Tab");
                Settings o;
                Settings::assign(o.key, Settings::kJump, 6, true);
                check(o.key[Settings::kJump] == 6 && o.key[Settings::kRewind] == 6, "AK_BINDS_OLD=1, jump given C: rewind left on C");
                check(controls::button_name(15) == "Share / Misc" && controls::button_name(16) == "Paddle 1" &&
                      controls::button_name(20) == "Touchpad" && controls::button_name(25) == "Misc 6" && controls::button_name(-1) == "-",
                      "SDL's other buttons named; none \"-\"");
            }
            {
                const char* tmp = getenv("TMPDIR");
                const std::string path = std::string(tmp && *tmp ? tmp : "/tmp") + "/akrun-controls-test.ini";
                auto load = [&](const std::string& text) {
                    if (FILE* f = fopen(path.c_str(), "w")) fputs(text.c_str(), f), fclose(f);
                    Settings st;
                    st.load(path);
                    return st;
                };
                Settings st = load("keys=82,81,80,79,29,27,40,6\npad_buttons1=11,12,13,14,2,0,6,3\npad_buttons=11,12,13,14,2,0,6,3\n");
                bool def = std::equal(st.key, st.key + Settings::kBinds, Settings::kDefKey);
                for (int q = 0; q < 4; q++) def &= std::equal(st.padb[q], st.padb[q] + Settings::kBinds, Settings::kDefPad);
                check(def, "an older file (eight a line): every new control its default");
                st = load("keys=82,81,80,79,29,6,40,27\npad_buttons2=11,12,13,14,2,7,6,3\n");
                check(st.key[Settings::kJump] == 6 && st.key[Settings::kRewind] == 15, "an older file with jump on C: jump keeps C, rewind on L");
                check(st.padb[1][Settings::kJump] == 7 && st.padb[1][Settings::kSave] == 10 && st.padb[1][Settings::kLoad] == 8,
                      "an older file with P2's jump on L3: jump keeps it, quick save " + controls::button_name(st.padb[1][Settings::kSave]) + ", quick load R3");
                st = load("pad_buttons3=11,12,13,14,7,8,10,3\n");
                check(st.padb[2][Settings::kSave] == -1 && st.padb[2][Settings::kLoad] == -1 && st.padb[2][Settings::kArt] == 9 &&
                      st.padb[2][Settings::kMenu] == 4, "an older file with P3's punch, jump and pause on L3, R3 and RB: quick save and load none");
                st.save(path);
                Settings n1;
                n1.load(path);
                check(n1.padb[2][Settings::kSave] == -1 && n1.padb[2][Settings::kLoad] == -1, "none saved and read back as none");
                Settings w;
                Settings::assign(w.padb[2], Settings::kPunch, Settings::kPadLT);
                Settings::assign(w.key, Settings::kMenu, 16);
                w.save(path);
                Settings r;
                r.load(path);
                check(std::equal(r.key, r.key + Settings::kBinds, w.key) && std::equal(r.padb[2], r.padb[2] + Settings::kBinds, w.padb[2]),
                      "saved and read back: punch on LT, the menu on M");
                remove(path.c_str());
            }
            printf("%d failed\n", fails);
            return fails ? 1 : 0;
        }
        else if (a == "--langtest") {
            std::vector<std::string> bad = tr::check();
            uint8_t ascii[95][8] = {};
            for (int g = 0; g < 95; g++)
                for (int r = 0; r < 7; r++) ascii[g][r] = uint8_t((render::kFont[g][r] & 0x1f) << 2);
            render::glyph::build(ascii);
            const struct { const char* id; float cols; } kRoom[] = {
                {"MODE_CLASSIC", 18}, {"MODE_MIRACLE_RUN", 18}, {"MODE_ARENA", 18}, {"MODE_OPTIONS", 18}, {"MODE_QUIT", 18},
                {"MAP_RUN_STAGE", 26}, {"MAP_RUN_FINAL", 26}, {"HUD_FINAL", 6}, {"GO", 4},
                {"PAD_N", 8}, {"OUT_KEY", 9}, {"PRESS", 8}, {"READY", 8}, {"KEYS", 8}, {"OUT", 4}};
            for (int l = 0; l < tr::REAL_LANGS; l++) {
                tr::apply(tr::lang(l));
                for (size_t i = 0; i < tr::data::COUNT; i++) {
                    const std::string t = tr::get(tr::text{uint16_t(i)});
                    std::string miss;
                    if (!render::glyph::covered(t, &miss)) bad.push_back(std::string(tr::code(tr::lang(l))) + ": " + tr::data::KEY[i] + " has letters no font draws: " + miss);
                    if (!t.empty() && (t.front() == ' ' || t.back() == ' ')) bad.push_back(std::string(tr::code(tr::lang(l))) + ": " + tr::data::KEY[i] + " starts or ends with a space");
                }
                for (const auto& r : kRoom) {
                    const int id = tr::find(r.id);
                    const std::string t = tr::fill(tr::get(tr::text{uint16_t(id)}), {{"n", "12"}, {"key", "ESC"}});
                    const float c = render::glyph::text_cols(t);
                    if (c > r.cols) bad.push_back(std::string(tr::code(tr::lang(l))) + ": " + r.id + " \"" + t + "\" is " + std::to_string(int(c + 0.5f)) + " letters wide, room for " + std::to_string(int(r.cols)));
                }
            }
            for (int l = 0; l < tr::REAL_LANGS; l++) {
                tr::apply(tr::lang(l));
                const std::string lc = tr::code(tr::lang(l));
                static const char* kAw[] = {"T_KO_KING", "T_BRACELET_BOSS", "T_ZAP_MASTER", "T_PIT_PUSHER", "T_BOX_BASHER", "T_ITEM_HOARDER",
                                            "T_ROAD_RIDER", "T_GHOST_BAIT", "T_PIT_DIVER", "T_SURE_FOOTED", "T_TRIER", "WIN_ONE", "WIN_FEW", "WIN_MANY"};
                const float room = 147 - 4;
                float widest = 0;
                std::string widest_s;
                for (const char* id : kAw) {
                    const std::string t = tr::get(tr::text{uint16_t(tr::find(id))});
                    std::vector<std::string> words;
                    std::string wd;
                    for (char c : t + " ")
                        if (c == ' ') {
                            if (!wd.empty()) words.push_back(wd), wd.clear();
                        } else wd += c;
                    if (words.size() > 2) {
                        for (size_t j = 2; j < words.size(); j++) words[1] += " " + words[j];
                        words.resize(2);
                    }
                    for (const std::string& w : words) {
                        const float px = render::glyph::text_width(w, 1) - 1;
                        if (px > widest) widest = px, widest_s = w;
                        if (px > room) bad.push_back(lc + ": " + id + " line \"" + w + "\" is " + std::to_string(int(px)) + " dots, a results panel has room for " + std::to_string(int(room)));
                    }
                }
                for (const std::string& h : {tr::fill(tr::P_WINS, {{"n", "4"}}), tr::fill(tr::TEAM_WIN, {{"who", "P2+P4"}}), std::string(tr::MATCH_OVER)}) {
                    const float px = render::glyph::text_width(h, 1) - 1;
                    if (px > 4 * 147 + 3 * 8 - 24) bad.push_back(lc + ": the results' bar \"" + h + "\" is wider than its window");
                }
                if (getenv("AK_LANGTEST_AWARDS")) printf("%s: widest results line %d dots (room %d): %s\n", lc.c_str(), int(widest), int(room), widest_s.c_str());
            }
            for (int l = 0; l < tr::REAL_LANGS; l++) {
                tr::apply(tr::lang(l));
                for (size_t i = 0; i < tr::data::COUNT; i++) {
                    if (strncmp(tr::data::KEY[i], "GAME_MSG_", 9) != 0) continue;
                    const std::string t = tr::get(tr::text{uint16_t(i)});
                    if (t.empty()) continue;
                    const std::vector<std::string> ls = msgtext::lines_of(t);
                    const std::string who = std::string(tr::code(tr::lang(l))) + ": " + tr::data::KEY[i];
                    const int most = render::glyph::has_wide(t) ? msgtext::kMaxTallLines : msgtext::kMaxLines;
                    if (ls.size() > size_t(most)) bad.push_back(who + " is " + std::to_string(ls.size()) + " lines, room for " + std::to_string(most));
                    if (msgtext::encode_text(t).size() > msgtext::kRoom) bad.push_back(who + " is too many bytes for the game's room");
                    if (getenv("AK_LANGTEST_MSGS")) {
                        printf("%s\n", who.c_str());
                        for (const std::string& x : ls) printf("    |%s|\n", x.c_str());
                    }
                }
            }
            for (int l = 0; l < tr::REAL_LANGS; l++) {
                tr::apply(tr::lang(l));
                const std::string story = tr::get(tr::GAME_END_STORY), end = tr::get(tr::GAME_END_THE_END);
                if (story.empty()) continue;
                const std::string who = std::string(tr::code(tr::lang(l))) + ": the ending's story";
                const size_t n = endtext::encode(story, end).size();
                if (n > 1686) bad.push_back(who + " is " + std::to_string(n) + " bytes, room for 1686");
                if (end.empty()) bad.push_back(who + " has no THE END");
                if (getenv("AK_LANGTEST_END")) {
                    printf("%s: %zu bytes\n", who.c_str(), n);
                    for (const std::string& x : msgtext::lines_of(story, endtext::kCells)) printf("    |%s|\n", x.c_str());
                }
            }
            for (const std::string& b : bad) printf("%s\n", b.c_str());
            printf("langtest: %zu strings, %d languages, %zu problems\n", tr::data::COUNT, tr::REAL_LANGS, bad.size());
            return bad.empty() ? 0 : 1;
        }
        else if (a == "--menu-shot") menu_shot = next();
        else if (a == "--invincible") invincible = true;
        else if (a == "--fast") fast = true;
        else if (a == "--warm") fast_warm = atoi(next().c_str());
        else if (a == "--poke") {
            Poke k{0, 1, 0, 0};
            unsigned ad = 0, v = 0;
            if (sscanf(next().c_str(), "%d:%x:%x:%d", &k.frame, &ad, &v, &k.n) < 3) {
                fprintf(stderr, "bad --poke\n");
                return 2;
            }
            k.addr = uint16_t(ad);
            k.val = uint8_t(v);
            pokes.push_back(k);
        }
        else if (a == "--ride-tiles") ride_tiles = atoi(next().c_str());
        else if (a == "--dump-map") dump_map = next();
        else if (a == "--stage-png") stage_png = next();
        else if (a == "--dump-level") dump_level = next();
        else if (a == "--dump-map-art") dump_map_art = next();
        else if (a == "--video-from") video_from = atoi(next().c_str());
        else if (a == "--bench") bench = true;
        else if (a == "--build-worker") build_worker_check = true;
        else if (a == "--build-worker-live") build_worker_live = true;
        else if (a == "--aspect") aspect = float(atof(next().c_str()));
        else if (a == "--strength") strength = float(atof(next().c_str()));
        else if (a == "--t") t = float(atof(next().c_str()));
        else if (a == "--shader") shader_path = next();
        else if (a == "--size") sscanf(next().c_str(), "%dx%d", &win_w, &win_h);
        else if (a == "--fx") {
            const std::string v = next();
            fx = v == "diorama" || v == "shadows" || v == "on" ? 1 : v == "anaglyph" ? 2 : v == "sbs" ? 3 : 0;
        } else if (a == "--shot") {
            std::string v = next();
            for (char* p = strtok(v.data(), ","); p; p = strtok(nullptr, ",")) {
                int a0 = 0, a1 = 0;
                if (sscanf(p, "%d-%d", &a0, &a1) == 2)
                    for (int k = a0; k <= a1; k++) shots.insert(k);
                else
                    shots.insert(atoi(p));
            }
        } else if (a == "--press") {
            const std::string v = next();
            Press p{0, 1, 0, false};
            char b[32] = {};
            if (sscanf(v.c_str(), "%d:%31[^:]:%d", &p.frame, b, &p.n) < 2) {
                fprintf(stderr, "bad --press %s\n", v.c_str());
                return 2;
            }
            for (char* c = b; *c; c++) switch (*c) {
                case 'U': p.pad |= sms::kUp; break;
                case 'D': p.pad |= sms::kDown; break;
                case 'L': p.pad |= sms::kLeft; break;
                case 'R': p.pad |= sms::kRight; break;
                case '1': p.pad |= sms::kB1; break;
                case '2': p.pad |= sms::kB2; break;
                case '3': p.pad |= game::arena::kB3; break;
                case 'P': p.pause = true; break;
                case 'u': p.ctl |= 1 << Settings::kUp; break;
                case 'd': p.ctl |= 1 << Settings::kDown; break;
                case 'l': p.ctl |= 1 << Settings::kLeft; break;
                case 'r': p.ctl |= 1 << Settings::kRight; break;
                case 'p': p.ctl |= 1 << Settings::kPunch; break;
                case 'j': p.ctl |= 1 << Settings::kJump; break;
                case 't': p.ctl |= 1 << Settings::kThird; break;
                }
            presses.push_back(p);
        } else {
            fprintf(stderr, "unknown option %s\n", a.c_str());
            return 2;
        }
    }
    static const bool st_time = getenv("AK_STARTUP_TIME") != nullptr;
    static auto st_t = std::chrono::steady_clock::now();
    auto st_mark = [](const char* what) {
        if (!st_time) return;
        const auto t = std::chrono::steady_clock::now();
        fprintf(stderr, "startup: %-14s %7.2f ms\n", what, std::chrono::duration<double, std::milli>(t - st_t).count());
        st_t = t;
    };
    std::vector<uint8_t> rom;
    st_mark("options");
    if (rom_path.empty()) {
        fprintf(stderr, "akrun: --rom FILE needed\n");
        return 2;
    }
    if (const game::RomRead rr = game::read_rom(rom_path, rom); rr != game::RomRead::ok) {
        fprintf(stderr, "akrun: %s\n", game::rom_read_message(rr, rom_path).c_str());
        return 2;
    }
    game::Game g;
    g.use_rec = !interp;
    g.allow_foreign = interp && getenv("AK_FOREIGN_ROM") != nullptr;
    g.engine = engine_mode;
    std::string err;
    st_mark("read the ROM");
    if (!g.load(rom, &err)) {
        fprintf(stderr, "akrun: %s\n", err.c_str());
        return 1;
    }
    st_mark("Game::load");
    if (const char* dir = getenv("AK_MENU_SFX")) {
        menu_sfx::make(g.m);
        static const char* const kName[] = {"slide", "select", "back", "change"};
        for (int i = 0; i < menu_sfx::kCount; i++) {
            const std::vector<int16_t>& c = menu_sfx::clip(menu_sfx::Id(i));
            const std::string path = std::string(dir) + "/" + kName[i] + ".wav";
            if (FILE* f = fopen(path.c_str(), "wb")) {
                const uint32_t bytes = uint32_t(c.size() * 2);
                auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
                auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
                fwrite("RIFF", 1, 4, f), u32(36 + bytes), fwrite("WAVEfmt ", 1, 8, f), u32(16), u16(1), u16(2), u32(48000), u32(48000 * 4), u16(4), u16(16);
                fwrite("data", 1, 4, f), u32(bytes), fwrite(c.data(), 2, c.size(), f), fclose(f);
            }
            printf("menu sfx %s: %.0f ms\n", kName[i], c.size() / 2 / 48.0);
        }
        if (!getenv("AK_MENU_SFX_GO")) return 0;
    }
    if (const char* e = getenv("AK_MSG")) {
        const int n = atoi(e);
        const char* colon = strchr(e, ':');
        if (!colon || n < 1 || n > 22) {
            fprintf(stderr, "akrun: AK_MSG is N:LINE|LINE|... (N a message, 1-22)\n");
            return 1;
        }
        std::string text = colon + 1;
        std::replace(text.begin(), text.end(), '|', '\n');
        const std::vector<std::string> lines = msgtext::lines_of(text);
        const std::vector<uint8_t> msg = msgtext::encode_text(text);
        auto patch = [&](std::vector<uint8_t>& r) {
            if (n < 1 || n > 22) return false;
            const uint32_t tp = sym::rom_textPointers + 2u * uint32_t(n - 1);
            const size_t mo = size_t(7) * 0x4000 + ((r[tp] | r[tp + 1] << 8) & 0x3fff);
            size_t room = 0;
            while (mo + room < r.size() && room < 600 && !(r[mo + room] == 0x00 && room > 3)) room++;
            if (msg.size() > room + 2) return false;
            std::copy(msg.begin(), msg.end(), r.begin() + long(mo));
            return true;
        };
        const bool got = patch(g.m.rom);
        patch(g.pristine);
        msgtext::apply(g.pristine);
        if (got) fprintf(stderr, "akrun: message %d: %zu lines\n", n, std::min<size_t>(lines.size(), size_t(msgtext::kMaxLines)));
        else fprintf(stderr, "akrun: message %d: too long for its room\n", n);
    }
    if (arena_check > 0) {
        int n = 0, crawl = 0, low = 0, un = 0, trap = 0, fixed = 0, bad = 0;
        for (int narrow = 0; narrow < 2; narrow++)
            for (int sd = 0; sd < arena_check; sd++) {
                game::miracle::arena_narrow = narrow;
                std::vector<uint8_t> r = g.pristine;
                game::miracle::Stage st;
                std::string e;
                if (!game::miracle::make_stage(r, uint32_t(sd), sd % 7, &st, &e, true)) {
                    printf("arena %d: %s\n", sd, e.c_str());
                    continue;
                }
                n++;
                if (getenv("AK_CHECK_HASH")) {
                    uint64_t h = 0xcbf29ce484222325ull;
                    for (uint8_t b : r) h = (h ^ b) * 0x100000001b3ull;
                    printf("hash: arena %d%s: %016llx\n", sd, narrow ? " 4:3" : "", (unsigned long long)h);
                }
                const game::miracle::Flow& f = st.flow;
                const int C2 = st.cols8 / 2, R2 = C2 ? int(st.blocks.size()) / C2 : 0;
                crawl += f.crawl, low += f.low, un += f.unreached, trap += f.trap, fixed += f.fixed;
                bad += (f.crawl || f.unreached || f.trap) ? 1 : 0;
                if (getenv("AK_CHECK_LIST") && (f.crawl || f.unreached || f.trap || (getenv("AK_CHECK_FIXED") && f.fixed))) {
                    std::string w;
                    for (int at : f.unreached_at) w += " u" + std::to_string(at / C2) + "," + std::to_string(at % C2);
                    for (int at : f.crawl_at) w += " c" + std::to_string(at / C2) + "," + std::to_string(at % C2);
                    for (int at : f.trap_at) w += " t" + std::to_string(at / C2) + "," + std::to_string(at % C2);
                    printf("arena %d%s (level %d): crawl %d, unreached %d, traps %d, %d blocks taken out:%s\n", sd, narrow ? " 4:3" : "", st.level, f.crawl, f.unreached,
                           f.trap, f.fixed, w.c_str());
                }
                if (const char* m = getenv("AK_CHECK_MAP"); m && atoi(m) == sd && narrow == (getenv("AK_CHECK_43") ? 1 : 0))
                    for (int rr = 0; rr < R2; rr++) {
                        for (int cc = 0; cc < C2; cc++) {
                            const bool so = st.solid8[size_t(2 * rr) * size_t(st.cols8) + size_t(2 * cc)] || st.solid8[size_t(2 * rr) * size_t(st.cols8) + size_t(2 * cc + 1)];
                            putchar(so ? (size_t(rr * C2 + cc) < f.seen.size() && f.seen[size_t(rr * C2 + cc)] ? 'o' : '#') : '.');
                        }
                        putchar('\n');
                    }
            }
        printf("%d arenas: crawl gaps %d, low roofs %d, unreached %d, traps %d (%d arenas with any), %d blocks taken out\n", n, crawl, low, un, trap, bad, fixed);
        return 0;
    }
    if (miracle_check > 0) {
        int bad = 0, plain = 0, n = 0, chk_float = 0, chk_float_st = 0, chk_cut = 0, chk_cut_st = 0, chk_carve = 0, chk_carve_st = 0, chk_traps = 0, chk_traps_st = 0, chk_low = 0, chk_low_st = 0, chk_blocked = 0, chk_holes = 0, chk_holes_st = 0, chk_wholes = 0, chk_wholes_st = 0, chk_high = 0, chk_high_st = 0, chk_water = 0, chk_water_en = 0, chk_water_few = 0, chk_buried = 0, chk_buried_st = 0;
        int chk_onbox = 0, chk_onbox_st = 0;
        int n_castles[2] = {};
        int chk_frogs[2] = {}, chk_items[2] = {}, chk_wshort[2] = {}, chk_wbox[2] = {};
        int chk_spk_runs[2] = {}, chk_spk_rooms[2] = {}, chk_way_rooms[2] = {};
        int chk_empty[2] = {}, chk_empty_st[2] = {}, chk_weed = 0, chk_weed_st = 0;
        int chk_wfill = 0, chk_wfill_st = 0, chk_wdrop = 0, chk_wdrop_st = 0;
        std::map<int, int> castles_in, castle_at;
        double land_n[13] = {}, land_scr[13] = {}, land_en[13] = {}, land_feat[13] = {};
        auto tally = [&](const game::miracle::Stage& s, int sd, const char* what, int st) {
            if (!s.water && !s.castle && s.screens > 3 && st >= 0 && st < 13 && s.route.empty())
                land_n[st]++, land_scr[st] += s.screens, land_en[st] += s.enemies, land_feat[st] += s.joins;
            chk_float += s.floating, chk_cut += s.cut, chk_carve += s.carved, chk_traps += s.traps, chk_traps_st += s.traps > 0, chk_low += s.low_steps, chk_low_st += s.low_steps > 0, chk_blocked += s.blocked, chk_holes += s.holes, chk_holes_st += s.holes > 0;
            chk_wholes += s.water_holes, chk_wholes_st += s.water_holes > 0;
            if (s.water_holes && getenv("AK_CHECK_HOLES")) printf("water hole: seed %d %s %d: %d columns, first %s (level %d)\n", sd, what, st + 1, s.water_holes, s.first_water_hole.c_str(), s.level);
            if (s.holes && getenv("AK_CHECK_HOLES")) printf("hole: seed %d %s %d: %d columns, first %s (level %d castle %d)\n", sd, what, st + 1, s.holes, s.first_hole.c_str(), s.level, s.castle);
            chk_high += s.high, chk_high_st += s.high > 0;
            if (s.high && getenv("AK_CHECK_HIGH")) printf("high: seed %d %s %d: %d, first %s (level %d)\n", sd, what, st + 1, s.high, s.first_high.c_str(), s.level);
            if (s.carved) chk_carve_st++;
            if (s.floating) chk_float_st++;
            chk_buried += s.buried, chk_buried_st += s.buried > 0;
            chk_onbox += s.on_box, chk_onbox_st += s.on_box > 0;
            if (s.castle && s.route.size()) {
                const int fi = s.castle == 16 ? 1 : 0;
                n_castles[fi]++;
                chk_frogs[fi] += s.frogs, chk_items[fi] += s.items, chk_wshort[fi] += s.walk_short, chk_wbox[fi] += s.walk_box;
                chk_spk_runs[fi] += s.spike_runs, chk_spk_rooms[fi] += s.spike_rooms, chk_way_rooms[fi] += s.way_rooms;
                chk_empty[fi] += s.empty_rooms, chk_empty_st[fi] += s.empty_rooms > 0, chk_weed += s.dry_weed, chk_weed_st += s.dry_weed > 0;
            }
            if (s.floating && getenv("AK_CHECK_FLOATS")) printf("floating: seed %d %s %d (level %d): %d: %s\n", sd, what, st + 1, s.level, s.floating, s.floating_at.c_str());
            if (s.on_box && getenv("AK_CHECK_ONBOX")) printf("on a box: seed %d %s %d (level %d): %d: %s\n", sd, what, st + 1, s.level, s.on_box, s.first_on_box.c_str());
            chk_wfill += s.walker_fills, chk_wfill_st += s.walker_fills > 0, chk_wdrop += s.walker_drops, chk_wdrop_st += s.walker_drops > 0;
            if (st >= 0 && st < 12 && s.castle == 11 && s.route.size()) castles_in[sd]++, castle_at[st]++;
            if (s.buried && getenv("AK_CHECK_BURIED")) printf("buried: seed %d %s %d: %d, first %s (level %d)\n", sd, what, st + 1, s.buried, s.first_buried.c_str(), s.level);
            if (s.cut) chk_cut_st++;
            if (s.water) {
                chk_water++, chk_water_en += s.enemies;
                if (s.enemies < 6) chk_water_few++;
                if (getenv("AK_CHECK_WATER")) printf("seed %d %s %d: under water (lake %d), %d creatures: %s%s\n", sd, what, st + 1, s.water, s.enemies, s.kinds.c_str(), s.octopus ? " octopus" : "");
            }
            if (getenv("AK_CHECK_LIST") && (s.floating || s.cut || s.carved))
                printf("seed %d %s %d: floating %d (%s), cut %d (%s), carved %d, blocked %d, %s\n", sd, what, st + 1, s.floating, s.first_floating.c_str(), s.cut,
                       s.first_cut.c_str(), s.carved, s.blocked, s.summary.c_str());
        };
        const bool timed = getenv("AK_CHECK_TIME") != nullptr;
        std::vector<double> took;
        double worst = 0;
        std::string worst_at;
        auto timing = [&](std::chrono::steady_clock::time_point t0, int sd, const char* what, int st, const game::miracle::Stage& s,
                          const std::vector<uint8_t>& made) {
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (getenv("AK_CHECK_HASH")) {
                uint64_t h = 0xcbf29ce484222325ull;
                for (uint8_t b : made) h = (h ^ b) * 0x100000001b3ull;
                printf("hash: seed %d %s %d: %016llx %s\n", sd, what, st + 1, (unsigned long long)h, s.summary.c_str());
            }
            took.push_back(ms);
            if (ms > worst) worst = ms, worst_at = "seed " + std::to_string(sd) + " " + what + " " + std::to_string(st + 1) + " (level " + std::to_string(s.level) + (s.water ? ", under water" : "") + ")";
            if (getenv("AK_CHECK_TIME_LIST")) printf("time: seed %d %s %d: %.2f ms (level %d%s)\n", sd, what, st + 1, ms, s.level, s.water ? ", water" : "");
        };
        const int run_len = getenv("AK_CHECK_LEN") ? std::clamp(atoi(getenv("AK_CHECK_LEN")), 1, 120) : 12;
        const int seed0 = getenv("AK_CHECK_FROM") ? atoi(getenv("AK_CHECK_FROM")) : 0;
        std::map<std::string, std::pair<int, int>> by_kind;
        int stray_n = 0, stray_stages = 0;
        int respawn_n = 0, respawn_stages = 0;
        int unwinnable = 0, trapped = 0, tight = 0, inside_n = 0, inside_stages = 0, walkers = 0, walk_stuck = 0, walk_sunk = 0, walk_stages = 0;
        std::set<std::pair<uint64_t, uint32_t>> seam_ref;
        std::map<uint64_t, int> seam_open;
        std::map<uint64_t, int> seam_look;
        std::map<int, std::pair<long, long>> seam_by;
        std::map<int, int> seam_stages;
        long seam_bad = 0, seam_all = 0;
        int seam_stages_n = 0, seam_listed = 0;
        const int seam_list = getenv("AK_CHECK_SEAMS") ? atoi(getenv("AK_CHECK_SEAMS")) : 0;
        auto seam_lookof = [](const std::vector<uint8_t>& rom_, int L) {
            auto w = [&](size_t o) { return uint64_t(rom_[o] | (rom_[o + 1] << 8)); };
            return (w(sym::rom_tilesetLoadersPointers + 2 * size_t(L - 1)) << 32) | (w(sym::rom_levelMainTilesetPointers + 2 * size_t(L - 1)) << 16);
        };
        auto seam_key = [](uint64_t look, uint16_t a, uint16_t b) { return std::make_pair(look, (uint32_t(a & 0x1fff) << 16) | uint32_t(b & 0x1fff)); };
        auto seam_tiles = [](const game::miracle::StageDump& d, auto&& fn) {
            for (int y = 0; y < d.R; y++)
                for (int x = 0; x + 1 < d.C; x++) {
                    const int a = d.b[size_t(y * d.C + x)], b = d.b[size_t(y * d.C + x + 1)];
                    if (a < 0 || b < 0) continue;
                    for (int t = 0; t < 2; t++) fn(2 * y + t, 2 * x + 1, d.words[size_t(4 * a + 2 * t + 1)], d.words[size_t(4 * b + 2 * t)]);
                }
        };
        auto dump_file = [&](const game::miracle::StageDump& d, const std::string& name, int L) {
            const char* dir = getenv("AK_CHECK_DUMP");
            if (!dir || d.words.empty()) return;
            FILE* f = fopen((std::string(dir) + "/" + name + ".txt").c_str(), "w");
            if (!f) return;
            fprintf(f, "level %d kind %s R %d C %d\nwords", L, d.kind.c_str(), d.R, d.C);
            for (uint16_t w : d.words) fprintf(f, " %x", w);
            fprintf(f, "\nmap");
            for (int b : d.b) fprintf(f, " %d", b);
            fprintf(f, "\n");
            for (const auto& l : d.lists) {
                fprintf(f, "list %d %d %d", l.sr, l.sc, l.list);
                for (uint8_t x : l.raw) fprintf(f, " %d", x);
                fprintf(f, "\n");
            }
            fclose(f);
        };
        {
            std::map<uint64_t, std::map<int, int>> opens;
            for (int L = 1; L <= 17; L++) {
                game::miracle::StageDump d;
                game::miracle::Stage s;
                s.level = L, s.castle = L;
                game::miracle::stage_dump = &d;
                game::miracle::check_stage(g.pristine, s);
                game::miracle::stage_dump = nullptr;
                dump_file(d, "own_" + std::to_string(L), L);
                if (d.words.empty()) continue;
                const uint64_t lk = seam_lookof(g.pristine, L);
                seam_look.emplace(lk, L);
                for (int b : d.b)
                    if (b >= 0)
                        for (int t = 0; t < 4; t++)
                            if (!(d.words[size_t(4 * b + t)] & 0x8000)) opens[lk][d.words[size_t(4 * b + t)] & 0x1fff]++;
                for (int y = 0; y < d.R; y++)
                    for (int x = 0; x < d.C; x++) {
                        const int b = d.b[size_t(y * d.C + x)];
                        if (b < 0) continue;
                        for (int t = 0; t < 2; t++) seam_ref.insert(seam_key(lk, d.words[size_t(4 * b + 2 * t)], d.words[size_t(4 * b + 2 * t + 1)]));
                    }
                seam_tiles(d, [&](int, int, uint16_t a, uint16_t b) { seam_ref.insert(seam_key(lk, a, b)); });
            }
            for (auto& [lk, m] : opens) {
                int best = -1, bn = 0;
                for (auto& [t, k] : m)
                    if (k > bn) best = t, bn = k;
                seam_open[lk] = best;
            }
        }
        auto seams = [&](const game::miracle::StageDump& d, const std::vector<uint8_t>& rom_made, int L, int sd, const char* what, int st) {
            const uint64_t lk = seam_lookof(rom_made, L);
            const int open = seam_open.count(lk) ? seam_open[lk] : -1;
            const int look = seam_look.count(lk) ? seam_look[lk] : 0;
            long bad = 0;
            seam_tiles(d, [&](int y8, int x8, uint16_t a, uint16_t b) {
                if ((a & 0x8000) || (b & 0x8000) || ((a >> 13) & 3) > 1 || ((b >> 13) & 3) > 1 || ((a & 0x1fff) == open && (b & 0x1fff) == open)) return;
                seam_all++, seam_by[look].first++;
                if (seam_ref.count(seam_key(lk, a, b))) return;
                for (int f = 0; f < 4; f++)
                    if (seam_ref.count(seam_key(lk, uint16_t(b ^ (f & 1 ? 0x200 : 0)), uint16_t(a ^ (f & 2 ? 0x200 : 0))))) return;
                bad++, seam_by[look].second++;
                if (seam_listed < seam_list)
                    seam_listed++, printf("seam: seed %d %s %d (look %d): screen %d,%d tile col %d row %d: %04x | %04x (blocks %02x %02x)\n", sd, what, st + 1, look, y8 / 24,
                                          x8 / 32, x8 % 32, y8 % 24, a & 0x1fff, b & 0x1fff, d.b[size_t(y8 / 2 * d.C + x8 / 2)], d.b[size_t(y8 / 2 * d.C + x8 / 2 + 1)]);
            });
            seam_bad += bad, seam_stages_n += bad > 0, seam_stages[look] += bad > 0;
        };
        auto verify = [&](const std::vector<uint8_t>& rom_made, const game::miracle::Stage& s, int sd, const char* what, int st) {
            game::miracle::StageDump dump;
            game::miracle::stage_dump = &dump;
            const game::miracle::Verdict vd = game::miracle::check_stage(rom_made, s);
            game::miracle::stage_dump = nullptr;
            dump_file(dump, "s" + std::to_string(sd) + "_" + what + "_" + std::to_string(st + 1), s.level);
            if (!dump.words.empty()) seams(dump, rom_made, s.level, sd, what, st);
            if (getenv("AK_CHECK_THINGS"))
                for (const auto& t : dump.things)
                    printf("thing: seed %d %s %d level %d screen %d,%d kind %02x x %d y %d\n", sd, what, st + 1, s.level, t.sr, t.sc, t.kind, t.x, t.y);
            auto& k = by_kind[vd.kind];
            if (const char* lk = getenv("AK_LIST_KIND"); lk && vd.kind == lk) printf("kind %s: seed %d %s %d (level %d): %s\n", lk, sd, what, st + 1, s.level, s.summary.c_str());
            k.first++;
            tight += vd.tight, trapped += vd.trap;
            walkers += vd.walkers, walk_stuck += vd.walker_stuck, walk_sunk += vd.walker_sunk, walk_stages += (vd.walker_stuck + vd.walker_sunk) > 0;
            if ((vd.walker_stuck || vd.walker_sunk) && getenv("AK_CHECK_WALKERS"))
                printf("walkers: seed %d %s %d (level %d): %d stuck, %d sunk:%s\n", sd, what, st + 1, s.level, vd.walker_stuck, vd.walker_sunk, vd.walker_at.c_str());
            if (vd.respawn_bad) {
                respawn_n += vd.respawn_bad, respawn_stages++;
                if (getenv("AK_CHECK_RESPAWN")) printf("respawn trap: seed %d %s %d (%s, level %d): %d:%s\n", sd, what, st + 1, vd.kind.c_str(), s.level, vd.respawn_bad, vd.respawn_at.c_str());
            }
            if (vd.stray_ends) {
                stray_n += vd.stray_ends, stray_stages++;
                printf("end away from the end: seed %d %s %d (%s, level %d): %d:%s\n", sd, what, st + 1, vd.kind.c_str(), s.level, vd.stray_ends, vd.stray_at.c_str());
            }
            if (vd.inside) {
                inside_n += vd.inside, inside_stages++;
                if (getenv("AK_CHECK_INSIDE")) printf("inside blocks: seed %d %s %d (%s, level %d): %d:%s\n", sd, what, st + 1, vd.kind.c_str(), s.level, vd.inside, vd.inside_at.c_str());
            }
            if (getenv("AK_CHECK_KINDS")) printf("kind: seed %d stage %d %s level %d\n", sd, st + 1, vd.kind.c_str(), s.level);
            if (!vd.ok)
                k.second++, unwinnable++,
                    printf("not winnable: seed %d %s %d (%s, level %d): %s (%s)\n", sd, what, st + 1, vd.kind.c_str(), s.level, vd.why.c_str(), s.summary.c_str());
        };
        if (getenv("AK_CHECK_INSIDE_OG"))
            for (int L = 1; L <= 17; L++) {
                game::miracle::Stage s;
                s.level = L, s.castle = L == 11 || L == 16 ? L : 0, s.water = L == 3 || L == 5 ? L : 0, s.boat_width = L == 9 ? 3 : 0;
                game::miracle::StageDump dump;
                game::miracle::stage_dump = &dump;
                const game::miracle::Verdict vd = game::miracle::check_stage(g.pristine, s);
                game::miracle::stage_dump = nullptr;
                if (getenv("AK_CHECK_THINGS"))
                    for (const auto& t : dump.things)
                        printf("thing: seed -1 own 0 level %d screen %d,%d kind %02x x %d y %d\n", L, t.sr, t.sc, t.kind, t.x, t.y);
                printf("own level %d (%s): %d inside:%s; walkers %d, stuck %d, sunk %d:%s\n", L, vd.kind.c_str(), vd.inside, vd.inside_at.c_str(), vd.walkers, vd.walker_stuck, vd.walker_sunk, vd.walker_at.c_str());
                printf("own level %d (%s): respawn traps %d:%s\n", L, vd.kind.c_str(), vd.respawn_bad, vd.respawn_at.c_str());
            }
        for (int sd = seed0; sd < seed0 + miracle_check; sd++)
            for (int st = 0; st < run_len; st++) {
                static const int only = getenv("AK_CHECK_STAGE") ? atoi(getenv("AK_CHECK_STAGE")) : -1;
                if (only >= 0 && st != only && !(only == run_len && st == run_len - 1)) continue;
                const auto t0 = std::chrono::steady_clock::now();
                std::vector<uint8_t> r = g.pristine;
                game::miracle::Stage s;
                std::string e;
                n += only != run_len;
                const int il = game::miracle::interlude_level(uint32_t(sd), st);
                const bool made = only == run_len || game::miracle::make_stage(r, uint32_t(sd), st, &s, &e, false, il);
                if (timed) timing(t0, sd, "stage", st, s, r);
                if (!made) {
                    bad++, printf("seed %d stage %d: %s\n", sd, st + 1, e.c_str());
                } else if (only != run_len) {
                    tally(s, sd, "stage", st);
                    verify(r, s, sd, "stage", st);
                    if (s.joins == 0) plain++, printf("seed %d stage %d: the level as it is (%s)\n", sd, st + 1, s.summary.c_str());
                    else if (sd < 2) printf("seed %d stage %d: %s%s\n", sd, st + 1, il ? "under water, " : "", s.summary.c_str());
                }
                if (st == run_len - 1) {
                    const auto t1 = std::chrono::steady_clock::now();
                    std::vector<uint8_t> r2 = g.pristine;
                    game::miracle::Stage s2;
                    n++;
                    const bool made2 = game::miracle::make_stage(r2, uint32_t(sd), run_len, &s2, &e, false, 0, true);
                    if (timed) timing(t1, sd, "finale", 12, s2, r2);
                    if (!made2) {
                        bad++, printf("seed %d finale: %s\n", sd, e.c_str());
                    } else {
                        tally(s2, sd, "finale", 12);
                        verify(r2, s2, sd, "finale", run_len);
                        if (sd < 2) printf("seed %d finale: %s\n", sd, s2.summary.c_str());
                    }
                }
            }
        printf("%d stages: %d failed, %d the level as it is\n", n, bad, plain);
        printf("winnable (checked as written, Alex's moves): %d of %d not;", unwinnable, n - bad);
        for (const auto& [kind, c] : by_kind) printf(" %s %d/%d", kind.c_str(), c.first - c.second, c.first);
        printf("; %d of them for a place to fall into and not get out of; %d swum or flown only through one-block gaps\n", trapped, tight);
        printf("ends away from the stage's end (the rice ball, Janken, Namui's old man): %d in %d stages\n", stray_n, stray_stages);
        printf("respawn traps (scrolls where a life lost's respawn leaves Alex in a block, on lava or nowhere; AK_CHECK_RESPAWN=1 lists): %d in %d stages\n", respawn_n, respawn_stages);
        printf("inside blocks at the start: %d things in %d stages (AK_CHECK_INSIDE=1 lists them)\n", inside_n, inside_stages);
        printf("green walkers ($54) played out: %d, stuck %d, standing in blocks %d, in %d stages (AK_CHECK_WALKERS=1 lists them)\n", walkers, walk_stuck, walk_sunk, walk_stages);
        printf("green walkers stuck as made (make_stage played them out): trap blocks filled %d (in %d stages), walkers taken out %d (in %d stages) (AK_NOTCH_DEBUG=1 lists them)\n", chk_wfill, chk_wfill_st, chk_wdrop, chk_wdrop_st);
        printf("scenery seams (tiles side by side, not solid, that the game's own levels never have): %ld of %ld in %d stages (AK_CHECK_SEAMS=N lists N); by look:", seam_bad,
               seam_all, seam_stages_n);
        for (auto& [lk, c] : seam_by) printf(" %d: %ld/%ld (%d stages)", lk, c.second, c.first, seam_stages[lk]);
        printf("\n");
        if (timed && !took.empty()) {
            std::vector<double> t = took;
            std::sort(t.begin(), t.end());
            double sum = 0;
            for (double x : t) sum += x;
            printf("making a stage: mean %.2f ms, p50 %.2f, p99 %.2f, max %.2f (%s)\n", sum / double(t.size()), t[t.size() / 2],
                   t[std::min(t.size() - 1, t.size() * 99 / 100)], t.back(), worst_at.c_str());
        }
        printf("boxes and bags out of reach on foot: %d in %d stages\n", chk_high, chk_high_st);
        printf("standing in a block (buried): %d enemies in %d stages\n", chk_buried, chk_buried_st);
        printf("castle rooms with no creature (on the way and side rooms; AK_CHECK_EMPTY=1 lists them): mid castles %d in %d stages, finales %d in %d\n", chk_empty[0], chk_empty_st[0], chk_empty[1], chk_empty_st[1]);
        printf("castle floor spikes (runs on the floors of rooms on the way): mid castles %d runs, %d of %d rooms with any (%.2f a room); finales %d runs, %d of %d rooms (%.2f a room)\n",
               chk_spk_runs[0], chk_spk_rooms[0], chk_way_rooms[0], chk_way_rooms[0] ? double(chk_spk_runs[0]) / chk_way_rooms[0] : 0.0,
               chk_spk_runs[1], chk_spk_rooms[1], chk_way_rooms[1], chk_way_rooms[1] ? double(chk_spk_runs[1]) / chk_way_rooms[1] : 0.0);
        printf("castle jumping frogs: mid castles %d (%.2f a castle), finales %d (%.2f a castle)\n", chk_frogs[0], chk_frogs[0] / double(std::max(1, n_castles[0])), chk_frogs[1], chk_frogs[1] / double(std::max(1, n_castles[1])));
        printf("castle walkers on a run under three blocks / on a box (AK_CHECK_WALKRUN=1 lists them): mid castles %d / %d, finales %d / %d\n", chk_wshort[0], chk_wbox[0], chk_wshort[1], chk_wbox[1]);
        printf("castle items (0x52) lying about: mid castles %d, finales %d\n", chk_items[0], chk_items[1]);
        printf("castle weed ($2C) out of the water (AK_CHECK_WEED=1 lists them): %d in %d stages\n", chk_weed, chk_weed_st);
        printf("standing on a box or rock the fist breaks (on nothing once it's broken): %d enemies in %d stages (AK_CHECK_ONBOX=1 lists them)\n", chk_onbox, chk_onbox_st);
        {
            int hist[4] = {};
            for (auto& kv : castles_in) hist[std::min(3, kv.second)]++;
            hist[0] = 0;
            printf("castles at stage:");
            for (auto& kv : castle_at) printf(" %d: %d", kv.first + 1, kv.second);
            printf("\n");
            printf("castles in the first twelve stages: one in %d runs, two in %d, three or more in %d (runs with castles: %zu)\n", hist[1], hist[2], hist[3], castles_in.size());
        }
        printf("holes out the bottom (nothing deadly under them): %d columns in %d stages\n", chk_holes, chk_holes_st);
        printf("under water, the bed open at the bottom: %d columns in %d stages\n", chk_wholes, chk_wholes_st);
        printf("checks: %d enemies standing on nothing (in %d stages), %d scenery left hanging (in %d stages), %d ways carved (in %d stages), %d places to fall into and not get out of opened (in %d stages), %d stages blocked\n",
               chk_float, chk_float_st, chk_cut, chk_cut_st, chk_carve, chk_carve_st, chk_traps, chk_traps_st, chk_blocked);
        printf("steps up and pits under a low roof opened: %d (in %d stages)\n", chk_low, chk_low_st);
        printf("under water: %d stages, %.1f creatures each, %d with fewer than 6\n", chk_water, chk_water ? double(chk_water_en) / chk_water : 0.0, chk_water_few);
        printf("on land, by stage: screens / enemies a screen / features\n");
        for (int st = 0; st < 13; st++)
            if (land_n[st] > 0)
                printf("  stage %2d: %4.1f / %.2f / %4.1f  (%d stages)\n", st + 1, land_scr[st] / land_n[st], land_en[st] / std::max(1.0, land_scr[st]),
                       land_feat[st] / land_n[st], int(land_n[st]));
        return bad || unwinnable || stray_n ? 1 : 0;
    }
    if (miracle_seed >= 0) {
        game::Game::RunOptions ro;
        if (run_length > 0) ro.length = run_length;
        g.start_run(uint32_t(miracle_seed), true, ro), g.run.first = miracle_from, g.stage_ahead(miracle_from);
    }
    g.options.front_menu = front_menu;
    g.options.shadows = (use_gl || bench) && fx != 0;
    if (getenv("AK_NO_HUD")) g.options.hud = false, g.show_timer = false;
    if (getenv("AK_NO_TIMER")) g.show_timer = false;
#ifdef AK_EGL
    if (getenv("AK_HUD_ROUND")) hud_round = true;
#endif
    if (getenv("AK_43")) g.options.widescreen = false;
    if (getenv("AK_NO_SEED")) g.options.show_seed = false;
    if (const char* e = getenv("AK_FM"); e && atoi(e)) g.set_fm(true);
    if (const char* e = getenv("AK_FOOD")) g.food = atoi(e);
    if (const char* e = getenv("AK_FOOD_DIR")) g.food_dir = e;
    if (const char* e = getenv("AK_FOOD_FROM")) {
        std::vector<uint8_t> other;
        bool burger = false;
        if (game::read_file(e, other)) {
            const bool kept = g.keep_food(other, &burger);
            fprintf(stderr, "akrun: food from %s: %s, %s\n", e, burger ? "a hamburger" : "a rice ball", kept ? "kept (new)" : "not new");
        }
    }
    if (arena_seed >= 0) {
        game::arena::Who who[4];
        for (int i = 0; i < 4; i++) {
            const char c = i < int(arena_who.size()) ? arena_who[size_t(i)] : '-';
            who[i] = c == 'H' ? game::arena::Who::Human : c == 'C' ? game::arena::Who::Cpu : game::arena::Who::Off;
        }
        g.arena.log = arena_log;
        if (const char* e = getenv("AK_HUD_STYLE")) g.arena.hud_style = atoi(e);
        if (getenv("AK_ARENA_ENEMIES")) g.arena.enemies = true;
        if (const char* e = getenv("AK_ARENA_TARGET")) g.arena.target = atoi(e);
        if (const char* e = getenv("AK_ARENA_LIVES")) g.arena.lives = std::clamp(atoi(e), 1, 9);
        if (const char* e = getenv("AK_ARENA_CPU")) g.arena.cpu_level = std::clamp(atoi(e), 0, 2);
        if (const char* e = getenv("AK_ARENA_CPU_EACH"))
            sscanf(e, "%d,%d,%d,%d", &g.arena.cpu_each[0], &g.arena.cpu_each[1], &g.arena.cpu_each[2], &g.arena.cpu_each[3]);
        if (const char* e = getenv("AK_ARENA_TIME")) g.arena.time_limit = atoi(e), g.arena.lives = 3;
        if (const char* e = getenv("AK_ARENA_STAGE")) g.arena.stage = atoi(e);
        if (const char* e = getenv("AK_ARENA_TEAMS")) g.arena.teams = atoi(e);
        g.arena.showcase = arena_showcase ? 1 : 0;
        g.arena.start_ride = arena_ride;
        g.arena.narrow = !g.options.widescreen;
        if (!g.start_arena(uint32_t(arena_seed), who, &err)) {
            fprintf(stderr, "akrun: %s\n", err.c_str());
            return 1;
        }
    }
    render::ArtPack art;
    if (!art_path.empty()) {
        if (!art.load(art_path, &err)) {
            fprintf(stderr, "akrun: %s\n", err.c_str());
            return 1;
        }
        if (const int d = render::sky_table_differs(art); d >= 0)
            fprintf(stderr, "akrun: render/skies.h and the pack differ at stage %d, colour 0x%02x (a backdrop added or taken out: the table wants its bit)\n", d / 64, d % 64);
        g.options.art = &art;
        st_mark("the art pack");
        fprintf(stderr, "akrun: art pack: %zu tiles%s\n", art.tiles(), art.has_remap() ? ", a palette" : "");
    }
    std::unique_ptr<game::Game> ref;
    if (engine_lock) {
        ref = std::make_unique<game::Game>();
        ref->engine = 0;
        ref->load(rom, &err);
    } else if (lock) {
        ref = std::make_unique<game::Game>();
        ref->use_rec = false;
        ref->load(rom, &err);
        ref->m.run_cpu = rt::run_interp_blocks;
    }

#ifdef AK_EGL
    Egl egl;
    render::Renderer ren;
    render::Renderer::pass_timer_allowed = true;
    std::unique_ptr<gfx::Device> dev;
    gfx::Texture* target = nullptr;
    if (use_gl) {
        if (gfx_name == "sdlgpu") {
#ifdef AK_SDLGPU
            if (!SDL_Init(SDL_INIT_VIDEO)) SDL_Init(0);
#endif
            dev.reset(gfx::make_sdlgpu_device(nullptr, getenv("AK_GFX"), false, &err));
        } else if (egl.init(&err)) {
            dev.reset(gfx::make_gl_device(&err));
        }
        st_mark("the device");
        if (!dev || !ren.init(dev.get(), &err)) {
            fprintf(stderr, "akrun: %s\n", err.c_str());
            return 1;
        }
        st_mark("Renderer::init");
        fprintf(stderr, "akrun: graphics %s\n", dev->driver());
        {
            static uint8_t font[64 * 8];
            if (render::rom_text_font(g.m.rom, font)) ren.set_rom_font(font, font + 16 * 8);
        }
        if (!shader_path.empty()) {
            int index = -1;
            for (int i = 0; i < render::kBuiltinShaderCount; i++)
                if (shader_path == render::kBuiltinShaders[i].name) index = i;
            if (index < 0 || !ren.set_shader(index, &err)) {
                fprintf(stderr, "akrun: shader %s: %s\n", shader_path.c_str(), index < 0 ? "no such shader" : err.c_str());
                return 1;
            }
        }
        target = dev->texture(win_w, win_h, gfx::Format::RGBA8, gfx::kTarget | gfx::kSampled);
    }
#else
    if (use_gl) {
        fprintf(stderr, "akrun: built without EGL\n");
        return 2;
    }
#endif

    double bench_total = 0, bench_max = 0;
    int bench_n = 0;
    FILE* bench_csv = nullptr;
    if (const char* e = getenv("AK_BENCH_CSV"); e && bench) {
        bench_csv = fopen(e, "w");
        render::prof::g.on = true;
        render::prof::g.cpu = getenv("AK_BENCH_CPU") != nullptr;
    }
    double bench_game_ms = 0;
    uint64_t bench_prof0[render::prof::kN] = {};
#ifdef AK_EGL
#endif
    FILE* vpipe = nullptr;
    FILE* trace = trace_path.empty() ? nullptr : fopen(trace_path.c_str(), "w");
    const auto t0 = std::chrono::steady_clock::now();
    int diverged = -1;
    if (!state_path.empty()) {
        std::string err;
        if (!g.load_state(state_path, &err)) {
            fprintf(stderr, "akrun: %s\n", err.c_str());
            return 1;
        }
        if (ref && !ref->load_state(state_path, &err)) {
            fprintf(stderr, "akrun: %s\n", err.c_str());
            return 1;
        }
    }
    std::vector<uint8_t> movie;
    if (!movie_path.empty() && !game::read_file(movie_path, movie)) {
        fprintf(stderr, "akrun: can't read %s\n", movie_path.c_str());
        return 1;
    }
    for (int f = 0; f < frames; f++) {
        if (reset_at.count(f)) g.reset();
        static bool title_pending = false;
        if (f == title_press && (g.m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 2) {
            title_pending = true;
            g_demo_press = 3;
        } else if (f == title_press || (title_pending && (g.m.ram[sym::v_gameState & 0x1fff] & 0x80) &&
                                        (g.m.ram[sym::v_gameState & 0x1fff] & 0x0f) <= 1)) {
            if (title_pending) fprintf(stderr, "akrun: title back from the demo at frame %d\n", f);
            title_pending = false;
            for (int k = 0; k < 1500; k++) {
                const uint8_t st = g.m.ram[sym::v_gameState & 0x1fff];
                if ((st & 0x0f) > 1 || g.title_opening_done()) break;
                g.m.pad[0] = g.m.pad[1] = 0;
                g.m.pause = false;
                g.m.run_frame();
            }
            g.settle_title_logo();
            if (front_menu < 0) front_menu = 1;
            g.options.front_menu = front_menu;
        }
        if (pick_f >= 0 && f <= pick_f && g.options.front_menu >= 0 && (g.m.ram[sym::v_gameState & 0x1fff] & 0x8f) <= 0x81) {
            g.m.ram[sym::v_introTimer & 0x1fff] = 0xd0;
            g.m.ram[(sym::v_introTimer + 1) & 0x1fff] = 0x01;
        }
        if (f == pick_f) {
            if (pick_m == 0) g.end_run(), pick_inject = 4;
            if (pick_m == 1) g.start_run(pick_seed, false, game::Game::RunOptions{}), pick_inject = 4;
            if (pick_m == 2) {
                game::arena::Who who[4] = {game::arena::Who::Cpu, game::arena::Who::Cpu, game::arena::Who::Cpu, game::arena::Who::Cpu};
                if (!g.start_arena(pick_seed, who, &err)) fprintf(stderr, "akrun: %s\n", err.c_str());
            }
            g.options.front_menu = front_menu = -1;
        }
        static const int inv_to = getenv("AK_INVINCIBLE_TO") ? atoi(getenv("AK_INVINCIBLE_TO")) : -1;
        if (invincible && inv_to >= 0 && f >= inv_to) {
            invincible = false;
            g.m.ram[sym::v_invincibilityTimer & 0x1fff] = 1;
            g.m.ram[(sym::v_invincibilityTimer + 1) & 0x1fff] = 0;
        }
        if (invincible && (g.m.ram[sym::v_gameState & 0x1fff] & 0x0f) >= 3) {
            if (g.m.ram[sym::v_alexActionState & 0x1fff] == 0) g.m.ram[sym::v_alexActionState & 0x1fff] = 2;
            g.m.ram[sym::v_invincibilityTimer & 0x1fff] = 0xff;
            g.m.ram[(sym::v_invincibilityTimer + 1) & 0x1fff] = 0x7f;
            g.m.ram[sym::v_lives & 0x1fff] = 3;
        }
        if (static const char* fs = getenv("AK_FRONT_SEQ"); fs)
            for (const char* q = fs; *q;) {
                int ff = 0, mm = 0, used = 0;
                if (sscanf(q, "%d:%d%n", &ff, &mm, &used) != 2) break;
                if (ff == f) g.options.front_menu = mm;
                q += used;
                if (*q == ',') q++;
            }
        if (static const bool sl = getenv("AK_SOUND_LOG") != nullptr; sl) {
            g.m.watch_ram = sym::v_soundControl;
            for (uint8_t h : g.m.watch_hits) printf("sound %d %02x\n", f, h);
            g.m.watch_hits.clear();
        }
        for (const Poke& k : pokes)
            if (f >= k.frame && f < k.frame + k.n) {
                g.m.ram[k.addr & 0x1fff] = k.val;
                if (ref) ref->m.ram[k.addr & 0x1fff] = k.val;
            }
        if (f == ride_tiles)
            for (sms::Machine* mm : {&g.m, ref ? &ref->m : nullptr})
                if (mm && sym::rom__DATA_1D429_ + 0x1C0 <= mm->rom.size()) {
                    memcpy(&mm->vdp.vram[0x2200], &mm->rom[sym::rom__DATA_1DB29_], 0x20);
                    memcpy(&mm->vdp.vram[0x2220], &mm->rom[sym::rom__DATA_1D429_], 0x1C0);
                }
        uint8_t pad = 0;
        bool pause = false;
        for (const Press& p : presses)
            if (f >= p.frame && f < p.frame + p.n) {
                pad |= p.pad;
                pause |= p.pause;
                if (p.ctl) {
                    bool d[Settings::kBinds];
                    for (int b = 0; b < Settings::kBinds; b++) d[b] = (p.ctl >> b) & 1;
                    pad |= controls::bits(d, g.arena.on(), getenv("AK_SWAP") && atoi(getenv("AK_SWAP")));
                }
            }
        if (pick_inject > 0) pad |= sms::kB1, pick_inject--;
        {
            extern int g_demo_press;
            if (g_demo_press > 0) pad |= sms::kB1, g_demo_press--;
        }
        if (const long mi = long(f) - g_mv_off; !movie.empty() && mi >= 0 && size_t(mi) < movie.size()) {
            pad |= movie[size_t(mi)] & 0x3f;
            pause |= (movie[size_t(mi)] & 0x80) != 0;
        }
        if (static const char* wseed = getenv("AK_WANDER"); wseed && size_t(f) >= movie.size() && (g.m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 10) {
            static uint32_t r = uint32_t(strtoul(wseed, nullptr, 10)) * 2654435761u + 1;
            static int left = 0;
            static uint8_t held = 0;
            auto rnd = [&](int n) { r = r * 1664525u + 1013904223u; return int((r >> 8) % uint32_t(n)); };
            if (--left <= 0) {
                const int k = rnd(5);
                held = k < 2 ? sms::kRight : k < 4 ? sms::kLeft : 0;
                left = 40 + rnd(100);
            }
            pad |= held;
            if (rnd(40) == 0) pad |= sms::kB1;
        }
        if (level) {
            static bool set = false;
            if (!set && (g.m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 3) {
                g.m.ram[sym::v_level & 0x1fff] = uint8_t(level);
                set = true;
            }
            g.m.ram[sym::v_lives & 0x1fff] = 3;
        }
        if (art_toggles.count(f) && !art_path.empty()) g.options.art = g.options.art ? nullptr : &art;
        {
            static std::set<int> wt;
            static bool wt_read = false;
            if (!wt_read) {
                wt_read = true;
                if (const char* e = getenv("AK_WIDE_TOGGLE"))
                    for (const char* q = e; *q;) { wt.insert(atoi(q)); while (*q && *q != ',') q++; if (*q) q++; }
            }
            if (wt.count(f)) g.options.widescreen = !g.options.widescreen;
        }
        g.options.shadows = (use_gl || bench) && fx != 0 && g.options.art != nullptr;
        static const bool fb_record = getenv("AK_FB_RECORD") && atoi(getenv("AK_FB_RECORD")) != 0;
        g.m.own_picture = !fb_record;
        bool build = !(fast || (trace == nullptr && video.empty() && !bench && !lock && !getenv("AK_WING_LOG"))) || g.arena.on() || build_worker_live;
        if (!build) {
            auto it = shots.lower_bound(f);
            build = (it != shots.end() && *it - f <= fast_warm) || (!video.empty() && f >= video_from - 2000);
        }
        if (!patch_lock.empty()) engine::configure_patches(patch_lock.c_str());
        static bool built_last = true;
        if (build && !built_last) {
            g.builder.wide.reset();
            if (g.prev) g.prev->valid = false;
            if (g.cur) g.cur->valid = false;
        }
        built_last = build;
        if (build) {
            g.arena_pads[0] = pad;
            const int won0 = g.arena.winner();
            {
                static int rl_a = -1, rl_b = -1;
                static std::vector<uint8_t> rl_d;
                if (rl_a < 0 && getenv("AK_RELOAD")) sscanf(getenv("AK_RELOAD"), "%d:%d", &rl_a, &rl_b);
                if (f == rl_a) g.snapshot(rl_d);
                if (static int la_f = -2; la_f != -1) {
                    static std::string la_path;
                    if (la_f == -2) {
                        la_f = -1;
                        if (const char* e = getenv("AK_LOAD_AT"); e && strchr(e, ':')) la_f = atoi(e), la_path = strchr(e, ':') + 1;
                    }
                    if (f == la_f) {
                        std::string err;
                        if (!g.load_state(la_path, &err)) fprintf(stderr, "load: %s\n", err.c_str());
                    }
                }
                if (f == rl_b && !rl_d.empty()) {
                    std::string err;
                    if (!g.restore(rl_d, &err)) fprintf(stderr, "reload: %s\n", err.c_str());
                    else if (g_r_first != LONG_MIN && !movie.empty()) {
                        g_mv_off = long(f) - long(g.m.vdp.rec.frame) - 1 + g_r_first;
                        if (const long mi = long(f) - g_mv_off; mi >= 0 && size_t(mi) < movie.size())
                            pad = movie[size_t(mi)] & 0x3f, pause = (movie[size_t(mi)] & 0x80) != 0;
                    }
                }
            }
            double rw_ms = 0;
            if (rewinding(f)) {
                const auto r0 = std::chrono::steady_clock::now();
                if (!g.rewind_step(g_rw_k)) fprintf(stderr, "rewind: nothing left at frame %d\n", f);
                else if (build_worker_check && g.cur && g.cur->valid) check_worker().submit(g), check_worker().wait(), check_worker().take(nullptr);
                if (g_rw_every > 0 && g_r_first != LONG_MIN) g_mv_off = long(f) - long(g.m.vdp.rec.frame) + g_r_first;
                rw_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - r0).count();
            } else
                if ((use_gl || getenv("AK_BENCH_VIEW")) && !getenv("AK_FULL_COLS"))
                    g.view_w = int(std::clamp(std::round(192.0f * (g.arena.on() && g.options.widescreen ? std::max(aspect, 16.0f / 9) : g.options.widescreen ? aspect : 4.0f / 3)), 256.0f, float(render::kCanvasW)));
            {
                struct SfxOnly : sms::SoundExtra {
                    void line(const sms::Machine& m, std::vector<int16_t>&, size_t) override {
                        uint8_t mute = 0;
                        for (int h = 0; h < 4; h++) {
                            bool effect = false;
                            for (int k = 0; k < 3; k++) {
                                const uint8_t fl = m.ram[(sym::v_soundEffectsChannels_1_flags + k * 0x20) & 0x1fff];
                                const uint8_t hw = m.ram[(sym::v_soundEffectsChannels_1_flags + k * 0x20 + 1) & 0x1fff];
                                if ((fl & 0x80) && ((hw >> 5) & 3) == h) effect = true;
                            }
                            if (!effect) mute |= uint8_t(1 << h);
                        }
                        psg_mute = mute;
                    }
                };
                static SfxOnly sfx;
                static const bool sfx_only = getenv("AK_SFX_ONLY") != nullptr;
                if (sfx_only && !g.m.sound_extra) g.m.sound_extra = &sfx;
            }
            {
                static const bool cpu = getenv("AK_BENCH_CPU") != nullptr;
                auto cpu_ms = [] {
                    timespec ts;
                    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
                    return double(ts.tv_sec) * 1e3 + double(ts.tv_nsec) / 1e6;
                };
                const double c0 = cpu ? cpu_ms() : 0;
                const auto gf0 = std::chrono::steady_clock::now();
                if (bench_csv) memcpy(bench_prof0, render::prof::g.ns, sizeof bench_prof0);
                if (build_worker_live) g.build = false;
                static const bool rw_app = getenv("AK_REWIND_APP") != nullptr;
                const bool rw_only = (rw_app || g_rw_every > 0) && rewinding(f);
                g_ff_tick = !rw_only && fasting(f) && ff_allowed(g);
                static const bool ff_pic_old = (getenv("AK_FF_PICTURE_OLD") && atoi(getenv("AK_FF_PICTURE_OLD")) != 0) ||
                                               (getenv("AK_FF_EVERY_OLD") && atoi(getenv("AK_FF_EVERY_OLD")) != 0);
                if (g_ff_tick)
                    for (int k = 1; k < ffsound::kSpeed; k++) {
                        const bool b = g.build;
                        if (ff_pic_old) g.build = false;
                        g.frame(uint8_t(pad & 0x3f), 0, pause);
                        g.build = b;
                    }
                if (!rw_only) g.frame(uint8_t(pad & 0x3f), 0, pause);
                if (!rw_only && g_r_first == LONG_MIN) g_r_first = long(g.m.vdp.rec.frame) - (long(f) - g_mv_off);
                g_worker_frame = nullptr, g_worker_fb = nullptr;
                if (build_worker_live) {
                    static std::unique_ptr<game::BuildWorker> bw;
                    static long built = 0, handed = 0;
                    if (!bw) bw = std::make_unique<game::BuildWorker>();
                    const uint32_t* fb = nullptr;
                    if (bw->take(&fb)) built++;
                    if (!bw->busy()) bw->submit(g), handed++;
                    if (f + 1 == frames) {
                        bw->wait();
                        double avg = 0, worst = 0;
                        const int n = bw->took(&avg, &worst);
                        fprintf(stderr, "build worker live: %ld frames, %ld handed over, %ld built; its builds %.2f ms average, %.2f worst (%d)\n",
                                long(f + 1), handed, built + (bw->take(&fb) ? 1 : 0), avg, worst, n);
                    }
                }
                static const int wskip = getenv("AK_WORKER_SKIP") ? std::max(1, atoi(getenv("AK_WORKER_SKIP"))) : 1;
                static const bool wtwo = getenv("AK_WORKER_TWO") && atoi(getenv("AK_WORKER_TWO")) != 0;
                if (build_worker_check && wtwo && build && !rw_only && g.cur && g.cur->valid) {
                    static game::BuildWorker two[2];
                    static long n = 0, bad[12] = {}, any = 0, shown = 0;
                    static const char* const kPart[12] = {"canvas", "atlas", "sprite list", "sprite alpha", "sprite motion", "scroll motion", "numbers", "look", "labels", "hud words", "hud match", "hud rest"};
                    game::BuildWorker& bw = two[f & 1];
                    bw.submit(g), bw.wait();
                    const uint32_t* fb = nullptr;
                    if (const render::Frame* wf = bw.take(&fb)) {
                        const render::Frame& gf = *g.cur;
                        bool d[12] = {};
                        d[0] = memcmp(wf->canvas, gf.canvas, sizeof gf.canvas) != 0 || wf->canvas_hi != gf.canvas_hi;
                        d[1] = memcmp(wf->atlas, gf.atlas, sizeof gf.atlas) != 0 || wf->atlas_hi != gf.atlas_hi;
                        d[2] = wf->sprites.size() != gf.sprites.size();
                        for (size_t i = 0; i < gf.sprites.size() && !d[2]; i++) {
                            const render::Sprite &x = wf->sprites[i], &y = gf.sprites[i];
                            d[2] = x.x != y.x || x.y != y.y || x.tile != y.tile || x.tall != y.tall || x.index != y.index || x.extra != y.extra || x.own16 != y.own16;
                            d[3] = d[3] || x.alpha != y.alpha;
                            d[4] = d[4] || x.dx != y.dx || x.dy != y.dy;
                        }
                        std::vector<uint64_t> pa, pb;
                        frame_hash(*wf, fb, &pa), frame_hash(gf, fb, &pb);
                        for (size_t i = 2; i < pa.size() && i < 9; i++) d[3 + i] = pa[i] != pb[i];
                        bool one = false;
                        for (int i = 0; i < 12; i++) bad[i] += d[i], one = one || (d[i] && i != 4 && i != 5);
                        any += one, n++;
                        if (one && shown < 12 && getenv("AK_WORKER_WHY")) {
                            shown++;
                            fprintf(stderr, "two builders: frame %d state %d differs:", f, g.m.ram[sym::v_gameState & 0x1fff]);
                            for (int i = 0; i < 12; i++) if (d[i]) fprintf(stderr, " %s;", kPart[i]);
                            fprintf(stderr, " sprites %zu/%zu\n", wf->sprites.size(), gf.sprites.size());
                            if (d[2]) {
                                int ex[2] = {0, 0};
                                for (const render::Sprite& x : wf->sprites) ex[0] += x.extra != 0;
                                for (const render::Sprite& x : gf.sprites) ex[1] += x.extra != 0;
                                fprintf(stderr, "two builders:   extra sprites %d/%d;", ex[0], ex[1]);
                                for (size_t i = 0; i < std::min(wf->sprites.size(), gf.sprites.size()); i++) {
                                    const render::Sprite &x = wf->sprites[i], &y = gf.sprites[i];
                                    if (x.x != y.x || x.y != y.y || x.tile != y.tile || x.extra != y.extra || x.index != y.index) {
                                        fprintf(stderr, " first at %zu: (%d,%d tile %d extra %d index %d own16 %d) / (%d,%d tile %d extra %d index %d own16 %d)", i, int(x.x), int(x.y), x.tile, int(x.extra), x.index, int(x.own16), int(y.x), int(y.y), y.tile, int(y.extra), y.index, int(y.own16));
                                        break;
                                    }
                                }
                                fprintf(stderr, "\n");
                            }
                            if (d[7]) fprintf(stderr, "two builders:   look: mix %g/%g tint_mix %g/%g bd_x %g/%g bd_up %g/%g vertical %d/%d by_colour %d/%d bolt %d grade %d tint %d\n", wf->mix, gf.mix, wf->tint_mix, gf.tint_mix,
                                              wf->bd_x, gf.bd_x, wf->bd_up, gf.bd_up, int(wf->bd_vertical), int(gf.bd_vertical), int(wf->by_colour), int(gf.by_colour), memcmp(wf->bolt, gf.bolt, sizeof gf.bolt) != 0,
                                              memcmp(wf->grade_mul, gf.grade_mul, sizeof gf.grade_mul) != 0 || memcmp(wf->grade_add, gf.grade_add, sizeof gf.grade_add) != 0, memcmp(wf->tint_from, gf.tint_from, sizeof gf.tint_from) != 0 || memcmp(wf->tint_to, gf.tint_to, sizeof gf.tint_to) != 0);
                            if (d[6]) fprintf(stderr, "two builders:   numbers: wide %d,%d/%d,%d clip %d/%d scale %d/%d water %d/%d shake %d,%d/%d,%d side_row %d/%d bolt_layer %d/%d\n", wf->wide_left, wf->wide_right, gf.wide_left, gf.wide_right,
                                              wf->sprite_clip_x, gf.sprite_clip_x, wf->art_scale, gf.art_scale, wf->water_y, gf.water_y, wf->shake_x, wf->shake_y, gf.shake_x, gf.shake_y, wf->side_row, gf.side_row, wf->bolt_layer, gf.bolt_layer);
                            if (d[0]) {
                                int px = 0, y0 = 9999, y1 = -1, x0 = 9999, x1 = -1;
                                for (size_t i = 0; i < sizeof gf.canvas / 4; i++)
                                    if (wf->canvas[i] != gf.canvas[i]) px++, y0 = std::min(y0, int(i / render::kCanvasW)), y1 = std::max(y1, int(i / render::kCanvasW)), x0 = std::min(x0, int(i % render::kCanvasW)), x1 = std::max(x1, int(i % render::kCanvasW));
                                fprintf(stderr, "two builders:   canvas: %d pixels, x %d..%d y %d..%d, the hi canvas %s\n", px, x0, x1, y0, y1, wf->canvas_hi == gf.canvas_hi ? "the same" : "differs");
                            }
                        }
                    }
                    if (n && (n % 500 == 0 || f == frames - 1)) {
                        fprintf(stderr, "two builders: %ld frames, %ld differ apart from motion;", n, any);
                        for (int i = 0; i < 12; i++) if (bad[i]) fprintf(stderr, " %s %ld;", kPart[i], bad[i]);
                        fprintf(stderr, "\n");
                    }
                } else
                if (build_worker_check && build && !rw_only && g.cur && g.cur->valid && wskip > 1) {
                    static long same = 0, differ = 0, px_total = 0;
                    if (f % wskip == 0) {
                        game::BuildWorker& bw = check_worker();
                        bw.submit(g), bw.wait();
                        const uint32_t* fb = nullptr;
                        if (const render::Frame* wf = bw.take(&fb)) {
                            g_worker_frame = wf, g_worker_fb = fb;
                            const render::Frame& gf = *g.cur;
                            int px = 0;
                            for (size_t i = 0; i < sizeof gf.canvas / 4; i++) px += wf->canvas[i] != gf.canvas[i];
                            const bool ok = px == 0 && wf->canvas_hi == gf.canvas_hi && wf->sprites.size() == gf.sprites.size();
                            ok ? same++ : differ++, px_total += px;
                            if (!ok && (px > 0 ? getenv("AK_SKIP_PX") != nullptr : differ <= 8)) fprintf(stderr, "build worker (every %d): frame %d differs (%d canvas pixels, sprites %zu/%zu)\n", wskip, f, px, wf->sprites.size(), gf.sprites.size());
                            if ((same + differ) % 1000 == 0) fprintf(stderr, "build worker (every %d): %ld frames the same, %ld differ (%ld pixels)\n", wskip, same, differ, px_total);
                        }
                    }
                } else
                if (build_worker_check && build && !rw_only && g.cur && g.cur->valid) {
                    game::BuildWorker* bw = &check_worker();
                    static long same = 0, differ = 0;
                    bw->submit(g);
                    bw->wait();
                    const uint32_t* fb = nullptr;
                    if (const render::Frame* wf = bw->take(&fb)) {
                        g_worker_frame = wf, g_worker_fb = fb;
                        const render::Frame& gf = *g.cur;
                        const bool ok = frame_hash(*wf, fb) == frame_hash(gf, g.m.vdp.fb);
                        ok ? same++ : differ++;
                        if (!ok && differ <= 3 && getenv("AK_WORKER_WHY")) {
                            const render::Frame& a = *wf;
                            fprintf(stderr, "  labels %zu/%zu, end_on %d/%d end_age %d/%d count %d/%d banner '%s'/'%s' wins_on %d/%d clock '%s'/'%s' head '%s'/'%s'\n",
                                    a.labels.size(), gf.labels.size(), a.hud.end_on, gf.hud.end_on, a.hud.end_age, gf.hud.end_age, a.hud.count, gf.hud.count,
                                    a.hud.banner.c_str(), gf.hud.banner.c_str(), a.hud.wins_on, gf.hud.wins_on, a.hud.clock.c_str(), gf.hud.clock.c_str(),
                                    a.hud.end_head.c_str(), gf.hud.end_head.c_str());
                            for (size_t i = 0; i < std::min(a.labels.size(), gf.labels.size()); i++)
                                if (a.labels[i].s != gf.labels[i].s || a.labels[i].y != gf.labels[i].y) fprintf(stderr, "  label %zu '%s'/'%s'\n", i, a.labels[i].s.c_str(), gf.labels[i].s.c_str());
                            int sp = 0;
                            for (size_t i = 0; i < a.sprites.size() && i < gf.sprites.size(); i++) sp += memcmp(&a.sprites[i].x, &gf.sprites[i].x, sizeof(float) * 2) != 0 || a.sprites[i].dx != gf.sprites[i].dx || a.sprites[i].tile != gf.sprites[i].tile || a.sprites[i].alpha != gf.sprites[i].alpha;
                            std::vector<uint64_t> pa, pb;
                            frame_hash(a, fb, &pa), frame_hash(gf, g.m.vdp.fb, &pb);
                            fprintf(stderr, "  groups differing:");
                            for (size_t i = 0; i < pa.size(); i++) if (pa[i] != pb[i]) fprintf(stderr, " %zu", i);
                            fprintf(stderr, " (0 pictures, 1 sprites, 2 motion, 3 numbers, 4 look, 5 labels, 6 hud words, 7 hud match, 8 hud rest)\n");
                            for (int i = 0; i < 4; i++) fprintf(stderr, "  [%d] colour %08x/%08x portrait %p/%p\n", i, a.hud.colour[i], gf.hud.colour[i], (const void*)a.hud.portrait[i], (const void*)gf.hud.portrait[i]);
                            fprintf(stderr, "  banner_rgba %08x/%08x\n", a.hud.banner_rgba, gf.hud.banner_rgba);
                            fprintf(stderr, "  sprites differing %d, line_dx %d, dy %d, wide %d/%d %d/%d, mix %d, end_stat '%s'/'%s' title '%s'/'%s', portrait %d\n", sp,
                                    memcmp(a.line_dx, gf.line_dx, sizeof a.line_dx) != 0, a.dy != gf.dy, a.wide_left, gf.wide_left, a.wide_right, gf.wide_right, a.mix != gf.mix,
                                    a.hud.end_stat[0][0].c_str(), gf.hud.end_stat[0][0].c_str(), a.hud.end_title[0].c_str(), gf.hud.end_title[0].c_str(), memcmp(a.hud.portrait, gf.hud.portrait, sizeof a.hud.portrait) != 0);
                        }
                        if (!ok && differ <= 5) {
                            int px = 0;
                            for (size_t i = 0; i < sizeof gf.canvas / 4; i++) px += wf->canvas[i] != gf.canvas[i];
                            fprintf(stderr, "build worker: frame %d differs (%d canvas pixels, sprites %zu/%zu, hud rewind %d/%d lives %d/%d time %s/%s, fb %d, shake %d/%d)\n", f, px, wf->sprites.size(), gf.sprites.size(),
                                    wf->hud.rewind, gf.hud.rewind, wf->hud.lives, gf.hud.lives, wf->hud.time.c_str(), gf.hud.time.c_str(), memcmp(fb, g.m.vdp.fb, sizeof g.m.vdp.fb) != 0, wf->shake_x, gf.shake_x);
                        }
                        if ((same + differ) % 2000 == 0) fprintf(stderr, "build worker: %ld frames the same, %ld differ\n", same, differ);
                    }
                }
                if (static const bool stc = getenv("AK_STALL_CHECK") != nullptr; stc && g.cur && g.cur->valid) {
                    static int last_v = -1, last_h = -1;
                    static uint32_t last_n = 0;
                    static long n_stall = 0;
                    const render::Frame& fr = *g.cur;
                    const int h = fr.hscroll[sms::kHeight / 2], vv = fr.vscroll;
                    if (last_v >= 0 && fr.number == last_n + 1 && (h != last_h || vv != last_v) &&
                        fr.dy == 0 && fr.line_dx[render::kVMargin + 96] == 0 && fr.cam_dx == 0 && fr.cam_dy == 0) {
                        n_stall++;
                        if (n_stall <= 40) fprintf(stderr, "stall: frame %u state %02x level %d: scroll %d,%d -> %d,%d, picture still\n", fr.number,
                                                   g.m.ram[sym::v_gameState & 0x1fff], g.m.ram[sym::v_level & 0x1fff], last_h, last_v, h, vv);
                    }
                    last_v = vv, last_h = h, last_n = fr.number;
                    if (f + 1 == frames) fprintf(stderr, "stall check: %ld frames\n", n_stall);
                }
                if (static FILE* sl = getenv("AK_SUBX_LOG") ? fopen(getenv("AK_SUBX_LOG"), "w") : nullptr; sl && g.cur && g.cur->valid)
                    fprintf(sl, "%d %d %.4f %d\n", f, g.cur->hscroll[0], g.cur->sub_x, int(g.cur->sub_ok));
                if (static const bool sink = getenv("AK_SINK") != nullptr; sink && g.cur && g.cur->valid && (g.m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 10) {
                    static long sunk = 0, said = 0;
                    for (int i = 1; i < 12; i++) {
                        const uint16_t b = uint16_t(0xc300 + 32 * i);
                        const int type = g.m.ram[b & 0x1fff];
                        if (!type || type == 0x63) continue;
                        const int x = g.m.ram[(b + 12) & 0x1fff] + 8, y = g.m.ram[(b + 14) & 0x1fff] + 12;
                        if (x < 8 || x >= 248 || y < 8 || y >= 184) continue;
                        const uint32_t px = g.cur->canvas[size_t(render::kVMargin + y) * render::kCanvasW + size_t(render::kMargin + x)];
                        if (((px >> 24) & render::kPxSolid) && !((px >> 24) & render::kPxFar)) {
                            sunk++;
                            if (said++ < (getenv("AK_SINK_ALL") ? 1000000 : 12)) fprintf(stderr, "sunk: frame %d type %02x at %d,%d\n", f, type, x - 8, y - 12);
                        }
                    }
                    if (f + 1 == frames) fprintf(stderr, "sunk: %ld creature-frames\n", sunk);
                }
                struct HudCheck {
                    FILE* f = nullptr;
                    long checked = 0, bad = 0;
                    ~HudCheck() { if (f) fprintf(f, "hud: %ld frames checked, %ld differ\n", checked, bad), fclose(f); }
                };
                static HudCheck hcs{getenv("AK_HUD_CHECK") ? fopen(getenv("AK_HUD_CHECK"), "w") : nullptr};
                if (FILE* hc = hcs.f; hc && g.cur && g.cur->valid) {
                    long &checked = hcs.checked, &bad = hcs.bad;
                    const auto& h = g.cur->hud;
                    auto bcd = [](uint8_t b) { return (b >> 4) * 10 + (b & 15); };
                    const uint8_t* r = g.m.ram;
                    const int st = r[sym::v_gameState & 0x1fff] & 0x0f;
                    std::string why;
                    char buf[160];
                    if (h.lives_on && st != 6) {
                        const uint8_t lv = r[sym::v_lives & 0x1fff];
                        if (h.lives != bcd(lv)) snprintf(buf, sizeof buf, " lives %d, RAM $%02x (%d)", h.lives, lv, bcd(lv)), why += buf;
                    }
                    if (h.money_on) {
                        const long v = (bcd(r[(sym::v_money + 2) & 0x1fff]) * 10000L + bcd(r[(sym::v_money + 1) & 0x1fff]) * 100L + bcd(r[sym::v_money & 0x1fff])) * 10L;
                        if (h.money != std::to_string(v)) snprintf(buf, sizeof buf, " money %s, RAM %ld", h.money.c_str(), v), why += buf;
                    }
                    if (h.stage_on) {
                        const uint8_t k = r[(sym::v_level + 1) & 0x1fff];
                        const int len = g.run.opt.length;
                        const std::string want = !(k & 0x80) ? std::string("?") : (k & 0x7f) >= len ? std::string("FINAL") : std::to_string((k & 0x7f) + 1) + "/" + std::to_string(len);
                        const bool final_ok = want == "FINAL" && !h.stage.empty() && !isdigit((unsigned char)h.stage[0]);
                        if (h.stage != want && !final_ok) snprintf(buf, sizeof buf, " stage %s, RAM %s", h.stage.c_str(), want.c_str()), why += buf;
                    }
                    if (h.lives_on || h.money_on || h.stage_on) checked++;
                    if (!why.empty()) bad++, fprintf(hc, "hud: frame %d state %d:%s\n", f, st, why.c_str());
                }
                bench_game_ms = rw_ms + (cpu ? cpu_ms() - c0 : std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - gf0).count());
                if (bench && !use_gl && f >= video_from && g.cur) {
                    const render::Frame& fr = *g.cur;
                    if (static FILE* ws = getenv("AK_WINGSTAT") ? fopen(getenv("AK_WINGSTAT"), "wb") : nullptr; ws) {
                        constexpr int GW = render::kCanvasW / 8, GH = render::kCanvasH / 8;
                        static std::vector<uint8_t> rec_b(32 + size_t(GW) * GH);
                        const int32_t head[8] = {f, g.m.ram[sym::v_gameState & 0x1fff], g.m.ram[sym::v_level & 0x1fff], fr.cam_x, fr.cam_y,
                                                 int32_t(fr.backdrop), int32_t(fr.valid) | (int32_t(fr.display_on) << 1) | (int32_t(fr.bd_vertical) << 2), fr.side_row};
                        memcpy(rec_b.data(), head, 32);
                        for (int gy = 0; gy < GH; gy++)
                            for (int gx = 0; gx < GW; gx++) {
                                uint8_t v = 0;
                                unsigned r = 0, gg = 0, bl = 0, n = 0;
                                for (int y = 0; y < 8; y++)
                                    for (int x = 0; x < 8; x++) {
                                        const uint32_t px = fr.canvas[size_t(gy * 8 + y) * render::kCanvasW + gx * 8 + x];
                                        const uint8_t fl = uint8_t(px >> 24);
                                        if (!px || !(fl & render::kPxContent)) v |= 1;
                                        else if (fl & render::kPxFar) v |= 2;
                                        else v |= 4, r += px & 255, gg += (px >> 8) & 255, bl += (px >> 16) & 255, n++;
                                    }
                                if (n) v |= uint8_t(((r / n) >> 6) << 3 | ((gg / n) >> 6) << 5 | ((bl / n) >> 7) << 7);
                                rec_b[32 + size_t(gy) * GW + gx] = v;
                            }
                        fwrite(rec_b.data(), 1, rec_b.size(), ws);
                    }
                    uint64_t h = 0;
                    if (static const bool hash = getenv("AK_BENCH_HASH") != nullptr; hash) {
                        if (g.m.own_picture) h = frame_hash(fr, g.m.vdp.fb);
                        else {
                            static std::vector<uint32_t> rfb(size_t(sms::kWidth) * sms::kHeight);
                            sms::draw_recorded(g.m.vdp.rec, rfb.data());
                            h = frame_hash(fr, rfb.data());
                        }
                    }
                    if (bench_csv) {
                        fprintf(bench_csv, "%d,%.3f", f, bench_game_ms);
                        for (int i = 0; i < 11; i++) fprintf(bench_csv, ",%.3f", (render::prof::g.ns[i] - bench_prof0[i]) / 1e6);
                        fprintf(bench_csv, ",%d,%d,%016llx\n", g.m.ram[sym::v_gameState & 0x1fff], g.m.ram[sym::v_level & 0x1fff], (unsigned long long)h);
                    }
                    bench_total += bench_game_ms;
                    bench_max = std::max(bench_max, bench_game_ms);
                    bench_n++;
                }
            }
            if (static const int rws = getenv("AK_RW_STATS") ? atoi(getenv("AK_RW_STATS")) : 0; rws > 0 && f % rws == rws - 1) {
                size_t diff = 0, snd = 0, cap = 0;
                for (const auto& e : g.rw_) diff += e.back.size(), snd += e.snd.size() * 2, cap += e.back.capacity() + e.snd.capacity() * 2 + sizeof e;
                fprintf(stderr, "rewind %d: %zu frames, %.0f KB of differences, %.0f KB of sound, %.0f KB held (%.1f MB with the whole)\n", f + 1,
                        g.rw_.size(), diff / 1024.0, snd / 1024.0, cap / 1024.0, (cap + g.rw_full_.capacity() + g.rw_tmp_.capacity()) / 1048576.0);
            }
            if (g_ff_tick) {
                if (ffsound::old()) g.m.audio.assign(2 * 800, 0);
                else ffsound::squeeze(g.m.audio, ffsound::kSpeed);
            }
            if (!wav_path.empty() && f >= video_from - wav_pre) wav.insert(wav.end(), g.m.audio.begin(), g.m.audio.end());
            g.m.audio.clear();
            if (g.arena.on() && (f % 1200 == 1199 || (g.arena.winner() >= 0 && won0 < 0))) {
                fprintf(stderr, "arena %d:", f + 1);
                for (const std::string& h : g.arena.hud()) fprintf(stderr, " [%s]", h.c_str());
                fprintf(stderr, "\n");
            }
        } else {
            const bool rw = g.rewind_on;
            g.build = false, g.rewind_on = false;
            g.frame(uint8_t(pad & 0x3f), 0, pause);
            g.build = true, g.rewind_on = rw;
            if (static const int rws = getenv("AK_RW_STATS") ? atoi(getenv("AK_RW_STATS")) : 0; rws > 0 && f % rws == rws - 1) {
                size_t diff = 0, snd = 0, cap = 0;
                for (const auto& e : g.rw_) diff += e.back.size(), snd += e.snd.size() * 2, cap += e.back.capacity() + e.snd.capacity() * 2 + sizeof e;
                fprintf(stderr, "rewind %d: %zu frames, %.0f KB of differences, %.0f KB of sound, %.0f KB held (%.1f MB with the whole)\n", f + 1,
                        g.rw_.size(), diff / 1024.0, snd / 1024.0, cap / 1024.0, (cap + g.rw_full_.capacity() + g.rw_tmp_.capacity()) / 1048576.0);
            }
            if (!wav_path.empty() && f >= video_from - wav_pre) wav.insert(wav.end(), g.m.audio.begin(), g.m.audio.end());
            g.m.audio.clear();
        }
        if (static const char* la = getenv("AK_LANG_AT"); la && atoi(la) == f + 1 && strchr(la, ':')) {
            tr::choice c;
            if (tr::choice_from(strchr(la, ':') + 1, c) && !c.automatic()) tr::apply(c.l());
        }
        if (auto it = save_at.find(f + 1); it != save_at.end()) {
            std::string err;
            if (!g.save_state(it->second, &err)) fprintf(stderr, "akrun: %s\n", err.c_str());
        }
        if (const char* e = getenv("AK_MENU_AT"); e && f == atoi(e)) {
            const bool settled = g.settle_title_logo();
            fprintf(stderr, "menu f%d: settled %d, logo colour %02x\n", f, settled ? 1 : 0, g.m.vdp.cram[2]);
        }
        if (const char* e = getenv("AK_CRAM_AT"); e && f == atoi(e)) {
            fprintf(stderr, "cram f%d:", f);
            for (int i = 0; i < 32; i++) fprintf(stderr, " %02x", g.m.vdp.cram[i]);
            fprintf(stderr, "\n");
        }
        if (static const bool cc = getenv("AK_CHAIN_CHECK") != nullptr; cc && g.m.ram[sym::v_level & 0x1fff] == 11) {
            static std::string last;
            std::string now;
            auto word = [&](int y, int x) { const int a = 0x3800 + 64 * (y % 28) + 2 * x; return g.m.vdp.vram[a] | g.m.vdp.vram[a + 1] << 8; };
            for (int y = 0; y < 28; y++)
                for (int x = 0; x < 32; x++) {
                    if ((word(y, x) & 0x1ff) != 0x40) continue;
                    const int b = word(y + 1, x) & 0x1ff;
                    if (b < 0x40 || b > 0x43) now += " " + std::to_string(x) + "," + std::to_string(y);
                }
            if (now != last) fprintf(stderr, "chain check f%d: chains with nothing under them:%s\n", f + 1, now.empty() ? " none" : now.c_str()), last = now;
        }
        if (static const bool fc = getenv("AK_FROG_CHECK") != nullptr; fc && (g.m.ram[sym::v_gameState & 0x1fff] & 0x7f) == sym::STATE_GAMEPLAY) {
            static int bad_frames = 0;
            static std::set<std::string> said;
            auto R = [&](int a) { return int(g.m.ram[a & 0x1fff]); };
            auto attr = [&](int sx, int sy) {
                const int col = ((sx - R(sym::v_horizontalScroll + 1)) >> 2) & 0x3e;
                int a = (sy + R(sym::v_verticalScroll + 1));
                if (a > 255) a += 0x20;
                a &= 0xff;
                if (a >= 0xe0) a = (a + 0x20) & 0xff;
                const int hl = 0xc800 + (a & 0xf8) * 8 + col + 1;
                return R(hl);
            };
            for (int i = 1; i < 0x1e; i++) {
                const int e = 0xc300 + 0x20 * i, t = R(e);
                if (t != 0x2f && t != 0x37) continue;
                if (getenv("AK_FROG_SEEN") && f % 60 == 0) fprintf(stderr, "frog seen f%d slot %d t %02x off %d,%d x %d y %d\n", f, i, t, R(e + 9), R(e + 10), R(e + 0x0c), R(e + 0x0e));
                if (R(e + 9) | R(e + 10)) continue;
                const int x = R(e + 0x0c), y = R(e + 0x0e);
                if (x > 240 || y > 176) continue;
                bool in = false;
                for (int dy : {2, 13})
                    for (int dx : {2, 13}) in |= (attr((x + dx) & 0xff, (y + dy) & 0xff) & 0x80) != 0;
                if (!in) continue;
                bad_frames++;
                char k[64];
                snprintf(k, sizeof k, "%d/%d/%d", R(sym::v_level), i, R(sym::v_horizontalScreenNumber));
                if (said.insert(k).second)
                    fprintf(stderr, "frog check f%d: level %d, screen %d: a frog (slot %d, %02x) in a block at x %d y %d (%d frames so far)\n", f + 1,
                            R(sym::v_level), R(sym::v_horizontalScreenNumber), i, t, x, y, bad_frames);
            }
        }
        if (static const int tw = getenv("AK_WALKER_TRACE") ? atoi(getenv("AK_WALKER_TRACE")) : 0; tw && f % tw == 0 && (g.m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 10) {
            auto R = [&](int a) { return int(g.m.ram[a & 0x1fff]); };
            fprintf(stderr, "f%d vs %d scr %d hs %d alex %d,%d:", f, R(sym::v_verticalScroll + 1), R(sym::v_horizontalScreenNumber), R(sym::v_horizontalScroll + 1), R(sym::v_alex + 0x0c), R(sym::v_alex + 0x0e));
            for (int i = 1; i < 0x1e; i++) {
                const int e = 0xc300 + 0x20 * i;
                if (R(e) != 0x54) continue;
                fprintf(stderr, " [%d off%d,%d x%d.%02x y%d.%02x xs%02x%02x ys%02x%02x u5 %02x bd %02x u6 %02x fl %02x]", i, R(e + 9), R(e + 10), R(e + 0x0c), R(e + 0x0b), R(e + 0x0e), R(e + 0x0d),
                        R(e + 0x10), R(e + 0x0f), R(e + 0x12), R(e + 0x11), R(e + 22), R(e + 23), R(e + 24), R(e + 1));
            }
            fprintf(stderr, "\n");
        }
        if (static const int sc = getenv("AK_STILL_CHECK") ? std::max(1, atoi(getenv("AK_STILL_CHECK"))) : 0; sc) {
            struct W { int t = 0, lo = 0, hi = 0, y = 0, since = 0; bool said = false; };
            static W w[0x20];
            static long cam = 0;
            static int prev_hs = -1, count = 0;
            static const int px = getenv("AK_STILL_PX") ? atoi(getenv("AK_STILL_PX")) : 12;
            static std::set<std::string> said;
            auto R = [&](int a) { return int(g.m.ram[a & 0x1fff]); };
            const int hs = R(sym::v_horizontalScroll + 1);
            if (prev_hs >= 0) cam += int8_t(uint8_t(prev_hs - hs));
            prev_hs = hs;
            if ((R(sym::v_gameState) & 0x7f) == sym::STATE_GAMEPLAY) {
                auto attr = [&](int sx, int sy) {
                    const int col = ((sx - hs) >> 2) & 0x3e;
                    int a = (sy + R(sym::v_verticalScroll + 1));
                    if (a > 255) a += 0x20;
                    a &= 0xff;
                    if (a >= 0xe0) a = (a + 0x20) & 0xff;
                    return R(0xc800 + (a & 0xf8) * 8 + col + 1);
                };
                for (int i = 1; i < 0x1e; i++) {
                    const int e = 0xc300 + 0x20 * i, t = R(e);
                    W& k = w[i];
                    const int x = R(e + 0x0c), y = R(e + 0x0e);
                    const int wx = int(cam) + x;
                    const bool walks = t && !game::miracle::thing_flies(t) && (R(e + 0x0f) | R(e + 0x10)) && !(R(e + 9) | R(e + 10)) && x <= 240 && y <= 176;
                    if (!walks || k.t != t || std::abs(y - k.y) > 3 || std::max(k.hi, wx) - std::min(k.lo, wx) > px) {
                        k = W{walks ? t : -1, wx, wx, y, f, false};
                        continue;
                    }
                    k.lo = std::min(k.lo, wx), k.hi = std::max(k.hi, wx);
                    if (k.said || f - k.since < sc * 60) continue;
                    k.said = true;
                    count++;
                    char key[64];
                    snprintf(key, sizeof key, "%d/%d/%02x/%d", R(sym::v_level), i, t, wx / 16);
                    if (!said.insert(key).second) continue;
                    std::string grid;
                    for (int dy = -4; dy <= 20; dy += 8) {
                        grid += " |";
                        for (int dx = -6; dx <= 22; dx += 4) grid += (attr((x + dx) & 0xff, (y + dy) & 0xff) & 0x80) ? '#' : '.';
                    }
                    fprintf(stderr, "still check f%d: level %d, screen %d,%d: a thing (slot %d, type %02x, x speed %02x%02x) kept to level x %d-%d, y %d, %d s; solid round it (rows y-4..y+20, x-6..x+22):%s\n",
                            f + 1, R(sym::v_level), R(sym::v_horizontalScreenNumber), R(sym::v_verticalScreenNumber), i, t, R(e + 0x10), R(e + 0x0f), k.lo, k.hi, y, sc, grid.c_str());
                }
            }
            if (f + 1 == frames) fprintf(stderr, "still check: %d things kept to one place %d s while meaning to move\n", count, sc);
        }
        if (static const bool sc = getenv("AK_STUCK_CHECK") != nullptr; sc) {
            static std::map<int, long> by_type;
            static std::set<std::string> said;
            static int below = 0;
            auto R = [&](int a) { return int(g.m.ram[a & 0x1fff]); };
            if ((R(sym::v_gameState) & 0x7f) == sym::STATE_GAMEPLAY) {
                auto attr = [&](int sx, int sy) {
                    const int col = ((sx - R(sym::v_horizontalScroll + 1)) >> 2) & 0x3e;
                    int a = (sy + R(sym::v_verticalScroll + 1));
                    if (a > 255) a += 0x20;
                    a &= 0xff;
                    if (a >= 0xe0) a = (a + 0x20) & 0xff;
                    return R(0xc800 + (a & 0xf8) * 8 + col + 1);
                };
                for (int i = 0; i < 0x1e; i++) {
                    const int e = 0xc300 + 0x20 * i, t = R(e);
                    if (!t || game::miracle::thing_flies(t)) continue;
                    if (R(e + 9) | R(e + 10)) continue;
                    const int x = R(e + 0x0c), y = R(e + 0x0e);
                    if (x > 240 || y > 176) continue;
                    int n = 0;
                    for (int dy : {2, 13})
                        for (int dx : {2, 13}) n += (attr((x + dx) & 0xff, (y + dy) & 0xff) & 0x80) != 0;
                    if (n < 4) continue;
                    by_type[i == 0 ? -1 : t]++;
                    char k[64];
                    snprintf(k, sizeof k, "%d/%d/%d/%d", R(sym::v_level), i, t, R(sym::v_horizontalScreenNumber));
                    if (said.insert(k).second)
                        fprintf(stderr, "stuck check f%d: level %d, screen %d,%d: %s (slot %d, type %02x, state %02x) in a block at x %d y %d\n", f + 1, R(sym::v_level),
                                R(sym::v_horizontalScreenNumber), R(sym::v_verticalScreenNumber), i == 0 ? "Alex" : "a thing", i, t, R(e + 0x1a), x, y);
                }
                const int ay = R(sym::v_alex + 0x0e), ast = R(sym::v_alex + 26);
                if (ay >= 0xc0 && ay < 0xf0 && ast != sym::ALEX_DEAD) {
                    if (++below == 60) fprintf(stderr, "stuck check f%d: level %d, screen %d,%d: Alex under the screen (y %d, state %02x) a second, not dead\n", f + 1,
                                               R(sym::v_level), R(sym::v_horizontalScreenNumber), R(sym::v_verticalScreenNumber), ay, ast);
                } else below = 0;
            }
            if (f + 1 == frames) {
                fprintf(stderr, "stuck check: frames in a block by type:");
                for (auto& [t, n] : by_type) fprintf(stderr, " %s%02x:%ld", t < 0 ? "alex" : "", t < 0 ? 0 : t, n);
                fprintf(stderr, "\n");
            }
        }
        if (trace)
        {
            fprintf(trace, "%d %d %d %d %d %d %d", f, g.m.ram[sym::v_gameState & 0x1fff], g.m.ram[(sym::v_alex + 26) & 0x1fff],
                    g.builder.wide.cam_x, g.builder.wide.cam_y, g.builder.wide.locked ? 1 : 0, g.m.ram[sym::v_scrollFlags & 0x1fff]);
            for (uint16_t a : peeks) fprintf(trace, " %d", g.m.ram[a & 0x1fff]);
            const sms::LineState& mid = g.m.vdp.rec.line[sms::kHeight / 2];
            fprintf(trace, " h%d v%d", mid.reg[8], mid.vscroll);
            fputc('\n', trace);
        }
        if (static const int ws = getenv("AK_WING_SOLID") ? atoi(getenv("AK_WING_SOLID")) : 0; ws && g.arena.on()) {
            static std::map<std::pair<int, int>, std::pair<int, int>> differ;
            static std::map<std::pair<int, int>, uint16_t> first_e;
            static long frames_differ = 0, cells_seen = 0, changes = 0, unlocked = 0;
            static int last_cam = INT_MIN;
            const render::WideTracker& w = g.builder.wide;
            static uint64_t last_serial = 0;
            if (w.locked && w.map && w.map->serial != last_serial) {
                if (last_serial) fprintf(stderr, "wing solid f%d: a new map\n", f);
                last_serial = w.map->serial, first_e.clear(), differ.clear();
            }
            if (w.locked && w.map) {
                if (w.cam_x != last_cam) {
                    fprintf(stderr, "wing solid f%d: map %dx%d, camera %d,%d\n", f, w.map->cols, w.map->rows, w.cam_x, w.cam_y);
                    last_cam = w.cam_x;
                }
                bool any = false;
                for (int r = 0; r < 24; r++)
                    for (int x = -render::kMargin; x < sms::kWidth + render::kMargin; x += 8) {
                        if (x >= 0 && x < sms::kWidth) continue;
                        const int mc = (x + w.cam_x) >> 3, mr = (r * 8 + w.cam_y) >> 3, ac = (x + 256) >> 3;
                        const int e = w.entry(mc, mr);
                        const int ms = e >= 0 && (e & 0x8000) ? 1 : 0, as = g.arena.solid_cell(r, ac);
                        const std::pair<int, int> k{r, ac};
                        if (e >= 0) {
                            auto it = first_e.find(k);
                            if (it == first_e.end()) first_e[k] = uint16_t(e);
                            else if (it->second != uint16_t(e)) {
                                changes++;
                                fprintf(stderr, "wing solid f%d: the map's wing tile at row %d, column %d (x %d) %04x -> %04x\n", f, r, ac, x, it->second, e);
                                it->second = uint16_t(e);
                            }
                        }
                        cells_seen++;
                        auto it = differ.find(k);
                        if (as >= 0 && ms != as) {
                            any = true;
                            if (it == differ.end()) {
                                differ[k] = {f, e};
                                fprintf(stderr, "wing solid f%d: row %d, column %d (x %d): drawn %s (tile %04x), the arena %s\n", f, r, ac, x,
                                        ms ? "solid" : "open", e & 0xffff, as ? "solid" : "open");
                            } else if (ws > 1) fprintf(stderr, "wing solid f%d: row %d, column %d still\n", f, r, ac);
                        } else if (it != differ.end()) {
                            fprintf(stderr, "wing solid f%d: row %d, column %d (x %d) agrees again (from f%d)\n", f, r, ac, x, it->second.first);
                            differ.erase(it);
                        }
                    }
                frames_differ += any;
            } else unlocked++;
            if (f + 1 == frames)
                fprintf(stderr, "wing solid: %ld frames with a wing cell that differs, %zu differ at the end, %ld wing tile changes, %ld frames not locked\n",
                        frames_differ, differ.size(), changes, unlocked);
        }
        if (static FILE* wl = getenv("AK_WING_LOG") ? fopen(getenv("AK_WING_LOG"), "w") : nullptr; wl && g.cur && g.cur->valid && build) {
            uint64_t ram = 0xcbf29ce484222325ull;
            for (size_t i = 0; i < sizeof g.m.ram; i++) ram = (ram ^ g.m.ram[i]) * 0x100000001b3ull;
            render::wing_log_line(wl, f, ram, *g.cur, g.builder.wide.locked);
            fflush(wl);
            if (static const long cd = getenv("AK_CANVAS_DUMP") ? atol(getenv("AK_CANVAS_DUMP")) : -1; cd >= 0 && long(g.cur->number) == cd) {
                static int nth = 0;
                const std::string path = std::string(getenv("AK_WING_LOG")) + "." + std::to_string(cd) + "." + std::to_string(nth++) + ".ppm";
                if (FILE* pf = fopen(path.c_str(), "wb")) {
                    fprintf(pf, "P6 %d %d 255\n", render::kCanvasW, render::kCanvasH);
                    for (int i = 0; i < render::kCanvasW * render::kCanvasH; i++) {
                        const uint32_t c = g.cur->canvas[i];
                        const uint8_t rgb[3] = {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)};
                        fwrite(rgb, 1, 3, pf);
                    }
                    fclose(pf);
                }
            }
        }
        if (ref && engine_lock) {
            if (!patch_lock.empty()) engine::configure_patches("");
            ref->m.pad[0] = pad;
            ref->m.pad[1] = 0;
            ref->m.pause = pause;
            ref->m.run_frame();
            ref->m.audio.clear();
            if (diverged < 0) {
                const std::string d = machine_diff(g.m, ref->m);
                if (!d.empty()) {
                    diverged = f;
                    fprintf(stderr, "akrun: the %s on and off differ after frame %d: %s\n",
                            patch_lock.empty() ? "engine" : "patches", f, d.c_str());
                }
            }
            if ((f + 1) % 20000 == 0) fprintf(stderr, "akrun: frame %d, %s\n", f + 1, diverged < 0 ? "identical" : "diverged");
        } else if (ref) {
            ref->frame(pad, 0, pause);
            if (diverged < 0 && hash_machine(g.m) != hash_machine(ref->m)) {
                diverged = f;
                fprintf(stderr, "akrun: the recompiled code and the interpreter differ at frame %d (pc %04x vs %04x)\n", f,
                        g.m.z.pc, ref->m.z.pc);
            }
        }
        if (shots.count(f) && getenv("AK_CLEAN_SHOTS") && g.arena.on() && !g.arena.clean() && f + 1 < frames) shots.erase(f), shots.insert(f + 1);
        const bool to_video = !video.empty() && f >= video_from;
        const bool to_bench = bench && use_gl && f >= video_from;
        if (shots.count(f) || to_video || to_bench) {
            char name[512];
            snprintf(name, sizeof name, "%s/shot_%05d.png", out.c_str(), f);
            if (shots.count(f)) write_png(name, g.m.vdp.fb, sms::kWidth, sms::kHeight);
            if (shots.count(f) && getenv("AK_DUMP_ATLAS") && g.cur) {
                char an[64];
                snprintf(an, sizeof an, "/atlas_%05d.png", f);
                write_png(out + an, g.cur->atlas, 128, 128, true);
                std::vector<uint32_t> cv(g.cur->canvas, g.cur->canvas + render::kCanvasW * render::kCanvasH);
                for (uint32_t& c : cv) c |= 0xff000000u;
                snprintf(an, sizeof an, "/canvas_%05d.png", f);
                write_png(out + an, cv.data(), render::kCanvasW, render::kCanvasH);
            }
            if (shots.count(f) && getenv("AK_PX_DEBUG")) {
                int X = 0, Y = 0;
                sscanf(getenv("AK_PX_DEBUG"), "%d,%d", &X, &Y);
                const uint32_t c = g.cur->canvas[(Y + render::kVMargin) * render::kCanvasW + X + render::kMargin];
                fprintf(stderr, "px %d,%d: flags %02x rgb %06x\n", X, Y, c >> 24, c & 0xffffff);
            }
            if (shots.count(f) && getenv("AK_FAR_DUMP")) {
                std::vector<uint32_t> far(size_t(sms::kWidth) * sms::kHeight);
                for (int y = 0; y < sms::kHeight; y++)
                    for (int x = 0; x < sms::kWidth; x++) {
                        const uint32_t c = g.cur->canvas[(y + render::kVMargin) * render::kCanvasW + x + render::kMargin];
                        const uint8_t a = uint8_t(c >> 24);
                        const bool bg = !(a & render::kPxContent) || (a & render::kPxFar);
                        far[size_t(y) * sms::kWidth + x] = bg ? 0xffffffffu : 0xff000000u;
                    }
                char fn[512];
                snprintf(fn, sizeof fn, "%s/far_%05d.png", out.c_str(), f);
                write_png(fn, far.data(), sms::kWidth, sms::kHeight);
                for (int y = 0; y < sms::kHeight; y++)
                    for (int x = 0; x < sms::kWidth; x++)
                        far[size_t(y) * sms::kWidth + x] =
                            0xff000000u | g.cur->canvas[(y + render::kVMargin) * render::kCanvasW + x + render::kMargin];
                snprintf(fn, sizeof fn, "%s/tiles_%05d.png", out.c_str(), f);
                write_png(fn, far.data(), sms::kWidth, sms::kHeight);
            }
            if (shots.count(f) && !dump_art.empty()) {
                const sms::FrameRecord& rec = g.m.vdp.rec;
                const sms::LineState& l0 = rec.line[0];
                const uint16_t nt = (l0.reg[2] & 0x0e) << 10;
                std::vector<uint32_t> bg(256 * 224);
                std::string bgt = "# col row key_palette key_any hflip vflip priority\n";
                for (int r = 0; r < 28; r++)
                    for (int c = 0; c < 32; c++) {
                        const uint16_t e = rec.vram[nt + (r * 32 + c) * 2] | (rec.vram[nt + (r * 32 + c) * 2 + 1] << 8);
                        const uint8_t* pat = rec.vram + (e & 0x1ff) * 32;
                        const uint8_t* pal = l0.cram + ((e & 0x800) ? 16 : 0);
                        for (int y = 0; y < 8; y++)
                            for (int x = 0; x < 8; x++) {
                                const int px = (e & 0x200) ? 7 - x : x, py = (e & 0x400) ? 7 - y : y;
                                const uint8_t* p = pat + py * 4;
                                const int bit = 7 - px;
                                const int ci = ((p[0] >> bit) & 1) | (((p[1] >> bit) & 1) << 1) | (((p[2] >> bit) & 1) << 2) |
                                               (((p[3] >> bit) & 1) << 3);
                                bg[(r * 8 + y) * 256 + c * 8 + x] = sms::Vdp::colour(pal[ci]);
                            }
                        char line[160];
                        snprintf(line, sizeof line, "%d %d %016llx %016llx %d %d %d\n", c, r,
                                 (unsigned long long)render::tile_key(pat, pal), (unsigned long long)render::pattern_key(pat),
                                 (e >> 9) & 1, (e >> 10) & 1, (e >> 12) & 1);
                        bgt += line;
                    }
                char bn[600];
                snprintf(bn, sizeof bn, "%s/f%05d_bg.png", dump_art.c_str(), f);
                write_png(bn, bg.data(), 256, 224);
                snprintf(bn, sizeof bn, "%s/f%05d_bg.txt", dump_art.c_str(), f);
                if (FILE* fo = fopen(bn, "w")) {
                    fprintf(fo, "# cram ");
                    for (int i = 0; i < 32; i++) fprintf(fo, "%02x", l0.cram[i] & 63);
                    fprintf(fo, "\n# level %d\n", g.m.ram[sym::v_level & 0x1fff]);
                    fputs(bgt.c_str(), fo);
                    fclose(fo);
                }
                const uint16_t sbase = (l0.reg[6] & 0x04) << 11;
                std::vector<uint32_t> sp(256 * 192, 0);
                std::string spt = "# x y key_palette key_any\n";
                const std::vector<render::Sprite>& ss = g.cur->sprites;
                for (int i = int(ss.size()) - 1; i >= 0; i--) {
                    const render::Sprite& s = ss[size_t(i)];
                    for (int half = 0; half < (s.tall ? 2 : 1); half++) {
                        const int t = (s.tile + half) & 255, x0 = s.x, y0 = s.y + half * 8;
                        const uint8_t* pat = rec.vram + sbase + t * 32;
                        for (int y = 0; y < 8; y++)
                            for (int x = 0; x < 8; x++) {
                                const uint32_t c = g.cur->atlas[((t >> 4) * 8 + y) * 128 + (t & 15) * 8 + x];
                                const int X = x0 + x, Y = y0 + y;
                                if ((c >> 24) && X >= 0 && Y >= 0 && X < 256 && Y < 192) sp[Y * 256 + X] = c;
                            }
                        char line[160];
                        snprintf(line, sizeof line, "%d %d %016llx %016llx\n", x0, y0,
                                 (unsigned long long)render::tile_key(pat, l0.cram + 16),
                                 (unsigned long long)render::pattern_key(pat));
                        spt += line;
                    }
                }
                snprintf(bn, sizeof bn, "%s/f%05d_spr.png", dump_art.c_str(), f);
                write_png(bn, sp.data(), 256, 192, true);
                snprintf(bn, sizeof bn, "%s/f%05d_spr.txt", dump_art.c_str(), f);
                if (FILE* fo = fopen(bn, "w")) {
                    fputs(spt.c_str(), fo);
                    fclose(fo);
                }
            }
            if (shots.count(f) && !dump_cells.empty()) {
                int ox, oy;
                render::cell_grid(*g.cur, ox, oy);
                for (int cy = -oy; cy < render::kCanvasH; cy += 16)
                    for (int cx = -ox; cx < render::kCanvasW; cx += 16) {
                        const uint64_t h = render::cell_hash(*g.cur, cx, cy);
                        if (!h) continue;
                        std::vector<uint32_t> px(64 * 64);
                        for (int y = 0; y < 64; y++)
                            for (int x = 0; x < 64; x++)
                                px[y * 64 + x] = g.cur->canvas[(cy + y / 4) * render::kCanvasW + cx + x / 4];
                        char cn[600];
                        snprintf(cn, sizeof cn, "%s/%016llx.png", dump_cells.c_str(), (unsigned long long)h);
                        write_png(cn, px.data(), 64, 64);
                    }
            }
#ifdef AK_EGL
            if (use_gl) {
                const auto b0 = std::chrono::steady_clock::now();
                if (static const char* da = getenv("AK_DRAW_AHEAD"); da && shots.count(f) && f > 0) {
                    render::View v0;
                    v0.aspect = aspect;
                    if (g.options.art) v0.scale = render::scene_scale(win_h, 8, g.options.art->scale());
                    v0.t = float(atof(da));
                    ren.draw(target, v0, uint32_t(f));
                    std::vector<uint32_t> px;
                    if (dev->read(target, px)) {
                        for (uint32_t& p : px) p = (p & 0xff00ff00u) | ((p >> 16) & 0xff) | ((p & 0xff) << 16);
                        snprintf(name, sizeof name, "%s/gl_%05d_r0.png", out.c_str(), f);
                        write_png(name, px.data(), win_w, win_h);
                    }
                }
                if (g_worker_frame) ren.set_frame(*g_worker_frame, g_worker_fb);
                else ren.set_frame(*g.cur, g.m.vdp.fb);
                const auto b1 = std::chrono::steady_clock::now();
                render::View v;
                v.aspect = g.arena.on() ? (g.options.widescreen ? std::max(aspect, 16.0f / 9) : 4.0f / 3) : aspect;
                if (!art_path.empty() && art_toggles.count(f + 1) && (!getenv("AK_TOGGLE_DISSOLVE") || atoi(getenv("AK_TOGGLE_DISSOLVE")) > 0)) v.snap = true;
                static const int tn = getenv("AK_TOGGLE_DISSOLVE") ? std::max(0, atoi(getenv("AK_TOGGLE_DISSOLVE"))) : 12;
                for (int tf : art_toggles)
                    if (f >= tf && f < tf + tn) v.dissolve = float(f - tf) / float(tn);
                static const bool fx_8bit = getenv("AK_FX_8BIT") && atoi(getenv("AK_FX_8BIT")) != 0;
                v.fx = render::Fx3d(g.options.art || fx_8bit ? fx : 0);
                if (static const char* ir = getenv("AK_IRIS"); ir) {
                    int f0 = 0, n = 30;
                    float ix = 128, iy = 96;
                    sscanf(ir, "%d:%d:%f:%f", &f0, &n, &ix, &iy);
                    if (f >= f0 && f < f0 + n) {
                        const float t = float(f - f0 + 1) / float(n);
                        v.iris = 1 - t * t * (3 - 2 * t), v.iris_x = ix, v.iris_y = iy;
                    } else if (f >= f0 + n && f < f0 + 2 * n) {
                        v.snap_black = f == f0 + n;
                        v.dissolve = float(f - f0 - n) / float(n);
                    }
                }
                if (g.options.art) v.scale = render::scene_scale(win_h, getenv("AK_SCALE_CAP") ? atoi(getenv("AK_SCALE_CAP")) : 8, g.options.art->scale());
                v.strength = strength;
                v.t = t;
            v.wipe = wipe;
                if (getenv("AK_INTEGER_SCALE")) v.integer_scale = atoi(getenv("AK_INTEGER_SCALE")) != 0;
                const char* ss = getenv("AK_SUBSTEPS");
                const char* rhz = getenv("AK_REFRESH_HZ");
                if (((ss && atoi(ss) > 0) || (rhz && atof(rhz) > 0)) && shots.count(f)) {
                    std::vector<std::pair<long, float>> ts;
                    if (rhz && atof(rhz) > 0) {
                        const double hz = atof(rhz);
                        for (long k = long(std::floor((f - 1) * hz / 60)) - 1; k <= long(std::ceil(f * hz / 60)) + 1; k++) {
                            const double at = double(k) * 60 / hz;
                            if (at > f - 1 + 1e-9 && at <= f + 1e-9) ts.push_back({k, float(std::min(1.0, at - (f - 1)))});
                        }
                    } else {
                        for (int k = 1; k <= atoi(ss); k++) ts.push_back({k, float(k) / float(atoi(ss))});
                    }
                    for (const auto& [k, tk] : ts) {
                        render::View vk = v;
                        vk.t = tk;
                        ren.draw(target, vk, uint32_t(f));
                        ren.finish();
                        std::vector<uint32_t> px;
                        if (dev->read(target, px)) {
                            for (uint32_t& p : px) p = (p & 0xff00ff00u) | ((p >> 16) & 0xff) | ((p & 0xff) << 16);
                            snprintf(name, sizeof name, "%s/gl_%05d_s%ld.png", out.c_str(), f, k);
                            write_png(name, px.data(), win_w, win_h);
                        }
                    }
                }
                if (const char* rd = getenv("AK_REDRAW"); rd && shots.count(f)) {
                    std::string l = rd;
                    for (char* p = strtok(l.data(), ","); p; p = strtok(nullptr, ",")) {
                        render::View v2 = v;
                        v2.t = float(atof(p));
                        ren.draw(target, v2, uint32_t(f));
                        ren.finish();
                    }
                }
                ren.draw(target, v, uint32_t(f));
                if (g.cur) {
                    render::Frame::Hud hud = g.cur->hud;
                    if (const char* n = getenv("AK_END_WINS"); n && hud.end_on && !getenv("AK_END_TITLES")) {
                        int w[4];
                        if (sscanf(n, "%d,%d,%d,%d", &w[0], &w[1], &w[2], &w[3]) == 4)
                            for (int i = 0; i < 4; i++) hud.wins[i] = w[i];
                    }
                    if (const char* e = getenv("AK_END_TITLES"); e && hud.end_on) {
                        static const tr::text kT[] = {tr::T_KO_KING, tr::T_BRACELET_BOSS, tr::T_ZAP_MASTER, tr::T_PIT_PUSHER, tr::T_BOX_BASHER, tr::T_ITEM_HOARDER,
                                                      tr::T_ROAD_RIDER, tr::T_GHOST_BAIT, tr::T_PIT_DIVER, tr::T_SURE_FOOTED, tr::T_TRIER};
                        int t[4] = {0, 0, 0, 0};
                        sscanf(e, "%d,%d,%d,%d", &t[0], &t[1], &t[2], &t[3]);
                        for (int i = 0; i < 4; i++) hud.end_title[i] = kT[std::clamp(t[i], 0, 10)], hud.in[i] = true;
                        if (const char* h = getenv("AK_END_HEAD")) {
                            const std::string hs = h;
                            hud.end_head = hs == "team" ? tr::fill(tr::TEAM_WIN, {{"who", "P1+P3"}}) : hs == "over" ? std::string(tr::MATCH_OVER) : std::string();
                            if (hs == "over") hud.end_winner = -1;
                        }
                        if (const char* n = getenv("AK_END_WINS")) {
                            int w[4];
                            const int got = sscanf(n, "%d,%d,%d,%d", &w[0], &w[1], &w[2], &w[3]);
                            for (int i = 0; i < 4; i++) hud.wins[i] = got == 4 ? w[i] : atoi(n);
                        }
                    }
                    hud_min = std::max(1.0f, std::floor(float(std::min(win_w, win_h)) / 360.0f));
                    draw_hud(ren, win_w, win_h, hud);
                    draw_marks(ren, win_w, win_h, hud);
                }
                if (menu_shot == "norom") {
                    const float k = std::clamp(float(win_h) / 360.0f, 1.5f, 4.0f);
                    const std::string ta = tr::ROM_CHOOSE, tb = tr::ROM_WHICH;
                    ren.draw_rect(win_w, win_h, 0, 0, float(win_w), float(win_h), 0x000000ff);
                    ren.draw_text(win_w, win_h, {(win_w - render::Renderer::text_width(ta, k)) / 2, win_h / 2 - 12 * k, k, 0xffffffff, ta});
                    ren.draw_text(win_w, win_h, {(win_w - render::Renderer::text_width(tb, k)) / 2, win_h / 2 + 2 * k, k, 0xa0a8b8ff, tb});
                    float box[4];
                    draw_button(ren, win_w, win_h, win_w / 2.0f, win_h / 2 + 22 * k, k, tr::ROM_OPEN, getenv("AK_NOROM_HOT") != nullptr, box);
                } else if (!menu_shot.empty()) {
                    ren.set_rom_font(&g.m.rom[sym::rom_oneBppCharacters], &g.m.rom[sym::rom_tiles_numbers]);
                    auto val = [](std::string v) { return [v] { return v; }; };
                    auto chg = [](int) {};
                    auto page = [](const std::string& l) { return l + "  >"; };
                    Menu mm;
                    mm.footer = tr::KEYS_MENU;
                    if (menu_shot == "main") {
                        mm.title = "Alex Kidd in Miracle World";
                        mm.icons = true;
                        const std::pair<std::string, int> kv[] = {{tr::M_RESUME, icons::kAlex},         {page(tr::M_PICTURE), icons::kPowder},
                                                                  {page(tr::M_SCREEN), icons::kCopter},  {page(tr::M_SOUND), icons::kCapB},
                                                                  {page(tr::M_CONTROLS), icons::kRing},  {tr::M_LANGUAGE, icons::kCapA},
                                                                  {tr::M_SAVE_STATE, icons::kBag},       {tr::M_LOAD_STATE, icons::kRice},
                                                                  {tr::M_REWIND, icons::kCane},          {tr::M_BACK_TO_TITLE, icons::kCrown},
                                                                  {tr::M_QUIT, icons::kGhost}};
                        for (const auto& [l, ic] : kv) {
                            MenuItem it{l, nullptr, nullptr, [] {}};
                            if (l == std::string(tr::M_LANGUAGE)) it.value = val(tr::fill(tr::LANG_AUTO_IS, {{"lang", tr::info(tr::current()).name}})), it.change = chg;
                            if (l == std::string(tr::M_REWIND)) it.value = val(tr::OFF), it.change = chg;
                            it.icon = ic;
                            mm.items.push_back(it);
                        }
                    } else if (menu_shot == "picture") {
                        mm.title = tr::M_PICTURE;
                        mm.tabs = {tr::V_ORIGINAL, tr::V_REMASTERED};
                        mm.tab = getenv("AK_PIC_TAB") ? atoi(getenv("AK_PIC_TAB")) : 1;
                        const bool in_use = mm.tab == 1;
                        const std::string kv[][2] = {{tr::ART, in_use ? tr::V_40_YEAR : tr::V_ORIGINAL}, {tr::WIDESCREEN, in_use ? tr::V_ASPECT_AUTO : tr::V_ASPECT_OFF},
                                                     {tr::SMOOTH, in_use ? tr::V_AUTO_ON : tr::OFF}, {tr::SHADOWS_3D, in_use ? tr::ON : tr::OFF},
                                                     {tr::HUD, in_use ? tr::ON : tr::OFF}, {tr::PIC_USE, in_use ? std::string(tr::PIC_IN_USE) : std::string()}, {tr::SHADER, "sharp"}};
                        for (auto& p : kv) mm.items.push_back({p[0], val(p[1]), chg, nullptr});
                        mm.items.insert(mm.items.begin() + 6, {tr::FOOD, val(getenv("AK_FOOD") ? tr::V_HAMBURGER : tr::V_RICE_BALL), chg, nullptr,
                                                               [] { return icons::get(getenv("AK_FOOD") ? icons::kFoodBurger : icons::kFoodRice); }});
                        mm.items.push_back({page(tr::SHADER_SETTINGS), nullptr, nullptr, [] {}});
                        mm.items.push_back({tr::BACK, nullptr, nullptr, [] {}});
                        mm.footer = std::string(tr::PIC_TAB_HINT) + "  " + mm.footer;
                    } else if (menu_shot == "badge") {
                        const float bk = std::round(std::clamp(float(win_h) / 360.0f, 1.5f, 4.0f));
                        {
                            const char* e = getenv("AK_BADGE_SEP");
                            const std::string sep = e ? e : " ★ ";
                            draw_badge(ren, win_w, win_h, bk, tr::V_REMASTERED, std::string(tr::V_40_YEAR) + sep + std::string(tr::WIDESCREEN) + sep + std::string(tr::SHADOWS_3D), 1.f);
                        }
                        mm.title.clear();
                    } else if (menu_shot == "screen") {
                        mm.title = tr::M_SCREEN;
                        const std::string kv[][2] = {{tr::FULLSCREEN, tr::OFF}, {tr::INTEGER_SCALING, tr::OFF},
                                                     {tr::FRAME_RATE, tr::V_SCREENS},
                                                     {tr::SHOW_FPS, tr::OFF}, {tr::RUN_TIMER, tr::OFF}, {tr::SEED, tr::ON}};
                        for (auto& p : kv) mm.items.push_back({p[0], val(p[1]), chg, nullptr});
                        mm.items.push_back({tr::BACK, nullptr, nullptr, [] {}});
                    } else if (menu_shot == "controls") {
                        mm.title = tr::M_CONTROLS;
                        mm.tabs = {"P1", "P2", "P3", "P4"};
                        mm.tight = true;
                        mm.tab = getenv("AK_CTL_TAB") ? std::clamp(atoi(getenv("AK_CTL_TAB")), 0, 3) : 0;
                        const bool sw = getenv("AK_CTL_SWAP") && atoi(getenv("AK_CTL_SWAP"));
                        const std::string pad = mm.tab < 2 ? std::string("PS5 Controller") : std::string(tr::PAD_NONE);
                        mm.items.push_back({tr::CONTROLLER, val(mm.tab == 0 ? std::string(tr::KEYBOARD) + " | " + pad : pad), nullptr, nullptr});
                        mm.items.push_back({tr::PUNCH_JUMP, val(sw ? tr::V_SWAPPED : tr::V_STANDARD), chg, nullptr});
                        mm.items.push_back({tr::M_RUMBLE, val(tr::ON), chg, nullptr});
                        static const char* const kKey[Settings::kBinds] = {"Up", "Down", "Left", "Right", "Z", "X", "Return", "C",
                                                                           "C", "Tab", "F6", "F7", "F8", "Escape"};
                        const bool old = getenv("AK_BINDS_OLD") && atoi(getenv("AK_BINDS_OLD"));
                        for (int b : controls::rows(old)) {
                            const std::string btn = controls::button_name(Settings::kDefPad[b]);
                            mm.items.push_back({controls::name(controls::label_of(b, sw)), val(mm.tab == 0 ? std::string(kKey[b]) + " | " + btn : btn), nullptr, [] {}});
                        }
                        mm.items.push_back({tr::RESET_CONTROLS, nullptr, nullptr, [] {}});
                        mm.items.push_back({tr::BACK, nullptr, nullptr, [] {}});
                        mm.footer = std::string(tr::PIC_TAB_HINT) + "  " + mm.footer;
                    } else if (menu_shot == "sound") {
                        mm.title = tr::M_SOUND;
                        mm.items.push_back({tr::VOLUME, val("100%"), chg, nullptr});
                        mm.items.push_back({tr::BACK, nullptr, nullptr, [] {}});
                    } else if (menu_shot == "shader") {
                        mm.title = tr::fill(tr::SHADER_TITLE, {{"name", "sharp"}});
                        mm.footer = tr::KEYS_BACK;
                        mm.items.push_back({tr::SHADER_NONE, nullptr, nullptr, nullptr});
                        mm.items.push_back({tr::BACK, nullptr, nullptr, [] {}});
                    }
                    mm.sel = 1;
                    if (menu_shot == "controls" && getenv("AK_CTL_SEL")) mm.sel = atoi(getenv("AK_CTL_SEL"));
                    if (menu_shot == "run" || menu_shot == "run-edit" || menu_shot == "run-seed") {
                        RunSetup rs;
                        rs.seed = 420815, rs.length = 12, rs.lives = 3, rs.interludes = true;
                        rs.sel = menu_shot == "run" ? RunSetup::kLength : RunSetup::kSeed;
                        rs.editing = menu_shot == "run-edit", rs.digit = 2;
                        rs.draw(ren, win_w, win_h);
                    } else if (menu_shot == "lobby") {
                        Lobby lb;
                        lb.dev[0] = 0, lb.dev[1] = 1, lb.bots = 1, lb.lives = 5, lb.sel = Lobby::kBots;
                        if (const char* e = getenv("AK_LOBBY_SET"))
                            sscanf(e, "%d,%d,%d,%d,%d", &lb.cpu_level, &lb.time, &lb.stage, &lb.teams, &lb.sel);
                        if (const char* e = getenv("AK_LOBBY")) {
                            std::string v = e, devs = v.substr(0, v.find(':'));
                            const int joined = v.find(':') == std::string::npos ? 0 : atoi(v.substr(v.find(':') + 1).c_str());
                            lb.devs = {{0, "Z", "ESC", "ENTER"}};
                            for (size_t a = 0, n = 1; a < devs.size(); n++) {
                                const size_t b = std::min(devs.find(',', a), devs.size());
                                const std::string d = devs.substr(a, b - a);
                                const size_t p1 = d.find('.'), p2 = d.find('.', p1 + 1);
                                lb.devs.push_back({int(n), d.substr(0, p1), d.substr(p1 + 1, p2 - p1 - 1), d.substr(p2 + 1)});
                                a = b + 1;
                            }
                            for (int i = 0; i < 4; i++) lb.dev[i] = i < joined && i < int(lb.devs.size()) ? lb.devs[size_t(i)].dev : -1;
                            lb.bots = 0;
                            for (int i = 0; i < 70 * 3; i++) lb.draw(ren, win_w, win_h);
                        }
                        lb.draw(ren, win_w, win_h);
                    } else {
                        if (!mm.title.empty()) mm.draw(ren, win_w, win_h);
                    }
                }
                if (const char* mk = getenv("AK_MOCK")) {
                    ren.set_rom_font(&g.m.rom[sym::rom_oneBppCharacters], &g.m.rom[sym::rom_tiles_numbers]);
                    std::string all = mk;
                    for (size_t a = 0; a < all.size();) {
                        const size_t b = std::min(all.find(';', a), all.size());
                        const std::string it = all.substr(a, b - a);
                        a = b + 1;
                        float x, y, sz, w, h;
                        unsigned c;
                        int n = 0;
                        if (it.size() > 2 && it[0] == 'T' && sscanf(it.c_str() + 2, "%f %f %f %x %n", &x, &y, &sz, &c, &n) == 4)
                            ren.draw_text(win_w, win_h, {x, y, sz, c, it.substr(2 + size_t(n))});
                        else if (it.size() > 2 && it[0] == 'R' && sscanf(it.c_str() + 2, "%f %f %f %f %x", &x, &y, &w, &h, &c) == 5)
                            ren.draw_rect(win_w, win_h, x, y, w, h, c);
                    }
                }
                if (menu_test) {
                    ren.set_rom_font(&g.m.rom[sym::rom_oneBppCharacters], &g.m.rom[sym::rom_tiles_numbers]);
                    const float k = 3;
                    ren.draw_rect(win_w, win_h, 40, 40, 9 * k * 34, 8 * k * 8, 0x101828e0);
                    ren.draw_rect(win_w, win_h, 40, 40, 9 * k * 34, 3 * k, 0xd8202cff);
                    ren.draw_text(win_w, win_h, {60, 60, k * 1.25f, 0xffd040ff, "Alex Kidd in Miracle World"});
                    ren.draw_text(win_w, win_h, {60, 110, k, 0xffffffff, "Art             40 Year"});
                    ren.draw_text(win_w, win_h, {60, 140, k, 0xb8c0d0ff, "Widescreen      16:9"});
                    ren.draw_text(win_w, win_h, {60, 170, k, 0xb8c0d0ff, "Smooth motion   Auto"});
                    ren.draw_text(win_w, win_h, {60, 200, k, 0xb8c0d0ff, "Volume 80%  (F9: art)"});
                }
                ren.finish();
                if (to_bench) {
                    const auto b2 = std::chrono::steady_clock::now();
                    dev->finish();
                    const auto b3 = std::chrono::steady_clock::now();
                    const double ms = std::chrono::duration<double, std::milli>(b3 - b0).count();
                    if (bench_csv) {
                        auto d = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
                        fprintf(bench_csv, "%d,%.3f,%.3f,%.3f,%.3f", f, bench_game_ms, d(b0, b1), d(b1, b2), d(b2, b3));
                        for (int i = 0; i < 11; i++) fprintf(bench_csv, ",%.3f", (render::prof::g.ns[i] - bench_prof0[i]) / 1e6);
                        fprintf(bench_csv, ",%d,%d\n", g.m.ram[sym::v_gameState & 0x1fff], g.m.ram[sym::v_level & 0x1fff]);
                    }
                    if (bench_n < 3) st_mark(bench_n == 0 ? "frame 1" : bench_n == 1 ? "frame 2" : "frame 3");
                    bench_total += ms;
                    bench_max = std::max(bench_max, ms);
                    bench_n++;
                    if (getenv("AK_BENCH_EACH")) fprintf(stderr, "frame %d: %.2f ms\n", f, ms);
                    if (!to_video && !shots.count(f)) continue;
                }
                std::vector<uint32_t> flip;
                if (!dev->read(target, flip)) fprintf(stderr, "akrun: couldn't read the picture back\n");
                for (uint32_t& p : flip) p = (p & 0xff00ff00u) | ((p >> 16) & 0xff) | ((p & 0xff) << 16);
                if (to_video) {
                    if (!vpipe) {
                        char cmd[1024];
                        snprintf(cmd, sizeof cmd,
                                 "ffmpeg -v error -y -f rawvideo -pix_fmt bgra -s %dx%d -r 60 -i - -c:v libx264 "
                                 "-preset medium -crf 18 -pix_fmt yuv420p '%s'",
                                 win_w, win_h, video.c_str());
                        vpipe = popen(cmd, "w");
                    }
                    if (vpipe) fwrite(flip.data(), 4, flip.size(), vpipe);
                }
                if (shots.count(f)) {
                    snprintf(name, sizeof name, "%s/gl_%05d.png", out.c_str(), f);
                    write_png(name, flip.data(), win_w, win_h);
                }
            }
#endif
        }
    }
    if (!dump_level.empty()) {
        const std::vector<uint8_t>& rom = g.m.rom;
        auto at = [&](size_t o) { return o < rom.size() ? rom[o] : uint8_t(0); };
        auto w = [&](size_t o) { return uint16_t(at(o) | at(o + 1) << 8); };
        auto off = [](int b, uint16_t a) { return size_t((b & 0x0f) * 0x4000 + (a & 0x3fff)); };
        const int lv = g.m.ram[sym::v_level & 0x1fff];
        const size_t d = w(0x66d6 + 2 * size_t(lv - 1));
        const int bank = at(d) & 0x0f, Wd = std::min(16, at(d + 7) + 1), Ht = std::min(16, at(d + 8) + 1);
        const uint16_t lay = w(d + 1), lay2 = w(d + 3), meta = w(d + 10);
        fprintf(stderr, "akrun: level %d: %dx%d screens, start %d,%d, scroll flags %02x\n", lv, Wd, Ht, at(d + 5), at(d + 6), at(d + 9));
        auto unpack = [&](size_t o, std::vector<uint8_t>& out) {
            out.clear();
            for (int guard = 0; guard < 400; guard++) {
                const uint8_t a = at(o);
                if (a == 0) return out.size() == 192;
                if (a & 0x80) {
                    for (int i = 0; i < (a & 0x7f); i++) out.push_back(at(o + 1 + size_t(i)));
                    o += 1 + size_t(a & 0x7f);
                } else out.insert(out.end(), a, at(o + 1)), o += 2;
                if (out.size() > 192) return false;
            }
            return false;
        };
        for (int pass = 0; pass < 2; pass++) {
            const int PW = Wd * 256, PH = Ht * 192;
            std::vector<uint32_t> px(size_t(PW) * PH, 0xff202020);
            for (int r = 0; r < Ht; r++)
                for (int k = 0; k < Wd; k++) {
                    const uint16_t sp = pass == 0 ? w(off(bank, uint16_t(w(off(bank, uint16_t(lay + 2 * r))) + 2 * k)))
                                                  : w(off(bank, uint16_t(w(off(bank, uint16_t(lay2 + 2 * k))) + 2 * r)));
                    std::vector<uint8_t> scr;
                    if (!unpack(off(bank, sp), scr)) continue;
                    for (int by = 0; by < 12; by++)
                        for (int bx = 0; bx < 16; bx++) {
                            const size_t mp = off(5, w(off(5, uint16_t(meta + 2 * scr[size_t(by * 16 + bx)]))));
                            for (int q = 0; q < 4; q++) {
                                const uint16_t e = w(mp + 2 * size_t(q));
                                for (int py = 0; py < 8; py++)
                                    for (int x = 0; x < 8; x++) {
                                        const uint8_t* pat = g.m.vdp.vram + (e & 0x1ff) * 32 + ((e & 0x400) ? 7 - py : py) * 4;
                                        const int bit = (e & 0x200) ? x : 7 - x;
                                        const int ci = ((pat[0] >> bit) & 1) | (((pat[1] >> bit) & 1) << 1) | (((pat[2] >> bit) & 1) << 2) | (((pat[3] >> bit) & 1) << 3);
                                        const int X = k * 256 + bx * 16 + (q & 1) * 8 + x, Y = r * 192 + by * 16 + (q >> 1) * 8 + py;
                                        px[size_t(Y) * PW + X] = sms::Vdp::colour(g.m.vdp.cram[ci | ((e & 0x800) ? 16 : 0)]);
                                    }
                            }
                        }
                    for (int x = 0; x < 256; x++) px[size_t(r * 192) * PW + k * 256 + x] = 0xff0000ff;
                    for (int y = 0; y < 192; y++) px[size_t(r * 192 + y) * PW + k * 256] = 0xff0000ff;
                }
            write_png(pass == 0 ? dump_level : dump_level + ".cols.png", px.data(), PW, PH);
        }
    }
    if (!stage_png.empty()) {
        game::miracle::StageDump sd;
        game::miracle::stage_dump = &sd;
        game::miracle::Stage st;
        st.level = g.m.ram[sym::v_level & 0x1fff];
        st.castle = st.level == 11 || st.level == 16 ? st.level : 0;
        if (g.run.on && g.run.cur.level == st.level) st = g.run.cur;
        const std::vector<uint8_t> rom(g.m.rom.begin(), g.m.rom.end());
        game::miracle::check_stage(rom, st);
        game::miracle::stage_dump = nullptr;
        const int W = sd.C * 16, H = sd.R * 16;
        std::vector<uint32_t> px(size_t(W) * size_t(H), 0xff000000u);
        auto col = [&](int c) {
            const uint8_t v = g.m.vdp.cram[c & 31];
            const uint32_t r8 = (v & 3) * 85, g8 = ((v >> 2) & 3) * 85, b8 = ((v >> 4) & 3) * 85;
            return 0xff000000u | (r8 << 16) | (g8 << 8) | b8;
        };
        for (int y = 0; y < sd.R; y++)
            for (int x = 0; x < sd.C; x++) {
                const int b = sd.b[size_t(y * sd.C + x)];
                if (b < 0 || sd.words.empty()) continue;
                for (int t = 0; t < 4; t++) {
                    const uint16_t w = sd.words[size_t(4 * b + t)];
                    const int tile = w & 0x1ff, pal = (w >> 11) & 1;
                    const bool hf = (w >> 9) & 1, vf = (w >> 10) & 1;
                    for (int py = 0; py < 8; py++)
                        for (int pxx = 0; pxx < 8; pxx++) {
                            const int sy = vf ? 7 - py : py, sx = hf ? pxx : 7 - pxx;
                            const uint8_t* row = &g.m.vdp.vram[(tile * 32 + sy * 4) & 0x3fff];
                            const int c = ((row[0] >> sx) & 1) | (((row[1] >> sx) & 1) << 1) | (((row[2] >> sx) & 1) << 2) | (((row[3] >> sx) & 1) << 3);
                            const int X = x * 16 + (t & 1) * 8 + pxx, Y = y * 16 + (t >> 1) * 8 + py;
                            px[size_t(Y) * size_t(W) + size_t(X)] = col(c + 16 * pal);
                        }
                }
            }
        for (const auto& t : sd.things) {
            const int X0 = t.sc * 256 + t.x, Y0 = t.sr * 192 + t.y;
            const bool end = t.kind == 0x44 || t.kind == 0x1c, money = t.kind == 0x3c;
            const uint32_t c = end ? 0xff00ffffu : money ? 0xffffffffu : 0xff2020ffu;
            for (int i = 0; i < 16; i++)
                for (int k : {0, 15}) {
                    auto put = [&](int X, int Y) { if (X >= 0 && Y >= 0 && X < W && Y < H) px[size_t(Y) * size_t(W) + size_t(X)] = c; };
                    put(X0 + i, Y0 + k), put(X0 + k, Y0 + i);
                }
        }
        write_png(stage_png, px.data(), W, H);
        fprintf(stderr, "akrun: stage picture %s (level %d, %dx%d blocks, %zu things)\n", stage_png.c_str(), st.level, sd.C, sd.R, sd.things.size());
        if (!art.empty() && !sd.words.empty()) {
            const int sc = art.scale(), AW = sd.C * 16 * sc, AH = sd.R * 16 * sc;
            std::vector<uint32_t> ap(size_t(AW) * size_t(AH), 0xff000000u | art.colour(g.m.vdp.cram[16]));
            for (int y = 0; y < sd.R; y++)
                for (int x = 0; x < sd.C; x++) {
                    const int b = sd.b[size_t(y * sd.C + x)];
                    if (b < 0) continue;
                    for (int t = 0; t < 4; t++) {
                        const uint16_t w = sd.words[size_t(4 * b + t)];
                        const int tile = w & 0x1ff, pal = (w >> 11) & 1;
                        const bool hf = (w >> 9) & 1, vf = (w >> 10) & 1;
                        const uint8_t* pat = &g.m.vdp.vram[(tile * 32) & 0x3fff];
                        const uint8_t* c16 = &g.m.vdp.cram[16 * pal];
                        const render::ArtPack::Entry e = art.find(pat, c16);
                        for (int py = 0; py < 8 * sc; py++)
                            for (int pxx = 0; pxx < 8 * sc; pxx++) {
                                const int X = (x * 16 + (t & 1) * 8) * sc + pxx, Y = (y * 16 + (t >> 1) * 8) * sc + py;
                                const int ux = hf ? 8 * sc - 1 - pxx : pxx, uy = vf ? 8 * sc - 1 - py : py;
                                const int gx = ux / sc, gy = uy / sc;
                                const uint8_t* row = pat + gy * 4;
                                const int bit = 7 - gx;
                                const int ci = ((row[0] >> bit) & 1) | (((row[1] >> bit) & 1) << 1) | (((row[2] >> bit) & 1) << 2) | (((row[3] >> bit) & 1) << 3);
                                uint32_t v = (e.px || e.material) ? art.pixel(e, ux, uy, X, Y) : 0;
                                if (e.material && ci == 0) v = 0;
                                if ((v >> 24) < 0x80) v = ci ? (0xff000000u | art.colour(c16[ci])) : 0;
                                if (v) ap[size_t(Y) * size_t(AW) + size_t(X)] = 0xff000000u | (v & 0xffffff);
                            }
                    }
                }
            write_png(stage_png + ".art.png", ap.data(), AW, AH);
            if (FILE* ft = fopen((stage_png + ".txt").c_str(), "w")) {
                fprintf(ft, "# level %d blocks %d %d scale %d\n", st.level, sd.C, sd.R, sc);
                for (const auto& t : sd.things) fprintf(ft, "thing %d %d %02x %d %d\n", t.sr, t.sc, t.kind, t.x, t.y);
                fprintf(ft, "%s", st.route.c_str());
                fclose(ft);
            }
        }
    }
    if (const char* es = getenv("AK_EDGE_SCAN"); es && g.builder.wide.map) {
        const render::LevelMap& lm = *g.builder.wide.map;
        const uint8_t* vram = g.m.vdp.vram;
        const uint8_t* cram = g.m.vdp.cram;
        auto pix = [&](uint16_t e, int x, int y) {
            const int px = (e & 0x200) ? 7 - x : x, py = (e & 0x400) ? 7 - y : y;
            const uint8_t* q = vram + (e & 0x1ff) * 32 + py * 4;
            const int bit = 7 - px;
            const int ci = ((q[0] >> bit) & 1) | (((q[1] >> bit) & 1) << 1) | (((q[2] >> bit) & 1) << 2) | (((q[3] >> bit) & 1) << 3);
            return int(cram[ci + ((e & 0x800) ? 16 : 0)] & 63);
        };
        int plain_n[64] = {};
        for (int r = 0; r < lm.rows; r++)
            for (int c = 0; c < lm.cols; c++) {
                const uint16_t e = lm.at(c, r);
                if (e == render::kNoTile || (e & 0x8000)) continue;
                const int v0 = pix(e, 0, 0);
                bool one = true;
                for (int k = 1; k < 64 && one; k++) one = pix(e, k & 7, k >> 3) == v0;
                if (one) plain_n[v0]++;
            }
        const int bgc = int(std::max_element(plain_n, plain_n + 64) - plain_n);
        auto at_side = [&](uint16_t e, int side, int k) {
            return side == 0 ? pix(e, k, 0) : side == 1 ? pix(e, 7, k) : side == 2 ? pix(e, k, 7) : pix(e, 0, k);
        };
        struct Px { int col = 0, n = 0, same = 0, same_open = 0, open = 0, c = 0, r = 0; uint16_t e = 0; };
        std::map<std::pair<uint64_t, int>, Px> seen;
        for (int r = 0; r < lm.rows; r++)
            for (int c = 0; c < lm.cols; c++) {
                const uint16_t e = lm.at(c, r);
                if (e == render::kNoTile) continue;
                uint64_t key = 0xcbf29ce484222325ull;
                for (int k = 0; k < 64; k++) key = (key ^ uint64_t(pix(e, k & 7, k >> 3))) * 0x100000001b3ull;
                for (int side = 0; side < 4; side++) {
                    const int dc = side == 1 ? 1 : side == 3 ? -1 : 0, dr = side == 2 ? 1 : side == 0 ? -1 : 0;
                    const int nc = c + dc, nr = r + dr;
                    if (nc < 0 || nr < 0 || nc >= lm.cols || nr >= lm.rows) continue;
                    const uint16_t ne = lm.at(nc, nr);
                    if (ne == render::kNoTile) continue;
                    for (int k = 0; k < 8; k++) {
                        const int v = at_side(e, side, k), w = at_side(ne, (side + 2) & 3, k);
                        Px& p = seen[{key, side * 8 + k}];
                        p.col = v, p.n++;
                        if (v == w) p.same++, p.same_open += !(ne & 0x8000);
                        if (v != bgc && w == bgc && !(ne & 0x8000)) {
                            if (!p.open) p.c = c, p.r = r, p.e = e;
                            p.open++;
                        }
                    }
                }
            }
        uint64_t open_cols = 0;
        for (int i = 0; i < 64; i++) open_cols |= plain_n[i] ? 1ull << i : 0;
        if (FILE* fo = fopen(es, "a")) {
            for (const auto& [k, p] : seen)
                fprintf(fo, "%016llx %d %02x %d %d %d %d %d %04x %d %02x %016llx %d\n", (unsigned long long)k.first, k.second, p.col, p.n,
                        p.same, p.open, p.c, p.r, p.e, g.m.ram[sym::v_level & 0x1fff], bgc, (unsigned long long)open_cols, p.same_open);
            fclose(fo);
        }
    }
    if (const char* ls = getenv("AK_LAVA_SCAN"); ls && g.builder.wide.map) {
        const render::LevelMap& lm = *g.builder.wide.map;
        const uint8_t* vram = g.m.vdp.vram;
        auto ent = [&](int c, int r) { return c < 0 || r < 0 || c >= lm.cols || r >= lm.rows || lm.at(c, r) == render::kNoTile ? -1 : int(lm.at(c, r)); };
        auto coloured = [&](int e) {
            const uint8_t* q = vram + (e & 0x1ff) * 32;
            int n = 0;
            for (int y = 0; y < 8; y++) n += __builtin_popcount(uint8_t(q[y * 4] | q[y * 4 + 1] | q[y * 4 + 2] | q[y * 4 + 3]));
            return n;
        };
        auto plain = [&](int c, int r) { const int e = ent(c, r); return e >= 0 && (e & 0xe000) == 0x8000 && coloured(e) == 64; };
        auto open = [&](int c, int r) { const int e = ent(c, r); return e >= 0 && !(e & 0x8000); };
        auto solid = [&](int c, int r) { const int e = ent(c, r); return e >= 0 && (e & 0x8000); };
        if (FILE* fo = fopen(ls, "a")) {
            for (int r = 1; r < lm.rows; r++)
                for (int c = 0; c < lm.cols; c++) {
                    if (!plain(c, r)) continue;
                    for (int vert = 0; vert < 2; vert++) {
                        if (!open(c, vert ? r + 1 : r - 1)) continue;
                        for (int side = 0; side < 2; side++) {
                            const int cs = side ? c + 1 : c - 1, dn = vert ? -1 : 1;
                            if (!open(cs, r) || solid(cs, r + dn) || (open(cs, r + dn) && solid(cs, r + 2 * dn))) continue;
                            if (coloured(ent(cs, r)) <= 32) continue;
                            const int ov = ent(c, vert ? r + 1 : r - 1), eb = ent(cs, r);
                            const uint8_t* cram = g.m.vdp.cram;
                            auto back = [&](int e, int x, int y) {
                                if (e & 0x200) x = 7 - x;
                                if (e & 0x400) y = 7 - y;
                                const uint8_t* q = vram + (e & 0x1ff) * 32 + y * 4;
                                const int ci = ((q[0] >> (7 - x)) & 1) | (((q[1] >> (7 - x)) & 1) << 1) | (((q[2] >> (7 - x)) & 1) << 2) | (((q[3] >> (7 - x)) & 1) << 3);
                                return ci == 0 || (cram[ci | ((e & 0x800) ? 16 : 0)] & 63) == (cram[0] & 63);
                            };
                            bool through = false;
                            for (int py = 0; py < 6; py++)
                                for (int px = 0; px < 6; px++) {
                                    if (std::sqrt((5.5 - px) * (5.5 - px) + (5.5 - py) * (5.5 - py)) <= 6) continue;
                                    const int y = vert ? 7 - py : py;
                                    through |= back(ov, side ? 7 - px : px, y) && !back(eb, side ? 0 : 7, y);
                                }
                            fprintf(fo, "%d %d %d %d %d %04x %04x %04x %d %d %s\n", g.m.ram[sym::v_level & 0x1fff], c, r, vert, side, ent(c, r), eb, ov,
                                    coloured(eb), coloured(ov), through ? "square" : "round");
                        }
                    }
                }
            fclose(fo);
        }
    }
    if (!dump_map.empty() && g.builder.wide.map) {
        const render::LevelMap& lm = *g.builder.wide.map;
        const int W = lm.cols * 8, H = lm.rows * 8;
        std::vector<uint32_t> px(size_t(W) * H);
        const uint8_t* vram = g.m.vdp.vram;
        for (int r = 0; r < lm.rows; r++)
            for (int c = 0; c < lm.cols; c++) {
                const uint16_t e = lm.at(c, r);
                if (e == render::kNoTile) continue;
                for (int py = 0; py < 8; py++)
                    for (int x = 0; x < 8; x++) {
                        const uint8_t* pat = vram + (e & 0x1ff) * 32 + ((e & 0x400) ? 7 - py : py) * 4;
                        const int bit = (e & 0x200) ? x : 7 - x;
                        const int ci = ((pat[0] >> bit) & 1) | (((pat[1] >> bit) & 1) << 1) | (((pat[2] >> bit) & 1) << 2) |
                                       (((pat[3] >> bit) & 1) << 3);
                        px[size_t(r * 8 + py) * W + c * 8 + x] = sms::Vdp::colour(g.m.vdp.cram[ci | ((e & 0x800) ? 16 : 0)]);
                    }
            }
        write_png(dump_map, px.data(), W, H);
        if (FILE* fe = fopen((dump_map + ".txt").c_str(), "w")) {
            for (int r = 0; r < lm.rows; r++) {
                for (int c = 0; c < lm.cols; c++) fprintf(fe, "%04x ", lm.at(c, r));
                fprintf(fe, "\n");
            }
            fclose(fe);
        }
    }
    if (!dump_map_art.empty() && g.builder.wide.map) {
        const render::LevelMap& lm = *g.builder.wide.map;
        const uint8_t* vram = g.m.vdp.vram;
        const uint8_t* cram = g.m.vdp.cram;
        int n = 0;
        for (int r0 = 0; r0 < lm.rows; r0 += 28)
            for (int c0 = 0; c0 < lm.cols; c0 += 32) {
                std::vector<uint32_t> bg(256 * 224, 0xff000000u | sms::Vdp::colour(cram[0]));
                std::string bgt = "# col row key_palette key_any hflip vflip priority\n";
                std::set<uint16_t> kinds;
                for (int r = 0; r < 28; r++)
                    for (int c = 0; c < 32; c++) {
                        const uint16_t e = (r0 + r < lm.rows && c0 + c < lm.cols) ? lm.at(c0 + c, r0 + r) : render::kNoTile;
                        if (e == render::kNoTile) continue;
                        kinds.insert(e);
                        const uint8_t* pat = vram + (e & 0x1ff) * 32;
                        const uint8_t* pal = cram + ((e & 0x800) ? 16 : 0);
                        for (int y = 0; y < 8; y++)
                            for (int x = 0; x < 8; x++) {
                                const int px = (e & 0x200) ? 7 - x : x, py = (e & 0x400) ? 7 - y : y;
                                const uint8_t* q = pat + py * 4;
                                const int bit = 7 - px;
                                const int ci = ((q[0] >> bit) & 1) | (((q[1] >> bit) & 1) << 1) | (((q[2] >> bit) & 1) << 2) |
                                               (((q[3] >> bit) & 1) << 3);
                                bg[(r * 8 + y) * 256 + c * 8 + x] = sms::Vdp::colour(pal[ci]);
                            }
                        char line[160];
                        snprintf(line, sizeof line, "%d %d %016llx %016llx %d %d %d\n", c, r,
                                 (unsigned long long)render::tile_key(pat, pal), (unsigned long long)render::pattern_key(pat),
                                 (e >> 9) & 1, (e >> 10) & 1, (e >> 12) & 1);
                        bgt += line;
                    }
                if (kinds.size() < 3) continue;
                char bn[600];
                snprintf(bn, sizeof bn, "%s/m%04d_bg.png", dump_map_art.c_str(), n);
                write_png(bn, bg.data(), 256, 224);
                snprintf(bn, sizeof bn, "%s/m%04d_bg.txt", dump_map_art.c_str(), n);
                if (FILE* fo = fopen(bn, "w")) {
                    fprintf(fo, "# cram ");
                    for (int i = 0; i < 32; i++) fprintf(fo, "%02x", cram[i] & 63);
                    fprintf(fo, "\n# level %d\n", g.m.ram[sym::v_level & 0x1fff]);
                    fputs(bgt.c_str(), fo);
                    fclose(fo);
                }
                n++;
            }
    }
    if (!save_state_path.empty()) {
        std::string err;
        if (!g.save_state(save_state_path, &err)) fprintf(stderr, "akrun: %s\n", err.c_str());
    }
    if (vpipe) pclose(vpipe);
    if (bench_csv) fclose(bench_csv);
#ifdef AK_EGL
    if (bench_n && use_gl)
        printf("bench: %d frames at %dx%d, %.2f ms average, %.2f worst\n", bench_n, win_w, win_h, bench_total / bench_n,
               bench_max);
#endif
    if (bench_n && !use_gl) printf("bench: %d frames, the game's frame %.2f ms average, %.2f worst\n", bench_n, bench_total / bench_n, bench_max);
    if (trace) fclose(trace);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    printf("akrun: %d frames in %.2f s (%.0f fps); blocks %llu, by the interpreter %llu (%llu places)\n", frames, secs,
           frames / secs, (unsigned long long)rt::stats.blocks, (unsigned long long)rt::stats.interp_blocks,
           (unsigned long long)rt::stats.missed_new);
    {
        int solid = 0, content = 0;
        for (uint32_t px : g.cur->canvas) {
            content += (px >> 24) & render::kPxContent ? 1 : 0;
            solid += (px >> 24) & render::kPxSolid ? 1 : 0;
        }
        printf("akrun: canvas %d pixels drawn, %d solid\n", content, solid);
    }
    printf("akrun: level map %s (%dx%d tiles, screen at %d,%d, match %.2f), sprites %zu\n",
           g.builder.wide.locked ? "locked" : "off", g.builder.wide.map ? g.builder.wide.map->cols : 0,
           g.builder.wide.map ? g.builder.wide.map->rows : 0, g.builder.wide.cam_x, g.builder.wide.cam_y,
           g.builder.wide.score, g.cur->sprites.size());
    if (use_gl) printf("akrun: camera snaps %d (frames the widescreen camera moved other than the game's scroll; AK_SNAP_DEBUG=1 lists them)\n",
                       g.builder.wide.snaps);
    if (ref) printf("akrun: lockstep %s\n", diverged < 0 ? "identical every frame" : "DIVERGED");
    if (engine_mode >= 1 || engine::any_enabled()) engine::print_stats(stdout);
    if (!patch_lock.empty())
        printf("engine: the patches saw %llu entity events (digest %016llx)\n",
               (unsigned long long)engine::hooks::entity_event_total(), (unsigned long long)engine::hooks::entity_event_digest());
    {
        const engine::hooks::SpawnStats& sp = engine::hooks::spawn_stats();
        if (sp.early_runs || sp.boundaries) engine::hooks::spawn_print_stats(stdout);
    }
    if (engine_mode == 2) {
        printf("engine: the checker, each routine against the original:\n");
        const uint64_t bad = engine::verify_report(stdout);
        printf("engine: %llu mismatches\n", (unsigned long long)bad);
        if (bad) return 1;
    }
    if (!missed_path.empty()) rt::dump_missed(missed_path.c_str());
    if (!wav_path.empty()) {
        if (FILE* w = fopen(wav_path.c_str(), "wb")) {
            const uint32_t bytes = uint32_t(wav.size() * 2), rate = 48000, brate = rate * 4;
            const uint16_t fmt = 1, ch = 2, align = 4, bits = 16;
            const uint32_t riff = 36 + bytes, sixteen = 16;
            fwrite("RIFF", 1, 4, w), fwrite(&riff, 4, 1, w), fwrite("WAVEfmt ", 1, 8, w), fwrite(&sixteen, 4, 1, w);
            fwrite(&fmt, 2, 1, w), fwrite(&ch, 2, 1, w), fwrite(&rate, 4, 1, w), fwrite(&brate, 4, 1, w);
            fwrite(&align, 2, 1, w), fwrite(&bits, 2, 1, w), fwrite("data", 1, 4, w), fwrite(&bytes, 4, 1, w);
            fwrite(wav.data(), 2, wav.size(), w);
            fclose(w);
        }
    }
    return diverged < 0 ? 0 : 1;
}
