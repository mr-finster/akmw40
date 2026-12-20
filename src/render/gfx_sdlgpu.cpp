#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include "gfx.h"
#include "gpu_shaders.h"

namespace gfx {
namespace {
namespace gen = render::gen;

struct GTex : Texture {
    SDL_GPUTexture* t = nullptr;
    bool owned = true;
};
struct GBuf : Buffer {
    SDL_GPUBuffer* b = nullptr;
    size_t cap = 0;
};
struct Block {
    const gen::Stage* st = nullptr;
    std::vector<uint8_t> data;
    bool dirty = true;
};
struct GPipe : Pipeline {
    PipelineDesc d;
    SDL_GPUGraphicsPipeline* p = nullptr;
    Block blk[2];
    GTex* tex[16] = {};
    bool slot1 = false;
};

const gen::Program* find_program(const char* name) {
    for (int i = 0; i < gen::kProgramCount; i++)
        if (!strcmp(gen::kPrograms[i].name, name)) return &gen::kPrograms[i];
    return nullptr;
}

int texel_bytes(Format f) { return f == Format::R8 ? 1 : f == Format::RG8 ? 2 : 4; }

class SDLDevice final : public Device {
public:
    SDLDevice(SDL_GPUDevice* d, SDL_Window* w) : dev_(d), win_(w) {}
    ~SDLDevice() override {
        if (cmd_) end_frame();
        tm_stop();
        SDL_WaitForGPUIdle(dev_);
        for (SDL_GPUSampler* s : samp_)
            if (s) SDL_ReleaseGPUSampler(dev_, s);
        if (tb_) SDL_ReleaseGPUTransferBuffer(dev_, tb_);
        for (CapWait& c : cap_wait_) SDL_ReleaseGPUFence(dev_, c.fence), cap_free_.push_back(c.tb);
        for (SDL_GPUTransferBuffer* tb : cap_free_) SDL_ReleaseGPUTransferBuffer(dev_, tb);
        if (cap_tex_.t) SDL_ReleaseGPUTexture(dev_, cap_tex_.t);
        if (win_) SDL_ReleaseWindowFromGPUDevice(dev_, win_);
        SDL_DestroyGPUDevice(dev_);
    }

