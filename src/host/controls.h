#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../sms/sms.h"
#include "arena.h"
#include "settings.h"
#include "text.h"

namespace controls {
inline uint8_t bit(int control, bool arena, bool swap) {
    switch (control) {
    case Settings::kUp: return sms::kUp;
    case Settings::kDown: return sms::kDown;
    case Settings::kLeft: return sms::kLeft;
    case Settings::kRight: return sms::kRight;
    case Settings::kPunch: return swap ? sms::kB1 : sms::kB2;
    case Settings::kJump: return swap ? sms::kB2 : sms::kB1;
    case Settings::kThird: return 0;
    default: return 0;
    }
}
inline uint8_t bits(const bool down[Settings::kBinds], bool arena, bool swap) {
    uint8_t p = 0;
    for (int b = 0; b < Settings::kBinds; b++)
        if (down[b]) p |= bit(b, arena, swap);
    return p;
}
inline int label_of(int control, bool swap) {
    if (swap && control == Settings::kPunch) return Settings::kJump;
    if (swap && control == Settings::kJump) return Settings::kPunch;
    return control;
}

inline std::vector<int> rows(bool old) {
    std::vector<int> r;
    for (int b = 0; b < Settings::kBinds; b++)
        if (Settings::live(b, old)) r.push_back(b);
    return r;
}
inline std::string name(int b) {
    static const tr::text names[Settings::kBinds] = {tr::BIND_UP, tr::BIND_DOWN, tr::BIND_LEFT, tr::BIND_RIGHT, tr::BIND_PUNCH,
                                                     tr::BIND_JUMP, tr::BIND_PAUSE, tr::BIND_THIRD, tr::M_REWIND, tr::BIND_FAST,
                                                     tr::V_ORIGINAL, tr::M_SAVE_STATE, tr::M_LOAD_STATE, tr::BIND_MENU};
    if (b == Settings::kArt) return std::string(tr::V_ORIGINAL) + " / " + std::string(tr::V_REMASTERED);
    return b >= 0 && b < Settings::kBinds ? std::string(names[b]) : std::string();
}

inline std::string button_name(int b) {
    static const char* const n[] = {"A / Cross", "B / Circle", "X / Square", "Y / Triangle", "Back", "Guide", "Start",
                                    "L3", "R3", "LB / L1", "RB / R1", "D-pad Up", "D-pad Down", "D-pad Left", "D-pad Right"};
    if (b == Settings::kPadLT) return "LT / L2";
    if (b == Settings::kPadRT) return "RT / R2";
    if (b < 0) return "-";
    static const char* const more[] = {"Share / Misc", "Paddle 1", "Paddle 3", "Paddle 2", "Paddle 4", "Touchpad",
                                       "Misc 2", "Misc 3", "Misc 4", "Misc 5", "Misc 6"};
    if (b >= 15 && b < 15 + int(sizeof more / sizeof *more)) return more[b - 15];
    return b < int(sizeof n / sizeof *n) ? n[b] : "Button " + std::to_string(b);
}

}
