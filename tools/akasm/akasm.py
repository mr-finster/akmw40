#!/usr/bin/env python3
"""
    python3 -I tools/akasm/akasm.py --src third_party/akmw/src --rev 0|1 --out OUT.sms --map OUT.json
"""

import argparse
import bisect
import hashlib
import json
import os
import re
import sys
import zlib

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from expr import AsmError, Unresolved, evaluate, parse, parse_list
import z80

KNOWN_SHA1 = {
    0: "8cecf8ed0f765163b2657be1b0a3ce2a9cb767f4",
    1: "6d052e0cca3f2712434efd856f733c03011be41c",
}

LABEL_RE = re.compile(r"^\s*([A-Za-z_@][\w.@]*|[-+]+)\s*:(?!\S)\s*(.*)$")
CONST_RE = re.compile(r"^\s*([A-Za-z_][\w.]*)\s*=\s*(.+)$")


def strip_comment(line):
    instr = False
    for i, ch in enumerate(line):
        if ch == '"':
            instr = not instr
        elif not instr:
            if ch == ";" or (ch == "/" and line[i + 1:i + 2] == "/"):
                return line[:i]
    return line


class Stmt:
    __slots__ = ("kind", "loc", "a", "b", "c", "d")

    def __init__(self, kind, loc, a=None, b=None, c=None, d=None):
        self.kind, self.loc, self.a, self.b, self.c, self.d = kind, loc, a, b, c, d


class Struct:
    def __init__(self, name):
        self.name = name
        self.fields = []
        self.size = 0


