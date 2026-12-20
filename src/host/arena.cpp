#include <set>
#include <iterator>
#include "arena.h"
#include "text.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../sms/sms.h"
#include "../render/renderer.h"
#include "ak_syms.h"
#include "miracle.h"

namespace game::arena {

namespace {
bool g_sound_tick = false;
uint8_t g_sound_req = 0;
void run_audio(sms::Machine& m) {
    const Z80 save = m.z;
    const uint8_t b2 = m.bank[2];
    m.bank[2] = 2;
    m.map();
    if (g_sound_req) m.ram[sym::v_soundControl & 0x1fff] = g_sound_req, g_sound_req = 0;
    uint16_t sp = uint16_t(save.sp - 0x40);
    sp = uint16_t(sp - 2);
    m.ram[sp & 0x1fff] = 0, m.ram[(sp + 1) & 0x1fff] = 0;
    m.z.sp = sp;
    m.z.pc = uint16_t(0x8000 | (sym::rom_audioEngine_update & 0x3fff));
    m.z.iff1 = m.z.iff2 = 0;
    m.z.halted = 0;
    for (int k = 0; k < 200000 && m.z.pc != 0; k++) z80_step(m.z);
    const uint64_t cyc = m.z.cyc;
    m.z = save;
    m.z.cyc = cyc;
    m.bank[2] = b2;
    m.map();
}
void held(sms::Machine& mm, uint64_t until) {
    if (g_sound_tick) g_sound_tick = false, run_audio(mm);
    mm.z.cyc = std::max(mm.z.cyc, until);
}

constexpr int kSlotTiles = 16;
constexpr int kItemTile = 4 * kSlotTiles + 3 * kSlotTiles;
constexpr int kGhostTile = kItemTile + 28;
constexpr int kIconTile = kGhostTile + 14;
constexpr int kMagicTile = kIconTile + 8;
constexpr int kDotTile = kMagicTile + 15;
constexpr int kLives = 5;
constexpr int kDigitTile = kDotTile + 4;
constexpr int kPipTile = kDigitTile + 10;
constexpr int kGloveTile = kItemTile + 7;
constexpr int kGloveLeftTile = kDigitTile + 7;
constexpr float kGravity = 0.25f;
constexpr int kWarn = 120;
constexpr int kBraceletTime = 720;
constexpr int kItemLife = 480;
constexpr int kBoxBack = 720;
constexpr int kEnter = 50;
constexpr int kEnterGap = 12;
constexpr int kCountdown = 3 * 60;
constexpr int kGoShown = 45;
constexpr int kRideHp = 3;
constexpr float kShotUp = 23.f;
constexpr int kBraceletShotLife = 40;
constexpr int kBraceletCool = 26;

uint8_t rd(const std::vector<uint8_t>& r, uint32_t o) { return o < r.size() ? r[o] : 0; }
uint16_t rd16(const std::vector<uint8_t>& r, uint32_t o) { return uint16_t(rd(r, o) | rd(r, o + 1) << 8); }

const uint8_t kSuit[4] = {0x00, 0x38, 0x0c, 0x0f};

}

uint32_t Arena::rand() {
    rnd_ ^= rnd_ << 13;
    rnd_ ^= rnd_ >> 17;
    rnd_ ^= rnd_ << 5;
    return rnd_;
}

const char* const Arena::kStageNames[Arena::kStages] = {"ANY",       "MT ETERNAL", "NAMUI",       "MT KAVE", "BLAKWOODS",
                                                         "BINGOO",    "NIBANA",     "LAKE FATHOM", "CASTLE"};

int Arena::stage_kind(int level) {
    switch (level) {
    case 2: return 1;
    case 6: return 2;
    case 7: return 3;
    case 8: return 4;
    case 10: return 5;
    case 15: return 6;
    case 3: case 5: case 9: return 7;
    case 11: case 16: return 8;
    default: return 0;
    }
}

int Arena::team_of(int i) const {
    switch (teams) {
    case 1: return i / 2;
    case 2: return i % 2;
    case 3: return i == 0 || i == 3 ? 0 : 1;
    default: return i;
    }
}

std::string Arena::winner_text(int w) const {
    if (w < 0) return tr::DRAW;
    if (!teams) return tr::fill(tr::P_WINS, {{"n", std::to_string(w + 1)}});
    std::string s;
    for (int j = 0; j < 4; j++)
        if (f_[j].who != Who::Off && (j == w || mates(j, w))) s += (s.empty() ? "P" : "+P") + std::to_string(j + 1);
    return tr::fill(tr::TEAM_WIN, {{"who", s}});
}

std::string Arena::clock() const {
    if (time_limit <= 0) return "";
    const int s = (std::max(0, round_t_) + 59) / 60;
    char b[16];
    snprintf(b, sizeof b, "%d:%02d", s / 60, s % 60);
    return b;
}

std::string Arena::shot_aim(int i) const {
    const Fighter& p = f_[i];
    int bj = -1;
    float bd = 1e9f;
    for (int j = 0; j < 4; j++)
        if (j != i && !mates(i, j) && f_[j].who != Who::Off && !f_[j].dead && f_[j].stocks > 0) {
            const float d = std::fabs(f_[j].x - p.x) + 2 * std::fabs(f_[j].y - p.y);
            if (d < bd) bd = d, bj = j;
        }
    if (bj < 0) return std::string();
    char b[64];
    snprintf(b, sizeof b, " (P%d %.0f along, %.0f down, %s)", bj + 1, double((f_[bj].x - p.x) * (p.right ? 1.f : -1.f)), double(f_[bj].y - p.y),
             (f_[bj].x > p.x) == p.right ? "facing" : "away");
    return b;
}

bool Arena::begin(sms::Machine& m, const std::vector<uint8_t>& pristine, uint32_t seed, const Who who[4], std::string* err) {
    on_ = false;
    begun_++;
    if (!getenv("AK_ARENA_FLASH_OLD")) std::memset(flash_mask_, 0, sizeof flash_mask_), std::memset(flash_ci_, 0, sizeof flash_ci_);
    if (stage > 0)
        for (int k = 0; k < 4096 && stage_kind(miracle::arena_level(seed)) != stage; k++) seed++;
    seed_ = seed;
    rnd_ = seed * 2654435761u + 12345u;
    if (!rnd_) rnd_ = 1;
    if (&pristine != &base_) base_ = pristine, std::memset(wins_, 0, sizeof wins_), match_over_ = quit_ = false, match_winner_ = -1;
    if (&pristine != &base_) for (Stats& st : stats_) st = Stats{};
    if (&pristine != &base_) {
        int deck[3] = {kBrawler, kSneak, kRunner};
        uint32_t z = seed * 2246822519u + 3266489917u;
        for (int k = 2; k > 0; k--) std::swap(deck[k], deck[(z >> 8) % uint32_t(k + 1)]), z = z * 1664525u + 1013904223u;
        int n = 0;
        for (int i = 0; i < 4; i++) persona_[i] = who[i] == Who::Cpu ? (n < 3 ? deck[n++] : kAllRounder) : kAllRounder;
        if (const char* e = getenv("AK_PERSONA"))
            for (int i = 0; i < 4 && e[i]; i++) persona_[i] = e[i] == 'B' ? kBrawler : e[i] == 'S' ? kSneak : e[i] == 'R' ? kRunner : kAllRounder;
        if (log)
            for (int i = 0; i < 4; i++)
                if (who[i] == Who::Cpu) fprintf(stderr, "arena: P%d plays as %s\n", i + 1, (const char*[]){"an all-rounder", "a brawler", "a sneak", "a runner"}[persona_[i]]);
    }
    if (getenv("AK_CROWN")) wins_[0] = std::max(wins_[0], 1);
    if (const char* e = getenv("AK_WINS"))
        for (int i = 0; i < 4 && *e; i++) {
            wins_[i] = atoi(e);
            while (*e && *e != ',') e++;
            if (*e) e++;
        }
    rom_ = base_;
    miracle::Stage st;
    miracle::arena_narrow = narrow ? 1 : 0;
    if (!miracle::make_stage(rom_, seed, int(seed % 7), &st, err, true)) return false;
    level_ = st.level;
    if (m.run_cpu != held) cpu_ = m.run_cpu;
    m.run_cpu = cpu_;
    {
        const uint32_t at = sym::rom__DATA_B127_;
        if (at + 71 < rom_.size() && rom_[at + 34] == 0x14 && rom_[at + 35] == rom_[at] && rom_[at + 70] == 0xf0 && rom_[at + 71] == 0x10)
            rom_[at + 35] = 0xf0, rom_[at + 36] = 0x10, rom_[at + 19] = 0xf0, rom_[at + 20] = 0x10;
    }
    std::copy(rom_.begin(), rom_.end(), m.rom.begin());
    m.map();
    m.reset();
    int stood = 0;
    for (int f = 0; f < 3000 && stood < 40; f++) {
        uint8_t pad = 0;
        if ((f >= 200 && f < 205) || (f >= 400 && f < 405)) pad = sms::kB1;
        if (f >= 600 && f < 605) pad = sms::kB2;
        m.pad[0] = pad;
        m.pad[1] = 0;
        m.pause = false;
        const uint8_t gs = m.ram[sym::v_gameState & 0x1fff];
        if ((gs & 0x0f) == 3) m.ram[sym::v_level & 0x1fff] = uint8_t(level_);
        m.unseen = stood < 39 && f < 2999;
        m.run_frame();
        m.audio.clear();
        if (m.ram[sym::v_gameState & 0x1fff] == 0x8a) stood++;
    }
    m.unseen = false;
    if (stood < 40) {
        if (err) *err = tr::SAY_ARENA_FAILED;
        return false;
    }
    m.run_cpu = held;
    m.psg.reset();
    sounds_.clear();
    {
        const int lv = m.ram[sym::v_level & 0x1fff];
        const uint8_t song = lv >= 1 && !getenv("AK_NO_MUSIC") ? rd(rom_, uint32_t(sym::rom_levelSongs - 1 + uint32_t(lv))) : 0;
        if (getenv("AK_NO_COUNTDOWN")) g_sound_req = song, song_ = 0, level_song_ = song;
        else g_sound_req = 0xb4, song_ = song, level_song_ = 0;
        resume_song_ = false;
    }
    g_sound_tick = false;
    m.audio.clear();
    for (int i = 0; i < 32 * 30; i++) m.ram[(sym::v_entities + i) & 0x1fff] = 0;
    std::memset(solid_, 0, sizeof solid_);
    std::memset(brk_, 0, sizeof brk_);
    skim_ = float(st.floor_y);
    std::memcpy(box_words_, st.box_words, sizeof box_words_);
    boxes_.clear();
    intact_.clear();
    {
        const uint16_t nt = m.vdp.name_base();
        const int hs = m.vdp.reg[8], vs = m.vdp.reg[9];
        for (int r = 0; r < 28; r += 2)
            for (int c = 0; c < 32; c += 2) {
                const uint16_t a = uint16_t(nt + 2 * (r * 32 + c));
                const uint16_t w0 = uint16_t(m.vdp.vram[a & 0x3fff] | m.vdp.vram[(a + 1) & 0x3fff] << 8);
                const uint16_t w1 = uint16_t(m.vdp.vram[(a + 2) & 0x3fff] | m.vdp.vram[(a + 3) & 0x3fff] << 8);
                for (int k = 0; k < 3; k++)
                    if (w0 == box_words_[k][0] && w1 == box_words_[k][1])
                        intact_.push_back({float(((c * 8 + hs) & 255)) + 8, float(((r * 8 - vs) % 224 + 224) % 224) + 8, k});
            }
        ghost_next_ = 0;
    }
    for (int r = 0; r < 24 && r * st.cols8 < int(st.solid8.size()); r++)
        for (int c = 0; c < kW && c < st.cols8; c++) solid_[r][c] = st.solid8[size_t(r) * size_t(st.cols8) + size_t(c)];
    if (const char* fn = std::getenv("AK_SOLID_DUMP")) {
        if (FILE* fo = fopen(fn, "w")) {
            for (int r = 0; r < 24; r++) {
                for (int c = 0; c < kW; c++) fputc(solid_[r][c] ? (brk_[r][c] ? 'b' : '#') : '.', fo);
                fputc('\n', fo);
            }
            fclose(fo);
        }
    }
    castle_ = st.castle;
    water_level_ = st.water;
    if (log && water_level_) fprintf(stderr, "arena: under water (%d)\n", water_level_);
    std::memcpy(open_words_, st.open_words, sizeof open_words_);
    std::memset(deadly_, 0, sizeof deadly_);
    traps_.clear();
    shower_c0_ = shower_c1_ = -1, shower_state_ = 0, shower_t_ = 420 + int(rand() % 300), shower_snd_ = false;
    std::memset(water_, 0, sizeof water_);
    std::memcpy(water_words_, st.water_words, sizeof water_words_);
    std::memcpy(chain_words_, st.chain_words, sizeof chain_words_);
    std::memcpy(head_words_, st.head_words, sizeof head_words_);
    crushers_.clear();
    trap_c0_ = st.trap_c0, trap_w_ = st.trap_w, trap_r_ = st.trap_r, trap_state_ = 0, trap_t_ = 0, trap_n_ = 0;
    if (log && trap_c0_ >= 0) fprintf(stderr, "arena: a trapdoor (block columns %d-%d, row %d), its button at column %d\n", trap_c0_, trap_c0_ + trap_w_ - 1, trap_r_, st.button_c);
    button_x_ = st.button_c >= 0 ? float(kOx + 16 * st.button_c) : -1000.f, button_y_ = float(16 * st.button_r);
    trap_words_.clear(), trap_solid_.clear();
    if (trap_c0_ >= 0)
        for (int r = 2 * trap_r_; r < 24; r++)
            for (int c = 2 * trap_c0_; c < 2 * (trap_c0_ + trap_w_); c++) {
                uint16_t w = 0;
                nt_word(m, r, c, &w, false);
                trap_words_.push_back(w);
                trap_solid_.push_back(c < kW ? solid_[r][c] : 0);
            }
    {
        const int SC = st.cols8 / 2, R = SC > 0 ? int(st.blocks.size()) / SC : 0;
        for (int r = 0; r < R; r++)
            for (int c = 0; c < SC; c++) {
                const int b = st.blocks[size_t(r * SC + c)];
                const bool deadly = (b == 0x54 && castle_ == 16) || (b == 0xe6 && castle_ == 11) || ((b == 0xbe || b == 0xbf) && level_ == 7) ||
                                    ((b == 0xdf || b == 0xe0) && level_ == 8);
                if (deadly)
                    for (int k = 0; k < 4; k++)
                        if (2 * r + k / 2 < 24 && 2 * c + k % 2 < kW) deadly_[2 * r + k / 2][2 * c + k % 2] = 1;
                if (!castle_) continue;
                if (b == 8) traps_.push_back({float(kOx + 16 * c), float(16 * r), 0});
                if (b == 0xe5 && castle_ == 11 && r == 1) {
                    crushers_.push_back({c, 1, 0, 120 + int(rand() % 240)});
                    int fr = 2;
                    while (fr < R && !st.solid8[size_t(2 * fr) * size_t(st.cols8) + size_t(2 * c)]) fr++;
                    if (c < kW / 2) floor_row_[c] = fr;
                }
                if (false)
                    for (int k = 0; k < 4; k++)
                        if (2 * r + k / 2 < 24 && 2 * c + k % 2 < kW) deadly_[2 * r + k / 2][2 * c + k % 2] = 1;
                if (b == 0x59 && castle_ == 16) {
                    if (shower_c0_ < 0) shower_c0_ = 2 * c, shower_r0_ = 2 * r + 2;
                    shower_c1_ = 2 * c + 1;
                    for (int rr = r - 1; rr >= 0; rr--) put_block(m, rr, c, st.pipe_words);
                }
            }
    }
    {
        const uint16_t nt = m.vdp.name_base();
        const int hs = m.vdp.reg[8], vs = m.vdp.reg[9];
        int differ = 0;
        for (int r = 0; r < 28; r++)
            for (int c = 0; c < 32; c++) {
                const uint16_t w = uint16_t(m.vdp.vram[(nt + 2 * (r * 32 + c)) & 0x3fff] | m.vdp.vram[(nt + 2 * (r * 32 + c) + 1) & 0x3fff] << 8);
                const int sx = ((c * 8 + hs) & 255) / 8, sy = ((r * 8 - vs) % 224 + 224) % 224 / 8;
                if (sy < 24 && sx > 0 && solid_[sy][sx - kOx / 8] != ((w & 0x8000) ? 1 : 0)) differ++;
                if (sy < 24) brk_[sy][sx - kOx / 8] = (w >> 14) == 3;
            }
        if (differ && log) fprintf(stderr, "arena: %d tiles' solidity differ from the name table (scroll %d,%d)\n", differ, hs, vs);
        if (getenv("AK_EDGE_CHECK")) {
            const uint16_t sp0 = 0;
            (void)sp0;
            int bad = 0;
            auto tile_at = [&](int r, int sx) {
                const int nc = ((sx * 8 - hs) & 255) / 8, nr = ((r * 8 + vs) % 224) / 8;
                const uint16_t a = uint16_t(nt + 2 * (nr * 32 + nc));
                return int(uint16_t(m.vdp.vram[a & 0x3fff] | m.vdp.vram[(a + 1) & 0x3fff] << 8) & 0x1ff);
            };
            std::set<int> open_tiles;
            for (int r = 1; r + 1 < 24; r++)
                for (int sx = 1; sx < 31; sx++) {
                    const int c = sx + (-kOx) / 8;
                    bool any = false;
                    for (int dr = -1; dr <= 1; dr++)
                        for (int dc = -1; dc <= 1; dc++) any |= solid_[r + dr][c + dc] != 0;
                    if (!any) open_tiles.insert(tile_at(r, sx));
                }
            for (int r = 1; r < 24; r++)
                for (int sx = 0; sx < 32; sx++) {
                    const int c = sx + (-kOx) / 8;
                    if (c < 1 || c + 1 >= kW || solid_[r][c] || deadly_[r][c]) continue;
                    if (!(solid_[r][c - 1] || solid_[r][c + 1] || (r + 1 < 24 && solid_[r + 1][c]))) continue;
                    const int tile = tile_at(r, sx);
                    int px = 0;
                    for (int k = 0; k < 32; k++) px += m.vdp.vram[(tile * 32 + k) & 0x3fff] != 0;
                    if (px > 8 && !open_tiles.count(tile) && !solid_[r - 1][c]) {
                        bad++;
                        fprintf(stderr, "edge check: drawn, not solid at %d,%d (tile %03x, %d pixels), solid beside %s%s%s\n", sx * 8, r * 8, tile, px,
                                solid_[r][c - 1] ? "left" : "", solid_[r][c + 1] ? " right" : "", r + 1 < 24 && solid_[r + 1][c] ? " below" : "");
                    }
                }
            fprintf(stderr, "edge check: %d\n", bad);
        }
    }
    for (int i = 0; i < 16; i++) level_spr_pal_[i] = m.vdp.cram[16 + i];
    int best = -1000;
    for (int i = 1; i < 8; i++) {
        const int c = m.vdp.cram[16 + i], r = c & 3, g = (c >> 2) & 3, b = (c >> 4) & 3;
        const int sc = r * 3 - g * 2 - b * 2;
        if (sc > best) best = sc, suit_ = i;
    }
    for (int p = 1; p < 4; p++) m.vdp.cram[16 + 7 + p] = kSuit[p];
    suit_col_[0] = suit_ >= 0 ? m.vdp.cram[16 + suit_] : 0;
    for (int p = 1; p < 4; p++) suit_col_[p] = kSuit[p];
    m.vdp.cram[16 + 11] = 0x2a;
    const uint16_t st0 = m.vdp.sprite_tiles();
    level_tiles_.assign(256 * 32, 0);
    for (int k = 0; k < 256 * 32; k++) level_tiles_[size_t(k)] = m.vdp.vram[(st0 + k) & 0x3fff];

    auto put_tiles = [&](uint32_t from, int n, int at) {
        for (int i = 0; i < n * 32; i++) m.vdp.vram[(st0 + at * 32 + i) & 0x3fff] = rd(rom_, from + uint32_t(i));
    };
    put_tiles(sym::rom__DATA_1F0A9_, 3, kItemTile);
    put_tiles(sym::rom_tiles_moneyBags, 4, kItemTile + 3);
    put_tiles(sym::rom__DATA_1DB29_, 1, kItemTile + 11);
    put_tiles(sym::rom_tiles_alexStates, 3, kItemTile + 12);
    for (int i = 0; i < 32; i++) {
        uint8_t b = rd(rom_, sym::rom__DATA_170F1_ + uint32_t(i)), r = 0;
        for (int k = 0; k < 8; k++) r = uint8_t(r | (((b >> k) & 1) << (7 - k)));
        m.vdp.vram[(st0 + (kItemTile + 15) * 32 + i) & 0x3fff] = r;
    }
    put_tiles(sym::rom__DATA_17191_, 4, kItemTile + 16);
    put_tiles(sym::rom__DATA_1C3A9_, 1, kItemTile + 20);
    for (int i = 0; i < 32; i++) {
        uint8_t b = rd(rom_, sym::rom__DATA_1C3A9_ + uint32_t(i)), r = 0;
        for (int k = 0; k < 8; k++) r = uint8_t(r | (((b >> k) & 1) << (7 - k)));
        m.vdp.vram[(st0 + (kItemTile + 21) * 32 + i) & 0x3fff] = r;
    }
    for (int i = 0; i < 6 * 32; i++) m.vdp.vram[(st0 + (kItemTile + 22) * 32 + i) & 0x3fff] = m.vdp.vram[(st0 + 0x3e * 32 + i) & 0x3fff];
    put_tiles(sym::rom__DATA_1EFC9_, 7, kGhostTile);
    put_tiles(sym::rom_tiles_alexStates + 3 * 32, 4, kIconTile);
    put_tiles(sym::rom_tiles_alexStates + 11 * 32, 4, kIconTile + 4);
    put_tiles(sym::rom_tiles_magicCapsules, 14, kMagicTile);
    for (int i = 0; i < 32; i++) {
        uint8_t b = rd(rom_, sym::rom_tiles_magicCapsules + 2 * 32 + uint32_t(i)), r = 0;
        for (int k = 0; k < 8; k++) r = uint8_t(r | (((b >> k) & 1) << (7 - k)));
        m.vdp.vram[(st0 + (kMagicTile + 14) * 32 + i) & 0x3fff] = r;
    }
    {
        auto dist = [](uint8_t a, uint8_t b) {
            int d = 0;
            for (int sh = 0; sh < 6; sh += 2) {
                const int x = ((a >> sh) & 3) - ((b >> sh) & 3);
                d += x * x;
            }
            return d;
        };
        uint8_t map[16] = {};
        for (int c = 1; c < 16; c++) {
            const uint8_t want = rd(rom_, sym::rom_pauseMenuPalette + 16 + uint32_t(c));
            int bi = 1, bd = 1 << 30;
            for (int i = 1; i < 16; i++) {
                if (i == suit_ || (i >= 8 && i <= 10)) continue;
                const int d = dist(want, m.vdp.cram[16 + i]);
                if (d < bd) bd = d, bi = i;
            }
            map[c] = uint8_t(bi);
        }
        for (int t = kMagicTile; t < kMagicTile + 15; t++)
            for (int row = 0; row < 8; row++) {
                uint8_t* q = &m.vdp.vram[(st0 + t * 32 + row * 4) & 0x3fff];
                uint8_t o[4] = {0, 0, 0, 0};
                for (int x = 0; x < 8; x++) {
                    const int bit = 7 - x;
                    int c = 0;
                    for (int pl = 0; pl < 4; pl++) c |= ((q[pl] >> bit) & 1) << pl;
                    if (c) c = map[c];
                    for (int pl = 0; pl < 4; pl++) o[pl] |= uint8_t(((c >> pl) & 1) << bit);
                }
                for (int pl = 0; pl < 4; pl++) q[pl] = o[pl];
            }
    }
    for (int i = 0; i < 7 * 32; i++) {
        uint8_t b = rd(rom_, sym::rom__DATA_1EFC9_ + uint32_t(i)), r = 0;
        for (int k = 0; k < 8; k++) r = uint8_t(r | (((b >> k) & 1) << (7 - k)));
        m.vdp.vram[(st0 + (kGhostTile + 7) * 32 + i) & 0x3fff] = r;
    }
    {
        int dark = 1, lo = 1000;
        for (int i = 1; i < 16; i++) {
            const int c = m.vdp.cram[16 + i], v = (c & 3) + ((c >> 2) & 3) + ((c >> 4) & 3);
            if (v < lo) lo = v, dark = i;
        }
        dot_dark_ = dark;
        for (int pl = 0; pl < 4; pl++) dot_alt_[pl] = false, write_dot(m, pl, pl == 0 ? std::max(1, suit_) : 7 + pl);
    }
    {
        int dark = 1, lo = 1000, white = 1, hi = -1;
        for (int i = 1; i < 16; i++) {
            const int c = m.vdp.cram[16 + i], v = (c & 3) + ((c >> 2) & 3) + ((c >> 4) & 3);
            if (v < lo) lo = v, dark = i;
            if (v > hi) hi = v, white = i;
        }
        auto put = [&](int tile, const uint8_t* rows, int colour) {
            for (int row = 0; row < 8; row++) {
                const uint8_t g = rows[row];
                uint8_t ring = uint8_t((g << 1) | (g >> 1) | (row > 0 ? rows[row - 1] : 0) | (row < 7 ? rows[row + 1] : 0));
                ring = uint8_t(ring & ~g);
                uint8_t planes[4] = {};
                for (int x = 0; x < 8; x++) {
                    const int bit = 7 - x;
                    const int c = ((g >> bit) & 1) ? colour : ((ring >> bit) & 1) ? dark : 0;
                    for (int b = 0; b < 4; b++) planes[b] = uint8_t(planes[b] | (((c >> b) & 1) << bit));
                }
                for (int b = 0; b < 4; b++) m.vdp.vram[(st0 + tile * 32 + row * 4 + b) & 0x3fff] = planes[b];
            }
        };
        for (int d = 0; d < 10; d++) {
            uint8_t rows[8];
            for (int k = 0; k < 8; k++) rows[k] = rd(rom_, sym::rom_tiles_numbers + uint32_t(d * 8 + k));
            put(kDigitTile + d, rows, white);
        }
        const uint8_t pip[8] = {0x00, 0x18, 0x3c, 0x3c, 0x18, 0x00, 0x00, 0x00};
        put(kPipTile, pip, white);
    }
    if (hud_style == 0) load_crown(m, false);
    load_glove(m);
    if (getenv("AK_DIG_BOX")) dig_walls(m);
    int n = 0;
    for (int i = 0; i < 4; i++) {
        f_[i] = Fighter{};
        f_[i].who = who[i];
        f_[i].stocks = std::clamp(lives, 1, 9);
        if (who[i] != Who::Off) n++;
    }
    if (n < 2) {
        if (err) *err = tr::SAY_TWO_PLAYERS;
        return false;
    }
    {
        std::vector<std::pair<float, float>>& spots = spots_;
        spots.clear();
        for (int x = -24; x <= 280; x += 4)
            for (int r = 4; r < 24; r++) {
                const float y = float(r * 8);
                bool ok = solid_at(float(x), y) && solid_at(float(x) - 5, y) && solid_at(float(x) + 5, y);
                for (int up = 1; ok && up <= 3; up++)
                    ok = !solid_at(float(x), y - 8.f * float(up)) && !solid_at(float(x) - 5, y - 8.f * float(up)) && !solid_at(float(x) + 5, y - 8.f * float(up));
                ok = ok && !spike_at(float(x), y - 1) && !spike_at(float(x), y + 1);
                if (ok) spots.push_back({float(x), y});
            }
        filter_spots();
        std::vector<int> ins;
        for (int i = 0; i < 4; i++)
            if (f_[i].who != Who::Off) ins.push_back(i);
        float x0 = 1e9f, x1 = -1e9f;
        for (auto& s : spots) x0 = std::min(x0, s.first), x1 = std::max(x1, s.first);
        std::vector<std::pair<float, float>> taken;
        for (size_t k = 0; k < ins.size(); k++) {
            const int i = ins[k];
            respawn(i);
            Fighter& p = f_[i];
            if (!spots.empty()) {
                const float tx = x0 + (float(k) + 0.5f) * (x1 - x0) / float(ins.size());
                const std::pair<float, float>* best = nullptr;
                float bd = 1e9f;
                for (auto& s : spots) {
                    bool near = false;
                    for (auto& t : taken) near |= std::hypot(t.first - s.first, t.second - s.second) < 40;
                    const float d = std::fabs(s.first - tx) - s.second * 0.01f;
                    if (!near && d < bd) bd = d, best = &s;
                }
                if (best) p.x = best->first, p.y = best->second, taken.push_back(*best);
            } else {
                p.x = 128 + (float(i) - 1.5f) * 22.f;
            }
            p.right = p.x < 128;
            p.ground = true;
            p.enter = kEnter + int(k) * kEnterGap;
            p.safe = 60, p.fresh = 60;
            if (!getenv("AK_NO_COUNTDOWN")) p.safe = 0;
        }
    }
    things_.clear();
    if (start_ride) f_[0].ride = start_ride, f_[0].ride_t = 100000, f_[0].ride_hp = kRideHp;
    if (const char* e = getenv("AK_ARENA_P1"))
        f_[0].x = float(atof(e)), f_[0].y = strchr(e, ',') ? float(atof(strchr(e, ',') + 1)) : f_[0].y;
    if (const char* e = getenv("AK_ARENA_BRACELET"))
        if (atoi(e) >= 1 && atoi(e) <= 4) f_[atoi(e) - 1].power = 1 << 30;
    if (const char* e = getenv("AK_ARENA_GLOVE"))
        if (atoi(e) >= 1 && atoi(e) <= 4) f_[atoi(e) - 1].glove = 1 << 30;
    if (const char* e = getenv("AK_ARENA_SHIELD"))
        if (atoi(e) >= 1 && atoi(e) <= 4) f_[atoi(e) - 1].shield = 100000;
    if (const char* e = getenv("AK_ARENA_POWDER"))
        if (atoi(e) >= 1 && atoi(e) <= 4) f_[atoi(e) - 1].inv = 100000;
    if (getenv("AK_ARENA_CANE"))
        for (Fighter& q : f_) q.cane = 100000;
    if (high_t0_ >= 0 && log) fprintf(stderr, "arena: high item left as the round ends\n");
    high_t0_ = -1, high_wait_ = 0;
    nav_built_ = false, nav_next_ = -1;
    dig_built_ = false, dig_seen_.clear(), dig_goals_.clear();
    for (DigPlan& q : dig_plan_) q = DigPlan{};
    frame_ = 0, winner_ = -1, over_ = 0, drop_ = 200;
    countdown_ = getenv("AK_NO_COUNTDOWN") ? 0 : kCountdown + kGoShown;
    round_t_ = time_limit * 60;
    lives_t_ = 0, sudden_ = 0;
    if (const char* e = getenv("AK_SUDDEN_AT")) lives_t_ = std::max(0, kSuddenAt - atoi(e) * 60);
    enemies_.clear();
    if (enemies) enemies_begin(m, st.walker, st.bats);
    storm_ = Storm{};
    if (level_ == 10 && !castle_ && !water_level_) storm_begin(m);
    on_ = true;
    return true;
}

void Arena::write_dot(sms::Machine& m, int pl, int colour) {
    static const char* kDot[5] = {".KKK.", "KCCCK", "KCCCK", "KCCCK", ".KKK."};
    const uint16_t st0 = m.vdp.sprite_tiles();
    for (int row = 0; row < 8; row++) {
        uint8_t planes[4] = {};
        for (int x = 0; x < 5 && row < 5; x++) {
            const char ch = kDot[row][x];
            const int c = ch == 'K' ? dot_dark_ : ch == 'C' ? colour : 0;
            for (int b = 0; b < 4; b++) planes[b] = uint8_t(planes[b] | (((c >> b) & 1) << (7 - x)));
        }
        for (int b = 0; b < 4; b++) m.vdp.vram[(st0 + (kDotTile + pl) * 32 + row * 4 + b) & 0x3fff] = planes[b];
    }
}

void Arena::load_crown(sms::Machine& m, bool avoid_p4) {
    crown_avoid_ = avoid_p4;
    const uint16_t st0 = m.vdp.sprite_tiles();
    auto dist = [](uint8_t a, uint8_t b) {
        int d = 0;
        for (int sh = 0; sh < 6; sh += 2) {
            const int x = ((a >> sh) & 3) - ((b >> sh) & 3);
            d += x * x;
        }
        return d;
    };
    uint8_t map[16] = {};
    for (int c = 1; c < 16; c++) {
        const uint8_t want = rd(rom_, sym::rom_pauseMenuPalette + 16 + uint32_t(c));
        int bi = 1, bd = 1 << 30;
        for (int i = 1; i < 16; i++) {
            if (i == suit_ || i == 8 || i == 9) continue;
            if (avoid_p4 && i == 10) continue;
            const int d = dist(want, m.vdp.cram[16 + i]);
            if (d < bd) bd = d, bi = i;
        }
        map[c] = uint8_t(bi);
    }
    for (int t = 0; t < 4; t++)
        for (int row = 0; row < 8; row++) {
            uint8_t o[4] = {0, 0, 0, 0};
            for (int x = 0; x < 8; x++) {
                const int bit = 7 - x;
                int c = 0;
                for (int pl = 0; pl < 4; pl++) c |= ((rd(rom_, sym::rom__DATA_1C449_ + uint32_t(t * 32 + row * 4 + pl)) >> bit) & 1) << pl;
                if (c) c = map[c];
                for (int pl = 0; pl < 4; pl++) o[pl] |= uint8_t(((c >> pl) & 1) << bit);
            }
            for (int pl = 0; pl < 4; pl++) m.vdp.vram[(st0 + (kDigitTile + t) * 32 + row * 4 + pl) & 0x3fff] = o[pl];
        }
}

void Arena::load_glove(sms::Machine& m) {
    const uint32_t desc = sym::rom_alexPunchingRightSpriteDescriptor;
    const int idx = rd(rom_, desc) & 0x7f, n = std::min<int>(rd(rom_, desc + 1), 12);
    int fist = 0, far = -128;
    for (int k = 0; k < n; k++) {
        const int dx = int8_t(rd(rom_, desc + 3 + uint32_t(n) + 2 * uint32_t(k)));
        if (dx > far) far = dx, fist = rd(rom_, desc + 4 + uint32_t(n) + 2 * uint32_t(k));
    }
    const uint32_t set = 0x10000u + (rd16(rom_, 0x10000u + 2 * uint32_t(idx)) & 0x3fffu);
    const uint32_t src = 0x10000u + (rd16(rom_, set + 1 + 2 * uint32_t(fist)) & 0x3fffu);
    int px[8][8];
    for (int row = 0; row < 8; row++)
        for (int x = 0; x < 8; x++) {
            const int bit = 7 - x;
            px[row][x] = ((rd(rom_, src + uint32_t(row) * 3) >> bit) & 1) | ((rd(rom_, src + uint32_t(row) * 3 + 1) >> bit) & 1) << 1 |
                         ((rd(rom_, src + uint32_t(row) * 3 + 2) >> bit) & 1) << 2;
        }
    static const char* const kArt[16] = {
        "....666666......",
        "...63333336.....",
        "..6333333336....",
        ".633333333336...",
        "63333333333336..",
        "63333333333336..",
        "33333333333336..",
        "33333333333336..",
        "33333666633336..",
        "33336333333336..",
        "63363333333336..",
        "63363333333336..",
        ".633633333336...",
        "..6336333336....",
        "...63633336.....",
        "....666666......",
    };
    const int outline = px[0][0], skin = px[1][0];
    int big[16][16];
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) big[y][x] = kArt[y][x] == '6' ? outline : kArt[y][x] == '3' ? skin : 0;
    glove_skin_ = skin, glove_outline_ = outline;
    for (int left = 0; left < 2; left++) {
        auto at = [&](int x, int y) { return x < 0 || x > 15 || y < 0 || y > 15 ? 0 : big[y][left ? 15 - x : x]; };
        auto line = [&](int x, int y) {
            if (at(x, y) != outline) return false;
            return (at(x - 1, y) == skin && at(x + 1, y) == skin) || (at(x, y - 1) == skin && at(x, y + 1) == skin);
        };
        auto edge = [&](int x, int y) { return (at(x, y) == 0 || at(x, y) == outline) && !line(x, y); };
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {
                const int c = at(x, y);
                int code = 0;
                if (c == outline) code = line(x, y) ? 2 : 1;
                else if (c) {
                    code = 4;
                    if (edge(x, y - 1) || edge(x - 1, y)) code = 3;
                    if (edge(x, y + 1) || edge(x + 1, y)) code = 5;
                    if ((edge(x, y + 1) && edge(x + 1, y)) || (edge(x + 1, y + 1) && (edge(x, y + 2) || edge(x + 2, y)))) code = 6;
                    if (line(x, y + 1)) code = 5;
                    if (line(x, y - 1)) code = 3;
                }
                glove16_[left * 4 + (y / 8) * 2 + x / 8][(y % 8) * 8 + x % 8] = uint8_t(code);
            }
    }
    const uint16_t st0 = m.vdp.sprite_tiles();
    for (int left = 0; left < (hud_style == 0 ? 2 : 1); left++)
        for (int t = 0; t < 4; t++)
            for (int row = 0; row < 8; row++) {
                uint8_t o[4] = {0, 0, 0, 0};
                for (int x = 0; x < 8; x++) {
                    const int ax = (t & 1) * 8 + x, sx = left ? 15 - ax : ax, sy = (t >> 1) * 8 + row;
                    const int c = big[sy][sx];
                    for (int pl = 0; pl < 4; pl++) o[pl] |= uint8_t(((c >> pl) & 1) << (7 - x));
                }
                const int tile = (left ? kGloveLeftTile : kGloveTile) + t;
                for (int pl = 0; pl < 4; pl++) m.vdp.vram[(st0 + tile * 32 + row * 4 + pl) & 0x3fff] = o[pl];
            }
}

