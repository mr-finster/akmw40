from expr import AsmError, parse

R8 = {"b": 0, "c": 1, "d": 2, "e": 3, "h": 4, "l": 5, "a": 7}
IDX8 = {"ixh": ("ix", 4), "ixl": ("ix", 5), "iyh": ("iy", 4), "iyl": ("iy", 5)}
RP = {"bc": 0, "de": 1, "hl": 2, "sp": 3}
RP2 = {"bc": 0, "de": 1, "hl": 2, "af": 3}
CC = {"nz": 0, "z": 1, "nc": 2, "c": 3, "po": 4, "pe": 5, "p": 6, "m": 7}
PREFIX = {"ix": 0xDD, "iy": 0xFD}
ALU = {"add": 0, "adc": 1, "sub": 2, "sbc": 3, "and": 4, "xor": 5, "or": 6, "cp": 7}
ROT = {"rlc": 0, "rrc": 1, "rl": 2, "rr": 3, "sla": 4, "sra": 5, "sll": 6, "sl1": 6, "srl": 7}
REGS = set(R8) | set(IDX8) | set(RP) | {"i", "r", "af", "af'", "ix", "iy"}

NOARG = {
    "nop": b"\x00", "rlca": b"\x07", "rrca": b"\x0f", "rla": b"\x17", "rra": b"\x1f",
    "daa": b"\x27", "cpl": b"\x2f", "scf": b"\x37", "ccf": b"\x3f", "halt": b"\x76",
    "exx": b"\xd9", "di": b"\xf3", "ei": b"\xfb",
    "neg": b"\xed\x44", "retn": b"\xed\x45", "reti": b"\xed\x4d", "rrd": b"\xed\x67", "rld": b"\xed\x6f",
    "ldi": b"\xed\xa0", "cpi": b"\xed\xa1", "ini": b"\xed\xa2", "outi": b"\xed\xa3",
    "ldd": b"\xed\xa8", "cpd": b"\xed\xa9", "ind": b"\xed\xaa", "outd": b"\xed\xab",
    "ldir": b"\xed\xb0", "cpir": b"\xed\xb1", "inir": b"\xed\xb2", "otir": b"\xed\xb3",
    "lddr": b"\xed\xb8", "cpdr": b"\xed\xb9", "indr": b"\xed\xba", "otdr": b"\xed\xbb",
}


def _matching_paren_is_last(s):
    depth = 0
    for i, ch in enumerate(s):
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
            if depth == 0:
                return i == len(s) - 1
    return False


def parse_operand(text, pctx):
    s = text.strip()
    low = s.lower()
    if low in REGS:
        return ("r", low)
    if s.startswith("(") and _matching_paren_is_last(s):
        inner = s[1:-1].strip()
        il = inner.lower()
        if il in ("bc", "de", "hl", "sp", "ix", "iy", "c"):
            return ("ind", il)
        if il[:2] in ("ix", "iy") and len(il) > 2 and il[2:].lstrip()[:1] in "+-":
            rest = inner[2:].strip()
            return ("idx", il[:2], parse("0" + rest, **pctx))
        return ("mem", parse(inner, **pctx))
    return ("imm", parse(s, **pctx))


def split_operands(text):
    out, depth, cur, instr = [], 0, [], False
    for ch in text:
        if ch == '"':
            instr = not instr
        if not instr:
            if ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
            elif ch == "," and depth == 0:
                out.append("".join(cur))
                cur = []
                continue
        cur.append(ch)
    if cur or out:
        out.append("".join(cur))
    return [o.strip() for o in out]


def _u8(v, what="byte"):
    if not -128 <= v <= 255:
        raise AsmError("%s value out of range: %d" % (what, v))
    return v & 0xFF


def _u16(v):
    if not -32768 <= v <= 0xFFFF:
        raise AsmError("word value out of range: %d" % v)
    return v & 0xFFFF


def _d8(v):
    if not -128 <= v <= 127:
        raise AsmError("index displacement out of range: %d" % v)
    return v & 0xFF


def _w(v):
    v = _u16(v)
    return bytes((v & 0xFF, v >> 8))


def _cond(op):
    if op[0] == "r" and op[1] == "c":
        return 3
    if op[0] == "imm" and op[1][0] == "sym" and op[1][1].lower() in CC:
        return CC[op[1][1].lower()]
    return None


def _imm(op):
    return op[1] if op[0] in ("imm", "mem") else None


def _r8(op):
    if op[0] == "r":
        if op[1] in R8:
            return (None, R8[op[1]], None)
        if op[1] in IDX8:
            reg, code = IDX8[op[1]]
            return (PREFIX[reg], code, None)
    if op[0] == "ind" and op[1] == "hl":
        return (None, 6, None)
    if op[0] == "idx":
        return (PREFIX[op[1]], 6, op[2])
    return None


