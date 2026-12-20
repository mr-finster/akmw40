#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace gfx {

enum class Format : uint8_t {
    BGRA8,
    RGBA8,
    R8,
    RG8,
    Depth,
};
enum class Filter : uint8_t { Nearest, Linear };
enum Usage : unsigned { kSampled = 1, kTarget = 2 };

struct Texture {
    int w = 0, h = 0;
    Format format = Format::RGBA8;
    Filter filter = Filter::Nearest;
    bool compare = false;
    virtual ~Texture() = default;
};
struct Buffer {
    size_t size = 0;
    virtual ~Buffer() = default;
};
struct Pipeline {
    virtual ~Pipeline() = default;
};

enum class Attr : uint8_t { F1 = 1, F2, F3, F4 };
struct VertexAttr {
    const char* name;
    Attr type;
    uint32_t offset;
    uint8_t slot = 0;
};
struct PipelineDesc {
    const char* program = nullptr;
    uint32_t stride[2] = {0, 0};
    std::vector<VertexAttr> attrs;
    bool strip = false;
    bool blend = false;
    bool depth = false;
    bool color = true;
    Format color_format = Format::RGBA8;
    bool to_window = false;
};

class Device {
public:
    virtual ~Device() = default;
    virtual const char* driver() const = 0;

    virtual Texture* texture(int w, int h, Format f, unsigned usage, Filter filter = Filter::Nearest,
                             bool compare = false) = 0;
    virtual void upload(Texture* t, int x, int y, int w, int h, const void* data, int row_pixels) = 0;
    virtual Buffer* buffer(size_t bytes) = 0;
    virtual void upload(Buffer* b, const void* data, size_t bytes) = 0;
    virtual Pipeline* pipeline(const PipelineDesc& d, std::string* err) = 0;
    virtual bool ready(Pipeline* p, std::string* err = nullptr) {
        (void)p, (void)err;
        return true;
    }
    virtual void destroy(Texture* t) = 0;
    virtual void destroy(Buffer* b) = 0;
    virtual void destroy(Pipeline* p) = 0;

    virtual Texture* begin_frame(int* w, int* h) = 0;
    virtual void begin_pass(Texture* color, Texture* depth, const float* clear_color, bool clear_depth) = 0;
    virtual void viewport(int x, int y, int w, int h) = 0;
    virtual void bind(Pipeline* p) = 0;
    virtual void uniform(const char* name, const void* data, size_t bytes) = 0;
    virtual void sampler(const char* name, Texture* t) = 0;
    virtual void vertices(Buffer* b, int slot = 0) = 0;
    virtual void draw(uint32_t count, uint32_t first = 0) = 0;
    virtual void end_pass() = 0;
    virtual void end_frame() = 0;

    virtual bool set_vsync(bool on) {
        (void)on;
        return false;
    }

    virtual bool set_frames_in_flight(int n) {
        (void)n;
        return false;
    }
    virtual int frames_in_flight() const { return 0; }
    virtual void set_acquire_late(bool on) { (void)on; }
    virtual double acquire_ms() const { return -1; }

    virtual bool read(Texture* t, std::vector<uint32_t>& rgba) = 0;

    virtual void set_capture(bool on, int y0, int y1) {
        (void)on, (void)y0, (void)y1;
    }
    virtual bool captured(std::vector<std::vector<uint32_t>>& pics, int* w, int* h) {
        (void)pics, (void)w, (void)h;
        return false;
    }
    virtual void set_keep(bool on) { (void)on; }
    virtual bool keeps() const { return false; }
    virtual void finish() = 0;
    struct GpuTime {
        std::vector<float> ms;
        const char* kind = "";
    };
    virtual GpuTime take_gpu_time() { return {}; }

    void set1i(const char* n, int v) { uniform(n, &v, 4); }
    void set1f(const char* n, float v) { uniform(n, &v, 4); }
    void set2f(const char* n, float a, float b) {
        const float v[2] = {a, b};
        uniform(n, v, 8);
    }
    void set3f(const char* n, float a, float b, float c) {
        const float v[3] = {a, b, c};
        uniform(n, v, 12);
    }
    void set4f(const char* n, float a, float b, float c, float d) {
        const float v[4] = {a, b, c, d};
        uniform(n, v, 16);
    }
};

Device* make_gl_device(std::string* err);
Device* make_sdlgpu_device(void* window, const char* driver, bool vsync, std::string* err);
bool have_sdlgpu();

}
