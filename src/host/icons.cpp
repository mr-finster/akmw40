#include "icons.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include "ak_syms.h"

namespace icons {
namespace {

uint32_t g_px[kCount][256];
bool g_ok[kCount];
int g_food = 0;

struct Piece {
    int x, y;
    uint32_t tile;
    bool mirror;
};

void make(const std::vector<uint8_t>& rom, int id, const std::vector<Piece>& ps, uint32_t pal) {
    uint32_t big[24 * 24] = {};
    for (const Piece& p : ps)
        for (int row = 0; row < 8; row++)
            for (int x = 0; x < 8; x++) {
                const uint32_t o = p.tile + uint32_t(row) * 4;
                if (o + 3 >= rom.size()) continue;
                const int bx = p.mirror ? x : 7 - x;
                int c = 0;
                for (int b = 0; b < 4; b++) c |= ((rom[o + uint32_t(b)] >> bx) & 1) << b;
                if (!c || pal + 16 + uint32_t(c) >= rom.size()) continue;
                const int px = p.x + x, py = p.y + row;
                if (px < 0 || px >= 24 || py < 0 || py >= 24) continue;
                const uint8_t col = rom[pal + 16 + uint32_t(c)];
                big[py * 24 + px] = ((col & 3) * 85u) << 24 | (((col >> 2) & 3) * 85u) << 16 | (((col >> 4) & 3) * 85u) << 8 | 0xffu;
            }
    int x0 = 24, y0 = 24, x1 = -1, y1 = -1;
    for (int y = 0; y < 24; y++)
        for (int x = 0; x < 24; x++)
            if (big[y * 24 + x]) x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
    std::memset(g_px[id], 0, sizeof g_px[id]);
    g_ok[id] = x1 >= 0;
    if (!g_ok[id]) return;
    const int w = std::min(16, x1 - x0 + 1), h = std::min(16, y1 - y0 + 1), dx = (16 - w) / 2, dy = (16 - h) / 2;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) g_px[id][(dy + y) * 16 + dx + x] = big[(y0 + y) * 24 + x0 + x];
}

}

void build(const std::vector<uint8_t>& rom) {
    std::memset(g_ok, 0, sizeof g_ok);
    auto T = [](uint32_t base, int i) { return base + uint32_t(i) * 32; };
    const uint32_t lvl = sym::rom_mtEthernalStage1Palette, shop = sym::rom_pauseMenuPalette;
    auto quad = [&](uint32_t base, int t0) {
        return std::vector<Piece>{{0, 0, T(base, t0), false}, {8, 0, T(base, t0 + 1), false}, {0, 8, T(base, t0 + 2), false}, {8, 8, T(base, t0 + 3), false}};
    };
    make(rom, kAlex, quad(sym::rom__DATA_17191_, 0), lvl);
    make(rom, kBag, {{1, 0, T(sym::rom_tiles_moneyBags, 0), false}, {9, 0, T(sym::rom_tiles_moneyBags, 1), false},
                     {0, 8, T(sym::rom_tiles_moneyBags, 2), false}, {8, 8, T(sym::rom_tiles_moneyBags, 3), false}}, lvl);
    make(rom, kRice, {{4, 0, T(sym::rom__DATA_1F0A9_, 0), false}, {2, 8, T(sym::rom__DATA_1F0A9_, 1), false},
                      {10, 8, T(sym::rom__DATA_1F0A9_, 2), false}}, lvl);
    make(rom, kRing, {{0, 0, T(sym::rom_tiles_alexStates, 0), false}, {8, 0, T(sym::rom_tiles_alexStates, 1), false},
                      {0, 8, T(sym::rom_tiles_alexStates, 2), false}, {8, 8, sym::rom__DATA_170F1_, true}}, lvl);
    make(rom, kBike, quad(sym::rom_tiles_alexStates, 3), shop);
    make(rom, kCopter, quad(sym::rom_tiles_alexStates, 11), shop);
    make(rom, kCane, {{4, 0, T(sym::rom_tiles_magicCapsules, 0), false}, {4, 8, T(sym::rom_tiles_magicCapsules, 1), false}}, shop);
    make(rom, kPowder, {{0, 0, T(sym::rom_tiles_magicCapsules, 2), false}, {8, 0, T(sym::rom_tiles_magicCapsules, 2), true},
                        {0, 8, T(sym::rom_tiles_magicCapsules, 3), false}, {8, 8, T(sym::rom_tiles_magicCapsules, 4), false}}, shop);
    make(rom, kCapA, quad(sym::rom_tiles_magicCapsules, 5), shop);
    make(rom, kCapB, quad(sym::rom_tiles_magicCapsules, 9), shop);
    make(rom, kCrown, quad(sym::rom__DATA_1C449_, 0), shop);
    make(rom, kFrog, quad(sym::rom__DATA_1DD49_, 0), lvl);
    {
        std::vector<Piece> ps;
        auto rd = [&](uint32_t a) { return a < rom.size() ? rom[a] : uint8_t(0); };
        const uint32_t anim = sym::rom_ghostRightAnimationDescriptor;
        const uint32_t d = uint32_t(rd(anim + 1) | rd(anim + 2) << 8);
        const int n = std::min<int>(rd(d), 8);
        for (int k = 0; k < n; k++) {
            const int dy = int8_t(rd(d + 2 + uint32_t(k))), dx = int8_t(rd(d + 2 + uint32_t(n) + 2 * uint32_t(k)));
            const int t = rd(d + 3 + uint32_t(n) + 2 * uint32_t(k)) - 0x20;
            if (t < 0 || t >= 14) continue;
            ps.push_back({dx + 4, dy + 4, T(sym::rom__DATA_1EFC9_, t % 7), t >= 7});
        }
        make(rom, kGhost, ps, lvl);
    }
}

