#!/usr/bin/env python3

import argparse
import hashlib
import os
import sys


def rle(rom, o, size=None):
    planes = []
    for _ in range(4):
        out = []
        while True:
            a = rom[o]
            o += 1
            if a == 0:
                break
            n = a & 0x7F
            if a & 0x80:
                out += list(rom[o:o + n])
                o += n
            else:
                out += [rom[o]] * n
                o += 1
        planes.append(out)
    n = min(len(p) for p in planes)
    t = bytearray(n * 4)
    for k, p in enumerate(planes):
        for i in range(n):
            t[i * 4 + k] = p[i]
    return bytes(t)


def masks(t):
    out = bytearray()
    for g in range(len(t) // 32):
        for r in range(8):
            b = t[g * 32 + r * 4:g * 32 + r * 4 + 4]
            row = 0
            for x in range(8):
                c = ((b[0] >> (7 - x)) & 1) | ((b[1] >> (7 - x)) & 1) << 1 | ((b[2] >> (7 - x)) & 1) << 2 | ((b[3] >> (7 - x)) & 1) << 3
                if c == 1:
                    row |= 0x80 >> x
            out.append(row)
    return bytes(out)


def loads(rom, bank):
    found = []
    pat = bytes([0x3E, bank, 0x32, 0xFF, 0xFF])
    i = rom.find(pat)
    while i >= 0:
        j = i + 5
        while rom[j] == 0x21 and rom[j + 3] == 0x11 and rom[j + 6] == 0xCD:
            found.append((rom[j + 1] | rom[j + 2] << 8, rom[j + 4] | rom[j + 5] << 8))
            j += 9
        i = rom.find(pat, i + 1)
    return found


def us_font(rom):
    pat = bytes([0x3E, 0x85, 0x32, 0xFF, 0xFF, 0x11, 0x00, 0x56, 0x21])
    i = rom.find(pat)
    if i < 0:
        sys.exit("no text font in the USA/Europe ROM")
    at = rom[i + 9] | rom[i + 10] << 8
    t = rle(rom, 5 * 0x4000 + (at & 0x3FFF))
    return masks(t[:64 * 32])


def jp_parts(rom):
    tiles = {}
    for hl, de in loads(rom, 0x85):
        if 0x5560 <= de < 0x6000 and (de - 0x5560) % 32 == 0:
            t = masks(rle(rom, 5 * 0x4000 + (hl & 0x3FFF)))
            first = (de - 0x4000) // 32
            for g in range(len(t) // 8):
                if first + g <= 0xFF:
                    tiles.setdefault(first + g, t[g * 8:g * 8 + 8])
    if 0xAB not in tiles or 0xFE not in tiles:
        sys.exit("no Japanese text font found")
    font = b"".join(tiles.get(0xAB + g, bytes(8)) for g in range(85))
    i = rom.find(bytes([0x3A, 0x11, 0xC0, 0x21]))
    if i < 0:
        sys.exit("no message table found")
    tp = (rom[i + 4] | rom[i + 5] << 8) + 2
    msgs = []
    for k in range(1, 23):
        kk = 20 if k in (18, 19) else k
        p = rom[tp + 2 * (kk - 1)] | rom[tp + 2 * (kk - 1) + 1] << 8
        a = 7 * 0x4000 + (p & 0x3FFF)
        o = a
        while True:
            c, w = rom[o], rom[o + 1]
            if not (w & 0xE0):
                o += 2
                break
            o += 3 if c & 0x80 else 2 + c
            if o - a > 1024:
                sys.exit("message %d doesn't end" % k)
        msgs.append(rom[a:o])
    return font, msgs


def sha1(b):
    return hashlib.sha1(b).hexdigest()


def _food_seal():
    import importlib.util
    spec = importlib.util.spec_from_file_location("food_seal", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "food", "seal.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.seal


def seal(plain, key_block):
    return _food_seal()(plain, key_block)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--us", required=True)
    ap.add_argument("--jp", required=True)
    ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "..", "..", "src", "host", "jptext_sealed.h"))
    a = ap.parse_args()
    us = open(a.us, "rb").read()
    jp = open(a.jp, "rb").read()
    if len(us) % 0x4000 == 512:
        us = us[512:]
    if len(jp) % 0x4000 == 512:
        jp = jp[512:]
    key = us_font(us)
    font, msgs = jp_parts(jp)
    plain = b"AKJP1" + font + b"".join(len(m).to_bytes(2, "little") + m for m in msgs)
    sealed = seal(plain, key)
    lines = ["// Made by tools/jptext/seal.py: the Japanese release's own messages and text font (1986), sealed with the",
             "// USA/Europe version's own text font as the key (host/msgtext.cpp unseal). Nothing here in plain: without a",
             "// USA/Europe ROM there's nothing to read.",
             "#pragma once", "#include <cstdint>", "", "namespace msgtext::jp_sealed {", "",
             "inline constexpr bool kHave = true;",
             'inline constexpr const char* kKeyCheck = "%s";' % sha1(b"check:" + key),
             'inline constexpr const char* kCheck = "%s";' % sha1(b"check:" + plain),
             "inline constexpr uint8_t kData[%d] = {" % len(sealed)]
    for i in range(0, len(sealed), 24):
        lines.append("    " + " ".join("0x%02x," % b for b in sealed[i:i + 24]))
    lines += ["};", "", "}  // namespace msgtext::jp_sealed", ""]
    open(a.out, "w").write("\n".join(lines))
    print("%s: %d bytes sealed (%d messages, font %d tiles)" % (a.out, len(sealed), len(msgs), len(font) // 8))


if __name__ == "__main__":
    main()