const uint8_t* Arena::own16(int tile) const {
    if (tile >= kGloveTile && tile < kGloveTile + 4) return glove16_[tile - kGloveTile];
    if (hud_style == 0 && tile >= kGloveLeftTile && tile < kGloveLeftTile + 4) return glove16_[4 + tile - kGloveLeftTile];
    return nullptr;
}

std::string Arena::stat_line(int i, int which) const {
    const Stats& st = stats_[i];
    return which == 0 ? tr::fill(tr::STAT_KO, {{"n", std::to_string(st.ko)}}) : tr::fill(tr::STAT_FALL, {{"n", std::to_string(st.falls)}});
}

std::string Arena::title(int i) const {
    struct T { tr::text name; int Stats::*f; bool good; };
    static const T kT[] = {{tr::T_KO_KING, &Stats::ko, true},          {tr::T_BRACELET_BOSS, &Stats::rings, true}, {tr::T_ZAP_MASTER, &Stats::zaps, true},
                           {tr::T_PIT_PUSHER, &Stats::pushes, true},   {tr::T_BOX_BASHER, &Stats::boxes, true},    {tr::T_ITEM_HOARDER, &Stats::items, true},
                           {tr::T_ROAD_RIDER, &Stats::rides, true},    {tr::T_GHOST_BAIT, &Stats::ghost, false},   {tr::T_PIT_DIVER, &Stats::falls, false}};
    std::string given[4];
    bool used[std::size(kT)] = {};
    bool done[4] = {};
    for (int round = 0; round < 4; round++) {
        int bi = -1, bt = -1;
        float bs = 0;
        for (int j = 0; j < 4; j++) {
            if (done[j] || f_[j].who == Who::Off) continue;
            for (size_t k = 0; k < std::size(kT); k++) {
                if (used[k]) continue;
                int v = stats_[j].*kT[k].f, tot = 0;
                for (int q = 0; q < 4; q++)
                    if (f_[q].who != Who::Off) tot += stats_[q].*kT[k].f;
                if (v <= 0 || tot <= 0) continue;
                const float sc = float(v) / float(tot) + (kT[k].good ? 0.01f * float(v) : 0.f);
                if (sc > bs) bs = sc, bi = j, bt = int(k);
            }
        }
        if (bi < 0) break;
        given[bi] = kT[bt].name, used[bt] = true, done[bi] = true;
    }
    if (given[i].empty()) given[i] = stats_[i].falls == 0 ? tr::T_SURE_FOOTED : tr::T_TRIER;
    return given[i];
}

void Arena::filter_spots() {
    std::vector<std::pair<float, float>>& sp = spots_;
    const size_t total = sp.size();
    if (const char* fn = std::getenv("AK_SOLID_DUMP"))
        if (FILE* fo = fopen(fn, "w")) {
            for (int r = 0; r < 24; r++) {
                for (int c = 0; c < kW; c++) fputc(solid_[r][c] ? (brk_[r][c] ? 'b' : '#') : '.', fo);
                fputc('\n', fo);
            }
            fclose(fo);
        }
    auto free_at = [&](float x, float y) {
        const int c = int(std::floor((x - kOx) / 8)), r = int(std::floor(y / 8));
        if (c < 0 || c >= kW || r >= 24) return true;
        if (r < 0) return true;
        return !solid_[r][c] || brk_[r][c];
    };
    auto body_free = [&](float x, float feet) {
        for (float yy = feet - 2; yy >= feet - 22; yy -= 6)
            for (float xx = x - 5; xx <= x + 5; xx += 5)
                if (!free_at(xx, yy)) return false;
        return true;
    };
    auto under_trap = [&](float x, float y) {
        for (float xx = x - 6; xx <= x + 6; xx += 6)
            for (float yy = y - 9; yy >= 0; yy -= 8) {
                if (spike_at(xx, yy)) return true;
                if (solid_at(xx, yy)) break;
            }
        for (const Crusher& k : crushers_) {
            const float x0 = float(kOx + 16 * k.bc);
            if (x > x0 - 8 && x < x0 + 24) return true;
        }
        if (shower_c0_ >= 0 && x > float(kOx + 8 * shower_c0_) - 8 && x < float(kOx + 8 * (shower_c1_ + 1)) + 8) return true;
        if (trap_c0_ >= 0 && x > float(kOx + 16 * trap_c0_) - 6 && x < float(kOx + 16 * (trap_c0_ + trap_w_)) + 6 &&
            y >= float(16 * trap_r_))
            return true;
        for (const Trap& t : traps_)
            if (x > t.x - 4 && x < t.x + 20 && std::fabs(y - t.y) < 4) return true;
        return false;
    };
    if (getenv("AK_SPOT_WHY"))
        for (auto& q : sp) {
            const float x = q.first, y = q.second;
            bool spk = false;
            for (float xx = x - 6; xx <= x + 6; xx += 6)
                for (float yy = y - 9; yy >= 0; yy -= 8) {
                    if (spike_at(xx, yy)) spk = true;
                    if (solid_at(xx, yy)) break;
                }
            if (under_trap(x, y)) fprintf(stderr, "why %.0f,%.0f: spikes %d crushers %zu shower %d trapdoor %d\n", double(x), double(y), spk, crushers_.size(), shower_c0_, trap_c0_);
        }
    const size_t n = sp.size();
    std::vector<std::vector<int>> next(n);
    for (size_t a = 0; a < n; a++) {
        const float x = sp[a].first, y = sp[a].second;
        for (size_t b = 0; b < n; b++) {
            if (a == b) continue;
            const float x2 = sp[b].first, y2 = sp[b].second, dx = x2 - x, dy = y2 - y;
            bool way = false;
            if (dy == 0 && std::fabs(dx) <= 4) way = true;
            else if (dy > 0 && std::fabs(dx) <= 16) {
                way = true;
                for (float yy = y; yy <= y2 && way; yy += 4) way = body_free(x2, yy);
            }
            if (!way && dy >= -48 && std::fabs(dx) <= 72) {
                const float top = std::min(y, y2) - 10;
                way = true;
                for (float yy = y; yy >= top && way; yy -= 4) way = body_free(x, yy);
                for (float t = 0; t <= 1.0f && way; t += 0.1f) way = body_free(x + dx * t, top);
                for (float yy = top; yy <= y2 && way; yy += 4) way = body_free(x2, yy);
            }
            if (way) next[a].push_back(int(b));
        }
    }
    std::vector<std::vector<int>> prev(n);
    for (size_t a = 0; a < n; a++)
        for (int b : next[a]) prev[size_t(b)].push_back(int(a));
    auto flood = [&](size_t a, const std::vector<std::vector<int>>& g, std::vector<uint8_t>& seen) {
        std::vector<int> q{int(a)};
        seen[a] = 1;
        while (!q.empty()) {
            const int v = q.back();
            q.pop_back();
            for (int w : g[size_t(v)])
                if (!seen[size_t(w)]) seen[size_t(w)] = 1, q.push_back(w);
        }
    };
    std::vector<int> reach(n, 0);
    int most = 0;
    for (size_t a = 0; a < n; a++) {
        std::vector<uint8_t> fwd(n, 0), back(n, 0);
        flood(a, next, fwd);
        flood(a, prev, back);
        for (size_t b = 0; b < n; b++) reach[a] += fwd[b] | back[b];
        most = std::max(most, reach[a]);
    }
    std::vector<std::pair<float, float>> keep, shut, trap;
    for (size_t a = 0; a < n; a++) {
        if (under_trap(sp[a].first, sp[a].second)) trap.push_back(sp[a]);
        else if (reach[a] * 2 < most) shut.push_back(sp[a]);
        else keep.push_back(sp[a]);
    }
    if (log || getenv("AK_SPOT_CHECK"))
        fprintf(stderr, "arena: spots %zu: kept %zu, under a trap %zu, shut in %zu\n", total, keep.size(), trap.size(), shut.size());
    if (const char* fn = getenv("AK_SPOT_DUMP"))
        if (FILE* fo = fopen(fn, "w")) {
            for (auto& q : keep) fprintf(fo, "keep %.0f %.0f\n", double(q.first), double(q.second));
            for (auto& q : trap) fprintf(fo, "trap %.0f %.0f\n", double(q.first), double(q.second));
            for (auto& q : shut) fprintf(fo, "shut %.0f %.0f\n", double(q.first), double(q.second));
            fclose(fo);
        }
    if (!keep.empty() && !getenv("AK_NO_SPOT_FILTER")) sp = keep;
}

bool Arena::skull_at(float x, float y) const {
    for (const Intact& b : intact_)
        if (b.kind == 2 && std::fabs(b.x - x) <= 8 && std::fabs(b.y - y) <= 8) return true;
    return false;
}

uint8_t Arena::suit_colour(const sms::Machine& m, int i) const {
    const int idx = i == 0 ? suit_ : 7 + i;
    return idx > 0 ? m.vdp.cram[16 + idx] : 0x03;
}

bool Arena::spike_at(float x, float y) const {
    const int c = int(std::floor((x - kOx) / 8)), r = int(std::floor(y / 8));
    if (c < 0 || c >= kW || r < 0 || r >= 24) return false;
    return deadly_[r][c] != 0;
}

bool Arena::in_water(float x, float y) const {
    const int c = int(std::floor((x - kOx) / 8)), r = int(std::floor(y / 8));
    if (c < 0 || c >= kW || r < 0 || r >= 24) return false;
    return water_[r][c] != 0;
}

int Arena::nt_word(sms::Machine& m, int r, int c, uint16_t* w, bool write) {
    const int x = kOx + 8 * c, y = 8 * r;
    if (x < 0 || x >= 256 || y < 0 || y >= 192) return 0;
    const uint16_t nt = m.vdp.name_base();
    const int hs = m.vdp.reg[8], vs = m.vdp.reg[9];
    const int cc = ((x - hs) & 255) / 8, rr = ((y + vs) % 224) / 8;
    const uint16_t a = uint16_t(nt + 2 * (rr * 32 + cc));
    if (write) m.vdp.vram[a & 0x3fff] = uint8_t(*w & 0xff), m.vdp.vram[(a + 1) & 0x3fff] = uint8_t(*w >> 8);
    else *w = uint16_t(m.vdp.vram[a & 0x3fff] | m.vdp.vram[(a + 1) & 0x3fff] << 8);
    return 1;
}

void Arena::put_block(sms::Machine& m, int br, int bc, const uint16_t* words) {
    const int x = kOx + 16 * bc, y = 16 * br;
    if (x < 0 || x >= 256 || y < 0 || y >= 192) return;
    const uint16_t nt = m.vdp.name_base();
    const int hs = m.vdp.reg[8], vs = m.vdp.reg[9];
    const int c = ((x - hs) & 255) / 8, r = ((y + vs) % 224) / 8;
    for (int k = 0; k < 4; k++) {
        const uint16_t a = uint16_t(nt + 2 * ((r + k / 2) * 32 + ((c + k % 2) & 31)));
        m.vdp.vram[a & 0x3fff] = uint8_t(words[k] & 0xff), m.vdp.vram[(a + 1) & 0x3fff] = uint8_t(words[k] >> 8);
    }
}

void Arena::shower_quiet(sms::Machine& m) {
    if (!shower_snd_) return;
    shower_snd_ = false;
    bool queued = false;
    for (size_t i = 0; i < sounds_.size(); i++)
        if (sounds_[i] == 0x9f) sounds_.erase(sounds_.begin() + long(i)), queued = true, i--;
    if (queued) return;
    uint8_t* r = m.ram;
    if (!(r[sym::v_soundEffectsChannels_3_flags & 0x1fff] & 0x80)) return;
    r[sym::v_soundEffectsChannels_3_flags & 0x1fff] = 0;
    r[sym::v_soundSoftwareChannelSevenState & 0x1fff] = 0;
    r[sym::v_soundMusicChannels_3_flags & 0x1fff] = uint8_t(shower_music_[0] & ~0x04);
    r[sym::v_soundMusicChannels_4_flags & 0x1fff] = uint8_t(shower_music_[1] & ~0x04);
    r[sym::v_soundEffectsChannels_2_flags & 0x1fff] &= uint8_t(~0x04);
    m.psg.write(0xdf), m.psg.write(0xff);
    if (getenv("AK_SOUND_TRACE")) fprintf(stderr, "sound f%d (the shower's sound stopped)\n", frame_);
}

void Arena::shower(sms::Machine& m) {
    if (shower_c0_ < 0) return;
    auto bg_word = [&](int r, int c) { return rd16(rom_, sym::rom_backgroundMetatile + 2 * uint32_t((r & 1) * 2 + (c & 1))); };
    static const bool box_old = getenv("AK_SHOWER_BOX_OLD") && atoi(getenv("AK_SHOWER_BOX_OLD")) != 0;
    auto is_water = [](uint16_t w) { return (w & 0xff00) == 0x7000 && ((w & 0xff) == 0x43 || (w & 0xff) == 0x44); };
    auto pour_row = [&](int r, uint16_t tile) {
        for (int c = shower_c0_; c <= shower_c1_; c++) {
            uint16_t w = 0;
            if (!nt_word(m, r, c, &w, false)) continue;
            if (!box_old && water_[r][c] && !is_water(w)) {
                water_[r][c] = 0;
                continue;
            }
            const bool empty = (w & 0xff) == 0 || (w & 0xff) == (bg_word(r, c) & 0xff) || water_[r][c];
            if (!empty) continue;
            if (!water_[r][c]) under_water_[r][c] = w;
            w = uint16_t(0x7000 | tile);
            nt_word(m, r, c, &w, true);
            water_[r][c] = 1;
        }
    };
    switch (shower_state_) {
    case 0:
        if (--shower_t_ <= 0) {
            shower_state_ = 1, shower_t_ = 75;
            static const bool silent = getenv("AK_SHOWER_SILENT") != nullptr;
            if (!silent && over_ == 0 && !match_over_) {
                sound(0x9f), shower_snd_ = true;
                shower_music_[0] = m.ram[sym::v_soundMusicChannels_3_flags & 0x1fff];
                shower_music_[1] = m.ram[sym::v_soundMusicChannels_4_flags & 0x1fff];
            }
        }
        break;
    case 1:
        if (--shower_t_ <= 0) shower_state_ = 2, shower_front_ = shower_r0_ - 1, shower_t_ = 0;
        break;
    case 2:
        if (++shower_t_ % 5 == 0) {
            if (shower_front_ >= shower_r0_) pour_row(shower_front_, 0x43);
            shower_front_++;
            if (shower_front_ < 24) pour_row(shower_front_, 0x44);
            if (shower_front_ >= 23) shower_state_ = 3, shower_t_ = 150, shower_quiet(m);
        }
        break;
    case 3:
        if (--shower_t_ <= 0) shower_state_ = 4, shower_top_ = shower_r0_ - 1, shower_t_ = 0;
        break;
    case 4:
        if (++shower_t_ % 3 == 0) {
            shower_top_++;
            for (int c = shower_c0_; c <= shower_c1_ && shower_top_ < 24; c++)
                if (water_[shower_top_][c]) {
                    uint16_t now = 0;
                    const bool still = box_old || (nt_word(m, shower_top_, c, &now, false) && is_water(now));
                    uint16_t w = under_water_[shower_top_][c];
                    if (still) nt_word(m, shower_top_, c, &w, true);
                    water_[shower_top_][c] = 0;
                }
            if (shower_top_ >= 23) shower_state_ = 0, shower_t_ = 600 + int(rand() % 600);
        }
        break;
    }
}

bool Arena::press_at(float x, float y, int by) {
    if (trap_c0_ < 0 || x < button_x_ || x >= button_x_ + 16 || y < button_y_ || y >= button_y_ + 16) return false;
    if (trap_state_ == 0 || trap_state_ == 3) trap_state_ = 1, trap_t_ = 0, trap_n_ = 0;
    else if (trap_state_ == 2) trap_state_ = 3, trap_t_ = 0, trap_n_ = 0;
    sound(0xa0);
    if (log) fprintf(stderr, "arena f%d: P%d punches the button: the floor %s\n", frame_, by + 1, trap_state_ == 1 ? "opens" : "shuts");
    return true;
}

void Arena::trapdoor(sms::Machine& m) {
    if (trap_c0_ < 0 || trap_state_ == 0) return;
    const int c0 = 2 * trap_c0_, n = 2 * trap_w_, r0 = 2 * trap_r_;
    auto column = [&](int k, bool open) {
        for (int r = r0; r < 24; r++) {
            const size_t i = size_t((r - r0) * n + k);
            uint16_t w = open ? rd16(rom_, sym::rom_backgroundMetatile + 2 * uint32_t((r & 1) * 2 + ((c0 + k) & 1))) : trap_words_[i];
            nt_word(m, r, c0 + k, &w, true);
            if (c0 + k < kW) solid_[r][c0 + k] = open ? 0 : trap_solid_[i];
        }
    };
    if (trap_state_ == 1 && ++trap_t_ % 3 == 0) {
        column(trap_n_++, true);
        if (trap_n_ >= n) trap_state_ = 2, trap_t_ = 240;
    } else if (trap_state_ == 2 && --trap_t_ <= 0) {
        trap_state_ = 3, trap_t_ = 0, trap_n_ = 0;
    } else if (trap_state_ == 3 && ++trap_t_ % 3 == 0) {
        const float x = float(kOx + 8 * (c0 + trap_n_));
        bool someone = false;
        for (int i = 0; i < 4; i++)
            if (f_[i].who != Who::Off && !f_[i].dead && f_[i].x > x - 6 && f_[i].x < x + 14 && f_[i].y > float(8 * r0) + 2) someone = true;
        if (!someone) {
            column(trap_n_++, false);
            if (trap_n_ >= n) trap_state_ = 0;
        }
    }
}

bool Arena::crusher_at(float x, float y) const {
    for (const Crusher& k : crushers_) {
        if (k.state == 0) continue;
        const float x0 = float(kOx + 16 * k.bc), y0 = float(16 * k.head);
        if (x > x0 - 2 && x < x0 + 18 && y > y0 && y < y0 + 16) return true;
    }
    return false;
}

void Arena::crush(sms::Machine& m) {
    uint16_t bg[4];
    for (int k = 0; k < 4; k++) bg[k] = rd16(rom_, sym::rom_backgroundMetatile + 2 * uint32_t(k));
    for (Crusher& k : crushers_) {
        const float cx = float(kOx + 16 * k.bc + 8);
        const int stop = k.bc < kW / 2 ? floor_row_[k.bc] - 1 : 10;
        switch (k.state) {
        case 0:
            if (k.t > 0) k.t--;
            else
                for (int i = 0; i < 4; i++) {
                    const Fighter& p = f_[i];
                    if (p.who != Who::Off && !p.dead && p.stocks > 0 && std::fabs(p.x - cx) < 20 && p.y > 32) {
                        k.state = 1, k.t = 0, sound(0xa0);
                        break;
                    }
                }
            break;
        case 1:
            if (++k.t % 4 == 0) {
                if (k.head >= stop) {
                    k.state = 2, k.t = 40;
                    break;
                }
                put_block(m, k.head, k.bc, chain_words_);
                k.head++;
                put_block(m, k.head, k.bc, head_words_);
            }
            break;
        case 2:
            if (--k.t <= 0) k.state = 3, k.t = 0;
            break;
        case 3:
            if (++k.t % 10 == 0) {
                put_block(m, k.head, k.bc, bg);
                k.head--;
                put_block(m, k.head, k.bc, head_words_);
                if (k.head <= 1) k.state = 0, k.t = 180 + int(rand() % 180);
            }
            break;
        }
    }
}

void Arena::storm_begin(sms::Machine& m) {
    int used = 4 * kSlotTiles;
    for (int t : enemy_tile_) used = std::max(used, t + 1);
    int kAt[7], n = 0;
    for (int slot = 0; slot < 3 && n < 7; slot++)
        for (int k = 12; k < 16 && n < 7; k++) {
            const int t = 4 * kSlotTiles + slot * kSlotTiles + k;
            if (t >= used) kAt[n++] = t;
        }
    if (n < 7) return;
    const uint16_t st0 = m.vdp.sprite_tiles();
    auto dist = [](uint8_t a, uint8_t b) {
        int d = 0;
        for (int sh = 0; sh < 6; sh += 2) {
            const int x = ((a >> sh) & 3) - ((b >> sh) & 3);
            d += x * x;
        }
        return d;
    };
    uint8_t map[16];
    for (int c = 0; c < 16; c++) {
        map[c] = uint8_t(c);
        if (c < 8 || c > 11) continue;
        int bi = 1, bd = 1 << 30;
        for (int i = 1; i < 16; i++) {
            if (i == suit_ || (i >= 8 && i <= 11)) continue;
            const int d = dist(level_spr_pal_[c], m.vdp.cram[16 + i]);
            if (d < bd) bd = d, bi = i;
        }
        map[c] = uint8_t(bi);
    }
    for (int k = 0; k < 7; k++) {
        const uint32_t src = k < 6 ? sym::rom__DATA_1E0C9_ + uint32_t(k * 32) : sym::rom__DATA_1E0A9_;
        storm_tile_[k] = kAt[k];
        for (int row = 0; row < 8; row++) {
            uint8_t o[4] = {0, 0, 0, 0};
            for (int x = 0; x < 8; x++) {
                const int bit = 7 - x;
                int c = 0;
                for (int pl = 0; pl < 4; pl++) c |= ((rd(rom_, src + uint32_t(row * 4 + pl)) >> bit) & 1) << pl;
                c = map[c];
                for (int pl = 0; pl < 4; pl++) o[pl] |= uint8_t(((c >> pl) & 1) << bit);
            }
            for (int pl = 0; pl < 4; pl++) m.vdp.vram[(st0 + kAt[k] * 32 + row * 4 + pl) & 0x3fff] = o[pl];
        }
    }
    storm_.on = true;
    storm_.state = 0, storm_.t = 240 + int(rand() % 240);
    if (log) fprintf(stderr, "arena: Bingoo Lowland's storm\n");
}

void Arena::storm_step() {
    Storm& s = storm_;
    if (!s.on || over_ > 0) return;
    switch (s.state) {
    case 0:
        if (--s.t > 0) break;
        s.vx = rand() % 2 ? 0.6f : -0.6f;
        s.x = s.vx > 0 ? -28.f : 260.f, s.y = 10.f + float(rand() % 12);
        s.state = 1, s.t = 60 + int(rand() % 90), s.strikes = 0;
        break;
    case 1:
        s.x += s.vx;
        if (s.x < -32 || s.x > 264) {
            s.state = 0, s.t = 420 + int(rand() % 480);
            break;
        }
        if (--s.t <= 0 && s.x > 8 && s.x < 224) s.state = 2, s.t = 24;
        break;
    case 2:
        if (--s.t <= 0) {
            const float bx = s.x + 12;
            int n = 0;
            while (n < 22 && s.y + 16 + 8 * n < 192 && !solid_at(bx, s.y + 16 + 8 * n + 4)) n++;
            s.max_len = std::max(n, 1), s.len = 0, s.state = 3, s.t = 0;
            sound(0x9e);
            if (log) fprintf(stderr, "arena f%d: the storm strikes at %.0f, %d tiles down\n", frame_, double(bx), s.max_len);
        }
        break;
    case 3:
        if (++s.t % 2 == 0 && ++s.len >= s.max_len) s.state = 4, s.t = 20;
        break;
    case 4:
        if (--s.t <= 0) s.len = 0, s.state = 1, s.t = 90 + int(rand() % 120), s.strikes++;
        break;
    }
    if (s.state == 0) return;
    const float bx = s.x + 12, top = s.y + 16, bottom = top + 8.f * float(s.len);
    for (int j = 0; j < 4; j++) {
        Fighter& q = f_[j];
        if (q.who == Who::Off || q.dead || q.stocks <= 0) continue;
        const float head = q.y - 22, feet = q.y;
        const bool in_bolt = s.len > 0 && std::fabs(q.x - bx) < 8 && feet > top && head < bottom;
        const bool in_cloud = q.x > s.x - 4 && q.x < s.x + 28 && feet > s.y + 2 && head < s.y + 14;
        if (in_bolt || in_cloud) {
            if (log && q.safe == 0 && q.inv == 0 && q.shield == 0 && q.hurt == 0) fprintf(stderr, "arena f%d: P%d is struck by the lightning\n", frame_, j + 1);
            if (q.hurt == 0) why_ = "lightning", hit(-1, j, 9, q.x >= bx ? 1.f : -1.f), why_ = nullptr;
        }
    }
}

static bool puff_old() {
    static const bool e = getenv("AK_ARENA_PUFF_OLD") != nullptr;
    return e;
}

uint32_t Arena::enemy_anim(const Enemy& e) const {
    if (e.kind == 0) return e.vx < 0 ? sym::rom__DATA_826B_ : sym::rom__DATA_8286_;
    if (e.kind == 1) return sym::rom__DATA_85A6_;
    return sym::rom__DATA_8BBD_;
}

bool Arena::enemy_floor(float want_x, float& x, float& y) const {
    float bd = 1e9f;
    bool found = false;
    for (const auto& s : spots_) {
        if (!solid_at(s.first, s.second + 2) || solid_at(s.first, s.second - 8) || solid_at(s.first, s.second - 16)) continue;
        if (spike_at(s.first, s.second + 2) || in_water(s.first, s.second - 4)) continue;
        const float d = std::fabs(s.first - want_x);
        if (d < bd) bd = d, x = s.first, y = s.second, found = true;
    }
    if (found) return true;
    for (float yy = 188; yy > 16; yy -= 1)
        if (solid_at(want_x, yy) && !solid_at(want_x, yy - 1) && !solid_at(want_x, yy - 16)) {
            x = want_x, y = std::floor(yy);
            return true;
        }
    return false;
}

float Arena::bat_band(float x) const {
    float best = 70, best_hits = 1e9f;
    for (float by = 40; by <= 130; by += 4) {
        float hits = 0;
        for (float dx = -32; dx <= 32; dx += 8)
            for (float dy = -24; dy <= 14; dy += 6) hits += solid_at(x + dx, by + dy) ? 1.f : 0.f;
        const float sc = hits + std::fabs(by - 80) * 0.01f;
        if (sc < best_hits) best_hits = sc, best = by;
    }
    return best;
}

void Arena::enemies_begin(sms::Machine& m, int walker, bool bats) {
    for (int& t : enemy_tile_) t = -1;
    const uint16_t st0 = m.vdp.sprite_tiles();
    int next = 4 * kSlotTiles;
    auto take = [&](uint32_t anim) {
        const int frames = std::min<int>(rd(rom_, anim), 8);
        std::vector<int> need;
        for (int f = 0; f < frames; f++) {
            const uint32_t d = rd16(rom_, anim + 1 + 2 * uint32_t(f));
            const int n = std::min<int>(rd(rom_, d), 8);
            for (int k = 0; k < n; k++) need.push_back(rd(rom_, d + 3 + uint32_t(n) + 2 * uint32_t(k)));
        }
        for (int t : need) {
            bool any = false;
            for (int b = 0; b < 32; b++) any |= level_tiles_[size_t(t * 32 + b)] != 0;
            if (!any) return false;
        }
        for (int t : need) {
            if (enemy_tile_[t] >= 0) continue;
            if (next >= 4 * kSlotTiles + 3 * kSlotTiles) return false;
            enemy_tile_[t] = next;
            for (int b = 0; b < 32; b++) m.vdp.vram[(st0 + next * 32 + b) & 0x3fff] = level_tiles_[size_t(t * 32 + b)];
            next++;
        }
        return true;
    };
    std::vector<int> kinds;
    if (walker == 0 && take(sym::rom__DATA_826B_) && take(sym::rom__DATA_8286_)) kinds.push_back(0);
    if (walker == 1 && take(sym::rom__DATA_85A6_)) kinds.push_back(1);
    if (bats && take(sym::rom__DATA_8BBD_)) kinds.push_back(2);
    if (!kinds.empty() && !puff_old()) take(sym::rom__DATA_8170_);
    if (log) fprintf(stderr, "arena: enemies: %d kinds (walker %d, bats %d), %d tiles\n", int(kinds.size()), walker, bats ? 1 : 0, next - 4 * kSlotTiles);
    for (int k : kinds) {
        const int n = k == 2 ? 2 : 2;
        for (int j = 0; j < n; j++) {
            Enemy e{k, j ? 200.f : 56.f, 0, j ? -0.5f : 0.5f, 0, float(rand() % 100) * 0.06f, 0, 0, 0};
            if (k == 2) {
                e.y = e.base_y = bat_band(e.x), e.vx *= 1.5f;
                for (float dx = 0; dx < 120; dx += 4) {
                    bool ok[2] = {true, true};
                    for (int sgn = 0; sgn < 2; sgn++)
                        for (float yy = e.base_y - 26; yy <= e.base_y + 16 && ok[sgn]; yy += 4) {
                            const float xx = e.x + (sgn ? -dx : dx);
                            ok[sgn] = !solid_at(xx - 6, yy) && !solid_at(xx + 6, yy);
                        }
                    if (ok[0] || ok[1]) {
                        e.x += ok[0] ? dx : -dx;
                        break;
                    }
                }
            } else if (!enemy_floor(e.x, e.x, e.y)) {
                continue;
            }
            enemies_.push_back(e);
        }
    }
}

static bool bike_old() {
    static const bool e = getenv("AK_ARENA_BIKE_OLD") != nullptr;
    return e;
}

void Arena::enemy_gone(Enemy& e) {
    e.gone = 600;
    sound(0x8b);
    if (puff_old()) {
        for (int k = 0; k < 4; k++)
            things_.push_back({23, e.x - 4 + float(k % 2) * 8, e.y - 12 + float(k / 2) * 8, k % 2 ? 1.2f : -1.2f, k / 2 ? -2.f : -3.2f, 24, 40, false});
        return;
    }
    const uint32_t anim = enemy_anim(e);
    const int frames = std::max(1, int(rd(rom_, anim)));
    const uint32_t d = rd16(rom_, anim + 1 + 2 * uint32_t(e.frame % frames));
    const int n = std::min<int>(rd(rom_, d), 8);
    int bottom = 0;
    for (int k = 0; k < n; k++) bottom = std::max(bottom, int(int8_t(rd(rom_, d + 2 + uint32_t(k)))) + 8);
    e.puff_at = frame_, e.puff_x = int(std::lround(e.x)) - 8, e.puff_y = int(std::lround(e.y)) - bottom;
}

void Arena::enemies_step() {
    static const bool check = getenv("AK_ENEMY_CHECK") != nullptr;
    if (check && frame_ % 30 == 0)
        for (const Enemy& e : enemies_)
            if (!e.gone)
                fprintf(stderr, "enemy f%d level %d kind %d at %.0f,%.0f body_in_block %d\n", frame_, level_, e.kind, double(e.x), double(e.y),
                        solid_at(e.x, e.kind == 2 ? e.y - 4 : e.y - 8) ? 1 : 0);
    for (Enemy& e : enemies_) {
        if (e.gone > 0) {
            if (--e.gone == 0 && e.kind != 2) enemy_floor(e.x, e.x, e.y);
            continue;
        }
        const float dir = e.vx > 0 ? 1.f : -1.f;
        if (e.kind == 2) {
            e.phase += 0.05f;
            auto clear = [&](float x) {
                for (float yy = e.base_y - 14 - 12; yy <= e.base_y + 14 + 2; yy += 4)
                    if (solid_at(x - 6, yy) || solid_at(x + 6, yy)) return false;
                return true;
            };
            if (e.x + e.vx < -24 || e.x + e.vx > 280 || !clear(e.x + e.vx + dir * 2)) e.vx = -e.vx;
            else e.x += e.vx;
            e.y = e.base_y + std::sin(e.phase) * 14.f;
        } else {
            if (solid_at(e.x + dir * 9, e.y - 6) || solid_at(e.x + dir * 9, e.y - 14) || !solid_at(e.x + dir * 9, e.y + 2)) e.vx = -e.vx;
            else e.x += e.vx;
        }
        if (++e.t >= (e.kind == 2 ? 8 : 16)) e.t = 0, e.frame++;
        for (int j = 0; j < 4 && e.gone == 0; j++) {
            Fighter& q = f_[j];
            if (q.who == Who::Off || q.dead || q.stocks <= 0) continue;
            if (std::fabs(q.x - e.x) < 10 && std::fabs((q.y - 10) - (e.y - 7)) < 14) {
                if (q.ride == kBike && e.kind != 1 && !bike_old()) {
                    enemy_gone(e);
                    if (log) fprintf(stderr, "arena f%d: P%d runs an enemy down on the bike\n", frame_, j + 1);
                    continue;
                }
                if (log && q.safe == 0 && q.inv == 0 && q.shield == 0) fprintf(stderr, "arena f%d: P%d runs into an enemy\n", frame_, j + 1);
                why_ = "enemy", hit(-1, j, 9, q.x >= e.x ? 1.f : -1.f), why_ = nullptr;
            }
        }
    }
}

bool Arena::solid_at(float x, float y) const {
    const int c = int(std::floor((x - kOx) / 8)), r = int(std::floor(y / 8));
    if (c < 0 || c >= kW || r < 0 || r >= 24) return false;
    return solid_[r][c] != 0;
}

