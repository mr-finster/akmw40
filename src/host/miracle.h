#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace game::miracle {
constexpr int kRunStages = 12;
constexpr int kFinaleLevel = 16;

bool thing_flies(int t);

const std::vector<int>& source_levels();

struct Flow {
    int crawl = 0, low = 0, unreached = 0, trap = 0, fixed = 0;
    std::vector<int> crawl_at, unreached_at, trap_at, seen;
};
struct Stage {
    int level = 0;
    int screens = 0;
    int joins = 0;
    std::string route;
    bool boxes_go = false;
    std::vector<std::vector<uint8_t>> room_boxes;
    uint16_t crown_desc = 0;
    int floating = 0, cut = 0;
    int items = 0, walk_short = 0, walk_box = 0;
    int frogs = 0;
    int spike_runs = 0, spike_rooms = 0, way_rooms = 0;
    int empty_rooms = 0, dry_weed = 0;
    int boat_width = 0;
    int buried = 0;
    std::string first_buried;
    int on_box = 0;
    std::string first_on_box;
    int holes = 0;
    int water_holes = 0;
    std::string first_water_hole;
    std::string first_hole;
    int high = 0;
    std::string first_high;
    int enemies = 0;
    int octopus = 0;
    std::string kinds;
    int carved = 0, blocked = 0;
    int traps = 0;
    int low_steps = 0;
    int notches = 0;
    int walker_fills = 0, walker_drops = 0;
    std::string first_floating, first_cut;
    std::string floating_at;
    std::string summary;
    std::vector<uint8_t> solid8;
    std::vector<uint8_t> blocks;
    int cols8 = 0, start_screen = 0;
    int floor_y = 160;
    int castle = 0;
    int water = 0;
    uint16_t open_words[4] = {};
    uint16_t water_words[4] = {};
    uint16_t chain_words[4] = {}, head_words[4] = {};
    uint16_t pipe_words[4] = {};
    int walker = -1;
    bool bats = false;
    int trap_c0 = -1, trap_w = 0, trap_r = 0;
    int button_r = -1, button_c = -1;
    Flow flow;
    uint16_t box_words[3][4] = {};
};

Flow flow(const std::vector<uint8_t>& solid, const std::vector<uint8_t>& deadly, int rows, int cols, int start = -1);

int stage_level(uint32_t seed, int index);
int arena_level(uint32_t seed);
int interlude_level(uint32_t seed, int index);
bool boat_stage(uint32_t seed, int index);
int boat_below(int screens);
int run_level(uint32_t seed, int index);
bool vertical_stage(uint32_t seed, int index);
int shaft_look(uint32_t seed, int index);
bool castle_stage(uint32_t seed, int index);
bool leftward_stage(uint32_t seed, int index);

extern int arena_narrow;

bool make_stage(std::vector<uint8_t>& rom, uint32_t seed, int index, Stage* out, std::string* err, bool arena = false, int water_level = 0,
                bool finale = false);

struct Verdict {
    bool ok = true;
    bool tight = false;
    bool trap = false;
    std::string kind, why;
    int inside = 0;
    std::string inside_at;
    int walkers = 0, walker_stuck = 0, walker_sunk = 0;
    std::string walker_at;
    int stray_ends = 0;
    std::string stray_at;
    int respawn_bad = 0;
    std::string respawn_at;
};
Verdict check_stage(const std::vector<uint8_t>& rom, const Stage& made);
struct StageDump {
    int R = 0, C = 0;
    std::vector<int> b;
    uint16_t meta = 0;
    std::vector<uint16_t> words;
    struct Thing { int sr, sc, kind, x, y; };
    std::vector<Thing> things;
    struct List { int sr, sc, list; std::vector<uint8_t> raw; };
    std::vector<List> lists;
    std::string kind;
};
extern StageDump* stage_dump;

}
