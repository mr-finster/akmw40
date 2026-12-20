#pragma once
#include "glyphs.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "frame.h"
#include "gfx.h"

namespace render {

extern int g_shake_x, g_shake_y;
extern const int8_t kShake[10][2];
extern bool g_shake_on;


enum class Fx3d { Off = 0, Diorama, Anaglyph, SideBySide };

struct ShaderParam {
    std::string name, desc;
    float value, def, min, max, step;
};

inline int scene_scale(int h, int cap, int art_scale) {
    int s = std::min(cap, std::max(1, int(std::ceil(double(h) / 192.0))));
    if (art_scale == 2) s = std::min(std::max(cap, 4), std::max(2, s + (s & 1)));
    return s;
}

struct View {
    bool enhanced = true;
    float aspect = 4.0f / 3;
    float t = 1;
    Fx3d fx = Fx3d::Off;
    float strength = 1;
    bool integer_scale = false;
    int scale = 0;
    float wipe = 2;
    bool snap = false;
    float dissolve = 2;
    bool snap_black = false;
    float iris = -1, iris_x = 128, iris_y = 96;
    bool sub_px = false;
};

struct Text {
    float x, y, size;
    uint32_t rgba;
    std::string s;
};

inline uint8_t g_ink_cols[95], g_ink_rows[95];
inline void note_ink(int g, int r, int c) {
    if (g >= 0 && g < 95) g_ink_cols[g] |= uint8_t(1 << c), g_ink_rows[g] |= uint8_t(1 << r);
}
inline void ink_box(const std::string& s, float size, float& x0, float& x1, float& y0, float& y1) {
    x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    float cx = 0;
    glyph::each(s, [&](int ch, int slot) {
        if (slot >= 0) {
            const glyph::G& g = glyph::at(slot);
            if (g.ix1 >= g.ix0) {
                x0 = std::min(x0, cx + float(g.ix0) * size), x1 = std::max(x1, cx + float(g.ix1 + 1) * size);
                y0 = std::min(y0, float(g.iy0) * size), y1 = std::max(y1, float(g.iy1 + 1) * size);
            }
            cx += float(g.adv) * size;
            return;
        }
        const int g = ch - 32;
        if (g > 0 && g < 95 && g_ink_cols[g]) {
            int c0 = 0, c1 = 7, r0 = 0, r1 = 7;
            while (!(g_ink_cols[g] >> c0 & 1)) c0++;
            while (!(g_ink_cols[g] >> c1 & 1)) c1--;
            while (!(g_ink_rows[g] >> r0 & 1)) r0++;
            while (!(g_ink_rows[g] >> r1 & 1)) r1--;
            x0 = std::min(x0, cx + float(c0) * size), x1 = std::max(x1, cx + float(c1 + 1) * size);
            y0 = std::min(y0, float(r0) * size), y1 = std::max(y1, float(r1 + 1) * size);
        }
        cx += 9 * size;
    });
    if (x1 < x0) x0 = 0, x1 = glyph::text_width(s, size) - size, y0 = 0, y1 = 8 * size;
}

class Renderer {
public:
    bool init(gfx::Device* dev, std::string* err);
    void shutdown();
    void set_frame(const Frame& f, const uint32_t* original, const sms::FrameRecord* rec = nullptr);
    bool set_shader(int index, std::string* err);
    std::vector<ShaderParam>& params() { return params_; }
    void draw(gfx::Texture* target, const View& v, uint32_t frame_count);
    void draw_rect(int win_w, int win_h, float x, float y, float w, float h, uint32_t rgba);
    void draw_text(int win_w, int win_h, const Text& t);
    bool measuring = false;
    float measured_top = 0, measured_bottom = 0;
    float measured_need_w = 0;
    void need_width(float px) {
        if (measuring) measured_need_w = std::max(measured_need_w, px);
    }
    void measure(float top, float bottom) {
        measured_top = std::min(measured_top, top), measured_bottom = std::max(measured_bottom, bottom);
    }
    void finish();
    static float text_width(const std::string& s, float size) { return glyph::text_width(s, size); }
    void set_rom_font(const uint8_t* punct, const uint8_t* from48);
    int out_x = 0, out_y = 0, out_w = 0, out_h = 0;
    int scene_scale_used = 0, scene_w = 0, scene_h = 0;
    gfx::Device* device() { return dev_; }
    bool art_ready();
    bool art_failed() const { return art_failed_; }
    bool make_art(std::string* err);
    float art_progress(float* secs = nullptr);
    static inline bool pass_timer_allowed = false;

private:
    gfx::Device* dev_ = nullptr;
    gfx::Texture *canvas_ = nullptr, *atlas_ = nullptr, *original_ = nullptr, *font_ = nullptr;
    static constexpr int kFontTexW = 1024, kFontTexH = 1024, kGlyphTop = 64, kGlyphCells = 64 * ((kFontTexH - kGlyphTop) / 16);
    int glyph_gen_ = -1;
    void upload_glyphs();
    gfx::Texture *canvas_hi_ = nullptr, *atlas_hi_ = nullptr;
    int art_scale_ = 1;
    const ArtPack::Backdrop* bd_ = nullptr;
    const ArtPack::Backdrop* bd_above_ = nullptr;
    const ArtPack::Backdrop* bd_below_ = nullptr;
    bool bd_by_colour_ = false;
    static constexpr int kMaxLayers = 20;
    gfx::Texture* bd_tex_ = nullptr;
    int bd_n_ = 0;
    float bd_layer_[kMaxLayers * 4] = {}, bd_move_[kMaxLayers * 4] = {}, bd_drift_[kMaxLayers * 4] = {};
    struct BdCached {
        const ArtPack::Backdrop *bd = nullptr, *above = nullptr, *below = nullptr;
        bool by_colour = false;
        uint64_t sig = 0, used = 0;
        gfx::Texture* tex = nullptr;
        int n = 0;
        float layer[kMaxLayers * 4] = {}, move[kMaxLayers * 4] = {}, drift[kMaxLayers * 4] = {};
    };
    static constexpr size_t kBdCache = 6;
    std::vector<BdCached> bd_cache_;
    uint64_t bd_use_ = 0;
    gfx::Texture *scene_ = nullptr, *spr_ = nullptr, *snap_ = nullptr;
    gfx::Texture* black_ = nullptr;
    gfx::Texture* spr_raw_ = nullptr;
    gfx::Buffer *quad_vb_ = nullptr, *spr_vb_ = nullptr, *post_vb_ = nullptr, *text_vb_ = nullptr;
    gfx::Buffer* raw_vb_ = nullptr;
    gfx::Pipeline *composite_ = nullptr, *sprites_ = nullptr, *copy_ = nullptr, *text_ = nullptr;
    gfx::Pipeline* composite_old_ = nullptr;
    gfx::Pipeline* skydist_ = nullptr;
    bool art_ready_ = false, art_failed_ = false;
    double art_wait_from_ = -1;
    gfx::Texture* sky_ = nullptr;
    bool sky_dirty_ = true;
    bool raw_dirty_ = true;
    uint64_t frame_gen_ = 0;
    struct SceneKey {
        uint64_t gen = ~0ull;
        bool enh = false, sbs = false;
        float view_w = 0;
        int w = 0, h = 0;
        float t = 0;
        int fx = 0;
        float strength = 0;
        bool sub_px = false;
        const gfx::Texture* scene = nullptr;
        float fit_x = 0, fit_y = 0;
        bool figs = false;
        bool operator==(const SceneKey&) const = default;
    };
    SceneKey scene_key_;
    bool scene_kept_ = false;
    uint32_t wx_epoch_ = 0;
    int64_t wx_last_ = -1;
    std::vector<gfx::Pipeline*> posts_;
    int post_ = 0;
    Frame frame_{};
    bool have_frame_ = false;
    std::vector<uint32_t> sent_canvas_, sent_canvas_hi_, sent_atlas_, sent_atlas_hi_;
    void upload_changed(gfx::Texture* t, const uint32_t* px, int w, int h, std::vector<uint32_t>& sent);
    std::vector<uint32_t> orig_px_;
    bool orig_dirty_ = false;
    std::unique_ptr<sms::FrameRecord> orig_rec_;
    bool orig_from_rec_ = false;
    void use_original();
    static bool upload_old();
    std::vector<ShaderParam> params_;
    gfx::Texture* target_ = nullptr;
    gfx::Texture* post_in_ = nullptr;
    float post_in_w_ = 256;
    float fit_x_ = 0, fit_y_ = 0, show_x_ = 0, show_y_ = 0, post_fit_x_ = 1e9f, post_fit_y_ = 1e9f;
    float scene_span_ = 1, post_span_ = 1;
    bool fit_rows_ = false;
    float fit_ref_ = 0;
    gfx::Texture* figs_ = nullptr;
    gfx::Pipeline* figs_pipe_ = nullptr;
    gfx::Buffer* figs_vb_ = nullptr;
    gfx::Buffer* figs_win_vb_ = nullptr;
    uint32_t figs_win_n_ = 0;
    float figs_view_[4] = {0, 0, 1, 1}, figs_at_[2] = {0, 0};
    uint32_t frame_count_ = 0;
    std::vector<float> text_vb_data_;
    void push_quad(const float* q, uint32_t rgba);
    void ensure_targets(int w, int h, int sw, int sh);
};

struct BuiltinShader {
    const char* name;
    const char* source;
};
extern const BuiltinShader kBuiltinShaders[];
extern const int kBuiltinShaderCount;

}
