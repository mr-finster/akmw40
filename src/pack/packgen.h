#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace packgen {

struct Progress {
    std::atomic<int> done{0}, total{1};
    std::atomic<bool> cancel{false};
    std::mutex mu;
    std::string step;
    void set_step(const std::string& s) {
        std::lock_guard<std::mutex> lk(mu);
        step = s;
    }
    std::string get_step() {
        std::lock_guard<std::mutex> lk(mu);
        return step;
    }
};

struct Options {
    int threads = 2;
    std::string keep_dir;
    bool log = true;
};

bool make(const std::vector<uint8_t>& rom, const std::string& out_path, Progress& progress, const Options& opt, std::string* err);

}