void Arena::respawn(int i) {
    Fighter& p = f_[i];
    p.x = 128, p.y = 8;
    if (!spots_.empty()) {
        std::vector<std::pair<float, const std::pair<float, float>*>> sc;
        for (const auto& s : spots_) {
            if (!solid_at(s.first, s.second + 2) || in_water(s.first, s.second - 4) || crusher_at(s.first, s.second - 12)) continue;
            float d = 1e9f;
            for (int j = 0; j < 4; j++)
                if (j != i && f_[j].who != Who::Off && f_[j].stocks > 0 && !f_[j].dead)
                    d = std::min(d, std::hypot(f_[j].x - s.first, (f_[j].y - s.second) * 1.5f));
            sc.push_back({d, &s});
        }
        if (sc.empty())
            for (const auto& s : spots_) sc.push_back({0.f, &s});
        std::sort(sc.begin(), sc.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        size_t n = 1;
        while (n < sc.size() && n < 4 && sc[n].first > sc[0].first * 0.85f) n++;
        const auto* s = sc[size_t(rand()) % n].second;
        p.x = s->first, p.y = s->second, p.ground = true;
        p.enter = kEnter;
        if (log) fprintf(stderr, "arena f%d: P%d comes in at %.0f,%.0f\n", frame_, i + 1, double(p.x), double(p.y));
    }
    p.vx = p.vy = 0;
    p.right = p.x < 128;
    p.damage = 0;
    if (time_limit > 0) p.stocks = lives;
    p.safe = 120;
    p.fresh = 120;
    p.hurt = p.punch = p.fly = 0;
    p.ride = 0, p.ride_t = 0;
    p.item = 0;
    p.inv = p.shield = p.cane = p.glove = p.fist_t = 0;
    p.launch = 0, p.launch_by = -1;
    p.nav_air = p.nav_drop = false, p.nav_link = -1, p.nav_to = -1, p.nav_fails = 0, p.nav_ign_t = 0;
    p.capsule = 0;
    p.poison = 0;
}

void Arena::hit(int from, int to, float power, float dir, bool push, float throw_k, bool launch) {
    Fighter& t = f_[to];
    if (mates(from, to)) return;
    if (t.safe > 0 || t.dead || t.stocks <= 0 || t.inv > 0 || t.shield > 0) return;
    if (t.launch > 0) return;
    if (push && t.hurt > 0) return;
    if (over_ > 0) return;
    if (from >= 0) t.last_by = from, t.last_at = frame_;
    if (push && from >= 0 && from < 4) stats_[from].pushes++;
    if (log) fprintf(stderr, "arena f%d: P%d %s P%d (%.0f, %d left)\n", frame_, from + 1, push ? "pushes" : "hits", to + 1, power,
                     push ? t.stocks : t.stocks - 1);
    if (launch) {
        if (log) fprintf(stderr, "arena f%d: P%d launches P%d %s with the big fist\n", frame_, from + 1, to + 1, dir > 0 ? "right" : "left");
        t.launch = 1, t.launch_by = from;
        t.ride = 0, t.ride_t = 0, t.thrust = 0;
        t.vx = dir * 9.5f, t.vy = -3.f;
        t.ground = false, t.crouch = false, t.rising = false, t.jump_t = 0;
        t.punch = 0, t.fist_t = 0, t.poison = 0;
        t.right = dir < 0;
        t.hurt = 2;
        if (from >= 0 && from < 4 && f_[from].who == Who::Cpu) f_[from].target = -1;
        sound(0x8b);
        return;
    }
    if (!push) {
        if (t.stocks <= 1) {
            why_ = from >= 0 ? "fight" : why_;
            ko(to, from);
            return;
        }
        life_log(to, from >= 0 ? "fight" : why_);
        t.stocks--;
        t.safe = 150;
        if (from >= 0 && from < 4 && f_[from].who == Who::Cpu) f_[from].target = -1;
        sound(0x8b);
    }
    const float want = (2.6f + power * 0.06f) * throw_k, k = std::min(want, 5.0f);
    t.vx = dir * k;
    t.vy = -k * 0.7f - 1.2f;
    t.fly = std::max(0, int((want - k) * 6));
    t.ground = false;
    t.hurt = 16 + int(k * 2);
    if (power >= 10 && t.ride && t.ride != kCopter) knock(to, "a hard blow", false);
    (void)from;
}

static bool guard_off() {
    static const bool e = getenv("AK_GUARD_OFF") != nullptr;
    return e;
}

static bool fist_old() {
    static const bool e = getenv("AK_FIST_OLD") != nullptr;
    return e;
}

static bool old_push(int frame) {
    static const char* const e = getenv("AK_ARENA_OLD_PUSH");
    return e && (atoi(e) <= 0 || frame < atoi(e));
}

static bool wobble_old() {
    static const bool e = getenv("AK_ARENA_WOBBLE_OLD") != nullptr;
    return e;
}
static bool face_old() {
    static const bool e = wobble_old() || getenv("AK_ARENA_FACE_OLD") != nullptr;
    return e;
}

void Arena::physics(Fighter& p) {
    if (!sim_) {
        static const bool jit = getenv("AK_ARENA_JITTER") != nullptr;
        p.flips = (p.flips << 1) | (p.right != p.right_was ? 1u : 0u);
        p.right_was = p.right;
        const float d = p.x - p.jx;
        p.xflips = (p.xflips << 1) | (std::fabs(d) > 0.2f && std::fabs(p.jd) > 0.2f && d * p.jd < 0 ? 1u : 0u);
        if (std::fabs(d) > 0.2f) p.jd = d;
        p.jx = p.x;
        if (jit && __builtin_popcount(p.xflips & 0xfff) >= 4 && (p.xflips & 1))
            fprintf(stderr, "xjitter f%d P%d x %.1f y %.1f vx %.2f vy %.2f ground %d hurt %d fly %d safe %d ride %d\n", frame_, int(&p - f_) + 1, double(p.x), double(p.y), double(p.vx), double(p.vy), int(p.ground), p.hurt, p.fly, p.safe, p.ride);
        if (jit && __builtin_popcount(p.flips & 0xffffff) >= 4 && (p.flips & 1))
            fprintf(stderr, "jitter f%d P%d x %.1f y %.1f ground %d ride %d punch %d cdir %d\n", frame_, int(&p - f_) + 1, double(p.x), double(p.y), int(p.ground), p.ride, p.punch, p.cdir);
    }
    const bool fly = p.ride == kCopter;
    if (!p.rising) p.vy += fly ? (p.thrust > 0 ? 0.f : 0.125f) : p.fly > 0 ? kGravity * 0.35f : kGravity;
    if (fly) p.vy = std::min(p.vy, 2.0f);
    p.vy = std::min(p.vy, p.hurt > 0 ? 5.5f : 4.0f);
    float nx = p.x + p.vx;
    const float side = p.vx > 0 ? 6.0f : -6.0f;
    if (p.vx != 0 && (solid_at(nx + side, p.y - 4) || solid_at(nx + side, p.crouch ? p.y - 10 : p.y - 18) ||
                      (!p.crouch && !p.ride && solid_at(nx + side, p.y - 23)))) {
        if (p.ride && std::fabs(p.vx) > 0.6f) p.bumped = true, p.bump_x = nx + side, p.bump_y = solid_at(nx + side, p.y - 4) ? p.y - 4 : p.y - 18;
        nx = p.x;
        if (p.hurt > 0 && std::fabs(p.vx) > 2.5f) p.vy = std::min(p.vy, -std::fabs(p.vx) * 0.9f), p.vx = -p.vx * 0.4f;
        else p.vx = 0;
    }
    for (float fs : {-6.f, 6.f})
        if (nx != p.x || p.vx == 0) {
            const float fx = nx + fs, top = std::floor((p.y - 0.5f) / 8) * 8;
            if (solid_at(fx, p.y - 0.5f) && !solid_at(fx, top - 1) && p.y - top <= 4.f && p.vy >= -0.5f &&
                !solid_at(nx, top - 20) && !solid_at(nx + fs, top - 12)) {
                p.y = top;
                if (p.vy > 0) p.vy = 0;
                break;
            }
        }
    p.x = nx;
    float ny = p.y + p.vy;
    p.ground = false;
    if (p.vy >= 0) {
        if ((solid_at(p.x - 6, ny) || solid_at(p.x + 6, ny)) && p.y <= std::floor(ny / 8) * 8 + 0.01f) {
            ny = std::floor(ny / 8) * 8;
            p.vy = 0;
            p.ground = true;
        }
        if (!p.ground && p.ride == kBoat && ny >= skim_) ny = skim_, p.vy = 0, p.ground = true;
    } else {
        const float hy = ny - (fly ? 30 : 24);
        const bool mid = solid_at(p.x, hy), lft = solid_at(p.x - 5, hy), rgt = solid_at(p.x + 5, hy);
        if (!mid && lft != rgt) {
            const float dir = lft ? 1.f : -1.f;
            float moved = 0;
            while (moved < 3 && solid_at(p.x - dir * 5 + dir * moved, hy)) moved += 1;
            if (moved < 3 && !solid_at(p.x + dir * (moved + 6), p.y - 4) && !solid_at(p.x + dir * (moved + 6), p.y - 18)) p.x += dir * moved;
            else p.vy = 0, p.jump_t = 0, ny = p.y;
        } else if (mid || lft || rgt) {
            p.vy = 0, p.jump_t = 0;
            if (fly) p.rotor_hit = true;
            ny = p.y;
        }
    }
    p.y = ny;
    auto in_wall = [&](float x) {
        return solid_at(x, p.y - 4) || solid_at(x, p.crouch ? p.y - 10 : p.y - 18) || (!p.crouch && !p.ride && solid_at(x, p.y - 23));
    };
    for (float sx : {-5.9f, 5.9f})
        if (old_push(frame_)) {
            if ((solid_at(p.x + sx, p.y - 4) || solid_at(p.x + sx, p.y - 12) || solid_at(p.x + sx, p.y - 20)) &&
                !solid_at(p.x - sx, p.y - 4) && !solid_at(p.x - sx, p.y - 12) && !solid_at(p.x - sx, p.y - 20))
                p.x -= sx > 0 ? 2.f : -2.f;
        } else if (in_wall(p.x + sx) && !in_wall(p.x - sx)) p.x -= sx > 0 ? 2.f : -2.f;
}

void Arena::move(int i, Fighter& p, uint8_t pad, uint8_t press) {
    const float top = p.ride == kBike ? 3.0f : p.ride == kBoat ? 2.0f : p.ride == kCopter ? 1.75f : 2.0f;
    const float acc = p.ground ? 0.25f : 0.0625f, fric = p.ground ? 0.125f : 0.03125f;
    const int dir = (p.punch > 0 && p.ground && !p.ride) ? 0 : (pad & sms::kLeft) ? -1 : (pad & sms::kRight) ? 1 : 0;
    if (dir) {
        p.right = dir > 0;
        if (p.vx * float(dir) < 0) p.vx += float(dir) * std::min(acc, std::fabs(p.vx));
        else p.vx = float(dir) * std::min(top, std::fabs(p.vx) + acc);
    } else if (p.vx != 0) {
        p.vx -= (p.vx > 0 ? 1.f : -1.f) * std::min(fric, std::fabs(p.vx));
    }
    p.rising = false;
    if (p.ride == kCopter) {
        if (press & sms::kB2) p.thrust = 7, p.rotor = 2;
        if (p.thrust > 0) p.thrust--, p.vy = std::max(-2.0f, p.vy - 0.25f), p.rising = true;
        else if (p.rotor < 20) p.rotor++;
    } else {
        if ((press & sms::kB2) && p.ground) {
            p.jump_t = 21;
            p.ground = false;
            if (p.who == Who::Human) sound(0x91);
            if (log && p.who == Who::Human) fprintf(stderr, "arena f%d: P%d jumps\n", frame_, i + 1);
        }
        if (p.cane > 0 && !p.ground && (pad & sms::kB2) && p.jump_t == 0) {
            p.vy = std::max(-1.5f, p.vy - 0.3f);
            p.rising = true;
        }
        if (p.jump_t > 0) {
            if (pad & sms::kB2) {
                p.vy = -(2.0f + std::fabs(p.vx) / 4) * (p.ride == kBike ? 1.15f : 1.f);
                p.rising = true;
                p.jump_t--;
            } else {
                p.jump_t = 0;
            }
        }
    }
}

void Arena::control(int i, uint8_t pad) {
    Fighter& p = f_[i];
    const uint8_t press = uint8_t(pad & ~p.prev);
    p.prev = pad;
    if (p.poison > 0) {
        p.poison--;
        p.vx = 0, p.jump_t = 0, p.rising = false;
        return;
    }
    if (p.hurt > 0) {
        p.hurt--;
        if (p.fly > 0) p.fly--, p.hurt = std::max(p.hurt, 2);
        else p.vx *= p.ground ? 0.85f : 0.97f;
        p.jump_t = 0, p.rising = false;
        return;
    }
    if (p.ground && !p.ride && (pad & sms::kDown) && p.punch == 0) p.crouch = true;
    else if (p.crouch && (!(pad & sms::kDown) || !p.ground || p.ride) && !(p.ground && (solid_at(p.x - 4, p.y - 20) || solid_at(p.x + 4, p.y - 20))))
        p.crouch = false;
    if (p.crouch) {
        if (pad & sms::kLeft) p.right = false;
        if (pad & sms::kRight) p.right = true;
        const bool low = p.ground && (solid_at(p.x - 4, p.y - 20) || solid_at(p.x + 4, p.y - 20));
        const int sdir = (pad & sms::kLeft) ? -1 : (pad & sms::kRight) ? 1 : 0;
        if (low && sdir) {
            p.vx = float(sdir) * std::max(1.0f, p.vx * float(sdir));
            p.jump_t = 0, p.rising = false;
            return;
        }
        if (p.vx != 0) p.vx -= (p.vx > 0 ? 1.f : -1.f) * std::min(0.125f, std::fabs(p.vx));
        p.jump_t = 0, p.rising = false;
        return;
    }
    move(i, p, pad, press);
    if ((press & sms::kB1) && p.cool <= 0) {
        if (p.ride == kCopter) {
            things_.push_back({20, p.x + (p.right ? 14.f : -14.f), p.y - (p.ride == kBoat ? 19.f : kShotUp), p.right ? 4.5f : -4.5f, 0, i, 50, false});
            if (log) fprintf(stderr, "arena f%d: P%d shoots %s from the %s at %.0f,%.0f%s\n", frame_, i + 1, p.right ? "right" : "left",
                             p.ride == kBoat ? "boat" : p.ride == kBike ? "motorbike" : "peticopter", p.x, p.y, shot_aim(i).c_str());
            p.cool = 14;
            sound(0xa8);
        } else if (!p.ride && p.shield == 0) {
            p.punch = 10;
            if (log && p.who == Who::Human) fprintf(stderr, "arena f%d: P%d punches\n", frame_, i + 1);
            if (p.glove > 0) p.fist_t = 28;
            if (p.ground) p.vx = 0;
            p.cool = 18;
            if (p.capsule) {
                Thing c{25, p.x + (p.right ? 8.f : -8.f), p.y - 16, p.right ? 1.f : -1.f, -2.f, i, 300, false};
                c.aux = p.capsule;
                things_.push_back(c);
                p.capsule = 0;
            } else if (p.power > 0) {
                things_.push_back({22, p.x + (p.right ? 12.f : -12.f), p.y - kShotUp, p.right ? 4.f : -4.f, 0, i, kBraceletShotLife, false});
                if (log) fprintf(stderr, "arena f%d: P%d fires the bracelet%s\n", frame_, i + 1, shot_aim(i).c_str());
                p.cool = kBraceletCool;
            }
            sound(p.power > 0 ? 0xa4 : 0x8a);
        }
    }
    if ((press & kB3) && p.ride) {
        Thing off{10 + p.ride, p.x, p.y, 0, 0, -1, std::max(120, p.ride_t), false};
        off.ride_t = std::max(1, p.ride_t), off.ride_hp = p.ride_hp;
        things_.push_back(off);
        p.ride = 0;
        p.vy = -3;
    }
}

bool Arena::route(float x, float y, float gx, float gy, float& nx, float& ny, bool& jump) const {
    auto stand = [&](int r, int c) {
        if (r < 1 || r >= 24 || c < 0 || c >= kW || !solid_[r][c] || deadly_[r - 1][c]) return false;
        for (int k = 1; k <= 3; k++)
            if (r - k >= 0 && solid_[r - k][c]) return false;
        return true;
    };
    auto cell = [&](float px, float py, int& r, int& c) {
        for (float ox : {0.f, -4.f, 4.f, -6.f, 6.f}) {
            c = std::clamp(int(std::floor((px + ox - kOx) / 8)), 0, kW - 1);
            r = std::clamp(int((py + 2) / 8), 0, 23);
            for (int k = 0; k < 4 && !stand(r, c); k++) r++;
            if (stand(r, c)) return true;
        }
        return false;
    };
    int r0, c0, r1, c1;
    if (!cell(x, y, r0, c0) || !cell(gx, gy, r1, c1)) return false;
    if (r0 == r1 && c0 == c1) return false;
    static int from[24 * kW];
    static uint8_t how[24 * kW];
    std::fill(from, from + 24 * kW, -1);
    static int q[24 * kW];
    int qh = 0, qt = 0;
    q[qt++] = r0 * kW + c0;
    from[r0 * kW + c0] = r0 * kW + c0;
    const int goal = r1 * kW + c1;
    while (qh < qt && from[goal] < 0) {
        const int u = q[qh++], r = u / kW, c = u % kW;
        auto add = [&](int rr, int cc, uint8_t h) {
            if (!stand(rr, cc) || from[rr * kW + cc] >= 0) return;
            from[rr * kW + cc] = u, how[rr * kW + cc] = h, q[qt++] = rr * kW + cc;
        };
        add(r, c - 1, 0), add(r, c + 1, 0);
        for (int dc = -8; dc <= 8; dc++)
            for (int rr = std::max(1, r - 5); rr < 24; rr++) {
                if (rr == r && std::abs(dc) <= 1) continue;
                if (rr < r && std::abs(dc) > 6) continue;
                if (rr < r) {
                    bool clear = true;
                    for (int k = 1; k <= r - rr + 3 && clear; k++) clear = r - k < 0 || !solid_[r - k][c];
                    if (clear) add(rr, c + dc, 1);
                } else if (rr > r) {
                    if (dc == 0 || c + dc < 0 || c + dc >= kW) continue;
                    bool clear = true;
                    for (int k = std::max(0, r - 3); k < rr && clear; k++) clear = !solid_[k][c + dc];
                    if (clear) add(rr, c + dc, std::abs(dc) <= 2 ? 2 : 1);
                } else {
                    add(rr, c + dc, 1);
                }
            }
    }
    if (from[goal] < 0) return false;
    std::vector<int> path;
    for (int v = goal; v != r0 * kW + c0; v = from[v]) path.push_back(v);
    std::reverse(path.begin(), path.end());
    size_t i = 0;
    while (i + 1 < path.size() && how[path[i]] == 0 && path[i] / kW == r0 && std::abs(path[i] % kW - c0) < 2) i++;
    const int v = path[i];
    nx = float((v % kW) * 8 + kOx + 4), ny = float((v / kW) * 8);
    jump = how[v] == 1;
    return true;
}

bool Arena::nav_stand(int r, int c) const {
    if (r < 4 || r >= 24 || c < 0 || c >= kW || !solid_[r][c] || deadly_[r - 1][c]) return false;
    for (int k = 1; k <= 3; k++)
        if (solid_[r - k][c]) return false;
    const float x = float(kOx + 8 * c + 4), y = float(8 * r);
    if (x < kOx + 40 || x > kOx + 8 * kW - 40 || spike_at(x, y - 2) || spike_at(x, y - 9)) return false;
    for (const Trap& tr : traps_)
        if (x >= tr.x && x < tr.x + 16 && y >= tr.y && y < tr.y + 8) return false;
    return true;
}

int Arena::nav_seg_at(float x, float y) const {
    if (nav_cell_.empty()) return -1;
    const int r = int(std::lround(y / 8));
    if (r < 0 || r >= 24 || std::fabs(y - float(8 * r)) > 1.f) return -1;
    for (float ox : {0.f, -6.f, 6.f}) {
        const int c = int(std::floor((x + ox - kOx) / 8));
        if (c >= 0 && c < kW && nav_cell_[size_t(r * kW + c)] >= 0) return nav_cell_[size_t(r * kW + c)];
    }
    return -1;
}

int Arena::nav_seg_under(float x, float y) const {
    if (nav_cell_.empty()) return -1;
    for (int r = std::max(0, int(std::floor((y + 2) / 8))); r < 24; r++) {
        for (float ox : {0.f, -6.f, 6.f}) {
            const int c = int(std::floor((x + ox - kOx) / 8));
            if (c >= 0 && c < kW && nav_cell_[size_t(r * kW + c)] >= 0) return nav_cell_[size_t(r * kW + c)];
        }
        const int c = int(std::floor((x - kOx) / 8));
        if (c >= 0 && c < kW && solid_[r][c]) return -1;
    }
    return -1;
}

void Arena::sim_frame(Fighter& q, uint8_t pad, int level) {
    thumb(q, pad, level);
    const uint8_t press = uint8_t(pad & ~q.prev);
    q.prev = pad;
    move(-1, q, pad, press);
    sim_ = true;
    physics(q);
    sim_ = false;
    if (q.y < 26.f) q.y = 26.f, q.vy = std::max(q.vy, 0.f);
    if (q.punch > 0) q.punch--;
}

int Arena::nav_sim(Fighter q, int level, int dir, int hold, int steer, int steer_at, bool drop, float& lx, int& air) {
    const uint8_t way = dir > 0 ? sms::kRight : dir < 0 ? sms::kLeft : 0;
    const uint8_t back = steer > 0 ? sms::kRight : steer < 0 ? sms::kLeft : 0;
    int up = q.ground ? -1 : 0;
    for (int k = 0; k < 160; k++) {
        if (drop && up < 0 && k > 60) return -2;
        uint8_t pad = up < 0 || k - up < steer_at ? way : back;
        if (!drop && k < hold) pad |= sms::kB2;
        sim_frame(q, pad, level);
        if (q.x < kOx + 30 || q.x > kOx + 8 * kW - 30 || q.y > 200) return -1;
        if (spike_at(q.x, q.y - 2) || spike_at(q.x, q.y - 9)) return -1;
        if (nav_live_ && (in_water(q.x, q.y - 4) || in_water(q.x, q.y - 20) || crusher_at(q.x, q.y - 4) || crusher_at(q.x, q.y - 22) ||
                          (shower_state_ >= 1 && shower_c0_ >= 0 && q.x > float(kOx + 8 * shower_c0_) - 10 && q.x < float(kOx + 8 * (shower_c1_ + 1)) + 10)))
            return -1;
        if (up < 0 && !q.ground) up = k;
        if (up >= 0 && q.ground) {
            lx = q.x, air = k - up;
            const int s = nav_seg_at(q.x, q.y);
            for (int j = 0; j < 24 && s >= 0 && std::fabs(q.vx) > 0.05f; j++) {
                sim_frame(q, 0, level);
                if (!q.ground || spike_at(q.x, q.y - 2)) return -1;
            }
            return s >= 0 ? s : -2;
        }
        if (!drop && up < 0) return -2;
    }
    return -2;
}

void Arena::nav_build_start() {
    nseg_b_.clear(), nlink_b_.clear();
    nav_cell_b_.assign(size_t(24 * kW), -1);
    std::memcpy(nav_solid_b_, solid_, sizeof nav_solid_b_);
    nav_at_ = frame_, nav_next_ = 0, nav_xi_ = 0, nav_ms_ = 0, nav_step_max_ = 0, nav_steps_ = 0, nav_tries_max_ = 0;
    for (int r = 4; r < 24; r++)
        for (int c = 0; c < kW; c++) {
            if (!nav_stand(r, c)) continue;
            if (c > 0 && nav_cell_b_[size_t(r * kW + c - 1)] >= 0) {
                const int s = nav_cell_b_[size_t(r * kW + c - 1)];
                nseg_b_[size_t(s)].c1 = c, nseg_b_[size_t(s)].x1 = float(kOx + 8 * c + 8);
                nav_cell_b_[size_t(r * kW + c)] = int16_t(s);
            } else {
                nav_cell_b_[size_t(r * kW + c)] = int16_t(nseg_b_.size());
                nseg_b_.push_back({r, c, c, float(kOx + 8 * c), float(kOx + 8 * c + 8), {}, {}});
            }
        }
}

int Arena::nav_links_from(int s, int& xi, int budget) {
    Fighter base;
    base.who = Who::Cpu, base.ground = true;
    const int level = 1;
    int n = 0;
    const NavSeg& sg = nseg_b_[size_t(s)];
    const float sx0 = sg.x0, sx1 = sg.x1, sy = float(8 * sg.r);
    std::vector<float> xs;
    for (int c = sg.c0; c <= sg.c1; c += 2) xs.push_back(float(kOx + 8 * c + 4));
    xs.push_back(sx0 + 1), xs.push_back(sx1 - 1);
    auto at = [&](float x, int dir, int v) {
        Fighter q = base;
        q.x = x, q.y = sy, q.vx = float(dir * v), q.right = dir > 0;
        q.cdir = v ? dir : 0, q.cdir_t = 40, q.ldir = dir, q.ldir_t = 40;
        return q;
    };
    auto keep = [&](const NavLink& l) {
        for (const NavLink& o : nlink_b_)
            if (o.from == l.from && o.to == l.to && o.dir == l.dir && o.drop == l.drop && o.v == l.v && std::fabs(o.tx - l.tx) < 12) return;
        nlink_b_.push_back(l);
    };
    for (; xi < int(xs.size()) && n < budget; xi++) {
        const float x = xs[size_t(xi)];
        for (int dir : {-1, 1})
            for (int v : {0, 2})
                for (int hold : {20, 8})
                    for (int steer : {dir, 0}) {
                        float lx;
                        int air;
                        n++;
                        const int to = nav_sim(at(x, dir, v), level, dir, hold, steer, 0, false, lx, air);
                        if (to < 0 || to == s) continue;
                        float lx2;
                        int air2;
                        bool ok = true;
                        for (float d : {-4.f, 4.f})
                            if (x + d >= sx0 - 5 && x + d <= sx1 + 5)
                                n++, ok = ok && nav_sim(at(x + d, dir, v), level, dir, hold, steer, 0, false, lx2, air2) == to;
                        if (ok) keep({s, to, x, lx, dir, v, hold, steer, air, false});
                    }
    }
    if (xi < int(xs.size())) return n;
    xi = -1;
    for (int dir : {-1, 1}) {
        const float x = dir > 0 ? sx1 - 4 : sx0 + 4;
        for (int v : {1, 2})
            for (int steer : {dir, 0, -dir}) {
                float lx;
                int air;
                n++;
                const int to = nav_sim(at(x, dir, v), level, dir, 0, steer, steer == -dir ? 4 : 0, true, lx, air);
                if (to >= 0 && to != s) keep({s, to, x, lx, dir, v, 0, steer, air, true});
            }
    }
    return n;
}

bool Arena::nav_build_step(int budget) {
    const auto t0 = std::chrono::steady_clock::now();
    std::swap(nav_cell_, nav_cell_b_);
    nav_live_ = false;
    int n = 0;
    while (nav_next_ < int(nseg_b_.size()) && n < budget) {
        n += nav_links_from(nav_next_, nav_xi_, budget - n);
        if (nav_xi_ < 0) nav_next_++, nav_xi_ = 0;
    }
    nav_live_ = true;
    std::swap(nav_cell_, nav_cell_b_);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    nav_ms_ += ms, nav_steps_++;
    if (budget < (1 << 30)) nav_step_max_ = std::max(nav_step_max_, ms), nav_tries_max_ = std::max(nav_tries_max_, n);
    if (nav_next_ < int(nseg_b_.size())) return false;
    for (int k = 0; k < int(nlink_b_.size()); k++)
        nseg_b_[size_t(nlink_b_[size_t(k)].from)].out.push_back(k), nseg_b_[size_t(nlink_b_[size_t(k)].to)].in.push_back(k);
    for (Fighter& p : f_)
        if (p.nav_to >= 0 && p.nav_to < int(nseg_.size())) {
            const NavSeg& o = nseg_[size_t(p.nav_to)];
            int to = -1;
            for (int s = 0; s < int(nseg_b_.size()) && to < 0; s++)
                if (nseg_b_[size_t(s)].r == o.r && nseg_b_[size_t(s)].c0 <= o.c1 && nseg_b_[size_t(s)].c1 >= o.c0) to = s;
            p.nav_to = to;
        }
    std::swap(nseg_, nseg_b_), std::swap(nlink_, nlink_b_), std::swap(nav_cell_, nav_cell_b_);
    std::memcpy(nav_solid_, nav_solid_b_, sizeof nav_solid_);
    nav_built_ = true, nav_gen_++, nav_next_ = -1;
    static const char* const say = getenv("AK_NAV_LOG");
    if (say) {
        fprintf(stderr, "nav f%d: %zu stretches, %zu links, %.2f ms in %d steps, the longest %.2f ms, %d tries\n", frame_, nseg_.size(), nlink_.size(), nav_ms_,
                nav_steps_, nav_step_max_, nav_tries_max_);
        if (atoi(say) > 1)
            for (const NavLink& l : nlink_)
                fprintf(stderr, "  %d (%.0f-%.0f,%d) -> %d (%.0f-%.0f,%d): at %.0f %s v %d hold %d steer %d, down at %.0f in %d\n", l.from,
                        double(nseg_[size_t(l.from)].x0), double(nseg_[size_t(l.from)].x1), nseg_[size_t(l.from)].r * 8, l.to,
                        double(nseg_[size_t(l.to)].x0), double(nseg_[size_t(l.to)].x1), nseg_[size_t(l.to)].r * 8, double(l.tx),
                        l.drop ? (l.dir > 0 ? "drop right" : "drop left") : l.dir > 0 ? "right" : "left", l.v, l.hold, l.steer, double(l.lx), l.air);
    }
    return true;
}

void Arena::nav_tick() {
    const int budget = !nav_built_ && countdown_ <= kGoShown ? 1 << 30 : kNavBudget;
    if (nav_next_ >= 0) nav_build_step(budget);
    else if (!nav_built_ || (frame_ - nav_at_ >= 20 && std::memcmp(nav_solid_, solid_, sizeof nav_solid_) != 0)) {
        nav_build_start();
        nav_build_step(budget);
    }
}

void Arena::nav_costs(int goal, float gx, std::vector<float>& h) const {
    h.assign(nlink_.size(), 1e9f);
    std::vector<std::pair<float, int>> pq;
    auto walk = [](float a, float b) { return std::fabs(a - b) / 1.5f; };
    for (int k : nseg_[size_t(goal)].in) h[size_t(k)] = walk(nlink_[size_t(k)].lx, gx), pq.push_back({-h[size_t(k)], k});
    std::make_heap(pq.begin(), pq.end());
    while (!pq.empty()) {
        std::pop_heap(pq.begin(), pq.end());
        const auto [nd, m] = pq.back();
        pq.pop_back();
        if (-nd > h[size_t(m)]) continue;
        const NavLink& M = nlink_[size_t(m)];
        for (int k : nseg_[size_t(M.from)].in) {
            const NavLink& L = nlink_[size_t(k)];
            const float c = h[size_t(m)] + walk(L.lx, M.tx) + float(M.air) + 24.f;
            if (c < h[size_t(k)]) h[size_t(k)] = c, pq.push_back({-c, k}), std::push_heap(pq.begin(), pq.end());
        }
    }
}

bool Arena::nav(int i, int level, float gx, float gy, int t, uint8_t& pad) {
    Fighter& p = f_[i];
    if (p.ride || p.cane > 0 || p.hurt > 0 || p.fly > 0 || p.poison > 0 || p.crouch || countdown_ > kGoShown) {
        p.nav_air = p.nav_drop = false;
        return false;
    }
    if (!nav_built_) nav_tick();
    if (p.nav_gen != nav_gen_) {
        p.nav_gen = nav_gen_, p.nav_link = -1;
        for (int& b : p.nav_bad) b = -1;
    }
    for (int k = 0; k < 4; k++)
        if (p.nav_bad_t[k] > 0 && --p.nav_bad_t[k] == 0) p.nav_bad[k] = -1;
    if (p.nav_ign_t > 0) p.nav_ign_t--;
    const int goal = nav_seg_under(gx, gy);
    std::vector<float> h;
    auto is_bad = [&](int k) {
        for (int b : p.nav_bad)
            if (b == k) return true;
        return false;
    };
    auto cost_from = [&](int s, float x) {
        if (s == goal) return std::fabs(x - gx) / 1.5f;
        float best = 1e9f;
        for (int k : nseg_[size_t(s)].out)
            best = std::min(best, std::fabs(x - nlink_[size_t(k)].tx) / 1.5f + float(nlink_[size_t(k)].air) + 24.f + h[size_t(k)] +
                                      (is_bad(k) ? 2000.f : 0.f));
        return best;
    };
    const uint8_t lr = sms::kLeft | sms::kRight;
    auto way = [](int d) { return uint8_t(d > 0 ? sms::kRight : d < 0 ? sms::kLeft : 0); };
    auto fail = [&](const char* why) {
        if (p.nav_link >= 0) {
            int k = 0;
            for (int j = 1; j < 4; j++)
                if (p.nav_bad_t[j] < p.nav_bad_t[k]) k = j;
            p.nav_bad[k] = p.nav_link, p.nav_bad_t[k] = 600;
        }
        if (++p.nav_fails >= (level == 2 ? 4 : 3)) {
            p.nav_ign_x = gx, p.nav_ign_y = gy, p.nav_ign_t = 300, p.nav_fails = 0;
            if (t >= 0) p.avoid = t, p.avoid_t = 300, p.target = -1;
        }
        if (log) fprintf(stderr, "arena f%d: P%d's climb %s (%d)\n", frame_, i + 1, why, p.nav_fails);
        p.nav_link = -1;
    };
    if (p.nav_drop && !p.ground) p.nav_air = true;
    p.nav_drop = false;
    if (p.nav_air) {
        if (p.ground) {
            p.nav_air = false;
            const int s = nav_seg_at(p.x, p.y);
            if (frame_ - p.nav_up <= 1) {}
            else if (goal >= 0 && s != p.nav_to && s != goal) {
                if (log) fprintf(stderr, "arena f%d: P%d down at %.0f,%.0f on %d, not %d (goal %d)\n", frame_, i + 1, double(p.x), double(p.y), s, p.nav_to, goal);
                fail("came down short");
            }
            else p.nav_fails = std::max(0, p.nav_fails - 1), p.prog_t = 0;
            p.nav_link = -1;
        } else {
            if (goal >= 0) nav_costs(goal, gx, h);
            int best_s = -1, best_h = 0, best_d = 0;
            float best_c = 1e9f;
            for (int hh : {p.nav_hold, 0})
                for (int d : {p.nav_steer, -1, 0, 1}) {
                    float lx;
                    int air;
                    const int s = nav_sim(p, level, d, hh, d, 0, false, lx, air);
                    if (s < 0) continue;
                    const float c = s == p.nav_to ? -1.f : goal >= 0 ? cost_from(s, lx) : 0.f;
                    if (c < best_c) best_c = c, best_s = s, best_h = hh, best_d = d;
                }
            if (best_s < 0) {
                p.nav_air = false;
                return false;
            }
            p.nav_steer = best_d, p.nav_hold = std::max(0, best_h - 1), p.nav_ctl = true;
            pad = uint8_t(way(best_d) | (best_h > 0 ? sms::kB2 : 0));
            static const int trace = getenv("AK_NAV_TRACE") ? atoi(getenv("AK_NAV_TRACE")) : 0;
            if (trace == i + 1)
                fprintf(stderr, "navtr f%d P%d air %.2f,%.2f v %.2f,%.2f jt %d prev %02x -> seg %d (to %d) steer %d hold %d\n", frame_, i + 1, double(p.x),
                        double(p.y), double(p.vx), double(p.vy), p.jump_t, p.prev, best_s, p.nav_to, best_d, best_h);
            return true;
        }
    }
    if (!p.ground || goal < 0) return false;
    const int s0 = nav_seg_at(p.x, p.y);
    if (p.nav_goal != goal) p.nav_goal = goal, p.nav_fails = 0;
    if (s0 < 0 || s0 == goal) {
        p.nav_link = -1;
        return false;
    }
    if (p.nav_ign_t > 0 && std::fabs(gx - p.nav_ign_x) < 24 && std::fabs(gy - p.nav_ign_y) < 16) return false;
    nav_costs(goal, gx, h);
    int pick = -1;
    float pc = 1e9f, cur = 1e9f;
    for (int k : nseg_[size_t(s0)].out) {
        if (is_bad(k)) continue;
        const NavLink& L = nlink_[size_t(k)];
        const float c = std::fabs(p.x - L.tx) / 1.5f + float(L.air) + 24.f + h[size_t(k)];
        if (c < pc) pc = c, pick = k;
        if (k == p.nav_link) cur = c;
    }
    if (pick < 0 || pc > 5e8f) return false;
    if (p.nav_link >= 0 && cur < 5e8f && cur < pc + 40.f) pick = p.nav_link;
    if (pick != p.nav_link) {
        p.nav_link = pick, p.nav_t = 0, p.nav_back = false, p.nav_pre = false;
        p.nav_wait = level == 0 ? 6 + int(rand() % 14) : level == 1 ? int(rand() % 5) : 0;
    }
    const NavLink& L = nlink_[size_t(pick)];
    const NavSeg& S = nseg_[size_t(s0)];
    const float here = cost_from(s0, p.x);
    auto tries = [&](const Fighter& from, int& hold, int& steer, int& to) {
        for (int hh : {20, 8})
            for (int st : {L.dir, 0}) {
                float lx;
                int air;
                const int s = nav_sim(from, level, L.dir, hh, st, 0, false, lx, air);
                if (s < 0 || s == s0) continue;
                if (s == L.to || cost_from(s, lx) < here - 30.f) {
                    hold = hh, steer = st, to = s;
                    return true;
                }
            }
        return false;
    };
    const int ph = (frame_ + i * 97) % 240;
    const bool looking_away = level == 0 && ph < 45, away_soon = level == 0 && (ph < 45 || ph >= 228);
    const float rel = (p.x - L.tx) * float(L.dir);
    if (L.drop) {
        if (rel > -20.f && !looking_away && p.nav_wait <= 0)
            for (int st : {L.steer, L.dir, 0, -L.dir}) {
                float lx;
                int air;
                const int s = nav_sim(p, level, L.dir, 0, st, st == -L.dir ? 4 : 0, true, lx, air);
                if (s >= 0 && s != s0 && (s == L.to || cost_from(s, lx) < here - 30.f)) {
                    p.nav_to = s, p.nav_steer = st, p.nav_hold = 0, p.nav_drop = true, p.nav_ctl = true, p.plan = 8;
                    pad = way(L.dir);
                    return true;
                }
            }
    } else if (!looking_away && p.punch == 0 && rel > -48.f && p.nav_wait <= 0) {
        int hold, steer, to;
        if (tries(p, hold, steer, to)) {
            p.nav_to = to, p.nav_steer = steer, p.nav_hold = hold - 1, p.nav_air = true, p.nav_ctl = true, p.plan = 7;
            p.nav_up = frame_;
            pad = uint8_t(way(L.dir) | sms::kB2);
            if (log)
                fprintf(stderr, "arena f%d: P%d jumps for the stretch at %.0f-%.0f,%d from %.0f,%.0f\n", frame_, i + 1, double(nseg_[size_t(to)].x0),
                        double(nseg_[size_t(to)].x1), nseg_[size_t(to)].r * 8, double(p.x), double(p.y));
            return true;
        }
    }
    if (rel <= 0) p.nav_pre = true;
    if (rel > 14.f && p.nav_pre) {
        fail("missed its take-off");
        return false;
    }
    if (++p.nav_t > 360) {
        fail("took too long");
        return false;
    }
    const float run = L.v > 0 ? 24.f : 0.f;
    const float want = std::clamp(L.tx - float(L.dir) * run, S.x0 + 1, S.x1 - 1);
    const float wrel = (p.x - want) * float(L.dir);
    int go;
    if (p.nav_wait > 0) p.nav_wait--, go = 0;
    else if (L.v == 0 || L.drop) go = std::fabs(rel) < 3.f && !L.drop ? 0 : rel < 0 ? L.dir : -L.dir;
    else {
        if (p.nav_back && wrel <= 0) p.nav_back = false;
        if (!p.nav_back && wrel > 4.f && p.vx * float(L.dir) < 1.f) p.nav_back = true;
        go = p.nav_back ? -L.dir : L.dir;
    }
    auto end_ok = [&](float x) {
        const float y = float(8 * S.r);
        if (spike_at(x, y - 2) || spike_at(x, y - 9) || solid_at(x, y - 4)) return false;
        for (const Trap& tr : traps_)
            if (x >= tr.x && x < tr.x + 16 && y >= tr.y && y < tr.y + 8) return false;
        return true;
    };
    const float lo = end_ok(S.x0 - 4.f) ? S.x0 - 4.f : S.x0 + 2.f, hi = end_ok(S.x1 + 4.f) ? S.x1 + 4.f : S.x1 - 2.f;
    if (go) {
        Fighter q = p;
        sim_frame(q, way(go), level);
        const float qd = q.vx > 0 ? 1.f : -1.f, qs = q.vx * q.vx / 0.25f + 2.f;
        bool safe = q.ground && q.x + qd * qs >= lo && q.x + qd * qs <= hi;
        int hold, steer, to;
        if (!safe && q.ground && !away_soon && !L.drop && go == L.dir) safe = tries(q, hold, steer, to);
        if (!safe) go = 0;
    }
    if (!go && std::fabs(p.vx) > 0.2f) {
        const float vd = p.vx > 0 ? 1.f : -1.f, stop = p.vx * p.vx / 0.25f + 2.f;
        if (p.x + vd * stop < lo || p.x + vd * stop > hi) go = -int(vd);
    }
    pad = uint8_t((pad & ~lr) | way(go));
    p.nav_ctl = true, p.plan = 7;
    return true;
}

static int dig_blk(int r, int c) { return (r >> 1) * 64 + (c >> 1); }

bool Arena::dig_stand(int r, int c) const {
    if (r < 4 || r >= 24 || c < 1 || c + 1 >= kW || !solid_[r][c] || deadly_[r - 1][c]) return false;
    bool lft = true, rgt = true;
    for (int k = 1; k <= 3; k++) {
        if (dig_k_[r - k][c] == 0) return false;
        lft = lft && dig_k_[r - k][c - 1] != 0, rgt = rgt && dig_k_[r - k][c + 1] != 0;
    }
    if (!lft && !rgt) return false;
    const float x = float(kOx + 8 * c + 4), y = float(8 * r);
    if (x < kOx + 40 || x > kOx + 8 * kW - 40 || spike_at(x, y - 2) || spike_at(x, y - 9)) return false;
    for (const Trap& tr : traps_)
        if (x >= tr.x && x < tr.x + 16 && y >= tr.y && y < tr.y + 8) return false;
    return true;
}

void Arena::dig_build() {
    std::memcpy(dig_solid_, solid_, sizeof dig_solid_);
    dig_frame_ = frame_, dig_built_ = true, dig_gen_++;
    dig_goals_.clear();
    dig_goals_.reserve(256);
    for (int r = 0; r < 24; r++)
        for (int c = 0; c < kW; c++) dig_k_[r][c] = !solid_[r][c] ? 1 : brk_[r][c] ? 2 : 0;
    for (const Intact& b : intact_) {
        const int c0 = int(std::floor((b.x - 8 - kOx) / 8)), r0 = int(std::floor((b.y - 8) / 8));
        for (int k = 0; k < 4; k++)
            if (r0 + k / 2 >= 0 && r0 + k / 2 < 24 && c0 + k % 2 >= 0 && c0 + k % 2 < kW && dig_k_[r0 + k / 2][c0 + k % 2] == 2) dig_k_[r0 + k / 2][c0 + k % 2] = 0;
    }
    for (const Trap& tr : traps_) {
        const int c0 = int(std::floor((tr.x - kOx) / 8)), r0 = int(std::floor(tr.y / 8));
        for (int k = 0; k < 2; k++)
            if (r0 >= 0 && r0 < 24 && c0 + k >= 0 && c0 + k < kW && dig_k_[r0][c0 + k] == 2) dig_k_[r0][c0 + k] = 0;
    }
    dig_state_.assign(size_t(24 * kW), -1);
    dig_cell_.clear();
    for (int r = 4; r < 24; r++)
        for (int c = 0; c < kW; c++)
            if (dig_stand(r, c)) dig_state_[size_t(r * kW + c)] = int(dig_cell_.size()), dig_cell_.push_back(r * kW + c);
    const int n = int(dig_cell_.size());
    dig_out_.assign(size_t(n), {});
    dig_in_.assign(size_t(n), {});
    auto in = [](int c) { return c >= 0 && c < kW; };
    auto punchable = [&](int r, int c, int d, int R, int C, DigPunch& q) {
        q.np = 0;
        if (R < r - 6 || R > r - 1 || R < 0) return false;
        const int me = dig_blk(R, C);
        auto room = [&](int rr, int cc, bool fist) {
            if (dig_k_[rr][cc] == 1) return true;
            if (dig_k_[rr][cc] == 0) return false;
            const int b = dig_blk(rr, cc);
            if (b == me) return fist;
            for (int k = 0; k < q.np; k++)
                if (q.pre[k] == b) return true;
            if (q.np == 3) return false;
            q.pre[q.np++] = b;
            return true;
        };
        int a;
        if (C == c + 2 * d) {
            if (!in(c + d) || !room(R, c + d, true)) return false;
            a = c + d;
        } else if (C == c + d) {
            a = c - d;
            if (!in(a)) return false;
        } else {
            return false;
        }
        for (int k = 1; k <= 3; k++)
            if (!room(r - k, a, false)) return false;
        for (int k = std::max(0, R - 1); k <= r - 4; k++)
            if (!room(k, c, false) || !room(k, a, false)) return false;
        return true;
    };
    dig_punch_.assign(size_t(12 * 64), {});
    for (int s = 0; s < n; s++) {
        const int r = dig_cell_[size_t(s)] / kW, c = dig_cell_[size_t(s)] % kW;
        for (int d : {-1, 1})
            for (int dc : {1, 2})
                for (int R = r - 1; R >= r - 6 && R >= 0; R--) {
                    const int C = c + d * dc;
                    DigPunch q{s, d, R, C, 0, {}};
                    if (!in(C) || dig_k_[R][C] != 2 || !punchable(r, c, d, R, C, q)) continue;
                    auto& v = dig_punch_[size_t(dig_blk(R, C))];
                    bool have = false;
                    for (DigPunch& o : v)
                        if (o.s == s && o.d == d) {
                            if (q.np < o.np) o = q;
                            have = true;
                        }
                    if (!have) v.push_back(q);
                }
    }
    for (int s = 0; s < n; s++) {
        const int r = dig_cell_[size_t(s)] / kW, c = dig_cell_[size_t(s)] % kW;
        for (int d : {-1, 1}) {
            int cr[48], cc[48], nc = 0;
            auto add = [&](int v, float cost) {
                DigEdge e{};
                e.to = v, e.dir = d, e.n = 0;
                for (int k = 0; k < nc; k++) {
                    if (dig_k_[cr[k]][cc[k]] != 2) continue;
                    const int b = dig_blk(cr[k], cc[k]);
                    int j = 0;
                    while (j < e.n && e.blk[j] != b) j++;
                    if (j < e.n) continue;
                    if (e.n == 3 || dig_punch_[size_t(b)].empty()) return;
                    e.blk[e.n++] = b;
                }
                e.cost = cost + 60.f * float(e.n);
                dig_out_[size_t(s)].push_back(e);
            };
            auto cell = [&](int rr, int col) {
                if (nc < 48) cr[nc] = rr, cc[nc] = col, nc++;
            };
            if (in(c + d) && dig_state_[size_t(r * kW + c + d)] >= 0) {
                nc = 0;
                for (int k = 1; k <= 3; k++) cell(r - k, c + d);
                add(dig_state_[size_t(r * kW + c + d)], 8.f / 1.5f);
            }
            for (int rr = r - 1; rr >= r - 5 && rr - 4 >= 0; rr--) {
                bool col_ok = true;
                for (int k = r - 4; k >= rr - 4; k--) col_ok = col_ok && dig_k_[k][c] != 0;
                if (!col_ok) break;
                for (int dc = 1; dc <= 6; dc++) {
                    const int L = c + d * dc;
                    if (!in(L)) break;
                    bool band = true;
                    for (int k = rr - 4; k <= rr - 1 && band; k++) band = dig_k_[k][L] != 0;
                    if (!band) break;
                    if (dig_state_[size_t(rr * kW + L)] < 0) continue;
                    nc = 0;
                    for (int k = r - 4; k >= rr - 4; k--) cell(k, c);
                    for (int j = 1; j <= dc; j++)
                        for (int k = rr - 4; k <= rr - 1; k++) cell(k, c + d * j);
                    add(dig_state_[size_t(rr * kW + L)], 64.f + 2.f * float(dc));
                }
            }
            for (int dc = 1; dc <= 7; dc++) {
                const int L = c + d * dc;
                if (!in(L)) break;
                bool band = true;
                for (int k = r - 4; k <= r - 1 && band; k++) band = k >= 0 && dig_k_[k][L] != 0;
                if (!band) break;
                if (dc < 2) continue;
                int rr = r;
                while (rr < 24 && !solid_[rr][L]) rr++;
                if (rr >= 24 || dig_state_[size_t(rr * kW + L)] < 0) continue;
                nc = 0;
                for (int j = 1; j <= dc; j++)
                    for (int k = r - 4; k <= r - 1; k++) cell(k, c + d * j);
                add(dig_state_[size_t(rr * kW + L)], 60.f + 2.f * float(dc) + 2.f * float(rr - r));
            }
            if (in(c + d) && !solid_[r][c + d]) {
                int rr = r;
                while (rr < 24 && !solid_[rr][c + d]) rr++;
                if (rr < 24 && dig_state_[size_t(rr * kW + c + d)] >= 0) {
                    nc = 0;
                    for (int k = 1; k <= 3; k++) cell(r - k, c + d);
                    add(dig_state_[size_t(rr * kW + c + d)], 40.f + 2.f * float(rr - r));
                }
            }
        }
    }
    dig_nav_gen_ = nav_gen_;
    if (nav_built_ && std::memcmp(nav_solid_, solid_, sizeof nav_solid_) == 0)
        for (const NavLink& l : nlink_) {
            auto at = [&](int r, float x) {
                for (float ox : {0.f, -6.f, 6.f}) {
                    const int c = int(std::floor((x + ox - kOx) / 8));
                    if (c >= 0 && c < kW && dig_state_[size_t(r * kW + c)] >= 0) return dig_state_[size_t(r * kW + c)];
                }
                return -1;
            };
            const int u = at(nseg_[size_t(l.from)].r, l.tx), v = at(nseg_[size_t(l.to)].r, l.lx);
            if (u < 0 || v < 0 || u == v) continue;
            DigEdge e{};
            e.to = v, e.dir = l.dir, e.n = 0, e.cost = float(l.air) + 24.f + (l.v ? 16.f : 0.f);
            dig_out_[size_t(u)].push_back(e);
        }
    for (int s = 0; s < n; s++)
        for (int k = 0; k < int(dig_out_[size_t(s)].size()); k++) dig_in_[size_t(dig_out_[size_t(s)][size_t(k)].to)].push_back({s, k});
    static const bool check = getenv("AK_DIG_CHECK") != nullptr;
    if (check) {
        dig_seen_.erase(std::remove_if(dig_seen_.begin(), dig_seen_.end(),
                                       [&](const DigSeen& q) {
                                           for (const Intact& b : intact_)
                                               if (std::fabs(b.x - q.x) < 4 && std::fabs(b.y - q.y) < 4) return false;
                                           return true;
                                       }),
                        dig_seen_.end());
        std::vector<int> from;
        for (const auto& sp : spots_)
            if (int s = dig_place(sp.first, sp.second); s >= 0) from.push_back(s);
        std::vector<uint8_t> seen;
        dig_reach(from, nullptr, seen);
        for (const Intact& b : intact_) {
            if (b.kind == 2) continue;
            bool known = false;
            for (const DigSeen& q : dig_seen_) known |= std::fabs(b.x - q.x) < 4 && std::fabs(b.y - q.y) < 4;
            if (known) continue;
            int blocks = -1;
            bool open = false;
            float bd = 1e9f;
            int bs = -1, bside = 0;
            for (int side : {-1, 1}) {
                const DigGoal& g = dig_goal(b.x, b.y, side);
                open |= dig_open(g, seen);
                for (int s : from)
                    if (g.dist[size_t(s)] < bd) bd = g.dist[size_t(s)], bs = s, bside = side;
            }
            if (open) blocks = 0;
            else if (bs >= 0 && bd < 1e8f) {
                std::vector<int> bl;
                dig_path(dig_goal(b.x, b.y, bside), bs, bl, nullptr);
                blocks = int(bl.size());
            }
            dig_seen_.push_back({b.x, b.y, blocks});
            fprintf(stderr, "dig check f%d: %s box at %.0f,%.0f %s\n", frame_, b.kind ? "question" : "star", double(b.x), double(b.y),
                    blocks == 0 ? "open" : blocks > 0 ? (std::to_string(blocks) + " blocks to dig").c_str() : "no way");
        }
    }
}

void Arena::dig_tick() {
    if (!dig_built_ || (frame_ - dig_frame_ >= 10 && (std::memcmp(dig_solid_, solid_, sizeof dig_solid_) != 0 || dig_nav_gen_ != nav_gen_))) dig_build();
}

int Arena::dig_place(float x, float y) const {
    if (dig_state_.empty()) return -1;
    const int r = int(std::lround(y / 8));
    if (r < 0 || r >= 24 || std::fabs(y - float(8 * r)) > 1.f) return -1;
    for (float ox : {0.f, -6.f, 6.f}) {
        const int c = int(std::floor((x + ox - kOx) / 8));
        if (c >= 0 && c < kW && dig_state_[size_t(r * kW + c)] >= 0) return dig_state_[size_t(r * kW + c)];
    }
    return -1;
}

const Arena::DigGoal& Arena::dig_goal(float bx, float by, int side) {
    for (const DigGoal& g : dig_goals_)
        if (g.side == side && std::fabs(g.bx - bx) < 1 && std::fabs(g.by - by) < 1) return g;
    DigGoal g;
    g.bx = bx, g.by = by, g.side = side;
    const size_t n = dig_cell_.size();
    g.dist.assign(n, 1e9f), g.next.assign(n, -1);
    const float x0 = bx - 8, y0 = by - 8;
    const int B = int(std::floor((x0 - kOx) / 8));
    const int c = side < 0 ? B - 2 : B + 3, a = side < 0 ? B - 1 : B + 2;
    std::vector<std::pair<float, int>> pq;
    if (c >= 0 && c < kW && a >= 0 && a < kW)
        for (int r = int(std::ceil((y0 + 6) / 8)); r <= int(std::floor((y0 + 52) / 8)) && r < 24; r++) {
            const int s = r >= 0 ? dig_state_[size_t(r * kW + c)] : -1;
            if (s < 0) continue;
            bool ok = true;
            std::vector<int> bl;
            auto room = [&](int rr, int cc) {
                if (dig_k_[rr][cc] == 1) return;
                const int b = dig_blk(rr, cc);
                if (dig_k_[rr][cc] == 0 || dig_punch_[size_t(b)].empty()) ok = false;
                else if (std::find(bl.begin(), bl.end(), b) == bl.end()) bl.push_back(b);
            };
            for (int k = 1; k <= 3; k++) room(r - k, a);
            const bool jump = float(8 * r) - y0 > 30;
            for (int k = std::max(0, int(y0 / 8)); jump && k <= r - 4; k++) room(k, c), room(k, a);
            if (!ok || bl.size() > 3) continue;
            g.goals.push_back(s);
            g.dist[size_t(s)] = (jump ? 20.f : 0.f) + 60.f * float(bl.size());
            g.gblk.push_back(bl);
            pq.push_back({-g.dist[size_t(s)], s});
        }
    std::make_heap(pq.begin(), pq.end());
    while (!pq.empty()) {
        std::pop_heap(pq.begin(), pq.end());
        const auto [nd, v] = pq.back();
        pq.pop_back();
        if (-nd > g.dist[size_t(v)]) continue;
        for (const auto& [u, k] : dig_in_[size_t(v)]) {
            const float cd = g.dist[size_t(v)] + dig_out_[size_t(u)][size_t(k)].cost;
            if (cd < g.dist[size_t(u)]) g.dist[size_t(u)] = cd, g.next[size_t(u)] = k, pq.push_back({-cd, u}), std::push_heap(pq.begin(), pq.end());
        }
    }
    dig_goals_.push_back(std::move(g));
    return dig_goals_.back();
}

void Arena::dig_reach(const std::vector<int>& from, const std::vector<int>* blocks, std::vector<uint8_t>& seen) const {
    seen.assign(dig_cell_.size(), 0);
    std::vector<int> q;
    for (int s : from)
        if (s >= 0 && !seen[size_t(s)]) seen[size_t(s)] = 1, q.push_back(s);
    while (!q.empty()) {
        const int u = q.back();
        q.pop_back();
        for (const DigEdge& e : dig_out_[size_t(u)]) {
            if (seen[size_t(e.to)]) continue;
            bool ok = true;
            for (int j = 0; j < e.n && ok; j++) ok = blocks && std::find(blocks->begin(), blocks->end(), e.blk[j]) != blocks->end();
            if (ok) seen[size_t(e.to)] = 1, q.push_back(e.to);
        }
    }
}

int Arena::dig_path(const DigGoal& g, int s0, std::vector<int>& blocks, std::vector<int>* cells) const {
    int u = s0;
    auto add = [&](int b) {
        if (std::find(blocks.begin(), blocks.end(), b) == blocks.end()) blocks.push_back(b);
    };
    bool dug = false;
    for (int guard = 0; g.next[size_t(u)] >= 0 && guard < 400; guard++) {
        const DigEdge& e = dig_out_[size_t(u)][size_t(g.next[size_t(u)])];
        for (int j = 0; j < e.n; j++) add(e.blk[j]);
        dug |= e.n > 0;
        if (cells && dug) cells->push_back(dig_cell_[size_t(u)]);
        u = e.to;
    }
    if (cells) cells->push_back(dig_cell_[size_t(u)]);
    for (size_t k = 0; k < g.goals.size(); k++)
        if (g.goals[k] == u)
            for (int b : g.gblk[k]) add(b);
    return u;
}

bool Arena::dig_open(const DigGoal& g, const std::vector<uint8_t>& seen) const {
    for (size_t k = 0; k < g.goals.size(); k++)
        if (size_t(g.goals[k]) < seen.size() && seen[size_t(g.goals[k])] && g.gblk[k].empty()) return true;
    return false;
}

void Arena::dig_think(int i, int level) {
    DigPlan& dp = dig_plan_[i];
    const Fighter& p = f_[i];
    dp.at = frame_, dp.gen = dig_gen_;
    const bool had = dp.ok;
    const float hbx = dp.bx, hby = dp.by;
    dp.ok = false;
    dp.shut.clear(), dp.open.clear(), dp.noway.clear();
    const int s0 = dig_place(p.x, p.y);
    if (s0 < 0) return;
    std::vector<uint8_t> seen0, seenE;
    dig_reach({s0}, nullptr, seen0);
    int reach0 = 0;
    for (uint8_t v : seen0) reach0 += v;
    const int most = level == 0 ? 2 : level == 1 ? 3 : 6;
    const float per = level == 0 ? 80.f : level == 1 ? 30.f : 8.f;
    float best = 1e9f;
    int nr = -1, ncol = -1;
    static const bool why = getenv("AK_DIG_WHY") != nullptr;
    auto say = [&](const Intact& b, int side, const char* w, size_t blocks, float frames) {
        if (why) fprintf(stderr, "digwhy f%d P%d box %.0f,%.0f side %d: %s (%zu blocks, %.0f frames)\n", frame_, i + 1, double(b.x), double(b.y), side, w, blocks, double(frames));
    };
    float nlim = 0;
    for (const Intact& b : intact_) {
        if (b.kind == 2) continue;
        if (dp.ign_t > 0 && std::fabs(b.x - dp.ign_x) < 4 && std::fabs(b.y - dp.ign_y) < 4) {
            dp.shut.push_back({b.x, b.y});
            continue;
        }
        bool open = false, way = false;
        for (int side : {-1, 1}) {
            const DigGoal& g = dig_goal(b.x, b.y, side);
            if (dig_open(g, seen0)) dp.open.push_back({b.x, b.y, side}), open = true;
            way |= g.dist[size_t(s0)] < 1e8f;
        }
        if (!open && !way) dp.noway.push_back({b.x, b.y});
        if (open || !way) continue;
        dp.shut.push_back({b.x, b.y});
        for (int side : {-1, 1}) {
            const DigGoal& g = dig_goal(b.x, b.y, side);
            if (g.dist[size_t(s0)] > 1200.f) {
                if (why) fprintf(stderr, "digwhy f%d P%d box %.0f,%.0f side %d: far (%.0f frames, %zu goals)\n", frame_, i + 1, double(b.x), double(b.y), side, double(g.dist[size_t(s0)]), g.goals.size());
                continue;
            }
            std::vector<int> bl, floors;
            const int u = dig_path(g, s0, bl, &floors);
            if (bl.empty()) {
                if (why) fprintf(stderr, "digwhy f%d P%d box %.0f,%.0f side %d: nothing to dig, to %d,%d (seen %d)\n", frame_, i + 1, double(b.x), double(b.y), side, kOx + 8 * (dig_cell_[size_t(u)] % kW), 8 * (dig_cell_[size_t(u)] / kW), int(seen0[size_t(u)]));
                continue;
            }
            std::vector<int> extra;
            auto nearest = [&](int blk) {
                const DigPunch* best_q = nullptr;
                float bd = 1e9f;
                for (const DigPunch& q : dig_punch_[size_t(blk)]) {
                    if (q.np || !seen0[size_t(q.s)]) continue;
                    const int cl = dig_cell_[size_t(q.s)];
                    const float dd = std::fabs(float(kOx + 8 * (cl % kW) + 4) - p.x) + std::fabs(float(8 * (cl / kW)) - p.y);
                    if (dd < bd) bd = dd, best_q = &q;
                }
                return best_q;
            };
            auto first = [&](auto&& self, int blk, int deep) -> const DigPunch* {
                if (const DigPunch* q = nearest(blk)) return q;
                if (deep == 0) return nullptr;
                for (const DigPunch& q : dig_punch_[size_t(blk)]) {
                    if (!q.np || !seen0[size_t(q.s)]) continue;
                    for (int k = 0; k < q.np; k++)
                        if (const DigPunch* r = self(self, q.pre[k], deep - 1)) {
                            for (int j = 0; j < q.np; j++)
                                if (std::find(bl.begin(), bl.end(), q.pre[j]) == bl.end() && std::find(extra.begin(), extra.end(), q.pre[j]) == extra.end())
                                    extra.push_back(q.pre[j]);
                            return r;
                        }
                }
                return nullptr;
            };
            const DigPunch* np = nullptr;
            for (size_t k = 0; k < bl.size() && !np; k++) np = first(first, bl[k], 3);
            if (!np) {
                say(b, side, "no punch place", bl.size(), g.dist[size_t(s0)]);
                if (why)
                    for (int bk : bl) {
                        fprintf(stderr, "   block %d,%d:", kOx + 16 * (bk % 64), 16 * (bk / 64));
                        for (const DigPunch& q : dig_punch_[size_t(bk)])
                            fprintf(stderr, " [%d,%d %s np %d%s]", kOx + 8 * (dig_cell_[size_t(q.s)] % kW), 8 * (dig_cell_[size_t(q.s)] / kW), q.d > 0 ? "R" : "L", q.np, seen0[size_t(q.s)] ? "" : " far");
                        fprintf(stderr, "\n");
                    }
                continue;
            }
            bl.insert(bl.end(), extra.begin(), extra.end());
            if (int(bl.size()) > most) { say(b, side, "blocks", bl.size(), g.dist[size_t(s0)]); continue; }
            if (level == 0 && bl.size() > 1 && (seed_ * 31u + uint32_t(i) * 7u + uint32_t(b.x) + uint32_t(b.y) * 3u) % 3u != 0) continue;
            bool safe = true;
            for (int f : floors) safe = safe && std::find(bl.begin(), bl.end(), dig_blk(f / kW, f % kW)) == bl.end();
            if (!safe) { say(b, side, "floor", bl.size(), g.dist[size_t(s0)]); continue; }
            dig_reach({u}, &bl, seenE);
            int back = 0;
            for (uint8_t v : seenE) back += v;
            if (!seenE[size_t(s0)] && back * 5 < reach0 * 3) { say(b, side, "shut in after", bl.size(), g.dist[size_t(s0)]); continue; }
            float cost = g.dist[size_t(s0)] + float(bl.size() - 1) * per;
            if (had && std::fabs(b.x - hbx) < 4 && std::fabs(b.y - hby) < 4) cost *= 0.6f;
            if (cost >= best) continue;
            best = cost;
            const float face = np->d > 0 ? float(kOx + 8 * (np->C & ~1)) : float(kOx + 8 * ((np->C | 1) + 1));
            dp.ok = true, dp.cost = float(bl.size() - 1) * per, dp.bx = b.x, dp.by = b.y, dp.blocks = int(bl.size());
            dp.gx = face - 10.f * float(np->d), dp.gy = float(8 * (dig_cell_[size_t(np->s)] / kW)), dp.side = -np->d;
            nr = np->R, ncol = np->C, nlim = g.dist[size_t(s0)];
        }
    }
    if (dp.ok && (!had || std::fabs(dp.bx - hbx) >= 4 || std::fabs(dp.by - hby) >= 4)) dp.dug = 0;
    if (!dp.ok) {
        dp.row = dp.col = -1;
        return;
    }
    if (dp.row != nr || dp.col != ncol) {
        dp.row = nr, dp.col = ncol, dp.t = 0, dp.lim = std::min(1200, 240 + int(2.f * nlim));
        if (log)
            fprintf(stderr, "arena f%d: P%d digs to the box at %.0f,%.0f: the block at %d,%d next, from %.0f,%.0f (%d to go)\n", frame_, i + 1,
                    double(dp.bx), double(dp.by), kOx + 8 * ncol, 8 * nr, double(dp.gx), double(dp.gy), dp.blocks);
    }
}


void Arena::dig_walls(sms::Machine& m) {
    const int deep = std::clamp(atoi(getenv("AK_DIG_BOX")), 1, 3);
    uint16_t words[4] = {};
    bool have = false;
    auto is_box = [&](int br, int bc) {
        for (const Intact& b : intact_)
            if (std::fabs(b.x - float(kOx + 16 * bc + 8)) < 4 && std::fabs(b.y - float(16 * br + 8)) < 4) return true;
        return false;
    };
    for (int br = 0; br < 12 && !have; br++)
        for (int bc = 16; bc < 32 && !have; bc++) {
            bool all = true;
            for (int k = 0; k < 4; k++) all = all && brk_[2 * br + k / 2][2 * bc + k % 2];
            if (!all || is_box(br, bc)) continue;
            for (int k = 0; k < 4; k++) nt_word(m, 2 * br + k / 2, 2 * bc + k % 2, &words[k], false);
            have = true;
        }
    const Intact* pick = nullptr;
    const float at = getenv("AK_DIG_AT") ? float(atof(getenv("AK_DIG_AT"))) : -1e9f;
    for (const Intact& b : intact_) {
        if (b.kind == 2 || b.x < 24 || b.x > 232) continue;
        if (!pick || (at > -1e8f ? std::fabs(b.x - at) < std::fabs(pick->x - at) : (b.y > pick->y || (b.y == pick->y && std::fabs(b.x - 128) < std::fabs(pick->x - 128)))))
            pick = &b;
    }
    if (!have || !pick) {
        fprintf(stderr, "dig box: %s\n", have ? "no box in view" : "no block that breaks to copy");
        return;
    }
    const int br = int(pick->y - 8) / 16, bc = int(std::floor((pick->x - 8 - kOx) / 16));
    int put = 0;
    for (int dy = -1; dy <= 0; dy++)
        for (int dx = -deep; dx <= deep; dx++) {
            if (dx == 0 && dy == 0) continue;
            if (dy < 0 && std::abs(dx) > 1) continue;
            const int r = br + dy, c = bc + dx;
            if (r < 2 || r >= 12 || c < 16 || c >= 32) continue;
            bool open = true;
            for (int k = 0; k < 4; k++) open = open && !solid_[2 * r + k / 2][2 * c + k % 2] && !deadly_[2 * r + k / 2][2 * c + k % 2];
            if (!open) continue;
            put_block(m, r, c, words);
            for (int k = 0; k < 4; k++)
                solid_[2 * r + k / 2][2 * c + k % 2] = (words[k] & 0x8000) ? 1 : 0, brk_[2 * r + k / 2][2 * c + k % 2] = (words[k] >> 14) == 3;
            put++;
        }
    fprintf(stderr, "dig box: the %s box at %.0f,%.0f shut in by %d blocks\n", pick->kind ? "question" : "star", double(pick->x), double(pick->y), put);
}

static bool shoot_old() {
    static const bool v = getenv("AK_SHOOT_OLD") != nullptr;
    return v;
}

void Arena::cpu(int i, uint8_t& pad) {
    cpu_move(i, pad);
    if (!shoot_old()) cpu_shoot(i, pad);
}

bool Arena::shot_lines_up(int i, int j, bool right, float* along) const {
    const Fighter& p = f_[i];
    const Fighter& o = f_[j];
    const bool copter = p.ride == kCopter;
    const float dir = right ? 1.f : -1.f, v = copter ? 4.5f : 4.f;
    const int life = copter ? 50 : kBraceletShotLife;
    float x = p.x + dir * (copter ? 14.f : 12.f);
    const float y = p.y - kShotUp;
    float ox = o.x, oy = o.y, ovy = o.vy;
    for (int k = 0; k < life; k++) {
        x += dir * v;
        if (x < kOx || x > kOx + 8 * kW || solid_at(x, y)) return false;
        ox += std::clamp(o.vx, -2.f, 2.f) * (o.ground ? 0.5f : 1.f);
        if (!o.ground && !o.ride) ovy = std::min(ovy + kGravity, 4.f), oy = std::min(oy + ovy, 200.f);
        const bool low = o.crouch ? std::fabs((oy - 4) - y) < 5 : std::fabs((oy - 12) - y) < 12;
        if (std::fabs(ox - x) < 8 && low) {
            if (along) *along = std::fabs(o.x - p.x);
            return true;
        }
    }
    return false;
}

float Arena::stand_off(const Fighter& p, const Fighter& o, float off) const {
    const float side = p.x >= o.x ? 1.f : -1.f;
    for (float k : {off, off - 20, off + 20, off - 40})
        for (float s : {side, -side}) {
            const float x = o.x + s * k;
            if (x < float(kOx) + 40 || x > float(kOx + 8 * kW) - 40) continue;
            if (solid_at(x, o.y + 2) && solid_at(x - 4, o.y + 2) && solid_at(x + 4, o.y + 2) && !solid_at(x, o.y - 6) &&
                !solid_at(x, o.y - 20) && !spike_at(x, o.y - 6))
                return x;
        }
    return o.x;
}

void Arena::cpu_shoot(int i, uint8_t& pad) {
    const int level = cpu_each[i] >= 0 ? cpu_each[i] : this->cpu_level;
    Fighter& p = f_[i];
    const bool copter = p.ride == kCopter;
    if (!copter && (p.power <= 0 || p.ride || p.shield > 0 || p.capsule || p.crouch)) return;
    if (level < 2) pad &= uint8_t(~sms::kB1);
    if (p.hurt > 0 || p.fly > 0 || countdown_ > kGoShown || over_ > 0) return;
    int best = -1, behind = -1;
    float bd = 1e9f;
    for (int j = 0; j < 4; j++) {
        if (j == i || mates(i, j)) continue;
        const Fighter& o = f_[j];
        if (o.who == Who::Off || o.dead || o.stocks <= 0 || o.safe > 0 || o.inv > 0 || o.shield > 0 || o.launch) continue;
        float along = 0;
        const float reach = level == 0 ? 110.f : 1e9f;
        if (shot_lines_up(i, j, p.right, &along) && along < reach && along < bd) bd = along, best = j;
        else if (behind < 0 && shot_lines_up(i, j, !p.right, &along) && along < reach && along > 20) behind = j;
    }
    const int react_lo = level == 2 ? 0 : level == 1 ? 10 : 30, react_hi = level == 2 ? 3 : level == 1 ? 26 : 64;
    const int rest = level == 2 ? 0 : level == 1 ? 40 : 120;
    if (p.hurt > 0 || p.punch > 0) p.aim_at = -1;
    if (best >= 0 && p.aim_at < 0 && int(frame_) - p.last_shot >= rest)
        p.aim_at = int(frame_) + react_lo + rand() % (react_hi - react_lo + 1), p.aim_on = best;
    bool fire = false;
    if (p.aim_at >= 0 && int(frame_) >= p.aim_at && p.cool <= 0 && p.punch == 0) {
        const Fighter& o = f_[size_t(p.aim_on)];
        const bool front = p.right ? o.x > p.x : o.x < p.x;
        if (best >= 0 || (level < 2 && !o.dead && o.stocks > 0 && front && std::fabs(o.y - p.y) < 28)) fire = true;
        else if (level == 0 && !o.dead && o.stocks > 0) fire = true;
        else if (level == 1 && !o.dead && o.stocks > 0 && front && rand() % 2 == 0) fire = true;
        else p.aim_at = -1;
    }
    if (fire) {
        if (p.prev & sms::kB1) pad &= uint8_t(~sms::kB1);
        else {
            pad |= sms::kB1;
            if (p.ground && !copter) pad &= uint8_t(~(sms::kLeft | sms::kRight));
            p.aim_at = -1, p.last_shot = int(frame_);
        }
    } else if (best < 0 && behind >= 0 && p.cool <= 2 && p.punch == 0 && (level > 0 || rand() % 4 == 0)) {
        pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (p.right ? sms::kLeft : sms::kRight));
    }
}