def _emit_r8(prefix, opcode, disp, val, tail=b""):
    out = bytearray()
    if prefix:
        out.append(prefix)
    out.append(opcode)
    if disp is not None:
        out.append(_d8(val(disp)))
    return bytes(out) + tail


def _bad(mnem, ops):
    raise AsmError("unsupported operands for %s: %r" % (mnem, ops))


def encode(mnem, ops, val, pc):
    m = mnem
    n = len(ops)
    if m in NOARG and n == 0:
        return NOARG[m]

    if m == "ld":
        return _ld(ops, val)

    if m in ALU:
        if n == 2 and ops[0] == ("r", "a"):
            src = ops[1]
        elif n == 1:
            src = ops[0]
        elif n == 2 and m in ("add", "adc", "sbc") and ops[0][0] == "r":
            dst, src = ops[0][1], ops[1]
            if src[0] != "r":
                _bad(m, ops)
            s = src[1]
            if dst == "hl" and s in RP:
                if m == "add":
                    return bytes((0x09 | RP[s] << 4,))
                return bytes((0xED, (0x4A if m == "adc" else 0x42) | RP[s] << 4))
            if m == "add" and dst in ("ix", "iy"):
                code = {"bc": 0, "de": 1, dst: 2, "sp": 3}.get(s)
                if code is None:
                    _bad(m, ops)
                return bytes((PREFIX[dst], 0x09 | code << 4))
            _bad(m, ops)
        else:
            _bad(m, ops)
        r = _r8(src)
        if r:
            return _emit_r8(r[0], 0x80 | ALU[m] << 3 | r[1], r[2], val)
        if _imm(src):
            return bytes((0xC6 | ALU[m] << 3, _u8(val(src[1]))))
        _bad(m, ops)

    if m in ("inc", "dec") and n == 1:
        op = ops[0]
        if op[0] == "r" and op[1] in RP:
            return bytes(((0x03 if m == "inc" else 0x0B) | RP[op[1]] << 4,))
        if op[0] == "r" and op[1] in ("ix", "iy"):
            return bytes((PREFIX[op[1]], 0x23 if m == "inc" else 0x2B))
        r = _r8(op)
        if r:
            return _emit_r8(r[0], (0x04 if m == "inc" else 0x05) | r[1] << 3, r[2], val)
        _bad(m, ops)

    if m in ROT and n == 1:
        r = _r8(ops[0])
        if not r or (r[0] and r[2] is None):
            _bad(m, ops)
        return _cb(r, ROT[m] << 3, val)

    if m in ("bit", "res", "set") and n == 2:
        b = val(ops[0][1]) if ops[0][0] == "imm" else None
        r = _r8(ops[1])
        if b is None or not 0 <= b <= 7 or not r or (r[0] and r[2] is None):
            _bad(m, ops)
        base = {"bit": 0x40, "res": 0x80, "set": 0xC0}[m]
        return _cb(r, base | b << 3, val)

    if m == "jp":
        if n == 1:
            op = ops[0]
            if op == ("ind", "hl"):
                return b"\xe9"
            if op[0] == "ind" and op[1] in ("ix", "iy"):
                return bytes((PREFIX[op[1]], 0xE9))
            if op[0] == "imm":
                return b"\xc3" + _w(val(op[1]))
        if n == 2:
            cc = _cond(ops[0])
            if cc is not None and ops[1][0] == "imm":
                return bytes((0xC2 | cc << 3,)) + _w(val(ops[1][1]))
        _bad(m, ops)

    if m == "call":
        if n == 1 and ops[0][0] == "imm":
            return b"\xcd" + _w(val(ops[0][1]))
        if n == 2:
            cc = _cond(ops[0])
            if cc is not None and ops[1][0] == "imm":
                return bytes((0xC4 | cc << 3,)) + _w(val(ops[1][1]))
        _bad(m, ops)

    if m in ("jr", "djnz"):
        if m == "jr" and n == 2:
            cc = _cond(ops[0])
            if cc is None or cc > 3:
                _bad(m, ops)
            opcode, target = 0x20 | cc << 3, ops[1]
        elif n == 1:
            opcode, target = (0x18 if m == "jr" else 0x10), ops[0]
        else:
            _bad(m, ops)
        if target[0] != "imm":
            _bad(m, ops)
        rel = val(target[1]) - (pc + 2)
        if not -128 <= rel <= 127:
            raise AsmError("relative jump out of range (%d)" % rel)
        return bytes((opcode, rel & 0xFF))

    if m == "ret":
        if n == 0:
            return b"\xc9"
        cc = _cond(ops[0])
        if n == 1 and cc is not None:
            return bytes((0xC0 | cc << 3,))
        _bad(m, ops)

    if m == "rst" and n == 1 and ops[0][0] == "imm":
        v = val(ops[0][1])
        if v & ~0x38:
            raise AsmError("bad rst target $%X" % v)
        return bytes((0xC7 | v,))

    if m in ("push", "pop") and n == 1 and ops[0][0] == "r":
        r = ops[0][1]
        base = 0xC5 if m == "push" else 0xC1
        if r in RP2:
            return bytes((base | RP2[r] << 4,))
        if r in ("ix", "iy"):
            return bytes((PREFIX[r], base | 0x20))
        _bad(m, ops)

    if m == "ex" and n == 2:
        a, b = ops
        if a == ("r", "de") and b == ("r", "hl"):
            return b"\xeb"
        if a == ("r", "af") and b == ("r", "af'"):
            return b"\x08"
        if a == ("ind", "sp"):
            if b == ("r", "hl"):
                return b"\xe3"
            if b[0] == "r" and b[1] in ("ix", "iy"):
                return bytes((PREFIX[b[1]], 0xE3))
        _bad(m, ops)

    if m == "im" and n == 1 and ops[0][0] == "imm":
        v = val(ops[0][1])
        return bytes((0xED, {0: 0x46, 1: 0x56, 2: 0x5E}[v]))

    if m == "in" and n == 2:
        dst, src = ops
        if dst == ("r", "a") and src[0] == "mem":
            return bytes((0xDB, _u8(val(src[1]))))
        if src == ("ind", "c") and dst[0] == "r" and dst[1] in R8:
            return bytes((0xED, 0x40 | R8[dst[1]] << 3))
        _bad(m, ops)

    if m == "out" and n == 2:
        dst, src = ops
        if dst[0] == "mem" and src == ("r", "a"):
            return bytes((0xD3, _u8(val(dst[1]))))
        if dst == ("ind", "c") and src[0] == "r" and src[1] in R8:
            return bytes((0xED, 0x41 | R8[src[1]] << 3))
        _bad(m, ops)

    raise AsmError("unknown instruction %s %r" % (m, ops))


