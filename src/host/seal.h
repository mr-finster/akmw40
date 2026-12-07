#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "sha1.h"

namespace seal {

inline std::string tagged_sha1(const char* tag, const std::vector<uint8_t>& b) {
    std::vector<uint8_t> d(tag, tag + std::strlen(tag));
    d.insert(d.end(), b.begin(), b.end());
    return sha1_hex(d);
}

inline std::vector<uint8_t> unscramble(const uint8_t* data, size_t n, const std::vector<uint8_t>& key_block) {
    const std::string key = tagged_sha1("key:", key_block);
    std::vector<uint8_t> out(n);
    for (size_t i = 0, blk = 0; i < n; blk++) {
        const std::string tag = key + ":" + std::to_string(blk);
        const std::string h = sha1_hex(std::vector<uint8_t>(tag.begin(), tag.end()));
        for (size_t k = 0; k < 20 && i < n; k++, i++) out[i] = data[i] ^ uint8_t(std::stoi(h.substr(k * 2, 2), nullptr, 16));
    }
    return out;
}

}
