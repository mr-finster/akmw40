#include "menu.h"
#include "arena.h"
#include "icons.h"
#include "text.h"
#include "../render/glyphs.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

void Menu::key(Key k) {
    if (items.empty()) return;
    const int n = int(items.size());
    MenuItem& it = items[sel];
    blink_ = 0;
    switch (k) {
    case Up: sel = (sel + n - 1) % n; break;
    case Down: sel = (sel + 1) % n; break;
    case Left:
        if (it.change) it.change(-1);
        break;
    case Right:
        if (it.change) it.change(1);
        break;
    case Select:
        if (it.action) it.action();
        else if (it.change) it.change(1);
        break;
    case Back: open = false; break;
    case TabPrev:
    case TabNext:
        if (!tabs.empty()) tab = (tab + (k == TabNext ? 1 : int(tabs.size()) - 1)) % int(tabs.size());
        break;
    }
}

namespace {
constexpr uint32_t kBlack = 0x000000ff, kWhite = 0xffffffff, kGrey = 0xaaaaaaff, kDim = 0x555555ff, kYellow = 0xffff55ff,
                   kCyan = 0x55ffffff, kRed = 0xaa0000ff, kRedHi = 0xff5555ff, kBlue = 0x0055aaff;

float icon_dot(float k) { return std::max(1.0f, std::floor(k * 2 / 3)); }

template <class Width>
std::vector<std::string> wrap_line(const std::string& s, float room, Width tw);

static std::vector<std::string> foot_lines(const std::string& text, float room, float k) {
    std::vector<std::string> segs;
    std::string cur;
    int spaces = 0;
    for (char c : text + "  ") {
        if (c == ' ') {
            spaces++;
            continue;
        }
        if (spaces >= 2 && !cur.empty()) segs.push_back(cur), cur.clear();
        else if (spaces == 1 && !cur.empty()) cur += ' ';
        spaces = 0;
        cur += c;
    }
    if (!cur.empty()) segs.push_back(cur);
    std::vector<std::string> lines;
    for (const std::string& sg : segs) {
        const std::string joined = lines.empty() ? sg : lines.back() + "  " + sg;
        if (!lines.empty() && render::Renderer::text_width(joined, k) - k <= room) lines.back() = joined;
        else lines.push_back(sg);
    }
    static const bool old = [] { const char* e = std::getenv("AK_FOOT_WRAP_OLD"); return e && *e == '1'; }();
    if (old) return lines;
    std::vector<std::string> out;
    auto tw = [&](const std::string& t) { return render::Renderer::text_width(t, k) - k; };
    for (const std::string& l : lines) {
        if (tw(l) <= room) {
            out.push_back(l);
            continue;
        }
        std::string kept = l;
        for (size_t i = 0, depth = 0; i < kept.size(); i++) {
            if (kept[i] == '(') depth++;
            else if (kept[i] == ')' && depth > 0) depth--;
            else if (kept[i] == ' ' && depth > 0) kept[i] = '\x01';
        }
        auto spaced = [](std::string t) {
            std::replace(t.begin(), t.end(), '\x01', ' ');
            return t;
        };
        auto wrap = [&](float r) { return wrap_line(kept, r, [&](const std::string& t) { return tw(spaced(t)); }); };
        std::vector<std::string> best = wrap(room);
        static const bool even_old = [] { const char* e = std::getenv("AK_FOOT_EVEN_OLD"); return e && *e == '1'; }();
        if (!even_old && best.size() > 1) {
            float lo = 0, hi = room;
            while (hi - lo > 1) {
                const float mid = std::floor((lo + hi) / 2);
                if (wrap(mid).size() <= best.size()) hi = mid;
                else lo = mid;
            }
            best = wrap(hi);
        }
        for (const std::string& p : best) out.push_back(spaced(p));
    }
    return out;
}
static float foot_pitch() { return tr::cjk() ? 14 : 10; }
static float foot_height(const std::vector<std::string>& lines, float k) {
    return lines.empty() ? 0.f : 18 * k + float(lines.size() - 1) * foot_pitch() * k;
}
static void draw_foot(render::Renderer& r, int w, int h, float x, float bw, float bottom, float k, const std::vector<std::string>& lines) {
    if (lines.empty()) return;
    const float pitch = foot_pitch() * k;
    const float fy = bottom - 13 * k - float(lines.size() - 1) * pitch;
    for (float dx = x + 6 * k; dx < x + bw - 6 * k; dx += 2 * k) r.draw_rect(w, h, dx, fy - 7 * k, k, k, kDim);
    for (size_t i = 0; i < lines.size(); i++) {
        float fk = k;
        while (fk > 1 && render::Renderer::text_width(lines[i], fk) - fk > bw - 12 * k) fk -= 1;
        const float tx = std::round((x + (bw - (render::Renderer::text_width(lines[i], fk) - fk)) / 2) / k) * k;
        r.draw_text(w, h, {tx, fy - 2 * k + float(i) * pitch, fk, kGrey, lines[i]});
    }
}
void draw_icon(render::Renderer& r, int w, int h, float x, float y_text, float k, const uint32_t* px, bool dim = false) {
    if (!px) return;
    const float s = icon_dot(k), y = std::round(y_text + 3.5f * k - 8 * s);
    for (int py = 0; py < 16; py++)
        for (int qx = 0; qx < 16; qx++)
            if (uint32_t c = px[py * 16 + qx]) {
                if (dim) c = (c & 0xffffff00u) | 0x70u;
                r.draw_rect(w, h, x + float(qx) * s, y + float(py) * s, s, s, c);
            }
}

#ifdef __ANDROID__
constexpr float kPixelsPerDot = 300;
#else
constexpr float kPixelsPerDot = 440;
#endif
template <class Layout>
float fit_k(render::Renderer& r, int w, int h, Layout layout) {
    float k = std::max(2.0f, std::floor(float(h) / kPixelsPerDot));
    for (; k > 1; k -= 1) {
        r.measuring = true, r.measured_top = 1e9f, r.measured_bottom = -1e9f, r.measured_need_w = 0;
        layout(k);
        r.measuring = false;
        if (r.measured_bottom - r.measured_top <= float(h) && r.measured_need_w <= float(w)) break;
    }
    r.measuring = false;
    return k;
}

template <class Width>
std::vector<std::string> wrap_line(const std::string& s, float room, Width tw) {
    auto breaks = [](uint32_t c) {
        return (c >= 0x2E80 && c <= 0x9FFF && !(c >= 0x3130 && c <= 0x318F)) || (c >= 0xF900 && c <= 0xFAFF) ||
               (c >= 0xFF00 && c <= 0xFFEF);
    };
    auto closing = [](uint32_t c) {
        static const uint32_t marks[] = {0x3001, 0x3002, 0xFF0C, 0xFF0E, 0x30FB, 0xFF1A, 0xFF1B, 0xFF1F, 0xFF01, 0xFF09,
                                         0x300D, 0x300F, 0x3011, 0x3015, 0x30FC, 0x2026, 0xFF5E, 0x3005, 0xFF63,
                                         0x3041, 0x3043, 0x3045, 0x3047, 0x3049, 0x3063, 0x3083, 0x3085, 0x3087, 0x308E,
                                         0x30A1, 0x30A3, 0x30A5, 0x30A7, 0x30A9, 0x30C3, 0x30E3, 0x30E5, 0x30E7, 0x30EE};
        return std::find(std::begin(marks), std::end(marks), c) != std::end(marks);
    };
    auto opening = [](uint32_t c) { return c == 0xFF08 || c == 0x300C || c == 0x300E || c == 0x3010 || c == 0x3014 || c == 0xFF62; };
    std::vector<std::string> units;
    std::string open_mark;
    bool in_word = false;
    for (size_t i = 0; i < s.size();) {
        const size_t a = i;
        const uint32_t c = render::glyph::decode(s, i);
        const std::string ch = s.substr(a, i - a);
        if (c == ' ') {
            units.push_back(" "), in_word = false;
        } else if (closing(c) && !units.empty() && units.back() != " " && open_mark.empty()) {
            units.back() += ch, in_word = false;
        } else if (opening(c)) {
            open_mark += ch, in_word = false;
        } else if (in_word && !breaks(c)) {
            units.back() += ch;
        } else {
            units.push_back(open_mark + ch), open_mark.clear(), in_word = !breaks(c);
        }
    }
    if (!open_mark.empty()) units.push_back(open_mark);
    auto trimmed = [](std::string t) {
        while (!t.empty() && t.back() == ' ') t.pop_back();
        return t;
    };
    std::vector<std::string> out;
    std::string cur;
    for (const std::string& u : units) {
        if (u == " ") {
            if (!cur.empty()) cur += ' ';
            continue;
        }
        if (cur.empty() || tw(cur + u) <= room) cur += u;
        else out.push_back(trimmed(cur)), cur = u;
        while (tw(cur) > room) {
            size_t fit = 0, slash = 0;
            for (size_t i = 0; i < cur.size();) {
                size_t j = i;
                render::glyph::decode(cur, j);
                if (tw(cur.substr(0, j)) > room) break;
                if (cur[i] == '/' || cur[i] == '\\') slash = j;
                fit = j, i = j;
            }
            if (fit == 0) render::glyph::decode(cur, fit);
            size_t cut = slash > 0 ? slash : fit;
            for (;;) {
                size_t j = cut;
                if (j >= cur.size() || !closing(render::glyph::decode(cur, j))) break;
                size_t b = cut;
                do b--; while (b > 0 && (uint8_t(cur[b]) & 0xC0) == 0x80);
                if (b == 0) break;
                cut = b;
            }
            out.push_back(trimmed(cur.substr(0, cut)));
            cur = cur.substr(cut);
        }
    }
    out.push_back(trimmed(cur));
    return out;
}

}

