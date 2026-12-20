#include "renderer.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sstream>
#include "font.h"
#include "glyphs.h"

namespace render {



namespace {
std::vector<ShaderParam> ra_params(const std::string& src) {
    std::vector<ShaderParam> out;
    std::istringstream in(src);
    std::string line;
    while (std::getline(in, line)) {
        size_t i = line.find("#pragma parameter");
        if (i == std::string::npos) continue;
        const char* p = line.c_str() + i + 17;
        char name[128] = {}, desc[256] = {};
        float def = 0, mn = 0, mx = 1, st = 0.1f;
        if (sscanf(p, " %127s \"%255[^\"]\" %f %f %f %f", name, desc, &def, &mn, &mx, &st) >= 5)
            out.push_back({name, desc, def, def, mn, mx, st});
    }
    return out;
}

const float kBlack[4] = {0, 0, 0, 1};
const float kClear[4] = {0, 0, 0, 0};

struct PassTime {
    const char* name;
    double ms = 0;
    double px = 0;
    int n = 0;
};
uint64_t g_up_bytes = 0;
PassTime g_pass[] = {{"figures raw"}, {"figures"}, {"sky"}, {"scene"}, {"window"}};
int g_pass_every = -1;
std::chrono::steady_clock::time_point g_pass_t0;
bool g_pass_cpu = false;
double g_pass_c0 = 0;
double thread_ms() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return double(ts.tv_sec) * 1e3 + double(ts.tv_nsec) / 1e6;
}
void pass_begin(gfx::Device* dev) {
    if (g_pass_every < 0)
        g_pass_every = getenv("AK_PASS_MS") && Renderer::pass_timer_allowed ? std::max(1, atoi(getenv("AK_PASS_MS"))) : 0,
        g_pass_cpu = getenv("AK_PASS_CPU") && atoi(getenv("AK_PASS_CPU")) != 0;
    if (!g_pass_every) return;
    dev->finish();
    g_pass_t0 = std::chrono::steady_clock::now();
    if (g_pass_cpu) g_pass_c0 = thread_ms();
}
void pass_end(gfx::Device* dev, int i, double px) {
    if (!g_pass_every) return;
    dev->finish();
    PassTime& p = g_pass[i];
    p.ms += g_pass_cpu ? thread_ms() - g_pass_c0 : std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g_pass_t0).count();
    p.px += px, p.n++;
    if (i == 4 && p.n % g_pass_every == 0) {
        const int n = p.n;
        fprintf(stderr, "passes (%d pictures):", n);
        for (PassTime& q : g_pass)
            if (q.n) fprintf(stderr, " %s %.2f ms %.2f Mpx (%d);", q.name, q.ms / q.n, q.px / q.n / 1e6, q.n), q.ms = q.px = 0, q.n = 0;
        fprintf(stderr, " uploads %.0f KB a picture;", double(g_up_bytes) / 1024.0 / n), g_up_bytes = 0;
        fprintf(stderr, "\n");
    }
}

}

bool Renderer::init(gfx::Device* dev, std::string* err) {
    dev_ = dev;
    using gfx::Attr;
    gfx::PipelineDesc d;
    d.stride[0] = 8;
    d.attrs = {{"aPos", Attr::F2, 0}};
    d.strip = true;
    d.program = "copy";
    if (!(copy_ = dev->pipeline(d, err))) return false;
#ifndef __EMSCRIPTEN__
    {
        std::string e;
        if (!make_art(&e)) {
            if (getenv("AK_ART_FAIL_OLD") && atoi(getenv("AK_ART_FAIL_OLD")) != 0) {
                if (err) *err = e;
                return false;
            }
            fprintf(stderr, "graphics: the 16-bit shaders failed, the 1986 picture shown: %s\n", e.c_str());
            art_failed_ = true;
        }
    }
#endif
    d = {};
    d.program = "text";
    d.stride[0] = 32;
    d.attrs = {{"aPos", Attr::F2, 0}, {"aUV", Attr::F2, 8}, {"aColor", Attr::F4, 16}};
    d.blend = true;
    d.to_window = true;
    if (!(text_ = dev->pipeline(d, err))) return false;
    posts_.assign(kBuiltinShaderCount, nullptr);

    const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    quad_vb_ = dev->buffer(sizeof quad);
    dev->upload(quad_vb_, quad, sizeof quad);
    spr_vb_ = dev->buffer(0);
    raw_vb_ = dev->buffer(0);
    figs_vb_ = dev->buffer(0);
    figs_win_vb_ = dev->buffer(0);
    post_vb_ = dev->buffer(0);
    text_vb_ = dev->buffer(0);
    const float pv[] = {0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1, 0, 1, 1, 1, 0, 0};
    dev->upload(post_vb_, pv, sizeof pv);

    canvas_ = dev->texture(kCanvasW, kCanvasH, gfx::Format::BGRA8, gfx::kSampled);
    sent_canvas_.clear(), sent_canvas_hi_.clear(), sent_atlas_.clear(), sent_atlas_hi_.clear();
    orig_px_.clear(), orig_dirty_ = false;
    atlas_ = dev->texture(128, 128, gfx::Format::BGRA8, gfx::kSampled);
    canvas_hi_ = dev->texture(kCanvasW * 2, kCanvasH * 2, gfx::Format::BGRA8, gfx::kSampled);
    atlas_hi_ = dev->texture(256, 256, gfx::Format::BGRA8, gfx::kSampled);
    original_ = dev->texture(sms::kWidth, sms::kHeight, gfx::Format::BGRA8, gfx::kSampled);
    spr_raw_ = dev->texture(kCanvasW, kCanvasH, gfx::Format::RGBA8, gfx::kTarget | gfx::kSampled, gfx::Filter::Nearest);
    sky_ = dev->texture(kCanvasW, kCanvasH, gfx::Format::RGBA8, gfx::kTarget | gfx::kSampled, gfx::Filter::Nearest);
    sky_dirty_ = true;
    raw_dirty_ = true, scene_kept_ = false;
    std::vector<uint32_t> font(128 * 48, 0);
    for (int g = 0; g < 95; g++)
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++)
                if (kFont[g][r] & (0x10 >> c)) font[((g / 16) * 8 + r) * 128 + (g % 16) * 8 + c + 1] = 0xffffffff, note_ink(g, r, c + 1);
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) font[(5 * 8 + r) * 128 + 15 * 8 + c] = 0xffffffff;
    font_ = dev->texture(kFontTexW, kFontTexH, gfx::Format::BGRA8, gfx::kSampled);
    dev->upload(font_, 0, 0, 128, 48, font.data(), 128);
    {
        uint8_t ascii[95][8] = {};
        for (int g = 0; g < 95; g++)
            for (int r = 0; r < 7; r++) ascii[g][r] = uint8_t((kFont[g][r] & 0x1f) << 2);
        glyph::build(ascii);
    }
    upload_glyphs();
    return set_shader(0, err);
}

void Renderer::set_rom_font(const uint8_t* punct, const uint8_t* from48) {
    if (!font_ || !punct || !from48) return;
    std::vector<uint32_t> font(128 * 48, 0);
    std::fill(g_ink_cols, g_ink_cols + 95, 0), std::fill(g_ink_rows, g_ink_rows + 95, 0);
    for (int g = 0; g < 95; g++) {
        int ch = 32 + g;
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        const uint8_t* rom = ch < 48 ? punct + (ch - 32) * 8 : ch <= 90 ? from48 + (ch - 48) * 8 : nullptr;
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 8; c++) {
                const bool on = rom ? ((rom[r] >> (7 - c)) & 1)
                                    : (r < 7 && c >= 1 && c < 6 && (kFont[g][r] & (0x10 >> (c - 1))));
                if (on) font[((g / 16) * 8 + r) * 128 + (g % 16) * 8 + c] = 0xffffffff, note_ink(g, r, c);
            }
    }
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) font[(5 * 8 + r) * 128 + 15 * 8 + c] = 0xffffffff;
    dev_->upload(font_, 0, 0, 128, 48, font.data(), 128);
    uint8_t ascii[95][8] = {};
    for (int g = 0; g < 95; g++)
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 8; c++)
                if (font[((g / 16) * 8 + r) * 128 + (g % 16) * 8 + c]) ascii[g][r] |= uint8_t(0x80 >> c);
    glyph::build(ascii);
    upload_glyphs();
}

void Renderer::upload_glyphs() {
    if (!font_) return;
    const int n = std::min(glyph::count(), kGlyphCells);
    const int rows = (n + 63) / 64;
    if (rows == 0) return;
    std::vector<uint32_t> px(size_t(kFontTexW) * size_t(rows * 16), 0);
    for (int i = 0; i < n; i++) {
        const glyph::G& g = glyph::at(i);
        for (int r = 0; r < 16; r++)
            for (int c = 0; c < 16; c++)
                if (g.rows[r] >> (15 - c) & 1) px[size_t((i / 64) * 16 + r) * kFontTexW + size_t((i % 64) * 16 + c)] = 0xffffffff;
    }
    dev_->upload(font_, 0, kGlyphTop, kFontTexW, rows * 16, px.data(), kFontTexW);
    glyph_gen_ = glyph::generation();
}

