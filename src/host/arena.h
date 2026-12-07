#pragma once
#include "text.h"
#include <cstdint>
#include <string>
#include <vector>
#include "../render/frame.h"

namespace sms {
struct Machine;
}

namespace game::arena {

constexpr uint8_t kB3 = 0x40;

enum class Who : uint8_t { Off, Human, Cpu };

struct Fighter {
    Who who = Who::Off;
    float x = 0, y = 0, vx = 0, vy = 0;
    float lx = 0, ly = 0;
    int ldir = 0, ldir_t = 0;
    int face_t = 99;
    int cdir = 0, cdir_t = 0;
    bool right = true, ground = false;
    bool right_was = true; uint32_t flips = 0;
    float jx = 0, jd = 0; uint32_t xflips = 0;
    int damage = 0, stocks = 3;
    int punch = 0, hurt = 0, safe = 0, dead = 0, cool = 0, anim = 0;
    int aim_at = -1, aim_on = -1, last_shot = -100000;
    int item = 0;
    int power = 0;
    int points = 0;
    int item_t = 0, fly = 0;
    int ride = 0, ride_t = 0;
    bool float_up = false;
    bool steer = false;
    int ride_hp = 0, ride_cool = 0;
    uint8_t prev = 0;
    int target = -1, think = 0;
    int last_by = -1, last_at = -1000;
    float left_x = 0, left_y = 0;
    float ax = 0, ay = 0;
    int left_how = 0, plan = 0;
    int box_side = 0;
    int jump_t = 0;
    bool rising = false;
    int walk_f = 0, walk_t = 0;
    int hold = 0;
    int poison = 0;
    int calm = 0;
    int avoid = -1, avoid_t = 0;
    float prog_d = 1e9f;
    int prog_t = 0;
    bool crouch = false;
    int fresh = 0;
    int enter = 0;
    int push_t = 0;
    int ambush = 0;
    int still = 0, wander_t = 0;
    float wander_x = 0, wander_y = 0;
    int inv = 0, cane = 0, shield = 0;
    int glove = 0;
    int fist_t = 0;
    int guard_n = 0, guard_last = -1000;
    uint8_t guard_pad = 0;
    int guard_hold = 0;
    float shun_x = 0, shun_y = 0;
    int shun_t = 0;
    int launch = 0, launch_by = -1;
    int capsule = 0;
    int rotor = 20, rotor_t = 0, rotor_f = 0, thrust = 0;
    float bump_x = 0, bump_y = 0;
    float goal_x = 0, goal_y = 0;
    float cu_x = 0, cu_y = 0;
    int cu_n = 0;
    int nav_link = -1, nav_to = -1, nav_hold = 0, nav_steer = 0, nav_fails = 0, nav_goal = -1, nav_wait = -1, nav_gen = -1;
    int nav_t = 0, nav_up = 0;
    bool nav_pre = false;
    bool nav_air = false, nav_ctl = false, nav_drop = false, nav_back = false;
    int nav_bad[4] = {-1, -1, -1, -1}, nav_bad_t[4] = {};
    float item_x = -1000, item_y = 0;
    float nav_ign_x = 0, nav_ign_y = 0;
    int nav_ign_t = 0;
    bool bumped = false, rotor_hit = false;
};

enum Item : int { kNone = 0, kBracelet, kRiceBall, kBag, kLife, kPowder, kCapsuleA, kCapsuleB, kCane, kGlove, kItemCount };
enum Ride : int { kFoot = 0, kBike, kCopter, kBoat, kRideCount };

struct Thing {
    int kind = 0;
    float x = 0, y = 0, vx = 0, vy = 0;
    int owner = -1, life = 0;
    bool ground = false;
    int aux = -1;
    int ride_t = 0, ride_hp = 0;
};

class Arena {
public:
    bool begin(sms::Machine& m, const std::vector<uint8_t>& pristine, uint32_t seed, const Who who[4], std::string* err);
    void step(sms::Machine& m, const uint8_t pads[4]);
    bool on() const { return on_; }
    bool clean() const {
        for (const Fighter& p : f_)
            if (p.who != Who::Off && p.stocks > 0 && (p.safe > 0 || p.enter > 0 || p.dead > 0 || p.inv > 0 || p.ride_cool > 0 || (p.ride && p.ride_t <= 120)))
                return false;
        return true;
    }
    void stop() { on_ = false; }
    bool log = false;
    int showcase = 0;
    int food_dx[3] = {4, 2, 10};
    int lives = 5;
    bool shake = true;
    bool enemies = false;
    int hud_style = 0;
    int target = 20;
    int cpu_level = 1;
    int cpu_each[4] = {-1, -1, -1, -1};
    int time_limit = 0;
    int stage = 0;
    int teams = 0;
    static constexpr int kStages = 9;
    static const char* const kStageNames[kStages];
    static int stage_kind(int level);
    int team_of(int i) const;
    bool mates(int a, int b) const { return teams && a != b && a >= 0 && b >= 0 && a < 4 && b < 4 && team_of(a) == team_of(b); }
    std::string winner_text(int w) const;
    std::string clock() const;
    std::string shot_aim(int i) const;
    std::string round_banner() const {
        if (over_ == 0 && time_limit <= 0 && sudden_ > kSuddenLen) return tr::MOST_LIVES;
        return over_ > 0 && !match_over_ ? winner_text(winner_) : std::string();
    }
    bool match_over() const { return match_over_; }
    int end_sel() const { return end_sel_; }
    int end_age() const { return match_over_ ? end_t_ : -1; }
    int match_winner() const { return match_winner_; }
    bool quit() const { return quit_; }
    const uint32_t* portrait(int i) const { return portrait_[i & 3]; }
    int wins(int i) const { return wins_[i & 3]; }
    bool playing(int i) const { return f_[i & 3].who != Who::Off; }
    bool at(int i, float& x, float& y) const {
        const Fighter& p = f_[i & 3];
        if (p.who == Who::Off || p.stocks <= 0 || p.dead) return false;
        x = p.x, y = p.y;
        return true;
    }
    uint8_t suit_colour(const sms::Machine& m, int i) const;
    int start_ride = 0;
    std::vector<std::string> hud() const;
    int winner() const { return winner_; }
    const std::vector<render::Sprite>& sprites() const { return sprites_; }
    const uint8_t* own16(int tile) const;
    int own16_colour() const { return glove_skin_; }
    int own16_outline() const { return glove_outline_; }
    uint64_t flash_mask(int tile) const { return flash_mask_[tile & 255]; }
    uint8_t flash_ci(int tile) const { return flash_ci_[tile & 255]; }
    uint32_t seed() const { return seed_; }
    uint32_t begun() const { return begun_; }

private:
    bool on_ = false;
    uint32_t seed_ = 0, rnd_ = 1, begun_ = 0;
    int level_ = 0, frame_ = 0, winner_ = -1, over_ = 0, drop_ = 0;
    int suit_now_[4] = {-1, -1, -1, -1};
    uint64_t flash_mask_[256] = {};
    uint8_t flash_ci_[256] = {};
    bool dot_alt_[4] = {};
    int dot_dark_ = 1;
    void write_dot(sms::Machine& m, int pl, int colour);
    int jingle_at_ = -1, died_at_ = -1000, shake_t_ = -1;
    Fighter f_[4];
    int wins_[4] = {};
    struct Stats {
        int ko = 0, falls = 0, ghost = 0, rings = 0, pushes = 0, items = 0, boxes = 0, zaps = 0, rides = 0, lost = 0;
    } stats_[4];
    bool match_over_ = false, quit_ = false;
    int end_sel_ = 0, end_t_ = 0, match_winner_ = -1;
    uint8_t end_prev_[4] = {};
    uint32_t portrait_[4][24 * 32] = {};
    void take_portraits(sms::Machine& m);
    std::vector<Thing> things_;
    std::vector<render::Sprite> sprites_;
    std::vector<uint8_t> rom_;
    std::vector<uint8_t> base_;
    static constexpr int kW = 96, kOx = -256;
    uint8_t solid_[24][kW] = {};
    uint8_t brk_[24][kW] = {};
public:
    bool narrow = false;
    int solid_cell(int r, int c) const { return r >= 0 && r < 24 && c >= 0 && c < kW ? solid_[r][c] : -1; }
private:
    int suit_ = -1;
    uint8_t suit_col_[4] = {};
    float skim_ = 160;
    void (*cpu_)(sms::Machine&, uint64_t) = nullptr;

