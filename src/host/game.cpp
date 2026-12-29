#include "game.h"
#include "msgtext.h"
#include "endtext.h"
#include "text.h"
#include "icons.h"
#include "title_art.h"
#include "safe_file.h"
#include "../render/renderer.h"
#include <algorithm>
#include <cstdlib>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>
#include "../engine/engine.h"
#include "../engine/hooks.h"
#include "../rt/rec.h"
#include "sha1.h"
#include "zip.h"
#include "ak_syms.h"
#include <cstddef>

namespace game {

const RomInfo kRoms[2] = {
    {"8cecf8ed0f765163b2657be1b0a3ce2a9cb767f4", "Alex Kidd in Miracle World (USA, Europe)", 0x17a40e29},
    {"6d052e0cca3f2712434efd856f733c03011be41c", "Alex Kidd in Miracle World (USA, Europe) (Rev 1)", 0xaed9aac4},
};

bool read_file(const std::string& path, std::vector<uint8_t>& out, size_t max) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    uint8_t buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        if (out.size() + n > max) break;
        out.insert(out.end(), buf, buf + n);
    }
    const bool ok = n == 0 && !ferror(f);
    fclose(f);
    if (!ok) out.clear();
    return ok;
}

static bool known_sha1(const std::string& h) {
    if (h == rec_rom_sha1) return true;
    for (const RomInfo& i : kRoms)
        if (h == i.sha1) return true;
    return false;
}

std::vector<uint8_t> fit_rom(const std::vector<uint8_t>& rom) {
    constexpr size_t kGame = 0x20000, kHeader = 512;
    auto blank_from = [](const std::vector<uint8_t>& r, size_t from) {
        if (r.size() <= from || (r[from] != 0x00 && r[from] != 0xff)) return false;
        return std::all_of(r.begin() + std::ptrdiff_t(from), r.end(), [&](uint8_t b) { return b == r[from]; });
    };
    const bool header = rom.size() % 0x4000 == kHeader;
    std::vector<uint8_t> first;
    for (int pass = 0; pass < 2; pass++) {
        const bool cut = (pass == 0) == header;
        if (cut && rom.size() < kHeader) continue;
        std::vector<uint8_t> r(rom.begin() + std::ptrdiff_t(cut ? kHeader : 0), rom.end());
        if (known_sha1(sha1_hex(r))) return r;
        if (r.size() > kGame && blank_from(r, kGame)) {
            std::vector<uint8_t> t(r.begin(), r.begin() + kGame);
            if (known_sha1(sha1_hex(t))) return t;
        }
        if (pass == 0) first = std::move(r);
    }
    return first;
}

RomRead read_rom(const std::string& path, std::vector<uint8_t>& out, std::string* inner) {
    out.clear();
    if (inner) inner->clear();
    std::error_code ec;
    if (std::filesystem::is_directory(std::filesystem::path(path), ec)) return RomRead::unreadable;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return RomRead::unreadable;
    uint8_t magic[4] = {};
    const size_t got = fread(magic, 1, 4, f);
    const long at = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    fclose(f);
    const bool is_zip = got == 4 && zip::is_zip(std::vector<uint8_t>(magic, magic + 4));
    const size_t cap = is_zip ? kZipMax : kRomMax;
    if (at < 0 || size_t(at) > cap) return RomRead::too_big;
    std::vector<uint8_t> d;
    if (!read_file(path, d, cap)) return RomRead::unreadable;
    if (d.empty()) return RomRead::unreadable;
    if (!is_zip) {
        out = std::move(d);
        return RomRead::ok;
    }
    std::vector<zip::Entry> list;
    if (!zip::list(d, list)) return RomRead::zip_bad;
    auto lower_ext = [](const std::string& n) {
        const size_t dot = n.find_last_of('.');
        std::string e = dot == std::string::npos ? "" : n.substr(dot);
        for (char& c : e) c = char(std::tolower(uint8_t(c)));
        return e;
    };
    std::vector<size_t> cands;
    for (size_t i = 0; i < list.size(); i++) {
        const zip::Entry& e = list[i];
        const std::string& n = e.name;
        const size_t slash = n.find_last_of("/\\");
        const std::string base = slash == std::string::npos ? n : n.substr(slash + 1);
        const std::string ext = lower_ext(base);
        if (e.dir() || base.empty() || base[0] == '.' || n.compare(0, 9, "__MACOSX/") == 0 || n.find("/__MACOSX/") != std::string::npos) continue;
        if (ext != ".sms" && ext != ".bin") continue;
        cands.push_back(i);
    }
    if (cands.empty()) return RomRead::zip_none;
    std::stable_partition(cands.begin(), cands.end(), [&](size_t i) {
        for (const RomInfo& r : kRoms)
            if (list[i].crc == r.crc && list[i].size == 0x20000) return true;
        return false;
    });
    std::vector<uint8_t> other, any;
    std::string other_name, any_name;
    bool any_sms = false, too_big = false, empty = false, bad = false;
    int tries = 0;
    for (size_t i : cands) {
        if (++tries > 64) break;
        std::vector<uint8_t> r;
        const zip::Got g = zip::extract(d, list[i], kRomMax, r);
        if (g == zip::Got::too_big) too_big = true;
        if (g == zip::Got::bad) bad = true;
        if (g == zip::Got::ok && r.empty()) empty = true;
        if (g != zip::Got::ok || r.empty()) continue;
        const std::string h = sha1_hex(fit_rom(r));
        if (h == rec_rom_sha1) {
            if (inner) *inner = list[i].name;
            out = std::move(r);
            return RomRead::ok;
        }
        const bool is_sms = lower_ext(list[i].name) == ".sms";
        if (known_sha1(h) && other.empty()) other = r, other_name = list[i].name;
        if (any.empty() || (is_sms && !any_sms)) any = r, any_name = list[i].name, any_sms = is_sms;
    }
    std::vector<uint8_t>& take = !other.empty() ? other : any;
    if (other.empty() && bad) return RomRead::zip_bad;
    if (take.empty()) return empty ? RomRead::unreadable : too_big ? RomRead::zip_none : RomRead::zip_bad;
    if (inner) *inner = !other.empty() ? other_name : any_name;
    out = std::move(take);
    return RomRead::ok;
}

std::string rom_read_message(RomRead r, const std::string& path) {
    switch (r) {
    case RomRead::ok: return "";
    case RomRead::unreadable: return tr::fill(tr::ROM_EMPTY, {{"path", path}});
    case RomRead::too_big: return tr::fill(tr::ROM_NOT_THIS, {{"sha1", "-"}});
    case RomRead::zip_bad: return tr::fill(tr::ROM_ZIP_BAD, {{"path", path}});
    case RomRead::zip_none: return tr::fill(tr::ROM_ZIP_NONE, {{"path", path}});
    }
    return "";
}

static food::Set other_food(const food::Set& own, const std::string& dir) {
    food::Set kept, o;
    if (food::unseal(own, o)) return o;
    if (!food::is_hamburger(own))
        return !dir.empty() && food::load_set(dir + "food_hamburger.bin", kept) ? kept : food::drawn_hamburger(own);
    if (!dir.empty() && food::load_set(dir + "food_riceball.bin", kept)) return kept;
    return food::Set{};
}

