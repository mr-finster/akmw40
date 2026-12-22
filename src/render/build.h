#pragma once
#include <array>
#include <cstring>
#include <deque>
#include <memory>
#include <type_traits>
#include <string>
#include <vector>
#include "akwide.h"
#include "artpack.h"
#include "frame.h"
#include <vector>

namespace render {

struct TitleArt;

struct Options {
    bool widescreen = true;
    bool fill_left_column = true;
    const ArtPack* art = nullptr;
    int front_menu = -1;
    const uint32_t* front_icon[8] = {};
    int run_stage = -1;
    bool run_final = false;
    int time_of_day = 0;
    bool shadows = false;
    int food_dx = 4;
    const uint8_t* food_item = nullptr;
    uint32_t run_seed = 0;
    int run_length = 12;
    int dive_across = 3;
    uint16_t prev_scroll_v = 0, prev_alex_v = 0;
    uint32_t prev_v_number = 0;
    bool prev_v_ok = false;
    std::vector<std::string> arena_hud;
    bool arena = false;
    int arena_shake_x = 0, arena_shake_y = 0;
    bool death_shake = true;
    bool show_seed = true;
    bool hud = true;
    std::vector<Sprite> arena_sprites;
    std::array<const uint8_t*, 256> own16{};
    int own16_colour = 3, own16_outline = 6;
    std::array<uint64_t, 256> flash_mask{};
    std::array<uint8_t, 256> flash_ci{};
    int cols_x0 = -kMargin, cols_x1 = sms::kWidth + kMargin;
    std::string mode_word[8], run_stage_word, final_word;
    const TitleArt* title_art = nullptr;
};
constexpr const char* kModes[] = {"CLASSIC", "MIRACLE RUN", "ARENA", "OPTIONS", "QUIT"};
constexpr int kModeCount = 5;
constexpr int kTitlePanel[5][4] = {{8, 8, 48, 56}, {168, 8, 248, 48}, {8, 72, 88, 184}, {216, 64, 248, 144}, {104, 120, 200, 152}};
struct TitleArt {
    std::vector<uint32_t> px[kModeCount][2][5];
    bool has(int mode, int art16) const { return mode >= 0 && mode < kModeCount && !px[mode][art16 ? 1 : 0][0].empty(); }
};


struct Builder {
    WideTracker wide;
    void build(const sms::Machine& m, const Options& opt, const Frame* prev, Frame& out);
    void keep_title(const Builder& o) {
        title_age_ = o.title_age_, title_frame_ = o.title_frame_;
        tmode_ = o.tmode_, tfrom_ = o.tfrom_, tturn_ = o.tturn_, tdir_ = o.tdir_;
        title_run_ = o.title_run_, title_out_ = o.title_out_, run_map_ = o.run_map_;
        tfrom_shut_ = o.tfrom_shut_, tshut_ = o.tshut_, tframe_ = o.tframe_;
        in_shop_ = o.in_shop_, box_closed_ = o.box_closed_, jk_ready_ = o.jk_ready_;
        play_dom_ = o.play_dom_, play_dom_level_ = o.play_dom_level_;
    }
    void keep_entities(const Builder& o) {
        for (int k = 0; k < 32; k++) tracks_[k] = o.tracks_[k];
        ghosts_ = o.ghosts_;
        memcpy(ent_snap_, o.ent_snap_, sizeof ent_snap_);
        ent_snap_ptr_ = o.ent_snap_ptr_, ent_snap_len_ = o.ent_snap_len_, ent_snap_ok_ = o.ent_snap_ok_;
        settled_ = o.settled_, ent_serial_ = o.ent_serial_, ent_map_ = o.ent_map_;
        arm_seen_ = o.arm_seen_;
        ent_cam_x_ = o.ent_cam_x_, ent_cam_y_ = o.ent_cam_y_;
        memcpy(unseen_tile_, o.unseen_tile_, sizeof unseen_tile_);
    }

private:
    void entities(const sms::Machine& m, Frame& f);
    float view_r_ = sms::kWidth + kMargin;
    int arm_seen_ = 0;
    struct Track {
        uint8_t type = 0;
        int age = 0;
        bool fade = false;
        float born_x = 0;
        bool seen = false;
        bool was_drawn = false;
        int held = 0;
        float x = 0, y = 0;
        float wx = 0, wy = 0;
        bool off = false;
        int extra_n = 0;
        int near = -1;
        bool vis = false;
        bool shown = false;
        int fade_from = 0;
        float low = -1e9f;
        std::vector<Sprite> pieces;
        uint16_t shown_desc = 0, prev_desc = 0;
        int desc_age = 0;
        bool in_block = false;
        float first_wx = 0, first_wy = 0;
        bool moved = false;
        uint16_t first_turn = 0;
        uint32_t serial = 0;
        static constexpr int kHist = 160;
        std::vector<float> hx, hy;
        std::vector<uint16_t> hd;
        int hn = 0;
    };
    struct Ghost {
        std::vector<Sprite> pieces;
        float wx, wy;
        int age;
        uint8_t type = 0;
        int side = 0;
        uint32_t serial = 0;
        int out = -1;
        std::vector<float> mdx, mdy;
        int mi = 0;
        std::vector<uint16_t> descs;
        int run = 0, run_at = 0, di = 0;
        int shift = 0;
        bool tall = false;
        float foot = 0;
        struct Ball {
            uint32_t serial = 0;
            bool dropped = false;
            float wx = 0, wy = 0;
            float ox = 0, oy = 0;
            Sprite piece{};
        };
        bool arm = false;
        std::vector<Ball> balls;
    };
    Track tracks_[32];
    std::vector<Ghost> ghosts_;
    std::vector<uint8_t> mat_;
    std::vector<uint32_t> mat_orig_;
    const LevelMap* bd_map_ = nullptr;
    int bd_ref_y_ = 0;
    int bd_level_ = -1;
    bool in_shop_ = false;
    struct BgMemo {
        std::vector<uint8_t> key, keep_bg, title_panel;
    } bg_memo_[2];
    std::vector<uint8_t> bg_key_;
    uint8_t kelp_water_[1024] = {}, kelp_water_y_[1024] = {};
    const void* last_map_ = nullptr;
    int last_n_ = 0;
    int flat_hold_ = 0;
    bool plain_prev_ = false;
    int play_dom_ = -1, play_dom_level_ = -1;
    uint64_t cell_map_ = 0;
    std::vector<uint8_t> cell_pat_, cell_has_;
    std::vector<uint16_t> cell_ent_, cell_ent0_;
    std::vector<uint8_t> cell_pat0_;
    int cam_bias_x_ = 0, last_cam_x_ = 0, last_hs_ = -1, bias_level_ = -1;
    std::vector<uint8_t> play_vram_;
    std::vector<uint8_t> pause_vram_;
    int play_vram_level_ = -1;
    int surface_y_ = 0, surface_level_ = -1;
    int title_age_ = -1;
    uint32_t title_frame_ = 0;
    int tmode_ = 0, tfrom_ = 0, tturn_ = -1, tdir_ = 1;
    int step_ = 1;
    uint32_t step_frame_ = 0;
    bool step_any_ = false;
    int crown_t_ = 0;
    float crown_x_ = 40, crown_y_ = 40;
    int death_t_ = -1, alex_st_ = 0;
    int hud_run_ = 0;
    int title_run_ = 0;
    int title_out_ = 99;
    bool run_map_ = false;
    bool tfrom_shut_ = true, tshut_ = true;
    uint32_t tframe_ = ~0u;
    const ArtPack* tsky_pack_ = nullptr;
    ArtPack::Backdrop tsky_[kModeCount];
    bool tsky_ok_[kModeCount] = {};
    std::vector<uint8_t> hi_set_;
    std::vector<uint32_t> own_fb_;
    struct JcCell {
        uint32_t walk_stamp = 0, pocket_stamp = 0, gap_stamp = 0;
        int32_t ee = -1;
        int8_t j = 0;
        int8_t kind = 0;
        int8_t pocket = -1;
        bool gap = false;
        uint32_t flood = 0;
    };
    std::vector<JcCell> jc_cells_;
    uint32_t jc_flood_ = 0;
    std::vector<int> jc_chain_;
    uint32_t jc_stamp_ = 0;
    int jk_ready_ = 10;
    bool prev_locked_ = false;
    int play_frames_ = 0;
    int start_held_ = 0;
    bool hide_sprites_ = false;
    bool keep_sprites_ = false;
    float tint_from_[4] = {}, tint_to_[4] = {};
    int64_t tint_t0_ = -1000;
    bool tint_b_ = false;
    const ArtPack::Backdrop *tint_pa_ = nullptr, *tint_pb_ = nullptr;
    struct Drop {
        uint8_t tile;
        int16_t x, y;
        uint32_t frame;
    };
    std::vector<Drop> drops_;
    int hold_ = 0;
    bool had_content_ = false;
    float black_ = 0;
    bool fading_ = false;
    std::shared_ptr<const Frame> pause_src_;
    bool pause_black_ = false;
    uint8_t font_[64 * 8] = {};
    int font_ok_ = 0;
    std::vector<uint8_t> mapped_;
    std::vector<uint8_t> water_;
    uint8_t ent_snap_[32 * 32] = {};
    uint16_t ent_snap_ptr_ = 0;
    int ent_snap_len_ = 0;
    bool ent_snap_ok_ = false;
    bool settled_ = false;
    struct TraceObj {
        uint32_t id;
        char kind;
        uint8_t type;
        float wx, wy, alpha, born_x;
    };
    std::vector<TraceObj> tobj_;
    uint32_t ent_serial_ = 0;
    void trace_wings(const sms::Machine& m, const Frame& f);
    uint8_t unseen_tile_[256] = {};
    int box_closed_ = 1000;
    std::vector<Sprite> prev_sprites_;
    uint32_t prev_sprites_n_ = 0;
    int flash_at_ = -1000;
    float bolt_x_ = 0, bolt_y_ = 0, bolt_len_ = 0;
    int bolt_layer_ = -1;
    bool bolt_was_ = false;
    uint64_t ent_map_ = 0;
    int ent_cam_x_ = 0, ent_cam_y_ = 0;
    std::vector<uint8_t> pat_copy_[2], pat_dec_[2];
    std::vector<uint32_t> pat_ver_[2];
    std::vector<uint16_t> pat_used_[2];
    std::vector<uint8_t> pat_mask_[2];
    std::vector<uint8_t> atlas_key_, atlas_ok_;
    std::vector<uint32_t> atlas_px_;
    const ArtPack* atlas_art_ = nullptr;
    uint32_t ver_next_ = 0;
    uint64_t jc_tiles_serial_ = 0, jc_tiles_version_ = ~0ull;
    std::vector<uint16_t> jc_tiles_;
    uint64_t jc_state_ = 0;
    uint32_t jc_gen_ = 1;
    struct PutKey {
        uint64_t room = 0;
        int32_t wy = 0, wxb = 0, src_cell = 0;
        uint32_t ver = 0, wt_mask = 0;
        uint32_t pal_id = 0;
        uint16_t e = 0;
        uint8_t py = 0, flags = 0;
        uint32_t spare = 0;
        uint32_t colours = 0, pad = 0;
        bool operator==(const PutKey& o) const {
            static_assert(sizeof(PutKey) == 48, "PutKey: no padding");
            const uint32_t d = uint32_t(room ^ o.room) | uint32_t((room ^ o.room) >> 32) | uint32_t(wy ^ o.wy) |
                               uint32_t(wxb ^ o.wxb) | uint32_t(src_cell ^ o.src_cell) | (ver ^ o.ver) | (wt_mask ^ o.wt_mask) |
                               (pal_id ^ o.pal_id) | uint32_t(e ^ o.e) | uint32_t(py ^ o.py) | uint32_t(flags ^ o.flags) |
                               (spare ^ o.spare) | (colours ^ o.colours) | (pad ^ o.pad);
            return d == 0;
        }
    };
    struct PutSlot {
        PutKey k;
        uint8_t pal[36] = {};
        uint32_t gen = 0, checked = 0;
        uint8_t valid = 0, slow = 0, water = 0, fill = 0;
        uint8_t fill_mode = 0, now_slow = 0, fill_pi = 0;
        uint8_t jcw = 0;
        uint8_t jcd = 0;
        uint32_t jcg = 0;
        int16_t fill_ly = 0;
        int32_t fill_wt = 0;
        const ArtPack::Layer* fill_layer = nullptr;
        uint32_t v[8] = {};
        int32_t variant = -1;
        int32_t row_wy = 0;
        struct Alt {
            uint32_t pal_id = 0;
            uint8_t pal[36] = {};
            uint8_t valid = 0, slow = 0, water = 0, fill = 0, fill_mode = 0, fill_pi = 0, jcw = 0, jcd = 0;
            uint32_t jcg = 0;
            int16_t fill_ly = 0;
            int32_t fill_wt = 0;
            const ArtPack::Layer* fill_layer = nullptr;
            uint32_t v[8] = {};
        } alt[2];
        uint8_t alt_next = 0;
    };
    std::vector<PutSlot> put_slots_;
    std::vector<int32_t> kelp_off_;
    struct PutTile {
        uint8_t key[64] = {};
        uint32_t gen = 0;
        int32_t fill_wy = 0;
        uint8_t valid = 0, slow = 0, water = 0, fill = 0, fill_mode = 0, fill_pi = 0;
        int16_t fill_ly = 0;
        int32_t fill_wt = 0;
        const ArtPack::Layer* fill_layer = nullptr;
        uint32_t v[8] = {};
    };
    std::vector<PutTile> put_tiles_;
    struct PutPal {
        uint32_t id;
        uint8_t c[65];
    };
    std::vector<PutPal> put_pals_;
    uint32_t put_pal_next_ = 0;
#define AK_LEARNED(X)                                                                                                  \
    X(cam_bias_x_) X(last_cam_x_) X(last_hs_) X(bias_level_) X(last_map_) X(bd_map_) X(bd_ref_y_) X(bd_level_)          \
    X(surface_y_) X(surface_level_) X(tracks_) X(ghosts_) X(ent_snap_) X(ent_snap_ptr_) X(ent_snap_len_) X(ent_snap_ok_) \
    X(prev_sprites_) X(prev_sprites_n_) X(in_shop_) X(kelp_water_) X(kelp_water_y_) X(last_n_) X(flat_hold_) X(plain_prev_) \
    X(play_dom_) X(play_dom_level_) X(play_vram_level_) X(title_age_) X(title_frame_) X(tmode_) X(tfrom_)  \
    X(tturn_) X(tdir_) X(death_t_) X(alex_st_) X(hud_run_) X(title_run_) X(title_out_) X(run_map_) X(tfrom_shut_)       \
    X(tshut_) X(tframe_) X(jk_ready_) X(prev_locked_) X(play_frames_) X(start_held_) X(hide_sprites_) X(keep_sprites_)  \
    X(tint_from_) X(tint_to_) X(tint_t0_) X(tint_b_) X(tint_pa_) X(tint_pb_) X(drops_) X(hold_) X(had_content_)         \
    X(settled_) X(ent_serial_) X(unseen_tile_) X(box_closed_) X(flash_at_) X(bolt_x_) X(bolt_y_) X(bolt_len_)           \
    X(bolt_layer_) X(bolt_was_) X(ent_map_) X(pause_src_) X(pause_black_) X(arm_seen_)
    struct Learned {
        uint32_t frame = 0;
#define AK_LEARNED_DECL(m) std::remove_cv_t<decltype(Builder::m)> l_##m{};
        AK_LEARNED(AK_LEARNED_DECL)
#undef AK_LEARNED_DECL
        std::shared_ptr<const std::vector<uint8_t>> play_vram;
        float sub_x = 0, sub_c = 0, alex_x = 0, alex_c = 0;
        bool sub_ok = false, alex_ok = false;
        float black = 0;
        bool fading = false;
    };
    std::deque<Learned> learned_;
    Learned redo_;
    bool redo_ok_ = false;
    struct CellsAll {
        uint64_t map = 0;
        std::vector<uint8_t> pat, has, pat0;
        std::vector<uint16_t> ent, ent0;
    };
    struct CellUndo {
        uint32_t frame = 0;
        int64_t i = -1;
        uint8_t has = 0;
        uint16_t ent = 0, ent0 = 0;
        uint8_t pat[32] = {}, pat0[32] = {};
        std::shared_ptr<CellsAll> all;
    };
    std::deque<CellUndo> cell_undo_;
    void learned_keep(uint32_t frame, const Frame& f);
    void learned_recall(uint32_t frame);
    int put_cols_log2_ = 0;
    uint32_t put_gen_ = 0, put_frame_ = 0;
    uint64_t put_state_ = 0;
};

}
