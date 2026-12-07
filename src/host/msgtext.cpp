#include "msgtext.h"
#include "jptext_sealed.h"
#include "seal.h"
#include "../render/romfont.h"
#include "text.h"
#include "ak_syms.h"
#include "../engine/hooks.h"
#include "../render/font.h"
#include "../render/glyphs.h"
#include "../sms/sms.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cstdlib>

namespace msgtext {
namespace glyph = render::glyph;

namespace {

constexpr int kMessages = 22;

bool g_on = false, g_run = false;

std::vector<uint8_t> g_area, g_ptrs;
size_t g_area_at = 0;
bool g_dirty = false;

int g_k = 0;
int g_origin = -1;
uint16_t g_data = 0;
std::vector<Cell> g_cells;
int g_cols = 0, g_rows = 0;
int g_inst_k = 0;
tr::lang g_inst_lang = tr::lang::en;
bool g_inst_run = false;
std::vector<uint8_t> g_inst_bytes;
int g_off_frames = 0;

bool g_jp_have = false;
uint8_t g_jp_font[85][8];
std::vector<uint8_t> g_jp_msg[kMessages + 1];
constexpr uint32_t kJpGlyph = 0xF0000;

struct Item {
    uint8_t tile;
    uint32_t cp;
    bool wide;
};

bool closer(uint32_t c) {
    static const char32_t k[] = U"、。，．・：；！？」』）〉》】ー…々ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ,.:;!?)]'\"”’";
    for (char32_t x : k) if (x && uint32_t(x) == c) return true;
    return false;
}
bool opener(uint32_t c) {
    static const char32_t k[] = U"「『（〈《【(\"'“‘";
    for (char32_t x : k) if (x && uint32_t(x) == c) return true;
    return false;
}

void ensure_glyphs() {
    if (glyph::count() > 0) return;
    uint8_t ascii[95][8] = {};
    for (int g = 0; g < 95; g++)
        for (int r = 0; r < 7; r++) ascii[g][r] = uint8_t((render::kFont[g][r] & 0x1f) << 2);
    glyph::build(ascii);
}

struct Letter {
    Item item;
    uint32_t src;
};
std::vector<Letter> letters(const std::string& s) {
    std::vector<Letter> out;
    for (size_t i = 0; i < s.size();) {
        const uint32_t cp = glyph::decode(s, i);
        uint32_t o[3];
        const int n = glyph::normalise(cp, o);
        for (int k = 0; k < n; k++) {
            const uint32_t c = o[k];
            if (c >= 0x20 && c < 0x60) out.push_back({{uint8_t(c + 0x90), 0, false}, cp});
            else if (c < 0x80) out.push_back({{uint8_t('?' + 0x90), 0, false}, cp});
            else {
                const int slot = glyph::slot_of(c);
                if (slot < 0) out.push_back({{uint8_t('?' + 0x90), 0, false}, cp});
                else out.push_back({{0xb0, c, glyph::wide(slot)}, cp});
            }
        }
    }
    return out;
}

int width(const std::vector<Letter>& v) {
    int w = 0;
    for (const Letter& l : v) w += l.item.wide ? 2 : 1;
    return w;
}

std::vector<std::vector<Letter>> wrap(const std::string& text, bool clamp = true, int most_cells = kMaxCells) {
    ensure_glyphs();
    std::vector<std::vector<Letter>> lines;
    size_t p = 0;
    while (p <= text.size()) {
        size_t q = text.find('\n', p);
        if (q == std::string::npos) q = text.size();
        const std::vector<Letter> ls = letters(text.substr(p, q - p));
        std::vector<std::vector<Letter>> toks;
        std::vector<Letter> cur;
        for (const Letter& l : ls) {
            const bool space = l.item.tile == 0xb0 && !l.item.cp;
            if (space) {
                cur.push_back(l);
                toks.push_back(cur);
                cur.clear();
                continue;
            }
            if (!cur.empty()) {
                const Letter& b = cur.back();
                auto hangul = [](uint32_t c) { return c >= 0xAC00 && c <= 0xD7A3; };
                const bool cjk_edge = (l.item.wide || b.item.wide) && !(hangul(l.src) && hangul(b.src));
                if (cjk_edge && !opener(b.src) && !closer(l.src)) toks.push_back(cur), cur.clear();
            }
            cur.push_back(l);
        }
        if (!cur.empty()) toks.push_back(cur);
        std::vector<Letter> line;
        auto trimmed = [](std::vector<Letter> v) {
            while (!v.empty() && v.back().item.tile == 0xb0 && !v.back().item.cp) v.pop_back();
            return v;
        };
        for (std::vector<Letter>& t : toks) {
            std::vector<Letter> both = line;
            both.insert(both.end(), t.begin(), t.end());
            if (!line.empty() && width(trimmed(both)) > most_cells) {
                lines.push_back(trimmed(line));
                line.clear();
            }
            line.insert(line.end(), t.begin(), t.end());
            while (width(trimmed(line)) > most_cells) {
                std::vector<Letter> head;
                while (!line.empty() && width(head) + (line.front().item.wide ? 2 : 1) <= most_cells) head.push_back(line.front()), line.erase(line.begin());
                lines.push_back(head);
            }
        }
        lines.push_back(trimmed(line));
        p = q + 1;
    }
    bool tall = false;
    for (const auto& l : lines)
        for (const Letter& x : l) tall |= x.item.wide;
    const size_t most = size_t(tall ? kMaxTallLines : kMaxLines);
    if (clamp && lines.size() > most) lines.resize(most);
    return lines;
}

std::vector<uint8_t> encode(const std::vector<std::vector<Letter>>& lines, std::vector<Cell>* cells, int* cols = nullptr, int* rows = nullptr) {
    int W = 1;
    bool tall = false;
    for (const auto& l : lines) {
        W = std::max(W, width(l));
        for (const Letter& x : l) tall |= x.item.wide;
    }
    const int N = std::max<int>(1, int(lines.size()));
    if (cols) *cols = W + 2;
    if (rows) *rows = tall ? 2 * N + 2 : 2 * N + 1;
    std::vector<uint8_t> b;
    if (tall)
        b = {uint8_t(0x80 + W + 3), 0x20, 0xb0, uint8_t(0x80 + 2 * N + 1), 0x80, 0xb0, uint8_t(0x80 + W + 1), 0x60, 0xb0,
             uint8_t(0x80 + 2 * N + 1), 0xc0, 0xb0, uint8_t(0x80 + W), 0x20, 0xb0};
    else
        b = {uint8_t(0x80 + W + 3), 0x20, 0xb0, uint8_t(0x80 + 2 * N), 0x80, 0xb0,
             uint8_t(0x80 + W + 1), 0x60, 0xb0, uint8_t(0x80 + 2 * N - 1), 0xc0, 0xb0};
    if (cells) cells->clear();
    for (int k = 0; k < N; k++) {
        const uint8_t line_row = uint8_t(tall ? 2 + 2 * k : 1 + 2 * k);
        std::vector<Item> row;
        if (k < int(lines.size()))
            for (const Letter& l : lines[size_t(k)]) {
                if (tall && !l.item.cp && l.item.tile != 0xb0) row.push_back({0xb0, uint32_t(l.item.tile - 0x90), false});
                else row.push_back(l.item);
                if (l.item.wide) row.push_back({0xb0, 0, false});
            }
        if (row.empty()) row.push_back({0xb0, 0, false});
        const int L = int(row.size());
        auto put_letters = [&](int from) {
            for (int c = from; c < L; c++) {
                const Item& it = row[size_t(c)];
                if (it.cp && cells) cells->push_back({uint16_t(b.size()), line_row, uint8_t(1 + c), it.wide, it.cp});
                b.push_back(it.tile);
            }
        };
        if (k == 0 && !tall) {
            b.push_back(uint8_t(L)), b.push_back(0x20);
            put_letters(0);
        } else {
            for (uint8_t x : {uint8_t(0x01), uint8_t(0x80), uint8_t(0xb0)}) b.push_back(x);
            if (W > 1) for (uint8_t x : {uint8_t(0x80 + W - 1), uint8_t(0x60), uint8_t(0xb0)}) b.push_back(x);
            b.push_back(0x01), b.push_back(0x80);
            const Item& first = row[0];
            if (first.cp && cells) cells->push_back({uint16_t(b.size()), line_row, 1, first.wide, first.cp});
            b.push_back(first.tile);
            if (L > 1) {
                b.push_back(uint8_t(L - 1)), b.push_back(0x20);
                put_letters(1);
            }
        }
        if (W > L) b.push_back(uint8_t(0x80 + W - L)), b.push_back(0x20), b.push_back(0xb0);
    }
    b.push_back(0x00), b.push_back(0x00);
    return b;
}

bool unseal_jp(const std::vector<uint8_t>& rom) {
    g_jp_have = false;
    if (!jp_sealed::kHave) return false;
    uint8_t f[64 * 8];
    if (!render::rom_text_font(rom, f)) return false;
    const std::vector<uint8_t> key_block(f, f + sizeof f);
    if (seal::tagged_sha1("check:", key_block) != jp_sealed::kKeyCheck) return false;
    const std::vector<uint8_t> plain = seal::unscramble(jp_sealed::kData, sizeof jp_sealed::kData, key_block);
    if (seal::tagged_sha1("check:", plain) != jp_sealed::kCheck || plain.size() < 5 + sizeof g_jp_font || memcmp(plain.data(), "AKJP1", 5) != 0) return false;
    std::memcpy(g_jp_font, &plain[5], sizeof g_jp_font);
    size_t o = 5 + sizeof g_jp_font;
    for (int k = 1; k <= kMessages; k++) {
        if (o + 2 > plain.size()) return false;
        const size_t len = plain[o] | plain[o + 1] << 8;
        o += 2;
        if (o + len > plain.size()) return false;
        g_jp_msg[k].assign(plain.begin() + long(o), plain.begin() + long(o + len));
        o += len;
    }
    g_jp_have = true;
    return true;
}

uint8_t jp_tile(char32_t c) {
    static const char32_t kKata[] = U"アイクサシタテナニハフメラルレロンッャィー";
    static const char32_t kHira[] = U"あいうえおかきくけこさしすせそたちつてとなにぬねのはひふへほまみめもやゆよらるれろわをんっょゃ゛゜り、";
    for (int i = 0; kKata[i]; i++)
        if (kKata[i] == c) return uint8_t(0xAB + i);
    for (int i = 0; kHira[i]; i++)
        if (kHira[i] == c) return uint8_t(0xCC + i);
    return 0;
}

const char* const kRunPrincessJp =
    "ありか゛とう　アレク、　あなたか゛\n"
    "し゛ゃんけんた゛いおうから　みんなを\n"
    "すくってくれました、　このおうかんを\n"
    "あにうえの　イク゛ルさまに　とと゛けて\n"
    "くた゛さい、　イク゛ルさまこそ\n"
    "ラタ゛クシャンの　まことの　おうさまて゛す、";

std::vector<std::vector<Letter>> jp_lines(const std::string& text) {
    std::vector<std::vector<Letter>> lines(1);
    for (size_t i = 0; i < text.size();) {
        const uint32_t c = render::glyph::decode(text, i);
        if (c == '\n') {
            lines.emplace_back();
            continue;
        }
        const uint8_t t = jp_tile(char32_t(c));
        if (t) lines.back().push_back({{0xb0, kJpGlyph | t, false}, c});
        else lines.back().push_back({{0xb0, 0, false}, c});
    }
    return lines;
}

const tr::text kIds[kMessages + 1] = {
    tr::GAME_MSG_SHOP_WELCOME, tr::GAME_MSG_SHOP_WELCOME, tr::GAME_MSG_SHOP_SHORT, tr::GAME_MSG_SHOP_THANKS,
    tr::GAME_MSG_STONE_HEAD, tr::GAME_MSG_SCISSORS_HEAD, tr::GAME_MSG_PAPER_HEAD, tr::GAME_MSG_JANKEN_RULES,
    tr::GAME_MSG_ROUND_LOST, tr::GAME_MSG_ROUND_WON, tr::GAME_MSG_ROUND_TIE, tr::GAME_MSG_BOSS_FIGHT,
    tr::GAME_MSG_JANKEN_GREAT, tr::GAME_MSG_SAINT_NURARI, tr::GAME_MSG_VILLAGE_ELDER, tr::GAME_MSG_EGLE,
    tr::GAME_MSG_KING_HIGH_STONE, tr::GAME_MSG_KING_NO_LETTER, tr::GAME_MSG_PRINCESS_LORA, tr::GAME_MSG_PRINCESS_LORA,
    tr::GAME_MSG_PRINCESS_LORA, tr::GAME_MSG_BATTLE_LOST, tr::GAME_MSG_SOLD_OUT};

bool english(tr::lang l) { return l == tr::lang::en || l == tr::lang::pseudo; }

std::string text_for(int k, tr::lang l) {
    if (k < 1 || k > kMessages) return "";
    if (g_run && k == 20) return tr::get(tr::GAME_MSG_RUN_PRINCESS, english(l) ? tr::lang::en : l);
    return english(l) ? "" : tr::get(kIds[k], l);
}

void update_patch() { engine::set_patch("msgtext", !g_area.empty() && (g_on || g_run || g_dirty)); }

void put_back(sms::Machine& m) {
    if (!g_dirty || g_area.empty() || g_area_at + g_area.size() > m.rom.size()) return;
    std::copy(g_area.begin(), g_area.end(), m.rom.begin() + long(g_area_at));
    std::copy(g_ptrs.begin(), g_ptrs.end(), m.rom.begin() + long(sym::rom_textPointers));
    g_dirty = false, g_inst_k = 0;
    update_patch();
}

std::vector<uint8_t> jp_original(int k, std::vector<Cell>* cells, int* cols, int* rows) {
    std::vector<uint8_t> b = g_jp_msg[k];
    struct At { int x, y; size_t off; uint8_t tile; };
    std::vector<At> at;
    int x = 0, y = 0;
    bool first = true;
    for (size_t i = 0; i + 1 < b.size();) {
        const uint8_t c = b[i], w = b[i + 1];
        if (!(w & 0xe0)) break;
        const int dx = w == 0x20 ? 1 : w == 0x60 ? -1 : 0, dy = w == 0x80 ? 1 : w == 0xc0 ? -1 : 0;
        const int n = c & 0x7f;
        for (int j = first ? 1 : 0; j < n; j++) {
            x += dx, y += dy;
            const size_t off = (c & 0x80) ? i + 2 : i + 2 + size_t(j);
            if (off < b.size()) at.push_back({x, y, (c & 0x80) ? i : off, b[off]});
        }
        first = false;
        i += (c & 0x80) ? 3 : 2 + size_t(n);
    }
    if (at.empty()) return {};
    const int ox = at[0].x, oy = at[0].y;
    int mx = 0, my = 0;
    for (const At& a : at) {
        if (a.x < ox || a.y < oy) return {};
        mx = std::max(mx, a.x - ox), my = std::max(my, a.y - oy);
    }
    if (mx > 255 || my > 255) return {};
    for (const At& a : at)
        if (a.tile < 0xab) return {};
    cells->clear();
    for (const At& a : at)
        if (a.tile >= 0xab && a.tile < 0xff)
            cells->push_back({uint16_t(a.off), uint8_t(a.y - oy), uint8_t(a.x - ox), false, kJpGlyph | a.tile});
    for (size_t i = 0; i + 1 < b.size();) {
        const uint8_t c = b[i], w = b[i + 1];
        if (!(w & 0xe0)) break;
        if (c & 0x80) {
            if (i + 2 < b.size()) b[i + 2] = 0xb0;
            i += 3;
        }
        else {
            for (int j = 0; j < (c & 0x7f) && i + 2 + size_t(j) < b.size(); j++) b[i + 2 + size_t(j)] = 0xb0;
            i += 2 + size_t(c & 0x7f);
        }
    }
    *cols = mx + 1, *rows = my + 1;
    return b;
}

bool install(sms::Machine& m, int k, tr::lang l) {
    const bool jp_lang = l == tr::lang::ja && g_jp_have && k >= 1 && k <= kMessages;
    const bool jp_run = jp_lang && g_run && k == 20;
    const bool jp = jp_lang && !jp_run && !g_jp_msg[k].empty();
    const std::string t = jp || jp_run ? std::string() : text_for(k, l);
    g_k = 0, g_origin = -1;
    if ((!jp && !jp_run && t.empty()) || g_area.empty()) {
        put_back(m);
        return false;
    }
    const size_t tp = size_t(sym::rom_textPointers) + 2 * size_t(k - 1);
    if (g_dirty && g_inst_k == k && g_inst_lang == l && g_inst_run == g_run && g_area_at + g_inst_bytes.size() <= m.rom.size() &&
        std::equal(g_inst_bytes.begin(), g_inst_bytes.end(), m.rom.begin() + long(g_area_at)) &&
        (m.rom[tp] | m.rom[tp + 1] << 8) == g_data) {
        g_k = k;
        g_off_frames = 0;
        return true;
    }
    std::vector<Cell> cells;
    int cols = 0, rows = 0;
    const std::vector<uint8_t> b = jp_run ? encode(jp_lines(kRunPrincessJp), &cells, &cols, &rows)
                                   : jp     ? jp_original(k, &cells, &cols, &rows)
                                            : encode(wrap(t), &cells, &cols, &rows);
    if (b.empty()) {
        put_back(m);
        return false;
    }
    if (b.size() > g_area.size() || g_area_at + b.size() > m.rom.size()) {
        put_back(m);
        return false;
    }
    std::copy(b.begin(), b.end(), m.rom.begin() + long(g_area_at));
    g_data = uint16_t(0x8000 + (g_area_at & 0x3fff));
    m.rom[tp] = uint8_t(g_data & 0xff), m.rom[tp + 1] = uint8_t(g_data >> 8);
    g_dirty = true;
    g_k = k;
    g_cells = std::move(cells);
    g_cols = cols, g_rows = rows;
    g_inst_k = k, g_inst_lang = l, g_inst_run = g_run, g_inst_bytes = b;
    g_off_frames = 0;
    update_patch();
    return true;
}

}

void apply(const std::vector<uint8_t>& pristine) {
    g_area.clear(), g_ptrs.clear();
    g_dirty = false, g_inst_k = 0;
    reset();
    const size_t tp = size_t(sym::rom_textPointers);
    if (tp + 2 * kMessages <= pristine.size()) {
        size_t lo = ~size_t(0), hi = 0, sum = 0;
        std::vector<size_t> seen;
        for (int k = 0; k < kMessages; k++) {
            const size_t a = size_t(7) * 0x4000 + ((pristine[tp + 2 * size_t(k)] | pristine[tp + 2 * size_t(k) + 1] << 8) & 0x3fff);
            size_t i = a;
            while (i + 1 < pristine.size() && i < a + 1024) {
                const uint8_t c = pristine[i], w = pristine[i + 1];
                if (!(w & 0xe0)) {
                    i += 2;
                    break;
                }
                i += (c & 0x80) ? 3 : 2 + c;
            }
            lo = std::min(lo, a), hi = std::max(hi, i);
            if (std::find(seen.begin(), seen.end(), a) == seen.end()) seen.push_back(a), sum += i - a;
        }
        if (lo < hi && hi <= pristine.size() && hi - lo == sum) {
            g_area_at = lo;
            g_area.assign(pristine.begin() + long(lo), pristine.begin() + long(hi));
            g_ptrs.assign(pristine.begin() + long(tp), pristine.begin() + long(tp + 2 * kMessages));
        }
    }
    unseal_jp(pristine);
    if (getenv("AK_MSG_RUN")) g_run = true;
    language_changed();
}

static bool g_hold_english = false;
void hold_english(bool on) {
    g_hold_english = on;
    language_changed();
}

void language_changed() {
    const tr::lang l = tr::current();
    g_on = !english(l) && !g_hold_english;
    update_patch();
}

void set_run(bool on) {
    g_run = on;
    update_patch();
}

std::vector<std::string> lines_of(const std::string& text, int cells) {
    std::vector<std::string> out;
    for (const auto& line : wrap(text, false, cells)) {
        std::string s;
        for (const Letter& l : line) {
            uint32_t c = l.item.cp ? l.item.cp : uint32_t(l.item.tile - 0x90);
            if (c < 0x80) s += char(c);
            else if (c < 0x800) s += char(0xc0 | (c >> 6)), s += char(0x80 | (c & 0x3f));
            else if (c < 0x10000) s += char(0xe0 | (c >> 12)), s += char(0x80 | ((c >> 6) & 0x3f)), s += char(0x80 | (c & 0x3f));
            else s += char(0xf0 | (c >> 18)), s += char(0x80 | ((c >> 12) & 0x3f)), s += char(0x80 | ((c >> 6) & 0x3f)), s += char(0x80 | (c & 0x3f));
        }
        out.push_back(s);
    }
    return out;
}

std::vector<uint8_t> encode_text(const std::string& text) { return encode(wrap(text), nullptr); }

std::vector<std::vector<Typed>> wrap_lines(const std::string& text, int cells) {
    std::vector<std::vector<Typed>> out;
    for (const auto& line : wrap(text, false, cells)) {
        out.emplace_back();
        for (const Letter& l : line) out.back().push_back({l.item.tile, l.item.cp, l.item.wide});
    }
    return out;
}

void opening(sms::Machine& m, int k) {
    const int slot = k;
    if (const char* e = getenv("AK_MSG_AS")) k = atoi(e);
    install(m, k, tr::current());
    if (g_k && slot != k && slot >= 1 && slot <= kMessages) {
        const size_t tp = size_t(sym::rom_textPointers) + 2 * size_t(slot - 1);
        m.rom[tp] = uint8_t(g_data & 0xff), m.rom[tp + 1] = uint8_t(g_data >> 8);
    }
    if (getenv("AK_MSG_DEBUG")) fprintf(stderr, "msgtext: frame %u: message %d opens: %s, %zu letters drawn over\n", unsigned(m.frame_count), k, g_k ? "its words written" : "the game's own", g_k ? g_cells.size() : size_t(0));
}

void wrote(uint16_t vram_addr) {
    if (g_k && g_origin < 0) g_origin = vram_addr & 0x3fff;
}

static thread_local const Shown* t_shown_override = nullptr;
void set_shown_override(const Shown* s) { t_shown_override = s; }

Shown shown() {
    if (t_shown_override) return *t_shown_override;
    Shown s;
    s.on = g_k > 0 && g_origin >= 0;
    s.origin = uint16_t(g_origin < 0 ? 0 : g_origin);
    s.data = g_data;
    s.cells = &g_cells;
    s.cols = uint8_t(g_cols), s.rows = uint8_t(g_rows);
    return s;
}

void snapshot_tail(uint8_t out[kTail]) {
    out[0] = uint8_t(g_k);
    out[1] = uint8_t(g_origin < 0 ? 0xff : g_origin & 0xff);
    out[2] = uint8_t(g_origin < 0 ? 0xff : g_origin >> 8);
    out[3] = uint8_t(g_k ? int(g_inst_lang) + 1 : 0);
}

void restore_tail(sms::Machine& m, const uint8_t* in, size_t n) {
    if (!in[0]) {
        put_back(m);
        g_k = 0, g_origin = -1;
        return;
    }
    const tr::lang l = n >= 4 && in[3] && in[3] <= tr::REAL_LANGS ? tr::lang(in[3] - 1) : tr::current();
    if (install(m, in[0], l)) g_origin = in[1] == 0xff && in[2] == 0xff ? -1 : in[1] | in[2] << 8;
}

void reset() { g_k = 0, g_origin = -1, g_off_frames = 0; }

void rom_copied(sms::Machine& m) {
    const bool open = g_k > 0;
    const int k = g_k, origin = g_origin;
    const tr::lang l = g_inst_lang;
    g_dirty = false, g_inst_k = 0;
    if (open && install(m, k, l)) g_origin = origin;
    update_patch();
}

void frame(const sms::Machine& m) {
    if (!g_k) return;
    if ((m.ram[sym::v_gameState & 0x1fff] & 0x0f) == 7) g_off_frames = 0;
    else if (++g_off_frames > 4) g_k = 0, g_origin = -1;
}

const uint8_t* jp_glyph(uint32_t cp) {
    if ((cp & 0xFFF00) != kJpGlyph) return nullptr;
    const int t = int(cp & 0xff);
    return g_jp_have && t >= 0xab && t <= 0xff ? g_jp_font[t - 0xab] : nullptr;
}


}