    bool init(bool vsync, std::string* err) {
        const SDL_GPUShaderFormat have = SDL_GetGPUShaderFormats(dev_);
        if (have & SDL_GPU_SHADERFORMAT_MSL) shader_fmt_ = SDL_GPU_SHADERFORMAT_MSL;
        else if (have & SDL_GPU_SHADERFORMAT_SPIRV) shader_fmt_ = SDL_GPU_SHADERFORMAT_SPIRV;
        else if ((have & SDL_GPU_SHADERFORMAT_DXIL) && gen::kPrograms[0].vs->dxil_size) shader_fmt_ = SDL_GPU_SHADERFORMAT_DXIL;
        else {
            if (err) *err = "no shader format this GPU takes";
            return false;
        }
        swap_fmt_ = win_ ? SDL_GetGPUSwapchainTextureFormat(dev_, win_) : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        for (SDL_GPUTextureFormat f : {SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREFORMAT_D24_UNORM, SDL_GPU_TEXTUREFORMAT_D16_UNORM})
            if (SDL_GPUTextureSupportsFormat(dev_, f, SDL_GPU_TEXTURETYPE_2D,
                                             SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
                depth_fmt_ = f;
                break;
            }
        if (depth_fmt_ == SDL_GPU_TEXTUREFORMAT_INVALID) {
            if (err) *err = "no depth format";
            return false;
        }
        for (int i = 0; i < 4; i++) {
            SDL_GPUSamplerCreateInfo si{};
            const bool lin = i & 1, cmp = i & 2;
            si.min_filter = si.mag_filter = lin ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
            si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
            si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            si.enable_compare = cmp;
            si.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
            if (!(samp_[i] = SDL_CreateGPUSampler(dev_, &si))) {
                if (err) *err = std::string("sampler: ") + SDL_GetError();
                return false;
            }
        }
        set_vsync(vsync);
        return true;
    }

    const char* driver() const override { return SDL_GetGPUDeviceDriver(dev_); }

    Texture* texture(int w, int h, Format f, unsigned usage, Filter filter, bool compare) override {
        SDL_GPUTextureCreateInfo ci{};
        ci.type = SDL_GPU_TEXTURETYPE_2D;
        ci.format = format(f);
        ci.width = Uint32(std::max(1, w));
        ci.height = Uint32(std::max(1, h));
        ci.layer_count_or_depth = 1;
        ci.num_levels = 1;
        ci.sample_count = SDL_GPU_SAMPLECOUNT_1;
        if (usage & kSampled) ci.usage |= SDL_GPU_TEXTUREUSAGE_SAMPLER;
        if (usage & kTarget) ci.usage |= f == Format::Depth ? SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET : SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        SDL_GPUTexture* t = SDL_CreateGPUTexture(dev_, &ci);
        if (!t) {
            fprintf(stderr, "gfx: texture %dx%d: %s\n", w, h, SDL_GetError());
            return nullptr;
        }
        auto* g = new GTex;
        g->t = t;
        g->w = w, g->h = h, g->format = f, g->filter = filter, g->compare = compare;
        return g;
    }
    void upload(Texture* t, int x, int y, int w, int h, const void* data, int row_pixels) override {
        if (!t || w <= 0 || h <= 0) return;
        const int bpp = texel_bytes(t->format);
        const size_t row = size_t(w) * bpp, bytes = row * h;
        Staging st = stage(bytes);
        auto* src = static_cast<const uint8_t*>(data);
        for (int r = 0; r < h; r++) memcpy(st.ptr + r * row, src + size_t(r) * row_pixels * bpp, row);
        unstage(st);
        if (!st.tb) return;
        SDL_GPUTextureTransferInfo from{};
        from.transfer_buffer = st.tb;
        from.offset = st.offset;
        from.pixels_per_row = Uint32(w);
        from.rows_per_layer = Uint32(h);
        SDL_GPUTextureRegion to{};
        to.texture = static_cast<GTex*>(t)->t;
        to.x = Uint32(x), to.y = Uint32(y), to.w = Uint32(w), to.h = Uint32(h), to.d = 1;
        SDL_UploadToGPUTexture(copy_pass(), &from, &to, false);
        done(st);
    }
    Buffer* buffer(size_t bytes) override {
        (void)bytes;
        return new GBuf;
    }
    void upload(Buffer* b, const void* data, size_t bytes) override {
        if (!bytes) return;
        auto* g = static_cast<GBuf*>(b);
        if (bytes > g->cap) {
            if (g->b) SDL_ReleaseGPUBuffer(dev_, g->b);
            SDL_GPUBufferCreateInfo ci{};
            ci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
            ci.size = Uint32(std::max(bytes, g->cap * 3 / 2));
            g->b = SDL_CreateGPUBuffer(dev_, &ci);
            g->cap = g->b ? ci.size : 0;
            if (!g->b) {
                fprintf(stderr, "gfx: buffer %zu: %s\n", bytes, SDL_GetError());
                return;
            }
        }
        g->size = bytes;
        Staging st = stage(bytes);
        memcpy(st.ptr, data, bytes);
        unstage(st);
        if (!st.tb) return;
        SDL_GPUTransferBufferLocation from{st.tb, st.offset};
        SDL_GPUBufferRegion to{g->b, 0, Uint32(bytes)};
        SDL_UploadToGPUBuffer(copy_pass(), &from, &to, true);
        done(st);
    }
    Pipeline* pipeline(const PipelineDesc& d, std::string* err) override {
        const gen::Program* pr = find_program(d.program);
        if (!pr) {
            if (err) *err = std::string("no program ") + d.program;
            return nullptr;
        }
        SDL_GPUShader* sh[2] = {};
        const gen::Stage* st[2] = {pr->vs, pr->fs};
        for (int s = 0; s < 2; s++) {
            SDL_GPUShaderCreateInfo ci{};
            ci.format = shader_fmt_;
            ci.stage = s ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
            if (shader_fmt_ == SDL_GPU_SHADERFORMAT_MSL) {
                ci.code = reinterpret_cast<const Uint8*>(st[s]->msl);
                ci.code_size = strlen(st[s]->msl);
                ci.entrypoint = "main0";
            } else if (shader_fmt_ == SDL_GPU_SHADERFORMAT_SPIRV) {
                ci.code = st[s]->spv;
                ci.code_size = st[s]->spv_size;
                ci.entrypoint = "main";
            } else {
                ci.code = st[s]->dxil;
                ci.code_size = st[s]->dxil_size;
                ci.entrypoint = "main";
            }
            ci.num_samplers = st[s]->n_samplers;
            ci.num_uniform_buffers = st[s]->ubo_size ? 1 : 0;
            if (!(sh[s] = SDL_CreateGPUShader(dev_, &ci))) {
                if (err) *err = std::string(d.program) + (s ? " fragment" : " vertex") + " shader: " + SDL_GetError();
                if (sh[0]) SDL_ReleaseGPUShader(dev_, sh[0]);
                return nullptr;
            }
        }
        std::vector<SDL_GPUVertexAttribute> attrs;
        bool slot1 = false;
        for (int i = 0; i < pr->vs->n_inputs; i++) {
            const gen::Input& in = pr->vs->inputs[i];
            const VertexAttr* a = nullptr;
            for (const VertexAttr& x : d.attrs)
                if (!strcmp(x.name, in.name)) a = &x;
            if (!a) {
                if (err) *err = std::string(d.program) + ": no vertex attribute for " + in.name;
                SDL_ReleaseGPUShader(dev_, sh[0]);
                SDL_ReleaseGPUShader(dev_, sh[1]);
                return nullptr;
            }
            SDL_GPUVertexAttribute va{};
            va.location = in.location;
            va.buffer_slot = a->slot;
            va.format = a->type == Attr::F1 ? SDL_GPU_VERTEXELEMENTFORMAT_FLOAT
                      : a->type == Attr::F2 ? SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2
                      : a->type == Attr::F3 ? SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3
                                            : SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
            va.offset = a->offset;
            attrs.push_back(va);
            slot1 |= a->slot == 1;
        }
        SDL_GPUVertexBufferDescription vbd[2] = {};
        vbd[0].slot = 0;
        vbd[0].pitch = d.stride[0];
        vbd[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
        vbd[1].slot = 1;
        vbd[1].pitch = d.stride[1];
        vbd[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
        SDL_GPUColorTargetDescription ctd{};
        ctd.format = d.to_window ? swap_fmt_ : format(d.color_format);
        if (d.blend) {
            ctd.blend_state.enable_blend = true;
            ctd.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            ctd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            ctd.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            ctd.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            ctd.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            ctd.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        }
        SDL_GPUGraphicsPipelineCreateInfo ci{};
        ci.vertex_shader = sh[0];
        ci.fragment_shader = sh[1];
        ci.vertex_input_state.vertex_buffer_descriptions = vbd;
        ci.vertex_input_state.num_vertex_buffers = slot1 ? 2 : 1;
        ci.vertex_input_state.vertex_attributes = attrs.data();
        ci.vertex_input_state.num_vertex_attributes = Uint32(attrs.size());
        ci.primitive_type = d.strip ? SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP : SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        ci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        ci.depth_stencil_state.enable_depth_test = d.depth;
        ci.depth_stencil_state.enable_depth_write = d.depth;
        ci.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
        ci.target_info.color_target_descriptions = &ctd;
        ci.target_info.num_color_targets = d.color ? 1 : 0;
        ci.target_info.has_depth_stencil_target = d.depth;
        ci.target_info.depth_stencil_format = depth_fmt_;
        SDL_GPUGraphicsPipeline* gp = SDL_CreateGPUGraphicsPipeline(dev_, &ci);
        SDL_ReleaseGPUShader(dev_, sh[0]);
        SDL_ReleaseGPUShader(dev_, sh[1]);
        if (!gp) {
            if (err) *err = std::string(d.program) + ": pipeline: " + SDL_GetError();
            return nullptr;
        }
        auto* p = new GPipe;
        p->d = d;
        p->p = gp;
        p->slot1 = slot1;
        for (int s = 0; s < 2; s++) {
            p->blk[s].st = st[s];
            p->blk[s].data.assign(st[s]->ubo_size, 0);
        }
        return p;
    }
    void destroy(Texture* t) override {
        if (!t) return;
        auto* g = static_cast<GTex*>(t);
        if (g->owned && g->t) SDL_ReleaseGPUTexture(dev_, g->t);
        delete g;
    }
    void destroy(Buffer* b) override {
        if (!b) return;
        auto* g = static_cast<GBuf*>(b);
        if (g->b) SDL_ReleaseGPUBuffer(dev_, g->b);
        delete g;
    }
    void destroy(Pipeline* p) override {
        if (!p) return;
        auto* g = static_cast<GPipe*>(p);
        if (cur_ == g) cur_ = nullptr;
        SDL_ReleaseGPUGraphicsPipeline(dev_, g->p);
        delete g;
    }

    Texture* begin_frame(int* w, int* h) override {
        command_buffer();
        if (!win_) return nullptr;
        window_.owned = false;
        window_.format = Format::BGRA8;
        acquired_ = false;
        if (late_) {
            int pw = 0, ph = 0;
            SDL_GetWindowSizeInPixels(win_, &pw, &ph);
            if (pw <= 0 || ph <= 0) return nullptr;
            window_.t = nullptr;
            window_.w = pw, window_.h = ph;
            acquire_ms_ = 0;
        } else if (!acquire_now()) {
            return nullptr;
        }
        if (w) *w = window_.w;
        if (h) *h = window_.h;
        if (cap_on_ || keep_on_) {
            if (!cap_tex_.t || cap_tex_.w != window_.w || cap_tex_.h != window_.h) {
                if (cap_tex_.t) SDL_ReleaseGPUTexture(dev_, cap_tex_.t);
                SDL_GPUTextureCreateInfo ci{};
                ci.type = SDL_GPU_TEXTURETYPE_2D;
                ci.format = swap_fmt_;
                ci.width = Uint32(window_.w), ci.height = Uint32(window_.h);
                ci.layer_count_or_depth = 1, ci.num_levels = 1;
                ci.sample_count = SDL_GPU_SAMPLECOUNT_1;
                ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
                cap_tex_.t = SDL_CreateGPUTexture(dev_, &ci);
                cap_tex_.w = window_.w, cap_tex_.h = window_.h, cap_tex_.format = Format::BGRA8;
            }
            cap_frame_ = cap_tex_.t != nullptr;
            if (cap_frame_) return &cap_tex_;
        }
        return &window_;
    }
    bool set_frames_in_flight(int n) override {
        end_copy();
        if (pass_) end_pass();
        if (!SDL_SetGPUAllowedFramesInFlight(dev_, Uint32(std::clamp(n, 1, 3)))) return false;
        fif_ = std::clamp(n, 1, 3);
        return true;
    }
    int frames_in_flight() const override { return fif_; }
    void note_frames_in_flight(int n) { fif_ = n; }
    void set_acquire_late(bool on) override { late_ = on; }
    double acquire_ms() const override { return acquire_ms_; }
    void begin_pass(Texture* color, Texture* depth, const float* clear_color, bool clear_depth) override {
        end_copy();
        command_buffer();
        if (color == &window_ && !acquired_) {
            if (pass_) end_pass();
            if (!acquire_now()) return;
        }
        if (color == &window_ && !window_.t) {
            if (pass_) end_pass();
            return;
        }
        SDL_GPUColorTargetInfo ct{};
        if (color) {
            ct.texture = static_cast<GTex*>(color)->t;
            ct.load_op = clear_color ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
            if (clear_color) ct.clear_color = {clear_color[0], clear_color[1], clear_color[2], clear_color[3]};
            ct.store_op = SDL_GPU_STOREOP_STORE;
        }
        SDL_GPUDepthStencilTargetInfo dt{};
        if (depth) {
            dt.texture = static_cast<GTex*>(depth)->t;
            dt.clear_depth = 1.0f;
            dt.load_op = clear_depth ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
            dt.store_op = SDL_GPU_STOREOP_STORE;
            dt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
            dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        }
        pass_ = SDL_BeginGPURenderPass(cmd_, color ? &ct : nullptr, color ? 1 : 0, depth ? &dt : nullptr);
        cur_ = nullptr;
    }
    void viewport(int x, int y, int w, int h) override {
        if (!pass_) return;
        SDL_GPUViewport v{float(x), float(y), float(w), float(h), 0.0f, 1.0f};
        SDL_SetGPUViewport(pass_, &v);
    }
    void bind(Pipeline* p) override {
        cur_ = static_cast<GPipe*>(p);
        if (pass_) SDL_BindGPUGraphicsPipeline(pass_, cur_->p);
        cur_->blk[0].dirty = cur_->blk[1].dirty = true;
    }
    void uniform(const char* name, const void* data, size_t bytes) override {
        if (!cur_) return;
        bool found = false;
        for (Block& b : cur_->blk) {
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
            if (!strcmp(fs->samplers[i].name, name)) cur_->tex[fs->samplers[i].binding] = static_cast<GTex*>(t);
    }
    void vertices(Buffer* b, int slot) override { vb_[slot] = static_cast<GBuf*>(b); }
    void draw(uint32_t count, uint32_t first) override {
        if (!cur_ || !pass_ || !count) return;
        for (int s = 0; s < 2; s++) {
            Block& b = cur_->blk[s];
            if (!b.dirty || b.data.empty()) continue;
            if (s) SDL_PushGPUFragmentUniformData(cmd_, 0, b.data.data(), Uint32(b.data.size()));
            else SDL_PushGPUVertexUniformData(cmd_, 0, b.data.data(), Uint32(b.data.size()));
            b.dirty = false;
        }
        const gen::Stage* fs = cur_->blk[1].st;
        if (fs->n_samplers) {
            SDL_GPUTextureSamplerBinding tb[16] = {};
            for (int i = 0; i < fs->n_samplers; i++) {
                GTex* t = cur_->tex[i];
                if (!t) return;
                tb[i].texture = t->t;
                tb[i].sampler = samp_[(t->filter == Filter::Linear ? 1 : 0) | (t->compare ? 2 : 0)];
            }
            SDL_BindGPUFragmentSamplers(pass_, 0, tb, Uint32(fs->n_samplers));
        }
        SDL_GPUBufferBinding vb[2] = {};
        for (int s = 0; s < (cur_->slot1 ? 2 : 1); s++) {
            if (!vb_[s] || !vb_[s]->b) return;
            vb[s].buffer = vb_[s]->b;
        }
        SDL_BindGPUVertexBuffers(pass_, 0, vb, cur_->slot1 ? 2 : 1);
        SDL_DrawGPUPrimitives(pass_, count, 1, first, 0);
    }
    void end_pass() override {
        if (pass_) SDL_EndGPURenderPass(pass_);
        pass_ = nullptr;
        cur_ = nullptr;
    }
    void end_frame() override {
        if (cap_frame_) {
            cap_end_frame();
            return;
        }
        const bool asked = acquired_;
        acquired_ = false;
        end_copy();
        const bool had_cmd = cmd_ != nullptr;
        if (cmd_) {
            if (tm_want()) {
                const Uint64 t0 = SDL_GetTicksNS();
                if (SDL_GPUFence* f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd_)) tm_watch(f, t0);
            } else {
                SDL_SubmitGPUCommandBuffer(cmd_);
            }
        }
        cmd_ = nullptr;
        frame_start_ = true;
        static const bool hidden_old = getenv("AK_HIDDEN_WAIT_OLD") && atoi(getenv("AK_HIDDEN_WAIT_OLD")) != 0;
        if (had_cmd && win_ && !asked && !hidden_old) SDL_WaitForGPUIdle(dev_);
    }
    GpuTime take_gpu_time() override {
        GpuTime g;
        if (!tm_.mu) return g;
        SDL_LockMutex(tm_.mu);
        g.kind = "hand-in to done";
        g.ms.swap(tm_.ms);
        SDL_UnlockMutex(tm_.mu);
        return g;
    }
    void set_capture(bool on, int y0, int y1) override { cap_on_ = on, cap_y0_ = y0, cap_y1_ = y1; }
    void set_keep(bool on) override {
        if (keep_on_ && !on && !cap_on_ && cap_tex_.t) SDL_ReleaseGPUTexture(dev_, cap_tex_.t), cap_tex_.t = nullptr;
        keep_on_ = on;
    }
    bool keeps() const override { return keep_on_ && cap_tex_.t != nullptr; }
    bool captured(std::vector<std::vector<uint32_t>>& pics, int* w, int* h) override {
        while (!cap_wait_.empty()) cap_collect(true);
        for (SDL_GPUTransferBuffer* tb : cap_free_) SDL_ReleaseGPUTransferBuffer(dev_, tb);
        cap_free_.clear();
        if (cap_tex_.t && !keep_on_) SDL_ReleaseGPUTexture(dev_, cap_tex_.t), cap_tex_.t = nullptr;
        pics = std::move(cap_pics_);
        cap_pics_.clear();
        if (w) *w = cap_w_;
        if (h) *h = cap_h_;
        return !pics.empty();
    }
    bool read(Texture* t, std::vector<uint32_t>& rgba) override {
        end_copy();
        command_buffer();
        const Uint32 bytes = Uint32(t->w) * t->h * 4;
        SDL_GPUTransferBufferCreateInfo ci{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, bytes, 0};
        SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(dev_, &ci);
        if (!tb) return false;
        SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd_);
        SDL_GPUTextureRegion from{};
        from.texture = static_cast<GTex*>(t)->t;
        from.w = Uint32(t->w), from.h = Uint32(t->h), from.d = 1;
        SDL_GPUTextureTransferInfo to{tb, 0, Uint32(t->w), Uint32(t->h)};
        SDL_DownloadFromGPUTexture(cp, &from, &to);
        SDL_EndGPUCopyPass(cp);
        SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd_);
        cmd_ = nullptr;
        frame_start_ = true;
        bool ok = fence && SDL_WaitForGPUFences(dev_, true, &fence, 1);
        if (fence) SDL_ReleaseGPUFence(dev_, fence);
        rgba.assign(size_t(t->w) * t->h, 0);
        if (ok) {
            const void* p = SDL_MapGPUTransferBuffer(dev_, tb, false);
            if (p) memcpy(rgba.data(), p, bytes);
            SDL_UnmapGPUTransferBuffer(dev_, tb);
            ok = p != nullptr;
        }
        SDL_ReleaseGPUTransferBuffer(dev_, tb);
        return ok;
    }
    void finish() override {
        end_copy();
        if (cmd_) {
            SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd_);
            cmd_ = nullptr;
            frame_start_ = true;
            if (fence) {
                SDL_WaitForGPUFences(dev_, true, &fence, 1);
                SDL_ReleaseGPUFence(dev_, fence);
            }
        } else {
            SDL_WaitForGPUIdle(dev_);
        }
    }
    bool set_vsync(bool on) override {
        if (!win_) return true;
        SDL_GPUPresentMode m = SDL_GPU_PRESENTMODE_VSYNC;
        if (!on) {
            if (SDL_WindowSupportsGPUPresentMode(dev_, win_, SDL_GPU_PRESENTMODE_IMMEDIATE)) m = SDL_GPU_PRESENTMODE_IMMEDIATE;
            else if (SDL_WindowSupportsGPUPresentMode(dev_, win_, SDL_GPU_PRESENTMODE_MAILBOX)) m = SDL_GPU_PRESENTMODE_MAILBOX;
        }
        SDL_SetGPUSwapchainParameters(dev_, win_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, m);
        return true;
    }

private:
    struct Tm {
        SDL_Mutex* mu = nullptr;
        SDL_Condition* cv = nullptr;
        SDL_Thread* th = nullptr;
        SDL_GPUDevice* dev = nullptr;
        SDL_GPUFence* fence = nullptr;
        Uint64 t0 = 0;
        bool watching = false;
        SDL_AtomicInt quit;
        std::vector<float> ms;
    } tm_;
    unsigned tm_frame_ = 0;
    static int SDLCALL tm_run(void* p) {
        Tm* t = static_cast<Tm*>(p);
        SDL_LockMutex(t->mu);
        for (;;) {
            while (!SDL_GetAtomicInt(&t->quit) && !t->watching) SDL_WaitCondition(t->cv, t->mu);
            if (SDL_GetAtomicInt(&t->quit)) break;
            SDL_GPUFence* f = t->fence;
            const Uint64 t0 = t->t0;
            SDL_UnlockMutex(t->mu);
            bool ok = false;
            Uint64 now = 0;
            for (;;) {
                ok = SDL_QueryGPUFence(t->dev, f);
                now = SDL_GetTicksNS();
                if (ok || now - t0 > 2000000000ull || SDL_GetAtomicInt(&t->quit)) break;
                SDL_DelayNS(200000);
            }
            SDL_LockMutex(t->mu);
            if (ok && t->ms.size() < 1024) t->ms.push_back(float(double(now - t0) / 1e6));
            t->watching = false;
        }
        SDL_UnlockMutex(t->mu);
        return 0;
    }
    bool tm_want() {
        static const bool off = getenv("AK_GPU_TIME_OLD") && atoi(getenv("AK_GPU_TIME_OLD")) != 0;
        if (off || (tm_frame_++ & 7) != 0) return false;
        if (!tm_.mu) {
            tm_.mu = SDL_CreateMutex(), tm_.cv = SDL_CreateCondition(), tm_.dev = dev_;
            SDL_SetAtomicInt(&tm_.quit, 0);
            if (tm_.mu && tm_.cv) tm_.th = SDL_CreateThread(tm_run, "gpu time", &tm_);
        }
        if (!tm_.th) return false;
        SDL_LockMutex(tm_.mu);
        const bool busy = tm_.watching;
        SDL_GPUFence* old = busy ? nullptr : tm_.fence;
        if (!busy) tm_.fence = nullptr;
        SDL_UnlockMutex(tm_.mu);
        if (old) SDL_ReleaseGPUFence(dev_, old);
        return !busy;
    }
    void tm_watch(SDL_GPUFence* f, Uint64 t0) {
        SDL_LockMutex(tm_.mu);
        tm_.fence = f, tm_.t0 = t0, tm_.watching = true;
        SDL_SignalCondition(tm_.cv);
        SDL_UnlockMutex(tm_.mu);
    }
    void tm_stop() {
        if (tm_.th) {
            SDL_SetAtomicInt(&tm_.quit, 1);
            SDL_LockMutex(tm_.mu);
            SDL_SignalCondition(tm_.cv);
            SDL_UnlockMutex(tm_.mu);
            SDL_WaitThread(tm_.th, nullptr);
            tm_.th = nullptr;
        }
        if (tm_.fence) SDL_ReleaseGPUFence(dev_, tm_.fence), tm_.fence = nullptr;
        if (tm_.cv) SDL_DestroyCondition(tm_.cv), tm_.cv = nullptr;
        if (tm_.mu) SDL_DestroyMutex(tm_.mu), tm_.mu = nullptr;
    }
    SDL_GPUDevice* dev_;
    SDL_Window* win_;
    SDL_GPUShaderFormat shader_fmt_ = SDL_GPU_SHADERFORMAT_INVALID;
    SDL_GPUTextureFormat swap_fmt_ = SDL_GPU_TEXTUREFORMAT_INVALID, depth_fmt_ = SDL_GPU_TEXTUREFORMAT_INVALID;
    SDL_GPUSampler* samp_[4] = {};
    SDL_GPUCommandBuffer* cmd_ = nullptr;
    SDL_GPURenderPass* pass_ = nullptr;
    bool late_ = false, acquired_ = false;
    int fif_ = 2;
    double acquire_ms_ = 0;
    bool acquire_now() {
        acquired_ = true;
        window_.t = nullptr;
        SDL_GPUTexture* t = nullptr;
        Uint32 sw = 0, sh = 0;
        const Uint64 t0 = SDL_GetPerformanceCounter();
        const bool ok = SDL_WaitAndAcquireGPUSwapchainTexture(cmd_, win_, &t, &sw, &sh);
        acquire_ms_ = double(SDL_GetPerformanceCounter() - t0) * 1000.0 / double(SDL_GetPerformanceFrequency());
        if (!ok || !t) return false;
        window_.t = t;
        window_.w = int(sw), window_.h = int(sh);
        return true;
    }
    bool cap_on_ = false, cap_frame_ = false, keep_on_ = false;
    int cap_y0_ = 0, cap_y1_ = 0, cap_w_ = 0, cap_h_ = 0;
    GTex cap_tex_;
    struct CapWait {
        SDL_GPUFence* fence;
        SDL_GPUTransferBuffer* tb;
        Uint32 bytes;
    };
    std::vector<CapWait> cap_wait_;
    std::vector<SDL_GPUTransferBuffer*> cap_free_;
    std::vector<std::vector<uint32_t>> cap_pics_;
    void cap_collect(bool wait) {
        if (cap_wait_.empty()) return;
        CapWait& c = cap_wait_.front();
        if (wait) SDL_WaitForGPUFences(dev_, true, &c.fence, 1);
        else if (!SDL_QueryGPUFence(dev_, c.fence)) return;
        std::vector<uint32_t> px(c.bytes / 4);
        if (const void* p = SDL_MapGPUTransferBuffer(dev_, c.tb, false)) {
            memcpy(px.data(), p, c.bytes);
            SDL_UnmapGPUTransferBuffer(dev_, c.tb);
        }
        if (swap_fmt_ == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM || swap_fmt_ == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB)
            for (uint32_t& q : px) q = (q & 0xff00ff00u) | ((q >> 16) & 0xffu) | ((q & 0xffu) << 16);
        cap_pics_.push_back(std::move(px));
        SDL_ReleaseGPUFence(dev_, c.fence);
        if (c.bytes == cap_bytes_) cap_free_.push_back(c.tb);
        else SDL_ReleaseGPUTransferBuffer(dev_, c.tb);
        cap_wait_.erase(cap_wait_.begin());
    }
    void cap_end_frame() {
        cap_frame_ = false;
        end_copy();
        if (pass_) end_pass();
        command_buffer();
        if (!acquired_) acquire_now();
        acquired_ = false;
        const int w = cap_tex_.w, y0 = std::clamp(cap_y0_, 0, cap_tex_.h), y1 = std::clamp(cap_y1_, y0, cap_tex_.h);
        if (window_.t) {
            SDL_GPUBlitInfo bi{};
            bi.source.texture = cap_tex_.t;
            bi.source.w = Uint32(cap_tex_.w), bi.source.h = Uint32(cap_tex_.h);
            bi.destination.texture = window_.t;
            bi.destination.w = Uint32(window_.w), bi.destination.h = Uint32(window_.h);
            bi.load_op = SDL_GPU_LOADOP_DONT_CARE;
            bi.filter = SDL_GPU_FILTER_NEAREST;
            SDL_BlitGPUTexture(cmd_, &bi);
        }
        const Uint32 bytes = cap_on_ ? Uint32(w) * Uint32(y1 - y0) * 4 : 0;
        SDL_GPUTransferBuffer* tb = nullptr;
        if (bytes > 0) {
            while (cap_wait_.size() >= 3) cap_collect(true);
            if (cap_bytes_ != bytes) {
                for (SDL_GPUTransferBuffer* old : cap_free_) SDL_ReleaseGPUTransferBuffer(dev_, old);
                cap_free_.clear();
                cap_bytes_ = bytes;
            }
            for (size_t i = 0; i < cap_free_.size(); i++)
                if (cap_free_[i]) {
                    tb = cap_free_[i];
                    cap_free_.erase(cap_free_.begin() + long(i));
                    break;
                }
            if (!tb) {
                SDL_GPUTransferBufferCreateInfo ci{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, bytes, 0};
                tb = SDL_CreateGPUTransferBuffer(dev_, &ci);
                cap_bytes_ = bytes;
            }
        }
        if (tb) {
            SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd_);
            SDL_GPUTextureRegion from{};
            from.texture = cap_tex_.t;
            from.y = Uint32(y0);
            from.w = Uint32(w), from.h = Uint32(y1 - y0), from.d = 1;
            SDL_GPUTextureTransferInfo to{tb, 0, Uint32(w), Uint32(y1 - y0)};
            SDL_DownloadFromGPUTexture(cp, &from, &to);
            SDL_EndGPUCopyPass(cp);
            SDL_GPUFence* f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd_);
            if (f) cap_wait_.push_back({f, tb, bytes}), cap_w_ = w, cap_h_ = y1 - y0;
            else cap_free_.push_back(tb);
        } else {
            SDL_SubmitGPUCommandBuffer(cmd_);
        }
        cmd_ = nullptr;
        frame_start_ = true;
        cap_collect(false);
    }
    Uint32 cap_bytes_ = 0;
    SDL_GPUCopyPass* copy_ = nullptr;
    GPipe* cur_ = nullptr;
    GBuf* vb_[2] = {};
    GTex window_;
    static constexpr Uint32 kStaging = 8u << 20;
    SDL_GPUTransferBuffer* tb_ = nullptr;
    Uint32 tb_used_ = 0;
    bool frame_start_ = true;
    struct Staging {
        SDL_GPUTransferBuffer* tb;
        Uint32 offset;
        uint8_t* ptr;
        bool own;
        Uint32 size;
    };

