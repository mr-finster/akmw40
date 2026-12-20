import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, "src/render/shaders")
POST = os.path.join(ROOT, "shaders")
OUT = os.path.join(ROOT, "src/render/gpu_shaders.h")
GLSLANG = os.environ.get("GLSLANG", "glslangValidator")
SPIRV_CROSS = os.environ.get("SPIRV_CROSS", "spirv-cross")
SPIRV_VAL = os.environ.get("SPIRV_VAL", "spirv-val")
DXC = os.environ.get("DXC") or shutil.which("dxc")

PROGRAMS = {
    "composite": ("quad.vert", "composite.frag"),
    "composite_old": ("quad.vert", "composite_old.frag"),
    "copy": ("quad.vert", "copy.frag"),
    "figs": ("figs.vert", "figs.frag"),
    "skydist": ("quad.vert", "skydist.frag"),
    "sprite": ("sprite.vert", "sprite.frag"),
    "text": ("text.vert", "text.frag"),
}
POST_ORDER = ["sharp", "crt-scanlines", "crt-curved", "lcd", "composite"]

SIZES = {"float": 4, "int": 4, "uint": 4, "bool": 4, "vec2": 8, "vec3": 12, "vec4": 16, "ivec2": 8, "ivec3": 12,
         "ivec4": 16, "mat4": 64, "mat3": 48, "mat2": 32}
COMPONENTS = {"float": 1, "vec2": 2, "vec3": 3, "vec4": 4}


def run(args, **kw):
    r = subprocess.run(args, capture_output=True, text=True, **kw)
    if r.returncode != 0:
        sys.exit("failed: %s\n%s%s" % (" ".join(args), r.stdout, r.stderr))
    return r.stdout


def post_source(name, stage):
    with open(os.path.join(POST, name + ".glsl"), encoding="utf-8") as f:
        lines = f.read().split("\n")
    body = [l for l in lines if not l.lstrip().startswith("#version") and not l.lstrip().startswith("#pragma parameter")]
    return "#version 450\n#define %s\n#define PARAMETER_UNIFORM\n" % stage + "\n".join(body)


def compile_stage(key, source, kind, tmp):
    path = os.path.join(tmp, key.replace("/", "_") + "." + kind)
    with open(path, "w", encoding="utf-8") as f:
        f.write(source)
    spv = path + ".spv"
    tex_set, ubo_set, block = ("0", "1", "VertUniforms") if kind == "vert" else ("2", "3", "FragUniforms")
    run([GLSLANG, "-V", "-R", "--aml", "--amb", "--rsb", kind, tex_set, "--sdub", block, ubo_set, "0", "-S", kind,
         path, "-o", spv])
    if shutil.which(SPIRV_VAL):
        run([SPIRV_VAL, "--target-env", "vulkan1.0", spv])
    refl = json.loads(run([SPIRV_CROSS, spv, "--reflect"]))
    msl = run([SPIRV_CROSS, spv, "--msl", "--msl-version", "20100", "--msl-decoration-binding",
               "--rename-entry-point", "main", "main0", kind])
    gl_args = [SPIRV_CROSS, spv, "--version", "330", "--no-es", "--no-420pack-extension"]
    if kind == "vert":
        gl_args += ["--fixup-clipspace", "--flip-vert-y"]
    glsl = run(gl_args)
    gl_path = path + ".gl." + kind
    with open(gl_path, "w", encoding="utf-8") as f:
        f.write(glsl)
    run([GLSLANG, "-S", kind, gl_path])
    dxil = b""
    if DXC:
        hlsl = run([SPIRV_CROSS, spv, "--hlsl", "--shader-model", "60", "--rename-entry-point", "main", "main", kind])
        hpath = path + ".hlsl"
        with open(hpath, "w", encoding="utf-8") as f:
            f.write(hlsl)
        run([DXC, "-T", ("vs_6_0" if kind == "vert" else "ps_6_0"), "-E", "main", "-Fo", path + ".dxil", hpath])
        dxil = open(path + ".dxil", "rb").read()

    uniforms, ubo_size, ubo_name = [], 0, ""
    for u in refl.get("ubos", []):
        ubo_size, ubo_name = u["block_size"], u["name"]
        for m in refl["types"][u["type"]]["members"]:
            if m["type"] not in SIZES:
                sys.exit("%s: uniform %s of type %s" % (key, m["name"], m["type"]))
            count = m.get("array", [1])[0]
            uniforms.append((m["name"], m["offset"], SIZES[m["type"]], count, m.get("array_stride", 0)))
    samplers = sorted((t["name"], t["binding"], 1 if "Shadow" in t["type"] else 0) for t in refl.get("textures", []))
    if sorted(s[1] for s in samplers) != list(range(len(samplers))):
        sys.exit("%s: texture bindings not 0..n-1: %s" % (key, samplers))
    inputs = sorted((i["name"], i["location"], COMPONENTS.get(i["type"], 4)) for i in refl.get("inputs", []))
    outputs = sorted((o["name"], o["location"]) for o in refl.get("outputs", []))
    return {"spv": open(spv, "rb").read(), "msl": msl, "glsl": glsl, "dxil": dxil, "ubo_size": ubo_size,
            "ubo_name": ubo_name, "uniforms": uniforms, "samplers": samplers, "inputs": inputs, "outputs": outputs}


