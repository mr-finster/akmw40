#include "dumps.h"
#include <cstring>
#include <memory>
#include <set>
#include "ak_syms.h"
#include "host/game.h"
#include "render/artpack.h"

namespace packgen {

std::vector<Job> make16_jobs() {
    std::vector<Job> jobs;
    std::vector<Job::Press> P = {{200, 5, sms::kB1, false}, {400, 5, sms::kB1, false}, {600, 5, sms::kB2, false}, {640, 1400, sms::kRight, false}};
    for (int f = 660; f <= 2000; f += 12) P.push_back({f, 3, sms::kB1, false});
    for (int f = 680; f <= 2000; f += 45) P.push_back({f, 14, sms::kB2, false});
    for (int L = 1; L <= 17; L++) {
        Job j;
        j.dir = "l" + std::to_string(L);
        j.level = L;
        j.frames = 2001;
        for (int f = 240; f <= 2000; f += 20) j.shots.push_back(f);
        j.presses = P;
        j.map_art = true;
        jobs.push_back(j);
    }
    {
        Job j;
        j.dir = "shop", j.level = 10, j.frames = 1000, j.shots = {800, 850, 900, 950, 999};
        j.presses = {{200, 5, sms::kB1, false}, {400, 5, sms::kB1, false}, {600, 5, sms::kB2, false}, {640, 40, sms::kRight, false},
                     {700, 300, sms::kUp, false}};
        jobs.push_back(j);
    }
    {
        Job j;
        j.dir = "tablet", j.level = 1, j.frames = 951, j.shots = {950};
        j.pokes = {{700, 1, 0xc04e, 0x01}};
        j.presses = {{200, 5, sms::kB1, false}, {400, 5, sms::kB1, false}, {600, 5, sms::kB2, false}, {800, 1, 0, true},
                     {850, 22, sms::kRight, false}, {900, 3, sms::kB1, false}};
        jobs.push_back(j);
    }
    {
        Job j;
        j.dir = "items", j.level = 1, j.frames = 901, j.shots = {900};
        for (unsigned a = 0xc046; a <= 0xc04f; a++) j.pokes.push_back({700, 1, uint16_t(a), 0x01});
        j.presses = {{200, 5, sms::kB1, false}, {400, 5, sms::kB1, false}, {600, 5, sms::kB2, false}, {800, 1, 0, true}};
        jobs.push_back(j);
    }
    return jobs;
}

namespace {

void bg_tile_pixels(const uint8_t* vram, const uint8_t* pal, uint16_t e, uint32_t* out, int stride) {
    const uint8_t* pat = vram + (e & 0x1ff) * 32;
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            const int px = (e & 0x200) ? 7 - x : x, py = (e & 0x400) ? 7 - y : y;
            const uint8_t* p = pat + py * 4;
            const int bit = 7 - px;
            const int ci = ((p[0] >> bit) & 1) | (((p[1] >> bit) & 1) << 1) | (((p[2] >> bit) & 1) << 2) | (((p[3] >> bit) & 1) << 3);
            out[y * stride + x] = sms::Vdp::colour(pal[ci]);
        }
}
Img to_img(const std::vector<uint32_t>& px, int w, int h, bool alpha) {
    Img im(w, h);
    for (int i = 0; i < w * h; i++) {
        const uint32_t c = px[size_t(i)];
        uint8_t* q = &im.px[size_t(i) * 4];
        q[0] = uint8_t(c >> 16), q[1] = uint8_t(c >> 8), q[2] = uint8_t(c), q[3] = alpha ? uint8_t(c >> 24) : 255;
    }
    return im;
}

}

