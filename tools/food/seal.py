#!/usr/bin/env python3

import argparse
import hashlib
import sys


def decompress(rom, o, size):
    out = bytearray(size)
    for plane in range(4):
        de = plane
        while True:
            if o >= len(rom):
                return None
            a = rom[o]
            o += 1
            if a == 0:
                break
            n = a & 0x7F
            for _ in range(n):
                if de < size:
                    out[de] = rom[o]
                if a & 0x80:
                    o += 1
                de += 4
            if not (a & 0x80):
                o += 1
    return bytes(out)


def read_set(rom):
    if len(rom) % 0x4000 == 512:
        rom = rom[512:]
    item = None
    for i in range(len(rom) - 10):
        if rom[i] == 0x21 and rom[i + 3:i + 10] == bytes([0x11, 0xA0, 0x61, 0x01, 0x60, 0x00, 0xCD]):
            at = rom[i + 1] | rom[i + 2] << 8
            if not 0x8000 <= at < 0xC000:
                continue
            for bank in (7, 6, 5, 4, 3, 2, 1, 8, 9, 10, 11, 12, 13, 14, 15):
                o = bank * 0x4000 + (at & 0x3FFF)
                if o + 96 > len(rom):
                    continue
                if all(any(rom[o + t * 32:o + t * 32 + 32]) for t in range(3)):
                    item = rom[o:o + 96]
                    break
            if item:
                break
    if not item:
        sys.exit("no food found in a ROM")
    eating = bytes(2048)
    for i in range(len(rom) - 12):
        if (rom[i] == 0x3E and rom[i + 2:i + 5] == b"\x32\xff\xff" and rom[i + 5] == 0x21 and
                rom[i + 8:i + 12] == b"\x11\x00\x6c\xcd"):
            at = rom[i + 6] | rom[i + 7] << 8
            if 0x8000 <= at < 0xC000:
                d = decompress(rom, (rom[i + 1] & 0x0F) * 0x4000 + (at & 0x3FFF), 2048)
                if d:
                    eating = d
                    break
    top = 4
    for i in range(len(rom) - 11):
        if rom[i:i + 5] == bytes([3, 0x64, 0, 8, 8]) and rom[i + 6:i + 11] == bytes([0x0D, 2, 0x0E, 0x0A, 0x0F]):
            top = rom[i + 5]
            break
    return bytes(item) + eating + bytes([top])


def stream(key_hex, n):
    out = bytearray()
    i = 0
    while len(out) < n:
        out += hashlib.sha1(f"{key_hex}:{i}".encode()).digest()
        i += 1
    return bytes(out[:n])


def seal(plain, key_block):
    key = hashlib.sha1(b"key:" + key_block).hexdigest()
    return bytes(a ^ b for a, b in zip(plain, stream(key, len(plain))))


def arr(name, data):
    lines = [f"inline constexpr uint8_t {name}[{len(data)}] = {{"]
    for k in range(0, len(data), 24):
        lines.append("    " + ", ".join(f"0x{b:02x}" for b in data[k:k + 24]) + ",")
    lines.append("};")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rice", required=True)
    ap.add_argument("--burger", required=True)
    ap.add_argument("--out", default="src/host/food_sealed.h")
    a = ap.parse_args()
    rice = read_set(open(a.rice, "rb").read())
    burger = read_set(open(a.burger, "rb").read())
    if rice == burger:
        sys.exit("the two ROMs have the same food")
    with open(a.out, "w") as f:
        f.write("// Made by tools/food/seal.py: the two foods, each sealed with the other as its key (food.cpp unseal).\n")
        f.write("// Nothing here in plain: a ROM with one of them is the key to the other.\n")
        f.write("#pragma once\n#include <cstdint>\n\nnamespace game::food::sealed {\n\n")
        f.write("inline constexpr bool kHave = true;\n")
        f.write(f'inline constexpr const char* kRiceCheck = "{hashlib.sha1(b"check:" + rice).hexdigest()}";\n')
        f.write(f'inline constexpr const char* kBurgerCheck = "{hashlib.sha1(b"check:" + burger).hexdigest()}";\n')
        f.write("// (the hamburger, sealed with the rice ball as its key; the rice ball, sealed with the hamburger)\n")
        f.write(arr("kBurger", seal(burger, rice)) + "\n")
        f.write(arr("kRice", seal(rice, burger)) + "\n")
        f.write("\n}  // namespace game::food::sealed\n")
    print(f"wrote {a.out}")


if __name__ == "__main__":
    main()