def cbytes(name, data):
    out = ["alignas(4) static const uint8_t %s[%d] = {" % (name, max(1, len(data)))]
    for i in range(0, len(data), 32):
        out.append("    " + ",".join(str(b) for b in data[i:i + 32]) + ",")
    if not data:
        out.append("    0,")
    out.append("};")
    return out


def cstring(name, text):
    out = ["static const char %s[] =" % name]
    for i in range(0, len(text), 8000):
        out.append('    R"GPUSHADER(%s)GPUSHADER"' % text[i:i + 8000])
    out[-1] += ";"
    return out


def main():
    for tool in (GLSLANG, SPIRV_CROSS):
        if not shutil.which(tool):
            sys.exit("needs %s (Ubuntu: apt install glslang-tools spirv-cross; Mac: brew install glslang spirv-cross)" % tool)
    posts = sorted((n[:-5] for n in os.listdir(POST) if n.endswith(".glsl")),
                   key=lambda n: (POST_ORDER.index(n) if n in POST_ORDER else len(POST_ORDER), n))
    programs = dict(PROGRAMS)
    for n in posts:
        programs["post:" + n] = (("post", n, "VERTEX"), ("post", n, "FRAGMENT"))

    stages = {}
    with tempfile.TemporaryDirectory() as tmp:
        for prog, (vs, fs) in programs.items():
            for st, kind in ((vs, "vert"), (fs, "frag")):
                key = st if isinstance(st, str) else "post/%s/%s" % (st[1], kind)
                if key in stages:
                    continue
                if isinstance(st, str):
                    with open(os.path.join(SRC, st), encoding="utf-8") as f:
                        src = f.read()
                else:
                    src = post_source(st[1], st[2])
                stages[key] = compile_stage(key, src, kind, tmp)
            vk = vs if isinstance(vs, str) else "post/%s/vert" % vs[1]
            fk = fs if isinstance(fs, str) else "post/%s/frag" % fs[1]
            outs = dict(stages[vk]["outputs"])
            for name, loc, _ in stages[fk]["inputs"]:
                if outs.get(name) != loc:
                    sys.exit("%s: %s is at %s in the vertex stage, %s in the fragment stage" % (prog, name, outs.get(name), loc))
            programs[prog] = (vk, fk)

    ident = {k: "s%d" % i for i, k in enumerate(stages)}
    lines = ["// Made by tools/gpu/shaders.py from src/render/shaders and shaders/*.glsl: don't edit.",
             "// SPIR-V (Vulkan), MSL (Metal), GLSL 3.30 (OpenGL)%s; and what each stage takes." % (", DXIL (Direct3D 12)" if DXC else ""),
             "#pragma once", "#include <cstddef>", "#include <cstdint>", "", "namespace render::gen {", "",
             "struct Uniform { const char* name; uint16_t offset, size, count, stride; };   // size: one element's bytes",
             "struct Sampler { const char* name; uint8_t binding, shadow; };",
             "struct Input { const char* name; uint8_t location, components; };",
             "struct Stage {",
             "    const uint8_t* spv; uint32_t spv_size;",
             "    const uint8_t* dxil; uint32_t dxil_size;   // (none: no DXC when made)",
             "    const char* msl;   // entry point main0",
             "    const char* glsl;",
             "    uint32_t ubo_size; const char* ubo_name;",
             "    const Uniform* uniforms; uint16_t n_uniforms;",
             "    const Sampler* samplers; uint8_t n_samplers;",
             "    const Input* inputs; uint8_t n_inputs;",
             "};",
             "struct Program { const char* name; const Stage* vs; const Stage* fs; };", ""]
    for k, s in stages.items():
        i = ident[k]
        lines += ["// " + k]
        lines += cbytes(i + "_spv", s["spv"])
        lines += cbytes(i + "_dxil", s["dxil"])
        lines += cstring(i + "_msl", s["msl"])
        lines += cstring(i + "_glsl", s["glsl"])
        lines.append("static const Uniform %s_u[] = {%s};" % (i, ", ".join(
            '{"%s", %d, %d, %d, %d}' % u for u in s["uniforms"]) or '{"", 0, 0, 0, 0}'))
        lines.append("static const Sampler %s_t[] = {%s};" % (i, ", ".join(
            '{"%s", %d, %d}' % t for t in s["samplers"]) or '{"", 0, 0}'))
        lines.append("static const Input %s_i[] = {%s};" % (i, ", ".join(
            '{"%s", %d, %d}' % t for t in s["inputs"]) or '{"", 0, 0}'))
        lines.append("static const Stage %s = {%s_spv, %d, %s_dxil, %d, %s_msl, %s_glsl, %d, \"%s\", %s_u, %d, %s_t, %d, %s_i, %d};" % (
            i, i, len(s["spv"]), i, len(s["dxil"]), i, i, s["ubo_size"], s["ubo_name"], i, len(s["uniforms"]), i,
            len(s["samplers"]), i, len(s["inputs"])))
        lines.append("")
    lines.append("static const Program kPrograms[] = {")
    for prog, (vk, fk) in programs.items():
        lines.append('    {"%s", &%s, &%s},' % (prog, ident[vk], ident[fk]))
    lines += ["};", "static const int kProgramCount = %d;" % len(programs), "", "}  // namespace render::gen", ""]
    with open(OUT, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    print("%s: %d programs, %d stages, %d KB%s" % (os.path.relpath(OUT, ROOT), len(programs), len(stages),
                                                   os.path.getsize(OUT) // 1024, "" if DXC else " (no DXC: no DXIL)"))


main()