class Assembler:
    def __init__(self, src_dir, defines):
        self.src_dir = os.path.abspath(src_dir)
        self.defines = set(defines)
        self.stmts = []
        self.consts = {}
        self.multi = {}
        self.enums = {}
        self.struct_syms = {}
        self.structs = {}
        self.files = []
        self.slots = {}
        self.default_slot = 0
        self.bank_size = 0x4000
        self.banks_total = 0
        self.emptyfill = 0x00
        self.namespace = None
        self.parent = None
        self.anon_back = {}
        self.anon_fwd = {}
        self.anon_count = 0
        self.label_info = {}

    def resolve_path(self, name, cur_dir):
        for base in (self.src_dir, os.path.dirname(self.src_dir), cur_dir, os.getcwd()):
            p = os.path.join(base, name)
            if os.path.isfile(p):
                return p
        raise AsmError("cannot find file %r" % name)

    def file_index(self, path):
        rel = os.path.relpath(path, os.path.dirname(self.src_dir))
        if rel not in self.files:
            self.files.append(rel)
        return self.files.index(rel)

    def read_file(self, path):
        fidx = self.file_index(path)
        with open(path, encoding="latin-1") as f:
            lines = f.read().splitlines()
        cond = []
        for lineno, raw in enumerate(lines, 1):
            loc = (fidx, lineno)
            text = strip_comment(raw).strip()
            if not text:
                continue
            word = text.split(None, 1)[0].upper()
            rest = text[len(word):].strip()
            active = all(c[0] for c in cond)
            if word in (".IFDEF", ".IFNDEF"):
                want = rest.split()[0] in self.defines
                cond.append([want if word == ".IFDEF" else not want, False])
                continue
            if word == ".ELSE":
                cond[-1][0] = not cond[-1][0]
                continue
            if word == ".ENDIF":
                cond.pop()
                continue
            if not active:
                continue
            if word == ".INCLUDE":
                inc = self.resolve_path(rest.strip('"'), os.path.dirname(path))
                yield from self.read_file(inc)
                continue
            yield loc, text
        if cond:
            raise AsmError("%s: unterminated .IFDEF" % path)

    def loc_str(self, loc):
        return "%s:%d" % (self.files[loc[0]], loc[1])

    def pctx(self):
        return {"scope": self.namespace, "child_parent": self.parent, "anon": self._anon_ref}

    def _anon_ref(self, sign, depth):
        key = (sign, depth)
        if sign == "-":
            if key not in self.anon_back:
                raise AsmError("no previous %s label" % ("-" * depth))
            return ("anon", self.anon_back[key])
        if key not in self.anon_fwd:
            self.anon_fwd[key] = self._new_anon()
        return ("anon", self.anon_fwd[key])

    def _new_anon(self):
        self.anon_count += 1
        return "__anon%d" % self.anon_count

    def define_label(self, name, loc):
        if name[0] in "+-":
            key = (name[0], len(name))
            if name[0] == "+":
                full = self.anon_fwd.pop(key, None) or self._new_anon()
            else:
                full = self._new_anon()
                self.anon_back[key] = full
            self.label_info[full] = (name, "anon")
            return full
        if name.startswith("@"):
            if not self.parent:
                raise AsmError("child label %s with no parent" % name)
            full = self.parent + name
            kind = "child"
        else:
            full = self.namespace + "." + name if self.namespace else name
            self.parent = full
            kind = "global"
        if full in self.label_info:
            raise AsmError("label %s defined twice" % full)
        self.label_info[full] = (full, kind)
        return full

    def const_value(self, text):
        return evaluate(parse(text), lambda n, s: self.lookup_static(n))

    def lookup_static(self, name):
        if name in self.struct_syms:
            return self.struct_syms[name]
        if name in self.enums:
            return self.enums[name]
        if name in self.consts:
            return evaluate(self.consts[name], lambda n, s: self.lookup_static(n))
        raise AsmError("unknown constant %s" % name)

    def parse_all(self, top):
        it = self.read_file(top)
        for loc, text in it:
            try:
                self.parse_line(loc, text, it)
            except AsmError as e:
                raise AsmError("%s: %s\n    %s" % (self.loc_str(loc), e, text)) from None

    def parse_line(self, loc, text, it):
        m = LABEL_RE.match(text)
        if m and not text.startswith("."):
            key = self.define_label(m.group(1), loc)
            self.stmts.append(Stmt("label", loc, key))
            text = m.group(2).strip()
            if not text:
                return
        m = CONST_RE.match(text)
        if m:
            self.set_const(m.group(1), m.group(2))
            return
        word, _, rest = text.partition(" ")
        rest = rest.strip()
        if word.startswith("."):
            self.parse_directive(loc, word[1:].upper(), rest, it)
        else:
            mnem = word.lower()
            ops = [z80.parse_operand(o, self.pctx()) for o in z80.split_operands(rest)] if rest else []
            self.stmts.append(Stmt("instr", loc, mnem, ops))

    def set_const(self, name, text):
        items = parse_list(text, **self.pctx())
        if len(items) > 1:
            self.multi[name] = items
        else:
            self.consts[name] = items[0]

    def data_items(self, text):
        out = []
        for item in parse_list(text, **self.pctx()):
            if item[0] == "sym" and item[1] in self.multi:
                out.extend(self.multi[item[1]])
            else:
                out.append(item)
        return out

    def block(self, it, end):
        out = []
        for loc, text in it:
            if text.split(None, 1)[0].upper() == end:
                return out
            out.append((loc, text))
        raise AsmError("missing " + end)

    def parse_directive(self, loc, d, rest, it):
        S = self.stmts
        if d in ("DB", "BYT", "DW", "WORD"):
            width = 1 if d in ("DB", "BYT") else 2
            S.append(Stmt("data", loc, width, self.data_items(rest)))
        elif d == "DSB":
            count, _, fill = rest.partition(",")
            S.append(Stmt("dsb", loc, parse(count, **self.pctx()),
                          parse(fill, **self.pctx()) if fill.strip() else ("num", 0)))
        elif d == "INCBIN":
            path = self.resolve_path(rest.strip().strip('"'), self.src_dir)
            with open(path, "rb") as f:
                S.append(Stmt("incbin", loc, f.read(), os.path.relpath(path, os.path.dirname(self.src_dir))))
        elif d == "ORG":
            S.append(Stmt("org", loc, parse(rest)))
        elif d == "BANK":
            parts = rest.upper().split()
            bank = self.const_value(parts[0])
            slot = self.const_value(parts[2]) if len(parts) >= 3 and parts[1] == "SLOT" else self.default_slot
            S.append(Stmt("bank", loc, bank, slot))
        elif d == "SECTION":
            m = re.match(r'"([^"]*)"(.*)$', rest)
            opts = m.group(2).split()
            ns = None
            if "NAMESPACE" in [o.upper() for o in opts]:
                ns = opts[[o.upper() for o in opts].index("NAMESPACE") + 1].strip('"')
            self.namespace = ns
            S.append(Stmt("section", loc, m.group(1), ns))
        elif d == "ENDS":
            self.namespace = None
            S.append(Stmt("ends", loc))
        elif d == "DEFINE":
            name, _, value = rest.partition(" ")
            self.defines.add(name)
            self.set_const(name, value if value.strip() else "1")
        elif d == "ENUM":
            self.parse_enum(rest, self.block(it, ".ENDE"))
        elif d == "STRUCT":
            self.parse_struct(rest.split()[0], self.block(it, ".ENDST"))
        elif d == "DSTRUCT":
            self.parse_dstruct(loc, rest, self.block(it, ".ENDST"))
        elif d == "MEMORYMAP":
            for _, t in self.block(it, ".ENDME"):
                p = t.upper().split()
                if p[0] == "SLOT":
                    self.slots[self.const_value(p[1])] = self.const_value(p[2])
                elif p[0] == "DEFAULTSLOT":
                    self.default_slot = self.const_value(p[1])
                elif p[0] != "SLOTSIZE":
                    raise AsmError("unknown .MEMORYMAP entry " + t)
        elif d == "ROMBANKMAP":
            for _, t in self.block(it, ".ENDRO"):
                p = t.upper().split()
                if p[0] == "BANKSTOTAL":
                    self.banks_total = self.const_value(p[1])
                elif p[0] == "BANKSIZE":
                    self.bank_size = self.const_value(p[1])
                elif p[0] != "BANKS":
                    raise AsmError("unknown .ROMBANKMAP entry " + t)
        elif d == "EMPTYFILL":
            self.emptyfill = self.const_value(rest) & 0xFF
        elif d == "COMPUTESMSCHECKSUM":
            S.append(Stmt("checksum", loc))
        else:
            raise AsmError("unsupported directive ." + d)

    def field_size(self, words):
        t = words[0].lower()
        if t in (".db", ".dw", ".dsb", ".dsw", ".ds"):
            if len(words) > 1:
                raise AsmError("sized dotted field type not supported: %s" % " ".join(words))
            return 0, None, 0
        if t == "db":
            return 1, None, 0
        if t == "dw":
            return 2, None, 0
        if t in ("ds", "dsb"):
            return self.const_value(words[1]), None, 0
        if t == "dsw":
            return 2 * self.const_value(words[1]), None, 0
        if t == "instanceof":
            st = self.structs[words[1]]
            count = self.const_value(words[2]) if len(words) > 2 else 1
            return st.size * count, st, count
        raise AsmError("unknown field type %s" % words[0])

    def instance_names(self, prefix, st, count, base, put):
        def fields(pfx, b):
            for fname, off, _ in st.fields:
                put(pfx + "." + fname, b + off)
        if count == 1:
            fields(prefix, base)
        else:
            for k in range(count):
                put("%s.%d" % (prefix, k + 1), base + k * st.size)
                fields("%s.%d" % (prefix, k + 1), base + k * st.size)

    def parse_enum(self, rest, lines):
        addr = self.const_value(rest.split()[0])
        for _, t in lines:
            words = t.replace(":", " ").split()
            name = words[0]
            size, st, count = self.field_size(words[1:])
            self.enums[name] = addr
            if st:
                self.instance_names(name, st, count, addr, self.enums.__setitem__)
            self.enums["_sizeof_" + name] = size
            addr += size

    def parse_struct(self, name, lines):
        st = Struct(name)
        for _, t in lines:
            words = t.split()
            size, sub, count = self.field_size(words[1:])
            st.fields.append((words[0], st.size, size))
            if sub:
                fields = []
                self.instance_names(words[0], sub, count, st.size, lambda n, v: fields.append((n, v, 0)))
                st.fields.extend(fields)
            st.size += size
        self.structs[name] = st
        for fname, off, _ in st.fields:
            self.struct_syms[name + "." + fname] = off
        self.struct_syms["_sizeof_" + name] = st.size

    def parse_dstruct(self, loc, rest, lines):
        m = re.match(r"(\S+)\s+INSTANCEOF\s+(\S+)\s+VALUES\s*$", rest, re.I)
        if not m:
            raise AsmError("only `.DSTRUCT name INSTANCEOF S VALUES` is supported")
        name, st = m.group(1), self.structs[m.group(2)]
        key = self.define_label(name, loc)
        values = []
        for floc, t in lines:
            fm = re.match(r"([\w.]+)\s*:?\s+\.(db|dw)\s+(.*)$", t, re.I)
            if not fm:
                raise AsmError("%s: bad .DSTRUCT field %r" % (self.loc_str(floc), t))
            field = [f for f in st.fields if f[0] == fm.group(1)][0]
            values.append((field, 1 if fm.group(2).lower() == "db" else 2,
                           self.data_items(fm.group(3))))
        fields = []
        for fname, off, _ in st.fields:
            fkey = key + "." + fname
            self.label_info[fkey] = (fkey, "child")
            fields.append((fkey, off))
        self.stmts.append(Stmt("dstruct", loc, key, st, values, fields))

    def lookup(self, name, scope):
        if name.startswith(":"):
            lab = self._find_label(name[1:], scope)
            if lab is None:
                raise Unresolved(name)
            return lab[2]
        lab = self._find_label(name, scope)
        if lab is not None:
            return lab[1]
        for n in ((scope + "." + name) if scope else None, name):
            if n is None:
                continue
            if n in self.enums:
                return self.enums[n]
            if n in self.struct_syms:
                return self.struct_syms[n]
            if n in self.consts:
                if n in self._evaluating:
                    raise AsmError("recursive constant " + n)
                self._evaluating.add(n)
                try:
                    return evaluate(self.consts[n], self.lookup)
                finally:
                    self._evaluating.discard(n)
        if name.startswith("_sizeof_"):
            base = name[8:]
            for n in ((scope + "." + base) if scope else None, base):
                if n in self.sizeof:
                    return self.sizeof[n]
        raise Unresolved(name)

    def _find_label(self, name, scope):
        if scope and scope + "." + name in self.labels:
            return self.labels[scope + "." + name]
        return self.labels.get(name)

    def layout(self, emit):
        self.cur_labels = {}
        bank, slot_base, org = 0, 0, 0
        rom = self.rom if emit else None
        written = self.written if emit else None

        def val_strict(node):
            return evaluate(node, self.lookup)

        def val_loose(node):
            try:
                return evaluate(node, self.lookup)
            except Unresolved:
                return 0

        val = val_strict if emit else val_loose

        def put(data, what, st):
            nonlocal org
            if not data:
                return
            if org + len(data) > self.bank_size:
                raise AsmError("bank %d overflow at offset $%X" % (bank, org))
            start = bank * self.bank_size + org
            if emit:
                for i in range(len(data)):
                    if written[start + i]:
                        print("warning: %s overwrites ROM $%X" % (self.loc_str(st.loc), start + i), file=sys.stderr)
                    written[start + i] = 1
                rom[start:start + len(data)] = data
                self.ranges.append((start, start + len(data), what))
                self.stmt_rom[id(st)] = start
                if what == "code":
                    self.lines.append((start, st.loc))
            org += len(data)

        for st in self.stmts:
            try:
                k = st.kind
                pc = slot_base + org
                if k == "label":
                    in_rom = org < self.bank_size
                    self.cur_labels[st.a] = (bank * self.bank_size + org if in_rom else None, pc,
                                             bank if in_rom else None)
                elif k == "instr":
                    try:
                        data = z80.encode(st.a, st.b, val, pc)
                    except AsmError:
                        if emit:
                            raise
                        data = z80.encode(st.a, st.b, lambda n: 0, -2)
                    put(data, "code", st)
                elif k == "data":
                    out = bytearray()
                    for item in st.b:
                        if item[0] == "str":
                            out += item[1].encode("latin-1")
                        elif st.a == 1:
                            out.append(z80._u8(val(item)) if emit else val(item) & 0xFF)
                        else:
                            out += z80._w(val(item)) if emit else bytes(2)
                    put(bytes(out), "data", st)
                elif k == "dsb":
                    put(bytes([val_strict(st.b) & 0xFF]) * val_strict(st.a), "data", st)
                elif k == "incbin":
                    put(st.a, "data", st)
                elif k == "dstruct":
                    key, struct, values, fields = st.a, st.b, st.c, st.d
                    self.cur_labels[key] = (bank * self.bank_size + org, pc, bank)
                    for fkey, off in fields:
                        self.cur_labels[fkey] = (bank * self.bank_size + org + off, pc + off, bank)
                    buf = bytearray([self.emptyfill]) * struct.size
                    for (fname, off, size), width, items in values:
                        raw = bytearray()
                        for item in items:
                            raw += bytes((z80._u8(val(item)),)) if width == 1 else z80._w(val(item))
                        buf[off:off + len(raw)] = raw
                    put(bytes(buf), "data", st)
                elif k == "org":
                    org = val_strict(st.a)
                elif k == "bank":
                    bank, slot_base, org = st.a, self.slots[st.b], 0
                elif k == "checksum":
                    self.want_checksum = True
            except (AsmError, Unresolved) as e:
                msg = "undefined symbol %s" % e.name if isinstance(e, Unresolved) else str(e)
                raise AsmError("%s: %s" % (self.loc_str(st.loc), msg)) from None

    def compute_sizeof(self):
        rom_labels = sorted({v[0] for v in self.labels.values() if v[0] is not None})
        self.sizeof = {}
        for key, (r, _, _) in self.labels.items():
            if r is None:
                continue
            i = bisect.bisect_right(rom_labels, r)
            if i < len(rom_labels):
                self.sizeof[key] = rom_labels[i] - r

    def assemble(self, top):
        self.parse_all(top)
        self.labels, self.sizeof, self._evaluating = {}, {}, set()
        self.want_checksum = False
        for _ in range(10):
            self.layout(emit=False)
            stable = self.cur_labels == self.labels
            self.labels = self.cur_labels
            self.compute_sizeof()
            if stable:
                break
        else:
            raise AsmError("label addresses did not converge")
        size = self.banks_total * self.bank_size
        self.rom = bytearray([self.emptyfill]) * size
        self.written = bytearray(size)
        self.ranges, self.lines, self.stmt_rom = [], [], {}
        self.layout(emit=True)
        if self.want_checksum:
            self.sms_checksum()
        return bytes(self.rom)

    def sms_checksum(self):
        rom = self.rom
        total = sum(rom[0:0x7FF0]) + sum(rom[0x8000:])
        rom[0x7FFA] = total & 0xFF
        rom[0x7FFB] = (total >> 8) & 0xFF

    def build_map(self, rev):
        labels = []
        for key, (r, addr, bank) in self.labels.items():
            name, kind = self.label_info.get(key, (key, "global"))
            labels.append({"name": name, "rom": r, "addr": addr, "bank": bank, "kind": kind})
        labels.sort(key=lambda e: (e["rom"] if e["rom"] is not None else -1, e["addr"]))
        for name, addr in sorted(self.enums.items(), key=lambda kv: (kv[1], kv[0])):
            if not name.startswith("_sizeof_"):
                labels.append({"name": name, "rom": None, "addr": addr, "bank": None, "kind": "enum"})
        consts = {}
        for name in self.consts:
            try:
                consts[name] = evaluate(self.consts[name], self.lookup)
            except (AsmError, Unresolved):
                pass
        consts.update(self.struct_syms)
        for name, items in self.multi.items():
            consts[name] = [evaluate(i, self.lookup) for i in items]
        for name, v in sorted(consts.items()):
            labels.append({"name": name, "rom": None, "addr": None, "bank": None, "kind": "const", "value": v})

        def merged(kind):
            out = []
            for s, e, k in sorted(r for r in self.ranges if r[2] == kind):
                if out and out[-1][1] == s:
                    out[-1][1] = e
                else:
                    out.append([s, e])
            return out

        code = merged("code")
        return {
            "rev": rev,
            "rom_size": len(self.rom),
            "bank_size": self.bank_size,
            "labels": labels,
            "code": code,
            "data": merged("data"),
            "lines": {"files": self.files, "entries": [[r, f, ln] for r, (f, ln) in self.lines]},
            "jumptables": self.find_jumptables(code),
        }

    def find_jumptables(self, code):
        starts = [c[0] for c in code]

        def in_code(r):
            i = bisect.bisect_right(starts, r) - 1
            return i >= 0 and code[i][0] <= r < code[i][1]

        def code_targets(st):
            names = []
            for item in st.b:
                if item[0] != "sym":
                    return None
                key = self._label_key(item[1], item[2])
                lab = self.labels.get(key)
                if not lab or lab[0] is None or not in_code(lab[0]):
                    return None
                names.append(self.label_info[key][0])
            return names

        tables, cur = [], None
        for st in self.stmts:
            if st.kind == "label" and self.label_info[st.a][1] != "global":
                continue
            start = self.stmt_rom.get(id(st))
            targets = code_targets(st) if st.kind == "data" and st.a == 2 and start is not None else None
            if not targets:
                cur = None
                continue
            if cur and cur["end"] == start:
                cur["targets"] += targets
            else:
                cur = {"rom": start, "targets": targets}
                tables.append(cur)
            cur["end"] = start + 2 * len(targets)
        return [{"rom": t["rom"], "count": len(t["targets"]), "targets": t["targets"]} for t in tables]

    def _label_key(self, name, scope):
        if scope and scope + "." + name in self.labels:
            return scope + "." + name
        return name


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--src", required=True, help="akmw src directory")
    ap.add_argument("--rev", type=int, choices=(0, 1), required=True)
    ap.add_argument("--out", required=True, help="output ROM")
    ap.add_argument("--map", help="output JSON map")
    ap.add_argument("--top", default="baserom.asm")
    ap.add_argument("-D", action="append", default=[], help="extra define")
    args = ap.parse_args()

    asm = Assembler(args.src, ["_REV%d" % args.rev] + args.D)
    try:
        rom = asm.assemble(os.path.join(args.src, args.top))
    except AsmError as e:
        print("error: %s" % e, file=sys.stderr)
        return 1
    with open(args.out, "wb") as f:
        f.write(rom)
    if args.map:
        with open(args.map, "w") as f:
            json.dump(asm.build_map(args.rev), f, separators=(",", ":"))
    sha = hashlib.sha1(rom).hexdigest()
    ok = sha == KNOWN_SHA1[args.rev]
    print("rev %d: %d bytes sha1 %s crc32 %08x: %s" % (
        args.rev, len(rom), sha, zlib.crc32(rom), "OK" if ok else "mismatch (want %s)" % KNOWN_SHA1[args.rev]))
    return 0 if ok else 2


if __name__ == "__main__":
    sys.exit(main())
