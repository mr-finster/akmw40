#include "food.h"
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <string>
#include "../sms/sms.h"
#include "ak_syms.h"
#include "food_sealed.h"
#include "safe_file.h"
#include "sha1.h"
#include "seal.h"

namespace game::food {
namespace {
std::array<uint8_t, 32> encode(const uint8_t px[8][8]) {
    std::array<uint8_t, 32> t{};
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            for (int b = 0; b < 4; b++)
                if ((px[y][x] >> b) & 1) t[size_t(y * 4 + b)] |= uint8_t(0x80 >> x);
    return t;
}
void decode(const uint8_t* t, uint8_t px[8][8]) {
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            int c = 0;
            for (int b = 0; b < 4; b++) c |= ((t[y * 4 + b] >> (7 - x)) & 1) << b;
            px[y][x] = uint8_t(c);
        }
}

constexpr uint8_t K = 6, W = 1, O = 15, C = 3, B = 2, R = 4;

const char* const kBurger[16] = {
    "..................", "..................", "..................", "..................", "..................",
    "......KKKK........", ".....KOOOOK.......", "....KOWOOWOK......", "...KOOOOOOOOK.....", "..KOOWOOOOWOOK....",
    "..KCCCCCCCCCCK....", "..KRRRRRRRRRRK....", "..KBBBBBBBBBBK....", "..KBBBBBBBBBBK....", "..KOOOOOOOOOOK....",
    "...KKKKKKKKKK.....",
};

uint8_t ink(char c) {
    switch (c) {
    case 'K': return K;
    case 'W': return W;
    case 'O': return O;
    case 'B': return B;
    case 'R': return R;
    case 'C': return C;
    default: return 0;
    }
}

bool decompress(const std::vector<uint8_t>& rom, size_t o, std::vector<uint8_t>& out, size_t max) {
    out.assign(max, 0);
    for (int plane = 0; plane < 4; plane++) {
        size_t de = size_t(plane);
        for (int guard = 0; guard < 8192; guard++) {
            if (o >= rom.size()) return false;
            const uint8_t a = rom[o++];
            if (a == 0) break;
            const int n = a & 0x7f;
            for (int i = 0; i < n; i++) {
                if (o >= rom.size()) return false;
                if (de < max) out[de] = rom[o];
                if (a & 0x80) o++;
                de += 4;
            }
            if (!(a & 0x80)) o++;
        }
    }
    return true;
}

}

std::array<uint8_t, 96> hamburger_item() {
    std::array<uint8_t, 96> out{};
    static const int at[3][2] = {{4, 0}, {2, 8}, {10, 8}};
    for (int t = 0; t < 3; t++) {
        uint8_t px[8][8];
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) px[y][x] = ink(kBurger[at[t][1] + y][at[t][0] + x]);
        const std::array<uint8_t, 32> e = encode(px);
        std::memcpy(&out[size_t(t) * 32], e.data(), 32);
    }
    return out;
}

bool read_set(const std::vector<uint8_t>& rom, Set& out) {
    out = Set{};
    size_t item_at = 0;
    for (size_t i = 0; i + 10 < rom.size() && !item_at; i++)
        if (rom[i] == 0x21 && rom[i + 3] == 0x11 && rom[i + 4] == 0xa0 && rom[i + 5] == 0x61 && rom[i + 6] == 0x01 && rom[i + 7] == 0x60 &&
            rom[i + 8] == 0x00 && rom[i + 9] == 0xcd) {
            const uint16_t at = uint16_t(rom[i + 1] | rom[i + 2] << 8);
            if (at < 0x8000 || at >= 0xc000) continue;
            for (int bank : {7, 6, 5, 4, 3, 2, 1, 8, 9, 10, 11, 12, 13, 14, 15}) {
                const size_t o = size_t(bank) * 0x4000 + (at & 0x3fff);
                if (o + 96 > rom.size()) continue;
                bool full = true;
                for (int t = 0; t < 3 && full; t++) {
                    bool any = false;
                    for (int k = 0; k < 32; k++) any |= rom[o + size_t(t * 32 + k)] != 0;
                    full = any;
                }
                if (full) {
                    item_at = o;
                    break;
                }
            }
        }
    if (!item_at) return false;
    std::memcpy(out.item.data(), &rom[item_at], 96);
    for (size_t i = 0; i + 12 < rom.size(); i++)
        if (rom[i] == 0x3e && rom[i + 2] == 0x32 && rom[i + 3] == 0xff && rom[i + 4] == 0xff && rom[i + 5] == 0x21 && rom[i + 8] == 0x11 &&
            rom[i + 9] == 0x00 && rom[i + 10] == 0x6c && rom[i + 11] == 0xcd) {
            const int bank = rom[i + 1] & 0x0f;
            const uint16_t at = uint16_t(rom[i + 6] | rom[i + 7] << 8);
            if (at < 0x8000 || at >= 0xc000) continue;
            if (decompress(rom, size_t(bank) * 0x4000 + (at & 0x3fff), out.eating, 64 * 32)) break;
            out.eating.clear();
        }
    for (size_t i = 0; i + 11 < rom.size(); i++)
        if (rom[i] == 0x03 && rom[i + 1] == 0x64 && rom[i + 2] == 0x00 && rom[i + 3] == 0x08 && rom[i + 4] == 0x08 && rom[i + 6] == 0x0d &&
            rom[i + 8] == 0x0e && rom[i + 10] == 0x0f) {
            out.top_dx = rom[i + 5], out.top_dx_at = i + 5;
            break;
        }
    out.valid = true;
    return true;
}

