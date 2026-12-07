#!/usr/bin/env python3

import argparse
import hashlib
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lz
from PIL import Image

SETS = [("classic", 8), ("classic", 16), ("miracle", 8), ("miracle", 16), ("arena", 8), ("arena", 16), ("options", 8),
        ("options", 16), ("quit", 8), ("quit", 16)]
SIZE = {1: (40, 48), 2: (80, 40), 3: (80, 112), 4: (32, 80), 5: (96, 32)}


def plain(panels):
    raw = bytearray()
    for mode, art in SETS:
        for p in (1, 2, 3, 4, 5):
            im = Image.open(os.path.join(panels, "%s_%d_%d.png" % (mode, art, p))).convert("RGB")
            assert im.size == SIZE[p], (mode, art, p, im.size)
            px = list(im.get_flattened_data())
            pal = []
            for c in px:
                if c not in pal:
                    pal.append(c)
            assert len(pal) < 256
            raw.append(len(pal))
            for c in pal:
                raw += bytes(c)
            index = {c: i for i, c in enumerate(pal)}
            raw += bytes(index[c] for c in px)
    return bytes(raw)


def stream(key_hex, n):
    out = bytearray()
    i = 0
    while len(out) < n:
        out += hashlib.sha1(f"{key_hex}:{i}".encode()).digest()
        i += 1
    return bytes(out[:n])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rom", required=True)
    ap.add_argument("--panels", default="build/title/panels")
    ap.add_argument("--out", default="src/host/title_sealed.h")
    a = ap.parse_args()
    rom = open(a.rom, "rb").read()
    if len(rom) % 0x4000 == 512:
        rom = rom[512:]
    if hashlib.sha1(rom).hexdigest() != "6d052e0cca3f2712434efd856f733c03011be41c":
        sys.exit("seal: not the USA/Europe Rev 1 ROM the game plays")
    raw = plain(a.panels)
    block = lz.compress(raw)
    assert lz.decompress(block) == raw
    key = hashlib.sha1(b"key:" + rom).hexdigest()
    sealed = bytes(x ^ y for x, y in zip(block, stream(key, len(block))))
    with open(a.out, "w") as f:
        f.write("// Made by tools/title/seal.py: the title's mode pictures (Classic, Miracle Run, Arena, Options, Quit\n")
        f.write("// in both arts), sealed with the player's own ROM as the key (host/title_art.cpp unseal). Nothing here in\n")
        f.write("// plain: without the game's ROM there's nothing to read.\n")
        f.write("#pragma once\n#include <cstddef>\n#include <cstdint>\n\nnamespace title_sealed {\n\n")
        f.write("inline constexpr bool kHave = true;\n")
        f.write(f'inline constexpr const char* kCheck = "{hashlib.sha1(b"check:" + block).hexdigest()}";\n')
        f.write(f"inline constexpr size_t kRawSize = {len(raw)};\n")
        f.write(f"inline constexpr uint8_t kData[{len(sealed)}] = {{\n")
        for i in range(0, len(sealed), 24):
            f.write("    " + ", ".join("0x%02x" % b for b in sealed[i:i + 24]) + ",\n")
        f.write("};\n\n}  // namespace title_sealed\n")
    print("seal: %d sets, %d bytes (%d before lz) -> %s" % (len(SETS), len(sealed), len(raw), a.out))


if __name__ == "__main__":
    main()
