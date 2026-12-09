#pragma once
#include <array>
#include <functional>
#include <string>
#include <vector>
#include "../render/renderer.h"
#include "../render/frame.h"

struct MenuItem {
    std::string label;
    std::function<std::string()> value;
    std::function<void(int dir)> change;
    std::function<void()> action;
    std::function<const uint32_t*()> value_icon = nullptr;
    int icon = -1;
};

struct Menu {
    bool open = false;
    bool icons = false;
    int sel = 0;
    std::vector<MenuItem> items;
    std::string title, footer;
    std::string text;
    float text_room = 0;
    bool centre = false;
    std::vector<std::string> tabs;
    int tab = 0;
    std::function<int()> tab_marked;
    bool tight = false;

    enum Key { Up, Down, Left, Right, Select, Back, TabPrev, TabNext };
    void key(Key k);
    void draw(render::Renderer& r, int w, int h) const;
    void draw_k(render::Renderer& r, int w, int h, float k) const;
    int item_at(float x, float y) const;

private:
    mutable int blink_ = 0;
    mutable int pitch_ = 14;
    mutable std::vector<std::array<float, 4>> boxes_;
};

struct Lobby {
    bool open = false;
    int dev[4] = {-1, -1, -1, -1};
    int bots = 3;
    int lives = 5;
    bool enemies = false;
    int target = 20;
    int cpu_level = 1;
    int time = 0;
    int stage = 0;
    int teams = 0;
    static constexpr int kTimes[4] = {1, 2, 3, 5};
    void step_mode(int dir);
    std::string value(int row) const;
    struct Dev {
        int dev;
        std::string join, back, start;
    };
    std::vector<Dev> devs = {{0, "Z", "ESC", "ENTER"}};
    int sel = 7;
    enum { kBots, kLevel, kMode, kEnemies, kStage, kTeams, kTarget, kStart, kBack, kRows };
    int people() const;
    int free_places() const { return 4 - people(); }
    int place_of(int d) const;
    int join(int d);
    void leave(int d);
    void draw(render::Renderer& r, int w, int h) const;
    void draw_k(render::Renderer& r, int w, int h, float k) const;

private:
    mutable int blink_ = 0;
};

struct RunSetup {
    bool open = false;
    uint32_t seed = 0;
    int length = 12, lives = 3;
    bool interludes = true;
    int sel = 0;
    bool editing = false;
    int digit = 5;
    enum { kSeed, kNew, kLength, kLives, kStart, kBack, kRows };
    static constexpr int kLengths[5] = {6, 9, 12, 16, 24};
    void step_length(int dir);
    void step_digit(int dir);
    void type(int d);
    void draw(render::Renderer& r, int w, int h) const;
    void draw_k(render::Renderer& r, int w, int h, float k) const;

private:
    mutable int blink_ = 0;
};

void draw_hud(render::Renderer& r, int w, int h, const render::Frame::Hud& hud, bool fast = false);
void draw_marks(render::Renderer& r, int w, int h, const render::Frame::Hud& hud);
void draw_badge(render::Renderer& r, int w, int h, float k, const std::string& head, const std::string& line, float a);
void draw_button(render::Renderer& r, int w, int h, float cx, float y, float k, const std::string& label, bool hot, float out[4]);
extern bool hud_round;
extern float hud_min;
float hud_dot(const render::Renderer& r);
