#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace render {
uint64_t tile_key(const uint8_t* pattern, const uint8_t* cram16);
uint64_t pattern_key(const uint8_t* pattern);

class ArtPack {
public:
    struct Material {
        int w = 0, h = 0, cell = 32;
        bool blend = true;
        int flow = 0;
        std::vector<uint32_t> px;
    };
    struct Layer {
        int w = 0, h = 0, top = 0;
        float fx = 0, fy = 0;
        uint32_t flags = 0;
        float dx = 0, dy = 0;
        std::vector<uint32_t> px;
        std::vector<uint8_t> row_kind;
    };
    struct Backdrop {
        uint8_t cram = 0;
        uint8_t level = 0;
        float tint[3] = {0, 0, 0};
        float tint_amount = 0;
        float glow = 0;
        bool fill = false;
        uint32_t fx = 0;
        float fx_density = 0;
        uint32_t fx_a = 0, fx_b = 0;
        float field = 1;
        std::vector<Layer> layers;
    };
    const Backdrop* fill(uint8_t cram, int level) const {
        cache_for(level);
        const Backdrop*& c = fill_cache_[cram & 63];
        if (c == unset()) {
            c = nullptr;
            for (const Backdrop& b : backdrops_)
                if (b.fill && b.cram == (cram & 63) && b.level == level) {
                    c = &b;
                    break;
                }
        }
        return c;
    }
    bool has_fills(int level) const {
        for (const Backdrop& b : backdrops_)
            if (b.fill && b.level == level) return true;
        return false;
    }
    struct Entry {
        const uint32_t* px = nullptr;
        uint32_t variants = 0;
        const Material* material = nullptr;
    };

    bool load(const std::string& path, std::string* err);
    bool empty() const { return index_.empty() && !has_remap_ && backdrops_.empty(); }
    size_t tiles() const { return index_.size(); }
    size_t materials() const { return materials_.size(); }
    const Backdrop* backdrop(uint8_t cram, int level) const {
        cache_for(level);
        const Backdrop*& c = bd_cache_[cram & 63];
        if (c != unset()) return c;
        const Backdrop* any = nullptr;
        for (const Backdrop& b : backdrops_)
            if (!b.fill && b.cram == (cram & 63)) {
                if (b.level == level) return c = &b;
                if (!b.level && !any) any = &b;
            }
        return c = any;
    }
    const Backdrop* shared_backdrop(uint8_t cram) const {
        for (const Backdrop& b : backdrops_)
            if (!b.fill && b.cram == (cram & 63) && !b.level) return &b;
        return nullptr;
    }
    size_t backdrops() const { return backdrops_.size(); }
    bool has_remap() const { return has_remap_; }
    int scale() const { return scale_; }
    Entry find(const uint8_t* pattern, const uint8_t* cram16) const;
    uint32_t pixel(const Entry& e, int x, int y, int wx, int wy) const;
    uint32_t variant(const Entry& e, int wx, int wy) const;
    static const uint32_t* first(const Entry& e) { return e.px; }
    uint32_t colour(uint8_t cram) const;

private:
    struct Ref {
        uint32_t kind, at, n;
    };
    std::unordered_map<uint64_t, Ref> index_;
    std::vector<uint32_t> pixels_;
    std::vector<Material> materials_;
    std::vector<Backdrop> backdrops_;
    uint32_t remap_[64] = {};
    bool has_remap_ = false;
    int scale_ = 1;
    uint32_t sample(const Material& m, int wx, int wy) const;
    static const Backdrop* unset() { return reinterpret_cast<const Backdrop*>(uintptr_t(1)); }
    mutable int cache_level_ = -1 << 30;
    mutable const Backdrop* fill_cache_[64] = {};
    mutable const Backdrop* bd_cache_[64] = {};
    void cache_for(int level) const {
        if (level == cache_level_) return;
        cache_level_ = level;
        for (int i = 0; i < 64; i++) fill_cache_[i] = bd_cache_[i] = unset();
    }
};

}