bool Game::load(const std::vector<uint8_t>& rom, std::string* err) {
    std::vector<uint8_t> r = fit_rom(rom);
    const std::string h = sha1_hex(r);
    if (h != rec_rom_sha1 && allow_foreign) {
        if (!m.load_rom(r, err)) return false;
        pristine = m.rom;
        use_rec = false;
        rt::init(m.rom.size());
        reset();
        return true;
    }
    if (h != rec_rom_sha1) {
        const char *other = nullptr, *need = kRoms[1].name;
        for (const RomInfo& i : kRoms) {
            if (h == i.sha1) other = i.name;
            if (!strcmp(rec_rom_sha1, i.sha1)) need = i.name;
        }
        if (err) {
            if (other)
                *err = tr::fill(tr::ROM_OTHER_REV, {{"which", other}, {"need", need}});
            else
                *err = tr::fill(tr::ROM_NOT_THIS, {{"sha1", h}});
        }
        return false;
    }
    own_food_ = food::Set{}, food_swaps_.clear(), food_undo_.clear(), food_held_.clear(), food_shown_ = -1;
    title_art::unseal(r);
    options.title_art = title_art::get();
    if (r.size() < 0x40000) r.resize(0x40000, 0);
    icons::build(r);
    make_food_icons(r);
    for (int i = 0; i < render::kModeCount && i < 8; i++) options.front_icon[i] = icons::get(icons::for_label(render::kModes[i]));
    {
        auto rd16 = [&](size_t o) { return o + 1 < r.size() ? uint16_t(r[o] | r[o + 1] << 8) : uint16_t(0); };
        const size_t anim = sym::rom_alexDeadAnimationDescriptor;
        const int frames = anim < r.size() ? r[anim] : 0;
        for (int fr = 0; fr < frames && fr < 4; fr++) {
            const size_t desc = rd16(anim + 1 + 2 * size_t(fr));
            if (desc + 2 >= r.size()) continue;
            const int idx = r[desc] & 0x7f, n = std::min<int>(r[desc + 1], 12);
            const size_t set = 0x10000 + (rd16(0x10000 + 2 * size_t(idx)) & 0x3fff);
            int left = -1, right = -1;
            for (int k = 0; k < n; k++) {
                const int dy = r[desc + 3 + size_t(k)], dx = r[desc + 3 + size_t(n) + 2 * size_t(k)];
                const int t = r[desc + 4 + size_t(n) + 2 * size_t(k)];
                if (dy == 8 && dx == 0) left = t;
                if (dy == 8 && dx == 8) right = t;
            }
            if (left < 0 || right < 0) continue;
            const size_t tl = 0x10000 + (rd16(set + 1 + 2 * size_t(left)) & 0x3fff);
            const size_t tr = 0x10000 + (rd16(set + 1 + 2 * size_t(right)) & 0x3fff);
            if (tl + 24 > r.size() || tr + 24 > r.size()) continue;
            for (int i = 0; i < 24; i++) {
                uint8_t b = r[tl + size_t(i)], m2 = 0;
                for (int k = 0; k < 8; k++) m2 = uint8_t(m2 | (((b >> k) & 1) << (7 - k)));
                r[tr + size_t(i)] = m2;
            }
        }
    }
    end_run();
    if (arena.on()) end_arena();
    if (!m.load_rom(r, err)) return false;
    pristine = m.rom;
    rt::init(m.rom.size());
    engine::configure_from_env();
    engine::configure_patches_from_env();
    if (!engine::patches_chosen()) engine::set_patch("coins", use_rec);
    if (!engine::patches_chosen()) engine::set_patch("ringswitch", use_rec && !getenv("AK_RING_SWITCH_OLD"));
    msgtext::apply(pristine);
    endtext::apply(pristine);
    engine::init(m.rom.size());
    reset();
    return true;
}

bool Game::start_arena(uint32_t seed, const arena::Who who[4], std::string* err) {
    end_run();
    reset();
    if (!arena.begin(m, pristine, seed, who, err)) {
        end_arena();
        return false;
    }
    builder = render::Builder{}, builder_gen++;
    arena_begun_ = arena.begun();
    cur = std::make_unique<render::Frame>();
    prev = std::make_unique<render::Frame>();
    return true;
}

void Game::end_arena() {
    if (!arena.on() && m.rom == pristine) return;
    arena.stop();
    std::copy(pristine.begin(), pristine.end(), m.rom.begin());
    msgtext::rom_copied(m);
    endtext::rom_copied();
    reset();
}

void Game::set_fm(bool on) {
    if (on == fm_on()) return;
    m.sound_extra = nullptr;
    fm_.reset();
    if (on) fm_ = std::make_unique<fm::Music>(), m.sound_extra = fm_.get();
}

void Game::reset() {
    msgtext::reset();
    endtext::reset(m);
    if (arena.on()) {
        arena.stop();
        std::copy(pristine.begin(), pristine.end(), m.rom.begin());
        msgtext::rom_copied(m);
        endtext::rom_copied();
    }
    m.run_cpu = use_rec ? rt::run_rec : sms::run_interpreter;
    const int e = engine < 0 ? (engine::any_enabled() ? 1 : 0) : engine;
    if (use_rec && e == 1) m.run_cpu = engine::run;
    if (use_rec && e == 2) m.run_cpu = engine::run_verify;
    m.reset();
    sound_restart();
    rewind_clear();
    m.pause = false;
    cont_inject_ = 0, cont_state_ = 0;
    builder = render::Builder{}, builder_gen++;
    engine::hooks::spawn_reset();
    cur = std::make_unique<render::Frame>();
    prev = std::make_unique<render::Frame>();
}

bool Game::keep_food(const std::vector<uint8_t>& rom, bool* hamburger) {
    food::Set s;
    const std::vector<uint8_t> r = fit_rom(rom);
    if (!food::read_set(r, s) || food_dir.empty()) return false;
    const bool burger = food::is_hamburger(s);
    if (hamburger) *hamburger = burger;
    const std::string path = food_dir + (burger ? "food_hamburger.bin" : "food_riceball.bin");
    food::Set old;
    if (food::load_set(path, old) && old.item == s.item && old.eating == s.eating) return false;
    food_shown_ = -1;
    return food::save_set(path, s);
}

void Game::game_over_choice(uint8_t& pad1) {
    const uint16_t nt = m.vdp.name_base();
    auto vr = [&](int row, int col) -> uint8_t* { return &m.vdp.vram[(nt + row * 64 + col * 2) & 0x3fff]; };
    const bool over = (m.ram[sym::v_gameState & 0x1fff] & 0x0f) == sym::STATE_LIFE_LOST && m.ram[sym::v_lives & 0x1fff] == 1 &&
                      vr(10, 10)[0] == 0xd7;
    if (!continue_choice || !over || arena.on()) {
        cont_state_ = 0, cont_prev_ = pad1;
        return;
    }
    const uint8_t hi = vr(10, 10)[1];
    auto put = [&](int row, int col, const std::string& t) {
        for (size_t i = 0; i < t.size(); i++) {
            uint8_t* p = vr(row, col + int(i));
            p[0] = uint8_t(std::toupper(static_cast<unsigned char>(t[i])) + 0x90), p[1] = hi;
        }
    };
    auto bcd = [&](uint32_t a) { return int((m.ram[a & 0x1fff] >> 4) * 10 + (m.ram[a & 0x1fff] & 15)); };
    const int money = bcd(sym::v_money) + 100 * bcd(sym::v_money + 1) + 10000 * bcd(sym::v_money + 2);
    const int cost = m.rom.size() > 0x48e ? (m.rom[0x48c] >> 4) * 10 + (m.rom[0x48c] & 15) + 100 * ((m.rom[0x48d] >> 4) * 10 + (m.rom[0x48d] & 15)) : 40;
    uint8_t& timer = m.ram[sym::_RAM_C07F_ & 0x1fff];
    if (cont_inject_ > 0) {
        if (cont_inject_ == 2) pad1 = sms::kUp;
        else m.ram[sym::v_itemBeignBoughtIndex & 0x1fff] = 7, pad1 = sms::kUp | sms::kB2;
        cont_inject_--;
        return;
    }
    const uint8_t press = uint8_t(pad1 & ~cont_prev_);
    cont_prev_ = pad1;
    const bool can = money >= cost && !ended_;
    auto draw = [&] {
        if (can) {
            put(18, 10, "CONTINUE  " + std::to_string(cost * 10));
            put(18, 8, cont_sel_ == 0 ? ">" : " ");
        }
        put(can ? 20 : 18, 10, "END");
        put(can ? 20 : 18, 8, cont_sel_ == 1 ? ">" : " ");
    };
    if (cont_state_ == 0) cont_state_ = 1, cont_sel_ = can ? 0 : 1, draw();
    if (cont_state_ == 1) {
        if (can && (press & (sms::kUp | sms::kDown))) cont_sel_ ^= 1, draw();
        if (press & (sms::kB1 | sms::kB2)) {
            if (cont_sel_ == 1) {
                cont_state_ = 2, timer = 1;
            } else if (can) {
                put(18, 8, std::string(16, ' ')), put(20, 8, std::string(16, ' '));
                cont_inject_ = 2, cont_state_ = 2;
            }
        }
        if (cont_state_ == 1 && timer < 0x40) timer = 0x40;
    }
    if (cont_inject_ == 0) pad1 = 0;
}

void Game::make_food_icons(const std::vector<uint8_t>& r) {
    food::Set own;
    if (!food::read_set(r, own)) return;
    const bool burger = food::is_hamburger(own);
    for (int f = 0; f < 2; f++) {
        food::Set s = own, want, kept;
        if ((f == 1) != burger) {
            if (food::unseal(own, want)) s = want;
            else if (f == 1) s = (!food_dir.empty() && food::load_set(food_dir + "food_hamburger.bin", kept)) ? kept : food::drawn_hamburger(own);
            else if (!food_dir.empty() && food::load_set(food_dir + "food_riceball.bin", kept)) s = kept;
            else continue;
        }
        int dx[3];
        food::centred(s, dx);
        icons::set_food(f, s.item.data(), dx, r);
    }
}