bool is_hamburger(const Set& s) {
    if (!s.valid) return false;
    bool other = false;
    for (int t = 0; t < 3; t++) {
        uint8_t px[8][8];
        decode(&s.item[size_t(t) * 32], px);
        for (auto& row : px)
            for (uint8_t c : row) other |= c != 0 && c != W && c != K;
    }
    return other;
}

bool save_set(const std::string& path, const Set& s) {
    FILE* f = safe_file::open(path);
    if (!f) return false;
    const uint32_t n = uint32_t(s.eating.size());
    const bool ok = fwrite("AKFOOD2", 1, 8, f) == 8 && fwrite(s.item.data(), 1, 96, f) == 96 && fwrite(&n, 4, 1, f) == 1 &&
                    (n == 0 || fwrite(s.eating.data(), 1, n, f) == n) && fwrite(&s.top_dx, 1, 1, f) == 1;
    if (!ok) {
        fclose(f);
        std::remove((path + ".tmp").c_str());
        return false;
    }
    return safe_file::done(f, path);
}

bool load_set(const std::string& path, Set& s) {
    s = Set{};
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8] = {};
    uint32_t n = 0;
    bool ok = fread(magic, 1, 8, f) == 8 && (std::memcmp(magic, "AKFOOD1", 8) == 0 || std::memcmp(magic, "AKFOOD2", 8) == 0) &&
              fread(s.item.data(), 1, 96, f) == 96 &&
              fread(&n, 4, 1, f) == 1 && n <= 64 * 32;
    if (ok && n) {
        s.eating.resize(n);
        ok = fread(s.eating.data(), 1, n, f) == n;
    }
    if (ok && magic[6] == '2') ok = fread(&s.top_dx, 1, 1, f) == 1;
    fclose(f);
    s.valid = ok;
    return ok;
}

Set drawn_hamburger(const Set& rice) {
    Set h = rice;
    h.item = hamburger_item();
    struct Part {
        int tile, x0, x1, y0, y1;
    };
    static const Part parts[] = {{11, 0, -1, 0, -1}, {12, 0, -1, 0, -1}, {16, 0, 4, 0, 7}, {33, 5, 7, 2, 7}, {34, 0, 4, 2, 7}};
    if (h.eating.size() >= 64 * 32)
        for (const Part& p : parts) {
            uint8_t px[8][8];
            decode(&h.eating[size_t(p.tile) * 32], px);
            int seed = 0;
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) {
                    uint8_t& c = px[y][x];
                    if (c == W) c = (++seed % 7 == 3) ? W : O;
                    else if (c == K && p.x1 >= 0 && x >= p.x0 && x <= p.x1 && y >= p.y0 && y <= p.y1) {
                        const int row = y - p.y0;
                        c = row == 0 ? C : row == 1 ? R : B;
                    }
                }
            const std::array<uint8_t, 32> e = encode(px);
            std::memcpy(&h.eating[size_t(p.tile) * 32], e.data(), 32);
        }
    return h;
}

void recolour_item(Set& s, uint8_t from, uint8_t to) {
    for (int t = 0; t < 3; t++) {
        uint8_t px[8][8];
        decode(&s.item[size_t(t) * 32], px);
        for (auto& row : px)
            for (uint8_t& c : row)
                if (c == from) c = to;
        const std::array<uint8_t, 32> e = encode(px);
        std::memcpy(&s.item[size_t(t) * 32], e.data(), 32);
    }
}

void centred(const Set& s, int dx[3]) {
    dx[0] = s.top_dx, dx[1] = 2, dx[2] = 10;
    int lo = 99, hi = -99;
    for (int t = 0; t < 3; t++) {
        uint8_t px[8][8];
        decode(&s.item[size_t(t) * 32], px);
        for (auto& row : px)
            for (int x = 0; x < 8; x++)
                if (row[x]) lo = std::min(lo, dx[t] + x), hi = std::max(hi, dx[t] + x);
    }
    if (hi < lo) return;
    const int shift = int(std::floor((15.0 - (lo + hi)) / 2.0));
    for (int t = 0; t < 3; t++) dx[t] += shift;
}

std::vector<uint8_t> block(const Set& s) {
    std::vector<uint8_t> b(s.item.begin(), s.item.end());
    b.resize(96 + 64 * 32 + 1, 0);
    if (!s.eating.empty()) std::memcpy(&b[96], s.eating.data(), std::min<size_t>(s.eating.size(), 64 * 32));
    b[96 + 64 * 32] = s.top_dx;
    return b;
}