bool run_job(const std::vector<uint8_t>& rom, const Job& job, const std::function<void(Dump&)>& take, const std::function<bool(int)>& tick) {
    auto g = std::make_unique<game::Game>();
    std::string err;
    if (!g->load(rom, &err)) return false;
    const bool need_sprites = !job.sprite_shots.empty();
    g->build = need_sprites;
    if (need_sprites) g->options.cols_x0 = g->options.cols_x1 = 0;
    g->rewind_on = false;
    g->m.unseen = !need_sprites;
    render::WideTracker& wide = g->builder.wide;
    const std::set<int> shots(job.shots.begin(), job.shots.end()), sshots(job.sprite_shots.begin(), job.sprite_shots.end());
    bool level_set = false;
    for (int f = 0; f < job.frames; f++) {
        if (tick && !tick(f)) return false;
        for (const Job::Poke& k : job.pokes)
            if (f >= k.frame && f < k.frame + k.n) g->m.ram[k.addr & 0x1fff] = k.val;
        uint8_t pad = 0;
        bool pause = false;
        for (const Job::Press& p : job.presses)
            if (f >= p.frame && f < p.frame + p.n) pad |= p.pad, pause |= p.pause;
        if (job.level) {
            if (!level_set && (g->m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 3) {
                g->m.ram[sym::v_level & 0x1fff] = uint8_t(job.level);
                level_set = true;
            }
            g->m.ram[sym::v_lives & 0x1fff] = 3;
        }
        g->frame(uint8_t(pad & 0x3f), 0, pause);
        g->m.audio.clear();
        if (!need_sprites) {
            wide.update(g->m, g->m.vdp.rec);
            if (wide.locked && (g->m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 6 && g->m.ram[sym::v_lives & 0x1fff] == 1 &&
                g->m.vdp.vram[(g->m.vdp.name_base() + 10 * 64 + 20) & 0x3fff] == 0xd7)
                wide.locked = false;
        }
        if (!shots.count(f)) continue;
        const sms::FrameRecord& rec = g->m.vdp.rec;
        const sms::LineState& l0 = rec.line[0];
        {
            Dump d;
            d.dir = job.dir, d.frame = f;
            char nm[32];
            snprintf(nm, sizeof nm, "f%05d_bg", f);
            d.name = nm;
            const uint16_t nt = (l0.reg[2] & 0x0e) << 10;
            std::vector<uint32_t> bg(256 * 224);
            for (int r = 0; r < 28; r++)
                for (int c = 0; c < 32; c++) {
                    const uint16_t e = uint16_t(rec.vram[nt + (r * 32 + c) * 2] | (rec.vram[nt + (r * 32 + c) * 2 + 1] << 8));
                    const uint8_t* pat = rec.vram + (e & 0x1ff) * 32;
                    const uint8_t* pal = l0.cram + ((e & 0x800) ? 16 : 0);
                    bg_tile_pixels(rec.vram, pal, e, &bg[size_t(r * 8) * 256 + c * 8], 256);
                    d.tiles.push_back({c, r, render::tile_key(pat, pal), render::pattern_key(pat), (e >> 9) & 1, (e >> 10) & 1, (e >> 12) & 1});
                }
            d.img = to_img(bg, 256, 224, false);
            for (int i = 0; i < 32; i++) d.cram[i] = l0.cram[i] & 63;
            d.level = g->m.ram[sym::v_level & 0x1fff];
            take(d);
        }
        if (sshots.count(f) && g->cur) {
            Dump d;
            d.dir = job.dir, d.frame = f, d.sprites = true;
            char nm[32];
            snprintf(nm, sizeof nm, "f%05d_spr", f);
            d.name = nm;
            const uint16_t sbase = (l0.reg[6] & 0x04) << 11;
            std::vector<uint32_t> sp(256 * 192, 0);
            const std::vector<render::Sprite>& ss = g->cur->sprites;
            for (int i = int(ss.size()) - 1; i >= 0; i--) {
                const render::Sprite& s = ss[size_t(i)];
                for (int half = 0; half < (s.tall ? 2 : 1); half++) {
                    const int t = (s.tile + half) & 255, x0 = s.x, y0 = s.y + half * 8;
                    const uint8_t* pat = rec.vram + sbase + t * 32;
                    for (int y = 0; y < 8; y++)
                        for (int x = 0; x < 8; x++) {
                            const uint32_t c = g->cur->atlas[((t >> 4) * 8 + y) * 128 + (t & 15) * 8 + x];
                            const int X = x0 + x, Y = y0 + y;
                            if ((c >> 24) && X >= 0 && Y >= 0 && X < 256 && Y < 192) sp[size_t(Y) * 256 + X] = c;
                        }
                    d.spr.push_back({x0, y0, render::tile_key(pat, l0.cram + 16), render::pattern_key(pat)});
                }
            }
            d.img = to_img(sp, 256, 192, true);
            take(d);
        }
    }
    if (job.map_art && wide.map) {
        const render::LevelMap& lm = *wide.map;
        const uint8_t* vram = g->m.vdp.vram;
        const uint8_t* cram = g->m.vdp.cram;
        int n = 0;
        for (int r0 = 0; r0 < lm.rows; r0 += 28)
            for (int c0 = 0; c0 < lm.cols; c0 += 32) {
                Dump d;
                d.dir = "map" + std::to_string(job.level);
                std::vector<uint32_t> bg(256 * 224, 0xff000000u | sms::Vdp::colour(cram[0]));
                std::set<uint16_t> kinds;
                for (int r = 0; r < 28; r++)
                    for (int c = 0; c < 32; c++) {
                        const uint16_t e = (r0 + r < lm.rows && c0 + c < lm.cols) ? lm.at(c0 + c, r0 + r) : render::kNoTile;
                        if (e == render::kNoTile) continue;
                        kinds.insert(e);
                        const uint8_t* pat = vram + (e & 0x1ff) * 32;
                        const uint8_t* pal = cram + ((e & 0x800) ? 16 : 0);
                        bg_tile_pixels(vram, pal, e, &bg[size_t(r * 8) * 256 + c * 8], 256);
                        d.tiles.push_back({c, r, render::tile_key(pat, pal), render::pattern_key(pat), (e >> 9) & 1, (e >> 10) & 1, (e >> 12) & 1});
                    }
                if (kinds.size() < 3) continue;
                d.frame = n;
                char nm[32];
                snprintf(nm, sizeof nm, "m%04d_bg", n);
                d.name = nm;
                d.img = to_img(bg, 256, 224, false);
                for (int i = 0; i < 32; i++) d.cram[i] = cram[i] & 63;
                d.level = g->m.ram[sym::v_level & 0x1fff];
                take(d);
                n++;
            }
    }
    return true;
}

}