std::string Game::timer_text() const {
    const int64_t tenths = int64_t(double(timer_) * 10.0 / kFrameRate);
    const int64_t s = tenths / 10, t = tenths % 10;
    char b[32];
    if (s >= 3600) snprintf(b, sizeof b, "TIME %d:%02d:%02d.%d", int(s / 3600), int(s / 60 % 60), int(s % 60), int(t));
    else snprintf(b, sizeof b, "TIME %d:%02d.%d", int(s / 60), int(s % 60), int(t));
    return b;
}

void Game::frame(uint8_t pad1, uint8_t pad2, bool pause) {
    rw_pushed_ = false;
    if (!rw_replay_) rewind_push(pad1, pad2, pause), rw_shown_ = std::min(rw_shown_ + 1, 1000);
    rw_snd_from_ = m.audio.size();
    options.prev_scroll_v = uint16_t(m.ram[sym::v_horizontalScroll & 0x1fff] | m.ram[(sym::v_horizontalScroll + 1) & 0x1fff] << 8);
    options.prev_alex_v = uint16_t(m.ram[sym::v_alex_xPos & 0x1fff] | m.ram[(sym::v_alex_xPos + 1) & 0x1fff] << 8);
    options.prev_v_number = m.vdp.rec.frame, options.prev_v_ok = true;
    struct KeepSound {
        Game& g;
        ~KeepSound() {
            if (g.rw_pushed_ && !g.rw_.empty() && g.m.audio.size() >= g.rw_snd_from_)
                g.rw_.back().snd.assign(g.m.audio.begin() + long(g.rw_snd_from_), g.m.audio.end());
        }
    } keep_sound{*this};
    game_over_choice(pad1);
    m.pad[0] = pad1;
    m.pad[1] = pad2;
    if (m.frame_count < 120) pause = false;
    m.pause = pause;
    if (arena.on()) {
        m.pause = false;
        arena.step(m, arena_pads);
        static const bool round_wide_old = getenv("AK_ARENA_ROUND_WIDE_OLD") != nullptr;
        if (arena.begun() != arena_begun_) {
            arena_begun_ = arena.begun();
            if (!round_wide_old) builder.wide.reset(), wide_gen++;
        }
        if (arena.quit() || !arena.on()) {
            if (!arena.quit()) fprintf(stderr, "arena: the next round couldn't start: back to the title\n");
            end_arena();
            return;
        }
    }
    const bool logo = !arena.on() && (m.ram[sym::v_gameState & 0x1fff] & 0x0f) <= 1 && m.ram[sym::v_currentTitleScreen & 0x1fff] >= 6;
    logo_frames_ = logo ? logo_frames_ + 1 : 0;
    if (logo && options.front_menu >= 0) logo_frames_ = std::max(logo_frames_, 121);
    if (logo_frames_ > 120) m.ram[sym::v_titleScreenLogoTimer & 0x1fff] = 3;
    endtext::frame(m);
    m.run_frame();
    endtext::frame(m);
    msgtext::frame(m);
    if (run.on && !arena.on() && run.stage >= run.opt.length && run.cur.crown_desc && m.ram[sym::v_level & 0x1fff] == miracle::kFinaleLevel &&
        (m.ram[0xd800 & 0x1fff] & 1)) {
        for (int i = 0; i < 128; i++) {
            const uint8_t v = m.rom[sym::rom__DATA_1C449_ + uint32_t(i)];
            m.vdp.vram[0x3100 + i] = v, m.vdp.rec.vram[0x3100 + i] = v;
        }
        for (int k = 0; k < 24; k++) {
            const uint16_t e = uint16_t((sym::v_entities + k * 32) & 0x1fff);
            if (m.ram[e] == 0x44) m.ram[e + 7] = uint8_t(run.cur.crown_desc & 0xff), m.ram[e + 8] = uint8_t(run.cur.crown_desc >> 8);
        }
        if ((m.ram[sym::v_gameState & 0x1fff] & 0x0f) == sym::STATE_LEVEL_COMPLETED) {
            m.ram[sym::v_level & 0x1fff] = 17;
            m.ram[sym::v_gameState & 0x1fff] = 0x08;
        }
    }
    {
        const int gs = m.ram[sym::v_gameState & 0x1fff] & 0x0f;
        const uint16_t ptr = uint16_t(m.ram[sym::v_endingSequencePointer & 0x1fff] | m.ram[(sym::v_endingSequencePointer + 1) & 0x1fff] << 8);
        if (arena.on() || gs <= 2) timer_state_ = 0, timer_ = 0, ended_ = false;
        else {
            if (gs == sym::STATE_BONUS_LEVEL && ptr >= uint16_t(0x8000 | (sym::rom_data_endingSequenceText & 0x3fff)) && ptr < 0xc000) ended_ = true;
            if (timer_state_ == 0) timer_state_ = 1;
            if (timer_state_ == 1) {
                timer_++;
                if (ended_ || (ptr != ending_ptr_ && ptr == uint16_t(0x8000 | (sym::rom_data_endingSequenceText & 0x3fff)))) timer_state_ = 2;
            }
        }
        ending_ptr_ = ptr;
    }
    {
        const uint8_t gs_now = m.ram[sym::v_gameState & 0x1fff] & 0x0f;
        static const bool respawn_old = getenv("AK_RESPAWN_SAFE_OLD") != nullptr;
        const bool vertical = (m.ram[sym::v_scrollFlags & 0x1fff] >> sym::SCROLL_VERTICAL_BIT) & 1;
        static const bool late_old = getenv("AK_RESPAWN_LATE_OLD") != nullptr;
        const uint8_t grace = m.ram[sym::v_invincibilityTimer & 0x1fff];
        const bool late = !late_old && gs_now == sym::STATE_GAMEPLAY && life_lost_gs_ == sym::STATE_LIFE_LOST && !life_lost_seen_ && grace >= 0xfd;
        const bool placed = !vertical && m.ram[sym::v_alexActionState & 0x1fff] == 2 &&
                            ((gs_now == sym::STATE_LIFE_LOST && grace == 0xff) || late);
        if (late && getenv("AK_RESPAWN_LOG")) fprintf(stderr, "respawn: seen late, grace %d, state %d\n", grace, m.ram[(sym::v_alex + 0x1a) & 0x1fff]);
        life_lost_seen_ = gs_now == sym::STATE_LIFE_LOST && placed;
        life_lost_gs_ = gs_now;
        static const bool narrow = getenv("AK_RESPAWN_NARROW") != nullptr;
        const uint8_t foot = m.ram[(sym::v_alex + 0x1a) & 0x1fff];
        const bool on_foot = run.on && !arena.on() && !respawn_old && !narrow && !vertical &&
                             gs_now == sym::STATE_GAMEPLAY && (foot == 1 || foot == 2 || foot == 4) &&
                             m.ram[(sym::v_alex + 0x0c) & 0x1fff] >= 8 && m.ram[(sym::v_alex + 0x0c) & 0x1fff] <= 232 &&
                             !(m.ram[(sym::v_alex + 1) & 0x1fff] & 0x80);
        if (!on_foot) in_block_frames_ = 0;
        if (run.on && !arena.on() && !respawn_old && (placed || on_foot)) {
            uint8_t& ax = m.ram[(sym::v_alex + 0x0c) & 0x1fff];
            uint8_t& ay = m.ram[(sym::v_alex + 0x0e) & 0x1fff];
            if (const char* t = getenv("AK_TEST_RESPAWN_AT")) {
                int tx = 0, ty = 0;
                if (sscanf(t, "%d,%d", &tx, &ty) == 2) ax = uint8_t(tx), ay = uint8_t(ty);
            }
            auto entry = [&](int sx, int sy, uint8_t& tile) {
                const uint8_t hs = m.ram[(sym::v_horizontalScroll + 1) & 0x1fff], vs = m.ram[(sym::v_verticalScroll + 1) & 0x1fff];
                const uint8_t c = uint8_t(sx - hs), e = uint8_t((c >> 2) & 0x3e);
                int a = sy + vs;
                if (a > 0xff) a = (a & 0xff) + 0x20;
                a &= 0xff;
                if (a >= 0xe0) a = (a + 0x20) & 0xff;
                const uint16_t addr = uint16_t(0xc800 + (a & 0xf8) * 8 + e);
                tile = m.ram[addr & 0x1fff];
                return m.ram[(addr + 1) & 0x1fff];
            };
            auto solid = [&](int sx, int sy) { uint8_t t; return (entry(sx, sy, t) & 0x80) != 0; };
            auto deadly = [&](int sx, int sy) {
                uint8_t t;
                return (entry(sx, sy, t) & 0xe0) == 0xa0 && t >= 0x40 && t < 0x70;
            };
            auto safe = [&](int x, int y) {
                if (x < 8 || x > 232 || y < 8 || y > 0x90) return false;
                for (int dx : {narrow ? 0 : 3, 8, narrow ? 8 : 13})
                    for (int dy : {1, 8, 16, 23})
                        if (solid(x + dx, y + dy)) return false;
                bool floor = false;
                for (int dx : {0, 8}) {
                    if (deadly(x + dx, y + 25)) return false;
                    floor |= solid(x + dx, y + 25);
                }
                return floor;
            };
            if (placed && run.cur.level == 13 && m.rom[size_t(sym::rom_levelSpawnStates) + 12] == 0 && !getenv("AK_FOOT_RESPAWN_OLD") && ax < 120) ax = uint8_t(240 - ax);
            bool move = placed && !safe(ax, ay);
            if (on_foot) {
                const bool in = solid(ax + 4, ay + 14) || solid(ax + 8, ay + 14) || solid(ax + 12, ay + 14);
                in_block_frames_ = in ? in_block_frames_ + 1 : 0;
                if (in_block_frames_ >= 30) move = true, in_block_frames_ = 0;
            }
            if (move) {
                int bx = -1, by = -1, bd = 1 << 30;
                for (int x = 16; x <= 224; x += 8)
                    for (int y = 16; y <= 0x90; y += 8)
                        if (safe(x, y) && !safe(x, y + 8)) {
                            const int d = std::abs(x - ax) * 2 + std::abs(y - ay);
                            if (d < bd) bd = d, bx = x, by = y;
                        }
                if (bx >= 0) {
                    fprintf(stderr, "Miracle Run: Alex %s at %d,%d, in a block or on lava: put at %d,%d\n", placed ? "back after a life lost" : "on foot", ax, ay, bx, by);
                    ax = uint8_t(bx), ay = uint8_t(by);
                    m.ram[(sym::v_alex + 1) & 0x1fff] &= 0x7f;
                }
            }
        }
    }
    if (run.on && !arena.on() && (m.ram[sym::v_gameState & 0x1fff] & 0x0f) == sym::STATE_GAMEPLAY) {
        const uint8_t st = m.ram[(sym::v_alex + 0x1a) & 0x1fff], y = m.ram[(sym::v_alex + 0x0e) & 0x1fff];
        if (st == 3 && y >= 0xc4 && y < 0xe0) m.ram[(sym::v_alex + 1) & 0x1fff] |= 0x80;
        static const bool ladder_flag_old = getenv("AK_LADDER_FLAG_OLD") != nullptr;
        uint8_t& u3 = m.ram[(sym::v_alex + 0x14) & 0x1fff];
        if (!ladder_flag_old && st == 3 && (u3 & 0x08) && (m.ram[(sym::v_alex + 0x12) & 0x1fff] & 0x80)) u3 &= uint8_t(~0x08);
    }
    icons::show_food(food);
    if (const uint32_t* fi = icons::get(food ? icons::kFoodBurger : icons::kFoodRice)) options.front_icon[1] = fi;
    const int food_now = food + (arena.on() ? 2 : 0);
    if (food_now != food_shown_ || (food_swaps_.empty() && food != 0 && own_food_.valid)) {
        if (!food_swaps_.empty()) {
            std::vector<food::Swap> back = food_swaps_;
            for (food::Swap& w : back) std::swap(w.from, w.to);
            food::apply(m, back);
            food_swaps_.clear(), food_held_.clear();
        }
        food_shown_ = food_now;
        if (!own_food_.valid) food::read_set(m.rom, own_food_);
        const bool own_burger = food::is_hamburger(own_food_);
        food::Set want;
        if ((food == 1 && !own_burger) || (food == 0 && own_burger)) want = other_food(own_food_, food_dir);
        if (want.valid && arena.on()) food::recolour_item(want, 11, 9);
        if (want.valid) {
            food_swaps_ = food::swaps(own_food_, want), food_item_ = want.item;
            for (food::Swap w : food_swaps_) {
                std::swap(w.from, w.to);
                bool have = false;
                for (const food::Swap& u : food_undo_) have |= u.from == w.from;
                if (!have) food_undo_.push_back(w);
            }
        }
        const food::Set& shown = want.valid ? want : own_food_;
        food_dx_ = shown.top_dx;
        food::centred(shown, food_pieces_);
        for (int k = 0; k < 3 && own_food_.top_dx_at; k++) {
            const size_t at = own_food_.top_dx_at + size_t(k) * 2;
            if (at < m.rom.size()) m.rom[at] = uint8_t(food_pieces_[k]);
            if (at < pristine.size()) pristine[at] = uint8_t(food_pieces_[k]);
        }
    }
    food::apply(m, food_swaps_, food_held_);
    options.food_item = food_swaps_.empty() ? nullptr : food_item_.data();
    options.food_dx = food_dx_;
    for (int k = 0; k < 3; k++) arena.food_dx[k] = food_pieces_[k];
    options.arena_hud = arena.on() ? arena.hud() : std::vector<std::string>{};
    options.arena = arena.on();
    if (arena.on()) options.arena_sprites = arena.sprites();
    else options.arena_sprites.clear();
    for (int t = 0; t < 256; t++) options.own16[size_t(t)] = arena.on() ? arena.own16(t) : nullptr;
    options.own16_colour = arena.own16_colour(), options.own16_outline = arena.own16_outline();
    for (int t = 0; t < 256; t++) {
        options.flash_mask[size_t(t)] = arena.on() ? arena.flash_mask(t) : 0;
        options.flash_ci[size_t(t)] = arena.on() ? arena.flash_ci(t) : 0;
    }
    options.run_stage = run.on ? run.stage : -1;
    options.arena_shake_x = render::g_shake_x, options.arena_shake_y = render::g_shake_y;
    options.death_shake = render::g_shake_on;
    options.time_of_day = 0;
    if (const char* e = getenv("AK_TIME")) options.time_of_day = atoi(e);
    options.run_final = run.on && run.stage >= run.opt.length;
    options.run_length = run.opt.length;
    options.dive_across = run.on && run.cur.boat_width ? run.cur.boat_width : 3;
    options.run_seed = run.seed;
    picture_words();
    if (!build) return;
    build_picture();
}