void Arena::cpu_move(int i, uint8_t& pad) {
    const int cpu_level = cpu_each[i] >= 0 ? cpu_each[i] : this->cpu_level;
    Fighter& p = f_[i];
    pad = 0;
    p.nav_ctl = false;
    const uint32_t ps = seed_ * 2654435761u + uint32_t(i) * 40503u + 7u;
    float aggro = 0.55f + float((ps >> 3) % 5) * 0.1f;
    bool greedy = (ps >> 7) % 3 == 0, cunning = (ps >> 11) % 3 != 0;
    const int persona = persona_[i];
    if (persona == kBrawler) aggro = std::max(aggro, 0.95f) * 1.25f, greedy = false;
    else if (persona == kRunner) aggro *= 0.7f, greedy = true;
    else if (persona == kSneak) cunning = true;
    if (cpu_level == 0) aggro *= 0.6f, greedy = cunning = false;
    if (cpu_level == 2) aggro = std::min(1.3f, aggro * 1.3f), cunning = true;
    auto alive = [&](int j) { return j >= 0 && j < 4 && f_[j].who != Who::Off && f_[j].stocks > 0 && !f_[j].dead && f_[j].launch == 0; };
    static const bool dig_solo = getenv("AK_DIG_SOLO") != nullptr;
    auto hurtable = [&](int j) { return !dig_solo && alive(j) && !mates(i, j) && f_[j].safe == 0 && f_[j].inv == 0 && f_[j].shield == 0; };
    if (p.avoid_t > 0) p.avoid_t--;
    if (p.shun_t > 0) p.shun_t--;
    int t = p.target;
    if (!hurtable(t) || (frame_ + i * 5) % 20 == 0) {
        float bs = 1e9f;
        int bt = -1;
        const bool armed = p.power > 0 || p.ride || p.inv > 0 || p.shield > 0;
        for (int j = 0; j < 4; j++) {
            if (j == i || !hurtable(j)) continue;
            const Fighter& o = f_[j];
            float sc = std::fabs(o.x - p.x) + 1.5f * std::fabs(o.y - p.y);
            sc -= 28.f * float(lives - o.stocks);
            if (j == p.target) sc -= 30;
            if (j == p.last_by && frame_ - p.last_at < 600) sc -= 45;
            if (o.who == Who::Human) sc -= 20;
            if (!armed && (o.power > 0 || o.ride)) sc += 70;
            if (j == p.avoid && p.avoid_t > 0) sc += 400;
            for (int q = 0; q < 4; q++)
                if (q != i && q != j && !mates(i, q) && f_[q].who != Who::Off && !f_[q].dead && f_[q].shield > 0 &&
                    std::fabs(f_[q].x - o.x) < 40 && std::fabs(f_[q].y - o.y) < 30)
                    sc += 250;
            if (sc < bs) bs = sc, bt = j;
        }
        if (bt != p.target) p.prog_d = 1e9f, p.prog_t = 0;
        t = p.target = bt;
    }
    if (t >= 0) {
        const float d = std::fabs(f_[t].x - p.x) + std::fabs(f_[t].y - p.y);
        if (d < p.prog_d - 6) p.prog_d = d, p.prog_t = 0;
        else if (d > 30 && ++p.prog_t > 120) p.avoid = t, p.avoid_t = 300, p.target = -1, t = -1, p.prog_d = 1e9f, p.prog_t = 0;
    }
    float best = t >= 0 ? std::fabs(f_[t].x - p.x) + std::fabs(f_[t].y - p.y) : 1e9f;
    float gx = t >= 0 ? f_[t].x : 128, gy = t >= 0 ? f_[t].y : p.y;
    if (!shoot_old() && t >= 0) {
        const Fighter& o = f_[t];
        if (p.power > 0 && !p.ride) gx = stand_off(p, o, 90);
        else if (p.ride == kCopter) {
            const float side = p.x >= o.x ? 1.f : -1.f;
            gx = std::clamp(o.x + side * 110.f, float(kOx) + 60, float(kOx + 8 * kW) - 60);
            if (gx == float(kOx) + 60 || gx == float(kOx + 8 * kW) - 60) gx = o.x - side * 110.f;
            gy = std::max(o.y + 8.f, 44.f);
        }
    }
    static const bool nav_off = getenv("AK_NAV_OLD") != nullptr;
    for (const Thing& th : things_)
        if (th.ground && ((th.kind < 10 && !(p.ride && (th.kind == kBracelet || th.kind == kPowder || th.kind == kCane || th.kind == kGlove || th.kind == kCapsuleA ||
                                                         th.kind == kCapsuleB))) ||
                          (th.kind >= 10 && th.kind < 20 && !p.ride))) {
            if (p.nav_ign_t > 0 && std::fabs(th.x - p.nav_ign_x) < 24 && std::fabs(th.y - p.nav_ign_y) < 16) continue;
            if (p.shun_t > 0 && std::fabs(th.x - p.shun_x) < 24 && std::fabs(th.y - p.shun_y) < 24) continue;
            float d = std::fabs(th.x - p.x) + std::fabs(th.y - p.y);
            if ((th.kind == kRiceBall || th.kind == kLife) && p.stocks <= 2) d *= 0.35f;
            else if (greedy) d *= 0.6f;
            if (!nav_off) {
                if (th.kind == kGlove || th.kind == kBracelet) d *= 0.75f;
                if (std::fabs(th.x - p.item_x) < 4 && std::fabs(th.y - p.item_y) < 4) d *= 0.6f;
            }
            if (d < best * 0.8f) best = d, gx = th.x, gy = th.y, t = -2;
        }
    p.item_x = t == -2 ? gx : -1000.f, p.item_y = gy;
    static const bool dig_off = getenv("AK_DIG_OFF") != nullptr;
    DigPlan& dp = dig_plan_[i];
    const bool dig = !nav_off && !dig_off && dig_built_;
    if (dp.ign_t > 0) dp.ign_t--;
    float box_x = -1000, box_y = 0;
    if (dig && p.ground && !p.ride && (dp.gen != dig_gen_ || frame_ - dp.at >= 15)) dig_think(i, cpu_level);

    if (t != -2 && p.ride == 0 && p.power == 0)
        for (const Intact& b : intact_) {
            if (b.kind == 2) continue;
            if (p.shun_t > 0 && std::fabs(b.x - p.shun_x) < 24 && std::fabs(b.y - p.shun_y) < 24) continue;
            bool some_open = false;
            if (dig) {
                if (dp.ok && std::fabs(dp.bx - b.x) < 4 && std::fabs(dp.by - b.y) < 4) continue;
                bool none = false;
                for (const auto& q : dp.noway) none |= std::fabs(q.first - b.x) < 4 && std::fabs(q.second - b.y) < 4;
                if (none) continue;
                for (const auto& q : dp.open) some_open |= std::fabs(q.x - b.x) < 4 && std::fabs(q.y - b.y) < 4;
            }
            for (int side : {-1, 1}) {
                if (some_open) {
                    bool ok = false;
                    for (const auto& q : dp.open) ok |= std::fabs(q.x - b.x) < 4 && std::fabs(q.y - b.y) < 4 && q.side == side;
                    if (!ok) continue;
                }
                float sx = b.x + float(side) * 18;
                const int bc = int(std::floor((sx - kOx) / 8)), br = int(std::floor(b.y / 8));
                if (solid_at(sx, b.y) && bc >= 0 && bc < kW && br >= 0 && br < 24 && brk_[br][bc]) sx = b.x + float(side) * 34;
                if (solid_at(sx, b.y)) continue;
                float gy2 = -1;
                for (float y = b.y + 8; y < 192 && gy2 < 0; y += 8)
                    if (solid_at(sx, y)) gy2 = std::floor(y / 8) * 8;
                if (gy2 < 0 || gy2 - b.y > 44) continue;
                if (!guard_off() && (spike_at(sx - 4, gy2 - 6) || spike_at(sx + 4, gy2 - 6))) continue;
                float d = std::fabs(sx - p.x) + std::fabs(gy2 - p.y);
                if (dig && dp.dug > 0 && std::fabs(dp.bx - b.x) < 4 && std::fabs(dp.by - b.y) < 4) d *= 0.5f;
                if (dig && std::fabs(dp.last_x - b.x) < 4 && std::fabs(dp.last_y - b.y) < 4) d *= 0.6f;
                if (d < best * 0.6f) box_x = b.x, box_y = b.y;
                if (d < best * 0.6f) best = d, gx = sx, gy = gy2, t = -4, p.box_side = side;
            }
        }
    bool dig_now = false;
    float dig_d = std::fabs(dp.bx - p.x) + std::fabs(dp.by + 8 - p.y) + dp.cost;
    if (dp.t > 0 || dp.dug > 0) dig_d *= 0.6f;
    if (dig && dp.ok && t != -2 && p.ride == 0 && p.power == 0 && dig_d < best * 0.6f) {
        best = dig_d, gx = dp.gx, gy = dp.gy, t = -4, p.box_side = dp.side, dig_now = true, box_x = dp.bx, box_y = dp.by;
        if (countdown_ <= kGoShown && ++dp.t > dp.lim + (cpu_level == 2 ? 120 : cpu_level == 1 ? 60 : 0)) {
            if (log) fprintf(stderr, "arena f%d: P%d gives up digging to the box at %.0f,%.0f\n", frame_, i + 1, double(dp.bx), double(dp.by));
            dp.ign_x = dp.bx, dp.ign_y = dp.by, dp.ign_t = 600, dp.ok = false, dp.row = dp.col = -1, dp.at = -1000;
        }
    }
    if (t == -4) dp.last_x = box_x, dp.last_y = box_y;
    else dp.last_x = -1000;
    static const int dig_trace = getenv("AK_DIG_TRACE") ? atoi(getenv("AK_DIG_TRACE")) : 0;
    if (dig_trace == i + 1)
        fprintf(stderr, "digtr f%d P%d at %.1f,%.1f g %d right %d t %d goal %.0f,%.0f plan %d box %.0f,%.0f next %d,%d (%d) from %.0f,%.0f side %d t %d shut %zu open %zu\n",
                frame_, i + 1, double(p.x), double(p.y), int(p.ground), int(p.right), t, double(gx), double(gy), int(dp.ok), double(dp.bx), double(dp.by), dp.col,
                dp.row, dp.row >= 0 ? brk_[dp.row][dp.col] : -1, double(dp.gx), double(dp.gy), dp.side, dp.t, dp.shut.size(), dp.open.size());
    if (t == -1 && best > 1e8f && !dig_solo) {
        float bd = 1e9f;
        for (int j = 0; j < 4; j++)
            if (j != i && alive(j) && !mates(i, j) && f_[j].shield == 0) {
                const float d = std::fabs(f_[j].x - p.x) + std::fabs(f_[j].y - p.y);
                if (d < bd) bd = d, gx = f_[j].x + (p.x < f_[j].x ? -36.f : 36.f), gy = f_[j].y, t = -6;
            }
    }
    for (const Thing& th : things_) {
        if (th.kind != 24 || p.inv > 0 || p.shield > 0) continue;
        const float gd = std::hypot(th.x - p.x, th.y - (p.y - 12));
        if (gd > (th.aux == i ? 130.f : 90.f)) continue;
        float bs = -1e9f;
        for (const auto& sp : spots_) {
            const float ds = std::hypot(sp.first - p.x, sp.second - p.y), dg = std::hypot(sp.first - th.x, sp.second - 12 - th.y);
            if (ds > 150 || dg < gd + 24) continue;
            if ((sp.first - p.x) * (th.x - p.x) > 0 && std::fabs(th.x - p.x) < std::fabs(sp.first - p.x)) continue;
            const float sc = dg - 0.4f * ds;
            if (sc > bs) bs = sc, gx = sp.first, gy = sp.second, t = -3;
        }
        if (bs < -1e8f) {
            gx = p.x + (p.x >= th.x ? 72.f : -72.f), gy = p.y, t = -3;
            if (!solid_at(gx, p.y + 4) && !solid_at(gx, p.y + 20)) gx = p.x + (p.x >= th.x ? -72.f : 72.f);
        }
    }
    if (p.inv == 0 && p.shield == 0 && !dig_solo)
        for (int j = 0; j < 4; j++) {
            if (j == i || !alive(j) || mates(i, j) || (f_[j].inv == 0 && f_[j].shield == 0)) continue;
            const Fighter& o = f_[j];
            if (std::fabs(o.x - p.x) < 72 && std::fabs(o.y - p.y) < 40) {
                gx = p.x + (p.x >= o.x ? 72.f : -72.f), gy = p.y, t = -3;
                if (!solid_at(gx, p.y + 4) && !solid_at(gx, p.y + 20)) gx = p.x + (p.x >= o.x ? -72.f : 72.f);
            }
        }
    if (t >= 0 && !p.ride && p.power == 0 && p.glove == 0 && p.inv == 0 && p.shield == 0 && (persona == kSneak || persona == kRunner)) {
        const Fighter& o = f_[t];
        const float dx = o.x - p.x, dy = o.y - p.y, d = std::fabs(dx) + std::fabs(dy);
        const bool back_turned = (o.right && dx > 0) || (!o.right && dx < 0);
        const bool opening = o.hurt > 0 || o.punch > 0 || !o.ground || o.stocks <= 1 || (o.ride == 0 && back_turned);
        if (persona == kSneak && !opening && d > 22 && d < 140) {
            gx = o.x + (dx > 0 ? -44.f : 44.f), gy = o.y, t = -6;
            if (!solid_at(gx, o.y + 4) && !solid_at(gx, o.y + 20)) gx = o.x + (dx > 0 ? 44.f : -44.f);
        } else if (persona == kRunner && d < 72 && !(o.hurt > 0 || o.stocks <= 1 || (back_turned && std::fabs(dx) < 24))) {
            const float ax = p.x + (dx > 0 ? -80.f : 80.f);
            if (solid_at(ax, p.y + 4) || solid_at(ax, p.y + 20)) gx = ax, gy = p.y, t = -3;
        }
    }
    auto floor_below = [&](float x) {
        for (float y = std::max(p.y, 0.f); y < 192; y += 8)
            if (solid_at(x, y)) return true;
        return false;
    };
    const bool skimming = p.ride == kBoat && p.ground;
    const bool lost = !skimming && ((!floor_below(p.x) && !(p.ground && (floor_below(p.x - 6) || floor_below(p.x + 6)))) || (p.y > 170 && !p.ground));
    if (shower_state_ >= 1 && shower_c0_ >= 0) {
        const float x0 = float(kOx + 8 * shower_c0_) - 14, x1 = float(kOx + 8 * (shower_c1_ + 1)) + 14;
        if ((p.x > x0 && p.x < x1) || (gx > x0 && gx < x1)) gx = p.x - x0 < x1 - p.x ? x0 - 10 : x1 + 10, gy = p.y, t = -1;
    }
    for (const Crusher& k : crushers_)
        if (k.state == 1 || k.state == 2) {
            const float x0 = float(kOx + 16 * k.bc) - 12, x1 = float(kOx + 16 * k.bc + 16) + 12;
            if ((p.x > x0 && p.x < x1) || (gx > x0 && gx < x1)) gx = p.x - x0 < x1 - p.x ? x0 - 8 : x1 + 8, gy = p.y, t = -1;
        }
    if (storm_.on && (storm_.state == 2 || storm_.state == 3 || storm_.state == 4) && (frame_ + int(i) * 7) % 4 != 0) {
        const float x0 = storm_.x + 12 - 18, x1 = storm_.x + 12 + 18;
        if ((p.x > x0 && p.x < x1) || (gx > x0 && gx < x1)) gx = p.x - x0 < x1 - p.x ? x0 - 8 : x1 + 8, gy = p.y, t = -1;
    }
    if (p.ground && std::fabs(p.vx) < 0.05f && p.punch == 0 && t != -5) p.still++;
    else p.still = 0;
    if (p.still > 24 && p.wander_t <= 0) {
        std::vector<std::pair<float, float>> tops;
        for (int r = 4; r < 24; r++)
            for (int c = 1; c + 1 < kW; c++) {
                const float wx = float(kOx + 8 * c + 4), wy = float(8 * r);
                if (solid_[r][c] && !solid_[r - 1][c] && !solid_[r - 2][c] && !deadly_[r - 1][c] && !spike_at(wx, wy - 6) &&
                    std::fabs(wx - p.x) > 24)
                    tops.push_back({wx, wy});
            }
        std::vector<std::pair<float, float>> near;
        for (const auto& w : tops)
            if (std::fabs(w.first - p.x) < 72 && std::fabs(w.second - p.y) < 20) near.push_back(w);
        for (int tries = 0; tries < 12 && !near.empty(); tries++) {
            const size_t k = size_t(rand()) % near.size();
            const auto [wx, wy] = near[k];
            near[k] = near.back(), near.pop_back();
            float nx, ny;
            bool jump;
            if (route(p.x, p.y, wx, wy, nx, ny, jump) && !(jump && std::fabs(nx - p.x) > 40)) {
                p.wander_x = wx, p.wander_y = wy, p.wander_t = 60 + int(rand() % 60), p.still = 0;
                tops.clear();
                break;
            }
        }
        for (int tries = 0; tries < 16 && !tops.empty(); tries++) {
            const size_t k = size_t(rand()) % tops.size();
            const auto [wx, wy] = tops[k];
            tops[k] = tops.back(), tops.pop_back();
            float nx, ny;
            bool jump;
            if (route(p.x, p.y, wx, wy, nx, ny, jump)) {
                p.wander_x = wx, p.wander_y = wy, p.wander_t = 60 + int(rand() % 60), p.still = 0;
                break;
            }
        }
        if (p.wander_t <= 0 && p.still > 60) p.wander_x = p.x + (p.right ? -40.f : 40.f), p.wander_y = p.y, p.wander_t = 30, p.still = 0;
    }
    if (p.wander_t > 0) {
        p.wander_t--;
        if (std::fabs(p.wander_x - p.x) < 6 && std::fabs(p.wander_y - p.y) < 6) p.wander_t = 0;
        else if (t != -3) gx = p.wander_x, gy = p.wander_y, t = -6;
    }
    if (lost && t != -3) gx = 128, gy = 120;
    p.plan = lost ? 5 : t == -2 ? 4 : 3;
    if (p.ground && !p.ride && !lost)
        for (const Thing& th : things_)
            if ((th.kind == 20 || th.kind == 22 || th.kind == 27) && th.owner != i && th.life > 0) {
                const float ahead = (p.x - th.x) * (th.vx > 0 ? 1.f : -1.f);
                if (ahead > -6 && ahead < 70 && std::fabs((p.y - kShotUp) - th.y) < 8) {
                    pad = sms::kDown;
                    return;
                }
            }
    p.think = 0;
    int press = 0;
    if (cunning && trap_c0_ >= 0 && trap_state_ == 0 && !lost && p.ground) {
        const float tx0 = float(kOx + 16 * trap_c0_), tx1 = tx0 + 16.f * float(trap_w_), ty = float(16 * trap_r_);
        bool victim = false;
        for (int j = 0; j < 4; j++)
            if (j != i && hurtable(j) && std::fabs(f_[j].y - ty) < 20 &&
                ((f_[j].x > tx0 && f_[j].x < tx1) || (f_[j].x > tx0 - 24 && f_[j].x <= tx0 && f_[j].vx > 0.3f) ||
                 (f_[j].x >= tx1 && f_[j].x < tx1 + 24 && f_[j].vx < -0.3f)))
                victim = true;
        const float bx = button_x_ + 8, by = button_y_ + 16;
        if (victim && std::fabs(p.x - bx) < 160 && std::fabs(p.y - by) < 24 && !(p.x > tx0 - 4 && p.x < tx1 + 4))
            gx = bx + (p.x < bx ? -15.f : 15.f), gy = p.y, t = -5, press = p.x < bx ? 1 : -1;
        else if (t != -3 && t != -2 && p.ambush >= 0 && (t < 0 || std::fabs(f_[t].x - p.x) + std::fabs(f_[t].y - p.y) > 110) && std::fabs(p.y - by) < 40) {
            bool taken = false;
            for (int j = 0; j < 4; j++)
                if (j != i && alive(j) && std::fabs(f_[j].x - bx) < 24 && std::fabs(f_[j].y - by) < 8) taken = true;
            if (!taken) {
                const float side = bx < (tx0 + tx1) / 2 ? -1.f : 1.f;
                const float wx = bx + side * 15.f;
                if (wx > float(kOx) + 10 && wx < float(kOx + 8 * kW) - 10) {
                    gx = wx, gy = by, t = -7, press = side < 0 ? 1 : -1;
                    if (++p.ambush > 180) p.ambush = -360;
                }
            }
        }
    }
    if (t != -7 && p.ambush != 0) p.ambush += p.ambush < 0 ? 1 : -p.ambush;
    p.goal_x = gx, p.goal_y = gy;
    static const bool nav_old = getenv("AK_NAV_OLD") != nullptr;
    if (!nav_old && ((!lost && t != -5 && t != -7) || p.nav_air || p.nav_drop)) {
        bool danger = false;
        for (const Thing& th : things_)
            danger |= th.kind == 24 && std::fabs(th.x - p.x) < 72 && std::fabs(th.y - (p.y - 12)) < 40;
        for (int j = 0; j < 4; j++)
            danger |= j != i && alive(j) && !mates(i, j) && (f_[j].shield > 0 || f_[j].inv > 0) && std::fabs(f_[j].x - p.x) < 96 &&
                      std::fabs(f_[j].y - p.y) < 36;
        for (const Enemy& e : enemies_)
            danger |= e.gone == 0 && (p.ride != kBike || e.kind == 1 || bike_old()) && std::fabs(e.x - p.x) < 44 && std::fabs(e.y - p.y) < 28;
        uint8_t np = 0;
        if ((!danger || p.nav_air) && nav(i, cpu_level, gx, gy, t, np)) {
            pad = np;
            const bool run_up = p.ground && std::fabs(p.vx) > 0.5f;
            for (int j = 0; j < 4 && !(pad & sms::kB2); j++) {
                if (j == i || !hurtable(j) || run_up) continue;
                const float odx = f_[j].x - p.x, ody = f_[j].y - p.y;
                const float keen = cpu_level == 2 ? 0.9f : aggro * 0.5f;
                if (std::fabs(odx) < 26 && std::fabs(ody) < 18 && (odx > 0) == p.right && p.punch == 0 && p.shield == 0 &&
                    float(rand() % 100) < keen * 100.f) {
                    pad |= sms::kB1;
                    break;
                }
            }
            return;
        }
    }
    float dx = gx - p.x;
    const float dy = gy - p.y;
    bool climb = false;
    if (p.ground && !lost && (std::fabs(gy - p.y) > 12 || std::fabs(gx - p.x) > 40)) {
        float nx, ny;
        bool jump;
        if (route(p.x, p.y, gx, gy, nx, ny, jump) && (std::fabs(ny - p.y) > 4 || std::fabs(nx - p.x) > 12)) {
            gx = nx, gy = ny;
            dx = gx - p.x;
            if (jump && std::fabs(dx) < 64) climb = true, p.plan = 1;
            else if (ny > p.y + 4) climb = false, p.plan = 2;
        }
    }
    bool over = false;
    if (t >= 0 && !climb && std::fabs(gy - p.y) <= 20) {
        const Fighter& o = f_[t];
        int side = p.x < o.x ? -1 : 1;
        if (cunning) {
            auto bad = [&](float x) {
                for (float y = o.y + 2; y < 192; y += 8)
                    if (solid_at(x, y)) return spike_at(x, y - 8) || spike_at(x, y - 16);
                return true;
            };
            float dl = 1e9f, dr = 1e9f;
            for (float k = 16; k <= 96; k += 8) {
                if (dl > 1e8f && bad(o.x - k)) dl = k;
                if (dr > 1e8f && bad(o.x + k)) dr = k;
            }
            if (std::min(dl, dr) < 90) side = dl < dr ? 1 : -1;
        }
        const float want_x = o.x + float(side) * 15.f;
        dx = want_x - p.x;
        const bool wrong = (p.x - o.x) * float(side) < 0;
        if (wrong && std::fabs(p.x - o.x) < 30 && p.ground && std::fabs(o.y - p.y) < 8 && o.ground) over = true;
        if (!wrong && std::fabs(p.x - o.x) < 24 && std::fabs(p.x - o.x) > 6) dx = 0, p.right = o.x > p.x;
        if (p.shield > 0) dx = o.x - p.x, over = false;
        if (p.power > 0 && !p.ride && shoot_old() && std::fabs(o.y - p.y) < 14) {
            const float ad = std::fabs(p.x - o.x), away = p.x >= o.x ? 1.f : -1.f;
            const float keep = ad < 50 ? o.x + away * 70.f : ad > 120 ? o.x + away * 100.f : p.x;
            dx = keep - p.x, over = false;
            if (std::fabs(dx) <= 3) p.right = o.x > p.x;
        }
        if (p.power > 0 && !p.ride && !shoot_old() && o.y - p.y > -25 && o.y - p.y < 3) {
            const float ad = std::fabs(p.x - o.x), away = p.x >= o.x ? 1.f : -1.f;
            float keep = ad < 60 ? o.x + away * 90.f : ad > 140 ? o.x + away * 110.f : p.x;
            if (ad < 60 && (solid_at(p.x + away * 10, p.y - 8) || solid_at(p.x + away * 10, p.y - 18))) keep = p.x;
            dx = keep - p.x, over = false;
            if (std::fabs(dx) <= 3) dx = 0, p.right = o.x > p.x;
        }
    }
    if (std::fabs(dx) > 3) pad |= dx > 0 ? sms::kRight : sms::kLeft;
    bool gap_jump = false;
    static const int trace_p = getenv("AK_CPU_TRACE") ? atoi(getenv("AK_CPU_TRACE")) : 0;
    if (trace_p == i + 1) fprintf(stderr, "cpu f%d P%d at %.1f,%.1f t %d g %.1f,%.1f dx %.1f climb %d over %d plan %d wander %d %.0f,%.0f pad %02x lost %d\n", frame_, i + 1, double(p.x), double(p.y), t, double(gx), double(gy), double(dx), int(climb), int(over), p.plan, p.wander_t, double(p.wander_x), double(p.wander_y), pad, int(lost));
    auto floor_under = [&](float x) {
        for (float fx : {x - 4.f, x + 4.f}) {
            bool any = false;
            float y = p.y + 2;
            for (; y < 192 && !any; y += 8) any = solid_at(fx, y);
            if (!any || spike_at(fx, y - 16)) return false;
            for (const Trap& tr : traps_)
                if (fx >= tr.x && fx < tr.x + 16 && y - 8 >= tr.y && y - 8 < tr.y + 8) return false;
        }
        return true;
    };
    if ((pad & (sms::kLeft | sms::kRight)) && p.ground && !lost) {
        const float dir = (pad & sms::kRight) ? 1.f : -1.f;
        const float stop = p.vx * dir > 0 ? p.vx * p.vx / 0.5f : 0.f;
        const bool planned_drop = p.plan == 2 && floor_under(gx) && (gx - p.x) * dir > 0 && floor_under(p.x + dir * 10) &&
                                  (floor_under(p.x + dir * 18) || std::fabs(gx - p.x) < 18) && p.vx * dir < 1.2f;
        const bool back_on = !floor_under(p.x) && floor_under(p.x + dir * 16) && floor_under(p.x + dir * 24);
        if (!planned_drop && !back_on && (!floor_under(p.x + dir * (8 + stop)) || !floor_under(p.x + dir * (14 + stop)))) {
            bool across = false;
            float dnear = 0;
            for (float d = 24; d <= 72 && !across; d += 8)
                for (int h = -5; h <= 1 && !across; h++)
                    if (solid_at(p.x + dir * d, p.y + h * 8 + 2) && !solid_at(p.x + dir * d, p.y + h * 8 - 6)) across = true, dnear = d;
            const bool there = (gx - p.x) * dir > std::min(30.f, dnear - 4);
            if (across && there && p.ride != kBoat && (floor_under(p.x + dir * 8) || dnear <= 32)) pad |= sms::kB2, gap_jump = true;
            else if (p.ride != kBoat && p.ride != kCopter)
                pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (p.vx * dir > 0.2f ? (dir > 0 ? sms::kLeft : sms::kRight) : 0));
        }
    }
    if (!(pad & (sms::kLeft | sms::kRight)) && p.ground && !lost && std::fabs(p.vx) > 0.2f && p.ride != kBoat && p.ride != kCopter) {
        const float vd = p.vx > 0 ? 1.f : -1.f, stop = p.vx * p.vx / 0.25f;
        if (!floor_under(p.x + vd * (6 + stop))) pad |= vd > 0 ? sms::kLeft : sms::kRight;
    }
    if (!p.ground && p.ride != kCopter && p.hurt == 0) {
        if (!floor_under(p.x) || !floor_under(p.x + p.vx * 16)) {
            pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (p.x < 128 ? sms::kRight : sms::kLeft));
        } else if (pad & (sms::kLeft | sms::kRight)) {
            const float dir = (pad & sms::kRight) ? 1.f : -1.f;
            if (!floor_under(p.x + dir * 12) || !floor_under(p.x + p.vx * 16 + dir * 8)) pad &= uint8_t(~(sms::kLeft | sms::kRight));
        }
    }
    if (over && rand() % 3 == 0) {
        pad |= sms::kB2;
        pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (f_[t].x > p.x ? sms::kRight : sms::kLeft));
    }
    if (t == -7 && std::fabs(gx - p.x) < 5 && p.ground) {
        pad = uint8_t(pad & ~(sms::kLeft | sms::kRight | sms::kB1 | sms::kB2));
        p.right = press > 0;
        return;
    }
    if (t == -5 && std::fabs(gx - p.x) < 5) {
        pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (press > 0 ? sms::kRight : sms::kLeft));
        if (p.right == (press > 0)) pad |= (p.prev & sms::kB1) ? 0 : sms::kB1;
        return;
    }
    if (climb && p.ground && rand() % 2 == 0) {
        pad |= sms::kB2;
        pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (gx > p.x ? sms::kRight : sms::kLeft));
    }
    auto brk_at_fist = [&](bool right) {
        const int c = int(std::floor((p.x + (right ? 13.f : -13.f) - kOx) / 8));
        for (float fy : {p.y - 14.f, p.y - 6.f}) {
            const int r = int(std::floor(fy / 8));
            if (c >= 0 && c < kW && r >= 0 && r < 24 && brk_[r][c] && !skull_at(p.x + (right ? 13.f : -13.f), fy)) return true;
        }
        return false;
    };
    if (dig_now && t == -4 && std::fabs(dp.gx - p.x) < 6 && dp.gy - p.y < 60 && dp.gy - p.y > -4 && !p.ride && p.hurt == 0) {
        const bool right = p.box_side < 0;
        pad = uint8_t(pad & ~(sms::kLeft | sms::kRight | sms::kB1 | sms::kB2));
        if (brk_at_fist(right) && p.right == right) pad |= (p.prev & sms::kB1) ? 0 : sms::kB1;
        else if (p.right != right) pad |= right ? sms::kRight : sms::kLeft;
        else if (p.ground && std::fabs(dp.gy - p.y) < 4 && p.punch == 0 && std::fabs(p.vx) < 0.5f) pad |= sms::kB2;
        else if (!p.ground && p.vy < 0) pad |= sms::kB2;
        return;
    }
    const float wx = dig_now ? dp.gx : gx, wy = dig_now ? dp.gy : gy;
    if (dig && t == -4 && p.ground && !p.ride && std::fabs(wy - p.y) < 2 && std::fabs(wx - p.x) >= (dig_now ? 5.f : 7.f) && std::fabs(wx - p.x) < 24 &&
        nav_seg_at(p.x, p.y) >= 0 && nav_seg_at(p.x, p.y) == nav_seg_at(wx, wy)) {
        const float rest = std::fabs(wx - p.x), dir = wx > p.x ? 1.f : -1.f;
        pad = uint8_t(pad & ~(sms::kLeft | sms::kRight | sms::kB1 | sms::kB2));
        if (p.vx * dir < 0.75f && rest > p.vx * p.vx / 0.25f + 1.f) pad |= dir > 0 ? sms::kRight : sms::kLeft;
        return;
    }
    if (t == -4 && std::fabs(gx - p.x) < 8 && std::fabs(gy - p.y) < 48) {
        const bool right = p.box_side < 0;
        pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (right ? sms::kRight : sms::kLeft));
        if (brk_at_fist(right)) pad |= (p.prev & sms::kB1) ? 0 : sms::kB1;
        else if (p.ground && std::fabs(gy - p.y) < 4) pad |= sms::kB2;
        return;
    }
    if (!p.ground && !p.ride && p.hurt == 0 && brk_at_fist(p.right) && rand() % 2 == 0) pad |= sms::kB1;
    const float ahead = p.x + (dx > 0 ? 14.f : -14.f);
    auto brk = [&](float x, float y) {
        const int c = int(std::floor((x - kOx) / 8)), r = int(std::floor(y / 8));
        return c >= 0 && c < kW && r >= 0 && r < 24 && brk_[r][c] && !skull_at(x, y);
    };
    if (p.ground && !p.ride && std::fabs(dx) > 3 && (brk(ahead, p.y - 6) || brk(ahead, p.y - 14)) && rand() % 2 == 0) {
        p.right = dx > 0;
        pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | sms::kB1);
        return;
    }
    if (p.ground && (solid_at(ahead, p.y - 6) || dy < -20) && floor_under(ahead) && rand() % 6 == 0) pad |= sms::kB2;
    if (p.ride == kCopter && shoot_old() && (dy < -8 || lost || p.y > 150) && frame_ % 6 == i) pad |= sms::kB2;
    if (p.ride == kCopter && !shoot_old() && (dy < -3 || lost || p.y > 150) && p.thrust == 0 && !(p.prev & sms::kB2) &&
        !solid_at(p.x - 8, p.y - 44) && !solid_at(p.x + 8, p.y - 44) && !solid_at(p.x, p.y - 44))
        pad |= sms::kB2;
    p.float_up = false;
    if (p.cane > 0 && !p.ride && p.hurt == 0) {
        const bool want = (dy < -12 || lost) && p.y > 40;
        if (want && p.ground) pad |= sms::kB2;
        if (want && !p.ground) pad |= sms::kB2, p.float_up = true;
    }
    if (!p.ride && p.hurt == 0 && !lost)
        for (const Enemy& e : enemies_) {
            if (e.gone > 0) continue;
            const float edx = e.x - p.x, edy = (e.y - 7) - (p.y - 14);
            const bool punchable = e.kind != 1;
            if (punchable && std::fabs(edx) < 26 && std::fabs(edy) < 14) {
                const bool right = edx > 0;
                pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (p.right == right ? 0 : (right ? sms::kRight : sms::kLeft)));
                if (p.right == right && p.punch == 0) pad |= (p.prev & sms::kB1) ? 0 : sms::kB1;
                return;
            }
            if (e.kind != 2 && p.ground && std::fabs(e.y - p.y) < 8) {
                const bool coming = e.vx == 0 || (e.vx > 0) == (edx < 0);
                if (coming && std::fabs(edx) < 40 && std::fabs(edx) > 10 && (!punchable || std::fabs(edx) < 30)) {
                    const float away = edx > 0 ? -1.f : 1.f;
                    if (floor_under(e.x - away * 20)) {
                        pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (away > 0 ? sms::kLeft : sms::kRight) | sms::kB2);
                    } else if (floor_under(p.x + away * 16)) {
                        pad = uint8_t((pad & ~(sms::kLeft | sms::kRight | sms::kB2)) | (away > 0 ? sms::kRight : sms::kLeft));
                    }
                }
            }
        }
    if (t >= 0) {
        const Fighter& o = f_[t];
        const float odx = o.x - p.x, ody = o.y - p.y;
        const bool facing = (odx > 0) == p.right;
        if (!hurtable(t)) t = -1;
        const float keen = cpu_level == 2 ? 0.9f : aggro * 0.5f;
        if (t >= 0 && p.punch == 0 && std::fabs(odx) < 26 && std::fabs(ody) < 18 && (facing || std::fabs(odx) < 3) &&
            float(rand() % 100) < keen * 100.f)
            pad |= sms::kB1;
        const bool at_me = (o.x < p.x) == o.right;
        if (p.ground && p.ride == 0 && at_me && std::fabs(ody) < 16 &&
            o.punch > 6 && std::fabs(odx) < 34 && (cpu_level == 2 || rand() % 2 == 0))
            pad |= sms::kB2;
        if (t >= 0 && p.capsule && facing && std::fabs(odx) < 90 && std::fabs(ody) < 24 && rand() % 4 == 0) pad |= sms::kB1;
        if (t >= 0 && p.ride == kCopter && shoot_old() && std::fabs(ody) < 16 && facing && std::fabs(odx) < 180 && rand() % 8 == 0) pad |= sms::kB1;
        if (p.ride == kCopter && !facing && std::fabs(ody) < 16) pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (odx > 0 ? sms::kRight : sms::kLeft));
        if (t >= 0 && p.power > 0 && !p.ride && shoot_old() && std::fabs(ody) < 12 && facing && std::fabs(odx) < 150 && p.cool == 0 && (cpu_level == 2 || rand() % 3 == 0)) {
            pad |= sms::kB1;
            if (p.ground) pad &= uint8_t(~(sms::kLeft | sms::kRight));
        }
    }
    if (p.ground && !p.ride && p.hurt == 0 && p.inv == 0 && p.shield == 0)
        for (const Thing& th : things_) {
            if (th.kind != 24) continue;
            const float gdx = th.x - p.x, gdy = th.y - (p.y - 12);
            if (std::fabs(gdx) > 56 || std::fabs(gdy) > 30) continue;
            const float away = gdx > 0 ? -1.f : 1.f;
            bool open_way = true;
            for (float k = 8; k <= 24 && open_way; k += 8) {
                bool fl = false;
                for (float y = p.y + 2; y < p.y + 40 && !fl; y += 8) fl = solid_at(p.x + away * k, y);
                open_way = fl && !solid_at(p.x + away * k, p.y - 8) && !solid_at(p.x + away * k, p.y - 18);
            }
            if (open_way) pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (away > 0 ? sms::kRight : sms::kLeft));
            else {
                pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (away > 0 ? sms::kLeft : sms::kRight));
                if (std::fabs(gdx) < 40) pad |= sms::kB2;
            }
            break;
        }
    static const bool no_flee = getenv("AK_NO_SHIELD_FLEE") != nullptr;
    if (!no_flee && !p.ride && p.hurt == 0 && p.inv == 0 && p.shield == 0)
        for (int j = 0; j < 4; j++) {
            const Fighter& o = f_[j];
            if (j == i || mates(i, j) || o.who == Who::Off || o.dead || o.stocks <= 0 || o.shield <= 0) continue;
            const float sdx = o.x - p.x, sdy = o.y - p.y;
            if (std::fabs(sdx) > (o.vx * sdx < 0 ? 96.f : 64.f) || std::fabs(sdy) > 32) continue;
            const float away = sdx > 0 ? -1.f : 1.f;
            bool open_way = true;
            for (float k = 8; k <= 24 && open_way; k += 8) {
                bool fl = false;
                for (float y = p.y + 2; y < p.y + 40 && !fl; y += 8) fl = solid_at(p.x + away * k, y);
                open_way = fl && !solid_at(p.x + away * k, p.y - 8) && !solid_at(p.x + away * k, p.y - 18);
            }
            pad &= uint8_t(~sms::kB1);
            if (!p.ground) {
                pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (away > 0 ? sms::kRight : sms::kLeft));
                break;
            }
            if (open_way) pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (away > 0 ? sms::kRight : sms::kLeft));
            else {
                pad = uint8_t((pad & ~(sms::kLeft | sms::kRight)) | (away > 0 ? sms::kLeft : sms::kRight));
                if (std::fabs(sdx) < 40) pad |= sms::kB2;
            }
            break;
        }
    p.steer = false;
    if (!p.ground && !p.ride && p.hurt == 0 && p.fly == 0) {
        auto lands = [&](int dir, bool hold) {
            float x = p.x, y = p.y, vx = p.vx, vy = p.vy;
            int jt = p.jump_t;
            for (int k = 0; k < 120; k++) {
                if (dir) vx = std::clamp(vx + float(dir) * 0.0625f, -2.f, 2.f);
                if (jt > 0 && hold) vy = -(2.0f + std::fabs(vx) / 4), jt--;
                else jt = 0, vy = std::min(vy + kGravity, 4.f);
                x += vx;
                if (solid_at(x + (vx > 0 ? 6.f : -6.f), y - 8)) vx = 0;
                const float ny = y + vy;
                if (vy >= 0 && (solid_at(x - 4, ny) || solid_at(x + 4, ny))) return !spike_at(x, ny - 8);
                y = ny;
                if (y > 200) return false;
            }
            return true;
        };
        const int cur = (pad & sms::kRight) ? 1 : (pad & sms::kLeft) ? -1 : 0;
        const bool hold = (pad & sms::kB2) != 0;
        if (!lands(cur, hold)) {
            bool fixed = false;
            for (int d : {cur, -1, 1, 0})
                for (bool h : {true, false})
                    if (!fixed && lands(d, h)) {
                        pad = uint8_t((pad & ~(sms::kLeft | sms::kRight | sms::kB2)) | (d > 0 ? sms::kRight : d < 0 ? sms::kLeft : 0) |
                                      (h ? sms::kB2 : 0));
                        fixed = true;
                    }
            if (!fixed && p.cane > 0) pad |= sms::kB2;
            p.steer = fixed;
        }
    }
    if (p.ground && !p.ride && (pad & (sms::kLeft | sms::kRight)) && std::fabs(p.vx) < 0.05f && p.punch == 0) {
        const float wd = (pad & sms::kRight) ? 1.f : -1.f;
        if (solid_at(p.x + wd * 7, p.y - 4) || solid_at(p.x + wd * 7, p.y - 18)) p.push_t++;
        else p.push_t = 0;
        if (p.push_t > 12) {
            if (!solid_at(p.x + wd * 7, p.y - 4) && !solid_at(p.x + wd * 7, p.y - 10)) pad |= sms::kDown;
            else if (p.push_t % 20 == 13) pad |= sms::kB2;
        }
        if (p.push_t > 60) p.wander_x = p.x - wd * 48, p.wander_y = p.y, p.wander_t = 45, p.push_t = 0;
    } else if (!p.crouch) p.push_t = 0;
    if ((pad & sms::kB2) && p.ground && p.ride != kCopter) {
        const float dir = (pad & sms::kRight) ? 1.f : (pad & sms::kLeft) ? -1.f : 0.f;
        const float vx = std::clamp(p.vx + dir * 0.5f, -2.f, 2.f);
        const bool up_onto = gap_jump || (climb && gy < p.y - 4 && std::fabs(gx - p.x) < 64 && (gx - p.x) * dir > 0 && solid_at(gx, gy + 2) && !solid_at(gx, gy - 6));
        if (!up_onto && (!floor_under(p.x + vx * 36) || !floor_under(p.x + vx * 18))) pad &= uint8_t(~sms::kB2);
    }
    if (rand() % 2) pad &= uint8_t(~(sms::kB1 | kB3));
}

