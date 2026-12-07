#include "endtext.h"
#include "msgtext.h"
#include "text.h"
#include "ak_syms.h"
#include "../sms/sms.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace endtext {

namespace {
size_t g_at = 0;
uint16_t g_addr = 0;
std::vector<uint8_t> g_orig;

bool g_inst = false;
tr::lang g_lang = tr::lang::en;
std::vector<uint8_t> g_bytes;
struct Row {
    uint16_t from, to;
    std::vector<Cell> cells;
};
std::vector<Row> g_rows;

constexpr int kCol = 2;

bool english(tr::lang l) { return l == tr::lang::en || l == tr::lang::pseudo; }

void put_line(std::vector<uint8_t>& b, std::vector<Row>* rows, const std::vector<msgtext::Typed>& line, int col) {
    bool tall = false;
    for (const msgtext::Typed& t : line) tall |= t.wide;
    std::vector<uint8_t> tiles;
    Row r{uint16_t(b.size()), 0, {}};
    for (const msgtext::Typed& t : line) {
        const int c = col + int(tiles.size());
        if (t.cp) r.cells.push_back({0, uint8_t(c), t.wide, t.cp}), tiles.push_back(0xb0);
        else if (tall && t.tile != 0xb0) r.cells.push_back({0, uint8_t(c), false, uint32_t(t.tile - 0x90)}), tiles.push_back(0xb0);
        else tiles.push_back(t.tile);
        if (t.wide) tiles.push_back(0xb0);
    }
    if (tiles.empty()) {
        b.push_back(0xfe);
    } else {
        tiles.resize(std::min<size_t>(tiles.size(), size_t(32 - col)));
        b.push_back(uint8_t(tiles.size()));
        b.push_back(uint8_t(col * 2));
        b.insert(b.end(), tiles.begin(), tiles.end());
    }
    r.to = uint16_t(b.size());
    if (rows) rows->push_back(std::move(r));
}

void blank(std::vector<uint8_t>& b, std::vector<Row>* rows, int n) {
    for (int i = 0; i < n; i++) {
        if (rows) rows->push_back({uint16_t(b.size()), uint16_t(b.size() + 1), {}});
        b.push_back(0xfe);
    }
}

int g_own_rows = 0;

std::vector<uint8_t> build(const std::string& story, const std::string& the_end, std::vector<Row>* rows) {
    std::vector<std::vector<std::vector<msgtext::Typed>>> paras;
    for (size_t p = 0; p <= story.size();) {
        size_t q = story.find('\n', p);
        if (q == std::string::npos) q = story.size();
        paras.push_back(msgtext::wrap_lines(story.substr(p, q - p), kCells));
        p = q + 1;
    }
    const auto end = msgtext::wrap_lines(the_end, kCells);
    int lines = 0;
    for (const auto& pa : paras) lines += int(pa.size());
    const int used = 2 + 2 * lines + 10 + (end.empty() ? 0 : 1) + 13;
    int spare = std::max(0, g_own_rows - used);
    const int gaps = std::min(int(paras.size()) - 1, spare / 2);
    spare -= 2 * std::max(0, gaps);
    std::vector<uint8_t> b;
    if (rows) rows->clear();
    for (int i = 0; i < 2; i++) {
        if (rows) rows->push_back({uint16_t(b.size()), uint16_t(b.size() + 1), {}});
        b.push_back(0x00);
    }
    for (size_t k = 0; k < paras.size(); k++) {
        if (k > 0 && int(k) <= gaps) blank(b, rows, 2);
        for (const auto& line : paras[k]) {
            put_line(b, rows, line, kCol);
            blank(b, rows, 1);
        }
    }
    blank(b, rows, 10 + spare);
    if (!end.empty()) {
        int w = 0;
        for (const msgtext::Typed& t : end[0]) w += t.wide ? 2 : 1;
        put_line(b, rows, end[0], kCol + std::max(0, (kCells - w) / 2));
    }
    blank(b, rows, 13);
    b.push_back(0xff);
    b.push_back(0x00);
    return b;
}

bool in_ending(const sms::Machine& m) {
    return (m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 8 && m.ram[0xd800 & 0x1fff] != 0;
}

uint16_t pointer(const sms::Machine& m) {
    return uint16_t(m.ram[sym::v_endingSequencePointer & 0x1fff] | m.ram[(sym::v_endingSequencePointer + 1) & 0x1fff] << 8);
}

void put_back(sms::Machine& m) {
    if (!g_inst) return;
    if (g_at + g_orig.size() <= m.rom.size()) std::copy(g_orig.begin(), g_orig.end(), m.rom.begin() + long(g_at));
    g_inst = false;
}

bool install(sms::Machine& m, tr::lang l) {
    const std::string story = tr::get(tr::GAME_END_STORY, l), the_end = tr::get(tr::GAME_END_THE_END, l);
    if (story.empty()) return false;
    std::vector<Row> rows;
    std::vector<uint8_t> b = build(story, the_end, &rows);
    if (b.size() > g_orig.size() || g_at + b.size() > m.rom.size()) {
        if (getenv("AK_END_DEBUG")) fprintf(stderr, "endtext: %zu bytes, room for %zu: the game's own\n", b.size(), g_orig.size());
        return false;
    }
    std::copy(b.begin(), b.end(), m.rom.begin() + long(g_at));
    g_inst = true, g_lang = l;
    g_bytes = std::move(b);
    g_rows = std::move(rows);
    if (getenv("AK_END_DEBUG")) fprintf(stderr, "endtext: frame %u: the story written (%s, %zu bytes, %zu rows)\n", unsigned(m.frame_count), tr::code(l), g_bytes.size(), g_rows.size());
    return true;
}

int row_at(uint16_t p) {
    if (p < g_addr) return -1;
    const size_t off = p - g_addr;
    for (size_t i = 0; i < g_rows.size(); i++)
        if (g_rows[i].from == off) return int(i);
    if (off + 2 == g_bytes.size()) return int(g_rows.size());
    return -1;
}

}

void apply(const std::vector<uint8_t>& pristine) {
    g_inst = false, g_at = 0, g_addr = 0;
    g_orig.clear();
    const uint8_t lo = uint8_t(sym::v_endingSequencePointer & 0xff), hi = uint8_t(sym::v_endingSequencePointer >> 8);
    for (size_t i = 0; i + 11 <= pristine.size(); i++) {
        const uint8_t* p = &pristine[i];
        if (p[0] != 0x3e || p[2] != 0x32 || p[3] != 0xff || p[4] != 0xff || p[5] != 0x21 || p[8] != 0x22 || p[9] != lo || p[10] != hi) continue;
        const uint16_t addr = uint16_t(p[6] | p[7] << 8);
        if (addr < 0x8000 || addr >= 0xc000) continue;
        const size_t bank = p[1] & 0x3f, at = bank * 0x4000 + (addr & 0x3fff), end = (bank + 1) * 0x4000;
        if (end > pristine.size()) continue;
        size_t k = at;
        while (k < end) {
            const uint8_t c = pristine[k];
            if (c == 0xff) break;
            k += c == 0x00 || c == 0xfe ? 1 : size_t(2 + c);
        }
        if (k >= end) continue;
        g_own_rows = 0;
        for (size_t j = at; j < k; j += pristine[j] == 0x00 || pristine[j] == 0xfe ? 1 : size_t(2 + pristine[j])) g_own_rows++;
        g_at = at, g_addr = addr;
        g_orig.assign(pristine.begin() + long(at), pristine.begin() + long(end));
        break;
    }
}

size_t room() { return g_orig.size(); }

std::vector<uint8_t> encode(const std::string& story, const std::string& the_end) {
    return story.empty() ? std::vector<uint8_t>() : build(story, the_end, nullptr);
}

void rom_copied() { g_inst = false; }

void rom_copied(sms::Machine& m) {
    if (!g_inst) return;
    if (!in_ending(m) || g_at + g_bytes.size() > m.rom.size()) {
        g_inst = false;
        return;
    }
    std::copy(g_bytes.begin(), g_bytes.end(), m.rom.begin() + long(g_at));
}

void reset(sms::Machine& m) { put_back(m); }

uint8_t state_tag(const sms::Machine& m) {
    if (g_orig.empty() || !in_ending(m)) return 0;
    return uint8_t(0x80 | (g_inst ? int(g_lang) : int(tr::lang::en)));
}

void restore(sms::Machine& m, uint8_t tag) {
    if (g_orig.empty() || !(tag & 0x80)) return;
    put_back(m);
    const int l = tag & 0x7f;
    const uint16_t p = pointer(m);
    if (l >= tr::LANGS || english(tr::lang(l)) || !in_ending(m) || p <= g_addr || p >= g_addr + g_orig.size()) return;
    install(m, tr::lang(l));
}

void frame(sms::Machine& m) {
    if (g_orig.empty()) return;
    const bool ending = in_ending(m);
    const uint16_t p = pointer(m);
    if (const char* d = getenv("AK_END_DEBUG"); d && *d == '2' && m.frame_count % 120 == 0)
        fprintf(stderr, "endtext: frame %u: state %02x d800 %02x pointer %04x scroll %02x\n", unsigned(m.frame_count), m.ram[sym::v_gameState & 0x1fff],
                m.ram[0x1800], p, m.ram[(sym::v_verticalScroll + 1) & 0x1fff]);
    if (g_inst) {
        if (!ending || p < g_addr || p >= g_addr + g_bytes.size()) put_back(m);
        else if (!std::equal(g_bytes.begin(), g_bytes.end(), m.rom.begin() + long(g_at))) std::copy(g_bytes.begin(), g_bytes.end(), m.rom.begin() + long(g_at));
        return;
    }
    if (!ending || english(tr::current()) || p < g_addr || p >= g_addr + g_orig.size()) return;
    if (p == g_addr) {
        install(m, tr::current());
        return;
    }
    std::vector<Row> rows;
    const std::string story = tr::get(tr::GAME_END_STORY), the_end = tr::get(tr::GAME_END_THE_END);
    const std::vector<uint8_t> b = build(story, the_end, &rows);
    const size_t off = p - g_addr;
    bool at_row = off + 2 == b.size();
    for (const Row& r : rows) at_row |= r.from == off;
    bool own = false;
    for (size_t k = g_at; k < g_at + g_orig.size() && k - g_at <= off;) {
        if (k - g_at == off) own = true;
        const uint8_t c = m.rom[k];
        if (c == 0xff) break;
        k += c == 0x00 || c == 0xfe ? 1 : size_t(2 + c);
    }
    if (at_row && !own) install(m, tr::current());
}

static thread_local const std::vector<Cell>* t_shown_override = nullptr;
void set_shown_override(const std::vector<Cell>* cells) { t_shown_override = cells; }

void shown(const sms::Machine& m, std::vector<Cell>& out) {
    if (t_shown_override) {
        out = *t_shown_override;
        return;
    }
    out.clear();
    if (!g_inst || !in_ending(m)) return;
    const int next = row_at(pointer(m));
    if (next <= 0) return;
    const int h = m.ram[(sym::v_verticalScroll + 1) & 0x1fff];
    const int last = (((h & ~7) + 192) % 224) / 8;
    for (int j = next - 1; j >= 0 && next - 1 - j < 27; j--) {
        const int row = ((last - (next - 1 - j)) % 28 + 28) % 28;
        for (const Cell& c : g_rows[size_t(j)].cells) out.push_back({uint8_t(row), c.col, c.wide, c.cp});
    }
}

}