void Game::picture_words() {
    static const tr::text kModeText[] = {tr::MODE_CLASSIC, tr::MODE_MIRACLE_RUN, tr::MODE_ARENA, tr::MODE_OPTIONS, tr::MODE_QUIT};
    for (int i = 0; i < render::kModeCount && i < 5; i++) options.mode_word[i] = kModeText[i];
    options.run_stage_word = options.run_final ? std::string(tr::MAP_RUN_FINAL) : tr::fill(tr::MAP_RUN_STAGE, {{"n", std::to_string(options.run_stage + 1)}});
    options.final_word = tr::HUD_FINAL;
}

void Game::build_picture() {
    if (options.art != last_art_ || options.widescreen != last_wide_) {
        render::WideTracker keep = builder.wide;
        render::Builder fresh;
        fresh.keep_title(builder);
        fresh.keep_entities(builder);
        builder = std::move(fresh);
        builder.wide = keep;
        cur->valid = false;
        last_art_ = options.art, last_wide_ = options.widescreen;
    }
    std::swap(cur, prev);
    render::Options opt = options;
    if (view_w > 0) {
        const int vx = -(view_w - 256) / 2;
        opt.cols_x0 = vx - 24, opt.cols_x1 = vx + view_w + 24;
    }
    builder.build(m, opt, prev->valid ? prev.get() : nullptr, *cur);
    game_hud(cur->hud, cur->hud.lives_on);
}

void Game::game_hud(render::Frame::Hud& h, bool lives_on) {
    h.wins_on = arena.on() && !arena.match_over();
    for (bool& b : h.mark) b = false;
    h.rewind = rw_replay_ || rw_shown_ < 2 ? (rw_end_ ? 2 : 1) : 0;
    h.time = show_timer && timer_state_ && lives_on ? timer_text() : std::string();
    h.end_on = arena.on() && arena.match_over();
    h.count = arena.on() && !arena.match_over() ? arena.count_shown() : -1;
    h.banner = arena.on() ? arena.round_banner() : std::string();
    h.end_sel = arena.end_sel(), h.end_winner = arena.match_winner(), h.end_age = arena.end_age();
    h.end_head = arena.on() ? arena.winner_text(arena.match_winner()) : std::string();
    h.clock = arena.on() && !arena.match_over() ? arena.clock() : std::string();
    h.banner_rgba = 0xffffffffu;
    if (!h.banner.empty()) {
        const int w = arena.winner();
        const uint8_t c = w >= 0 ? arena.suit_colour(m, w) : 0x3f;
        h.banner_rgba = ((c & 3) * 85u) << 24 | (((c >> 2) & 3) * 85u) << 16 | (((c >> 4) & 3) * 85u) << 8 | 0xffu;
    }
    for (int i = 0; i < 4; i++) h.portrait[i] = arena.on() ? arena.portrait(i) : nullptr;
    if (h.end_on)
        for (int i = 0; i < 4; i++)
            h.end_stat[i][0] = arena.stat_line(i, 0), h.end_stat[i][1] = arena.stat_line(i, 1), h.end_title[i] = arena.title(i);
    if (arena.on())
        for (int i = 0; i < 4; i++) {
            h.in[i] = arena.playing(i);
            h.wins[i] = arena.wins(i);
            h.mark[i] = !h.end_on && arena.at(i, h.mark_x[i], h.mark_y[i]);
            const uint8_t c = arena.suit_colour(m, i);
            h.colour[i] = ((c & 3) * 85u) << 24 | (((c >> 2) & 3) * 85u) << 16 | (((c >> 4) & 3) * 85u) << 8 | 0xffu;
        }
}

