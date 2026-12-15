#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <sstream>
#include <string>
#include <vector>
#include "../host/game.h"
#include "../host/png.h"
#include "ak_syms.h"

namespace {

uint8_t ram(const game::Game& g, uint16_t a) { return g.m.ram[a & 0x1fff]; }

std::chrono::steady_clock::time_point g_deadline{};
bool g_boat_ride = false;
std::chrono::steady_clock::time_point g_boat_ride_until{};
bool past_deadline() {
    return g_deadline != std::chrono::steady_clock::time_point{} && std::chrono::steady_clock::now() > g_deadline;
}

bool dying(const game::Game& g) {
    return ram(g, sym::v_alex + 26) == 0x0f || (ram(g, sym::v_gameState) & 0x0f) == 6;
}

bool ending(const game::Game& g) {
    return ram(g, sym::v_level) == 17 && ram(g, 0xd800) && (ram(g, sym::v_gameState) & 0x0f) == 8;
}

bool ghost(const game::Game& g) {
    for (int i = 1; i <= 30; i++)
        if (ram(g, uint16_t(sym::v_alex + 0x20 * i)) == 0x4f) return true;
    return false;
}

struct Burst {
    std::vector<uint8_t> pads;
};

Burst janken_burst(std::mt19937& rng, int ax, int jx) {
    Burst b;
    std::uniform_int_distribution<int> off(4, 14), t(18, 26), slack(0, 6);
    const int tx = jx - off(rng), dx = tx - ax;
    const int n = std::abs(dx) / 2 + slack(rng);
    for (int k = 0; k < n; k++) b.pads.push_back(dx > 0 ? sms::kRight : sms::kLeft);
    for (int k = 0; k < 20; k++) b.pads.push_back(0);
    const int tp = t(rng);
    for (int k = 0; k < 16; k++) b.pads.push_back(sms::kB1);
    for (int k = 16; k < tp; k++) b.pads.push_back(0);
    for (int k = 0; k < 3; k++) b.pads.push_back(sms::kB2);
    for (int k = 0; k < 30; k++) b.pads.push_back(0);
    return b;
}

Burst make_burst(std::mt19937& rng, bool wander, bool copter = false) {
    Burst b;
    std::uniform_int_distribution<int> len(50, 110), seg(8, 36), jump(3, 26), pct(0, 99);
    const int total = len(rng);
    if (copter) {
        while (int(b.pads.size()) < total) {
            const int n = 6 + pct(rng) % 30, d = pct(rng);
            const uint8_t dir = d < 70 ? sms::kLeft : d < 88 ? 0 : sms::kRight;
            const int every = pct(rng) < 25 ? 0 : 2 + pct(rng) % 12;
            const int fire = pct(rng) < 35 ? 6 + pct(rng) % 10 : 0;
            for (int k = 0; k < n; k++)
                b.pads.push_back(uint8_t(dir | (every && k % every == 0 ? sms::kB1 : 0) | (fire && k % fire < 2 ? sms::kB2 : 0)));
        }
        return b;
    }
    if (pct(rng) < 10) {
        const uint8_t v = pct(rng) < 70 ? sms::kUp : sms::kDown;
        const uint8_t side = pct(rng) < 50 ? sms::kRight : sms::kLeft;
        const int step = pct(rng) % 30;
        for (int k = 0; k < total; k++) b.pads.push_back(uint8_t(k < step ? side : v));
        return b;
    }
    if (pct(rng) < 10) {
        const uint8_t dir = pct(rng) < 75 ? sms::kRight : sms::kLeft;
        const int every = 6 + pct(rng) % 10;
        for (int k = 0; k < total; k++) b.pads.push_back(uint8_t(k % every < 3 ? sms::kUp : dir));
        return b;
    }
    if (pct(rng) < 33) {
        const uint8_t dir = pct(rng) < (wander ? 50 : 80) ? sms::kRight : pct(rng) < 50 ? sms::kLeft : 0;
        const int every = 8 + pct(rng) % 8;
        const int hop = pct(rng) < 40 ? 20 + pct(rng) % 40 : 1000;
        for (int k = 0; k < total; k++) {
            uint8_t p = dir;
            if (k % every < 2) p |= sms::kB2;
            if (k % hop < 12 && k >= hop) p |= sms::kB1;
            b.pads.push_back(p);
        }
        return b;
    }
    while (int(b.pads.size()) < total) {
        const int n = seg(rng);
        uint8_t dir = 0;
        const int d = pct(rng);
        if (d < (wander ? 35 : 60)) dir = sms::kRight;
        else if (d < (wander ? 55 : 70)) dir = sms::kLeft;
        else if (d < (wander ? 70 : 80)) dir = sms::kDown;
        else if (d < (wander ? 82 : 88)) dir = sms::kUp;
        const int j = pct(rng) < 55 ? jump(rng) : 0;
        const bool punch = pct(rng) < 35;
        for (int k = 0; k < n; k++) {
            uint8_t p = dir;
            if (k < j) p |= sms::kB1;
            if (punch && (k % 12) < 3) p |= sms::kB2;
            b.pads.push_back(p);
        }
    }
    return b;
}

struct Score {
    long long progress = 0;
    int stage = 0;
    bool lost = false;
    int ax = 0, ay = 0;
    int fresh = 0;
    bool shop = false;
    bool ride = false;
    int novel = 0;
    uint8_t lp = 0;
    int fl = 0, off = 0;
    int rh = 0, rv = 0;
    int wp = 0;
    int dist = 0;
    int px = 0, py = 0;
    bool air = false;
    int jk = -1;
    int broken = 0;
    int tb = 0, tbs = 0;
    int mf = 0;
    int far = 0;
    int hits = 0;
    long long head() const { return progress + far + hits * 400LL; }
    long long value() const;
};
bool g_explore = false;
long long Score::value() const {
    if (lost) return -1000000000LL;
    if (g_explore) return stage * 20000LL + progress / 4 + fresh * 24LL + novel * 4000LL;
    return stage * 100000000LL + head() + fresh * 24LL + (shop ? 3000 : 0) + (ride ? 6000 : 0) + mf / 4;
}

int wrap8(int d) { return ((d + 128) & 255) - 128; }

int wrap224(int d) { return d > 112 ? d - 224 : d < -112 ? d + 224 : d; }

bool g_money = false;
bool g_invincible = false;
void before_frame(game::Game& g) {
    if (g_money)
        for (int i = 0; i < 3; i++) g.m.ram[(sym::v_money + i) & 0x1fff] = 0x99;
    if (g_invincible && (g.m.ram[sym::v_gameState & 0x1fff] & 0x0f) >= 3) {
        if (g.m.ram[sym::v_alexActionState & 0x1fff] == 0) g.m.ram[sym::v_alexActionState & 0x1fff] = 2;
        g.m.ram[sym::v_invincibilityTimer & 0x1fff] = 0xff;
        g.m.ram[(sym::v_invincibilityTimer + 1) & 0x1fff] = 0x7f;
        g.m.ram[sym::v_lives & 0x1fff] = 3;
    }
}

std::unordered_set<uint64_t> g_novel;
uint64_t state_key(const game::Game& g) {
    return (1ULL << 60) | (uint64_t(ram(g, sym::v_level)) << 16) | (uint64_t(ram(g, sym::v_gameState) & 0x0f) << 8) |
           ram(g, sym::v_alex + 26);
}
uint64_t area_key(const game::Game& g) {
    return (2ULL << 60) | (uint64_t(ram(g, sym::v_level)) << 40) | (uint64_t(ram(g, sym::v_levelBankNumber)) << 32) |
           (uint64_t(ram(g, sym::v_levelLayoutPointer)) << 24) | (uint64_t(ram(g, sym::v_levelLayoutPointer + 1)) << 16) |
           (uint64_t(ram(g, sym::v_SecondLevelLayoutPointer)) << 8) | ram(g, sym::v_SecondLevelLayoutPointer + 1);
}
std::vector<std::pair<size_t, uint64_t>> g_found;

std::unordered_set<uint64_t> g_seen;
uint64_t cell(const game::Game& g, const Score& s) {
    const int x = s.ax + ram(g, sym::v_alex + 12), y = s.ay + ram(g, sym::v_alex + 14);
    return (uint64_t(ram(g, sym::v_level)) << 40) | (uint64_t(uint32_t(x >> 4) & 0xfffff) << 20) | (uint32_t(y >> 4) & 0xfffff);
}

bool g_map_route = false;
Score play(game::Game& g, const std::vector<uint8_t>& pads, Score base, std::vector<uint8_t>* log, bool settle = true) {
    Score s = base;
    s.fresh = 0;
    s.novel = 0;
    const int lives0 = ram(g, sym::v_lives);
    int h = g.m.vdp.reg[8], v = g.m.vdp.reg[9];
    int level = ram(g, sym::v_level);
    std::unordered_set<uint64_t> mine;
    uint8_t last_pad = s.lp;
    const bool ghost0 = ghost(g);
    int boat_hs = ram(g, sym::v_horizontalScreenNumber), boat_w = ram(g, sym::v_levelWidth);
    std::vector<uint8_t> ps = pads;
    for (size_t pi = 0; pi < ps.size(); pi++) {
        uint8_t p = ps[pi];
        auto choosing = [&] {
            const int a = ram(g, sym::v_alex + 26);
            return (a == 0x15 || a == 0x17) && (ram(g, sym::v_gameState) & 0x0f) == 9;
        };
        if (!choosing()) s.jk = -1;
        else if (s.jk < 0) {
            std::vector<uint8_t> snap;
            g.snapshot(snap);
            for (int k = 0; k < 900 && choosing(); k++) {
                g.m.pad[0] = 0;
                g.m.pad[1] = 0;
                before_frame(g);
                g.frame(g.m.pad[0], g.m.pad[1], g.m.pause);
                g.m.audio.clear();
            }
            s.jk = ram(g, 0xc3b7) % 3;
            g.restore(snap);
        }
        if (choosing()) {
            const int me = ram(g, 0xc317) % 3, them = s.jk, want = (them + 2) % 3;
            p = 0;
            if (me != want && !(last_pad & (sms::kUp | sms::kDown))) p = (me + 1) % 3 == want ? sms::kDown : sms::kUp;
        }
        last_pad = p;
        s.lp = p;
        g.m.pad[0] = p & 0x3f;
        g.m.pad[1] = 0;
        g.m.pause = (p & 0x80) != 0;
        before_frame(g);
        g.frame(g.m.pad[0], g.m.pad[1], g.m.pause);
        g.m.audio.clear();
        if (log) log->push_back(p);
        if (pi + 1 == ps.size() && !g_map_route && (ram(g, sym::v_scrollFlags) & 0x0f) && ram(g, sym::v_alex + 26) == 0x10 &&
            ps.size() < pads.size() + 240)
            ps.push_back(p);
        const int h2 = g.m.vdp.reg[8], v2 = g.m.vdp.reg[9];
        const int dx = -wrap8(h2 - h), dy = wrap224(v2 - v);
        const int gs = ram(g, sym::v_gameState) & 0x0f, as = ram(g, sym::v_alex + 26);
        if (std::abs(dx) < 16 && std::abs(dy) < 16 && (gs == 10 || (gs == 9 && (as < 0x15 || as > 0x19)))) {
            if (as != 0x10) s.progress += std::abs(dx) + std::abs(dy);
            s.ax += dx;
            s.ay += dy;
        }
        h = h2;
        v = v2;
        s.px = ram(g, sym::v_alex + 12), s.py = ram(g, sym::v_alex + 14);
        if (ram(g, sym::v_level) == 13 && gs == 10 && s.px > 0) s.far = std::max(s.far, 255 - s.px);
        s.tb = (gs == 7 || gs == 9) && gs == s.tbs ? s.tb + 1 : 0;
        s.tbs = gs;
        if (ram(g, sym::v_hasBattleStarted) && !ram(g, sym::v_hasBattleEnded)) {
            s.mf++;
            if (ram(g, 0xc3e0) >= 0x0d && ram(g, 0xc3e0) <= 0x0f) s.hits = std::max(s.hits, int(ram(g, 0xc3e2)));
            if (ram(g, 0xc3a0) == 0x1c) s.hits = std::max(s.hits, int(ram(g, 0xc3a2)));
        }
        s.air = ram(g, sym::v_alex + 26) == 3;
        s.rh = ram(g, sym::v_horizontalScreenNumber);
        s.rv = ram(g, sym::v_verticalScreenNumber);
        const int lv = (ram(g, sym::v_gameState) & 0x0f) == 8 ? level : ram(g, sym::v_level);
        if (lv != level) {
            if (lv > level) s.stage++, s.progress = 0, s.far = 0, s.hits = 0, s.ax = s.ay = 0, s.shop = s.ride = false, s.mf = 0;
            level = lv;
        }
        if ((ram(g, sym::v_gameState) & 0x0f) == 5) s.shop = true;
        {
            const int act = ram(g, sym::v_alexActionState);
            if (act >= 7 && act <= 9) s.ride = true;
        }
        if (g_explore) {
            for (const uint64_t k : {state_key(g), area_key(g)})
                if (!g_novel.count(k) && mine.insert(k).second) {
                    s.novel++;
                    if (log) g_found.push_back({log->size(), k});
                }
            if (log)
                for (const uint64_t k : {state_key(g), area_key(g)}) g_novel.insert(k);
        }
        if ((ram(g, sym::v_gameState) & 0x0f) == 10) {
            const uint64_t c = cell(g, s);
            if (!g_seen.count(c) && mine.insert(c).second) s.fresh++;
            if (log) g_seen.insert(c);
        }
        {
            const int fl = ram(g, sym::v_scrollFlags), page = level == 17 ? 0 : ram(g, sym::v_alex + 10);
            if ((fl & ~s.fl & 1) && page != 0) {
                s.lost = true;
                break;
            }
            const int side = level >= 11 ? ram(g, sym::v_alex + 9) : 0;
            s.off = ((page != 0 || side != 0) && !(fl & 0x0f) && gs == 10) ? s.off + 1 : 0;
            if (s.off > 20) {
                s.lost = true;
                break;
            }
            s.fl = fl;
        }
        if (level >= 11 && !ghost0 && ghost(g)) {
            s.lost = true;
            break;
        }
        if (ram(g, sym::v_lives) < lives0 || dying(g)) {
            s.lost = true;
            break;
        }
        if (g_boat_ride && g.run.on && g.run.cur.boat_width && std::chrono::steady_clock::now() < g_boat_ride_until) {
            const int vs = ram(g, sym::v_verticalScreenNumber), a = ram(g, sym::v_alex + 26);
            if (vs == 0 && (a == 0x13 || a == 0x1b) && boat_hs < boat_w) {
                s.lost = true;
                break;
            }
            if (vs == 0 && (a == 0x0b || a == 0x0c)) boat_hs = ram(g, sym::v_horizontalScreenNumber), boat_w = ram(g, sym::v_levelWidth);
        }
    }
    if (!s.lost && !log && settle) {
        for (int k = 0; k < 12; k++) {
            g.m.pad[0] = 0;
            before_frame(g);
            g.frame(g.m.pad[0], g.m.pad[1], g.m.pause);
            g.m.audio.clear();
            if (ram(g, sym::v_lives) < lives0 || dying(g)) {
                s.lost = true;
                break;
            }
        }
    }
    return s;
}

const uint16_t kOpponent = 0xc3c0;
struct Place {
    std::vector<uint8_t> snap;
    std::vector<uint8_t> pads;
    Score score;
    int tried = 0;
};
struct Waypoint {
    int h = -1, v = -1;
    int x0 = 0, y0 = 0, x1 = 255, y1 = 255;
    int addr = 0, want = 0;
    std::string name;
    int act = 0;
    char op = '>';
};
std::vector<Waypoint> g_route;
std::vector<uint8_t> g_prefix;
std::string g_out = ".";
int g_route_level = -1;
const Waypoint kRoute11[] = {
    {1, 1, 0, 0, 255, 191, 0, 0, "the room over the spears"}, {1, 0, 0, 0, 255, 191, 0, 0, "up the left ladder"},
    {2, 0, 0, 0, 255, 191, 0, 0, "along the top"},              {3, 0, 0, 0, 255, 191, 0, 0, "on along the top"},
    {3, 1, 0, 0, 255, 191, 0, 0, "down the ladder"},
    {3, 1, 180, 46, 240, 62, 0, 0, "into the wall"},             {4, 1, 0, 0, 255, 191, 0, 0, "through to the right"},
    {4, 0, 0, 40, 60, 100, 0xc07f, 1, "the first hidden spot"}, {4, 0, 30, 40, 90, 100, 0xc07f, 2, "the second"},
    {4, 0, 30, 40, 120, 170, 0xd800, 1, "the letter let out"},   {4, 0, 196, 120, 224, 160, 0, 0, "the ladder"},
    {4, 1, 0, 0, 255, 191, 0, 0, "back down"},                   {4, 1, 0, 46, 40, 62, 0, 0, "the corridor"},
    {3, 1, 150, 46, 250, 62, 0, 0, "back into the wall"},        {3, 1, 120, 140, 200, 160, 0, 0, "its floor"},
    {3, 2, 0, 0, 255, 191, 0, 0, "down its ladder"},             {2, 2, 0, 0, 255, 191, 0, 0, "left"},
    {2, 1, 0, 0, 255, 191, 0, 0, "up into the letter's room"},
    {2, 1, 0, 30, 48, 90, sym::v_hasLetterToNibana, 1, "the letter"},
    {2, 2, 0, 0, 255, 191, 0, 0, "back down"},                   {3, 2, 0, 0, 255, 191, 0, 0, "right"},
    {4, 2, 0, 0, 255, 191, 0, 0, "Gooseka's room"},
    {4, 2, 100, 140, 200, 160, sym::v_hasBattleStarted, 1, "his match"},
    {4, 2, 100, 140, 200, 160, sym::v_hasBattleEnded, 1, "won"},
};
int map_x(const game::Game& g) { return ram(g, sym::v_horizontalScreenNumber) * 256 + ((256 - g.m.vdp.reg[8]) & 255) + ram(g, sym::v_alex + 12); }
int map_y(const game::Game& g) { return ram(g, sym::v_verticalScreenNumber) * 192 + ram(g, sym::v_alex + 14); }
bool reached(const game::Game& g, const Score& s, const Waypoint& w) {
    const int as = ram(g, sym::v_alex + 26);
    const int gs = ram(g, sym::v_gameState) & 0x0f;
    static const bool room_air_old = getenv("AKPLAY_ROOM_AIR_OLD") != nullptr;
    const bool whole_room = !room_air_old && !w.addr && w.h >= 0 && w.x0 == 0 && w.y0 == 0 && w.x1 >= 255 && w.y1 >= 191;
    if (as == 3 && whole_room && (gs == 10 || gs == 9) && !(ram(g, sym::v_scrollFlags) & 0x0f) && !ram(g, sym::v_alex + 9) &&
        !ram(g, sym::v_alex + 10))
        return s.rh == w.h && s.rv == w.v;
    if ((gs != 10 && gs != 9) || ram(g, sym::v_alex + 9) || ram(g, sym::v_alex + 10) ||
        ((ram(g, sym::v_scrollFlags) & 0x0f) && !g_map_route) || as == 0x10 || as == 3 || as == 0x0f || as == 0)
        return false;
    if (w.addr) {
        const int m = ram(g, uint16_t(w.addr));
        const bool ok = w.op == '=' ? m == w.want : w.op == '<' ? m < w.want : w.op == '!' ? m != w.want : m >= w.want;
        if (!ok || w.h != -2) return ok;
        const int mx = map_x(g), my = map_y(g);
        return mx >= w.x0 && mx <= w.x1 && my >= w.y0 && my <= w.y1;
    }
    const int x = ram(g, sym::v_alex + 12), y = ram(g, sym::v_alex + 14);
    if (w.h == -2) {
        const int mx = map_x(g), my = map_y(g);
        return mx >= w.x0 && mx <= w.x1 && my >= w.y0 && my <= w.y1;
    }
    return (w.h < 0 || (s.rh == w.h && s.rv == w.v)) && x >= w.x0 && x <= w.x1 && y >= w.y0 && y <= w.y1;
}
int distance(const game::Game& g, const Score& s, const Waypoint& w) {
    int ax = ram(g, sym::v_alex + 12), ay = ram(g, sym::v_alex + 14);
    if (ram(g, sym::v_alex + 9)) ax += ax >= 128 ? -256 : 256;
    if (ram(g, sym::v_alex + 10)) ay += ay >= 96 ? -192 : 192;
    if (w.h == -2) {
        const int x = map_x(g) - ram(g, sym::v_alex + 12) + ax, y = map_y(g) - ram(g, sym::v_alex + 14) + ay;
        const int dx = x < w.x0 ? w.x0 - x : x > w.x1 ? x - w.x1 : 0, dy = y < w.y0 ? w.y0 - y : y > w.y1 ? y - w.y1 : 0;
        return dx + dy;
    }
    int x = s.rh * 256 + ax;
    const int y = s.rv * 192 + ay;
    if (ram(g, sym::v_scrollFlags) & 0x0c) x = map_x(g);
    const int h = w.h < 0 ? s.rh : w.h, v = w.v < 0 ? s.rv : w.v;
    const int bx0 = h * 256 + w.x0, bx1 = h * 256 + w.x1, by0 = v * 192 + w.y0, by1 = v * 192 + w.y1;
    const int dx = x < bx0 ? bx0 - x : x > bx1 ? x - bx1 : 0, dy = y < by0 ? by0 - y : y > by1 ? y - by1 : 0;
    return dx + dy;
}
void steer(const game::Game& g, Score& s) {
    while (s.wp < int(g_route.size()) && reached(g, s, g_route[size_t(s.wp)])) {
        if (getenv("AKPLAY_DEBUG")) fprintf(stderr, "  waypoint %d (%s) reached\n", s.wp, g_route[size_t(s.wp)].name.c_str());
        s.wp++;
    }
    s.dist = s.wp < int(g_route.size()) ? distance(g, s, g_route[size_t(s.wp)]) : 0;
}

int count_broken(const game::Game& g) {
    int broken = 0;
    for (int a = 0; a < 0x600; a++) broken += ram(g, uint16_t(sym::v_metatileDeletesTable + a)) != 0;
    return broken;
}
uint64_t place_key(const game::Game& g, const Score& s) {
    const int gs = ram(g, sym::v_gameState) & 0x0f;
    const int x = ram(g, sym::v_alex + 12), y = ram(g, sym::v_alex + 14) + (ram(g, sym::v_alex + 10) ? 256 : 0);
    uint64_t k = uint64_t(x / 16) | (uint64_t(y / 16) << 4);
    k |= uint64_t(s.rh & 15) << 9 | uint64_t(s.rv & 15) << 13;
    if (g_map_route) k ^= uint64_t((map_x(g) - x) >> 4 & 0xfff) * 0xA24BAED4963EE407ULL;
    k |= uint64_t(s.wp & 63) << 17;
    int has = 0;
    for (const uint16_t a : {sym::v_hasLetterToNibana, sym::v_hasHirottaStone, sym::v_hasMoonstoneMedallion,
                             sym::v_hasSunstoneMedallion, sym::v_hasTelepathyBall})
        has = has * 2 + (ram(g, a) ? 1 : 0);
    k |= uint64_t(has) << 23;
    k |= uint64_t(gs) << 28;
    if (ram(g, sym::v_hasBattleStarted) && !ram(g, sym::v_hasBattleEnded))
        k ^= uint64_t(s.mf / 16 + 1) * 0xC2B2AE3D27D4EB4FULL;
    else if (gs == 7 || gs == 9) k ^= uint64_t(std::min(s.tb, 800) / 16 + 1) * 0x9E3779B97F4A7C15ULL;
    if (gs == 9 || ram(g, sym::v_hasBattleStarted))
        k |= (uint64_t(ram(g, kOpponent + 26)) << 36) | (uint64_t(ram(g, kOpponent + 2) & 15) << 46) |
             (uint64_t(ram(g, kOpponent + 0x20 + 2) & 15) << 50) | (uint64_t(ram(g, kOpponent + 0x20) ? 1 : 0) << 44);
    k |= uint64_t(ram(g, sym::v_hasBattleEnded) ? 1 : 0) << 54;
    k ^= uint64_t(s.hits & 7) * 0xD6E8FEB86659FD93ULL;
    k |= uint64_t(s.broken & 63) << 55;
    return k;
}
std::vector<uint8_t> cane_pads() {
    std::vector<uint8_t> p(180, 0);
    p[0] = 0x80;
    for (int k = 70; k < 108; k++) p[size_t(k)] = sms::kRight;
    for (int k = 110; k < 113; k++) p[size_t(k)] = sms::kB1;
    p[160] = 0x80;
    return p;
}
void parse_route(const std::string& text) {
    g_route.clear();
    g_route_level = -1;
    g_map_route = false;
    std::istringstream in(text);
    std::string ls;
    while (std::getline(in, ls)) {
        char line[400];
        snprintf(line, sizeof line, "%s\n", ls.c_str());
        if (line[0] == '#' || line[0] == '\n') continue;
        if (g_route_level < 0) {
            g_route_level = atoi(line);
            continue;
        }
        Waypoint w;
        char name[100], want[16];
        unsigned addr = 0;
        const int n = sscanf(line, "%99s %d %d %d %d %d %d %x %15s", name, &w.h, &w.v, &w.x0, &w.y0, &w.x1, &w.y1,
                             &addr, want);
        if (n < 7) continue;
        w.name = name;
        if (w.h == -2) g_map_route = true;
        {
            char a8[32] = "";
            if (sscanf(line, "%*s %*d %*d %*d %*d %*d %*d %31s", a8) == 1 && !strcmp(a8, "cane")) {
                w.act = 1, w.addr = sym::v_alexActionState, w.op = '=', w.want = 1;
                g_route.push_back(w);
                continue;
            }
        }
        if (n >= 9) {
            w.addr = int(addr);
            const char* v = want;
            if (*v == '=' || *v == '<' || *v == '!') w.op = *v++;
            w.want = int(strtol(v, nullptr, 0));
        }
        g_route.push_back(w);
    }
}
std::string g_route_text;
long long guide_value(const Score& s) { return s.wp * 100000LL - s.dist + 6LL * s.broken + s.mf / 4 + s.hits * 400LL; }
bool maze_stage(game::Game& g, std::mt19937& rng, int budget, std::vector<uint8_t>& way) {
    std::vector<Place> places;
    std::unordered_map<uint64_t, size_t> at;
    const int level = ram(g, sym::v_level);
    if (g.run.on && !g.run.cur.route.empty() && g.run.cur.route != g_route_text) {
        g_route_text = g.run.cur.route;
        parse_route(g_route_text);
    }
    if (g_route_level < 0 && level == 11) {
        g_route.assign(std::begin(kRoute11), std::end(kRoute11));
        g_route_level = 11;
    }
    const bool guided = g_route_level == level && !g_route.empty();
    int best_wp = 0;
    auto add = [&](const std::vector<uint8_t>& pads, const Score& s) {
        const uint64_t k = place_key(g, s);
        auto it = at.find(k);
        if (it != at.end()) {
            Place& p = places[it->second];
            if (pads.size() + 200 < p.pads.size()) {
                p.pads = pads, p.score = s;
                g.snapshot(p.snap);
            }
            return false;
        }
        if (places.size() >= 6000 && guided) {
            std::vector<uint8_t> here;
            g.snapshot(here);
            std::vector<Place> kept;
            for (Place& p : places)
                if (p.score.wp + 1 >= best_wp) kept.push_back(std::move(p));
            places.swap(kept);
            at.clear();
            for (size_t i = 0; i < places.size(); i++) {
                g.restore(places[i].snap);
                at[place_key(g, places[i].score)] = i;
            }
            g.restore(here);
            fprintf(stderr, "akplay: stage %d (rooms): places behind waypoint %d let go, %zu kept\n", level, best_wp - 1,
                    places.size());
        }
        if (places.size() >= 6000) return false;
        at[k] = places.size();
        if (getenv("AKPLAY_DEBUG"))
            fprintf(stderr, "place %zu: room %d,%d at %d,%d state %d/%d wp %d dist %d after %zu frames\n", places.size(),
                    s.rh, s.rv, ram(g, sym::v_alex + 12), ram(g, sym::v_alex + 14), ram(g, sym::v_gameState) & 15,
                    ram(g, sym::v_alex + 26), s.wp, s.dist, pads.size());
        if (s.wp > best_wp) {
            best_wp = s.wp;
            fprintf(stderr, "akplay: stage %d: waypoint %d (%s) reached after %zu frames of play\n", level, s.wp - 1,
                    g_route[size_t(s.wp - 1)].name.c_str(), pads.size());
            if (const char* dir = getenv("AKPLAY_ROOMS")) {
                char fn[600];
                snprintf(fn, sizeof fn, "%s/wp_%02d.state", dir, s.wp - 1);
                g.save_state(fn, nullptr);
                snprintf(fn, sizeof fn, "%s/wp_%02d.movie", dir, s.wp - 1);
                if (FILE* f = fopen(fn, "wb")) {
                    fwrite(g_prefix.data(), 1, g_prefix.size(), f);
                    fwrite(pads.data(), 1, pads.size(), f);
                    fclose(f);
                }
            }
        }
        places.push_back({{}, pads, s, 0});
        g.snapshot(places.back().snap);
        return true;
    };
    Score s0;
    s0.rh = ram(g, sym::v_horizontalScreenNumber);
    s0.rv = ram(g, sym::v_verticalScreenNumber);
    s0.broken = count_broken(g);
    if (guided) steer(g, s0);
    add({}, s0);
    long long frames = 0;
    size_t told = 0;
    std::unordered_set<uint64_t> doors;
    while (frames < budget && !past_deadline()) {
        size_t pick = 0;
        {
            double total = 0;
            std::vector<double> w(places.size());
            std::unordered_map<uint64_t, int> in_room;
            auto room_of = [](const Place& p) { return uint64_t(p.score.wp) << 16 | uint64_t(p.score.rh) << 8 | uint64_t(p.score.rv); };
            for (const Place& p : places) in_room[room_of(p)]++;
            std::vector<size_t> top;
            const bool near = guided && std::uniform_int_distribution<int>(0, 99)(rng) < 50;
            if (near) {
                for (size_t i = 0; i < places.size(); i++)
                    if (!places[i].score.air) top.push_back(i);
                if (top.empty())
                    for (size_t i = 0; i < places.size(); i++) top.push_back(i);
                const size_t n = std::min<size_t>(20, top.size());
                std::partial_sort(top.begin(), top.begin() + long(n), top.end(), [&](size_t a, size_t b) {
                    return guide_value(places[a].score) > guide_value(places[b].score);
                });
                top.resize(n);
            }
            for (size_t i = 0; i < places.size(); i++) {
                const Place& p = places[i];
                if (near) {
                    w[i] = std::find(top.begin(), top.end(), i) != top.end() ? 1.0 / (1.0 + p.tried) : 0;
                } else {
                    w[i] = 1.0 / std::sqrt(1.0 + p.tried) * (i + 60 >= places.size() ? 3.0 : 1.0) / double(in_room[room_of(p)]);
                    if (guided && p.score.wp < best_wp) w[i] *= 0.02;
                }
                total += w[i];
            }
            double r = std::uniform_real_distribution<double>(0, total)(rng);
            for (size_t i = 0; i < places.size(); i++) {
                r -= w[i];
                if (r <= 0 && w[i] > 0) {
                    pick = i;
                    break;
                }
            }
        }
        places[pick].tried++;
        g.restore(places[pick].snap);
        Score s = places[pick].score;
        std::vector<uint8_t> pads = places[pick].pads;
        const int n_bursts = 1 + int(rng() % 3);
        bool dead = false;
        for (int b = 0; b < n_bursts && !dead; b++) {
            static const bool janken_old = getenv("AKPLAY_JANKEN_OLD") != nullptr;
            const bool janken = !janken_old && ram(g, 0xc3a0) == 0x1c && ram(g, sym::v_hasBattleStarted) &&
                                !ram(g, sym::v_hasBattleEnded) && rng() % 2 == 0;
            const Burst burst = janken ? janken_burst(rng, ram(g, sym::v_alex + 12), ram(g, 0xc3ac)) : make_burst(rng, true);
            for (size_t k = 0; k < burst.pads.size() && !dead; k += 12) {
                const std::vector<uint8_t> chunk(burst.pads.begin() + long(k),
                                                 burst.pads.begin() + long(std::min(burst.pads.size(), k + 12)));
                std::vector<uint8_t> played;
                const int rh0 = s.rh, rv0 = s.rv;
                s = play(g, chunk, s, &played);
                frames += played.size();
                pads.insert(pads.end(), played.begin(), played.end());
                if (s.lost || (ram(g, sym::v_level) != level && (ram(g, sym::v_gameState) & 0x0f) != 8)) {
                    const bool on = g.run.on ? ram(g, sym::v_level) != level : ram(g, sym::v_level) > level;
                    dead = !(on && !s.lost);
                    if (!dead) {
                        way = pads;
                        return true;
                    }
                    break;
                }
                if (ending(g)) {
                    way = pads;
                    return true;
                }
                if (!s.lost && (ram(g, sym::v_gameState) & 0x0f) == 4) {
                    way = pads;
                    return true;
                }
                if ((ram(g, sym::v_gameState) & 0x0f) == 4) {
                    if (guided && s.wp < int(g_route.size())) {
                        dead = true;
                        break;
                    }
                    if (level == 11 && !ram(g, sym::v_hasLetterToNibana)) {
                        dead = true;
                        break;
                    }
                    way = pads;
                    return true;
                }
                const bool settled = !ram(g, sym::v_alex + 9) && !ram(g, sym::v_alex + 10);
                if (!settled) continue;
                if ((s.rh != rh0 || s.rv != rv0) &&
                    doors.insert(uint64_t(rh0) << 24 | uint64_t(rv0) << 16 | uint64_t(s.rh) << 8 | uint64_t(s.rv)).second)
                    fprintf(stderr, "akplay: stage %d: room %d,%d -> %d,%d (Alex at %d,%d, after %zu frames; list %d)\n", level, rh0,
                            rv0, s.rh, s.rv, ram(g, sym::v_alex + 12), ram(g, sym::v_alex + 14), pads.size(), ram(g, sym::v_entityIndex));
                if (getenv("AKPLAY_ROOMS_DEBUG"))
                    fprintf(stderr, "akplay:   C0BC %d, new entity y offset %d, vscroll %d, slot .6 type %02x y %d x %d offscreen %02x%02x\n", ram(g, sym::v_levelData_C0BC_),
                            ram(g, sym::v_newEntityVerticalOffset), ram(g, sym::v_verticalScroll + 1), ram(g, sym::v_entities + 5 * 32), ram(g, sym::v_entities + 5 * 32 + 14), ram(g, sym::v_entities + 5 * 32 + 12),
                            ram(g, sym::v_entities + 5 * 32 + 10), ram(g, sym::v_entities + 5 * 32 + 9));
                s.broken = count_broken(g);
                if (guided) steer(g, s);
                if (guided && s.wp > 0 && s.wp < int(g_route.size())) {
                    const Waypoint &a = g_route[size_t(s.wp - 1)], &b = g_route[size_t(s.wp)];
                    if (a.h >= 0 && a.h == b.h && a.v == b.v && (s.rh != b.h || s.rv != b.v)) {
                        dead = true;
                        break;
                    }
                }
                add(pads, s);
                if (guided && s.wp < int(g_route.size()) && g_route[size_t(s.wp)].act == 1 &&
                    ram(g, sym::v_alexActionState) == 0) {
                    Waypoint box = g_route[size_t(s.wp)];
                    box.addr = 0;
                    if (reached(g, s, box) && (ram(g, sym::v_gameState) & 0x0f) == 10 && !s.air) {
                        std::vector<uint8_t> played;
                        s = play(g, cane_pads(), s, &played);
                        frames += played.size();
                        pads.insert(pads.end(), played.begin(), played.end());
                        if (s.lost) {
                            dead = true;
                            break;
                        }
                        steer(g, s);
                        add(pads, s);
                    }
                }
            }
        }
        if (places.size() >= told + 100) {
            told = places.size();
            std::unordered_set<uint64_t> rooms;
            long long best = -1LL << 60;
            const Place* bp = &places[0];
            for (const Place& p : places) {
                rooms.insert(uint64_t(p.score.rh) << 8 | uint64_t(p.score.rv));
                if (guide_value(p.score) > best) best = guide_value(p.score), bp = &p;
            }
            fprintf(stderr, "akplay: stage %d (rooms): %zu places in %zu rooms, %lld frames tried; waypoint %d, %d away "
                    "(room %d,%d at %d,%d)\n", level, places.size(), rooms.size(), frames, best_wp,
                    bp->score.dist, bp->score.rh, bp->score.rv, bp->score.px, bp->score.py);
            if (const char* bf = getenv("AKPLAY_BEST_STATE")) {
                std::vector<uint8_t> keep;
                g.snapshot(keep);
                g.restore(bp->snap);
                if (FILE* f = fopen(bf, "wb")) fwrite(bp->snap.data(), 1, bp->snap.size(), f), fclose(f);
                fprintf(stderr, "akplay:   best place: slot .6 type %02x y %d x %d offscreen %02x%02x, vscroll %d\n", ram(g, sym::v_entities + 5 * 32),
                        ram(g, sym::v_entities + 5 * 32 + 14), ram(g, sym::v_entities + 5 * 32 + 12), ram(g, sym::v_entities + 5 * 32 + 10),
                        ram(g, sym::v_entities + 5 * 32 + 9), ram(g, sym::v_verticalScroll + 1));
                g.restore(keep);
            }
        }
    }
    fprintf(stderr, "akplay: stage %d (rooms): not cleared in %lld frames (%zu places)\n", level, frames, places.size());
    {
        const Place* bp = &places.back();
        if (guided)
            for (const Place& p : places)
                if (guide_value(p.score) > guide_value(bp->score)) bp = &p;
        way = bp->pads;
        std::vector<uint8_t> keep;
        g.snapshot(keep);
        g.restore(bp->snap);
        char fn[600];
        snprintf(fn, sizeof fn, "%s/best.state", g_out.c_str());
        g.save_state(fn, nullptr);
        snprintf(fn, sizeof fn, "%s/best.movie", g_out.c_str());
        if (FILE* f = fopen(fn, "wb")) {
            fwrite(g_prefix.data(), 1, g_prefix.size(), f);
            fwrite(bp->pads.data(), 1, bp->pads.size(), f);
            fclose(f);
        }
        g.restore(keep);
        fprintf(stderr, "akplay: stage %d (rooms): the best place, room %d,%d at %d,%d: %s (and best.state)\n", level,
                bp->score.rh, bp->score.rv, bp->score.px, bp->score.py, fn);
    }
    if (const char* dir = getenv("AKPLAY_ROOMS")) {
        std::unordered_set<uint64_t> done;
        for (const Place& p : places) {
            if (!done.insert(uint64_t(p.score.rh) << 8 | uint64_t(p.score.rv)).second) continue;
            g.restore(p.snap);
            char fn[600];
            snprintf(fn, sizeof fn, "%s/room_%d_%d.state", dir, p.score.rh, p.score.rv);
            g.save_state(fn, nullptr);
            g.m.pad[0] = 0;
            g.frame(g.m.pad[0], g.m.pad[1], g.m.pause);
            g.m.audio.clear();
            snprintf(fn, sizeof fn, "%s/room_%d_%d.png", dir, p.score.rh, p.score.rv);
            write_png(fn, g.m.vdp.fb, sms::kWidth, sms::kHeight);
            snprintf(fn, sizeof fn, "%s/room_%d_%d.movie", dir, p.score.rh, p.score.rv);
            if (FILE* f = fopen(fn, "wb")) {
                fwrite(g_prefix.data(), 1, g_prefix.size(), f);
                fwrite(p.pads.data(), 1, p.pads.size(), f);
                fclose(f);
            }
        }
    }
    return false;
}

}

