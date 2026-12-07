import os
import sys

ORDER = ["sharp", "crt-scanlines", "crt-curved", "lcd", "composite"]


def main():
    src_dir, out = sys.argv[1], sys.argv[2]
    names = [n[:-5] for n in os.listdir(src_dir) if n.endswith(".glsl")]
    names.sort(key=lambda n: (ORDER.index(n) if n in ORDER else len(ORDER), n))
    lines = ['#include "render/renderer.h"', "namespace render {", "const BuiltinShader kBuiltinShaders[] = {"]
    for n in names:
        with open(os.path.join(src_dir, n + ".glsl"), encoding="utf-8") as f:
            text = f.read()
        lines.append('    {"%s", R"AKSHADER(%s)AKSHADER"},' % (n, text))
    lines += ["};", "const int kBuiltinShaderCount = %d;" % len(names), "}  // namespace render", ""]
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))


main()
