#pragma once
#include "endtext.h"
#include "game.h"
#include "msgtext.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#ifdef __APPLE__
#include <pthread/qos.h>
#endif
#include "win_sched.h"
#include <vector>

namespace game {

class BuildWorker {
public:
    BuildWorker() {
        cur_ = std::make_unique<render::Frame>();
        prev_ = std::make_unique<render::Frame>();
        fb_.assign(sms::kWidth * sms::kHeight, 0u);
        th_ = std::thread([this] { loop(); });
    }
    ~BuildWorker() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            quit_ = true;
        }
        cv_.notify_all();
        th_.join();
    }
    bool busy() {
        std::lock_guard<std::mutex> lk(mu_);
        return job_ || building_;
    }
    void submit(Game& g) {
        Job& j = job_data_;
        j.m = g.m;
        j.opt = g.options;
        for (int t = 0; t < 256; t++)
            if (const uint8_t* o = j.opt.own16[size_t(t)]) {
                std::copy(o, o + 64, j.own16[t].begin());
                j.opt.own16[size_t(t)] = j.own16[t].data();
            }
        if (j.opt.food_item) std::copy(j.opt.food_item, j.opt.food_item + 96, j.food.begin()), j.opt.food_item = j.food.data();
        if (g.view_w > 0) {
            const int vx = -(g.view_w - 256) / 2;
            j.opt.cols_x0 = vx - 24, j.opt.cols_x1 = vx + g.view_w + 24;
        }
        j.hud = render::Frame::Hud{};
        g.game_hud(j.hud, true);
        j.time = j.hud.time;
        j.wide_gen = g.wide_gen, j.builder_gen = g.builder_gen, j.frames_gen = g.frames_gen;
        j.shown = msgtext::shown();
        j.cells = j.shown.cells ? *j.shown.cells : std::vector<msgtext::Cell>{};
        j.shown.cells = &j.cells;
        endtext::shown(g.m, j.ends);
        {
            std::lock_guard<std::mutex> lk(mu_);
            job_ = true;
        }
        cv_.notify_all();
    }
    const render::Frame* take(const uint32_t** original, const sms::FrameRecord** rec = nullptr) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!ready_) return nullptr;
        ready_ = false;
        if (original) *original = fb_.data();
        if (rec) *rec = rec_.get();
        return cur_.get();
    }
    int took(double* avg, double* worst) {
        std::lock_guard<std::mutex> lk(mu_);
        const int n = ms_n_;
        *avg = n ? ms_sum_ / n : 0, *worst = ms_max_;
        ms_sum_ = ms_max_ = 0, ms_n_ = 0;
        return n;
    }
    double last_ms() {
        std::lock_guard<std::mutex> lk(mu_);
        return last_ms_;
    }
    void wait() {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait(lk, [this] { return !job_ && !building_; });
    }
    bool wait_for(double ms) {
        std::unique_lock<std::mutex> lk(mu_);
        return cv_.wait_for(lk, std::chrono::microseconds(int64_t(ms * 1000)), [this] { return !job_ && !building_; });
    }

private:
    struct Job {
        sms::Machine m;
        render::Options opt;
        render::Frame::Hud hud;
        std::string time;
        uint32_t wide_gen = 0, builder_gen = 0, frames_gen = 0;
        std::array<std::array<uint8_t, 64>, 256> own16{};
        std::array<uint8_t, 96> food{};
        msgtext::Shown shown;
        std::vector<msgtext::Cell> cells;
        std::vector<endtext::Cell> ends;
    };
    void loop() {
#ifdef __APPLE__
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
#ifdef _WIN32
        winsched::thread(1);
#endif
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_.wait(lk, [this] { return quit_ || job_; });
                if (quit_) return;
                job_ = false, building_ = true;
            }
            const auto t0 = std::chrono::steady_clock::now();
            build(job_data_);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            {
                std::lock_guard<std::mutex> lk(mu_);
                building_ = false, ready_ = true;
                ms_sum_ += ms, ms_max_ = std::max(ms_max_, ms), ms_n_++, last_ms_ = ms;
            }
            cv_.notify_all();
        }
    }
    void build(Job& j) {
        msgtext::set_shown_override(&j.shown);
        endtext::set_shown_override(&j.ends);
        if (j.builder_gen != builder_gen_) {
            builder_ = render::Builder{};
            cur_ = std::make_unique<render::Frame>(), prev_ = std::make_unique<render::Frame>();
            builder_gen_ = j.builder_gen, wide_gen_ = j.wide_gen, frames_gen_ = j.frames_gen;
        }
        if (j.frames_gen != frames_gen_) cur_->valid = prev_->valid = false, frames_gen_ = j.frames_gen;
        if (j.wide_gen != wide_gen_) builder_.wide.reset(), wide_gen_ = j.wide_gen;
        if (j.opt.art != last_art_ || j.opt.widescreen != last_wide_) {
            render::WideTracker keep = builder_.wide;
            render::Builder fresh;
            fresh.keep_title(builder_);
            fresh.keep_entities(builder_);
            builder_ = std::move(fresh);
            builder_.wide = keep;
            cur_->valid = false;
            last_art_ = j.opt.art, last_wide_ = j.opt.widescreen;
        }
        std::swap(cur_, prev_);
        builder_.build(j.m, j.opt, prev_->valid ? prev_.get() : nullptr, *cur_);
        render::Frame::Hud& h = cur_->hud;
        const render::Frame::Hud& g = j.hud;
        static_cast<render::Frame::HudGame&>(h) = g;
        h.time = h.lives_on ? j.time : std::string();
        if (j.m.own_picture) std::copy(j.m.vdp.fb, j.m.vdp.fb + sms::kWidth * sms::kHeight, fb_.begin());
        *rec_ = j.m.vdp.rec;
        msgtext::set_shown_override(nullptr);
        endtext::set_shown_override(nullptr);
    }

    std::thread th_;
    std::mutex mu_;
    std::condition_variable cv_;
    bool quit_ = false, job_ = false, building_ = false, ready_ = false;
    double ms_sum_ = 0, ms_max_ = 0, last_ms_ = 0;
    int ms_n_ = 0;
    Job job_data_;
    render::Builder builder_;
    std::unique_ptr<render::Frame> cur_, prev_;
    std::vector<uint32_t> fb_;
    std::unique_ptr<sms::FrameRecord> rec_ = std::make_unique<sms::FrameRecord>();
    const render::ArtPack* last_art_ = nullptr;
    bool last_wide_ = true;
    uint32_t wide_gen_ = 0, builder_gen_ = 0, frames_gen_ = 0;
};

}