void Menu::draw(render::Renderer& r, int w, int h) const {
    blink_++;
    pitch_ = 14;
    float k = fit_k(r, w, h, [&](float k) { draw_k(r, w, h, k); });
    if (tight && k < std::max(2.0f, std::floor(float(h) / kPixelsPerDot))) {
        pitch_ = tr::cjk() ? 13 : 12;
        const float k12 = fit_k(r, w, h, [&](float k) { draw_k(r, w, h, k); });
        if (k12 > k) k = k12;
        else pitch_ = 14;
    }
    draw_k(r, w, h, k);
}

void Menu::draw_k(render::Renderer& r, int w, int h, float k) const {
    auto R = [&](float x, float y, float ww, float hh, uint32_t c) { r.draw_rect(w, h, x, y, ww, hh, c); };
    auto T = [&](float x, float y, uint32_t c, const std::string& s, float size) { r.draw_text(w, h, {x, y, size, c, s}); };
    auto tw = [&](const std::string& s, float size) { return render::Renderer::text_width(s, size) - size; };
    auto arrow = [&](float x, float y, int dir, uint32_t c) {
        for (int j = 0; j < 4; j++) {
            const float cx = dir > 0 ? x - float(4 - j) * k : x + float(3 - j) * k;
            R(cx, y + float(j) * k, k, float(7 - 2 * j) * k, c);
        }
    };
    const float lh = float(pitch_) * k, pad = 12 * k;
    std::vector<std::string> labels;
    float lab = 0, val = 0;
    for (const MenuItem& it : items) {
        std::string l = it.label;
        if (l.size() > 3 && l.compare(l.size() - 3, 3, "  >") == 0) l.resize(l.size() - 3);
        labels.push_back(l);
        lab = std::max(lab, render::glyph::text_cols(l));
        if (it.value) val = std::max(val, render::glyph::text_cols(it.value()));
    }
    std::vector<const uint32_t*> ic;
    bool any_icon = false;
    for (size_t i = 0; i < labels.size(); i++)
        ic.push_back(icons ? icons::get(items[i].icon >= 0 ? items[i].icon : icons::for_label(labels[i])) : nullptr), any_icon |= ic.back() != nullptr;
    const float icon_w = any_icon ? std::round(16 * icon_dot(k) + 5 * k) : 0;
    float tabs_w = 0;
    for (const std::string& t : tabs) tabs_w += tw(t, k) + 24 * k;
    std::vector<std::string> parts;
    float text_w = 0;
    for (size_t a = 0; !text.empty() && a <= text.size();) {
        const size_t b = std::min(text.find('\n', a), text.size());
        parts.push_back(text.substr(a, b - a));
        text_w = std::max(text_w, tw(parts.back(), k));
        a = b + 1;
    }
    const float text_cap = std::min(text_room > 0 ? text_room * k : float(w), float(w) - 4 * k - 2 * pad - 8 * k);
    float inner = std::max({(lab + (val > 0 ? val + 6 : 3)) * 9 * k + icon_w, tw(title, k) + 16 * k, 205 * k, tabs_w,
                            std::min(text_w, text_cap)});
    static const bool foot_old = [] { const char* e = std::getenv("AK_MENU_FOOT_OLD"); return e && *e == '1'; }();
    if (!foot_old && !footer.empty()) {
        const std::vector<std::string> one = foot_lines(footer, 1e9f, k);
        const float need = std::ceil(tw(one[0], k) - 20 * k);
        if (one.size() == 1 && need > inner && need <= std::min(inner * 1.25f, float(w) - 4 * k - 2 * pad - 8 * k)) inner = need;
    }
    r.need_width(std::round(std::max((lab + (val > 0 ? val + 6 : 3)) * 9 * k + icon_w, tw(title, k) + 16 * k) + 2 * pad + 8 * k) + 4 * k);
    const float bw = std::min(float(w) - 4 * k, std::round(inner + 2 * pad + 8 * k));
    std::vector<std::string> body;
    const float room = bw - 2 * pad - 8 * k;
    for (const std::string& pt : parts)
        for (std::string& l : wrap_line(pt, room, [&](const std::string& t) { return tw(t, k); })) body.push_back(std::move(l));
    const float text_pitch = (tr::cjk() ? 14 : 11) * k;
    std::vector<float> body_y;
    float text_h = 0;
    for (const std::string& b : body) body_y.push_back(text_h), text_h += b.empty() ? std::round(text_pitch / 2 / k) * k : text_pitch;
    if (!body.empty()) text_h += 6 * k;
    const float title_h = 16 * k;
    const std::vector<std::string> flines = foot_lines(footer, bw - 12 * k, k);
    const float foot_h = foot_height(flines, k);
    const float tabs_h = tabs.empty() ? 0.f : 18 * k;
    const float bh = std::round(5 * k + title_h + tabs_h + 8 * k + text_h + float(items.size()) * lh + foot_h + pad);
    const float x = std::round((float(w) - bw) / 2 / k) * k, y = std::max(0.0f, std::round((float(h) - bh) / 2 / k) * k);
    R(0, 0, float(w), float(h), 0x000000b0);
    R(x + k, y, bw - 2 * k, bh, kWhite);
    R(x, y + k, bw, bh - 2 * k, kWhite);
    R(x + k, y + k, bw - 2 * k, bh - 2 * k, kBlack);
    R(x + 2 * k, y + 2 * k, bw - 4 * k, bh - 4 * k, kBlue);
    R(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, kBlack);
    const float tx0 = x + 5 * k, tw0 = bw - 10 * k, ty0 = y + 5 * k;
    R(tx0, ty0, tw0, title_h, kRed);
    R(tx0, ty0, tw0, k, kRedHi);
    const float tl = std::round((x + (bw - tw(title, k)) / 2) / k) * k, tt = ty0 + 4 * k;
    T(tl + k, tt + k, kBlack, title, k);
    T(tl, tt, kWhite, title, k);
    if (!tabs.empty()) {
        const int n = int(tabs.size());
        const float ty = ty0 + title_h + 4 * k, th = 13 * k, gap = 3 * k;
        const float cw = std::floor((tw0 - gap * float(n - 1)) / float(n) / k) * k;
        const int mark = tab_marked ? tab_marked() : -1;
        for (int t = 0; t < n; t++) {
            const float cx = tx0 + float(t) * (cw + gap);
            const bool shown = t == tab;
            R(cx, ty, cw, th, shown ? kCyan : kDim);
            R(cx + k, ty + k, cw - 2 * k, th - (shown ? k : 2 * k), shown ? 0x0000aaff : kBlack);
            const float pip = t == mark ? 7 * k : 0;
            const float lx0 = std::round((cx + (cw - tw(tabs[t], k) - pip) / 2) / k) * k;
            if (t == mark) R(lx0, ty + 5 * k, 4 * k, 4 * k, kYellow);
            T(lx0 + pip, ty + 3 * k, shown ? kYellow : kGrey, tabs[t], k);
        }
    }
    for (size_t i = 0; i < body.size(); i++)
        T(std::round((x + (bw - tw(body[i], k)) / 2) / k) * k, y + 5 * k + title_h + tabs_h + 8 * k + body_y[i], kWhite, body[i], k);
    const float lx = x + pad + 8 * k, rx = x + bw - pad;
    const bool on_blink = (blink_ / 20) % 3 != 2;
    if (!r.measuring) boxes_.clear();
    for (size_t i = 0; i < items.size(); i++) {
        const float iy = y + 5 * k + title_h + tabs_h + 8 * k + text_h + float(i) * lh;
        const bool on = int(i) == int(sel);
        const bool page = items[i].label.size() > 3 && items[i].label.compare(items[i].label.size() - 3, 3, "  >") == 0;
        const float cx = centre ? std::round((x + (bw - tw(labels[i], k) - icon_w) / 2) / k) * k : lx;
        if (!r.measuring) boxes_.push_back({x + 5 * k, iy - 3 * k, bw - 10 * k, lh});
        if (on) {
            R(x + 5 * k, iy - 3 * k, bw - 10 * k, lh, 0x0000aa80);
            if (on_blink) arrow(centre ? cx - 4 * k : x + pad + 2 * k, iy, 1, kYellow);
        }
        draw_icon(r, w, h, cx, iy, k, ic[i]);
        T(cx + icon_w, iy, on ? kYellow : kWhite, labels[i], k);
        if (items[i].value) {
            const std::string v = items[i].value();
            const uint32_t* vic = items[i].value_icon ? items[i].value_icon() : nullptr;
            const float viw = vic ? std::round(16 * icon_dot(k) + 4 * k) : 0;
            const float vx = rx - 7 * k - tw(v, k);
            draw_icon(r, w, h, vx - viw, iy, k, vic);
            if (on) {
                T(vx, iy, kCyan, v, k);
                arrow(vx - viw - 7 * k, iy, -1, kCyan);
                arrow(rx, iy, 1, kCyan);
            } else {
                T(vx, iy, kGrey, v, k);
            }
        } else if (page) {
            arrow(rx, iy, 1, on ? kYellow : kDim);
        }
    }
    draw_foot(r, w, h, x, bw, y + bh, k, flines);
}

int Menu::item_at(float px, float py) const {
    for (size_t i = 0; i < boxes_.size() && i < items.size(); i++) {
        const auto& b = boxes_[i];
        if (px >= b[0] && px < b[0] + b[2] && py >= b[1] && py < b[1] + b[3]) return int(i);
    }
    return -1;
}

int Lobby::people() const {
    int n = 0;
    for (int d : dev) n += d >= 0;
    return n;
}

int Lobby::place_of(int d) const {
    for (int i = 0; i < 4; i++)
        if (dev[i] == d) return i;
    return -1;
}