void set_food(int which, const uint8_t* item96, const int dx[3], const std::vector<uint8_t>& rom) {
    std::vector<uint8_t> r = rom;
    const uint32_t at = uint32_t(r.size());
    r.insert(r.end(), item96, item96 + 96);
    make(r, which ? kFoodBurger : kFoodRice, {{dx[0], 0, at, false}, {dx[1], 8, at + 32, false}, {dx[2], 8, at + 64, false}},
         sym::rom_mtEthernalStage1Palette);
}

void show_food(int food) { g_food = food ? 1 : 0; }

const uint32_t* get(int id) {
    if (id == kRice && g_ok[g_food ? kFoodBurger : kFoodRice]) id = g_food ? kFoodBurger : kFoodRice;
    return id > kNone && id < kCount && g_ok[id] ? g_px[id] : nullptr;
}

int for_label(const std::string& label) {
    std::string l;
    for (char c : label) l += char(std::toupper(static_cast<unsigned char>(c)));
    while (!l.empty() && (l.back() == '>' || l.back() == ' ')) l.pop_back();
    struct M {
        const char* word;
        int id;
    };
    static const M exact[] = {
        {"RESUME", kAlex},         {"PICTURE", kPowder},      {"SCREEN", kCopter},        {"SOUND", kCapB},
        {"SAVE STATE", kBag},      {"LOAD STATE", kRice},     {"BACK TO TITLE", kCrown},  {"QUIT", kGhost},
        {"ART", kCapA},            {"WIDESCREEN", kCopter},   {"FOOD", kRice},            {"SMOOTH MOTION", kBike},
        {"3D", kRing},             {"3D SHADOWS", kRing},    {"SHADER", kPowder},        {"SHADER SETTINGS", kPowder},
        {"FULLSCREEN", kCopter},   {"INTEGER SCALING", kCapA}, {"FRAME RATE", kBike},     {"SHOW FRAME RATE", kBike},
        {"HUD", kBag},             {"RUN TIMER", kCane},      {"VOLUME", kCapB},          {"PLAYERS", kAlex},
        {"CONTROLS", kRing},
        {"SEED", kCapA},           {"NEW SEED", kPowder},     {"STAGES", kBike},          {"INTERLUDES", kCopter},
        {"LIVES", kAlex},          {"START", kRice},          {"COMPUTERS", kAlex},       {"CPU LEVEL", kRing},
        {"MODE", kCane},           {"ENEMIES", kFrog},       {"STAGE", kCopter},         {"TEAMS", kCapB},
        {"BEST TO", kCrown},       {"CLASSIC", kAlex},        {"MIRACLE RUN", kRice},     {"ARENA", kRing},
        {"OPTIONS", kCapA},
    };
    for (const M& m : exact)
        if (l == m.word) return m.id;
    if (l.rfind("REWIND", 0) == 0) return kCane;
    return kNone;
}

}
