#include "build.h"
#include "skies.h"
#include "../host/msgtext.h"
#include "../host/endtext.h"
#include "glyphs.h"
#include "romfont.h"
#include "prof.h"
#include "ak_syms.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace render {
int g_shake_x = 0, g_shake_y = 0;
bool g_shake_on = true;
extern const int8_t kShake[10][2];
const int8_t kShake[10][2] = {{2, 2}, {-2, -1}, {2, -2}, {-1, 2}, {1, -1}, {-1, 1}, {1, 0}, {0, 1}, {-1, 0}, {0, 0}};
}

namespace render {

namespace {
constexpr int kTurnReel = 34, kTurnBlinds = 36, kTurnSky = 18;
constexpr uint32_t kModeSky8[kModeCount] = {0, 0xffaa55, 0xffaaff, 0x550000, 0x0000aa};
constexpr int kHorizon = 148;
constexpr int kHorizonShift[kModeCount] = {-28, 7, -3, 0, 0};
constexpr uint32_t kOptionsGround = 0x340000;
constexpr int kTurnOrder[5] = {4, 2, 3, 1, 0};
constexpr int kBayer4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
}

static int word_width(const std::string& s) {
    int w = 0;
    glyph::each(s, [&](int, int slot) { w += glyph::wide(slot) ? 12 : 8; });
    return w;
}
template <class Dot>
static void draw_word(const uint8_t* font, const std::string& s, int x, int y, Dot dot) {
    glyph::each(s, [&](int ch, int slot) {
        if (slot >= 0) {
            const glyph::G& g = glyph::at(slot);
            for (int r = 0; r < 16; r++)
                for (int c = 0; c < 16; c++)
                    if (g.rows[r] >> (15 - c) & 1) dot(x + c, y + r - 4);
            x += glyph::wide(slot) ? 12 : 8;
            return;
        }
        if (const uint8_t* g = font ? rom_glyph(font, char(ch)) : nullptr)
            for (int py = 0; py < 8; py++)
                for (int px = 0; px < 8; px++)
                    if ((g[py] >> (7 - px)) & 1) dot(x + px, y + py);
        x += 8;
    });
}

namespace {
inline int fdiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

struct SpreadTable {
    uint64_t v[256];
    constexpr SpreadTable() : v() {
        for (int b = 0; b < 256; b++) {
            uint64_t x = 0;
            for (int i = 0; i < 8; i++) x |= uint64_t((b >> (7 - i)) & 1) << (8 * i);
            v[b] = x;
        }
    }
    uint64_t operator[](int b) const { return v[b]; }
};
constexpr SpreadTable kSpread{};

inline int tile_pixel(const uint8_t* vram, uint16_t e, int px, int py) {
    if (e & 0x200) px = 7 - px;
    if (e & 0x400) py = 7 - py;
    const uint8_t* p = vram + (e & 0x1ff) * 32 + py * 4;
    const int bit = 7 - px;
    return ((p[0] >> bit) & 1) | (((p[1] >> bit) & 1) << 1) | (((p[2] >> bit) & 1) << 2) | (((p[3] >> bit) & 1) << 3);
}

inline uint32_t dim(uint32_t c, float k) {
    const uint32_t r = uint32_t(((c >> 16) & 255) * k), g = uint32_t(((c >> 8) & 255) * k), b = uint32_t((c & 255) * k);
    return (r << 16) | (g << 8) | b;
}

constexpr uint8_t kAllBytes[16] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
struct PutInfo {
    bool slow = false, water = false, jcw = false, jcd = false;
    uint8_t fill = 0;
    const ArtPack::Layer* L = nullptr;
    int ly2 = 0, pi = 0;
};

inline int wrap_signed(int d, int period) {
    d %= period;
    if (d < -period / 2) d += period;
    if (d >= period / 2) d -= period;
    return d;
}

}

void Builder::build(const sms::Machine& m, const Options& opt, const Frame* prev, Frame& f) {
    prof::start();
    f.shake_x = opt.arena ? opt.arena_shake_x : 0, f.shake_y = opt.arena ? opt.arena_shake_y : 0;
    f.boom = false;
    const sms::FrameRecord& rec = m.vdp.rec;
    const uint8_t* vram = rec.vram;
    const uint32_t* own_fb = m.own_picture ? m.vdp.fb : nullptr;
    auto console_fb = [&]() -> const uint32_t* {
        if (!own_fb) {
            own_fb_.resize(size_t(sms::kWidth) * sms::kHeight);
            sms::draw_recorded(rec, own_fb_.data());
            own_fb = own_fb_.data();
        }
        return own_fb;
    };
    if (static const bool old_way = getenv("AK_REWIND_WINGS_OLD") != nullptr; step_any_ && int32_t(rec.frame - step_frame_) < 0 && !old_way)
        learned_recall(rec.frame);
    {
        const uint32_t d = rec.frame - step_frame_;
        step_ = !step_any_ ? 1 : d == 0 ? 0 : d <= 8 ? int(d) : 1;
        step_frame_ = rec.frame, step_any_ = true;
    }
    wide.dive_across = opt.dive_across;
    wide.update(m, rec);
    prof::mark(10, "build: following the level");
    if (wide.locked && (m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 6 && m.ram[sym::v_lives & 0x1fff] == 1 &&
        m.vdp.vram[(m.vdp.name_base() + 10 * 64 + 20) & 0x3fff] == 0xd7)
        wide.locked = false;
    static const bool art43_old = getenv("AK_43_ART_OLD") != nullptr;
    const bool art43 = !opt.widescreen && opt.art && !opt.art->empty() && !art43_old;
    const bool left_map = wide.locked && !opt.widescreen && !art43 && opt.fill_left_column;
    static const bool late_mask_old = getenv("AK_LATE_MASK_OLD") && atoi(getenv("AK_LATE_MASK_OLD")) != 0;
    bool frame_masked = false;
    for (int y = 0; y < sms::kHeight && !late_mask_old && !frame_masked; y++) frame_masked = (rec.line[y].reg[0] & 0x20) != 0;
    int left_ok_y = 1 << 30;
    bool left_ok = false;
    if (!opt.widescreen && !art43) wide.locked = false;

    f.number = rec.frame;
    f.valid = true;
    const sms::LineState& l0 = rec.line[0];
    const bool tablet = (m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 11 &&
                        sym::rom_hirottaStoneCloseUpPalette + 32 <= m.rom.size() &&
                        !memcmp(l0.cram, &m.rom[sym::rom_hirottaStoneCloseUpPalette], 32);
    const bool map_screen = (m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 11 && !tablet;
    if (map_screen) {
        const size_t z = size_t((l0.reg[2] & 0x0e) << 10) + 20 * 64 + 9 * 2, d = z - 2;
        if (vram[z] == 0xc0 && !(vram[z + 1] & 1) && (vram[d] == 0 || (vram[d] >= 0xc0 && vram[d] <= 0xc9)) && !(vram[d + 1] & 1) &&
            ((vram[d + 1] ^ vram[z + 1]) & 0x08)) {
            pause_vram_.assign(vram, vram + 0x4000);
            pause_vram_[z + 1] = uint8_t((vram[z + 1] & ~0x08) | (vram[d + 1] & 0x08));
            vram = pause_vram_.data();
        }
    }
    const ArtPack* art = opt.art && !opt.art->empty() && !map_screen ? opt.art : nullptr;
    const bool art_tiles = art && art->tiles() && !map_screen;
    auto rgb_of = [&](uint8_t c) { return art ? art->colour(c) : sms::Vdp::colour(c) & 0xffffff; };
    ArtPack::Entry bg_rep[1024];
    uint8_t bg_state[1024];
    ArtPack::Entry wing_rep[1024];
    uint8_t wing_state[1024] = {};
    uint8_t rep_cram[32];
    bool rep_set = false;
    auto sync_cram = [&](const uint8_t* cram) {
        if (rep_set && !memcmp(rep_cram, cram, 32)) return;
        memcpy(rep_cram, cram, 32);
        memset(bg_state, 0, sizeof bg_state);
        memset(wing_state, 0, sizeof wing_state);
        rep_set = true;
    };
    {
        const int st_v = m.ram[sym::v_gameState & 0x1fff] & 0x0f;
        const int lv_v = m.ram[sym::v_level & 0x1fff];
        if (st_v == 10) {
            play_vram_.assign(rec.vram, rec.vram + 0x4000);
            play_vram_level_ = lv_v;
        } else if (st_v != 7 && st_v != 9) {
            play_vram_level_ = -1;
        }
    }
    const bool held_tiles = (((m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 7) || ((m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 9)) &&
                            play_vram_level_ == m.ram[sym::v_level & 0x1fff] && play_vram_.size() == 0x4000;
    const uint8_t* wing_vram = held_tiles ? play_vram_.data() : vram;
    auto decode = [&](int which, const uint8_t* base) {
        std::vector<uint8_t>& copy = pat_copy_[which];
        std::vector<uint8_t>& out = pat_dec_[which];
        std::vector<uint32_t>& ver = pat_ver_[which];
        std::vector<uint16_t>& used = pat_used_[which];
        const bool all = copy.size() != 512 * 32;
        if (all) copy.assign(512 * 32, 0), out.assign(512 * 64, 0), ver.assign(512, 0), used.assign(512, 0), pat_mask_[which].assign(512 * 16, 0);
        for (int t = 0; t < 512; t++) {
            if (!all && !memcmp(&copy[size_t(t) * 32], base + t * 32, 32)) continue;
            memcpy(&copy[size_t(t) * 32], base + t * 32, 32);
            ver[size_t(t)] = ++ver_next_;
            uint16_t u = 0;
            for (int py = 0; py < 8; py++) {
                const uint8_t* p = base + t * 32 + py * 4;
                const uint64_t row = kSpread[p[0]] | kSpread[p[1]] << 1 | kSpread[p[2]] << 2 | kSpread[p[3]] << 3;
                uint8_t* o = &out[size_t(t) * 64 + py * 8];
                memcpy(o, &row, 8);
                for (int px = 0; px < 8; px++) u |= uint16_t(1u << o[px]);
            }
            used[size_t(t)] = u;
            for (int c = 0; c < 16; c++) pat_mask_[which][size_t(t) * 16 + c] = (u >> c) & 1 ? 0xff : 0;
        }
    };
    decode(0, vram);
    const uint8_t* dec_v = pat_dec_[0].data();
    const uint8_t* dec_wing = dec_v;
    if (wing_vram != vram) decode(1, wing_vram), dec_wing = pat_dec_[1].data();
    auto tpv = [&](int e, int px, int py) -> int {
        if (e & 0x200) px = 7 - px;
        if (e & 0x400) py = 7 - py;
        return dec_v[(e & 0x1ff) * 64 + py * 8 + px];
    };
    auto tpw = [&](int e, int px, int py) -> int {
        if (e & 0x200) px = 7 - px;
        if (e & 0x400) py = 7 - py;
        return dec_wing[(e & 0x1ff) * 64 + py * 8 + px];
    };
    prof::mark(0, "build: decode");
    if (wide.locked && wide.map) {
        const LevelMap& lm0 = *wide.map;
        const size_t ncell = size_t(lm0.cols) * lm0.rows;
        if (cell_map_ != wide.map->serial || cell_has_.size() != ncell) {
            {
                CellUndo u;
                u.frame = rec.frame;
                u.all = std::make_shared<CellsAll>(CellsAll{cell_map_, std::move(cell_pat_), std::move(cell_has_), std::move(cell_pat0_),
                                                            std::move(cell_ent_), std::move(cell_ent0_)});
                cell_undo_.push_back(std::move(u));
            }
            if (getenv("AK_MAP_DEBUG")) fprintf(stderr, "map: serial %llu at %p, %dx%d\n", (unsigned long long)wide.map->serial, (void*)wide.map.get(), lm0.cols, lm0.rows);
            cell_map_ = wide.map->serial;
            cell_pat_.assign(ncell * 32, 0);
            cell_has_.assign(ncell, 0);
            cell_ent_.assign(ncell, 0);
            cell_ent0_.assign(ncell, 0);
            cell_pat0_.assign(ncell * 32, 0);
        }
        if ((m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 10) {
            const int c0 = (wide.cam_x + 7) >> 3, c1 = (wide.cam_x + 256) >> 3;
            const int r0 = (wide.cam_y + 7) >> 3, r1 = (wide.cam_y + 192) >> 3;
            for (int r = std::max(0, r0); r < std::min(lm0.rows, r1); r++)
                for (int c = std::max(0, c0); c < std::min(lm0.cols, c1); c++) {
                    const uint16_t e = lm0.at(c, r);
                    if (e == kNoTile) continue;
                    const size_t i = size_t(r) * lm0.cols + c;
                    const uint8_t* live = vram + (e & 0x1ff) * 32;
                    uint8_t* pat = &cell_pat_[i * 32];
                    const bool other = wide.rooms && cell_has_[i] && cell_ent_[i] != e;
                    if (!cell_has_[i] || cell_ent_[i] != e || memcmp(pat, live, 32)) {
                        CellUndo u;
                        u.frame = rec.frame, u.i = int64_t(i), u.has = cell_has_[i], u.ent = cell_ent_[i], u.ent0 = cell_ent0_[i];
                        memcpy(u.pat, pat, 32), memcpy(u.pat0, &cell_pat0_[i * 32], 32);
                        cell_undo_.push_back(std::move(u));
                    }
                    if (!cell_has_[i]) cell_ent0_[i] = e, memcpy(&cell_pat0_[i * 32], live, 32);
                    if (cell_has_[i] && !other && memcmp(pat, live, 32)) cell_has_[i] = 2;
                    else if (!cell_has_[i]) cell_has_[i] = 1;
                    cell_ent_[i] = e;
                    memcpy(pat, live, 32);
                }
        }
    }
    bool qbox = false;
    {
        uint32_t hq = 2166136261u;
        for (int i = 5 * 32; i < 9 * 32; i++) hq = (hq ^ vram[i]) * 16777619u;
        static const bool qbox_old = getenv("AK_QBOX_OLD") != nullptr, qbox_debug = getenv("AK_QBOX_DEBUG") != nullptr;
        qbox = hq == 0x0bd67774u && !qbox_old;
        if (qbox_debug) { static int n = 0; if (n++ % 300 == 0) fprintf(stderr, "qbox hash %08x\n", hq); }
    }
    int src_cell = -1;
    const uint8_t* src_pat = nullptr;
    std::unordered_map<int, ArtPack::Entry> cell_rep;
    auto set_src = [&](int sx_, int sy_) {
        src_cell = -1, src_pat = nullptr;
        if (!wide.map || cell_map_ != wide.map->serial) return;
        const int c = fdiv(sx_, 8), r = fdiv(sy_, 8);
        if (c < 0 || r < 0 || c >= wide.map->cols || r >= wide.map->rows) return;
        const size_t i = size_t(r) * wide.map->cols + c;
        if (cell_has_[i] != 1) return;
        const uint16_t me = wide.map->at(c, r);
        if (!wide.rooms || cell_ent_[i] == me) src_cell = int(i), src_pat = &cell_pat_[i * 32];
        else if (cell_ent0_[i] == me) src_cell = int(i), src_pat = &cell_pat0_[i * 32];
    };
    auto bg_tile = [&](int t, int sel, bool wing = false) -> const ArtPack::Entry& {
        const int k = t * 2 + sel;
        if (wing && held_tiles) {
            if (!wing_state[k]) {
                wing_rep[k] = art->find(wing_vram + t * 32, rep_cram + sel * 16);
                wing_state[k] = 1;
            }
            return wing_rep[k];
        }
        if (!bg_state[k]) {
            if (qbox && t >= 5 && t <= 8 && !sel) {
                uint8_t q[16];
                memcpy(q, rep_cram, 16), q[2] = 0x37;
                bg_rep[k] = art->find(vram + t * 32, q);
                if (getenv("AK_QBOX_DEBUG")) fprintf(stderr, "qbox art %d: %s (c2 %02x)\n", t, ArtPack::first(bg_rep[k]) ? "found" : "missing", rep_cram[2] & 63);
                if (!ArtPack::first(bg_rep[k])) bg_rep[k] = art->find(vram + t * 32, rep_cram + sel * 16);
            } else
            bg_rep[k] = art->find(vram + t * 32, rep_cram + sel * 16);
            bg_state[k] = 1;
        }
        return bg_rep[k];
    };
    const bool any_mat = art && art->materials();
    if (art) water_.assign(size_t(kCanvasW) * kCanvasH, 0), mapped_.assign(size_t(kCanvasW) * kCanvasH, 0);
    const int level_now = m.ram[sym::v_level & 0x1fff];
    uint16_t bag_tile[4] = {0xffff, 0xffff, 0xffff, 0xffff};
    {
        const uint16_t mtp = uint16_t(m.ram[sym::v_metatileNametablePointer & 0x1fff] | (m.ram[(sym::v_metatileNametablePointer + 1) & 0x1fff] << 8));
        auto rw = [&](uint32_t a) -> uint16_t { return a + 1 < m.rom.size() ? uint16_t(m.rom[a] | (m.rom[a + 1] << 8)) : 0; };
        const uint32_t t = 5u * 0x4000u + (uint32_t(mtp + 2 * 10) & 0x3fff);
        const uint32_t pw = 5u * 0x4000u + (uint32_t(rw(t)) & 0x3fff);
        bool bag = mtp >= 0x8000;
        for (int k = 0; k < 4 && bag; k++) bag = (rw(pw + 2u * uint32_t(k)) >> 13) == 2;
        for (int k = 0; k < 4 && bag; k++) bag_tile[k] = uint16_t(rw(pw + 2u * uint32_t(k)) & 0x1ff);
    }
    auto is_bag = [&](int e) {
        if ((m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 11) return false;
        e &= 0x1ff;
        return e == bag_tile[0] || e == bag_tile[1] || e == bag_tile[2] || e == bag_tile[3];
    };
    const uint8_t st_raw = m.ram[sym::v_gameState & 0x1fff];
    const bool intro_map = (st_raw & 0x0f) == 3 || st_raw == 0x0a;
    const bool fills = art && art->backdrops() && !intro_map && !tablet;
    const int S = art ? art->scale() : 1;
    f.art_scale = S;
    const int HW = kCanvasW * S;
    if (S > 1) {
        f.canvas_hi.resize(size_t(HW) * kCanvasH * S);
        f.atlas_hi.resize(size_t(128 * S) * 128 * S);
        hi_set_.assign(size_t(kCanvasW) * kCanvasH, 0);
    } else {
        f.canvas_hi.clear();
        f.atlas_hi.clear();
    }
    auto hi_px = [&](size_t i, int sx, int sy) -> uint32_t& {
        const size_t cx = i % kCanvasW, cy = i / kCanvasW;
        return f.canvas_hi[(cy * S + sy) * HW + cx * S + sx];
    };
    if (any_mat) {
        mat_.assign(size_t(kCanvasW) * kCanvasH, 0);
        mat_orig_.resize(size_t(kCanvasW) * kCanvasH);
    }
    f.display_on = false;
    for (int y = 0; y < sms::kHeight; y++) f.display_on |= (rec.line[y].reg[1] & 0x40) != 0;
    bool title_hold = false;
    {
        const bool title_state = (m.ram[sym::v_gameState & 0x1fff] & 0x0f) <= 1;
        title_out_ = title_state ? 0 : std::min(title_out_ + step_, 99);
        if (!title_state) title_run_ = 0;
        else if (title_run_ < 3) title_run_ = f.display_on ? title_run_ + step_ : 0;
        if (title_state && title_run_ < 3) f.display_on = false, title_hold = true;
        if (art && !title_state && title_out_ >= 1 && title_out_ <= 3) f.display_on = false, title_hold = true;
        if (art && st_raw == 0x08 && (m.ram[0xd800 & 0x1fff] & 1)) {
            const uint32_t* const cfb = console_fb();
            const uint32_t c0 = cfb[0];
            int same = 0;
            for (int i = 0; i < sms::kWidth * sms::kHeight; i += 7) same += cfb[i] == c0;
            if ((c0 & 0xffffff) != 0 && same * 7 * 10 >= sms::kWidth * sms::kHeight * 9) f.display_on = false, title_hold = true;
        }
    }
    f.vscroll = l0.vscroll;
    for (int y = 0; y < sms::kHeight; y++) {
        const sms::LineState& ls = rec.line[y];
        f.hscroll[y] = (ls.reg[0] & 0x40) && y < 16 ? 0 : ls.reg[8];
    }

    int count[32] = {};
    for (int y = 0; y < sms::kHeight; y += 4) {
        const sms::LineState& ls = rec.line[y];
        const uint16_t nt = (ls.reg[2] & 0x0e) << 10;
        int row = y + ls.vscroll;
        if (row >= 224) row -= 224;
        for (int c = 0; c < 32; c++) {
            const uint16_t e = vram[nt + row / 8 * 64 + c * 2] | (vram[nt + row / 8 * 64 + c * 2 + 1] << 8);
            for (int px = 0; px < 8; px += 2) count[tpv(e, px, row & 7) | ((e & 0x800) ? 16 : 0)]++;
        }
    }
    int dom = 0;
    for (int i = 1; i < 32; i++)
        if (count[i] > count[dom]) dom = i;
    static const bool sky8_old = getenv("AK_SKY8_OLD") && atoi(getenv("AK_SKY8_OLD")) != 0;
    const bool art_on = opt.art && !opt.art->empty();
    const bool sky8 = !art_on && !sky8_old;
    auto sky_is = [&](uint8_t c, int lv, bool* own) -> bool {
        if (art_on) {
            const ArtPack::Backdrop* b = opt.art->backdrop(c, lv);
            if (own) *own = b && b->level == lv;
            return b != nullptr;
        }
        if (!sky8) {
            if (own) *own = false;
            return false;
        }
        return sky_colour(c, lv, own);
    };
    if (art_on || sky8) {
        const int lv = m.ram[sym::v_level & 0x1fff];
        int best = -1;
        bool best_own = false;
        for (int i = 0; i < 32; i++) {
            bool own = false;
            if (!sky_is(l0.cram[i], lv, &own) || count[i] * 8 < count[dom]) continue;
            if ((l0.cram[i] & 63) == 0x2F && (m.ram[sym::v_gameState & 0x1fff] & 0x0f) > 1) continue;
            if (best < 0 || (own && !best_own) || (own == best_own && count[i] > count[best])) best = i, best_own = own;
        }
        if (best >= 0) dom = best;
    }
    static const bool cragg_sky8_old = getenv("AK_CRAGG_SKY8_OLD") && atoi(getenv("AK_CRAGG_SKY8_OLD")) != 0;
    if (sky8 && !cragg_sky8_old && m.ram[sym::v_level & 0x1fff] == 17 && (l0.cram[dom] & 63) == 0x38)
        for (int i = 0; i < 32; i++)
            if ((l0.cram[i] & 63) == 0x30 && count[i] > 0) { dom = i; break; }
    if (m.ram[sym::v_level & 0x1fff] == 16 && (l0.cram[dom] & 63) != 0x20 && (art_on || !getenv("AK_JC_NIGHT8_OLD")))
        for (int i = 0; i < 32; i++)
            if ((l0.cram[i] & 63) == 0x20 && count[i] > 0) { dom = i; break; }
    static const bool jc_wall_old = getenv("AK_JC_WALL_OLD") && atoi(getenv("AK_JC_WALL_OLD")) != 0;
    if (!jc_wall_old && (art_on || sky8) && m.ram[sym::v_level & 0x1fff] == 16 && (l0.cram[dom] & 63) == 0x01 &&
        (m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 10)
        for (int i = 0; i < 16; i++)
            if ((l0.cram[i] & 63) == 0x20) { dom = i; break; }
    {
        const int st_d = m.ram[sym::v_gameState & 0x1fff] & 0x0f;
        const bool after_box = st_d == 10 && box_closed_ < 4;
        if (st_d == 10 && !after_box) play_dom_ = l0.cram[dom] & 63, play_dom_level_ = m.ram[sym::v_level & 0x1fff];
        else if ((st_d == 7 || st_d == 9 || after_box) && play_dom_ >= 0 && play_dom_level_ == m.ram[sym::v_level & 0x1fff] &&
                 (l0.cram[dom] & 63) != play_dom_)
            for (int i = 0; i < 32; i++)
                if ((l0.cram[i] & 63) == play_dom_ && count[i] > 0) { dom = i; break; }
    }
    const int st_now = m.ram[sym::v_gameState & 0x1fff] & 0x0f;
    if (st_now == 5) in_shop_ = true;
    else if (st_now != 7) in_shop_ = false;
    if (st_now == 7 || st_now == 9) box_closed_ = 0;
    if (st_now == 7) jk_ready_ = 0;
    else if (st_now == 9 && jk_ready_ < 10) jk_ready_ = std::min(10, jk_ready_ + step_);
    else if (st_now != 9) jk_ready_ = 10;
    if (st_now != 7 && st_now != 9 && box_closed_ < 1000) box_closed_ = std::min(1000, box_closed_ + step_);
    const bool shop_state = (st_now == 5 || (st_now == 7 && in_shop_)) && !wide.locked;
    const bool shop = shop_state ||
                      ((st_now == 10 || (st_now == 8 && !(m.ram[0xD800 & 0x1fff] && (l0.cram[dom] & 63) == 0))) && !wide.locked && art &&
                       (box_closed_ > 30 || (st_now == 8 && m.ram[0xD800 & 0x1fff] && (l0.cram[dom] & 63) != 0)));
    int shop_floor = sms::kHeight;
    const bool real_shop = shop_state;
    if (real_shop) {
        const sms::LineState& lt = rec.line[0];
        const uint16_t nt0 = (lt.reg[2] & 0x0e) << 10;
        auto at = [&](int r, int c) { return uint16_t((vram[nt0 + r * 64 + c * 2] | (vram[nt0 + r * 64 + c * 2 + 1] << 8)) & 0x7ff); };
        shop_floor = sms::kHeight - 32;
        for (int r = 12; r < 24; r++)
            if (at(r, 0) == at(r, 2) && at(r, 2) == at(r, 4) && at(r, 1) == at(r, 3) && at(r, 0) != at(r, 1)) {
                shop_floor = r * 8 - lt.vscroll;
                break;
            }
    }
    bool hall_33 = false;
    if (shop) {
        const sms::LineState& lt = rec.line[0];
        const uint16_t nt0 = (lt.reg[2] & 0x0e) << 10;
        const uint16_t e0 = vram[nt0] | (vram[nt0 + 1] << 8);
        const int corner = tpv(e0, 0, 0) | ((e0 & 0x800) ? 16 : 0);
        if (real_shop || !art || art->backdrop(l0.cram[corner], m.ram[sym::v_level & 0x1fff]) ||
            !art->backdrop(l0.cram[dom], m.ram[sym::v_level & 0x1fff]))
            dom = corner;
        if (art && m.ram[sym::v_level & 0x1fff] == 17 && (l0.cram[corner] & 63) == 0x01) {
            dom = corner;
            hall_33 = true;
        }
    }
    if (tablet) dom = 0;
    const uint32_t far_rgb = sms::Vdp::colour(l0.cram[dom]) & 0xffffff;
    std::vector<uint8_t> keep_bg, title_panel;
    auto bg_memo_hit = [&](int kind, uint8_t back) {
        bg_key_.assign(vram, vram + 0x4000);
        bg_key_.insert(bg_key_.end(), l0.cram, l0.cram + 32);
        bg_key_.push_back(back);
        for (int y = 0; y < sms::kHeight; y++) {
            const sms::LineState& ls = rec.line[y];
            const uint8_t k[3] = {ls.reg[2], ls.vscroll, ls.reg[8]};
            bg_key_.insert(bg_key_.end(), k, k + 3);
        }
        BgMemo& b = bg_memo_[kind];
        if (b.key != bg_key_) return false;
        keep_bg = b.keep_bg;
        if (kind == 0) title_panel = b.title_panel;
        return true;
    };
    auto bg_memo_put = [&](int kind) {
        BgMemo& b = bg_memo_[kind];
        b.key.swap(bg_key_);
        b.keep_bg = keep_bg;
        if (kind == 0) b.title_panel = title_panel;
    };
    const bool title_bg = art && !wide.locked && (l0.cram[dom] & 63) == 0x2F, title_memo = title_bg && bg_memo_hit(0, 0);
    if (title_bg && !title_memo) {
        const int W = sms::kWidth, Hh = sms::kHeight;
        std::vector<uint8_t> c(size_t(W) * Hh);
        for (int y = 0; y < Hh; y++) {
            const sms::LineState& ls = rec.line[y];
            const uint16_t nt = (ls.reg[2] & 0x0e) << 10;
            int row = (y + ls.vscroll) % 224;
            for (int x = 0; x < W; x++) {
                const int bx = (x - ls.reg[8]) & 255;
                const uint16_t e = vram[nt + row / 8 * 64 + (bx >> 3) * 2] | (vram[nt + row / 8 * 64 + (bx >> 3) * 2 + 1] << 8);
                c[size_t(y) * W + x] = l0.cram[tpv(e, bx & 7, row & 7) | ((e & 0x800) ? 16 : 0)] & 63;
            }
        }
        keep_bg.assign(size_t(W) * Hh, 0);
        std::vector<int> stack, comp;
        std::vector<uint8_t> seen(size_t(W) * Hh, 0);
        for (int i0 = 0; i0 < W * Hh; i0++) {
            if (seen[i0] || c[i0] != 0x2F) continue;
            comp.clear();
            stack.assign(1, i0);
            seen[i0] = 1;
            bool blue = false;
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                comp.push_back(i);
                const int x = i % W, y = i / W;
                const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
                for (auto& n : nb) {
                    if (n[0] < 0 || n[1] < 0 || n[0] >= W || n[1] >= Hh) continue;
                    const int j = n[1] * W + n[0];
                    if (c[j] == 0x30) blue = true;
                    if (!seen[j] && c[j] == 0x2F) seen[j] = 1, stack.push_back(j);
                }
            }
            if (blue && comp.size() < 2000 && comp[0] / W < 160)
                for (int i : comp) keep_bg[i] = 1;
        }
        std::fill(seen.begin(), seen.end(), 0);
        title_panel.assign(size_t(W) * Hh, 0);
        for (int i0 = 0; i0 < W * Hh; i0++) {
            if (seen[i0] || c[i0] == 0x2F) continue;
            comp.clear();
            stack.assign(1, i0);
            seen[i0] = 1;
            int blue = 0;
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                comp.push_back(i);
                if ((c[i] >> 4) == 3 && (c[i] & 3) == 0) blue++;
                const int x = i % W, y = i / W;
                const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
                for (auto& n : nb) {
                    if (n[0] < 0 || n[1] < 0 || n[0] >= W || n[1] >= Hh) continue;
                    const int j = n[1] * W + n[0];
                    if (!seen[j] && c[j] != 0x2F) seen[j] = 1, stack.push_back(j);
                }
            }
            if (blue >= 100)
                for (int i : comp) title_panel[i] = 1;
        }
        std::fill(seen.begin(), seen.end(), 0);
        for (int i0 = 0; i0 < W * Hh; i0++) {
            if (seen[i0] || c[i0] != 0x2F) continue;
            comp.clear();
            stack.assign(1, i0);
            seen[i0] = 1;
            bool edge = false, by_picture = true;
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                comp.push_back(i);
                const int x = i % W, y = i / W;
                if (x == 0 || y == 0 || x == W - 1 || y == Hh - 1) edge = true;
                const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
                for (auto& n : nb) {
                    if (n[0] < 0 || n[1] < 0 || n[0] >= W || n[1] >= Hh) continue;
                    const int j = n[1] * W + n[0];
                    if (c[j] != 0x2F) by_picture &= title_panel[j] != 0;
                    else if (!seen[j]) seen[j] = 1, stack.push_back(j);
                }
            }
            if (!edge && by_picture && comp.size() < 400)
                for (int i : comp) title_panel[i] = 1;
        }
        for (size_t i = 0; i < keep_bg.size(); i++)
            if (keep_bg[i]) title_panel[i] = 1;
        bg_memo_put(0);
    }
    static const bool shop_flat = getenv("AK_SHOP_WINDOW_OLD") != nullptr;
    const bool shop_memo = art && real_shop && shop_flat && bg_memo_hit(1, l0.cram[dom] & 63);
    if (art && real_shop && shop_flat && !shop_memo) {
        const int W = sms::kWidth, Hh = sms::kHeight;
        const uint8_t back = l0.cram[dom] & 63;
        std::vector<uint8_t> c(size_t(W) * Hh);
        for (int y = 0; y < Hh; y++) {
            const sms::LineState& ls = rec.line[y];
            const uint16_t nt = (ls.reg[2] & 0x0e) << 10;
            const int row = (y + ls.vscroll) % 224;
            for (int x = 0; x < W; x++) {
                const int bx = (x - ls.reg[8]) & 255;
                const uint16_t e = vram[nt + row / 8 * 64 + (bx >> 3) * 2] | (vram[nt + row / 8 * 64 + (bx >> 3) * 2 + 1] << 8);
                c[size_t(y) * W + x] = (l0.cram[tpv(e, bx & 7, row & 7) | ((e & 0x800) ? 16 : 0)] & 63) == back;
            }
        }
        keep_bg.assign(size_t(W) * Hh, 0);
        std::vector<uint8_t> seen(size_t(W) * Hh, 0);
        std::vector<int> stack, comp;
        for (int i0 = 0; i0 < W * Hh; i0++) {
            if (seen[i0] || !c[i0]) continue;
            comp.clear();
            stack.assign(1, i0);
            seen[i0] = 1;
            bool edge = false;
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                comp.push_back(i);
                const int x = i % W, y = i / W;
                if (x <= 8 || x >= W - 1 || y == 0 || y >= Hh - 1) edge = true;
                const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
                for (auto& n : nb) {
                    if (n[0] < 0 || n[1] < 0 || n[0] >= W || n[1] >= Hh) continue;
                    const int j = n[1] * W + n[0];
                    if (!seen[j] && c[j]) seen[j] = 1, stack.push_back(j);
                }
            }
            if (!edge)
                for (int i : comp) keep_bg[i] = 1;
        }
        bg_memo_put(1);
    }
    bool big_colour[32] = {};
    bool top_colour[32] = {};
    {
        const sms::LineState& lt = rec.line[0];
        const uint16_t nt = (lt.reg[2] & 0x0e) << 10;
        const int row = lt.vscroll % 224;
        for (int c = 0; c < 32; c++) {
            const uint16_t e = vram[nt + row / 8 * 64 + c * 2] | (vram[nt + row / 8 * 64 + c * 2 + 1] << 8);
            for (int px = 0; px < 8; px += 2) top_colour[tpv(e, px, row & 7) | ((e & 0x800) ? 16 : 0)] = true;
        }
    }
    int water_top[32];
    for (int i = 0; i < 32; i++) water_top[i] = 1 << 20;
    static const bool water8_old = getenv("AK_WATER8_OLD") && atoi(getenv("AK_WATER8_OLD")) != 0;
    const bool water8_scan = !art && sky8 && !water8_old && level_now == 17;
    int water8_top = 1 << 20;
    for (int y = sms::kHeight - 1; y >= 0; y -= 2) {
        const sms::LineState& ls = rec.line[y];
        const uint16_t nt = (ls.reg[2] & 0x0e) << 10;
        int row = y + ls.vscroll;
        if (row >= 224) row -= 224;
        int cl[2];
        for (int side = 0; side < 2; side++) {
            const int c = side ? 20 : 12;
            const uint16_t e = vram[nt + row / 8 * 64 + c * 2] | (vram[nt + row / 8 * 64 + c * 2 + 1] << 8);
            cl[side] = tpv(e, 3, row & 7) | ((e & 0x800) ? 16 : 0);
        }
        const uint16_t em = vram[nt + row / 8 * 64 + 16 * 2] | (vram[nt + row / 8 * 64 + 16 * 2 + 1] << 8);
        const int cm = tpv(em, 3, row & 7) | ((em & 0x800) ? 16 : 0);
        if (cl[0] == cl[1] && cl[0] == cm && wide.locked && !(art && (l0.cram[cm] & 63) == 0x38))
            water_top[cl[0]] = y + wide.cam_y;
        if (art && wide.locked) {
            int n = 0, li = -1;
            for (int c = 0; c < 32; c++) {
                const uint16_t e = vram[nt + row / 8 * 64 + c * 2] | (vram[nt + row / 8 * 64 + c * 2 + 1] << 8);
                const int i = tpv(e, 3, row & 7) | ((e & 0x800) ? 16 : 0);
                if ((l0.cram[i] & 63) == 0x38) n++, li = i;
            }
            if (n >= 10) water_top[li] = y + wide.cam_y;
        }
        if (water8_scan && wide.locked) {
            int n = 0;
            for (int c = 0; c < 32; c++) {
                const uint16_t e = vram[nt + row / 8 * 64 + c * 2] | (vram[nt + row / 8 * 64 + c * 2 + 1] << 8);
                if ((l0.cram[tpv(e, 3, row & 7) | ((e & 0x800) ? 16 : 0)] & 63) == 0x38) n++;
            }
            if (n >= 10) water8_top = y + wide.cam_y;
        }
    }
    if (art)
        for (int i = 0; i < 32; i++)
            if ((l0.cram[i] & 63) == 0x38 && water_top[i] < 1 << 20) water_top[i] &= ~7;
    f.water_y = 1 << 20;
    bool sky_over_water = false;
    if (art && f.display_on) {
        const int lv = m.ram[sym::v_level & 0x1fff];
        const int layout = m.ram[sym::v_levelLayoutPointer & 0x1fff] | m.ram[(sym::v_levelLayoutPointer + 1) & 0x1fff] << 8;
        auto rom16 = [&](size_t a) { return a + 1 < m.rom.size() ? int(m.rom[a] | m.rom[a + 1] << 8) : -1; };
        const int desc = lv >= 1 && lv < 32 ? rom16(size_t(sym::rom_LevelDescriptorPointerTable) + 2 * size_t(lv - 1)) : -1;
        const int desc_layout = desc >= 0 ? rom16(size_t(desc) + 1) : -1;
        const bool foreign = layout && desc_layout > 0 && layout != desc_layout;
        static const bool shaft_wet_old = getenv("AK_SHAFT_WET_OLD") != nullptr;
        const bool made_shaft = lv == 1 && opt.run_stage >= 0 && !shaft_wet_old;
        const bool wet = !foreign && !made_shaft && (lv == 1 || lv == 3 || lv == 4 || lv == 5 || lv == 9 || lv == 17);
        for (int i = 0; i < 32 && wet; i++)
            if ((l0.cram[i] & 63) == 0x38 && water_top[i] < 1 << 20 && wide.locked)
                f.water_y = std::min(f.water_y, water_top[i] - wide.cam_y);
        bool sky_on_top = false;
        for (int i = 0; i < 32; i++) sky_on_top |= top_colour[i] && (l0.cram[i] & 63) == 0x30;
        sky_over_water = wet && sky_on_top;
        if (wet && (l0.cram[dom] & 63) == 0x38 && !(sky_on_top && f.water_y > 0 && f.water_y < 1 << 20)) f.water_y = 0;
        if (wide.locked && f.water_y > 0 && f.water_y < 1 << 20) {
            surface_y_ = f.water_y + wide.cam_y;
            surface_level_ = level_now;
        } else if (wide.locked && f.water_y == 0 && surface_level_ == level_now)
            f.water_y = std::min(0, surface_y_ - wide.cam_y);
        else if (!wide.locked || surface_level_ != level_now)
            surface_level_ = -1;
    }
    static const bool water_debug = getenv("AK_WATER_DEBUG") != nullptr;
    if (water_debug) {
        fprintf(stderr, "water %u: water_y %d cam %d,%d dom %02x tops:", f.number, f.water_y, wide.cam_x, wide.cam_y, l0.cram[dom] & 63);
        for (int i = 0; i < 32; i++)
            if (water_top[i] < 1 << 20) fprintf(stderr, " %d(%02x)=%d", i, l0.cram[i] & 63, water_top[i] - wide.cam_y);
        fprintf(stderr, "\n");
    }
    const ArtPack::Backdrop* water_fill = nullptr;
    if (art && f.water_y < 1 << 20 && wide.locked) {
        water_fill = art->backdrop(0x38, m.ram[sym::v_level & 0x1fff]);
        if (water_fill && water_fill->layers.empty()) water_fill = nullptr;
    }
    int water8_y = 1 << 20;
    if (water8_scan && water8_top < 1 << 20 && f.display_on && wide.locked && wide.map) water8_y = (water8_top & ~7) - wide.cam_y;
    static const bool water8_line_old = getenv("AK_WATER8_LINE_OLD") && atoi(getenv("AK_WATER8_LINE_OLD")) != 0;
    if (water8_line_old && water8_scan && f.display_on && wide.locked && wide.map) {
        water8_y = 1 << 20;
        for (int i = 0; i < 32; i++)
            if ((l0.cram[i] & 63) == 0x38 && water_top[i] < 1 << 20) water8_y = std::min(water8_y, (water_top[i] & ~7) - wide.cam_y);
    }
    const int water_line = water_fill ? f.water_y : water8_y;
    int water_tile = -1;
    int water_block[4] = {-1, -1, -1, -1};
    if (water_fill || water8_y < 1 << 20) {
        std::unordered_map<int, int> n;
        for (int y = std::max(0, water_line + 12); y < sms::kHeight; y += 8) {
            const sms::LineState& ls = rec.line[y];
            const uint16_t nt = (ls.reg[2] & 0x0e) << 10;
            int row = y + ls.vscroll;
            if (row >= 224) row -= 224;
            for (int c = 0; c < 32; c++) {
                const uint16_t e = vram[nt + row / 8 * 64 + c * 2] | (vram[nt + row / 8 * 64 + c * 2 + 1] << 8);
                if (e & 0x8000) continue;
                int lake = 0;
                for (int py = 0; py < 8; py++)
                    for (int px = 0; px < 8; px++)
                        lake += (l0.cram[tpv(e, px, py) | ((e & 0x800) ? 16 : 0)] & 63) == 0x38;
                if (lake >= 48) n[e & 0xfff]++;
            }
        }
        int best = 0;
        for (const auto& kv : n)
            if (kv.second > best) best = kv.second, water_tile = kv.first;
        if (wide.locked && wide.map) {
            auto is_water = [&](int e) {
                if (e < 0 || (e & 0x8000)) return false;
                int lake = 0;
                for (int py = 0; py < 8; py++)
                    for (int px = 0; px < 8; px++)
                        lake += (l0.cram[tpv(uint16_t(e), px, py) | ((e & 0x800) ? 16 : 0)] & 63) == 0x38;
                return lake >= 48;
            };
            const int r0 = (wide.cam_y + std::max(0, water_line + 16)) >> 3, c0 = wide.cam_x >> 3;
            for (int r = r0 & ~1; r + 1 < wide.map->rows && r < r0 + 24 && water_block[0] < 0; r += 2)
                for (int c = c0 & ~1; c + 1 < wide.map->cols && c < c0 + 32 && water_block[0] < 0; c += 2) {
                    const int e[4] = {wide.entry(c, r), wide.entry(c + 1, r), wide.entry(c, r + 1), wide.entry(c + 1, r + 1)};
                    if (is_water(e[0]) && is_water(e[1]) && is_water(e[2]) && is_water(e[3]))
                        for (int k = 0; k < 4; k++) water_block[k] = e[k];
                }
        }
    }
    {
        int total = 0;
        for (int i = 0; i < 32; i++) total += count[i];
        for (int i = 0; i < 32; i++) big_colour[i] = count[i] * 8 >= total;
    }
    const uint32_t backdrop = sms::Vdp::colour(l0.cram[16 + (l0.reg[7] & 15)]);
    f.backdrop = 0xff000000u | (title_hold ? 0u : f.display_on ? rgb_of(l0.cram[dom]) : dim(rgb_of(l0.cram[16 + (l0.reg[7] & 15)]), 0.55f));

    int dvs = 0;
    if (prev && prev->valid) dvs = wrap_signed(int(f.vscroll) - int(prev->vscroll), 224);
    if (std::abs(dvs) > 16) dvs = 0;
    f.dy = float(-dvs);

    f.map = wide.locked ? wide.map : nullptr;
    f.cam_x = wide.cam_x;
    f.cam_y = wide.cam_y;
    {
        static const bool cam_dbg = getenv("AK_CAM_DEBUG") != nullptr;
        if (cam_dbg) fprintf(stderr, "cam: %d %d locked %d\n", wide.cam_x, wide.cam_y, int(wide.locked));
    }
    f.cam_dx = f.cam_dy = 0;
    f.room_x0 = f.room_x1 = 0;
    f.bd_vertical = false;
    if (wide.locked) {
        const uint8_t flags = m.ram[sym::v_scrollFlags & 0x1fff];
        const bool one_wide = wide.map && wide.map->cols == 32 && wide.map->rows > 24;
        f.bd_vertical = (((flags & 0x80) && !(flags & 0x0c)) || one_wide) && (wide.cam_x & 255) == 0;
        if (wide.rooms) f.bd_vertical = true;
        if (f.bd_vertical) {
            f.room_x0 = wide.cam_x - ((wide.cam_x % 256) + 256) % 256;
            f.room_x1 = f.room_x0 + 256;
        }
        f.side_row = 1 << 20;
        if (f.bd_vertical && !wide.rooms && wide.map)
            for (int r = 0; r < wide.map->rows; r++)
                if (wide.entry(f.room_x0 / 8 - 1, r) >= 0 || wide.entry(f.room_x1 / 8, r) >= 0) {
                    f.side_row = r;
                    break;
                }
    }
    if (wide.locked && prev && prev->valid && prev->map == f.map) {
        f.cam_dx = float(f.cam_x - prev->cam_x);
        f.cam_dy = float(f.cam_y - prev->cam_y);
        if (std::abs(f.cam_dx) > 16 || std::abs(f.cam_dy) > 16) f.cam_dx = f.cam_dy = 0;
    }
    memcpy(f.vram, vram, sizeof f.vram);
    memcpy(f.cram, l0.cram, sizeof f.cram);
    f.far_rgb = far_rgb;
    f.megadrive = art != nullptr;
    f.scenery = art && f.display_on ? art->backdrop(l0.cram[dom], m.ram[sym::v_level & 0x1fff]) : nullptr;
    if (static const bool dom_debug = getenv("AK_DOM_DEBUG") != nullptr; dom_debug)
    {
        fprintf(stderr, "dom: frame %d level %d colour %02x scenery %d", int(rec.frame), m.ram[sym::v_level & 0x1fff], l0.cram[dom] & 63, f.scenery ? f.scenery->level : -1);
        for (int i = 0; i < 32; i++)
            if (count[i] * 20 > count[dom] || i == dom) fprintf(stderr, " %d:%02x=%d%s", i, l0.cram[i] & 63, count[i], art && art->backdrop(l0.cram[i], m.ram[sym::v_level & 0x1fff]) ? "*" : "");
        fprintf(stderr, "\n");
    }
    static const bool crashwater_old = getenv("AK_CRASHWATER_OLD") != nullptr;
    const bool lf2_crash = !crashwater_old && art && f.display_on && wide.locked && m.ram[sym::v_level & 0x1fff] == 5 &&
                           (l0.cram[dom] & 63) == 0x38;
    if (lf2_crash && f.scenery)
        if (const ArtPack::Backdrop* lk = art->shared_backdrop(0x38); lk && !lk->layers.empty()) f.scenery = lk;
    if (art && f.display_on && hall_33) {
        const ArtPack::Backdrop* b = art->backdrop(0x01, 33);
        if (b && b->level == 33) f.scenery = b;
    }
    if (art && f.display_on && !hall_33 && m.ram[sym::v_level & 0x1fff] == 17 && (l0.cram[dom] & 63) == 0x01) {
        int blue = 0, gold = 0;
        for (int i = 0; i < 32; i++) {
            if ((l0.cram[i] & 63) == 0x38) blue += count[i];
            if ((l0.cram[i] & 63) == 0x0B) gold += count[i];
        }
        if (std::max(blue, gold) * 8 >= count[dom]) {
            const int want = blue >= gold ? 34 : 35;
            const ArtPack::Backdrop* b = art->backdrop(0x01, want);
            if (b && b->level == want) f.scenery = b, f.no_sky_fade = true;
        }
    }
    static const bool cragg_map_old = getenv("AK_CRAGG_MAP_OLD") && atoi(getenv("AK_CRAGG_MAP_OLD")) != 0;
    int cragg_room = 0;
    if (m.ram[sym::v_level & 0x1fff] == 17 && !wide.locked && !hall_33 && (st_now == 10 || st_now == 8) && f.display_on &&
        (cragg_map_old || st_raw != 0x0a)) {
        int blue = 0, gold = 0, red = 0;
        for (int i = 0; i < 32; i++) {
            const int c = l0.cram[i] & 63;
            if (c == 0x38) blue += count[i];
            if (c == 0x0B) gold += count[i];
            if (c == 0x01) red += count[i];
        }
        if (red > 0 && std::max(blue, gold) * 8 >= red) cragg_room = blue >= gold ? 34 : 35;
    }
    static const bool gold_wall_old = getenv("AK_GOLD_WALL_OLD") != nullptr;
    const bool gold_wall = cragg_room == 35 && !gold_wall_old;
    constexpr int kGoldPassage = 48;
    auto gold_wing_src = [](int x) {
        const int u = ((x % 16) + 16) % 16;
        return x >= -kGoldPassage ? u : 240 + u;
    };
    auto door_open = [&](int r, int c) -> uint16_t {
        const size_t a = size_t(sym::rom__DATA_14420_) + size_t(r * 4 + c) * 2;
        return a + 1 < m.rom.size() ? uint16_t(m.rom[a] | m.rom[a + 1] << 8) : 0;
    };
    constexpr int kGoldDoorX = -kGoldPassage, kGoldDoorY = 112, kBlueDoorX = 208;
    bool gold_door = false;
    if (art && gold_wall) {
        gold_door = true;
        for (int t = 0x39; t <= 0x3d; t++) {
            int any = 0;
            for (int k = 0; k < 32; k++) any |= vram[t * 32 + k];
            gold_door = gold_door && any;
        }
    }
    auto gold_door_tile = [&](int c, int r) {
        return uint16_t((door_open(r, 3 - c) ^ 0x200) & ~0x1000);
    };
    for (Frame::Light& L : f.light) L = Frame::Light{};
    {
        static const float vig_share = [] {
            if (getenv("AK_ROOM_VIGNETTE_OLD")) return 0.0f;
            const char* v = getenv("AK_ROOM_VIGNETTE");
            return v && v[0] == '1' && !v[1] ? 0.35f : v && v[0] == '3' && !v[1] ? 0.8f : 0.55f;
        }();
        f.vignette = art && cragg_room ? vig_share : 0.0f;
    }
    {
        static const bool glow_old = getenv("AK_CRAGG_GLOW_OLD") != nullptr;
        bool crown = false;
        if (cragg_room == 35)
            for (int k = 0; k < 30; k++) {
                const uint16_t a = uint16_t(sym::v_entities + k * 0x20);
                if (m.ram[a & 0x1fff] == 0x52) {
                    crown = true;
                    crown_x_ = float(m.ram[(a + 12) & 0x1fff]) + 8, crown_y_ = float(m.ram[(a + 14) & 0x1fff]) + 9;
                }
            }
        crown_t_ = cragg_room != 35 ? 0 : crown ? std::min(32, crown_t_ + step_) : std::max(0, crown_t_ - step_);
        if (art && !glow_old && cragg_room == 34) {
            Frame::Light& L = f.light[0];
            L.x = 224, L.y = 160, L.rx = 64, L.ry = 64, L.step[0] = 1.0f, L.step[1] = 0.75f, L.step[2] = 0.0f, L.rings = 4;
        }
        if (art && !glow_old && cragg_room == 35 && crown_t_ >= 8) {
            Frame::Light& L = f.light[1];
            L.x = crown_x_, L.y = crown_y_, L.rx = 40, L.ry = 40, L.step[0] = 1.0f, L.step[1] = 0.75f, L.step[2] = 0.0f;
            L.rings = float(std::min(4, crown_t_ / 8)), L.tiles = 0.5f;
        }
    }
    if (art && real_shop && level_now == 8) {
        const ArtPack::Backdrop* fb = art->backdrop(0x04, 8);
        if (fb) f.scenery = fb;
    }
    if (f.scenery && (l0.cram[dom] & 63) == 0x2F && (m.ram[sym::v_gameState & 0x1fff] & 0x0f) > 1) f.scenery = nullptr;
    if (st_now == 4 && !wide.locked) f.scenery = nullptr;
    if (intro_map || tablet) f.scenery = nullptr;
    if (tablet && art && f.display_on) {
        const ArtPack::Backdrop* b = art->backdrop(0x30, 32);
        if (b && b->level == 32 && (l0.cram[dom] & 63) == 0x30) f.scenery = b;
    }
    f.above = f.below = nullptr;
    if (art && f.display_on && wide.locked && f.water_y < 1 << 20 && (level_now == 1 || level_now == 9 || level_now == 17)) {
        const ArtPack::Backdrop* sky = art->backdrop(0x30, level_now);
        const ArtPack::Backdrop* lake = art->backdrop(0x38, level_now);
        if (sky && lake && sky != lake && !sky->layers.empty() && !lake->layers.empty()) f.above = sky, f.below = lake;
    }
    f.by_colour = false;
    int split_a = -1, split_b = -1;
    const bool in_match = st_now == 9 || (st_now == 7 && m.ram[sym::v_hasBattleStarted & 0x1fff] &&
                                          !m.ram[sym::v_hasBattleEnded & 0x1fff]);
    if (art && f.display_on && wide.locked && !f.below) {
        const ArtPack::Backdrop* got[2] = {nullptr, nullptr};
        int crams[2] = {-1, -1}, n = 0;
        for (int i = 0; i < 16 && n < 2; i++) {
            const int c = l0.cram[i] & 63;
            const ArtPack::Backdrop* b = art->backdrop(uint8_t(c), level_now);
            const bool jk_sky = in_match && c == 0x30 && !art->fill(uint8_t(c), level_now);
            const bool jc_two = level_now == 16 && (c == 0x20 || c == 0x38);
            if (!b || b->fill || (b->level != level_now && !jk_sky && !jc_two) || b->layers.empty() || b == got[0] || c == crams[0]) continue;
            got[n] = b, crams[n] = c, n++;
        }
        if (n == 2) {
            const int lo = crams[0] < crams[1] ? 0 : 1;
            f.above = got[lo], f.below = got[1 - lo];
            split_a = crams[lo], split_b = crams[1 - lo];
            f.by_colour = true;
            if (!crashwater_old && level_now == 5 && (l0.cram[dom] & 63) == 0x38)
                for (const ArtPack::Backdrop** g : {&f.above, &f.below})
                    if (*g && (*g)->cram == 0x38)
                        if (const ArtPack::Backdrop* lk = art->shared_backdrop(0x38); lk && !lk->layers.empty()) *g = lk;
        }
    }
    bool split8 = false;
    if (sky8 && f.display_on && wide.locked && !in_match) {
        int crams[2] = {-1, -1}, n = 0;
        for (int i = 0; i < 16 && n < 2; i++) {
            const int c = l0.cram[i] & 63;
            bool own = false;
            const bool two = (sky_colour(uint8_t(c), level_now, &own) && own) || (level_now == 16 && (c == 0x20 || c == 0x38));
            if (!two || c == crams[0]) continue;
            crams[n++] = c;
        }
        if (n == 2) split_a = std::min(crams[0], crams[1]), split_b = std::max(crams[0], crams[1]), split8 = true;
    }
    if (art && f.display_on && in_match && f.scenery && (l0.cram[dom] & 63) != 0x30 && !art->fill(0x30, level_now)) {
        bool has_sky = false;
        for (int i = 0; i < 16; i++) has_sky |= (l0.cram[i] & 63) == 0x30;
        const ArtPack::Backdrop* sky = art->backdrop(0x30, level_now);
        if (has_sky && sky && sky != f.scenery && !sky->layers.empty()) {
            const int c0 = l0.cram[dom] & 63;
            const bool lo_dom = c0 < 0x30;
            f.above = lo_dom ? f.scenery : sky;
            f.below = lo_dom ? sky : f.scenery;
            split_a = lo_dom ? c0 : 0x30;
            split_b = lo_dom ? 0x30 : c0;
            f.by_colour = true;
        }
    }
    const bool both = f.below != nullptr && !f.by_colour;
    {
        const int hs_now = rec.line[sms::kHeight / 2].reg[8];
        const int lv_b = m.ram[sym::v_level & 0x1fff];
        if (lv_b != bias_level_ || !wide.locked) cam_bias_x_ = 0, bias_level_ = lv_b, last_hs_ = -1;
        const void* map_now = wide.map.get();
        if (wide.locked && last_hs_ >= 0 && hs_now == last_hs_ && std::abs(wide.cam_x - last_cam_x_) >= 8 &&
            map_now != last_map_)
            cam_bias_x_ += wide.cam_x - last_cam_x_;
        if (wide.locked) last_cam_x_ = wide.cam_x, last_hs_ = hs_now, last_map_ = map_now;
    }
    f.bd_x = wide.locked ? float(wide.cam_x - cam_bias_x_) : 0;
    static const bool pan_clear_old = getenv("AK_PAN_CLEAR_OLD") && atoi(getenv("AK_PAN_CLEAR_OLD")) != 0;
    if (!pan_clear_old) f.bd_pan = 0;
    static const double pan_from = getenv("AK_PAN_FROM") ? atof(getenv("AK_PAN_FROM")) : 0.0;
    if (art && (m.ram[sym::v_gameState & 0x1fff] & 0x0f) <= 1 && (l0.cram[dom] & 63) == 0x2F)
        f.bd_pan = double(rec.frame) + pan_from, f.bd_x = pan_from != 0 ? float(f.bd_pan) : float(rec.frame) * 1.0f;
    if (static const char* pan = getenv("AK_BACKDROP_PAN"); pan) f.bd_x = float(rec.frame) * float(atof(pan)), f.bd_pan = 0;
    const bool on_title = (m.ram[sym::v_gameState & 0x1fff] & 0x0f) <= 1 && f.display_on;
    {
        const bool shut = !(opt.front_menu >= 0 && opt.front_menu < kModeCount);
        const int want = shut ? 0 : opt.front_menu;
        if (!on_title) {
            tmode_ = 0, tturn_ = -1, tshut_ = true, tframe_ = ~0u;
        } else {
            if (rec.frame != tframe_) {
                if (tturn_ >= 0 && (tturn_ += step_) >= (art ? kTurnReel : kTurnBlinds)) tturn_ = -1;
                tframe_ = rec.frame;
            }
            if (want != tmode_) {
                tdir_ = want == (tmode_ + 1) % kModeCount ? 1 : -1;
                tfrom_ = tmode_, tfrom_shut_ = tshut_;
                tmode_ = want, tturn_ = 0;
            }
            tshut_ = shut;
        }
    }
    if (art && on_title && (l0.cram[dom] & 63) == 0x2F) {
        if (tsky_pack_ != art) {
            tsky_pack_ = art;
            for (int i = 0; i < kModeCount; i++) tsky_[i] = ArtPack::Backdrop{}, tsky_ok_[i] = false;
            static const struct {
                int mode;
                uint8_t cram;
                int level;
            } kSky[] = {{1, 0x30, 5}, {2, 0x30, 10}, {3, 0x01, 0}};
            for (const auto& k : kSky) {
                const ArtPack::Backdrop* b = art->backdrop(k.cram, k.level);
                if (!b || b->level != k.level) continue;
                tsky_[k.mode] = *b;
                tsky_[k.mode].tint_amount = 0, tsky_[k.mode].field = 1;
                for (ArtPack::Layer& l : tsky_[k.mode].layers) l.top += kHorizonShift[k.mode];
                tsky_ok_[k.mode] = true;
            }
            for (ArtPack::Layer& l : tsky_[3].layers)
                if (l.fx > 0.35f) l.fy *= 0.35f / l.fx, l.fx = 0.35f;
            if (tsky_ok_[3]) {
                ArtPack::Layer g;
                g.w = 64, g.h = 4 + 64, g.top = kHorizon - 4, g.flags = 4;
                g.px.assign(size_t(g.w) * size_t(g.h), 0xff000000u | kOptionsGround);
                for (int y = 0; y < 4; y++)
                    for (int x = 0; x < g.w; x++)
                        if ((x + y) & 1) g.px[size_t(y) * size_t(g.w) + size_t(x)] = 0;
                g.row_kind.assign(size_t(g.h), 2);
                for (int y = 0; y < 4; y++) g.row_kind[size_t(y)] = 1;
                tsky_[3].layers.push_back(g);
            }
            static const int kDac[8] = {0, 52, 87, 116, 144, 172, 206, 255};
            auto md = [](int v) {
                int best = 0;
                for (int i = 1; i < 8; i++)
                    if (std::abs(kDac[i] - v) < std::abs(kDac[best] - v)) best = i;
                return kDac[best];
            };
            for (ArtPack::Layer& l : tsky_[2].layers) {
                if (!(l.flags & 8)) continue;
                for (uint32_t& c : l.px) {
                    if ((c >> 24) < 0x80) continue;
                    const int r = int((c >> 16) & 255), g = int((c >> 8) & 255), bl = int(c & 255);
                    if (r + g + bl > 3 * 120) continue;
                    c = (c & 0xff000000u) | uint32_t(md(std::min(255, r + 119))) << 16 | uint32_t(md(std::min(255, g + 57))) << 8 |
                        uint32_t(md(std::min(255, bl + 85)));
                }
                int top = -1;
                for (int y = 0; y < l.h && top < 0; y++) {
                    int n = 0;
                    for (int x = 0; x < l.w; x++) n += (l.px[size_t(y) * l.w + x] >> 24) >= 0x80;
                    if (n * 10 >= l.w * 9) top = y;
                }
                for (int k = 0; top >= 0 && k < 3 && top + k < l.h; k++)
                    for (int x = 0; x < l.w; x++)
                        if (kBayer4[(top + k) & 3][x & 3] >= (k + 1) * 4) l.px[size_t(top + k) * l.w + x] &= 0x00ffffffu;
            }
            {
                ArtPack::Layer night;
                night.w = 256, night.h = 224, night.top = -16, night.flags = 1;
                night.px.assign(size_t(night.w) * size_t(night.h), 0);
                static const uint32_t kBand[3] = {0x000057u, 0x000074u, 0x343474u};
                static const int kEdge[2] = {88, 160};
                for (int y = 0; y < night.h; y++)
                    for (int x = 0; x < night.w; x++) {
                        int band = y >= kEdge[1] + 4 ? 2 : y >= kEdge[0] + 4 ? 1 : 0;
                        for (int k = 0; k < 2; k++)
                            if (y >= kEdge[k] && y < kEdge[k] + 4) band = ((x + y) & 1) ? k + 1 : k;
                        night.px[size_t(y) * size_t(night.w) + size_t(x)] = 0xff000000u | kBand[band];
                    }
                uint32_t s = 0x9e3779b9u;
                auto rnd = [&]() { s ^= s << 13, s ^= s >> 17, s ^= s << 5; return s; };
                for (int i = 0; i < 260; i++) {
                    const int x = int(rnd() % uint32_t(night.w)), y = int(rnd() % uint32_t(night.h));
                    const uint32_t b = rnd() % 100;
                    if (x >= 84 && x < 236 && y >= 16 + 148 && y < 16 + 188) continue;
                    if (y >= kEdge[1]) continue;
                    const uint32_t c = b < 25 ? 0xffffffu : b < 60 ? 0xceceffu : 0x7474acu;
                    night.px[size_t(y) * size_t(night.w) + size_t(x)] = 0xff000000u | c;
                    if (b < 4)
                        for (const auto& d : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
                            if (x + d.first >= 0 && x + d.first < night.w && y + d.second >= 0 && y + d.second < night.h)
                                night.px[size_t(y + d.second) * size_t(night.w) + size_t(x + d.first)] = 0xff7474acu;
                }
                night.row_kind.assign(size_t(night.h), 2);
                tsky_[4].cram = 0x2F, tsky_[4].layers.push_back(night);
                for (int row = 0; row < 2; row++) {
                    ArtPack::Layer cl;
                    cl.w = 512, cl.h = 40, cl.top = row == 0 ? -8 : 10, cl.flags = 0;
                    cl.fx = row == 0 ? 0.10f : 0.15f;
                    cl.px.assign(size_t(cl.w) * size_t(cl.h), 0);
                    std::vector<uint8_t> in(size_t(cl.w) * size_t(cl.h), 0);
                    uint32_t cs = row == 0 ? 0x1234567u : 0x7654321u;
                    auto crnd = [&]() { cs ^= cs << 13, cs ^= cs >> 17, cs ^= cs << 5; return cs; };
                    const int n = row == 0 ? 4 : 3;
                    for (int k = 0; k < n; k++) {
                        const int cx = k * cl.w / n + int(crnd() % 40u), foot = 26 + int(crnd() % 8u);
                        const int puffs = 3 + int(crnd() % 3u), span = 40 + int(crnd() % 32u);
                        for (int q = 0; q < puffs; q++) {
                            const int px0 = cx + q * span / std::max(1, puffs - 1) - span / 2;
                            const int rad = 7 + int(crnd() % 6u) + (q > 0 && q < puffs - 1 ? 3 : 0);
                            for (int yy = foot - 2 * rad; yy <= foot; yy++)
                                for (int xx = px0 - rad; xx <= px0 + rad; xx++) {
                                    const int dx = xx - px0, dy = yy - (foot - rad);
                                    if (dx * dx + dy * dy > rad * rad || yy < 0 || yy >= cl.h) continue;
                                    in[size_t(yy) * size_t(cl.w) + size_t(((xx % cl.w) + cl.w) % cl.w)] = 1;
                                }
                        }
                    }
                    auto inside = [&](int x, int y) { return y >= 0 && y < cl.h && in[size_t(y) * size_t(cl.w) + size_t(((x % cl.w) + cl.w) % cl.w)]; };
                    for (int y = 0; y < cl.h; y++)
                        for (int x = 0; x < cl.w; x++) {
                            if (!inside(x, y)) continue;
                            const uint32_t c = !inside(x, y - 1) ? 0x7474acu : !inside(x, y + 1) || !inside(x, y + 2) ? 0x000057u : 0x343474u;
                            cl.px[size_t(y) * size_t(cl.w) + size_t(x)] = 0xff000000u | c;
                        }
                    cl.row_kind.assign(size_t(cl.h), 0);
                    for (int y = 0; y < cl.h; y++) {
                        int shown = 0;
                        for (int x = 0; x < cl.w; x++) shown += (cl.px[size_t(y) * size_t(cl.w) + size_t(x)] >> 24) >= 0x80;
                        cl.row_kind[size_t(y)] = uint8_t(shown == 0 ? 0 : shown == cl.w ? 2 : 1);
                    }
                    tsky_[4].layers.push_back(cl);
                }
                tsky_ok_[4] = true;
            }
        }
        const ArtPack::Backdrop* own = f.scenery;
        if (!tsky_ok_[0] && own && !own->layers.empty()) {
            tsky_[0] = *own;
            for (ArtPack::Layer& l : tsky_[0].layers) l.top += kHorizonShift[0];
            tsky_ok_[0] = true;
        }
        static const bool title_water_old = getenv("AK_TITLE_WATER_OLD") != nullptr;
        if (!title_water_old)
            for (int i = 0; i < kModeCount; i++)
                for (ArtPack::Layer& l : tsky_[i].layers) l.flags &= ~512;
        auto sky =[&](int mode) { return mode >= 0 && mode < kModeCount && tsky_ok_[mode] ? &tsky_[mode] : own; };
        const ArtPack::Backdrop* to = sky(tmode_);
        if (tturn_ >= 0 && tturn_ < kTurnSky && sky(tfrom_) && to && sky(tfrom_) != to) {
            f.scenery = f.above = sky(tfrom_), f.below = to, f.by_colour = true;
        } else {
            f.scenery = to;
        }
    }
    if (wide.locked && wide.map.get() != bd_map_) {
        const bool same = bd_map_ && bd_level_ == level_now && prev && prev->valid;
        bd_ref_y_ = same ? int(std::lround(prev->bd_up)) + wide.cam_y : wide.cam_y;
        bd_map_ = wide.map.get();
        bd_level_ = level_now;
    }
    f.bd_up = wide.locked ? float(bd_ref_y_ - wide.cam_y) : 0;
    f.wide_left = 0;
    f.wide_right = sms::kWidth;
    if (wide.locked) {
        f.wide_left = std::max(-kMargin, -wide.cam_x);
        f.wide_right = std::min(sms::kWidth + kMargin, wide.map->cols * 8 - wide.cam_x);
    }

    {
        bool strike = false;
        for (int k = 1; k < 32; k++)
            if ((m.ram[(sym::v_entities + k * 32) & 0x1fff] & 0x7f) == 0x41) strike = true;
        const int n = int(f.number);
        auto pick = [](uint32_t h) {
            h = (h ^ 0x9e3779b9u) * 0x85ebca6bu;
            h ^= h >> 13;
            return h * 0xc2b2ae35u;
        };
        bool start = false;
        uint32_t h = 0;
        if (strike && !bolt_was_) start = true, h = pick(uint32_t(n));
        else if (m.ram[sym::v_level & 0x1fff] == 10 && n - flash_at_ > 150) {
            h = pick(uint32_t(n / 330) + 77u);
            if (uint32_t(n % 330) == h % 300u) start = true, h >>= 7;
        }
        bolt_was_ = strike;
        int li = -1;
        if (f.scenery)
            for (int i = 0; i < int(f.scenery->layers.size()) && i < 8; i++) {
                const ArtPack::Layer& L = f.scenery->layers[i];
                if (L.dx != 0 && !(L.flags & 8) && (li < 0 || L.fx < f.scenery->layers[li].fx)) li = i;
            }
        if (start && art && li >= 0) {
            const ArtPack::Layer& L = f.scenery->layers[li];
            const int span = f.wide_right - f.wide_left;
            const int sx0 = f.wide_left + int(h % uint32_t(std::max(1, span)));
            auto lx_of = [&](int sx) {
                const float x = std::floor(float(sx) + f.bd_x * L.fx - float(n) * L.dx);
                return ((int(x) % L.w) + L.w) % L.w;
            };
            auto bottom = [&](int lx) {
                for (int y = L.h - 1; y >= 0; y--)
                    if ((L.px[size_t(y) * L.w + lx] >> 24) >= 128) return y;
                return -1;
            };
            int best_x = -1, best_y = -1;
            for (int d = 0; d < span && best_x < 0; d++)
                for (int sgn = -1; sgn <= 1 && best_x < 0; sgn += 2) {
                    const int sx = sx0 + sgn * d;
                    if (sx < f.wide_left + 8 || sx > f.wide_right - 8) continue;
                    if (bottom(lx_of(sx)) >= 0) best_x = sx;
                }
            if (best_x >= 0) {
                for (int sx = best_x - 12; sx <= best_x + 12; sx++) {
                    const int y = bottom(lx_of(sx));
                    if (y > best_y) best_y = y, bolt_x_ = float(lx_of(sx));
                }
                flash_at_ = n;
                bolt_y_ = float(best_y + 1);
                bolt_layer_ = li;
                bolt_len_ = std::clamp(150.0f - float(L.top) - bolt_y_ + f.bd_up * L.fy, 24.0f, 110.0f);
            }
        }
        const int t = n - flash_at_;
        f.bolt_layer = art && t >= 0 && t < 12 && t != 7 && t != 8 ? bolt_layer_ : -1;
        if (f.bolt_layer >= 0 && f.below && f.above != f.scenery)
            f.bolt_layer = f.scenery == f.below ? f.bolt_layer + int(f.above->layers.size()) : -1;
        f.bolt[0] = bolt_x_ - 1.0f;
        f.bolt[1] = bolt_y_;
        f.bolt[2] = std::min(bolt_len_, 20.0f * float(t + 1));
    }

    const bool rooms = wide.locked && wide.rooms && wide.map;
    const bool vertical = wide.locked && f.bd_vertical && f.room_x1 > f.room_x0 && !rooms;
    auto hash3 = [](int a, int b, int c) {
        uint32_t h = uint32_t(a) * 0x9e3779b1u ^ uint32_t(b) * 0x85ebca77u ^ uint32_t(c) * 0xc2b2ae3du;
        h ^= h >> 15;
        h *= 0x2c1b3c6du;
        h ^= h >> 12;
        return h;
    };
    uint8_t rock_state[1024] = {};
    uint8_t veil_state[1024] = {}, veil_col[1024] = {};
    uint8_t jk_state[1024] = {};
    uint8_t kelp_state[1024] = {};
    auto kelp_tile = [&](int e) -> bool {
        if (e & 0x8000) return false;
        const int k = (e & 0x1ff) * 2 + ((e & 0x800) ? 1 : 0);
        if (!kelp_state[k]) {
            int water = 0, green = 0, other = 0;
            kelp_water_[k] = 8;
            for (int py = 0; py < 8; py++)
                for (int px = 0; px < 8; px++) {
                    const uint8_t c = l0.cram[tpw(uint16_t(e & 0x1ff), px, py) | ((e & 0x800) ? 16 : 0)] & 63;
                    if (c == 0x38) {
                        water++;
                        if (kelp_water_[k] == 8) kelp_water_[k] = uint8_t(px), kelp_water_y_[k] = uint8_t(py);
                    } else if (c == 0x08 || c == 0x0c) green++;
                    else other++;
                }
            kelp_state[k] = (water >= 8 && green >= 6 && other == 0) ? 1 : 2;
        }
        return kelp_state[k] == 1;
    };
    auto rock_tile = [&](int e) {
        const int k = (e & 0x1ff) * 2 + ((e & 0x800) ? 1 : 0);
        if (!rock_state[k]) {
            bool ok = true;
            for (int py = 0; py < 8 && ok; py++)
                for (int px = 0; px < 8 && ok; px++) {
                    const int ci = tpw(uint16_t(e & 0x1ff), px, py) | ((e & 0x800) ? 16 : 0);
                    const uint8_t c = l0.cram[ci];
                    const int r = c & 3, g = (c >> 2) & 3, b = (c >> 4) & 3;
                    if (ci == dom || (c & 63) == (l0.cram[dom] & 63) || (g >= 2 && g > r && g > b)) ok = false;
                }
            rock_state[k] = ok ? 1 : 2;
        }
        return rock_state[k] == 1;
    };
    uint8_t sky_state[1024] = {};
    auto sky_known = [&](uint8_t c) -> bool { return art ? art->backdrop(c, level_now) != nullptr : sky8 && sky_colour(c, level_now); };
    auto sky_tile = [&](int e) {
        const int k = (e & 0x1ff) * 2 + ((e & 0x800) ? 1 : 0);
        if (!sky_state[k]) {
            bool sky = true;
            for (int py = 0; py < 8 && sky; py++)
                for (int px = 0; px < 8 && sky; px++)
                    if ((tpw(uint16_t(e & 0x1ff), px, py) | ((e & 0x800) ? 16 : 0)) != dom) sky = false;
            sky_state[k] = sky ? 1 : 2;
        }
        return sky_state[k] == 1;
    };
    uint8_t has_sky_state[1024] = {};
    auto has_sky = [&](int e) {
        uint8_t& st = has_sky_state[(e & 0x1ff) * 2 + ((e & 0x800) ? 1 : 0)];
        if (st) return st == 1;
        st = 2;
        for (int py = 0; py < 8; py++)
            for (int px = 0; px < 8; px++)
                if ((l0.cram[tpw(uint16_t(e & 0x1ff), px, py) | ((e & 0x800) ? 16 : 0)] & 63) ==
                    (l0.cram[dom] & 63))
                    return (st = 1) == 1;
        return false;
    };
    auto rock_block = [&](int bx, int by) {
        for (int ty = 0; ty < 2; ty++)
            for (int tx = 0; tx < 2; tx++) {
                const int e = wide.entry((bx >> 3) + tx, (by >> 3) + ty);
                if (e < 0 || !(e & 0x8000) || !rock_tile(e)) return false;
            }
        return true;
    };
    auto reach_of = [&](int r8, bool left) {
        const int k = r8 >= 0 ? r8 / 2 : (r8 - 1) / 2;
        const int a = int(hash3(k, left, 7) % 5), b = int(hash3(k + 1, left, 7) % 5);
        const int t = r8 - k * 2;
        return 1 + (t ? (a + b + 1) / 2 : a) + int(hash3(r8, left, 11) % 2);
    };
    bool wall_edge = false;
    std::vector<int> wall_blocks;
    if (vertical || rooms) {
        std::unordered_map<uint64_t, std::pair<int, int>> count;
        static const bool shaft_rock_old = getenv("AK_SHAFT_ROCK_OLD") != nullptr;
        auto edge_block = [&](int bx, int by, bool some) {
            int back = 0;
            for (int ty = 0; ty < 2; ty++)
                for (int tx = 0; tx < 2; tx++) {
                    const int e = wide.entry((bx >> 3) + tx, (by >> 3) + ty);
                    if (e < 0 || !(e & 0x8000) || (!some && has_sky(e))) return false;
                    for (int py = 0; some && py < 8; py++)
                        for (int px = 0; px < 8; px++)
                            back += (l0.cram[tpw(uint16_t(e & 0x1ff), px, py) | ((e & 0x800) ? 16 : 0)] & 63) == (l0.cram[dom] & 63);
                }
            return back <= 85;
        };
        for (int some = 0; some < (shaft_rock_old || opt.run_stage < 0 ? 1 : 2) && vertical && !rooms && count.empty(); some++)
            for (int r = 0; r + 1 < wide.map->rows; r += 2)
                for (int c : {f.room_x0 / 8, f.room_x1 / 8 - 2}) {
                    if (c < 0 || !edge_block(c * 8, r * 8, some != 0)) continue;
                    uint64_t k = 0;
                    for (int q = 0; q < 4; q++) k = k << 16 | uint64_t(wide.entry(c + (q & 1), r + q / 2) & 0xffff);
                    auto& v = count[k];
                    if (!v.first) v.second = c << 16 | r;
                    v.first++;
                }
        for (int r = 0; r + 1 < wide.map->rows && count.empty(); r += 2)
            for (int c = 0; c + 1 < wide.map->cols; c += 2) {
                if (!rock_block(c * 8, r * 8)) continue;
                uint64_t k = 0;
                for (int q = 0; q < 4; q++) k = k << 16 | uint64_t(wide.entry(c + (q & 1), r + q / 2) & 0xffff);
                auto& v = count[k];
                if (!v.first) v.second = c << 16 | r;
                v.first++;
            }
        auto colours = [&](int ex) {
            uint32_t mask = 0;
            const int c = ex >> 16, r = ex & 0xffff;
            for (int q = 0; q < 4; q++) {
                const int e = wide.entry(c + (q & 1), r + q / 2);
                for (int py = 0; py < 8; py++)
                    for (int px = 0; px < 8; px++)
                        mask |= 1u << (tpw(uint16_t(e & 0x1ff), px, py) | ((e & 0x800) ? 16 : 0));
            }
            return mask;
        };
        int top = 0, top_ex = 0;
        for (const auto& kv : count)
            if (kv.second.first > top || (kv.second.first == top && kv.second.second < top_ex))
                top = kv.second.first, top_ex = kv.second.second;
        const uint32_t wall_mask = top ? colours(top_ex) : 0;
        std::vector<std::pair<int, int>> keep;
        for (const auto& kv : count)
            if (kv.second.first * 10 >= top && kv.second.first >= 3 && !(colours(kv.second.second) & ~wall_mask))
                keep.push_back(kv.second);
        std::sort(keep.begin(), keep.end(), [](const std::pair<int, int>& a, const std::pair<int, int>& b) {
            return a.first != b.first ? a.first > b.first : a.second < b.second;
        });
        for (const auto& kv : keep) wall_blocks.push_back(kv.second);
    }
    std::unordered_map<int, bool> outside_state;
    auto outside = [&](int edge_col, int room_row) {
        auto it = outside_state.find(edge_col * 64 + room_row);
        if (it != outside_state.end()) return it->second;
        bool sky = false;
        for (int r = room_row * 24; r < room_row * 24 + 24 && !sky; r++) {
            const int e = wide.entry(edge_col, r);
            sky = e >= 0 && sky_tile(e);
            if (!sky && e >= 0 && (art || sky8)) {
                bool plain = true;
                const int c0 = tpw(uint16_t(e & 0x1ff), 0, 0);
                for (int q = 0; q < 64 && plain; q++) plain = tpw(uint16_t(e & 0x1ff), q & 7, q >> 3) == c0;
                const uint8_t c = l0.cram[c0 | ((e & 0x800) ? 16 : 0)];
                sky = plain && (c & 63) == 0x30 && sky_known(c);
            }
        }
        outside_state[edge_col * 64 + room_row] = sky;
        return sky;
    };
    int room_x0 = f.room_x0, room_x1 = f.room_x1;
    uint8_t plain_state[1024] = {};
    int8_t jc_wet_[1024] = {};
    int8_t jc_all_wet_[1024] = {};
    int8_t jc_open_[1024] = {};
    const ArtPack::Layer* jc_stair_of = nullptr;
    std::vector<uint32_t> jc_stair;
    std::unordered_map<int64_t, int> jc_col_;
    int8_t jc_blank_[1024] = {};
    std::unordered_map<int64_t, bool> jc_gap_;
    static const bool jc_gap_old = getenv("AK_JC_GAP_OLD") != nullptr;
    const bool jc_gap_on = [&] {
        if (jc_gap_old || !art || level_now != 16 || !wide.locked || !wide.map || getenv("AK_JC_WATER_OLD")) return false;
        const ArtPack::Backdrop* lk = art->backdrop(0x38, level_now);
        return lk && !lk->layers.empty() && lk->layers[0].h > 0;
    }();
    static const bool jc_depth_old = getenv("AK_JC_DEPTH_OLD") != nullptr;
    const bool jc_depth_on = !jc_depth_old && art && level_now == 16 && wide.locked && wide.map && wide.map->cols > 0;
    if (jc_depth_on) {
        if (++jc_stamp_ == 0) {
            for (JcCell& q : jc_cells_) q = JcCell{};
            jc_stamp_ = 1;
        }
        const size_t n = size_t(wide.map->cols) * size_t(wide.map->rows);
        if (jc_cells_.size() < n) jc_cells_.resize(n);
    }
    static const bool castle_perf_old = getenv("AK_CASTLE_PERF_OLD") && atoi(getenv("AK_CASTLE_PERF_OLD")) != 0;
    const ArtPack::Backdrop* const jc_lake = art && level_now == 16 && !getenv("AK_JC_WATER_OLD") ? art->backdrop(0x38, level_now) : nullptr;
    const bool jc_lake_ok = jc_lake && !jc_lake->layers.empty() && jc_lake->layers[0].h > 0;
    const bool jc_keep = !castle_perf_old && jc_depth_on && jc_lake_ok;
    auto jc_cell = [&](int cx, int cy) -> JcCell* {
        if (!jc_depth_on || cx < 0 || cy < 0 || cx >= wide.map->cols || cy >= wide.map->rows) return nullptr;
        return &jc_cells_[size_t(cy) * size_t(wide.map->cols) + size_t(cx)];
    };
    auto jc_tile_wet = [&](int ee) {
        if (ee < 0) return false;
        int8_t& k = jc_wet_[(ee & 0x1ff) * 2 + ((ee & 0x800) ? 1 : 0)];
        if (!k) {
            k = 2;
            for (int q = 0; q < 64 && k == 2; q++)
                if ((l0.cram[tpw(ee, q & 7, q >> 3) | ((ee & 0x800) ? 16 : 0)] & 63) == 0x38) k = 1;
        }
        return k == 1;
    };
    auto jc_tile_all_wet = [&](int ee) {
        if (ee < 0) return false;
        int8_t& k = jc_all_wet_[(ee & 0x1ff) * 2 + ((ee & 0x800) ? 1 : 0)];
        if (!k) {
            k = 1;
            for (int q = 0; q < 64 && k == 1; q++) {
                const int cc = l0.cram[tpw(ee, q & 7, q >> 3) | ((ee & 0x800) ? 16 : 0)] & 63;
                if (cc != 0x38 && cc != 0x3b && cc != 0x3c && cc != 0x3d && cc != 0x3f) k = 2;
            }
        }
        return k == 1;
    };
    auto jc_tile_open = [&](int ee) {
        if (ee < 0) return false;
        int8_t& k = jc_open_[(ee & 0x1ff) * 2 + ((ee & 0x800) ? 1 : 0)];
        if (!k) {
            k = 2;
            for (int q = 0; q < 64 && k == 2; q++)
                if (const int cc = l0.cram[tpw(ee, q & 7, q >> 3) | ((ee & 0x800) ? 16 : 0)] & 63; cc == (l0.cram[dom] & 63) || cc == 0x3c) k = 1;
        }
        return k == 1;
    };
    auto jc_tile_blank = [&](int ee) {
        if (ee < 0 || (ee & 0x8000)) return false;
        int8_t& k = jc_blank_[(ee & 0x1ff) * 2 + ((ee & 0x800) ? 1 : 0)];
        if (!k) {
            k = 1;
            for (int q = 0; q < 64 && k == 1; q++)
                if ((l0.cram[tpw(ee, q & 7, q >> 3) | ((ee & 0x800) ? 16 : 0)] & 63) != (l0.cram[dom] & 63)) k = 2;
        }
        return k == 1;
    };
    auto jc_gap_find_flat = [&](int cx, int cy) -> bool {
        if (!jc_tile_blank(wide.entry(cx, cy))) return false;
        int comp[64][2];
        int nc = 1;
        comp[0][0] = cx, comp[0][1] = cy;
        if (++jc_flood_ == 0) {
            for (JcCell& q : jc_cells_) q.flood = 0;
            jc_flood_ = 1;
        }
        if (JcCell* q = jc_cell(cx, cy)) q->flood = jc_flood_;
        auto found = [&](int x, int y) {
            if (const JcCell* q = jc_cell(x, y)) return q->flood == jc_flood_;
            for (int i = 0; i < nc; i++)
                if (comp[i][0] == x && comp[i][1] == y) return true;
            return false;
        };
        bool ok = true, wet_side = false;
        for (int i = 0; i < nc && ok; i++) {
            static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
            for (int k = 0; k < 4 && ok; k++) {
                const int nx = comp[i][0] + dx[k], ny = comp[i][1] + dy[k];
                if (found(nx, ny)) continue;
                const int ne = wide.entry(nx, ny);
                if (jc_tile_blank(ne)) {
                    if (nc >= 64) ok = false;
                    else {
                        comp[nc][0] = nx, comp[nc][1] = ny, nc++;
                        if (JcCell* q = jc_cell(nx, ny)) q->flood = jc_flood_;
                    }
                } else if (ne >= 0 && (ne & 0x8000)) {
                } else if (jc_tile_wet(ne) && jc_tile_all_wet(ne)) wet_side = true;
                else ok = false;
            }
        }
        const bool r = ok && wet_side;
        for (int i = 0; i < nc; i++) {
            if (JcCell* q = jc_cell(comp[i][0], comp[i][1])) q->gap_stamp = jc_stamp_, q->gap = r;
            else jc_gap_[(int64_t(comp[i][0]) << 32) ^ uint32_t(comp[i][1])] = r;
        }
        return r;
    };
    auto jc_gap_find = [&](int cx, int cy) -> bool {
        if (!castle_perf_old) {
            if (jc_cell(cx, cy) == nullptr)
                if (auto it = jc_gap_.find((int64_t(cx) << 32) ^ uint32_t(cy)); it != jc_gap_.end()) return it->second;
            return jc_gap_find_flat(cx, cy);
        }
        const int64_t key0 = (int64_t(cx) << 32) ^ uint32_t(cy);
        if (auto it = jc_gap_.find(key0); it != jc_gap_.end()) return it->second;
        if (!jc_tile_blank(wide.entry(cx, cy))) return jc_gap_[key0] = false;
        std::vector<std::pair<int, int>> comp{{cx, cy}};
        std::unordered_map<int64_t, bool> in{{key0, true}};
        bool ok = true, wet_side = false;
        for (size_t i = 0; i < comp.size() && ok; i++) {
            static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
            for (int k = 0; k < 4 && ok; k++) {
                const int nx = comp[i].first + dx[k], ny = comp[i].second + dy[k];
                const int64_t nk = (int64_t(nx) << 32) ^ uint32_t(ny);
                if (in.count(nk)) continue;
                const int ne = wide.entry(nx, ny);
                if (jc_tile_blank(ne)) {
                    if (comp.size() >= 64) ok = false;
                    else comp.push_back({nx, ny}), in[nk] = true;
                } else if (ne >= 0 && (ne & 0x8000)) {
                } else if (jc_tile_wet(ne) && jc_tile_all_wet(ne)) wet_side = true;
                else ok = false;
            }
        }
        const bool r = ok && wet_side;
        for (auto& q : comp) jc_gap_[(int64_t(q.first) << 32) ^ uint32_t(q.second)] = r;
        return r;
    };
    auto jc_gap = [&](int cx, int cy) -> bool {
        if (!jc_gap_on) return false;
        JcCell* gc = jc_cell(cx, cy);
        if (gc && gc->gap_stamp == jc_stamp_) return gc->gap;
        const bool r = jc_gap_find(cx, cy);
        if (gc) gc->gap_stamp = jc_stamp_, gc->gap = r;
        return r;
    };
    auto plain_tile = [&](int e) {
        const int k = (e & 0x1ff) * 2 + ((e & 0x800) ? 1 : 0);
        if (!plain_state[k]) {
            const int c0 = tpw(uint16_t(e & 0x1ff), 0, 0);
            bool plain = true;
            for (int py = 0; py < 8 && plain; py++)
                for (int px = 0; px < 8 && plain; px++)
                    if (tpw(uint16_t(e & 0x1ff), px, py) != c0) plain = false;
            plain_state[k] = plain ? 1 : 2;
        }
        return plain_state[k] == 1;
    };
    static const bool wall_edge_old = getenv("AK_WALL_EDGE_OLD") != nullptr;
    auto wall_reach = [&](int r16, bool left) -> int {
        if (wall_edge_old) return 7 + int(hash3(r16, left, 21) % 4);
        constexpr int K = 5;
        const int j = r16 >= 0 ? r16 / K : (r16 - (K - 1)) / K, t = r16 - j * K;
        const int a = 7 + int(hash3(j, left, 41) % 5);
        if (t <= 1) return a;
        const int b = 7 + int(hash3(j + 1, left, 41) % 5);
        return a + int(std::lround(double((b - a) * (t - 1)) / 4.0));
    };
    static const bool round_rooms = getenv("AK_WALL_ROUND_ROOMS") != nullptr;
    static const float rim_k = getenv("AK_WALL_RIM") ? float(atof(getenv("AK_WALL_RIM"))) : 0.5f;
    const bool wall_round = art && !wall_edge_old && (!rooms || round_rooms);
    uint32_t wall_cut = 0, wall_rim = 0;
    bool wall_deep = false;
    auto wall_row_w0 = [&](int r16, bool left, int edge_col) -> int {
        if (vertical && r16 * 2 >= f.side_row) return 1 << 20;
        for (int q = 0; q < 2; q++) {
            const int eq = wide.entry(edge_col, r16 * 2 + q);
            if (eq < 0 || !(eq & 0x8000)) return 0;
            if (plain_tile(eq)) {
                const uint8_t c = l0.cram[tpw(uint16_t(eq & 0x1ff), 0, 0) | ((eq & 0x800) ? 16 : 0)];
                if ((c & 63) == (l0.cram[dom] & 63) || sky_known(c)) return 0;
            }
        }
        if (rooms && outside(edge_col, r16 / 12)) return 0;
        return 16 * wall_reach(r16, left);
    };
    struct WallRow { int r16 = 1 << 30, col = 0, w = 0; };
    WallRow wall_rows[128];
    auto wall_row_w = [&](int r16, bool left, int edge_col) -> int {
        WallRow& kept = wall_rows[(r16 & 63) * 2 + (left ? 1 : 0)];
        if (kept.r16 == r16 && kept.col == edge_col) return kept.w;
        kept.r16 = r16, kept.col = edge_col;
        return kept.w = wall_row_w0(r16, left, edge_col);
    };
    auto wall_in = [](float u, float v, int r16, int W, int Wu, int Wd) {
        constexpr float R = 8.0f;
        const float y0 = float(r16 * 16), y1 = y0 + 16.0f;
        auto out_of = [&](float cx, float cy) { return (u - cx) * (u - cx) + (v - cy) * (v - cy) > R * R; };
        if (u < float(W)) {
            if (u > float(W) - R) {
                if (Wu < W && v < y0 + R && out_of(float(W) - R, y0 + R)) return false;
                if (Wd < W && v > y1 - R && out_of(float(W) - R, y1 - R)) return false;
            }
            return true;
        }
        if (W > 0 && u < float(W) + R) {
            if (Wu > W && Wu < (1 << 20) && v < y0 + R && out_of(float(W) + R, y0 + R)) return true;
            if (Wd > W && Wd < (1 << 20) && v > y1 - R && out_of(float(W) + R, y1 - R)) return true;
        }
        return false;
    };
    auto wall_beyond_old = [&](int wx, int wy, int& sx, int& sy) -> int {
        wall_edge = false;
        wall_cut = wall_rim = 0;
        const bool left = wx < room_x0;
        const int out_px = left ? room_x0 - 1 - wx : wx - room_x1;
        const int d = out_px / 8 + 1;
        const int r8 = wy >> 3;
        const int reach = reach_of(r8, left);
        const int edge_col = left ? room_x0 / 8 : room_x1 / 8 - 1;
        const int e0 = wide.entry(edge_col, r8);
        auto open_sky = [&](int e) {
            if (e < 0 || !plain_tile(e)) return false;
            const uint8_t c = l0.cram[tpw(uint16_t(e & 0x1ff), 0, 0) | ((e & 0x800) ? 16 : 0)];
            return (c & 63) == (l0.cram[dom] & 63) || sky_known(c);
        };
        if (open_sky(e0)) return -1;
        if (e0 >= 0 && !(e0 & 0x8000)) {
            const int e2 = wide.entry(left ? edge_col + 2 : edge_col - 2, r8);
            if (sky_tile(e0) || e2 < 0 || (e2 & 0x7ff) != (e0 & 0x7ff) || has_sky(e0)) return -1;
            if (water_fill && (l0.cram[tpw(uint16_t(e0 & 0x1ff), 3, 3) | ((e0 & 0x800) ? 16 : 0)] & 63) == 0x38)
                return -1;
            sx = left ? room_x0 + ((wx - room_x0) % 16 + 16) % 16 : room_x1 - 16 + ((wx - room_x1) % 16 + 16) % 16;
            sy = wy;
            return wide.entry(sx >> 3, sy >> 3);
        }
        if (e0 < 0) return -1;
        if (rooms && outside(edge_col, r8 / 24)) {
            sx = left ? room_x0 + ((wx - room_x0) % 16 + 16) % 16 : room_x1 - 16 + ((wx - room_x1) % 16 + 16) % 16;
            sy = wy;
            return wide.entry(sx >> 3, sy >> 3);
        }
        (void)d, (void)reach;
        if (wall_blocks.empty()) return -1;
        const int b16 = out_px / 16 + 1;
        const int r16 = wy >> 4;
        const int breach = wall_reach(r16, left);
        if (!wall_round && b16 > breach) return -1;
        if (wall_round && b16 > breach + 1) return -1;
        for (int q = 0; q < 2; q++) {
            const int eq = wide.entry(edge_col, r16 * 2 + q);
            if (eq < 0 || !(eq & 0x8000) || open_sky(eq)) return -1;
        }
        if (wall_round) {
            int Wr[5];
            for (int k = 0; k < 5; k++) Wr[k] = k == 2 ? breach * 16 : wall_row_w(r16 - 2 + k, left, edge_col);
            const int W = Wr[2], Wu = Wr[1], Wd = Wr[3];
            auto in_at = [&](float u, float v) {
                const int k = std::clamp(int(std::floor(v / 16.0f)) - r16 + 2, 1, 3);
                return wall_in(u, v, r16 - 2 + k, Wr[k], Wr[k - 1], Wr[k + 1]);
            };
            const int lo = std::min({W, Wu > 0 ? Wu : W, Wd > 0 ? Wd : W}) - 8;
            const int n = S > 1 ? S : 1;
            uint32_t in = 0;
            for (int py = 0; py < n; py++)
                for (int px = 0; px < n; px++) {
                    const uint32_t bit = 1u << (py * n + px);
                    const float fx = (float(px) + 0.5f) / float(n);
                    const float u = float(out_px) + (left ? 1.0f - fx : fx), v = float(wy) + (float(py) + 0.5f) / float(n);
                    if (!wall_in(u, v, r16, W, Wu, Wd)) continue;
                    in |= bit;
                    if (u < float(lo)) continue;
                    constexpr float w = 1.0f, d = 0.7f;
                    auto rim_out = [&](float uu, float vv) {
                        const int k = std::clamp(int(std::floor(vv / 16.0f)) - r16 + 2, 1, 3);
                        if (Wr[k] == 0 && uu < float(W) - 8.0f) return false;
                        return !in_at(uu, vv);
                    };
                    if (rim_out(u + w, v) || rim_out(u + d, v - d) || rim_out(u + d, v + d) || rim_out(u, v - w) || rim_out(u, v + w))
                        wall_rim |= bit;
                }
            if (!in) return -1;
            wall_cut = ~in & ((1u << (n * n)) - 1);
        }
        const int bx = (wx >> 4), pick = int(hash3(bx, r16, 33) % wall_blocks.size());
        const int src = wall_blocks[size_t(pick)];
        sx = (src >> 16) * 8 + (((wx % 16) + 16) % 16);
        sy = (src & 0xffff) * 8 + (((wy % 16) + 16) % 16);
        return wide.entry(sx >> 3, sy >> 3);
    };

    static const bool descent_old = getenv("AK_DESCENT_PERF_OLD") && atoi(getenv("AK_DESCENT_PERF_OLD")) != 0;
    struct WallRowMemo {
        int wy = 1 << 30, x0 = 0, x1 = 0;
        int kind = 0;
        int breach = 0, lo = 0, Wr[5] = {};
    };
    WallRowMemo wall_memo[512];
    auto wall_row_of = [&](int wy, bool left) -> const WallRowMemo& {
        WallRowMemo& m = wall_memo[(wy & 255) * 2 + (left ? 1 : 0)];
        if (m.wy == wy && m.x0 == room_x0 && m.x1 == room_x1) return m;
        m.wy = wy, m.x0 = room_x0, m.x1 = room_x1, m.kind = 0;
        const int r8 = wy >> 3;
        const int edge_col = left ? room_x0 / 8 : room_x1 / 8 - 1;
        const int e0 = wide.entry(edge_col, r8);
        auto open_sky = [&](int e) {
            if (e < 0 || !plain_tile(e)) return false;
            const uint8_t c = l0.cram[tpw(uint16_t(e & 0x1ff), 0, 0) | ((e & 0x800) ? 16 : 0)];
            return (c & 63) == (l0.cram[dom] & 63) || sky_known(c);
        };
        if (open_sky(e0)) return m;
        if (e0 >= 0 && !(e0 & 0x8000)) {
            const int e2 = wide.entry(left ? edge_col + 2 : edge_col - 2, r8);
            if (sky_tile(e0) || e2 < 0 || (e2 & 0x7ff) != (e0 & 0x7ff) || has_sky(e0)) return m;
            if (water_fill && (l0.cram[tpw(uint16_t(e0 & 0x1ff), 3, 3) | ((e0 & 0x800) ? 16 : 0)] & 63) == 0x38)
                return m;
            m.kind = 1;
            return m;
        }
        if (e0 < 0) return m;
        if (rooms && outside(edge_col, r8 / 24)) {
            m.kind = 1;
            return m;
        }
        if (wall_blocks.empty()) return m;
        const int r16 = wy >> 4;
        m.breach = wall_reach(r16, left);
        for (int q = 0; q < 2; q++) {
            const int eq = wide.entry(edge_col, r16 * 2 + q);
            if (eq < 0 || !(eq & 0x8000) || open_sky(eq)) return m;
        }
        if (wall_round) {
            for (int k = 0; k < 5; k++) m.Wr[k] = k == 2 ? m.breach * 16 : wall_row_w(r16 - 2 + k, left, edge_col);
            const int W = m.Wr[2], Wu = m.Wr[1], Wd = m.Wr[3];
            m.lo = std::min({W, Wu > 0 ? Wu : W, Wd > 0 ? Wd : W}) - 8;
        }
        m.kind = 2;
        return m;
    };
    auto wall_beyond = [&](int wx, int wy, int& sx, int& sy) -> int {
        if (descent_old) return wall_beyond_old(wx, wy, sx, sy);
        wall_edge = false;
        wall_cut = wall_rim = 0;
        wall_deep = false;
        const bool left = wx < room_x0;
        const WallRowMemo& m = wall_row_of(wy, left);
        if (m.kind == 0) return -1;
        if (m.kind == 1) {
            sx = left ? room_x0 + ((wx - room_x0) % 16 + 16) % 16 : room_x1 - 16 + ((wx - room_x1) % 16 + 16) % 16;
            sy = wy;
            return wide.entry(sx >> 3, sy >> 3);
        }
        const int out_px = left ? room_x0 - 1 - wx : wx - room_x1;
        const int b16 = out_px / 16 + 1;
        const int r16 = wy >> 4;
        if (!wall_round && b16 > m.breach) return -1;
        if (wall_round && b16 > m.breach + 1) return -1;
        if (wall_round) {
            const int* Wr = m.Wr;
            const int W = Wr[2], Wu = Wr[1], Wd = Wr[3];
            auto in_at = [&](float u, float v) {
                const int k = std::clamp(int(std::floor(v / 16.0f)) - r16 + 2, 1, 3);
                return wall_in(u, v, r16 - 2 + k, Wr[k], Wr[k - 1], Wr[k + 1]);
            };
            const int lo = m.lo;
            const int n = S > 1 ? S : 1;
            uint32_t in = 0;
            for (int py = 0; py < n; py++)
                for (int px = 0; px < n; px++) {
                    const uint32_t bit = 1u << (py * n + px);
                    const float fx = (float(px) + 0.5f) / float(n);
                    const float u = float(out_px) + (left ? 1.0f - fx : fx), v = float(wy) + (float(py) + 0.5f) / float(n);
                    if (!wall_in(u, v, r16, W, Wu, Wd)) continue;
                    in |= bit;
                    if (u < float(lo)) continue;
                    constexpr float w = 1.0f, d = 0.7f;
                    auto rim_out = [&](float uu, float vv) {
                        const int k = std::clamp(int(std::floor(vv / 16.0f)) - r16 + 2, 1, 3);
                        if (Wr[k] == 0 && uu < float(W) - 8.0f) return false;
                        return !in_at(uu, vv);
                    };
                    if (rim_out(u + w, v) || rim_out(u + d, v - d) || rim_out(u + d, v + d) || rim_out(u, v - w) || rim_out(u, v + w))
                        wall_rim |= bit;
                }
            if (!in) return -1;
            wall_cut = ~in & ((1u << (n * n)) - 1);
            wall_deep = out_px + 1 <= lo;
        }
        const int bx = (wx >> 4), pick = int(hash3(bx, r16, 33) % wall_blocks.size());
        const int src = wall_blocks[size_t(pick)];
        sx = (src >> 16) * 8 + (((wx % 16) + 16) % 16);
        sy = (src & 0xffff) * 8 + (((wy % 16) + 16) % 16);
        return wide.entry(sx >> 3, sy >> 3);
    };

    const int map_w = wide.locked && wide.map ? wide.map->cols * 8 : 0;
    std::unordered_map<int, uint64_t> room_plain;
    int rb_cc = 1 << 30, rb_cr = 0;
    bool rb_side = false;
    uint64_t rb_val = 0;
    int rb_x0 = 0, rb_y0 = 0;
    uint32_t rb_w = 0;
    auto room_bits_slow = [&](int wx, int wy) __attribute__((noinline)) -> uint64_t {
        int cc = fdiv(wx, 256);
        int cr = fdiv(wy, 192);
        const int mid = wide.cam_x + sms::kWidth / 2;
        const bool side = wx < mid;
        if (!castle_perf_old) {
            const int x0 = side ? cc * 256 : std::max(cc * 256, mid), x1 = side ? std::min(cc * 256 + 256, mid) : cc * 256 + 256;
            rb_x0 = x0, rb_w = uint32_t(x1 - x0), rb_y0 = cr * 192;
        }
        if (cc == rb_cc && cr == rb_cr && side == rb_side) return rb_val;
        rb_cc = cc, rb_cr = cr, rb_side = side;
        if (!wide.rooms && wide.map) {
            cc = std::clamp(cc, 0, std::max(0, (wide.map->cols - 1) / 32));
            cr = std::clamp(cr, 0, std::max(0, (wide.map->rows - 1) / 24));
        } else if (wide.entry(cc * 32, cr * 24) < 0) cc += side ? 1 : -1;
        const int key = cc * 256 + cr;
        auto it = room_plain.find(key);
        if (it == room_plain.end()) {
            uint64_t have = 0;
            for (int r = cr * 24; r < cr * 24 + 24; r++)
                for (int c = cc * 32; c < cc * 32 + 32; c++) {
                    const int e = wide.entry(c, r);
                    if (e >= 0 && plain_tile(e))
                        have |= 1ull << (l0.cram[tpw(uint16_t(e & 0x1ff), 0, 0) | ((e & 0x800) ? 16 : 0)] & 63);
                }
            it = room_plain.emplace(key, have).first;
        }
        return rb_val = it->second;
    };
    auto room_bits = [&](int wx, int wy) __attribute__((always_inline)) -> uint64_t {
        if (uint32_t(wx - rb_x0) < rb_w && uint32_t(wy - rb_y0) < 192u) return rb_val;
        return room_bits_slow(wx, wy);
    };
    auto room_has = [&](int wx, int wy, int colour) { return ((room_bits(wx, wy) >> (colour & 63)) & 1) != 0; };
    static const bool king_robe_old = getenv("AK_KING_ROBE_OLD") != nullptr;
    const bool split_rooms = rooms || (!king_robe_old && (f.by_colour || split8) && !in_match && wide.locked && wide.map);
    int ground_top[2] = {-1, -1};
    int ground_block[2] = {-1, -1};
    int ground_period[2] = {16, 16};
    int ground_floor[2] = {-1, -1};
    int ground_band_top[2] = {-2, -2};
    int ground_solid_down[2] = {-1, -1};
    uint64_t ground_colours[2] = {0, 0};
    int canopy_rows[2] = {-1, -1}, canopy_cols[2] = {0, 0}, canopy_from[2] = {0, 0};
    int edge_sky_memo[2] = {-2, -2};
    int ground_solid[2] = {-1, -1};
    auto ground_beyond = [&](int wx, int wy, int& sx, int& sy) -> int {
        const bool left = wx < 0;
        const int col = left ? 0 : map_w / 8 - 1;
        int& top = ground_top[left ? 0 : 1];
        if (top < 0) {
            top = wide.map->rows;
            for (int r = wide.map->rows - 1; r >= 0; r--) {
                const int e = wide.entry(col, r);
                if (e < 0 || sky_tile(e)) break;
                const int e2 = wide.entry(left ? col + 2 : col - 2, r);
                if (!(e & 0x8000) && (e2 < 0 || (e2 & 0x7ff) != (e & 0x7ff))) break;
                top = r;
            }
        }
        const int r8 = wy >> 3;
        if (r8 >= wide.map->rows || r8 < 0) return -1;
        auto edge_sky = [&]() -> int {
            const int e = wide.entry(col, 0);
            if (e < 0 || !plain_tile(e)) return -1;
            {
                const uint8_t c = l0.cram[tpw(uint16_t(e & 0x1ff), 0, 0) | ((e & 0x800) ? 16 : 0)];
                if ((c & 63) != (l0.cram[dom] & 63) && !sky_known(c)) {
                    if (art) return -1;
                    uint64_t& gm = ground_colours[left ? 0 : 1];
                    if (!gm) {
                        gm = 1ull << 63;
                        for (int r = top; r < wide.map->rows; r++) {
                            const int g = wide.entry(col, r);
                            if (g < 0) continue;
                            for (int py = 0; py < 8; py++)
                                for (int px = 0; px < 8; px++)
                                    gm |= 1ull << (l0.cram[tpw(uint16_t(g & 0x1ff), px, py) | ((g & 0x800) ? 16 : 0)] & 63);
                        }
                    }
                    if ((c & 63) == 63 || ((gm >> (c & 63)) & 1)) return -1;
                }
            }
            sx = left ? 0 : map_w - 1;
            sy = 0;
            return e;
        };
        if (r8 < top) {
            static const bool canopy_old = getenv("AK_CANOPY_OLD") && atoi(getenv("AK_CANOPY_OLD")) != 0;
            const int en = left ? 0 : 1;
            if (canopy_rows[en] < 0) {
                canopy_rows[en] = 0;
                if (!canopy_old && level_now == 8) {
                    const int ncol = map_w / 8;
                    auto col_at = [&](int k) { return left ? k : ncol - 1 - k; };
                    for (int k = 0; k <= 4 && !canopy_rows[en]; k += 2)
                        for (int pc = 2; pc <= 8 && !canopy_rows[en]; pc += 2) {
                            if (k + 2 * pc > ncol) break;
                            int rows = 0;
                            for (int r = 0; r < top; r++) {
                                bool same = true, leaf = false;
                                for (int q = 0; q < pc && same; q++) {
                                    const int a = wide.entry(col_at(k + q), r), b = wide.entry(col_at(k + pc + q), r);
                                    if (a < 0 || b < 0 || (a & 0x7ff) != (b & 0x7ff)) same = false;
                                    else if (!sky_tile(a)) leaf = true;
                                }
                                if (!same || !leaf) break;
                                rows++;
                            }
                            if (rows) canopy_rows[en] = rows, canopy_cols[en] = pc, canopy_from[en] = k;
                        }
                }
            }
            if (r8 < canopy_rows[en]) {
                const int period = canopy_cols[en] * 8;
                const int b0 = left ? canopy_from[en] * 8 : map_w - canopy_from[en] * 8 - period;
                sx = b0 + ((wx - b0) % period + period) % period;
                sy = wy;
                return wide.entry(sx >> 3, sy >> 3);
            }
            static const bool peti_perf_old = getenv("AK_PETI_PERF_OLD") != nullptr;
            if (peti_perf_old) return edge_sky();
            int& memo = edge_sky_memo[left ? 0 : 1];
            if (memo == -2) memo = edge_sky();
            if (memo >= 0) sx = left ? 0 : map_w - 1, sy = 0;
            return memo;
        }
        int& from = ground_block[left ? 0 : 1];
        int& period = ground_period[left ? 0 : 1];
        if (from < 0) {
            from = 0;
            period = 16;
            const int ncol = map_w / 8;
            auto col_at = [&](int k) { return left ? k : ncol - 1 - k; };
            bool hit = false;
            for (int pc = 2; pc <= 8 && !hit; pc += 2)
                for (int k = 0; k <= 8 && !hit; k += 2) {
                    if (k + 2 * pc > ncol) break;
                    bool same = true;
                    for (int r = top; r < wide.map->rows && same; r++)
                        for (int q = 0; q < pc && same; q++)
                            if ((wide.entry(col_at(k + q), r) & 0x7ff) != (wide.entry(col_at(k + pc + q), r) & 0x7ff))
                                same = false;
                    if (same) {
                        from = k * 8;
                        period = pc * 8;
                        hit = true;
                    }
                }
        }
        {
            int& fl = ground_floor[left ? 0 : 1];
            if (fl < 0) {
                fl = wide.map->rows;
                for (int r = wide.map->rows - 1; r >= 0; r--) {
                    const int a1 = wide.entry(col, r), a2 = wide.entry(left ? col + 2 : col - 2, r);
                    if (a1 < 0 || a2 < 0 || (a1 & 0x7ff) != (a2 & 0x7ff)) break;
                    fl = r;
                }
            }
            const int ee = wide.entry(col, r8);
            bool pointed = false;
            for (int c = left ? 0 : map_w / 8 - 2; c < (left ? 2 : map_w / 8) && !pointed; c++) {
                const int eb = wide.entry(c, r8);
                pointed = eb >= 0 && has_sky(eb);
            }
            int& sd = ground_solid_down[left ? 0 : 1];
            const int band0 = std::max(0, wide.cam_y / 192 * 24), band1 = std::min(wide.map->rows, band0 + 24);
            int& band_top = ground_band_top[left ? 0 : 1];
            if (band_top < -1) {
                band_top = band1;
                for (int r = band1 - 1; r >= band0; r--) {
                    const int e = wide.entry(col, r);
                    if (e < 0 || !(e & 0x8000)) break;
                    band_top = r;
                }
            }
            if (sd < 0) sd = band_top < band1 && band_top <= band0 + 8 ? 1 : 0;
            const bool edge_to_top = top == 0;
            if (ee >= 0 && (ee & 0x8000) && ((r8 < fl && r8 >= top && !pointed) || (sd && r8 >= band_top && r8 < band1 && !(pointed && edge_to_top)))) {
                static const bool dive_wall_old = getenv("AK_DIVE_WALL_OLD") != nullptr;
                static const bool foot_wall_old = getenv("AK_FOOT_WALL_OLD") && atoi(getenv("AK_FOOT_WALL_OLD")) != 0;
                static const bool lake_wall_old = getenv("AK_LAKE_WALL_OLD") && atoi(getenv("AK_LAKE_WALL_OLD")) != 0;
                const bool lake_row = !lake_wall_old && level_now == 1 && !art && (l0.cram[dom] & 63) == 0x38;
                const bool dive_row = !dive_wall_old && band0 >= 24 && (level_now == 5 || level_now == 9 || lake_row);
                const bool foot_row = !foot_wall_old && vertical;
                if (!water_fill && !dive_row && !foot_row && !edge_to_top && r8 < fl && (left ? -wx : wx - map_w) >= 32) {
                    const int k = art ? -1 : edge_sky();
                    if (k >= 0 && (l0.cram[tpw(uint16_t(k & 0x1ff), 0, 0) | ((k & 0x800) ? 16 : 0)] & 63) != (l0.cram[dom] & 63)) return k;
                    return -1;
                }
                const int b0 = left ? 0 : map_w - 16;
                sx = b0 + ((wx - b0) % 16 + 16) % 16;
                sy = wy;
                return wide.entry(sx >> 3, sy >> 3);
            }
        }
        {
            const int b0 = left ? from : map_w - from - period;
            sx = b0 + ((wx - b0) % period + period) % period;
        }
        {
            const int b0 = left ? from : map_w - from - period;
            auto row_has_sky = [&](int r) {
                for (int c = b0 >> 3; c < (b0 + period) >> 3; c++) {
                    const int eg = wide.entry(c, r);
                    if (eg >= 0 && has_sky(eg)) return true;
                }
                return false;
            };
            int& solid = ground_solid[left ? 0 : 1];
            if (solid < 0) {
                solid = top;
                while (solid < wide.map->rows && row_has_sky(solid)) solid++;
            }
            const int r = wy >> 3;
            auto row_has_solid = [&](int r2) {
                for (int c = b0 >> 3; c < (b0 + period) >> 3; c++) {
                    const int eg = wide.entry(c, r2);
                    if (eg >= 0 && (eg & 0x8000)) return true;
                }
                return false;
            };
            if (r < solid && !(solid - top <= 1 && r == top) && solid + 1 < wide.map->rows && row_has_solid(r)) {
                sy = solid * 8 + (((wy - solid * 8) % 16) + 16) % 16;
                return wide.entry(sx >> 3, sy >> 3);
            }
            const bool to_top = top == 0;
            if (r >= solid && row_has_sky(r) && (to_top || row_has_solid(r))) {
                bool all = !to_top;
                for (int c = b0 >> 3; c < (b0 + period) >> 3 && all; c++) {
                    const int eg = wide.entry(c, r);
                    all = eg < 0 || sky_tile(eg);
                }
                if (!all) {
                    int s2 = r + 1;
                    const int reach = to_top ? wide.map->rows : r + 6;
                    while (s2 < wide.map->rows && s2 < reach && row_has_sky(s2)) s2++;
                    if (s2 + 1 < wide.map->rows && s2 < reach) {
                        sy = s2 * 8 + (((wy - s2 * 8) % 16) + 16) % 16;
                        return wide.entry(sx >> 3, sy >> 3);
                    }
                }
            }
        }
        sy = wy;
        const int g = wide.entry(sx >> 3, sy >> 3);
        if (!art && g >= 0 && sky_tile(g) && r8 < ground_floor[left ? 0 : 1]) {
            const int sx0 = sx, sy0 = sy;
            const int k = edge_sky();
            if (k >= 0 && (l0.cram[tpw(uint16_t(k & 0x1ff), 0, 0) | ((k & 0x800) ? 16 : 0)] & 63) != (l0.cram[dom] & 63)) return k;
            sx = sx0, sy = sy0;
        }
        return g;
    };

    bool stale_col[4] = {};
    int stale_c0 = 0;
    if (wide.locked && wide.map && (m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 10) {
        const sms::LineState& mls = rec.line[sms::kHeight / 2];
        const uint16_t mnt = (mls.reg[2] & 0x0e) << 10;
        const int mhs = f.hscroll[sms::kHeight / 2];
        stale_c0 = (wide.cam_x + sms::kWidth - 24) >> 3;
        for (int k = 0; k < 4; k++) {
            const int wc = stale_c0 + k, sx = wc * 8 - wide.cam_x + 4;
            if (sx < 8 || sx >= sms::kWidth) continue;
            int bad = 0, seen = 0, old_like = 0;
            for (int yy = 4; yy < sms::kHeight; yy += 8) {
                const int me = wide.entry(wc, (yy + wide.cam_y) >> 3);
                if (me < 0) continue;
                int row = (yy + mls.vscroll) % 224;
                const int c = ((sx - mhs) & 255) >> 3;
                const uint16_t e = uint16_t(vram[(mnt + row / 8 * 64 + c * 2) & 0x3fff] | vram[(mnt + row / 8 * 64 + c * 2 + 1) & 0x3fff] << 8);
                seen++;
                if ((e & 0x7ff) != (me & 0x7ff)) {
                    bad++;
                    const int back = wide.entry(wc - 32, (yy + wide.cam_y) >> 3);
                    if (back >= 0 && (back & 0x7ff) == (e & 0x7ff)) old_like++;
                }
            }
            stale_col[k] = opt.run_stage >= 0 && seen >= 8 && bad >= 3;
            (void)old_like;
            static const bool dbg = getenv("AK_STALE_DEBUG") != nullptr;
            if (dbg && bad >= 3) fprintf(stderr, "stale%s: frame %u column %d (screen x %d): %d of %d rows unlike the map, %d like it a screen back\n", stale_col[k] ? "" : " (no)", rec.frame, wc, sx - 4, bad, seen, old_like);
        }
    }
    auto stale_at = [&](int x) {
        const int k = ((x + wide.cam_x) >> 3) - stale_c0;
        return k >= 0 && k < 4 && stale_col[k];
    };
    int stale_x0 = sms::kWidth;
    for (int x = 0; x < sms::kWidth; x++)
        if (stale_at(x)) {
            stale_x0 = x;
            break;
        }

    static const bool no_put_cache = getenv("AK_NO_PUT_CACHE") != nullptr;
    static const bool pal_fast_old = getenv("AK_PAL_FAST_OLD") != nullptr;
    const bool jk_match = art && st_now == 9 && jk_ready_ >= 10;
    const bool box_up = st_now == 7 || st_now == 9;
    static const bool no_box_mark = getenv("AK_BOX_OLD") != nullptr;
    const bool pc_on = !no_put_cache && S == 1 && title_panel.empty() && keep_bg.empty() && !real_shop;
    put_frame_++;
    if (pc_on) {
        uint64_t h = 1469598103934665603ull;
        auto mixin = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
        mixin(uint64_t(uintptr_t(art)));
        mixin(uint64_t(art_tiles) | uint64_t(fills) << 1 | uint64_t(both) << 2 | uint64_t(f.by_colour) << 3 |
              uint64_t(held_tiles) << 4 | uint64_t((st_raw & 0x0f) >= 7) << 5 | uint64_t(intro_map) << 6 |
              uint64_t(jk_match) << 7 | uint64_t(box_up) << 8);
        mixin(uint64_t(uint32_t(split_a)) | uint64_t(uint32_t(split_b)) << 32);
        mixin(uint64_t(far_rgb) | uint64_t(uint32_t(dom)) << 32);
        mixin(uint64_t(uint32_t(level_now)) | uint64_t(l0.cram[dom]) << 32);
        if (!castle_perf_old && art && level_now == 16) {
            mixin(uint64_t(jc_keep) | uint64_t(wide.locked) << 1 | uint64_t(jc_gap_on) << 2 | uint64_t(jc_depth_on) << 3);
        }
        if (jc_keep) {
            const uint64_t h_main = h;
            h = 1469598103934665603ull;
            mixin(wide.map ? wide.map->serial : 0);
            mixin(wide.map ? wide.map->version : 0);
            if (wide.map && (wide.map->serial != jc_tiles_serial_ || wide.map->version != jc_tiles_version_)) {
                jc_tiles_serial_ = wide.map->serial, jc_tiles_version_ = wide.map->version;
                std::vector<uint8_t> seen(1024, 0);
                for (uint16_t v : wide.map->e)
                    if (v != kNoTile) seen[size_t((v & 0x1ff) * 2 + ((v & 0x800) ? 1 : 0))] |= (v & 0x8000) ? 2 : 1;
                for (int t = 0x78; t <= 0x7b; t++) seen[size_t(t * 2)] |= 2;
                jc_tiles_.clear();
                for (int k = 0; k < 1024; k++)
                    if (seen[size_t(k)]) jc_tiles_.push_back(uint16_t(k | seen[size_t(k)] << 10));
            }
            const std::vector<uint32_t>& vw = pat_ver_[wing_vram != vram ? 1 : 0];
            uint64_t acc = 0;
            int na = 0;
            for (uint16_t q : jc_tiles_) {
                const int k = q & 1023, ee = (k >> 1) | ((k & 1) ? 0x800 : 0);
                const uint32_t c = uint32_t(jc_tile_wet(ee)) | uint32_t(jc_tile_all_wet(ee)) << 1 | uint32_t(jc_tile_open(ee)) << 2 |
                                   uint32_t(jc_tile_blank(ee)) << 3;
                acc = acc << 4 | c;
                if (++na == 16) mixin(acc), acc = 0, na = 0;
                if (q & (2 << 10)) mixin(vw[size_t(k >> 1)]);
            }
            mixin(acc);
            const int d63 = l0.cram[dom] & 63;
            uint32_t dbits = 0;
            for (int i = 0; i < 32; i++) dbits |= uint32_t((l0.cram[i] & 63) == d63) << i;
            mixin(dbits);
            {
                uint32_t nts = 0;
                for (int y = 0; y < sms::kHeight; y++) nts |= 1u << ((rec.line[y].reg[2] & 0x0e) >> 1);
                for (int q = 0; q < 8; q++) {
                    if (!((nts >> q) & 1)) continue;
                    const int ntb = q << 11;
                    uint64_t acc = 0;
                    for (int c = 0; c < 32 * 28; c++) {
                        const int ee = vram[ntb + c * 2] | (vram[ntb + c * 2 + 1] << 8);
                        acc = (acc << 4 | uint64_t(jc_tile_wet(ee)) | uint64_t(jc_tile_all_wet(ee)) << 1 | uint64_t(jc_tile_open(ee)) << 2 |
                               uint64_t(jc_tile_blank(ee)) << 3);
                        if ((c & 15) == 15) mixin(acc), acc = 0;
                    }
                }
            }
            if (h != jc_state_) jc_state_ = h, jc_gen_++;
            h = h_main;
        }
        const int cols = (std::clamp(kMargin + opt.cols_x1, 0, kCanvasW) - std::clamp(kMargin + opt.cols_x0, 0, kCanvasW)) / 8 + 3;
        int lg = 3;
        while ((1 << lg) < cols) lg++;
        lg++;
        if (h != put_state_ || lg != put_cols_log2_ || put_slots_.empty()) {
            put_state_ = h;
            if (lg != put_cols_log2_ || put_slots_.empty()) put_slots_.assign(size_t(256) << lg, PutSlot{}), put_cols_log2_ = lg;
            if (put_tiles_.empty()) put_tiles_.assign(4096, PutTile{});
            put_gen_++;
        }
    }
    if (kelp_off_.empty()) kelp_off_.assign(256 * 64 * 4, -1);
    int32_t* const kelp_off = kelp_off_.data();
    uint32_t big_bits = 0, top_bits = 0;
    for (int i = 0; i < 32; i++) big_bits |= uint32_t(big_colour[i] != 0) << i, top_bits |= uint32_t(top_colour[i] != 0) << i;
    auto colour_bits = [&](uint16_t e, uint32_t use) -> uint32_t {
        const int half = (e & 0x800) ? 16 : 0;
        return ((big_bits >> half) & use) | (((top_bits >> half) & use) << 16);
    };
    prof::mark(1, "build: setup");
    for (int cy = 0; cy < kCanvasH; cy++) {
        const int y = cy - kVMargin;
        const int ly = y < 0 ? 0 : y >= sms::kHeight ? sms::kHeight - 1 : y;
        const sms::LineState& ls = rec.line[ly];
        uint32_t* out = f.canvas + cy * kCanvasW;
        const bool on = (ls.reg[1] & 0x40) != 0;
        const bool inside_y = y >= 0 && y < sms::kHeight;
        if (!on || title_hold) {
            const uint32_t bd = title_hold ? 0u : rgb_of(ls.cram[16 + (ls.reg[7] & 15)]);
            const uint32_t a = inside_y ? uint32_t(kPxContent | kPxFar) << 24 : 0;
            for (int x = 0; x < kCanvasW; x++) out[x] = a | bd;
            continue;
        }
        const uint16_t nt = (ls.reg[2] & 0x0e) << 10;
        const uint8_t hs = f.hscroll[ly];
        const bool masked = (ls.reg[0] & 0x20) != 0;
        const int wrap_w = !masked && frame_masked ? (hs & 7) : 0;
        if (art_tiles) sync_cram(ls.cram);
        auto put = [&](uint32_t* o, uint16_t e, int px, int py, bool wide_px, int wx, int wy, PutInfo* pinf = nullptr) {
            static const bool no_sway = getenv("AK_NO_SWAY") != nullptr;
            if (art_tiles && !no_sway && kelp_tile(e)) {
                if (pinf) pinf->slow = true;
                int32_t* ko = kelp_off + size_t((wy & 255) * 64 + ((wx >> 4) & 63)) * 4;
                if (ko[0] != int32_t(rec.frame) || ko[1] != wy || ko[2] != (wx >> 4))
                    ko[0] = int32_t(rec.frame), ko[1] = wy, ko[2] = wx >> 4,
                    ko[3] = int(std::lround(1.1 * std::sin(double(rec.frame) * 0.07 - double(wy) * 0.18 + double(wx >> 4) * 0.9)));
                const int off = ko[3];
                px -= off;
                if (px < 0 || px > 7) {
                    if (kelp_water_[(e & 0x1ff) * 2 + ((e & 0x800) ? 1 : 0)] < 8) {
                        const int kk = (e & 0x1ff) * 2 + ((e & 0x800) ? 1 : 0);
                        px = (e & 0x200) ? 7 - kelp_water_[kk] : kelp_water_[kk];
                        py = (e & 0x400) ? 7 - kelp_water_y_[kk] : kelp_water_y_[kk];
                    } else {
                        px = std::clamp(px, 0, 7);
                    }
                }
            }
            const uint8_t* cpat = nullptr;
            if (wide_px && src_cell >= 0) {
                const uint8_t* pat = src_pat;
                if (memcmp(pat, wing_vram + (e & 0x1ff) * 32, 32)) cpat = pat;
            }
            if (cpat && pinf) pinf->slow = true;
            const int ci = cpat ? tile_pixel(cpat, uint16_t(e & 0xfe00), px, py) : wide_px ? tpw(e, px, py) : tpv(e, px, py);
            const int pi = ci | ((e & 0x800) ? 16 : 0);
            const bool q_pink = qbox && !cpat && ci == 2 && (e & 0x1ff) >= 5 && (e & 0x1ff) <= 8;
            const uint32_t rgb0 = sms::Vdp::colour(q_pink ? 0x37 : ls.cram[pi]) & 0xffffff;
            bool cloud_px = false, fill_px = false;
            uint32_t rgb = art ? rgb_of(q_pink ? 0x37 : ls.cram[pi]) : rgb0;
            if (art_tiles && !is_bag(e)) {
                const ArtPack::Entry* rp = &bg_tile(e & 0x1ff, (e & 0x800) ? 1 : 0, wide_px);
                if (cpat) {
                    const int key = src_cell * 2 + ((e & 0x800) ? 1 : 0);
                    auto it = cell_rep.find(key);
                    if (it == cell_rep.end()) it = cell_rep.emplace(key, art->find(cpat, rep_cram + ((e & 0x800) ? 16 : 0))).first;
                    rp = &it->second;
                }
                const ArtPack::Entry& r = *rp;
                if (r.material && pinf) pinf->slow = true;
                if (r.px || (r.material && (rgb0 != far_rgb || !r.material->blend))) {
                    const size_t i = size_t(o - f.canvas);
                    if (r.material && r.material->blend) {
                        mat_[i] = 1;
                        mat_orig_[i] = rgb;
                    }
                    if (r.material && r.material->flow) wx += int(rec.frame / 8) * r.material->flow;
                    const int n = 8 * S;
                    const uint32_t keep = rgb;
                    bool sky_px = false;
                    for (int sy = 0; sy < S; sy++)
                        for (int sx = 0; sx < S; sx++) {
                            const int ax = px * S + sx, ay = py * S + sy;
                            const uint32_t c = art->pixel(r, (e & 0x200) ? n - 1 - ax : ax, (e & 0x400) ? n - 1 - ay : ay,
                                                          wx * S + sx, wy * S + sy);
                            if (c == 0x01000000u && sx == 0 && sy == 0) sky_px = true;
                            const uint32_t v = c == 0x01000000u ? rgb_of(ls.cram[dom]) : (c >> 24) >= 128 ? c & 0xffffff : keep;
                            if (sx == 0 && sy == 0) rgb = v;
                            if (S > 1) hi_px(i, sx, sy) = 0xff000000u | v;
                        }
                    if (S > 1) hi_set_[i] = 1;
                    if (sky_px) cloud_px = true;
                }
            }
            const int scr_y = wy - wide.cam_y;
            const bool both_far = (both && (((ls.cram[pi] & 63) == 0x38 && scr_y >= f.water_y) ||
                                            ((ls.cram[pi] & 63) == 0x30 && scr_y < f.water_y + 8))) ||
                                  (f.by_colour && ((ls.cram[pi] & 63) == split_a || (ls.cram[pi] & 63) == split_b) &&
                                   !(split_rooms && !room_has(wx, wy, ls.cram[pi] & 63)));
            const bool split_drawn = split_rooms && !rooms && f.by_colour &&
                                     ((ls.cram[pi] & 63) == split_a || (ls.cram[pi] & 63) == split_b) &&
                                     !room_has(wx, wy, ls.cram[pi] & 63);
            const bool alt_px = ((f.by_colour && (ls.cram[pi] & 63) == split_b && !(split_rooms && !room_has(wx, wy, split_b))) ||
                                 (both && (ls.cram[pi] & 63) == 0x38 && scr_y >= f.water_y)) && !cloud_px;
            const bool in_panel = !title_panel.empty() && !wide_px && wx >= 0 && wx < sms::kWidth && wy >= 0 &&
                                  wy < sms::kHeight && title_panel[size_t(wy) * sms::kWidth + wx];
            if (fills && !both_far && !in_panel && !cloud_px) {
                const ArtPack::Backdrop* fb = art->fill(ls.cram[pi], level_now);
                bool from_surface = false;
                const bool room_ok = !split_rooms || room_has(wx, wy, ls.cram[pi] & 63);
                if (!fb && room_ok && (ls.cram[pi] & 63) != (l0.cram[dom] & 63) && ci && big_colour[pi] &&
                    water_top[pi] < 1 << 20 && wy >= water_top[pi]) {
                    fb = art->backdrop(ls.cram[pi], level_now);
                    if (fb && fb->level != level_now && (ls.cram[pi] & 63) != 0x38) fb = nullptr;
                    from_surface = fb != nullptr;
                }
                if (!fb && room_ok && (ls.cram[pi] & 63) != (l0.cram[dom] & 63) && ci && (ls.cram[pi] & 63) == 0x30) {
                    const ArtPack::Backdrop* sky = art->backdrop(ls.cram[pi], level_now);
                    if (sky && (top_colour[pi] || sky->level == level_now)) fb = sky;
                }
                if (fb) {
                    if (!fb->layers.empty()) {
                        const ArtPack::Layer& L = fb->layers[0];
                        const size_t i = size_t(o - f.canvas);
                        int cy = int(i / kCanvasW) - kVMargin - L.top;
                        if (from_surface && water_top[pi] < 1 << 20) cy = wy - water_top[pi] - L.top + 16;
                        const int cx = int(i % kCanvasW);
                        const int ly2 = cy < 0 ? 0 : cy >= L.h ? L.h - 1 : cy;
                        rgb = L.px[size_t(ly2) * L.w + size_t(cx % L.w)] & 0xffffff;
                        fill_px = true;
                        if (pinf) pinf->L = &L, pinf->fill = from_surface && water_top[pi] < 1 << 20 ? 2 : 1, pinf->ly2 = ly2, pinf->pi = pi;
                        if (S > 1) {
                            for (int sy = 0; sy < S; sy++)
                                for (int sx = 0; sx < S; sx++) hi_px(i, sx, sy) = 0xff000000u | rgb;
                            hi_set_[i] = 1;
                        }
                    }
                }
            }
            if (art && (ls.cram[pi] & 63) == 0x38 && !cloud_px) {
                water_[size_t(o - f.canvas)] = 1;
                if (pinf) pinf->water = true;
            }
            bool jc_water = false, pit_px = false;
            bool fade_px = false;
            if (art && level_now == 16 && wide.locked && wide.map && (!cloud_px || jc_gap_on)) {
                auto wet_c = [](int c) { return c == 0x38 || c == 0x3c || c == 0x3d; };
                auto tile_wet = [&](int ee) {
                    if (ee < 0) return false;
                    int8_t& k = jc_wet_[(ee & 0x1ff) * 2 + ((ee & 0x800) ? 1 : 0)];
                    if (!k) {
                        k = 2;
                        for (int q = 0; q < 64 && k == 2; q++)
                            if ((l0.cram[tpw(ee, q & 7, q >> 3) | ((ee & 0x800) ? 16 : 0)] & 63) == 0x38) k = 1;
                    }
                    return k == 1;
                };
                auto tile_all_wet = [&](int ee) {
                    if (ee < 0) return false;
                    int8_t& k = jc_all_wet_[(ee & 0x1ff) * 2 + ((ee & 0x800) ? 1 : 0)];
                    if (!k) {
                        k = 1;
                        for (int q = 0; q < 64 && k == 1; q++) {
                            const int cc = l0.cram[tpw(ee, q & 7, q >> 3) | ((ee & 0x800) ? 16 : 0)] & 63;
                            if (cc != 0x38 && cc != 0x3b && cc != 0x3c && cc != 0x3d && cc != 0x3f) k = 2;
                        }
                    }
                    return k == 1;
                };
                auto tile_open = [&](int ee) {
                    if (ee < 0) return false;
                    int8_t& k = jc_open_[(ee & 0x1ff) * 2 + ((ee & 0x800) ? 1 : 0)];
                    if (!k) {
                        k = 2;
                        for (int q = 0; q < 64 && k == 2; q++)
                            if (const int cc = l0.cram[tpw(ee, q & 7, q >> 3) | ((ee & 0x800) ? 16 : 0)] & 63; cc == (l0.cram[dom] & 63) || cc == 0x3c) k = 1;
                    }
                    return k == 1;
                };
                auto gap = [&](int cx, int cy) { return jc_gap(cx, cy); };
                const int c = ls.cram[pi] & 63;
                static const bool jcw_old = getenv("AK_JC_WATER_OLD") != nullptr;
                const ArtPack::Backdrop* lake = castle_perf_old ? (jcw_old ? nullptr : art->backdrop(0x38, level_now)) : jc_lake;
                const bool lake_ok = castle_perf_old ? lake && !lake->layers.empty() && lake->layers[0].h > 0 : jc_lake_ok;
                static const bool spikes_old = getenv("AK_JC_SPIKES_OLD") != nullptr;
                const bool dot = lake_ok && (c == 0x3b || c == 0x3d || c == 0x3f) && tile_wet(e) && c != (l0.cram[dom] & 63) &&
                                 (spikes_old || (pi & 15) == 11);
                static const bool ceil_dot_old = getenv("AK_JC_CEIL_DOT_OLD") != nullptr;
                const int e_up = wide.entry(wx >> 3, (wy >> 3) - 1);
                const bool in_gap = !tile_wet(e) && gap(wx >> 3, wy >> 3);
                static const bool pit_lake_old = getenv("AK_JC_PIT_LAKE_OLD") != nullptr;
                static const bool boil_band_old = getenv("AK_JC_BOIL_BAND_OLD") != nullptr;
                const bool boil_low = !boil_band_old && ((e & 0x1ff) == 0x46 || (e & 0x1ff) == 0x47) && e_up >= 0 &&
                                      (e_up & 0x1ff) == 0x45;
                const bool up_wet = !boil_low && tile_wet(e_up);
                const bool pit_lake = !pit_lake_old && f.by_colour && split_b == 0x38 && (e & 0x1ff) >= 0x45 &&
                                      (e & 0x1ff) <= 0x4c && up_wet && !(e & 0x8000);
                pit_px = pit_lake;
                static const int boil_fade = [] {
                    if (getenv("AK_JC_BOIL_FADE_OLD")) return 0;
                    const char* v = getenv("AK_JC_BOIL_FADE");
                    return v ? std::clamp(atoi(v), 0, 32) : 24;
                }();
                if (pit_lake && boil_fade > 0 && !boil_band_old && f.below && !f.below->layers.empty() &&
                    f.below->layers[0].w > 0 && f.below->layers[0].h > 0) {
                    int dist = -1;
                    for (int k = 1; k <= 5 && 8 * (k - 1) < boil_fade; k++) {
                        const int eu = wide.entry(wx >> 3, (wy >> 3) - k);
                        if (eu < 0 || (eu & 0x8000)) break;
                        const int tu = eu & 0x1ff;
                        if (tu == 0x46 || tu == 0x47) {
                            const int eu2 = wide.entry(wx >> 3, (wy >> 3) - k - 1);
                            if (eu2 >= 0 && (eu2 & 0x1ff) == 0x45) dist = 8 * (k - 1) + (wy & 7);
                            break;
                        }
                        if (tu < 0x48 || tu > 0x4c) break;
                    }
                    if (dist >= 0 && dist < boil_fade) {
                        const size_t i = size_t(o - f.canvas);
                        const int sx = int(i % size_t(kCanvasW)) - kMargin, sy = int(i / size_t(kCanvasW)) - kVMargin;
                        const ArtPack::Layer& L = f.below->layers[0];
                        const int ly = std::clamp(sy - L.top, 0, L.h - 1);
                        int lx = sx % L.w;
                        if (lx < 0) lx += L.w;
                        const uint32_t lk = L.px[size_t(ly) * L.w + size_t(lx)] & 0xffffff;
                        const ArtPack::Layer*& stair_of = jc_stair_of;
                        std::vector<uint32_t>& stair = jc_stair;
                        if (stair_of != &L) {
                            stair_of = &L, stair.clear();
                            for (int r = 0; r < L.h; r++) {
                                const uint32_t* row = L.px.data() + size_t(r) * L.w;
                                bool solid = true;
                                for (int q = 1; q < L.w && solid; q++) solid = (row[q] & 0xffffff) == (row[0] & 0xffffff);
                                if (solid && (stair.empty() || stair.back() != (row[0] & 0xffffff))) stair.push_back(row[0] & 0xffffff);
                            }
                        }
                        int i0 = -1, i1 = -1;
                        for (size_t q = 0; q < stair.size(); q++) {
                            if (stair[q] == 0x00acffu) i0 = int(q);
                            if (stair[q] == lk && i0 >= 0) { i1 = int(q); break; }
                        }
                        const int w = (2 * dist + 1) * 256 / (2 * boil_fade);
                        static constexpr int bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
                        auto pick = [&](int X, int Y) -> uint32_t {
                            const int th = 2 * bayer[(Y & 3) * 4 + (X & 3)] + 1;
                            const bool on = i0 >= 0 && i1 > i0;
                            const int n = 1 + (on ? i1 - i0 : 1);
                            const int pos = w * n;
                            const int j = std::min(pos >> 8, n - 1), frac32 = (pos - (j << 8)) >> 3;
                            auto at = [&](int k) -> uint32_t {
                                return k == 0 ? 0x34acffu : k >= n ? lk : on ? stair[size_t(i0 + k - 1)] : 0x00acffu;
                            };
                            return frac32 >= th ? at(j + 1) : at(j);
                        };
                        rgb = pick(wx, wy);
                        pit_px = false, jc_water = true, fill_px = true, fade_px = true;
                        if (pinf) pinf->fill = 0, pinf->slow = true, pinf->jcw = false;
                        if (S > 1) {
                            for (int yy = 0; yy < S; yy++)
                                for (int xx = 0; xx < S; xx++) hi_px(i, xx, yy) = 0xff000000u | pick(wx * S + xx, wy * S + yy);
                            hi_set_[i] = 1;
                        }
                    }
                }
                if ((cloud_px && !in_gap) || pit_lake) {
                } else if (((wet_c(c) || dot) && tile_wet(e) &&
                     (c == 0x38 || up_wet || (dot && !ceil_dot_old && e_up >= 0 && (e_up & 0x8000)) || gap(wx >> 3, (wy >> 3) - 1))) ||
                    in_gap) {
                    int d = 0;
                    static const bool bands_old = getenv("AK_JC_BANDS_OLD") != nullptr;
                    const int dmax = lake_ok ? 240 : 24;
                    const bool depth_memo = jc_depth_on && lake_ok && !bands_old;
                    while (d < dmax && wy - d - 1 >= 0) {
                        const int y = wy - d - 1;
                        if (depth_memo && (y & 7) == 7) {
                            if (JcCell* jcc = jc_cell(wx >> 3, y >> 3)) {
                                if (jcc->walk_stamp != jc_stamp_) {
                                    const int cx = wx >> 3;
                                    jc_chain_.clear();
                                    int yy = y >> 3;
                                    JcCell base;
                                    base.kind = 2;
                                    for (; yy >= 0; yy--) {
                                        JcCell* q = jc_cell(cx, yy);
                                        if (q->walk_stamp == jc_stamp_) {
                                            base = *q;
                                            break;
                                        }
                                        const int ee = wide.entry(cx, yy);
                                        int kind = -1;
                                        if (tile_wet(ee) && !tile_all_wet(ee) && (spikes_old || tile_open(ee))) kind = 0;
                                        else if (!tile_wet(ee) && gap(cx, yy)) kind = -1;
                                        else if (!tile_wet(ee)) kind = 1;
                                        if (kind >= 0) {
                                            q->walk_stamp = jc_stamp_, q->j = 0, q->kind = int8_t(kind), q->ee = kind == 1 ? ee : -1;
                                            base = *q;
                                            break;
                                        }
                                        jc_chain_.push_back(yy);
                                    }
                                    for (size_t i = jc_chain_.size(); i-- > 0;) {
                                        JcCell* q = jc_cell(cx, jc_chain_[i]);
                                        if (base.j + 1 >= 30) q->j = 30, q->kind = 2, q->ee = -1;
                                        else q->j = int8_t(base.j + 1), q->kind = base.kind, q->ee = base.ee;
                                        q->walk_stamp = jc_stamp_;
                                        base = *q;
                                    }
                                }
                                d += 8 * jcc->j;
                                const int ee = jcc->ee;
                                if (jcc->kind == 1 && (ee < 0 || ((ee & 0x8000) && (l0.cram[tpw(ee, wx & 7, 7) | ((ee & 0x800) ? 16 : 0)] & 63) != (l0.cram[dom] & 63))))
                                    d = dmax;
                                break;
                            }
                        }
                        if (depth_memo && d > 0) {
                            d = wy & 7;
                            continue;
                        }
                        const int ee = wide.entry(wx >> 3, y >> 3);
                        if (lake_ok && tile_wet(ee) && !tile_all_wet(ee) && (spikes_old || tile_open(ee))) break;
                        if (!tile_wet(ee) && gap(wx >> 3, y >> 3)) {
                            d += (y & 7) == 7 && lake_ok ? 8 : 1;
                            continue;
                        }
                        if (!tile_wet(ee)) {
                            if (ee < 0 || (bands_old ? (l0.cram[tpw(ee, wx & 7, y & 7) | ((ee & 0x800) ? 16 : 0)] & 63) != (l0.cram[dom] & 63)
                                                     : (ee & 0x8000) && (l0.cram[tpw(ee, wx & 7, y & 7) | ((ee & 0x800) ? 16 : 0)] & 63) != (l0.cram[dom] & 63)))
                                d = dmax;
                            break;
                        }
                        d += (y & 7) == 7 && lake_ok ? 8 : 1;
                    }
                    static const bool pocket_old = getenv("AK_JC_POCKET_OLD") != nullptr;
                    if (lake_ok && d >= dmax && !pocket_old && !bands_old) {
                        auto col = [&](int cx, int cy) -> int {
                            const int64_t key = (int64_t(cx) << 32) ^ uint32_t(cy);
                            if (auto it = jc_col_.find(key); it != jc_col_.end()) return it->second;
                            int n = 0, r = -1;
                            if (tile_wet(wide.entry(cx, cy)) || gap(cx, cy))
                                for (int yy = cy - 1; yy >= 0 && n < 30; yy--) {
                                    const int ee = wide.entry(cx, yy);
                                    if (!tile_wet(ee) && gap(cx, yy)) { n++; continue; }
                                    if (tile_wet(ee) && !tile_all_wet(ee) && (spikes_old || tile_open(ee))) { r = n; break; }
                                    if (!tile_wet(ee)) {
                                        if (ee >= 0 && !(ee & 0x8000)) r = n;
                                        break;
                                    }
                                    n++;
                                }
                            jc_col_.emplace(key, r);
                            return r;
                        };
                        const int cx = wx >> 3, cy = wy >> 3;
                        JcCell* jcc = jc_depth_on ? jc_cell(cx, cy) : nullptr;
                        if (jcc && jcc->pocket_stamp == jc_stamp_) {
                            if (jcc->pocket >= 0) d = (wy & 7) + 8 * jcc->pocket;
                        } else {
                            int found = -1;
                            for (int k = 1; k <= 48; k++) {
                                const int nl = col(cx - k, cy), nr = col(cx + k, cy);
                                const int n = nl >= 0 && nr >= 0 ? std::min(nl, nr) : std::max(nl, nr);
                                if (n >= 0) {
                                    d = (wy & 7) + 8 * n;
                                    found = n;
                                    break;
                                }
                            }
                            if (jcc) jcc->pocket_stamp = jc_stamp_, jcc->pocket = int8_t(found);
                        }
                    }
                    if (lake_ok) {
                        const ArtPack::Layer& L = lake->layers[0];
                        const int cy = std::min(L.h - 1, std::max(0, d + 16 - L.top));
                        int lx;
                        if (castle_perf_old) lx = ((wx % L.w) + L.w) % L.w;
                        else if ((lx = wx % L.w) < 0) lx += L.w;
                        rgb = L.px[size_t(cy) * L.w + size_t(lx)] & 0xffffff;
                        static const bool pool_specks = getenv("AK_JC_POOL_SPECKS_OLD") == nullptr;
                        int dc = c;
                        bool pdot = false;
                        if ((pool_specks && !dot && (e & 0x1ff) >= 0x45 && (e & 0x1ff) <= 0x4c) || in_gap) {
                            const int lt = 0x78 + ((wx >> 3) & 1) + 2 * ((wy >> 3) & 1);
                            if (tpw(lt, wx & 7, wy & 7) == 11) {
                                pdot = true, dc = ls.cram[11] & 63;
                                if (pinf) pinf->jcd = true;
                            }
                        }
                        if (dot || pdot) {
                            const uint32_t g = rgb_of(uint8_t(dc));
                            auto mix = [&](int sh) {
                                const int w = (rgb >> sh) & 255, t = 255 + ((int((g >> sh) & 255) - 255) / 4);
                                return uint32_t(w + (t - w) * 9 / 20) << sh;
                            };
                            rgb = mix(16) | mix(8) | mix(0);
                        }
                    } else
                    rgb = d < 14 ? 0x34ceffu : d < 22 ? 0x0090ffu : 0x0057ceu;
                    jc_water = true, fill_px = false;
                    if (pinf) pinf->fill = 0, pinf->slow = !jc_keep, pinf->jcw = jc_keep;
                    if (S > 1) {
                        const size_t i = size_t(o - f.canvas);
                        for (int sy = 0; sy < S; sy++)
                            for (int sx = 0; sx < S; sx++) hi_px(i, sx, sy) = 0xff000000u | rgb;
                        hi_set_[i] = 1;
                    }
                }
            }
            uint8_t a = kPxContent;
            if ((e & 0x1000) && ci) a |= kPxHigh;
            const bool kept = !keep_bg.empty() && !wide_px && wx >= 0 && wx < sms::kWidth && wy >= 0 &&
                              wy < sms::kHeight && keep_bg[size_t(wy) * sms::kWidth + wx];
            bool jk_far = false, jk_keep = false;
            if (art && st_now == 9 && jk_ready_ >= 10 && !wide_px) {
                const int k = (e & 0x1ff) * 2 + ((e & 0x800) ? 1 : 0);
                if (!jk_state[k]) {
                    int black = 0, white = 0, other = 0, n0 = 0;
                    uint8_t first = 0xff, second = 0xff;
                    bool two = true;
                    bool plain = true;
                    for (int qy = 0; qy < 8; qy++)
                        for (int qx = 0; qx < 8; qx++) {
                            const uint8_t c = ls.cram[tpv(uint16_t(e & 0x1ff), qx, qy) | ((e & 0x800) ? 16 : 0)] & 63;
                            if (first == 0xff) first = c;
                            if (c != first) plain = false;
                            if (c != 0 && second == 0xff) second = c;
                            if (c != 0 && c != second) two = false;
                            if (c == 0) black++;
                            else if (c == 0x3f) white++;
                            else other++;
                            n0++;
                        }
                    const bool bluish = ((first >> 4) & 3) > (first & 3) && ((first >> 4) & 3) > ((first >> 2) & 3);
                    jk_state[k] = (plain && bluish && !art->fill(first, level_now)) ? 1 : (other == 0 && black && white) ? 2 : (two && black && second != 0xff) ? 4 : 3;
                    (void)n0;
                }
                const uint8_t c = ls.cram[pi] & 63;
                jk_far = jk_state[k] == 1 || (jk_state[k] == 2 && c == 0);
                if (jk_state[k] == 4 && c == 0) jk_keep = true;
            }
            const bool shop_bar = real_shop && !wide_px && rgb0 == far_rgb && wy >= shop_floor && wy < sms::kHeight;
            if (shop_bar) rgb = 0;
            const bool lf2_water = lf2_crash && (ls.cram[pi] & 63) == 0x38 && !cloud_px;
            if (((rgb0 == far_rgb && !kept && !shop_bar && !split_drawn) || cloud_px || both_far || jk_far || lf2_water || pit_px) && !jk_keep && !jc_water) a |= kPxFar;
            else if (fill_px) a |= kPxFill;
            else if (kept && real_shop) a |= kPxFill;
            if (wide_px) a |= kPxWide;
            if ((alt_px || lf2_water || pit_px) && !jc_water) a |= kPxAlt;
            static const bool pool_shadow_old = getenv("AK_JC_POOL_SHADOW_OLD") != nullptr;
            if (!pool_shadow_old && art && level_now == 16) {
                if (pit_px && (a & kPxFar) && (a & kPxAlt)) a |= kPxFill;
                else if (fade_px && (a & kPxFill) && !(a & (kPxFar | kPxAlt))) a |= kPxFar;
            }
            if (in_panel) a |= kPxNoCast;
            if (e & 0x8000) a |= kPxSolid;
            if (art && !(a & kPxFar) && is_bag(e)) a |= kPxNoCast | kPxSolid;
            if (art && !jk_far && !wide_px && !(a & kPxFar) &&
                ((box_up && (e & 0xff00) == 0x1000 && (e & 0xff) >= 0xb0 && (e & 0xff) <= 0xef) || jk_keep || shop_bar ||
                 (real_shop && !wide_px && wy >= shop_floor && wy < sms::kHeight && (e & 0x1ff) >= 0xb0 && (e & 0x1ff) <= 0xef)) &&
                !no_box_mark)
                a = uint8_t((a & kPxHigh) | kPxContent | kPxNoCast | kPxAlt);
            *o = (uint32_t(a) << 24) | rgb;
            if (art && !in_panel && (st_raw & 0x0f) >= 7 && !intro_map) {
                const int vk = (e & 0x1ff) * 2 + ((e & 0x800) ? 1 : 0);
                if (!veil_state[vk]) {
                    const uint8_t bgc = l0.cram[dom] & 63;
                    uint8_t other = 0xff;
                    bool ok = true;
                    int alt = 0;
                    for (int qy = 0; qy < 8 && ok; qy++)
                        for (int qx = 0; qx < 8 && ok; qx++) {
                            const uint8_t c = l0.cram[tpw(uint16_t(e & 0x1ff), qx, qy) | ((e & 0x800) ? 16 : 0)] & 63;
                            if (c != bgc) {
                                if (other == 0xff) other = c;
                                else if (c != other) ok = false;
                            }
                            if (qx > 0) {
                                const uint8_t cl = l0.cram[tpw(uint16_t(e & 0x1ff), qx - 1, qy) | ((e & 0x800) ? 16 : 0)] & 63;
                                alt += cl != c;
                            }
                        }
                    const int lum = other == 0xff ? 0 : (other & 3) + ((other >> 2) & 3) + ((other >> 4) & 3);
                    veil_state[vk] = ok && other != 0xff && alt >= 40 && lum >= 6 ? 1 : 2;
                    veil_col[vk] = other;
                }
                if (veil_state[vk] == 1) {
                    const int pal = (e & 0x800) ? 16 : 0;
                    auto col_at = [&](int qx, int qy) {
                        qx = std::clamp(qx, 0, 7);
                        return l0.cram[tpw(uint16_t(e & 0x1ff), qx, qy) | pal] & 63;
                    };
                    int flips = 0;
                    for (int qx = 1; qx < 8; qx++) flips += col_at(qx, py) != col_at(qx - 1, py);
                    const int lc = veil_col[vk];
                    auto lit = [&](int qx, int qy) { return col_at(qx & 7, qy) == lc; };
                    const bool crest = lit(px, py) && (lit(px + 7, py) || lit(px + 1, py));
                    int low = -1;
                    for (int qy = 0; qy < 8; qy++)
                        if (lit(px, qy) && (lit(px + 7, qy) || lit(px + 1, qy))) low = qy;
                    if (crest) {
                        if (pinf) pinf->fill = 0;
                        a = uint8_t(a & ~(kPxFill | kPxAlt | kPxFar));
                        *o = (uint32_t(a) << 24) | rgb_of(veil_col[vk]);
                    } else if (flips >= 6 || py < low) {
                        if (pinf) pinf->fill = 0;
                        a = uint8_t((a & ~(kPxFill | kPxAlt)) | kPxFar | kPxNoCast | kPxSolid);
                        *o = (uint32_t(a) << 24) | rgb_of(veil_col[vk]);
                    }
                }
            }
        };
        uint32_t row_pal_id = 0;
        uint8_t rp[65];
        if (pc_on) {
            memcpy(rp, ls.cram, 32), memcpy(rp + 32, l0.cram, 32), rp[64] = ls.cram[dom];
            size_t q = 0;
            while (q < put_pals_.size() && memcmp(put_pals_[q].c, rp, 65)) q++;
            if (q == put_pals_.size()) {
                if (put_pals_.size() >= 16) put_pals_.erase(put_pals_.begin());
                put_pals_.push_back({++put_pal_next_, {}});
                memcpy(put_pals_.back().c, rp, 65);
                q = put_pals_.size() - 1;
            }
            row_pal_id = put_pals_[q].id;
        }
        auto tile_key = [&](const PutSlot& sl, uint8_t* key) -> size_t {
            memset(key, 0, 64);
            memcpy(key, &sl.k.e, 2), memcpy(key + 2, &sl.k.ver, 4), key[6] = sl.k.py, key[7] = sl.k.flags;
            memcpy(key + 8, &sl.k.wt_mask, 4), memcpy(key + 12, &sl.k.room, 8), memcpy(key + 20, &sl.variant, 4);
            memcpy(key + 24, sl.pal, 36);
            uint32_t h = 2166136261u;
            memcpy(key + 60, &sl.k.colours, 4);
            for (int i = 0; i < 64; i += 4) {
                uint32_t w;
                memcpy(&w, key + i, 4);
                h = (h ^ w) * 16777619u;
            }
            return size_t((h ^ (h >> 15)) & (put_tiles_.size() - 1));
        };
        auto tile_take = [&](PutSlot& sl) {
            uint8_t key[64];
            const PutTile& t = put_tiles_[tile_key(sl, key)];
            if (t.gen != put_gen_ || memcmp(t.key, key, 64) || (t.fill_mode == 2 && t.fill_wy != sl.row_wy)) return;
            sl.valid = t.valid, sl.slow = t.slow, sl.water = t.water, sl.fill = t.fill, sl.fill_mode = t.fill_mode;
            sl.fill_pi = t.fill_pi, sl.fill_ly = t.fill_ly, sl.fill_wt = t.fill_wt, sl.fill_layer = t.fill_layer;
            memcpy(sl.v, t.v, sizeof sl.v);
        };
        auto tile_keep = [&](const PutSlot& sl) {
            if (sl.variant < 0 || sl.valid != 0xff) return;
            uint8_t key[64];
            PutTile& t = put_tiles_[tile_key(sl, key)];
            memcpy(t.key, key, 64), t.gen = put_gen_, t.fill_wy = sl.row_wy;
            t.valid = sl.valid, t.slow = sl.slow, t.water = sl.water, t.fill = sl.fill, t.fill_mode = sl.fill_mode;
            t.fill_pi = sl.fill_pi, t.fill_ly = sl.fill_ly, t.fill_wt = sl.fill_wt, t.fill_layer = sl.fill_layer;
            memcpy(t.v, sl.v, sizeof t.v);
        };
        int wt_wy = 1 << 30;
        uint32_t wt_mask = 0;
        uint32_t wt_use = 0;
        if (pc_on && fills)
            for (int i = 0; i < 32; i++)
                if (big_colour[i] && (i & 15) && (ls.cram[i] & 63) != (l0.cram[dom] & 63) && !art->fill(ls.cram[i], level_now))
                    wt_use |= 1u << i;
        struct PalDiff {
            uint32_t id;
            uint16_t d[2];
            bool dom;
        };
        PalDiff pdiffs[16];
        int npdiff = 0;
        auto pal_diff = [&](uint32_t id) -> const PalDiff* {
            for (int q = 0; q < npdiff; q++)
                if (pdiffs[q].id == id) return &pdiffs[q];
            const PutPal* pp = nullptr;
            for (const PutPal& x : put_pals_)
                if (x.id == id) pp = &x;
            if (!pp || npdiff >= 16) return nullptr;
            PalDiff& d = pdiffs[npdiff++];
            d.id = id, d.d[0] = d.d[1] = 0, d.dom = pp->c[64] != rp[64];
            for (int i = 0; i < 32; i++)
                if (pp->c[i] != rp[i] || pp->c[32 + i] != rp[32 + i]) d.d[i >> 4] |= uint16_t(1u << (i & 15));
            return &d;
        };
        auto pal_only = [&](PutSlot& sl, uint16_t e, uint32_t use) -> bool {
            if (jc_keep && sl.jcw) return false;
            const PalDiff* pd = pal_diff(sl.k.pal_id);
            if (!pd || pd->dom || (pd->d[(e & 0x800) ? 1 : 0] & use)) return false;
            sl.k.pal_id = row_pal_id;
            return true;
        };
        PutSlot* last_sl = nullptr;
        int last_e = -1, last_py = 0, last_wy = 0, last_wxb = 0, last_cell = 0;
        bool last_wide = false;
        int last_srcx = -1;
        auto slot_for = [&](uint16_t e, int px, int py, bool wide_px, int wx, int wy, int srcx = -1) -> PutSlot& {
            const int cell = wide_px ? src_cell : -1;
            const int wxb = srcx >= 0 ? (wx & ~7) : wx - px;
            if (last_sl && e == last_e && py == last_py && wy == last_wy && wxb == last_wxb && cell == last_cell && wide_px == last_wide &&
                srcx == last_srcx)
                return *last_sl;
            const bool held = wide_px && held_tiles;
            const int scr_y = wy - wide.cam_y;
            const uint32_t spare = srcx >= 0 ? 0x100u | uint32_t(srcx) : 0;
            const size_t si = size_t(wy & 255) << put_cols_log2_ | size_t((wxb >> 3) & ((1 << (put_cols_log2_ - 1)) - 1)) |
                              size_t(wide_px && srcx < 0) << (put_cols_log2_ - 1);
            {
                PutSlot& sl = put_slots_[si];
                const PutKey& sk = sl.k;
                if (sl.gen == put_gen_ && (!sl.jcw || sl.jcg == jc_gen_) && sk.e == e && sk.wy == wy && sk.wxb == wxb && sk.py == uint8_t(py) &&
                    sk.pal_id == row_pal_id && sk.src_cell == cell && sk.spare == spare &&
                    sk.ver == pat_ver_[held ? 1 : 0][e & 0x1ff] &&
                    sk.flags == uint8_t(wide_px | held << 1 | (scr_y >= f.water_y) << 2 | (scr_y < f.water_y + 8) << 3)) {
                    if (wy != wt_wy) {
                        wt_wy = wy, wt_mask = 0;
                        for (int i = 0; i < 32; i++)
                            if (((wt_use >> i) & 1) && water_top[i] < 1 << 20 && wy >= water_top[i]) wt_mask |= 1u << i;
                    }
                    const uint32_t use = held_tiles ? 0xffffu : pat_used_[held ? 1 : 0][e & 0x1ff];
                    if (sk.wt_mask == ((wt_mask >> ((e & 0x800) ? 16 : 0)) & use) && sk.colours == colour_bits(e, use) &&
                        sk.room == (rooms ? room_bits(wx, wy) : 0)) {
                        if (sl.checked != put_frame_) {
                            sl.checked = put_frame_;
                            sl.now_slow = (art_tiles && kelp_tile(e)) ||
                                          (wide_px && src_cell >= 0 && memcmp(src_pat, wing_vram + (e & 0x1ff) * 32, 32));
                        }
                        last_sl = &sl, last_e = e, last_py = py, last_wy = wy, last_wxb = wxb, last_cell = cell, last_wide = wide_px, last_srcx = srcx;
                        return sl;
                    }
                }
            }
            PutKey k;
            k.wy = wy, k.wxb = wxb, k.src_cell = wide_px ? src_cell : -1;
            k.spare = spare;
            k.ver = pat_ver_[held ? 1 : 0][e & 0x1ff];
            k.e = e, k.py = uint8_t(py);
            k.pal_id = row_pal_id;
            auto masked_pal = [&](uint8_t* out) {
                const int half = (e & 0x800) ? 16 : 0;
                const uint8_t* mb = held_tiles ? kAllBytes : &pat_mask_[held ? 1 : 0][size_t(e & 0x1ff) * 16];
                uint64_t m[2], v[4];
                memcpy(m, mb, 16);
                memcpy(v, ls.cram + half, 16);
                memcpy(v + 2, l0.cram + half, 16);
                v[0] &= m[0], v[1] &= m[1], v[2] &= m[0], v[3] &= m[1];
                memcpy(out, v, 32);
                out[32] = ls.cram[dom];
            };
            k.flags = uint8_t(wide_px | held << 1 | (scr_y >= f.water_y) << 2 | (scr_y < f.water_y + 8) << 3);
            if (wy != wt_wy) {
                wt_wy = wy, wt_mask = 0;
                for (int i = 0; i < 32; i++)
                    if (((wt_use >> i) & 1) && water_top[i] < 1 << 20 && wy >= water_top[i]) wt_mask |= 1u << i;
            }
            k.wt_mask = (wt_mask >> ((e & 0x800) ? 16 : 0)) & (held_tiles ? 0xffffu : pat_used_[held ? 1 : 0][e & 0x1ff]);
            k.colours = colour_bits(e, held_tiles ? 0xffffu : pat_used_[held ? 1 : 0][e & 0x1ff]);
            k.room = rooms ? room_bits(wx, wy) : 0;
            PutSlot& sl = put_slots_[si];
            if (sl.gen != put_gen_ || !(sl.k == k) || (sl.jcw && sl.jcg != jc_gen_)) {
                uint8_t pal[36] = {};
                const uint32_t had = sl.k.pal_id;
                sl.k.pal_id = k.pal_id;
                bool reset = sl.gen != put_gen_ || !(sl.k == k) || (sl.jcw && sl.jcg != jc_gen_), pal_made = false;
                const bool key_moved = reset;
                if (!reset && jc_keep && sl.jcw) {
                    const PalDiff* pd = pal_diff(had);
                    if (!pd || pd->dom || (sl.jcd && (pd->d[0] & (1u << 11)))) reset = true;
                }
                if (!reset) {
                    const PalDiff* pd = pal_diff(had);
                    if (pd) {
                        const uint16_t use = held_tiles ? 0xffffu : pat_used_[held ? 1 : 0][e & 0x1ff];
                        reset = pd->dom || (pd->d[(e & 0x800) ? 1 : 0] & use);
                    } else {
                        masked_pal(pal), pal_made = true;
                        reset = memcmp(sl.pal, pal, sizeof pal) != 0;
                    }
                }
                bool from_alt = false;
                if (reset && !key_moved) {
                    using Alt = PutSlot::Alt;
                    auto save = [&](Alt& a, uint32_t id) {
                        a.pal_id = id;
                        memcpy(a.pal, sl.pal, sizeof a.pal);
                        a.valid = sl.valid, a.slow = sl.slow, a.water = sl.water, a.fill = sl.fill, a.fill_mode = sl.fill_mode;
                        a.fill_pi = sl.fill_pi, a.fill_ly = sl.fill_ly, a.fill_wt = sl.fill_wt, a.fill_layer = sl.fill_layer;
                        a.jcw = sl.jcw, a.jcg = sl.jcg, a.jcd = sl.jcd;
                        memcpy(a.v, sl.v, sizeof a.v);
                    };
                    int hit = -1;
                    for (int q = 0; q < 2; q++)
                        if (sl.alt[q].pal_id != 0 && sl.alt[q].pal_id == k.pal_id && (!sl.alt[q].jcw || sl.alt[q].jcg == jc_gen_)) hit = q;
                    if (hit < 0 && jc_keep)
                        for (int q = 0; q < 2 && hit < 0; q++) {
                            const PutSlot::Alt& a = sl.alt[q];
                            if (a.pal_id == 0 || (a.jcw && a.jcg != jc_gen_)) continue;
                            const PalDiff* pd = pal_diff(a.pal_id);
                            if (!pd || pd->dom) continue;
                            const uint16_t use = held_tiles ? 0xffffu : pat_used_[held ? 1 : 0][e & 0x1ff];
                            if ((pd->d[(e & 0x800) ? 1 : 0] & use) || (a.jcd && (pd->d[0] & (1u << 11)))) continue;
                            hit = q;
                        }
                    if (hit >= 0) {
                        Alt back = sl.alt[hit];
                        save(sl.alt[hit], had);
                        memcpy(sl.pal, back.pal, sizeof sl.pal);
                        sl.valid = back.valid, sl.slow = back.slow, sl.water = back.water, sl.fill = back.fill;
                        sl.fill_mode = back.fill_mode, sl.fill_pi = back.fill_pi, sl.fill_ly = back.fill_ly;
                        sl.fill_wt = back.fill_wt, sl.fill_layer = back.fill_layer;
                        sl.jcw = back.jcw, sl.jcg = back.jcg, sl.jcd = back.jcd;
                        memcpy(sl.v, back.v, sizeof sl.v);
                        from_alt = true;
                    } else {
                        save(sl.alt[sl.alt_next], had);
                        sl.alt_next ^= 1;
                    }
                } else if (reset) {
                    sl.alt[0].pal_id = sl.alt[1].pal_id = 0;
                }
                if (reset && !from_alt) {
                    if (!pal_made) masked_pal(pal);
                    sl.k = k, sl.gen = put_gen_, sl.checked = 0;
                    memcpy(sl.pal, pal, sizeof pal);
                    sl.valid = sl.slow = sl.water = sl.fill = sl.jcw = sl.jcd = 0, sl.fill_layer = nullptr;
                    sl.row_wy = wy;
                    sl.variant = 0;
                    if (srcx >= 0 || (jc_keep && jc_tile_wet(e))) sl.variant = -1;
                    else if (art_tiles) {
                        const ArtPack::Entry& r = bg_tile(e & 0x1ff, (e & 0x800) ? 1 : 0, wide_px);
                        if (r.material) sl.variant = -1;
                        else if (r.px && r.variants > 1)
                            sl.variant = (k.wxb & 7) == 0 && k.wxb >= 0 ? int32_t(art->variant(r, k.wxb, wy)) : -1;
                    }
                    if (sl.variant >= 0) tile_take(sl);
                }
                (void)had;
            }
            if (sl.checked != put_frame_) {
                sl.checked = put_frame_;
                sl.now_slow = (art_tiles && kelp_tile(e)) ||
                              (wide_px && src_cell >= 0 && memcmp(src_pat, wing_vram + (e & 0x1ff) * 32, 32));
            }
            last_sl = &sl, last_e = e, last_py = py, last_wy = wy, last_wxb = wxb, last_cell = cell, last_wide = wide_px, last_srcx = srcx;
            return sl;
        };
        auto put_kept = [&](PutSlot& sl, uint32_t* o, uint16_t e, int px, int py, bool wide_px, int wx, int wy, int idx) {
            const uint8_t bit = uint8_t(1u << idx);
            if (sl.now_slow || (sl.slow & bit)) return put(o, e, px, py, wide_px, wx, wy);
            if (jc_gap_on && jc_tile_blank(e) && jc_gap(wx >> 3, wy >> 3)) return put(o, e, px, py, wide_px, wx, wy);
            const size_t i = size_t(o - f.canvas);
            if (sl.valid & bit) {
                uint32_t v = sl.v[idx];
                if (sl.fill & bit) {
                    if (sl.fill_mode == 2 && water_top[sl.fill_pi] != sl.fill_wt) return put(o, e, px, py, wide_px, wx, wy);
                    const ArtPack::Layer& L = *sl.fill_layer;
                    int ly2 = sl.fill_ly;
                    if (sl.fill_mode == 1) {
                        const int cy2 = int(i / kCanvasW) - kVMargin - L.top;
                        ly2 = cy2 < 0 ? 0 : cy2 >= L.h ? L.h - 1 : cy2;
                    }
                    v = (v & 0xff000000u) | (L.px[size_t(ly2) * L.w + size_t(int(i % kCanvasW) % L.w)] & 0xffffff);
                }
                *o = v;
                if (sl.water & bit) water_[i] = 1;
                return;
            }
            PutInfo pinf;
            put(o, e, px, py, wide_px, wx, wy, &pinf);
            if (pinf.slow) {
                sl.slow |= bit;
                return;
            }
            if (pinf.fill) {
                if (sl.fill && (sl.fill_layer != pinf.L || sl.fill_mode != pinf.fill || (pinf.fill == 2 && sl.fill_ly != pinf.ly2))) {
                    sl.slow |= bit;
                    return;
                }
                if (pinf.fill == 2 && sl.fill && water_top[pinf.pi] != sl.fill_wt) {
                    sl.slow |= bit;
                    return;
                }
                sl.fill |= bit, sl.fill_layer = pinf.L, sl.fill_mode = pinf.fill, sl.fill_ly = int16_t(pinf.ly2);
                sl.fill_pi = uint8_t(pinf.pi), sl.fill_wt = water_top[pinf.pi];
            }
            sl.v[idx] = *o;
            if (pinf.water) sl.water |= bit;
            if (pinf.jcw) sl.jcw |= bit, sl.jcg = jc_gen_;
            if (pinf.jcd) sl.jcd |= bit;
            sl.valid |= bit;
            if (sl.valid == 0xff) tile_keep(sl);
        };
        auto putc = [&](uint32_t* o, uint16_t e, int px, int py, bool wide_px, int wx, int wy) {
            if (!pc_on) return put(o, e, px, py, wide_px, wx, wy);
            if (wide_px && ((wx - px) & 7)) return put_kept(slot_for(e, px, py, true, wx, wy, px), o, e, px, py, true, wx, wy, wx & 7);
            put_kept(slot_for(e, px, py, wide_px, wx, wy), o, e, px, py, wide_px, wx, wy, px);
        };
        auto copy_kept = [&](const PutSlot& sl, uint32_t* o, int px0, int n) __attribute__((always_inline)) {
            if (n == 8) memcpy(o, sl.v, 32);
            else
                for (int k = 0; k < n; k++) o[k] = sl.v[px0 + k];
            if (sl.water) {
                const size_t i0 = size_t(o - f.canvas);
                for (int k = 0; k < n; k++)
                    if ((sl.water >> (px0 + k)) & 1) water_[i0 + size_t(k)] = 1;
            }
            if (sl.fill) {
                const ArtPack::Layer& L = *sl.fill_layer;
                const size_t i0 = size_t(o - f.canvas);
                int ly2 = sl.fill_ly;
                if (sl.fill_mode == 1) {
                    const int cy2 = int(i0 / kCanvasW) - kVMargin - L.top;
                    ly2 = cy2 < 0 ? 0 : cy2 >= L.h ? L.h - 1 : cy2;
                }
                const uint32_t* lrow = &L.px[size_t(ly2) * L.w];
                const int cx0 = int(i0 % kCanvasW);
                for (int k = 0; k < n; k++)
                    if ((sl.fill >> (px0 + k)) & 1) o[k] = (o[k] & 0xff000000u) | (lrow[(cx0 + k) % L.w] & 0xffffff);
            }
        };
        auto run_kept = [&](uint32_t* o, uint16_t e, int px0, int n, int py, bool wide_px, int wx0, int wy)
            __attribute__((always_inline)) -> bool {
            const bool held = wide_px && held_tiles;
            const int cell = wide_px ? src_cell : -1;
            const int wxb = wx0 - px0;
            PutSlot& sl = put_slots_[size_t(wy & 255) << put_cols_log2_ | size_t((wxb >> 3) & ((1 << (put_cols_log2_ - 1)) - 1)) |
                                     size_t(wide_px) << (put_cols_log2_ - 1)];
            const PutKey& sk = sl.k;
            if (sl.gen != put_gen_ || (sl.jcw && sl.jcg != jc_gen_) || sk.e != e || sk.wy != wy || sk.wxb != wxb || sk.py != uint8_t(py) ||
                sk.src_cell != cell || sk.spare != 0 || sk.ver != pat_ver_[held ? 1 : 0][e & 0x1ff])
                return false;
            const bool pal_other = sk.pal_id != row_pal_id;
            if (pal_other && pal_fast_old) return false;
            const int scr_y = wy - wide.cam_y;
            if (sk.flags != uint8_t(wide_px | held << 1 | (scr_y >= f.water_y) << 2 | (scr_y < f.water_y + 8) << 3)) return false;
            if (wy != wt_wy) {
                wt_wy = wy, wt_mask = 0;
                for (int i = 0; i < 32; i++)
                    if (((wt_use >> i) & 1) && water_top[i] < 1 << 20 && wy >= water_top[i]) wt_mask |= 1u << i;
            }
            const uint32_t use = held_tiles ? 0xffffu : pat_used_[held ? 1 : 0][e & 0x1ff];
            if (sk.wt_mask != ((wt_mask >> ((e & 0x800) ? 16 : 0)) & use) || sk.colours != colour_bits(e, use) ||
                sk.room != (rooms ? room_bits(wx0, wy) : 0))
                return false;
            if (pal_other && !pal_only(sl, e, use)) return false;
            if (sl.checked != put_frame_) {
                sl.checked = put_frame_;
                sl.now_slow = (art_tiles && kelp_tile(e)) ||
                              (wide_px && src_cell >= 0 && memcmp(src_pat, wing_vram + (e & 0x1ff) * 32, 32));
            }
            if (sl.valid != 0xff || sl.now_slow || sl.slow || (sl.fill_mode == 2 && water_top[sl.fill_pi] != sl.fill_wt))
                return false;
            copy_kept(sl, o, px0, n);
            return true;
        };
        auto put_run = [&](uint32_t* o, uint16_t e, int px0, int n, int py, bool wide_px, int wx0, int wy) {
            PutSlot& sl = slot_for(e, px0, py, wide_px, wx0, wy);
            if (jc_gap_on && jc_tile_blank(e) && jc_gap(wx0 >> 3, wy >> 3)) {
                for (int k = 0; k < n; k++) put(o + k, e, px0 + k, py, wide_px, wx0 + k, wy);
                return;
            }
            if (sl.valid == 0xff && !sl.now_slow && !sl.slow && !(sl.fill_mode == 2 && water_top[sl.fill_pi] != sl.fill_wt)) {
                copy_kept(sl, o, px0, n);
                return;
            }
            for (int k = 0; k < n; k++) put_kept(sl, o + k, e, px0 + k, py, wide_px, wx0 + k, wy, px0 + k);
        };
        auto wall_shape = [&](uint32_t* o) {
            if (!(wall_cut | wall_rim)) return;
            auto dark = [](uint32_t c) {
                const auto ch = [&](int sh) { return uint32_t(float((c >> sh) & 0xff) * rim_k + 0.5f) << sh; };
                return ch(16) | ch(8) | ch(0);
            };
            if (S > 1) {
                const size_t i = size_t(o - f.canvas);
                if (!hi_set_[i]) {
                    for (int sy = 0; sy < S; sy++)
                        for (int sx = 0; sx < S; sx++) hi_px(i, sx, sy) = 0xff000000u | (*o & 0xffffff);
                    hi_set_[i] = 1;
                }
                for (int sy = 0; sy < S; sy++)
                    for (int sx = 0; sx < S; sx++) {
                        uint32_t& h = hi_px(i, sx, sy);
                        const uint32_t bit = 1u << (sy * S + sx);
                        if (wall_cut & bit) h &= 0xffffffu;
                        else if (wall_rim & bit) h = 0xff000000u | dark(h);
                    }
            } else if (wall_rim & 1) {
                *o = (*o & 0xff000000u) | dark(*o);
            }
        };
        int fast_x0 = 1 << 20, fast_x1 = -(1 << 20);
        if (pc_on && inside_y) {
            fast_x0 = masked ? 8 : wrap_w;
            fast_x1 = sms::kWidth;
            if (wide.locked) {
                if (hs != 0) fast_x1 = std::min(fast_x1, sms::kWidth - 8 - ((sms::kWidth - 8 + wide.cam_x) & 7));
                fast_x1 = std::min(fast_x1, stale_x0);
            }
        }
        const bool water_row = water_fill && y >= f.water_y;
        const bool under8 = water8_y < (1 << 20) && y >= water8_y;
        const bool fast_wing = pc_on && wide.locked;
        auto water_tail = [&](uint32_t* o, int n, int x, int wx, int wy) {
            if (water_block[0] >= 0) {
                src_cell = -1;
                put_run(o, uint16_t(water_block[((wy >> 3) & 1) * 2 + ((wx >> 3) & 1)]), wx & 7, n, wy & 7, true, wx, wy);
            } else if (water_tile >= 0) {
                src_cell = -1;
                put_run(o, uint16_t(water_tile), wx & 7, n, wy & 7, true, wx, wy);
            } else {
                const ArtPack::Layer& L = water_fill->layers[0];
                const int cy = wy - (f.water_y + wide.cam_y) + 16 - L.top;
                const int ly2 = cy < 0 ? 0 : cy >= L.h ? L.h - 1 : cy;
                for (int k = 0; k < n; k++) {
                    const int cxk = x + k + kMargin;
                    const uint32_t c = L.px[size_t(ly2) * L.w + size_t(cxk % L.w)] & 0xffffff;
                    o[k] = (uint32_t(kPxContent | (both ? kPxFar | kPxAlt : kPxFill) | kPxWide) << 24) | c;
                }
            }
            for (int k = 0; k < n; k++) water_[size_t(o + k - f.canvas)] = 1;
        };
        const int cx_lo = std::clamp(kMargin + opt.cols_x0, 0, kCanvasW), cx_hi = std::clamp(kMargin + opt.cols_x1, cx_lo, kCanvasW);
        const int y224 = ((y % 224) + 224) % 224;
        if (cx_lo > 0) memset(out, 0, size_t(cx_lo) * 4);
        if (cx_hi < kCanvasW) memset(out + cx_hi, 0, size_t(kCanvasW - cx_hi) * 4);
        for (int cx = cx_lo; cx < cx_hi; cx++) {
            const int x = cx - kMargin;
            uint32_t* o = out + cx;
            const bool inside_x = x >= 0 && x < sms::kWidth;
            if (x >= fast_x0 && x < fast_x1) {
                const bool col_vs = (ls.reg[0] & 0x80) != 0;
                const bool locked = wide.locked;
                const int cam_x = wide.cam_x, cam_y = wide.cam_y, wline = f.water_y;
                PutSlot* const slots = put_slots_.data();
                const int lg = put_cols_log2_, cmask = (1 << (lg - 1)) - 1;
                const uint32_t gen = put_gen_, frame_no = put_frame_;
                const uint32_t* const ver0 = pat_ver_[0].data();
                const uint16_t* const used0 = pat_used_[0].data();
                int x = cx - kMargin;
                uint32_t* o = out + cx;
                while (true) {
                    const int col = x >> 3;
                    const uint8_t vs = col_vs && col >= 24 ? 0 : ls.vscroll;
                    int row = y224 + vs;
                    if (row >= 224) row -= 224;
                    const int bx = (x - hs) & 255;
                    const int c = bx >> 3;
                    int n = std::min({8 - (bx & 7), fast_x1 - x, cx_hi - cx});
                    if (col_vs && x < 192) n = std::min(n, 192 - x);
                    const uint16_t e = vram[nt + row / 8 * 64 + c * 2] | (vram[nt + row / 8 * 64 + c * 2 + 1] << 8);
                    const int wx0 = locked ? x + cam_x : bx, wy0 = locked ? y + cam_y : row;
                    const int px0 = bx & 7, py = row & 7, wxb = wx0 - px0;
                    PutSlot& sl = slots[size_t(wy0 & 255) << lg | size_t((wxb >> 3) & cmask)];
                    const PutKey& sk = sl.k;
                    bool hit = sl.gen == gen && (!sl.jcw || sl.jcg == jc_gen_) && sk.e == e && sk.wy == wy0 && sk.wxb == wxb && sk.py == uint8_t(py) &&
                               sk.src_cell == -1 && sk.spare == 0 && sk.ver == ver0[e & 0x1ff];
                    const bool pal_other = sk.pal_id != row_pal_id;
                    if (pal_other && pal_fast_old) hit = false;
                    if (hit) {
                        const int scr_y = wy0 - cam_y;
                        hit = sk.flags == uint8_t((scr_y >= wline) << 2 | (scr_y < wline + 8) << 3);
                    }
                    if (hit) {
                        if (wy0 != wt_wy) {
                            wt_wy = wy0, wt_mask = 0;
                            for (int i = 0; i < 32; i++)
                                if (((wt_use >> i) & 1) && water_top[i] < 1 << 20 && wy0 >= water_top[i]) wt_mask |= 1u << i;
                        }
                        const uint32_t use = held_tiles ? 0xffffu : used0[e & 0x1ff];
                        hit = sk.wt_mask == ((wt_mask >> ((e & 0x800) ? 16 : 0)) & use) && sk.colours == colour_bits(e, use) &&
                              sk.room == (rooms ? room_bits(wx0, wy0) : 0);
                        if (hit && pal_other) hit = pal_only(sl, e, use);
                    }
                    if (hit) {
                        if (sl.checked != frame_no) sl.checked = frame_no, sl.now_slow = art_tiles && kelp_tile(e);
                        hit = sl.valid == 0xff && !sl.now_slow && !sl.slow && !(sl.fill_mode == 2 && water_top[sl.fill_pi] != sl.fill_wt);
                    }
                    if (hit && jc_gap_on && jc_tile_blank(e) && jc_gap(wx0 >> 3, wy0 >> 3)) hit = false;
                    if (hit) {
                        copy_kept(sl, o, px0, n);
                    } else {
                        put_run(o, e, px0, n, py, false, wx0, wy0);
                    }
                    cx += n, x += n, o += n;
                    if (!(x < fast_x1 && cx < cx_hi)) break;
                }
                cx--;
                continue;
            }
            if (fast_wing && (!inside_x || !inside_y) &&
                !(rooms && wide.entry(fdiv(x + wide.cam_x, 256) * 32, fdiv(y + wide.cam_y, 192) * 24) < 0) &&
                !(vertical && ((y + wide.cam_y) >> 3) < f.side_row && (x + wide.cam_x < f.room_x0 || x + wide.cam_x >= f.room_x1))) {
                const int wx = x + wide.cam_x, wy = y + wide.cam_y;
                const int e = wide.entry(wx >> 3, wy >> 3);
                int n = std::min(8 - (wx & 7), cx_hi - cx);
                if (inside_y && x < 0) n = std::min(n, -x);
                if (e < 0 && map_w && wx >= 0 && wx + n <= map_w) {
                    if (water_row) water_tail(o, n, x, wx, wy);
                    else std::fill(o, o + n, 0u);
                    cx += n - 1;
                    continue;
                }
                if (e < 0 && !rooms && !shop && map_w && (wx + n - 1 < 0 || wx >= map_w) && !(vertical && (wy >> 3) < f.side_row)) {
                    int sx0, sy0, sx1, sy1;
                    const int g0 = ground_beyond(wx, wy, sx0, sy0);
                    const int g1 = n > 1 ? ground_beyond(wx + n - 1, wy, sx1, sy1) : g0;
                    if (n == 1) sx1 = sx0, sy1 = sy0;
                    if (g0 >= 0 && g1 == g0 && sy1 == sy0 && sx1 - sx0 == n - 1 && (sx0 & 7) == (wx & 7)) {
                        set_src(sx0, sy0);
                        put_run(o, uint16_t(g0), wx & 7, n, sy0 & 7, true, wx, wy);
                        cx += n - 1;
                        continue;
                    }
                    if (g0 < 0 && g1 < 0) {
                        if (water_row) water_tail(o, n, x, wx, wy);
                        else std::fill(o, o + n, 0u);
                        cx += n - 1;
                        continue;
                    }
                    if (g0 >= 0 && g1 == g0 && sy1 == sy0 && sx1 == sx0) {
                        set_src(sx0, sy0);
                        static const bool peti_perf_old = getenv("AK_PETI_PERF_OLD") != nullptr;
                        if (pc_on && !peti_perf_old) {
                            const int spx = sx0 & 7, spy = sy0 & 7;
                            PutSlot* psl = nullptr;
                            for (int k = 0; k < n; k++) {
                                const int wk = wx + k;
                                if (!((wk - spx) & 7)) {
                                    putc(o + k, uint16_t(g0), spx, spy, true, wk, wy);
                                    continue;
                                }
                                if (!psl) psl = &slot_for(uint16_t(g0), spx, spy, true, wk, wy, spx);
                                put_kept(*psl, o + k, uint16_t(g0), spx, spy, true, wk, wy, wk & 7);
                            }
                        } else
                            for (int k = 0; k < n; k++) putc(o + k, uint16_t(g0), sx0 & 7, sy0 & 7, true, wx + k, wy);
                        cx += n - 1;
                        continue;
                    }
                }
                if (e >= 0) {
                    set_src(wx, wy);
                    if (!run_kept(o, uint16_t(e), wx & 7, n, wy & 7, true, wx, wy)) put_run(o, uint16_t(e), wx & 7, n, wy & 7, true, wx, wy);
                    if (!water_row) {
                        if (art) memset(&mapped_[size_t(o - f.canvas)], 1, size_t(n));
                    } else
                        for (int k = 0; k < n; k++) {
                            const size_t i = size_t(o + k - f.canvas);
                            if (((o[k] >> 24) & kPxFar) && !water_[i]) water_tail(o + k, 1, x + k, wx + k, wy);
                            else if (art) mapped_[i] = 1;
                        }
                    cx += n - 1;
                    continue;
                }
            }
            if (!wide.locked && !shop && !inside_x) {
                const int n = x < 0 ? std::min(-x, cx_hi - cx) : cx_hi - cx;
                std::fill(o, o + n, 0u);
                cx += n - 1;
                continue;
            }
            if (pc_on && !wide.locked && !inside_y && inside_x && !(masked && x < 8)) {
                const int col = x >> 3;
                const bool col_vs = (ls.reg[0] & 0x80) != 0;
                const uint8_t vs = col_vs && col >= 24 ? 0 : ls.vscroll;
                const int bx = (x - hs) & 255;
                int n = std::min({8 - (bx & 7), sms::kWidth - x, cx_hi - cx});
                if (col_vs && x < 192) n = std::min(n, 192 - x);
                if (dvs == 0) {
                    std::fill(o, o + n, 0u);
                } else {
                    int row = ((y % 224) + 224) % 224 + vs;
                    if (row >= 224) row -= 224;
                    const int c = bx >> 3;
                    const uint16_t e = vram[nt + row / 8 * 64 + c * 2] | (vram[nt + row / 8 * 64 + c * 2 + 1] << 8);
                    put_run(o, e, bx & 7, n, row & 7, false, bx, row);
                    for (int k = 0; k < n; k++) o[k] &= ~(uint32_t(kPxHigh) << 24);
                }
                cx += n - 1;
                continue;
            }
            const bool hidden = inside_x && (masked ? x < 8 : x < wrap_w);
            if (hidden && inside_y && !wide.locked && opt.fill_left_column && hs == 0) {
                const int col = x >> 3;
                const uint8_t vs = (ls.reg[0] & 0x80) && col >= 24 ? 0 : ls.vscroll;
                int row = ((y % 224) + 224) % 224 + vs;
                if (row >= 224) row -= 224;
                const uint16_t e = vram[nt + row / 8 * 64 + col * 2] | (vram[nt + row / 8 * 64 + col * 2 + 1] << 8);
                if (pc_on) {
                    const int n = std::min(8 - (x & 7), cx_hi - cx);
                    put_run(o, e, x & 7, n, row & 7, false, x, row);
                    cx += n - 1;
                    continue;
                }
                putc(o, e, x & 7, row & 7, false, x, row);
                continue;
            }
            if (hidden && inside_y && opt.arena) {
                const int sx = (x - hs) & 255, col = sx >> 3;
                int row = ((y % 224) + 224) % 224 + ls.vscroll;
                if (row >= 224) row -= 224;
                const uint16_t e = vram[nt + row / 8 * 64 + col * 2] | (vram[nt + row / 8 * 64 + col * 2 + 1] << 8);
                putc(o, e, sx & 7, row & 7, false, x, row);
                continue;
            }
            if (hidden && inside_y && left_map) {
                const int wx = x + wide.cam_x, wy = y + wide.cam_y, mc = wx >> 3, mr = wy >> 3;
                auto map_at = [&](int c2, int r2) {
                    return wide.map && c2 >= 0 && r2 >= 0 && c2 < wide.map->cols && r2 < wide.map->rows ? int(wide.map->at(c2, r2)) : -1;
                };
                int e = map_at(mc, mr);
                if (e == kNoTile) e = -1;
                if (left_ok_y != y) {
                    left_ok_y = y;
                    int row = ((y % 224) + 224) % 224 + ls.vscroll;
                    if (row >= 224) row -= 224;
                    int miss = 0, all = 0;
                    for (int sx = 15; sx < sms::kWidth; sx += 8, all++) {
                        const int bx = (sx - hs) & 255;
                        const uint16_t v = vram[nt + row / 8 * 64 + (bx >> 3) * 2] | (vram[nt + row / 8 * 64 + (bx >> 3) * 2 + 1] << 8);
                        if (map_at((sx + wide.cam_x) >> 3, mr) != int(v)) miss++;
                    }
                    left_ok = miss == 0 || (wide.score >= 0.99f && miss * 2 < all);
                }
                if (!left_ok) e = -1;
                if (e >= 0) {
                    int row = ((y % 224) + 224) % 224 + ls.vscroll;
                    if (row >= 224) row -= 224;
                    const int bx = (x - hs) & 255;
                    putc(o, uint16_t(e), bx & 7, row & 7, false, bx, row);
                    continue;
                }
            }
            const bool run_hidden = hidden && inside_y && shop && !real_shop && !wide.locked && opt.fill_left_column;
            if (hidden && inside_y && !run_hidden && !(wide.locked && opt.fill_left_column)) {
                *o = (uint32_t(kPxContent | kPxFar) << 24) | (art ? rgb_of(l0.cram[16 + (l0.reg[7] & 15)]) : backdrop & 0xffffff);
                continue;
            }
            if (gold_wall && gold_door && x < 0 && shop && !real_shop && !wide.locked && inside_y && x >= kGoldDoorX &&
                x < kGoldDoorX + 32 && y >= kGoldDoorY && y < kGoldDoorY + 48) {
                const int dx = x - kGoldDoorX, dy = y - kGoldDoorY;
                putc(o, gold_door_tile(dx >> 3, dy >> 3), dx & 7, dy & 7, false, kBlueDoorX + dx, kGoldDoorY + dy);
                continue;
            }
            if (pc_on && shop && !real_shop && !wide.locked && !inside_x && inside_y) {
                const int xs0 = x < 0 ? (gold_wall ? gold_wing_src(x) : 16 + ((x % 16) + 16) % 16) : 240 + (x - sms::kWidth) % 16;
                const int col = xs0 >> 3;
                const bool col_vs = (ls.reg[0] & 0x80) != 0;
                const uint8_t vs = col_vs && col >= 24 ? 0 : ls.vscroll;
                int row = ((y % 224) + 224) % 224 + vs;
                if (row >= 224) row -= 224;
                const int bx = (xs0 - hs) & 255;
                int n = std::min({16 - (xs0 & 15), x < 0 ? -x : 1 << 20, cx_hi - cx, 8 - (bx & 7)});
                if (col_vs && xs0 < 192) n = std::min(n, 192 - xs0);
                const int c = bx >> 3;
                const uint16_t e = vram[nt + row / 8 * 64 + c * 2] | (vram[nt + row / 8 * 64 + c * 2 + 1] << 8);
                put_run(o, e, bx & 7, n, row & 7, false, bx, row);
                cx += n - 1;
                continue;
            }
            int xs = x;
            if (real_shop && !inside_x && inside_y && y < shop_floor) {
                *o = (uint32_t(kPxContent | kPxFar) << 24) | rgb_of(l0.cram[dom]);
                continue;
            }
            if (shop && !inside_x && inside_y)
                xs = x < 0 ? (real_shop ? 0 : 16) + ((x % 16) + 16) % 16 : 240 + (x - sms::kWidth) % 16;
            if (shop && !inside_x && inside_y && x < 0 && gold_wall) xs = gold_wing_src(x);
            if (run_hidden) xs = x + 16;
            const bool edge_from_map = wide.locked && inside_x && inside_y &&
                                       ((x >= sms::kWidth - 8 - ((sms::kWidth - 8 + wide.cam_x) & 7) && hs != 0) || stale_at(x)) &&
                                       wide.entry((x + wide.cam_x) >> 3, (y + wide.cam_y) >> 3) >= 0;
            if (!edge_from_map && (xs != x || (inside_x && !hidden && (inside_y || (dvs != 0 && !wide.locked))))) {
                const int x = xs;
                const int col = x >> 3;
                const uint8_t vs = (ls.reg[0] & 0x80) && col >= 24 ? 0 : ls.vscroll;
                int row = ((y % 224) + 224) % 224 + vs;
                if (row >= 224) row -= 224;
                const int bx = (x - hs) & 255;
                const int c = bx >> 3;
                const uint16_t e = vram[nt + row / 8 * 64 + c * 2] | (vram[nt + row / 8 * 64 + c * 2 + 1] << 8);
                putc(o, e, bx & 7, row & 7, false, wide.locked ? x + wide.cam_x : bx, wide.locked ? y + wide.cam_y : row);
                if (!inside_y) *o &= ~(uint32_t(kPxHigh) << 24);
                continue;
            }
            if (wide.locked) {
                const int wx = x + wide.cam_x, wy = y + wide.cam_y;
                const int run_n = std::min({8 - (wx & 7), cx_hi - cx, inside_y && x < 0 ? -x : 1 << 20});
                auto wall_run = [&](int e, int sx, int sy) {
                    if (!pc_on || (wall_round && (descent_old || !wall_deep)) || run_n < 2 || e < 0 || (sx & 7) != (wx & 7)) return false;
                    int sx2, sy2;
                    const uint32_t cut0 = wall_cut, rim0 = wall_rim;
                    const int e2 = wall_beyond(wx + run_n - 1, wy, sx2, sy2);
                    if (e2 != e || sx2 - (wx + run_n - 1) != sx - wx || sy2 != sy || (wall_round && !wall_deep)) {
                        wall_cut = cut0, wall_rim = rim0;
                        return false;
                    }
                    set_src(sx, sy);
                    put_run(o, uint16_t(e), wx & 7, run_n, sy & 7, true, wx, wy);
                    cx += run_n - 1;
                    return true;
                };
                if (rooms && wide.entry(fdiv(wx, 256) * 32, fdiv(wy, 192) * 24) < 0) {
                    static const bool room_above_old = getenv("AK_ROOM_ABOVE_OLD") && atoi(getenv("AK_ROOM_ABOVE_OLD")) != 0;
                    const bool no_cast = !room_above_old && !inside_y;
                    auto quiet = [&](uint32_t* q, int n) {
                        if (no_cast)
                            for (int k = 0; k < n; k++) {
                                const uint32_t a = q[k] >> 24;
                                if (!(a & kPxContent)) continue;
                                const uint32_t off = kPxSolid | ((a & kPxFar) ? 0 : kPxAlt);
                                q[k] = (q[k] | uint32_t(kPxNoCast) << 24) & ~(off << 24);
                            }
                    };
                    const int cc = fdiv(wx, 256), cr = fdiv(wy, 192);
                    const int nc = wx < wide.cam_x + sms::kWidth / 2 ? cc + 1 : cc - 1;
                    int e = -1, sx = 0, sy = 0;
                    if (wide.entry(nc * 32, cr * 24) >= 0) {
                        room_x0 = nc * 256;
                        room_x1 = room_x0 + 256;
                        e = wall_beyond(wx, wy, sx, sy);
                        const int wl = wx + run_n - 1;
                        if (fdiv(wl, 256) == cc && (wl < wide.cam_x + sms::kWidth / 2) == (wx < wide.cam_x + sms::kWidth / 2) &&
                            wall_run(e, sx, sy)) {
                            quiet(o, run_n);
                            continue;
                        }
                    }
                    if (e >= 0) {
                        set_src(sx, sy);
                        putc(o, uint16_t(e), sx & 7, sy & 7, true, wx, wy);
                        wall_shape(o);
                        quiet(o, 1);
                        continue;
                    }
                    *o = 0;
                    if ((f.by_colour || split8) && wide.entry(nc * 32, cr * 24) >= 0) {
                        const int ee = wide.entry(wx < nc * 256 ? nc * 32 : nc * 32 + 31, fdiv(wy, 8));
                        int c = ee >= 0 && plain_tile(ee)
                                    ? l0.cram[tpw(uint16_t(ee & 0x1ff), 0, 0) | ((ee & 0x800) ? 16 : 0)] & 63
                                    : -1;
                        if (c != split_a && c != split_b) c = room_has(nc * 256, cr * 192, split_a) ? split_a : -1;
                        if (c >= 0)
                            *o = (uint32_t(kPxContent | kPxFar | (c == split_b && !split8 ? kPxAlt : 0)) << 24) | rgb_of(uint8_t(c));
                    }
                    continue;
                }
                const bool vert_px = vertical && (wy >> 3) < f.side_row;
                if (vert_px && (wx < f.room_x0 || wx >= f.room_x1)) {
                    static const bool wing_open_old = getenv("AK_WING_OPEN_OLD") && atoi(getenv("AK_WING_OPEN_OLD")) != 0;
                    if (!wing_open_old && !descent_old && pc_on && !(water_fill && y >= f.water_y) && !under8 && !inside_x) {
                        const bool left = wx < room_x0;
                        int n = cx_hi - cx;
                        if (left) n = std::min({n, room_x0 - wx, -x});
                        else if (wx < room_x1 || x < sms::kWidth) n = 0;
                        if (n > 1) {
                            const WallRowMemo& m = wall_row_of(wy, left);
                            if (m.kind == 2) {
                                const int lim = (m.breach + (wall_round ? 1 : 0)) * 16;
                                if (left) n = std::min(n, room_x0 - lim - wx);
                                else if (wx - room_x1 < lim) n = 0;
                            } else if (m.kind != 0) {
                                n = 0;
                            }
                            if (n > 1) {
                                std::fill(o, o + n, 0u);
                                cx += n - 1;
                                continue;
                            }
                        }
                    }
                    int sx, sy;
                    const int e = wall_beyond(wx, wy, sx, sy);
                    if (wall_run(e, sx, sy)) continue;
                    if (e >= 0) {
                        set_src(sx, sy);
                        putc(o, uint16_t(e), sx & 7, sy & 7, true, wx, wy);
                        wall_shape(o);
                        continue;
                    }
                    if (under8 && (water_block[0] >= 0 || water_tile >= 0)) {
                        if (y < water8_y + 8) {
                            const int sxw = f.room_x0 + 96 + (wx & 15);
                            const int ew = wide.entry(sxw >> 3, wy >> 3);
                            if (ew >= 0 && !(ew & 0x8000)) {
                                set_src(sxw, wy);
                                putc(o, uint16_t(ew), sxw & 7, wy & 7, true, wx, wy);
                                continue;
                            }
                        }
                        src_cell = -1;
                        putc(o, uint16_t(water_block[0] >= 0 ? water_block[((wy >> 3) & 1) * 2 + ((wx >> 3) & 1)] : water_tile), wx & 7, wy & 7, true, wx, wy);
                        continue;
                    }
                    if (!(water_fill && y >= f.water_y)) {
                        *o = 0;
                        continue;
                    }
                }
                const int e = (vert_px && (wx < f.room_x0 || wx >= f.room_x1)) ? -1 : wide.entry(wx >> 3, wy >> 3);
                if (e >= 0) {
                    set_src(wx, wy);
                    putc(o, uint16_t(e), wx & 7, wy & 7, true, wx, wy);
                    if (!(water_fill && y >= f.water_y && ((*o >> 24) & kPxFar) && !water_[size_t(o - f.canvas)])) {
                        if (art) mapped_[size_t(o - f.canvas)] = 1;
                        continue;
                    }
                } else if (!(water_fill && y >= f.water_y)) {
                    goto none;
                } else if (!vert_px && map_w && (wx < 0 || wx >= map_w)) {
                    int sx, sy;
                    const int g = ground_beyond(wx, wy, sx, sy);
                    if (g >= 0) {
                        set_src(sx, sy);
                        putc(o, uint16_t(g), sx & 7, sy & 7, true, wx, wy);
                        continue;
                    }
                }
                if (water_fill && y >= f.water_y && water_block[0] >= 0) {
                    src_cell = -1;
                    putc(o, uint16_t(water_block[((wy >> 3) & 1) * 2 + ((wx >> 3) & 1)]), wx & 7, wy & 7, true, wx, wy);
                    water_[size_t(o - f.canvas)] = 1;
                    continue;
                }
                if (water_fill && y >= f.water_y && water_tile >= 0) {
                    src_cell = -1;
                    putc(o, uint16_t(water_tile), wx & 7, wy & 7, true, wx, wy);
                    water_[size_t(o - f.canvas)] = 1;
                    continue;
                }
                if (water_fill && y >= f.water_y) {
                    const ArtPack::Layer& L = water_fill->layers[0];
                    const int cy = wy - (f.water_y + wide.cam_y) + 16 - L.top;
                    const int ly2 = cy < 0 ? 0 : cy >= L.h ? L.h - 1 : cy;
                    const uint32_t c = L.px[size_t(ly2) * L.w + size_t(cx % L.w)] & 0xffffff;
                    *o = (uint32_t(kPxContent | (both ? kPxFar | kPxAlt : kPxFill) | kPxWide) << 24) | c;
                    water_[size_t(o - f.canvas)] = 1;
                    if (S > 1) {
                        const size_t i = size_t(o - f.canvas);
                        for (int sy2 = 0; sy2 < S; sy2++)
                            for (int sx2 = 0; sx2 < S; sx2++) hi_px(i, sx2, sy2) = 0xff000000u | c;
                        hi_set_[i] = 1;
                    }
                    continue;
                }
            none:;
                if (!vert_px && map_w && (wx < 0 || wx >= map_w)) {
                    int sx, sy;
                    const int g = ground_beyond(wx, wy, sx, sy);
                    if (g >= 0) {
                        set_src(sx, sy);
                        putc(o, uint16_t(g), sx & 7, sy & 7, true, wx, wy);
                        continue;
                    }
                }
            }
            *o = 0;
        }
    }


    prof::mark(2, "build: canvas");
    static const int round_env = getenv("AK_ROUND") ? atoi(getenv("AK_ROUND")) : -1;
    const bool round_level = round_env == 1 || (round_env != 0 && opt.run_stage < 0 && !opt.arena &&
                                                (level_now == 1 || level_now == 3 || level_now == 5 || level_now == 8 ||
                                                 level_now == 9 || level_now == 13));
    if (art && (opt.arena || opt.run_stage >= 0 || round_level) && wide.locked && f.display_on) {
        uint8_t full_pat[512] = {};
        auto plain = [&](int c, int r) {
            const int e = wide.entry(c, r);
            if (e < 0 || (e & 0xe000) != 0x8000) return false;
            uint8_t& known = full_pat[e & 0x1ff];
            if (!known) {
                const uint8_t* p = vram + (e & 0x1ff) * 32;
                bool full = true;
                for (int y = 0; y < 8 && full; y++) full = uint8_t(p[y * 4] | p[y * 4 + 1] | p[y * 4 + 2] | p[y * 4 + 3]) == 0xff;
                known = full ? 1 : 2;
            }
            return known == 1;
        };
        auto open = [&](int c, int r) { const int e = wide.entry(c, r); return e >= 0 && !(e & 0x8000); };
        auto drawn = [&](int c, int r) {
            const int e = wide.entry(c, r);
            if (e < 0) return false;
            const uint8_t* p = vram + (e & 0x1ff) * 32;
            int n = 0;
            for (int y = 0; y < 8; y++) n += __builtin_popcount(uint8_t(p[y * 4] | p[y * 4 + 1] | p[y * 4 + 2] | p[y * 4 + 3]));
            return n > 32;
        };
        constexpr int R = 6;
        const int c0 = (wide.cam_x - kMargin) >> 3, c1 = (wide.cam_x - kMargin + kCanvasW) >> 3;
        const int r0 = std::max(1, (wide.cam_y - kVMargin) >> 3), r1 = (wide.cam_y - kVMargin + kCanvasH) >> 3;
        auto dist = [&](float lx, float ly) { return std::sqrt((R - lx) * (R - lx) + (R - ly) * (R - ly)); };
        auto inb = [&](int cx, int cy) { return cx >= 0 && cx < kCanvasW && cy >= 0 && cy < kCanvasH; };
        auto take = [&](size_t i, int ssx, int ssy, size_t from, int fsx, int fsy, bool base) {
            if (base) f.canvas[i] = f.canvas[from];
            if (S > 1) {
                if (!hi_set_[i]) {
                    for (int sy = 0; sy < S; sy++)
                        for (int sx = 0; sx < S; sx++) hi_px(i, sx, sy) = 0xff000000u | (f.canvas[i] & 0xffffff);
                    hi_set_[i] = 1;
                }
                hi_px(i, ssx, ssy) = hi_set_[from] ? hi_px(from, fsx, fsy) : 0xff000000u | (f.canvas[from] & 0xffffff);
            }
        };
        for (int pass = 0; pass < 2; pass++)
            for (int r = r0; r <= r1; r++)
                for (int c = c0; c <= c1; c++) {
                    if (pass == 0 ? !plain(c, r) : !open(c, r)) continue;
                    static const bool lava_edge_old = getenv("AK_LAVA_EDGE_OLD") != nullptr;
                    if (pass == 1 && !lava_edge_old && drawn(c, r)) continue;
                    for (int vert = 0; vert < 2; vert++) {
                        const int rv = vert ? r + 1 : r - 1;
                        if (pass == 0 ? !open(c, rv) : !plain(c, rv)) continue;
                        for (int side = 0; side < 2; side++) {
                            const int cs = side ? c + 1 : c - 1;
                            if (pass == 0 ? !open(cs, r) : (!plain(cs, r) || !plain(cs, rv))) continue;
                            static const bool lava_side_old = lava_edge_old || getenv("AK_LAVA_SIDE_OLD") != nullptr;
                            if (pass == 0 && !lava_side_old && drawn(cs, r)) {
                                const uint16_t eb = uint16_t(wide.entry(cs, r)), eo = uint16_t(wide.entry(c, rv));
                                auto back = [&](uint16_t e, int x, int y) {
                                    const int ci = tile_pixel(vram, e, x, y);
                                    return ci == 0 || (m.vdp.cram[ci | ((e & 0x800) ? 16 : 0)] & 63) == (m.vdp.cram[0] & 63);
                                };
                                bool through = false;
                                for (int py = 0; py < R && !through; py++)
                                    for (int px = 0; px < R && !through; px++) {
                                        if (dist(float(px) + 0.5f, float(py) + 0.5f) <= R) continue;
                                        const int y = vert ? 7 - py : py;
                                        through = back(eo, side ? 7 - px : px, y) && !back(eb, side ? 0 : 7, y);
                                        static const bool lava_frame_old = getenv("AK_LAVA_FRAME_OLD") != nullptr;
                                        if (!through && !lava_frame_old && back(eo, side ? 7 - px : px, y))
                                            for (int k = 1; k < 8 && !through; k++) {
                                                const int y2 = vert ? y - k : y + k;
                                                if (y2 < 0 || y2 > 7) break;
                                                through = !back(eb, side ? 0 : 7, y2);
                                            }
                                    }
                                if (through) continue;
                            }
                            {
                                auto solid_at = [&](int cc, int rr) { const int e = wide.entry(cc, rr); return e >= 0 && (e & 0x8000); };
                                const int dn = vert ? -1 : 1;
                                if (pass == 0 && (solid_at(cs, r + dn) || (!solid_at(cs, r + dn) && open(cs, r + dn) && solid_at(cs, r + 2 * dn))))
                                    continue;
                                const int away = vert ? -1 : 1;
                                if (pass == 1 && (open(cs, r + away) || open(cs, r + 2 * away))) continue;
                            }
                            const int x0 = c * 8 - wide.cam_x + kMargin, y0 = r * 8 - wide.cam_y + kVMargin;
                            {
                                auto back_at = [&](int kx, int ky) {
                                    if (!inb(kx, ky)) return false;
                                    const uint8_t ka = uint8_t(f.canvas[size_t(ky) * kCanvasW + size_t(kx)] >> 24);
                                    return (ka & kPxContent) && (ka & (kPxFar | kPxFill));
                                };
                                if (pass == 0 && back_at(side ? x0 + 7 : x0, vert ? y0 + 7 : y0)) continue;
                                if (pass == 1 && (back_at(side ? x0 + 7 : x0, vert ? y0 + 8 : y0 - 1) ||
                                                  back_at(side ? x0 + 8 : x0 - 1, vert ? y0 + 7 : y0)))
                                    continue;
                            }
                            const int ex = pass == 0 ? (side ? x0 + 7 : x0) : (side ? x0 + 8 : x0 - 1);
                            const int ey = pass == 0 ? (vert ? y0 + 7 : y0) : (vert ? y0 + 8 : y0 - 1);
                            for (int py = 0; py < R; py++)
                                for (int px = 0; px < R; px++) {
                                    const int cx = side ? x0 + 7 - px : x0 + px, cy = vert ? y0 + 7 - py : y0 + py;
                                    if (!inb(cx, cy) || !inb(cx, cy - 8) || !inb(cx, cy + 8) || !inb(cx - 8, cy) || !inb(cx + 8, cy)) continue;
                                    const size_t i = size_t(cy) * kCanvasW + size_t(cx);
                                    for (int sy = 0; sy < (S > 1 ? S : 1); sy++)
                                        for (int sx = 0; sx < (S > 1 ? S : 1); sx++) {
                                            const bool base = sx == 0 && sy == 0;
                                            const float k = S > 1 ? float(S) : 1.0f;
                                            const float lx = float(px) + (float(sx) + 0.5f) / k, ly = float(py) + (float(sy) + 0.5f) / k;
                                            const int ssx = side ? (S > 1 ? S - 1 - sx : 0) : sx, ssy = vert ? (S > 1 ? S - 1 - sy : 0) : sy;
                                            const float d = dist(lx, ly);
                                            const bool by_side = (R - lx) > (R - ly);
                                            if (pass == 0) {
                                                if (d > R) {
                                                    const size_t from = vert ? i + size_t(8) * kCanvasW : i - size_t(8) * kCanvasW;
                                                    if (S > 1 && !hi_set_[from] &&
                                                        dist(float(px) + (float(S) - 0.5f) / float(S), float(py) + (float(S) - 0.5f) / float(S)) > R) {
                                                        f.canvas[i] = f.canvas[from];
                                                        hi_set_[i] = 0;
                                                        sx = sy = S;
                                                        continue;
                                                    }
                                                    take(i, ssx, ssy, from, ssx, ssy, base);
                                                } else if (d > R - 1.0f) {
                                                    const int sxp = by_side ? ex : cx, syp = by_side ? cy : ey;
                                                    const int qy = by_side ? (vert ? y0 + 7 - R : y0 + R) : syp;
                                                    const int qx = by_side ? sxp : (side ? x0 + 7 - R : x0 + R);
                                                    if (!inb(qx, qy)) continue;
                                                    take(i, ssx, ssy, size_t(qy) * kCanvasW + size_t(qx), by_side ? (side ? S - 1 : 0) : ssx,
                                                         by_side ? ssy : (vert ? S - 1 : 0), base);
                                                }
                                            } else {
                                                if (d > R + 1.0f) {
                                                    take(i, ssx, ssy, side ? i + 8 : i - 8, ssx, ssy, base);
                                                } else if (d > R) {
                                                    const int qx = by_side ? ex : cx, qy = by_side ? cy : ey;
                                                    if (!inb(qx, qy)) continue;
                                                    take(i, ssx, ssy, size_t(qy) * kCanvasW + size_t(qx), by_side ? (side ? 0 : S - 1) : ssx,
                                                         by_side ? ssy : (vert ? 0 : S - 1), base);
                                                }
                                            }
                                        }
                                }
                        }
                    }
                }
    }
    if (art && f.display_on && f.water_y < sms::kHeight && (f.water_y > 0 || (f.water_y == 0 && sky_over_water))) {
        int surf = -1;
        for (int y = 0; y < sms::kHeight && surf < 0; y++) {
            const size_t row = size_t(y + kVMargin) * kCanvasW;
            int n = 0;
            for (int cx = kMargin + 8; cx < kMargin + sms::kWidth; cx += 16) n += water_[row + cx];
            if (n >= 5) surf = y;
        }
        if (surf >= 1) {
            const int y0 = std::max(-kVMargin, surf - 2);
            const int y1 = std::min(sms::kHeight + kVMargin, surf + 8);
            const int probe = std::min(sms::kHeight + kVMargin - 2, surf + 12);
            static const bool probe_old = getenv("AK_WAVE_TOPS_OLD") != nullptr;
            auto wet = [&](int cx) {
                for (int dy = probe_old ? 0 : -1; dy <= (probe_old ? 0 : 1); dy++)
                    if (water_[size_t(probe + dy + kVMargin) * kCanvasW + size_t(cx)]) return true;
                return false;
            };
            const int band_y = std::max(y0, 0);
            auto copied_col = [&](int cx) {
                if (cx < kMargin || cx >= kMargin + sms::kWidth) return true;
                return !probe_old && (f.canvas[size_t(band_y + kVMargin) * kCanvasW + size_t(cx)] >> 24 & kPxWide) != 0;
            };
            int src[16];
            for (int k = 0; k < 16; k++) {
                src[k] = -1;
                for (int cx = kMargin + 8 + (k + 8) % 16; cx < kMargin + sms::kWidth && src[k] < 0; cx += 16) {
                    bool ok = !copied_col(cx) && wet(cx);
                    for (int y = y0; y < y1 && ok; y++) {
                        const size_t i = size_t(y + kVMargin) * kCanvasW + cx;
                        const uint8_t a = uint8_t(f.canvas[i] >> 24);
                        ok = water_[i] || !(a & kPxContent) || (a & (kPxFar | kPxFill)) || !(a & (kPxSolid | kPxHigh));
                    }
                    if (ok) src[k] = cx;
                }
            }
            {
                int filled[16];
                for (int k = 0; k < 16; k++) {
                    filled[k] = src[k];
                    for (int t = 1; t < 8 && filled[k] < 0; t++)
                        for (int sgn = -1; sgn <= 1 && filled[k] < 0; sgn += 2) {
                            const int kk = ((k + sgn * t) % 16 + 16) % 16;
                            if (src[kk] >= 0) filled[k] = src[kk];
                        }
                }
                std::copy(filled, filled + 16, src);
            }
            bool own_side[2] = {true, true};
            const int bx_lo = std::clamp(kMargin + opt.cols_x0, 0, kCanvasW), bx_hi = std::clamp(kMargin + opt.cols_x1, bx_lo, kCanvasW);
            for (int cx = bx_lo; cx < bx_hi; cx++) {
                if (!copied_col(cx)) continue;
                bool& own = own_side[cx < kMargin + sms::kWidth / 2 ? 0 : 1];
                if (!wet(cx)) continue;
                for (int y = std::max(y0, -kVMargin); y < std::min(y1, surf + 4) && own; y++)
                    own = mapped_[size_t(y + kVMargin) * kCanvasW + cx] != 0;
            }
            bool wet_above[sms::kHeight + 2 * kVMargin] = {};
            for (int y = -kVMargin; y < y0; y++) {
                const size_t row = size_t(y + kVMargin) * kCanvasW;
                const int l1 = std::min(bx_hi, kMargin), r0 = std::max(bx_lo, kMargin + sms::kWidth);
                wet_above[y + kVMargin] = (l1 > bx_lo && memchr(&water_[row + size_t(bx_lo)], 1, size_t(l1 - bx_lo))) ||
                                          (bx_hi > r0 && memchr(&water_[row + size_t(r0)], 1, size_t(bx_hi - r0)));
            }
            for (int cx = bx_lo; cx < bx_hi; cx++) {
                if (!copied_col(cx)) continue;
                const int k = ((cx - kMargin) % 16 + 16) % 16;
                for (int y = -kVMargin; y < y0; y++) {
                    if (!wet_above[y + kVMargin]) continue;
                    const size_t d = size_t(y + kVMargin) * kCanvasW + cx;
                    const uint8_t a = uint8_t(f.canvas[d] >> 24);
                    if (!((a & (kPxFill | kPxWide)) && water_[d])) continue;
                    size_t sidx = 0;
                    bool got = false;
                    for (int t = 0; t < 16 && !got; t++)
                        for (int sgn = -1; sgn <= 1 && !got; sgn += 2) {
                            const int kk = ((k + sgn * t) % 16 + 16) % 16;
                            if (src[kk] < 0) continue;
                            sidx = size_t(y + kVMargin) * kCanvasW + src[kk];
                            got = !water_[sidx];
                        }
                    if (!got) continue;
                    f.canvas[d] = f.canvas[sidx] | (uint32_t(kPxWide) << 24);
                    water_[d] = 0;
                    if (S > 1) {
                        for (int sy = 0; sy < S; sy++)
                            for (int sx = 0; sx < S; sx++) hi_px(d, sx, sy) = hi_px(sidx, sx, sy);
                        hi_set_[d] = 1;
                    }
                }
                if (!wet(cx)) continue;
                if (src[k] < 0) continue;
                bool clear = true;
                for (int y = std::min(y1 - 1, surf + 3); y < y1 && clear; y++) {
                    const uint32_t c = f.canvas[size_t(y + kVMargin) * kCanvasW + cx];
                    const uint8_t a = uint8_t(c >> 24);
                    clear = !(a & kPxContent) || (a & (kPxFar | kPxFill)) || water_[size_t(y + kVMargin) * kCanvasW + cx] ||
                            (a & kPxWide);
                }
                if (!clear) continue;
                if (own_side[cx < kMargin + sms::kWidth / 2 ? 0 : 1]) continue;
                for (int y = y0; y < y1; y++) {
                    const size_t d = size_t(y + kVMargin) * kCanvasW + cx, sidx = size_t(y + kVMargin) * kCanvasW + src[k];
                    f.canvas[d] = f.canvas[sidx] | (uint32_t(kPxWide) << 24);
                    water_[d] = water_[sidx];
                    if (S > 1) {
                        for (int sy = 0; sy < S; sy++)
                            for (int sx = 0; sx < S; sx++) hi_px(d, sx, sy) = hi_px(sidx, sx, sy);
                        hi_set_[d] = 1;
                    }
                }
            }
        }
    }

    if (on_title) {
        const int a16 = art ? 1 : 0;
        const TitleArt* ta = opt.title_art;
        const bool turning = tturn_ >= 0;
        const uint32_t yellow = rgb_of(0x2F);
        auto at = [&](int x, int y) -> uint32_t& { return f.canvas[size_t(kVMargin + y) * kCanvasW + size_t(kMargin + x)]; };
        auto in_panel = [&](int x, int y) {
            for (const auto& r : kTitlePanel)
                if (x >= r[0] && x < r[2] && y >= r[1] && y < r[3]) return true;
            return false;
        };
        if (!a16) {
            auto colour = [&](int mode) { return mode > 0 ? kModeSky8[mode] : yellow; };
            uint32_t c = colour(tmode_);
            if (turning && tturn_ < 8) {
                const uint32_t a = colour(tfrom_), b = c;
                if (tturn_ < 4) {
                    c = a;
                } else {
                    c = 0;
                    for (int sh = 0; sh <= 16; sh += 8)
                        c |= uint32_t(std::min(3, ((int((a >> sh) & 255) + int((b >> sh) & 255)) / 2 + 42) / 85) * 85) << sh;
                }
            }
            if (c != yellow) {
                for (int y = -kVMargin; y < sms::kHeight + kVMargin; y++)
                    for (int x = -kMargin; x < sms::kWidth + kMargin; x++) {
                        uint32_t& o = at(x, y);
                        if (((o >> 24) & kPxFar) && (o & 0xffffff) == yellow && !in_panel(x, y)) o = (o & 0xff000000u) | c;
                    }
                f.backdrop = 0xff000000u | c;
            }
        }
        std::vector<uint32_t> own[5];
        for (int p = 0; p < 5; p++) {
            const auto& r = kTitlePanel[p];
            own[p].resize(size_t((r[2] - r[0]) * (r[3] - r[1])));
            for (int y = r[1], k = 0; y < r[3]; y++)
                for (int x = r[0]; x < r[2]; x++) own[p][size_t(k++)] = at(x, y);
        }
        auto pic = [&](int mode, int p, int x, int y) -> uint32_t {
            const int w = kTitlePanel[p][2] - kTitlePanel[p][0];
            const uint32_t g = own[p][size_t(y * w + x)];
            if (!ta || !ta->has(mode, a16)) return g;
            const int sx = kTitlePanel[p][0] + x, sy = kTitlePanel[p][1] + y;
            if (mode == 0 && !title_panel.empty() && !title_panel[size_t(sy) * sms::kWidth + size_t(sx)]) return g;
            uint32_t c = ta->px[mode][a16][p][size_t(y * w + x)];
            if (a16 && mode == 4) {
                const uint32_t rgb = c & 0xffffffu;
                const bool night = rgb == 0x00003cu || rgb == 0x000057u || rgb == 0x0a0e3cu, water = rgb == 0x00004au;
                if (night || water) {
                    const int h = kTitlePanel[p][3] - kTitlePanel[p][1];
                    static const uint32_t kNight[4] = {0x000034u, 0x000057u, 0x000074u, 0x000090u};
                    const float v = (float(y) + 0.5f) / float(h) * 4.0f - 0.5f;
                    const int i = std::clamp(int(std::floor(v)), 0, 2);
                    const float f = std::clamp((v - float(i) - 0.25f) / 0.5f, 0.0f, 1.0f);
                    const uint32_t q = water ? 0x000057u : kBayer4[y & 3][x & 3] < int(f * 16.0f) ? kNight[i + 1] : kNight[i];
                    c = (c & 0xff000000u) | q;
                }
            }
            return (uint32_t(kPxContent | kPxNoCast) << 24) | c;
        };
        auto put_px = [&](int x, int y, uint32_t v) {
            uint32_t& o = at(x, y);
            if (o == v) return;
            o = v;
            if (S > 1) hi_set_[size_t(kVMargin + y) * kCanvasW + size_t(kMargin + x)] = 0;
        };
        const bool any = ta && (ta->has(tmode_, a16) || (turning && ta->has(tfrom_, a16))) &&
                         !(tmode_ == 0 && tshut_ && !turning && !a16);
        static const bool slide_old = getenv("AK_TITLE_SLIDE_OLD") && atoi(getenv("AK_TITLE_SLIDE_OLD")) != 0;
        const int lag16 = slide_old ? 3 : 0, lag8 = slide_old ? 4 : 0;
        for (int i = 0; i < 5 && any; i++) {
            const int p = kTurnOrder[i];
            const auto& r = kTitlePanel[p];
            const int w = r[2] - r[0], h = r[3] - r[1];
            if (!turning) {
                if (ta->has(tmode_, a16))
                    for (int y = 0; y < h; y++)
                        for (int x = 0; x < w; x++) put_px(r[0] + x, r[1] + y, pic(tmode_, p, x, y));
                continue;
            }
            if (a16) {
                const float u = std::clamp(float(tturn_ - i * lag16) / 14.0f, 0.0f, 1.0f);
                const int off = int((1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u)) * float(w));
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++) {
                        const int sx = tdir_ > 0 ? x + off : x - off;
                        const uint32_t v = sx >= 0 && sx < w ? pic(tfrom_, p, sx, y) : pic(tmode_, p, tdir_ > 0 ? sx - w : sx + w, y);
                        put_px(r[0] + x, r[1] + y, v);
                    }
                static const bool flash_old = getenv("AK_TITLE_FLASH_OLD") && atoi(getenv("AK_TITLE_FLASH_OLD")) != 0;
                if (flash_old && tturn_ - i * lag16 - 14 >= 0 && tturn_ - i * lag16 - 14 < 2) {
                    const uint32_t wv = (uint32_t(kPxContent | kPxNoCast) << 24) | 0xffffff;
                    for (int x = r[0] - 1; x <= r[2]; x++) put_px(x, r[1] - 1, wv), put_px(x, r[3], wv);
                    for (int y = r[1]; y < r[3]; y++) put_px(r[0] - 1, y, wv), put_px(r[2], y, wv);
                }
            } else {
                const int rows = std::max(0, (tturn_ - i * lag8) / 2);
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++) put_px(r[0] + x, r[1] + y, y < rows * 8 ? pic(tmode_, p, x, y) : pic(tfrom_, p, x, y));
            }
        }
        if (a16 && tmode_ >= 0 && tmode_ <= 2)
            for (int y = 176; y < 184; y++)
                for (int x = 140; x < 180; x++) {
                    const uint32_t o = at(x, y);
                    if (((o >> 24) & (kPxFar | kPxContent)) != kPxContent) continue;
                    const int r = int((o >> 16) & 255), b = int(o & 255);
                    if (b > 150 && b > r + 30) put_px(x, y, o & 0xff000000u);
                }
        if (tmode_ == 3 || tmode_ == 4)
            for (int y = 176; y < 184; y++)
                for (int x = 92; x < 222; x++) {
                    const uint32_t o = at(x, y);
                    if (((o >> 24) & (kPxFar | kPxContent)) != kPxContent) continue;
                    const int r = int((o >> 16) & 255), g = int((o >> 8) & 255), b = int(o & 255);
                    if (r + g + b < 120) put_px(x, y, (o & 0xff000000u) | 0xffffff);
                    else if (a16 && x >= 140 && x < 180 && b > 150 && b > r + 30) put_px(x, y, (o & 0xff000000u) | 0xffffff);
                    else if (b > 150 && r < 100 && g < 100) put_px(x, y, (o & 0xff000000u) | 0x55aaff);
                }
    }

    {
        const bool title = (m.ram[sym::v_gameState & 0x1fff] & 0x0f) <= 1 && f.display_on;
        const bool shown = title && m.ram[sym::v_currentTitleScreen & 0x1fff] >= 6;
        if (!shown) title_age_ = -1;
        else if (title_age_ < 0 || rec.frame != title_frame_) {
            title_age_ = title_age_ < 0 ? 0 : title_age_ + 1;
            title_frame_ = rec.frame;
        }
        if (title && art) {
            const uint32_t logo = rgb_of(l0.cram[2]) & 0xffffff;
            const bool red = (l0.cram[2] & 63) == 0x03 || (l0.cram[2] & 63) == 0x02;
            if (red)
                for (int yy = 46; yy < 77; yy++)
                    for (int xx = 150; xx < 212; xx++) {
                        uint32_t& o = f.canvas[(kVMargin + yy) * kCanvasW + kMargin + xx];
                        if (((o >> 24) & kPxContent) && (o & 0xffffff) == logo) o = (o & 0xff000000u) | 0xffffff;
                    }
        }
        if (title) {
            static const int kText[][4] = {{150, 46, 212, 77}, {100, 160, 256, 192}};
            for (const auto& r : kText)
                for (int yy = r[1]; yy < r[3]; yy++)
                    for (int xx = r[0]; xx < r[2]; xx++) {
                        uint32_t& o = f.canvas[(kVMargin + yy) * kCanvasW + kMargin + xx];
                        if ((o >> 24) & kPxContent) o |= uint32_t(kPxNoCast) << 24;
                    }
        }
        if (shown && tmode_ == 0 && !(tturn_ >= 0 && tturn_ < 16)) {
            struct G5 {
                char c;
                const char* rows[5];
            };
            static const G5 kFont[] = {
                {'4', {"..##", ".#.#", "#..#", "####", "..##"}}, {'0', {".##.", "#..#", "#..#", "#..#", ".##."}},
                {'O', {".##.", "#..#", "#..#", "#..#", ".##."}}, {'Y', {"#.#", "#.#", ".#.", ".#.", ".#."}},
                {'E', {"####", "#...", "###.", "##..", "####"}}, {'A', {".##.", "#..#", "####", "##.#", "##.#"}},
                {'R', {"###.", "#..#", "###.", "##.#", "##.#"}}, {'D', {"###.", "#..#", "#..#", "#..#", "###."}},
                {'I', {"#.", "#.", "##", "##", "##"}},           {'T', {"####", ".#..", ".##.", ".##.", ".##."}},
                {'N', {"#..#", "##.#", "#.##", "#..#", "#..#"}},
            };
            static const char kWord[] = "40 YEAR EDITION";
            auto glyph = [&](char c) -> const G5* {
                for (const G5& g : kFont)
                    if (g.c == c) return &g;
                return nullptr;
            };
            int tw = -1;
            for (const char* p = kWord; *p; p++) tw += *p == ' ' ? 3 : glyph(*p) ? int(strlen(glyph(*p)->rows[0])) + 1 : 0;
            constexpr int kSkyX0 = 127, kSkyX1 = 199, kY = 128;
            std::array<uint8_t, 6 * 80> ink{};
            for (int i = 0, x = kSkyX0 + (kSkyX1 - kSkyX0 + 1 - tw) / 2; kWord[i]; i++) {
                if (kWord[i] == ' ') {
                    x += 3;
                    continue;
                }
                const G5* g = glyph(kWord[i]);
                if (!g) continue;
                const int w = int(strlen(g->rows[0]));
                if (title_age_ >= i * 4)
                    for (int yy = 0; yy < 5; yy++)
                        for (int xx = 0; xx < w; xx++)
                            if (g->rows[yy][xx] == '#') ink[size_t(yy * 80 + (x - kSkyX0) + xx)] = 1;
                x += w + 1;
            }
            for (int yy = 0; yy < 6; yy++)
                for (int xx = 0; xx < 80 && kSkyX0 + xx <= kSkyX1; xx++) {
                    const bool on = yy < 5 && ink[size_t(yy * 80 + xx)];
                    const bool shade = opt.shadows && !on && yy > 0 && xx > 0 && ink[size_t((yy - 1) * 80 + xx - 1)];
                    if (!on && !shade) continue;
                    const int cx = kMargin + kSkyX0 + xx, cyy = kVMargin + kY + yy;
                    uint32_t& o = f.canvas[cyy * kCanvasW + cx];
                    if (on) {
                        o = (uint32_t(kPxContent | kPxNoCast) << 24) | 0xffffff;
                    } else {
                        const uint32_t c = o & 0xffffff;
                        auto d = [&](int sh) { return uint32_t(double((c >> sh) & 0xff) * 0.64) << sh; };
                        o = (o & 0xff000000u) | d(16) | d(8) | d(0);
                    }
                    if (S > 1) hi_set_[cyy * kCanvasW + cx] = 0;
                }
        }
    }

    if (!font_ok_ && !m.rom.empty()) font_ok_ = rom_text_font(m.rom, font_) ? 1 : -1;
    const uint8_t* font = font_ok_ == 1 ? font_ : nullptr;

    if (const msgtext::Shown sh = msgtext::shown(); sh.on && sh.cols && sh.rows) {
        const uint16_t ptr = uint16_t(m.ram[sym::v_currentMapOrTextNametablePointer & 0x1fff] |
                                      m.ram[(sym::v_currentMapOrTextNametablePointer + 1) & 0x1fff] << 8);
        const int nb = (l0.reg[2] & 0x0e) << 10;
        const int r0 = ((sh.origin - nb) & 0x7ff) / 64, c0 = ((sh.origin - nb) & 63) / 2;
        auto cell = [&](int r, int c) {
            const int a = nb + ((r0 + r) % 28) * 64 + ((c0 + c) % 32) * 2;
            return vram[(a + 1) & 0x3fff] == 0x10 ? vram[a & 0x3fff] : 0;
        };
        const bool there = cell(0, 0) == 0xb0 && cell(0, sh.cols - 1) == 0xb0 && cell(sh.rows - 1, 0) == 0xb0 &&
                           cell(sh.rows - 1, sh.cols - 1) == 0xb0;
        if (there && ptr >= sh.data && ptr < sh.data + 0x1000) {
            const int typed = ptr - sh.data;
            const uint32_t ink = rgb_of(l0.cram[1]);
            for (const msgtext::Cell& c : *sh.cells) {
                if (c.at >= typed || cell(c.row, c.col) != 0xb0) continue;
                const uint8_t* jp = msgtext::jp_glyph(c.cp);
                const uint8_t* own = jp ? jp : c.cp < 0x80 && font ? rom_glyph(font, char(c.cp)) : nullptr;
                const int slot = own ? -1 : glyph::slot_of(c.cp);
                if (!own && slot < 0) continue;
                const int row = (r0 + c.row) % 28, col = (c0 + c.col) % 32;
                for (int r = 0; r < 16; r++)
                    for (int x = 0; x < 16; x++) {
                        if (own ? (r >= 8 || x >= 8 || !((own[r] >> (7 - x)) & 1)) : !(glyph::at(slot).rows[r] >> (15 - x) & 1)) continue;
                        const int ny = jp ? row * 8 + r : own ? row * 8 + r - 2 : row * 8 + r - 4 - (c.wide ? 3 : 0), nx = col * 8 + x + (c.wide ? 2 : 0);
                        int sy = ((ny - int(l0.vscroll)) % 224 + 224) % 224;
                        if (sy >= sms::kHeight) continue;
                        int sx = (nx + f.hscroll[sy]) & 255;
                        if ((rec.line[sy].reg[0] & 0x80) && sx >= 192) {
                            sy = ((ny % 224) + 224) % 224;
                            if (sy >= sms::kHeight || !((rec.line[sy].reg[0] & 0x80) && ((nx + f.hscroll[sy]) & 255) >= 192)) continue;
                            sx = (nx + f.hscroll[sy]) & 255;
                        }
                        if (!(rec.line[sy].reg[1] & 0x40)) continue;
                        const int cx = kMargin + sx, cyy = kVMargin + sy;
                        f.canvas[cyy * kCanvasW + cx] = (uint32_t(kPxContent | kPxNoCast | (art && !no_box_mark ? kPxAlt : 0)) << 24) | ink;
                        if (S > 1) hi_set_[cyy * kCanvasW + cx] = 0;
                    }
            }
        }
    }

    {
        static thread_local std::vector<endtext::Cell> ends;
        endtext::shown(m, ends);
        if (!ends.empty()) {
            const int nb = (l0.reg[2] & 0x0e) << 10;
            auto dot = [&](int tile, int r, int x) {
                int v = 0;
                for (int pl = 0; pl < 4; pl++) v |= ((vram[(tile * 32 + r * 4 + pl) & 0x3fff] >> (7 - x)) & 1) << pl;
                return v;
            };
            const int ground = dot(0xb0, 0, 0);
            int ci = -1, counts[16] = {};
            for (int r = 0; r < 8; r++)
                for (int x = 0; x < 8; x++) counts[dot(0xd1, r, x)]++;
            for (int v = 0; v < 16; v++)
                if (v != ground && (ci < 0 || counts[v] > counts[ci])) ci = v;
            const uint32_t ink = rgb_of(l0.cram[ci & 15]);
            for (const endtext::Cell& c : ends) {
                const int a = nb + c.row * 64 + c.col * 2;
                if (vram[a & 0x3fff] != 0xb0) continue;
                const uint8_t* own = c.cp < 0x80 && font ? rom_glyph(font, char(c.cp)) : nullptr;
                const int slot = own ? -1 : glyph::slot_of(c.cp);
                if (!own && slot < 0) continue;
                for (int r = 0; r < 16; r++)
                    for (int x = 0; x < 16; x++) {
                        if (own ? (r >= 8 || x >= 8 || !((own[r] >> (7 - x)) & 1)) : !(glyph::at(slot).rows[r] >> (15 - x) & 1)) continue;
                        const int ny = own ? c.row * 8 + r - 2 : c.row * 8 + r - 4 - (c.wide ? 3 : 0), nx = c.col * 8 + x + (c.wide ? 2 : 0);
                        const int sy = ((ny - int(l0.vscroll)) % 224 + 224) % 224;
                        if (sy >= sms::kHeight) continue;
                        const int sx = (nx + f.hscroll[sy]) & 255;
                        if (!(rec.line[sy].reg[1] & 0x40)) continue;
                        const int cx = kMargin + sx, cyy = kVMargin + sy;
                        f.canvas[cyy * kCanvasW + cx] = (uint32_t(kPxContent | kPxNoCast) << 24) | ink;
                        if (S > 1) hi_set_[cyy * kCanvasW + cx] = 0;
                    }
            }
        }
    }

    static const bool g1_old = getenv("AK_TITLE_DONE_OLD") != nullptr;
    if ((m.ram[sym::v_gameState & 0x1fff] & 0x0f) <= (g1_old ? 0 : 1) && f.display_on &&
        opt.front_menu >= 0 && opt.front_menu < kModeCount && sym::rom_tiles_numbers + 43 * 8 <= m.rom.size()) {
        constexpr int kY = 160, kX0 = 96, kX1 = 256;
        for (int yy = kY; yy < kY + 9; yy++)
            for (int xx = kX0; xx < kX1; xx++) {
                const size_t d = size_t(kVMargin + yy) * kCanvasW + size_t(kMargin + xx);
                f.canvas[d] = f.canvas[size_t(kVMargin + kY - 1) * kCanvasW + size_t(kMargin + xx)];
                if (S > 1) hi_set_[d] = 0;
            }
        auto line = [&](int mode, int cut_lo, int cut_hi) {
            const std::string word = !opt.mode_word[mode & 7].empty() ? opt.mode_word[mode & 7] : kModes[mode];
            const uint32_t* ic = opt.front_icon[mode & 7];
            const int wpx = word_width(word), iw = ic ? 20 : 0, xs = (kX0 + kX1) / 2 - (wpx + iw) / 2, x0 = xs + iw;
            auto dot = [&](int x, int y, uint32_t rgb) {
                if (x < cut_lo || x >= cut_hi) return;
                const size_t d = size_t(kVMargin + y) * kCanvasW + size_t(kMargin + x);
                f.canvas[d] = (uint32_t(kPxContent | kPxNoCast) << 24) | (rgb & 0xffffff);
                if (S > 1) hi_set_[d] = 0;
            };
            const uint32_t letters = (mode == 3 || mode == 4) ? 0xffffff : 0;
            draw_word(font, word, x0, kY + 1, [&](int x, int y) { dot(x, y, letters); });
            if (ic)
                for (int py = 0; py < 16; py++)
                    for (int px = 0; px < 16; px++)
                        if (const uint32_t c = ic[py * 16 + px]) dot(xs + px, kY + 5 - 8 + py, c >> 8);
            if ((rec.frame / 16) % 4 != 3) {
                const uint32_t ink = rgb_of(l0.cram[2]);
                for (int k = 0; k < 4; k++)
                    for (int yy = -k; yy <= k; yy++) {
                        dot(xs - 12 + k, kY + 5 + yy, ink);
                        dot(x0 + wpx + 4 + (3 - k), kY + 5 + yy, ink);
                    }
            }
        };
        const int mode = opt.front_menu;
        if (tturn_ < 0 || tmode_ != mode || tturn_ >= 16) {
            line(mode, -kMargin, sms::kWidth + kMargin);
        } else if (tturn_ < 6) {
            if (!tfrom_shut_) line(tfrom_, kX0 + (kX1 - kX0) * tturn_ / 6, sms::kWidth + kMargin);
        } else if (tturn_ >= 7) {
            line(mode, -kMargin, kX0 + (kX1 - kX0) * (tturn_ - 6) / 9);
        }
    }

    if (on_title && art && f.by_colour && f.below && tturn_ >= 0) {
        const int thr = std::min(16, (tturn_ + 1) * 16 / kTurnSky);
        for (int y = 0; y < kCanvasH; y++)
            for (int x = 0; x < kCanvasW; x++) {
                uint32_t& o = f.canvas[size_t(y) * kCanvasW + size_t(x)];
                if (!((o >> 24) & kPxContent)) o = (uint32_t(kPxContent | kPxFar) << 24) | far_rgb;
                if (!((o >> 24) & kPxFar)) continue;
                if (kBayer4[y & 3][x & 3] < thr) o |= uint32_t(kPxAlt) << 24;
                else o &= ~(uint32_t(kPxAlt) << 24);
            }
    }

    bool map_words = false;
    {
        const uint8_t gs = m.ram[sym::v_gameState & 0x1fff];
        const bool st3 = (gs & 0x0f) == 3;
        if (f.display_on && (st3 || (run_map_ && gs == 0x0a))) {
            const uint32_t* const cfb = console_fb();
            const uint32_t c0 = cfb[0];
            for (int i = 1; i < sms::kWidth * sms::kHeight && !map_words; i++) map_words = cfb[i] != c0;
        }
        run_map_ = st3 || (run_map_ && gs == 0x0a && map_words);
    }
    if (map_words && opt.run_stage >= 0 && sym::rom_tiles_numbers + 43 * 8 <= m.rom.size()) {
        const std::string t = !opt.run_stage_word.empty() ? opt.run_stage_word
                              : opt.run_final ? std::string("MIRACLE RUN   FINAL STAGE") : "MIRACLE RUN   STAGE " + std::to_string(opt.run_stage + 1);
        const int x0 = 128 - word_width(t) / 2, y0 = 8;
        draw_word(font, t, x0, y0, [&](int x, int y) {
            if (y < -kVMargin || y >= kCanvasH - kVMargin) return;
            const size_t d = size_t(kVMargin + y) * kCanvasW + size_t(kMargin + x);
            f.canvas[d] = (uint32_t(kPxContent | kPxNoCast) << 24) | 0xffffff;
            if (S > 1) hi_set_[d] = 0;
        });
    }

    if (!opt.arena) {
        const int ast = m.ram[(sym::v_alex + 0x1a) & 0x1fff];
        if (opt.death_shake && ast == 15 && alex_st_ != 15) death_t_ = 0;
        alex_st_ = ast;
        if (death_t_ >= 0 && death_t_ < 10) {
            f.shake_x = kShake[death_t_][0], f.shake_y = kShake[death_t_][1], death_t_ += step_;
        } else {
            f.shake_x = f.shake_y = 0, death_t_ = -1;
        }
    } else
        f.shake_x = opt.arena_shake_x, f.shake_y = opt.arena_shake_y;
    f.labels.clear();
    {
        const int st = m.ram[sym::v_gameState & 0x1fff] & 0x0f;
        f.hud.lives_on = f.hud.money_on = f.hud.ring_on = f.hud.stage_on = false;
        f.hud.seed.clear();
        f.hud.cost_x = f.hud.cost_y = -1;
        const bool over = st == 6 && m.ram[sym::v_lives & 0x1fff] == 1 && m.vdp.vram[(m.vdp.name_base() + 10 * 64 + 20) & 0x3fff] == 0xd7;
        const bool started = (m.ram[sym::v_gameState & 0x1fff] & 0x80) != 0;
        const bool ending = st == 8 && (m.ram[0xd800 & 0x1fff] & 1);
        const bool hud_state = !opt.arena && (((st == 10 || st == 8) && started && !ending) || over) && f.display_on;
        hud_run_ = hud_state ? std::min(3, hud_run_ + 1) : 0;
        if (hud_state && hud_run_ >= 3) {
            if (over && m.vdp.vram[(m.vdp.name_base() + 18 * 64 + 20) & 0x3fff] == 'C' + 0x90) f.hud.cost_x = 23 * 8 + 2, f.hud.cost_y = 18 * 8 - 5;
            auto icon = [&](uint32_t from, const int (*at)[3], int n, uint32_t* out, int mirror_piece = -1, uint32_t mirror_from = 0) {
                std::fill(out, out + 256, 0u);
                for (int q = 0; q < n; q++)
                    for (int row = 0; row < 8; row++) {
                        const bool mir = q == mirror_piece;
                        const uint32_t o = (mir ? mirror_from : from + uint32_t(at[q][2]) * 32) + uint32_t(row) * 4;
                        if (o + 3 >= m.rom.size()) continue;
                        for (int x = 0; x < 8; x++) {
                            int c = 0;
                            const int bx = mir ? x : 7 - x;
                            for (int b = 0; b < 4; b++) c |= ((m.rom[o + uint32_t(b)] >> bx) & 1) << b;
                            if (!c) continue;
                            const int px = at[q][0] + x, py = at[q][1] + row;
                            if (px < 0 || px >= 16 || py < 0 || py >= 16) continue;
                            const uint8_t col = m.vdp.cram[16 + c];
                            const uint32_t r = (col & 3) * 85u, g = ((col >> 2) & 3) * 85u, bl = ((col >> 4) & 3) * 85u;
                            out[py * 16 + px] = (r << 24) | (g << 16) | (bl << 8) | 0xffu;
                        }
                    }
            };
            if (opt.hud) {
                static const int face[4][3] = {{0, 0, 0}, {8, 0, 1}, {0, 8, 2}, {8, 8, 3}};
                f.hud.lives_on = !over;
                {
                    const uint8_t lv = m.ram[sym::v_lives & 0x1fff];
                    f.hud.lives = over ? 0 : (lv >> 4) * 10 + (lv & 0x0f);
                }
                icon(sym::rom__DATA_17191_, face, 4, f.hud.face);
            }
            if (opt.hud) {
                char d[8];
                snprintf(d, sizeof d, "%02X%02X%02X", m.ram[(sym::v_money + 2) & 0x1fff], m.ram[(sym::v_money + 1) & 0x1fff],
                         m.ram[sym::v_money & 0x1fff]);
                std::string v = d;
                while (v.size() > 1 && v[0] == '0') v.erase(0, 1);
                if (v != "0") v += "0";
                static const int bag[4][3] = {{1, 0, 0}, {9, 0, 1}, {0, 8, 2}, {8, 8, 3}};
                f.hud.money_on = !over;
                f.hud.money = v;
                icon(sym::rom_tiles_moneyBags, bag, 4, f.hud.bag);
            }
            if (opt.hud && !over && m.ram[sym::v_hasPowerBracelet & 0x1fff]) {
                static const int ring[4][3] = {{0, 0, 0}, {8, 0, 1}, {0, 8, 2}, {8, 8, 0}};
                f.hud.ring_on = true;
                icon(sym::rom_tiles_alexStates, ring, 4, f.hud.ring, 3, sym::rom__DATA_170F1_);
            }
            if (opt.hud && opt.run_stage >= 0 && !over) {
                const int rice[3][3] = {{opt.food_dx, 0, 0}, {2, 8, 1}, {10, 8, 2}};
                f.hud.stage_on = true;
                if (opt.show_seed) f.hud.seed = std::to_string(opt.run_seed);
                f.hud.stage = opt.run_final ? (opt.final_word.empty() ? std::string("FINAL") : opt.final_word) : std::to_string(opt.run_stage + 1) + "/" + std::to_string(opt.run_length);
                std::array<uint32_t, 24 * 16> big{};
                for (int q = 0; q < 3; q++)
                    for (int row = 0; row < 8; row++)
                        for (int x = 0; x < 8; x++) {
                            int c = 0;
                            for (int b = 0; b < 4; b++) {
                                const uint32_t o = sym::rom__DATA_1F0A9_ + uint32_t(q * 32 + row * 4 + b);
                                const uint8_t byte = opt.food_item ? opt.food_item[q * 32 + row * 4 + b] : (o < m.rom.size() ? m.rom[o] : 0);
                                c |= ((byte >> (7 - x)) & 1) << b;
                            }
                            const int px = rice[q][0] + x, py = rice[q][1] + row;
                            if (!c || px < 0 || px >= 24 || py < 0 || py >= 16) continue;
                            const uint8_t col = m.vdp.cram[16 + c];
                            big[size_t(py * 24 + px)] = ((col & 3) * 85u) << 24 | (((col >> 2) & 3) * 85u) << 16 | (((col >> 4) & 3) * 85u) << 8 | 0xffu;
                        }
                int x0 = 24, x1 = -1, y0 = 16, y1 = -1;
                for (int y = 0; y < 16; y++)
                    for (int x = 0; x < 24; x++)
                        if (big[size_t(y * 24 + x)]) x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
                std::fill(f.hud.rice, f.hud.rice + 256, 0u);
                if (x1 >= 0) {
                    const int ox = (16 - (x1 - x0 + 1)) / 2 - x0, oy = (16 - (y1 - y0 + 1) + 1) / 2 - y0;
                    for (int y = y0; y <= y1; y++)
                        for (int x = x0; x <= x1; x++) {
                            const int tx = x + ox, ty = y + oy;
                            if (tx >= 0 && tx < 16 && ty >= 0 && ty < 16) f.hud.rice[ty * 16 + tx] = big[size_t(y * 24 + x)];
                        }
                }
                if (!opt.food_item)
                    for (uint32_t& c : f.hud.rice)
                        if (c == 0x000000ffu) c = 0x555555ffu;
            }
        }
    }
    if (!opt.arena_hud.empty()) {
        static const uint32_t ink[5] = {0xff5040ff, 0x50a0ffff, 0x50e050ff, 0xffe040ff, 0xffffffff};
        for (int i = 0; false && i < 4 && i < int(opt.arena_hud.size()); i++) {
            const std::string& h = opt.arena_hud[size_t(i)];
            if (h.empty()) continue;
            const size_t bar = h.find('|');
            Frame::Label l{(i + 0.5f) / 4, 3, 1.0f, ink[i], bar == std::string::npos ? "" : h.substr(bar + 1), true, true};
            l.sub = h.substr(0, bar);
            l.sub_size = 0.5f;
            l.group = 0, l.min_s = "P0 999% ***";
            f.labels.push_back(l);
        }
        if (false && opt.arena_hud.size() > 4) {
            const std::string& w = opt.arena_hud[4];
            f.labels.push_back({0.5f, 80, 1.5f, ink[w.size() > 1 && w[1] >= '1' && w[1] <= '4' ? w[1] - '1' : 4], w, true, true});
        }
    }

    static const bool no_round = getenv("AK_NO_ROUND") != nullptr;
    if (art && !no_round && wide.locked && f.display_on && ((st_raw & 0x0f) == 10 || opt.arena)) {
        const int W = kCanvasW, H = kCanvasH;
        auto A = [&](int x, int y) -> uint8_t { return x < 0 || x >= W || y < 0 || y >= H ? 0 : uint8_t(f.canvas[size_t(y) * W + size_t(x)] >> 24); };
        auto is_sky = [&](int x, int y) { const uint8_t a = A(x, y); return (a & kPxContent) && (a & (kPxFar | kPxFill)); };
        auto is_solid = [&](int x, int y) { const uint8_t a = A(x, y); return (a & kPxContent) && !(a & (kPxFar | kPxFill)) && (a & kPxSolid); };
        auto sky_block = [&](int bx, int by) {
            return is_sky(bx + 8, by + 8) && is_sky(bx + 2, by + 2) && is_sky(bx + 13, by + 2) && is_sky(bx + 2, by + 13) && is_sky(bx + 13, by + 13);
        };
        auto solid_block = [&](int bx, int by) {
            return is_solid(bx + 8, by + 8) && is_solid(bx + 4, by + 4) && is_solid(bx + 11, by + 4) && is_solid(bx + 4, by + 1) && is_solid(bx + 11, by + 1);
        };
        auto boxy = [&](int bx, int by) {
            if (!wide.map) return true;
            const int tx = (bx - kMargin + wide.cam_x) >> 3, ty = (by - kVMargin + wide.cam_y) >> 3;
            for (int k = 0; k < 4; k++) {
                const int c = tx + (k & 1), r = ty + (k >> 1);
                if (c < 0 || r < 0 || c >= wide.map->cols || r >= wide.map->rows) return true;
                if ((wide.map->at(c, r) >> 13) != 4) return true;
            }
            return false;
        };
        constexpr int kR = 6;
        const int ox = ((-(wide.cam_x - kMargin)) % 16 + 16) % 16, oy = ((-(wide.cam_y - kVMargin)) % 16 + 16) % 16;
        for (int by = oy - 16; by < H; by += 16)
            for (int bx = ox - 16; bx < W; bx += 16) {
                if (!solid_block(bx, by) || !sky_block(bx, by - 16)) continue;
                static const bool round_debug = getenv("AK_ROUND_DEBUG") != nullptr;
                if (round_debug && wide.map) {
                    const int tx = (bx - kMargin + wide.cam_x) >> 3, ty = (by - kVMargin + wide.cam_y) >> 3;
                    if (tx >= 0 && ty >= 0 && tx + 1 < wide.map->cols && ty + 1 < wide.map->rows)
                        fprintf(stderr, "round? %d,%d flags %d %d %d %d side sky %d %d\n", bx, by, wide.map->at(tx, ty) >> 13, wide.map->at(tx + 1, ty) >> 13, wide.map->at(tx, ty + 1) >> 13, wide.map->at(tx + 1, ty + 1) >> 13, sky_block(bx - 16, by), sky_block(bx + 16, by));
                }
                if (boxy(bx, by)) continue;
                for (int side = 0; side < 2; side++) {
                    if (!sky_block(bx + (side ? 16 : -16), by)) continue;
                    const uint32_t edge = f.canvas[size_t(std::clamp(by, 0, H - 1)) * W + size_t(std::clamp(bx + 8, 0, W - 1))];
                    for (int dy = 0; dy < kR; dy++)
                        for (int dx = 0; dx < kR; dx++) {
                            const int x = side ? bx + 15 - dx : bx + dx, y = by + dy;
                            if (x < 0 || x >= W || y < 1 || y >= H) continue;
                            const double cx = kR - dx - 0.5, cy = kR - dy - 0.5, d = std::sqrt(cx * cx + cy * cy);
                            const size_t i = size_t(y) * W + size_t(x);
                            if (d > kR) f.canvas[i] = f.canvas[size_t(by - 1) * W + size_t(x)];
                            else if (d > kR - 1.25) f.canvas[i] = edge;
                            else continue;
                            if (S > 1) hi_set_[i] = 0;
                        }
                }
            }
    }

    prof::mark(3, "build: water, words");
    if (any_mat && memchr(mat_.data(), 1, mat_.size()) != nullptr) {
        constexpr int kBand = 14;
        const int W = kCanvasW, H = kCanvasH;
        std::vector<uint8_t> d(size_t(W) * H, kBand);
        for (size_t i = 0; i < d.size(); i++) {
            const uint8_t a = uint8_t(f.canvas[i] >> 24);
            if (!mat_[i] && (a & kPxContent) && !(a & kPxFar)) d[i] = 0;
        }
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                uint8_t& v = d[size_t(y) * W + x];
                if (x) v = std::min<uint8_t>(v, d[size_t(y) * W + x - 1] + 1);
                if (y) {
                    v = std::min<uint8_t>(v, d[size_t(y - 1) * W + x] + 1);
                    if (x) v = std::min<uint8_t>(v, d[size_t(y - 1) * W + x - 1] + 1);
                    if (x < W - 1) v = std::min<uint8_t>(v, d[size_t(y - 1) * W + x + 1] + 1);
                }
            }
        for (int y = H - 1; y >= 0; y--)
            for (int x = W - 1; x >= 0; x--) {
                uint8_t& v = d[size_t(y) * W + x];
                if (x < W - 1) v = std::min<uint8_t>(v, d[size_t(y) * W + x + 1] + 1);
                if (y < H - 1) {
                    v = std::min<uint8_t>(v, d[size_t(y + 1) * W + x] + 1);
                    if (x < W - 1) v = std::min<uint8_t>(v, d[size_t(y + 1) * W + x + 1] + 1);
                    if (x) v = std::min<uint8_t>(v, d[size_t(y + 1) * W + x - 1] + 1);
                }
            }
        auto luma = [](uint32_t c) { return (int)(((c >> 16) & 255) * 3 + ((c >> 8) & 255) * 6 + (c & 255)); };
        uint32_t mortar = 0;
        int dark = 1 << 30;
        for (size_t i = 0; i < d.size(); i++)
            if (mat_[i] && d[i] < kBand && luma(mat_orig_[i]) < dark) dark = luma(mat_orig_[i]), mortar = mat_orig_[i];
        const int ox = wide.locked ? wide.cam_x - kMargin : 0, oy = wide.locked ? wide.cam_y - kVMargin : 0;
        std::vector<int32_t> label(size_t(W) * H, -1);
        std::vector<uint8_t> keep(size_t(W) * H, 0);
        std::vector<int32_t> stack, members;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const size_t s0 = size_t(y) * W + x;
                if (!mat_[s0] || d[s0] >= kBand || label[s0] >= 0 || mat_orig_[s0] == mortar) continue;
                members.clear();
                stack.assign(1, int32_t(s0));
                label[s0] = int32_t(s0);
                int dmin = kBand;
                while (!stack.empty()) {
                    const int32_t i = stack.back();
                    stack.pop_back();
                    members.push_back(i);
                    dmin = std::min<int>(dmin, d[i]);
                    const int cx = i % W, cy = i / W;
                    const int32_t nb[4] = {cx ? i - 1 : -1, cx < W - 1 ? i + 1 : -1, cy ? i - W : -1, cy < H - 1 ? i + W : -1};
                    for (int32_t n : nb)
                        if (n >= 0 && mat_[n] && label[n] < 0 && mat_orig_[n] != mortar) {
                            label[n] = int32_t(s0);
                            stack.push_back(n);
                        }
                }
                if (members.size() > 256) continue;
                float t = 1.0f - float(dmin) / kBand;
                t = t * t;
                uint32_t h = uint32_t(x + ox) * 0x9e3779b1u ^ uint32_t(y + oy) * 0x85ebca77u;
                h ^= h >> 15;
                h *= 0x2c1b3c6du;
                h ^= h >> 12;
                if (dmin > 1 && (h & 0xffff) / 65536.0f >= t) continue;
                for (int32_t i : members) keep[i] = 1;
            }
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const size_t i = size_t(y) * W + x;
                if (!mat_[i]) continue;
                bool k = keep[i];
                if (!k && mat_orig_[i] == mortar)
                    for (int dy = -1; dy <= 1 && !k; dy++)
                        for (int dx = -1; dx <= 1 && !k; dx++) {
                            const int nx = x + dx, ny = y + dy;
                            if (nx >= 0 && ny >= 0 && nx < W && ny < H && keep[size_t(ny) * W + nx]) k = true;
                        }
                if (!k && mat_orig_[i] == mortar && d[i] <= 1) k = true;
                if (k) {
                    f.canvas[i] = (f.canvas[i] & 0xff000000u) | mat_orig_[i];
                    for (int sy = 0; sy < S; sy++)
                        for (int sx = 0; sx < S; sx++)
                            if (S > 1) hi_px(i, sx, sy) = 0xff000000u | mat_orig_[i];
                }
            }
    }
    prof::mark(4, "build: materials");
    if (map_screen && opt.art && !opt.art->empty() && opt.art->tiles()) {
        const int ps = opt.art->scale(), n = 8 * ps;
        for (int y = 144; y < sms::kHeight; y++) {
            const sms::LineState& ls = rec.line[y];
            if (!(ls.reg[1] & 0x40)) continue;
            const uint16_t nt = (ls.reg[2] & 0x0e) << 10;
            for (int x = 8; x < sms::kWidth; x++) {
                const uint8_t vs = (ls.reg[0] & 0x80) && x >= 192 ? 0 : ls.vscroll;
                const int row = (y + vs) % 224, bx = (x - f.hscroll[y]) & 255;
                const uint16_t e = vram[nt + row / 8 * 64 + (bx >> 3) * 2] | (vram[nt + row / 8 * 64 + (bx >> 3) * 2 + 1] << 8);
                const ArtPack::Entry r = opt.art->find(vram + (e & 0x1ff) * 32, ls.cram + ((e & 0x800) ? 16 : 0));
                if (!r.px) continue;
                const int ax = (bx & 7) * ps, ay = (row & 7) * ps;
                const uint32_t v = opt.art->pixel(r, (e & 0x200) ? n - 1 - ax : ax, (e & 0x400) ? n - 1 - ay : ay, x * ps, row * ps);
                uint32_t& o = f.canvas[size_t(y + kVMargin) * kCanvasW + kMargin + x];
                if ((v >> 24) >= 128) o = (o & 0xff000000u) | (v & 0xffffff);
            }
        }
    }
    if (map_screen) {
        const sms::LineState& ls = rec.line[152];
        const uint16_t nt = (ls.reg[2] & 0x0e) << 10;
        auto tile = [&](int row, int col) { return (vram[nt + row * 64 + col * 2] | vram[nt + row * 64 + col * 2 + 1] << 8) & 0x1ff; };
        bool square = ls.vscroll == 0 && tile(19, 1) == 0xbc && tile(19, 2) == 0xbd && tile(20, 1) == 0xbe && tile(20, 2) == 0xbf;
        for (int y = 152; y < 160 && square; y++) square = f.hscroll[y] == 0;
        if (square)
            for (int y = 152; y < 160; y++) {
                uint32_t* row = &f.canvas[size_t(y + kVMargin) * kCanvasW + kMargin];
                const uint32_t blank = row[24];
                for (int x = 24; x > 8; x--) row[x] = row[x - 1];
                row[8] = blank;
            }
    }
    if (art && bag_tile[0] != 0xffff && (m.ram[sym::v_gameState & 0x1fff] & 0x0f) != 11) {
        static const int kDac[8] = {0, 52, 87, 116, 144, 172, 206, 255};
        auto item = [&](int x, int y) {
            if (x < 0 || y < 0 || x >= kCanvasW || y >= kCanvasH) return false;
            const uint8_t a = uint8_t(f.canvas[size_t(y) * kCanvasW + x] >> 24);
            return (a & (kPxContent | kPxFar | kPxFill | kPxNoCast | kPxSolid)) == (kPxContent | kPxNoCast | kPxSolid);
        };
        auto same = [&](int x, int y, uint32_t c) { return item(x, y) && (f.canvas[size_t(y) * kCanvasW + x] & 0xffffff) == c; };
        auto down = [&](uint32_t v) {
            int best = 0;
            for (int i = 1; i < 8; i++)
                if (std::abs(kDac[i] - int(v)) < std::abs(kDac[best] - int(v))) best = i;
            return uint32_t(kDac[std::max(best - 1, 0)]);
        };
        std::vector<std::pair<size_t, uint32_t>> shade;
        constexpr uint32_t kItemMask = uint32_t(kPxContent | kPxFar | kPxFill | kPxNoCast | kPxSolid) << 24;
        constexpr uint32_t kItemBits = uint32_t(kPxContent | kPxNoCast | kPxSolid) << 24;
        for (int y = 0; y < kCanvasH; y++) {
            const uint32_t* row = f.canvas + size_t(y) * kCanvasW;
            uint32_t any = 0;
            for (int x = 0; x < kCanvasW; x++) any |= uint32_t((row[x] & kItemMask) == kItemBits);
            if (!any) continue;
            for (int x = 0; x < kCanvasW; x++) {
                if (!item(x, y)) continue;
                const uint32_t c = f.canvas[size_t(y) * kCanvasW + x] & 0xffffff;
                const int r = int(c >> 16), g = int((c >> 8) & 0xff), b = int(c & 0xff);
                if (0.299 * r + 0.587 * g + 0.114 * b < 200.0) continue;
                const bool R = same(x + 1, y, c), L = same(x - 1, y, c), D = same(x, y + 1, c), U = same(x, y - 1, c);
                const bool body = (R && D && same(x + 1, y + 1, c)) || (L && D && same(x - 1, y + 1, c)) ||
                                  (R && U && same(x + 1, y - 1, c)) || (L && U && same(x - 1, y - 1, c));
                if (!body) continue;
                const bool thickV = U && same(x, y - 2, c), thickH = L && same(x - 2, y, c);
                if ((!D && item(x, y + 1) && thickV) || (!R && item(x + 1, y) && thickH))
                    shade.push_back({size_t(y) * kCanvasW + x, down(uint32_t(r)) << 16 | down(uint32_t(g)) << 8 | down(uint32_t(b))});
            }
        }
        for (const auto& [i, v] : shade) f.canvas[i] = (f.canvas[i] & 0xff000000u) | v;
    }
    const ArtPack::Backdrop* door_bd = art && cragg_room == 34 ? art->backdrop(0x01, 35) : nullptr;
    if (door_bd && (door_bd->level != 35 || door_bd->layers.empty())) door_bd = nullptr;
    if (static const bool door_old = getenv("AK_DOOR_VIEW_OLD") != nullptr; door_bd && !door_old) {
        const ArtPack::Layer& bl = door_bd->layers[0];
        const sms::LineState& lt = rec.line[0];
        const uint16_t nt0 = (lt.reg[2] & 0x0e) << 10;
        auto colour_at = [&](int x, int y) {
            const int row = (y + lt.vscroll) % 224, c = ((x - lt.reg[8]) & 255) >> 3;
            const uint16_t e = vram[nt0 + row / 8 * 64 + c * 2] | (vram[nt0 + row / 8 * 64 + c * 2 + 1] << 8);
            return l0.cram[tpv(e, ((x - lt.reg[8]) & 255) & 7, row & 7) | ((e & 0x800) ? 16 : 0)] & 63;
        };
        int c0 = 99, c1 = -1, r0 = 99, r1 = -1;
        for (int r = 0; r < 24; r++)
            for (int c = 1; c < 32; c++) {
                bool plain = true;
                for (int py = 0; py < 8 && plain; py++)
                    for (int px = 0; px < 8 && plain; px++) plain = colour_at(c * 8 + px, r * 8 + py) == 0x30;
                if (plain) c0 = std::min(c0, c), c1 = std::max(c1, c), r0 = std::min(r0, r), r1 = std::max(r1, r);
            }
        if (c1 >= 0 && c1 - c0 < 6 && r1 - r0 < 10 && bl.w > 0 && bl.h > 0) {
            for (int y = std::max(0, r0 * 8 - 7); y < (r1 + 1) * 8; y++)
                for (int x = std::max(8, c0 * 8 - 7); x < std::min(256, (c1 + 1) * 8 + 7); x++) {
                    if (colour_at(x, y) != 0x30) continue;
                    const int ly = std::clamp(y - bl.top, 0, bl.h - 1), lx = ((x % bl.w) + bl.w) % bl.w;
                    const uint32_t rgb = bl.px[size_t(ly) * bl.w + lx] & 0xffffffu;
                    const size_t i = size_t(y + kVMargin) * kCanvasW + size_t(x + kMargin);
                    f.canvas[i] = (f.canvas[i] & 0xff000000u) | rgb;
                    if (S > 1) {
                        for (int sy = 0; sy < S; sy++)
                            for (int sx = 0; sx < S; sx++) hi_px(i, sx, sy) = 0xff000000u | rgb;
                        hi_set_[i] = 1;
                    }
                }
        }
    }
    if (art && gold_wall && kMargin >= kGoldPassage + 3) {
        static constexpr uint32_t edge[3] = {0x905700u, 0xac7400u, 0xce9000u};
        auto shade_to = [](uint32_t c, uint32_t t) {
            uint32_t out = c & 0xff000000u;
            for (int sh = 0; sh <= 16; sh += 8) out |= std::min((c >> sh) & 0xffu, (t >> sh) & 0xffu) << sh;
            return out;
        };
        auto open_px = [&](size_t i) { return !((f.canvas[i] >> 24) & kPxContent) || ((f.canvas[i] >> 24) & kPxFar); };
        for (int y = 0; y < sms::kHeight; y++) {
            const size_t row = size_t(y + kVMargin) * kCanvasW;
            if (!open_px(row + size_t(kMargin - kGoldPassage))) continue;
            for (int k = 0; k < 3; k++) {
                const size_t i = row + size_t(kMargin - kGoldPassage - 1 - k);
                if (open_px(i)) continue;
                if (S > 1 && !hi_set_[i]) {
                    for (int sy = 0; sy < S; sy++)
                        for (int sx = 0; sx < S; sx++) hi_px(i, sx, sy) = 0xff000000u | (f.canvas[i] & 0xffffff);
                    hi_set_[i] = 1;
                }
                f.canvas[i] = shade_to(f.canvas[i], edge[k]);
                if (S > 1)
                    for (int sy = 0; sy < S; sy++)
                        for (int sx = 0; sx < S; sx++) hi_px(i, sx, sy) = shade_to(hi_px(i, sx, sy), edge[k]);
            }
        }
    }
    if (const ArtPack::Backdrop* bd = gold_door ? art->backdrop(0x01, 34) : nullptr;
        bd && bd->level == 34 && !bd->layers.empty() && bd->layers[0].w > 0 && bd->layers[0].h > 0) {
        const ArtPack::Layer& bl = bd->layers[0];
        for (int dy = 0; dy < 48; dy++)
            for (int dx = 0; dx < 32; dx++) {
                const uint16_t e = gold_door_tile(dx >> 3, dy >> 3);
                if ((l0.cram[tile_pixel(vram, e, dx & 7, dy & 7) | ((e & 0x800) ? 16 : 0)] & 63) != 0x30) continue;
                const int y = kGoldDoorY + dy, x = kGoldDoorX + dx;
                const int ly = std::clamp(y - bl.top, 0, bl.h - 1), lx = (kBlueDoorX + dx) % bl.w;
                const uint32_t rgb = bl.px[size_t(ly) * bl.w + lx] & 0xffffffu;
                const size_t i = size_t(y + kVMargin) * kCanvasW + size_t(x + kMargin);
                if (!((f.canvas[i] >> 24) & kPxContent)) continue;
                f.canvas[i] = (f.canvas[i] & 0xff000000u) | rgb;
                if (S > 1) {
                    for (int sy = 0; sy < S; sy++)
                        for (int sx = 0; sx < S; sx++) hi_px(i, sx, sy) = 0xff000000u | rgb;
                    hi_set_[i] = 1;
                }
            }
    }
    if (S > 1)
        for (size_t i = 0; i < size_t(kCanvasW) * kCanvasH; i++)
            if (!hi_set_[i])
                for (int sy = 0; sy < S; sy++)
                    for (int sx = 0; sx < S; sx++) hi_px(i, sx, sy) = 0xff000000u | f.canvas[i];

    for (int cy = 0; cy < kCanvasH; cy++) {
        const int y = cy - kVMargin;
        const int ly = y < 0 ? 0 : y >= sms::kHeight ? sms::kHeight - 1 : y;
        int d = 0;
        if (prev && prev->valid) d = wrap_signed(int(f.hscroll[ly]) - int(prev->hscroll[ly]), 256);
        if (std::abs(d) > 16) d = 0;
        f.line_dx[cy] = float(d);
    }

    prof::mark(5, "build: hi, lines");
    f.sprites.clear();
    f.sprite_clip_x = ((l0.reg[0] & 0x20) || frame_masked) && !(wide.locked && opt.widescreen && opt.fill_left_column) ? 8 : -10000;
    if (static const bool col_old = getenv("AK_SPRITE_COLUMN_OLD") != nullptr; cragg_room && opt.fill_left_column && !col_old)
        f.sprite_clip_x = -10000;
    if (f.display_on) {
        const uint16_t sat = (l0.reg[5] & 0x7e) << 7;
        const bool tall = (l0.reg[1] & 0x02) != 0;
        std::vector<Sprite> unseen_cand;
        for (int i = 0; i < 64; i++) {
            const int sy = vram[sat + i];
            if (sy == 0xd0) break;
            Sprite s;
            s.y = int16_t(sy + 1 > 240 ? sy + 1 - 256 : sy + 1);
            s.x = int16_t(vram[sat + 0x80 + i * 2] - ((l0.reg[0] & 0x08) ? 8 : 0));
            s.tile = vram[sat + 0x81 + i * 2];
            if (tall) s.tile &= 0xfe;
            s.tall = tall;
            s.index = uint8_t(i);
            if (s.y >= sms::kHeight) continue;
            {
                bool unseen = true;
                const uint16_t sb = (l0.reg[6] & 0x04) << 11;
                for (int py = 0; py < (tall ? 16 : 8) && unseen; py++) {
                    const int y = s.y + py;
                    if (y < 0 || y >= sms::kHeight) continue;
                    const sms::LineState& ls = rec.line[y];
                    const uint16_t nt = (ls.reg[2] & 0x0e) << 10;
                    const int row = (y + ls.vscroll) % 224;
                    for (int px = 0; px < 8 && unseen; px++) {
                        const int x = s.x + px;
                        const int ci = tile_pixel(vram + sb, uint16_t(s.tile + (py >> 3)), px, py & 7);
                        if (!ci || x < 0 || x >= sms::kWidth) continue;
                        const int bx = (x - ((ls.reg[0] & 0x40) && y < 16 ? 0 : ls.reg[8])) & 255;
                        const uint16_t e = vram[nt + row / 8 * 64 + (bx >> 3) * 2] | (vram[nt + row / 8 * 64 + (bx >> 3) * 2 + 1] << 8);
                        const int bi = tpv(e, bx & 7, row & 7);
                        const int bc = bi | ((e & 0x800) ? 16 : 0);
                        if ((e & 0x1000) && bi) continue;
                        if ((ls.cram[16 + ci] & 63) != (ls.cram[bc] & 63)) unseen = false;
                    }
                }
                if (unseen) {
                    unseen_cand.push_back(s);
                    continue;
                }
                unseen_tile_[s.tile] = 0;
            }
            f.sprites.push_back(s);
        }
        static const bool unseen_dbg = getenv("AK_UNSEEN_DEBUG") != nullptr;
        const int sh = tall ? 16 : 8;
        for (const Sprite& u : unseen_cand) {
            bool piece = false;
            for (const Sprite& c : f.sprites)
                piece |= std::abs(c.x - u.x) <= 8 && std::abs(c.y - u.y) <= sh && std::abs(int(c.tile) - int(u.tile)) <= (tall ? 4 : 2);
            if (piece) {
                if (unseen_dbg) fprintf(stderr, "kept f%u %d,%d tile %d\n", f.number, u.x, u.y, u.tile);
                unseen_tile_[u.tile] = 0;
                f.sprites.push_back(u);
                continue;
            }
            if (unseen_dbg) fprintf(stderr, "unseen f%u %d,%d tile %d\n", f.number, u.x, u.y, u.tile);
            unseen_tile_[u.tile] = 1;
        }
    }
    static const bool ff_old = getenv("AK_FF_PICTURE_OLD") && atoi(getenv("AK_FF_PICTURE_OLD")) != 0;
    if (!ff_old && prev_sprites_n_ + 1 != f.number) prev_sprites_.clear();
    prev_sprites_n_ = f.number;
    {
        const int h = (l0.reg[1] & 0x02) ? 16 : 8;
        std::vector<Sprite> add;
        std::vector<Drop> dropped;
        for (const Sprite& p0 : prev_sprites_) {
            Sprite p = p0;
            if (p.extra || p.alpha < 1) continue;
            if (p0.x >= sms::kWidth - 16 || p0.x < 8) continue;
            {
                const int cy = std::clamp(p.y + kVMargin, 0, kCanvasH - 1);
                p.x = int16_t(p.x + int(std::lround(f.line_dx[cy])));
            }
            bool here = false;
            for (const Sprite& c : f.sprites)
                if (!c.extra && c.tile == p.tile && std::abs(c.x - p.x) <= 10 && std::abs(c.y - p.y) <= 10) { here = true; break; }
            if (here) continue;
            for (const Sprite& c : f.sprites)
                if (!c.extra && std::abs(c.x - p.x) <= 2 && std::abs(c.y - p.y) <= 2) { here = true; break; }
            if (here) continue;
            int mx = int(p.x) - p0.x, my = 0;
            {
                int nb = 0, found = 0;
                bool same = true;
                for (const Sprite& q : prev_sprites_) {
                    if (&q == &p0 || std::abs(q.x - p0.x) > 8 || std::abs(q.y - p0.y) > h) continue;
                    nb++;
                    int bx = 0, by = 0, bd = 1 << 30;
                    for (const Sprite& c : f.sprites) {
                        if (c.extra || c.tile != q.tile) continue;
                        const int dx = c.x - q.x, dy = c.y - q.y;
                        if (std::abs(dx) > 8 || std::abs(dy) > 8 || dx * dx + dy * dy >= bd) continue;
                        bd = dx * dx + dy * dy, bx = dx, by = dy;
                    }
                    if (bd == 1 << 30) continue;
                    if (found && (std::abs(bx - mx) > 1 || std::abs(by - my) > 1)) same = false;
                    if (!found) mx = bx, my = by;
                    found++;
                }
                if (!same || (found && found < nb)) continue;
                p.x = int16_t(p0.x + mx);
                p.y = int16_t(p0.y + my);
            }
            {
                bool fresh = false;
                for (const Sprite& c : f.sprites) {
                    if (c.extra || std::abs(c.x - p.x) > 8 || std::abs(c.y - p.y) > h) continue;
                    bool known = false;
                    for (const Sprite& q : prev_sprites_)
                        if (q.tile == c.tile && std::abs(q.x - c.x) <= 9 && std::abs(q.y - c.y) <= 9) { known = true; break; }
                    if (!known) { fresh = true; break; }
                }
                if (fresh) continue;
            }
            int crowd = 0;
            for (const Sprite& c : f.sprites)
                if (!c.extra && c.y < p.y + h && c.y + h > p.y) crowd++;
            if (crowd < 7) continue;
            bool before = false;
            for (const auto& d : drops_)
                if (d.tile == p.tile && f.number - d.frame <= 4 && std::abs(d.x - p.x) <= 16 && std::abs(d.y - p.y) <= 16) before = true;
            dropped.push_back({p.tile, p.x, p.y, f.number});
            if (before) add.push_back(p);
        }
        drops_.erase(std::remove_if(drops_.begin(), drops_.end(), [&](const Drop& d) { return f.number - d.frame > 4; }),
                     drops_.end());
        drops_.insert(drops_.end(), dropped.begin(), dropped.end());
        prev_sprites_.clear();
        for (const Sprite& c : f.sprites) if (!c.extra) prev_sprites_.push_back(c);
        static const bool hold_dbg = getenv("AK_HOLD_DEBUG") != nullptr;
        if (!add.empty() && hold_dbg) { fprintf(stderr, "hold frame %u: %zu", f.number, add.size()); for (const Sprite& p : add) fprintf(stderr, " [t%d %d,%d]", p.tile, p.x, p.y); fprintf(stderr, "\n"); }
        for (Sprite& p : add) {
            p.index = 63;
            f.sprites.push_back(p);
        }
    }
    prof::mark(6, "build: sprites");
    if (static const bool bd_only = getenv("AK_BACKDROP_ONLY") != nullptr; bd_only) {
        for (uint32_t& c : f.canvas)
            if (!((c >> 24) & kPxFar)) c = 0;
        f.canvas_hi.clear();
    }
    const uint16_t sbase = (l0.reg[6] & 0x04) << 11;
    const uint8_t* spr = vram + sbase;
    std::vector<uint8_t> boom_vram;
    {
        static const bool boom_old = getenv("AK_BIKE_BOOM_OLD") != nullptr;
        bool boom = false;
        for (int k = 0; k < 30 && !boom; k++) boom = (m.ram[(sym::v_entities + k * 32) & 0x1fff] & 0x7f) == 0x03;
        f.boom = boom;
        constexpr int kBoomTile = 0x11, kBoomTiles = 14;
        const size_t src = sym::rom__DATA_1D429_;
        if (!boom_old && !opt.arena && (boom || (prev && prev->valid && prev->boom)) && src + kBoomTiles * 32 <= m.rom.size() &&
            memcmp(spr + kBoomTile * 32, &m.rom[src], kBoomTiles * 32)) {
            boom_vram.assign(spr, spr + 256 * 32);
            memcpy(&boom_vram[kBoomTile * 32], &m.rom[src], kBoomTiles * 32);
            spr = boom_vram.data();
        }
    }
    static const char* atlas_dbg = getenv("AK_ATLAS_DEBUG");
    const bool atlas_keep = S == 1 && !atlas_dbg;
    if (atlas_keep && atlas_key_.size() != 256 * 56) atlas_key_.assign(256 * 56, 0), atlas_px_.assign(256 * 64, 0), atlas_ok_.assign(256, 0);
    auto own16_rgb = [&](int code) -> uint32_t {
        static const int dac[8] = {0, 52, 87, 116, 144, 172, 206, 255};
        auto lv = [](int v) {
            int best = 0;
            for (int i = 1; i < 8; i++)
                if (std::abs(dac[i] - v) < std::abs(dac[best] - v)) best = i;
            return best;
        };
        if (code == 1) return 0xff000000u | rgb_of(l0.cram[16 + (opt.own16_outline & 15)]);
        const uint32_t c = rgb_of(l0.cram[16 + (opt.own16_colour & 15)]);
        int m[3] = {lv(int(c >> 16) & 255), lv(int(c >> 8) & 255), lv(int(c) & 255)};
        auto warm = [](int* q) {
            const int top = std::max(q[0], std::max(q[1], q[2]));
            if (top < 7) {
                const int r = (q[0] > 0 || (q[1] == 0 && q[2] == 0)) ? std::min(7, q[0] + 1) : 0;
                const int g = (q[1] > 0 || (q[0] == 0 && q[2] == 0)) ? std::min(7, q[1] + 1) : 0;
                q[0] = r, q[1] = g;
            } else if (q[0] == 7 && q[1] == 7) q[2] = std::min(7, q[2] + 1);
            else q[0] = std::min(7, q[0] + 1), q[1] = std::min(7, q[1] + 1);
        };
        auto cool = [](int* q) {
            if (std::max(q[0], std::max(q[1], q[2])) <= 1) return;
            if (q[2] > std::max(q[0], q[1])) q[2] = std::max(0, q[2] - 1);
            q[0] = std::max(0, q[0] - 1), q[1] = std::max(0, q[1] - 1);
        };
        if (code == 2) m[0] /= 2, m[1] /= 2, m[2] /= 2;
        else if (code == 3) warm(m);
        else if (code == 5) cool(m);
        else if (code == 6) cool(m), cool(m);
        return 0xff000000u | uint32_t(dac[m[0]]) << 16 | uint32_t(dac[m[1]]) << 8 | uint32_t(dac[m[2]]);
    };
    f.flash_steady = 0;
    bool flash_story = false, flash_arena = false;
    {
        static const bool flash_old = getenv("AK_INVINC_FLASH_OLD") != nullptr;
        static const bool no_fx = getenv("AK_NO_SPRITE_FX") != nullptr;
        const uint8_t act = m.ram[sym::v_alexActionState & 0x1fff], c4 = l0.cram[16 + 4] & 63;
        if (art && !flash_old && !no_fx) {
            if (!opt.arena) flash_story = (act == 1 || act == 2) && (c4 == 0x33 || c4 == 0x3f);
            else
                for (int t = 0; t < 256 && !flash_arena; t++) flash_arena = opt.flash_ci[size_t(t)] != 0;
        }
        if (flash_story || flash_arena) f.flash_steady = 0xff000000u | rgb_of(0x03);
    }
    auto flashes = [&](int t, int px, int py, int ci) {
        if (flash_story) return ci == 4;
        return flash_arena && ci && ci == opt.flash_ci[size_t(t)] && ((opt.flash_mask[size_t(t)] >> (py * 8 + px)) & 1);
    };
    for (int t = 0; t < 256; t++) {
        const int ax = (t & 15) * 8, ay = (t >> 4) * 8;
        if (art && opt.own16[size_t(t)]) {
            const uint8_t* q = opt.own16[size_t(t)];
            for (int py = 0; py < 8; py++)
                for (int px = 0; px < 8; px++) {
                    const uint32_t v = q[py * 8 + px] ? own16_rgb(q[py * 8 + px]) : 0;
                    f.atlas[(ay + py) * 128 + ax + px] = v;
                    for (int sy = 0; sy < S && S > 1; sy++)
                        for (int sx = 0; sx < S; sx++) f.atlas_hi[size_t(ay * S + py * S + sy) * size_t(128 * S) + size_t(ax * S + px * S + sx)] = v;
                }
            if (atlas_keep) atlas_ok_[size_t(t)] = 0;
            continue;
        }
        uint8_t key[56] = {};
        const bool keep = atlas_keep && !(flash_arena && opt.flash_mask[size_t(t)]);
        if (atlas_keep && !keep) atlas_ok_[size_t(t)] = 0;
        if (keep) {
            memcpy(key, spr + t * 32, 32);
            memcpy(key + 32, l0.cram + 16, 16);
            uint32_t bgk = rgb_of(l0.cram[dom]);
            if (f.flash_steady) bgk ^= 0x01000000u;
            const uintptr_t ak = uintptr_t(art);
            memcpy(key + 48, &bgk, 4);
            memcpy(key + 52, &ak, std::min(sizeof ak, size_t(4)));
            if (atlas_ok_[size_t(t)] && atlas_art_ == art && !memcmp(&atlas_key_[size_t(t) * 56], key, 56)) {
                for (int py = 0; py < 8; py++) memcpy(&f.atlas[(ay + py) * 128 + ax], &atlas_px_[size_t(t) * 64 + py * 8], 32);
                continue;
            }
        }
        const uint32_t* r = art_tiles ? ArtPack::first(art->find(spr + t * 32, l0.cram + 16)) : nullptr;
        bool hidden_tile = false;
        if (art) {
            hidden_tile = true;
            for (int py = 0; py < 8 && hidden_tile; py++)
                for (int px = 0; px < 8 && hidden_tile; px++) {
                    const int ci = tile_pixel(spr, uint16_t(t), px, py);
                    if (ci) hidden_tile = false;
                }
        }
        bool clear[64] = {};
        if (atlas_dbg) {
            for (const Sprite& sp : f.sprites)
                if ((sp.tile == t || (sp.tall && sp.tile + 1 == t)) && sp.y == atoi(atlas_dbg)) {
                    int nz = 0, ra = 0;
                    for (int q = 0; q < 64; q++) {
                        nz += tile_pixel(spr, uint16_t(t), q & 7, q >> 3) != 0;
                        if (r) ra += (r[(q >> 3) * S * 8 * S + (q & 7) * S] >> 24) >= 128;
                    }
                    fprintf(stderr, "atlas tile %d at %d,%d: game px %d, redraw %s px %d, hidden %d, alpha %.2f extra %d\n", t, sp.x, sp.y, nz, r ? "yes" : "no", ra, hidden_tile, sp.alpha, sp.extra);
                }
        }
        const int n = 8 * S, AW = 128 * S;
        const uint32_t bg_rgb = rgb_of(l0.cram[dom]);
        auto near_rgb = [](uint32_t a, uint32_t b) {
            if (!(a >> 24)) return false;
            for (int sh = 0; sh < 24; sh += 8)
                if (std::abs(int((a >> sh) & 255) - int((b >> sh) & 255)) > 40) return false;
            return true;
        };
        uint32_t fill_rgb = 0;
        if (r) {
            int zeros = 0, best = 0;
            uint32_t seen[64];
            int cnt[64], ns = 0;
            for (int q = 0; q < 64; q++) {
                if (tile_pixel(spr, uint16_t(t), q & 7, q >> 3)) continue;
                zeros++;
                const uint32_t c = r[(q >> 3) * S * n + (q & 7) * S];
                if ((c >> 24) < 128 || std::max({(c >> 16) & 255u, (c >> 8) & 255u, c & 255u}) < 96) continue;
                int k = 0;
                while (k < ns && !near_rgb(seen[k] | 0xff000000u, c | 0xff000000u)) k++;
                if (k == ns) seen[ns] = c, cnt[ns++] = 0;
                if (++cnt[k] > best) best = cnt[k], fill_rgb = c | 0xff000000u;
            }
            if (best < 6 || best * 2 < zeros) fill_rgb = 0;
        }
        for (int py = 0; py < 8; py++)
            for (int px = 0; px < 8; px++) {
                uint32_t& o = f.atlas[(ay + py) * 128 + ax + px];
                const int ci = tile_pixel(spr, uint16_t(t), px, py);
                const bool gone = hidden_tile || clear[py * 8 + px];
                const uint32_t game = ci && !gone ? (rgb_of(l0.cram[16 + ci]) | (flashes(t, px, py, ci) ? 0xfe000000u : 0xff000000u)) : 0;
                if (gone) {
                    o = 0;
                } else if (r) {
                    const uint32_t c = r[py * S * n + px * S];
                    o = (c >> 24) >= 128 ? (c | 0xff000000u) : 0;
                    if (!ci && (near_rgb(o, bg_rgb) || (fill_rgb && near_rgb(o, fill_rgb)))) o = 0;
                } else {
                    o = game;
                }
                if (S > 1)
                    for (int sy = 0; sy < S; sy++)
                        for (int sx = 0; sx < S; sx++) {
                            uint32_t v = game;
                            if (r && !gone) {
                                const uint32_t c = r[(py * S + sy) * n + px * S + sx];
                                v = (c >> 24) >= 128 ? (c | 0xff000000u) : 0;
                                if (!ci && (near_rgb(v, bg_rgb) || (fill_rgb && near_rgb(v, fill_rgb)))) v = 0;
                            }
                            f.atlas_hi[size_t(ay * S + py * S + sy) * AW + ax * S + px * S + sx] = v;
                        }
            }
        if (keep) {
            memcpy(&atlas_key_[size_t(t) * 56], key, 56);
            for (int py = 0; py < 8; py++) memcpy(&atlas_px_[size_t(t) * 64 + py * 8], &f.atlas[(ay + py) * 128 + ax], 32);
            atlas_ok_[size_t(t)] = 1;
        }
    }
    atlas_art_ = art;

    prof::mark(7, "build: atlas");
    bool held_pic = false;
    bool pause_held = false;
    {
        if (art && (st_now == 7 || (st_now == 10 && box_closed_ < 3)) && prev && prev->valid && wide.locked && prev->art_scale == f.art_scale &&
            prev->cam_x == f.cam_x && prev->cam_y == f.cam_y) {
            for (int y = 0; y < kCanvasH; y++)
                for (int x = 0; x < kCanvasW; x++) {
                    if (x >= kMargin && x < kMargin + sms::kWidth) continue;
                    const size_t i = size_t(y) * kCanvasW + x;
                    f.canvas[i] = prev->canvas[i];
                    if (S > 1)
                        for (int sy = 0; sy < S; sy++)
                            for (int sx = 0; sx < S; sx++) hi_px(i, sx, sy) = prev->canvas_hi[(i / kCanvasW * S + sy) * HW + (i % kCanvasW) * S + sx];
                }
        }
        bool blank_now = false, shop_draw = false, box_blank = false;
        if (art && prev && prev->valid && f.display_on && (st_now == 5 || st_now == 7 || st_now == 9 || st_raw == 0x8a)) {
            int n = 0, total = 0;
            for (int y = kVMargin; y < kVMargin + sms::kHeight; y += 2)
                for (int x = kMargin + 8; x < kMargin + sms::kWidth - 8; x += 2) {
                    const uint8_t a = uint8_t(f.canvas[size_t(y) * kCanvasW + x] >> 24);
                    total++;
                    if ((a & kPxContent) && !(a & (kPxFar | kPxFill))) n++;
                }
            const bool scrolling = f.vscroll != prev->vscroll || f.hscroll[sms::kHeight / 2] != prev->hscroll[sms::kHeight / 2];
            blank_now = st_now != 5 && n * 100 < total * 3 && !scrolling;
            if ((st_now == 9 || (st_now == 10 && box_closed_ < 4)) && n * 5 < total && n * 2 < last_n_) blank_now = true;
            if (st_now == 7 && n * 5 < total && n * 2 < last_n_) blank_now = box_blank = true;
            last_n_ = n;
            shop_draw = st_now == 5 && n > 0 && n * 5 < total;
        }
        if (art && prev && prev->valid && !f.display_on && had_content_ && (st_now == 5 || st_now == 9 || st_now == 10) &&
            (box_closed_ <= 2 || st_now == 9))
            blank_now = true;
        if (blank_now && st_now == 9) jk_ready_ = 10;
        static const bool shop_blink = getenv("AK_SHOP_BLINK") != nullptr;
        const bool shop_off = !art && !shop_blink && prev && prev->valid && prev->display_on && !f.display_on && st_now == 5 &&
                              box_closed_ <= 2;
        if (wide.since_start_ < 2) start_held_ = 0, prev_locked_ = false;
        const bool stage_first = art && prev && prev->valid && opt.widescreen && st_raw == 0x8a && wide.since_start_ < 60 &&
                                 !prev_locked_ && start_held_ < 3;
        if (stage_first) start_held_ += step_;
        bool lines_on = f.display_on;
        for (int y = sms::kHeight / 2; y < sms::kHeight && !lines_on; y++) lines_on = (rec.line[y].reg[1] & 0x40) != 0;
        play_frames_ = st_raw == 0x8a ? std::min(play_frames_ + 1, 1000) : 0;
        const bool part_on = !art && prev && prev->valid && opt.widescreen && st_raw == 0x8a && (wide.since_start_ < 60 || play_frames_ <= 2) &&
                             lines_on && !(rec.line[0].reg[1] & 0x40) && !prev->display_on;
        hide_sprites_ = stage_first || part_on;
        prev_locked_ = prev_locked_ || wide.locked;
        if (((blank_now && had_content_) || shop_draw || stage_first || part_on || shop_off) && (hold_ < 3 || stage_first || part_on) &&
            prev->art_scale == f.art_scale) {
            hold_ += step_;
            held_pic = true;
            keep_sprites_ = box_blank || (!f.display_on && st_now == 5 && !shop_blink);
            std::copy(std::begin(prev->canvas), std::end(prev->canvas), std::begin(f.canvas));
            f.canvas_hi = prev->canvas_hi;
            f.scenery = prev->scenery, f.above = prev->above, f.below = prev->below, f.by_colour = prev->by_colour;
            f.bd_x = prev->bd_x, f.bd_pan = prev->bd_pan, f.bd_up = prev->bd_up, f.bd_vertical = prev->bd_vertical, f.side_row = prev->side_row;
            f.bolt_layer = prev->bolt_layer;
            std::copy(std::begin(prev->bolt), std::end(prev->bolt), std::begin(f.bolt));
            f.water_y = prev->water_y, f.backdrop = prev->backdrop, f.far_rgb = prev->far_rgb, f.no_sky_fade = prev->no_sky_fade;
            f.wide_left = prev->wide_left, f.wide_right = prev->wide_right;
            for (int i = 0; i < 2; i++) f.light[i] = prev->light[i];
            f.vignette = prev->vignette;
            f.map = prev->map, f.cam_x = prev->cam_x, f.cam_y = prev->cam_y, f.cam_dx = f.cam_dy = 0;
            f.room_x0 = prev->room_x0, f.room_x1 = prev->room_x1;
            std::fill(std::begin(f.line_dx), std::end(f.line_dx), 0.0f);
            f.dy = 0;
        } else {
            keep_sprites_ = false;
            if (!blank_now) hold_ = 0;
            had_content_ = !blank_now && art != nullptr;
        }
    }
    if (art && prev && prev->valid && (st_now == 4 || st_now == 3) && prev->art_scale == f.art_scale) {
        const uint32_t c0 = f.canvas[size_t(kVMargin) * kCanvasW + kMargin] & 0xffffff;
        bool plain = true;
        for (int y = kVMargin; y < kVMargin + sms::kHeight && plain; y += 3)
            for (int x = kMargin; x < kMargin + sms::kWidth && plain; x += 3)
                plain = (f.canvas[size_t(y) * kCanvasW + x] & 0xffffff) == c0;
        const uint32_t p0 = prev->canvas[size_t(kVMargin) * kCanvasW + kMargin] & 0xffffff;
        if (plain && c0 != p0 && plain_prev_ && flat_hold_ == 0) {
            flat_hold_ = 1;
            std::copy(std::begin(prev->canvas), std::end(prev->canvas), std::begin(f.canvas));
            f.canvas_hi = prev->canvas_hi;
            f.scenery = prev->scenery, f.above = prev->above, f.below = prev->below, f.by_colour = prev->by_colour;
        } else {
            flat_hold_ = 0;
        }
        plain_prev_ = plain;
    } else {
        flat_hold_ = 0, plain_prev_ = false;
    }
    constexpr float kPauseOut = 12, kPauseIn = 16;
    static const bool pause_old = getenv("AK_PAUSE_FADE_OLD") != nullptr;
    const bool pause_fade = !pause_old && !art && map_screen && opt.art && !opt.art->empty();
    static const bool crown_old = getenv("AK_CROWN_FADE_OLD") != nullptr;
    const bool crown_end = !crown_old && art && st_now == 8 && (m.ram[0xd800 & 0x1fff] & 1);
    const bool kept_whole = pause_fade || crown_end;
    if (!kept_whole) pause_src_.reset();
    {
        const bool fart = art || pause_fade;
        int on = 0;
        for (int y = 0; y < sms::kHeight; y++) on += (rec.line[y].reg[1] & 0x40) != 0;
        const int gs = st_now;
        bool blank = fart && !title_hold && gs > 1 && gs != 7 && gs != 9 && on < sms::kHeight;
        if (art && !title_hold && (gs == 3 || gs == 4) && on == sms::kHeight && !blank) {
            const uint32_t* const cfb = console_fb();
            const uint32_t c0 = cfb[0];
            bool one = true;
            for (int i = 0; i < sms::kWidth * sms::kHeight && one; i += 7) one = cfb[i] == c0;
            blank = one && (c0 & 0xffffff) != 0;
        }
        if (crown_end && !blank && !title_hold && fading_ && black_ < 1 && on == sms::kHeight) {
            const uint32_t* const cfb = console_fb();
            const uint32_t c0 = cfb[0];
            bool one = (c0 & 0xffffff) == 0;
            for (int i = 0; i < sms::kWidth * sms::kHeight && one; i += 7) one = cfb[i] == c0;
            blank = one;
        }
        if (blank && (fading_ || !held_pic)) fading_ = true;
        if (!fart) fading_ = false, black_ = 0;
        if (kept_whole && !(fading_ && blank)) pause_src_.reset();
        if (kept_whole && fading_ && blank) {
            black_ = std::min(1.0f, black_ + float(step_) / kPauseOut);
            pause_black_ = true;
            if (!pause_src_ && prev && prev->valid) pause_src_ = std::make_shared<const Frame>(*prev);
            if (pause_src_) {
                held_pic = pause_held = true;
                keep_sprites_ = false;
                const uint32_t number = f.number;
                Frame::Hud hud = std::move(f.hud);
                std::vector<Frame::Label> labels = std::move(f.labels);
                f = *pause_src_;
                f.number = number, f.hud = std::move(hud), f.labels = std::move(labels);
                f.cam_dx = f.cam_dy = 0, f.dy = 0, f.sub_dx = f.alex_dx = 0;
                std::fill(std::begin(f.line_dx), std::end(f.line_dx), 0.0f);
            } else {
                black_ = 1;
            }
        } else if (fading_ && blank) {
            if (black_ < 1) pause_black_ = false;
            black_ = std::min(1.0f, black_ + float(step_) / 6.0f);
            if (prev && prev->valid && prev->art_scale == f.art_scale) {
                held_pic = true;
                keep_sprites_ = true;
                std::copy(std::begin(prev->canvas), std::end(prev->canvas), std::begin(f.canvas));
                f.canvas_hi = prev->canvas_hi;
                f.scenery = prev->scenery, f.above = prev->above, f.below = prev->below, f.by_colour = prev->by_colour;
                f.bd_x = prev->bd_x, f.bd_pan = prev->bd_pan, f.bd_up = prev->bd_up, f.bd_vertical = prev->bd_vertical, f.side_row = prev->side_row;
                f.bolt_layer = prev->bolt_layer;
                std::copy(std::begin(prev->bolt), std::end(prev->bolt), std::begin(f.bolt));
                f.water_y = prev->water_y, f.backdrop = prev->backdrop, f.far_rgb = prev->far_rgb, f.no_sky_fade = prev->no_sky_fade;
                f.wide_left = prev->wide_left, f.wide_right = prev->wide_right;
                for (int i = 0; i < 2; i++) f.light[i] = prev->light[i];
                f.vignette = prev->vignette;
                f.map = prev->map, f.cam_x = prev->cam_x, f.cam_y = prev->cam_y, f.cam_dx = f.cam_dy = 0;
                f.room_x0 = prev->room_x0, f.room_x1 = prev->room_x1;
                std::fill(std::begin(f.line_dx), std::end(f.line_dx), 0.0f);
                f.dy = 0;
            } else {
                black_ = 1;
            }
        } else {
            fading_ = false;
            if (!held_pic) black_ = std::max(0.0f, black_ - float(step_) / (pause_black_ ? kPauseIn : 8.0f));
        }
        if (black_ <= 0 || !fart) pause_black_ = false;
        f.black = black_;
        if (black_ > 0) f.hud.lives_on = f.hud.money_on = f.hud.ring_on = f.hud.stage_on = false;
    }
    if (art && (st_now == 4 || st_now == 5) && f.scenery) {
        int empty_rows = 0;
        for (int y = kVMargin + sms::kHeight - 1; y >= kVMargin; y--) {
            bool any = false;
            for (int x = kMargin + 8; x < kMargin + sms::kWidth - 8 && !any; x++) {
                const uint8_t a = uint8_t(f.canvas[size_t(y) * kCanvasW + x] >> 24);
                any = (a & kPxContent) && !(a & (kPxFar | kPxFill));
            }
            if (any) break;
            empty_rows++;
        }
        int n = 0, total = 0;
        for (int y = kVMargin; y < kVMargin + sms::kHeight; y += 2)
            for (int x = kMargin + 8; x < kMargin + sms::kWidth - 8; x += 2) {
                const uint8_t a = uint8_t(f.canvas[size_t(y) * kCanvasW + x] >> 24);
                total++;
                if ((a & kPxContent) && !(a & (kPxFar | kPxFill))) n++;
            }
        if (empty_rows >= 64 || (st_now == 5 && n * 5 < total)) f.scenery = f.above = f.below = nullptr, f.by_colour = false;
    }

    f.mix = 0;
    if (f.by_colour) {
        int alt = 0, far = 0;
        for (int y = kVMargin; y < kVMargin + sms::kHeight; y += 4)
            for (int x = kMargin; x < kMargin + sms::kWidth; x += 4) {
                const uint8_t a = uint8_t(f.canvas[size_t(y) * kCanvasW + x] >> 24);
                if (!(a & kPxFar)) continue;
                far++;
                if (a & kPxAlt) alt++;
            }
        f.mix = far ? float(alt) / float(far) : 0.0f;
    }
    {
        float d[4] = {0, 0, 0, 0};
        const ArtPack::Backdrop* look = f.scenery;
        if (f.below) {
            const float t = f.by_colour ? f.mix : std::clamp((192.0f - float(f.water_y)) / 192.0f, 0.0f, 1.0f);
            tint_b_ = tint_b_ ? t > 0.4f : t >= 0.6f;
            look = tint_b_ ? f.below : f.above;
        }
        if (look) d[0] = look->tint[0], d[1] = look->tint[1], d[2] = look->tint[2], d[3] = look->tint_amount;
        const bool same_pair = f.below && tint_pa_ == f.above && tint_pb_ == f.below;
        const float kn = std::clamp(float(int64_t(f.number) - tint_t0_) / 24.0f, 0.0f, 1.0f);
        if (memcmp(d, tint_to_, sizeof d) != 0) {
            if (same_pair && kn >= 1) {
                memcpy(tint_from_, tint_to_, sizeof d);
                tint_t0_ = f.number;
            } else if (same_pair && memcmp(d, tint_from_, sizeof d) == 0) {
                memcpy(tint_from_, tint_to_, sizeof d);
                tint_t0_ = int64_t(f.number) - std::lround((1 - kn) * 24);
            } else {
                memcpy(tint_from_, d, sizeof d);
                tint_t0_ = int64_t(f.number) - 24;
            }
            memcpy(tint_to_, d, sizeof d);
        }
        const float tk = std::clamp(float(int64_t(f.number) - tint_t0_) / 24.0f, 0.0f, 1.0f);
        if (tk >= 1) memcpy(tint_from_, tint_to_, sizeof d);
        memcpy(f.tint_from, tint_from_, sizeof d);
        static const float kMul[4][3] = {{1, 1, 1}, {1.06f, 1.0f, 0.82f}, {1.08f, 0.72f, 0.58f}, {0.42f, 0.5f, 0.78f}};
        static const float kAdd[4][3] = {{0, 0, 0}, {0.05f, 0.03f, 0}, {0.1f, 0.02f, 0.06f}, {0, 0.01f, 0.06f}};
        const int tod = std::clamp(opt.time_of_day, 0, 3);
        memcpy(f.grade_mul, kMul[tod], sizeof f.grade_mul);
        memcpy(f.grade_add, kAdd[tod], sizeof f.grade_add);
        memcpy(f.tint_to, tint_to_, sizeof d);
        f.tint_mix = tk >= 1 ? 0.0f : tk;
        tint_pa_ = f.below ? f.above : nullptr;
        tint_pb_ = f.below;
        if (!f.below) tint_b_ = false;
    }
    prof::mark(8, "build: holds, tint");
    view_r_ = opt.cols_x1 >= sms::kWidth + kMargin ? float(sms::kWidth + kMargin) : float(opt.cols_x1 - 24);
    if (opt.widescreen) entities(m, f);
    if (hide_sprites_) f.sprites.clear();
    if (keep_sprites_ && prev && prev->valid) f.sprites = prev->sprites;
    if (pause_held) {
        f.sprites = pause_src_->sprites;
        for (Sprite& s : f.sprites) s.dx = s.dy = 0;
    }
    if (on_title && opt.title_art && opt.title_art->has(0, art ? 1 : 0) && (art || !tshut_ || tturn_ >= 0 || tmode_ != 0))
        f.sprites.erase(std::remove_if(f.sprites.begin(), f.sprites.end(),
                                       [](const Sprite& s) {
                                           const int cx = s.x + 4, cy = s.y + (s.tall ? 8 : 4);
                                           for (const auto& r : kTitlePanel)
                                               if (cx >= r[0] - 4 && cx < r[2] + 4 && cy >= r[1] - 4 && cy < r[3] + 4) return true;
                                           return false;
                                       }),
                        f.sprites.end());
    if (opt.arena) {
        f.sprites = opt.arena_sprites;
        f.sprite_clip_x = -10000;
    }

    static const bool arena_motion_old = getenv("AK_ARENA_MOTION_OLD") != nullptr;
    if (prev && prev->valid && !(opt.arena && !arena_motion_old)) {
        const size_t np = prev->sprites.size();
        std::vector<bool> used(np, false), done(f.sprites.size(), false);
        int alex_lim = 0;
        if (wide.locked) {
            const size_t idx = m.ram[sym::v_alexTilesIndex & 0x1fff] & 0x7f;
            const size_t t = 0x10000 + 2 * idx;
            if (idx < 48 && t + 1 < m.rom.size()) {
                const size_t set = 0x10000 + ((m.rom[t] | m.rom[t + 1] << 8) & 0x3fff);
                if (set < m.rom.size()) alex_lim = std::min<int>(m.rom[set], 16);
            }
            alex_lim = std::max(alex_lim, prev->alex_n);
        }
        auto is_alex = [&](const Sprite& s) { return !s.extra && s.tile < alex_lim; };
        auto ahead = [&](const Sprite& p, float& x, float& y) {
            const int cy = std::clamp(p.y + kVMargin, 0, kCanvasH - 1);
            const bool alex = is_alex(p);
            x = float(p.x) + p.dx + (alex ? 0.0f : f.line_dx[cy] - prev->line_dx[cy]);
            y = float(p.y) + p.dy;
        };
        static const bool chain_old = getenv("AK_CHAIN_MATCH_OLD") != nullptr;
        std::vector<char> crowded(np, 0);
        if (!chain_old)
            for (size_t a = 0; a < np; a++) {
                const Sprite& p = prev->sprites[a];
                if (is_alex(p) || !p.ent) continue;
                for (size_t c = 0; c < np && !crowded[a]; c++)
                    crowded[a] = c != a && prev->sprites[c].tile == p.tile && prev->sprites[c].tall == p.tall &&
                                 std::abs(prev->sprites[c].x - p.x) <= 12 && std::abs(prev->sprites[c].y - p.y) <= 12;
            }
        auto ahead_level = [&](const Sprite& p, float& x, float& y) {
            const int cy = std::clamp(p.y + kVMargin, 0, kCanvasH - 1);
            x = float(p.x) + f.line_dx[cy];
            y = float(p.y) + f.dy;
        };
        constexpr float kAgainst = 0.25f;
        auto cost = [&](const Sprite& s, size_t j, bool& level) {
            const Sprite& p = prev->sprites[j];
            float ax, ay;
            ahead(p, ax, ay);
            const float ex = float(s.x) - ax, ey = float(s.y) - ay;
            level = false;
            if (!crowded[j]) return ex * ex + ey * ey;
            const float other = s.ent && p.ent && s.ent != p.ent ? 1e4f : 0.0f;
            float lx, ly;
            ahead_level(p, lx, ly);
            const float qx = float(s.x) - lx, qy = float(s.y) - ly;
            const float own = ex * ex + ey * ey, lev = qx * qx + qy * qy;
            level = lev < own;
            return std::min(own, lev) + kAgainst * lev + other;
        };
        std::vector<char> by_level(f.sprites.size(), 0);
        std::vector<float> err(f.sprites.size(), 1e9f);
        std::vector<int> from(f.sprites.size(), -1);
        auto take = [&](size_t i, size_t j) {
            used[j] = done[i] = true;
            from[i] = int(j);
            f.sprites[i].dx = float(f.sprites[i].x - prev->sprites[j].x);
            f.sprites[i].dy = float(f.sprites[i].y - prev->sprites[j].y);
            bool level = false;
            if (crowded[j]) cost(f.sprites[i], j, level);
            by_level[i] = level;
            float ax, ay;
            if (level) ahead_level(prev->sprites[j], ax, ay);
            else ahead(prev->sprites[j], ax, ay);
            err[i] = std::hypot(float(f.sprites[i].x) - ax, float(f.sprites[i].y) - ay);
        };
        struct Pair {
            float d;
            uint32_t i, j;
        };
        std::vector<Pair> pairs;
        for (size_t i = 0; i < f.sprites.size(); i++) {
            const Sprite& s = f.sprites[i];
            for (size_t j = 0; j < np; j++) {
                const Sprite& p = prev->sprites[j];
                if (p.tile != s.tile || p.tall != s.tall) continue;
                const int dx = s.x - p.x, dy = s.y - p.y;
                if (dx * dx + dy * dy > 24 * 24) continue;
                bool level;
                pairs.push_back({cost(s, j, level) + (p.index == s.index ? 0.0f : 0.5f), uint32_t(i), uint32_t(j)});
            }
        }
        std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) {
            return a.d != b.d ? a.d < b.d : (a.i != b.i ? a.i < b.i : a.j < b.j);
        });
        for (const Pair& q : pairs)
            if (!done[q.i] && !used[q.j]) take(q.i, q.j);
        pairs.clear();
        for (size_t i = 0; i < f.sprites.size(); i++) {
            if (done[i]) continue;
            const Sprite& s = f.sprites[i];
            for (size_t j = 0; j < np; j++) {
                if (used[j]) continue;
                const Sprite& p = prev->sprites[j];
                if (p.tall != s.tall || is_alex(p) != is_alex(s)) continue;
                float ax, ay;
                ahead(p, ax, ay);
                const float ex = float(s.x) - ax, ey = float(s.y) - ay;
                if (std::abs(ex) > 6 || std::abs(ey) > 6) continue;
                pairs.push_back({ex * ex + ey * ey, uint32_t(i), uint32_t(j)});
            }
        }
        std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) {
            return a.d != b.d ? a.d < b.d : (a.i != b.i ? a.i < b.i : a.j < b.j);
        });
        for (const Pair& q : pairs)
            if (!done[q.i] && !used[q.j]) take(q.i, q.j);
        for (size_t i = 0; i < f.sprites.size(); i++)
            if (from[i] < 0 && !is_alex(f.sprites[i])) {
                const int cy = std::clamp(f.sprites[i].y + kVMargin, 0, kCanvasH - 1);
                f.sprites[i].dx = f.line_dx[cy];
                f.sprites[i].dy = f.dy;
            }
        std::vector<size_t> order(f.sprites.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return err[a] < err[b]; });
        static const bool lend_old = chain_old || getenv("AK_CHAIN_LEND_OLD") != nullptr;
        auto own_match = [&](size_t i) {
            return !lend_old && from[i] >= 0 && crowded[size_t(from[i])] && f.sprites[i].ent &&
                   f.sprites[i].ent == prev->sprites[size_t(from[i])].ent;
        };
        for (size_t i : order) {
            if (err[i] <= 1.5f) continue;
            const Sprite& s = f.sprites[i];
            if (own_match(i)) continue;
            int best = -1;
            for (size_t k = 0; k < f.sprites.size(); k++) {
                if (k == i || err[k] + 0.5f >= err[i]) continue;
                const Sprite& o = f.sprites[k];
                if (is_alex(o) != is_alex(s)) continue;
                if (by_level[k] && (o.tile != s.tile || o.tall != s.tall)) continue;
                const int ax = std::abs(o.x - s.x), ay = std::abs(o.y - s.y);
                if (ax > 12 || ay > (s.tall || o.tall ? 20 : 12)) continue;
                if (best < 0 || err[k] < err[size_t(best)] ||
                    (err[k] == err[size_t(best)] && ax * ax + ay * ay < std::abs(f.sprites[size_t(best)].x - s.x) * std::abs(f.sprites[size_t(best)].x - s.x) + std::abs(f.sprites[size_t(best)].y - s.y) * std::abs(f.sprites[size_t(best)].y - s.y)))
                    best = int(k);
            }
            if (best >= 0) {
                f.sprites[i].dx = f.sprites[size_t(best)].dx;
                f.sprites[i].dy = f.sprites[size_t(best)].dy;
                err[i] = err[size_t(best)];
            }
        }
        auto redrawn = [&](size_t i) {
            if (from[i] < 0) return true;
            const Sprite& s = f.sprites[i];
            const Sprite& p = prev->sprites[size_t(from[i])];
            for (int half = 0; half < (s.tall ? 2 : 1); half++) {
                const int a = (s.tile + half) & 255, b = (p.tile + half) & 255;
                for (int y = 0; y < 8; y++)
                    if (memcmp(&f.atlas[((a >> 4) * 8 + y) * 128 + (a & 15) * 8], &prev->atlas[((b >> 4) * 8 + y) * 128 + (b & 15) * 8],
                               8 * sizeof(uint32_t)))
                        return true;
            }
            return false;
        };
        std::vector<bool> changed(f.sprites.size()), posed(f.sprites.size(), false);
        for (size_t i = 0; i < f.sprites.size(); i++) changed[i] = !f.sprites[i].extra && redrawn(i);
        auto near = [&](size_t i, size_t k) {
            const Sprite &s = f.sprites[i], &o = f.sprites[k];
            return is_alex(o) == is_alex(s) && std::abs(o.x - s.x) <= 12 && std::abs(o.y - s.y) <= (s.tall || o.tall ? 20 : 12);
        };
        for (size_t i = 0; i < f.sprites.size(); i++)
            for (size_t k = 0; k < f.sprites.size() && !posed[i]; k++) posed[i] = changed[k] && near(i, k);
        for (size_t i = 0; i < f.sprites.size(); i++) {
            if (!posed[i] || from[i] < 0 || by_level[i]) continue;
            float ax, ay;
            ahead(prev->sprites[size_t(from[i])], ax, ay);
            f.sprites[i].dx = ax - float(prev->sprites[size_t(from[i])].x);
            f.sprites[i].dy = ay - float(prev->sprites[size_t(from[i])].y);
        }
        for (size_t i = 0; i < f.sprites.size(); i++) {
            if (!posed[i] || from[i] >= 0) continue;
            for (size_t k = 0; k < f.sprites.size(); k++)
                if (from[k] >= 0 && posed[k] && near(i, k)) {
                    f.sprites[i].dx = f.sprites[k].dx;
                    f.sprites[i].dy = f.sprites[k].dy;
                    break;
                }
        }
    }
    {
        constexpr float kEase = 1.0f / 16;
        auto ram16 = [&](uint16_t a) { return uint16_t(m.ram[a & 0x1fff] | m.ram[(a + 1) & 0x1fff] << 8); };
        f.scroll_v = ram16(sym::v_horizontalScroll);
        f.alex_v = ram16(sym::v_alex_xPos);
        const uint32_t gap = prev && prev->valid ? f.number - prev->number : 0;
        static const bool subx_old = getenv("AK_SUBX_OLD") != nullptr;
        const bool known = opt.prev_v_ok && opt.prev_v_number + 1 == f.number && !subx_old;
        const bool next = prev && prev->valid && !held_pic && (gap == 1 || (gap >= 2 && gap <= 8 && known));
        const uint16_t prev_scroll = gap == 1 || !known ? (prev ? prev->scroll_v : 0) : opt.prev_scroll_v;
        const uint16_t prev_alex = gap == 1 || !known ? (prev ? prev->alex_v : 0) : opt.prev_alex_v;
        auto approach = [](float v, float to, float d) { return v < to ? std::min(to, v + d) : std::max(to, v - d); };
        auto follow = [&](bool ok, bool prev_ok, float r, float prev_e, float prev_c, bool moved, float& e, float& c) {
            if (!next) {
                e = 0, c = r;
                return;
            }
            if (!ok) {
                e = approach(prev_e, 0, kEase), c = r - e;
                return;
            }
            c = prev_ok ? prev_c : r - prev_e;
            if (!moved) c = approach(c, r, kEase);
            e = r - c;
            if (std::fabs(e) > 1) e = std::clamp(e, -1.0f, 1.0f), c = r - e;
        };
        const int H = f.hscroll[0];
        bool one = true;
        for (int y = 1; y < sms::kHeight; y++) one = one && f.hscroll[y] == H;
        const int dh = prev ? wrap_signed(H - int(prev->hscroll[0]), 256) : 0;
        const bool ok = next && wide.locked && one && (prev_scroll >> 8) == H && f.cam_dx == float(-dh) && std::abs(dh) <= 16;
        const float r = float(next ? prev_scroll & 255 : 0) / 256.0f;
        const float prev_r = prev ? prev->sub_x + prev->sub_c : 0;
        follow(ok, next && prev->sub_ok, r, next ? prev->sub_x : 0, next ? prev->sub_c : 0, dh != 0 || r != prev_r, f.sub_x, f.sub_c);
        f.sub_ok = ok;
        f.sub_dx = next ? f.sub_x - prev->sub_x : 0;
        int alex_n = 0;
        if (wide.locked) {
            const size_t idx = m.ram[sym::v_alexTilesIndex & 0x1fff] & 0x7f;
            const size_t t = 0x10000 + 2 * idx;
            if (idx < 48 && t + 1 < m.rom.size()) {
                const size_t set = 0x10000 + ((m.rom[t] | m.rom[t + 1] << 8) & 0x3fff);
                if (set < m.rom.size()) alex_n = std::min<int>(m.rom[set], 16);
            }
        }
        f.alex_n = alex_n;
        if (next) alex_n = std::max(alex_n, prev->alex_n);
        bool alex_moved = false, any_alex = false;
        for (Sprite& s : f.sprites) {
            s.alex = !s.extra && s.tile < alex_n;
            any_alex |= s.alex;
            alex_moved |= s.alex && s.dx != 0;
        }
        const bool a_ok = next && any_alex;
        const float ra = float(next ? prev_alex & 255 : 0) / 256.0f;
        const float prev_ra = prev ? prev->alex_x + prev->alex_c : 0;
        follow(a_ok, next && prev->alex_ok, ra, next ? prev->alex_x : 0, next ? prev->alex_c : 0, alex_moved || ra != prev_ra,
               f.alex_x, f.alex_c);
        f.alex_ok = a_ok;
        f.alex_dx = next ? f.alex_x - prev->alex_x : 0;
        if (redo_ok_ && redo_.frame == f.number) {
            const bool pv = prev && prev->valid;
            f.sub_x = redo_.sub_x, f.sub_c = redo_.sub_c, f.sub_ok = redo_.sub_ok;
            f.alex_x = redo_.alex_x, f.alex_c = redo_.alex_c, f.alex_ok = redo_.alex_ok;
            f.sub_dx = pv ? f.sub_x - prev->sub_x : 0, f.alex_dx = pv ? f.alex_x - prev->alex_x : 0;
        }
        redo_ok_ = false;
    }
    if (static const bool bd_only2 = getenv("AK_BACKDROP_ONLY") != nullptr && !getenv("AK_BACKDROP_SPRITES"); bd_only2) f.sprites.clear();
    if (static const bool tracing = getenv("AK_WING_TRACE") != nullptr; tracing) trace_wings(m, f);
    learned_keep(rec.frame, f);
    prof::mark(9, "build: entities, motion");
}

namespace {
template <class T> void learned_copy(T& to, const T& from) { to = from; }
template <class T, size_t N> void learned_copy(T (&to)[N], const T (&from)[N]) { std::copy(from, from + N, to); }
}

void Builder::learned_keep(uint32_t frame, const Frame& f) {
    while (!learned_.empty() && int32_t(learned_.back().frame - frame) >= 0) learned_.pop_back();
    Learned l;
    l.frame = frame;
#define AK_LEARNED_KEEP(m) learned_copy(l.l_##m, m);
    AK_LEARNED(AK_LEARNED_KEEP)
#undef AK_LEARNED_KEEP
    if (!learned_.empty() && learned_.back().play_vram && *learned_.back().play_vram == play_vram_) l.play_vram = learned_.back().play_vram;
    else l.play_vram = std::make_shared<const std::vector<uint8_t>>(play_vram_);
    l.sub_x = f.sub_x, l.sub_c = f.sub_c, l.sub_ok = f.sub_ok, l.alex_x = f.alex_x, l.alex_c = f.alex_c, l.alex_ok = f.alex_ok;
    l.black = black_, l.fading = fading_;
    learned_.push_back(std::move(l));
    while (learned_.size() > 1 && frame - learned_.front().frame > WideTracker::kPastFrames) learned_.pop_front();
    while (!cell_undo_.empty() && frame - cell_undo_.front().frame > WideTracker::kPastFrames) cell_undo_.pop_front();
}

void Builder::learned_recall(uint32_t frame) {
    redo_ok_ = false;
    while (!learned_.empty() && int32_t(learned_.back().frame - frame) >= 0) {
        if (learned_.back().frame == frame) redo_ = learned_.back(), redo_ok_ = true;
        learned_.pop_back();
    }
    const uint32_t to = learned_.empty() ? frame - 1 : learned_.back().frame;
    while (!cell_undo_.empty() && int32_t(cell_undo_.back().frame - to) > 0) {
        const CellUndo& u = cell_undo_.back();
        if (u.i < 0 && u.all) {
            cell_map_ = u.all->map, cell_pat_ = u.all->pat, cell_has_ = u.all->has, cell_pat0_ = u.all->pat0;
            cell_ent_ = u.all->ent, cell_ent0_ = u.all->ent0;
        } else if (u.i >= 0 && size_t(u.i) < cell_has_.size()) {
            const size_t i = size_t(u.i);
            cell_has_[i] = u.has, cell_ent_[i] = u.ent, cell_ent0_[i] = u.ent0;
            memcpy(&cell_pat_[i * 32], u.pat, 32), memcpy(&cell_pat0_[i * 32], u.pat0, 32);
        }
        cell_undo_.pop_back();
    }
    if (learned_.empty()) return;
    const Learned& l = learned_.back();
#define AK_LEARNED_RECALL(m) learned_copy(m, l.l_##m);
    AK_LEARNED(AK_LEARNED_RECALL)
#undef AK_LEARNED_RECALL
    if (l.play_vram) play_vram_ = *l.play_vram;
    if (static const bool pause_old = getenv("AK_PAUSE_FADE_OLD") != nullptr; !pause_old) black_ = l.black, fading_ = l.fading;
}

void Builder::trace_wings(const sms::Machine& m, const Frame& f) {
    static FILE* out = [] {
        FILE* o = fopen(getenv("AK_WING_TRACE"), "w");
        if (!o) fprintf(stderr, "AK_WING_TRACE: can't write %s\n", getenv("AK_WING_TRACE"));
        return o;
    }();
    if (!out) return;
    fprintf(out, "F %u %u %llu %d %d %d %d\n", f.number, unsigned(m.ram[sym::v_gameState & 0x1fff]), (unsigned long long)ent_map_,
            f.cam_x, f.cam_y, f.wide_left, f.wide_right);
    for (size_t i = 0; i < tobj_.size(); i++) {
        const TraceObj& o = tobj_[i];
        int x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30), n = 0;
        for (const Sprite& s : f.sprites) {
            if (s.owner != i + 1 || s.x + 8 <= f.sprite_clip_x) continue;
            x0 = std::min<int>(x0, s.x), y0 = std::min<int>(y0, s.y);
            x1 = std::max<int>(x1, s.x + 8), y1 = std::max<int>(y1, s.y + (s.tall ? 16 : 8));
            n++;
        }
        if (n) fprintf(out, "O %u %c %02x %.2f %.2f %.3f %.0f %d %d %d %d %d\n", o.id, o.kind, o.type, o.wx, o.wy, o.alpha, o.born_x, x0, y0, x1, y1, n);
        else fprintf(out, "O %u %c %02x %.2f %.2f %.3f %.0f 0\n", o.id, o.kind, o.type, o.wx, o.wy, o.alpha, o.born_x);
    }
}

void Builder::entities(const sms::Machine& m, Frame& f) {
    auto ram = [&](uint16_t a) { return m.ram[a & 0x1fff]; };
    auto rom = [&](uint16_t a) -> uint8_t {
        const size_t o = a < 0x8000 ? a : 2 * 0x4000 + (a & 0x3fff);
        return o < m.rom.size() ? m.rom[o] : 0;
    };
    const uint8_t state = ram(sym::v_gameState) & 0x0f;
    const bool active = wide.locked && (state == 2 || state == 8 || state == 10);
    if (!active || !wide.map || ent_map_ != wide.map->serial) {
        for (Track& t : tracks_) t = Track{};
        ghosts_.clear();
        ent_map_ = wide.map ? wide.map->serial : 0;
        settled_ = false;
    }
    tobj_.clear();
    constexpr int kFade = 12;
    constexpr int kNear = 64, kCloudFade = 24;
    static const int ent_debug = getenv("AK_ENT_DEBUG") ? atoi(getenv("AK_ENT_DEBUG")) : 0;
    const sms::LineState& l0 = m.vdp.rec.line[0];
    const bool tall = (l0.reg[1] & 0x02) != 0;
    const int shift = (l0.reg[0] & 0x08) ? 8 : 0;
    const bool in_rooms = (wide.rooms && wide.map) || (f.bd_vertical && f.room_x1 > f.room_x0);
    const float vx0 = float(f.wide_left) - 8, vx1 = float(f.wide_right), vy0 = -kVMargin - 16.0f, vy1 = sms::kHeight + 16.0f;
    auto in_view = [&](float x, float y) { return x > vx0 - 16 && x < vx1 + 8 && y > vy0 - 16 && y < vy1; };
    const size_t sat_count = f.sprites.size();
    int extra_index = 64;
    auto waits_off = [](uint8_t type) { return type == 0x40 || type == 0x41; };
    auto pieces_of = [&](uint16_t desc, int sh, bool tl, std::vector<Sprite>& out) {
        out.clear();
        const int n = desc >= 0x8000 && desc < 0xc000 ? rom(desc) : 0;
        if (n < 1 || n > 16) return;
        for (int i = 0; i < n; i++) {
            Sprite s;
            s.y = int16_t(int8_t(rom(uint16_t(desc + 2 + i))) + 1);
            s.x = int16_t(int8_t(rom(uint16_t(desc + 2 + n + i * 2))) - sh);
            s.tile = rom(uint16_t(desc + 2 + n + i * 2 + 1));
            if (tl) s.tile &= 0xfe;
            s.tall = tl;
            out.push_back(s);
        }
    };
    auto solid_at = [&](float x, float y) {
        const int e = wide.entry(int(std::floor(x / 8)), int(std::floor(y / 8)));
        return e < 0 ? in_rooms : (e & 0x8000) != 0;
    };
    auto family = [](uint8_t type) -> uint8_t {
        switch (type) {
            case 0x33: return 0x2d;
            case 0x35: return 0x2e;
            case 0x34: return 0x30;
            case 0x32: return 0x31;
            case 0x36: return 0x20;
            case 0x3f: return 0x3e;
            case 0x37: return 0x2f;
            default: return type;
        }
    };
    auto going_on = [&](const Track& t, Ghost& g) -> bool {
        const int n = std::min(t.hn, Track::kHist);
        auto at = [&](int i) { return (t.hn - n + i) % Track::kHist; };
        if (n < 10) return false;
        float px[Track::kHist], py[Track::kHist];
        for (int i = 0; i < n; i++) px[i] = t.hx[at(i)], py[i] = t.hy[at(i)];
        constexpr float kOff = 1.5f;
        g.mdx.clear(), g.mdy.clear();
        {
            const int w = std::min(n, 32), i0 = n - w;
            float mt = 0, mx = 0, my = 0;
            for (int i = i0; i < n; i++) mt += float(i), mx += px[i], my += py[i];
            mt /= float(w), mx /= float(w), my /= float(w);
            float stt = 0, stx = 0, sty = 0;
            for (int i = i0; i < n; i++) stt += (i - mt) * (i - mt), stx += (i - mt) * (px[i] - mx), sty += (i - mt) * (py[i] - my);
            const float vx = stx / stt, vy = sty / stt;
            float worst = 0;
            for (int i = i0; i < n; i++)
                worst = std::max({worst, std::fabs(mx + vx * (i - mt) - px[i]), std::fabs(my + vy * (i - mt) - py[i])});
            if (worst <= kOff) g.mdx.push_back(std::fabs(vx) < 0.02f ? 0.0f : vx), g.mdy.push_back(std::fabs(vy) < 0.02f ? 0.0f : vy);
        }
        for (int P = 2; P <= 64 && g.mdx.empty(); P++) {
            const int w = std::min(n - P, 64);
            if (w < std::max(16, P)) break;
            float lox = 1e9f, hix = -1e9f, loy = 1e9f, hiy = -1e9f;
            for (int i = n - w; i < n; i++) {
                const float ddx = px[i] - px[i - P], ddy = py[i] - py[i - P];
                lox = std::min(lox, ddx), hix = std::max(hix, ddx), loy = std::min(loy, ddy), hiy = std::max(hiy, ddy);
            }
            if (hix - lox > 2 * kOff || hiy - loy > 2 * kOff) continue;
            for (int j = 0; j < P; j++) {
                float sx = 0, sy = 0;
                int c = 0;
                for (int i = n - P + j; i >= 1; i -= P) sx += px[i] - px[i - 1], sy += py[i] - py[i - 1], c++;
                g.mdx.push_back(sx / float(c)), g.mdy.push_back(sy / float(c));
            }
        }
        if (g.mdx.empty() && ent_debug) {
            fprintf(stderr, "entev: no way on, its last places:");
            for (int i = std::max(0, n - 16); i < n; i++) fprintf(stderr, " %.2f,%.2f", px[i], py[i]);
            fprintf(stderr, "\n");
        }
        if (g.mdx.empty()) return false;
        g.mi = 0;
        std::vector<std::pair<uint16_t, int>> runs;
        for (int i = 0; i < n; i++) {
            const uint16_t d = t.hd[at(i)];
            if (!runs.empty() && runs.back().first == d) runs.back().second++;
            else runs.push_back({d, 1});
        }
        g.descs.clear();
        if (runs.size() == 1) {
            g.descs.push_back(runs[0].first);
            g.run = 1 << 30;
        } else {
            int R = 0;
            for (size_t i = 1; i + 1 < runs.size(); i++) R = std::max(R, runs[i].second);
            if (!R) R = runs[0].second;
            g.run = std::max(R, runs.back().second);
            for (size_t i = runs.size(); i-- > 0;) {
                if (std::find(g.descs.begin(), g.descs.end(), runs[i].first) != g.descs.end()) break;
                g.descs.insert(g.descs.begin(), runs[i].first);
            }
        }
        g.di = int(g.descs.size()) - 1;
        g.run_at = runs.back().second;
        g.foot = -1;
        const uint8_t fam = family(t.type);
        const bool flies = fam == 0x2d || fam == 0x2e || fam == 0x30 || fam == 0x31 || fam == 0x20 || t.type == 0x4f;
        int x0 = 1 << 20, x1 = -(1 << 20), y1 = -(1 << 20);
        for (const Sprite& p : g.pieces) x0 = std::min<int>(x0, p.x), x1 = std::max<int>(x1, p.x + 8), y1 = std::max<int>(y1, p.y + (p.tall ? 16 : 8));
        if (x0 < x1 && !flies)
            for (int k = 0; k < 4 && g.foot < 0; k++)
                if (solid_at(g.wx + (x0 + x1) * 0.5f, g.wy + y1 + k)) g.foot = float(k);
        return true;
    };
    if (active && ent_snap_ok_) {
        static const bool arm_old = getenv("AK_OCTO_ARM_OLD") != nullptr;
        constexpr uint8_t kArm = 0x24;
        std::vector<Ghost::Ball> arm_was;
        if (!arm_old)
            for (int k = 1; k < 32; k++) {
                const Track& t = tracks_[k];
                if (t.type != kArm || t.age <= 0 || t.pieces.empty()) continue;
                Ghost::Ball b;
                b.serial = t.serial, b.wx = t.wx, b.wy = t.wy;
                b.piece = t.pieces[0];
                b.piece.x = int16_t(b.piece.x - t.x), b.piece.y = int16_t(b.piece.y - t.y);
                arm_was.push_back(b);
            }
        std::vector<uint32_t> arm_dropped;
        bool arm_off_edge = false, arm_ends = false;
        static const bool arrive_old = arm_old || getenv("AK_OCTO_ARRIVE_OLD") != nullptr;
        int arm_screen = -1;
        uint8_t arm_x0 = 0, arm_y0 = 0;
        if (!arrive_old) {
            const uint8_t flags = ram(sym::v_scrollFlags);
            const int cur = ram(sym::v_currentScreenNumber) & 0x7f;
            const uint16_t table = uint16_t(ram(sym::v_entityDescriptorsPointer) | ram(sym::v_entityDescriptorsPointer + 1) << 8);
            auto arms_of = [&](int screen) -> int {
                if (screen < 0 || screen >= 0x80 || screen > ram(sym::v_levelWidth)) return 0;
                uint16_t p = uint16_t(rom(uint16_t(table + 2 * screen)) | rom(uint16_t(table + 2 * screen + 1)) << 8);
                for (int guard = 0; guard < 8; guard++) {
                    const uint8_t c = rom(p);
                    if (!(c & 0x80)) return 0;
                    if (c & 0x01) p = uint16_t(p + 5);
                    else if (c & 0x02) return rom(uint16_t(p + 1));
                    else if (c & 0x04) p = uint16_t(p + 5);
                    else p = uint16_t(p + 2 + rom(uint16_t(p + 1)));
                }
                return 0;
            };
            int sc = -1, ti = 0;
            if (!(flags & 0x87) && !ram(sym::v_isScrollingDownToNextScreen)) {
                if ((ti = arms_of(cur + 1)) != 0) sc = cur + 1;
                else if ((ti = arms_of(cur)) != 0 && f.cam_x < 256 * (cur - 1) + 16) sc = cur;
            }
            if (sc >= 0 && (ti == 1 || ti == 2)) {
                const uint16_t arms = uint16_t(rom(uint16_t(sym::rom__DATA_7102_ + 2 * (ti - 1))) | rom(uint16_t(sym::rom__DATA_7102_ + 2 * (ti - 1) + 1)) << 8);
                arm_screen = sc, arm_y0 = rom(uint16_t(arms + 3)), arm_x0 = rom(uint16_t(arms + 4));
            }
        }
        static const int curl_n = getenv("AK_OCTO_CURL") ? std::max(0, atoi(getenv("AK_OCTO_CURL"))) : 112;
        static const bool curl = !arrive_old && getenv("AK_OCTO_FLAT") == nullptr;
        int curl_n_real = 0;
        int curl_k = 0;
        float curl_x[8] = {}, curl_y[8] = {};
        int curl_a[8] = {};
        float curl_w = 0;
        bool curl_hold = false;
        int curl_held[8] = {};
        for (int i = 0; i < 8 && curl_n >= 0; i++) {
            const int mv = std::max(0, curl_n - 8 * i) % 192;
            curl_held[i] = 0xc0 + 2 * (mv <= 96 ? mv : 192 - mv);
        }
        auto arm_step = [&](int a, int& dx, int& dy) {
            a &= 0x1ff;
            const int o = a >> 6, c = (a & 63) * 2, cp = 0x7e - c;
            const uint16_t t = uint16_t(sym::rom_octopus_DATA_6CA_);
            auto m8 = [&](int k) { return (8 * rom(uint16_t(t + k))) >> 8; };
            switch (o) {
                case 0: dy = m8(c), dx = m8(c + 1); break;
                case 1: dx = m8(2 + cp), dy = m8(3 + cp); break;
                case 2: dx = -m8(2 + c), dy = m8(3 + c); break;
                case 3: dy = m8(cp), dx = -m8(cp + 1); break;
                case 4: dy = -m8(c), dx = -m8(c + 1); break;
                case 5: dx = -m8(2 + cp), dy = -m8(3 + cp); break;
                case 6: dx = m8(2 + c), dy = -m8(3 + c); break;
                default: dy = -m8(cp), dx = m8(cp + 1); break;
            }
        };
        if (curl) {
            for (int k = 1; k < ent_snap_len_ && k < 32 && curl_n_real < 8; k++) {
                const uint8_t* e = ent_snap_ + k * 32;
                if ((e[0] & 0x7f) != kArm) continue;
                if (!curl_n_real) curl_k = tracks_[k].type == kArm ? tracks_[k].age : 0;
                curl_x[curl_n_real] = float(e[12]) - 256.0f * int8_t(e[9]);
                curl_y[curl_n_real] = float(e[14]) + float(sms::kHeight) * int8_t(e[10]);
                curl_a[curl_n_real] = ((e[28] & 1) << 8) | e[27];
                curl_n_real++;
            }
            if (curl_n_real == 8 && curl_k + 1 < curl_n) {
                const int cur = ram(sym::v_currentScreenNumber) & 0x7f;
                const uint16_t table = uint16_t(ram(sym::v_entityDescriptorsPointer) | ram(sym::v_entityDescriptorsPointer + 1) << 8);
                uint16_t p = uint16_t(rom(uint16_t(table + 2 * cur)) | rom(uint16_t(table + 2 * cur + 1)) << 8);
                int ti = 0;
                for (int guard = 0; guard < 8 && !ti; guard++) {
                    const uint8_t c = rom(p);
                    if (!(c & 0x80)) break;
                    if (c & 0x01) p = uint16_t(p + 5);
                    else if (c & 0x02) ti = rom(uint16_t(p + 1));
                    else if (c & 0x04) p = uint16_t(p + 5);
                    else p = uint16_t(p + 2 + rom(uint16_t(p + 1)));
                }
                float xmin = 1e9f;
                for (int i = 0; i < 8; i++) xmin = std::min(xmin, curl_x[i]);
                curl_w = std::clamp((256.0f + 48.0f - xmin) / 48.0f, 0.0f, 1.0f);
                if ((ti == 1 || ti == 2) && curl_w < 1) {
                    const uint16_t arms = uint16_t(rom(uint16_t(sym::rom__DATA_7102_ + 2 * (ti - 1))) | rom(uint16_t(sym::rom__DATA_7102_ + 2 * (ti - 1) + 1)) << 8);
                    arm_screen = cur, arm_y0 = rom(uint16_t(arms + 3)), arm_x0 = rom(uint16_t(arms + 4));
                    curl_hold = true;
                }
            }
        }
        for (int k = 1; k < ent_snap_len_ && k < 32; k++) {
            const uint8_t* e = ent_snap_ + k * 32;
            Track& t = tracks_[k];
            const uint8_t type = e[0] & 0x7f;
            if (type != t.type && !arm_old && (t.type == kArm || type == kArm)) {
                if (t.type == kArm && !type) {
                    if (t.x < 8 && t.x >= -16 && t.seen && !t.pieces.empty()) arm_dropped.push_back(t.serial);
                    else arm_off_edge = true;
                } else arm_ends = true;
            }
            if (type != t.type) {
                const int side = t.off ? 0 : t.x < 8 ? -1 : t.x >= 248 ? 1 : 0;
                if (t.type && !type && t.seen && !t.pieces.empty() && t.type != 0x2b && (side || t.extra_n > 0) && (arm_old || t.type != kArm)) {
                    Ghost g{{}, t.wx, t.wy, 0, t.type};
                    g.side = side;
                    g.serial = t.serial;
                    const bool in_air = (t.type >= 0x38 && t.type <= 0x3b) || t.type == 0x29 || t.type == 0x22 ||
                                        (t.type == 0x37 && t.wy < t.low - 1);
                    if (!side || in_air || waits_off(t.type)) g.out = 0;
                    static const bool go_on_old = getenv("AK_GHOST_GO_ON") != nullptr;
                    if (!go_on_old) g.out = 0;
                    bool seen_piece = false;
                    for (const Sprite& p : t.pieces) seen_piece |= !unseen_tile_[p.tile];
                    for (Sprite p : t.pieces) {
                        if (unseen_tile_[p.tile] && !seen_piece) continue;
                        p.x = int16_t(p.x - t.x);
                        p.y = int16_t(p.y - t.y);
                        g.pieces.push_back(p);
                    }
                    g.shift = shift, g.tall = tall;
                    if (g.out < 0 && !going_on(t, g)) g.out = 0;
                    ghosts_.push_back(g);
                    if (ent_debug) fprintf(stderr, "entev %u: ghost of k%d type %02x at %.0f,%.0f%s, now type %02x\n", f.number, k, t.type, t.x, t.y, g.out >= 0 ? " (dissolving)" : "", type);
                    if (ent_debug && g.out < 0)
                        fprintf(stderr, "entev %u: ghost of k%d goes on: %zu moves (first %.2f,%.2f), %zu layouts of %d frames, %s\n", f.number, k, g.mdx.size(),
                                g.mdx[0], g.mdy[0], g.descs.size(), g.run, g.foot >= 0 ? "on the ground" : "in the air");
                }
                else if (ent_debug && t.type)
                    fprintf(stderr, "entev %u: gone k%d type %02x at %.0f,%.0f seen %d, now type %02x\n", f.number, k, t.type, t.x, t.y, int(t.seen), type);
                const bool was = t.type != 0;
                const Track before = t;
                t = Track{};
                t.type = type;
                t.serial = was ? before.serial : ++ent_serial_;
                t.age = was ? 1 : 0;
                if (was) t.x = before.x, t.y = before.y, t.off = before.off, t.vis = before.vis, t.shown = before.shown;
                t.moved = was;
            }
            if (!type) continue;
            const int8_t off_x = int8_t(e[9]), off_y = int8_t(e[10]);
            const float ex = float(e[12]) - 256.0f * off_x, ey = float(e[14]) + float(sms::kHeight) * off_y;
            const bool game_draws_above = off_x == 0 && off_y == -1 && e[14] >= 0xa8;
            uint16_t desc = uint16_t(e[7] | (e[8] << 8));
            {
                const bool off_game = off_x != 0 || off_y != 0 || ex < 0 || ex >= 256;
                if (t.age > 0 && off_game && desc != t.shown_desc && desc == t.prev_desc && t.desc_age < 8) desc = t.shown_desc;
                if (desc != t.shown_desc) t.prev_desc = t.shown_desc, t.shown_desc = desc, t.desc_age = 0;
                else t.desc_age++;
            }
            const int n = desc >= 0x8000 && desc < 0xc000 ? rom(desc) : 0;
            t.pieces.clear();
            if (n >= 1 && n <= 16) {
                for (int i = 0; i < n; i++) {
                    Sprite s;
                    s.y = int16_t(ey + int8_t(rom(uint16_t(desc + 2 + i))) + 1);
                    s.x = int16_t(ex + int8_t(rom(uint16_t(desc + 2 + n + i * 2))) - shift);
                    s.tile = rom(uint16_t(desc + 2 + n + i * 2 + 1));
                    if (tall) s.tile &= 0xfe;
                    s.tall = tall;
                    t.pieces.push_back(s);
                }
            }
            if (t.age == 0) t.fade = settled_ && in_view(ex, ey) && (ex < -4 || ex >= 252) && !(type == kArm && arm_screen >= 0);
            if (t.age == 0) t.born_x = ex;
            bool vis = false;
            for (const Sprite& p : t.pieces)
                vis |= p.y < sms::kHeight && p.y + 16 > 0 && p.x + 16 > 0 && p.x < 256 && !unseen_tile_[p.tile] &&
                       (!waits_off(type) || (!off_x && !off_y));
            if (in_rooms && settled_ && t.age > 0 && !t.vis && !t.shown && vis && (t.x < 8 || t.x >= 248 || t.off)) {
                t.fade = true, t.fade_from = t.age, t.born_x = ex;
                if (ent_debug) fprintf(stderr, "entev %u: fade in (room) k%d type %02x at %.0f,%.0f\n", f.number, k, type, ex, ey);
            }
            t.vis = vis;
            t.shown |= vis;
            {
                static const bool inblock_old = getenv("AK_INBLOCK_OLD") != nullptr;
                static const bool still_old = getenv("AK_INBLOCK_STILL_OLD") != nullptr;
                static const bool flame_start_old = getenv("AK_FLAME_START_OLD") != nullptr;
                if (type == 0x3d && !flame_start_old) {
                    const uint16_t turn = uint16_t(e[27] | (e[28] & 1) << 8);
                    if (t.age <= 1) t.first_turn = turn;
                    else if (turn != t.first_turn) t.moved = true;
                } else {
                    const float wx_snap = ex + e[11] / 256.0f + float(ent_cam_x_), wy_snap = ey + e[13] / 256.0f + float(ent_cam_y_);
                    if (t.age == 0 || (t.age == 1 && t.moved)) t.first_wx = wx_snap, t.first_wy = wy_snap;
                    else if (std::fabs(wx_snap - t.first_wx) > 2 || std::fabs(wy_snap - t.first_wy) > 2) t.moved = true;
                }
                bool in_block = false;
                if (!inblock_old && (off_x || off_y) && !t.pieces.empty()) {
                    int x0 = 1 << 20, x1 = -(1 << 20), y0 = 1 << 20, y1 = -(1 << 20);
                    for (const Sprite& p : t.pieces)
                        x0 = std::min<int>(x0, p.x), x1 = std::max<int>(x1, p.x + 8), y0 = std::min<int>(y0, p.y), y1 = std::max<int>(y1, p.y + (p.tall ? 16 : 8));
                    const bool solid = solid_at(float(x0 + x1) * 0.5f + f.cam_x, float(y0 + y1) * 0.5f + f.cam_y);
                    if (still_old) {
                        const float wx_now = ex + e[11] / 256.0f + f.cam_x, wy_now = ey + e[13] / 256.0f + f.cam_y;
                        const bool still = t.age > 0 && std::fabs(wx_now - t.wx) < 1.5f && std::fabs(wy_now - t.wy) < 1.5f;
                        in_block = (still || t.in_block) && solid;
                    } else
                        in_block = !t.moved && solid && (arrive_old || type != kArm);
                }
                if (t.in_block && !in_block) t.fade = true, t.fade_from = t.age, t.born_x = ex;
                t.in_block = in_block;
            }
            float alpha = t.fade ? std::min(1.0f, float(t.age - t.fade_from + 1) / kFade) : 1.0f;
            if (ent_debug && t.age == 0 && t.fade) fprintf(stderr, "entev %u: fade in k%d type %02x at %.0f,%.0f\n", f.number, k, type, ex, ey);
            if (alpha >= 1) t.fade = false;
            bool hidden = t.in_block || (curl_hold && type == kArm);
            if (waits_off(type) && (t.near >= 0 || off_x || off_y)) {
                int x0 = 1 << 20, x1 = -(1 << 20);
                for (const Sprite& p : t.pieces) x0 = std::min<int>(x0, p.x), x1 = std::max<int>(x1, p.x + 8);
                const int gap = x0 >= 256 ? x0 - 256 : x1 <= 0 ? -x1 : 0;
                if (t.near < 0 && gap <= kNear) t.near = 0, t.born_x = ex;
                if (t.near < 0) hidden = true;
                else alpha = std::min(alpha, float(std::min(++t.near, kCloudFade)) / kCloudFade);
            }
            static const bool tracing = getenv("AK_WING_TRACE") != nullptr;
            uint16_t owner = 0;
            if (tracing) {
                tobj_.push_back({t.serial, (off_x || off_y) ? 'F' : 'L', type, float(ex) + f.cam_x, float(ey) + f.cam_y, alpha, t.born_x});
                owner = uint16_t(tobj_.size());
            }
            bool any_drawn = false;
            for (const Sprite& p : t.pieces)
                for (size_t j = 0; j < sat_count && !any_drawn; j++) {
                    const Sprite& s = f.sprites[j];
                    any_drawn = s.tile == p.tile && std::abs(s.x - p.x) <= 1 && std::abs(s.y - p.y) <= 1;
                }
            const bool hold = false;
            t.held = hold ? t.held + 1 : 0;
            t.was_drawn = any_drawn || hold;
            t.extra_n = 0;
            bool across_right = false;
            for (const Sprite& p : t.pieces) across_right |= off_x == 0 && off_y == 0 && p.x + 8 > 256;
            for (const Sprite& p : t.pieces) {
                if (p.y >= sms::kHeight || p.y < vy0 - 16 || p.x < vx0 - 8 || p.x > vx1) continue;
                const bool on_screen = off_x == 0 && off_y == 0 && p.x >= 0 && p.x < 256;
                bool in_table = false;
                if (on_screen)
                    for (size_t j = 0; j < sat_count && !in_table; j++) {
                        const Sprite& s = f.sprites[j];
                        in_table = s.tile == p.tile && std::abs(s.x - p.x) <= 1 && std::abs(s.y - p.y) <= 1;
                    }
                if ((on_screen && !hold && (in_table || (p.x >= 8 && !across_right))) || game_draws_above) {
                    for (size_t j = 0; j < sat_count; j++) {
                        Sprite& s = f.sprites[j];
                        if (!s.ent && s.tile == p.tile && std::abs(s.x - p.x) <= 1 && std::abs(s.y - p.y) <= 1) {
                            s.ent = t.serial;
                            break;
                        }
                    }
                    if (owner)
                        for (size_t j = 0; j < sat_count; j++) {
                            Sprite& s = f.sprites[j];
                            if (!s.owner && s.tile == p.tile && std::abs(s.x - p.x) <= 1 && std::abs(s.y - p.y) <= 1) {
                                s.owner = owner;
                                break;
                            }
                        }
                    if (alpha < 1)
                        for (size_t j = 0; j < sat_count; j++) {
                            Sprite& s = f.sprites[j];
                            if (s.tile == p.tile && std::abs(s.x - p.x) <= 1 && std::abs(s.y - p.y) <= 1) {
                                s.alpha = alpha;
                                s.born_x = t.born_x;
                                break;
                            }
                        }
                    continue;
                }
                if (hidden) continue;
                if (in_rooms && (off_x || off_y) && (p.x + 16 <= 0 || p.x >= 256)) continue;
                if (unseen_tile_[p.tile]) {
                    bool others = false;
                    for (const Sprite& q : t.pieces) others |= &q != &p && !unseen_tile_[q.tile];
                    if (!others) continue;
                }
                Sprite s = p;
                s.alpha = alpha;
                s.born_x = t.born_x;
                s.owner = owner;
                s.ent = t.serial;
                s.extra = true;
                s.index = uint8_t(std::min(extra_index++, 255));
                f.sprites.push_back(s);
                t.extra_n++;
            }
            const float wx = ex + e[11] / 256.0f + f.cam_x, wy = ey + e[13] / 256.0f + f.cam_y;
            t.low = std::max(t.low, wy);
            t.off = off_x || off_y;
            t.wx = wx;
            t.wy = wy;
            if (static const bool hist = getenv("AK_GHOST_GO_ON") != nullptr; hist) {
                if (t.hx.empty()) t.hx.resize(Track::kHist), t.hy.resize(Track::kHist), t.hd.resize(Track::kHist);
                const int hi = t.hn % Track::kHist;
                t.hx[hi] = ex + e[11] / 256.0f + float(ent_cam_x_), t.hy[hi] = ey + e[13] / 256.0f + float(ent_cam_y_), t.hd[hi] = desc;
                t.hn++;
            }
            t.x = ex;
            t.y = ey;
            t.seen = in_view(ex, ey);
            t.age++;
            if (ent_debug > 1) fprintf(stderr, "ent %u: k%d type %02x x %.0f y %.0f off %d,%d fl %02x desc %02x%02x\n", f.number, k, type, ex, ey, off_x, off_y, e[1], e[8], e[7]);
        }
        if (!arm_old) {
            Ghost* arm = nullptr;
            for (Ghost& g : ghosts_)
                if (g.arm) arm = &g;
            if (arm && (arm_ends || arm_off_edge) && arm->out < 0) arm->out = 0;
            if (!arm && !arm_dropped.empty() && !arm_off_edge && !arm_ends) {
                Ghost g{{}, 0, 0, 0, kArm};
                g.arm = true, g.side = -1, g.serial = arm_dropped[0];
                g.balls = arm_was;
                ghosts_.push_back(g);
                arm = &ghosts_.back();
                if (ent_debug) fprintf(stderr, "entev %u: the octopus's arm kept, %zu balls\n", f.number, g.balls.size());
            }
            if (arm && arm->out < 0)
                for (uint32_t sn : arm_dropped)
                    for (size_t i = 0; i < arm->balls.size(); i++) {
                        Ghost::Ball& b = arm->balls[i];
                        if (b.serial != sn || b.dropped) continue;
                        b.dropped = true;
                        if (i > 0) b.ox = b.wx - arm->balls[i - 1].wx, b.oy = b.wy - arm->balls[i - 1].wy;
                        if (ent_debug) fprintf(stderr, "entev %u: the arm's ball %zu dropped at %.0f,%.0f: drawn on\n", f.number, i, b.wx - f.cam_x, b.wy - f.cam_y);
                    }
        }
        float arm_head = 1e9f;
        float arm_left = 1e9f;
        const size_t arm_from = f.sprites.size();
        if (arm_screen >= 0) {
            bool arm_now = false;
            for (int k = 1; k < 32; k++) arm_now |= tracks_[k].type == kArm;
            std::vector<Sprite> pcs;
            pieces_of(uint16_t(sym::rom__DATA_84E3_), shift, tall, pcs);
            static const bool tracing = getenv("AK_WING_TRACE") != nullptr;
            auto ball = [&](int i, float wx, float wy) {
                const int ex = int(std::floor(wx - f.cam_x)), ey = int(std::floor(wy - f.cam_y));
                uint16_t owner = 0;
                if (tracing) {
                    tobj_.push_back({0xff000000u + uint32_t(i), 'P', kArm, wx, wy, 1.0f, float(ex)});
                    owner = uint16_t(tobj_.size());
                }
                for (Sprite s : pcs) {
                    s.x = int16_t(s.x + ex), s.y = int16_t(s.y + ey);
                    if (s.y >= sms::kHeight || s.y < vy0 - 16 || s.x < vx0 - 8 || s.x > vx1 || (s.x < 256 && s.x + 8 > 0)) continue;
                    s.alpha = 1;
                    s.owner = owner;
                    s.born_x = float(s.x);
                    s.extra = true;
                    s.index = uint8_t(std::min(extra_index++, 255));
                    f.sprites.push_back(s);
                }
            };
            const float root_x = 256.0f * float(arm_screen) + arm_x0, root_y = float(arm_y0) + float(f.cam_y);
            if (!curl) {
                if (!arm_now)
                    for (int i = 0; i < 8; i++) ball(i, root_x - 5.0f * float(i + 1), root_y + 5.0f * float(i + 1));
            } else if (!arm_now || curl_hold) {
                const int* held = curl_held;
                float rx = root_x, ry = root_y;
                int ang[8];
                for (int i = 0; i < 8; i++) ang[i] = held[i];
                if (arm_now) {
                    int dx, dy;
                    arm_step(curl_a[0], dx, dy);
                    const float gx = curl_x[0] - float(dx) + f.cam_x, gy = curl_y[0] - float(dy) + f.cam_y;
                    rx += (gx - rx) * curl_w, ry += (gy - ry) * curl_w;
                    for (int i = 0; i < 8; i++) ang[i] = int(std::lround(float(held[i]) + float(curl_a[i] - held[i]) * curl_w));
                }
                arm_head = rx + 4 - f.cam_x;
                float gap = 0;
                if (rx + 4 - f.cam_x < vx1) {
                    float x = rx, y = ry;
                    for (int i = 0; i < 8; i++) {
                        int dx, dy;
                        arm_step(ang[i], dx, dy);
                        x += float(dx), y += float(dy);
                        ball(i, x, y);
                        arm_left = std::min(arm_left, x - f.cam_x);
                        if (arm_now) gap = std::max(gap, std::max(std::fabs(x - f.cam_x - curl_x[i]), std::fabs(y - f.cam_y - curl_y[i])));
                    }
                }
                if (ent_debug && arm_now) fprintf(stderr, "entev %u: the arm held, %.0f px off the game's (angles %x %x %x %x %x %x %x %x held %x %x %x %x %x %x %x %x)\n", f.number, gap, curl_a[0], curl_a[1], curl_a[2], curl_a[3], curl_a[4], curl_a[5], curl_a[6], curl_a[7], held[0], held[1], held[2], held[3], held[4], held[5], held[6], held[7]);
            }
            if (ent_debug && (!arm_now || curl_hold)) fprintf(stderr, "entev %u: the octopus's arm to come (screen %d), root at %.0f, %s k %d w %.2f\n", f.number, arm_screen, root_x - f.cam_x, curl ? "curl" : "flat", curl_k, curl_w);
        }
        if (curl) {
            const size_t arm_to = f.sprites.size();
            std::vector<uint32_t> arm_serials;
            if (curl_n_real == 8 && !curl_hold) {
                int dx = 0, dy = 0;
                arm_step(curl_a[0], dx, dy);
                if (arm_head > 1e8f) arm_head = curl_x[0] - float(dx) + 4;
                for (int i = 0; i < 8; i++) arm_left = std::min(arm_left, curl_x[i]);
                for (int k = 1; k < 32; k++)
                    if (tracks_[k].type == kArm) arm_serials.push_back(tracks_[k].serial);
            }
            constexpr int kArmFade = 8;
            if (arm_head > 1e8f) arm_seen_ = 0;
            else if (arm_seen_ == 0 && arm_head >= view_r_ && arm_left >= sms::kWidth + 24) arm_seen_ = 0;
            else arm_seen_ = settled_ ? std::min(arm_seen_ + 1, kArmFade) : kArmFade;
            if (arm_head < 1e8f && arm_seen_ < kArmFade) {
                const float a = float(arm_seen_) / kArmFade;
                bool gone = false;
                for (size_t i = arm_from; i < arm_to; i++) {
                    Sprite& s = f.sprites[i];
                    if (a <= 0) s.alpha = -1, gone = true;
                    else s.alpha = std::min(s.alpha, a), s.born_x = 128;
                }
                for (size_t i = 0; i < arm_from && !arm_serials.empty(); i++) {
                    Sprite& s = f.sprites[i];
                    if (!s.extra || !s.ent || std::find(arm_serials.begin(), arm_serials.end(), s.ent) == arm_serials.end()) continue;
                    if (a <= 0) s.alpha = -1, gone = true;
                    else s.alpha = std::min(s.alpha, a), s.born_x = 128;
                }
                for (TraceObj& o : tobj_)
                    if (o.type == kArm && (o.kind == 'P' || std::find(arm_serials.begin(), arm_serials.end(), o.id) != arm_serials.end()))
                        o.alpha = std::min(o.alpha, std::max(a, 0.0f)), o.born_x = 128;
                if (gone) f.sprites.erase(std::remove_if(f.sprites.begin(), f.sprites.end(), [](const Sprite& s) { return s.alpha < 0; }), f.sprites.end());
            }
            if (ent_debug && arm_head < 1e8f && (arm_seen_ < kArmFade || ent_debug > 1)) fprintf(stderr, "entev %u: the octopus's head at %.0f (the view to %.0f): its arm %d/%d in\n", f.number, arm_head, view_r_, arm_seen_, kArmFade);
        }
        for (Ghost& g : ghosts_) {
            g.age++;
            if (g.arm) {
                bool all = true, in_sight = false;
                for (size_t i = 0; i < g.balls.size(); i++) {
                    Ghost::Ball& b = g.balls[i];
                    if (!b.dropped) {
                        all = false;
                        for (int k = 1; k < 32; k++)
                            if (tracks_[k].type == kArm && tracks_[k].serial == b.serial) {
                                b.wx = tracks_[k].wx, b.wy = tracks_[k].wy;
                                break;
                            }
                        continue;
                    }
                    if (i > 0) b.wx = g.balls[i - 1].wx + b.ox, b.wy = g.balls[i - 1].wy + b.oy;
                    const float px = b.piece.x + b.wx - f.cam_x, py = b.piece.y + b.wy - f.cam_y;
                    in_sight |= px + 8 > -kMargin && px < sms::kWidth + kMargin && py < sms::kHeight && py + 16 > -kVMargin;
                }
                if (all && !g.balls.empty() && g.balls[0].wx - f.cam_x > 8 && g.out < 0) g.out = 0;
                if ((all && !in_sight) || g.out >= kFade || g.balls.empty()) {
                    if (ent_debug) fprintf(stderr, "entev %u: the octopus's arm ends (%s)\n", f.number, g.out >= kFade ? "dissolved" : "out of view");
                    g.age = -1;
                    continue;
                }
                const float alpha = g.out >= 0 ? 1.0f - float(++g.out) / kFade : 1.0f;
                static const bool tracing = getenv("AK_WING_TRACE") != nullptr;
                for (const Ghost::Ball& b : g.balls) {
                    if (!b.dropped) continue;
                    uint16_t owner = 0;
                    if (tracing) {
                        tobj_.push_back({b.serial, all ? 'G' : 'A', kArm, b.wx, b.wy, alpha, std::floor(b.wx - f.cam_x)});
                        owner = uint16_t(tobj_.size());
                    }
                    Sprite s = b.piece;
                    s.owner = owner;
                    s.ent = b.serial;
                    s.alpha = alpha;
                    s.x = int16_t(b.piece.x + std::floor(b.wx - f.cam_x));
                    s.y = int16_t(b.piece.y + std::floor(b.wy - f.cam_y));
                    s.born_x = float(s.x);
                    if (s.y >= sms::kHeight || s.x <= -kMargin - 8 || s.x >= sms::kWidth + kMargin) continue;
                    s.extra = true;
                    s.dx = s.dy = 0;
                    s.index = uint8_t(std::min(extra_index++, 255));
                    f.sprites.push_back(s);
                }
                continue;
            }
            if (g.out < 0 && !g.mdx.empty()) {
                const float mx = g.mdx[size_t(g.mi)], my = g.mdy[size_t(g.mi)];
                int x0 = 1 << 20, x1 = -(1 << 20), y0 = 1 << 20, y1 = -(1 << 20);
                for (const Sprite& p : g.pieces)
                    x0 = std::min<int>(x0, p.x), x1 = std::max<int>(x1, p.x + 8), y0 = std::min<int>(y0, p.y), y1 = std::max<int>(y1, p.y + (p.tall ? 16 : 8));
                bool blocked = false;
                if (x0 < x1 && mx != 0) {
                    const float nx = g.wx + mx, ny = g.wy + my;
                    const float lead = mx > 0 ? nx + x1 - 1 : nx + x0;
                    blocked = solid_at(lead, ny + (y0 + y1) * 0.5f) || solid_at(lead, ny + y1 - 4);
                    if (g.foot >= 0) blocked |= !solid_at(lead, ny + y1 + g.foot);
                }
                if (blocked) {
                    g.out = 0;
                    if (ent_debug) fprintf(stderr, "entev %u: ghost of type %02x runs into something at %.0f,%.0f: dissolves\n", f.number, g.type, g.wx - f.cam_x, g.wy - f.cam_y);
                } else {
                    g.wx += mx, g.wy += my;
                    g.mi = (g.mi + 1) % int(g.mdx.size());
                    if (++g.run_at >= g.run && g.descs.size() > 1) g.run_at = 0, g.di = (g.di + 1) % int(g.descs.size());
                    if (!g.descs.empty()) {
                        std::vector<Sprite> ps;
                        pieces_of(g.descs[size_t(g.di)], g.shift, g.tall, ps);
                        bool seen_piece = false;
                        for (const Sprite& p : ps) seen_piece |= !unseen_tile_[p.tile];
                        g.pieces.clear();
                        for (const Sprite& p : ps)
                            if (!unseen_tile_[p.tile] || seen_piece) g.pieces.push_back(p);
                    }
                }
            }
            const float sx = g.wx - f.cam_x, sy = g.wy - f.cam_y;
            bool gone = false;
            bool back = false;
            for (int k = 1; k < 32 && !back; k++)
                back = tracks_[k].type && family(tracks_[k].type) == family(g.type) && tracks_[k].age > 0 &&
                       std::abs(tracks_[k].wx - g.wx) < 48 && std::abs(tracks_[k].wy - g.wy) < 48;
            if (back) {
                if (ent_debug) fprintf(stderr, "entev %u: ghost of type %02x ends at %.0f,%.0f after %d frames (the game has it again)\n", f.number, g.type, sx, sy, g.age);
                g.age = -1;
                continue;
            }
            if ((g.side < 0 && sx > 8) || (g.side > 0 && sx < 248)) gone = true;
            if (gone && g.out < 0) g.out = 0;
            bool in_sight = false;
            for (const Sprite& p : g.pieces) {
                const float px = p.x + sx, py = p.y + sy;
                in_sight |= px + 8 > -kMargin && px < sms::kWidth + kMargin && py < sms::kHeight && py + 16 > -kVMargin;
            }
            if (!in_sight || g.out >= kFade) {
                if (ent_debug) fprintf(stderr, "entev %u: ghost of type %02x ends at %.0f,%.0f after %d frames (%s)\n", f.number, g.type, sx, sy, g.age, in_sight ? "dissolved" : "out of view");
                g.age = -1;
                continue;
            }
            const float alpha = g.out >= 0 ? 1.0f - float(++g.out) / kFade : 1.0f;
            static const bool tracing = getenv("AK_WING_TRACE") != nullptr;
            uint16_t owner = 0;
            if (tracing) {
                tobj_.push_back({g.serial, 'G', g.type, g.wx, g.wy, alpha, std::floor(sx)});
                owner = uint16_t(tobj_.size());
            }
            for (const Sprite& p : g.pieces) {
                Sprite s = p;
                s.owner = owner;
                s.alpha = alpha;
                s.x = int16_t(p.x + std::floor(sx));
                s.y = int16_t(p.y + std::floor(sy));
                s.born_x = float(s.x);
                if (s.y >= sms::kHeight || s.x <= -kMargin - 8 || s.x >= sms::kWidth + kMargin) continue;
                s.extra = true;
                s.index = uint8_t(std::min(extra_index++, 255));
                f.sprites.push_back(s);
            }
        }
        ghosts_.erase(std::remove_if(ghosts_.begin(), ghosts_.end(), [](const Ghost& g) { return g.age < 0; }), ghosts_.end());
        settled_ = true;
    }
    static const bool ent_dbg = getenv("AK_ENT_DEBUG") != nullptr;
    if (ent_dbg) {
        int extras = 0, fading = 0;
        for (size_t j = 0; j < f.sprites.size(); j++) {
            extras += f.sprites[j].extra;
            fading += f.sprites[j].alpha < 1;
        }
        if (extras || fading || !ghosts_.empty())
        {
            fprintf(stderr, "entities frame %u: %d extra sprites, %d fading, %zu ghosts:", f.number, extras, fading, ghosts_.size());
            for (const Sprite& sp : f.sprites)
                if (sp.extra) fprintf(stderr, " %d,%d t%d", sp.x, sp.y, sp.tile);
            fprintf(stderr, "\n");
        }
    }
    ent_cam_x_ = f.cam_x, ent_cam_y_ = f.cam_y;
    ent_snap_ptr_ = uint16_t(ram(sym::v_entitydataArrayPointer) | (ram(sym::v_entitydataArrayPointer + 1) << 8));
    ent_snap_len_ = std::min<int>(ram(sym::v_entitydataArrayLength), 32);
    ent_snap_ok_ = ent_snap_ptr_ >= 0xc000 && ent_snap_ptr_ + ent_snap_len_ * 32 <= 0xe000;
    if (ent_snap_ok_)
        for (int i = 0; i < ent_snap_len_ * 32; i++) ent_snap_[i] = ram(uint16_t(ent_snap_ptr_ + i));
}

}