bool copter_stage(game::Game& g, std::mt19937& rng, int budget, const Score& base, std::vector<uint8_t>& way) {
    struct Node {
        std::vector<uint8_t> snap, pads;
        Score score;
    };
    std::vector<Node> beam(1);
    g.snapshot(beam[0].snap);
    beam[0].score = base;
    std::uniform_int_distribution<int> pct(0, 99);
    long long frames = 0;
    for (int gen = 0; frames < budget && !beam.empty() && !past_deadline(); gen++) {
        std::vector<Node> next;
        std::unordered_set<uint64_t> seen;
        for (const Node& n : beam)
            for (int t = 0; t < 10; t++) {
                std::vector<uint8_t> pads;
                const int d = pct(rng);
                const uint8_t dir = d < 65 ? sms::kLeft : d < 85 ? 0 : sms::kRight;
                const int r = pct(rng) % 9;
                const bool fire = pct(rng) < 30;
                for (int k = 0; k < 24; k++)
                    pads.push_back(uint8_t(dir | ((r == 1 || (r > 1 && k % r == 0)) ? sms::kB1 : 0) | (fire && k % 8 < 2 ? sms::kB2 : 0)));
                g.restore(n.snap);
                const Score sc = play(g, pads, n.score, nullptr);
                frames += 36;
                if (sc.lost) continue;
                Node c;
                c.pads = n.pads;
                c.pads.insert(c.pads.end(), pads.begin(), pads.end());
                c.pads.insert(c.pads.end(), 12, uint8_t(0));
                c.score = sc;
                if (sc.stage > base.stage) {
                    fprintf(stderr, "akplay: stage 13 (peticopter): through after %zu frames (%lld tried)\n",
                            c.pads.size(), frames);
                    way = c.pads;
                    return true;
                }
                const uint64_t k = uint64_t(sc.progress / 6) << 20 | uint64_t(sc.px / 6) << 10 | uint64_t(sc.py / 6);
                if (!seen.insert(k).second) continue;
                g.snapshot(c.snap);
                next.push_back(std::move(c));
            }
        std::shuffle(next.begin(), next.end(), rng);
        std::stable_sort(next.begin(), next.end(),
                         [](const Node& a, const Node& b) { return a.score.head() > b.score.head(); });
        if (next.size() > 48) next.resize(48);
        beam = std::move(next);
        if (gen % 20 == 0 && !beam.empty())
            fprintf(stderr, "akplay: stage 13 (peticopter): step %d, %zu places, best %lld on (x %d y %d), %lld tried\n",
                    gen, beam.size(), beam[0].score.head(), beam[0].score.px, beam[0].score.py, frames);
    }
    fprintf(stderr, "akplay: stage 13 (peticopter): not through (%lld frames tried)\n", frames);
    if (!beam.empty()) way = beam[0].pads;
    return false;
}