int Lobby::join(int d) {
    if (place_of(d) >= 0) return place_of(d);
    for (int i = 0; i < 4; i++)
        if (dev[i] < 0) {
            dev[i] = d;
            bots = std::min(bots, free_places());
            return i;
        }
    return -1;
}

void Lobby::leave(int d) {
    const int i = place_of(d);
    if (i >= 0) dev[i] = -1;
}

void Lobby::draw(render::Renderer& r, int w, int h) const {
    blink_++;
    draw_k(r, w, h, fit_k(r, w, h, [&](float k) { draw_k(r, w, h, k); }));
}

void Lobby::draw_k(render::Renderer& r, int w, int h, float k) const {
    auto R = [&](float x, float y, float ww, float hh, uint32_t c) { r.draw_rect(w, h, x, y, ww, hh, c); };
    auto T = [&](float x, float y, uint32_t c, const std::string& s) { r.draw_text(w, h, {x, y, k, c, s}); };
    auto tw = [&](const std::string& s) { return render::Renderer::text_width(s, k) - k; };
    auto arrow = [&](float x, float y, int dir, uint32_t c) {
        for (int j = 0; j < 4; j++) {
            const float cx = dir > 0 ? x - float(4 - j) * k : x + float(3 - j) * k;
            R(cx, y + float(j) * k, k, float(7 - 2 * j) * k, c);
        }
    };
    const bool cjk_cards = tr::cjk();
    const float card_h = (cjk_cards ? 54 : 52) * k, gap = 6 * k, lh = (cjk_cards ? 14 : 12) * k;
    float card_w = 64 * k;
    {
        std::vector<std::string> lines = {tr::KEYS, tr::READY, tr::PRESS, "CPU", tr::fill(tr::OUT_KEY, {{"key", tr::BACK}})};
        for (const Dev& d : devs) {
            lines.push_back(tr::fill(tr::PAD_N, {{"n", std::to_string(d.dev)}}));
            lines.push_back(tr::fill(tr::OUT_KEY, {{"key", d.back}}));
            lines.push_back(d.join);
        }
        for (const std::string& s : lines) card_w = std::max(card_w, std::ceil((render::Renderer::text_width(s, k) - k) / k + 6) * k);
        r.need_width(4 * std::max(64 * k, card_w) + 3 * gap + 24 * k + 4 * k);
        card_w = std::max(64 * k, std::min(card_w, std::floor((float(w) - 28 * k - 3 * gap) / 4 / k) * k));
    }
    const float bw = std::min(float(w) - 4 * k, 4 * card_w + 3 * gap + 24 * k);
    const float title_h = 16 * k;
    auto names_of = [&](std::string Dev::*f) {
        std::string s;
        std::vector<std::string> seen;
        for (const Dev& d : devs)
            if (std::find(seen.begin(), seen.end(), d.*f) == seen.end()) seen.push_back(d.*f), s += (s.empty() ? "" : "/") + d.*f;
        return s;
    };
    const std::string a = tr::fill(tr::ARENA_KEYS_JOIN, {{"keys", names_of(&Dev::join)}, {"back", names_of(&Dev::back)}}),
                      b = tr::fill(tr::ARENA_KEYS_GO, {{"keys", names_of(&Dev::start)}});
    const std::vector<std::string> flines = foot_lines(a + "  " + b, bw - 12 * k, k);
    const float act_gap = 10 * k, pair_gap = 6 * k;
    const float bh = 5 * k + title_h + 10 * k + card_h + 12 * k + float(kRows) * lh + act_gap + pair_gap + 4 * k + foot_height(flines, k);
    const float x = std::round((float(w) - bw) / 2 / k) * k, y = std::max(0.0f, std::round((float(h) - bh) / 2 / k) * k);
    R(0, 0, float(w), float(h), 0x000000ff);
    R(x + k, y, bw - 2 * k, bh, kWhite);
    R(x, y + k, bw, bh - 2 * k, kWhite);
    R(x + k, y + k, bw - 2 * k, bh - 2 * k, kBlack);
    R(x + 2 * k, y + 2 * k, bw - 4 * k, bh - 4 * k, kBlue);
    R(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, kBlack);
    const std::string title = tr::MODE_ARENA;
    R(x + 5 * k, y + 5 * k, bw - 10 * k, title_h, kRed);
    R(x + 5 * k, y + 5 * k, bw - 10 * k, k, kRedHi);
    const float tl = std::round((x + (bw - tw(title)) / 2) / k) * k;
    T(tl + k, y + 9 * k + k, kBlack, title);
    T(tl, y + 9 * k, kWhite, title);
    static const uint32_t col[4] = {0xff5555ff, 0x55aaffff, 0x55ff55ff, 0xffff55ff};
    static const uint32_t dark[4] = {0x550000ff, 0x002a55ff, 0x005500ff, 0x555500ff};
    const float cy = y + 5 * k + title_h + 10 * k;
    const float cx0 = x + (bw - (4 * card_w + 3 * gap)) / 2;
    int cpu_left = bots;
    const bool on_blink = (blink_ / 20) % 3 != 2;
    for (int i = 0; i < 4; i++) {
        const float cx = std::round((cx0 + float(i) * (card_w + gap)) / k) * k;
        const bool person = dev[i] >= 0, cpu = !person && cpu_left > 0;
        if (cpu) cpu_left--;
        const uint32_t c = person ? col[i] : cpu ? kGrey : kDim;
        R(cx, cy, card_w, card_h, c);
        R(cx + k, cy + k, card_w - 2 * k, card_h - 2 * k, person ? dark[i] : kBlack);
        R(cx + k, cy + k, card_w - 2 * k, 11 * k, c);
        static const int side[4][4] = {{0, 0, 1, 1}, {0, 1, 0, 1}, {0, 1, 1, 0}};
        const std::string name = "P" + std::to_string(i + 1) + (teams ? std::string(" ") + char('A' + side[teams - 1][i]) : "");
        T(cx + (card_w - tw(name)) / 2, cy + 3 * k, kBlack, name);
        auto mid = [&](const std::string& s, float yy, uint32_t cc) {
            if (cjk_cards) {
                const int row = int(std::lround((yy - cy) / k));
                yy = cy + float(row == 18 ? 16 : row == 30 ? 29 : row) * k;
            }
            float sk = k;
            while (sk > 1 && render::Renderer::text_width(s, sk) - sk > card_w - 6 * k) sk -= 1;
            const float ww = render::Renderer::text_width(s, sk) - sk;
            r.draw_text(w, h, {std::round(cx + (card_w - ww) / 2), yy + (k - sk) * 3.5f, sk, cc, s});
        };
        if (person) {
            std::string back = tr::BACK;
            for (const Dev& d : devs)
                if (d.dev == dev[i]) back = d.back;
            mid(dev[i] == 0 ? std::string(tr::KEYS) : tr::fill(tr::PAD_N, {{"n", std::to_string(dev[i])}}), cy + 18 * k, kWhite);
            mid(tr::READY, cy + 30 * k, col[i]);
            if (i > 0) mid(tr::fill(tr::OUT_KEY, {{"key", back}}), cy + 42 * k, kGrey);
        } else if (cpu) {
            mid("CPU", cy + 26 * k, kGrey);
        } else if (on_blink) {
            std::vector<const Dev*> free;
            for (const Dev& d : devs)
                if (place_of(d.dev) < 0) free.push_back(&d);
            if (!free.empty()) {
                const Dev& d = *free[size_t(blink_ / 60) % free.size()];
                mid(tr::PRESS, cy + 18 * k, kWhite);
                mid(d.join, cy + 30 * k, kYellow);
                if (devs.size() > 1) mid(d.dev == 0 ? std::string(tr::KEYS) : tr::fill(tr::PAD_N, {{"n", std::to_string(d.dev)}}), cy + 42 * k, kGrey);
            }
        }
    }
    const float ly = cy + card_h + 12 * k, lx = x + 20 * k, rx = x + bw - 12 * k;
    static const char* names[kRows] = {"COMPUTERS", "CPU LEVEL", "MODE", "ENEMIES", "STAGE", "TEAMS", "BEST TO", "START", "BACK"};
    const tr::text shown[kRows] = {tr::COMPUTERS, tr::CPU_LEVEL, tr::MODE, tr::ENEMIES, tr::STAGE, tr::TEAMS, tr::BEST_TO, tr::START, tr::BACK};
    for (int i = 0; i < kRows; i++) {
        const float iy = ly + float(i) * lh + (i >= kStart ? act_gap : 0.f) + (i >= kBack ? pair_gap : 0.f);
        if (i == kStart)
            for (float dx = x + 6 * k; dx < x + bw - 6 * k; dx += 2 * k) R(dx, iy - act_gap / 2 - 3 * k, k, k, kDim);
        const bool on = i == sel;
        if (on) {
            R(x + 5 * k, iy - 3 * k, bw - 10 * k, lh, 0x0000aa80);
            if (on_blink) arrow(x + 14 * k, iy, 1, kYellow);
        }
        const int id = i == kMode ? (time ? icons::kCane : icons::kAlex) : icons::for_label(names[i]);
        draw_icon(r, w, h, lx, iy, k, icons::get(id));
        T(lx + std::round(16 * icon_dot(k) + 5 * k), iy, on ? kYellow : kWhite, shown[i]);
        if (i != kStart && i != kBack) {
            const std::string v = value(i);
            if (on) {
                const float vx = rx - 7 * k - tw(v);
                T(vx, iy, kCyan, v);
                arrow(vx - 7 * k, iy, -1, kCyan);
                arrow(rx, iy, 1, kCyan);
            } else {
                T(rx - 7 * k - tw(v), iy, kGrey, v);
            }
        }
    }
    draw_foot(r, w, h, x, bw, y + bh, k, flines);
}

