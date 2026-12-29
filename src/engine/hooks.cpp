#include "hooks.h"
#include "ak_syms.h"
#include "../host/msgtext.h"
#include <cstdlib>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace engine {

static bool patches_configured = false;

void configure_patches(const char* spec) {
    patches_configured = true;
    const std::string s = spec ? spec : "";
    for (int i = 0; i < kPatchCount; i++) {
        bool on = s == "all" || s == "1";
        size_t p = 0;
        while (!on && !s.empty() && p <= s.size()) {
            size_t q = s.find(',', p);
            if (q == std::string::npos) q = s.size();
            on = q - p == strlen(kPatchNames[i]) && s.compare(p, q - p, kPatchNames[i]) == 0;
            p = q + 1;
        }
        patch_on[i] = on;
    }
}

void configure_patches_from_env() {
    if (!patches_configured) {
        const char* v = getenv("AK_PATCH");
        configure_patches(v);
        patches_configured = v != nullptr;
    }
}

bool patches_chosen() { return patches_configured; }

bool set_patch(const char* name, bool on) {
    for (int i = 0; i < kPatchCount; i++)
        if (strcmp(kPatchNames[i], name) == 0) {
            patch_on[i] = on;
            return true;
        }
    return false;
}

namespace hooks {

static EntityEvent ring[256];
static uint64_t total = 0;
static bool trial = false;
static std::vector<EntityEvent> pending;

static uint64_t digest = 1469598103934665603ull;

static void keep(const EntityEvent& ev) {
    ring[total++ % 256] = ev;
    const uint64_t v[] = {ev.frame, ev.slot, ev.type, ev.x, ev.y, ev.spawned};
    for (uint64_t x : v) digest = (digest ^ x) * 1099511628211ull;
}
static void add(const EntityEvent& ev) {
    if (trial) pending.push_back(ev);
    else keep(ev);
}

void observe_spawn(Ctx& e, const PatchSite&) {
    const Z80& z = e.z;
    add({e.m.frame_count, z.iy, z.c, z.e, z.d, true});
}

void observe_clear(Ctx& e, const PatchSite&) {
    const uint16_t slot = get_hl(e.z);
    add({e.m.frame_count, slot, rd8(slot), 0, 0, false});
}

void msgtext_opening(Ctx& e, const PatchSite&) { msgtext::opening(e.m, e.m.ram[sym::v_textBoxMessageIndex & 0x1fff]); }

void msgtext_wrote(Ctx& e, const PatchSite&) { msgtext::wrote(uint16_t(e.z.d << 8 | e.z.e)); }

void interpret(Ctx& e, const PatchSite& s) {
    Z80& z = e.z;
    while (z.pc >= s.addr && z.pc < s.end) z80_step(z);
}

static uint64_t coins_frame = ~0ull;

void coins_asked(Ctx& e, const PatchSite&) { coins_frame = e.m.frame_count; }

void coins_engine(Ctx& e, const PatchSite&) {
    if (coins_frame == ~0ull) return;
    const uint64_t at = coins_frame;
    coins_frame = ~0ull;
    if (e.m.frame_count - at > 1) return;
    uint8_t& req = e.m.ram[sym::v_soundControl & 0x1fff];
    const uint8_t prio = e.m.ram[sym::v_soundEffectPriority & 0x1fff];
    if (prio <= 0x60 && (req == 0x8a || req == 0x8b || req == 0x8c || req == 0x91 || req == 0xa3 || req == 0xb1)) req = 0x8e;
}

constexpr int kShaftTop = 48;

void shaftcam_line(Ctx& e, const PatchSite&) {
    const uint8_t* ram = e.m.ram;
    if (ram[sym::v_level & 0x1fff] != 1) return;
    const uint16_t ys = uint16_t(ram[sym::v_alex_ySpeed & 0x1fff] | ram[(sym::v_alex_ySpeed + 1) & 0x1fff] << 8);
    if (ys == 0 || (ys & 0x8000)) return;
    if (e.z.a > kShaftTop - 16 && e.z.a < 0x50) e.z.a = 0x50;
}

void shaftcam(Ctx& e, const PatchSite&) {
    uint8_t* ram = e.m.ram;
    if (ram[sym::v_level & 0x1fff] != 1) return;
    const uint16_t sp = uint16_t(ram[sym::v_verticalScrollSpeed & 0x1fff] | ram[(sym::v_verticalScrollSpeed + 1) & 0x1fff] << 8);
    if (sp == 0 || (sp & 0x8000)) return;
    constexpr int kTop = kShaftTop;
    const int y = ram[sym::v_alex_yPos_high & 0x1fff];
    if (y <= kTop) return;
    const uint16_t more = uint16_t(std::min(0x100, (y - kTop) * 0x100));
    const uint16_t v = uint16_t(std::min(0x400, sp + more));
    ram[sym::v_verticalScrollSpeed & 0x1fff] = uint8_t(v), ram[(sym::v_verticalScrollSpeed + 1) & 0x1fff] = uint8_t(v >> 8);
}

void flamescroll(Ctx& e, const PatchSite&) {
    const uint8_t* ram = e.m.ram;
    const uint16_t sp = uint16_t(ram[sym::v_horizontalScrollSpeed & 0x1fff] | ram[(sym::v_horizontalScrollSpeed + 1) & 0x1fff] << 8);
    if (sp == 0 || (sp & 0x8000)) return;
    uint8_t& page = e.m.ram[uint16_t(e.z.ix + 26) & 0x1fff];
    if (e.z.f & 1) page--;
    e.z.f |= 1;
}

void flamebehind(Ctx& e, const PatchSite&) {
    if (!(e.m.ram[sym::v_scrollFlags & 0x1fff] & 4)) return;
    if (e.z.a == 0xff) e.z.f |= 0x40;
    else e.z.f &= uint8_t(~0x40);
}

void flamerooms(Ctx& e, const PatchSite&) {
    uint8_t* ram = e.m.ram;
    const int sp = int16_t(ram[sym::v_verticalScrollSpeed & 0x1fff] | ram[(sym::v_verticalScrollSpeed + 1) & 0x1fff] << 8);
    if (!sp) return;
    auto f = [&](int o) -> uint8_t& { return ram[uint16_t(e.z.ix + o) & 0x1fff]; };
    int y = (f(0x1e) << 8 | f(0x18)) - sp;
    if (y < 0) y += 0xc000, f(0x19)--;
    else if (y >= 0xc000) y -= 0xc000, f(0x19)++;
    f(0x1e) = uint8_t(y >> 8), f(0x18) = uint8_t(y);
}

int boat_dive_width = 0;
int boat_dive_below = 16;

void boatdive(Ctx& e, const PatchSite&) {
    if (boat_dive_width <= 0) return;
    const int h = e.m.ram[sym::v_horizontalScreenNumber & 0x1fff];
    e.z.a = uint8_t(std::min(h, boat_dive_width));
}

void boatdive_list(Ctx& e, const PatchSite&) {
    if (boat_dive_width <= 0 || boat_dive_below <= 16) return;
    e.z.a = uint8_t(e.z.a + (boat_dive_below - 16));
}

void footrespawn(Ctx& e, const PatchSite&) {
    if (e.z.a == 13 && e.m.rom[size_t(sym::rom_levelSpawnStates) + 12] == 0) e.z.a = 0;
}

void watersong(Ctx& e, const PatchSite&) {
    const int level = e.m.ram[sym::v_level & 0x1fff];
    if (level < 1 || level > 17 || e.m.rom[size_t(sym::rom_levelSpawnStates) - 1 + size_t(level)] != 0) return;
    if (e.m.rom[size_t(sym::rom_levelSongs) - 1 + size_t(level)] == 0x88) e.z.a = 0x88;
}

void ringswitch(Ctx& e, const PatchSite&) {
    auto ram = [&](int a) -> uint8_t& { return e.m.ram[a & 0x1fff]; };
    if (!(ram(sym::v_alex + 0x1c) & 0x08)) return;
    const int ring = sym::v_entities + 0x20;
    if (ram(ring + 0x09) | ram(ring + 0x0a)) return;
    const int x = ram(ring + 0x0c), y = ram(ring + 0x0e);
    for (int s = 2; s < 0x1e; s++) {
        const int at = sym::v_entities + s * 0x20;
        if (ram(at) != 0x4b || ram(at + 3) != 0 || !(ram(at + 1) & 1) || ram(at + 0x18)) continue;
        const size_t box = size_t(sym::rom__DATA_91D0_) + ram(at + 0x13);
        const int bx = ram(at + 0x0c) + e.m.rom[box], by = ram(at + 0x0e) + e.m.rom[box + 2];
        if (x + 12 < bx || x - 4 > bx + e.m.rom[box + 1] || y + 8 < by || y > by + e.m.rom[box + 3]) continue;
        ram(at + 0x18) = 1;
        return;
    }
}

int spawn_window = 64;

namespace {

constexpr int kFirst = 7, kSlots = 10;
constexpr uint16_t kOvershoot = 0x500;
constexpr uint8_t kScrollDown = 1, kScrollUp = 2, kScrollLeft = 4, kScrollRight = 8, kScrollVertical = 0x80;

SpawnStats st, st_trial;
int last_defer_screen = -1;
bool debug = false;

uint16_t slot(int i) { return uint16_t(sym::v_entities_7 + i * 0x20); }

struct Entry {
    uint8_t type, y, x, data;
};

int screen_entries(uint8_t screen, Entry* out, uint16_t* tail = nullptr, bool* special = nullptr) {
    const uint16_t table = rd16(sym::v_entityDescriptorsPointer);
    uint16_t p = rd16(uint16_t(table + uint8_t(screen * 2)));
    bool sp = false;
    for (int guard = 0;; guard++) {
        const uint8_t c = rd8(p);
        if (!(c & 0x80)) break;
        if (guard >= 8) return -1;
        sp = true;
        if (c & 0x01) p = uint16_t(p + 5);
        else if (c & 0x02) return -1;
        else if (c & 0x04) p = uint16_t(p + 5);
        else p = uint16_t(p + 2 + rd8(uint16_t(p + 1)));
    }
    if (tail) *tail = p;
    if (special) *special = sp;
    const uint8_t n = rd8(p);
    const int k = n < 16 ? n : 16;
    for (int i = 0; i < k; i++) {
        const uint16_t q = uint16_t(p + 1 + 4 * i);
        out[i] = {rd8(q), rd8(uint16_t(q + 1)), rd8(uint16_t(q + 2)), rd8(uint16_t(q + 3))};
    }
    return k;
}

uint8_t g_page = 0xff;

uint16_t place_now(const Entry& en) {
    const uint8_t hi = uint8_t(en.x + rd8(sym::v_levelData_C0B0) - rd8(sym::v_newEntityHorizontalOffset));
    return uint16_t(hi << 8 | rd8(sym::v_horizontalScroll));
}

bool is_loaded(int i, const Entry& en) {
    const uint16_t a = slot(i);
    const uint16_t x = place_now(en);
    return rd8(a) == en.type && rd8(uint16_t(a + 14)) == en.y && rd8(uint16_t(a + 3)) == en.data &&
           rd8(uint16_t(a + 12)) == (x >> 8) && rd8(uint16_t(a + 11)) == (x & 0xff) && rd8(uint16_t(a + 9)) == g_page &&
           rd8(uint16_t(a + 10)) == 0;
}

int find_loaded(const Entry* en, int n, int* where) {
    bool used[kSlots] = {};
    int found = 0;
    for (int k = 0; k < n; k++) {
        where[k] = -1;
        for (int i = 0; i < kSlots; i++)
            if (!used[i] && is_loaded(i, en[k])) {
                used[i] = true;
                where[k] = i;
                found++;
                break;
            }
    }
    return found;
}

int free_slots() {
    int n = 0;
    for (int i = 0; i < kSlots; i++) n += rd8(slot(i)) == 0;
    return n;
}

bool loader_is_normal() { return rd16(sym::v_entityLoaderPointer) == uint16_t(sym::rom_loadEntitiesNormal_LABEL_6F48_); }

void say(const Ctx& e, const char* what, int screen, int a = 0, int b = 0) {
    if (debug)
        fprintf(stderr, "spawn: frame %llu screen %d %s %d %d (scroll %02x.%02x, C0B7 %02x, acc %04x)\n",
                (unsigned long long)e.m.frame_count, screen, what, a, b, rd8(sym::v_levelData_C0B0),
                rd8(sym::v_horizontalScroll), rd8(sym::v_levelData_C0B7_), rd16(sym::v_horizontalScrollAccumulator));
}

void dump(const Entry* en, int n) {
    if (!debug) return;
    for (int k = 0; k < n; k++)
        fprintf(stderr, "  entry %02x y %02x x %02x data %02x: now %04x\n", en[k].type, en[k].y, en[k].x, en[k].data,
                place_now(en[k]));
    for (int i = 0; i < kSlots; i++) {
        fprintf(stderr, "  slot %d:", i + kFirst);
        for (int b = 0; b < 32; b++) fprintf(stderr, " %02x", rd8(uint16_t(slot(i) + b)));
        fputc('\n', stderr);
    }
}

void defer(const Ctx& e, uint64_t& counter, int screen, const char* why, int a = 0, int b = 0) {
    if (last_defer_screen == screen) return;
    last_defer_screen = screen;
    counter++;
    say(e, why, screen, a, b);
}

struct Record {
    bool valid = false;
    int screen = -1, n = 0;
    uint64_t frame = 0;
    uint8_t level = 0;
    uint8_t page = 0xff;
    int slot[16];
    uint8_t type[16];
    uint8_t before[16][32];
};
Record rec;

enum class Pending { none, early, boundary } spawn_pending = Pending::none;
uint8_t saved_screen = 0;
int pend_screen = -1, pend_n = 0;
uint8_t snap[kSlots][32];
bool want[16];
int home[16];
uint8_t held_bytes[16][32];
int would = 0;
uint8_t pend_page = 0xff;
uint16_t tail_ptr = 0;
bool tail_pending = false;

void read_slot(int i, uint8_t* b) {
    for (int k = 0; k < 32; k++) b[k] = rd8(uint16_t(slot(i) + k));
}
void write_slot(int i, const uint8_t* b) {
    for (int k = 0; k < 32; k++) wr8(uint16_t(slot(i) + k), b[k]);
}

bool acts_off_screen(uint8_t type) {
    static const bool old = getenv("AK_SPAWN_SCENE_OLD") != nullptr;
    if (old) return false;
    switch (type) {
    case 0x0d: case 0x0e: case 0x0f:
    case 0x10: case 0x14: case 0x15: case 0x16: case 0x17: case 0x19:
    case 0x1c: case 0x1d: case 0x1e: case 0x1f:
    case 0x43: case 0x45: case 0x46: case 0x47: case 0x48: case 0x49: case 0x4b: case 0x4c:
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x61: case 0x63:
        return true;
    default:
        return false;
    }
}

bool record_for(const Ctx& e, int screen, int n) {
    return rec.valid && rec.screen == screen && rec.n == n && e.m.frame_count >= rec.frame &&
           rd8(sym::v_level) == rec.level && rec.page == g_page;
}

int already(const Ctx& e, int screen, const Entry* en, int n, int* where) {
    bool used[kSlots] = {};
    int found = 0;
    const bool r = record_for(e, screen, n);
    for (int k = 0; k < n; k++) {
        where[k] = -1;
        const uint16_t a = rec.slot[k] >= 0 ? slot(rec.slot[k]) : 0;
        if (r && a && (rd8(a) & 0x7f) && (rd8(a) == rec.type[k] || rd8(uint16_t(a + 9)) != 0)) {
            where[k] = rec.slot[k];
            used[rec.slot[k]] = true;
            found++;
        }
    }
    for (int k = 0; k < n; k++) {
        if (where[k] >= 0) continue;
        for (int i = 0; i < kSlots; i++)
            if (!used[i] && is_loaded(i, en[k])) {
                used[i] = true;
                where[k] = i;
                found++;
                break;
            }
    }
    static const bool flame_old = getenv("AK_SPAWN_FLAME_OLD") != nullptr;
    for (int k = 0; k < n && !flame_old; k++) {
        if (where[k] >= 0 || en[k].type != 0x3d) continue;
        const int px = place_now(en[k]);
        for (int i = 0; i < kSlots; i++) {
            const uint16_t a = slot(i);
            if (used[i] || rd8(a) != 0x3d || !(rd8(uint16_t(a + 1)) & 1)) continue;
            const int mid = rd8(uint16_t(a + 31)) << 8 | rd8(uint16_t(a + 3));
            if (rd8(uint16_t(a + 30)) != en[k].y || rd8(uint16_t(a + 26)) != g_page || rd8(uint16_t(a + 25)) != 0 ||
                std::abs(int16_t(uint16_t(mid - px))) > 0x200)
                continue;
            used[i] = true;
            where[k] = i;
            found++;
            break;
        }
    }
    return found;
}

bool flame_hold() {
    static const bool on = getenv("AK_SPAWN_FLAME_HOLD_OLD") == nullptr;
    return on;
}
bool let_go[kSlots];
int16_t let_go_speed[kSlots];
void hold_flame(uint16_t a) {
    if (rd8(a) != 0x3d || !(rd8(uint16_t(a + 1)) & 1)) return;
    wr8(uint16_t(a + 27), 0xfe);
    wr8(uint16_t(a + 28), 0x01);
}

}

void spawn_reset() {
    rec.valid = false;
    spawn_pending = Pending::none;
    tail_pending = false;
    pend_screen = -1, pend_n = 0;
    for (bool& l : let_go) l = false;
}

void spawn_before(Ctx& e, const PatchSite&) {
    static bool w_read = false;
    if (!w_read) {
        w_read = true;
        if (const char* v = getenv("AK_SPAWN_W")) spawn_window = atoi(v);
        const char* v = getenv("AK_SPAWN_DEBUG");
        debug = v && *v && *v != '0';
    }
    spawn_pending = Pending::none;
    tail_pending = false;
    for (int i = 0; i < kSlots; i++) {
        if (!let_go[i]) continue;
        let_go[i] = false;
        const uint16_t a = slot(i);
        if (rd8(a) != 0x3d) continue;
        const int mid = (rd8(uint16_t(a + 31)) << 8 | rd8(uint16_t(a + 3))) + let_go_speed[i] -
                        int16_t(rd16(sym::v_horizontalScrollSpeed));
        wr8(uint16_t(a + 31), uint8_t(mid >> 8)), wr8(uint16_t(a + 3), uint8_t(mid));
    }
    if (!loader_is_normal()) {
        rec.valid = false;
        return;
    }
    const uint8_t flags = rd8(sym::v_scrollFlags);
    const bool down_to_screen = rd8(sym::v_isScrollingDownToNextScreen) != 0;
    const uint8_t cur = rd8(sym::v_currentScreenNumber);
    Entry en[16];
    int where[16];

    if (cur & 0x80) {
        const int screen = cur & 0x7f;
        const bool vertical = down_to_screen || (flags & (kScrollDown | kScrollUp));
        g_page = (flags & kScrollLeft) ? 0x01 : 0xff;
        const int n = screen_entries(uint8_t(screen), en);
        if (n <= 0) {
            rec.valid = false;
            return;
        }
        const bool r = !vertical && record_for(e, screen, n);
        const int found = vertical ? 0 : already(e, screen, en, n, where);
        if (!found) {
            rec.valid = false;
            if (vertical) return;
        }
        int tmpl = -1;
        for (int i = 0; i < kSlots && tmpl < 0; i++)
            if (rd8(slot(i)) == 0) tmpl = i;
        uint8_t free_bytes[32];
        if (tmpl >= 0) read_slot(tmpl, free_bytes);
        for (int k = 0; k < n; k++) {
            home[k] = where[k];
            if (where[k] < 0) continue;
            read_slot(where[k], held_bytes[k]);
            if (r && rec.slot[k] == where[k]) write_slot(where[k], rec.before[k]);
            else if (tmpl >= 0) write_slot(where[k], free_bytes);
            else wr8(slot(where[k]), 0);
        }
        rec.valid = false;
        st.boundaries++;
        if (found) say(e, "boundary: early ones held aside, the game loads", screen, found, n);
        spawn_pending = Pending::boundary;
        pend_screen = screen;
        pend_n = n;
        pend_page = g_page;
        would = std::min(n, free_slots());
        return;
    }

    if (rec.valid && (rec.screen != (rec.page == 0xff ? cur + 1 : cur - 1) || rd8(sym::v_level) != rec.level))
        rec.valid = false;
    if (flame_hold() && cur + 1 < 0x80) {
        g_page = 0xff;
        const int hn = screen_entries(uint8_t(cur + 1), en);
        if (hn > 0 && already(e, cur + 1, en, hn, where))
            for (int k = 0; k < hn; k++)
                if (en[k].type == 0x3d && where[k] >= 0) hold_flame(slot(where[k]));
    }
    if (spawn_window <= 0) return;
    if (down_to_screen || (flags & (kScrollDown | kScrollUp | kScrollVertical))) return;
    const bool right = (flags & kScrollRight) && !(flags & kScrollLeft);
    const bool left = (flags & kScrollLeft) && !(flags & kScrollRight);
    if (!right && !left) return;
    g_page = right ? 0xff : 0x01;
    const int screen = right ? cur + 1 : cur - 1;
    if (screen < 0 || screen >= 0x80) return;
    const uint32_t acc = rd16(sym::v_horizontalScrollAccumulator) & 0x7ff;
    int events;
    uint32_t d;
    if (right) {
        events = (((0x40 - rd8(sym::v_levelData_C0B7_)) & 0x3f) >> 1) + 1;
        d = acc + 1 + 0x800u * uint32_t(events - 1);
    } else {
        events = (rd16(sym::v_levelData_C0B4_) & 0xfff) / 0x80 + 1;
        d = 0x800 - acc + 0x800u * uint32_t(events - 1);
    }
    if (d > uint32_t(spawn_window) * 256) return;
    if (right) {
        int h = rd8(sym::v_horizontalScreenNumber);
        uint32_t c = rd16(sym::v_levelData_C0B4_);
        const int width = rd8(sym::v_levelWidth);
        for (int i = 0; i < events; i++) {
            c += 0x80;
            if (c >= 0x1000) {
                c = 0;
                if (++h >= width) return;
            }
        }
    } else if (rd8(sym::v_horizontalScreenNumber) == 0) {
        return;
    }
    uint16_t tail = 0;
    bool special = false;
    const int n = screen_entries(uint8_t(screen), en, &tail, &special);
    if (n < 0) return defer(e, st.defer_special, screen, "the octopus's arms: left to the game");
    if (n == 0) return;
    already(e, screen, en, n, where);
    int count = 0;
    for (int k = 0; k < n; k++) {
        const uint32_t x = place_now(en[k]);
        want[k] = where[k] < 0 && (right ? x >= d + kOvershoot : x + d + kOvershoot <= 0xffff) && !acts_off_screen(en[k].type);
        count += want[k];
    }
    if (!count) return;
    if (free_slots() < n) return defer(e, st.defer_slots, screen, "not enough free slots", free_slots(), n);
    for (int i = 0; i < kSlots; i++) read_slot(i, snap[i]);
    if (!record_for(e, screen, n)) {
        rec.valid = true;
        rec.screen = screen;
        rec.n = n;
        rec.frame = e.m.frame_count;
        rec.level = rd8(sym::v_level);
        rec.page = g_page;
        for (int k = 0; k < n; k++) rec.slot[k] = -1;
    }
    for (int k = 0; k < n; k++)
        if (where[k] >= 0 && rec.slot[k] < 0) {
            rec.slot[k] = where[k];
            rec.type[k] = rd8(slot(where[k]));
            read_slot(where[k], rec.before[k]);
            rec.before[k][0] = 0;
        }
    saved_screen = cur;
    wr8(sym::v_currentScreenNumber, uint8_t(screen | 0x80));
    if (special) {
        tail_ptr = tail;
        tail_pending = true;
        st.early_tails++;
    }
    spawn_pending = Pending::early;
    pend_screen = screen;
    pend_n = n;
    pend_page = g_page;
    st.early_runs++;
    say(e, special ? "early load (the plain group after special ones)" : "early load", screen, count, int(d >> 8));
}

void spawn_tail(Ctx& e, const PatchSite&) {
    if (!tail_pending) return;
    tail_pending = false;
    set_hl(e.z, tail_ptr);
}

void spawn_after(Ctx& e, const PatchSite&) {
    const Pending p = spawn_pending;
    spawn_pending = Pending::none;
    tail_pending = false;
    if (p == Pending::none) return;
    g_page = pend_page;
    Entry en[16];
    const int n = screen_entries(uint8_t(pend_screen), en);
    if (p == Pending::early) {
        wr8(sym::v_currentScreenNumber, saved_screen);
        if (n != pend_n) return;
        bool used[kSlots] = {};
        for (int i = 0; i < kSlots; i++) used[i] = snap[i][0] != 0;
        for (int k = 0; k < n; k++) {
            int j = -1;
            for (int i = 0; i < kSlots && j < 0; i++)
                if (!used[i] && is_loaded(i, en[k])) j = i;
            if (j < 0) continue;
            used[j] = true;
            if (want[k]) {
                rec.slot[k] = j;
                rec.type[k] = en[k].type;
                memcpy(rec.before[k], snap[j], 32);
                st.early_entities++;
            } else {
                write_slot(j, snap[j]);
                st.taken_back++;
            }
        }
        if (debug) dump(en, n);
        return;
    }
    if (n != pend_n) return;
    bool claimed[kSlots] = {};
    int got = 0;
    for (int k = 0; k < n; k++) {
        if (home[k] < 0) continue;
        int j = -1;
        for (int i = 0; i < kSlots && j < 0; i++)
            if (!claimed[i] && is_loaded(i, en[k])) j = i;
        if (j < 0) {
            st.dropped++;
            say(e, "boundary: no slot for the fresh copy: the early one dropped", pend_screen, k);
            continue;
        }
        if (j != home[k]) {
            uint8_t a[32], b[32];
            read_slot(j, a);
            read_slot(home[k], b);
            write_slot(j, b);
            write_slot(home[k], a);
        }
        claimed[home[k]] = true;
        uint8_t fresh_bytes[32];
        read_slot(home[k], fresh_bytes);
        bool exact = true;
        for (int f : {0, 3, 9, 10, 11, 12, 14}) exact = exact && fresh_bytes[f] == held_bytes[k][f];
        st.held_exact += exact;
        write_slot(home[k], held_bytes[k]);
        if (flame_hold() && en[k].type == 0x3d && (held_bytes[k][1] & 1)) {
            const uint16_t a = slot(home[k]);
            let_go[home[k]] = true, let_go_speed[home[k]] = int16_t(rd16(sym::v_horizontalScrollSpeed));
            const int mid = (fresh_bytes[12] << 8 | fresh_bytes[3]) - let_go_speed[home[k]];
            wr8(uint16_t(a + 31), uint8_t(mid >> 8)), wr8(uint16_t(a + 3), uint8_t(mid));
            wr8(uint16_t(a + 4), fresh_bytes[4]), wr8(uint16_t(a + 5), 0x10);
            hold_flame(a);
        }
        st.held++;
        got++;
    }
    int fresh_found = 0;
    for (int k = 0; k < n; k++) {
        if (home[k] >= 0) continue;
        for (int i = 0; i < kSlots; i++)
            if (!claimed[i] && is_loaded(i, en[k])) {
                claimed[i] = true;
                fresh_found++;
                break;
            }
    }
    st.fresh += uint64_t(fresh_found);
    say(e, "boundary: early ones kept, placed by the load", pend_screen, got, fresh_found);
    got += fresh_found;
    for (int i = 0; i < kSlots; i++) {
        const uint16_t a = slot(i);
        if (!rd8(a)) continue;
        for (int j = i + 1; j < kSlots; j++) {
            const uint16_t b = slot(j);
            bool same = true;
            for (int f : {0, 3, 9, 10, 11, 12, 14}) same = same && rd8(uint16_t(a + f)) == rd8(uint16_t(b + f));
            if (same) {
                st.doubles++;
                say(e, "DOUBLE", pend_screen, i + kFirst, j + kFirst);
            }
        }
    }
    for (int k = 0; k < n; k++) {
        bool first = true;
        for (int j = 0; j < k; j++) first = first && en[j].type != en[k].type;
        if (!first) continue;
        int want_n = 0, have = 0;
        for (int j = 0; j < n; j++) want_n += en[j].type == en[k].type;
        for (int i = 0; i < kSlots; i++) have += rd8(slot(i)) == en[k].type && rd8(uint16_t(slot(i) + 9)) == g_page;
        if (have > want_n) {
            st.doubles += uint64_t(have - want_n);
            say(e, "DOUBLE (more of a type off to the right than the screen has)", pend_screen, en[k].type, have);
        }
    }
    if (got < would) {
        st.missing += uint64_t(would - got);
        say(e, "MISSING", pend_screen, got, would);
        dump(en, n);
    }
}

const SpawnStats& spawn_stats() { return st; }

bool spawn_busy() {
    if (!rec.valid) return false;
    for (int k = 0; k < rec.n; k++)
        if (rec.slot[k] >= 0) return true;
    return false;
}

void spawn_print_stats(FILE* f) {
    auto u = [](uint64_t v) { return (unsigned long long)v; };
    fprintf(f,
            "spawn: window %d px; early: %llu loader runs (%llu after special descriptors), %llu enemies placed early, "
            "%llu put back; waited for slots %llu, octopus screens %llu; boundaries %llu: %llu enemies there early kept (%llu exactly where the load put "
            "them), %llu placed by the load itself, %llu dropped; doubles %llu, missing %llu\n",
            spawn_window, u(st.early_runs), u(st.early_tails), u(st.early_entities), u(st.taken_back), u(st.defer_slots),
            u(st.defer_special), u(st.boundaries), u(st.held), u(st.held_exact), u(st.fresh), u(st.dropped),
            u(st.doubles), u(st.missing));
}

int entity_events(const EntityEvent** first, int* count) {
    const int n = total < 256 ? int(total) : 256;
    *first = ring;
    *count = n;
    return int(total % 256);
}

uint64_t entity_event_total() { return total; }
uint64_t entity_event_digest() { return digest; }

}

void hooks_trial_begin() {
    hooks::trial = true;
    hooks::st_trial = hooks::st;
    hooks::pending.clear();
}

void hooks_trial_end(bool stood) {
    hooks::trial = false;
    if (!stood) hooks::st = hooks::st_trial;
    if (stood)
        for (const hooks::EntityEvent& ev : hooks::pending) hooks::keep(ev);
    hooks::pending.clear();
}
}
