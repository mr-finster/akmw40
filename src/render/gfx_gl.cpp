#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
#include "gfx.h"
#include "gl.h"
#include "gpu_shaders.h"
#ifdef __EMSCRIPTEN__
#include <emscripten/html5.h>
#endif

namespace gfx {
namespace {
namespace gen = render::gen;

struct GLTex : Texture {
    GLuint id = 0;
};
struct GLBuf : Buffer {
    GLuint id = 0;
};
struct Block {
    const gen::Stage* st = nullptr;
    std::vector<uint8_t> data;
    GLuint ubo = 0;
    bool dirty = true;
};
struct GLPipe : Pipeline {
    PipelineDesc d;
    GLuint prog = 0;
    Block blk[2];
    struct A {
        GLuint loc;
        int comps;
        uint32_t offset;
        uint8_t slot;
    };
    std::vector<A> attrs;
    GLTex* tex[16] = {};
    bool pending = false, failed = false;
    std::string err;
    GLuint vs = 0, fs = 0;
    const gen::Program* pr = nullptr;
    GLint flip_loc = -2;
    std::string name;
};

bool parallel_compile() {
#ifdef __EMSCRIPTEN__
    static const int on = [] {
        if (const char* e = getenv("AK_GL_PARALLEL"); e && atoi(e) == 0) return 0;
        const int ok = emscripten_webgl_enable_extension(emscripten_webgl_get_current_context(), "KHR_parallel_shader_compile") ? 1 : 0;
        fprintf(stderr, "graphics: shaders compiled %s\n", ok ? "in the background (KHR_parallel_shader_compile)" : "waited for (no KHR_parallel_shader_compile)");
        return ok;
    }();
    return on != 0;
#else
    return false;
#endif
}

const gen::Program* find_program(const char* name) {
    for (int i = 0; i < gen::kProgramCount; i++)
        if (!strcmp(gen::kPrograms[i].name, name)) return &gen::kPrograms[i];
    return nullptr;
}

void formats(Format f, GLint& internal, GLenum& fmt, GLenum& type) {
    switch (f) {
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
    case Format::BGRA8: internal = GL_RGBA8, fmt = GL_RGBA, type = GL_UNSIGNED_BYTE; break;
#else
    case Format::BGRA8: internal = GL_RGBA8, fmt = GL_BGRA, type = GL_UNSIGNED_INT_8_8_8_8_REV; break;
#endif
    case Format::RGBA8: internal = GL_RGBA8, fmt = GL_RGBA, type = GL_UNSIGNED_BYTE; break;
    case Format::R8: internal = GL_R8, fmt = GL_RED, type = GL_UNSIGNED_BYTE; break;
    case Format::RG8: internal = GL_RG8, fmt = GL_RG, type = GL_UNSIGNED_BYTE; break;
    case Format::Depth: internal = GL_DEPTH_COMPONENT32F, fmt = GL_DEPTH_COMPONENT, type = GL_FLOAT; break;
    }
}
int texel_bytes(Format f) { return f == Format::R8 ? 1 : f == Format::RG8 ? 2 : 4; }

GLuint compile(GLenum type, const char* src, const char* what, std::string* err, bool wait = true) {
    GLuint s = glCreateShader(type);
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
    std::string es = src;
    if (es.rfind("#version 330", 0) == 0) {
        const size_t eol = es.find('\n');
        es = "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\n"
             "precision highp sampler2DShadow;\n" + es.substr(eol == std::string::npos ? es.size() : eol + 1);
    }
    src = es.c_str();
#endif
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    if (!wait) return s;
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096] = {};
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        if (err) *err = std::string(what) + ": " + log;
        glDeleteShader(s);
        return 0;
    }
    return s;
}

class GLDevice final : public Device {
public:
    GLDevice() {
        glGenVertexArrays(1, &vao_);
        glBindVertexArray(vao_);
    }
    ~GLDevice() override {
        for (auto& [k, f] : fbos_) glDeleteFramebuffers(1, &f);
        if (window_) destroy(window_);
        glDeleteVertexArrays(1, &vao_);
    }
    const char* driver() const override { return "opengl"; }

