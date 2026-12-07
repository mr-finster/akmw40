#pragma once
#include <cstdint>
#include <vector>
#include "../sms/sms.h"

struct __OPLL;

namespace fm {

class Music : public sms::SoundExtra {
public:
    Music();
    ~Music() override;
    Music(const Music&) = delete;
    Music& operator=(const Music&) = delete;
    void line(const sms::Machine& m, std::vector<int16_t>& audio, size_t from) override;
    void restart();
    bool trace = false;

private:
    void sync(const sms::Machine& m);
    void find_songs(const sms::Machine& m);
    void set_song(int song);
    void write(uint8_t reg, uint8_t v);

    __OPLL* opll_ = nullptr;
    static constexpr int kSeen = 7 * 0x20;
    uint8_t seen_[kSeen] = {};
    bool force_ = true;
    bool fresh_ = true;
    struct Voice {
        bool keyed = false;
        uint16_t blk_fnum = 0xffff;
        uint8_t vol = 0xff, inst = 0xff;
        uint16_t last_ptr = 0, last_cpd = 0;
    } voice_[4];
    uint8_t hh_vol_ = 15, sd_vol_ = 15;
    float lp_ = 0;
    int custom_ = -1;
    int song_ = -1;
    struct Region { uint16_t from, to; int song; };
    std::vector<Region> regions_;
    bool found_ = false;
    uint64_t frame_ = 0;
};

}
