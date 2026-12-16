#include "settings.h"
#include "safe_file.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <cstdlib>
#include <cstring>

void Settings::take_new_defaults(int* b, bool is_key) {
    static const int kKeys[] = {15, 21, 25, 5, 17, 16, 6, 27, 29, 24, 12, 18, 23, 28, 20, 11, 10, 8};
    static const int kButtons[] = {10, 7, 8, 9, 4, kPadLT, kPadRT};
    for (int j = kOldBinds; j < kBinds; j++) {
        b[j] = is_key ? kDefKey[j] : kDefPad[j];
        if (owner(b, b[j]) == j) continue;
        b[j] = -1;
        int pick = -1;
        const int* c = is_key ? kKeys : kButtons;
        const int cn = int(is_key ? std::size(kKeys) : std::size(kButtons));
        for (int i = 0; i < cn && pick < 0; i++)
            if (owner(b, c[i]) < 0) pick = c[i];
        b[j] = pick;
    }
}

void Settings::load(const std::string& path) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return;
    char line[1024];
    bool hud_seen = false, old_hud_seen = false, old_hud_on = false;
    int old_shake = -1;
    bool pad_seen[4] = {}, rumble_seen[4] = {};
    while (fgets(line, sizeof line, f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        std::string k = line, v = eq + 1;
        while (!v.empty() && (v.back() == '\n' || v.back() == '\r')) v.pop_back();
        const int i = atoi(v.c_str());
        if (k == "rom") rom = v;
        else if (k == "language") language = v;
        else if (k == "widescreen") widescreen = i;
        else if (k == "smooth") smooth = i;
        else if (k == "vsync") vsync = i;
        else if (k == "fps") fps = i;
        else if (k == "shader") shader = v;
        else if (k == "fx3d") fx = i == 0 ? 0 : 1;
        else if (k == "strength") strength = float(atof(v.c_str()));
        else if (k == "integer_scale") integer_scale = i;
        else if (k == "low_gpu_cap") low_gpu_cap = std::clamp(i, 0, 2);
        else if (k == "gfx_gl") gfx_gl = i ? 1 : 0;
        else if (k == "touch_size") touch_size = std::clamp(i, 50, 150);
        else if (k == "touch_opacity") touch_opacity = std::clamp(i, 20, 100);
        else if (k == "enhanced") enhanced = i ? 1 : 0;
        else if ((k == "preset0" || k == "preset1") && sscanf(v.c_str(), "%d,%d,%d,%d,%d,%d", &pre[k[6] - '0'][0], &pre[k[6] - '0'][1], &pre[k[6] - '0'][2], &pre[k[6] - '0'][3], &pre[k[6] - '0'][4], &pre[k[6] - '0'][5]) >= 4)
            pre_seen = true;
        else if (k == "wide_per_art") wide_per_art = i != 0;
        else if (k == "pad_by_name") pad_by_name = i != 0;
        else if (k.rfind("pad_place", 0) == 0 && k.size() == 10 && k[9] >= '1' && k[9] <= '4') pad_place[k[9] - '1'] = i != 0;
        else if (k == "keys" || k.rfind("pad_buttons", 0) == 0) {
            const int pl = k == "keys" || k.size() != 12 ? -1 : k[11] - '1';
            if (k != "keys" && k != "pad_buttons" && (pl < 0 || pl > 3)) continue;
            const bool is_key = k == "keys";
            int t[kBinds], n = 0;
            for (const char* c = v.c_str(); n < kBinds && *c;) {
                char* e = nullptr;
                const long x = strtol(c, &e, 10);
                if (e == c) break;
                t[n++] = int(x);
                c = *e == ',' ? e + 1 : e;
                if (*e != ',') break;
            }
            if (n == kOldBinds || n == kBinds)
                for (int q = 0; q < 4; q++) {
                    if (is_key ? q > 0 : pl >= 0 ? q != pl : pad_seen[q]) continue;
                    int* b = is_key ? key : padb[q];
                    if (pl >= 0) pad_seen[q] = true;
                    for (int j = 0; j < n; j++)
                        b[j] = is_key ? (t[j] >= 1 && t[j] < 512 ? t[j] : b[j])
                                      : (t[j] >= 0 && t[j] < 26) || t[j] == kPadLT || t[j] == kPadRT || (t[j] == -1 && j >= kOldBinds) ? t[j] : b[j];
                    if (n == kOldBinds) take_new_defaults(b, is_key);
                }
        }
        else if (k == "art") art = i >= 0 && i <= 2 ? i : 1;
        else if (k == "fullscreen") fullscreen = i;
        else if (k == "fullscreen_chosen") fullscreen_chosen = i ? 1 : 0;
        else if (k == "fullscreen_exclusive") fullscreen_exclusive = i ? 1 : 0;
        else if (k == "show_fps") show_fps = i;
        else if (k == "volume") volume = i;
        else if (k == "fm_music") fm = i ? 1 : 0;
        else if (k == "arena") arena = i >= 0 && i <= 6 ? i : 0;
        else if (k == "arena_bots") arena_bots = i >= 0 && i <= 3 ? i : 3;
        else if (k == "arena_lives") arena_lives = i >= 1 && i <= 9 ? i : 5;
        else if (k == "arena_enemies") arena_enemies = i ? 1 : 0;
        else if (k == "arena_target") arena_target = i >= 1 && i <= 99 ? i : 20;
        else if (k == "arena_cpu") arena_cpu = i >= 0 && i <= 2 ? i : 1;
        else if (k == "arena_time") arena_time = i == 1 || i == 2 || i == 3 || i == 5 ? i : 0;
        else if (k == "arena_stage") arena_stage = i >= 0 && i <= 8 ? i : 0;
        else if (k == "arena_teams") arena_teams = i >= 0 && i <= 3 ? i : 0;
        else if (k == "food") food = i ? 1 : 0;
        else if (k == "run_length") run_length = i >= 1 && i <= 120 ? i : 12;
        else if (k == "run_interludes") run_interludes = i ? 1 : 0;
        else if (k == "run_lives") run_lives = i >= 1 && i <= 9 ? i : 3;
        else if (k == "run_seed_hud") show_seed = i != 0;
        else if (k == "pack_ask") pack_ask = std::clamp(i, 0, 2);
        else if (k == "run_timer") timer = i != 0;
        else if (k == "rewind") rewind = i != 0;
        else if (k == "rumble") {
            for (int q = 0; q < 4; q++)
                if (!rumble_seen[q]) rumble[q] = i != 0;
        }
        else if (k.size() == 7 && k.rfind("rumble", 0) == 0 && k[6] >= '1' && k[6] <= '4') rumble[k[6] - '1'] = i != 0, rumble_seen[k[6] - '1'] = true;
        else if (k == "shake") old_shake = i;
        else if (k.size() == 7 && k.rfind("swap_p", 0) == 0 && k[6] >= '1' && k[6] <= '4') swap_buttons[k[6] - '1'] = i != 0;
        else if (k == "hud") hud = i != 0, hud_seen = true;
        else if (k == "hud_lives" || k == "hud_money") old_hud_seen = true, old_hud_on |= i != 0;
        else if (k.rfind("param.", 0) == 0) shader_params[k.substr(6)] = float(atof(v.c_str()));
    }
    if (!hud_seen && old_hud_seen) hud = old_hud_on ? 1 : 0;
    fclose(f);
    vsync = vsync ? 1 : 0, fullscreen = fullscreen ? 1 : 0, show_fps = show_fps ? 1 : 0, integer_scale = integer_scale ? 1 : 0;
    fps = fps == 60 ? 60 : 0;
    widescreen = std::clamp(widescreen, 0, 5), smooth = std::clamp(smooth, 0, 2), volume = std::clamp(volume, 0, 100);
    for (auto& q : pre) q[0] = std::clamp(q[0], 0, 2), q[1] = std::clamp(q[1], 0, 5), q[2] = std::clamp(q[2], 0, 2), q[3] = q[3] ? 1 : 0, q[4] = q[4] ? 1 : 0, q[5] = q[5] ? 1 : 0;
    if (old_shake == 0) pre[0][5] = pre[1][5] = 0;
    if (pre_seen && !wide_per_art) {
        if (enhanced || widescreen != 0) pre[0][1] = pre[1][1] = widescreen;
        if (pre[0][1] == 0) pre[0][1] = 1;
    }
    if (!pad_by_name)
        for (bool& q : pad_place) q = true;
    if (pre_seen) use_preset(enhanced);
    else pre[1][0] = art, pre[1][1] = widescreen, pre[1][2] = smooth, pre[1][3] = fx, pre[1][4] = hud, pre[1][5] = old_shake != 0, use_preset(enhanced);
    for (auto it = shader_params.begin(); it != shader_params.end();)
        it = std::isfinite(it->second) ? std::next(it) : shader_params.erase(it);
}