int main(int argc, char** argv) {
    std::string rom_path, out = ".";
    int stages = 99, max_frames = 200000, tries = 24;
    unsigned seed = 1;
    long miracle_seed = -1;
    int miracle_from = 0;
    std::string resume;
    std::unordered_set<int> rooms = {11, 16, 17};
    int rooms_budget = 6000000;
    std::vector<std::pair<uint16_t, uint8_t>> start_pokes;
    int run_length = 0;
    int money_from_arg = -1;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "--rom") rom_path = next();
        else if (a == "--out") out = next(), g_out = out;
        else if (a == "--stages") stages = atoi(next().c_str());
        else if (a == "--frames") max_frames = atoi(next().c_str());
        else if (a == "--tries") tries = atoi(next().c_str());
        else if (a == "--seed") seed = unsigned(atoi(next().c_str()));
        else if (a == "--resume") resume = next();
        else if (a == "--money") g_money = true;
        else if (a == "--invincible") g_invincible = true;
        else if (a == "--miracle-from") miracle_from = atoi(next().c_str());
        else if (a == "--miracle") miracle_seed = long(strtoul(next().c_str(), nullptr, 10));
        else if (a == "--length") run_length = atoi(next().c_str());
        else if (a == "--money-from") money_from_arg = atoi(next().c_str());
        else if (a == "--poke") {
            unsigned ad = 0, v = 0;
            if (sscanf(next().c_str(), "%x:%x", &ad, &v) != 2) {
                fprintf(stderr, "akplay: --poke ADDR:VAL (hex)\n");
                return 2;
            }
            start_pokes.push_back({uint16_t(ad), uint8_t(v)});
        }
        else if (a == "--explore") g_explore = true;
        else if (a == "--rooms") {
            rooms.clear();
            std::string v = next();
            for (char* p = strtok(v.data(), ","); p; p = strtok(nullptr, ",")) rooms.insert(atoi(p));
        } else if (a == "--rooms-frames") rooms_budget = atoi(next().c_str());
        else if (a == "--route") {
            FILE* f = fopen(next().c_str(), "r");
            if (!f) {
                fprintf(stderr, "akplay: can't read the route\n");
                return 2;
            }
            std::string text;
            char line[400];
            while (fgets(line, sizeof line, f)) text += line;
            parse_route(text);
            fclose(f);
            if (g_route_level >= 0) rooms.insert(g_route_level);
        }
        else {
            fprintf(stderr, "akplay: what's %s?\n", a.c_str());
            return 2;
        }
    }
    std::vector<uint8_t> rom;
    if (game::read_rom(rom_path, rom) != game::RomRead::ok) {
        fprintf(stderr, "akplay: can't read %s\n", rom_path.c_str());
        return 1;
    }
    {
        std::error_code ec;
        std::filesystem::create_directories(out, ec);
        if (!std::filesystem::is_directory(out, ec)) {
            fprintf(stderr, "akplay: can't make the folder %s\n", out.c_str());
            return 1;
        }
    }
    game::Game g;
    std::string err;
    if (!g.load(rom, &err)) {
        fprintf(stderr, "akplay: %s\n", err.c_str());
        return 1;
    }
    g.build = false;
    g.rewind_on = false;
    if (const char* e = getenv("AKPLAY_BOAT_RIDE"))
        g_boat_ride = true, g_boat_ride_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(long(atof(e) * 1000));
    if (const char* e = getenv("AKPLAY_DEADLINE"))
        g_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(long(atof(e) * 1000));
    if (miracle_seed >= 0) {
        game::Game::RunOptions ro;
        if (run_length > 0) ro.length = run_length;
        g.start_run(uint32_t(miracle_seed), true, ro), g.run.first = miracle_from;
    }
    std::mt19937 rng(seed);
    std::vector<uint8_t> movie;
    if (!resume.empty()) {
        std::string mv = resume.substr(0, resume.size() - 6) + ".movie";
        if (!g.load_state(resume, &err) || !game::read_file(mv, movie)) {
            fprintf(stderr, "akplay: can't resume from %s (and %s)\n", resume.c_str(), mv.c_str());
            return 1;
        }
    }
    const size_t money_from = money_from_arg >= 0 ? size_t(money_from_arg) : movie.size();
    const size_t poke_from = movie.size();
    std::string run_args;
    if (miracle_seed >= 0) {
        run_args += "--miracle " + std::to_string(miracle_seed) + " ";
        if (miracle_from) run_args += "--miracle-from " + std::to_string(miracle_from) + " ";
        if (run_length > 0) run_args += "--run-length " + std::to_string(run_length) + " ";
    }
    if (g_invincible) run_args += "--invincible ";
    {
        char fa[600];
        snprintf(fa, sizeof fa, "%s/play.args", out.c_str());
        if (FILE* f = fopen(fa, "w")) {
            if (g_money)
                for (int i = 0; i < 3; i++) fprintf(f, "--poke %zu:%04x:99:100000000 ", money_from, (sym::v_money + i) & 0xffff);
            for (const auto& k : start_pokes) fprintf(f, "--poke %zu:%04x:%02x:1 ", poke_from, k.first, k.second);
            fputs(run_args.c_str(), f);
            fprintf(f, "\n");
            fclose(f);
        }
    }
    for (const auto& k : start_pokes) g.m.ram[k.first & 0x1fff] = k.second;
    for (int f = 0; f < 640 && resume.empty(); f++) {
        uint8_t p = 0;
        if ((f >= 200 && f < 205) || (f >= 400 && f < 405)) p = sms::kB1;
        if (f >= 600 && f < 605) p = sms::kB2;
        g.m.pad[0] = p;
        before_frame(g);
        g.frame(g.m.pad[0], g.m.pad[1], g.m.pause);
        g.m.audio.clear();
        movie.push_back(p);
    }
    struct Step {
        std::vector<uint8_t> snap;
        size_t movie_len;
        Score score;
        int fails = 0;
    };
    std::vector<Step> path;
    path.push_back({{}, movie.size(), {}, 0});
    g.snapshot(path.back().snap);
    int cleared = 0, last_level = ram(g, sym::v_level), stuck = 0, since_on = 0;
    size_t stage_step = 0;
    long long best_progress = 0;
    auto save_stage = [&](int level) {
        char fn[600];
        snprintf(fn, sizeof fn, "%s/stage%02d.state", out.c_str(), level);
        g.save_state(fn, nullptr);
        snprintf(fn, sizeof fn, "%s/stage%02d.movie", out.c_str(), level);
        if (FILE* f = fopen(fn, "wb")) {
            fwrite(movie.data(), 1, movie.size(), f);
            fclose(f);
        }
    };
    save_stage(last_level);
    std::unordered_set<int> rooms_done;
    bool copter_done = false;
    auto run_stage = [&] { const uint8_t k = ram(g, uint16_t(sym::v_level + 1)); return g.run.on && (k & 0x80) ? k & 0x7f : -1; };
    int last_run_stage = run_stage();
    while (int(movie.size()) < max_frames && cleared < stages && !past_deadline()) {
        if (last_level == 13 && g.m.rom[sym::rom_levelSpawnStates + 12] == 0x09 && !g_explore && !copter_done && (ram(g, sym::v_gameState) & 0x0f) == 10) {
            copter_done = true;
            std::vector<uint8_t> way;
            const std::vector<uint8_t> from = path.back().snap;
            g.restore(from);
            if (copter_stage(g, rng, rooms_budget, path.back().score, way)) {
                g.restore(from);
                Score s = play(g, way, path.back().score, &movie);
                Step next{{}, movie.size(), s, 0};
                g.snapshot(next.snap);
                path.push_back(std::move(next));
            } else {
                g.restore(from);
                if (past_deadline()) {
                    play(g, way, path.back().score, &movie);
                    break;
                }
            }
            continue;
        }
        const int done_key = g.run.on ? 1000 + g.run.stage : last_level;
        if (rooms.count(last_level) && !g_explore && !rooms_done.count(done_key) &&
            ((ram(g, sym::v_gameState) & 0x0f) == 10 || (ram(g, sym::v_gameState) & 0x0f) == 7 ||
             (ram(g, sym::v_gameState) & 0x0f) == 9)) {
            rooms_done.insert(done_key);
            std::vector<uint8_t> way;
            const std::vector<uint8_t> from = path.back().snap;
            g.restore(from);
            g_prefix = movie;
            if (maze_stage(g, rng, rooms_budget, way)) {
                g.restore(from);
                Score s = play(g, way, path.back().score, &movie);
                fprintf(stderr, "akplay: frame %zu: stage %d's rooms done\n", movie.size(), last_level);
                if (ending(g)) {
                    fprintf(stderr, "akplay: frame %zu: the ending\n", movie.size());
                    {
                        char fn[600];
                        snprintf(fn, sizeof fn, "%s/ending.state", out.c_str());
                        g.save_state(fn, nullptr);
                        snprintf(fn, sizeof fn, "%s/ending.movie", out.c_str());
                        if (FILE* f = fopen(fn, "wb")) {
                            fwrite(movie.data(), 1, movie.size(), f);
                            fclose(f);
                        }
                    }
                    for (int k = 0; k < 3600; k++) {
                        g.m.pad[0] = 0;
                        before_frame(g);
                        g.frame(g.m.pad[0], g.m.pad[1], g.m.pause);
                        g.m.audio.clear();
                        movie.push_back(0);
                    }
                    break;
                }
                Step next{{}, movie.size(), s, 0};
                g.snapshot(next.snap);
                path.push_back(std::move(next));
            } else {
                g.restore(from);
                if (past_deadline()) {
                    play(g, way, path.back().score, &movie);
                    break;
                }
            }
            continue;
        }
        Step& here = path.back();
        Score best;
        best.lost = true;
        Burst best_burst;
        std::vector<Burst> ok;
        const bool wander = stuck >= 6;
        const int n_tries = tries * (1 + std::min(here.fails, 3));
        for (int t = 0; t < n_tries; t++) {
            g.restore(here.snap);
            const bool flown13 = ram(g, sym::v_level) == 13 && g.m.rom[sym::rom_levelSpawnStates + 12] == 0x09;
            Burst b = make_burst(rng, wander, flown13);
            if (!flown13 && (ram(g, sym::v_levelScrollFlags) & 0x04))
                for (uint8_t& p : b.pads) {
                    const uint8_t lr = p & (sms::kLeft | sms::kRight);
                    if (lr == sms::kLeft || lr == sms::kRight) p = uint8_t((p & ~lr) | (lr == sms::kLeft ? sms::kRight : sms::kLeft));
                }
            const Score s = play(g, b.pads, here.score, nullptr);
            if (!s.lost) ok.push_back(b);
            if (s.value() > best.value()) best = s, best_burst = b;
        }
        if (getenv("AKPLAY_DEBUG"))
            fprintf(stderr, "step %zu frame %zu: best %lld lost %d ok %zu fails %d lives %d state %d\n", path.size(),
                    movie.size(), best.value(), best.lost, ok.size(), here.fails, ram(g, sym::v_lives),
                    ram(g, sym::v_gameState));
        if (best.lost) {
            if (++here.fails > 3)
                while (path.size() > 1 && path.back().fails > 3) {
                    path.pop_back();
                    movie.resize(path.back().movie_len);
                    path.back().fails++;
                }
            continue;
        }
        Burst chosen = best_burst;
        if (best.head() <= here.score.head() && best.fresh == 0 && best.novel == 0 && best.stage == here.score.stage &&
            !ok.empty()) {
            chosen = ok[std::uniform_int_distribution<size_t>(0, ok.size() - 1)(rng)];
            stuck++;
        } else {
            stuck = 0;
        }
        if (best.head() > here.score.head() || best.stage > here.score.stage) since_on = 0;
        else if (++since_on > 150 && path.size() > 10) {
            const size_t from = std::min(stage_step, path.size() - 1);
            const size_t keep = std::max<size_t>(from + 1, from + (path.size() - from) * (10 + rng() % 51) / 100);
            fprintf(stderr, "akplay: frame %zu: no headway; back to frame %zu\n", movie.size(), path[keep - 1].movie_len);
            path.resize(keep);
            movie.resize(path.back().movie_len);
            since_on = 0;
            continue;
        }
        g.restore(here.snap);
        const size_t found0 = g_found.size();
        const Score s = play(g, chosen.pads, here.score, &movie);
        for (size_t k = found0; k < g_found.size(); k++) {
            static int n_find = 0;
            const uint64_t key = g_found[k].second;
            char fn[600];
            snprintf(fn, sizeof fn, "%s/find_%04d.state", out.c_str(), n_find);
            g.save_state(fn, nullptr);
            snprintf(fn, sizeof fn, "%s/find_%04d.movie", out.c_str(), n_find);
            if (FILE* f = fopen(fn, "wb")) {
                fwrite(movie.data(), 1, movie.size(), f);
                fclose(f);
            }
            snprintf(fn, sizeof fn, "%s/finds.txt", out.c_str());
            if (FILE* f = fopen(fn, "a")) {
                if ((key >> 60) == 1)
                    fprintf(f, "find_%04d frame %zu: stage %d, game state %d, Alex's state %d\n", n_find, g_found[k].first,
                            int((key >> 16) & 255), int((key >> 8) & 15), int(key & 255));
                else
                    fprintf(f, "find_%04d frame %zu: stage %d, an area: bank %d, layouts %04x %04x\n", n_find,
                            g_found[k].first, int((key >> 40) & 255), int((key >> 32) & 255), int((key >> 16) & 0xffff),
                            int(key & 0xffff));
                fclose(f);
            }
            n_find++;
        }
        Step next{{}, movie.size(), s, 0};
        g.snapshot(next.snap);
        path.push_back(std::move(next));
        if (path.size() > 3000) {
            path.erase(path.begin(), path.begin() + 500);
            stage_step = stage_step > 500 ? stage_step - 500 : 0;
        }
        const int lv = (ram(g, sym::v_gameState) & 0x0f) == 8 ? last_level : ram(g, sym::v_level);
        if (lv != last_level) {
            fprintf(stderr, "akplay: frame %zu: stage %d -> %d\n", movie.size(), last_level, lv);
            if (lv > last_level && !g.run.on) cleared++;
            stage_step = path.size() - 1;
            last_level = lv;
            save_stage(lv);
            best_progress = 0;
        }
        if (const int rs = run_stage(); rs != last_run_stage) {
            if (rs > last_run_stage) cleared++, fprintf(stderr, "akplay: frame %zu: run stage %d -> %d\n", movie.size(), last_run_stage + 1, rs + 1);
            last_run_stage = rs;
        }
        if (g.run.on && ram(g, sym::v_level) == 17 && ram(g, 0xd800)) {
            fprintf(stderr, "akplay: frame %zu: the crown taken, the ending\n", movie.size());
            cleared = stages;
            break;
        }
        if (path.size() % 20 == 0) {
            char fn[600];
            snprintf(fn, sizeof fn, "%s/play.movie", out.c_str());
            if (FILE* f = fopen(fn, "wb")) {
                fwrite(movie.data(), 1, movie.size(), f);
                fclose(f);
            }
        }
        if (s.progress > best_progress + 500) {
            best_progress = s.progress;
            fprintf(stderr, "akplay: frame %zu: stage %d, %lld pixels on\n", movie.size(), lv, s.progress);
        }
    }
    char fn[600];
    snprintf(fn, sizeof fn, "%s/play.args", out.c_str());
    if (FILE* f = fopen(fn, "w")) {
        if (g_money)
            for (int i = 0; i < 3; i++) fprintf(f, "--poke %zu:%04x:99:100000000 ", money_from, (sym::v_money + i) & 0xffff);
        for (const auto& k : start_pokes) fprintf(f, "--poke %zu:%04x:%02x:1 ", poke_from, k.first, k.second);
        fputs(run_args.c_str(), f);
        fprintf(f, "\n");
        fclose(f);
    }
    snprintf(fn, sizeof fn, "%s/play.movie", out.c_str());
    if (FILE* f = fopen(fn, "wb")) {
        fwrite(movie.data(), 1, movie.size(), f);
        fclose(f);
    }
    if (past_deadline()) fprintf(stderr, "akplay: deadline: gave up (AKPLAY_DEADLINE)\n");
    fprintf(stderr, "akplay: %zu frames, %d stages cleared, stage %d now; %s\n", movie.size(), cleared, last_level, fn);
    return 0;
}