void Arena::guard_frame(Fighter& q, uint8_t pad) {
    const uint8_t press = uint8_t(pad & ~q.prev);
    q.prev = pad;
    if (q.poison > 0) q.poison--, q.vx = 0, q.jump_t = 0, q.rising = false;
    else if (q.hurt > 0) {
        q.hurt--;
        if (q.fly > 0) q.fly--, q.hurt = std::max(q.hurt, 2);
        else q.vx *= q.ground ? 0.85f : 0.97f;
        q.jump_t = 0, q.rising = false;
    } else move(-1, q, pad, press);
    sim_ = true;
    physics(q);
    sim_ = false;
    if (q.y < 26.f) q.y = 26.f, q.vy = std::max(q.vy, 0.f);
    if (q.punch > 0) q.punch--;
}

int Arena::guard_deadly(int i, const Fighter& q, int k, bool rival_at_button, int* under) const {
    if (q.y > 200 || q.x < kOx + 30 || q.x > kOx + 8 * kW - 30) return 1;
    if (q.inv > k || q.shield > k || q.safe > k) return 0;
    if (spike_at(q.x, q.y - 2) || spike_at(q.x, q.y - 9)) return 1;
    if (in_water(q.x, q.y - 4) || in_water(q.x, q.y - 20)) return 1;
    if (shower_state_ >= 1 && shower_c0_ >= 0 && q.x > float(kOx + 8 * shower_c0_) - 10 && q.x < float(kOx + 8 * (shower_c1_ + 1)) + 10) return 1;
    for (size_t n = 0; n < crushers_.size(); n++) {
        const Crusher& c = crushers_[n];
        const float x0 = float(kOx + 16 * c.bc);
        const bool below = q.x > x0 - 4 && q.x < x0 + 20;
        int head = c.head;
        if (c.state == 1) head = c.head + (c.t % 4 + k + 1) / 4;
        else if (c.state == 0) {
            if (n < 8) {
                if (!below || q.y <= 32) under[n] = -1;
                else if (under[n] < 0 && c.t <= k) under[n] = k;
            }
            if (n >= 8 || under[n] < 0) continue;
            head = 1 + (k - under[n]) / 4;
        }
        const int stop = c.bc < kW / 2 ? floor_row_[c.bc] - 1 : 10;
        head = std::min(head, stop);
        const float y0 = float(16 * head);
        if (below && q.y - 24 < y0 + 16 && q.y > y0) return 1;
    }
    if (storm_.on && storm_.state >= 2 && storm_.state <= 4 && std::fabs(q.x - (storm_.x + 12)) < 14 && q.y > storm_.y) return 1;
    if (rival_at_button && trap_c0_ >= 0 && trap_state_ == 0 && q.ground) {
        const float tx0 = float(kOx + 16 * trap_c0_), tx1 = tx0 + 16.f * float(trap_w_), ty = float(16 * trap_r_);
        if (q.x > tx0 - 4 && q.x < tx1 + 4 && std::fabs(q.y - ty) < 4) return 1;
    }
    if (q.ground && !q.ride)
        for (const Trap& tr : traps_)
            if (tr.cool <= k && q.x >= tr.x && q.x < tr.x + 16 && std::fabs(q.y - tr.y) < 3) return 1;
    const Fighter& p = f_[i];
    for (const Enemy& e : enemies_) {
        if (e.gone > k) continue;
        if (q.ride == kBike && e.kind != 1 && !bike_old()) continue;
        if (e.kind != 1 && std::fabs(e.x - p.x) < 30 && (e.x > p.x) == p.right) continue;
        const float ex = e.kind == 2 ? e.x : e.x + e.vx * float(k + 1);
        if (std::fabs(q.x - ex) < 10 && std::fabs((q.y - 10) - (e.y - 7)) < 14) return 2;
    }
    for (const Thing& th : things_) {
        if (th.kind != 24 || th.life <= 0) continue;
        float gx = th.x, gy = th.y;
        const int still = th.life - (60 * 20 - 60);
        const int moving = std::max(0, k + 1 - std::max(0, still));
        bool after = th.aux == i;
        if (!after) {
            float dme = std::hypot(p.x - th.x, p.y - 12 - th.y), dmin = 1e9f;
            for (int j = 0; j < 4; j++) {
                const Fighter& o = f_[j];
                if (j == i || o.who == Who::Off || o.dead || o.stocks <= 0 || o.fresh > 0 || o.inv > 0 || o.shield > 0 || o.launch) continue;
                dmin = std::min(dmin, std::hypot(o.x - th.x, o.y - 12 - th.y));
            }
            after = dme < dmin + 12;
        }
        if (after && moving > 0) {
            const float dx = q.x - gx, dy = (q.y - 12) - gy, d = std::max(1.f, std::hypot(dx, dy));
            const float go = std::min(d, 1.1f * float(moving));
            gx += dx / d * go, gy += dy / d * go;
        }
        if (std::fabs(q.x - gx) < 9 && std::fabs(q.y - 12 - gy) < 14) return 2;
    }
    return 0;
}