std::string Lobby::value(int row) const {
    const tr::text kLevels[3] = {tr::V_EASY, tr::V_NORMAL, tr::V_HARD};
    static const char* kTeamNames[4] = {"", "12 V 34", "13 V 24", "14 V 23"};
    switch (row) {
    case kBots: return std::to_string(bots);
    case kLevel: return kLevels[std::clamp(cpu_level, 0, 2)];
    case kMode: return time ? tr::fill(tr::V_TIME_MIN, {{"n", std::to_string(time)}}) : tr::fill(tr::V_LIVES_N, {{"n", std::to_string(lives)}});
    case kEnemies: return enemies ? tr::ON : tr::OFF;
    case kStage: return stage <= 0 ? std::string(tr::V_ANY) : game::arena::Arena::kStageNames[std::clamp(stage, 0, game::arena::Arena::kStages - 1)];
    case kTeams: return teams <= 0 ? std::string(tr::OFF) : kTeamNames[std::clamp(teams, 0, 3)];
    case kTarget: return std::to_string(target);
    default: return "";
    }
}

void Lobby::step_mode(int dir) {
    int idx = lives - 1;
    for (int i = 0; i < 4; i++)
        if (time == kTimes[i]) idx = 9 + i;
    idx = std::clamp(idx + dir, 0, 12);
    if (idx < 9) time = 0, lives = idx + 1;
    else time = kTimes[idx - 9];
}

void RunSetup::step_length(int dir) {
    int i = 0;
    while (i < 4 && kLengths[i] < length) i++;
    length = kLengths[std::clamp(i + dir, 0, 4)];
}

void RunSetup::step_digit(int dir) {
    uint32_t p = 1;
    for (int i = 5; i > digit; i--) p *= 10;
    const int d = int(seed / p % 10);
    const int nd = (d + dir + 10) % 10;
    seed = seed - uint32_t(d) * p + uint32_t(nd) * p;
}

void RunSetup::type(int d) { seed = (seed * 10 + uint32_t(d)) % 1000000; }

void RunSetup::draw(render::Renderer& r, int w, int h) const {
    blink_++;
    draw_k(r, w, h, fit_k(r, w, h, [&](float k) { draw_k(r, w, h, k); }));
}

void RunSetup::draw_k(render::Renderer& r, int w, int h, float k) const {
    auto R = [&](float x, float y, float ww, float hh, uint32_t c) { r.draw_rect(w, h, x, y, ww, hh, c); };
    auto T = [&](float x, float y, uint32_t c, const std::string& s, float size) { r.draw_text(w, h, {x, y, size, c, s}); };
    auto tw = [&](const std::string& s, float size) { return render::Renderer::text_width(s, size) - size; };
    auto arrow = [&](float x, float y, int dir, uint32_t c) {
        for (int j = 0; j < 4; j++) {
            const float cx = dir > 0 ? x - float(4 - j) * k : x + float(3 - j) * k;
            R(cx, y + float(j) * k, k, float(7 - 2 * j) * k, c);
        }
    };
    auto updown = [&](float x, float y, int dir, uint32_t c) {
        for (int j = 0; j < 4; j++) {
            const float wy = dir < 0 ? y + float(j) * k : y + float(3 - j) * k;
            R(x - float(2 * j + 1) * k / 2, wy, float(2 * j + 1) * k, k, c);
        }
    };
    const float lh = 14 * k, seed_h = 34 * k, title_h = 16 * k;
    const float bw = std::min(float(w) - 4 * k, 240 * k);
    r.need_width(244 * k);
    const std::string foot = editing ? tr::RUN_KEYS_DIGIT : sel == kSeed ? tr::RUN_KEYS_SEED : tr::RUN_KEYS;
    const std::vector<std::string> flines = foot_lines(foot, bw - 12 * k, k);
    const float act_gap = 10 * k, pair_gap = 6 * k;
    const float bh = 5 * k + title_h + 8 * k + seed_h + float(kRows - 1) * lh + act_gap + pair_gap + 10 * k + foot_height(flines, k);
    const float x = std::round((float(w) - bw) / 2 / k) * k, y = std::max(0.0f, std::round((float(h) - bh) / 2 / k) * k);
    R(0, 0, float(w), float(h), 0x000000ff);
    R(x + k, y, bw - 2 * k, bh, kWhite);
    R(x, y + k, bw, bh - 2 * k, kWhite);
    R(x + k, y + k, bw - 2 * k, bh - 2 * k, kBlack);
    R(x + 2 * k, y + 2 * k, bw - 4 * k, bh - 4 * k, kBlue);
    R(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, kBlack);
    const std::string title = tr::MODE_MIRACLE_RUN;
    R(x + 5 * k, y + 5 * k, bw - 10 * k, title_h, kRed);
    R(x + 5 * k, y + 5 * k, bw - 10 * k, k, kRedHi);
    const float tl = std::round((x + (bw - tw(title, k)) / 2) / k) * k;
    T(tl + k, y + 10 * k, kBlack, title, k);
    T(tl, y + 9 * k, kWhite, title, k);
    const bool on_blink = (blink_ / 20) % 3 != 2;
    const float sy = y + 5 * k + title_h + 8 * k;
    const bool seed_on = sel == kSeed;
    if (seed_on) {
        R(x + 5 * k, sy - 2 * k, bw - 10 * k, seed_h - 2 * k, 0x0000aa80);
        if (on_blink && !editing) arrow(x + 14 * k, sy + 10 * k, 1, kYellow);
    }
    const float icon_w = std::round(16 * icon_dot(k) + 5 * k);
    draw_icon(r, w, h, x + 20 * k, sy + 10 * k, k, icons::get(icons::kCapA));
    T(x + 20 * k + icon_w, sy + 10 * k, seed_on ? kYellow : kWhite, tr::SEED, k);
    char digits[8];
    snprintf(digits, sizeof digits, "%06u", seed % 1000000);
    const float cw = 20 * k, cx0 = x + bw - 10 * k - 6 * cw;
    for (int i = 0; i < 6; i++) {
        const float cx = cx0 + float(i) * cw;
        const bool cur = editing && i == digit;
        R(cx, sy + 3 * k, cw - 2 * k, 22 * k, cur ? kYellow : seed_on ? kGrey : kDim);
        R(cx + k, sy + 4 * k, cw - 4 * k, 20 * k, cur ? 0x555500ff : kBlack);
        T(cx + (digits[i] == '1' ? 2 * k : k), sy + 7 * k, cur ? kYellow : seed_on ? kCyan : kWhite, std::string(1, digits[i]), 2 * k);
        if (cur && on_blink) {
            updown(cx + cw / 2 - k, sy - k, -1, kYellow);
            updown(cx + cw / 2 - k, sy + 26 * k, 1, kYellow);
        }
    }
    static const char* names[kRows] = {"SEED", "NEW SEED", "STAGES", "LIVES", "START", "BACK"};
    const tr::text shown[kRows] = {tr::SEED, tr::NEW_SEED, tr::STAGES, tr::LIVES, tr::START, tr::BACK};
    const float ly = sy + seed_h, lx = x + 20 * k, rx = x + bw - 12 * k;
    for (int i = 1; i < kRows; i++) {
        const float iy = ly + float(i - 1) * lh + (i >= kStart ? act_gap : 0.f) + (i >= kBack ? pair_gap : 0.f);
        if (i == kStart)
            for (float dx = x + 6 * k; dx < x + bw - 6 * k; dx += 2 * k) R(dx, iy - act_gap / 2 - 3 * k, k, k, kDim);
        const bool on = i == sel;
        if (on) {
            R(x + 5 * k, iy - 3 * k, bw - 10 * k, lh, 0x0000aa80);
            if (on_blink) arrow(x + 14 * k, iy, 1, kYellow);
        }
        draw_icon(r, w, h, lx, iy, k, icons::get(icons::for_label(names[i])));
        T(lx + icon_w, iy, on ? kYellow : kWhite, shown[i], k);
        std::string v;
        if (i == kLength) v = std::to_string(length);
        if (i == kLives) v = std::to_string(lives);
        if (!v.empty()) {
            if (on) {
                const float vx = rx - 7 * k - tw(v, k);
                T(vx, iy, kCyan, v, k);
                arrow(vx - 7 * k, iy, -1, kCyan);
                arrow(rx, iy, 1, kCyan);
            } else {
                T(rx - 7 * k - tw(v, k), iy, kGrey, v, k);
            }
        }
    }
    draw_foot(r, w, h, x, bw, y + bh, k, flines);
}

bool hud_round = false;

static float hud_dot(const render::Renderer& r) {
    const float k = float(r.out_h) / 192.0f * 0.6f;
    return std::max(1.0f, hud_round ? std::floor(k + 0.5f) : std::floor(k));
}

