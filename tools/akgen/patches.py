import os
import re


def load(folder, label_rom, insns):
    sites, names = {}, []
    if not folder or not os.path.isdir(folder):
        return sites, names
    for fn in sorted(os.listdir(folder)):
        if not fn.endswith(".patch"):
            continue
        path = os.path.join(folder, fn)
        pid = None
        for n, line in enumerate(open(path), 1):
            w = line.split("#")[0].split()
            if not w:
                continue

            def bad(why):
                raise SystemExit("%s:%d: %s" % (path, n, why))

            if w[0] == "patch" and len(w) == 2:
                pid = len(names)
                names.append(w[1])
                continue
            if pid is None:
                bad("a `patch NAME` line first")
            if w[0] not in ("hook", "replace") or len(w) != (3 if w[0] == "hook" else 4):
                bad("hook PLACE FN, or replace PLACE COUNT FN")
            m = re.match(r"^([\w.@]+)(?:\+(0x[0-9a-fA-F]+|\d+))?$", w[1])
            if not m or m.group(1) not in label_rom:
                bad("no such place: %s" % w[1])
            off = label_rom[m.group(1)] + (int(m.group(2), 0) if m.group(2) else 0)
            if off not in insns:
                bad("%s isn't the start of an instruction" % w[1])
            if off in sites:
                bad("%s is patched already" % w[1])
            site = dict(patch=pid, kind=w[0], off=off, place=w[1], fn=w[-1], count=0, end=off)
            if w[0] == "replace":
                count = int(w[2], 0)
                end = off
                for _ in range(count):
                    if end not in insns:
                        bad("the range runs out of code")
                    end += insns[end].length
                site.update(count=count, end=end)
            if not re.match(r"^[A-Za-z_]\w*$", site["fn"]):
                bad("FN: a C++ name")
            sites[off] = site
    return sites, names


def site_init(site, cpu_addr):
    return "{%d, 0x%04x, 0x%04x, %d}" % (site["patch"], cpu_addr(site["off"]), cpu_addr(site["end"]), site["count"])


def block_code(site, cpu_addr):
    init = site_init(site, cpu_addr)
    if site["kind"] == "hook":
        return ["// patch: hook %s %s" % (site["place"], site["fn"]),
                "if (engine::patch_on[%d]) { static const engine::PatchSite s%s; engine::Ctx e{*sms::g_machine, c}; "
                "engine::hooks::%s(e, s); }" % (site["patch"], init, site["fn"])]
    return ["// patch: replace %s %d %s" % (site["place"], site["count"], site["fn"]),
            "if (engine::patch_on[%d]) { static const engine::PatchSite s%s; engine::Ctx e{*sms::g_machine, c}; "
            "c.pc = s.addr; engine::hooks::%s(e, s); return; }" % (site["patch"], init, site["fn"])]


def routine_code(site, cpu_addr):
    return ["    // patch: hook %s %s" % (site["place"], site["fn"]),
            "    if (patch_on[%d]) { static const PatchSite s%s; hooks::%s(e, s); }" % (
                site["patch"], site_init(site, cpu_addr), site["fn"])]


def table(names):
    out = ["// the patches (tools/akgen/patches): on and off at run time (engine::configure_patches)",
           "namespace engine {",
           "const char* const kPatchNames[] = {%s};" % ", ".join(['"%s"' % n for n in names] + ["nullptr"]),
           "const int kPatchCount = %d;" % len(names),
           "bool patch_on[%d];" % max(1, len(names)),
           "}  // namespace engine",
           ""]
    return out
