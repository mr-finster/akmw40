#include "menu_sfx.h"
#include "ak_syms.h"
#include "../sms/sms.h"
#include <algorithm>
#include <cstdlib>
#include <memory>

namespace menu_sfx {

namespace {

std::vector<int16_t> g_clip[kCount];
constexpr uint8_t kSound[kCount] = {0x8a, 0xa8, 0xae, 0x98};

bool call_update(sms::Machine& s) {
    constexpr uint16_t kMark = 0xfff0, kAt = 0x8000 + (sym::rom_audioEngine_update & 0x3fff);
    s.z.sp = 0xdf00;
    s.z.sp -= 2;
    s.ram[s.z.sp & 0x1fff] = uint8_t(kMark & 0xff), s.ram[(s.z.sp + 1) & 0x1fff] = uint8_t(kMark >> 8);
    s.z.pc = kAt;
    s.z.halted = 0;
    for (int n = 0; n < 200000; n++) {
        if (s.z.pc == kMark) return true;
        z80_step(s.z);
    }
    return false;
}

}

void make(const sms::Machine& m) {
    for (auto& c : g_clip) c.clear();
    if (m.rom.size() < 0xc000) return;
    sms::Machine* const was = sms::g_machine;
    auto s = std::make_unique<sms::Machine>(m);
    sms::g_machine = s.get();
    for (int i = 0; i < kCount; i++) {
        sms::Machine& t = *s;
        t = m;
        t.bank[2] = 2, t.mapper_ctl = 0;
        t.map();
        t.psg.reset();
        t.ram[sym::v_soundControl & 0x1fff] = 0;
        bool ok = call_update(t);
        t.ram[sym::v_soundControl & 0x1fff] = kSound[i];
        std::vector<int16_t> pcm;
        for (int f = 0; f < 60 && ok; f++) {
            ok = call_update(t);
            t.psg.run(sms::kCyclesPerLine * sms::kLines, pcm);
        }
        if (!ok) continue;
        size_t end = 0;
        for (size_t k = 2; k + 1 < pcm.size(); k += 2)
            if (std::abs(pcm[k] - pcm[k - 2]) > 200) end = k + 2;
        end = std::min(pcm.size(), end + 2 * 480);
        pcm.resize(end & ~size_t(1));
        const size_t fade = std::min<size_t>(pcm.size() / 2, 240);
        for (size_t k = 0; k < fade; k++) {
            const float g = 1.0f - float(k + 1) / float(fade);
            const size_t at = pcm.size() - 2 * (fade - k);
            pcm[at] = int16_t(pcm[at] * g), pcm[at + 1] = int16_t(pcm[at + 1] * g);
        }
        g_clip[i] = std::move(pcm);
    }
    sms::g_machine = was;
    if (was) was->map();
}

const std::vector<int16_t>& clip(Id id) {
    static const std::vector<int16_t> none;
    return id >= 0 && id < kCount ? g_clip[id] : none;
}

}
