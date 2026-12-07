#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include "host/game.h"
#include "pack/packgen.h"

int main(int argc, char** argv) {
    std::string rom_path, out, keep;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        if (a == "--rom" && i + 1 < argc) rom_path = argv[++i];
        else if (a == "--out" && i + 1 < argc) out = argv[++i];
        else if (a == "--keep" && i + 1 < argc) keep = argv[++i];
        else return fprintf(stderr, "usage: akpack --rom ROM --out PACK [--keep DIR]\n"), 2;
    }
    std::vector<uint8_t> rom;
    if (rom_path.empty() || out.empty() || game::read_rom(rom_path, rom) != game::RomRead::ok) return fprintf(stderr, "akpack: no ROM\n"), 1;
    rom = game::fit_rom(rom);
    packgen::Progress prog;
    packgen::Options opt;
    opt.keep_dir = keep;
    std::string err;
    const auto t0 = std::chrono::steady_clock::now();
    const bool ok = packgen::make(rom, out, prog, opt, &err);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (!ok) return fprintf(stderr, "akpack: %s\n", err.c_str()), 1;
    printf("akpack: %s in %.1f s\n", out.c_str(), s);
    return 0;
}