bool Game::title_opening_done() const {
    static const bool old = getenv("AK_TITLE_DONE_OLD") != nullptr;
    return m.ram[sym::v_currentTitleScreen & 0x1fff] >= 6 &&
           (old || m.ram[sym::v_introTimer & 0x1fff] || m.ram[(sym::v_introTimer + 1) & 0x1fff]);
}

bool Game::settle_title_logo() {
    const bool logo = !arena.on() && (m.ram[sym::v_gameState & 0x1fff] & 0x0f) <= 1 && m.ram[sym::v_currentTitleScreen & 0x1fff] >= 6;
    if (!logo || (logo_frames_ > 120 && m.vdp.cram[2] == 0x03)) return false;
    logo_frames_ = 121;
    m.vdp.cram[2] = 0x03;
    frame(0, 0, false);
    return true;
}

void Game::start_run(uint32_t seed, bool from_power_on) { start_run(seed, from_power_on, RunOptions{}); }

void Game::start_run(uint32_t seed, bool from_power_on, const RunOptions& opt) {
    if (!pristine.empty()) std::copy(pristine.begin(), pristine.end(), m.rom.begin());
    msgtext::rom_copied(m);
    endtext::rom_copied();
    run = Run{};
    run.on = true;
    msgtext::set_run(true);
    run.seed = seed;
    run.opt = opt;
    run.opt.length = std::clamp(opt.length, 1, 120);
    run.opt.lives = std::clamp(opt.lives, 1, 9);
    stage_ahead(0);
    m.before_frame = [](sms::Machine&, void* g) { static_cast<Game*>(g)->run_step(); };
    m.before_frame_user = this;
    if (!engine::patches_chosen()) engine::set_patch("shaftcam", use_rec);
    if (!engine::patches_chosen()) engine::set_patch("boatdive", use_rec);
    if (!engine::patches_chosen()) engine::set_patch("footrespawn", use_rec && !getenv("AK_FOOT_RESPAWN_OLD"));
    if (!engine::patches_chosen()) engine::set_patch("flamescroll", use_rec && !getenv("AK_FLAME_SCROLL_OLD"));
    if (!engine::patches_chosen()) engine::set_patch("watersong", use_rec && !getenv("AK_WATER_SONG_OLD"));
    if (from_power_on) reset();
}

void Game::end_run() {
    if (!run.on) return;
    run.on = false;
    msgtext::set_run(false);
    if (!engine::patches_chosen()) engine::set_patch("shaftcam", false);
    if (!engine::patches_chosen()) engine::set_patch("boatdive", false);
    if (!engine::patches_chosen()) engine::set_patch("footrespawn", false);
    if (!engine::patches_chosen()) engine::set_patch("flamescroll", false);
    if (!engine::patches_chosen()) engine::set_patch("watersong", false);
    engine::hooks::boat_dive_width = 0;
    m.before_frame = nullptr;
    std::copy(pristine.begin(), pristine.end(), m.rom.begin());
    msgtext::rom_copied(m);
    endtext::rom_copied();
    m.map();
    builder.wide.reset(), wide_gen++;
}

namespace {
constexpr uint16_t kRunStage = (sym::v_level + 1) & 0x1fff;
}

std::shared_ptr<const Game::StageMade> Game::make_run_stage(std::vector<uint8_t> base, uint32_t seed, int stage, int length) {
    auto a = std::make_shared<StageMade>();
    a->seed = seed, a->stage = stage, a->length = length;
    a->rom = base;
    a->base = std::move(base);
    if (stage >= length) {
        a->ok = miracle::make_stage(a->rom, seed, stage, &a->s, &a->err, false, 0, true);
        if (a->ok) a->s.summary = "the finale, Janken's Castle's rooms: " + a->s.summary + ", Janken the Great at its end";
    } else {
        a->ok = miracle::make_stage(a->rom, seed, stage, &a->s, &a->err, false, miracle::interlude_level(seed, stage));
    }
    return a;
}

void Game::stage_ahead(int stage) {
    static const bool no_ahead = std::getenv("AK_NO_AHEAD") != nullptr;
    if (no_ahead || !run.on || pristine.empty()) return;
    try {
        ahead_ = std::async(std::launch::async, make_run_stage, pristine, run.seed, stage, run.opt.length).share();
    } catch (const std::system_error&) {
        ahead_ = {};
    }
}

