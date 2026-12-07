#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include <memory>
#include <vector>
#include "akwide.h"
#include "artpack.h"
#include "../sms/vdp.h"

namespace render {
constexpr int kMargin = 216;
constexpr int kVMargin = 16;
constexpr int kCanvasW = sms::kWidth + 2 * kMargin;
constexpr int kCanvasH = sms::kHeight + 2 * kVMargin;

enum : uint8_t {
    kPxContent = 0x80,
    kPxHigh = 0x40,
    kPxFar = 0x20,
    kPxWide = 0x10,
    kPxSolid = 0x08,
    kPxNoCast = 0x04,
    kPxFill = 0x02,
    kPxAlt = 0x01,
};

struct Sprite {
    int16_t x, y;
    uint8_t tile;
    uint8_t tall;
    uint8_t index;
    float dx = 0, dy = 0;
    float alpha = 1;
    float born_x = 0;
    bool extra = false;
    bool own16 = false;
    bool alex = false;
    uint16_t owner = 0;
    uint32_t ent = 0;
};

namespace end_anim {
constexpr int kOpen = 8;
constexpr int kSlam = 8;
constexpr int kDrop0 = 18, kDropStep = 8, kDropDur = 8;
constexpr int kCount0 = 54, kCountDur = 40;
constexpr int kBurst = kCount0 + kCountDur + 2;
constexpr int kCrown0 = 104, kCrownLand = 114;
constexpr int kFire0 = 118, kFireStep = 16;
constexpr int kAward0 = 132, kAwardStep = 10;
constexpr int kMenu = 180;
}

struct Frame {
    uint32_t canvas[kCanvasW * kCanvasH];
    uint32_t atlas[128 * 128];
    int art_scale = 1;
    int shake_x = 0, shake_y = 0;
    struct Label {
        float fx = 0, y = 0, size = 1;
        uint32_t rgba = 0xffffffff;
        std::string s;
        bool centre = true, box = true;
        std::string sub;
        uint32_t box_rgba = 0x000000e8;
        int group = -1;
        std::string min_s;
        float sub_size = 0.5f;
    };
    std::vector<Label> labels;
    struct HudGame {
        int rewind = 0;
        bool wins_on = false;
        bool in[4] = {};
        int wins[4] = {};
        uint32_t colour[4] = {};
        bool end_on = false;
        int count = -1;
        std::string banner;
        uint32_t banner_rgba = 0xffffffffu;
        int end_sel = 0, end_winner = -1;
        int end_age = -1;
        const uint32_t* portrait[4] = {};
        std::string end_stat[4][2], end_title[4];
        std::string end_head;
        bool mark[4] = {};
        float mark_x[4] = {}, mark_y[4] = {};
        std::string clock;
    };
    struct Hud : HudGame {
        bool lives_on = false, money_on = false;
        int lives = 0;
        std::string money;
        uint32_t face[256] = {}, bag[256] = {};
        float cost_x = -1, cost_y = -1;
        bool ring_on = false, stage_on = false;
        std::string stage;
        std::string time;
        std::string seed;
        uint32_t ring[256] = {}, rice[256] = {};
    } hud;
    const ArtPack::Backdrop* scenery = nullptr;
    const ArtPack::Backdrop* above = nullptr;
    const ArtPack::Backdrop* below = nullptr;
    bool by_colour = false;
    float mix = 0;
    float tint_from[4] = {0, 0, 0, 0}, tint_to[4] = {0, 0, 0, 0};
    float tint_mix = 0;
    float grade_mul[3] = {1, 1, 1}, grade_add[3] = {0, 0, 0};
    struct Light {
        float x = 0, y = 0, rx = 0, ry = 0, step[3] = {0, 0, 0}, rings = 0, tiles = 0;
    } light[2];
    float vignette = 0;
    float bd_x = 0, bd_up = 0;
    double bd_pan = 0;
    bool bd_vertical = false;
    int side_row = 1 << 20;
    bool megadrive = false;
    uint32_t flash_steady = 0;
    int bolt_layer = -1;
    float bolt[3] = {0, 0, 0};
    int water_y = 1 << 20;
    std::vector<uint32_t> canvas_hi;
    std::vector<uint32_t> atlas_hi;
    std::vector<Sprite> sprites;
    float line_dx[kCanvasH];
    float dy = 0;
    uint32_t backdrop = 0xff000000;
    bool no_sky_fade = false;
    int wide_left = 0, wide_right = 256;
    int sprite_clip_x = -10000;
    bool display_on = true;
    float black = 0;
    uint8_t hscroll[sms::kHeight];
    uint8_t vscroll = 0;
    std::shared_ptr<const LevelMap> map;
    int cam_x = 0, cam_y = 0;
    float cam_dx = 0, cam_dy = 0;
    float sub_x = 0, sub_dx = 0, alex_x = 0, alex_dx = 0;
    float sub_c = 0, alex_c = 0;
    uint16_t scroll_v = 0, alex_v = 0;
    int alex_n = 0;
    bool boom = false;
    bool sub_ok = false, alex_ok = false;
    int room_x0 = 0, room_x1 = 0;
    uint8_t vram[0x4000];
    uint8_t cram[32];
    uint32_t far_rgb = 0;
    uint32_t number = 0;
    bool valid = false;
};

}
