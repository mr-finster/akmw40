#pragma once
#include <deque>
#include <future>
#include <memory>
#include <string>
#include <vector>
#include "../render/build.h"
#include "../sms/sms.h"
#include "miracle.h"
#include "arena.h"
#include "food.h"
#include "fm.h"

namespace game {
struct RomInfo {
    const char* sha1;
    const char* name;
    uint32_t crc;
};
extern const RomInfo kRoms[2];

constexpr double kFrameRate = 3579545.0 / (sms::kCyclesPerLine * sms::kLines);

struct Game {
    sms::Machine m;
    render::Builder builder;
    const render::ArtPack* last_art_ = nullptr;
    bool last_wide_ = true;
    render::Options options;
    std::unique_ptr<render::Frame> cur, prev;
    bool use_rec = true;
    bool allow_foreign = false;
    bool build = true;
    uint32_t wide_gen = 0;
    uint32_t arena_begun_ = 0;
    uint32_t builder_gen = 0;
    uint32_t frames_gen = 0;
    void game_hud(render::Frame::Hud& h, bool lives_on);
    void build_picture();
    void picture_words();
    int view_w = 0;
    int engine = -1;

    void set_fm(bool on);
    bool fm_on() const { return fm_ != nullptr; }
    void sound_restart() { if (fm_) fm_->restart(); }
    std::unique_ptr<fm::Music> fm_;

    bool load(const std::vector<uint8_t>& rom, std::string* err);
    void reset();
    void frame(uint8_t pad1, uint8_t pad2, bool pause);
    bool settle_title_logo();
    bool title_opening_done() const;
    bool save_state(const std::string& path, std::string* err) const;
    bool load_state(const std::string& path, std::string* err);
    void snapshot(std::vector<uint8_t>& out) const;
    bool restore(const std::vector<uint8_t>& d, std::string* err = nullptr);
    struct ModeTag {
        uint32_t seed = 0;
        int32_t length = 0;
        uint8_t run = 0, interludes = 0, pad_[2] = {0, 0};
    };
    ModeTag mode_tag() const;

    struct RunOptions {
        int length = miracle::kRunStages;
        bool interludes = true;
        int lives = 3;
    };
    void start_run(uint32_t seed, bool from_power_on, const RunOptions& opt);
    void start_run(uint32_t seed, bool from_power_on = true);
    void end_run();
    struct Run {
        bool on = false;
        uint32_t seed = 0;
        int stage = -1;
        int reached = 0;
        int first = 0;
        RunOptions opt;
        miracle::Stage cur;
        std::string error;
    } run;
    std::vector<uint8_t> pristine;

    arena::Arena arena;
    uint8_t arena_pads[4] = {};
    bool continue_choice = true;
    int food = 0;
    std::string food_dir;
    bool keep_food(const std::vector<uint8_t>& rom, bool* hamburger = nullptr);
    food::Set own_food_;
    std::vector<food::Swap> food_swaps_;
    std::vector<food::Held> food_held_;
    std::vector<food::Swap> food_undo_;
    void food_settle();
    std::array<uint8_t, 96> food_item_{};
    int logo_frames_ = 0;
    int food_dx_ = 4;
    int food_pieces_[3] = {4, 2, 10};
    int food_shown_ = 0;
    bool start_arena(uint32_t seed, const arena::Who who[4], std::string* err);
    void end_arena();
    bool show_timer = true;
    int timer_state_ = 0;
    int64_t timer_ = 0;
    uint16_t ending_ptr_ = 0;
    bool ended_ = false;
    std::string timer_text() const;
    bool rewind_on = true;
    bool can_rewind() const;
    bool rewind_step(int n);
    void rewind_clear();
    struct RewindEntry {
        std::vector<uint8_t> back;
        uint8_t p1, p2;
        bool pause;
        std::vector<int16_t> snd;
    };
    bool rw_pushed_ = false;
    size_t rw_snd_from_ = 0;
    std::deque<RewindEntry> rw_;
    std::vector<uint8_t> rw_full_, rw_tmp_;
    int rw_level_ = -1;
    bool rw_replay_ = false;
    int rw_shown_ = 1000;
    bool rw_end_ = false;
    void rw_capture(std::vector<uint8_t>& out) const;
    void rw_put(const std::vector<uint8_t>& d);
    void rewind_push(uint8_t p1, uint8_t p2, bool pause);
    void make_food_icons(const std::vector<uint8_t>& r);
    void run_step();
    uint8_t life_lost_gs_ = 0;
    bool life_lost_seen_ = false;
    int in_block_frames_ = 0;
    struct StageMade {
        uint32_t seed = 0;
        int stage = -1, length = 0;
        std::vector<uint8_t> base, rom;
        miracle::Stage s;
        std::string err;
        bool ok = false;
    };
    std::shared_future<std::shared_ptr<const StageMade>> ahead_;
    void stage_ahead(int stage);
    static std::shared_ptr<const StageMade> make_run_stage(std::vector<uint8_t> base, uint32_t seed, int stage, int length);
    void game_over_choice(uint8_t& pad1);
    int cont_sel_ = 0, cont_inject_ = 0, cont_state_ = 0;
    uint8_t cont_prev_ = 0;
    int run_interlude(int index) const { return miracle::interlude_level(run.seed, index); }
    int run_level_of(int index) const { const int il = run_interlude(index); return il ? il : miracle::vertical_stage(run.seed, index) ? 1 : miracle::castle_stage(run.seed, index) ? 11 : miracle::leftward_stage(run.seed, index) ? 13 : miracle::stage_level(run.seed, index); }
};

bool read_file(const std::string& path, std::vector<uint8_t>& out, size_t max = size_t(64) << 20);
constexpr size_t kRomMax = size_t(4) << 20;
constexpr size_t kZipMax = size_t(64) << 20;

std::vector<uint8_t> fit_rom(const std::vector<uint8_t>& rom);

enum class RomRead { ok, unreadable, too_big, zip_bad, zip_none };
RomRead read_rom(const std::string& path, std::vector<uint8_t>& out, std::string* inner = nullptr);
std::string rom_read_message(RomRead r, const std::string& path);

}