void Game::run_step() {
    const uint8_t st = m.ram[sym::v_gameState & 0x1fff] & 0x0f;
    uint8_t& level = m.ram[sym::v_level & 0x1fff];
    uint8_t& kept = m.ram[kRunStage];
    {
        uint8_t* ram = m.ram;
        auto rd16 = [&](uint16_t a) { return uint16_t(ram[a & 0x1fff] | ram[(a + 1) & 0x1fff] << 8); };
        auto next_row = [](uint16_t a) { a = uint16_t(a + 0x40); return (a >> 8) >= 0xcf ? uint16_t(0xc800 | (a & 0xff)) : a; };
        static const bool flames_old = getenv("AK_FLAME_ROOMS_OLD") != nullptr;
        if (!flames_old && use_rec && st == sym::STATE_GAMEPLAY && (level == 11 || level == 16) && !(ram[sym::v_scrollFlags & 0x1fff] & 0x0f))
            for (int k = 1; k < 0x1e; k++) {
                const uint16_t e = uint16_t((sym::v_entities + k * 32) & 0x1fff);
                if (ram[e] != 0x3d || !(ram[e + 1] & 1) || !(ram[e + 0x19] | ram[e + 0x1a])) continue;
                for (int b = 0; b < 32; b++) ram[e + b] = 0;
                ram[e + 5] = 1;
            }
        for (int k = 1; k < 24; k++) {
            const uint16_t e = uint16_t((sym::v_entities + k * 32) & 0x1fff);
            if (ram[e] != 0x14) continue;
            const uint16_t dst = uint16_t(ram[e + 28] | ram[e + 29] << 8);
            const int rows = ram[e + 30], w = ram[e + 31];
            if (dst < 0xc800 || dst >= 0xcf00 || uint32_t(dst) + uint32_t(rows) * 0x40 < 0xcf00) continue;
            uint16_t below = dst;
            for (int r = 0; r < rows; r++) below = next_row(below);
            uint8_t any = 0;
            for (int i = 0; i < std::max(1, w >> 1); i++) any |= ram[uint16_t(below + 2 * i) & 0x1fff];
            if (any) {
                if (getenv("AK_TRAP_DEBUG")) fprintf(stderr, "trap: frame %u slot %d stopped on what's under it\n", unsigned(m.frame_count), k);
                for (int b = 0; b < 32; b++) ram[e + b] = 0;
                ram[e + 5] = 1;
            } else if (ram[e + 3] == 1 && !ram[sym::v_nametableChangeRequest & 0x1fff] &&
                       (ram[sym::v_scrollFlags & 0x1fff] & 0x0f) && (st == sym::STATE_GAMEPLAY || st == sym::STATE_LIFE_LOST)) {
                ram[e + 3] = 2;
            } else if (ram[e + 3] == 1 && !ram[sym::v_nametableChangeRequest & 0x1fff] && !(ram[sym::v_scrollFlags & 0x1fff] & 0x0f) &&
                       (st == sym::STATE_GAMEPLAY || st == sym::STATE_LIFE_LOST)) {
                const uint16_t to = next_row(dst);
                ram[e + 3] = uint8_t(ram[e + 25] + 1);
                ram[sym::v_soundControl & 0x1fff] = 0xa2;
                ram[e + 28] = uint8_t(to), ram[e + 29] = uint8_t(to >> 8);
                ram[sym::v_nametableChangeDestination & 0x1fff] = uint8_t(to), ram[(sym::v_nametableChangeDestination + 1) & 0x1fff] = uint8_t(to >> 8);
                ram[sym::nametableChangeSourceMetatile & 0x1fff] = ram[e + 26], ram[(sym::nametableChangeSourceMetatile + 1) & 0x1fff] = ram[e + 27];
                ram[sym::_RAM_C208_ & 0x1fff] = ram[e + 30], ram[sym::_RAM_C209_ & 0x1fff] = ram[e + 31];
                ram[sym::v_nametableChangeRequest & 0x1fff] = 0x85;
                if (getenv("AK_TRAP_DEBUG")) fprintf(stderr, "trap: frame %u slot %d stepped down round the map's end\n", unsigned(m.frame_count), k);
            }
        }
        if (ram[sym::v_nametableChangeRequest & 0x1fff] == 0x85) {
            uint16_t src = rd16(sym::nametableChangeSourceMetatile), dst = rd16(sym::v_nametableChangeDestination);
            const int rows = ram[sym::_RAM_C208_ & 0x1fff], w = ram[sym::_RAM_C209_ & 0x1fff];
            bool crosses = false;
            for (uint16_t d = dst, r = 0; r < rows; r++, d = next_row(d)) crosses |= (d >> 8) >= 0xcf || int(d & 0x3f) + w > 0x40 || uint32_t(d) + uint32_t(w) > 0xcf00;
            uint32_t rows_end = uint32_t(dst) + uint32_t(rows) * 0x40;
            crosses |= rows_end > 0xcf00;
            if (crosses && dst >= 0xc800 && dst < 0xcf00) {
                const uint32_t from = 7u * 0x4000u + (src & 0x3fffu);
                for (int r = 0; r < rows; r++, dst = next_row(dst))
                    for (int i = 0; i < w; i++) {
                        const uint32_t sa = from + uint32_t(r * w + i);
                        const uint8_t v = sa < m.rom.size() ? m.rom[sa] : 0;
                        const uint16_t ra = uint16_t(dst + i);
                        if (ra < 0xc800 || ra >= 0xcf00) continue;
                        ram[ra & 0x1fff] = v;
                        const uint16_t va = uint16_t(0x3800 + (ra - 0xc800));
                        m.vdp.vram[va] = v, m.vdp.rec.vram[va] = v;
                    }
                ram[sym::v_nametableChangeRequest & 0x1fff] = 0;
                if (getenv("AK_TRAP_DEBUG")) fprintf(stderr, "trap: frame %u drew %d rows round the map's end\n", unsigned(m.frame_count), rows);
            }
        }
        static const bool boxes_back = getenv("AK_BOXES_BACK") != nullptr;
        if (run.on && !boxes_back && st == 10 && !run.cur.room_boxes.empty() && level == uint8_t(run.cur.level)) {
            const std::vector<std::vector<uint8_t>>& rb = run.cur.room_boxes;
            auto row_at = [](size_t k) { return size_t((sym::v_metatileDeletesTable & 0x1fff) + k / 8 * 0x100 + k % 8 * 0x20); };
            size_t first = 0;
            while (first < rb.size() && rb[first].empty()) first++;
            if (first < rb.size() && !ram[row_at(first)]) {
                for (size_t k = 0; k < rb.size(); k++) {
                    ram[row_at(k)] = uint8_t(rb[k].size());
                    for (size_t i = 0; i < rb[k].size(); i++) ram[row_at(k) + 1 + i * 2] = 0, ram[row_at(k) + 2 + i * 2] = rb[k][i];
                }
                const size_t here = size_t(ram[sym::v_verticalScreenNumber & 0x1fff] % 6) * 8 + ram[sym::v_horizontalScreenNumber & 0x1fff] % 8;
                const uint16_t at = uint16_t(0xc000 + row_at(here));
                ram[sym::targetBase_RAM_C07A_ & 0x1fff] = uint8_t(at), ram[(sym::targetBase_RAM_C07A_ + 1) & 0x1fff] = uint8_t(at >> 8);
            }
        }
        engine::hooks::boat_dive_width = run.on ? run.cur.boat_width : 0;
        engine::hooks::boat_dive_below = miracle::boat_below(run.cur.boat_width + 1);
        if (run.on && run.cur.boat_width && ram[sym::v_verticalScreenNumber & 0x1fff] == 1) {
            uint8_t& w = ram[sym::v_levelWidth & 0x1fff];
            uint8_t& fl = ram[sym::v_scrollFlags & 0x1fff];
            if (w == 3) w = uint8_t(run.cur.boat_width);
            else if (fl == 0 && ram[sym::v_horizontalScreenNumber & 0x1fff] < run.cur.boat_width)
                fl = 0x08, w = uint8_t(run.cur.boat_width);
        }
        if (run.on && st == 10) {
            const int vs = ram[sym::v_verticalScroll & 0x1fff];
            const int hs = ram[(sym::v_horizontalScroll + 1) & 0x1fff], vsc = ram[(sym::v_verticalScroll + 1) & 0x1fff];
            auto solid = [&](int sx, int sy) {
                const int col = ((sx - hs) >> 2) & 0x3e;
                int a = sy + vsc;
                if (a > 255) a += 0x20;
                a &= 0xff;
                if (a >= 0xe0) a = (a + 0x20) & 0xff;
                return (ram[(0xc800 + (a & 0xf8) * 8 + col + 1) & 0x1fff] & 0x80) != 0;
            };
            const uint8_t vsn = ram[sym::v_verticalScreenNumber & 0x1fff];
            const bool diving = ram[(sym::v_alex + 0x1a) & 0x1fff] == 19;
            if (run.cur.boat_width && (vsn == 1 || (diving && vsc >= 16 && vsc < 192))) {
                const int ax = ram[(sym::v_alex + 0x0c) & 0x1fff], top = (vsn == 1 ? 0 : 192 - vsc) + 4;
                uint8_t& ay = ram[(sym::v_alex + 0x0e) & 0x1fff];
                int under = 0;
                for (int dx : {0, 8}) {
                    int y = top;
                    while (y < 184 && solid(ax + dx, y)) y += 8;
                    if (y > top) under = std::max(under, y - 4);
                }
                if (under && ay < 0x90 && ay + 26 >= top - 4 && ay + 8 < under &&
                    (diving || (solid(ax, ay + 8) && solid(ax + 8, ay + 8) && solid(ax, ay + 16) && solid(ax + 8, ay + 16))))
                    ay = uint8_t(ay + 6);
            }
            auto stack_top = [&](int x, int y) {
                if (!solid(x, y)) return -1;
                int top = y;
                while (top - 8 >= y - 15 && solid(x, top - 8)) top -= 8;
                return top - ((top + vsc) & 7);
            };
            static const bool sink_old = std::getenv("AK_SINK_OLD") != nullptr;
            for (int k = 1; k < 24; k++) {
                const uint16_t e = uint16_t((sym::v_entities + k * 32) & 0x1fff);
                if (ram[e] != 0x54) continue;
                const int x = ram[e + 12], y = ram[e + 14];
                const bool on_screen = !ram[e + 9] && !ram[e + 10] && y >= 16 && y < 0xb0;
                if (!sink_old && on_screen && ram[e + 24] == 0x02 && x + 14 > 255 && (ram[e + 17] || ram[e + 18] || ram[e + 22] != 0x30 || ram[e + 23])) {
                    const int top = stack_top(x + 2, y + 17);
                    if (top >= 0 && top - 16 <= y && y - (top - 16) <= 15) {
                        ram[e + 14] = uint8_t(top - 16), ram[e + 13] = 0;
                        ram[e + 17] = ram[e + 18] = 0, ram[e + 22] = 0x30, ram[e + 23] = 0;
                    }
                }
                if (ram[e + 17] || ram[e + 18] || ram[e + 22] != 0x30 || ram[e + 23]) continue;
                const int d = (ram[e + 14] + vs) & 15;
                if (d >= 1 && d <= 7) ram[e + 14] = uint8_t(ram[e + 14] - d), ram[e + 13] = 0;
                if (sink_old || !on_screen) continue;
                const int y1 = ram[e + 14];
                int lift = 0;
                for (int ex : {x + 2, x + 14})
                    if (ex <= 255)
                        if (const int top = stack_top(ex, y1 + 15); top >= 0) lift = std::max(lift, y1 + 16 - top);
                if (lift < 1 || lift > 15) continue;
                const int ny = y1 - lift;
                bool clear = true;
                for (int ex : {x + 2, x + 14})
                    if (ex <= 255) clear = clear && !solid(ex, ny + 1) && !solid(ex, ny + 9);
                if (clear) ram[e + 14] = uint8_t(ny), ram[e + 13] = 0;
            }
        }
    }
    if (st <= 2 && run.stage >= 0) {
        run.reached = std::max(run.reached, run.stage + 1);
        run.stage = -1;
        std::copy(pristine.begin(), pristine.end(), m.rom.begin());
        msgtext::rom_copied(m);
        endtext::rom_copied();
        m.map();
        builder.wide.reset(), wide_gen++;
        return;
    }
    if (st <= 2) return;
    int stage;
    if (st == 3) {
        if (!(kept & 0x80)) stage = run.first;
        else {
            const int prev = kept & 0x7f;
            if (prev >= run.opt.length) {
                if (level != miracle::kFinaleLevel) return;
                stage = prev;
            } else {
                stage = level == run_level_of(prev) + 1 ? prev + 1 : prev;
            }
        }
    } else {
        if (!(kept & 0x80) || run.stage == (kept & 0x7f)) return;
        stage = kept & 0x7f;
    }
    if (stage != run.stage) {
        std::shared_ptr<const StageMade> made;
        if (ahead_.valid()) {
            const std::shared_ptr<const StageMade>& a = ahead_.get();
            if (a && a->seed == run.seed && a->stage == stage && a->length == run.opt.length && a->base == pristine) made = a;
        }
        ahead_ = {};
        if (!made) made = make_run_stage(pristine, run.seed, stage, run.opt.length);
        if (!made->ok) {
            run.error = made->err;
            if (stage >= run.opt.length) fprintf(stderr, "miracle: the finale: %s\n", made->err.c_str());
            else fprintf(stderr, "miracle: stage %d: %s\n", stage + 1, made->err.c_str());
            return;
        }
        const std::vector<uint8_t>& r = made->rom;
        const miracle::Stage& s = made->s;
        std::copy(r.begin(), r.end(), m.rom.begin());
        msgtext::rom_copied(m);
        endtext::rom_copied(m);
        m.map();
        run.cur = s;
        run.stage = stage;
        builder.wide.reset(), wide_gen++;
        if (st == 3) fprintf(stderr, "miracle: stage %d (seed %u): %s\n", stage + 1, run.seed, s.summary.c_str());
        if (stage < run.opt.length) stage_ahead(stage + 1);
    }
    if (st == 3) {
        if (!(kept & 0x80)) {
            m.ram[sym::v_lives & 0x1fff] = uint8_t(run.opt.lives);
            m.ram[sym::v_money & 0x1fff] = 0x00;
            m.ram[(sym::v_money + 1) & 0x1fff] = 0x00;
            m.ram[(sym::v_money + 2) & 0x1fff] = 0x00;
        }
        level = uint8_t(run.cur.level);
        kept = uint8_t(0x80 | stage);
    }
}