static void draw_end(render::Renderer& r, int w, int h, const render::Frame::Hud& hud) {
    namespace E = render::end_anim;
    const int t = hud.end_age >= 0 ? hud.end_age : 1 << 20;
    const float k = std::max(1.0f, std::min(std::max(2.0f, std::floor(float(r.out_h) / 440.0f)), std::floor(float(r.out_h) / 284.0f)));
    auto R = [&](float x, float y, float ww, float hh, uint32_t c) { r.draw_rect(w, h, x, y, ww, hh, c); };
    auto Rk = [&](float x, float y, float ww, float hh, uint32_t c) {
        R(std::round(x / k) * k, std::round(y / k) * k, ww, hh, c);
    };
    auto tw = [&](const std::string& t) { return render::Renderer::text_width(t, k) - k; };
    auto T = [&](float x, float y, uint32_t c, const std::string& t, bool shadow = false) {
        if (shadow) r.draw_text(w, h, {x + k, y + k, k, kBlack, t});
        r.draw_text(w, h, {x, y, k, c, t});
    };
    auto dim = [](uint32_t c, float f) {
        auto ch = [&](int sh) { return uint32_t(float((c >> sh) & 0xff) * f) << sh; };
        return ch(24) | ch(16) | ch(8) | 0xffu;
    };
    auto rnd = [](uint32_t a) {
        a ^= a >> 16, a *= 0x7feb352du, a ^= a >> 15, a *= 0x846ca68bu, a ^= a >> 16;
        return float(a & 0xffff) / 65535.0f;
    };
    constexpr uint32_t kGold = 0xffd040ffu, kSoft = 0xc0c8d8ffu, kOrange = 0xff8020ffu;
    auto figure = [&](int i, float x, float y, float ps, bool crown_on, float crown_dy, float* crown_cx, float* crown_cy) {
        const uint32_t* pic = hud.portrait[i];
        if (!pic) return;
        for (int yy = 0; yy < 32; yy++)
            for (int xx = 0; xx < 24; xx++)
                if (const uint32_t c = pic[yy * 24 + xx]) R(x + float(xx) * ps, y + float(yy) * ps, ps, ps, c);
        const uint32_t* crown = crown_on ? icons::get(icons::kCrown) : nullptr;
        int top = -1, hx = 0, hn = 0;
        for (int yy = 0; yy < 32 && top < 0; yy++)
            for (int xx = 0; xx < 24; xx++)
                if (pic[yy * 24 + xx]) top = yy;
        if (!crown || top < 0) return;
        for (int yy = top; yy < top + 3 && yy < 32; yy++)
            for (int xx = 0; xx < 24; xx++)
                if (pic[yy * 24 + xx]) hx += xx, hn++;
        int cb = -1, cl = 16, cr = -1;
        for (int yy = 0; yy < 16; yy++)
            for (int xx = 0; xx < 16; xx++)
                if (crown[yy * 16 + xx]) cb = yy, cl = std::min(cl, xx), cr = std::max(cr, xx);
        const float mid = float(hx) / float(std::max(hn, 1)) + 0.5f;
        const float kx = x + std::round(mid - float(cl + cr + 1) / 2) * ps, ky = y + float(top + 1 - cb) * ps + std::round(crown_dy / ps) * ps;
        for (int yy = 0; yy < 16; yy++)
            for (int xx = 0; xx < 16; xx++)
                if (const uint32_t c = crown[yy * 16 + xx]) R(kx + float(xx) * ps, ky + float(yy) * ps, ps, ps, c);
        if (crown_cx) *crown_cx = kx + 8 * ps, *crown_cy = ky + float(cb) * ps / 2;
    };
    auto stars = [&](float cx, float cy, int t0, int n, int life, float speed) {
        const int a = t - t0;
        if (a < 0 || a >= life) return;
        for (int j = 0; j < n; j++) {
            if (a > life - 8 && (a + j) % 2) continue;
            const float ang = 6.2831853f * (float(j) + 0.5f * float(a > 0)) / float(n);
            const float d = float(a) * speed * k * (0.8f + 0.4f * rnd(uint32_t(j * 977 + t0)));
            const float px = cx + std::cos(ang) * d, py = cy + std::sin(ang) * d + 0.03f * k * float(a * a);
            const uint32_t c = a < 5 ? kWhite : a < 14 ? kGold : kOrange;
            const float q = a < 12 ? 2 * k : k;
            Rk(px - q * 1.5f, py - q / 2, 3 * q, q, c);
            Rk(px - q / 2, py - q * 1.5f, q, 3 * q, c);
        }
    };
    std::vector<int> who;
    for (int i = 0; i < 4; i++)
        if (hud.in[i]) who.push_back(i);
    const int n = std::max<int>(1, int(who.size()));
    const int win = hud.end_winner;
    std::vector<uint32_t> cols;
    for (int i : who) cols.push_back(hud.colour[i]);
    cols.push_back(kGold);
    const std::string head = win < 0 ? std::string(tr::MATCH_OVER) : hud.end_head.empty() ? tr::fill(tr::P_WINS, {{"n", std::to_string(win + 1)}}) : hud.end_head;
    const std::string opts[2] = {tr::PLAY_AGAIN, tr::END};
    const float lh = 14 * k, pad = 10 * k, title_h = 16 * k;
    const float cgap = 8 * k, big = 3 * k;
    std::vector<std::string> title_lines[4];
    for (int i : who) {
        std::vector<std::string>& words = title_lines[i];
        std::string wd;
        for (char c : hud.end_title[i] + " ")
            if (c == ' ') {
                if (!wd.empty()) words.push_back(wd), wd.clear();
            } else wd += c;
        if (words.size() > 2) words[1] += " " + words[2], words.resize(2);
    }
    float colw = 76 * k;
    for (int i : who)
        for (const std::string& t2 : title_lines[i]) colw = std::max(colw, std::ceil(tw(t2) / k + 6) * k);
    for (const std::string& t2 : {std::string(tr::WIN_ONE), std::string(tr::WIN_FEW), std::string(tr::WIN_MANY)}) colw = std::max(colw, std::ceil(tw(t2) / k + 6) * k);
    colw = std::max(76 * k, std::min(colw, std::floor((float(r.out_w) - 2 * pad - 8 * k - cgap * float(n - 1)) / float(n) / k) * k));
    const float in_w = colw * float(n) + cgap * float(n - 1);
    const float in_h = 196 * k;
    const float opts_h = 2 * lh;
    const float bw = std::round(std::max(in_w, tw(head) + 24 * k) + 2 * pad + 6 * k);
    const float bh = std::round(5 * k + title_h + pad + in_h + 10 * k + 2 * k + 8 * k + opts_h + 6 * k + 3 * k);
    float shx = 0, shy = 0;
    if (t >= E::kSlam && t < E::kSlam + 6) shx = ((t & 1) ? 2.0f : -2.0f) * k, shy = ((t & 2) ? 1.0f : -1.0f) * k;
    if (t >= E::kCrownLand && t < E::kCrownLand + 8) shx = ((t & 1) ? 3.0f : -3.0f) * k, shy = ((t & 2) ? 2.0f : -2.0f) * k;
    const float x = std::round((float(r.out_x) + (float(r.out_w) - bw) / 2) / k) * k + shx;
    const float y = std::round((float(r.out_y) + std::max(0.0f, (float(r.out_h) - bh) / 2)) / k) * k + shy;
    uint32_t back = 0x000000ffu;
    const uint32_t wcol = win >= 0 ? hud.colour[win] : kGold;
    if (t == E::kSlam || t == E::kCrownLand) back = kWhite;
    else if ((t > E::kSlam && t < E::kSlam + 3) || (t > E::kCrownLand && t < E::kCrownLand + 4)) back = dim(wcol, 0.55f);
    R(float(r.out_x), float(r.out_y), float(r.out_w), float(r.out_h), back);
    if (t >= E::kCrownLand && win >= 0) {
        const float ccx = float(r.out_x) + float(r.out_w) / 2, ccy = float(r.out_y) + float(r.out_h) / 2;
        const float reach = std::hypot(float(r.out_w), float(r.out_h)) / 2;
        const float spin = float(t - E::kCrownLand) * 0.006f;
        const float grow = std::min(1.0f, float(t - E::kCrownLand) / 20.0f);
        for (int ray = 0; ray < 16; ray++) {
            const float ang = spin + 6.2831853f * float(ray) / 16.0f;
            const uint32_t rc = dim(wcol, ray % 2 ? 0.55f : 0.85f);
            const float ca = std::cos(ang), sa = std::sin(ang);
            for (float d = 40 * k; d < reach * grow; d += 3 * k) {
                const float half = d * 0.11f;
                for (float o = -half; o <= half; o += 3 * k) Rk(ccx + ca * d - sa * o, ccy + sa * d + ca * o, 2 * k, 2 * k, rc);
            }
        }
    }
    if (t >= E::kFire0) {
        const int base = E::kFire0 + 6 * E::kFireStep;
        const int last = t < base ? (t - E::kFire0) / E::kFireStep : 6 + (t - base) / 45;
        for (int f = std::max(0, last - 4); f <= last; f++) {
            const int t0 = f < 6 ? E::kFire0 + E::kFireStep * f : base + 45 * (f - 6);
            const int a = t - t0;
            if (a < 0 || a >= 12 + 44) continue;
            const float fx = float(r.out_x) + (0.06f + 0.88f * rnd(uint32_t(f * 7 + 1))) * float(r.out_w);
            const float fy = float(r.out_y) + (0.08f + 0.3f * rnd(uint32_t(f * 7 + 2))) * float(r.out_h);
            const uint32_t fc = cols[size_t(f) % cols.size()];
            if (a < 12) {
                const float u = float(a + 1) / 12.0f;
                const float yy = float(r.out_y + r.out_h) - (float(r.out_y + r.out_h) - fy) * (1 - (1 - u) * (1 - u));
                Rk(fx, yy, 2 * k, 3 * k, kWhite);
                Rk(fx, yy + 4 * k, 2 * k, 2 * k, dim(fc, 0.7f));
                continue;
            }
            const int b = a - 12;
            for (int j = 0; j < 28; j++) {
                if (b > 32 && (b + j) % 2) continue;
                const float ang = 6.2831853f * float(j) / 28.0f;
                const float v = (2.2f + 1.0f * rnd(uint32_t(f * 31 + j))) * k;
                const float px = fx + std::cos(ang) * v * float(b) * (1 - float(b) / 120.0f), py = fy + std::sin(ang) * v * float(b) * (1 - float(b) / 120.0f) + 0.035f * k * float(b * b);
                const float sz = b < 10 ? 4 * k : b < 24 ? 3 * k : 2 * k;
                Rk(px, py, sz, sz, b < 3 ? kWhite : b < 30 ? fc : dim(fc, 0.6f));
            }
        }
    }
    if (t >= E::kCrownLand) {
        const float age = float(t - E::kCrownLand), H = float(r.out_h) + 20 * k;
        for (int p = 0; p < 140; p++) {
            const float sp = (0.5f + rnd(uint32_t(p * 3 + 1))) * 0.8f * k;
            float yy = -10 * k - rnd(uint32_t(p * 3 + 2)) * H + age * sp;
            if (yy < -8 * k) continue;
            yy = std::fmod(yy + 10 * k, H) - 10 * k;
            const float xx = float(r.out_x) + rnd(uint32_t(p * 3)) * float(r.out_w) + std::sin((float(t) + float(p) * 13.0f) * 0.08f) * 3 * k;
            const bool flat = ((t / 6 + p) & 1) != 0;
            Rk(xx, float(r.out_y) + yy, flat ? 4 * k : 2 * k, flat ? 2 * k : 4 * k, cols[size_t(p) % cols.size()]);
        }
    }
    auto frame_at = [&](float fy, float fh) {
        R(x + k, fy, bw - 2 * k, fh, kWhite);
        R(x, fy + k, bw, fh - 2 * k, kWhite);
        R(x + k, fy + k, bw - 2 * k, fh - 2 * k, kBlack);
        R(x + 2 * k, fy + 2 * k, bw - 4 * k, fh - 4 * k, kBlue);
        R(x + 3 * k, fy + 3 * k, bw - 6 * k, fh - 6 * k, kBlack);
    };
    if (t < E::kOpen) {
        const float hh = std::max(8 * k, std::round(bh * float(t + 1) / float(E::kOpen) / (8 * k)) * 8 * k);
        frame_at(std::round((y + (bh - hh) / 2) / k) * k, hh);
        return;
    }
    frame_at(y, bh);
    const float tx0 = x + 5 * k, ty0 = y + 5 * k;
    if (t >= E::kSlam) {
        const bool flash = t < E::kSlam + 3;
        const uint32_t bar = win >= 0 ? dim(hud.colour[win], 0.8f) : kRed, bar_hi = win >= 0 ? hud.colour[win] : kRedHi;
        R(tx0, ty0, bw - 10 * k, title_h, flash ? kWhite : bar);
        R(tx0, ty0, bw - 10 * k, k, flash ? kWhite : bar_hi);
        T(std::round((x + (bw - tw(head)) / 2) / k) * k, ty0 + 4 * k, flash ? bar : kWhite, head, !flash);
    }
    const float iy = ty0 + title_h + pad;
    float cx = std::round((x + (bw - in_w) / 2) / k) * k;
    float num_cx = -1, num_cy = 0, crown_cx = -1, crown_cy = 0;
    for (size_t jn = 0; jn < who.size(); jn++) {
        const int i = who[jn];
        const int st = E::kDrop0 + E::kDropStep * int(jn), dt = t - st;
        if (dt < 0) {
            cx += colw + cgap;
            continue;
        }
        float off = 0;
        if (dt < E::kDropDur) {
            const float u = float(dt + 1) / float(E::kDropDur);
            off = -(1 - u) * (1 - u) * (iy + in_h - float(r.out_y) + 20 * k);
        } else if (dt == E::kDropDur) off = 2 * k;
        else if (dt == E::kDropDur + 1) off = -k;
        off = std::round(off / k) * k;
        const float py = iy + off;
        const bool won = i == win;
        const uint32_t col = hud.colour[i];
        if (won) {
            uint32_t ec = kGold;
            if ((t >= E::kBurst && t < E::kBurst + 3) || (t >= E::kCrownLand && t < E::kCrownLand + 4)) ec = kWhite;
            else if (t >= E::kCrownLand + 4 && t < E::kCrownLand + 40) ec = cols[size_t((t / 3) % int(cols.size()))];
            const float th = (t >= E::kCrownLand && t < E::kCrownLand + 10) || (t >= E::kBurst && t < E::kBurst + 4) ? 3 * k : k;
            R(cx - th, py - th, colw + 2 * th, in_h + 2 * th, ec);
        }
        R(cx, py, colw, in_h, dim(col, 0.2f));
        if (won && t >= E::kCrownLand + 40) {
            const float pw = colw + 2 * k, ph = in_h + 2 * k, L = 2 * (pw + ph);
            for (int q = 0; q < 12; q++) {
                float sp2 = std::fmod(float(t) * 3 * k + float(q) * k, L);
                float qx, qy;
                if (sp2 < pw) qx = cx - k + sp2, qy = py - k;
                else if ((sp2 -= pw) < ph) qx = cx - k + pw - k, qy = py - k + sp2;
                else if ((sp2 -= ph) < pw) qx = cx - k + pw - k - sp2, qy = py - k + ph - k;
                else sp2 -= pw, qx = cx - k, qy = py - k + ph - k - sp2;
                Rk(qx, qy, k, k, kWhite);
            }
        }
        float cdy = 0;
        if (won && t >= E::kCrown0 && t < E::kCrownLand) {
            const float u = float(t - E::kCrown0 + 1) / float(E::kCrownLand - E::kCrown0);
            cdy = -(1 - u * u) * (py + 16 * k - float(r.out_y) + 40 * k);
        } else if (won && t >= E::kCrownLand && t < E::kCrownLand + 3) cdy = -2 * k * float(E::kCrownLand + 3 - t) / 3.0f;
        else if (won && t > E::kCrownLand + 60 && (t - E::kCrownLand) % 90 < 6) cdy = -k * 2;
        figure(i, cx + std::round((colw - 48 * k) / 2 / k) * k, py + 16 * k, 2 * k, won && t >= E::kCrown0, cdy, won ? &crown_cx : nullptr, &crown_cy);
        float ly = py + 92 * k;
        auto centre = [&](const std::string& t2, float sz) { return cx + std::round((colw - (render::Renderer::text_width(t2, sz) - sz)) / 2 / k) * k; };
        auto words_at = [&](const std::string& t2, float yy, uint32_t c, float stamp = 0) {
            float sz = k;
            while (sz > 1 && render::Renderer::text_width(t2, sz) - sz > colw - 4 * k) sz -= 1;
            if (stamp > sz) sz = stamp;
            r.draw_text(w, h, {centre(t2, sz), yy + (k - sz) * 3.5f, sz, c, t2});
        };
        const std::string pn = "P" + std::to_string(i + 1);
        T(centre(pn, k), ly, col, pn, true);
        ly += 18 * k;
        int shown = 0;
        if (t >= E::kCount0 + E::kCountDur) shown = hud.wins[i];
        else if (t >= E::kCount0) shown = hud.wins[i] * (t - E::kCount0) / E::kCountDur;
        const std::string wv = std::to_string(shown);
        float bs = big;
        if (won && t >= E::kBurst && t < E::kBurst + 6) bs = big + k * float((6 - (t - E::kBurst) + 1) / 2);
        const float by = ly - (bs - big) * 3.5f;
        r.draw_text(w, h, {centre(wv, bs) + k, by + k, bs, kBlack, wv});
        r.draw_text(w, h, {centre(wv, bs), by, bs, won ? (t >= E::kBurst && t < E::kBurst + 2 ? kWhite : kGold) : kWhite, wv});
        if (won) num_cx = cx + colw / 2, num_cy = ly + 10 * k;
        ly += 27 * k;
        const int pf = tr::plural(hud.wins[i]);
        const std::string wl = pf == 0 ? tr::WIN_ONE : pf == 1 ? tr::WIN_FEW : tr::WIN_MANY;
        words_at(wl, ly, kGrey);
        ly = py + 156 * k;
        R(cx + 14 * k, ly, colw - 28 * k, k, dim(col, won ? 0.8f : 0.55f));
        ly += 10 * k;
        const int as = E::kAward0 + E::kAwardStep * int(jn);
        if (t >= as) {
            const int sd = t - as;
            const float stamp = sd == 0 ? 3 * k : sd == 1 ? 2 * k : 0;
            const std::vector<std::string>& words = title_lines[i];
            const float tlh = (render::glyph::has_wide(hud.end_title[i]) ? 14 : 11) * k;
            if (words.size() == 1) ly += std::round(tlh / 2 / k) * k;
            for (const std::string& wd : words) words_at(wd, ly, won ? kGold : kSoft, stamp), ly += tlh;
        }
        cx += colw + cgap;
    }
    if (num_cx >= 0) stars(num_cx, num_cy, E::kBurst, 12, 24, 3.0f);
    if (crown_cx >= 0) stars(crown_cx, crown_cy, E::kCrownLand, 16, 34, 4.0f), stars(crown_cx, crown_cy, E::kCrownLand + 4, 10, 30, 2.4f);
    if (t < E::kMenu) return;
    const float sy = iy + in_h + 10 * k;
    const float ow = std::max(tw(opts[0]), tw(opts[1])), ox = std::round((x + (bw - ow) / 2) / k) * k;
    for (int i = 0; i < 2; i++) {
        const float oy = sy + 2 * k + 8 * k + float(i) * lh;
        const bool on = hud.end_sel == i;
        const float tx = ox + std::round((ow - tw(opts[i])) / 2 / k) * k;
        if (on) {
            R(x + 5 * k, oy - 3 * k, bw - 10 * k, lh, 0x0000aa80);
            for (int j = 0; j < 4; j++) R(tx - 6 * k - float(4 - j) * k, oy + float(j) * k, k, float(7 - 2 * j) * k, kYellow);
        }
        T(tx, oy, on ? kYellow : kWhite, opts[i]);
    }
}