    SDL_GPUTextureFormat format(Format f) const {
        switch (f) {
        case Format::BGRA8: return SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
        case Format::RGBA8: return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        case Format::R8: return SDL_GPU_TEXTUREFORMAT_R8_UNORM;
        case Format::RG8: return SDL_GPU_TEXTUREFORMAT_R8G8_UNORM;
        case Format::Depth: return depth_fmt_;
        }
        return SDL_GPU_TEXTUREFORMAT_INVALID;
    }
    void command_buffer() {
        if (!cmd_) cmd_ = SDL_AcquireGPUCommandBuffer(dev_);
    }
    SDL_GPUCopyPass* copy_pass() {
        command_buffer();
        if (pass_) end_pass();
        if (!copy_) copy_ = SDL_BeginGPUCopyPass(cmd_);
        return copy_;
    }
    void end_copy() {
        if (copy_) SDL_EndGPUCopyPass(copy_);
        copy_ = nullptr;
    }
    Staging stage(size_t bytes) {
        const Uint32 need = Uint32((bytes + 511) & ~size_t(511));
        if (need <= kStaging) {
            if (!tb_) {
                SDL_GPUTransferBufferCreateInfo ci{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, kStaging, 0};
                tb_ = SDL_CreateGPUTransferBuffer(dev_, &ci);
            }
            if (tb_) {
                if (frame_start_ || tb_used_ + need > kStaging) {
                    auto* p = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(dev_, tb_, true));
                    tb_used_ = 0;
                    frame_start_ = false;
                    if (p) return {tb_, 0, p, false, need};
                } else {
                    auto* p = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(dev_, tb_, false));
                    if (p) return {tb_, tb_used_, p + tb_used_, false, need};
                }
            }
        }
        SDL_GPUTransferBufferCreateInfo ci{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, need, 0};
        SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(dev_, &ci);
        auto* p = tb ? static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(dev_, tb, false)) : nullptr;
        static std::vector<uint8_t> sink;
        if (!p) {
            sink.resize(bytes);
            return {nullptr, 0, sink.data(), true, need};
        }
        return {tb, 0, p, true, need};
    }
    void unstage(const Staging& s) {
        if (s.tb) SDL_UnmapGPUTransferBuffer(dev_, s.tb);
        if (!s.own) tb_used_ = s.offset + s.size;
    }
    void done(Staging& s) {
        if (s.own && s.tb) SDL_ReleaseGPUTransferBuffer(dev_, s.tb);
    }
};

}

