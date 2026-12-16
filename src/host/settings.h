#pragma once
#include <map>
#include <string>

struct Settings {
    std::string rom;
    std::string language = "auto";
    int widescreen = 1;
    int smooth = 1;
    int vsync = 1;
    int fps = 0;
    std::string shader = "sharp";
    int fx = 1;
    float strength = 0.5f;
    int integer_scale = 0;
    int low_gpu_cap = 0;
    int touch_size = 100;
    int touch_opacity = 100;
    int gfx_gl = 0;
    int enhanced = 1;
    int pre[2][6] = {{0, 1, 0, 0, 0, 0}, {1, 1, 1, 1, 1, 1}};
    bool pre_seen = false;
    bool wide_per_art = false;
    bool pad_by_name = false;
    bool pad_place[4] = {};
    void keep_preset() {
        int* q = pre[enhanced & 1];
        q[0] = art, q[1] = widescreen, q[2] = smooth, q[3] = fx, q[4] = hud, q[5] = shake;
    }
    void use_preset(int p) {
        enhanced = p & 1;
        const int* q = pre[enhanced];
        art = q[0], widescreen = q[1], smooth = q[2], fx = q[3], hud = q[4], shake = q[5];
    }
    int art = 1;
    int fullscreen = 0;
    int fullscreen_chosen = 0;
    int fullscreen_exclusive = 0;
    int show_fps = 0;
    int volume = 100;
    int fm = 0;
    int hud = 1;
    int swap_buttons[4] = {};
    int shake = 1;
    enum { kUp, kDown, kLeft, kRight, kPunch, kJump, kPause, kThird, kRewind, kFast, kArt, kSave, kLoad, kMenu, kBinds };
    static constexpr int kOldBinds = 8;
    static constexpr int kPadLT = 32, kPadRT = 33;
    static constexpr int kDefKey[kBinds] = {82, 81, 80, 79, 29, 27, 40, 6, 6, 43, 63, 64, 65, 41};
    static constexpr int kDefPad[kBinds] = {11, 12, 13, 14, 2, 0, 6, 3, kPadLT, kPadRT, 9, 7, 8, 4};
    int key[kBinds] = {82, 81, 80, 79, 29, 27, 40, 6, 6, 43, 63, 64, 65, 41};
    int padb[4][kBinds] = {{11, 12, 13, 14, 2, 0, 6, 3, kPadLT, kPadRT, 9, 7, 8, 4}, {11, 12, 13, 14, 2, 0, 6, 3, kPadLT, kPadRT, 9, 7, 8, 4},
                           {11, 12, 13, 14, 2, 0, 6, 3, kPadLT, kPadRT, 9, 7, 8, 4}, {11, 12, 13, 14, 2, 0, 6, 3, kPadLT, kPadRT, 9, 7, 8, 4}};
    static bool live(int b, bool old = false) { return b != kThird && (!old || b < kRewind); }
    static int owner(const int* binds, int v, bool old = false) {
        for (int b = 0; b < kBinds; b++)
            if (live(b, old) && binds[b] == v) return b;
        return -1;
    }
    static void assign(int* binds, int b, int v, bool old = false) {
        for (int o = 0; o < kBinds; o++)
            if (o != b && live(o, old) && binds[o] == v) binds[o] = binds[b];
        binds[b] = v;
    }
    int rumble[4] = {1, 1, 1, 1};
    int rewind = 1;
    int show_seed = 1;
    int timer = 0;
    int arena = 0;
    int arena_bots = 3, arena_lives = 5, arena_enemies = 0, arena_target = 20;
    int arena_cpu = 1, arena_time = 0, arena_stage = 0, arena_teams = 0;
    int food = 0;
    int pack_ask = 0;
    int run_length = 12, run_interludes = 1, run_lives = 3;
    std::map<std::string, float> shader_params;

    static void take_new_defaults(int* b, bool is_key);
    void load(const std::string& path);
    void save(const std::string& path) const;
};