    Texture* texture(int w, int h, Format f, unsigned usage, Filter filter, bool compare) override {
        auto* t = new GLTex;
        t->w = w, t->h = h, t->format = f, t->filter = filter, t->compare = compare;
        (void)usage;
        GLint internal = GL_RGBA8;
        GLenum fmt = GL_RGBA, type = GL_UNSIGNED_BYTE;
        formats(f, internal, fmt, type);
        glGenTextures(1, &t->id);
        glBindTexture(GL_TEXTURE_2D, t->id);
        glTexImage2D(GL_TEXTURE_2D, 0, internal, w, h, 0, fmt, type, nullptr);
        const GLint fl = filter == Filter::Linear ? GL_LINEAR : GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, fl);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, fl);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (compare) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        }
        return t;
    }
    void upload(Texture* t, int x, int y, int w, int h, const void* data, int row_pixels) override {
        if (w <= 0 || h <= 0) return;
        GLint internal = GL_RGBA8;
        GLenum fmt = GL_RGBA, type = GL_UNSIGNED_BYTE;
        formats(t->format, internal, fmt, type);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLTex*>(t)->id);
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
        if (t->format == Format::BGRA8 && data) {
            std::vector<uint32_t>& swapped = swap_buf_;
            if (swapped.size() < size_t(w) * h) swapped.resize(size_t(w) * h);
            uint32_t* dst = swapped.data();
            for (int r = 0; r < h; r++) {
                const uint32_t* src = static_cast<const uint32_t*>(data) + size_t(r) * row_pixels;
                for (int c = 0; c < w; c++) {
                    const uint32_t p = src[c];
                    dst[c] = (p & 0xff00ff00u) | ((p >> 16) & 0xffu) | ((p & 0xffu) << 16);
                }
                dst += w;
            }
            data = swapped.data(), row_pixels = w;
        }
