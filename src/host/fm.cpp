#include "fm.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../../third_party/emu2413/emu2413.h"
#include "ak_syms.h"

namespace fm {

namespace {
constexpr uint16_t kMusic = sym::v_soundMusicChannels;
constexpr int kSize = 0x20;
constexpr int oFlags = sym::v_soundMusicChannels_1_flags - kMusic;
constexpr int oHw = sym::v_soundMusicChannels_1_hardwareChannel - kMusic;
constexpr int oPtr = sym::v_soundMusicChannels_1_dataPointer - kMusic;
constexpr int oVolEnv = sym::v_soundMusicChannels_1_volumeEnvelope - kMusic;
constexpr int oVolume = sym::v_soundMusicChannels_1_volume - kMusic;
constexpr int oCpd = sym::v_soundMusicChannels_1_currentPlayDuration - kMusic;
constexpr int oNote = sym::v_soundMusicChannels_1_noteFrequency - kMusic;
constexpr int oFreq = sym::v_soundMusicChannels_1_frequencyToWrite - kMusic;
constexpr int oVol = sym::v_soundMusicChannels_1_volumeToWrite - kMusic;
static_assert(oVol < kSize, "SoftwareChannel");

uint16_t w16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

int16_t soft_clip(int s) {
    constexpr int kKnee = 26000;
    const int a = s < 0 ? -s : s;
    if (a <= kKnee) return int16_t(s);
    const double over = std::tanh(double(a - kKnee) / (32767 - kKnee)) * (32767 - kKnee);
    return int16_t((s < 0 ? -1 : 1) * (kKnee + int(over)));
}

enum : int {
    kIntro = 0, kDefault = 1, kUnderwater = 2, kCastle = 3, kBike = 4, kLevelStart = 5, kBattle = 6, kPeticopter = 7,
    kDead = 8, kJingle = 0x2e, kDefaultSlow = 0x2f
};
constexpr int kSongs[] = {kIntro, kDefault, kUnderwater, kCastle, kBike, kLevelStart, kBattle, kPeticopter, kDead, kJingle, kDefaultSlow};

enum : uint8_t {
    Custom = 0, Violin, Guitar, Piano, Flute, Clarinet, Oboe, Trumpet, Organ, Horn, Synth, Harpsichord, Vibraphone,
    SynthBass, AcousticBass, ElectricGuitar
};
struct Part { uint8_t inst; int8_t vol; int8_t oct = 0; };
struct Arrangement { Part part[3]; int custom = 0; };

constexpr uint8_t kVrc7[16][8] = {{0},
    {0x03, 0x21, 0x05, 0x06, 0xe8, 0x81, 0x42, 0x27}, {0x13, 0x41, 0x14, 0x0d, 0xd8, 0xf6, 0x23, 0x12},
    {0x11, 0x11, 0x08, 0x08, 0xfa, 0xb2, 0x20, 0x12}, {0x31, 0x61, 0x0c, 0x07, 0xa8, 0x64, 0x61, 0x27},
    {0x32, 0x21, 0x1e, 0x06, 0xe1, 0x76, 0x01, 0x28}, {0x02, 0x01, 0x06, 0x00, 0xa3, 0xe2, 0xf4, 0xf4},
    {0x21, 0x61, 0x1d, 0x07, 0x82, 0x81, 0x11, 0x07}, {0x23, 0x21, 0x22, 0x17, 0xa2, 0x72, 0x01, 0x17},
    {0x35, 0x11, 0x25, 0x00, 0x40, 0x73, 0x72, 0x01}, {0xb5, 0x01, 0x0f, 0x0F, 0xa8, 0xa5, 0x51, 0x02},
    {0x17, 0xc1, 0x24, 0x07, 0xf8, 0xf8, 0x22, 0x12}, {0x71, 0x23, 0x11, 0x06, 0x65, 0x74, 0x18, 0x16},
    {0x01, 0x02, 0xd3, 0x05, 0xc9, 0x95, 0x03, 0x02}, {0x61, 0x63, 0x0c, 0x00, 0x94, 0xC0, 0x33, 0xf6},
    {0x21, 0x72, 0x0d, 0x00, 0xc1, 0xd5, 0x56, 0x06}};
enum : int { VBell = 1, VGuitar, VWurly, VSoftBell, VXylo, VRattle, VTrumpet, VReed, VChime, VMallet, VVibes, VBrass,
             VBassGtr, VSynth, VChorus };
constexpr int8_t kLoudYm[16] = {0, -1, 0, 0, 0, 0, 0, 1, 1, -1, -1, -1, -1, -2, 0, 0};
constexpr int8_t kLoudVrc7[16] = {0, 1, 0, 0, 0, 0, 1, 1, 0, 1, 1, -1, 1, 1, 2, 2};

Part lead(int v, int oct = 0) { return {uint8_t(v < 0 ? 0 : v), int8_t(v < 0 ? kLoudVrc7[-v] : kLoudYm[v]), int8_t(oct)}; }
Part bass(int v, int oct = 0) { Part p = lead(v, oct); p.vol = int8_t(p.vol + 1); return p; }
Part harm(int v, int oct = 0) { Part p = lead(v, oct); p.vol = int8_t(p.vol + 2); return p; }
Arrangement arr3(Part a, Part b, Part c, int custom) { return {{a, b, c}, custom}; }

Arrangement default_for(int level) {
    switch (level) {
    case 1: return arr3(lead(-VBrass), bass(AcousticBass), harm(Guitar), VBrass);
    case 2: { Arrangement a = arr3(lead(Flute, 1), bass(SynthBass), harm(-VSoftBell), VSoftBell); a.part[2].vol += 2; return a; }
    case 3: return arr3(lead(Violin), bass(AcousticBass), harm(-VChime), VChime);
    case 4: return arr3(lead(-VGuitar), bass(AcousticBass), harm(Clarinet), VGuitar);
    case 5: return arr3(lead(Trumpet), bass(SynthBass), harm(-VChorus), VChorus);
    case 6: return arr3(lead(Oboe), bass(AcousticBass), harm(-VXylo, 1), VXylo);
    case 7: return arr3(lead(Organ), bass(SynthBass), harm(-VChorus), VChorus);
    case 8: return arr3(lead(Clarinet), bass(AcousticBass), harm(-VSoftBell, 1), VSoftBell);
    case 9: return arr3(lead(-VWurly), bass(SynthBass), harm(Flute), VWurly);
    case 10: return arr3(lead(Vibraphone), bass(AcousticBass), harm(-VBell, 1), VBell);
    case 11: return arr3(lead(Horn), bass(AcousticBass), harm(Harpsichord), 0);
    case 12: return arr3(lead(Piano), bass(AcousticBass), harm(-VReed), VReed);
    case 13: return arr3(lead(-VTrumpet), bass(SynthBass), harm(Organ), VTrumpet);
    case 14: return arr3(lead(Synth), bass(AcousticBass), harm(-VMallet, 1), VMallet);
    case 15: return arr3(lead(ElectricGuitar), bass(-VBassGtr), harm(Organ), VBassGtr);
    case 16: return arr3(lead(-VReed), bass(AcousticBass), harm(Harpsichord), VReed);
    default: return arr3(lead(Flute), bass(AcousticBass), harm(Guitar), 0);
    }
}

Arrangement arrangement(int song, int level) {
    switch (song) {
    case kIntro: return {{{Clarinet, 0}, {SynthBass, 0}, {Flute, 0}}};
    case kDefault:
    case kDefaultSlow: return default_for(level);
    case kUnderwater: return {{{Flute, 0}, {Guitar, 0}, {Vibraphone, -2}}};
    case kCastle: return {{{Organ, 1}, {SynthBass, -1}, {Harpsichord, 1}}};
    case kBike: return {{{Synth, 0}, {SynthBass, -1}, {ElectricGuitar, 1}}};
    case kLevelStart: return {{{Trumpet, 1}, {SynthBass, 0}, {Horn, -1}}};
    case kBattle: return {{{Synth, -1}, {SynthBass, -1}, {Piano, 1}}};
    case kPeticopter: return {{{Flute, 1}, {AcousticBass, 1}, {Vibraphone, -1}}};
    case kDead: return {{{Trumpet, 2}, {Trumpet, 1}, {Trumpet, 1}}};
    case kJingle: return {{{Trumpet, 1}, {Horn, -1}, {SynthBass, 0}}};
    default: return {{{Clarinet, 0}, {SynthBass, 0}, {Flute, 0}}};
    }
}

int env_int(const char* n) {
    const char* e = getenv(n);
    return e ? atoi(e) : -1;
}
const int g_solo = env_int("AK_FM_SOLO"), g_psg_solo = env_int("AK_FM_PSG_SOLO"), g_sfx_solo = env_int("AK_FM_SFX_SOLO");

}

Music::Music() {
    opll_ = OPLL_new(3579545, 48000);
    trace = getenv("AK_FM_TRACE") != nullptr;
    restart();
}

Music::~Music() { OPLL_delete(opll_); }

void Music::write(uint8_t reg, uint8_t v) { OPLL_writeReg(opll_, reg, v); }

void Music::restart() {
    OPLL_reset(opll_);
    write(0x16, 0x20), write(0x17, 0x50), write(0x18, 0x80);
    write(0x26, 0x05), write(0x27, 0x03), write(0x28, 0x01);
    write(0x0e, 0x20);
    hh_vol_ = sd_vol_ = 15;
    write(0x36, 15), write(0x37, 0xff), write(0x38, 0xff);
    for (Voice& v : voice_) v = Voice{};
    force_ = fresh_ = true;
    psg_mute = 0, psg_heard = 0;
    song_ = -1;
    custom_ = -1;
    static const bool lp_old = getenv("AK_FM_LP_OLD") != nullptr;
    if (!lp_old) lp_ = 0;
}

void Music::find_songs(const sms::Machine& m) {
    found_ = true;
    regions_.clear();
    std::vector<uint16_t> heads;
    const uint32_t t = sym::rom_audioEngine_sounds;
    if (m.rom.size() < t + 2 * 48) return;
    for (int i = 0; i < 48; i++) heads.push_back(w16(&m.rom[t + 2 * i]));
    std::vector<uint16_t> sorted = heads;
    std::sort(sorted.begin(), sorted.end());
    for (int s : kSongs) {
        const uint16_t h = heads[size_t(s)];
        const auto it = std::upper_bound(sorted.begin(), sorted.end(), h);
        regions_.push_back({h, it == sorted.end() ? uint16_t(0xc000) : *it, s});
    }
}

void Music::set_song(int song) {
    if (song == song_) return;
    song_ = song;
    if (trace) fprintf(stderr, "fm %llu: song %02x\n", (unsigned long long)frame_, song);
}

void Music::line(const sms::Machine& m, std::vector<int16_t>& audio, size_t from) {
    const int at = m.rom_offset(m.z.pc);
    const bool in_engine = at >= int(sym::rom_audioEngine_update) && at < int(sym::rom_songIntro);
    if (!in_engine) {
        const uint8_t* r = m.ram + (kMusic & 0x1fff);
        if (force_ || memcmp(r, seen_, kSeen) != 0) {
            memcpy(seen_, r, kSeen);
            frame_ = m.frame_count;
            sync(m);
            force_ = false;
        }
    }
    for (size_t i = from; i + 1 < audio.size(); i += 2) {
        lp_ += (float(OPLL_calc(opll_) * 8) - lp_) * 0.65f;
        const int f = int(lp_);
        for (int c = 0; c < 2; c++) audio[i + c] = soft_clip(audio[i + c] + f);
    }
}

void Music::sync(const sms::Machine& m) {
    if (!found_) find_songs(m);
    const uint8_t* r = m.ram + (kMusic & 0x1fff);
    {
        const uint8_t* c = r;
        if (c[oFlags] & 0x80) {
            const uint16_t p = w16(c + oPtr);
            for (const Region& g : regions_)
                if (p >= g.from && p < g.to) set_song(g.song);
        }
    }
    const Arrangement arr = arrangement(song_, m.ram[sym::v_level & 0x1fff]);
    if (arr.custom != custom_) {
        custom_ = arr.custom;
        for (int i = 0; i < 8; i++) write(uint8_t(i), kVrc7[custom_][i]);
    }
    uint8_t mute = 0;
    for (int h = 0; h < 4; h++) {
        bool music = false, effect = false;
        for (int k = 0; k < 7; k++) {
            const uint8_t* c = r + k * kSize;
            if (!(c[oFlags] & 0x80) || (c[oFlags] & 0x04) || ((c[oHw] >> 5) & 3) != h) continue;
            (k < 4 ? music : effect) = true;
        }
        if (music && !effect) mute |= uint8_t(1 << h);
    }
    psg_mute = g_solo >= 0 ? 15 : g_psg_solo >= 0 ? uint8_t(15 & ~(1 << g_psg_solo)) : g_sfx_solo >= 0 ? uint8_t(mute | (15 & ~(1 << g_sfx_solo))) : mute;

    uint8_t hits = 0;
    for (int k = 0; k < 4; k++) {
        const uint8_t* c = r + k * kSize;
        const bool on = (c[oFlags] & 0x80) != 0;
        const int h = (c[oHw] >> 5) & 3;
        const uint16_t note = w16(c + oNote), ptr = w16(c + oPtr), cpd = w16(c + oCpd);
        const uint8_t att = c[oVol] & 15;
        Voice& v = voice_[k];
        const bool begins = on && cpd == 0 && (ptr != v.last_ptr || v.last_cpd != 0);
        v.last_ptr = ptr, v.last_cpd = cpd;
        const bool sounding = on && note != 0 && att != 15 && (g_solo < 0 || g_solo == h) && g_psg_solo < 0 && g_sfx_solo < 0;
        if (on && h == 3) {
            if (sounding && begins && !fresh_) {
                const int vol = std::clamp(int(std::lround(att * 2 / 3.0)), 0, 15);
                const uint8_t env = c[oVolEnv];
                if (env == 1) hits |= 0x01, hh_vol_ = uint8_t(std::min(15, vol + 4));
                else {
                    hits |= 0x08 | 0x10, sd_vol_ = uint8_t(vol);
                    write(0x36, uint8_t(vol));
                }
                write(0x37, uint8_t(hh_vol_ << 4 | sd_vol_));
                if (trace) fprintf(stderr, "fm %llu: drum env %d att %d vol %d\n", (unsigned long long)frame_, env, att, c[oVolume]);
            }
            continue;
        }
        if (k >= 3) continue;
        const int ch = k;
        const Part part = arr.part[ch];
        if (!sounding) {
            if (v.keyed) {
                write(uint8_t(0x20 + ch), uint8_t(v.blk_fnum >> 8 & 0x0f));
                v.keyed = false;
            }
            if (!on && v.inst <= 15 && v.vol != 15) write(uint8_t(0x30 + ch), uint8_t(v.inst << 4 | 15)), v.vol = 15;
            continue;
        }
        uint16_t n = w16(c + oFreq);
        if (n == 0) n = note;
        int blk = 0;
        double fn = 2.25 * double(1 << 19) / n;
        if (part.inst == SynthBass) fn *= 2;
        if (part.oct > 0) fn *= double(1 << part.oct);
        if (part.oct < 0) fn /= double(1 << -part.oct);
        while (fn >= 511.5 && blk < 7) fn /= 2, blk++;
        const int fnum = std::min(511, int(std::lround(fn)));
        const uint16_t bf = uint16_t(blk << 9 | fnum);
        const uint8_t vol = uint8_t(std::clamp(int(std::lround(att * 2 / 3.0)) + part.vol, 0, 15));
        const uint8_t hi = uint8_t((blk << 1) | (fnum >> 8));
        if (begins || !v.keyed || fresh_) {
            if (v.keyed) write(uint8_t(0x20 + ch), hi);
            write(uint8_t(0x10 + ch), uint8_t(fnum & 0xff));
            write(uint8_t(0x30 + ch), uint8_t(part.inst << 4 | vol));
            write(uint8_t(0x20 + ch), uint8_t(0x10 | hi));
            v.keyed = true, v.blk_fnum = bf, v.vol = vol, v.inst = part.inst;
            if (trace)
                fprintf(stderr, "fm %llu: ch %d note %.1f Hz att %d inst %d vol %d\n", (unsigned long long)frame_, ch,
                        3579545.0 / (32.0 * n), att, part.inst, vol);
        } else {
            if (bf != v.blk_fnum) {
                write(uint8_t(0x10 + ch), uint8_t(fnum & 0xff));
                write(uint8_t(0x20 + ch), uint8_t(0x10 | hi));
                v.blk_fnum = bf;
            }
            if (vol != v.vol || part.inst != v.inst) {
                write(uint8_t(0x30 + ch), uint8_t(part.inst << 4 | vol));
                v.vol = vol, v.inst = part.inst;
            }
        }
    }
    if (hits) {
        write(0x0e, 0x20);
        write(0x0e, uint8_t(0x20 | hits));
    }
    fresh_ = false;
}

}