namespace {
const char kMagic[8] = {'A', 'K', 'M', 'W', 'S', 'T', '0', '1'};
const char kCheck[8] = {'A', 'K', 'M', 'W', 'S', 'U', 'M', '1'};
uint64_t state_hash(const uint8_t* p, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}
}

void Game::snapshot(std::vector<uint8_t>& out) const {
    out.clear();
    auto put = [&](const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    };
    put(kMagic, 8);
    put(&m.z, sizeof m.z);
    put(&m.vdp, sizeof m.vdp);
    put(&m.psg, sizeof m.psg);
    put(m.ram, sizeof m.ram);
    put(m.bank, sizeof m.bank);
    put(&m.mapper_ctl, 1);
    put(&m.io_ctl, 1);
    put(&m.mem_ctl, 1);
    put(&m.line, sizeof m.line);
    put(&m.frame_count, sizeof m.frame_count);
    ModeTag t = mode_tag();
    t.pad_[0] = endtext::state_tag(m);
    put(&t, sizeof t);
    uint8_t mt[msgtext::kTail];
    msgtext::snapshot_tail(mt);
    put(mt, sizeof mt);
}

Game::ModeTag Game::mode_tag() const {
    ModeTag t{};
    t.run = run.on ? 1 : 0;
    if (run.on) t.seed = run.seed, t.length = run.opt.length, t.interludes = run.opt.interludes ? 1 : 0;
    return t;
}

bool Game::restore(const std::vector<uint8_t>& d, std::string* err) {
    const size_t need = 8 + sizeof m.z + sizeof m.vdp + sizeof m.psg + sizeof m.ram + sizeof m.bank + 3 + sizeof m.line +
                        sizeof m.frame_count;
    const size_t tail = d.size() >= need + sizeof(ModeTag) ? d.size() - need - sizeof(ModeTag) : 0;
    const bool sized = d.size() == need || (d.size() >= need + sizeof(ModeTag) && (tail == 0 || tail == 3 || tail == msgtext::kTail));
    if (!sized || memcmp(d.data(), kMagic, 8) || !cur || !prev) {
        if (err) *err = tr::SAY_STATE_OTHER;
        return false;
    }
    uint8_t end_tag = 0;
    if (d.size() >= need + sizeof(ModeTag)) {
        ModeTag t, now = mode_tag();
        memcpy(&t, d.data() + need, sizeof t);
        end_tag = t.pad_[0], t.pad_[0] = 0;
        if (memcmp(&t, &now, sizeof t) != 0) {
            if (err) *err = tr::SAY_STATE_MODE;
            return false;
        }
    }
    const uint8_t* p = d.data() + 8;
    auto take = [&](void* dst, size_t n) {
        memcpy(dst, p, n);
        p += n;
    };
    take(&m.z, sizeof m.z);
    const int rate = m.psg.rate;
    take(&m.vdp, sizeof m.vdp);
    take(&m.psg, sizeof m.psg);
    m.vdp.settle();
    m.psg.settle(rate);
    m.z.iff1 = m.z.iff1 != 0, m.z.iff2 = m.z.iff2 != 0, m.z.halted = m.z.halted != 0, m.z.ei_delay = m.z.ei_delay != 0;
    if (m.z.im > 2) m.z.im = 1;
    take(m.ram, sizeof m.ram);
    take(m.bank, sizeof m.bank);
    for (uint8_t& b : m.bank) b = uint8_t(b % std::max<size_t>(1, m.rom.size() / 0x4000));
    take(&m.mapper_ctl, 1);
    take(&m.io_ctl, 1);
    take(&m.mem_ctl, 1);
    take(&m.line, sizeof m.line);
    if (int(m.line) < 0 || int(m.line) >= sms::kLines) m.line = 0;
    take(&m.frame_count, sizeof m.frame_count);
    sms::g_machine = &m;
    m.map();
    ended_ = false;
    if (timer_state_ == 2) timer_state_ = 1;
    engine::hooks::spawn_reset();
    {
        uint8_t mt[msgtext::kTail] = {0, 0xff, 0xff, 0};
        if (tail) memcpy(mt, d.data() + need + sizeof(ModeTag), tail);
        msgtext::restore_tail(m, mt, tail ? tail : msgtext::kTail);
    }
    endtext::restore(m, end_tag);
    if (!own_food_.valid) food::read_set(pristine, own_food_);
    if (own_food_.valid)
        if (const food::Set o = other_food(own_food_, food_dir); o.valid)
            for (food::Swap w : food::swaps(own_food_, o)) {
                std::swap(w.from, w.to);
                bool have = false;
                for (const food::Swap& u : food_undo_) have |= u.from == w.from;
                if (!have) food_undo_.push_back(w);
            }
    food_settle();
    sound_restart();
    cont_inject_ = 0, cont_state_ = 0;
    rewind_clear();
    if (static const bool keep_builder = getenv("AK_LOAD_KEEP_BUILDER") != nullptr; keep_builder) builder.wide.reset();
    else builder = render::Builder{}, builder_gen++;
    wide_gen++;
    prev->valid = false;
    cur->valid = false;
    frames_gen++;
    return true;
}

void Game::rw_capture(std::vector<uint8_t>& out) const {
    out.clear();
    auto put = [&](const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    };
    const uint8_t* v = reinterpret_cast<const uint8_t*>(&m.vdp);
    const size_t fb = size_t(reinterpret_cast<const uint8_t*>(&m.vdp.fb) - v), frames = size_t(reinterpret_cast<const uint8_t*>(&m.vdp.frames) - v);
    put(&m.z, sizeof m.z);
    put(v, fb);
    put(v + frames, sizeof m.vdp - frames);
    put(&m.psg, sizeof m.psg);
    put(m.ram, sizeof m.ram);
    put(m.bank, sizeof m.bank);
    put(&m.mapper_ctl, 1);
    put(&m.io_ctl, 1);
    put(&m.mem_ctl, 1);
    put(&m.line, sizeof m.line);
    put(&m.frame_count, sizeof m.frame_count);
    uint8_t mt[msgtext::kTail];
    msgtext::snapshot_tail(mt);
    put(mt, sizeof mt);
}