#endif
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, row_pixels);
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, fmt, type, data);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        (void)texel_bytes;
    }
    Buffer* buffer(size_t bytes) override {
        auto* b = new GLBuf;
        glGenBuffers(1, &b->id);
        b->size = 0;
        (void)bytes;
        return b;
    }
    void upload(Buffer* b, const void* data, size_t bytes) override {
        auto* gb = static_cast<GLBuf*>(b);
        glBindBuffer(GL_ARRAY_BUFFER, gb->id);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(bytes), data, GL_DYNAMIC_DRAW);
        gb->size = bytes;
    }
    Pipeline* pipeline(const PipelineDesc& d, std::string* err) override {
        const gen::Program* pr = find_program(d.program);
        if (!pr) {
            if (err) *err = std::string("no program ") + d.program;
            return nullptr;
        }
        const bool bg = parallel_compile();
        std::string vs_text = pr->vs->glsl;
        bool flips = false;
        if (d.to_window) {
            static const char kFlip[] = "gl_Position.y = -gl_Position.y;";
            const size_t at = vs_text.rfind(kFlip), eol = vs_text.find('\n');
            if (at != std::string::npos && eol != std::string::npos && eol < at) {
                vs_text.replace(at, sizeof kFlip - 1, "gl_Position.y *= akFlipY;");
                vs_text.insert(eol + 1, "uniform float akFlipY;\n");
                flips = true;
            }
        }
        GLuint v = compile(GL_VERTEX_SHADER, vs_text.c_str(), d.program, err, !bg);
        if (!v) return nullptr;
        std::string fs_text = pr->fs->glsl;
        if (const char* dd = getenv("AK_GL_FS_DUMP")) {
            if (FILE* fo = fopen((std::string(dd) + "/" + d.program + ".glsl").c_str(), "wb")) fputs(fs_text.c_str(), fo), fclose(fo);
        }
        if (const char* di = getenv("AK_GL_FS_DIR")) {
            if (FILE* fi = fopen((std::string(di) + "/" + d.program + ".glsl").c_str(), "rb")) {
                std::string t;
                char buf[65536];
                for (size_t n; (n = fread(buf, 1, sizeof buf, fi)) > 0;) t.append(buf, n);
                fclose(fi), fs_text = t;
                fprintf(stderr, "gfx: %s's fragment shader from %s\n", d.program, di);
            }
        }
        GLuint f = compile(GL_FRAGMENT_SHADER, fs_text.c_str(), d.program, err, !bg);
        if (!f) {
            glDeleteShader(v);
            return nullptr;
        }
        auto* p = new GLPipe;
        p->d = d;
        p->pr = pr;
        p->name = d.program;
        p->d.program = p->name.c_str();
        p->flip_loc = flips ? -1 : -2;
        p->prog = glCreateProgram();
        glAttachShader(p->prog, v);
        glAttachShader(p->prog, f);
        glLinkProgram(p->prog);
        for (int i = 0; i < pr->vs->n_inputs; i++) {
            const gen::Input& in = pr->vs->inputs[i];
            const VertexAttr* a = nullptr;
            for (const VertexAttr& x : d.attrs)
                if (!strcmp(x.name, in.name)) a = &x;
            if (!a) {
                if (err) *err = std::string(d.program) + ": no vertex attribute for " + in.name;
                glDeleteShader(v), glDeleteShader(f);
                destroy(p);
                return nullptr;
            }
            p->attrs.push_back({in.location, int(a->type), a->offset, a->slot});
        }
        p->vs = v, p->fs = f;
        if (bg) {
            p->pending = true;
            return p;
        }
        if (!linked(p, err)) {
            destroy(p);
            return nullptr;
        }
        return p;
    }
    bool ready(Pipeline* pp, std::string* err) override {
        auto* p = static_cast<GLPipe*>(pp);
        if (!p) return false;
        if (p->pending) {
            GLint done = 0;
            glGetProgramiv(p->prog, GL_COMPLETION_STATUS_KHR, &done);
            if (!done) return false;
            static const bool keep_old = getenv("AK_LINK_ERR_OLD") && atoi(getenv("AK_LINK_ERR_OLD")) != 0;
            if (!linked(p, keep_old ? err : &p->err)) p->failed = true;
        }
        if (p->failed && err && !p->err.empty()) *err = std::move(p->err);
        return !p->failed;
    }
    bool linked(GLPipe* p, std::string* err) {
        p->pending = false;
        const PipelineDesc& d = p->d;
        const gen::Program* pr = p->pr;
        GLint ok = 0;
        glGetProgramiv(p->prog, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[4096] = {};
            glGetProgramInfoLog(p->prog, sizeof log, nullptr, log);
            for (GLuint sh : {p->vs, p->fs}) {
                GLint sok = 1;
                if (sh) glGetShaderiv(sh, GL_COMPILE_STATUS, &sok);
                if (!sok && !log[0]) glGetShaderInfoLog(sh, sizeof log, nullptr, log);
            }
            const GLubyte* rn = glGetString(GL_RENDERER);
            if (err) *err = std::string(d.program) + ": link: " + (log[0] ? log : "(no reason given)") + " [" +
                            (rn ? reinterpret_cast<const char*>(rn) : "?") + "]";
            return false;
        }
        if (p->vs) glDeleteShader(p->vs);
        if (p->fs) glDeleteShader(p->fs);
        p->vs = p->fs = 0;
        glUseProgram(p->prog);
        const gen::Stage* st[2] = {pr->vs, pr->fs};
        for (int s = 0; s < 2; s++) {
            Block& b = p->blk[s];
            b.st = st[s];
            if (!st[s]->ubo_size) continue;
            b.data.assign(st[s]->ubo_size, 0);
            const GLuint idx = glGetUniformBlockIndex(p->prog, st[s]->ubo_name);
            if (idx != GL_INVALID_INDEX) {
                glUniformBlockBinding(p->prog, idx, GLuint(s));
                GLint size = 0;
                glGetActiveUniformBlockiv(p->prog, idx, GL_UNIFORM_BLOCK_DATA_SIZE, &size);
                if (size > GLint(b.data.size())) {
                    fprintf(stderr, "gfx: %s's %s block %zu bytes, this GL's %d: made that big\n", d.program, st[s]->ubo_name, b.data.size(), int(size));
                    b.data.resize(size_t(size), 0);
                }
            }
            glGenBuffers(1, &b.ubo);
            glBindBuffer(GL_UNIFORM_BUFFER, b.ubo);
            glBufferData(GL_UNIFORM_BUFFER, GLsizeiptr(b.data.size()), b.data.data(), GL_DYNAMIC_DRAW);
        }
        for (int i = 0; i < pr->fs->n_samplers; i++) {
            const GLint loc = glGetUniformLocation(p->prog, pr->fs->samplers[i].name);
            if (loc >= 0) glUniform1i(loc, pr->fs->samplers[i].binding);
        }
        glUseProgram(cur_ ? cur_->prog : 0);
        return true;
    }
    void destroy(Texture* t) override {
        if (!t) return;
        auto* g = static_cast<GLTex*>(t);
        for (auto it = fbos_.begin(); it != fbos_.end();) {
            if (it->first.first == g->id || it->first.second == g->id) {
                glDeleteFramebuffers(1, &it->second);
                it = fbos_.erase(it);
            } else {
                ++it;
            }
        }
        glDeleteTextures(1, &g->id);
        delete g;
    }
    void destroy(Buffer* b) override {
        if (!b) return;
        glDeleteBuffers(1, &static_cast<GLBuf*>(b)->id);
        delete b;
    }
    void destroy(Pipeline* p) override {
        if (!p) return;
        auto* g = static_cast<GLPipe*>(p);
        if (cur_ == g) cur_ = nullptr;
        for (Block& b : g->blk)
            if (b.ubo) glDeleteBuffers(1, &b.ubo);
        if (g->vs) glDeleteShader(g->vs);
        if (g->fs) glDeleteShader(g->fs);
        glDeleteProgram(g->prog);
        delete g;
    }

    Texture* begin_frame(int* w, int* h) override {
        if (!w || !h || *w <= 0 || *h <= 0) return nullptr;
        static const bool direct_old = getenv("AK_GL_DIRECT_OLD") && atoi(getenv("AK_GL_DIRECT_OLD")) != 0;
        direct_ = !direct_old && !keep_;
        tq_begin();
        if (direct_) {
            back_.id = 0, back_.w = *w, back_.h = *h, back_.format = Format::RGBA8;
            return &back_;
        }
        if (!window_ || window_->w != *w || window_->h != *h) {
            if (window_) destroy(window_);
            window_ = static_cast<GLTex*>(texture(*w, *h, Format::RGBA8, kTarget | kSampled, Filter::Nearest, false));
        }
        return window_;
    }
    void begin_pass(Texture* color, Texture* depth, const float* clear_color, bool clear_depth) override {
        const GLuint c = color ? static_cast<GLTex*>(color)->id : 0, dd = depth ? static_cast<GLTex*>(depth)->id : 0;
        to_back_ = color == &back_;
        target_h_ = color ? color->h : 0;
        glBindFramebuffer(GL_FRAMEBUFFER, to_back_ ? 0 : fbo(c, dd));
        Texture* t = color ? color : depth;
        glViewport(0, 0, t->w, t->h);
        glDisable(GL_SCISSOR_TEST);
        GLbitfield mask = 0;
        if (color && clear_color) {
            glClearColor(clear_color[0], clear_color[1], clear_color[2], clear_color[3]);
            mask |= GL_COLOR_BUFFER_BIT;
        }
        if (depth && clear_depth) {
            glDepthMask(1);
            glClearDepth(1.0);
            mask |= GL_DEPTH_BUFFER_BIT;
        }
        if (mask) glClear(mask);
    }
    void viewport(int x, int y, int w, int h) override { glViewport(x, to_back_ ? target_h_ - y - h : y, w, h); }
    void bind(Pipeline* p) override {
        cur_ = static_cast<GLPipe*>(p);
        if (cur_->pending) {
            std::string e;
            if (!linked(cur_, &e)) cur_->failed = true, fprintf(stderr, "gfx: %s\n", e.c_str());
        }
        glUseProgram(cur_->prog);
        if (cur_->d.blend) {
            glEnable(GL_BLEND);
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        } else {
            glDisable(GL_BLEND);
        }
        if (cur_->d.depth) {
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LESS);
            glDepthMask(1);
        } else {
            glDisable(GL_DEPTH_TEST);
        }
        glDisable(GL_CULL_FACE);
    }
    void uniform(const char* name, const void* data, size_t bytes) override {
        if (!cur_) return;
        bool found = false;
        for (Block& b : cur_->blk) {
            if (!b.st) continue;
            for (int i = 0; i < b.st->n_uniforms; i++) {
                const gen::Uniform& u = b.st->uniforms[i];
                if (strcmp(u.name, name)) continue;
                found = true;
                const auto* src = static_cast<const uint8_t*>(data);
                const size_t n = u.count <= 1 ? 1 : std::min<size_t>(u.count, bytes / u.size);
                for (size_t e = 0; e < n; e++)
                    memcpy(&b.data[u.offset + e * u.stride], src + e * u.size, std::min<size_t>(u.size, bytes - e * u.size));
                b.dirty = true;
            }
        }
        if (!found && getenv("GFX_DEBUG")) fprintf(stderr, "gfx: %s has no uniform %s\n", cur_->d.program, name);
    }
    void sampler(const char* name, Texture* t) override {
        if (!cur_) return;
        const gen::Stage* fs = cur_->blk[1].st;
        for (int i = 0; i < fs->n_samplers; i++)
            if (!strcmp(fs->samplers[i].name, name)) cur_->tex[fs->samplers[i].binding] = static_cast<GLTex*>(t);
    }
    void vertices(Buffer* b, int slot) override { vb_[slot] = static_cast<GLBuf*>(b); }
    void draw(uint32_t count, uint32_t first) override {
        if (!cur_ || !count) return;
        if (cur_->flip_loc != -2) {
            if (cur_->flip_loc == -1) cur_->flip_loc = glGetUniformLocation(cur_->prog, "akFlipY");
            if (cur_->flip_loc >= 0) glUniform1f(cur_->flip_loc, to_back_ ? 1.0f : -1.0f);
        }
        for (int s = 0; s < 2; s++) {
            Block& b = cur_->blk[s];
            if (!b.ubo) continue;
            if (b.dirty) {
                glBindBuffer(GL_UNIFORM_BUFFER, b.ubo);
                glBufferSubData(GL_UNIFORM_BUFFER, 0, GLsizeiptr(b.data.size()), b.data.data());
                b.dirty = false;
            }
            glBindBufferBase(GL_UNIFORM_BUFFER, GLuint(s), b.ubo);
        }
        const gen::Stage* fs = cur_->blk[1].st;
        for (int i = 0; i < fs->n_samplers; i++) {
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(GL_TEXTURE_2D, cur_->tex[i] ? cur_->tex[i]->id : 0);
        }
        glActiveTexture(GL_TEXTURE0);
        for (GLuint l = 0; l < 8; l++) glDisableVertexAttribArray(l);
        for (const GLPipe::A& a : cur_->attrs) {
            if (!vb_[a.slot]) continue;
            glBindBuffer(GL_ARRAY_BUFFER, vb_[a.slot]->id);
            glEnableVertexAttribArray(a.loc);
            glVertexAttribPointer(a.loc, a.comps, GL_FLOAT, 0, GLsizei(cur_->d.stride[a.slot]), (const void*)(uintptr_t)a.offset);
            glVertexAttribDivisor(a.loc, a.slot == 1 ? 1 : 0);
        }
        glDrawArrays(cur_->d.strip ? GL_TRIANGLE_STRIP : GL_TRIANGLES, GLint(first), GLsizei(count));
    }
    void end_pass() override {}
    void end_frame() override {
        if (direct_) {
            if (cap_on_) {
                const int y0 = std::clamp(cap_y0_, 0, back_.h), y1 = std::clamp(cap_y1_, y0, back_.h), n = y1 - y0;
                std::vector<uint32_t> px(size_t(back_.w) * size_t(n)), row(size_t(back_.w));
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
                glPixelStorei(GL_PACK_ALIGNMENT, 4);
                if (n > 0) glReadPixels(0, back_.h - y1, back_.w, n, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
                for (int y = 0; y < n / 2; y++) {
                    uint32_t* a = px.data() + size_t(y) * back_.w;
                    uint32_t* b = px.data() + size_t(n - 1 - y) * back_.w;
                    memcpy(row.data(), a, size_t(back_.w) * 4), memcpy(a, b, size_t(back_.w) * 4), memcpy(b, row.data(), size_t(back_.w) * 4);
                }
                cap_.push_back(std::move(px));
                cap_w_ = back_.w, cap_h_ = n;
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            tq_end();
            return;
        }
        if (!window_) {
            tq_end();
            return;
        }
        if (cap_on_) {
            const int y0 = std::clamp(cap_y0_, 0, window_->h), y1 = std::clamp(cap_y1_, y0, window_->h);
            std::vector<uint32_t> px(size_t(window_->w) * size_t(y1 - y0));
            glBindFramebuffer(GL_FRAMEBUFFER, fbo(window_->id, 0));
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            if (y1 > y0) glReadPixels(0, y0, window_->w, y1 - y0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            cap_.push_back(std::move(px));
            cap_w_ = window_->w, cap_h_ = y1 - y0;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo(window_->id, 0));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBlitFramebuffer(0, 0, window_->w, window_->h, 0, window_->h, window_->w, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        tq_end();
    }
    GpuTime take_gpu_time() override {
        GpuTime g;
        if (tq_state_ != 1) return g;
        g.kind = "its time";
        g.ms.swap(tq_ms_);
        return g;
    }
    bool read(Texture* t, std::vector<uint32_t>& rgba) override {
        rgba.assign(size_t(t->w) * t->h, 0);
        const bool back = t == &back_;
        glBindFramebuffer(GL_FRAMEBUFFER, back ? 0 : fbo(static_cast<GLTex*>(t)->id, 0));
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, t->w, t->h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        if (back) {
            std::vector<uint32_t> row(size_t(t->w));
            for (int y = 0; y < t->h / 2; y++) {
                uint32_t* a = rgba.data() + size_t(y) * t->w;
                uint32_t* b = rgba.data() + size_t(t->h - 1 - y) * t->w;
                memcpy(row.data(), a, size_t(t->w) * 4), memcpy(a, b, size_t(t->w) * 4), memcpy(b, row.data(), size_t(t->w) * 4);
            }
        }
        return glGetError() == GL_NO_ERROR;
    }
    void finish() override {
#ifdef __EMSCRIPTEN__
        unsigned char px[4];
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
#else
        glFinish();
#endif
    }
    void set_keep(bool on) override { keep_ = on; }
    bool keeps() const override { return window_ != nullptr && !direct_; }
    void set_capture(bool on, int y0, int y1) override { cap_on_ = on, cap_y0_ = y0, cap_y1_ = y1; }
    bool captured(std::vector<std::vector<uint32_t>>& pics, int* w, int* h) override {
        pics = std::move(cap_);
        cap_.clear();
        if (w) *w = cap_w_;
        if (h) *h = cap_h_;
        return !pics.empty();
    }

private:
    std::vector<uint32_t> swap_buf_;
    int tq_state_ = -1;
    bool tq_es_ = false;
    GLuint tq_[4] = {};
    bool tq_busy_[4] = {}, tq_skip_[4] = {};
    int tq_cur_ = -1;
    std::vector<float> tq_ms_;
    void tq_init() {
        tq_state_ = 0;
        if (getenv("AK_GPU_TIME_OLD") && atoi(getenv("AK_GPU_TIME_OLD")) != 0) return;
        if (!glGenQueries || !glBeginQuery || !glEndQuery || !glGetQueryObjectuiv) return;
        const GLubyte* ver = glGetString(GL_VERSION);
        const std::string v = ver ? reinterpret_cast<const char*>(ver) : "";
        tq_es_ = v.find("OpenGL ES") != std::string::npos || v.find("WebGL") != std::string::npos;
        if (tq_es_) {
            bool have = false;
            GLint n = 0;
            if (glGetIntegerv && glGetStringi) {
                glGetIntegerv(GL_NUM_EXTENSIONS, &n);
                for (GLint i = 0; i < n && !have; i++) {
                    const GLubyte* e = glGetStringi(GL_EXTENSIONS, GLuint(i));
                    have = e && strstr(reinterpret_cast<const char*>(e), "EXT_disjoint_timer_query") != nullptr;
                }
            }
            while (glGetError() != GL_NO_ERROR) {}
            if (!have) return;
        }
        while (glGetError() != GL_NO_ERROR) {}
        glGenQueries(4, tq_);
        if (glGetError() != GL_NO_ERROR || !tq_[0]) return;
        glBeginQuery(GL_TIME_ELAPSED, tq_[0]);
        glEndQuery(GL_TIME_ELAPSED);
        if (glGetError() != GL_NO_ERROR) {
            while (glGetError() != GL_NO_ERROR) {}
            if (glDeleteQueries) glDeleteQueries(4, tq_);
            return;
        }
        tq_busy_[0] = true, tq_skip_[0] = true;
        tq_state_ = 1;
    }
    void tq_begin() {
        if (tq_state_ < 0) tq_init();
        if (tq_state_ != 1) return;
        if (tq_cur_ >= 0) tq_end();
        for (int i = 0; i < 4; i++) {
            if (!tq_busy_[i]) continue;
            GLuint done = 0;
            glGetQueryObjectuiv(tq_[i], GL_QUERY_RESULT_AVAILABLE, &done);
            if (!done) continue;
            GLuint ns = 0;
            glGetQueryObjectuiv(tq_[i], GL_QUERY_RESULT, &ns);
            tq_busy_[i] = false;
            const bool skip = tq_skip_[i];
            tq_skip_[i] = false;
            GLint disjoint = 0;
            if (tq_es_ && glGetIntegerv) glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjoint);
            if (disjoint || skip) continue;
            if (tq_ms_.size() < 1024) tq_ms_.push_back(float(double(ns) / 1e6));
        }
        for (int i = 0; i < 4 && tq_cur_ < 0; i++)
            if (!tq_busy_[i]) tq_cur_ = i;
        if (tq_cur_ >= 0) glBeginQuery(GL_TIME_ELAPSED, tq_[tq_cur_]);
    }
    void tq_end() {
        if (tq_cur_ < 0) return;
        glEndQuery(GL_TIME_ELAPSED);
        tq_busy_[tq_cur_] = true, tq_cur_ = -1;
    }
    bool cap_on_ = false;
    int cap_y0_ = 0, cap_y1_ = 0, cap_w_ = 0, cap_h_ = 0;
    std::vector<std::vector<uint32_t>> cap_;
    GLuint vao_ = 0;
    GLPipe* cur_ = nullptr;
    GLBuf* vb_[2] = {};
    GLTex* window_ = nullptr;
    GLTex back_;
    bool direct_ = false, keep_ = false, to_back_ = false;
    int target_h_ = 0;
    std::map<std::pair<GLuint, GLuint>, GLuint> fbos_;
    GLuint fbo(GLuint color, GLuint depth) {
        auto it = fbos_.find({color, depth});
        if (it != fbos_.end()) return it->second;
        GLuint f;
        glGenFramebuffers(1, &f);
        glBindFramebuffer(GL_FRAMEBUFFER, f);
        if (color) {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
        } else {
            glDrawBuffer(GL_NONE);
            glReadBuffer(GL_NONE);
        }
        if (depth) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) fprintf(stderr, "gfx: framebuffer incomplete\n");
        fbos_[{color, depth}] = f;
        return f;
    }
};

}

Device* make_gl_device(std::string* err) {
    (void)err;
    return new GLDevice;
}

}
