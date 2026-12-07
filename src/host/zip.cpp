#include "zip.h"
extern "C" {
#include "../../third_party/puff/puff.h"
#include <cstddef>
}

namespace zip {

static uint32_t rd16(const std::vector<uint8_t>& d, uint64_t o) { return uint32_t(d[o] | d[o + 1] << 8); }
static uint32_t rd32(const std::vector<uint8_t>& d, uint64_t o) { return rd16(d, o) | rd16(d, o + 2) << 16; }

uint32_t crc32(const uint8_t* p, size_t n) {
    static uint32_t t[256];
    static const bool made = [] {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return true;
    }();
    (void)made;
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) c = t[(c ^ p[i]) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

bool is_zip(const std::vector<uint8_t>& d) {
    return d.size() >= 4 && d[0] == 'P' && d[1] == 'K' && ((d[2] == 3 && d[3] == 4) || (d[2] == 5 && d[3] == 6));
}

bool list(const std::vector<uint8_t>& d, std::vector<Entry>& out) {
    out.clear();
    if (d.size() < 22) return false;
    uint64_t end = 0;
    bool found = false;
    const uint64_t lo = d.size() > 22 + 65535 ? d.size() - 22 - 65535 : 0;
    for (uint64_t o = d.size() - 22 + 1; o-- > lo;)
        if (rd32(d, o) == 0x06054b50u && o + 22 + rd16(d, o + 20) <= d.size()) {
            end = o, found = true;
            break;
        }
    if (!found) return false;
    const uint32_t disk = rd16(d, end + 4), cd_disk = rd16(d, end + 6), n = rd16(d, end + 10);
    const uint64_t cd_size = rd32(d, end + 12), cd_at = rd32(d, end + 16);
    if (disk != 0 || cd_disk != 0 || n == 0xffff || cd_at == 0xffffffffu || cd_at + cd_size > end) return false;
    uint64_t o = cd_at;
    for (uint32_t i = 0; i < n; i++) {
        if (o + 46 > end || rd32(d, o) != 0x02014b50u) return false;
        Entry e;
        e.flags = uint16_t(rd16(d, o + 8));
        e.method = uint16_t(rd16(d, o + 10));
        e.crc = rd32(d, o + 16);
        e.packed = rd32(d, o + 20);
        e.size = rd32(d, o + 24);
        const uint32_t nl = rd16(d, o + 28), xl = rd16(d, o + 30), cl = rd16(d, o + 32);
        e.local = rd32(d, o + 42);
        if (o + 46 + nl + xl + cl > end) return false;
        e.name.assign(reinterpret_cast<const char*>(&d[o + 46]), nl);
        if (e.packed == 0xffffffffu || e.size == 0xffffffffu || e.local == 0xffffffffu) return false;
        out.push_back(std::move(e));
        o += 46 + nl + xl + cl;
    }
    return true;
}

Got extract(const std::vector<uint8_t>& d, const Entry& e, size_t max, std::vector<uint8_t>& out) {
    out.clear();
    if (e.size > max) return Got::too_big;
    if (e.flags & 1) return Got::bad;
    if (e.local + 30 > d.size() || rd32(d, e.local) != 0x04034b50u) return Got::bad;
    const uint64_t at = e.local + 30 + rd16(d, e.local + 26) + rd16(d, e.local + 28);
    if (at > d.size() || e.packed > d.size() - at) return Got::bad;
    if (e.method == 0) {
        if (e.packed != e.size) return Got::bad;
        out.assign(d.begin() + std::ptrdiff_t(at), d.begin() + std::ptrdiff_t(at + e.size));
    } else if (e.method == 8) {
        out.resize(size_t(e.size));
        unsigned long outlen = (unsigned long)e.size, inlen = (unsigned long)e.packed;
        unsigned char dummy = 0;
        const int r = puff(out.empty() ? &dummy : out.data(), &outlen, d.data() + at, &inlen);
        if (r != 0 || outlen != e.size) return out.clear(), Got::bad;
    } else {
        return Got::bad;
    }
    if (crc32(out.data(), out.size()) != e.crc) return out.clear(), Got::bad;
    return Got::ok;
}

}