void Renderer::shutdown() {
    if (!dev_) return;
    for (gfx::Texture* t : {canvas_, atlas_, canvas_hi_, atlas_hi_, original_, font_, scene_, spr_, spr_raw_, snap_, sky_}) dev_->destroy(t);
    dev_->destroy(black_), black_ = nullptr;
    for (BdCached& c : bd_cache_) dev_->destroy(c.tex);
    bd_cache_.clear(), bd_tex_ = nullptr, bd_n_ = 0, bd_ = bd_above_ = bd_below_ = nullptr;
    sent_canvas_.clear(), sent_canvas_hi_.clear(), sent_atlas_.clear(), sent_atlas_hi_.clear();
    orig_px_.clear(), orig_dirty_ = false;
    for (gfx::Buffer* b : {quad_vb_, spr_vb_, raw_vb_, post_vb_, text_vb_, figs_vb_, figs_win_vb_}) dev_->destroy(b);
    dev_->destroy(figs_), figs_ = nullptr;
    dev_->destroy(figs_pipe_), figs_pipe_ = nullptr;
    for (gfx::Pipeline* p : {composite_, sprites_, copy_, text_, skydist_, composite_old_}) dev_->destroy(p);
    composite_old_ = nullptr;
    for (gfx::Pipeline* p : posts_) dev_->destroy(p);
    posts_.clear();
    dev_ = nullptr;
}

bool Renderer::set_shader(int index, std::string* err) {
    if (index < 0 || index >= kBuiltinShaderCount) index = 0;
    if (!posts_[index]) {
        using gfx::Attr;
        gfx::PipelineDesc d;
        const std::string name = std::string("post:") + kBuiltinShaders[index].name;
        d.program = name.c_str();
        d.stride[0] = 32;
        d.attrs = {{"VertexCoord", Attr::F4, 0}, {"TexCoord", Attr::F4, 16}};
        d.strip = true;
        d.to_window = true;
        if (!(posts_[index] = dev_->pipeline(d, err))) return false;
    }
    post_ = index;
    params_ = ra_params(kBuiltinShaders[index].source);
    return true;
}

bool Renderer::upload_old() {
    static const bool old = getenv("AK_UPLOAD_PERF_OLD") && atoi(getenv("AK_UPLOAD_PERF_OLD")) != 0;
    return old;
}
void Renderer::use_original() {
    if (orig_dirty_ && orig_from_rec_ && orig_rec_) {
        orig_px_.resize(size_t(sms::kWidth) * sms::kHeight);
        sms::draw_recorded(*orig_rec_, orig_px_.data());
        orig_from_rec_ = false;
    }
    if (!orig_dirty_ || orig_px_.empty()) return;
    dev_->upload(original_, 0, 0, sms::kWidth, sms::kHeight, orig_px_.data(), sms::kWidth);
    g_up_bytes += sms::kWidth * sms::kHeight * 4;
    orig_dirty_ = false;
}

void Renderer::upload_changed(gfx::Texture* t, const uint32_t* px, int w, int h, std::vector<uint32_t>& sent) {
    const size_t n = size_t(w) * size_t(h), row = size_t(w) * sizeof(uint32_t);
    if (sent.size() != n) {
        sent.assign(px, px + n);
        g_up_bytes += n * 4;
        dev_->upload(t, 0, 0, w, h, px, w);
        return;
    }
    for (int y = 0; y < h;) {
        if (!std::memcmp(&sent[size_t(y) * size_t(w)], px + size_t(y) * size_t(w), row)) {
            y++;
            continue;
        }
        int y1 = y + 1;
        while (y1 < h && std::memcmp(&sent[size_t(y1) * size_t(w)], px + size_t(y1) * size_t(w), row)) y1++;
        int x0 = 0, x1 = w;
        if (!upload_old()) {
            x0 = w, x1 = 0;
            for (int r = y; r < y1; r++) {
                const uint32_t* a = &sent[size_t(r) * size_t(w)];
                const uint32_t* b = px + size_t(r) * size_t(w);
                int l = 0, e = w;
                while (l < x0 && a[l] == b[l]) l++;
                while (e > std::max(x1, l) && a[e - 1] == b[e - 1]) e--;
                x0 = std::min(x0, l), x1 = std::max(x1, e);
            }
        }
        std::memcpy(&sent[size_t(y) * size_t(w)], px + size_t(y) * size_t(w), row * size_t(y1 - y));
        g_up_bytes += uint64_t(x1 - x0) * uint64_t(y1 - y) * 4;
        dev_->upload(t, x0, y, x1 - x0, y1 - y, px + size_t(y) * size_t(w) + x0, w);
        y = y1;
    }
}

template <class Layers, class Entry>
static bool sky_bank(const Layers& ls, const Entry& me) {
    static const bool old = getenv("AK_SKY_DITHER_OLD") && atoi(getenv("AK_SKY_DITHER_OLD"));
    const ArtPack::Layer& l = *me.first;
    if (old || l.flags != 0 || l.dx == 0 || l.w <= 0 || l.h <= 0) return false;
    const ArtPack::Layer* sky = nullptr;
    for (const auto& q : ls) {
        if (&q == &me) break;
        if (q.second == me.second && (q.first->flags & 1) && q.first->fx == 0 && q.first->fy == 0 && q.first->w >= 2 && !sky) sky = q.first;
    }
    if (!sky || sky->h <= 0) return false;
    bool gaps = false;
    for (int y = 0; y < l.h; y++) {
        const int r = std::clamp(l.top + y - sky->top, 0, sky->h - 1);
        const uint32_t s0 = sky->px[size_t(r) * sky->w] & 0xffffffu, s1 = sky->px[size_t(r) * sky->w + 1] & 0xffffffu;
        for (int x = 0; x < l.w; x++) {
            const uint32_t c = l.px[size_t(y) * l.w + x];
            if ((c >> 24) < 0x80) continue;
            if (s0 != s1) {
                gaps |= (c & 0xffffffu) == s0 || (c & 0xffffffu) == s1;
                continue;
            }
            if ((c & 0xffffffu) != s0) return false;
        }
    }
    return gaps;
}

static bool sea_bands(const ArtPack::Layer& l) {
    static const bool old = getenv("AK_SEA_DITHER_OLD") && atoi(getenv("AK_SEA_DITHER_OLD"));
    if (old || (l.fx == 0 && l.dx == 0) || l.w < 2 || (l.w & 1) || l.h <= 0) return false;
    bool checker = false;
    for (int y = 0; y < l.h; y++) {
        const uint32_t* r = l.px.data() + size_t(y) * l.w;
        if ((r[0] >> 24) < 0x80 || (r[1] >> 24) < 0x80) return false;
        for (int x = 2; x < l.w; x++)
            if (r[x] != r[x & 1]) return false;
        checker |= r[0] != r[1];
    }
    return checker;
}

bool Renderer::make_art(std::string* err) {
    using gfx::Attr;
    gfx::PipelineDesc d;
    d.stride[0] = 8;
    d.attrs = {{"aPos", Attr::F2, 0}};
    d.strip = true;
    d.program = "composite";
    if (!(composite_ = dev_->pipeline(d, err))) return false;
    if (getenv("AK_COMPOSITE_PERF_OLD") && atoi(getenv("AK_COMPOSITE_PERF_OLD")) != 0) {
        d.program = "composite_old";
        if (!(composite_old_ = dev_->pipeline(d, err))) return false;
    }
    d.program = "skydist";
    if (!(skydist_ = dev_->pipeline(d, err))) return false;
    d = {};
    d.program = "sprite";
    d.stride[0] = 28;
    d.attrs = {{"aPos", Attr::F2, 0}, {"aUV", Attr::F2, 8}, {"aAlpha", Attr::F1, 16}, {"aBase", Attr::F2, 20}};
    if (!(sprites_ = dev_->pipeline(d, err))) return false;
    d = {};
    d.program = "figs";
    d.stride[0] = 16;
    d.attrs = {{"aPos", Attr::F2, 0}, {"aUV", Attr::F2, 8}};
    d.blend = true;
    d.to_window = true;
    std::string figs_err;
    if (!(figs_pipe_ = dev_->pipeline(d, &figs_err))) fprintf(stderr, "graphics: the figures' own pass not made, drawn in the scene: %s\n", figs_err.c_str());
    return true;
}

bool Renderer::art_ready() {
    if (art_ready_ || art_failed_ || !dev_) return art_ready_;
    if (!composite_) {
        std::string e;
        if (!make_art(&e)) fprintf(stderr, "graphics: the 16-bit shaders failed, the 1986 picture shown: %s\n", e.c_str()), art_failed_ = true;
        else fprintf(stderr, "graphics: the 16-bit shaders asked for\n");
        return false;
    }
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (art_wait_from_ < 0) art_wait_from_ = now;
    for (gfx::Pipeline* p : {composite_, sprites_, skydist_}) {
        std::string e;
        if (dev_->ready(p, &e)) continue;
        if (!e.empty()) fprintf(stderr, "graphics: the 16-bit shaders failed, the 1986 picture shown: %s\n", e.c_str()), art_failed_ = true;
        return false;
    }
    art_ready_ = true;
    if (now - art_wait_from_ > 0.05) fprintf(stderr, "graphics: the 16-bit shaders ready, %.1f s after the first picture\n", now - art_wait_from_);
    return true;
}

float Renderer::art_progress(float* secs) {
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (art_wait_from_ < 0) art_wait_from_ = now;
    const float t = float(now - art_wait_from_);
    if (secs) *secs = t;
    if (art_ready_ || art_failed_) return 1.0f;
    const std::pair<gfx::Pipeline*, float> parts[] = {{composite_, 0.78f}, {sprites_, 0.17f}, {skydist_, 0.05f}};
    float done = 0, left = 0;
    for (const auto& [p, w] : parts) (dev_ && dev_->ready(p) ? done : left) += w;
    return done + left * 0.95f * (1.0f - std::exp(-t / 8.0f));
}

