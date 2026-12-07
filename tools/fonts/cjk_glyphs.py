#!/usr/bin/env python3

import io
import json
import os
import re
import sys
import tarfile
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CACHE = os.path.join(ROOT, "build", "fonts")
OUT = os.path.join(ROOT, "src", "render", "glyphs_cjk.h")
VARIANTS = [("ja", "jp", "ja.inc", "日本語"), ("ko", "kr", "ko.inc", "한국어"),
            ("zh_hans", "sc", "zh-Hans.inc", "简体中文"), ("zh_hant", "tc", "zh-Hant.inc", "繁體中文")]


def font_path(region):
    ttf = os.path.join(CACHE, "fusion-pixel-12px-monospaced-%s.ttf" % region)
    if os.path.exists(ttf):
        return ttf
    os.makedirs(CACHE, exist_ok=True)
    name = "@fontsource/fusion-pixel-12px-monospaced-" + region
    meta = json.load(urllib.request.urlopen("https://registry.npmjs.org/" + name))
    tgz = urllib.request.urlopen(meta["versions"][meta["dist-tags"]["latest"]]["dist"]["tarball"]).read()
    with tarfile.open(fileobj=io.BytesIO(tgz)) as t:
        member = next(m for m in t.getmembers() if m.name.endswith("-400-normal.woff2"))
        data = t.extractfile(member).read()
    from fontTools.ttLib import TTFont
    f = TTFont(io.BytesIO(data))
    f.flavor = None
    f.save(ttf)
    return ttf


def wanted(path):
    s = open(path, encoding="utf-8").read()
    s = "".join(re.findall(r'^T\(\w+,\s*"(.*)"\)', s, re.M))
    out = set()
    for ch in s:
        cp = ord(ch)
        if cp < 0x2E80:
            continue
        out.add(ch)
    return out


def main():
    from PIL import Image, ImageDraw, ImageFont
    lines = ["// Made by tools/fonts/cjk_glyphs.py from Fusion Pixel 12px Monospaced (TakWolf, SIL Open Font License 1.1:",
             "// third_party/fonts/OFL-FusionPixel.txt): the letters src/host/lang's Japanese, Korean and Chinese tables use, each",
             "// language's in its own region's version. 12 rows of 12 bits (bit 11 the left), the baseline under row 9. Don't",
             "// edit: change a table and run the script again.",
             "#pragma once",
             "#include <cstdint>",
             "",
             "namespace render::cjk {",
             "",
             "struct Glyph {",
             "    uint32_t cp;",
             "    uint16_t rows[12];",
             "};",
             ""]
    total = 0
    for var, region, table, name in VARIANTS:
        chars = wanted(os.path.join(ROOT, "src", "host", "lang", table)) | set(name)
        font = ImageFont.truetype(font_path(region), 1200)
        glyphs = []
        for ch in sorted(chars):
            im = Image.new("L", (1300, 1300), 0)
            ImageDraw.Draw(im).text((0, 1000), ch, font=font, fill=255, anchor="ls")
            rows = []
            for r in range(12):
                b = 0
                for c in range(12):
                    if im.getpixel((50 + 100 * c, 50 + 100 * r)) > 127:
                        b |= 1 << (11 - c)
                rows.append(b)
            glyphs.append((ord(ch), rows))
        lines.append("// (%s: %d)" % (var, len(glyphs)))
        lines.append("inline constexpr Glyph k_%s[] = {" % var)
        for cp, rows in glyphs:
            lines.append("    {0x%04X, {%s}}," % (cp, ", ".join("0x%03X" % r for r in rows)))
        lines.append("};")
        lines.append("")
        total += len(glyphs)
    lines.append("}  // namespace render::cjk")
    open(OUT, "w", encoding="utf-8").write("\n".join(lines) + "\n")
    print("%s: %d letters" % (os.path.relpath(OUT, ROOT), total))


if __name__ == "__main__":
    sys.exit(main())