void draw_hud(render::Renderer& r, int w, int h, const render::Frame::Hud& hud, bool fast) {
    if ((hud.count >= 0 || !hud.banner.empty()) && r.out_h > 0 && !hud.end_on) {
        const std::string t = !hud.banner.empty() ? hud.banner : hud.count > 0 ? std::to_string(hud.count) : std::string(tr::GO);
        const uint32_t ink = !hud.banner.empty() ? hud.banner_rgba : kWhite;
        const float k = std::max(1.0f, std::floor(float(r.out_h) / 192.0f * 0.6f));
        float s = (hud.banner.empty() ? 4 : 3) * k;
        float ix0, ix1, iy0, iy1;
        render::ink_box(t, s, ix0, ix1, iy0, iy1);
        while (s > k && ix1 - ix0 + 2 * 11 * k + 6 * k > float(r.out_w) - 8 * k) {
            s -= k;
            render::ink_box(t, s, ix0, ix1, iy0, iy1);
        }
        const float tw = ix1 - ix0, th = iy1 - iy0;
        const float pad_x = hud.banner.empty() ? 12 * k : 11 * k, pad_y = hud.banner.empty() ? 12 * k : 8 * k;
        const float bw = std::round((std::max(tw, hud.banner.empty() ? th : 0.f) + 2 * pad_x) / k) * k + 6 * k;
        const float bh = std::round((th + 2 * pad_y) / k) * k + 6 * k;
        const float x = std::round(float(r.out_x) + (float(r.out_w) - bw) / 2), y = std::round(float(r.out_y) + float(r.out_h) * 0.30f - bh / 2);
        auto R = [&](float xx, float yy, float ww, float hh, uint32_t c) { r.draw_rect(w, h, xx, yy, ww, hh, c); };
        R(x + k, y, bw - 2 * k, bh, kWhite);
        R(x, y + k, bw, bh - 2 * k, kWhite);
        R(x + k, y + k, bw - 2 * k, bh - 2 * k, kBlack);
        R(x + 2 * k, y + 2 * k, bw - 4 * k, bh - 4 * k, kBlue);
        R(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, kBlack);
        r.draw_text(w, h, {std::round(x + (bw - tw) / 2 - ix0), std::round(y + (bh - th) / 2 - iy0), s, ink, t});
    }
    if (hud.end_on && r.out_h > 0) {
        draw_end(r, w, h, hud);
        return;
    }
    if (hud.wins_on && r.out_h > 0) {
        const float k = hud_dot(r);
        auto R = [&](float x, float y, float ww, float hh, uint32_t c) { r.draw_rect(w, h, x, y, ww, hh, c); };
        int n = 0;
        float items = 0, iw[4] = {};
        std::string num[4];
        for (int i = 0; i < 4; i++) {
            if (!hud.in[i]) continue;
            n++;
            num[i] = std::to_string(std::min(hud.wins[i], 99));
            iw[i] = 5 * k + 3 * k + std::max(8 * k, render::Renderer::text_width(num[i], k));
            items += iw[i];
        }
        const float sep = 9 * k;
        const float clock_w = hud.clock.empty() ? 0 : sep + render::Renderer::text_width(hud.clock, k) - k;
        const float bw = 12 * k + items + float(std::max(0, n - 1)) * sep + clock_w, bh = 6 * k + 8 * k + 6 * k;
        const float x = std::round(float(r.out_x) + (float(r.out_w) - bw) / 2), y = std::round(float(r.out_y) + 4 * k);
        R(x + k, y, bw - 2 * k, bh, kWhite);
        R(x, y + k, bw, bh - 2 * k, kWhite);
        R(x + k, y + k, bw - 2 * k, bh - 2 * k, kBlack);
        R(x + 2 * k, y + 2 * k, bw - 4 * k, bh - 4 * k, kBlue);
        R(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, kBlack);
        float ix = x + 6 * k;
        int k2 = 0;
        for (int i = 0; i < 4; i++) {
            if (!hud.in[i]) continue;
            if (k2++) {
                R(ix + 4 * k, y + 5 * k, k, bh - 10 * k, kDim);
                ix += sep;
            }
            static const char* kDot[5] = {".KKK.", "KCCCK", "KCCCK", "KCCCK", ".KKK."};
            const float dy = y + 6 * k + k;
            for (int row = 0; row < 5; row++)
                for (int col = 0; col < 5; col++) {
                    const char ch = kDot[row][col];
                    if (ch == '.') continue;
                    R(ix + float(col) * k, dy + float(row) * k, k, k, ch == 'K' ? kDim : hud.colour[i]);
                }
            r.draw_text(w, h, {ix + 8 * k, y + 6 * k, k, kWhite, num[i]});
            ix += iw[i];
        }
        if (!hud.clock.empty()) {
            R(ix + 4 * k, y + 5 * k, k, bh - 10 * k, kDim);
            const bool late = hud.clock.size() == 4 && hud.clock[0] == '0' && hud.clock[2] == '0';
            r.draw_text(w, h, {ix + sep, y + 6 * k, k, late ? 0xff5555ffu : kWhite, hud.clock});
        }
    }
    if (hud.cost_x >= 0 && r.out_h > 0) {
        const float s = float(r.out_h) / 192.0f, x0 = float(r.out_x) + (float(r.out_w) - 256.0f * s) / 2, y0 = float(r.out_y);
        const float q = std::max(1.0f, std::round(s));
        for (int py = 0; py < 16; py++)
            for (int px = 0; px < 16; px++)
                if (const uint32_t c = hud.bag[py * 16 + px])
                    r.draw_rect(w, h, std::round(x0 + (hud.cost_x + float(px)) * s), std::round(y0 + (hud.cost_y + float(py)) * s), q, q, c);
    }
    if ((hud.rewind || fast) && r.out_h > 0) {
        const float k = hud_dot(r);
        auto R = [&](float x, float y, float ww, float hh, uint32_t c) { r.draw_rect(w, h, x, y, ww, hh, c); };
        const float sw = hud.seed.empty() ? 0 : 6 * k + render::Renderer::text_width(hud.seed, k) - k + 6 * k + 3 * k;
        const std::string t = hud.rewind ? "<<" : ">>";
        const float bw = 6 * k + render::Renderer::text_width(t, k) - k + 6 * k, bh = 6 * k + 7 * k + 6 * k;
        const float x = std::round(float(r.out_x + r.out_w) - 4 * k - sw - bw), y = std::round(float(r.out_y + r.out_h) - 4 * k - bh);
        R(x + k, y, bw - 2 * k, bh, kWhite);
        R(x, y + k, bw, bh - 2 * k, kWhite);
        R(x + k, y + k, bw - 2 * k, bh - 2 * k, kBlack);
        R(x + 2 * k, y + 2 * k, bw - 4 * k, bh - 4 * k, kBlue);
        R(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, kBlack);
        r.draw_text(w, h, {x + 6 * k, y + 6 * k, k, hud.rewind == 2 ? kDim : kWhite, t});
    }
    if (!hud.seed.empty() && r.out_h > 0) {
        const float k = hud_dot(r);
        auto R = [&](float x, float y, float ww, float hh, uint32_t c) { r.draw_rect(w, h, x, y, ww, hh, c); };
        const float bw = 6 * k + render::Renderer::text_width(hud.seed, k) - k + 6 * k, bh = 6 * k + 7 * k + 6 * k;
        const float x = std::round(float(r.out_x + r.out_w) - 4 * k - bw), y = std::round(float(r.out_y + r.out_h) - 4 * k - bh);
        R(x + k, y, bw - 2 * k, bh, kWhite);
        R(x, y + k, bw, bh - 2 * k, kWhite);
        R(x + k, y + k, bw - 2 * k, bh - 2 * k, kBlack);
        R(x + 2 * k, y + 2 * k, bw - 4 * k, bh - 4 * k, kBlue);
        R(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, kBlack);
        r.draw_text(w, h, {x + 6 * k, y + 6 * k, k, kWhite, hud.seed});
    }
    if (!hud.time.empty() && r.out_h > 0) {
        const float k = hud_dot(r);
        auto R = [&](float x, float y, float ww, float hh, uint32_t c) { r.draw_rect(w, h, x, y, ww, hh, c); };
        std::string zeros = hud.time;
        for (char& c : zeros)
            if (c >= '0' && c <= '9') c = '0';
        const float bw = 8 * k + render::Renderer::text_width(zeros, k) - k + 8 * k, bh = 6 * k + 16 * k + 4 * k;
        const float x = std::round(float(r.out_x) + 4 * k), y = std::round(float(r.out_y) + 4 * k);
        R(x + k, y, bw - 2 * k, bh, kWhite);
        R(x, y + k, bw, bh - 2 * k, kWhite);
        R(x + k, y + k, bw - 2 * k, bh - 2 * k, kBlack);
        R(x + 2 * k, y + 2 * k, bw - 4 * k, bh - 4 * k, kBlue);
        R(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, kBlack);
        r.draw_text(w, h, {x + 8 * k, y + 9 * k, k, kWhite, hud.time});
    }
    if (!hud.lives_on && !hud.money_on && !hud.ring_on && !hud.stage_on) return;
    const float k = hud_dot(r);
    auto R = [&](float x, float y, float ww, float hh, uint32_t c) { r.draw_rect(w, h, x, y, ww, hh, c); };
    auto frame = [&](float x, float y, float bw, float bh) {
        R(x + k, y, bw - 2 * k, bh, kWhite);
        R(x, y + k, bw, bh - 2 * k, kWhite);
        R(x + k, y + k, bw - 2 * k, bh - 2 * k, kBlack);
        R(x + 2 * k, y + 2 * k, bw - 4 * k, bh - 4 * k, kBlue);
        R(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, kBlack);
    };
    auto icon = [&](float ix, float iy, const uint32_t* pix) {
        for (int py = 0; py < 16; py++)
            for (int px = 0; px < 16; px++)
                if (const uint32_t c = pix[py * 16 + px]) R(ix + float(px) * k, iy + float(py) * k, k, k, c);
    };
    auto item_w = [&](const std::string& v) { return v.empty() ? 16 * k : 16 * k + 4 * k + render::Renderer::text_width(v, k) - k; };
    struct Item {
        const uint32_t* pix;
        std::string v;
    };
    std::vector<Item> items;
    if (hud.stage_on) items.push_back({hud.rice, hud.stage});
    if (hud.lives_on) items.push_back({hud.face, std::to_string(hud.lives)});
    if (hud.ring_on) items.push_back({hud.ring, ""});
    if (hud.money_on) items.push_back({hud.bag, hud.money});
    const float m = 4 * k, bh = 6 * k + 16 * k + 4 * k;
    const float right = float(r.out_x + r.out_w) - m, top = float(r.out_y) + m;
    static const int layout = getenv("AK_HUD_LAYOUT") ? atoi(getenv("AK_HUD_LAYOUT")) : 2;
    if (layout == 2) {
        float bw = 6 * k + 6 * k;
        for (size_t i = 0; i < items.size(); i++) bw += item_w(items[i].v) + (i ? 10 * k : 0);
        const float x = std::round(right - bw), y = std::round(top);
        frame(x, y, bw, bh);
        float ix = x + 6 * k;
        for (size_t i = 0; i < items.size(); i++) {
            if (i) {
                R(ix + 4 * k, y + 6 * k, k, bh - 12 * k, kDim);
                ix += 10 * k;
            }
            icon(ix, y + 5 * k, items[i].pix);
            r.draw_text(w, h, {ix + 20 * k, y + 9 * k, k, kWhite, items[i].v});
            ix += item_w(items[i].v);
        }
        return;
    }
    float widest = 0;
    for (const Item& it : items) widest = std::max(widest, 6 * k + item_w(it.v) + 6 * k);
    for (size_t i = 0; i < items.size(); i++) {
        const float bw = layout == 1 ? widest : 6 * k + item_w(items[i].v) + 6 * k;
        float x = layout == 0 && &items[i].pix[0] == &hud.face[0] ? float(r.out_x) + m : right - bw;
        const float y = std::round(layout == 1 ? top + float(i) * (bh + 2 * k) : top);
        x = std::round(x);
        frame(x, y, bw, bh);
        icon(x + 6 * k, y + 5 * k, items[i].pix);
        r.draw_text(w, h, {x + 26 * k, y + 9 * k, k, kWhite, items[i].v});
    }
}