int Arena::guard_sim(int i, uint8_t pad, int horizon, bool rival_at_button) {
    const uint8_t way = uint8_t(pad & (sms::kLeft | sms::kRight));
    const bool jumping = (pad & sms::kB2) != 0;
    static constexpr int kThen[] = {-1, 1, 4, 8, 12, 16};
    int best = 0;
    for (int then : kThen) {
        if (best >= 2 * horizon) break;
        if (then > 0 && (!way || (then > 1 && !f_[i].ground))) continue;
        Fighter q = f_[i];
        int under[8];
        for (int& u : under) u = -1;
        int got = 2 * horizon, jump_at = -1;
        const int hold_for = then < 0 ? 8 : then;
        for (int k = 0; k < horizon; k++) {
            uint8_t pk;
            if (k < hold_for) pk = pad;
            else if (then < 0) pk = uint8_t((q.ground ? 0 : way) | (jumping && q.jump_t > 0 ? sms::kB2 : 0));
            else {
                if (jump_at < 0 && q.ground) jump_at = k;
                pk = uint8_t(way | ((jump_at >= 0 && k - jump_at < 21) || (jumping && q.jump_t > 0) ? sms::kB2 : 0));
                if (jump_at == k) q.prev = uint8_t(q.prev & ~sms::kB2);
            }
            guard_frame(q, pk);
            if (const int d = guard_deadly(i, q, k, rival_at_button, under)) {
                got = d == 1 ? k : horizon + k;
                static const bool glog = getenv("AK_GUARD_LOG") != nullptr;
                if (glog) fprintf(stderr, "  guard_sim P%d pad %02x then %d: deadly at k %d %.1f,%.1f\n", i + 1, pad, then, k, double(q.x), double(q.y));
                break;
            }
            if (k >= hold_for && q.ground && (then < 0 ? std::fabs(q.vx) < 0.05f : jump_at >= 0 && k > jump_at + 2)) {
                for (int r = k + 1; r < horizon && got == 2 * horizon; r++)
                    if (const int d = guard_deadly(i, q, r, rival_at_button, under)) got = d == 1 ? r : horizon + r;
                break;
            }
        }
        best = std::max(best, got);
    }
    return best;
}

void Arena::guard_giveup(int i, uint8_t way) {
    Fighter& p = f_[i];
    if (frame_ - p.guard_last > 30) p.guard_n = 0;
    p.guard_last = frame_;
    if (++p.guard_n > 20) {
        p.guard_n = 0;
        if (p.plan == 4 && p.item_x > -999) p.shun_x = p.item_x, p.shun_y = p.item_y, p.shun_t = 300;
        else if (dig_plan_[i].last_x > -999) p.shun_x = dig_plan_[i].last_x, p.shun_y = dig_plan_[i].last_y, p.shun_t = 300;
        else if (p.target >= 0) p.avoid = p.target, p.avoid_t = 180, p.target = -1;
        if (p.nav_link >= 0) {
            int k = 0;
            for (int j = 1; j < 4; j++)
                if (p.nav_bad_t[j] < p.nav_bad_t[k]) k = j;
            p.nav_bad[k] = p.nav_link, p.nav_bad_t[k] = 600, p.nav_link = -1;
        }
        way = uint8_t(way & (sms::kLeft | sms::kRight));
        const float dir = way == sms::kRight ? 1.f : way == sms::kLeft ? -1.f : (p.right ? 1.f : -1.f);
        p.wander_x = p.x - dir * 40, p.wander_y = p.y, p.wander_t = 45;
        if (log) fprintf(stderr, "arena f%d: P%d gives up on what's past a hazard (plan %d, goal %.0f,%.0f, target %d, link %d)\n", frame_, i + 1, p.plan, double(p.goal_x), double(p.goal_y), p.target, p.nav_link);
    }
}

void Arena::guard(int i, uint8_t& pad, int level) {
    Fighter& p = f_[i];
    if (guard_off() || p.ride == kCopter || p.hurt > 0 || p.launch || p.poison > 0 || countdown_ > kGoShown || over_ > 0) return;
    const int horizon = level == 2 ? 90 : 70, notice = level == 0 ? 14 : horizon;
    int tk = -1;
    uint8_t held = 0;
    bool rival = false;
    if (trap_c0_ >= 0 && trap_state_ == 0)
        for (int j = 0; j < 4; j++)
            if (j != i && !mates(i, j) && f_[j].who != Who::Off && !f_[j].dead && f_[j].stocks > 0 &&
                std::fabs(f_[j].x - (button_x_ + 8)) < 48 && std::fabs(f_[j].y - (button_y_ + 16)) < 24)
                rival = true;
    if (p.guard_hold > 0) {
        p.guard_hold--;
        const uint8_t keep = uint8_t((p.guard_pad & ~sms::kB2) | (pad & sms::kB1) | (!p.ground && p.jump_t > 0 && (p.guard_pad & sms::kB2) ? sms::kB2 : 0));
        tk = guard_sim(i, keep, horizon, rival);
        if (tk >= 2 * horizon) {
            const uint8_t lr = sms::kLeft | sms::kRight;
            if ((pad & lr) != (keep & lr)) guard_giveup(i, pad);
            pad = keep;
            if (!(pad & sms::kB2)) p.hold = 0;
            return;
        }
        p.guard_hold = 0, held = keep;
    }
    const uint8_t lr = sms::kLeft | sms::kRight;
    auto turned_back = [&](uint8_t to, int t) {
        return !wobble_old() && tk >= 0 && (held & lr) && (to & lr) && (to & lr) != (held & lr) && t < tk + 30;
    };
    auto stay = [&]() {
        static const bool glog = getenv("AK_GUARD_LOG") != nullptr;
        if (glog) fprintf(stderr, "guard f%d P%d at %.0f,%.0f pad %02x kept %02x (deadly in %d)\n", frame_, i + 1, double(p.x), double(p.y), pad, held, tk);
        if ((pad & lr) != (held & lr)) guard_giveup(i, pad);
        pad = held;
        p.guard_pad = held, p.guard_hold = 10;
        if (!(pad & sms::kB2)) p.hold = 0;
    };
    const int t0 = guard_sim(i, pad, horizon, rival);
    static const int gtrace = getenv("AK_GUARD_TRACE") ? atoi(getenv("AK_GUARD_TRACE")) : 0;
    if (gtrace == i + 1) fprintf(stderr, "guardtr f%d P%d at %.1f,%.1f ground %d pad %02x prev %02x t0 %d\n", frame_, i + 1, double(p.x), double(p.y), int(p.ground), pad, p.prev, t0);
    if (t0 >= 2 * horizon || t0 >= horizon + 30 || (t0 < horizon && t0 >= notice) || (t0 >= horizon && t0 - horizon >= notice)) {
        if (turned_back(pad, t0)) stay();
        return;
    }
    const uint8_t way = uint8_t(pad & (sms::kLeft | sms::kRight)), rest = uint8_t(pad & ~(sms::kLeft | sms::kRight | sms::kB2));
    const uint8_t other = way == sms::kLeft ? sms::kRight : way == sms::kRight ? sms::kLeft : 0;
    uint8_t cand[8] = {uint8_t(pad & ~sms::kB2), rest, uint8_t(pad | sms::kB2), uint8_t(rest | sms::kB2), 0, 0, 0, 0};
    int n = 4;
    if (other) cand[n++] = uint8_t(rest | other), cand[n++] = uint8_t(rest | other | sms::kB2);
    else cand[n++] = uint8_t(rest | sms::kLeft), cand[n++] = uint8_t(rest | sms::kRight), cand[n++] = uint8_t(rest | sms::kLeft | sms::kB2),
         cand[n++] = uint8_t(rest | sms::kRight | sms::kB2);
    int best = t0;
    uint8_t pick = pad;
    for (int k = 0; k < n && best < 2 * horizon; k++) {
        if (cand[k] == pad) continue;
        const int t = guard_sim(i, cand[k], horizon, rival);
        if (t > best) best = t, pick = cand[k];
    }
    if (t0 >= horizon ? best < 2 * horizon : best < horizon && (t0 >= 30 || best < t0 + 6)) pick = pad, best = t0;
    if (turned_back(pick, best)) {
        stay();
        return;
    }
    if (pick == pad) return;
    guard_giveup(i, way);
    static const bool glog = getenv("AK_GUARD_LOG") != nullptr;
    if (glog) fprintf(stderr, "guard f%d P%d at %.0f,%.0f pad %02x -> %02x (deadly in %d -> %d)\n", frame_, i + 1, double(p.x), double(p.y), pad, pick, t0, best);
    pad = pick;
    p.guard_pad = pick, p.guard_hold = 10;
    if (!(pad & sms::kB2)) p.hold = 0;
    else if (p.ground && p.hold <= 0) p.hold = 20;
}

void Arena::sound(uint8_t id) {
    if (sounds_.size() < 4) sounds_.push_back(id);
}

bool Arena::break_at(sms::Machine& m, float x, float y, int by) {
    if (x < 0 || x >= 256 || y < 0 || y >= 192) return false;
    const uint16_t nt = m.vdp.name_base();
    const int hs = m.vdp.reg[8], vs = m.vdp.reg[9];
    const int sx = int(x) / 8, sy = int(y) / 8;
    int c = ((sx * 8 - hs) & 255) / 8, r = ((sy * 8 + vs) % 224) / 8;
    auto word = [&](int rr, int cc) -> uint16_t {
        const uint16_t a = uint16_t(nt + 2 * (rr * 32 + cc));
        return uint16_t(m.vdp.vram[a & 0x3fff] | m.vdp.vram[(a + 1) & 0x3fff] << 8);
    };
    const uint16_t w = word(r, c);
    if ((w >> 14) != 3) return false;
    c &= ~1, r &= ~1;
    const uint16_t first = word(r, c);
    const int t = first & 0xff, kind = t < 0x0d ? 1 : t < 0x7c ? 2 : 3;
    const uint16_t second = word(r, c + 1);
    for (int k = 0; k < 4; k++) {
        const int rr = r + k / 2, cc = c + k % 2;
        const uint16_t a = uint16_t(nt + 2 * (rr * 32 + cc));
        const uint16_t bw = water_level_ ? open_words_[k] : rd16(rom_, sym::rom_backgroundMetatile + 2 * uint32_t(k));
        m.vdp.vram[a & 0x3fff] = uint8_t(bw & 0xff), m.vdp.vram[(a + 1) & 0x3fff] = uint8_t(bw >> 8);
        const int px = ((cc * 8 + hs) & 255) / 8, py = ((rr * 8 - vs) % 224 + 224) % 224 / 8;
        if (py < 24) solid_[py][px - kOx / 8] = (bw & 0x8000) ? 1 : 0, brk_[py][px - kOx / 8] = 0;
    }
    const float bx = float((((c * 8 + hs) & 255))) + 8, by_ = float(((r * 8 - vs) % 224 + 224) % 224) + 8;
    sound(kind == 1 ? 0xa3 : 0x8c);
    static const int dtile[4] = {0, 24, 22, 26};
    const float dv[4][2] = {{-1.2f, -3.2f}, {1.2f, -3.2f}, {-0.9f, -2.0f}, {0.9f, -2.0f}};
    for (int k = 0; k < 4; k++)
        things_.push_back({23, bx - 4 + float(k % 2) * 8, by_ - 4 + float(k / 2) * 8, dv[k][0], dv[k][1], dtile[kind], 40, false});
    int box = -1;
    for (int k = 0; k < 3; k++)
        if (first == box_words_[k][0] && second == box_words_[k][1]) box = k;
    if (box >= 0 && by >= 0 && by < 4) stats_[by].boxes++;
    static const bool dig_check = getenv("AK_DIG_CHECK") != nullptr;
    if (box >= 0 && box < 2 && dig_check) {
        int was = -2;
        for (const DigSeen& q : dig_seen_)
            if (std::fabs(q.x - bx) < 4 && std::fabs(q.y - by_) < 4) was = q.blocks;
        const DigPlan* dp = by >= 0 && by < 4 ? &dig_plan_[by] : nullptr;
        const int dug = dp && std::fabs(dp->bx - bx) < 4 && std::fabs(dp->by - by_) < 4 ? dp->dug : 0;
        fprintf(stderr, "dig check f%d: P%d (%s) breaks the %s box at %.0f,%.0f: it came %s, %d dug to it\n", frame_, by + 1,
                by >= 0 && f_[by].who == Who::Cpu ? "cpu" : "player", box ? "question" : "star", double(bx), double(by_),
                was == 0 ? "open" : was > 0 ? "shut in" : was == -1 ? "with no way" : "unseen", dug);
    }
    if (box < 0 && by >= 0 && by < 4 && dig_plan_[by].row >= 0 && std::fabs(dig_plan_[by].bx - bx) < 72 && std::fabs(dig_plan_[by].by - by_) < 72) {
        dig_plan_[by].dug++;
        if (log) fprintf(stderr, "arena f%d: P%d punches through on its way to the box at %.0f,%.0f\n", frame_, by + 1, double(dig_plan_[by].bx), double(dig_plan_[by].by));
    }
    if (box >= 0)
        for (DigPlan& q : dig_plan_)
            if (std::fabs(q.bx - bx) < 4 && std::fabs(q.by - by_) < 4) q.dug = 0;
    if (box >= 0) {
        Box b{};
        for (int k = 0; k < 4; k++) b.addr[k] = uint16_t(nt + 2 * ((r + k / 2) * 32 + c + k % 2)), b.words[k] = box_words_[box][k];
        b.due = frame_ + kBoxBack, b.x = bx, b.y = by_, b.kind = box;
        boxes_.push_back(b);
        intact_.erase(std::remove_if(intact_.begin(), intact_.end(), [&](const Intact& q) { return std::fabs(q.x - bx) < 4 && std::fabs(q.y - by_) < 4; }),
                      intact_.end());
        bool ghost = false;
        if (box == 1 && frame_ >= ghost_next_ && rand() % 4 == 0) {
            ghost = true;
            for (const Thing& th : things_)
                if (th.kind == 24 && th.life > 0) ghost = false;
            if (ghost) ghost_next_ = frame_ + 1800;
        }
        if (box == 2) {
            if (by >= 0 && std::fabs(f_[by].x - bx) < 40 && std::fabs(f_[by].y - 8 - by_) < 40) {
                f_[by].poison = 60;
                if (log) fprintf(stderr, "arena f%d: P%d is poisoned\n", frame_, by + 1);
            }
        } else if (ghost) {
            Thing g{24, bx, by_, 0, 0, by, 60 * 20, false};
            things_.push_back(g);
            if (log) fprintf(stderr, "arena f%d: P%d lets the ghost out\n", frame_, by + 1);
        } else {
            const int r2 = int(rand() % 22);
            static const int pool[] = {kBracelet, kBracelet, kBracelet, kRiceBall, kRiceBall, kRiceBall, kLife, kPowder, kPowder,
                                       kCapsuleA, kCapsuleA, kCapsuleB, kCapsuleB, kCane, kCane, 10 + kBike, 10 + kBike, 10 + kCopter,
                                       10 + kCopter, kRiceBall, kGlove, kGlove};
            const int what = box == 0 ? kBag : pool[r2 % int(sizeof pool / sizeof pool[0])];
            things_.push_back({what, bx, by_ - 4, 0, -2.5f, -1, kItemLife, false});
        }
    }
    if (log) fprintf(stderr, "arena f%d: a block breaks at %.0f,%.0f%s\n", frame_, bx, by_, box == 0 ? " (a star box)" : box == 1 ? " (a question box)" : box == 2 ? " (the skull box)" : "");
    return true;
}

void Arena::knock(int i, const char* why, bool wall) {
    Fighter& p = f_[i];
    if (!p.ride || p.ride_cool > 0) {
        if (p.ride && wall) p.vx = -p.vx * 0.5f;
        return;
    }
    if (--p.ride_hp <= 0) {
        wreck(i, why);
        return;
    }
    if (log) fprintf(stderr, "arena f%d: P%d's %s is knocked (%s, %d left)\n", frame_, i + 1, p.ride == kBike ? "bike" : p.ride == kBoat ? "boat" : "peticopter", why, p.ride_hp);
    p.ride_cool = 40;
    if (wall) p.vx = -p.vx * 0.6f - (p.vx > 0 ? 1.f : p.vx < 0 ? -1.f : 0.f);
    else p.vy = std::max(p.vy, 1.0f);
    sound(0x8b);
}

void Arena::wreck(int i, const char* why) {
    Fighter& p = f_[i];
    if (log) fprintf(stderr, "arena f%d: P%d's %s is wrecked (%s)\n", frame_, i + 1, p.ride == kBike ? "bike" : "peticopter", why);
    p.ride = 0, p.ride_t = 0, p.thrust = 0;
    p.vx = -p.vx * 0.3f, p.vy = -2.5f;
    sound(0x8b);
    for (int k = 0; k < 4; k++)
        things_.push_back({23, p.x - 4 + float(k % 2) * 8, p.y - 12 + float(k / 2) * 8, k % 2 ? 1.2f : -1.2f, k / 2 ? -2.f : -3.2f, 24, 40, false});
}

void Arena::life_log(int i, const char* why) {
    if (!log) return;
    const Fighter& p = f_[i];
    const int ago = p.last_by >= 0 ? frame_ - p.last_at : -1;
    fprintf(stderr, "arena f%d: life P%d %s (cpu %d, %s, last touched by P%d %d frames ago)\n", frame_, i + 1, why,
            cpu_each[i] >= 0 ? cpu_each[i] : cpu_level, ago >= 0 && ago <= 120 ? "fought" : "own", p.last_by + 1, ago);
}

void Arena::launch_step(int i) {
    Fighter& p = f_[i];
    p.launch++;
    p.x += p.vx, p.y += p.vy;
    const float s = p.vx > 0 ? 1.f : -1.f;
    p.vx = s * std::max(3.4f, std::fabs(p.vx) * 0.975f);
    p.vy = std::min(p.vy + 0.045f, 3.f);
    if (p.y < 26.f) p.y = 26.f, p.vy = std::max(p.vy, 0.f);
    p.hurt = 2;
    static const bool trace = getenv("AK_LAUNCH_TRACE") != nullptr;
    if (trace) fprintf(stderr, "launch f%d P%d x %.1f y %.1f vx %.2f vy %.2f\n", frame_, i + 1, double(p.x), double(p.y), double(p.vx), double(p.vy));
    if (p.x < kOx + 24 || p.x > kOx + 8 * kW - 24 || p.y > 236 || p.launch > 300) {
        if (over_ > 0) {
            p.vx = p.vy = 0;
            return;
        }
        if (log) fprintf(stderr, "arena f%d: P%d goes out the %s, launched (%d frames)\n", frame_, i + 1, p.y > 236 ? "bottom" : "side", p.launch);
        const int by = p.launch_by;
        p.launch = 0, p.launch_by = -1;
        why_ = "fist";
        ko(i, by);
    }
}

void Arena::ko(int i, int by) {
    Fighter& p = f_[i];
    if (p.dead || p.stocks <= 0) return;
    if (over_ > 0) return;
    life_log(i, why_ ? why_ : by >= 0 ? "fight" : "other");
    why_ = nullptr;
    if (time_limit <= 0) p.stocks--;
    sound(0x8b);
    if (p.stocks <= 0 && time_limit <= 0) {
        int teams_in = 0, seen[4] = {};
        for (int i = 0; i < 4; i++)
            if (f_[i].who != Who::Off && f_[i].stocks > 0 && !seen[team_of(i)]++) teams_in++;
        sound(0x89), died_at_ = frame_;
        if (teams_in > 1 && level_song_) resume_song_ = true;
    }
    if (shake) shake_t_ = 0;
    const int who = by >= 0 ? by : (p.last_by >= 0 && frame_ - p.last_at < 240 ? p.last_by : -1);
    if (log) {
        if (who >= 0 && who != i)
            fprintf(stderr, "arena f%d: P%d knocked out by P%d at %d%% (%d left)\n", frame_, i + 1, who + 1, p.damage, p.stocks);
        else fprintf(stderr, "arena f%d: P%d falls off by itself at %d%% (%d left), last stood at %.0f,%.0f, %s\n", frame_, i + 1,
                     p.damage, p.stocks, p.left_x, p.left_y,
                     (const char*[]){"?", "a planned jump", "a planned drop", "chasing", "after an item", "back to the middle", "riding", "climbing", "a climb's drop"}[p.left_how]);
    }
    if (who >= 0 && who != i && !mates(who, i)) f_[who].points++, stats_[who].ko++;
    else p.points--, stats_[i].falls++;
    stats_[i].lost++;
    p.last_by = -1;
    p.power = 0, p.glove = 0;
    p.ride = 0, p.item = 0;
    p.ax = std::clamp(p.x, -24.f, 280.f), p.ay = std::clamp(p.y, 24.f, 184.f);
    p.dead = 1;
    p.vx = p.vy = 0;
    p.x = -100;
}

void Arena::animate_tiles(sms::Machine& m) {
    if (++tile_t_ < 0x12) return;
    tile_t_ = 0;
    if (level_ < 1 || level_ > 17) return;
    const uint32_t upd = rd16(rom_, sym::rom_levelTileUpdatersPointers + 2 * uint32_t(level_ - 1));
    auto copy = [&](uint32_t frames, int n, int& idx, uint16_t vaddr, int bytes) {
        if (++idx >= n) idx = 0;
        const uint32_t p = rd16(rom_, frames + 2 * uint32_t(idx));
        const uint32_t from = 5u * 0x4000u + (p & 0x3fffu);
        for (int i = 0; i < bytes; i++) m.vdp.vram[(vaddr + i) & 0x3fff] = rd(rom_, from + uint32_t(i));
    };
    if (upd == sym::rom_updateWaterTilesA) copy(sym::rom_waterAnimatedTilesFrames, 6, tile6_, 0x1100, 0x40);
    else if (upd == sym::rom_updateSwampTiles) copy(sym::rom_swampAnimatedTilesFrames, 6, tile6_, 0x08c0, 0x40);
    else if (upd == sym::rom_updateLavaTilesA) copy(sym::rom_LavaAAnimatedTilesFrames, 4, tile4_, 0x09e0, 0x60);
    else if (upd == sym::rom_updateLavaTilesB) copy(sym::rom_LavaBAnimatedTilesFrames, 4, tile4_, 0x0b40, 0x60);
    else if (upd == sym::rom_updateWaterTilesB) {
        copy(sym::rom_BoilingWaterAnimatedTilesFrames, 4, tile4_, 0x08a0, 0x60);
        copy(sym::rom_waterAnimatedTilesFrames, 6, tile6_, 0x1100, 0x40);
    }
}

void Arena::high_item() {
    const int every = std::max(1, atoi(getenv("AK_HIGH_ITEM")));
    const int kind = getenv("AK_HIGH_KIND") ? atoi(getenv("AK_HIGH_KIND")) : kGlove;
    if (high_t0_ >= 0) {
        bool there = false;
        for (const Thing& th : things_) there |= th.aux == 99 && th.life > 0 && th.kind < 10;
        if (!there) {
            if (log) fprintf(stderr, "arena f%d: high item gone after %d frames\n", frame_, frame_ - high_t0_);
            high_t0_ = -1, high_wait_ = every;
        }
        return;
    }
    if (high_wait_ > 0 && --high_wait_ > 0) return;
    if (frame_ < 60 || spots_.empty()) return;
    std::vector<float> ys;
    for (const auto& s : spots_) ys.push_back(s.second);
    float floor_y = ys[0], most = 0;
    for (float y : ys) {
        const float n = float(std::count(ys.begin(), ys.end(), y));
        if (n > most) most = n, floor_y = y;
    }
    std::vector<std::pair<float, float>> high;
    std::vector<float> levels;
    for (const auto& s : spots_) {
        if (s.second > floor_y - 32 || s.second < 40) continue;
        bool near = false;
        for (const Fighter& q : f_)
            near |= q.who != Who::Off && !q.dead && q.stocks > 0 && std::fabs(q.x - s.first) < 64 && std::fabs(q.y - s.second) < 12;
        if (near) continue;
        high.push_back(s);
        if (std::find(levels.begin(), levels.end(), s.second) == levels.end()) levels.push_back(s.second);
    }
    if (high.empty()) {
        high_wait_ = 30;
        return;
    }
    const float lv = levels[size_t(rand()) % levels.size()];
    high.erase(std::remove_if(high.begin(), high.end(), [&](const std::pair<float, float>& s) { return s.second != lv; }), high.end());
    auto [x, y] = high[size_t(rand()) % high.size()];
    if (const char* e = getenv("AK_HIGH_XY"))
        x = float(atof(e)), y = strchr(e, ',') ? float(atof(strchr(e, ',') + 1)) : y;
    Thing th{kind, x, y, 0, 0, -1, 900, true};
    th.aux = 99;
    things_.push_back(th);
    high_t0_ = frame_, high_x_ = x, high_y_ = y;
    if (log) fprintf(stderr, "arena f%d: high item at %.0f,%.0f, %.0f over the floor\n", frame_, double(x), double(y), double(floor_y - y));
}

void Arena::thumb(Fighter& p, uint8_t& pad, int cpu_level) {
    const int want = (pad & sms::kRight) ? 1 : (pad & sms::kLeft) ? -1 : 0;
    int go = want;
    static const char* const old_env = getenv("AK_ARENA_OLD_TURNS");
    const bool old_turns = old_env && (atoi(old_env) <= 0 || frame_ < atoi(old_env));
    const int turn_t = old_turns ? (cpu_level == 0 ? 20 : cpu_level == 2 ? 8 : 12) : cpu_level == 0 ? 24 : cpu_level == 2 ? 12 : 16,
              start_t = old_turns ? (cpu_level == 0 ? 10 : cpu_level == 2 ? 1 : 3) : cpu_level == 0 ? 10 : cpu_level == 2 ? 2 : 3;
    if (want != p.cdir) {
        if (p.cdir != 0 && want != 0 && p.cdir_t < turn_t) go = 0;
        else if (p.cdir == 0 && want != 0 && p.cdir_t < start_t) go = 0;
    }
    if (!old_turns && go != 0 && p.ldir != 0 && go != p.ldir && p.ldir_t < turn_t) go = 0;
    if (go != p.cdir) p.cdir = go, p.cdir_t = 0;
    else p.cdir_t++;
    if (go != 0 && go != p.ldir) p.ldir = go, p.ldir_t = 0;
    else p.ldir_t++;
    pad = uint8_t(pad & ~(sms::kLeft | sms::kRight));
    if (go > 0) pad |= sms::kRight;
    if (go < 0) pad |= sms::kLeft;
}