void Renderer::set_frame(const Frame& f, const uint32_t* original, const sms::FrameRecord* rec) {
    frame_.sprites = f.sprites;
    memcpy(frame_.line_dx, f.line_dx, sizeof f.line_dx);
    frame_.dy = f.dy;
    frame_.backdrop = f.backdrop;
    frame_.black = f.black;
    frame_.wide_left = f.wide_left;
    frame_.wide_right = f.wide_right;
    frame_.valid = f.valid;
    frame_.sprite_clip_x = f.sprite_clip_x;
    frame_.cam_dx = f.cam_dx;
    frame_.cam_dy = f.cam_dy;
    frame_.sub_x = f.sub_x, frame_.sub_dx = f.sub_dx, frame_.alex_x = f.alex_x, frame_.alex_dx = f.alex_dx;
    frame_.bd_x = f.bd_x;
    frame_.bd_pan = f.bd_pan;
    frame_.bd_up = f.bd_up;
    frame_.bd_vertical = f.bd_vertical;
    frame_.side_row = f.side_row;
    frame_.cam_x = f.cam_x, frame_.cam_y = f.cam_y;
    frame_.number = f.number;
    frame_.megadrive = f.megadrive;
    frame_.flash_steady = f.flash_steady;
    frame_.no_sky_fade = f.no_sky_fade;
    frame_.water_y = f.water_y;
    frame_.bolt_layer = f.bolt_layer;
    for (int i = 0; i < 3; i++) frame_.bolt[i] = f.bolt[i];
    frame_.art_scale = f.art_scale;
    frame_.shake_x = f.shake_x, frame_.shake_y = f.shake_y;
    frame_.labels = f.labels;
    frame_.mix = f.mix;
    memcpy(frame_.tint_from, f.tint_from, sizeof f.tint_from);
    memcpy(frame_.tint_to, f.tint_to, sizeof f.tint_to);
    frame_.tint_mix = f.tint_mix;
    memcpy(frame_.grade_mul, f.grade_mul, sizeof f.grade_mul);
    for (int i = 0; i < 2; i++) frame_.light[i] = f.light[i];
    frame_.vignette = f.vignette;
    memcpy(frame_.grade_add, f.grade_add, sizeof f.grade_add);
    if (f.scenery != bd_ || f.above != bd_above_ || f.below != bd_below_ || f.by_colour != bd_by_colour_) {
        bd_ = f.scenery;
        bd_above_ = f.above;
        bd_below_ = f.below;
        bd_by_colour_ = f.by_colour;
        bd_tex_ = nullptr;
        bd_n_ = 0;
        std::vector<std::pair<const ArtPack::Layer*, int>> ls;
        if (bd_below_) {
            for (const ArtPack::Layer& l : bd_above_->layers) ls.push_back({&l, bd_by_colour_ ? 3 : 1});
            for (const ArtPack::Layer& l : bd_below_->layers) ls.push_back({&l, bd_by_colour_ ? 4 : 2});
        } else if (bd_) {
            for (const ArtPack::Layer& l : bd_->layers) ls.push_back({&l, 0});
        }
        if (ls.size() > size_t(kMaxLayers)) ls.resize(size_t(kMaxLayers));
        uint64_t sig = 1469598103934665603ull;
        auto mix = [&](uint64_t v) { sig = (sig ^ v) * 1099511628211ull; };
        for (auto& p : ls) {
            const ArtPack::Layer& l = *p.first;
            mix(uint64_t(l.w) | uint64_t(l.h) << 20 | uint64_t(uint32_t(p.second)) << 40);
            uint32_t mv[4];
            memcpy(mv + 0, &l.fx, 4), memcpy(mv + 1, &l.fy, 4), memcpy(mv + 2, &l.dx, 4), memcpy(mv + 3, &l.dy, 4);
            mix(uint64_t(uint32_t(l.top)) | uint64_t(l.flags) << 32), mix(uint64_t(mv[0]) | uint64_t(mv[1]) << 32), mix(uint64_t(mv[2]) | uint64_t(mv[3]) << 32);
            const size_t n = l.px.size();
            for (size_t k = 0; k < 64 && n; k++) mix(l.px[k * n / 64]);
        }
        BdCached* c = nullptr;
        if (!ls.empty()) {
            for (BdCached& e : bd_cache_)
                if (e.bd == bd_ && e.above == bd_above_ && e.below == bd_below_ && e.by_colour == bd_by_colour_ && e.sig == sig) c = &e;
            if (!c) {
                if (bd_cache_.size() >= kBdCache) {
                    auto old = std::min_element(bd_cache_.begin(), bd_cache_.end(), [](const BdCached& a, const BdCached& b) { return a.used < b.used; });
                    dev_->destroy(old->tex);
                    bd_cache_.erase(old);
                }
                bd_cache_.push_back({});
                c = &bd_cache_.back();
                c->bd = bd_, c->above = bd_above_, c->below = bd_below_, c->by_colour = bd_by_colour_, c->sig = sig;
                int w = 1, h = 0;
                for (auto& p : ls) w = std::max(w, p.first->w), h += p.first->h;
                c->tex = dev_->texture(w, std::max(h, 1), gfx::Format::BGRA8, gfx::kSampled);
                if (!c->tex) {
                    fprintf(stderr, "scenery: its texture (%d x %d) couldn't be made: drawn without it\n", w, h);
                    bd_cache_.pop_back();
                    c = nullptr;
                }
                int y = 0;
                for (auto& p : ls) {
                    if (!c) break;
                    const ArtPack::Layer& l = *p.first;
                    if (c->n >= kMaxLayers) break;
                    dev_->upload(c->tex, 0, y, l.w, l.h, l.px.data(), l.w);
                    float* L = c->layer + c->n * 4;
                    float* M = c->move + c->n * 4;
                    float* D = c->drift + c->n * 4;
                    L[0] = float(y), L[1] = float(l.w), L[2] = float(l.h), L[3] = float(l.top);
                    M[0] = l.fx, M[1] = l.fy, M[2] = float(l.flags | (sky_bank(ls, p) ? 1024u : 0u) | (sea_bands(l) ? 2048u : 0u)), M[3] = float(p.second);
                    D[0] = l.dx, D[1] = l.dy;
                    c->n++;
                    y += l.h;
                }
            }
            if (c) {
                c->used = ++bd_use_;
                bd_tex_ = c->tex;
                bd_n_ = c->n;
                memcpy(bd_layer_, c->layer, sizeof bd_layer_);
                memcpy(bd_move_, c->move, sizeof bd_move_);
                memcpy(bd_drift_, c->drift, sizeof bd_drift_);
            }
        }
    }
    upload_changed(canvas_, f.canvas, kCanvasW, kCanvasH, sent_canvas_);
    if (upload_old()) dev_->upload(atlas_, 0, 0, 128, 128, f.atlas, 128), g_up_bytes += 128 * 128 * 4;
    else upload_changed(atlas_, f.atlas, 128, 128, sent_atlas_);
    art_scale_ = f.art_scale == 2 && !f.canvas_hi.empty() ? 2 : 1;
    if (art_scale_ == 2) {
        upload_changed(canvas_hi_, f.canvas_hi.data(), kCanvasW * 2, kCanvasH * 2, sent_canvas_hi_);
        if (upload_old()) dev_->upload(atlas_hi_, 0, 0, 256, 256, f.atlas_hi.data(), 256), g_up_bytes += 256 * 256 * 4;
        else upload_changed(atlas_hi_, f.atlas_hi.data(), 256, 256, sent_atlas_hi_);
    }
    if (!original && rec) {
        if (!orig_rec_) orig_rec_ = std::make_unique<sms::FrameRecord>();
        *orig_rec_ = *rec;
        orig_from_rec_ = true, orig_dirty_ = true;
        if (upload_old()) use_original();
    } else if (upload_old()) {
        dev_->upload(original_, 0, 0, sms::kWidth, sms::kHeight, original, sms::kWidth), g_up_bytes += sms::kWidth * sms::kHeight * 4;
    } else if (original) {
        orig_px_.assign(original, original + sms::kWidth * sms::kHeight);
        orig_dirty_ = true, orig_from_rec_ = false;
    }
    have_frame_ = true;
    sky_dirty_ = true;
    raw_dirty_ = true;
    frame_gen_++;
}

static bool shimmer_old(const char* name) {
    auto on = [](const char* n) { const char* e = getenv(n); return e && atoi(e) != 0; };
    return on(name) || on("AK_SHIMMER_OLD");
}

void Renderer::ensure_targets(int w, int h, int sw, int sh) {
    const unsigned tgt = gfx::kTarget | gfx::kSampled;
    if (!scene_ || scene_->w != w || scene_->h != h) {
        dev_->destroy(scene_);
        scene_ = dev_->texture(w, h, gfx::Format::RGBA8, tgt, gfx::Filter::Linear);
    }
    if (!spr_ || spr_->w != sw || spr_->h != sh) {
        dev_->destroy(spr_);
        spr_ = dev_->texture(sw, sh, gfx::Format::RGBA8, tgt, gfx::Filter::Nearest);
    }
}