bool have_sealed() { return sealed::kHave; }

using seal::tagged_sha1;
using seal::unscramble;

bool unseal(const Set& own, Set& other) {
    if (!sealed::kHave || !own.valid) return false;
    const std::vector<uint8_t> me = block(own);
    const std::string check = tagged_sha1("check:", me);
    const uint8_t* data;
    size_t n;
    const char* want;
    if (check == sealed::kRiceCheck) data = sealed::kBurger, n = sizeof(sealed::kBurger), want = sealed::kBurgerCheck;
    else if (check == sealed::kBurgerCheck) data = sealed::kRice, n = sizeof(sealed::kRice), want = sealed::kRiceCheck;
    else return false;
    const std::vector<uint8_t> plain = unscramble(data, n, me);
    if (plain.size() != 96 + 64 * 32 + 1 || tagged_sha1("check:", plain) != want) return false;
    other = Set{};
    std::memcpy(other.item.data(), plain.data(), 96);
    other.eating.assign(plain.begin() + 96, plain.begin() + 96 + 64 * 32);
    other.top_dx = plain[96 + 64 * 32];
    other.valid = true;
    return true;
}

std::vector<Swap> swaps(const Set& from, const Set& to) {
    std::vector<Swap> s;
    if (!from.valid || !to.valid) return s;
    for (int t = 0; t < 3; t++) {
        Swap w;
        std::memcpy(w.from.data(), &from.item[size_t(t) * 32], 32);
        std::memcpy(w.to.data(), &to.item[size_t(t) * 32], 32);
        if (w.from != w.to) s.push_back(w);
    }
    const size_t n = std::min(from.eating.size(), to.eating.size()) / 32;
    for (size_t t = 0; t < n; t++) {
        Swap w;
        std::memcpy(w.from.data(), &from.eating[t * 32], 32);
        std::memcpy(w.to.data(), &to.eating[t * 32], 32);
        bool blank = true;
        for (uint8_t b : w.from) blank &= b == 0;
        if (w.from != w.to && !blank) s.push_back(w);
    }
    return s;
}

std::vector<Swap> hamburger(const std::vector<uint8_t>& rom) {
    Set rice;
    if (!read_set(rom, rice)) return {};
    return swaps(rice, drawn_hamburger(rice));
}

void apply(sms::Machine& m, const std::vector<Swap>& swaps) {
    if (swaps.empty()) return;
    apply(m.vdp.vram, swaps);
    static const bool dbg = std::getenv("AK_FOOD_DEBUG") != nullptr;
    if (dbg) {
        int n = 0;
        for (int t = 0; t < 512; t++)
            for (const Swap& w : swaps)
                if (std::memcmp(&m.vdp.rec.vram[size_t(t) * 32], w.from.data(), 32) == 0) n++;
        if (n) fprintf(stderr, "food: frame %u: %d tiles of the ROM's own food in the frame's record\n", m.vdp.rec.frame, n);
    }
    apply(m.vdp.rec.vram, swaps);
}

namespace {
void heal(uint8_t* vram, const std::vector<Swap>& swaps, const std::vector<Held>& held) {
    for (const Held& h : held) {
        if (h.swap >= swaps.size() || h.tile >= 512) continue;
        uint8_t* p = &vram[size_t(h.tile) * 32];
        const Swap& w = swaps[h.swap];
        if (std::memcmp(p, w.to.data(), 32) == 0) continue;
        std::array<uint8_t, 32> own;
        for (size_t b = 0; b < 32; b++) own[b] = p[b] == w.to[b] ? w.from[b] : p[b];
        for (const Swap& u : swaps)
            if (u.from == own) {
                std::memcpy(p, own.data(), 32);
                break;
            }
    }
}
}

void apply(sms::Machine& m, const std::vector<Swap>& swaps, std::vector<Held>& held) {
    if (swaps.empty()) {
        held.clear();
        return;
    }
    heal(m.vdp.vram, swaps, held);
    heal(m.vdp.rec.vram, swaps, held);
    apply(m, swaps);
    held.clear();
    for (int t = 0; t < 512; t++) {
        const uint8_t* p = &m.vdp.vram[size_t(t) * 32];
        for (size_t k = 0; k < swaps.size(); k++)
            if (p[0] == swaps[k].to[0] && std::memcmp(p, swaps[k].to.data(), 32) == 0) {
                held.push_back({uint16_t(t), uint16_t(k)});
                break;
            }
    }
}

void apply(uint8_t* vram, const std::vector<Swap>& swaps) {
    if (swaps.empty()) return;
    for (int t = 0; t < 512; t++) {
        uint8_t* p = &vram[size_t(t) * 32];
        for (const Swap& w : swaps)
            if (p[0] == w.from[0] && std::memcmp(p, w.from.data(), 32) == 0) {
                std::memcpy(p, w.to.data(), 32);
                break;
            }
    }
}

}