void Arena::step(sms::Machine& m, const uint8_t pads[4]) {
    if (resume_song_ && over_ == 0 && frame_ - died_at_ > 20) {
        bool quiet = true;
        for (int c = 0; c < 4; c++) quiet &= !(m.ram[(sym::v_soundMusicChannels_1_flags + c * 0x20) & 0x1fff] & 0x80);
        if (quiet) {
            sound(level_song_), resume_song_ = false;
            if (shower_snd_ && (shower_state_ == 1 || shower_state_ == 2)) sound(0x9f);
        }
    }
    if (over_ > 0) resume_song_ = false;
    if (!on_) return;
    frame_++;
    animate_tiles(m);
    if (static const int rig = getenv("AK_TRAP_RIG") ? atoi(getenv("AK_TRAP_RIG")) : -1; rig >= 0 && trap_c0_ >= 0 && over_ == 0) {
        const float tx = float(kOx + 16 * trap_c0_) + 8.f * float(trap_w_), ty = float(16 * trap_r_);
        const float bx = button_x_ + 8, by = button_y_ + 16;
        if (frame_ >= rig && frame_ < rig + 44) {
            Fighter& v = f_[2];
            Fighter& a = f_[0];
            if (!v.dead && v.stocks > 0 && (frame_ < rig + 24 || v.y <= ty + 1)) v.x = tx, v.vx = 0, v.ride = 0;
            if (!v.dead && v.stocks > 0 && frame_ < rig + 24) v.y = ty, v.vy = 0, v.ground = true;
            if (frame_ < rig + 24 && !a.dead && a.stocks > 0) a.x = bx - 15, a.y = by, a.vx = a.vy = 0, a.right = true, a.ground = true, a.ride = 0;
        }
        if (frame_ == rig + 24) {
            f_[0].punch = 10;
            press_at(button_x_ + 8, button_y_ + 8, 0);
            f_[2].last_by = 0, f_[2].last_at = frame_;
        }
    }
    {
        if (shake_t_ >= 0 && shake_t_ < 10) render::g_shake_x = render::kShake[shake_t_][0], render::g_shake_y = render::kShake[shake_t_][1], shake_t_++;
        else render::g_shake_x = render::g_shake_y = 0, shake_t_ = -1;
    }
    g_sound_tick = true;
    if (!sounds_.empty() && !g_sound_req) {
        g_sound_req = sounds_.front(), sounds_.erase(sounds_.begin());
        static const bool trace_snd = getenv("AK_SOUND_TRACE") != nullptr;
        if (trace_snd) fprintf(stderr, "sound f%d %02x\n", frame_, g_sound_req);
    }
    if (match_over_) {
        end_t_++;
        {
            namespace E = render::end_anim;
            int n_in = 0;
            for (int i = 0; i < 4; i++) n_in += f_[i].who != Who::Off;
            const int t = end_t_;
            if (t == E::kSlam) sound(0xa4);
            for (int j = 0; j < n_in; j++)
                if (t == E::kDrop0 + E::kDropStep * j + E::kDropDur) sound(0x8c);
            if (t >= E::kCount0 && t < E::kCount0 + E::kCountDur && (t - E::kCount0) % 8 == 0) sound(0x8e);
            if (t == E::kBurst) sound(0xa3);
            if (t == E::kCrownLand) sound(0x8f);
            if (t == E::kCrownLand + 6) g_sound_req = 0x95;
            for (int j = 0; j < 3; j++)
                if (t == E::kFire0 + E::kFireStep * j + 12) sound(0x8b);
            for (int j = 0; j < n_in; j++)
                if (t == E::kAward0 + E::kAwardStep * j) sound(0xae);
            if (t == E::kMenu + 90) g_sound_req = 0xb0;
        }
        bool people = false;
        for (int i = 0; i < 4; i++) {
            if (f_[i].who != Who::Human) continue;
            people = true;
            const uint8_t press = uint8_t(pads[i] & ~end_prev_[i]);
            end_prev_[i] = pads[i];
            if (end_t_ < render::end_anim::kMenu) {
                if (end_t_ > 20 && (press & (sms::kB1 | sms::kB2 | sms::kUp | sms::kDown | sms::kLeft | sms::kRight))) end_t_ = render::end_anim::kMenu;
                continue;
            }
            if (press & (sms::kUp | sms::kDown | sms::kLeft | sms::kRight)) end_sel_ ^= 1, sound(0x8a);
            if (press & (sms::kB1 | sms::kB2)) {
                if (end_sel_ == 1) quit_ = true;
                else end_t_ = -1;
            }
        }
        if (!people && end_t_ > 600 + render::end_anim::kMenu) end_t_ = -1;
        if (end_t_ == -1) {
            match_over_ = false, match_winner_ = -1, end_t_ = 0;
            std::memset(wins_, 0, sizeof wins_);
            for (Stats& st : stats_) st = Stats{};
            Who who[4];
            for (int i = 0; i < 4; i++) who[i] = f_[i].who;
            std::string e;
            const uint32_t next = seed_ + 1;
            for (uint32_t k = 0; k < 4 && !begin(m, base_, next + k, who, &e); k++)
                fprintf(stderr, "arena: round on seed %u didn't start (%s)\n", next + k, e.c_str());
        }
        return;
    }
    if (over_ > 0) {
        if (over_ == 1 && match_winner_ >= 0) {
            over_ = 0, match_over_ = true, end_sel_ = 0, end_t_ = 0;
            for (uint8_t& b : end_prev_) b = 0xff;
            take_portraits(m);
            sounds_.clear();
            g_sound_req = 0xb3;
            return;
        }
        if (--over_ == 0) {
            Who who[4];
            for (int i = 0; i < 4; i++) who[i] = f_[i].who;
            std::string e;
            const uint32_t next = seed_ + 1;
            for (uint32_t k = 0; k < 4 && !begin(m, base_, next + k, who, &e); k++)
                fprintf(stderr, "arena: round on seed %u didn't start (%s)\n", next + k, e.c_str());
            return;
        }
    }
    for (Fighter& q : f_) q.lx = q.x, q.ly = q.y;
    if (static const bool nav_off = getenv("AK_NAV_OLD") != nullptr; !nav_off)
        for (const Fighter& q : f_)
            if (q.who == Who::Cpu) {
                nav_tick();
                dig_tick();
                break;
            }
    for (int i = 0; i < 4; i++) {
        Fighter& p = f_[i];
        if (p.who == Who::Off || (p.stocks <= 0 && p.dead == 0)) continue;
        if (p.dead > 0) {
            p.dead++;
            p.ay -= 1.25f;
            if (p.ay < -40) {
                p.dead = 0;
                if (p.stocks > 0) respawn(i);
            }
            continue;
        }
        if (p.enter > 0) {
            if (p.enter == kEnter - 8) sound(0xa4);
            p.enter--;
            p.vx = p.vy = 0;
            continue;
        }
        if (p.launch > 0) {
            launch_step(i);
            continue;
        }
        uint8_t pad = pads[i];
        if (p.who == Who::Human) {
            const uint8_t b1 = pad & sms::kB1, b2 = pad & sms::kB2;
            pad = uint8_t((pad & ~(sms::kB1 | sms::kB2)) | (b1 ? sms::kB2 : 0) | (b2 ? sms::kB1 : 0));
        }
        if (p.who == Who::Cpu) {
            const bool faced = p.right;
            cpu(i, pad);
            const int cpu_level = cpu_each[i] >= 0 ? cpu_each[i] : this->cpu_level;
            if (p.right != faced && p.face_t < 10 && !(getenv("AK_ARENA_OLD_TURNS") && (atoi(getenv("AK_ARENA_OLD_TURNS")) <= 0 || frame_ < atoi(getenv("AK_ARENA_OLD_TURNS"))))) p.right = faced, p.face_t++;
            else if (p.right != faced) p.face_t = 0;
            else p.face_t = std::min(99, p.face_t + 1);
            thumb(p, pad, cpu_level);
            const uint8_t lr = sms::kLeft | sms::kRight;
            if (!face_old() && p.face_t < 10 && (pad & lr) == (p.right ? sms::kLeft : sms::kRight)) pad &= uint8_t(~lr);
            if (cpu_level == 0) {
                if ((frame_ / 10 + i) % 3 != 0) pad &= uint8_t(~sms::kB1);
                if (p.ground && (frame_ + i * 97) % 240 < 45) pad &= uint8_t(~(sms::kB1 | sms::kLeft | sms::kRight));
            }
            if (p.ride != kCopter && !p.float_up && !p.steer && !p.nav_ctl) {
                if (p.hold > 0) pad |= sms::kB2, p.hold--;
                else if (p.hold < 0) pad &= uint8_t(~sms::kB2), p.hold = 0;
                else if ((pad & sms::kB2) && p.ground) p.hold = 20;
                if (p.hold == 1) p.hold = -1;
            }
            const uint8_t before = pad;
            guard(i, pad, cpu_level);
            if (!wobble_old() && (pad & lr) != (before & lr)) {
                const int go = (pad & sms::kRight) ? 1 : (pad & sms::kLeft) ? -1 : 0;
                if (go != p.cdir) p.cdir = go, p.cdir_t = 0;
                if (go != 0 && go != p.ldir) p.ldir = go, p.ldir_t = 0;
            }
        }
        if (countdown_ > kGoShown) pad = 0;
        const bool faced0 = p.right;
        control(i, pad);
        if (p.who == Who::Cpu && p.right != faced0 && !face_old()) p.face_t = 0;
        if (p.ground) p.left_x = p.x, p.left_y = p.y, p.left_how = p.ride ? 6 : p.plan;
        p.bumped = false;
        const float py0 = p.y, px0 = p.x;
        physics(p);
        static const bool idle_check = getenv("AK_IDLE_CHECK") != nullptr;
        if (idle_check && p.who == Who::Cpu && countdown_ == 0 && over_ == 0) {
            static int run[4], top[4];
            if (std::fabs(p.x - px0) < 0.05f && std::fabs(p.y - py0) < 0.05f && p.hurt == 0) run[i]++;
            else {
                if (run[i] >= 90) fprintf(stderr, "idle f%d: P%d %d frames at %.0f,%.0f pad %02x crouch %d plan %d wander %d\n", frame_, i + 1, run[i], double(p.x), double(p.y), pad, int(p.crouch), p.plan, p.wander_t);
                run[i] = 0;
            }
            top[i] = std::max(top[i], run[i]);
            if (run[i] == 300 || (run[i] > 90 && getenv("AK_IDLE_VERBOSE"))) {
                fprintf(stderr, "idle f%d: P%d STUCK at %.2f,%.2f pad %02x crouch %d plan %d wander %d still %d ground %d vx %.2f vy %.2f jt %d\n", frame_, i + 1, double(p.x), double(p.y), pad, int(p.crouch), p.plan, p.wander_t, p.still, int(p.ground), double(p.vx), double(p.vy), p.jump_t);
                for (int r = int(p.y / 8) - 4; r <= int(p.y / 8) + 1; r++) {
                    fprintf(stderr, "   r%2d ", r);
                    for (int c = int((p.x - kOx) / 8) - 4; c <= int((p.x - kOx) / 8) + 4; c++) fprintf(stderr, "%c", c == int((p.x - kOx) / 8) ? (solid_at(float(kOx + 8 * c), float(8 * r)) ? '@' : '|') : solid_at(float(kOx + 8 * c), float(8 * r)) ? '#' : '.');
                    fprintf(stderr, "\n");
                }
            }
        }
        static const bool climb_check = getenv("AK_CLIMB_CHECK") != nullptr;
        if (climb_check && p.who == Who::Cpu && countdown_ <= kGoShown && over_ == 0) {
            if (p.ride || p.goal_y > p.y - 20 || std::fabs(p.x - p.cu_x) > 16 || std::fabs(p.y - p.cu_y) > 12) p.cu_x = p.x, p.cu_y = p.y, p.cu_n = 0;
            else if (++p.cu_n == 180) {
                fprintf(stderr, "arena f%d: P%d stuck under at %.0f,%.0f making for %.0f,%.0f\n", frame_, i + 1, double(p.x), double(p.y), double(p.goal_x), double(p.goal_y));
                p.cu_n = 0, p.cu_x = p.x, p.cu_y = p.y;
            }
        }
        static const bool through_check = getenv("AK_THROUGH_CHECK") != nullptr;
        if (through_check && p.vy >= 0) {
            for (float ty = std::floor(py0 / 8) * 8 + 8; ty <= p.y - 1; ty += 8)
                if (solid_at(p.x - 4, ty) || solid_at(p.x + 4, ty))
                    fprintf(stderr, "through check: f%d P%d fell through the top of %.0f,%.0f (y %.1f to %.1f, ride %d, hurt %d)\n", frame_, i + 1,
                            double(p.x), double(ty), double(py0), double(p.y), p.ride, p.hurt);
            if (solid_at(p.x, p.y - 4) && solid_at(p.x, p.y - 12))
                fprintf(stderr, "through check: f%d P%d inside a block at %.0f,%.0f (ride %d, hurt %d)\n", frame_, i + 1, double(p.x), double(p.y), p.ride, p.hurt);
            for (float sx : {-5.5f, 5.5f})
                if (!p.ground && solid_at(p.x + sx, p.y - 1) && solid_at(p.x + sx, p.y - 7) && p.hurt == 0)
                    fprintf(stderr, "through check: f%d P%d sinking in a block at %.1f,%.1f (side %+.0f, vy %.2f)\n", frame_, i + 1, double(p.x), double(p.y), double(sx), double(p.vy));
            for (float sx : {-5.f, 5.f})
                if (p.ground && (solid_at(p.x + sx, p.y - 4) || solid_at(p.x + sx, p.y - 12)))
                    fprintf(stderr, "through check: f%d P%d lodged in a block's side at %.1f,%.1f (side %+.0f, ride %d)\n", frame_, i + 1, double(p.x), double(p.y), double(sx), p.ride);
        }
        if (p.bumped && p.ride) {
            bool broke = false;
            for (float dy : {0.f, -8.f, 8.f})
                if (!broke) broke = break_at(m, p.bump_x, p.bump_y + dy, i);
            if (!broke && p.ride == kCopter) p.vx = -p.vx * 0.5f;
            else if (!broke) knock(i, "into a wall", true);
        }
        if (p.rotor_hit && p.ride == kCopter) knock(i, "its rotor into a block", false);
        p.rotor_hit = false;
        if (p.ride_cool > 0) p.ride_cool--;
        if (p.ride == kCopter)
            for (int j = 0; j < 4; j++) {
                Fighter& q = f_[j];
                if (j == i || mates(i, j) || q.who == Who::Off || q.dead || q.stocks <= 0 || q.vy <= 0.5f) continue;
                if (std::fabs(q.x - p.x) < 12 && q.y > p.y - 36 && q.y < p.y - 22) {
                    q.vy = -3.5f, q.ground = false;
                    p.last_by = j, p.last_at = frame_;
                    knock(i, "stomped on", false);
                    break;
                }
            }
        static const int dbg = getenv("AK_ARENA_TRACE") ? atoi(getenv("AK_ARENA_TRACE")) : 0;
        if (dbg == i + 1) fprintf(stderr, "trace f%d P%d x %.1f y %.1f vx %.2f vy %.2f ground %d pad %02x hurt %d plan %d target %d\n", frame_, i + 1, p.x, p.y, p.vx, p.vy, p.ground, pad, p.hurt, p.plan, p.target);
        if (p.safe > 0) p.safe--;
        if (p.fresh > 0) p.fresh--;
        if (p.cool > 0) p.cool--;
        if (p.power > 0 && --p.power == 0 && log) fprintf(stderr, "arena f%d: P%d's bracelet wears off\n", frame_, i + 1);
        if (p.inv > 0) p.inv--;
        if (p.cane > 0) p.cane--;
        if (p.glove > 0) p.glove--;
        if (p.fist_t > 0) p.fist_t--;
        if (p.shield > 0) {
            p.shield--;
            for (int j = 0; j < 4; j++)
                if (j != i && !mates(i, j) && f_[j].who != Who::Off && !f_[j].dead && f_[j].stocks > 0 && std::fabs(f_[j].x - p.x) < 16 &&
                    std::fabs(f_[j].y - p.y) < 22 && f_[j].hurt == 0 && f_[j].safe == 0 && f_[j].inv == 0 && f_[j].shield == 0 && over_ == 0) {
                    if (log) fprintf(stderr, "arena f%d: P%d zaps P%d with the shield (it %s, %s, plan %d)\n", frame_, i + 1, j + 1,
                                     f_[j].ground ? "on the ground" : "in the air", f_[j].ride ? "riding" : "on foot", f_[j].plan);
                    stats_[i].zaps++;
                    hit(i, j, 14, f_[j].x > p.x ? 1.f : -1.f);
                    sound(0xa4);
                }
        }
        if (p.ride && --p.ride_t <= 0) {
            if (log) fprintf(stderr, "arena f%d: P%d's ride runs out\n", frame_, i + 1);
            p.ride = 0;
        }
        p.anim++;
        if (p.ride == kCopter && --p.rotor_t <= 0) p.rotor_f++, p.rotor_t = p.rotor;
        if (p.ground && std::fabs(p.vx) > 0.05f && !p.ride) {
            if (--p.walk_t <= 0) p.walk_f++, p.walk_t = 6 - int(std::fabs(p.vx));
        } else {
            p.walk_f = 0, p.walk_t = 1;
        }
        if (p.punch > 0) {
            p.punch--;
            if (p.punch == 8)
                for (float fy : {p.y - 14.f, p.y - 6.f})
                    if (press_at(p.x + (p.right ? 13.f : -13.f), fy, i) || break_at(m, p.x + (p.right ? 13.f : -13.f), fy, i)) break;
            if (p.punch >= 4 && p.punch <= 9)
                for (Enemy& e : enemies_)
                    if (e.gone == 0 && e.kind != 1 && std::fabs(e.x - (p.x + (p.right ? 12.f : -12.f))) < 12 && std::fabs((e.y - 7) - (p.y - 14)) < 14) {
                        enemy_gone(e);
                        if (log) fprintf(stderr, "arena f%d: P%d punches an enemy away\n", frame_, i + 1);
                    }
            if (p.punch >= 4 && p.punch <= 9)
                for (int j = 0; j < 4; j++) {
                    if (j == i || f_[j].who == Who::Off || f_[j].stocks <= 0 || f_[j].dead) continue;
                    const float hx = p.x + (p.right ? 12.f : -12.f);
                    if (std::fabs(f_[j].x - hx) < 15 && std::fabs((f_[j].y - 10) - (p.y - 14)) < 16) {
                        if (p.glove > 0) hit(i, j, 18, p.right ? 1.f : -1.f, false, 2.f, !fist_old());
                        else hit(i, j, 9, p.right ? 1.f : -1.f, true);
                        p.punch = std::min(p.punch, 3);
                    }
                }
        }
        if (p.ride == kBike && std::fabs(p.vx) > 1.4f)
            for (int j = 0; j < 4; j++)
                if (j != i && f_[j].who != Who::Off && !f_[j].dead && f_[j].stocks > 0 && std::fabs(f_[j].x - p.x) < 14 &&
                    std::fabs(f_[j].y - p.y) < 16)
                    hit(i, j, 18, p.vx > 0 ? 1.f : -1.f);
        for (size_t n = 0; n < things_.size(); n++) {
            Thing& th = things_[n];
            if (th.kind >= 20 || th.life <= 0 || std::fabs(th.x - p.x) > 12 || std::fabs((th.y - 8) - (p.y - 12)) > 16) continue;
            static const char* kWhat[] = {"", "bracelet", "rice ball", "bag", "1-up", "teleport powder", "capsule A", "capsule B", "cane of flight", "big fist", "", "bike", "peticopter", "boat"};
            if (th.kind < 10) {
                const bool power_up = th.kind == kBracelet || th.kind == kPowder || th.kind == kCane || th.kind == kCapsuleA || th.kind == kCapsuleB ||
                                      th.kind == kGlove;
                if (power_up && p.ride) continue;
                if (power_up) p.power = 0, p.inv = 0, p.cane = 0, p.capsule = 0, p.shield = 0, p.glove = 0;
                if (th.kind == kBracelet) p.power = kBraceletTime;
                else if (th.kind == kRiceBall) p.stocks = std::min(lives, p.stocks + 1);
                else if (th.kind == kLife) p.stocks = lives;
                else if (th.kind == kPowder) p.inv = 600;
                else if (th.kind == kCane) p.cane = 600;
                else if (th.kind == kGlove) p.glove = 600;
                else if (th.kind == kCapsuleA) p.capsule = 1;
                else if (th.kind == kCapsuleB) p.shield = 480;
                const int kind = th.kind, aux = th.aux;
                const float bx = th.x, by = th.y;
                th.life = 0;
                if (kind == kBag)
                    for (int j = 0; j < 4; j++)
                        if (j != i && f_[j].who != Who::Off && !f_[j].dead && f_[j].stocks > 0 &&
                            std::fabs(f_[j].x - bx) < 32 && std::fabs(f_[j].y - by) < 28)
                            hit(i, j, 10, f_[j].x > bx ? 1.f : -1.f);
                sound(kind == kBag ? 0x8e : 0x8f);
                if (log) fprintf(stderr, "arena f%d: P%d picks up a %s\n", frame_, i + 1, kWhat[kind]);
                if (log && aux == 99) fprintf(stderr, "arena f%d: high item taken by P%d after %d frames\n", frame_, i + 1, frame_ - high_t0_);
                if (kind != kBag) stats_[i].items++;
            } else if (th.kind >= 10 && th.kind < 20 && !p.ride) {
                p.ride = th.kind - 10, th.life = 0, p.ride_cool = 0;
                p.ride_t = th.ride_t > 0 ? th.ride_t : 720, p.ride_hp = th.ride_hp > 0 ? th.ride_hp : kRideHp;
                p.power = 0, p.inv = 0, p.cane = 0, p.capsule = 0, p.shield = 0, p.glove = 0;
                if (log) fprintf(stderr, "arena f%d: P%d rides the %s\n", frame_, i + 1, kWhat[th.kind]);
                stats_[i].rides++;
            }
        }
        const float roof = p.ride == kCopter ? 34.f : 26.f;
        if (p.y < roof) p.y = roof, p.vy = std::max(p.vy, 0.f), p.fly = 0;
        if (p.y > 236 || p.x < kOx + 24 || p.x > kOx + 8 * kW - 24) {
            if (log && over_ == 0) fprintf(stderr, "arena f%d: P%d goes out %s\n", frame_, i + 1, p.y > 236 ? "the bottom" : "the side");
            why_ = p.y > 236 && trap_c0_ >= 0 && trap_state_ != 0 && p.x > float(kOx + 16 * trap_c0_) - 8 && p.x < float(kOx + 16 * (trap_c0_ + trap_w_)) + 8 ? "trapdoor" : "fall";
            ko(i, -1);
        }
    }
    for (int a = 0; a < 4; a++)
        for (int b = a + 1; b < 4; b++) {
            Fighter& p = f_[a];
            Fighter& q = f_[b];
            if (p.who == Who::Off || q.who == Who::Off || p.dead || q.dead || p.stocks <= 0 || q.stocks <= 0 || p.launch || q.launch) continue;
            const float dx = q.x - p.x, dy = q.y - p.y;
            if (std::fabs(dx) >= 12 || std::fabs(dy) >= 20) continue;
            const float push = (12 - std::fabs(dx)) / 2 * (dx == 0 ? (a < b ? 1.f : -1.f) : (dx > 0 ? 1.f : -1.f));
            auto shove = [&](Fighter& f, float d) {
                const float side = d > 0 ? 6.f : -6.f;
                if (!solid_at(f.x + d + side, f.y - 4) && !solid_at(f.x + d + side, f.y - 18)) f.x += d;
            };
            shove(p, -push), shove(q, push);
            const float s = old_push(frame_) ? 0.f : dx == 0 ? 1.f : dx > 0 ? 1.f : -1.f;
            if (p.vx * s > 0 && std::fabs(p.vx) < 2.f) p.vx = 0;
            if (q.vx * s < 0 && std::fabs(q.vx) < 2.f) q.vx = 0;
        }
    struct Hit {
        float x, y;
        int by;
    };
    std::vector<Hit> hits;
    std::vector<Thing> born;
    for (Thing& th : things_) {
        if (th.kind == 24) {
            th.life--;
            if (th.life > 60 * 20 - 60) continue;
            auto open = [&](int j) {
                const Fighter& q = f_[j];
                return q.who != Who::Off && !q.dead && q.stocks > 0 && q.fresh == 0 && q.inv == 0 && q.shield == 0 && q.launch == 0;
            };
            if (th.aux < 0 || !open(th.aux) || th.life % 30 == 0) {
                float bd = 1e9f;
                int to = -1;
                for (int j = 0; j < 4; j++)
                    if (open(j)) {
                        const float d = std::hypot(f_[j].x - th.x, f_[j].y - 12 - th.y) - (j == th.aux ? 12.f : 0.f);
                        if (d < bd) bd = d, to = j;
                    }
                if (to != th.aux && to >= 0 && log) fprintf(stderr, "arena f%d: the ghost goes after P%d\n", frame_, to + 1);
                th.aux = to;
            }
            if (th.aux < 0) continue;
            const Fighter& q = f_[th.aux];
            const float dx = q.x - th.x, dy = (q.y - 12) - th.y, d = std::max(1.f, std::hypot(dx, dy));
            th.vx = dx / d * 1.1f, th.vy = dy / d * 1.1f;
            th.x += th.vx, th.y += th.vy;
            for (int j = 0; j < 4; j++)
                if (open(j) && std::fabs(f_[j].x - th.x) < 9 && std::fabs(f_[j].y - 12 - th.y) < 14) {
                    if (log) fprintf(stderr, "arena f%d: the ghost gets P%d\n", frame_, j + 1);
                    stats_[j].ghost++;
                    why_ = "ghost";
                    ko(j, th.owner >= 0 && th.owner != j ? th.owner : -1);
                    th.life = 0;
                    break;
                }
            continue;
        }
        if (th.kind == 25) {
            th.vy = std::min(th.vy + 0.125f, 3.f);
            th.x += th.vx, th.y += th.vy;
            th.life--;
            if (solid_at(th.x, th.y) || th.y > 200) {
                th.y = std::floor(th.y / 8) * 8;
                if (th.y > 200) {
                } else if (th.aux == 2 && th.owner >= 0 && !f_[th.owner].dead) {
                    f_[th.owner].shield = 480;
                    sound(0xab);
                } else if (th.aux == 1) {
                    Thing fire{26, th.x, th.y, th.vx > 0 ? 1.f : -1.f, 0, th.owner, 8 * 30 + 1, true};
                    fire.aux = 8;
                    born.push_back(fire);
                }
                th.life = 0;
            }
            continue;
        }
        if (th.kind == 26) {
            if (--th.life % 30 == 0 && th.aux-- > 0) {
                float dir = th.vx > 0 ? 1.f : -1.f, best = 1e9f;
                for (int j = 0; j < 4; j++)
                    if (j != th.owner && f_[j].who != Who::Off && !f_[j].dead && f_[j].stocks > 0) {
                        const float dd = std::hypot(f_[j].x - th.x, f_[j].y - th.y);
                        if (dd < best) best = dd, dir = f_[j].x >= th.x ? 1.f : -1.f;
                    }
                born.push_back({27, th.x, th.y - 8, dir * 2.f, 0, th.owner, 240, false});
                sound(0xa5);
            }
            if (th.aux <= 0) th.life = 0;
            continue;
        }
        if (th.kind == 23) {
            th.x += th.vx, th.vy += 0.22f, th.y += th.vy;
            th.life--;
            continue;
        }
        if (th.kind == 27) {
            th.life--;
            const float dir = th.vx > 0 ? 1.f : -1.f;
            if (solid_at(th.x + dir * 5, th.y) || solid_at(th.x + dir * 5, th.y - 6)) th.life = 0;
            th.x += th.vx;
            if (!solid_at(th.x, th.y + 8)) th.vy = std::min(th.vy + 0.25f, 4.f);
            th.y += th.vy;
            if (th.vy > 0 && solid_at(th.x, th.y + 8)) th.y = std::floor((th.y + 8) / 8) * 8 - 8, th.vy = 0;
            if (th.x < kOx || th.x > kOx + 8 * kW || th.y > 200) th.life = 0;
            for (int j = 0; j < 4 && th.life > 0; j++) {
                if (j == th.owner || f_[j].who == Who::Off || f_[j].dead || f_[j].stocks <= 0) continue;
                if (std::fabs(f_[j].x - th.x) < 9 && std::fabs((f_[j].y - 12) - th.y) < 14) hit(th.owner, j, 8, dir), th.life = 0;
            }
            continue;
        }
        if (th.kind >= 20) {
            th.x += th.vx;
            if (th.kind == 21) th.vy += 0.2f, th.y += th.vy;
            th.life--;
            bool boom = th.x < kOx || th.x > kOx + 8 * kW || th.y > 200;
            if (solid_at(th.x, th.y)) boom = true, hits.push_back({th.x, th.y, th.owner});
            for (int j = 0; j < 4 && th.life > 0; j++) {
                if (j == th.owner || f_[j].who == Who::Off || f_[j].dead || f_[j].stocks <= 0) continue;
                const bool low = f_[j].crouch ? std::fabs((f_[j].y - 4) - th.y) < 6 : std::fabs((f_[j].y - 12) - th.y) < 14;
                if (std::fabs(f_[j].x - th.x) < 10 && low) {
                    if (th.owner >= 0 && th.owner < 4 && mates(th.owner, j)) continue;
                    const int before = f_[j].stocks;
                    const bool was_dead = f_[j].dead;
                    hit(th.owner, j, th.kind == 21 ? 16 : 8, th.vx > 0 ? 1.f : -1.f);
                    if (log && (th.kind == 20 || th.kind == 22) && (f_[j].stocks < before || f_[j].dead != was_dead))
                        fprintf(stderr, "arena f%d: P%d's %s hits P%d%s\n", frame_, th.owner + 1, th.kind == 22 ? "ring" : "shot", j + 1,
                                f_[j].stocks <= 0 || (f_[j].dead && !was_dead) ? " (out)" : "");
                    if (th.kind == 22 && th.owner >= 0 && th.owner < 4 && (f_[j].stocks < before || f_[j].dead)) stats_[th.owner].rings++;
                    boom = true;
                }
            }
            if (boom && th.kind == 21)
                for (int j = 0; j < 4; j++)
                    if (j != th.owner && f_[j].who != Who::Off && !f_[j].dead && f_[j].stocks > 0 &&
                        std::fabs(f_[j].x - th.x) < 26 && std::fabs((f_[j].y - 12) - th.y) < 26)
                        hit(th.owner, j, 12, f_[j].x > th.x ? 1.f : -1.f);
            if (boom) th.life = 0;
        } else if (!th.ground) {
            th.vy = std::min(th.vy + kGravity, 4.f);
            th.y += th.vy;
            if (solid_at(th.x, th.y)) th.y = std::floor(th.y / 8) * 8, th.ground = true, th.vy = 0;
            if (th.y > 220) th.life = 0;
        }
        if (th.kind < 20 && th.ground) th.life--;
    }
    things_.insert(things_.end(), born.begin(), born.end());
    for (const Hit& h : hits) break_at(m, h.x, h.y, h.by);
    for (size_t k = 0; k < boxes_.size();) {
        Box& b = boxes_[k];
        bool clear = frame_ >= b.due;
        for (int j = 0; j < 4 && clear; j++) {
            const Fighter& q = f_[j];
            if (q.who == Who::Off || q.dead || q.stocks <= 0) continue;
            clear = !(std::fabs(q.x - b.x) < 8 + 7 && q.y - 26 < b.y + 8 && q.y > b.y - 8);
        }
        for (const Thing& th : things_)
            if (clear && th.kind < 20 && std::fabs(th.x - b.x) < 16 && std::fabs(th.y - 8 - b.y) < 16) clear = false;
        if (!clear) {
            k++;
            continue;
        }
        const uint16_t nt = m.vdp.name_base();
        const int hs = m.vdp.reg[8], vs = m.vdp.reg[9];
        for (int q = 0; q < 4; q++) {
            m.vdp.vram[b.addr[q] & 0x3fff] = uint8_t(b.words[q] & 0xff), m.vdp.vram[(b.addr[q] + 1) & 0x3fff] = uint8_t(b.words[q] >> 8);
            const int cell = (b.addr[q] - nt) / 2, rr = cell / 32, cc = cell % 32;
            const int px = ((cc * 8 + hs) & 255) / 8, py = ((rr * 8 - vs) % 224 + 224) % 224 / 8;
            if (py < 24) solid_[py][px - kOx / 8] = (b.words[q] & 0x8000) ? 1 : 0, brk_[py][px - kOx / 8] = (b.words[q] >> 14) == 3;
        }
        if (log) fprintf(stderr, "arena f%d: a box is back at %.0f,%.0f\n", frame_, b.x, b.y);
        intact_.push_back({b.x, b.y, b.kind});
        boxes_.erase(boxes_.begin() + long(k));
    }
    things_.erase(std::remove_if(things_.begin(), things_.end(), [](const Thing& t) { return t.life <= 0; }), things_.end());
    if (time_limit > 0 && countdown_ <= kGoShown && over_ == 0 && round_t_ > 0) {
        round_t_--;
        if (round_t_ > 0 && round_t_ <= 5 * 60 && round_t_ % 60 == 0) sound(0xad);
    }
    if (time_limit <= 0 && countdown_ <= kGoShown && over_ == 0) {
        if (lives_t_ < kSuddenAt) {
            if (++lives_t_ == kSuddenAt) {
                sudden_ = kSuddenLen + kSuddenSay;
                sound(0xae);
                if (log) fprintf(stderr, "arena f%d: three minutes: ten seconds, then the most lives win\n", frame_);
            }
        } else if (sudden_ > 0 && --sudden_ > 0 && sudden_ <= kSuddenLen && sudden_ % 60 == 0)
            sound(0xad);
    }
    if (countdown_ > 0) {
        static const bool no_count = getenv("AK_NO_COUNT_SOUND") != nullptr;
        if (!no_count && countdown_ > kGoShown && (countdown_ - kGoShown) % 60 == 0) sound(0xad);
        if (countdown_ == kGoShown) {
            sound(0xae);
        }
        static const bool song_now = getenv("AK_GO_SONG_NOW") != nullptr;
        if (song_ && countdown_ == (song_now ? kGoShown : kGoShown - 24)) level_song_ = song_, sound(song_), song_ = 0;
        countdown_--;
    }
    if (countdown_ <= kGoShown && --drop_ <= 0 && things_.size() < 5) {
        drop_ = showcase ? 150 : 600 + int(rand() % 400);
        int kind;
        if (showcase) {
            static const int order[] = {kGlove, kPowder, kCapsuleA, kCapsuleB, kCane, kBracelet, 10 + kBike, kRiceBall, 10 + kCopter, kLife};
            kind = order[showcase++ % 10];
            if (const char* e = getenv("AK_SHOWCASE_KIND")) kind = atoi(e);
        } else {
            kind = -1;
        }
        if (kind >= 0) things_.push_back({kind, float(-40 + int(rand() % 336)), -8, 0, 0, -1, 900, false});
    }
    if (countdown_ <= kGoShown) {
        shower(m);
        crush(m);
        enemies_step();
        storm_step();
    }
    if (const char* e = std::getenv("AK_GLOVE_EVERY"))
        if (const int every = atoi(e); every > 0 && frame_ % every == 0 && countdown_ <= kGoShown && f_[0].who != Who::Off && !f_[0].dead &&
                                       f_[0].stocks > 0 && f_[0].glove == 0 &&
                                       std::none_of(things_.begin(), things_.end(), [](const Thing& t) { return t.kind == kGlove; }))
            things_.push_back({kGlove, std::clamp(f_[0].x, 16.f, 240.f), -8, 0, 0, -1, 900, false});
    if (getenv("AK_HIGH_ITEM") && over_ == 0 && countdown_ <= kGoShown) high_item();
    if (countdown_ <= kGoShown) {
        if (const char* e = std::getenv("AK_RIDES"))
            for (int i = 0; i < 4 && e[i]; i++) {
                Fighter& p = f_[i];
                const int want = e[i] == 'B' ? kBike : e[i] == 'C' ? kCopter : e[i] == 'O' ? kBoat : 0;
                if (!want || p.who == Who::Off || p.dead || p.stocks <= 0 || p.enter > 0 || p.ride) continue;
                p.ride = want, p.ride_cool = 0, p.ride_t = 720, p.ride_hp = kRideHp;
                p.power = 0, p.inv = 0, p.cane = 0, p.capsule = 0, p.shield = 0, p.glove = 0;
            }
        if (const char* e = std::getenv("AK_CAPSULE_EVERY"))
            if (const int every = atoi(e); every > 0 && frame_ % every == 0)
                for (Fighter& p : f_)
                    if (p.who != Who::Off && !p.dead && p.stocks > 0 && !p.ride && !p.power && !p.glove && !p.capsule) p.capsule = 1;
    }
    if (const char* e = std::getenv("AK_POWDER_AT"))
        if (frame_ == atoi(e)) f_[0].inv = 600;
    if (const char* e = std::getenv("AK_TRAP_AT"))
        if (frame_ == atoi(e) && trap_c0_ >= 0) press_at(button_x_ + 8, button_y_ + 8, -1);
    trapdoor(m);
    for (Trap& tr : traps_)
        if (tr.cool > 0) tr.cool--;
    for (int i = 0; i < 4; i++) {
        Fighter& p = f_[i];
        if (p.who == Who::Off || p.dead || p.stocks <= 0 || p.launch) continue;
        if (p.inv == 0 && p.shield == 0 && p.safe == 0 && (spike_at(p.x, p.y - 2) || spike_at(p.x, p.y - 9))) {
            if (log) fprintf(stderr, "arena f%d: P%d lands in %s (plan %d)\n", frame_, i + 1, level_ == 7 ? "the lava" : level_ == 8 ? "the stakes" : "the spikes", p.plan);
            why_ = level_ == 7 ? "lava" : "spikes";
            ko(i, -1);
            continue;
        }
        if (p.inv == 0 && p.shield == 0 && p.safe == 0 && (crusher_at(p.x, p.y - 4) || crusher_at(p.x, p.y - 22))) {
            if (log) fprintf(stderr, "arena f%d: P%d is crushed\n", frame_, i + 1);
            why_ = "crusher";
            ko(i, -1);
            continue;
        }
        if (p.inv == 0 && p.shield == 0 && p.safe == 0 && (in_water(p.x, p.y - 4) || in_water(p.x, p.y - 20))) {
            if (log) fprintf(stderr, "arena f%d: P%d is caught in the shower\n", frame_, i + 1);
            why_ = "shower";
            ko(i, -1);
            continue;
        }
        if (p.ground && !p.ride)
            for (Trap& tr : traps_)
                if (tr.cool == 0 && p.x >= tr.x && p.x < tr.x + 16 && std::fabs(p.y - tr.y) < 3) {
                    Thing g{24, tr.x + 8, tr.y + 10, 0, 0, -1, 60 * 20, false};
                    g.aux = i;
                    things_.push_back(g);
                    tr.cool = 300;
                    if (log) fprintf(stderr, "arena f%d: P%d steps on a skull block: a ghost\n", frame_, i + 1);
                }
    }
    static int idle[4] = {}, alive_f[4] = {}, armed_f[4][2] = {};
    for (int i = 0; i < 4; i++) {
        const Fighter& p = f_[i];
        if (p.who != Who::Cpu || p.dead || p.stocks <= 0) continue;
        alive_f[i]++;
        if (p.power > 0 && !p.ride) armed_f[i][0]++;
        if (p.ride == kCopter) armed_f[i][1]++;
        if (p.ground && std::fabs(p.vx) < 0.05f && p.punch == 0) idle[i]++;
    }
    if (over_ == 0) {
        int in = 0, last = -1;
        bool done = false;
        if (time_limit > 0) {
            if (round_t_ <= 0) {
                done = true;
                int score[4] = {}, best = -1 << 20, n_best = 0;
                for (int i = 0; i < 4; i++)
                    if (f_[i].who != Who::Off) score[team_of(i)] += f_[i].points;
                int seen[4] = {};
                for (int i = 0; i < 4; i++) {
                    if (f_[i].who == Who::Off || seen[team_of(i)]++) continue;
                    const int s = score[team_of(i)];
                    if (s > best) best = s, n_best = 1, last = i;
                    else if (s == best) n_best++;
                }
                if (n_best != 1) last = -1;
                sound(0xae);
            }
        } else {
            int team_in[4] = {};
            for (int i = 0; i < 4; i++)
                if (f_[i].who != Who::Off && f_[i].stocks > 0) in += team_in[team_of(i)]++ == 0, last = i;
            done = in <= 1;
            if (!done && lives_t_ >= kSuddenAt && sudden_ == 0) {
                done = true;
                int score[4] = {}, best = -1 << 20, n_best = 0;
                for (int i = 0; i < 4; i++)
                    if (f_[i].who != Who::Off) score[team_of(i)] += std::max(0, f_[i].stocks) * 1000 + f_[i].points;
                int seen[4] = {};
                last = -1;
                for (int i = 0; i < 4; i++) {
                    if (f_[i].who == Who::Off || seen[team_of(i)]++) continue;
                    const int s = score[team_of(i)];
                    if (s > best) best = s, n_best = 1, last = i;
                    else if (s == best) n_best++;
                }
                if (n_best != 1) last = -1;
                sound(0xae);
                if (log) fprintf(stderr, "arena f%d: time: the most lives win (%d, %+d): %s\n", frame_, (best + 500) / 1000, best - (best + 500) / 1000 * 1000, last >= 0 ? winner_text(last).c_str() : "a draw");
            }
        }
        if (done) {
            winner_ = last, over_ = 240;
            sounds_.clear();
            song_ = 0;
            g_sound_req = 0x86;
            shower_snd_ = false;
            if (getenv("AK_SOUND_TRACE")) fprintf(stderr, "sound f%d %02x (the round won)\n", frame_, g_sound_req);
            if (last >= 0)
                for (int j = 0; j < 4; j++)
                    if (f_[j].who != Who::Off && (j == last || mates(j, last))) wins_[j]++;
            if (last >= 0 && wins_[last] >= std::max(1, target)) {
                match_winner_ = last, over_ = 120;
                if (log) fprintf(stderr, "arena f%d: P%d wins the match, %d rounds\n", frame_, last + 1, wins_[last]);
            }
            if (log) {
                fprintf(stderr, "arena f%d: round over, standing still:", frame_);
                for (int i = 0; i < 4; i++)
                    if (alive_f[i]) fprintf(stderr, " P%d %d%%", i + 1, 100 * idle[i] / alive_f[i]);
                fprintf(stderr, "\n");
                fprintf(stderr, "arena f%d: round over, frames armed:", frame_);
                for (int i = 0; i < 4; i++)
                    if (alive_f[i]) fprintf(stderr, " P%d %d/%d", i + 1, armed_f[i][0], armed_f[i][1]);
                fprintf(stderr, "\n");
            }
            for (auto& q : armed_f) q[0] = q[1] = 0;
            for (int i = 0; i < 4; i++) idle[i] = alive_f[i] = 0;
        }
    }
    draw(m);
}

