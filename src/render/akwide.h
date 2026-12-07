#pragma once
#include <atomic>
#include <deque>
#include <cstdint>
#include <memory>
#include <vector>
#include "../sms/sms.h"

namespace render {
constexpr uint16_t kNoTile = 0xffff;

struct LevelMap {
    static inline std::atomic<uint64_t> next_serial{1};
    uint64_t serial = next_serial++;
    int cols = 0, rows = 0;
    std::vector<uint16_t> e;
    uint64_t version = 0;
    std::shared_ptr<const std::vector<uint16_t>> built;
    uint16_t at(int c, int r) const { return e[size_t(r) * cols + c]; }
};

struct WideTracker {
    std::shared_ptr<LevelMap> map;
    uint64_t key = ~0ull;
    bool locked = false;
    bool rooms = false;
    int cam_x = 0, cam_y = 0;
    int sx = 0, sy = 0;
    bool k_held_ = false;
    int since_start_ = 1000;
    uint32_t step_frame_ = 0;
    bool step_any_ = false;
    int left_level_ = -1, left_across_ = 0;
    uint8_t last_hs_ = 0, last_vs_ = 0;
    bool found = false;
    int snaps = 0;
    struct Candidate {
        std::shared_ptr<LevelMap> map;
        int screens;
        int pref = 0;
    };
    std::vector<Candidate> candidates;
    size_t current = 0;
    int recheck = 0;
    bool retained = false;
    int dive_across = 3;
    uint64_t boat_laid_ = 0;
    uint64_t dive_key = ~0ull;
    float score = 0;
    uint64_t pristine_owner_ = 0;
    std::shared_ptr<const std::vector<uint16_t>> pristine_;
    int rooms_on_[4][2] = {};
    int rooms_on_n_ = 0;
    struct SearchMemo {
        uint64_t serial = 0, version = 0, screen = 0;
        float best = 0;
        int bx = 0, by = 0;
        bool moved = false;
    };
    SearchMemo search_memo_[8];
    int search_memo_next_ = 0;
    struct BlockChange {
        uint16_t dest = 0, src = 0;
        int age = 0;
    };
    BlockChange block_changes_[4];
    int block_changes_n_ = 0;

    void reset() { *this = WideTracker{}; }
    void update(const sms::Machine& m, const sms::FrameRecord& rec);

    static constexpr uint32_t kPastFrames = 24 * 60;
    struct MapCopy {
        std::shared_ptr<LevelMap> map;
        uint64_t version = 0;
        std::shared_ptr<const std::vector<uint16_t>> e;
        std::shared_ptr<const std::vector<uint16_t>> built;
    };
    struct Past {
        uint32_t frame = 0;
        std::shared_ptr<const WideTracker> t;
        std::vector<MapCopy> maps;
    };
    std::shared_ptr<std::deque<Past>> past_;
    int recalls = 0;

private:
    void follow(const sms::Machine& m, const sms::FrameRecord& rec);
    void remember(uint32_t frame);
    bool recall(uint32_t frame);

public:
    int entry(int col, int row) const {
        if (!locked || !map || col < 0 || row < 0 || col >= map->cols || row >= map->rows) return -1;
        const uint16_t e = map->at(col, row);
        return e == kNoTile ? -1 : e;
    }
};

}
