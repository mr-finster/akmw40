#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <random>
#include <vector>
#include "host/sound_cushion.h"

namespace {

constexpr int kDev = 512;
constexpr int kFrame = 800;
constexpr int kLimit = 4;

struct Result {
    int clicks = 0, runouts = 0;
    double silence_ms = 0, lat_mean = 0, lat_max = 0, max_step = 0;
    std::vector<float> trace;
};

Result run(bool cushion_on, double seconds, std::function<int(long)> stall, const std::function<bool(long)>& paused,
           unsigned seed) {
    Result r;
    cushion::Cushion c;
    std::deque<int16_t> q;
    double rpos = 0;
    float ratio = 1;
    double phase = 0;
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> jitter(-120, 120);
    const long end = long(seconds * cushion::kRate);
    long t_dev = 0, t_loop = 0, last_loop = 0;
    double acc = 0;
    int16_t prev = 0;
    bool dried = false;
    double lat_sum = 0;
    long lat_n = 0;
    auto queued = [&] { return int(q.size() / 2); };
    auto put = [&](const int16_t* s, int n) { q.insert(q.end(), s, s + 2 * n); };
    while (t_dev < end || t_loop < end) {
        if (t_dev <= t_loop) {
            const int have = int((queued() - 1 - rpos) / ratio);
            if (cushion_on && have < kDev) {
                int16_t ramp[2 * cushion::kFade];
                if (const int n = c.on_short(kDev - have, ramp)) put(ramp, n);
            }
            for (int i = 0; i < kDev; i++) {
                int16_t y = 0;
                if (queued() >= 2 && rpos + 1 < queued()) {
                    const int k = int(rpos);
                    const double f = rpos - k;
                    y = int16_t(std::lround(q[2 * k] * (1 - f) + q[2 * k + 2] * f));
                    rpos += ratio;
                    const int drop = int(rpos);
                    if (drop) q.erase(q.begin(), q.begin() + 2 * std::min(drop, queued())), rpos -= drop;
                } else {
                    r.silence_ms += 1000.0 / cushion::kRate;
                    if (!dried) r.runouts++;
                    dried = true;
                    y = 0;
                    prev = y;
                    continue;
                }
                dried = false;
                const double step = std::abs(double(y) - prev);
                if (t_dev > 0) r.max_step = std::max(r.max_step, step);
                if (step > 3000) r.clicks++;
                prev = y;
            }
            if (dried && std::abs(prev) > 3000) r.clicks++;
            t_dev += kDev;
        } else {
            const double dt = double(t_loop - last_loop);
            last_loop = t_loop;
            if (paused(t_loop)) {
                acc = 0;
                if (cushion_on) c.on_pause();
            } else {
                acc += dt;
                int ran = 0;
                std::vector<int16_t> s;
                while (acc >= kFrame && ran < kLimit) {
                    for (int i = 0; i < kFrame; i++) {
                        const int16_t v = int16_t(2000 + 8000 * std::sin(phase));
                        phase += 2 * M_PI * 440 / cushion::kRate;
                        s.push_back(v), s.push_back(v);
                    }
                    acc -= kFrame, ran++;
                }
                if (acc >= kFrame) acc = std::fmod(acc, double(kFrame));
                if (!s.empty()) {
                    const int qd = queued();
                    if (t_loop > end - 10 * cushion::kRate) lat_sum += qd, lat_n++;
                    r.lat_max = std::max(r.lat_max, qd * 1000.0 / cushion::kRate);
                    const int n = int(s.size() / 2);
                    if (cushion_on) {
                        if (qd > c.target * 4) q.clear(), rpos = 0, c.on_clear();
                        const cushion::Cushion::Put p = c.on_put(queued(), s.data(), n, kFrame);
                        ratio = p.ratio;
                        std::vector<int16_t> pad(2 * size_t(p.pad), 0);
                        put(pad.data(), p.pad);
                    } else {
                        const float target = cushion::kNormal;
                        if (qd > target * 4) q.clear(), rpos = 0;
                        ratio = std::clamp(1.0f + 0.02f * (qd - target) / target, 0.99f, 1.01f);
                    }
                    put(s.data(), n);
                }
            }
            if (cushion_on && t_loop / cushion::kRate != (t_loop + kFrame) / cushion::kRate)
                r.trace.push_back(c.target * 1000 / cushion::kRate);
            t_loop += kFrame + jitter(rng) + stall(t_loop);
        }
    }
    r.lat_mean = lat_n ? lat_sum / lat_n * 1000.0 / cushion::kRate : 0;
    return r;
}

long at(double s) { return long(s * cushion::kRate); }

}

int main() {
    struct Case {
        const char* name;
        double seconds;
        std::function<int(long)> stall;
        std::function<bool(long)> paused;
    };
    auto none = [](long) { return 0; };
    auto never = [](long) { return false; };
    auto stalls = [](double from, double every, double ms) {
        return [=, next = from](long t) mutable {
            if (double(t) / cushion::kRate < next) return 0;
            next += every;
            return int(ms * cushion::kRate / 1000);
        };
    };
    const Case cases[] = {
        {"no stalls, 60 s", 60, none, never},
        {"one 60 ms stall at 5 s", 60, stalls(5, 1000, 60), never},
        {"one 250 ms stall at 5 s", 60, stalls(5, 1000, 250), never},
        {"a 60 ms stall every 3 s", 60, stalls(5, 3, 60), never},
        {"a 45 ms stall every 2 s", 60, stalls(5, 2, 45), never},
        {"a 35 ms stall every second", 60, stalls(5, 1, 35), never},
        {"a 100 ms stall every 10 s", 90, stalls(5, 10, 100), never},
        {"a menu open 2 s (10-12 s)", 30, none, [](long t) { return t >= at(10) && t < at(12); }},
    };
    bool ok = true;
    for (const Case& k : cases) {
        printf("%s\n", k.name);
        for (int on = 0; on < 2; on++) {
            const Result r = run(on, k.seconds, k.stall, k.paused, 7);
            printf("  %-8s clicks %4d  silence %7.1f ms  run-outs %3d  latency %5.1f ms (max %5.1f)  max step %5.0f\n",
                   on ? "cushion" : "before", r.clicks, r.silence_ms, r.runouts, r.lat_mean, r.lat_max, r.max_step);
            if (on && !r.trace.empty()) {
                printf("           target (ms) each 5 s:");
                for (size_t i = 0; i < r.trace.size(); i += 5) printf(" %.0f", r.trace[i]);
                printf("\n");
            }
            if (on && r.clicks) ok = false;
            if (on && &k == &cases[0] && r.lat_mean > 31.5) ok = false;
        }
    }
    printf(ok ? "ok\n" : "FAILED\n");
    return ok ? 0 : 1;
}