bool have_sdlgpu() { return true; }

Device* make_sdlgpu_device(void* window, const char* driver, bool vsync, std::string* err) {
    auto* win = static_cast<SDL_Window*>(window);
    SDL_GPUShaderFormat fmts = SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL;
    if (gen::kPrograms[0].vs->dxil_size) fmts |= SDL_GPU_SHADERFORMAT_DXIL;
    const bool debug = getenv("AK_GPU_DEBUG") != nullptr;
    SDL_GPUDevice* d = SDL_CreateGPUDevice(fmts, debug, driver && *driver ? driver : nullptr);
    if (!d) {
        if (err) *err = std::string("no GPU device: ") + SDL_GetError();
        return nullptr;
    }
    if (win && !SDL_ClaimWindowForGPUDevice(d, win)) {
        if (err) *err = std::string("the window: ") + SDL_GetError();
        SDL_DestroyGPUDevice(d);
        return nullptr;
    }
    Uint32 n = 2;
    if (win) {
#ifdef __APPLE__
        static const bool mac_old = getenv("AK_MAC_FIF2_OLD") && atoi(getenv("AK_MAC_FIF2_OLD")) != 0;
#elif defined(_WIN32)
        static const bool mac_old = getenv("AK_WIN_FIF2_OLD") && atoi(getenv("AK_WIN_FIF2_OLD")) != 0;
#else
        const bool mac_old = true;
#endif
        if (const SDL_DisplayMode* dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win)); dm && dm->refresh_rate >= 100.0f && mac_old) n = 3;
        if (const char* e = getenv("AK_FRAMES_IN_FLIGHT")) n = Uint32(std::clamp(atoi(e), 1, 3));
        SDL_SetGPUAllowedFramesInFlight(d, n);
        SDL_Log("frames in flight: %u", unsigned(n));
    }
    auto* dev = new SDLDevice(d, win);
    dev->note_frames_in_flight(int(n));
    if (!dev->init(vsync, err)) {
        delete dev;
        return nullptr;
    }
    return dev;
}

}