def _cb(r, opbits, val):
    prefix, code, disp = r
    if prefix:
        return bytes((prefix, 0xCB, _d8(val(disp)), opbits | 6))
    return bytes((0xCB, opbits | code))


def _ld(ops, val):
    if len(ops) != 2:
        _bad("ld", ops)
    dst, src = ops
    d8, s8 = _r8(dst), _r8(src)

    if d8 and s8:
        if d8[1] == 6 and s8[1] == 6:
            _bad("ld", ops)
        if d8[0] and s8[0] and d8[0] != s8[0]:
            _bad("ld", ops)
        prefix = d8[0] or s8[0]
        disp = d8[2] if d8[2] is not None else s8[2]
        return _emit_r8(prefix, 0x40 | d8[1] << 3 | s8[1], disp, val)
    if d8 and (src[0] == "imm" or (src[0] == "mem" and dst != ("r", "a"))):
        return _emit_r8(d8[0], 0x06 | d8[1] << 3, d8[2], val, bytes((_u8(val(src[1])),)))

    if dst == ("r", "a"):
        if src == ("ind", "bc"):
            return b"\x0a"
        if src == ("ind", "de"):
            return b"\x1a"
        if src[0] == "mem":
            return b"\x3a" + _w(val(src[1]))
        if src == ("r", "i"):
            return b"\xed\x57"
        if src == ("r", "r"):
            return b"\xed\x5f"
    if src == ("r", "a"):
        if dst == ("ind", "bc"):
            return b"\x02"
        if dst == ("ind", "de"):
            return b"\x12"
        if dst[0] == "mem":
            return b"\x32" + _w(val(dst[1]))
        if dst == ("r", "i"):
            return b"\xed\x47"
        if dst == ("r", "r"):
            return b"\xed\x4f"

    if dst[0] == "r" and dst[1] in RP:
        r = dst[1]
        if src[0] == "imm":
            return bytes((0x01 | RP[r] << 4,)) + _w(val(src[1]))
        if src[0] == "mem":
            if r == "hl":
                return b"\x2a" + _w(val(src[1]))
            return bytes((0xED, 0x4B | RP[r] << 4)) + _w(val(src[1]))
        if r == "sp" and src == ("r", "hl"):
            return b"\xf9"
        if r == "sp" and src[0] == "r" and src[1] in ("ix", "iy"):
            return bytes((PREFIX[src[1]], 0xF9))
    if dst[0] == "r" and dst[1] in ("ix", "iy"):
        p = PREFIX[dst[1]]
        if src[0] == "imm":
            return bytes((p, 0x21)) + _w(val(src[1]))
        if src[0] == "mem":
            return bytes((p, 0x2A)) + _w(val(src[1]))
    if dst[0] == "mem" and src[0] == "r":
        r = src[1]
        if r == "hl":
            return b"\x22" + _w(val(dst[1]))
        if r in RP:
            return bytes((0xED, 0x43 | RP[r] << 4)) + _w(val(dst[1]))
        if r in ("ix", "iy"):
            return bytes((PREFIX[r], 0x22)) + _w(val(dst[1]))
    _bad("ld", ops)