    int castle_ = 0;
    std::vector<std::pair<float, float>> spots_;
    int water_level_ = 0;
    uint16_t open_words_[4] = {};
    uint8_t deadly_[24][kW] = {};
    struct Trap {
        float x, y;
        int cool;
    };
    std::vector<Trap> traps_;
    int shower_c0_ = -1, shower_c1_ = -1, shower_r0_ = 0;
    int shower_state_ = 0, shower_t_ = 0, shower_front_ = 0, shower_top_ = 0;
    bool shower_snd_ = false;
    uint8_t shower_music_[2] = {0, 0};
    void shower_quiet(sms::Machine& m);
    uint8_t water_[24][kW] = {};
    uint16_t under_water_[24][kW] = {};
    uint16_t water_words_[4] = {};
    struct Crusher {
        int bc, head, state, t;
    };
    std::vector<Crusher> crushers_;
    uint16_t chain_words_[4] = {}, head_words_[4] = {};
    int floor_row_[kW / 2] = {};
    void crush(sms::Machine& m);
    struct Enemy {
        int kind;
        float x, y, vx, base_y, phase;
        int t, frame, gone;
        int puff_at = -1000, puff_x = 0, puff_y = 0;
    };
    std::vector<Enemy> enemies_;
    bool enemy_floor(float want_x, float& x, float& y) const;
    float bat_band(float x) const;
    struct Storm {
        bool on = false;
        float x = -40, y = 12, vx = 0;
        int state = 0, t = 0, len = 0, max_len = 0, strikes = 0;
    } storm_;
    int storm_tile_[7] = {};
    uint8_t level_spr_pal_[16] = {};
    void storm_begin(sms::Machine& m);
    void storm_step();
    int tile_t_ = 0, tile4_ = 0, tile6_ = 0;
    void animate_tiles(sms::Machine& m);
    void filter_spots();
    void load_crown(sms::Machine& m, bool avoid_p4);
    void load_glove(sms::Machine& m);
    uint8_t glove16_[8][64] = {};
    int glove_skin_ = 3, glove_outline_ = 6;
    bool crown_avoid_ = false;
    int countdown_ = 0;
    uint8_t level_song_ = 0;
    bool resume_song_ = false;
    uint8_t song_ = 0;
public:
    std::string stat_line(int i, int which) const;
    std::string title(int i) const;
    int count_shown() const {
        if (countdown_ > 0) return countdown_ <= 45 ? 0 : (countdown_ - 45 + 59) / 60;
        if (time_limit > 0 && over_ == 0 && round_t_ > 0 && round_t_ <= 5 * 60) return (round_t_ + 59) / 60;
        if (time_limit <= 0 && over_ == 0 && sudden_ > 0 && sudden_ <= kSuddenLen) return (sudden_ + 59) / 60;
        return -1;
    }
    int round_t_ = 0;
    static constexpr int kSuddenAt = 3 * 60 * 60, kSuddenLen = 10 * 60, kSuddenSay = 2 * 60;
    int lives_t_ = 0, sudden_ = 0;
    enum Persona : int { kAllRounder = 0, kBrawler, kSneak, kRunner };
    int persona_[4] = {};
private:
    void knock(int i, const char* why, bool wall);
    std::vector<uint8_t> level_tiles_;
    int enemy_tile_[256] = {};
    void enemies_begin(sms::Machine& m, int walker, bool bats);
    void enemies_step();
    void enemy_gone(Enemy& e);
    uint32_t enemy_anim(const Enemy& e) const;
    int trap_c0_ = -1, trap_w_ = 0, trap_r_ = 0, trap_state_ = 0, trap_t_ = 0, trap_n_ = 0;
    float button_x_ = -1000, button_y_ = -1000;
    std::vector<uint16_t> trap_words_;
    std::vector<uint8_t> trap_solid_;
    void trapdoor(sms::Machine& m);
    bool press_at(float x, float y, int by);
    bool crusher_at(float x, float y) const;
    int nt_word(sms::Machine& m, int r, int c, uint16_t* w, bool write);
    bool spike_at(float x, float y) const;
    bool in_water(float x, float y) const;
    void shower(sms::Machine& m);
    void put_block(sms::Machine& m, int br, int bc, const uint16_t* words);

