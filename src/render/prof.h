#pragma once
#include <cstdint>
#include <ctime>

namespace render::prof {
constexpr int kN = 32;
struct State {
    uint64_t ns[kN] = {};
    const char* name[kN] = {};
    bool on = false;
    bool fine = false;
    bool cpu = false;
};
inline State g;
inline thread_local uint64_t last = 0;
inline uint64_t now() {
    timespec ts;
    clock_gettime(g.cpu ? CLOCK_THREAD_CPUTIME_ID : CLOCK_MONOTONIC, &ts);
    return uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
}
inline void start() {
    if (g.on) last = now();
}
inline void mark(int i, const char* n) {
    if (!g.on) return;
    const uint64_t t = now();
    __atomic_fetch_add(&g.ns[i], t - last, __ATOMIC_RELAXED);
    g.name[i] = n;
    last = t;
}
inline void mark_fine(int i, const char* n) {
    if (g.fine) mark(i, n);
}
}
