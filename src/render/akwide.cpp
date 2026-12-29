#include <map>
#include "akwide.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include "ak_syms.h"
#include <cstddef>

namespace render {
static bool wide_debug() {
    static const bool on = getenv("AK_WIDE_DEBUG") != nullptr;
    return on;
}

namespace {

struct Rom {
    const std::vector<uint8_t>& d;
    uint8_t at(int bank, uint16_t a) const {
        const size_t o = a < 0x8000 ? a : size_t(bank) * 0x4000 + (a & 0x3fff);
        return o < d.size() ? d[o] : 0xff;
    }
    uint16_t word(int bank, uint16_t a) const { return at(bank, a) | (at(bank, uint16_t(a + 1)) << 8); }
};

uint8_t ram8(const sms::Machine& m, uint16_t a) { return m.ram[a & 0x1fff]; }
uint16_t ram16(const sms::Machine& m, uint16_t a) { return ram8(m, a) | (ram8(m, uint16_t(a + 1)) << 8); }

void laid_from_tables(LevelMap& o, const std::vector<uint16_t>& before) {
    if (!o.built || o.built->size() != o.e.size() || before.size() != o.e.size()) return;
    std::vector<uint16_t> b = *o.built;
    for (size_t i = 0; i < b.size(); i++)
        if (o.e[i] != before[i]) b[i] = o.e[i];
    o.built = std::make_shared<const std::vector<uint16_t>>(std::move(b));
}

static inline int fdiv_(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

int unpack(const Rom& rom, int bank, uint16_t src, uint8_t* out, int cap) {
    int n = 0;
    for (int guard = 0; guard < 512; guard++) {
        const uint8_t a = rom.at(bank, src);
        if (!a) break;
        if (a & 0x80) {
            for (int i = 0; i < (a & 0x7f); i++) {
                const uint8_t v = rom.at(bank, uint16_t(src + 1 + i));
                if (n < cap) out[n] = v;
                n++;
            }
            src = uint16_t(src + 1 + (a & 0x7f));
        } else {
            const uint8_t v = rom.at(bank, uint16_t(src + 1));
            for (int i = 0; i < a; i++) {
                if (n < cap) out[n] = v;
                n++;
            }
            src = uint16_t(src + 2);
        }
    }
    return n;
}

constexpr int kMetatileBank = 5;

}

void WideTracker::update(const sms::Machine& m, const sms::FrameRecord& rec) {
    static const bool old_way = getenv("AK_REWIND_WINGS_OLD") != nullptr;
    if (old_way) return follow(m, rec);
    if (step_any_ && int32_t(rec.frame - step_frame_) < 0 && !recall(rec.frame)) {
        auto keep = past_;
        reset();
        past_ = keep;
    }
    follow(m, rec);
    remember(rec.frame);
}

void WideTracker::remember(uint32_t frame) {
    if (!past_) past_ = std::make_shared<std::deque<Past>>();
    std::deque<Past>& q = *past_;
    while (!q.empty() && int32_t(q.back().frame - frame) >= 0) q.pop_back();
    Past p;
    p.frame = frame;
    {
        auto t = std::make_shared<WideTracker>(*this);
        t->past_.reset();
        p.t = std::move(t);
    }
    auto keep = [&](const std::shared_ptr<LevelMap>& lm) {
        if (!lm) return;
        for (const MapCopy& c : p.maps)
            if (c.map == lm) return;
        MapCopy c{lm, lm->version, nullptr, lm->built};
        if (!q.empty())
            for (const MapCopy& o : q.back().maps)
                if (o.map == lm && o.version == lm->version) c.e = o.e;
        if (!c.e) c.e = std::make_shared<const std::vector<uint16_t>>(lm->e);
        p.maps.push_back(std::move(c));
    };
    keep(map);
    for (const Candidate& c : candidates) keep(c.map);
    q.push_back(std::move(p));
    while (q.size() > 1 && frame - q.front().frame > kPastFrames) q.pop_front();
}

bool WideTracker::recall(uint32_t frame) {
    if (!past_) return false;
    std::deque<Past>& q = *past_;
    while (!q.empty() && int32_t(q.back().frame - frame) >= 0) q.pop_back();
    if (q.empty()) return false;
    const Past p = q.back();
    auto keep = past_;
    const int n = recalls + 1;
    *this = *p.t;
    past_ = keep, recalls = n;
    for (const MapCopy& c : p.maps)
        if (c.map->version != c.version || c.map->e != *c.e) {
            c.map->e = *c.e;
            c.map->built = c.built;
            c.map->version++;
        }
    return true;
}

void WideTracker::follow(const sms::Machine& m, const sms::FrameRecord& rec) {
    const Rom rom{m.rom};
    int step = 1;
    int gap = 1;
    {
        const uint32_t d = rec.frame - step_frame_;
        step = !step_any_ ? 1 : d == 0 ? 0 : d <= 8 ? int(d) : 1;
        gap = step_any_ && d >= 1 && d <= 15 ? int(d) : 1;
        step_frame_ = rec.frame, step_any_ = true;
    }
    for (int k = 0; k < block_changes_n_;)
        if ((block_changes_[k].age += step) > 8)
            std::move(block_changes_ + k + 1, block_changes_ + block_changes_n_, block_changes_ + k), block_changes_n_--;
        else k++;
    if (ram8(m, sym::v_nametableChangeRequest) == 0x80) {
        const uint16_t dest = ram16(m, sym::v_nametableChangeDestination), src = ram16(m, sym::nametableChangeSourceMetatile);
        bool have = false;
        for (int k = 0; k < block_changes_n_; k++) have |= block_changes_[k].dest == dest && block_changes_[k].src == src;
        if (!have && dest >= 0xc800 && dest < 0xc800 + 28 * 64) {
            if (block_changes_n_ == 4) std::move(block_changes_ + 1, block_changes_ + 4, block_changes_), block_changes_n_--;
            block_changes_[block_changes_n_++] = BlockChange{dest, src, 0};
        }
    }
    const int bank = ram8(m, sym::v_levelBankNumber) % std::max(1, int(m.rom.size() / 0x4000));
    const uint16_t first = ram16(m, sym::v_levelLayoutPointer), second = ram16(m, sym::v_SecondLevelLayoutPointer);
    int across_now = ram8(m, sym::v_levelWidth);
    if (across_now == 0xff) {
        if (left_level_ != ram8(m, sym::v_level)) left_level_ = ram8(m, sym::v_level), left_across_ = 0;
        const int h = ram8(m, sym::v_horizontalScreenNumber);
        if (h != 0xff) left_across_ = std::max(left_across_, h + 1);
        across_now = left_across_;
    }
    const int down = std::max(1, int(ram8(m, sym::v_levelHeight)));
    int rows_first = down;
    {
        const int vs = ram8(m, sym::v_verticalScreenNumber);
        const int want = vs + ((ram8(m, sym::v_scrollFlags) & 0x81) ? 2 : 1);
        if (want > down && second > first && (second - first) / 2 >= want) rows_first = want;
    }
    int below_off = 0;
    if (rows_first > down) {
        const uint16_t row1 = rom.word(bank, uint16_t(rom.word(bank, uint16_t(first + down * 2))));
        const uint16_t col0 = rom.word(bank, second);
        for (int j = 1; j < 8 && !below_off; j++)
            if (rom.word(bank, uint16_t(col0 + j * 2)) == row1) below_off = j;
        if (!below_off || ram8(m, sym::v_level) != 3) rows_first = down, below_off = 0;
    }
    const int place_off = (ram8(m, sym::v_scrollFlags) & 0x81) && ram8(m, sym::v_verticalScreenNumber) < down ? below_off : 0;
    const int& across = across_now;
    const uint16_t metatiles = ram16(m, sym::v_metatileNametablePointer);
    const uint64_t k = uint64_t(bank) | uint64_t(first) << 8 | uint64_t(second) << 24 | uint64_t(across) << 40 |
                       uint64_t(down) << 46 | uint64_t(ram8(m, sym::v_level)) << 52 | (uint64_t(metatiles & 0xff) << 56 ^
                       uint64_t(rows_first) << 60 ^ uint64_t(place_off) << 62);

    locked = false;
    if (across < 1 || down < 1 || across * down > 64 || first < 0x8000 || first >= 0xc000) {
        key = ~0ull;
        map.reset();
        return;
    }
    const int level_now = ram8(m, sym::v_level);
    const bool castle = (level_now == 11 || level_now == 16) && ram8(m, sym::v_levelHeight) > 0;
    rooms = castle;
    auto build = [&](int mode, int& screens, int across) {
        const bool by_columns = mode == 1;
        const uint16_t layout = mode == 0 ? first : second;
        auto lm = std::make_shared<LevelMap>();
        if (castle) {
            int tall = down;
            if (second > first && (second - first) / 2 < tall) tall = (second - first) / 2;
            int wide = across;
            const uint16_t l0 = rom.word(bank, first), l1 = rom.word(bank, uint16_t(first + 2));
            if (tall > 1 && l1 > l0 && (l1 - l0) / 2 < wide) wide = (l1 - l0) / 2;
            lm->cols = wide * 32;
            lm->rows = tall * 24;
            lm->e.assign(size_t(lm->cols) * lm->rows, kNoTile);
            screens = 0;
            for (int v = 0; v < tall; v++)
                for (int s = 0; s < wide; s++) {
                    const uint16_t list = rom.word(bank, uint16_t(first + v * 2));
                    const uint16_t scr = rom.word(bank, uint16_t(list + s * 2));
                    if (s + 1 < wide && rom.word(bank, uint16_t(list + s * 2 + 2)) == scr) continue;
                    uint8_t mt[192];
                    memset(mt, 0, sizeof mt);
                    if (unpack(rom, bank, scr, mt, 192) != 192) continue;
                    screens++;
                    for (int i = 0; i < 192; i++) {
                        const uint16_t p = rom.word(kMetatileBank, uint16_t(metatiles + mt[i] * 2));
                        const int col = s * 32 + (i % 16) * 2, r = v * 24 + (i / 16) * 2;
                        for (int q = 0; q < 4; q++)
                            lm->e[size_t(r + q / 2) * lm->cols + col + (q & 1)] = rom.word(kMetatileBank, uint16_t(p + q * 2));
                    }
                }
            return lm;
        }
        const bool below = mode == 0 && rows_first > down;
        const int wide = across + 1 + (below ? place_off : 0);
        const int tall = by_columns ? down + 1 : mode == 0 ? rows_first : down;
        lm->cols = wide * 32;
        lm->rows = tall * 24;
        lm->e.assign(size_t(lm->cols) * lm->rows, kNoTile);
        screens = 0;
        int extra = 0;
        int last_v = -1;
        uint16_t last_scr = 0;
        std::vector<uint16_t> used;
        for (int v = 0; v < tall; v++)
            for (int s = 0; s < wide; s++) {
                const bool under = below && v >= down;
                if (under && s < place_off) continue;
                const uint16_t list = rom.word(bank, uint16_t(layout + (by_columns ? s : v) * 2));
                const uint16_t scr = rom.word(bank, uint16_t(list + (by_columns ? v : under ? s - place_off : s) * 2));
                if (under && std::find(used.begin(), used.end(), scr) != used.end()) break;
                uint8_t mt[192];
                memset(mt, 0, sizeof mt);
                const int got = unpack(rom, bank, scr, mt, 192);
                if (got != 192) continue;
                if (below && !under && s <= across) used.push_back(scr);
                if (by_columns && s == 0) last_v = v, last_scr = scr;
                if (s >= across) extra++;
                else screens++;
                for (int i = 0; i < 192; i++) {
                    const uint16_t p = rom.word(kMetatileBank, uint16_t(metatiles + mt[i] * 2));
                    const int col = s * 32 + (i % 16) * 2, r = v * 24 + (i / 16) * 2;
                    for (int q = 0; q < 4; q++)
                        lm->e[size_t(r + q / 2) * lm->cols + col + (q & 1)] = rom.word(kMetatileBank, uint16_t(p + q * 2));
                }
            }
        if (by_columns && last_v > 0 && down > 1) {
            const uint16_t row0 = rom.word(bank, first);
            if (rom.word(bank, row0) == last_scr)
                for (int s = 1; s < wide; s++) {
                    const uint16_t scr = rom.word(bank, uint16_t(row0 + s * 2));
                    uint8_t mt[192];
                    memset(mt, 0, sizeof mt);
                    if (unpack(rom, bank, scr, mt, 192) != 192) continue;
                    if (s >= across) extra++;
                    else screens++;
                    for (int i = 0; i < 192; i++) {
                        const uint16_t p = rom.word(kMetatileBank, uint16_t(metatiles + mt[i] * 2));
                        const int col = s * 32 + (i % 16) * 2, r = last_v * 24 + (i / 16) * 2;
                        for (int q = 0; q < 4; q++)
                            lm->e[size_t(r + q / 2) * lm->cols + col + (q & 1)] = rom.word(kMetatileBank, uint16_t(p + q * 2));
                    }
                }
        }
        screens += extra;
        if (wide > across && !extra) {
            auto trimmed = std::make_shared<LevelMap>();
            trimmed->cols = across * 32;
            trimmed->rows = lm->rows;
            trimmed->e.resize(size_t(trimmed->cols) * trimmed->rows);
            for (int r = 0; r < lm->rows; r++)
                memcpy(&trimmed->e[size_t(r) * trimmed->cols], &lm->e[size_t(r) * lm->cols], size_t(trimmed->cols) * 2);
            return trimmed;
        }
        return lm;
    };
    const int st_k = ram8(m, sym::v_gameState) & 0x0f;
    if (k != key && (st_k == 7 || st_k == 9) && found && map) k_held_ = true;
    else if (k != key) {
        k_held_ = false;
        key = k;
        const std::shared_ptr<LevelMap> old_map = map;
        const uint64_t version = map ? map->version : 0;
        candidates.clear();
        for (int mode = 0; mode < (castle ? 1 : second != first ? 3 : 2); mode++) {
            int n = 0;
            auto lm = build(mode, n, across_now);
            lm->version = version + 1;
            lm->built = std::make_shared<const std::vector<uint16_t>>(lm->e);
            const int pref = mode == 1 && first == second && ram8(m, sym::v_levelHeight) > 0 ? 1 : 0;
            if (n) candidates.push_back({lm, n, pref});
        }
        if (wide_debug())
            for (const Candidate& c : candidates)
                fprintf(stderr, "wide: level %d bank %d first %04x second %04x across %d down %d: %d screens (%dx%d)\n",
                        ram8(m, sym::v_level), bank, first, second, across, down, c.screens, c.map->cols, c.map->rows);
        std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
            return a.screens != b.screens ? a.screens > b.screens : a.pref > b.pref;
        });
        if (old_map && found && old_map->serial == boat_laid_) {
            int most = 0;
            for (const Candidate& c : candidates) most = std::max(most, c.screens);
            candidates.insert(candidates.begin(), {old_map, most + 1});
            map = old_map;
            current = 0;
            retained = false;
        } else if (old_map && found) {
            candidates.insert(candidates.begin(), {old_map, 0});
            map = old_map;
            current = 0;
            retained = true;
        } else {
            map = candidates.empty() ? nullptr : candidates[0].map;
            current = 0;
            found = false;
            retained = false;
        }
        recheck = 0;
    }
    if (!map) return;
    bool stage_end = false;
    {
        const int st = ram8(m, sym::v_gameState) & 0x0f;
        stage_end = st == 4;
        since_start_ = st == 3 ? 0 : std::min(since_start_ + step, 1000);
        if (st == 3 || (st == 4 && !found)) {
            locked = false;
            return;
        }
        const bool crown_room = ram8(m, sym::v_gameState) == 0x08 && (m.ram[0xD800 & 0x1fff] & 1);
        if ((st == 7 || st == 9 || crown_room) && found) {
            const sms::LineState& lt = rec.line[sms::kHeight / 2];
            const uint8_t h2 = lt.reg[8], v2 = lt.vscroll;
            const int dx = -int(int8_t(uint8_t(h2 - last_hs_)));
            int dy = int(v2) - int(last_vs_);
            if (dy > 112) dy -= 224;
            if (dy < -112) dy += 224;
            if (std::abs(dx) < 16 && std::abs(dy) < 16 && (dx || dy)) {
                cam_x += dx;
                cam_y += dy;
                sx = (cam_x - ((-h2) & 7)) / 8;
                sy = (cam_y - (v2 & 7)) / 8;
            }
            last_hs_ = h2;
            last_vs_ = v2;
            locked = true;
            return;
        }
    }