void draw_marks(render::Renderer& r, int w, int h, const render::Frame::Hud& hud) {
    if (r.out_h > 0) {
        const float k = hud_dot(r);
        auto R = [&](float x, float y, float ww, float hh, uint32_t c) { r.draw_rect(w, h, x, y, ww, hh, c); };
        const float s = float(r.out_h) / 192.0f, x0 = float(r.out_x) + (float(r.out_w) - 256.0f * s) / 2;
        const float left = float(r.out_x), right = float(r.out_x + r.out_w);
        const float top = float(r.out_y), bottom = float(r.out_y + r.out_h);
        const float bh = 6 * k + 7 * k + 6 * k;
        auto box_w = [&](int i) { return 6 * k + render::Renderer::text_width("P" + std::to_string(i + 1), k) - k + 6 * k; };
        struct Mark {
            int i;
            int side;
            float at;
        } mk[4];
        int n = 0;
        for (int i = 0; i < 4; i++) {
            if (!hud.mark[i]) continue;
            const float px = x0 + hud.mark_x[i] * s, half = 8 * s, feet = top + hud.mark_y[i] * s, head = feet - 24 * s;
            if (px + half <= left || px - half >= right) mk[n++] = {i, px >= right ? 1 : 0, top + (hud.mark_y[i] - 12) * s};
            else if (feet <= top) mk[n++] = {i, 2, px};
            else if (head >= bottom) mk[n++] = {i, 3, px};
        }
        auto before = [&](const Mark& p, const Mark& q) {
            if (p.side != q.side) return p.side < q.side;
            const float near = p.side < 2 ? 2 * bh : 2 * box_w(0);
            return std::fabs(p.at - q.at) < near ? p.i < q.i : p.at < q.at;
        };
        for (int a = 1; a < n; a++)
            for (int b = a; b > 0 && before(mk[b], mk[b - 1]); b--) std::swap(mk[b], mk[b - 1]);
        for (int side = 0; side < 4; side++) {
            const bool across = side >= 2;
            const float sz = across ? box_w(0) : bh;
            const float lo = (across ? left : top) + 4 * k + sz / 2, hi = (across ? right : bottom) - 4 * k - sz / 2;
            float last = -1e9f;
            for (int j = 0; j < n; j++)
                if (mk[j].side == side) mk[j].at = last = std::max(std::clamp(mk[j].at, lo, hi), last + sz + k);
            float next = hi;
            for (int j = n - 1; j >= 0; j--)
                if (mk[j].side == side) mk[j].at = std::min(mk[j].at, next), next = mk[j].at - sz - k;
        }
        static const uint32_t kEdge[3] = {0, kBlack, kWhite};
        for (int j = 0; j < n; j++) {
            const Mark& q = mk[j];
            const uint32_t c = hud.colour[q.i];
            const std::string t = "P" + std::to_string(q.i + 1);
            const float bw = box_w(q.i);
            const bool side = q.side < 2, far = q.side == 1 || q.side == 3;
            const float tip = side ? (far ? std::round(right - 4 * k) : std::round(left + 3 * k))
                                   : (far ? std::round(bottom - 4 * k) : std::round(top + 3 * k));
            const float dir = far ? -1.f : 1.f;
            float x, y;
            if (side) y = std::round(q.at - bh / 2), x = far ? tip - 6 * k - bw : tip + 7 * k;
            else x = std::round(q.at - bw / 2), y = far ? tip - 6 * k - bh : tip + 7 * k;
            R(x + k, y, bw - 2 * k, bh, kWhite);
            R(x, y + k, bw, bh - 2 * k, kWhite);
            R(x + k, y + k, bw - 2 * k, bh - 2 * k, kBlack);
            R(x + 2 * k, y + 2 * k, bw - 4 * k, bh - 4 * k, kBlue);
            R(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, kBlack);
            const float mid = side ? y + 9 * k : x + std::round(bw / 2 / k) * k;
            for (int e = 2; e >= 0; e--)
                for (int d = -e; d < 7; d++) {
                    const float along = tip + dir * float(d) * k, a0 = mid - float(d + e) * k, len = float(2 * (d + e) + 1) * k;
                    if (side) R(along, a0, k, len, e ? kEdge[e] : c);
                    else R(a0, along, len, k, e ? kEdge[e] : c);
                }
            r.draw_text(w, h, {x + 6 * k, y + 6 * k, k, c, t});
        }
    }
}