void Arena::fill_pose(sms::Machine& m, int base, int n, const int8_t* dy, const int8_t* dx, const uint8_t* tile, int colour) {
    constexpr int W = 48, O = 16;
    int8_t owner[W][W];
    uint8_t px[W][W];
    std::memset(owner, -1, sizeof owner);
    std::memset(px, 0, sizeof px);
    const uint16_t st0 = m.vdp.sprite_tiles();
    auto at = [&](int t, int row, int pl) -> uint8_t& { return m.vdp.vram[(st0 + (base + t) * 32 + row * 4 + pl) & 0x3fff]; };
    for (int k = 0; k < n; k++)
        for (int row = 0; row < 8; row++)
            for (int x = 0; x < 8; x++) {
                const int cy = O + dy[k] + row, cx = O + dx[k] + x;
                if (cy < 0 || cy >= W || cx < 0 || cx >= W) continue;
                int c = 0;
                for (int pl = 0; pl < 4; pl++) c |= ((at(tile[k], row, pl) >> (7 - x)) & 1) << pl;
                owner[cy][cx] = int8_t(k), px[cy][cx] = uint8_t(c);
            }
    uint8_t out[W][W] = {};
    std::vector<std::pair<int, int>> q;
    for (int i = 0; i < W; i++) q.push_back({0, i}), q.push_back({W - 1, i}), q.push_back({i, 0}), q.push_back({i, W - 1});
    while (!q.empty()) {
        auto [y, x] = q.back();
        q.pop_back();
        if (y < 0 || y >= W || x < 0 || x >= W || out[y][x] || px[y][x]) continue;
        out[y][x] = 1;
        q.push_back({y + 1, x}), q.push_back({y - 1, x}), q.push_back({y, x + 1}), q.push_back({y, x - 1});
    }
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++) {
            if (out[y][x] || px[y][x] || owner[y][x] < 0) continue;
            const int k = owner[y][x], row = y - O - dy[k], bit = 7 - (x - O - dx[k]);
            for (int pl = 0; pl < 4; pl++) at(tile[k], row, pl) = uint8_t(at(tile[k], row, pl) | (((colour >> pl) & 1) << bit));
        }
}

int Arena::load_pose(sms::Machine& m, uint32_t desc, int slot, int place, int& n, int8_t* dy, int8_t* dx, uint8_t* tile,
                     bool mirror) {
    const int idx = rd(rom_, desc) & 0x7f;
    n = std::min<int>(rd(rom_, desc + 1), 12);
    for (int k = 0; k < n; k++) {
        dy[k] = int8_t(rd(rom_, desc + 3 + uint32_t(k)));
        dx[k] = int8_t(rd(rom_, desc + 3 + uint32_t(n) + 2 * uint32_t(k)));
        tile[k] = rd(rom_, desc + 4 + uint32_t(n) + 2 * uint32_t(k));
    }
    const uint32_t set = 0x10000u + (rd16(rom_, 0x10000u + 2 * uint32_t(idx)) & 0x3fffu);
    const int count = std::min<int>(rd(rom_, set), kSlotTiles);
    const uint16_t st0 = m.vdp.sprite_tiles();
    static const bool flash_old = getenv("AK_INVINC_FLASH_OLD") != nullptr;
    const bool flashing = !flash_old && place < 4 && suit_now_[place] >= 0 && suit_ >= 0;
    for (int t = 0; t < count; t++) {
        const uint32_t src = 0x10000u + (rd16(rom_, set + 1 + 2 * uint32_t(t)) & 0x3fffu);
        const int tn = (slot * kSlotTiles + t) & 255;
        uint64_t mask = 0;
        for (int row = 0; row < 8; row++) {
            uint8_t b[4] = {rd(rom_, src + uint32_t(row) * 3), rd(rom_, src + uint32_t(row) * 3 + 1), rd(rom_, src + uint32_t(row) * 3 + 2), 0};
            if ((place > 0 || suit_now_[place] >= 0) && suit_ >= 0) {
                uint8_t o[4] = {0, 0, 0, 0};
                for (int x = 0; x < 8; x++) {
                    const int bit = 7 - x;
                    int c = ((b[0] >> bit) & 1) | ((b[1] >> bit) & 1) << 1 | ((b[2] >> bit) & 1) << 2;
                    if (c == suit_ && flashing) mask |= uint64_t(1) << (row * 8 + (mirror ? 7 - x : x));
                    if (c == suit_) c = place < 4 && suit_now_[place] >= 0 ? suit_now_[place] : 7 + place;
                    for (int pl = 0; pl < 4; pl++) o[pl] |= uint8_t(((c >> pl) & 1) << bit);
                }
                std::memcpy(b, o, 4);
            }
            if (mirror)
                for (int pl = 0; pl < 4; pl++) {
                    uint8_t r = 0;
                    for (int k = 0; k < 8; k++) r = uint8_t(r | (((b[pl] >> k) & 1) << (7 - k)));
                    b[pl] = r;
                }
            for (int pl = 0; pl < 4; pl++) m.vdp.vram[(st0 + (slot * kSlotTiles + t) * 32 + row * 4 + pl) & 0x3fff] = b[pl];
        }
        flash_mask_[tn] = mask, flash_ci_[tn] = mask ? uint8_t(suit_now_[place]) : 0;
    }
    if (mirror) {
        int w = 0;
        for (int k = 0; k < n; k++) w = std::max(w, dx[k] + 8);
        for (int k = 0; k < n; k++) dx[k] = int8_t(w - 8 - dx[k]);
    }
    return slot * kSlotTiles;
}

void Arena::draw(sms::Machine& m) {
    struct Spr {
        int x, y, tile;
        float vx = 0, vy = 0;
        float a = 1;
    };
    std::vector<Spr> sp;
    float mvx = 0, mvy = 0;
    auto pose = [&](uint32_t desc, int slot, int place, float x, float y, bool blink, bool mirror = false, bool fill = false, int fixed_w = 0,
                    int fixed_h = 0) {
        int n;
        int8_t dy[12], dx[12];
        uint8_t tile[12];
        const int base = load_pose(m, desc, slot, place, n, dy, dx, tile, mirror);
        if (fill) fill_pose(m, base, n, dy, dx, tile, place == 0 ? std::max(1, suit_) : 7 + place);
        if (blink) return;
        int w = 0, h = 0;
        for (int k = 0; k < n; k++) w = std::max(w, dx[k] + 8), h = std::max(h, dy[k] + 8);
        if (fixed_w) w = fixed_w;
        if (fixed_h) h = fixed_h;
        for (int k = 0; k < n; k++) sp.push_back({int(std::lround(x)) - w / 2 + dx[k], int(std::lround(y)) - h + dy[k], base + tile[k], mvx, mvy});
    };
    auto item_icon = [&](int kind, float x, float y) {
        struct P { int x, y, t; };
        static const P bag[] = {{1, 0, 3}, {9, 0, 4}, {0, 8, 5}, {8, 8, 6}};
        const P rice[] = {{food_dx[0], 0, 0}, {food_dx[1], 8, 1}, {food_dx[2], 8, 2}};
        const int ix = int(std::lround(x)) - 8, iy = int(std::lround(y)) - 16;
        if (kind == kBracelet || kind == kLife) {
            const int t0 = kItemTile + (kind == kBracelet ? 12 : 16);
            for (int k = 0; k < 4; k++) sp.push_back({ix + (k & 1) * 8, iy + (k >> 1) * 8, t0 + k, mvx, mvy});
        } else if (kind == kRiceBall) {
            for (const P& q : rice) sp.push_back({ix + q.x, iy + q.y, kItemTile + q.t, mvx, mvy});
        } else if (kind == kBag) {
            for (const P& q : bag) sp.push_back({ix + q.x, iy + q.y, kItemTile + q.t, mvx, mvy});
        } else if (kind == kPowder || kind == kCapsuleA || kind == kCapsuleB) {
            const int t[4] = {kind == kPowder ? 2 : kind == kCapsuleA ? 5 : 9, kind == kPowder ? 14 : kind == kCapsuleA ? 6 : 10,
                              kind == kPowder ? 3 : kind == kCapsuleA ? 7 : 11, kind == kPowder ? 4 : kind == kCapsuleA ? 8 : 12};
            for (int k = 0; k < 4; k++) sp.push_back({ix + (k & 1) * 8, iy + (k >> 1) * 8, kMagicTile + t[k], mvx, mvy});
        } else if (kind == kCane) {
            sp.push_back({ix + 4, iy, kMagicTile + 0, mvx, mvy});
            sp.push_back({ix + 4, iy + 8, kMagicTile + 1, mvx, mvy});
        } else if (kind == kGlove) {
            for (int k = 0; k < 4; k++) sp.push_back({ix + (k & 1) * 8, iy + (k >> 1) * 8, kGloveTile + k, mvx, mvy});
        }
    };
    for (int i = 0; i < 4; i++) {
        const int idx = i == 0 ? suit_ : 7 + i;
        suit_now_[i] = -1;
        if (idx < 0) continue;
        m.vdp.cram[16 + idx] = suit_col_[i];
        const Fighter& p = f_[i];
        const bool on = p.who != Who::Off && !p.dead && p.stocks > 0 && p.inv > 0 && (p.inv > kWarn || (frame_ / 6) % 2);
        if (!on) continue;
        const int want = rd(rom_, sym::rom__DATA_10DA_ + uint32_t((frame_ / 5) % 4));
        int bd = 1 << 30;
        for (int c = 1; c < 16; c++) {
            if (c == suit_ || c == 8 || c == 9 || c == 10 || c == 11) continue;
            const int b = m.vdp.cram[16 + c];
            int d = 0;
            for (int sh = 0; sh < 6; sh += 2) d += (((want >> sh) & 3) - ((b >> sh) & 3)) * (((want >> sh) & 3) - ((b >> sh) & 3));
            if (d < bd) bd = d, suit_now_[i] = c;
        }
    }
    {
        const bool avoid = false;
        if (hud_style == 0 && avoid != crown_avoid_) load_crown(m, avoid);
    }
    int most = 0;
    for (int j = 0; j < 4; j++)
        if (f_[j].who != Who::Off) most = std::max(most, wins_[j]);
    auto crown_on = [&](int i, size_t sp0, float& top) {
        if (!(hud_style == 0 && most > 0 && wins_[i] == most && sp.size() > sp0)) return;
        const uint16_t st0h = m.vdp.sprite_tiles();
        int htop = 1 << 30;
        for (size_t k = sp0; k < sp.size(); k++)
            for (int row = 0; row < 8; row++)
                for (int px = 0; px < 8; px++) {
                    const uint16_t a = uint16_t(st0h + sp[k].tile * 32 + row * 4);
                    int c = 0;
                    for (int pl = 0; pl < 4; pl++) c |= ((m.vdp.vram[(a + pl) & 0x3fff] >> (7 - px)) & 1) << pl;
                    if (c == 2) htop = std::min(htop, sp[k].y + row);
                }
        int hx = 0, hn = 0;
        if (htop < (1 << 30))
            for (size_t k = sp0; k < sp.size(); k++)
                for (int row = 0; row < 8; row++) {
                    const int y = sp[k].y + row;
                    if (y < htop || y > htop + 3) continue;
                    for (int px = 0; px < 8; px++) {
                        const uint16_t a = uint16_t(st0h + sp[k].tile * 32 + row * 4);
                        int c = 0;
                        for (int pl = 0; pl < 4; pl++) c |= ((m.vdp.vram[(a + pl) & 0x3fff] >> (7 - px)) & 1) << pl;
                        if (c == 2) hx += sp[k].x + px, hn++;
                    }
                }
        int cx, cy;
        if (hn > 0) {
            cx = int(std::lround(float(hx) / float(hn) + 0.5f)) - 8;
            cy = htop - 15;
        } else {
            int ytop = 1 << 30, x0 = 1 << 30, x1 = -(1 << 30);
            for (size_t k = sp0; k < sp.size(); k++) ytop = std::min(ytop, sp[k].y);
            for (size_t k = sp0; k < sp.size(); k++)
                if (sp[k].y < ytop + 8) x0 = std::min(x0, sp[k].x), x1 = std::max(x1, sp[k].x + 8);
            cx = (x0 + x1) / 2 - 8, cy = ytop - 14;
        }
        Spr c[4];
        for (int k = 0; k < 4; k++) c[k] = {cx + (k & 1) * 8, cy + (k >> 1) * 8, kDigitTile + k, mvx, mvy};
        sp.insert(sp.begin() + long(sp0), c, c + 4);
        top = std::min(top, float(cy) + 3);
    };
    for (int i = 0; i < 4; i++) {
        const Fighter& p = f_[i];
        if (p.who == Who::Off) continue;
        if (p.dead) {
            const uint32_t anim = sym::rom_alexDeadAnimationDescriptor;
            const int frame = (p.dead / 8) % std::max(1, int(rd(rom_, anim)));
            mvx = 0, mvy = -1.25f;
            const size_t sa = sp.size();
            pose(rd16(rom_, anim + 1 + 2 * uint32_t(frame)), i, i, p.ax, p.ay, false, false, true, 16);
            float atop = p.ay - 24;
            crown_on(i, sa, atop);
            {
                const uint16_t st0a = m.vdp.sprite_tiles();
                int hi = 1 << 30;
                for (size_t k = sa; k < sp.size(); k++)
                    for (int row = 0; row < 8 && sp[k].y + row < hi; row++) {
                        const uint16_t a = uint16_t(st0a + sp[k].tile * 32 + row * 4);
                        if (m.vdp.vram[a & 0x3fff] | m.vdp.vram[(a + 1) & 0x3fff] | m.vdp.vram[(a + 2) & 0x3fff] | m.vdp.vram[(a + 3) & 0x3fff]) {
                            hi = sp[k].y + row;
                            break;
                        }
                    }
                if (hi < (1 << 30)) atop = std::min(atop, float(hi) - 2);
            }
            const int w = p.stocks * 6 - 1;
            for (int k = 0; k < p.stocks; k++)
                sp.push_back({int(std::lround(p.ax)) - w / 2 + 6 * k, int(std::lround(atop)) - 6, kDotTile + i, mvx, mvy});
            continue;
        }
        if (p.stocks <= 0) continue;
        if (p.enter > 0) {
            if (p.enter > kEnter) continue;
            const int t = kEnter - p.enter;
            const float head = p.y - 24, cx = p.x - 3;
            mvx = mvy = 0;
            const float bottom = -8.f + (head + 16.f) * std::min(1.f, float(t) / 12.f);
            const float top = t < 16 ? -8.f : -8.f + (head + 16.f) * std::min(1.f, float(t - 16) / 14.f);
            if (t < 30)
                for (float yy = head + 8.f; yy >= -8.f; yy -= 6.f)
                    if (yy <= bottom && yy >= top) sp.push_back({int(std::lround(cx)), int(std::lround(yy)), kDotTile + i, 0.f, 0.f});
            if (t >= 8) {
                const size_t s0 = sp.size();
                pose(p.right ? sym::rom_alexIdleRightSpriteDescriptor : sym::rom_alexIdleLeftSpriteDescriptor, i, i, p.x, p.y, false);
                const float a = std::clamp(float(t - 8) / 22.f, 0.12f, water_level_ || countdown_ > 0 ? 1.f : 0.45f);
                for (size_t k = s0; k < sp.size(); k++) sp[k].a = a;
                float etop = p.y - 26;
                crown_on(i, s0, etop);
            }
            if (t >= 14 && t < 44 && (t < 36 || frame_ % 2 == 0)) {
                const float r = 6.f + float(t - 14) * 1.3f;
                for (int k = 0; k < 8; k++) {
                    const float ang = float(k) * 0.785398f + float(t) * 0.05f;
                    sp.push_back({int(std::lround(cx + std::cos(ang) * r)), int(std::lround(p.y - 14 + std::sin(ang) * r * 0.8f)), kDotTile + i, 0.f, 0.f});
                }
            }
            continue;
        }
        uint32_t d;
        if (p.ride == kBike) d = (p.anim / 6) % 2 ? sym::rom__DATA_8F45_ : sym::rom_alexRidingMotorcycleFrame1SpriteDescriptor;
        else if (p.ride == kCopter) {
            const uint32_t anim = p.right ? sym::rom_alexFlyingPeticopterRightAnimationDescriptor : sym::rom_alexFlyingPeticopterLeftAnimationDescriptor;
            d = rd16(rom_, anim + 1 + 2 * uint32_t(p.rotor_f % std::max(1, int(rd(rom_, anim)))));
        }
        else if (p.ride == kBoat) d = sym::rom_alexRidingBoatFrame0SpriteDescriptor;
        else if (p.punch > 0 || (p.fist_t > 0 && p.glove > 0 && !p.crouch))
            d = p.right ? sym::rom_alexPunchingRightSpriteDescriptor : sym::rom_alexPunchingLeftSpriteDescriptor;
        else if (!p.ground) d = p.right ? sym::rom_alexAirRightSpriteDescriptor : sym::rom_alexAirLeftSpriteDescriptor;
        else if (p.crouch) d = p.right ? sym::rom_alexCrouchingRightSpriteDescriptor : sym::rom_alexCrouchingLeftSpriteDescriptor;
        else if (std::fabs(p.vx) > 0.05f) {
            const uint32_t anim = p.right ? sym::rom_alexWalkingRightAnimationDescriptor : sym::rom_alexWalkingLeftAnimationDescriptor;
            d = rd16(rom_, anim + 1 + 2 * uint32_t(p.walk_f % 4));
        }
        else d = p.right ? sym::rom_alexIdleRightSpriteDescriptor : sym::rom_alexIdleLeftSpriteDescriptor;
        const bool blink = false;
        float top = p.crouch ? p.y - 22 : p.y - 26;
        mvx = std::fabs(p.x - p.lx) < 8 ? p.x - p.lx : 0.f, mvy = std::fabs(p.y - p.ly) < 8 ? p.y - p.ly : 0.f;
        const size_t sp0 = sp.size();
        const int origin_w = p.ride == kCopter ? 24 : !p.ride ? 16 : 0;
        if (getenv("AK_ARENA_DRAWLOG") && (p.hurt > 0 || !p.ground))
            fprintf(stderr, "draw f%d P%d x %.2f lx %.2f mvx %.2f right %d d %04x hurt %d fly %d ground %d poison %d safe %d vx %.2f\n", frame_, i + 1, double(p.x), double(p.lx), double(mvx), int(p.right), d, p.hurt, p.fly, int(p.ground), p.poison, p.safe, double(p.vx));
        pose(d, i, i, p.x + (p.poison > 0 ? float((frame_ / 2) % 2 * 2 - 1) : 0.f), p.y, blink, (p.ride == kBike || p.ride == kBoat) && !p.right,
             false, origin_w, p.crouch && !p.ride ? 24 : 0);
        if (p.glove > 0 && (p.punch > 0 || (p.fist_t > 0 && !p.crouch)) && !p.ride) {
            const int gx = int(std::lround(p.x)) + (p.right ? 8 : -23), gy = int(std::lround(p.y)) - 21;
            const int t0 = !p.right && hud_style == 0 ? kGloveLeftTile : kGloveTile;
            Spr g[4];
            for (int k = 0; k < 4; k++) g[k] = {gx + (k & 1) * 8, gy + (k >> 1) * 8, t0 + k, mvx, mvy};
            sp.insert(sp.begin() + long(sp0), g, g + 4);
        }
        if (p.safe > 0 && p.inv == 0)
            for (size_t k = sp0; k < sp.size(); k++) sp[k].a = water_level_ ? 1.55f : 0.45f;
        if (p.ride && p.ride_cool > 0 && (frame_ / 3) % 2)
            for (size_t k = sp0; k < sp.size(); k++) sp[k].a = 0.35f;
        else if (p.ride && p.ride_t <= kWarn && (frame_ / 6) % 2)
            for (size_t k = sp0; k < sp.size(); k++) sp[k].a = 0.35f;
        crown_on(i, sp0, top);
        {
            const uint16_t st0p = m.vdp.sprite_tiles();
            int hi = 1 << 30;
            for (size_t k = sp0; k < sp.size(); k++)
                for (int row = 0; row < 8 && sp[k].y + row < hi; row++) {
                    const uint16_t a = uint16_t(st0p + sp[k].tile * 32 + row * 4);
                    if (m.vdp.vram[a & 0x3fff] | m.vdp.vram[(a + 1) & 0x3fff] | m.vdp.vram[(a + 2) & 0x3fff] | m.vdp.vram[(a + 3) & 0x3fff]) {
                        hi = sp[k].y + row;
                        break;
                    }
                }
            if (hi < (1 << 30)) top = std::min(top, float(hi) - 2);
        }
        const bool has_item = (p.power > 0 && (p.power > kWarn || (frame_ / 6) % 2)) || p.capsule ||
                              (p.cane > 0 && (p.cane > kWarn || (frame_ / 6) % 2)) || (p.glove > 0 && (p.glove > kWarn || (frame_ / 6) % 2));
        const float stack = has_item ? 29.f : 7.f;
        float dmvy = mvy;
        if (top < stack) top = stack, dmvy = 0;
        if (!(p.safe > 0 && p.safe < 150 && (frame_ / 4) % 2 && p.stocks < lives)) {
            const int w = p.stocks * 6 - 1;
            for (int k = 0; k < p.stocks; k++)
                sp.push_back({int(std::lround(p.x)) - w / 2 + 6 * k, int(top) - 6, kDotTile + i, mvx, dmvy});
        }
        if (p.power > 0 && (p.power > kWarn || (frame_ / 6) % 2)) item_icon(kBracelet, p.x, top - 12);
        else if (p.capsule) item_icon(p.capsule == 1 ? kCapsuleA : kCapsuleB, p.x, top - 12);
        else if (p.cane > 0 && (p.cane > kWarn || (frame_ / 6) % 2)) item_icon(kCane, p.x, top - 12);
        else if (p.glove > 0 && (p.glove > kWarn || (frame_ / 6) % 2)) item_icon(kGlove, p.x, top - 12);
        if (p.shield > 0 && (p.shield > kWarn || (frame_ / 6) % 2)) {
            const int t0 = hud_style == 0 ? kDigitTile + 4 : i * kSlotTiles + 12, ox = int(std::lround(p.x)) - 12, oy = int(std::lround(p.y)) - 25;
            static const int pc[6][3] = {{4, 0, 0}, {12, 0, 1}, {3, 8, 2}, {20, 8, 2}, {3, 16, 2}, {20, 16, 2}};
            for (const auto& q : pc) sp.push_back({ox + q[0], oy + q[1], t0 + q[2], mvx, mvy});
        }
    }
    for (const Enemy& e : enemies_) {
        const int age = frame_ - e.puff_at;
        if (e.gone > 0 && !puff_old() && age >= 1 && age <= 32) {
            const uint32_t d = rd16(rom_, sym::rom__DATA_8170_ + 1 + 2 * uint32_t(age <= 16 ? 0 : 1));
            const int n = std::min<int>(rd(rom_, d), 8);
            for (int k = 0; k < n; k++) {
                const int dy = int8_t(rd(rom_, d + 2 + uint32_t(k))), dx = int8_t(rd(rom_, d + 2 + uint32_t(n) + 2 * uint32_t(k)));
                const int t = enemy_tile_[rd(rom_, d + 3 + uint32_t(n) + 2 * uint32_t(k))];
                if (t >= 0) sp.push_back({e.puff_x + dx, e.puff_y + dy, t, 0, 0});
            }
            continue;
        }
        if (e.gone > 0 && (puff_old() || age != 0)) continue;
        const uint32_t anim = enemy_anim(e);
        const int frames = std::max(1, int(rd(rom_, anim)));
        const uint32_t d = rd16(rom_, anim + 1 + 2 * uint32_t(e.frame % frames));
        const int n = std::min<int>(rd(rom_, d), 8);
        int bottom = 0;
        for (int k = 0; k < n; k++) bottom = std::max(bottom, int(int8_t(rd(rom_, d + 2 + uint32_t(k)))) + 8);
        for (int k = 0; k < n; k++) {
            const int dy = int8_t(rd(rom_, d + 2 + uint32_t(k))), dx = int8_t(rd(rom_, d + 2 + uint32_t(n) + 2 * uint32_t(k)));
            const int t = enemy_tile_[rd(rom_, d + 3 + uint32_t(n) + 2 * uint32_t(k))];
            if (t >= 0) sp.push_back({int(std::lround(e.x)) - 8 + dx, int(std::lround(e.y)) - bottom + dy, t, e.vx, 0});
        }
    }
    if (storm_.on && storm_.state != 0) {
        const int cx = int(std::lround(storm_.x)), cy = int(std::lround(storm_.y));
        static const int kc[6][2] = {{1, 0}, {9, 0}, {17, 0}, {0, 8}, {8, 8}, {16, 8}};
        decltype(sp) st;
        for (int k = 0; k < 6; k++) st.push_back({cx + kc[k][0], cy + kc[k][1], storm_tile_[k], storm_.vx, 0});
        for (int k = 0; k < storm_.len; k++) st.push_back({cx + 8, cy + 16 + 8 * k, storm_tile_[6], 0, 0});
        sp.insert(sp.begin(), st.begin(), st.end());
    }
    {
        const uint16_t st0 = m.vdp.sprite_tiles();
        const int fr = (frame_ / 5) % 2;
        for (int place = 0; place < 4; place++)
            for (int t = 0; t < 4; t++) {
                const bool right = t >= 2;
                const uint32_t src = sym::rom__DATA_1DCC9_ + uint32_t((fr * 2 + (t & 1)) * 32);
                static const bool flash_old = getenv("AK_INVINC_FLASH_OLD") != nullptr;
                const bool flashing = !flash_old && suit_ >= 0 && suit_now_[place] >= 0;
                const int tn = (place * kSlotTiles + 12 + t) & 255;
                uint64_t mask = 0;
                for (int row = 0; row < 8; row++) {
                    uint8_t b[4];
                    for (int pl = 0; pl < 4; pl++) b[pl] = rd(rom_, src + uint32_t(row * 4 + pl));
                    uint8_t o[4] = {0, 0, 0, 0};
                    for (int x = 0; x < 8; x++) {
                        const int bit = 7 - x;
                        int c = ((b[0] >> bit) & 1) | ((b[1] >> bit) & 1) << 1 | ((b[2] >> bit) & 1) << 2 | ((b[3] >> bit) & 1) << 3;
                        if (flashing && c == suit_) mask |= uint64_t(1) << (row * 8 + (right ? 7 - x : x));
                        if (suit_ >= 0 && c == suit_ && (place > 0 || suit_now_[place] >= 0)) c = place < 4 && suit_now_[place] >= 0 ? suit_now_[place] : 7 + place;
                        const int ob = right ? x : bit;
                        for (int pl = 0; pl < 4; pl++) o[pl] |= uint8_t(((c >> pl) & 1) << ob);
                    }
                    for (int pl = 0; pl < 4; pl++) m.vdp.vram[(st0 + (place * kSlotTiles + 12 + t) * 32 + row * 4 + pl) & 0x3fff] = o[pl];
                }
                flash_mask_[tn] = mask, flash_ci_[tn] = mask ? uint8_t(suit_now_[place]) : 0;
            }
    }
    {
        const uint16_t st0 = m.vdp.sprite_tiles();
        static const int kZap[3] = {1, 3, 12};
        const int zc = kZap[(frame_ / 2) % 3];
        auto bubble = [&](int at) {
            for (int t = 0; t < 3; t++)
                for (int row = 0; row < 8; row++) {
                    uint8_t b[4];
                    for (int pl = 0; pl < 4; pl++) b[pl] = rd(rom_, sym::rom__DATA_1C4C9_ + uint32_t(t * 32 + row * 4 + pl));
                    const uint8_t any = uint8_t(b[0] | b[1] | b[2] | b[3]);
                    for (int pl = 0; pl < 4; pl++) b[pl] = (zc >> pl) & 1 ? any : 0;
                    for (int pl = 0; pl < 4; pl++) m.vdp.vram[(st0 + (at + t) * 32 + row * 4 + pl) & 0x3fff] = b[pl];
                }
        };
        if (hud_style == 0) bubble(kDigitTile + 4);
        else
            for (int place = 0; place < 4; place++)
                if (f_[place].shield > 0) bubble(place * kSlotTiles + 12);
    }
    int ride_slot = 4;
    for (const Thing& th : things_) {
        mvx = th.vx, mvy = th.ground ? 0.f : th.vy;
        if (th.kind >= 10 && th.kind < 20 && th.kind != 10 + kBoat) {
            if (th.life > 120 || (th.life / 5) % 2) {
                const int t0 = kIconTile + (th.kind == 10 + kBike ? 0 : 4);
                const int ix = int(std::lround(th.x)) - 8, iy = int(std::lround(th.y)) - 16;
                for (int k = 0; k < 4; k++) sp.push_back({ix + (k & 1) * 8, iy + (k >> 1) * 8, t0 + k, mvx, mvy});
            }
        } else if (th.kind >= 10 && th.kind < 20 && ride_slot < 7) {
            const int r = th.kind - 10;
            const uint32_t d = r == kBike ? sym::rom_alexRidingMotorcycleFrame1SpriteDescriptor
                             : r == kCopter ? sym::rom_alexFlyingPeticopterRightFrame0SpriteDescriptor
                                            : sym::rom_alexRidingBoatFrame0SpriteDescriptor;
            pose(d, ride_slot++, 4, th.x, th.y, false);
        } else if (th.kind < 10) {
            if (th.life > 120 || (th.life / 5) % 2) item_icon(th.kind, th.x, th.y);
        } else if (th.kind == 24) {
            const bool right = th.aux >= 0 && f_[th.aux].x >= th.x;
            const uint32_t anim = right ? sym::rom_ghostRightAnimationDescriptor : sym::rom_ghostLeftAnimationDescriptor;
            const uint32_t d = rd16(rom_, anim + 1 + 2 * uint32_t((th.life / 24) % 2));
            const int n = std::min<int>(rd(rom_, d), 8);
            for (int k = 0; k < n; k++) {
                const int dy = int8_t(rd(rom_, d + 2 + uint32_t(k))), dx = int8_t(rd(rom_, d + 2 + uint32_t(n) + 2 * uint32_t(k)));
                const int t = rd(rom_, d + 3 + uint32_t(n) + 2 * uint32_t(k));
                sp.push_back({int(th.x) - 8 + dx, int(th.y) - 8 + dy, kGhostTile + (t - 0x20), mvx, mvy});
            }
        } else if (th.kind == 20) {
            sp.push_back({int(th.x) - 4, int(th.y) - 4, kItemTile + 11, mvx, mvy});
        } else if (th.kind == 25) {
            item_icon(th.aux == 1 ? kCapsuleA : kCapsuleB, th.x, th.y + 8);
        } else if (th.kind == 26) {
            mvx = mvy = 0;
            if (th.life > 60 || (th.life / 5) % 2) item_icon(kCapsuleA, th.x, th.y);
        } else if (th.kind == 27) {
            const int place = th.owner >= 0 && th.owner < 4 ? th.owner : 0, t0 = place * kSlotTiles + 12 + (th.vx > 0 ? 2 : 0);
            const int lean = (frame_ / 5) % 2 == 0 ? (th.vx > 0 ? -1 : 1) : 0;
            sp.push_back({int(th.x) - 4, int(th.y) - 8, t0, mvx, mvy});
            sp.push_back({int(th.x) - 4 + lean, int(th.y), t0 + 1, mvx, mvy});
        } else if (th.kind == 22) {
            sp.push_back({int(th.x) - 4, int(th.y) - 4, kItemTile + (th.vx > 0 ? 21 : 20), mvx, mvy});
        } else if (th.kind == 23) {
            sp.push_back({int(th.x) - 4, int(th.y) - 4, kItemTile + th.owner + ((th.life / 8) & 1), mvx, mvy});
        } else if (th.kind == 21) {
            item_icon(kBag, th.x, th.y + 8);
        }
    }
    if (hud_style > 0) {
        mvx = mvy = 0;
        auto face = [&](int x, int y) {
            for (int k = 0; k < 4; k++) sp.push_back({x + (k & 1) * 8, y + (k >> 1) * 8, kItemTile + 16 + k, 0, 0});
        };
        auto digits = [&](int x, int y, int pl, int v) {
            (void)pl;
            v = std::clamp(v, 0, 99);
            if (v >= 10) sp.push_back({x, y, kDigitTile + v / 10, 0, 0}), x += 7;
            sp.push_back({x, y, kDigitTile + v % 10, 0, 0});
        };
        auto dot = [&](int x, int y, int pl) { sp.push_back({x, y, kDotTile + pl, 0, 0}); };
        int on = 0;
        for (int i = 0; i < 4; i++) on += f_[i].who != Who::Off;
        int k = 0;
        for (int i = 0; i < 4; i++) {
            if (f_[i].who == Who::Off) continue;
            if (hud_style == 1) {
                const int x = 128 - on * 9 + k * 18;
                dot(x, 6, i), digits(x + 6, 4, i, wins_[i]);
            } else if (hud_style == 2) {
                const int x = (i & 1) ? 222 : 6, y = (i & 2) ? 172 : 4;
                face(x, y), dot(x + 17, y + 6, i), digits(x + 23, y + 4, i, wins_[i]);
            } else if (hud_style == 3) {
                const Fighter& p = f_[i];
                if (!p.dead && p.stocks > 0) {
                    const int w = p.stocks * 6 - 1;
                    digits(int(std::lround(p.x)) - w / 2 - 10, int(p.y - 26) - 8, i, wins_[i]);
                }
            } else if (hud_style == 4) {
                const int x = 128 - on * 11 + k * 22;
                face(x + 2, 2);
                dot(x - 4, 7, i);
                for (int w = 0; w < std::min(wins_[i], 5); w++) sp.push_back({x + 2 + (w % 3) * 5 - 1, 19 + (w / 3) * 5, kPipTile, 0, 0});
            }
            k++;
        }
    }
    sprites_.clear();
    for (size_t k = 0; k < sp.size(); k++) {
        render::Sprite r{};
        r.x = int16_t(sp[k].x), r.y = int16_t(sp[k].y), r.tile = uint8_t(sp[k].tile), r.tall = 0, r.index = uint8_t(k);
        r.dx = sp[k].vx, r.dy = sp[k].vy, r.alpha = sp[k].a, r.born_x = 128, r.extra = false;
        r.own16 = own16(sp[k].tile) != nullptr;
        sprites_.push_back(r);
    }
    const uint16_t sat = m.vdp.sat_base();
    int k = 0;
    for (const Spr& s : sp) {
        if (k >= 63) break;
        if (s.y < -8 || s.y >= 192 || s.x < -8 || s.x >= 256) continue;
        const int sx = s.x < 0 ? 0 : s.x;
        m.vdp.vram[(sat + k) & 0x3fff] = uint8_t((s.y - 1) & 0xff);
        m.vdp.vram[(sat + 128 + 2 * k) & 0x3fff] = uint8_t(sx);
        m.vdp.vram[(sat + 129 + 2 * k) & 0x3fff] = uint8_t(s.tile);
        k++;
    }
    m.vdp.vram[(sat + k) & 0x3fff] = 0xd0;
}

void Arena::take_portraits(sms::Machine& m) {
    const uint16_t st0 = m.vdp.sprite_tiles();
    for (int i = 0; i < 4; i++) {
        std::fill(std::begin(portrait_[i]), std::end(portrait_[i]), 0u);
        if (f_[i].who == Who::Off) continue;
        int n;
        int8_t dy[12], dx[12];
        uint8_t tile[12];
        const int base = load_pose(m, sym::rom_alexIdleRightSpriteDescriptor, i, i, n, dy, dx, tile, false);
        int x0 = 99, y0 = 99;
        for (int k = 0; k < n; k++) x0 = std::min(x0, int(dx[k])), y0 = std::min(y0, int(dy[k]));
        for (int k = 0; k < n; k++)
            for (int row = 0; row < 8; row++)
                for (int px = 0; px < 8; px++) {
                    const uint16_t a = uint16_t(st0 + (base + tile[k]) * 32 + row * 4);
                    int c = 0;
                    for (int pl = 0; pl < 4; pl++) c |= ((m.vdp.vram[(a + pl) & 0x3fff] >> (7 - px)) & 1) << pl;
                    if (!c) continue;
                    const int x = dx[k] - x0 + px + 4, y = dy[k] - y0 + row + 4;
                    if (x < 0 || x >= 24 || y < 0 || y >= 32) continue;
                    const uint8_t col = c == (i == 0 ? suit_ : 7 + i) ? suit_col_[i] : m.vdp.cram[16 + c];
                    portrait_[i][y * 24 + x] = ((col & 3) * 85u) << 24 | (((col >> 2) & 3) * 85u) << 16 | (((col >> 4) & 3) * 85u) << 8 | 0xffu;
                }
    }
}

std::vector<std::string> Arena::hud() const {
    std::vector<std::string> out;
    for (int i = 0; i < 4; i++) {
        const Fighter& p = f_[i];
        if (p.who == Who::Off) {
            out.push_back("");
            continue;
        }
        std::string s = "P" + std::to_string(i + 1) + " ";
        if (p.stocks <= 0) s += tr::OUT;
        else s += std::string(size_t(p.stocks), '*');
        out.push_back(s + "|" + std::to_string(p.points));
    }
    if (over_ > 0) out.push_back(winner_text(winner_));
    return out;
}

}
