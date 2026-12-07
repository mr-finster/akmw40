#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include "gfx.h"
#include "gl.h"
#include "gpu_shaders.h"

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
};

const gen::Program* find_program(const char* name) {
    for (int i = 0; i < gen::kProgramCount; i++)
        if (!strcmp(gen::kPrograms[i].name, name)) return &gen::kPrograms[i];
    return nullptr;
}

void formats(Format f, GLint& internal, GLenum& fmt, GLenum& type) {
    switch (f) {
    case Format::BGRA8: internal = GL_RGBA8, fmt = GL_BGRA, type = GL_UNSIGNED_INT_8_8_8_8_REV; break;
    case Format::RGBA8: internal = GL_RGBA8, fmt = GL_RGBA, type = GL_UNSIGNED_BYTE; break;
    case Format::R8: internal = GL_R8, fmt = GL_RED, type = GL_UNSIGNED_BYTE; break;
    case Format::RG8: internal = GL_RG8, fmt = GL_RG, type = GL_UNSIGNED_BYTE; break;
    case Format::Depth: internal = GL_DEPTH_COMPONENT32F, fmt = GL_DEPTH_COMPONENT, type = GL_FLOAT; break;
    }
}
int texel_bytes(Format f) { return f == Format::R8 ? 1 : f == Format::RG8 ? 2 : 4; }

GLuint compile(GLenum type, const char* src, const char* what, std::string* err) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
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
        GLuint v = compile(GL_VERTEX_SHADER, pr->vs->glsl, d.program, err);
        if (!v) return nullptr;
        GLuint f = compile(GL_FRAGMENT_SHADER, pr->fs->glsl, d.program, err);
        if (!f) {
            glDeleteShader(v);
            return nullptr;
        }
        auto* p = new GLPipe;
        p->d = d;
        p->prog = glCreateProgram();
        glAttachShader(p->prog, v);
        glAttachShader(p->prog, f);
        glLinkProgram(p->prog);
        glDeleteShader(v);
        glDeleteShader(f);
        GLint ok = 0;
        glGetProgramiv(p->prog, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[4096] = {};
            glGetProgramInfoLog(p->prog, sizeof log, nullptr, log);
            if (err) *err = std::string(d.program) + ": link: " + log;
            glDeleteProgram(p->prog);
            delete p;
            return nullptr;
        }
        glUseProgram(p->prog);
        const gen::Stage* st[2] = {pr->vs, pr->fs};
        for (int s = 0; s < 2; s++) {
            Block& b = p->blk[s];
            b.st = st[s];
            if (!st[s]->ubo_size) continue;
            b.data.assign(st[s]->ubo_size, 0);
            const GLuint idx = glGetUniformBlockIndex(p->prog, st[s]->ubo_name);
            if (idx != GL_INVALID_INDEX) glUniformBlockBinding(p->prog, idx, GLuint(s));
            glGenBuffers(1, &b.ubo);
            glBindBuffer(GL_UNIFORM_BUFFER, b.ubo);
            glBufferData(GL_UNIFORM_BUFFER, GLsizeiptr(b.data.size()), b.data.data(), GL_DYNAMIC_DRAW);
        }
        for (int i = 0; i < pr->fs->n_samplers; i++) {
            const GLint loc = glGetUniformLocation(p->prog, pr->fs->samplers[i].name);
            if (loc >= 0) glUniform1i(loc, pr->fs->samplers[i].binding);
        }
        for (int i = 0; i < pr->vs->n_inputs; i++) {
            const gen::Input& in = pr->vs->inputs[i];
            const VertexAttr* a = nullptr;
            for (const VertexAttr& x : d.attrs)
                if (!strcmp(x.name, in.name)) a = &x;
            if (!a) {
                if (err) *err = std::string(d.program) + ": no vertex attribute for " + in.name;
                destroy(p);
                return nullptr;
            }
            p->attrs.push_back({in.location, int(a->type), a->offset, a->slot});
        }
        return p;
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
        glDeleteProgram(g->prog);
        delete g;
    }

    Texture* begin_frame(int* w, int* h) override {
        if (!w || !h || *w <= 0 || *h <= 0) return nullptr;
        if (!window_ || window_->w != *w || window_->h != *h) {
            if (window_) destroy(window_);
            window_ = static_cast<GLTex*>(texture(*w, *h, Format::RGBA8, kTarget | kSampled, Filter::Nearest, false));
        }
        return window_;
    }
    void begin_pass(Texture* color, Texture* depth, const float* clear_color, bool clear_depth) override {
        const GLuint c = color ? static_cast<GLTex*>(color)->id : 0, dd = depth ? static_cast<GLTex*>(depth)->id : 0;
        glBindFramebuffer(GL_FRAMEBUFFER, fbo(c, dd));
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
    void viewport(int x, int y, int w, int h) override { glViewport(x, y, w, h); }
    void bind(Pipeline* p) override {
        cur_ = static_cast<GLPipe*>(p);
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
        if (!window_) return;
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
    }
    bool read(Texture* t, std::vector<uint32_t>& rgba) override {
        rgba.assign(size_t(t->w) * t->h, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo(static_cast<GLTex*>(t)->id, 0));
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, t->w, t->h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        return glGetError() == GL_NO_ERROR;
    }
    void finish() override { glFinish(); }
    bool keeps() const override { return window_ != nullptr; }
    void set_capture(bool on, int y0, int y1) override { cap_on_ = on, cap_y0_ = y0, cap_y1_ = y1; }
    bool captured(std::vector<std::vector<uint32_t>>& pics, int* w, int* h) override {
        pics = std::move(cap_);
        cap_.clear();
        if (w) *w = cap_w_;
        if (h) *h = cap_h_;
        return !pics.empty();
    }

private:
    bool cap_on_ = false;
    int cap_y0_ = 0, cap_y1_ = 0, cap_w_ = 0, cap_h_ = 0;
    std::vector<std::vector<uint32_t>> cap_;
    GLuint vao_ = 0;
    GLPipe* cur_ = nullptr;
    GLBuf* vb_[2] = {};
    GLTex* window_ = nullptr;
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
