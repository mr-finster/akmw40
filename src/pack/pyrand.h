#pragma once
#include <cstdint>
#include <vector>

namespace packgen {
struct U128 {
    uint64_t hi = 0, lo = 0;
};
inline void mul64(uint64_t a, uint64_t b, uint64_t& hi, uint64_t& lo) {
    const uint64_t a0 = uint32_t(a), a1 = a >> 32, b0 = uint32_t(b), b1 = b >> 32;
    const uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    const uint64_t mid = (p00 >> 32) + uint32_t(p01) + uint32_t(p10);
    lo = (mid << 32) | uint32_t(p00);
    hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}
inline U128 mul128(U128 a, U128 b) {
    U128 r;
    mul64(a.lo, b.lo, r.hi, r.lo);
    r.hi += a.hi * b.lo + a.lo * b.hi;
    return r;
}
inline U128 add128(U128 a, U128 b) {
    U128 r;
    r.lo = a.lo + b.lo;
    r.hi = a.hi + b.hi + (r.lo < a.lo ? 1 : 0);
    return r;
}

struct NpRng {
    U128 state, inc;
    bool has32 = false;
    uint32_t u32 = 0;
    explicit NpRng(uint64_t seed) {
        const uint32_t INIT_A = 0x43b0d7e5, MULT_A = 0x931e8875, INIT_B = 0x8b51f9dd, MULT_B = 0x58f38ded;
        const uint32_t MIX_L = 0xca01f9dd, MIX_R = 0x4973f715;
        std::vector<uint32_t> ent;
        uint64_t s = seed;
        do {
            ent.push_back(uint32_t(s));
            s >>= 32;
        } while (s);
        uint32_t hc = INIT_A;
        auto hashmix = [&](uint32_t v) {
            v ^= hc;
            hc *= MULT_A;
            v *= hc;
            v ^= v >> 16;
            return v;
        };
        auto mix = [&](uint32_t x, uint32_t y) {
            uint32_t r = MIX_L * x - MIX_R * y;
            r ^= r >> 16;
            return r;
        };
        uint32_t pool[4];
        for (int i = 0; i < 4; i++) pool[i] = hashmix(i < int(ent.size()) ? ent[size_t(i)] : 0);
        for (int a = 0; a < 4; a++)
            for (int b = 0; b < 4; b++)
                if (a != b) pool[b] = mix(pool[b], hashmix(pool[a]));
        for (size_t a = 4; a < ent.size(); a++)
            for (int b = 0; b < 4; b++) pool[b] = mix(pool[b], hashmix(ent[a]));
        uint32_t data[8];
        uint32_t hb = INIT_B;
        for (int i = 0; i < 8; i++) {
            uint32_t v = pool[i % 4];
            v ^= hb;
            hb *= MULT_B;
            v *= hb;
            v ^= v >> 16;
            data[i] = v;
        }
        uint64_t val[4];
        for (int i = 0; i < 4; i++) val[i] = uint64_t(data[2 * i]) | (uint64_t(data[2 * i + 1]) << 32);
        const U128 init{val[0], val[1]};
        state = U128{};
        inc = U128{(val[2] << 1) | (val[3] >> 63), (val[3] << 1) | 1};
        step();
        state = add128(state, init);
        step();
    }
    void step() { state = add128(mul128(state, U128{2549297995355413924ULL, 4865540595714422341ULL}), inc); }
    uint64_t next64() {
        step();
        const unsigned rot = unsigned(state.hi >> 58);
        const uint64_t x = state.hi ^ state.lo;
        return (x >> rot) | (x << ((64 - rot) & 63));
    }
    uint32_t next32() {
        if (has32) {
            has32 = false;
            return u32;
        }
        const uint64_t n = next64();
        has32 = true;
        u32 = uint32_t(n >> 32);
        return uint32_t(n);
    }
    double next_double() { return double(next64() >> 11) * (1.0 / 9007199254740992.0); }
    int64_t integers(int64_t low, int64_t high) {
        const uint64_t rng = uint64_t(high - low - 1);
        if (rng == 0) return low;
        if (rng <= 0xFFFFFFFFull) {
            if (rng == 0xFFFFFFFFull) return low + int64_t(next32());
            const uint32_t excl = uint32_t(rng) + 1;
            uint64_t m = uint64_t(next32()) * excl;
            uint32_t left = uint32_t(m);
            if (left < excl) {
                const uint32_t thr = uint32_t((0xFFFFFFFFu - uint32_t(rng)) % excl);
                while (left < thr) {
                    m = uint64_t(next32()) * excl;
                    left = uint32_t(m);
                }
            }
            return low + int64_t(m >> 32);
        }
        const uint64_t excl = rng + 1;
        uint64_t mh, ml;
        mul64(next64(), excl, mh, ml);
        if (ml < excl) {
            const uint64_t thr = (~uint64_t(0) - rng) % excl;
            while (ml < thr) mul64(next64(), excl, mh, ml);
        }
        return low + int64_t(mh);
    }
    double uniform(double lo, double hi) { return lo + (hi - lo) * next_double(); }
};

struct PyRandom {
    uint32_t mt[624];
    int mti = 625;
    explicit PyRandom(uint64_t seed) {
        std::vector<uint32_t> key;
        uint64_t s = seed;
        do {
            key.push_back(uint32_t(s));
            s >>= 32;
        } while (s);
        init_genrand(19650218u);
        int i = 1, j = 0;
        const int n = 624, kl = int(key.size());
        for (int k = n > kl ? n : kl; k; k--) {
            mt[i] = (mt[i] ^ ((mt[i - 1] ^ (mt[i - 1] >> 30)) * 1664525u)) + key[size_t(j)] + uint32_t(j);
            i++, j++;
            if (i >= n) mt[0] = mt[n - 1], i = 1;
            if (j >= kl) j = 0;
        }
        for (int k = n - 1; k; k--) {
            mt[i] = (mt[i] ^ ((mt[i - 1] ^ (mt[i - 1] >> 30)) * 1566083941u)) - uint32_t(i);
            i++;
            if (i >= n) mt[0] = mt[n - 1], i = 1;
        }
        mt[0] = 0x80000000u;
    }
    void init_genrand(uint32_t s) {
        mt[0] = s;
        for (mti = 1; mti < 624; mti++) mt[mti] = 1812433253u * (mt[mti - 1] ^ (mt[mti - 1] >> 30)) + uint32_t(mti);
    }
    uint32_t genrand() {
        static const uint32_t mag01[2] = {0, 0x9908b0dfu};
        if (mti >= 624) {
            int kk;
            for (kk = 0; kk < 624 - 397; kk++) {
                const uint32_t y = (mt[kk] & 0x80000000u) | (mt[kk + 1] & 0x7fffffffu);
                mt[kk] = mt[kk + 397] ^ (y >> 1) ^ mag01[y & 1];
            }
            for (; kk < 623; kk++) {
                const uint32_t y = (mt[kk] & 0x80000000u) | (mt[kk + 1] & 0x7fffffffu);
                mt[kk] = mt[kk + (397 - 624)] ^ (y >> 1) ^ mag01[y & 1];
            }
            const uint32_t y = (mt[623] & 0x80000000u) | (mt[0] & 0x7fffffffu);
            mt[623] = mt[396] ^ (y >> 1) ^ mag01[y & 1];
            mti = 0;
        }
        uint32_t y = mt[mti++];
        y ^= y >> 11;
        y ^= (y << 7) & 0x9d2c5680u;
        y ^= (y << 15) & 0xefc60000u;
        y ^= y >> 18;
        return y;
    }
    uint32_t bits(int k) { return genrand() >> (32 - k); }
    uint64_t below(uint64_t n) {
        int k = 0;
        while ((uint64_t(1) << k) <= n) k++;
        uint64_t r = bits(k);
        while (r >= n) r = bits(k);
        return r;
    }
    int64_t randrange(int64_t a, int64_t b) { return a + int64_t(below(uint64_t(b - a))); }
    int64_t randint(int64_t a, int64_t b) { return randrange(a, b + 1); }
    template <class T>
    void shuffle(std::vector<T>& x) {
        for (size_t i = x.size() - 1; i >= 1 && x.size() > 1; i--) {
            const size_t j = size_t(below(i + 1));
            std::swap(x[i], x[j]);
        }
    }
};

template <class Same>
std::vector<size_t> pyset_order_of(const std::vector<uint64_t>& hashes, Same same) {
    struct E {
        bool used = false;
        size_t item = 0;
    };
    std::vector<E> table(8);
    size_t mask = 7, fill = 0, used = 0;
    auto insert_clean = [&](std::vector<E>& t, size_t m, size_t item) {
        const uint64_t h = hashes[item];
        uint64_t perturb = h;
        size_t i = size_t(h & m);
        for (;;) {
            size_t probes = (i + 9 <= m) ? 9 : 0;
            size_t j = i;
            for (;;) {
                if (!t[j].used) {
                    t[j].used = true, t[j].item = item;
                    return;
                }
                if (probes-- == 0) break;
                j++;
            }
            perturb >>= 5;
            i = size_t((i * 5 + 1 + perturb) & m);
        }
    };
    for (size_t item = 0; item < hashes.size(); item++) {
        const uint64_t h = hashes[item];
        uint64_t perturb = h;
        size_t i = size_t(h & mask);
        bool found = false;
        for (;;) {
            size_t probes = (i + 9 <= mask) ? 9 : 0;
            size_t j = i;
            bool stop = false;
            for (;;) {
                if (!table[j].used) {
                    stop = true;
                    break;
                }
                if (hashes[table[j].item] == h && same(table[j].item, item)) {
                    found = true;
                    stop = true;
                    break;
                }
                if (probes-- == 0) break;
                j++;
            }
            if (stop) break;
            perturb >>= 5;
            i = size_t((i * 5 + 1 + perturb) & mask);
        }
        if (found) continue;
        insert_clean(table, mask, item);
        fill++, used++;
        if (fill * 5 >= mask * 3) {
            const size_t minused = used > 50000 ? used * 2 : used * 4;
            size_t ns = 8;
            while (ns <= minused) ns <<= 1;
            std::vector<E> nt(ns);
            for (const E& e : table)
                if (e.used) insert_clean(nt, ns - 1, e.item);
            table.swap(nt);
            mask = ns - 1;
            fill = used;
        }
    }
    std::vector<size_t> out;
    for (const E& e : table)
        if (e.used) out.push_back(e.item);
    return out;
}
inline uint64_t pyhash_int(long v) { return uint64_t(v == -1 ? -2 : v); }
inline uint64_t pyhash_tuple(const long* v, size_t n) {
    const uint64_t P1 = 11400714785074694791ull, P2 = 14029467366897019727ull, P5 = 2870177450012600261ull;
    uint64_t acc = P5;
    for (size_t i = 0; i < n; i++) {
        acc += pyhash_int(v[i]) * P2;
        acc = (acc << 31) | (acc >> 33);
        acc *= P1;
    }
    acc += uint64_t(n) ^ (P5 ^ 3527539ull);
    if (acc == ~uint64_t(0)) return 1546275796;
    return acc;
}
inline std::vector<long> pyset_order(const std::vector<long>& inserted) {
    std::vector<uint64_t> h;
    for (long v : inserted) h.push_back(pyhash_int(v));
    std::vector<long> out;
    for (size_t i : pyset_order_of(h, [&](size_t a, size_t b) { return inserted[a] == inserted[b]; })) out.push_back(inserted[i]);
    return out;
}

}