void Settings::save(const std::string& path) const {
    FILE* f = safe_file::open(path);
    if (!f) return;
    fprintf(f, "language=%s\n", language.c_str());
    fprintf(f, "rom=%s\nwidescreen=%d\nsmooth=%d\nvsync=%d\nshader=%s\nfx3d=%d\nstrength=%.2f\ninteger_scale=%d\n",
            rom.c_str(), widescreen, smooth, vsync, shader.c_str(), fx, strength, integer_scale);
    fprintf(f, "low_gpu_cap=%d\ngfx_gl=%d\ntouch_size=%d\ntouch_opacity=%d\n", low_gpu_cap, gfx_gl, touch_size, touch_opacity);
    for (int p = 0; p < 2; p++) fprintf(f, "preset%d=%d,%d,%d,%d,%d,%d\n", p, pre[p][0], pre[p][1], pre[p][2], pre[p][3], pre[p][4], pre[p][5]);
    fprintf(f, "wide_per_art=1\npad_by_name=1\n");
    for (int q = 0; q < 4; q++) fprintf(f, "pad_place%d=%d\n", q + 1, pad_place[q] ? 1 : 0);
    auto binds = [&](const char* name, const int* b) {
        fprintf(f, "%s=", name);
        for (int j = 0; j < kBinds; j++) fprintf(f, j ? ",%d" : "%d", b[j]);
        fprintf(f, "\n");
    };
    binds("keys", key);
    for (int q = 0; q < 4; q++) binds(("pad_buttons" + std::to_string(q + 1)).c_str(), padb[q]);
    fprintf(f, "enhanced=%d\nfullscreen=%d\nshow_fps=%d\nvolume=%d\nart=%d\narena=%d\nhud=%d\n", enhanced, fullscreen,
            show_fps, volume, art, arena, hud);
    fprintf(f, "arena_bots=%d\narena_lives=%d\narena_enemies=%d\narena_target=%d\nfood=%d\n", arena_bots, arena_lives, arena_enemies, arena_target, food);
    fprintf(f, "arena_cpu=%d\narena_time=%d\narena_stage=%d\narena_teams=%d\n", arena_cpu, arena_time, arena_stage, arena_teams);
    fprintf(f, "run_length=%d\nrun_interludes=%d\nrun_lives=%d\nrun_timer=%d\nrun_seed_hud=%d\nrewind=%d\nfm_music=%d\n", run_length, run_interludes, run_lives, timer, show_seed, rewind, fm);
    fprintf(f, "pack_ask=%d\nfullscreen_chosen=%d\nfps=%d\n", pack_ask, fullscreen_chosen, fps);
    if (fullscreen_exclusive) fprintf(f, "fullscreen_exclusive=1\n");
    for (int q = 0; q < 4; q++) fprintf(f, "rumble%d=%d\n", q + 1, rumble[q]);
    for (int k = 0; k < 4; k++) fprintf(f, "swap_p%d=%d\n", k + 1, swap_buttons[k]);
    for (auto& [k, v] : shader_params) fprintf(f, "param.%s=%g\n", k.c_str(), v);
    safe_file::done(f, path);
}