void Renderer::draw(gfx::Texture* target, const View& v, uint32_t frame_count) {
    target_ = target;
    post_in_ = nullptr;
    frame_count_ = frame_count;
    text_vb_data_.clear();
    if (!target) return;
    const int win_w = target->w, win_h = target->h;
    if (!have_frame_ || win_w <= 0 || win_h <= 0) return;

    const bool enh = v.enhanced && art_ready();
    float view_w = enh ? std::clamp(std::round(192.0f * v.aspect), 256.0f, float(sms::kWidth + 2 * kMargin)) : 256;
    const float view_x = -(view_w - 256) / 2;
    const bool sbs = enh && v.fx == Fx3d::SideBySide;

    float ow = float(win_w), oh = ow * 192 / view_w;
    if (oh > win_h) {
        oh = float(win_h);
        ow = oh * view_w / 192;
    }
    if (v.integer_scale && oh >= 192) {
        const float k = std::floor(oh / 192);
        oh = 192 * k;
        ow = view_w * k;
    }
    out_w = int(std::round(ow));
    out_h = int(std::round(oh));
    if (!v.integer_scale && win_w - out_w <= 2) out_w = win_w;
    if (!v.integer_scale && win_h - out_h <= 2) out_h = win_h;
    out_x = (win_w - out_w) / 2;
    out_y = (win_h - out_h) / 2;

    int s = v.scale > 0 ? v.scale : int(std::ceil(oh / 192));
    static const char* const scene_scale_env = getenv("AK_SCENE_SCALE");
    if (scene_scale_env) s = atoi(scene_scale_env);
    s = std::clamp(s, 1, 8);
    static const bool fit_old = getenv("AK_SCENE_FIT_OLD") && atoi(getenv("AK_SCENE_FIT_OLD")) != 0;
    if (!fit_old && !scene_scale_env) s = std::min(s, std::max(1, int(std::floor(oh / 192 + 0.001f))));
    auto eye_w = [&](int k) { return int(std::round(view_w * float(sbs ? (k + 1) / 2 : k))); };
    static const bool cap_old = getenv("AK_SCENE_CAP_OLD") && atoi(getenv("AK_SCENE_CAP_OLD")) != 0;
    const bool big_window = int64_t(out_w) * out_h >= 8000000;
    const int64_t kMaxScenePx = cap_old || !big_window ? int64_t(2731) * 1536 : int64_t(3200000);
    while (s > 1 && int64_t(eye_w(s)) * (sbs ? 2 : 1) * 192 * s > kMaxScenePx) s--;
    static const bool even_old = shimmer_old("AK_EVEN_SCALE_OLD");
    if (art_scale_ == 2 && enh && !even_old && s > 1 && (s & 1)) s--;
    static const bool int_old = shimmer_old("AK_INTSCALE_SCENE_OLD");
    if (v.integer_scale && enh && !int_old && oh >= 192 && !scene_scale_env) {
        const int k = int(std::lround(oh / 192));
        if (k >= 1 && k <= 8 && int64_t(eye_w(k)) * (sbs ? 2 : 1) * 192 * k <= kMaxScenePx) s = k;
    }
    static const bool grid_old = getenv("AK_SCENE_GRID_OLD") && atoi(getenv("AK_SCENE_GRID_OLD")) != 0;
    const bool on_grid = !grid_old && !sbs;
    const float scene_x = on_grid ? std::floor(view_x * float(s) + 1e-3f) / float(s) : view_x;
    static const bool pad_old = getenv("AK_SCENE_PAD_OLD") && atoi(getenv("AK_SCENE_PAD_OLD")) != 0;
    static const bool fitpx_env = getenv("AK_SCENE_FIT_PX_OLD") && atoi(getenv("AK_SCENE_FIT_PX_OLD")) != 0;
    static const bool int_fit_old = getenv("AK_INT_FIT_OLD") && atoi(getenv("AK_INT_FIT_OLD")) != 0;
    const bool fitpx_old = fitpx_env || (v.integer_scale && !int_fit_old);
    const bool fit_can = enh && !fitpx_old && post_ == 0 && (v.fx == Fx3d::Off || v.fx == Fx3d::Diorama) && !(v.wipe < 1);
    const bool pad = on_grid && !pad_old && fit_can && view_x - scene_x > 1e-4f;
    const int one_w = eye_w(s) + (pad ? 1 : 0), sh = 192 * s;
    const float draw_w = pad ? float(one_w) / float(s) : view_w;
    scene_span_ = view_w / draw_w;
    scene_scale_used = s, scene_w = sbs ? one_w * 2 : one_w, scene_h = sh;
    ensure_targets(sbs ? one_w * 2 : one_w, sh, one_w, sh);
    if (!scene_ || !spr_) {
        scene_kept_ = false;
        return;
    }
    post_in_w_ = sbs ? view_w * 2 : view_w;
    std::vector<float> group_cx(frame_.labels.size(), -1);
    {
        const float px = float(out_h) / 192.0f;
        auto box_w = [&](const Frame::Label& l) {
            const float k = l.size * px, ks = l.sub_size * px;
            const float pad = 2.5f * std::max(ks, std::min(k, 2 * px));
            float w = std::max(text_width(l.s, k), l.sub.empty() ? 0.f : text_width(l.sub, ks));
            if (!l.min_s.empty()) w = std::max(w, text_width(l.min_s, ks));
            return w + 2 * pad;
        };
        for (size_t a = 0; a < frame_.labels.size(); a++) {
            const int g = frame_.labels[a].group;
            if (g < 0 || group_cx[a] >= 0) continue;
            float total = 0;
            int n = 0;
            for (const Frame::Label& l : frame_.labels)
                if (l.group == g) total += box_w(l), n++;
            const float gap = 3 * px;
            total += gap * float(n - 1);
            float x = float(out_x) + float(out_w) / 2 - total / 2;
            for (size_t b = a; b < frame_.labels.size(); b++)
                if (frame_.labels[b].group == g) {
                    const float w = box_w(frame_.labels[b]);
                    group_cx[b] = x + w / 2;
                    x += w + gap;
                }
        }
    }
    for (size_t li = 0; li < frame_.labels.size(); li++) {
        const Frame::Label& l = frame_.labels[li];
        const float px = float(out_h) / 192.0f, k = l.size * px, ks = l.sub_size * px;
        float tw = text_width(l.s, k), sw = l.sub.empty() ? 0 : text_width(l.sub, ks);
        const float th = 8 * k, sh = l.sub.empty() ? 0 : 8 * ks + 2 * px, pad = 2.5f * std::max(ks, std::min(k, 2 * px));
        const float mw = l.min_s.empty() ? 0.f : text_width(l.min_s, ks);
        const float bw = std::max({tw, sw, mw}) + 2 * pad, bh = sh + th + 2 * pad - std::min(k, ks);
        float cx = group_cx[li] >= 0 ? group_cx[li] : float(out_x) + l.fx * float(out_w);
        if (!l.centre && group_cx[li] < 0) cx += bw / 2 - pad;
        cx = std::clamp(cx, float(out_x) + bw / 2, float(out_x + out_w) - bw / 2);
        const float bx = cx - bw / 2, by = float(out_y) + l.y * px - pad;
        if (l.box) {
            const float c = px;
            draw_rect(win_w, win_h, bx + c, by, bw - 2 * c, bh, l.box_rgba);
            draw_rect(win_w, win_h, bx, by + c, c, bh - 2 * c, l.box_rgba);
            draw_rect(win_w, win_h, bx + bw - c, by + c, c, bh - 2 * c, l.box_rgba);
        }
        if (!l.sub.empty()) draw_text(win_w, win_h, {cx - sw / 2, by + pad, ks, l.rgba, l.sub});
        draw_text(win_w, win_h, {cx - tw / 2, by + pad + sh, k, l.rgba, l.s});
    }

    static const bool motion_log = getenv("AK_MOTION_LOG") != nullptr;
    static const char* sub_env0 = getenv("AK_SUBPX");
    fit_x_ = fit_y_ = 0, fit_rows_ = false, fit_ref_ = frame_.line_dx[kVMargin + 96];
    if (fit_can) {
        const bool sub0 = sub_env0 ? atoi(sub_env0) != 0 : v.sub_px;
        const float sx0 = sub0 ? frame_.sub_x : 0, sdx0 = sub0 ? frame_.sub_dx : 0, lag0 = 1 - v.t;
        const float* ld = frame_.line_dx + kVMargin;
        float ref = ld[96];
        fit_ref_ = ref;
        {
            int best = 0;
            for (int i = 0; i < 192; i += 8) {
                int n = 0;
                for (int j = 0; j < 192; j++) n += ld[j] == ld[i];
                if (n > best) best = n, ref = ld[i];
            }
            fit_rows_ = best == 192;
        }
        const double ox = double(scene_x) - double(frame_.shake_x) + double(kMargin) - double(sx0) + double(lag0) * (double(ref) + double(sdx0));
        const double oy = -double(frame_.shake_y) + double(kVMargin) + double(lag0) * double(frame_.dy);
        fit_x_ = float(std::round(ox * s) / s - ox), fit_y_ = float(std::round(oy * s) / s - oy);
        if (std::fabs(fit_x_) < 1e-6f) fit_x_ = 0;
        if (std::fabs(fit_y_) < 1e-6f) fit_y_ = 0;
    }
    const bool fit_on = fit_can;
    static const bool figs_old = getenv("AK_FIGS_WINDOW_OLD") && atoi(getenv("AK_FIGS_WINDOW_OLD")) != 0;
    bool figs_on = fit_on && !figs_old && figs_pipe_ && !composite_old_ && !v.snap && !v.snap_black && !(v.dissolve < 1) &&
                   !(v.iris >= 0) && !(frame_.black > 0) && dev_->ready(figs_pipe_);
    if (figs_on && (!figs_ || figs_->w != spr_->w || figs_->h != spr_->h)) {
        dev_->destroy(figs_);
        figs_ = dev_->texture(spr_->w, spr_->h, gfx::Format::RGBA8, gfx::kTarget | gfx::kSampled, gfx::Filter::Linear);
        if (!figs_) figs_on = false;
        scene_kept_ = false;
    }
    show_x_ = fit_on ? fit_x_ + (scene_x - view_x) : 0.0f, show_y_ = fit_on ? fit_y_ : 0.0f;
    const SceneKey key{frame_gen_, enh, sbs, view_w, one_w, sh, v.t, int(v.fx), v.strength, v.sub_px, scene_, fit_x_, fit_y_, figs_on};
    const bool reuse = scene_kept_ && key == scene_key_ && !(enh && v.wipe < 1 && !sbs) && !motion_log;
    scene_key_ = key;
    if (reuse) {
        post_in_ = scene_;
    } else if (enh) {
        static const char* sub_env = getenv("AK_SUBPX");
        const bool sub = sub_env ? atoi(sub_env) != 0 : v.sub_px;
        const float sx = sub ? frame_.sub_x : 0, sdx = sub ? frame_.sub_dx : 0;
        static const bool no_sprite_fx = getenv("AK_NO_SPRITE_FX") != nullptr;
        const bool sprite_fx = frame_.megadrive && !no_sprite_fx;
        const bool raw_now = sprite_fx && raw_dirty_;
        std::vector<float> vb, raw, cast, figs, win;
        figs_win_n_ = 0;
        const float fvx = scene_x - float(frame_.shake_x), fvy = -float(frame_.shake_y);
        vb.reserve(frame_.sprites.size() * 2 * 42);
        if (raw_now) raw.reserve(frame_.sprites.size() * 2 * 42);
        const float lag = 1 - v.t;
        float spr_cells[36] = {};
        {
            uint32_t rows[12][3] = {};
            const float ox = scene_x - float(frame_.shake_x), oy = -float(frame_.shake_y);
            const float reach = 3.0f * std::fabs(v.strength), m = 2.5f + 1.5f * std::fabs(v.strength);
            auto cell = [](float v, float size, int last) { return std::clamp(int(std::floor(std::clamp(v, 0.0f, size) / 16.0f)), 0, last); };
            for (const Sprite& sp : frame_.sprites) {
                const float ex = sub ? (sp.alex ? frame_.alex_x : frame_.sub_x) : 0, edx = sub ? (sp.alex ? frame_.alex_dx : frame_.sub_dx) : 0;
                const float x = sp.x + ex - lag * (sp.dx + edx) - ox, y = sp.y - lag * sp.dy - oy;
                const int c0 = cell(x - reach - m, draw_w, 42), c1 = cell(x + 8 + reach + m, draw_w, 42);
                const int r0 = cell(y - reach - m, 192, 11), r1 = cell(y + (sp.tall ? 16 : 8) + std::max(reach, 2.0f) + m, 192, 11);
                for (int r = r0; r <= r1; r++)
                    for (int c = c0; c <= c1; c++) rows[r][c / 16] |= 1u << (c % 16);
            }
            for (int r = 0; r < 12; r++)
                for (int k = 0; k < 3; k++) spr_cells[r * 3 + k] = float(rows[r][k]);
        }
        static const bool figs_order_old = getenv("AK_FIGS_ORDER_OLD") && atoi(getenv("AK_FIGS_ORDER_OLD")) != 0;
        struct WinRect { float x0, y0, x1, y1; };
        std::vector<WinRect> win_at;
        for (auto it = frame_.sprites.rbegin(); it != frame_.sprites.rend(); ++it) {
            const Sprite& sp = *it;
            const float ex = sub ? (sp.alex ? frame_.alex_x : frame_.sub_x) : 0, edx = sub ? (sp.alex ? frame_.alex_dx : frame_.sub_dx) : 0;
            float x = sp.x + ex - lag * (sp.dx + edx), y = sp.y - lag * sp.dy;
            if (on_grid && !figs_on)
                x = std::round((x - fit_x_ - fvx) * float(s)) / float(s) + fit_x_ + fvx,
                y = std::round((y - fit_y_ - fvy) * float(s)) / float(s) + fit_y_ + fvy;
            for (int half = 0; half < (sp.tall ? 2 : 1); half++) {
                const int tile = (sp.tile + half) & 255;
                const float u = float((tile & 15) * 8), w = float((tile >> 4) * 8);
                const float y0 = y + half * 8;
                const bool born_out = sp.born_x >= view_x + view_w + 8 || sp.born_x <= view_x - 16;
                const float a = born_out ? 1.0f : sp.alpha;
                const float bx = float(sp.x + kMargin), by = float(sp.y + half * 8 + kVMargin);
                const float qx = sp.own16 ? bx + 4096.f : bx;
                constexpr float e = 1.0f / 64.0f;
                const float u0 = u + e, u1 = u + 8 - e, w0 = w + e, w1 = w + 8 - e;
                const float q[] = {x,     y0,     u0, w0, a, qx, by, x + 8, y0,     u1, w0, a, qx, by,
                                   x,     y0 + 8, u0, w1, a, qx, by, x + 8, y0,     u1, w0, a, qx, by,
                                   x + 8, y0 + 8, u1, w1, a, qx, by, x,     y0 + 8, u0, w1, a, qx, by};
                const float gx = (x - fit_x_ - fvx) * float(s), gy = (y0 - fit_y_ - fvy) * float(s);
                const float ax = std::round(gx), ay = std::round(gy);
                bool to_win = figs_on && (std::fabs(gx - ax) > 1e-3f || std::fabs(gy - ay) > 1e-3f);
                if (figs_on && !to_win && !figs_order_old)
                    for (const WinRect& r : win_at)
                        if (x < r.x1 && x + 8 > r.x0 && y0 < r.y1 && y0 + 8 > r.y0) { to_win = true; break; }
                if (to_win) {
                    win_at.push_back({x - 1.0f / float(s), y0 - 1.0f / float(s), x + 8 + 1.0f / float(s), y0 + 8 + 1.0f / float(s)});
                    cast.insert(cast.end(), q, q + 42);
                    const float fx0 = fvx + ax / float(s), fy0 = fvy + ay / float(s);
                    const float fq[] = {fx0,     fy0,     u0, w0, a, qx, by, fx0 + 8, fy0,     u1, w0, a, qx, by,
                                        fx0,     fy0 + 8, u0, w1, a, qx, by, fx0 + 8, fy0,     u1, w0, a, qx, by,
                                        fx0 + 8, fy0 + 8, u1, w1, a, qx, by, fx0,     fy0 + 8, u0, w1, a, qx, by};
                    figs.insert(figs.end(), fq, fq + 42);
                    const float pd = 1.0f / float(s), X0 = x - pd, X1 = x + 8 + pd, Y0 = y0 - pd, Y1 = y0 + 8 + pd;
                    const float U0 = ax - 1, U1 = ax + 8 * float(s) + 1, V0 = ay - 1, V1 = ay + 8 * float(s) + 1;
                    const float wq[] = {X0, Y0, U0, V0, X1, Y0, U1, V0, X0, Y1, U0, V1, X1, Y0, U1, V0, X1, Y1, U1, V1, X0, Y1, U0, V1};
                    win.insert(win.end(), wq, wq + 24);
                } else {
                    vb.insert(vb.end(), q, q + 42);
                }
                const float rx = float(sp.x), ry = float(sp.y + half * 8);
                const float r[] = {rx,     ry,     u,     w,     1, bx, by, rx + 8, ry,     u + 8, w,     1, bx, by,
                                   rx,     ry + 8, u,     w + 8, 1, bx, by, rx + 8, ry,     u + 8, w,     1, bx, by,
                                   rx + 8, ry + 8, u + 8, w + 8, 1, bx, by, rx,     ry + 8, u,     w + 8, 1, bx, by};
                if (raw_now) raw.insert(raw.end(), r, r + 42);
            }
        }
        const uint32_t cast_n = uint32_t(cast.size() / 7);
        if (cast_n) vb.insert(vb.begin(), cast.begin(), cast.end());
        if (!vb.empty()) dev_->upload(spr_vb_, vb.data(), vb.size() * sizeof(float));
        if (cast_n) {
            dev_->upload(figs_vb_, figs.data(), figs.size() * sizeof(float));
            dev_->upload(figs_win_vb_, win.data(), win.size() * sizeof(float));
        }
        if (raw_now && !raw.empty()) dev_->upload(raw_vb_, raw.data(), raw.size() * sizeof(float));
        if (raw_now) {
            raw_dirty_ = false;
            pass_begin(dev_);
            dev_->begin_pass(spr_raw_, nullptr, kClear, false);
            if (!raw.empty()) {
                dev_->bind(sprites_);
                dev_->set4f("uView", -float(kMargin), -float(kVMargin), float(kCanvasW), float(kCanvasH));
                dev_->set1f("uClipX", -1e6f);
                dev_->sampler("uAtlas", atlas_);
                dev_->sampler("uRaw", atlas_);
                dev_->set1f("uAtlasScale", 1.0f);
                dev_->set1f("uSpriteFx", 0.0f);
                dev_->set4f("uSteady", 0, 0, 0, 0);
                dev_->set1f("uFinal", 0.0f);
                dev_->vertices(raw_vb_);
                dev_->draw(uint32_t(raw.size() / 7));
            }
            dev_->end_pass();
            pass_end(dev_, 0, double(spr_raw_->w) * spr_raw_->h);
        }
        pass_begin(dev_);
        dev_->begin_pass(spr_, nullptr, kClear, false);
        if (!vb.empty()) {
            dev_->bind(sprites_);
            dev_->set4f("uView", scene_x - float(frame_.shake_x) + fit_x_, -float(frame_.shake_y) + fit_y_, draw_w, 192);
            dev_->set1f("uClipX", float(frame_.sprite_clip_x));
            dev_->sampler("uAtlas", art_scale_ == 2 ? atlas_hi_ : atlas_);
            dev_->sampler("uRaw", sprite_fx ? spr_raw_ : atlas_);
            dev_->set1f("uAtlasScale", float(art_scale_));
            dev_->set1f("uSpriteFx", sprite_fx ? 1.0f : 0.0f);
            {
                const uint32_t st = frame_.flash_steady;
                dev_->set4f("uSteady", float((st >> 16) & 255) / 255.f, float((st >> 8) & 255) / 255.f, float(st & 255) / 255.f,
                            st ? 1.0f : 0.0f);
            }
            dev_->vertices(spr_vb_);
            if (cast_n) {
                dev_->set1f("uFinal", 2.0f);
                dev_->draw(cast_n);
            }
            dev_->set1f("uFinal", 0.0f);
            if (vb.size() / 7 > cast_n) dev_->draw(uint32_t(vb.size() / 7) - cast_n, cast_n);
        }
        dev_->end_pass();
        if (cast_n && figs_) {
            dev_->begin_pass(figs_, nullptr, kClear, false);
            dev_->bind(sprites_);
            dev_->set4f("uView", fvx, fvy, draw_w, 192);
            dev_->set1f("uClipX", float(frame_.sprite_clip_x));
            dev_->sampler("uAtlas", art_scale_ == 2 ? atlas_hi_ : atlas_);
            dev_->sampler("uRaw", sprite_fx ? spr_raw_ : atlas_);
            dev_->set1f("uAtlasScale", float(art_scale_));
            dev_->set1f("uSpriteFx", sprite_fx ? 1.0f : 0.0f);
            {
                const uint32_t st = frame_.flash_steady;
                dev_->set4f("uSteady", float((st >> 16) & 255) / 255.f, float((st >> 8) & 255) / 255.f, float(st & 255) / 255.f,
                            st ? 1.0f : 0.0f);
            }
            dev_->set1f("uFinal", 1.0f);
            dev_->set1f("uMegaDrive", frame_.art_scale > 0 && frame_.megadrive ? 1.0f : 0.0f);
            dev_->set4f("uTint", frame_.tint_from[0], frame_.tint_from[1], frame_.tint_from[2], frame_.tint_from[3]);
            dev_->set4f("uTintB", frame_.tint_to[0], frame_.tint_to[1], frame_.tint_to[2], frame_.tint_to[3]);
            dev_->set1f("uTintMix", frame_.tint_mix);
            dev_->vertices(figs_vb_);
            dev_->draw(cast_n);
            dev_->end_pass();
            figs_win_n_ = uint32_t(win.size() / 4);
            figs_view_[0] = view_x - float(frame_.shake_x), figs_view_[1] = fvy, figs_view_[2] = view_w, figs_view_[3] = 192;
            figs_at_[0] = float(kMargin) - sx + lag * (fit_ref_ + sdx), figs_at_[1] = float(kVMargin) + lag * frame_.dy;
        }
        pass_end(dev_, 1, double(spr_->w) * spr_->h * (cast_n && figs_ ? 2 : 1));
        if (static const char* dump = getenv("AK_DUMP_SPR"); dump) {
            std::vector<uint32_t> px;
            if (dev_->read(spr_, px)) {
                if (FILE* f = fopen(dump, "wb")) {
                    const int wh[2] = {spr_->w, spr_->h};
                    fwrite(wh, sizeof wh, 1, f), fwrite(px.data(), 4, px.size(), f), fclose(f);
                }
            }
        }

        const uint32_t fill = frame_.backdrop;
        const float fr = float((fill >> 16) & 255) / 255.0f, fg = float((fill >> 8) & 255) / 255.0f, fb = float(fill & 255) / 255.0f;
        const bool sky_on = frame_.art_scale > 0 && frame_.megadrive && !frame_.no_sky_fade && bd_n_ > 0 && skydist_ && sky_ &&
                            !(fb > std::max(fr, fg) + 0.16f) && 0.3f * fr + 0.59f * fg + 0.11f * fb <= 0.36f;
        if (sky_on && sky_dirty_) {
            pass_begin(dev_);
            dev_->begin_pass(sky_, nullptr, kBlack, false);
            dev_->bind(skydist_);
            dev_->sampler("uCanvas", canvas_);
            dev_->sampler("uCanvasHi", art_scale_ == 2 ? canvas_hi_ : canvas_);
            dev_->set1f("uHiScale", float(art_scale_));
            dev_->set2f("uCanvasSize", float(kCanvasW), float(kCanvasH));
            dev_->vertices(quad_vb_);
            dev_->draw(4);
            dev_->end_pass();
            pass_end(dev_, 2, double(sky_->w) * sky_->h);
            sky_dirty_ = false;
        }
        {
            pass_begin(dev_);
            dev_->begin_pass(scene_, nullptr, kBlack, false);
            dev_->bind(composite_old_ ? composite_old_ : composite_);
            dev_->sampler("uSky", sky_on ? sky_ : canvas_);
            dev_->set1f("uSkyOn", sky_on ? 1.0f : 0.0f);
            dev_->sampler("uCanvas", canvas_);
            dev_->sampler("uSprites", spr_);
            dev_->sampler("uCanvasHi", art_scale_ == 2 ? canvas_hi_ : canvas_);
            dev_->set1f("uHiScale", float(art_scale_));
            dev_->sampler("uBackdrop", bd_tex_ ? bd_tex_ : canvas_);
            dev_->set1i("uBdN", bd_n_);
            dev_->set1f("uBdVertical", !frame_.bd_vertical ? -1e6f
                                       : frame_.side_row >= 1 << 19 ? 1e6f
                                       : float(frame_.side_row * 8 - frame_.cam_y) + (1 - v.t) * frame_.cam_dy - fit_y_);
            dev_->uniform("uBdLayer", bd_layer_, sizeof bd_layer_);
            dev_->uniform("uBdMove", bd_move_, sizeof bd_move_);
            const double now = double(frame_.number) + double(v.t);
            static const bool pan_old = getenv("AK_TITLE_PAN_OLD") && atoi(getenv("AK_TITLE_PAN_OLD")) != 0;
            const double pan_base = !pan_old && frame_.bd_pan >= double(1 << 20) ? frame_.bd_pan - std::fmod(frame_.bd_pan, 4096.0) : 0.0;
            const float bd_x = pan_base > 0 ? float(frame_.bd_pan - pan_base) : frame_.bd_x;
            {
                float drift[kMaxLayers * 4] = {};
                for (int i = 0; i < bd_n_; i++) {
                    const float* L = bd_layer_ + i * 4;
                    const float* D = bd_drift_ + i * 4;
                    const int flags = int(bd_move_[i * 4 + 2]);
                    double ox = now * double(D[0]) - pan_base * double(bd_move_[i * 4]), oy = now * double(D[1]);
                    if (L[1] > 0) ox = std::fmod(ox, double(L[1]));
                    if ((flags & 2) && !(flags & 1) && !(flags & 16) && L[2] > 0) oy = std::fmod(oy, double(L[2]));
                    drift[i * 4] = float(ox - double(fit_x_)), drift[i * 4 + 1] = float(oy - double(fit_y_));
                    const float mx = bd_move_[i * 4];
                    drift[i * 4 + 2] = (mx != 0 && (frame_.cam_dx - sdx) != 0) || D[0] != 0 ? 1.0f : 0.0f;
                    drift[i * 4 + 3] = (bd_move_[i * 4 + 1] != 0 && frame_.cam_dy != 0) || D[1] != 0 ? 1.0f : 0.0f;
                    static const bool tie_old = getenv("AK_BD_TIE_OLD") && atoi(getenv("AK_BD_TIE_OLD")) != 0;
                    if (!tie_old && drift[i * 4 + 2] == 0) drift[i * 4] -= 1.0f / 256.0f;
                    if (!tie_old && drift[i * 4 + 3] == 0) drift[i * 4 + 1] -= 1.0f / 256.0f;
                }
                dev_->uniform("uBdDrift", drift, sizeof drift);
            }
            static const bool cover_old = shimmer_old("AK_BD_COVER_OLD");
            static const bool canvas_old = shimmer_old("AK_CANVAS_COVER_OLD");
            const bool fitted = !fitpx_old && post_ == 0 && fit_rows_ && (v.fx == Fx3d::Off || v.fx == Fx3d::Diorama) && !(v.wipe < 1);
            dev_->set4f("uPhase", float(std::fmod(now * 0.12, 6.283185307179586)), cover_old && canvas_old ? 0.0f : draw_w / float(one_w),
                        canvas_old || fitted ? 0.0f : 1.0f, cover_old ? 0.0f : 1.0f);
            auto rgbf = [&](uint32_t c, const char* name) {
                dev_->set3f(name, ((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f);
            };
            const ArtPack::Backdrop* wxb = bd_below_ ? bd_below_ : bd_;
            const bool jumped = wx_last_ < 0 || std::llabs(int64_t(frame_.number) - wx_last_) > 600;
            wx_last_ = int64_t(frame_.number);
            if (frame_.number < wx_epoch_) wx_epoch_ = 0;
            if ((jumped || !(wxb && wxb->fx)) && frame_.number - wx_epoch_ >= (1u << 20)) wx_epoch_ = frame_.number;
            dev_->set1f("uTime", float(frame_.number - wx_epoch_) + v.t);
            dev_->set1i("uWx", wxb ? int(wxb->fx) : 0);
            dev_->set1f("uWxDensity", wxb ? wxb->fx_density : 0.0f);
            dev_->set1f("uField", bd_ ? bd_->field : 1.0f);
            dev_->set4f("uWaterTint", 0, 0, 0, 0);
            dev_->set1f("uWaterY", frame_.megadrive ? float(frame_.water_y) - (frame_.water_y < 4096 ? fit_y_ : 0.0f) : 1e6f);
            dev_->set4f("uBolt", frame_.bolt[0], frame_.bolt[1], frame_.bolt[2],
                        frame_.megadrive ? float(frame_.bolt_layer) : -1.0f);
            rgbf(wxb ? wxb->fx_a : 0, "uWxA");
            rgbf(wxb ? wxb->fx_b : 0, "uWxB");
            dev_->set4f("uTint", frame_.tint_from[0], frame_.tint_from[1], frame_.tint_from[2], frame_.tint_from[3]);
            dev_->set4f("uTintB", frame_.tint_to[0], frame_.tint_to[1], frame_.tint_to[2], frame_.tint_to[3]);
            dev_->set1f("uTintMix", frame_.tint_mix);
            dev_->set4f("uGradeMul", frame_.grade_mul[0], frame_.grade_mul[1], frame_.grade_mul[2],
                        frame_.grade_mul[0] != 1 || frame_.grade_mul[1] != 1 || frame_.grade_mul[2] != 1 ||
                                frame_.grade_add[0] != 0 || frame_.grade_add[1] != 0 || frame_.grade_add[2] != 0
                            ? 1.0f
                            : 0.0f);
            dev_->set4f("uGradeAdd", frame_.grade_add[0], frame_.grade_add[1], frame_.grade_add[2], 0);
            {
                float lt[8], ls[8], lh[8];
                for (int i = 0; i < 2; i++) {
                    const Frame::Light& L = frame_.light[i];
                    lt[i * 4] = L.x - fit_x_, lt[i * 4 + 1] = L.y - fit_y_, lt[i * 4 + 2] = L.rx, lt[i * 4 + 3] = L.ry;
                    ls[i * 4] = L.step[0], ls[i * 4 + 1] = L.step[1], ls[i * 4 + 2] = L.step[2], ls[i * 4 + 3] = L.rings;
                    lh[i * 4] = L.tiles, lh[i * 4 + 1] = lh[i * 4 + 2] = lh[i * 4 + 3] = 0;
                }
                dev_->uniform("uLight", lt, sizeof lt);
                dev_->uniform("uLightStep", ls, sizeof ls);
                dev_->uniform("uLightTile", lh, sizeof lh);
            }
            dev_->set1f("uVignette", frame_.vignette);
            dev_->set1f("uMegaDrive", frame_.art_scale > 0 && frame_.megadrive ? 1.0f : 0.0f);
            dev_->set2f("uBdCam", bd_x - sx - (1 - v.t) * (frame_.cam_dx - sdx), frame_.bd_up + (1 - v.t) * frame_.cam_dy);
            dev_->set4f("uView", scene_x - float(frame_.shake_x), -float(frame_.shake_y), draw_w, 192);
            dev_->set2f("uOrigin", float(kMargin) - sx + fit_x_, float(kVMargin) + fit_y_);
            dev_->set2f("uCanvasSize", float(kCanvasW), float(kCanvasH));
            dev_->set1f("uLag", 1 - v.t);
            if (static const bool mlog = getenv("AK_MOTION_LOG") != nullptr; mlog) {
                const float lag = 1 - v.t, tiles = -float(frame_.cam_x) + sx - lag * (frame_.line_dx[kVMargin + 96] + sdx);
                fprintf(stderr, "motion f%u t %.3f tiles %.4f bd", frame_.number, v.t, tiles);
                const float bcx = bd_x - sx - lag * (frame_.cam_dx - sdx);
                for (int i = 0; i < bd_n_; i++) fprintf(stderr, " %.4f:%.4f", bd_move_[i * 4], -bcx * bd_move_[i * 4]);
                fprintf(stderr, " spr");
                for (const Sprite& sp : frame_.sprites) {
                    const float ex = sub ? (sp.alex ? frame_.alex_x : frame_.sub_x) : 0, edx = sub ? (sp.alex ? frame_.alex_dx : frame_.sub_dx) : 0;
                    fprintf(stderr, " %d:%d:%d:%.4f:%.4f", sp.index, sp.tile, int(sp.alex), sp.y - lag * sp.dy, sp.x + ex - lag * (sp.dx + edx));
                    if (static const bool mdx = getenv("AK_MOTION_DX") != nullptr; mdx)
                        fprintf(stderr, ":%d:%.2f:%.2f:%.2f:%u", sp.x, sp.dx, sp.alpha, sp.born_x, sp.ent);
                }
                fprintf(stderr, "\n");
            }
            {
                float ldx[kCanvasH];
                for (int i = 0; i < kCanvasH; i++) ldx[i] = frame_.line_dx[i] + sdx;
                dev_->uniform("uLineDx", ldx, sizeof ldx);
            }
            dev_->set1f("uDy", frame_.dy);
            const uint32_t b = frame_.backdrop;
            dev_->set3f("uFill", ((b >> 16) & 255) / 255.0f, ((b >> 8) & 255) / 255.0f, (b & 255) / 255.0f);
            dev_->set1i("uFx", int(v.fx));
            dev_->uniform("uSprCells", spr_cells, sizeof spr_cells);
            dev_->set1f("uStrength", v.strength);
            dev_->vertices(quad_vb_);
            for (int eye = 0; eye < (sbs ? 2 : 1); eye++) {
                dev_->viewport(eye * one_w, 0, one_w, sh);
                dev_->set1f("uEye", sbs ? (eye ? 1.0f : -1.0f) : 0.0f);
                dev_->draw(4);
            }
            dev_->end_pass();
            pass_end(dev_, 3, double(sbs ? 2 * one_w : one_w) * sh);
            post_in_ = scene_;
            if (v.wipe < 1 && !sbs) {
                use_original();
                dev_->begin_pass(scene_, nullptr, nullptr, false);
                dev_->bind(copy_);
                dev_->set4f("uIris", 0, 0, -1, 1);
                dev_->set1f("uSpan", view_w / 256.0f);
                dev_->set1f("uWipe", std::max(0.0f, v.wipe));
                dev_->set1f("uDissolve", 2.0f);
                dev_->sampler("uTex", original_);
                dev_->vertices(quad_vb_);
                dev_->viewport(0, 0, one_w, sh);
                dev_->draw(4);
                dev_->end_pass();
            }
        }
    } else {
        figs_win_n_ = 0;
        use_original();
        dev_->begin_pass(scene_, nullptr, kBlack, false);
        dev_->bind(copy_);
        dev_->set4f("uIris", 0, 0, -1, 1);
        dev_->set1f("uSpan", 1.0f);
        dev_->set1f("uWipe", 2.0f);
        dev_->set1f("uDissolve", 2.0f);
        dev_->sampler("uTex", original_);
        dev_->vertices(quad_vb_);
        dev_->draw(4);
        dev_->end_pass();
        post_in_ = scene_;
    }
    if (enh && frame_.black > 0 && !black_) {
        black_ = dev_->texture(4, 4, gfx::Format::RGBA8, gfx::kTarget | gfx::kSampled, gfx::Filter::Nearest);
        if (black_) dev_->begin_pass(black_, nullptr, kBlack, false), dev_->end_pass();
    }
    if (enh && frame_.black > 0 && black_) {
        dev_->begin_pass(scene_, nullptr, nullptr, false);
        dev_->bind(copy_);
        dev_->set4f("uIris", 0, 0, -1, 1);
        dev_->set1f("uSpan", 1.0f);
        dev_->set1f("uWipe", 2.0f);
        dev_->set1f("uDissolve", std::clamp(1.0f - frame_.black, 0.0f, 0.999f));
        dev_->set1f("uPx", std::max(1.0f, float(scene_->h) / float(sms::kHeight)));
        dev_->sampler("uTex", black_);
        dev_->vertices(quad_vb_);
        dev_->viewport(0, 0, scene_->w, scene_->h);
        dev_->draw(4);
        dev_->end_pass();
    }
    if (v.snap_black) {
        if (!snap_ || snap_->w != scene_->w || snap_->h != scene_->h) {
            dev_->destroy(snap_);
            snap_ = dev_->texture(scene_->w, scene_->h, gfx::Format::RGBA8, gfx::kTarget | gfx::kSampled, gfx::Filter::Nearest);
        }
        if (snap_) dev_->begin_pass(snap_, nullptr, kBlack, false), dev_->end_pass();
    }
    if (v.dissolve < 1 && snap_) {
        dev_->begin_pass(scene_, nullptr, nullptr, false);
        dev_->bind(copy_);
        dev_->set4f("uIris", 0, 0, -1, 1);
        dev_->set1f("uSpan", (float(scene_->w) / float(scene_->h)) / (float(snap_->w) / float(snap_->h)));
        dev_->set1f("uWipe", 2.0f);
        dev_->set1f("uDissolve", std::max(0.0f, v.dissolve));
        dev_->set1f("uPx", std::max(1.0f, float(scene_->h) / float(sms::kHeight)));
        dev_->sampler("uTex", snap_);
        dev_->vertices(quad_vb_);
        dev_->viewport(0, 0, scene_->w, scene_->h);
        dev_->draw(4);
        dev_->end_pass();
    }
    if (v.iris >= 0) {
        const float asp = float(scene_->w) / float(std::max(1, scene_->h));
        const float cx = (v.iris_x - scene_x) / draw_w, cy = v.iris_y / 192.0f;
        const float far = std::max(std::hypot(std::max(cx, 1 - cx) * asp, std::max(cy, 1 - cy)), 0.01f);
        if (scene_ == snap_ || !snap_) use_original();
        dev_->begin_pass(scene_, nullptr, nullptr, false);
        dev_->bind(copy_);
        dev_->set4f("uIris", cx, cy, v.iris * far, asp);
        dev_->set1f("uSpan", 1.0f);
        dev_->set1f("uWipe", 2.0f);
        dev_->set1f("uDissolve", 2.0f);
        dev_->set1f("uPx", 1.0f);
        dev_->sampler("uTex", scene_ == snap_ ? original_ : (snap_ ? snap_ : original_));
        dev_->vertices(quad_vb_);
        dev_->viewport(0, 0, scene_->w, scene_->h);
        dev_->draw(4);
        dev_->end_pass();
    }
    scene_kept_ = !(enh && v.wipe < 1 && !sbs) && !(v.dissolve < 1 && snap_) && !(v.iris >= 0);
    if (v.snap) {
        if (!snap_ || snap_->w != scene_->w || snap_->h != scene_->h) {
            dev_->destroy(snap_);
            snap_ = dev_->texture(scene_->w, scene_->h, gfx::Format::RGBA8, gfx::kTarget | gfx::kSampled, gfx::Filter::Nearest);
        }
    }
    if (v.snap && snap_) {
        dev_->begin_pass(snap_, nullptr, kBlack, false);
        dev_->bind(copy_);
        dev_->set4f("uIris", 0, 0, -1, 1);
        dev_->set1f("uSpan", 1.0f);
        dev_->set1f("uWipe", 2.0f);
        dev_->set1f("uDissolve", 2.0f);
        dev_->sampler("uTex", scene_);
        dev_->vertices(quad_vb_);
        dev_->viewport(0, 0, scene_->w, scene_->h);
        dev_->draw(4);
        dev_->end_pass();
    }
}

void Renderer::draw_rect(int win_w, int win_h, float x, float y, float w, float h, uint32_t rgba) {
    (void)win_w, (void)win_h;
    if (measuring) return measure(y, y + h);
    const float u = 15 * 8 + 1, t = 5 * 8 + 1;
    const float q[] = {x, y, u, t, x + w, y, u, t, x, y + h, u, t, x + w, y, u, t, x + w, y + h, u, t, x, y + h, u, t};
    push_quad(q, rgba);
}

void Renderer::push_quad(const float* q, uint32_t rgba) {
    const float c[4] = {((rgba >> 24) & 255) / 255.0f, ((rgba >> 16) & 255) / 255.0f, ((rgba >> 8) & 255) / 255.0f, (rgba & 255) / 255.0f};
    for (int v = 0; v < 6; v++) {
        text_vb_data_.insert(text_vb_data_.end(), q + v * 4, q + v * 4 + 4);
        text_vb_data_.insert(text_vb_data_.end(), c, c + 4);
    }
}

void Renderer::draw_text(int win_w, int win_h, const Text& t) {
    (void)win_w, (void)win_h;
    if (measuring) return measure(t.y - 4 * t.size, t.y + 12 * t.size);
    if (glyph_gen_ != glyph::generation()) upload_glyphs();
    float x = t.x;
    const float k = t.size;
    constexpr float e = 1.0f / 64.0f;
    glyph::each(t.s, [&](int ch, int slot) {
        if (slot < 0) {
            const int g = ch - 32;
            if (g > 0 && g < 95) {
                const float u = float((g % 16) * 8) + e, w = float((g / 16) * 8) + e, u8 = u + 8 - 2 * e, w8 = w + 8 - 2 * e;
                const float q[] = {x,         t.y,         u,  w,  x + 8 * k, t.y,         u8, w,
                                   x,         t.y + 8 * k, u,  w8, x + 8 * k, t.y,         u8, w,
                                   x + 8 * k, t.y + 8 * k, u8, w8, x,         t.y + 8 * k, u,  w8};
                push_quad(q, t.rgba);
            }
            x += 9 * k;
            return;
        }
        if (slot < kGlyphCells) {
            const float u = float((slot % 64) * 16) + e, w = float(kGlyphTop + (slot / 64) * 16) + e, y = t.y - 4 * k;
            const float u16 = u + 16 - 2 * e, w16 = w + 16 - 2 * e;
            const float q[] = {x,          y,          u,   w,   x + 16 * k, y,          u16, w,
                               x,          y + 16 * k, u,   w16, x + 16 * k, y,          u16, w,
                               x + 16 * k, y + 16 * k, u16, w16, x,          y + 16 * k, u,   w16};
            push_quad(q, t.rgba);
        }
        x += float(glyph::at(slot).adv) * k;
    });
}

void Renderer::finish() {
    if (!target_) return;
    if (!text_vb_data_.empty()) dev_->upload(text_vb_, text_vb_data_.data(), text_vb_data_.size() * sizeof(float));
    const float span = post_in_ && scene_ && post_in_->w == scene_->w ? scene_span_ : 1.0f;
    if (post_in_ && (show_x_ != post_fit_x_ || show_y_ != post_fit_y_ || span != post_span_)) {
        const float u = -show_x_ / post_in_w_ * span, w = -show_y_ / 192.0f;
        const float pv[] = {0, 0, 0, 1, u,        w,     0, 0, 1, 0, 0, 1, u + span, w,     0, 0,
                            0, 1, 0, 1, u,        w + 1, 0, 0, 1, 1, 0, 1, u + span, w + 1, 0, 0};
        dev_->upload(post_vb_, pv, sizeof pv);
        post_fit_x_ = show_x_, post_fit_y_ = show_y_, post_span_ = span;
    }
    pass_begin(dev_);
    dev_->begin_pass(target_, nullptr, kBlack, false);
    if (post_in_) {
        dev_->viewport(out_x, out_y, out_w, out_h);
        dev_->bind(posts_[post_]);
        const float mvp[16] = {2, 0, 0, 0, 0, -2, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
        dev_->uniform("MVPMatrix", mvp, sizeof mvp);
        dev_->set2f("TextureSize", post_in_w_, 192);
        dev_->set2f("InputSize", post_in_w_, 192);
        dev_->set2f("OutputSize", post_ == 0 ? float(out_w) / span : float(out_w), float(out_h));
        dev_->set1i("FrameCount", int(frame_count_));
        dev_->set1i("FrameDirection", 1);
        static const bool md_snap_old = getenv("AK_MD_SNAP_OLD") && atoi(getenv("AK_MD_SNAP_OLD")) != 0;
        dev_->set1f("MegaDrive", frame_.megadrive && md_snap_old ? 1.0f : 0.0f);
        static const bool area_old = shimmer_old("AK_SHARP_OLD");
        dev_->set1f("AreaOld", area_old ? 1.0f : 0.0f);
        for (const ShaderParam& p : params_) dev_->set1f(p.name.c_str(), p.value);
        dev_->sampler("Texture", post_in_);

        dev_->vertices(post_vb_);
        dev_->draw(4);
        if (figs_win_n_ && figs_ && figs_pipe_ && post_in_ == scene_ && post_ == 0) {
            dev_->bind(figs_pipe_);
            dev_->set4f("uView", figs_view_[0], figs_view_[1], figs_view_[2], figs_view_[3]);
            dev_->set2f("uSpan", float(figs_->w) * scene_span_ / float(std::max(1, out_w)), float(figs_->h) / float(std::max(1, out_h)));
            dev_->set4f("uCanvasAt", figs_at_[0], figs_at_[1], float(kCanvasW), float(kCanvasH));
            dev_->sampler("uFigs", figs_);
            dev_->sampler("uCanvas", canvas_);
            dev_->vertices(figs_win_vb_);
            dev_->draw(figs_win_n_);
        }
        dev_->viewport(0, 0, target_->w, target_->h);
    }
    if (!text_vb_data_.empty()) {
        dev_->bind(text_);
        dev_->set2f("uWin", float(target_->w), float(target_->h));
        dev_->sampler("uFont", font_);
        dev_->vertices(text_vb_);
        dev_->draw(uint32_t(text_vb_data_.size() / 8));
    }
    dev_->end_pass();
    pass_end(dev_, 4, double(out_w) * out_h);
    target_ = nullptr;
}

}