    uint32_t rand();
    bool solid_at(float x, float y) const;
    bool skull_at(float x, float y) const;
    void physics(Fighter& p);
    void cpu(int i, uint8_t& pad);
    void cpu_move(int i, uint8_t& pad);
    void guard(int i, uint8_t& pad, int level);
    int guard_sim(int i, uint8_t pad, int horizon, bool rival_at_button);
    void guard_frame(Fighter& q, uint8_t pad);
    void guard_giveup(int i, uint8_t way);
    int guard_deadly(int i, const Fighter& q, int k, bool rival_at_button, int* under) const;
    void cpu_shoot(int i, uint8_t& pad);
    bool shot_lines_up(int i, int j, bool right, float* along = nullptr) const;
    float stand_off(const Fighter& p, const Fighter& o, float off) const;
    bool route(float x, float y, float gx, float gy, float& nx, float& ny, bool& jump) const;
    struct NavSeg {
        int r, c0, c1;
        float x0, x1;
        std::vector<int> out, in;
    };
    struct NavLink {
        int from, to;
        float tx, lx;
        int dir, v, hold, steer, air;
        bool drop;
    };
    std::vector<NavSeg> nseg_;
    std::vector<NavLink> nlink_;
    std::vector<int16_t> nav_cell_;
    uint8_t nav_solid_[24][kW] = {};
    uint8_t nav_solid_b_[24][kW] = {};
    bool nav_built_ = false, sim_ = false, nav_live_ = true;
    int nav_at_ = -1000, nav_gen_ = 0;
    std::vector<NavSeg> nseg_b_;
    std::vector<NavLink> nlink_b_;
    std::vector<int16_t> nav_cell_b_;
    int nav_next_ = -1, nav_xi_ = 0;
    double nav_ms_ = 0, nav_step_max_ = 0;
    int nav_steps_ = 0, nav_tries_max_ = 0;
    static constexpr int kNavBudget = 300;
    void nav_build_start();
    int nav_links_from(int s, int& xi, int budget);
    bool nav_build_step(int budget);
    void nav_tick();
    bool nav_stand(int r, int c) const;
    int nav_seg_at(float x, float y) const;
    int nav_seg_under(float x, float y) const;
    void sim_frame(Fighter& q, uint8_t pad, int level);
    int nav_sim(Fighter q, int level, int dir, int hold, int steer, int steer_at, bool drop, float& lx, int& air);
    void nav_costs(int goal, float gx, std::vector<float>& h) const;
    struct DigEdge {
        int to;
        float cost;
        int n;
        int dir;
        int blk[3];
    };
    struct DigPunch {
        int s, d, R, C;
        int np, pre[3];
    };
    std::vector<std::vector<DigPunch>> dig_punch_;
    uint8_t dig_k_[24][kW] = {};
    std::vector<int> dig_state_;
    std::vector<int> dig_cell_;
    std::vector<std::vector<DigEdge>> dig_out_;
    std::vector<std::vector<std::pair<int, int>>> dig_in_;
    uint8_t dig_solid_[24][kW] = {};
    bool dig_built_ = false;
    int dig_gen_ = 0, dig_frame_ = -1000, dig_nav_gen_ = -1;
    struct DigGoal {
        float bx, by;
        int side;
        std::vector<int> goals;
        std::vector<std::vector<int>> gblk;
        std::vector<float> dist;
        std::vector<int> next;
    };
    std::vector<DigGoal> dig_goals_;
    struct DigSeen {
        float x, y;
        int blocks;
    };
    std::vector<DigSeen> dig_seen_;
    struct DigPlan {
        int at = -1000, gen = -1;
        bool ok = false;
        float gx = 0, gy = 0, bx = 0, by = 0, cost = 0;
        int side = 0, blocks = 0, dug = 0, row = -1, col = -1, t = 0, lim = 0;
        std::vector<std::pair<float, float>> shut;
        std::vector<std::pair<float, float>> noway;
        struct Side {
            float x, y;
            int side;
        };
        std::vector<Side> open;
        float ign_x = 0, ign_y = 0;
        float last_x = -1000, last_y = 0;
        int ign_t = 0;
    };
    DigPlan dig_plan_[4];
    bool dig_stand(int r, int c) const;
    void dig_build();
    void dig_tick();
    int dig_place(float x, float y) const;
    const DigGoal& dig_goal(float bx, float by, int side);
    void dig_reach(const std::vector<int>& from, const std::vector<int>* blocks, std::vector<uint8_t>& seen) const;
    int dig_path(const DigGoal& g, int s0, std::vector<int>& blocks, std::vector<int>* cells) const;
    bool dig_open(const DigGoal& g, const std::vector<uint8_t>& seen) const;
    void dig_think(int i, int level);
    void dig_walls(sms::Machine& m);
    bool nav(int i, int level, float gx, float gy, int t, uint8_t& pad);
    void thumb(Fighter& p, uint8_t& pad, int cpu_level);
    void move(int i, Fighter& p, uint8_t pad, uint8_t press);
    void control(int i, uint8_t pad);
    void hit(int from, int to, float power, float dir, bool push = false, float throw_k = 1.f, bool launch = false);
    void respawn(int i);
    void wreck(int i, const char* why);
    bool break_at(sms::Machine& m, float x, float y, int by = -1);
    void launch_step(int i);
    void life_log(int i, const char* why);
    const char* why_ = nullptr;
    void ko(int i, int by);
    struct Box {
        uint16_t addr[4], words[4];
        int due;
        float x, y;
        int kind = 0;
    };
    struct Intact {
        float x, y;
        int kind;
    };
    std::vector<Intact> intact_;
    int high_t0_ = -1, high_wait_ = 0;
    float high_x_ = 0, high_y_ = 0;
    void high_item();
    int ghost_next_ = 0;
    std::vector<Box> boxes_;
    uint16_t box_words_[3][4] = {};
    std::vector<uint8_t> sounds_;
    void sound(uint8_t id);
    void draw(sms::Machine& m);
    void fill_pose(sms::Machine& m, int base, int n, const int8_t* dy, const int8_t* dx, const uint8_t* tile, int colour);
    int load_pose(sms::Machine& m, uint32_t desc, int slot, int place, int& n, int8_t* dy, int8_t* dx, uint8_t* tile,
                  bool mirror = false);
};

}
