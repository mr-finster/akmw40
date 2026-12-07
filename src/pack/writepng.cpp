#include <cstdio>
#include "host/png.h"
#include "img.h"

namespace packgen {

bool write_png_img(const std::string& path, const Img& im, bool alpha) {
    std::vector<uint32_t> px(size_t(im.w) * im.h);
    for (size_t i = 0; i < px.size(); i++) {
        const uint8_t* p = &im.px[i * 4];
        px[i] = uint32_t(p[3]) << 24 | uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2];
    }
    return write_png(path, px.data(), im.w, im.h, alpha);
}

}
