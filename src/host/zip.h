#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zip {

struct Entry {
    std::string name;
    uint16_t method = 0;
    uint16_t flags = 0;
    uint32_t crc = 0;
    uint64_t packed = 0, size = 0;
    uint64_t local = 0;
    bool dir() const { return !name.empty() && (name.back() == '/' || name.back() == '\\'); }
};

bool is_zip(const std::vector<uint8_t>& d);

bool list(const std::vector<uint8_t>& d, std::vector<Entry>& out);

enum class Got { ok, too_big, bad };
Got extract(const std::vector<uint8_t>& d, const Entry& e, size_t max, std::vector<uint8_t>& out);

uint32_t crc32(const uint8_t* p, size_t n);

}
