#pragma once
#include <cstdint>
#include "engine.h"

namespace engine {

struct PatchSite {
    int patch;
    uint16_t addr;
    uint16_t end;
    int count;
};

extern const char* const kPatchNames[];
extern const int kPatchCount;
extern bool patch_on[];
void configure_patches(const char* spec);
void configure_patches_from_env();
bool set_patch(const char* name, bool on);
bool patches_chosen();

void hooks_trial_begin();
void hooks_trial_end(bool stood);

namespace hooks {
void msgtext_opening(Ctx& e, const PatchSite& s);
void msgtext_wrote(Ctx& e, const PatchSite& s);

void observe_spawn(Ctx& e, const PatchSite& s);
void observe_clear(Ctx& e, const PatchSite& s);
void interpret(Ctx& e, const PatchSite& s);

struct EntityEvent {
    uint64_t frame;
    uint16_t slot;
    uint8_t type;
    uint8_t x, y;
    bool spawned;
};
int entity_events(const EntityEvent** first, int* count);
uint64_t entity_event_total();
uint64_t entity_event_digest();

void shaftcam(Ctx& e, const PatchSite& s);
void shaftcam_line(Ctx& e, const PatchSite& s);

extern int boat_dive_width;
extern int boat_dive_below;
void boatdive(Ctx& e, const PatchSite& s);
void boatdive_list(Ctx& e, const PatchSite& s);

void footrespawn(Ctx& e, const PatchSite& s);

void watersong(Ctx& e, const PatchSite& s);

void ringswitch(Ctx& e, const PatchSite& s);

void flamescroll(Ctx& e, const PatchSite& s);
void flamebehind(Ctx& e, const PatchSite& s);
void flamerooms(Ctx& e, const PatchSite& s);

void coins_asked(Ctx& e, const PatchSite& s);
void coins_engine(Ctx& e, const PatchSite& s);

extern int spawn_window;
void spawn_before(Ctx& e, const PatchSite& s);
void spawn_after(Ctx& e, const PatchSite& s);
void spawn_tail(Ctx& e, const PatchSite& s);

struct SpawnStats {
    uint64_t early_runs = 0;
    uint64_t early_entities = 0;
    uint64_t early_tails = 0;
    uint64_t taken_back = 0;
    uint64_t defer_slots = 0;
    uint64_t defer_special = 0;
    uint64_t boundaries = 0;
    uint64_t held = 0;
    uint64_t held_exact = 0;
    uint64_t fresh = 0;
    uint64_t dropped = 0;
    uint64_t doubles = 0;
    uint64_t missing = 0;
};
const SpawnStats& spawn_stats();
bool spawn_busy();
void spawn_print_stats(FILE* f);
void spawn_reset();

}
}