void draw_button(render::Renderer& r, int w, int h, float cx, float y, float k, const std::string& label, bool hot, float out[4]) {
    auto R = [&](float x0, float y0, float ww, float hh, uint32_t c) { r.draw_rect(w, h, x0, y0, ww, hh, c); };
    const float tw = render::Renderer::text_width(label, k);
    const float bw = std::round((tw + 22 * k) / k) * k, bh = 19 * k, x = std::round((cx - bw / 2) / k) * k;
    R(x + k, y, bw - 2 * k, bh, kWhite);
    R(x, y + k, bw, bh - 2 * k, kWhite);
    R(x + k, y + k, bw - 2 * k, bh - 2 * k, kBlack);
    R(x + 2 * k, y + 2 * k, bw - 4 * k, bh - 4 * k, kBlue);
    R(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, hot ? 0x2255ccff : 0x0000aaff);
    const float tx = std::round((cx - tw / 2) / k) * k, ty = y + 6 * k;
    r.draw_text(w, h, {tx + k, ty + k, k, kBlack, label});
    r.draw_text(w, h, {tx, ty, k, hot ? kYellow : kWhite, label});
    out[0] = x, out[1] = y, out[2] = bw, out[3] = bh;
}

void draw_badge(render::Renderer& r, int w, int h, float k, const std::string& head, const std::string& line, float a) {
    if (a <= 0) return;
    const uint32_t al = uint32_t(std::clamp(a, 0.f, 1.f) * 255);
    auto C = [&](uint32_t c) { return (c & 0xffffff00u) | ((c & 0xff) * al / 255); };
    auto R = [&](float x0, float y0, float ww, float hh, uint32_t c) { r.draw_rect(w, h, x0, y0, ww, hh, C(c)); };
    const float hw = render::Renderer::text_width(head, k) - k, lw = render::Renderer::text_width(line, k) - k;
    const float bw = std::round((std::max(hw, lw) + 24 * k) / k) * k, bh = 33 * k;
    const float x = std::round((float(w) - bw) / 2 / k) * k, y = std::round((float(h) - bh - 14 * k) / k) * k;
    R(x + k, y, bw - 2 * k, bh, kWhite);
    R(x, y + k, bw, bh - 2 * k, kWhite);
    R(x + k, y + k, bw - 2 * k, bh - 2 * k, kBlack);
    R(x + 2 * k, y + 2 * k, bw - 4 * k, bh - 4 * k, kBlue);
    R(x + 3 * k, y + 3 * k, bw - 6 * k, bh - 6 * k, kBlack);
    const float hx = std::round((float(w) - hw) / 2 / k) * k, lx = std::round((float(w) - lw) / 2 / k) * k;
    r.draw_text(w, h, {hx, y + 7 * k, k, C(kWhite), head});
    r.draw_text(w, h, {lx, y + 20 * k, k, C(kGrey), line});
}