    const sms::LineState& ls = rec.line[sms::kHeight / 2];
    if (!(ls.reg[1] & 0x40)) {
        locked = found;
        return;
    }
    const uint8_t hs = ls.reg[8], vs = ls.vscroll;
    const uint16_t nt = (ls.reg[2] & 0x0e) << 10;
    const int n0 = ((-hs) & 255) >> 3, m0 = vs >> 3;
    uint16_t nte[23][31];
    for (int i = 1; i <= 22; i++)
        for (int j = 1; j <= 30; j++) {
            const int c = (n0 + j) & 31, r = (m0 + i) % 28;
            nte[i][j] = uint16_t(rec.vram[nt + r * 64 + c * 2] | (rec.vram[nt + r * 64 + c * 2 + 1] << 8));
        }
    auto nt_entry = [&](int j, int i) { return nte[i][j]; };
    uint16_t common = 0;
    int featured = 0;
    {
        uint32_t key[2048] = {};
        uint16_t cnt[2048];
        int most = 0;
        for (int i = 1; i <= 22; i++)
            for (int j = 1; j <= 30; j++) {
                const uint16_t e = nt_entry(j, i);
                size_t h = (uint32_t(e) * 2654435761u) >> 21;
                while (key[h] && key[h] != uint32_t(e) + 1) h = (h + 1) & 2047;
                if (!key[h]) key[h] = uint32_t(e) + 1, cnt[h] = 0;
                const int k = ++cnt[h];
                if (k > most) most = k, common = e;
            }
        featured = 22 * 30 - most;
    }
    const bool blank = featured < 12;
    uint8_t feat[23][31];
    int totals[4] = {}, ftotals[4] = {};
    for (int i = 1; i <= 22; i++)
        for (int j = 1; j <= 30; j++) feat[i][j] = nte[i][j] != common;
    for (int step = 1; step <= 3; step += 2)
        for (int i = 1; i <= 22; i += step)
            for (int j = 1; j <= 30; j += step) totals[step]++, ftotals[step] += feat[i][j];
    auto score_at = [&](const LevelMap& lm, int x, int y, int step, float beat = -1.0f, bool or_equal = true) {
        int hit = 0, fhit = 0;
        const int total = totals[step], ftotal = ftotals[step];
        const int per_row = step == 1 ? 30 : 10;
        const int j0 = std::max(1, -x), j1 = std::min(30, lm.cols - 1 - x);
        int lim = -1;
        if (beat >= 0.0f) {
            static thread_local float lim_beat = -2.0f;
            static thread_local int lim_total = 0, lim_v = 0, lim_eq = -1;
            if (beat != lim_beat || total != lim_total || int(or_equal) != lim_eq) {
                int h = -1;
                while (h + 1 <= total && (or_equal ? float(h + 1) / float(total) <= beat : float(h + 1) / float(total) < beat)) h++;
                lim_beat = beat, lim_total = total, lim_eq = int(or_equal), lim_v = h;
            }
            lim = lim_v;
        }
        for (int i = 1; i <= 22; i += step) {
            if (lim >= 0 && hit + per_row * ((22 - i) / step + 1) <= lim) return -1.0f;
            const int r = y + i;
            if (r < 0 || r >= lm.rows) continue;
            const uint16_t* mrow = lm.e.data() + (std::ptrdiff_t(r) * lm.cols + x);
            const uint16_t* srow = nte[i];
            const uint8_t* frow = feat[i];
            for (int j = 1; j <= 30; j += step) {
                if (j < j0 || j > j1) continue;
                if (srow[j] == mrow[j]) hit++, fhit += frow[j];
            }
        }
        const float all = float(hit) / float(total);
        if (ftotal >= 12) return std::min(all, 0.15f + float(fhit) / float(ftotal));
        return all;
    };
    auto search_full = [&](const LevelMap& lm, int& bx, int& by, bool& moved) {
        float best = 0;
        for (int y = -1; y <= lm.rows - 23; y++)
            for (int x = -1; x <= lm.cols - 31; x++) {
                const float sc = score_at(lm, x, y, 3, best, true);
                if (sc > best) {
                    best = sc;
                    bx = x;
                    by = y;
                }
            }
        moved = best > 0;
        return best > 0 ? score_at(lm, bx, by, 1) : 0.0f;
    };
    uint64_t screen_hash = 1469598103934665603ull;
    for (int i = 1; i <= 22; i++)
        for (int j = 1; j <= 30; j++) screen_hash = (screen_hash ^ nte[i][j]) * 1099511628211ull;
    auto search = [&](const LevelMap& lm, int& bx, int& by) {
        for (const SearchMemo& sm : search_memo_)
            if (sm.serial == lm.serial && sm.version == lm.version && sm.screen == screen_hash) {
                if (sm.moved) bx = sm.bx, by = sm.by;
                return sm.best;
            }
        bool moved = false;
        const float r = search_full(lm, bx, by, moved);
        search_memo_[search_memo_next_] = {lm.serial, lm.version, screen_hash, r, bx, by, moved};
        search_memo_next_ = (search_memo_next_ + 1) % 8;
        return r;
    };
    auto unique = [&](const LevelMap& lm, int bx, int by) {
        for (int y = -1; y <= lm.rows - 23; y++)
            for (int x = -1; x <= lm.cols - 31; x++)
                if ((std::abs(x - bx) > 2 || std::abs(y - by) > 2) && score_at(lm, x, y, 3, 0.85f, false) >= 0.85f) return false;
        return true;
    };
    if (since_start_ < 60 && blank) {
        found = false;
        return;
    }
    if (stage_end && blank) {
        found = false;
        return;
    }
    int bx = -1, by = -1;
    float best = 0;
    int ex = sx, ey = sy;
    bool predicted = false;
    static const int no_predict = getenv("AK_NO_PREDICT") ? atoi(getenv("AK_NO_PREDICT")) : 0;
    const bool was_found = found;
    const int was_x = cam_x, was_y = cam_y;
    const LevelMap* was_map = map.get();
    int pcx = 0, pcy = 0;
    static const bool gap_old = getenv("AK_GAP_PREDICT_OLD") != nullptr;
    const int lim = gap_old || gap <= 1 ? 16 : std::min(112, 15 * gap + 1);
    bool far_jump = false;
    if (found) {
        const int dx = -int(int8_t(uint8_t(hs - last_hs_)));
        int dy = int(vs) - int(last_vs_);
        if (dy > 112) dy -= 224;
        if (dy < -112) dy += 224;
        if (std::abs(dx) < lim && std::abs(dy) < lim) {
            far_jump = std::abs(dx) >= 16 || std::abs(dy) >= 16;
            const int ecx = cam_x + dx - ((-hs) & 7), ecy = cam_y + dy - (vs & 7);
            if (no_predict < 2) {
                ex = ecx >= 0 ? ecx / 8 : -((7 - ecx) / 8);
                ey = ecy >= 0 ? ecy / 8 : -((7 - ecy) / 8);
            }
            predicted = true;
            pcx = cam_x + dx, pcy = cam_y + dy;
        }
    }
    static const bool dive_old = getenv("AK_DIVE_TRACK_OLD") != nullptr;
    const bool diving = !dive_old && !castle && (ram8(m, sym::v_scrollFlags) & 0xc0) == 0xc0 && !blank && !stage_end;
    static const bool crash_old = getenv("AK_CRASH_AFRESH_OLD") != nullptr;
    static const bool crash_wide = getenv("AK_CRASH_FRAME_WIDE") != nullptr;
    const uint8_t scroll_flags = ram8(m, sym::v_scrollFlags);
    const bool crash_flags = crash_wide ? (scroll_flags & 0xc0) == 0x40
                                        : (scroll_flags & 0xc1) == 0x41 && ram8(m, sym::v_horizontalScreenNumber) == 0;
    const bool crash_frame = !dive_old && !crash_old && !castle && crash_flags && !blank && !stage_end;
    bool dive_held = false;
    if (diving && found && predicted) {
        bx = ex, by = ey;
        best = std::max(score_at(*map, ex, ey, 1), 0.85f);
        dive_held = true;
    } else if ((diving || crash_frame) && !found) {
        auto surface_score = [&](const LevelMap& lm, int x, int y) {
            int hit = 0, n = 0;
            for (int i = 1; i <= 22; i++) {
                const int r = y + i;
                if (r < 0 || r >= std::min(24, lm.rows)) continue;
                for (int j = 1; j <= 30; j++) {
                    n++;
                    const int c = x + j;
                    if (c >= 0 && c < lm.cols && lm.at(c, r) == nte[i][j]) hit++;
                }
            }
            return n >= 8 * 30 ? float(hit) / float(n) : 0.0f;
        };
        float sb = 0;
        int sc_c = -2, sbx = 0, sby = 0;
        for (int c = -1; c < int(candidates.size()); c++) {
            const LevelMap& lm = c < 0 ? *map : *candidates[size_t(c)].map;
            for (int y = m0 - 1; y <= m0 + 1; y++)
                for (int x = n0 - 32; x <= lm.cols - 31; x += 32) {
                    if (x < -1) continue;
                    const float v = surface_score(lm, x, y);
                    if (v > sb + 1e-4f) sb = v, sc_c = c, sbx = x, sby = y;
                }
        }
        if (sb >= 0.85f) {
            if (sc_c >= 0 && candidates[size_t(sc_c)].map != map) map = candidates[size_t(sc_c)].map, current = size_t(sc_c);
            bx = sbx, by = sby;
            best = 0.85f;
            dive_held = true;
            retained = false;
        }
    }
    static const bool pot_old = getenv("AK_POT_AFRESH_OLD") != nullptr;
    if (!pot_old && !found && !dive_held && !castle && below_off && place_off && !blank && !stage_end) {
        const int from = below_off * 32, d = ((-hs) & 7) ? 1 : 0;
        float pb = 0, p2 = 0;
        int pc = -2, pbx = 0, pby = 0;
        for (int c = -1; c < int(candidates.size()); c++) {
            const LevelMap& lm = c < 0 ? *map : *candidates[size_t(c)].map;
            if (lm.rows < 48) continue;
            for (int gx = n0 - 32; gx <= lm.cols - 31; gx += 32)
                for (int y = m0 - 1; y <= m0 + 1; y++) {
                    if (gx < -1) continue;
                    int hit = 0, n = 0, lake = 0;
                    for (int i = 1; i <= 22; i++) {
                        const int r = y + i;
                        if (r < 0 || r >= 48) continue;
                        lake += r < 24;
                        for (int j = 1; j <= 30; j++) {
                            n++;
                            const int cc = r < 24 ? gx + j : from + j - d;
                            if (cc >= 0 && cc < lm.cols && lm.at(cc, r) == nte[i][j]) hit++;
                        }
                    }
                    const float v = lake >= 1 && n >= 20 * 30 ? float(hit) / float(n) : 0.0f;
                    if (v > pb + 1e-4f) {
                        if (gx != pbx) p2 = std::max(p2, pb);
                        pb = v, pc = c, pbx = gx, pby = y;
                    } else if (gx != pbx) p2 = std::max(p2, v);
                }
        }
        if (pb - p2 < 0.01f) pb = 0;
        if (pb >= 0.85f) {
            if (pc >= 0 && candidates[size_t(pc)].map != map) map = candidates[size_t(pc)].map, current = size_t(pc);
            bx = pbx, by = pby;
            best = 0.85f;
            dive_held = true;
            retained = false;
            if (wide_debug()) fprintf(stderr, "wide: frame %u: found afresh in the pot's scroll at %d,%d (%.3f)\n", rec.frame, bx, by, pb);
        }
    }
    if (found && !dive_held) {
        const int ox = far_jump ? ex : sx, oy = far_jump ? ey : sy;
        for (int y = oy - 2; y <= oy + 2; y++)
            for (int x = ox - 2; x <= ox + 2; x++) {
                const float sc = score_at(*map, x, y, 1);
                const bool nearer = bx >= 0 && std::abs(x - ex) + std::abs(y - ey) < std::abs(bx - ex) + std::abs(by - ey);
                if (sc > best + 1e-4f || (sc >= best - 1e-4f && sc > 0 && nearer)) {
                    best = sc;
                    bx = x;
                    by = y;
                }
            }
        if (predicted && !no_predict && (bx != ex || by != ey)) {
            const float sp = score_at(*map, ex, ey, 1);
            if (sp >= 0.85f && sp >= best - 0.05f) best = sp, bx = ex, by = ey;
        }
    }
    const bool leftward = (left_across_ > 0 && left_level_ == level_now && ram8(m, sym::v_levelWidth) == 0xff) ||
                          (ram8(m, sym::v_levelScrollFlags) & 0x04) != 0;
    if ((castle || leftward) && best < 0.85f && !blank && !stage_end) {
        const int h = ram8(m, sym::v_horizontalScreenNumber), v = leftward ? 0 : ram8(m, sym::v_verticalScreenNumber);
        const int ex = h * 32 + (((-hs) & 255) >> 3), ey = v * 24;
        for (int y = v * 24 - 24; y <= v * 24 + 24; y++)
            for (int x = h * 32 - 32; x <= h * 32 + 32; x++) {
                const float sc = score_at(*map, x, y, 1);
                const bool nearer = bx >= 0 && std::abs(x - ex) + std::abs(y - ey) < std::abs(bx - ex) + std::abs(by - ey);
                if (sc > best + 1e-4f || (sc >= best - 1e-4f && sc > 0 && nearer)) best = sc, bx = x, by = y;
            }
    }
    static const bool afresh_old = getenv("AK_AFRESH_OLD") != nullptr;
    const bool afresh = !was_found && !afresh_old && !castle && !leftward && !dive_held && !blank && !stage_end;
    static const bool game_col_old = getenv("AK_GAME_COL_OLD") != nullptr;
    const int game_col = ram8(m, sym::v_horizontalScreenNumber) * 32 + (((-hs) & 255) >> 3) -
                         (!game_col_old && (((-hs) & 255) >> 3) >= 24 && (ram8(m, sym::v_levelData_C0B7_) >> 1) < 8 ? 32 : 0);
    auto at_game_col = [&](const LevelMap& lm, int& x0, int& y0) {
        float b = 0;
        for (int y = -1; y <= lm.rows - 23; y++)
            for (int x = game_col - 2; x <= game_col + 2; x++) {
                const float v = score_at(lm, x, y, 1);
                if (v > b + 1e-4f || (v >= b - 1e-4f && v > 0 && std::abs(x - game_col) < std::abs(x0 - game_col))) b = v, x0 = x, y0 = y;
            }
        return b;
    };
    auto near_game_col = [&](const LevelMap& lm, int& x0, int y0, float sc) {
        if (!afresh || sc < 0.85f || y0 < -1 || y0 + 23 > lm.rows || std::abs(x0 - game_col) <= 2) return;
        for (int d = 0; d <= 32; d++)
            for (int x : {game_col - d, game_col + d}) {
                if (x < -1 || x > lm.cols - 31 || std::abs(x - x0) <= 2) continue;
                if (score_at(lm, x, y0, 1) >= sc - 1e-4f) {
                    if (wide_debug()) fprintf(stderr, "wide: frame %u: afresh at %d, not %d (the game's column %d)\n", rec.frame, x, x0, game_col);
                    x0 = x;
                    return;
                }
            }
    };
    auto search_afresh = [&](const LevelMap& lm, int& x0, int& y0) {
        int gx = game_col, gy = 0;
        const float g = at_game_col(lm, gx, gy);
        const float s = search(lm, x0, y0);
        if (g >= 0.85f && g >= s - 1e-4f) {
            if (getenv("AK_WIDE_DEBUG") && gx != x0) fprintf(stderr, "wide: frame %u: afresh at the game's column %d,%d (%.3f), not %d,%d (%.3f)\n", rec.frame, gx, gy, g, x0, y0, s);
            x0 = gx, y0 = gy;
            return g;
        }
        return s;
    };
    if (afresh && best < 0.85f) best = search_afresh(*map, bx, by);
    else if (best < 0.85f && !blank && !stage_end) best = search(*map, bx, by);
    near_game_col(*map, bx, by, best);
    const bool off_map = best >= 0.85f && (by < 0 || by + 24 > map->rows);
    if (!dive_held && !blank && !stage_end && (best < 0.85f || off_map || retained || ++recheck >= 120)) {
        recheck = 0;
        for (size_t c = 0; c < candidates.size(); c++) {
            if (candidates[c].map == map) continue;
            if (best >= 0.85f && !off_map && candidates[c].screens <= candidates[current].screens) continue;
            if (off_map && candidates[c].map->rows <= map->rows) continue;
            int cx = -1, cy = -1;
            float sc = 0;
            if (off_map)
                for (int y = sy - 3; y <= sy + 3; y++)
                    for (int x = sx - 2; x <= sx + 2; x++) {
                        const float s2 = score_at(*candidates[c].map, x, y, 1);
                        const bool nearer = cx >= 0 && std::abs(x - sx) + std::abs(y - sy) < std::abs(cx - sx) + std::abs(cy - sy);
                        if (s2 > sc + 0.01f || (s2 > sc - 0.01f && s2 > 0 && nearer) || (cx < 0 && s2 > sc))
                            sc = s2, cx = x, cy = y;
                    }
            if (afresh && !off_map && sc < 0.85f) sc = search_afresh(*candidates[c].map, cx, cy);
            else if (sc < 0.85f) sc = search(*candidates[c].map, cx, cy);
            if (!off_map) near_game_col(*candidates[c].map, cx, cy, sc);
            if (retained && best >= 0.85f && !off_map && (sc < 0.95f || !unique(*candidates[c].map, cx, cy))) continue;
            if (sc >= 0.85f && (!off_map || (cy >= 0 && cy + 24 <= candidates[c].map->rows))) {
                if (retained && best >= 0.85f && !off_map) {
                    const LevelMap& o = *map;
                    const LevelMap& nw = *candidates[c].map;
                    const int ox = bx - cx, oy = by - cy;
                    const int x0 = std::min(0, ox), y0 = std::min(0, oy);
                    auto mg = std::make_shared<LevelMap>();
                    mg->cols = ox + nw.cols - x0;
                    mg->rows = std::max(o.rows, oy + nw.rows) - y0;
                    mg->e.assign(size_t(mg->cols) * mg->rows, kNoTile);
                    for (int r = 0; r < o.rows; r++)
                        for (int q = 0; q < o.cols; q++) {
                            const int mc = q - x0, mr = r - y0;
                            if (mc < mg->cols) mg->e[size_t(mr) * mg->cols + mc] = o.at(q, r);
                        }
                    static const bool edits_old = getenv("AK_RETAIN_EDITS_OLD") != nullptr;
                    const bool keep = !edits_old && o.built && o.built->size() == o.e.size();
                    std::vector<uint16_t> mb;
                    if (keep) {
                        mb.assign(mg->e.size(), kNoTile);
                        for (int r = 0; r < o.rows; r++)
                            for (int q = 0; q < o.cols; q++)
                                if (q - x0 < mg->cols) mb[size_t(r - y0) * mg->cols + q - x0] = (*o.built)[size_t(r) * o.cols + q];
                    }
                    const bool nw_built = nw.built && nw.built->size() == nw.e.size();
                    for (int r = 0; r < nw.rows; r++)
                        for (int q = 0; q < nw.cols; q++)
                            if (nw.at(q, r) != kNoTile) {
                                const size_t i = size_t(r + oy - y0) * mg->cols + q + ox - x0;
                                const uint16_t nb = nw_built ? (*nw.built)[size_t(r) * nw.cols + q] : nw.at(q, r);
                                const bool changed_here = keep && mb[i] != kNoTile && mg->e[i] != mb[i] && mb[i] == nb;
                                if (!changed_here) mg->e[i] = nw.at(q, r);
                                if (keep) mb[i] = nb;
                            }
                    if (keep) mg->built = std::make_shared<const std::vector<uint16_t>>(std::move(mb));
                    mg->version = o.version + 1;
                    candidates[c].map = mg;
                    cx = bx - x0;
                    cy = by - y0;
                } else if (off_map) {
                    const LevelMap& o = *map;
                    const int ox = bx - cx, oy = by - cy;
                    auto mg = std::make_shared<LevelMap>();
                    mg->cols = candidates[c].map->cols;
                    mg->rows = candidates[c].map->rows;
                    mg->e = candidates[c].map->e;
                    for (int r = 0; r < mg->rows; r++)
                        for (int q = 0; q < mg->cols; q++) {
                            const int oq = q + ox, orow = r + oy;
                            if (oq >= 0 && orow >= 0 && oq < o.cols && orow < o.rows && o.at(oq, orow) != kNoTile)
                                mg->e[size_t(r) * mg->cols + q] = o.at(oq, orow);
                        }
                    mg->version = candidates[c].map->version + 1;
                    candidates[c].map = mg;
                }
                retained = false;
                if (wide_debug())
                    fprintf(stderr, "wide: frame %u: map %dx%d -> %dx%d (candidate %zu)\n", rec.frame, map->cols, map->rows,
                            candidates[c].map->cols, candidates[c].map->rows, c);
                map = candidates[c].map;
                current = c;
                best = sc;
                bx = cx;
                by = cy;
                break;
            }
        }
    }
    static const bool dive_row_old = getenv("AK_DIVE_ROW_OLD") != nullptr;
    const int dive_need = by + 24 + (!dive_row_old && (vs & 7) ? 1 : 0);
    if (dive_held && dive_need > map->rows) {
        const LevelMap& was = *map;
        auto wd = std::make_shared<LevelMap>();
        wd->cols = was.cols;
        wd->rows = (dive_need + 23) / 24 * 24;
        wd->e.assign(size_t(wd->cols) * wd->rows, kNoTile);
        memcpy(wd->e.data(), was.e.data(), was.e.size() * 2);
        wd->version = was.version + 1;
        for (Candidate& c : candidates)
            if (c.map == map) c.map = wd;
        map = wd;
    }
    score = best;
    if (best < 0.85f) {
        if (found && !stage_end && hs == last_hs_ && vs == last_vs_) {
            locked = true;
            return;
        }
        static const bool room_old = getenv("AK_CASTLE_ROOM_OLD") != nullptr;
        const int rx = ram8(m, sym::v_horizontalScreenNumber) * 32, ry = ram8(m, sym::v_verticalScreenNumber) * 24;
        if (room_old || !rooms || stage_end || (hs & 7) || (vs & 7) || (ram8(m, sym::v_scrollFlags) & 0x0f) ||
            rx + 32 > map->cols || ry + 24 > map->rows || (best = score_at(*map, rx, ry, 1)) < 0.5f) {
            found = false;
            return;
        }
        score = best;
        bx = rx;
        by = ry;
    }
    last_hs_ = hs;
    last_vs_ = vs;
    found = true;
    sx = bx;
    sy = by;
    locked = true;
    cam_x = sx * 8 + ((-hs) & 7);
    cam_y = sy * 8 + (vs & 7);
    static const bool dive_load_old = getenv("AK_DIVE_LOAD_OLD") != nullptr;
    if (!dive_load_old && !was_found && !castle && (level_now == 5 || level_now == 9) && ram8(m, sym::v_verticalScreenNumber) >= 1 &&
        !(ram8(m, sym::v_scrollFlags) & 0x80) && map->rows >= 48 && sy >= 24 && sx < 32 && map->cols >= 32) {
        const int add = 32 - sx;
        const LevelMap& was = *map;
        auto wd = std::make_shared<LevelMap>();
        wd->cols = was.cols + add;
        wd->rows = was.rows;
        wd->e.assign(size_t(wd->cols) * wd->rows, kNoTile);
        int ground = was.rows;
        for (int r = was.rows - 1; r >= 24; r--) {
            const uint16_t e0 = was.at(0, r), e2 = was.at(2, r);
            if (e0 == kNoTile || (e2 & 0x7ff) != (e0 & 0x7ff)) break;
            ground = r;
        }
        std::vector<uint16_t> pair(size_t(was.rows) * 2, kNoTile);
        for (int r = 0; r < was.rows; r++) {
            int most = 0;
            for (int a = 0; a + 1 < 32; a += 2) {
                int k = 0;
                for (int b = 0; b + 1 < 32; b += 2) k += was.at(b, r) == was.at(a, r) && was.at(b + 1, r) == was.at(a + 1, r);
                if (k > most) most = k, pair[size_t(r) * 2] = was.at(a, r), pair[size_t(r) * 2 + 1] = was.at(a + 1, r);
            }
        }
        for (int r = 0; r < was.rows; r++)
            for (int c = 0; c < wd->cols; c++) {
                const int q = c - add, qp = ((q % 2) + 2) % 2;
                wd->e[size_t(r) * wd->cols + c] = q >= 0 ? was.at(q, r) : r >= 24 && r >= ground ? was.at(qp, r) : pair[size_t(r) * 2 + qp];
            }
        wd->version = was.version + 1;
        for (Candidate& c : candidates)
            if (c.map == map) c.map = wd;
        map = wd;
        sx += add;
        cam_x += add * 8;
        if (wide_debug()) fprintf(stderr, "wide: frame %u: found afresh in a dive's row: %d columns of open water laid on the left\n", rec.frame, add);
    }
    if (was_found && predicted && map.get() == was_map && (cam_x != pcx || cam_y != pcy)) {
        snaps++;
        static const bool snap_dbg = getenv("AK_SNAP_DEBUG") != nullptr;
        if (snap_dbg)
            fprintf(stderr, "snap: frame %u level %d state %02x: camera %d,%d -> %d,%d, the scroll says %d,%d (score %.3f)\n", rec.frame,
                    level_now, ram8(m, sym::v_gameState), was_x, was_y, cam_x, cam_y, pcx, pcy, best);
    }
    if (!castle && (ram8(m, sym::v_scrollFlags) & 0x80) && across_now > 3 && dive_key != key &&
        map->rows >= 48) {
        dive_key = key;
        int n = 0;
        auto fut = build(1, n, std::max(3, dive_across));
        if (wide_debug())
            fprintf(stderr, "wide: frame %u: dive laid %d across: %d screens (%dx%d) into %dx%d at %d\n", rec.frame, dive_across, n,
                    fut->cols, fut->rows, map->cols, map->rows, (cam_x + 7) / 8);
        int ox = (cam_x + 7) / 8 - (below_off ? 0 : ram8(m, sym::v_horizontalScreenNumber) * 32);
        static const bool dive_left_old = getenv("AK_DIVE_LEFT_OLD") != nullptr;
        const int left_need = !dive_old && !dive_left_old ? 32 : 0;
        if (!dive_old && !below_off && ox < left_need && n && fut->rows >= 48 && dive_across <= 3) {
            const int add = left_need - ox;
            const LevelMap& was = *map;
            auto wd = std::make_shared<LevelMap>();
            wd->cols = was.cols + add;
            wd->rows = was.rows;
            wd->e.assign(size_t(wd->cols) * wd->rows, kNoTile);
            std::vector<uint16_t> head(48, kNoTile);
            for (int r = 0; r < 24 && r < was.rows && !dive_left_old; r++) {
                int most = 0;
                for (int a = 0; a + 1 < std::min(32, was.cols); a += 2) {
                    int k = 0;
                    for (int b = 0; b + 1 < std::min(32, was.cols); b += 2) k += was.at(b, r) == was.at(a, r) && was.at(b + 1, r) == was.at(a + 1, r);
                    if (k > most) most = k, head[size_t(r) * 2] = was.at(a, r), head[size_t(r) * 2 + 1] = was.at(a + 1, r);
                }
            }
            for (int r = 0; r < was.rows; r++)
                for (int c = 0; c < wd->cols; c++) {
                    const int q = c - add;
                    const int qp = ((q % 2) + 2) % 2;
                    wd->e[size_t(r) * wd->cols + c] = q >= 0 ? was.at(q, r) : r < 24 && was.cols >= 2 ? (dive_left_old ? was.at(qp, r) : head[size_t(r) * 2 + qp]) : kNoTile;
                }
            wd->version = was.version + 1;
            for (Candidate& c : candidates)
                if (c.map == map) c.map = wd;
            map = wd;
            cam_x += add * 8, sx += add;
            ox += add;
        }
        if (below_off && map->rows >= 48) {
            LevelMap& o = *map;
            const std::vector<uint16_t> old = o.e;
            const int from = below_off * 32;
            for (int r = 24; r < o.rows; r++)
                for (int c = 0; c < o.cols; c++) {
                    int fc = c - ox + from;
                    if (fc < from) fc = from + ((fc - from) % 2 + 2) % 2;
                    o.e[size_t(r) * o.cols + c] = fc < o.cols ? old[size_t(r) * o.cols + fc] : kNoTile;
                }
            laid_from_tables(o, old);
            o.version++;
        } else if (n && fut->rows >= 48) {
            static const bool boat_end_old = getenv("AK_BOAT_END_OLD") != nullptr;
            static const bool river_end_old = getenv("AK_RIVER_END_OLD") != nullptr;
            const bool river_past = dive_across <= 3 && !river_end_old && !dive_old && ox + fut->cols + 64 > map->cols;
            const int past = (dive_across > 3 && !boat_end_old && !dive_old) || river_past ? 64 : 0;
            if ((dive_across > 3 || river_past) && ox + fut->cols + past > map->cols) {
                const LevelMap& was = *map;
                auto wd = std::make_shared<LevelMap>();
                wd->cols = ox + fut->cols + past;
                wd->rows = was.rows;
                wd->e.assign(size_t(wd->cols) * wd->rows, kNoTile);
                for (int r = 0; r < was.rows; r++)
                    memcpy(&wd->e[size_t(r) * wd->cols], &was.e[size_t(r) * was.cols], size_t(was.cols) * 2);
                wd->version = was.version + 1;
                for (Candidate& c : candidates)
                    if (c.map == map) c.map = wd;
                map = wd;
            }
            if (dive_across > 3) boat_laid_ = map->serial;
            LevelMap& o = *map;
            const std::vector<uint16_t> before = o.built ? o.e : std::vector<uint16_t>{};
            const int rr = std::min(o.rows, fut->rows);
            int ground = rr;
            for (int r = rr - 1; r >= 24 && fut->cols > 2; r--) {
                const uint16_t e0 = fut->at(0, r), e2 = fut->at(2, r);
                if (e0 == kNoTile || (e2 & 0x7ff) != (e0 & 0x7ff)) break;
                ground = r;
            }
            std::vector<uint16_t> open(size_t(rr) * 2, kNoTile);
            const int w32 = std::min(32, fut->cols) & ~1;
            for (int r = 24; r < ground; r++) {
                int best = 0;
                for (int c = 0; c < w32; c += 2) {
                    int n = 0;
                    for (int d = 0; d < w32; d += 2) n += fut->at(d, r) == fut->at(c, r) && fut->at(d + 1, r) == fut->at(c + 1, r);
                    if (n > best) best = n, open[size_t(r) * 2] = fut->at(c, r), open[size_t(r) * 2 + 1] = fut->at(c + 1, r);
                }
            }
            for (int r = 24; r < rr; r++)
                for (int c = 0; c < o.cols; c++) {
                    const int fc = c - ox;
                    uint16_t e = kNoTile;
                    if (fc >= fut->cols && !dive_old && (dive_across <= 3 || past) && fut->cols >= 2)
                        e = fut->at(fut->cols - 2 + ((fc - fut->cols) & 1), r);
                    else if (fc >= 0) e = fc < fut->cols ? fut->at(fc, r) : kNoTile;
                    else e = r >= ground ? fut->at(((fc % 2) + 2) % 2, r) : open[size_t(r) * 2 + ((fc % 2) + 2) % 2];
                    o.e[size_t(r) * o.cols + c] = e;
                }
            int last = -1;
            std::vector<uint16_t> tail;
            for (int c = 0; c < o.cols; c++) {
                bool any = false;
                for (int r = 0; r < 24 && !any; r++) any = o.at(c, r) != kNoTile;
                if (any) last = c;
                else if (last >= 1 && c > last) {
                    if (past && tail.empty()) {
                        tail.assign(48, kNoTile);
                        for (int r = 0; r < 24; r++) {
                            int most = 0;
                            for (int a = last - 1; a >= std::max(0, last - 31); a -= 2) {
                                int k = 0;
                                for (int b = last - 1; b >= std::max(0, last - 31); b -= 2) k += o.at(b, r) == o.at(a, r) && o.at(b + 1, r) == o.at(a + 1, r);
                                if (k > most) most = k, tail[size_t(r) * 2] = o.at(a, r), tail[size_t(r) * 2 + 1] = o.at(a + 1, r);
                            }
                        }
                    }
                    const int src = last - 1 + ((c - last - 1) & 1);
                    for (int r = 0; r < 24; r++) o.e[size_t(r) * o.cols + c] = past ? tail[size_t(r) * 2 + ((c - last - 1) & 1)] : o.at(src, r);
                }
            }
            laid_from_tables(o, before);
            o.version++;
        }
    }
    const LevelMap& lm = *map;
    if ((ram8(m, sym::v_gameState) & 0x0f) != 10 && ram8(m, sym::v_gameState) != 0x82) return;
    bool changed = false;
    if (castle) {
        auto deletes = [&](int rx, int ry) {
            const int c0 = rx * 32, r0 = ry * 24;
            if (rx < 0 || ry < 0 || rx >= 8 || ry >= 6 || c0 + 32 > lm.cols || r0 + 24 > lm.rows) return;
            const uint16_t t = uint16_t(sym::v_metatileDeletesTable + ry * 0x100 + rx * 0x20);
            const uint16_t blank = rom.word(kMetatileBank, metatiles);
            for (int q = 0; q < std::min(int(ram8(m, t)), 15); q++) {
                const int mt = ram8(m, uint16_t(t + 2 + q * 2));
                if (!ram8(m, uint16_t(t + 1 + q * 2)) || mt >= 192) continue;
                for (int s = 0; s < 4; s++) {
                    const size_t i = size_t(r0 + mt / 16 * 2 + s / 2) * lm.cols + size_t(c0 + mt % 16 * 2 + (s & 1));
                    const uint16_t e = rom.word(kMetatileBank, uint16_t(blank + s * 2));
                    if (map->e[i] != e) map->e[i] = e, changed = true;
                }
            }
        };
        if (pristine_owner_ != map->serial) {
            pristine_owner_ = map->serial, pristine_ = std::make_shared<const std::vector<uint16_t>>(map->e), rooms_on_n_ = 0;
            for (int ry = 0; ry < 6; ry++)
                for (int rx = 0; rx < 8; rx++) deletes(rx, ry);
        }
        int on[4][2], n = 0;
        for (int ry = fdiv_(cam_y, 192); ry <= fdiv_(cam_y + 191, 192); ry++)
            for (int rx = fdiv_(cam_x, 256); rx <= fdiv_(cam_x + 255, 256); rx++)
                if (n < 4) on[n][0] = rx, on[n][1] = ry, n++;
        for (int k = 0; k < n && pristine_ && pristine_->size() == map->e.size(); k++) {
            bool was_on = false;
            for (int q = 0; q < rooms_on_n_; q++) was_on |= rooms_on_[q][0] == on[k][0] && rooms_on_[q][1] == on[k][1];
            const int c0 = on[k][0] * 32, r0 = on[k][1] * 24;
            if (was_on || c0 < 0 || r0 < 0 || c0 + 32 > lm.cols || r0 + 24 > lm.rows) continue;
            for (int r = r0; r < r0 + 24; r++)
                for (int c = c0; c < c0 + 32; c++) {
                    const size_t i = size_t(r) * lm.cols + c;
                    if (map->e[i] != (*pristine_)[i]) map->e[i] = (*pristine_)[i], changed = true;
                }
            deletes(on[k][0], on[k][1]);
            if (wide_debug()) fprintf(stderr, "wide: frame %u: room %d,%d slid into, as the game draws it\n", rec.frame, on[k][0], on[k][1]);
        }
        for (int k = 0; k < n; k++) rooms_on_[k][0] = on[k][0], rooms_on_[k][1] = on[k][1];
        rooms_on_n_ = n;
    }
    for (int k = 0; k < block_changes_n_;) {
        BlockChange& b = block_changes_[k];
        const int off = b.dest - 0xc800, rr = off / 64, cc = (off % 64) / 2;
        auto src_word = [&](int q) {
            const uint16_t a = uint16_t(b.src + q * 2);
            return a >= 0xc000 ? ram16(m, a) : rom.word(kMetatileBank, a);
        };
        bool shown = true;
        for (int q = 0; q < 4 && shown; q++) {
            const int a = nt + ((rr + q / 2) % 28) * 64 + ((cc + (q & 1)) & 31) * 2;
            shown = uint16_t(rec.vram[a] | (rec.vram[a + 1] << 8)) == src_word(q);
        }
        if (!shown) {
            k++;
            continue;
        }
        const int j = (cc - n0) & 31;
        int i = ((rr - m0) % 28 + 28) % 28;
        if (i >= 26) i -= 28;
        static const int dbg = getenv("AK_EDGE_DEBUG") ? atoi(getenv("AK_EDGE_DEBUG")) : 0;
        if (dbg > 1 || (dbg && (j <= 1 || j >= 29)))
            fprintf(stderr, "edge: frame %u: block at name table %d,%d (screen column %d, row %d, fine %d, map %d,%d) -> %04x %04x %04x %04x\n",
                    rec.frame, cc, rr, j, i, (-hs) & 7, sx + j, sy + i, src_word(0), src_word(1), src_word(2), src_word(3));
        for (int q = 0; q < 4; q++) {
            const int c = sx + j + (q & 1), r = sy + i + q / 2;
            const int qj = j + (q & 1), qi = i + q / 2;
            if (dbg && qj >= 1 && qj <= 30 && qi >= 1 && qi <= 22 && nt_entry(qj, qi) != src_word(q))
                fprintf(stderr, "edge check: frame %u: block at name table %d,%d: screen tile %d,%d is %04x, not %04x\n", rec.frame,
                        cc, rr, qj, qi, nt_entry(qj, qi), src_word(q));
            if (c < 0 || r < 0 || c >= lm.cols || r >= lm.rows) continue;
            uint16_t& d = map->e[size_t(r) * lm.cols + c];
            const uint16_t v = src_word(q);
            if (d != v) d = v, changed = true;
        }
        std::move(block_changes_ + k + 1, block_changes_ + block_changes_n_, block_changes_ + k), block_changes_n_--;
    }
    std::vector<std::pair<int, int>> bags_taken;
    for (int i = 1; i <= 22; i++)
        for (int j = 1; j <= 29; j++) {
            const int c = sx + j, r = sy + i;
            if (c < 0 || r < 0 || c >= lm.cols || r >= lm.rows) continue;
            const uint16_t e = nt_entry(j, i);
            uint16_t& d = map->e[size_t(r) * lm.cols + c];
            if (d != e) {
                if ((d >> 13) == 2 && (e >> 13) != 2) bags_taken.push_back({c, r});
                if (j < 2) continue;
                if (wide_debug())
                    fprintf(stderr, "map %d,%d: %04x -> %04x (frame %u)\n", c, r, d, e, rec.frame);
                d = e;
                changed = true;
            }
        }
    for (const auto& [c, r] : bags_taken) {
        const int bc = c & ~1, br = r & ~1;
        if (bc + 1 >= lm.cols || br + 1 >= lm.rows) continue;
        uint16_t* q4[4];
        int shown[4];
        bool any_bag = false;
        for (int q = 0; q < 4; q++) {
            const int cc = bc + (q & 1), rr = br + q / 2, j = cc - sx, i = rr - sy;
            q4[q] = &map->e[size_t(rr) * lm.cols + cc];
            shown[q] = j >= 1 && j <= 29 && i >= 1 && i <= 22 ? int(nt_entry(j, i)) : -1;
            any_bag |= (*q4[q] >> 13) == 2;
        }
        if (!any_bag) continue;
        int found = -1;
        for (int id = 0; id < 256 && found < 0; id++) {
            const uint16_t p = rom.word(kMetatileBank, uint16_t(metatiles + id * 2));
            if (p < 0x8000 || p >= 0xc000) continue;
            bool ok = true, seen = false;
            for (int q = 0; q < 4 && ok; q++) {
                if (shown[q] < 0) continue;
                seen = true;
                ok = (rom.word(kMetatileBank, uint16_t(p + q * 2)) & 0x1fff) == (shown[q] & 0x1fff);
            }
            if (ok && seen && (rom.word(kMetatileBank, uint16_t(p)) >> 13) != 2) found = int(p);
        }
        if (wide_debug())
            fprintf(stderr, "map: bag at %d,%d taken (frame %u): %s\n", bc, br, rec.frame, found >= 0 ? "its block from the table" : "from the screen");
        for (int q = 0; q < 4; q++) {
            uint16_t v = *q4[q];
            if (found >= 0) v = rom.word(kMetatileBank, uint16_t(found + q * 2));
            else if (shown[q] >= 0) v = uint16_t(shown[q]);
            else if (shown[q ^ 1] >= 0) v = uint16_t(shown[q ^ 1]);
            if (v != *q4[q]) *q4[q] = v, changed = true;
        }
    }
    if (changed) map->version++;
}

}