void Game::rw_put(const std::vector<uint8_t>& d) {
    const uint8_t* p = d.data();
    auto take = [&](void* dst, size_t n) {
        memcpy(dst, p, n);
        p += n;
    };
    uint8_t* v = reinterpret_cast<uint8_t*>(&m.vdp);
    const size_t fb = size_t(reinterpret_cast<uint8_t*>(&m.vdp.fb) - v), frames = size_t(reinterpret_cast<uint8_t*>(&m.vdp.frames) - v);
    take(&m.z, sizeof m.z);
    take(v, fb);
    take(v + frames, sizeof m.vdp - frames);
    take(&m.psg, sizeof m.psg);
    take(m.ram, sizeof m.ram);
    take(m.bank, sizeof m.bank);
    take(&m.mapper_ctl, 1);
    take(&m.io_ctl, 1);
    take(&m.mem_ctl, 1);
    take(&m.line, sizeof m.line);
    take(&m.frame_count, sizeof m.frame_count);
    uint8_t mt[msgtext::kTail];
    take(mt, sizeof mt);
    sms::g_machine = &m;
    m.map();
    ended_ = false;
    if (timer_state_ == 2) timer_state_ = 1;
    engine::hooks::spawn_reset();
    msgtext::restore_tail(m, mt, sizeof mt);
    food_settle();
    sound_restart();
}

void Game::food_settle() {
    food::apply(m.vdp.vram, food_undo_);
    food_held_.clear();
}

namespace {
constexpr size_t kRewindFrames = 20 * 60;
void rw_pack(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, std::vector<uint8_t>& out) {
    out.clear();
    auto len = [&](size_t n) {
        while (n >= 0x80) out.push_back(uint8_t(n | 0x80)), n >>= 7;
        out.push_back(uint8_t(n));
    };
    const size_t n = a.size();
    size_t i = 0;
    while (i < n) {
        size_t z = i;
        while (z < n && a[z] == b[z]) z++;
        if (z >= n) break;
        size_t e = z;
        while (e < n && !(a[e] == b[e] && (e + 1 >= n || a[e + 1] == b[e + 1]))) e++;
        len(z - i), len(e - z);
        for (size_t k = z; k < e; k++) out.push_back(uint8_t(a[k] ^ b[k]));
        i = e;
    }
}
void rw_unpack(const std::vector<uint8_t>& d, std::vector<uint8_t>& into) {
    size_t i = 0, at = 0;
    auto len = [&] {
        size_t n = 0;
        for (int sh = 0; i < d.size(); sh += 7) {
            const uint8_t c = d[i++];
            n |= size_t(c & 0x7f) << sh;
            if (!(c & 0x80)) break;
        }
        return n;
    };
    while (i < d.size()) {
        at += len();
        const size_t l = len();
        for (size_t k = 0; k < l && at < into.size() && i < d.size(); k++) into[at++] ^= d[i++];
    }
}
}

void Game::rewind_clear() {
    rw_.clear();
    rw_full_.clear();
    rw_level_ = -1;
}

bool Game::can_rewind() const {
    const int gs = m.ram[sym::v_gameState & 0x1fff] & 0x0f;
    return rewind_on && !arena.on() && gs > 2 && cont_state_ == 0;
}

void Game::rewind_push(uint8_t p1, uint8_t p2, bool pause) {
    if (!can_rewind()) {
        if (!rewind_on || arena.on() || (m.ram[sym::v_gameState & 0x1fff] & 0x0f) <= 2) {
            if (getenv("AK_RW_DEBUG") && !rw_.empty()) fprintf(stderr, "rewind: cleared, state %d cont %d\n", m.ram[sym::v_gameState & 0x1fff], cont_state_);
            rewind_clear();
        }
        return;
    }
    const int level = m.ram[sym::v_level & 0x1fff] | (run.on ? (run.stage + 1) << 8 : 0);
    static const bool dbg = getenv("AK_RW_DEBUG") != nullptr;
    if (level != rw_level_) {
        if (dbg) fprintf(stderr, "rewind: cleared, level %x -> %x\n", rw_level_, level);
        rewind_clear(), rw_level_ = level;
    }
    rw_capture(rw_tmp_);
    RewindEntry e{{}, p1, p2, pause};
    if (!rw_full_.empty() && rw_full_.size() == rw_tmp_.size()) rw_pack(rw_tmp_, rw_full_, e.back);
    else {
        if (dbg && !rw_.empty()) fprintf(stderr, "rewind: cleared, size %zu -> %zu\n", rw_full_.size(), rw_tmp_.size());
        rw_.clear();
    }
    std::swap(rw_full_, rw_tmp_);
    rw_.push_back(std::move(e));
    rw_pushed_ = true;
    if (rw_.size() > kRewindFrames) {
        rw_.pop_front();
        std::vector<uint8_t>().swap(rw_.front().back);
    }
}

bool Game::rewind_step(int n) {
    rw_shown_ = 0;
    if (!can_rewind() || rw_.size() < 2) {
        rw_end_ = true;
        if (cur) cur->hud.rewind = can_rewind() ? 2 : 0;
        return false;
    }
    std::vector<int16_t> back;
    for (int i = 0; i < n && rw_.size() >= 2; i++) {
        const std::vector<int16_t>& s = rw_.back().snd;
        for (size_t k = s.size() / 2; k-- > 0;) back.push_back(s[2 * k]), back.push_back(s[2 * k + 1]);
        rw_unpack(rw_.back().back, rw_full_);
        rw_.pop_back();
    }
    rw_put(rw_full_);
    rw_replay_ = true;
    const RewindEntry e = rw_.back();
    rw_end_ = rw_.size() < 2;
    const size_t keep = m.audio.size();
    frame(e.p1, e.p2, e.pause);
    rw_replay_ = false;
    m.audio.resize(keep);
    const size_t frames_in = back.size() / 2, frames_out = std::max<size_t>(1, frames_in / size_t(std::max(1, n)));
    for (size_t k = 0; k < frames_out && frames_in; k++) {
        int l = 0, r = 0, c = 0;
        for (size_t j = k * frames_in / frames_out; j < (k + 1) * frames_in / frames_out; j++) l += back[2 * j], r += back[2 * j + 1], c++;
        c = std::max(c, 1);
        m.audio.push_back(int16_t(l / c * 7 / 8)), m.audio.push_back(int16_t(r / c * 7 / 8));
    }
    return true;
}

bool Game::save_state(const std::string& path, std::string* err) const {
    std::vector<uint8_t> d;
    snapshot(d);
    const uint64_t h = state_hash(d.data(), d.size());
    d.insert(d.end(), kCheck, kCheck + 8);
    for (int i = 0; i < 8; i++) d.push_back(uint8_t(h >> (8 * i)));
    FILE* f = safe_file::open(path);
    if (!f) {
        if (err) *err = tr::fill(tr::SAY_CANT_WRITE, {{"path", path}});
        return false;
    }
    fwrite(d.data(), 1, d.size(), f);
    const bool ok = safe_file::done(f, path);
    if (!ok && err) *err = tr::fill(tr::SAY_CANT_WRITE, {{"path", path}});
    return ok;
}

bool Game::load_state(const std::string& path, std::string* err) {
    std::vector<uint8_t> d;
    if (!read_file(path, d)) {
        if (err) *err = tr::SAY_NO_STATE;
        return false;
    }
    if (d.size() >= 16 && memcmp(d.data() + d.size() - 16, kCheck, 8) == 0) {
        uint64_t h = 0;
        for (int i = 0; i < 8; i++) h |= uint64_t(d[d.size() - 8 + size_t(i)]) << (8 * i);
        d.resize(d.size() - 16);
        if (h != state_hash(d.data(), d.size())) {
            if (err) *err = tr::SAY_STATE_DAMAGED;
            return false;
        }
    }
    static const bool mode_old = getenv("AK_STATE_MODE_OLD") != nullptr;
    const size_t need = 8 + sizeof m.z + sizeof m.vdp + sizeof m.psg + sizeof m.ram + sizeof m.bank + 3 + sizeof m.line +
                        sizeof m.frame_count;
    static const bool precheck_old = getenv("AK_STATE_PRECHECK_OLD") != nullptr;
    const size_t tail0 = d.size() >= need + sizeof(ModeTag) ? d.size() - need - sizeof(ModeTag) : 1;
    const bool takes = precheck_old || ((tail0 == 0 || tail0 == 3 || tail0 == msgtext::kTail) && cur && prev);
    if (!mode_old && takes && !arena.on() && d.size() >= need + sizeof(ModeTag) && !memcmp(d.data(), kMagic, 8)) {
        ModeTag t, now = mode_tag();
        memcpy(&t, d.data() + need, sizeof t);
        t.pad_[0] = 0;
        const bool good = !t.pad_[1] && t.interludes <= 1 &&
                          (t.run == 1 ? t.length >= 1 && t.length <= 120 : !t.run && !t.seed && !t.length && !t.interludes);
        if (good && memcmp(&t, &now, sizeof t) != 0) {
            if (t.run) {
                RunOptions o;
                o.length = t.length, o.interludes = t.interludes != 0;
                if (run.on) o.lives = run.opt.lives;
                start_run(t.seed, false, o);
            } else {
                end_run();
            }
        }
    }
    if (!restore(d, err)) return false;
    return true;
}

}
