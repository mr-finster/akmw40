#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "img.h"

namespace packgen {

struct BgTile {
    int c, r;
    uint64_t kp, ka;
    int hf, vf, pr;
};
struct SprTile {
    int x, y;
    uint64_t kp, ka;
};
struct Dump {
    std::string dir;
    std::string name;
    int frame = 0;
    bool sprites = false;
    Img img;
    uint8_t cram[32] = {};
    int level = 0;
    std::vector<BgTile> tiles;
    std::vector<SprTile> spr;
};

struct Job {
    std::string dir;
    int level = 0;
    int frames = 0;
    std::vector<int> shots;
    struct Press {
        int frame, n;
        uint8_t pad;
        bool pause;
    };
    std::vector<Press> presses;
    struct Poke {
        int frame, n;
        uint16_t addr;
        uint8_t val;
    };
    std::vector<Poke> pokes;
    bool map_art = false;
    std::vector<int> sprite_shots;
};

std::vector<Job> make16_jobs();
bool run_job(const std::vector<uint8_t>& rom, const Job& job, const std::function<void(Dump&)>& take,
             const std::function<bool(int)>& tick);

}
