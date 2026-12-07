#!/usr/bin/env python3

import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TXT = os.path.join(ROOT, "tools", "pack", "map_edits.txt")
HDR = os.path.join(ROOT, "src", "pack", "map_edits.h")


def made():
    rows = [l.split() for l in open(TXT) if l.strip() and not l.startswith("#")]
    out = ["// Made by tools/pack/map_edits_h.py from tools/pack/map_edits.txt: edit that and run it.",
           "// The world map touched up by hand: the tile KEY's stored pixel X,Y takes FROMKEY's pixel FX,FY, in order.",
           "#pragma once", "#include <cstdint>", "", "namespace packgen {",
           "struct MapEdit { uint64_t key; int x, y; uint64_t from; int fx, fy; };",
           "inline constexpr MapEdit kMapEdits[] = {"]
    for k, x, y, f, fx, fy in rows:
        out.append("    {0x%sull, %s, %s, 0x%sull, %s, %s}," % (k, x, y, f, fx, fy))
    out += ["};", "}  // namespace packgen", ""]
    return "\n".join(out)


def code(text):
    return [l.split("//")[0].rstrip() for l in text.splitlines() if l.split("//")[0].strip()]


if __name__ == "__main__":
    text = made()
    if "--check" in sys.argv:
        if not os.path.exists(HDR) or code(open(HDR).read()) != code(text):
            sys.exit("map_edits.h isn't map_edits.txt's: run tools/pack/map_edits_h.py")
        sys.exit(0)
    open(HDR, "w").write(text)
    print("%s: %d edits" % (HDR, text.count("{0x")))
