import re

FLOWS = ('seq', 'jump', 'cjump', 'call', 'ccall', 'ret', 'cret', 'reti', 'retn', 'jump_ind', 'rst', 'halt',
         'djnz', 'jr', 'cjr', 'block_repeat', 'ei', 'di', 'ld_sp')

OPLEN = {'': 0, 'n': 1, 'nn': 2, 'e': 1, 'd': 1, 'dn': 2, 'cbd': 2}


class Insn:
    __slots__ = ('addr', 'length', 'bytes', 'text', 'cycles', 'code', 'flow', 'target')

    def __init__(self, **kw):
        for k, v in kw.items():
            setattr(self, k, v)

    @property
    def ends_block(self):
        return self.flow not in ('seq', 'di')

    def __repr__(self):
        return 'Insn(%04x %s: %s)' % (self.addr, ' '.join('%02x' % b for b in self.bytes), self.text)


class _T:
    __slots__ = ('text', 'body', 'cycles', 'flow', 'ops', 'target', 'm1', 'opoff', 'length')

    def __init__(self, text, body, cycles, flow='seq', ops='', target=None):
        assert flow in FLOWS
        self.text, self.body, self.cycles, self.flow, self.ops, self.target = text, body, cycles, flow, ops, target
        self.m1, self.opoff = 1, 1

    def placed(self, m1, opoff, extra_cycles=0):
        t = _T(self.text, self.body, self.cycles + extra_cycles, self.flow, self.ops, self.target)
        t.m1, t.opoff = m1, opoff
        t.length = 4 if self.ops == 'cbd' else opoff + OPLEN[self.ops]
        return t


R8 = ['b', 'c', 'd', 'e', 'h', 'l', '(hl)', 'a']
RP = ['bc', 'de', 'hl', 'sp']
RP2 = ['bc', 'de', 'hl', 'af']
CC = ['nz', 'z', 'nc', 'c', 'po', 'pe', 'p', 'm']
_CCX = ['!(c.f & FZ)', '(c.f & FZ)', '!(c.f & FC)', '(c.f & FC)',
        '!(c.f & FP)', '(c.f & FP)', '!(c.f & FS)', '(c.f & FS)']
ALU = ['add a, ', 'adc a, ', 'sub ', 'sbc a, ', 'and ', 'xor ', 'or ', 'cp ']
ALUF = ['op_add', 'op_adc', 'op_sub', 'op_sbc', 'op_and', 'op_xor', 'op_or', 'op_cp']
ROT = ['rlc', 'rrc', 'rl', 'rr', 'sla', 'sra', 'sll', 'srl']


def r8name(i, xy):
    if i == 6:
        return '(%s%%D)' % xy if xy else '(hl)'
    if xy and i in (4, 5):
        return xy + 'hl'[i - 4]
    return R8[i]


def r8get(i, xy):
    if i == 6:
        return 'rd8(ea)'
    if xy and i == 4:
        return 'uint8_t(c.%s >> 8)' % xy
    if xy and i == 5:
        return 'uint8_t(c.%s)' % xy
    return 'c.' + R8[i]


def r8set(i, xy, e):
    if i == 6:
        return 'wr8(ea, %s);' % e
    if xy and i == 4:
        return 'set_hi(c.%s, %s);' % (xy, e)
    if xy and i == 5:
        return 'set_lo(c.%s, %s);' % (xy, e)
    return 'c.%s = %s;' % (R8[i], e)


def ea(xy):
    if xy:
        return 'uint16_t ea = uint16_t(c.%s + (%%D)); c.wz = ea; ' % xy
    return 'uint16_t ea = get_hl(c); '


def rpname(p, xy, tab=RP):
    return xy if (p == 2 and xy) else tab[p]


def rpget(p, xy, tab=RP):
    n = rpname(p, xy, tab)
    return 'c.' + n if n in ('ix', 'iy', 'sp') else 'get_%s(c)' % n


def rpset(p, xy, e, tab=RP):
    n = rpname(p, xy, tab)
    return 'c.%s = %s;' % (n, e) if n in ('ix', 'iy', 'sp') else 'set_%s(c, %s);' % (n, e)


def _main(op, xy):
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    p, q = y >> 1, y & 1
    X = 4 if xy else 0
    hl = rpget(2, xy)
    if x == 0:
        if z == 0:
            if y == 0:
                return _T('nop', '', 4)
            if y == 1:
                return _T("ex af, af'", 'ex_af(c);', 4)
            if y == 2:
                return _T('djnz %T', 'if (--c.b) { c.pc = %T; c.wz = %T; c.cyc += 5; }', 8, 'djnz', 'e', 'rel')
            if y == 3:
                return _T('jr %T', 'c.pc = %T; c.wz = %T;', 12, 'jr', 'e', 'rel')
            return _T('jr %s, %%T' % CC[y - 4], 'if (' + _CCX[y - 4] + ') { c.pc = %T; c.wz = %T; c.cyc += 5; }',
                      7, 'cjr', 'e', 'rel')
        if z == 1:
            if q == 0:
                return _T('ld %s, %%NN' % rpname(p, xy), rpset(p, xy, '%NN'), 10 + (X if p == 2 else 0),
                          'ld_sp' if p == 3 else 'seq', 'nn')
            return _T('add %s, %s' % (rpname(2, xy), rpname(p, xy)),
                      rpset(2, xy, 'op_add16(c, %s, %s)' % (hl, rpget(p, xy))), 11 + X)
        if z == 2:
            if q == 0:
                if p < 2:
                    rr = rpget(p, None)
                    return _T('ld (%s), a' % RP[p], 'wr8(%s, c.a); c.wz = uint16_t(((%s + 1) & 0xff) | (c.a << 8));'
                              % (rr, rr), 7)
                if p == 2:
                    return _T('ld (%%NN), %s' % rpname(2, xy), 'wr16(%%NN, %s); c.wz = uint16_t(%%NN + 1);' % hl,
                              16 + X, ops='nn')
                return _T('ld (%NN), a', 'wr8(%NN, c.a); c.wz = uint16_t(((%NN + 1) & 0xff) | (c.a << 8));', 13,
                          ops='nn')
            if p < 2:
                rr = rpget(p, None)
                return _T('ld a, (%s)' % RP[p], 'c.a = rd8(%s); c.wz = uint16_t(%s + 1);' % (rr, rr), 7)
            if p == 2:
                return _T('ld %s, (%%NN)' % rpname(2, xy), rpset(2, xy, 'rd16(%NN)') + ' c.wz = uint16_t(%NN + 1);',
                          16 + X, ops='nn')
            return _T('ld a, (%NN)', 'c.a = rd8(%NN); c.wz = uint16_t(%NN + 1);', 13, ops='nn')
        if z == 3:
            d = '+' if q == 0 else '-'
            return _T('%s %s' % ('inc' if q == 0 else 'dec', rpname(p, xy)),
                      rpset(p, xy, 'uint16_t(%s %s 1)' % (rpget(p, xy), d)), 6 + (X if p == 2 else 0))
        if z in (4, 5):
            fn, mn = ('op_inc8', 'inc') if z == 4 else ('op_dec8', 'dec')
            if y == 6:
                return _T('%s %s' % (mn, r8name(6, xy)), ea(xy) + 'wr8(ea, %s(c, rd8(ea)));' % fn, 11 + (12 if xy else 0),
                          ops='d' if xy else '')
            return _T('%s %s' % (mn, r8name(y, xy)), r8set(y, xy, '%s(c, %s)' % (fn, r8get(y, xy))),
                      4 + (X if y in (4, 5) else 0))
        if z == 6:
            if y == 6:
                return _T('ld %s, %%N' % r8name(6, xy), ea(xy) + 'wr8(ea, %N);', 10 + (9 if xy else 0),
                          ops='dn' if xy else 'n')
            return _T('ld %s, %%N' % r8name(y, xy), r8set(y, xy, '%N'), 7 + (X if y in (4, 5) else 0), ops='n')
        mn = ['rlca', 'rrca', 'rla', 'rra', 'daa', 'cpl', 'scf', 'ccf'][y]
        return _T(mn, 'op_%s(c);' % mn, 4)
    if x == 1:
        if y == 6 and z == 6:
            return _T('halt', 'c.halted = 1; c.pc = %P;', 4, 'halt')
        if y == 6:
            return _T('ld %s, %s' % (r8name(6, xy), R8[z]), ea(xy) + 'wr8(ea, %s);' % r8get(z, None),
                      7 + (12 if xy else 0), ops='d' if xy else '')
        if z == 6:
            return _T('ld %s, %s' % (R8[y], r8name(6, xy)), ea(xy) + r8set(y, None, 'rd8(ea)'),
                      7 + (12 if xy else 0), ops='d' if xy else '')
        return _T('ld %s, %s' % (r8name(y, xy), r8name(z, xy)), r8set(y, xy, r8get(z, xy)),
                  4 + (X if (y in (4, 5) or z in (4, 5)) else 0))
    if x == 2:
        if z == 6:
            return _T(ALU[y] + r8name(6, xy), ea(xy) + '%s(c, rd8(ea));' % ALUF[y], 7 + (12 if xy else 0),
                      ops='d' if xy else '')
        return _T(ALU[y] + r8name(z, xy), '%s(c, %s);' % (ALUF[y], r8get(z, xy)), 4 + (X if z in (4, 5) else 0))
    if z == 0:
        return _T('ret ' + CC[y], 'if (' + _CCX[y] + ') { c.pc = pop16(c); c.wz = c.pc; c.cyc += 6; }', 5, 'cret')
    if z == 1:
        if q == 0:
            return _T('pop ' + rpname(p, xy, RP2), rpset(p, xy, 'pop16(c)', RP2), 10 + (X if p == 2 else 0))
        if p == 0:
            return _T('ret', 'c.pc = pop16(c); c.wz = c.pc;', 10, 'ret')
        if p == 1:
            return _T('exx', 'exx(c);', 4)
        if p == 2:
            return _T('jp (%s)' % rpname(2, xy), 'c.pc = %s;' % hl, 4 + X, 'jump_ind')
        return _T('ld sp, ' + rpname(2, xy), 'c.sp = %s;' % hl, 6 + X, 'ld_sp')
    if z == 2:
        return _T('jp %s, %%NN' % CC[y], 'c.wz = %NN; if (' + _CCX[y] + ') c.pc = %NN;', 10, 'cjump', 'nn', 'nn')
    if z == 3:
        if y == 0:
            return _T('jp %NN', 'c.pc = %NN; c.wz = %NN;', 10, 'jump', 'nn', 'nn')
        if y == 1:
            return None
        if y == 2:
            return _T('out (%N), a', 'port_out(uint16_t((c.a << 8) | %N), c.a); c.wz = uint16_t(((%N + 1) & 0xff) | (c.a << 8));',
                      11, ops='n')
        if y == 3:
            return _T('in a, (%N)', 'uint16_t port = uint16_t((c.a << 8) | %N); c.a = port_in(port); c.wz = uint16_t(port + 1);',
                      11, ops='n')
        if y == 4:
            return _T('ex (sp), ' + rpname(2, xy), rpset(2, xy, 'ex_sp(c, %s)' % hl), 19 + X)
        if y == 5:
            return _T('ex de, hl', 'ex_de_hl(c);', 4)
        if y == 6:
            return _T('di', 'c.iff1 = c.iff2 = 0;', 4, 'di')
        return _T('ei', 'c.iff1 = c.iff2 = 1; c.ei_delay = 1;', 4, 'ei')
    if z == 4:
        return _T('call %s, %%NN' % CC[y], 'c.wz = %NN; if (' + _CCX[y] + ') { push16(c, c.pc); c.pc = %NN; c.cyc += 7; }',
                  10, 'ccall', 'nn', 'nn')
    if z == 5:
        if q == 0:
            return _T('push ' + rpname(p, xy, RP2), 'push16(c, %s);' % rpget(p, xy, RP2), 11 + (X if p == 2 else 0))
        if p == 0:
            return _T('call %NN', 'push16(c, c.pc); c.pc = %NN; c.wz = %NN;', 17, 'call', 'nn', 'nn')
        return None
    if z == 6:
        return _T(ALU[y] + '%N', '%s(c, %%N);' % ALUF[y], 7, ops='n')
    return _T('rst $%02x' % (y * 8), 'push16(c, c.pc); c.pc = 0x%02x; c.wz = 0x%02x;' % (y * 8, y * 8), 11, 'rst',
              target=y * 8)


def _cb(op, xy):
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    if xy:
        m = r8name(6, xy)
        pre = ea(xy)
        if x == 1:
            return _T('bit %d, %s' % (y, m), pre + 'op_bit(c, %d, rd8(ea), uint8_t(ea >> 8));' % y, 20, ops='cbd')
        if x == 0:
            mn, e = '%s %s' % (ROT[y], m), 'op_%s(c, rd8(ea))' % ROT[y]
        elif x == 2:
            mn, e = 'res %d, %s' % (y, m), 'uint8_t(rd8(ea) & 0x%02x)' % (~(1 << y) & 0xff)
        else:
            mn, e = 'set %d, %s' % (y, m), 'uint8_t(rd8(ea) | 0x%02x)' % (1 << y)
        body = pre + 'uint8_t v = %s; wr8(ea, v);' % e
        if z != 6:
            body += ' c.%s = v;' % R8[z]
            mn = 'ld %s, %s' % (R8[z], mn)
        return _T(mn, body, 23, ops='cbd')
    m = R8[z]
    if x == 1:
        if z == 6:
            return _T('bit %d, (hl)' % y, 'op_bit(c, %d, rd8(get_hl(c)), uint8_t(c.wz >> 8));' % y, 12)
        return _T('bit %d, %s' % (y, m), 'op_bit(c, %d, c.%s, c.%s);' % (y, m, m), 8)
    if x == 0:
        mn, e = '%s %s' % (ROT[y], m), 'op_%s(c, %s)' % (ROT[y], r8get(z, None))
    elif x == 2:
        mn, e = 'res %d, %s' % (y, m), 'uint8_t(%s & 0x%02x)' % (r8get(z, None), ~(1 << y) & 0xff)
    else:
        mn, e = 'set %d, %s' % (y, m), 'uint8_t(%s | 0x%02x)' % (r8get(z, None), 1 << y)
    if z == 6:
        return _T(mn, ea(None) + r8set(6, None, e), 15)
    return _T(mn, r8set(z, None, e), 8)


_BLK = {(4, 0): ('ldi', 'op_ldi(c, 1);', None), (5, 0): ('ldd', 'op_ldi(c, -1);', None),
        (6, 0): ('ldir', 'op_ldi(c, 1);', 'get_bc(c)'), (7, 0): ('lddr', 'op_ldi(c, -1);', 'get_bc(c)'),
        (4, 1): ('cpi', 'op_cpi(c, 1);', None), (5, 1): ('cpd', 'op_cpi(c, -1);', None),
        (6, 1): ('cpir', 'op_cpi(c, 1);', 'get_bc(c) && !(c.f & FZ)'),
        (7, 1): ('cpdr', 'op_cpi(c, -1);', 'get_bc(c) && !(c.f & FZ)'),
        (4, 2): ('ini', 'op_ini(c, 1);', None), (5, 2): ('ind', 'op_ini(c, -1);', None),
        (6, 2): ('inir', 'op_ini(c, 1);', 'c.b'), (7, 2): ('indr', 'op_ini(c, -1);', 'c.b'),
        (4, 3): ('outi', 'op_outi(c, 1);', None), (5, 3): ('outd', 'op_outi(c, -1);', None),
        (6, 3): ('otir', 'op_outi(c, 1);', 'c.b'), (7, 3): ('otdr', 'op_outi(c, -1);', 'c.b')}


def _ed(op):
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    p, q = y >> 1, y & 1
    if x == 1:
        if z == 0:
            if y == 6:
                return _T('in f, (c)', 'op_in_c(c);', 12)
            return _T('in %s, (c)' % R8[y], r8set(y, None, 'op_in_c(c)'), 12)
        if z == 1:
            v = '0' if y == 6 else 'c.' + R8[y]
            return _T('out (c), %s' % (v if y == 6 else R8[y]),
                      'port_out(get_bc(c), %s); c.wz = uint16_t(get_bc(c) + 1);' % v, 12)
        if z == 2:
            fn = 'op_sbc16' if q == 0 else 'op_adc16'
            return _T('%s hl, %s' % ('sbc' if q == 0 else 'adc', RP[p]),
                      'set_hl(c, %s(c, get_hl(c), %s));' % (fn, rpget(p, None)), 15)
        if z == 3:
            if q == 0:
                return _T('ld (%%NN), %s' % RP[p], 'wr16(%%NN, %s); c.wz = uint16_t(%%NN + 1);' % rpget(p, None), 20,
                          ops='nn')
            return _T('ld %s, (%%NN)' % RP[p], rpset(p, None, 'rd16(%NN)') + ' c.wz = uint16_t(%NN + 1);', 20,
                      'ld_sp' if p == 3 else 'seq', 'nn')
        if z == 4:
            return _T('neg', 'op_neg(c);', 8)
        if z == 5:
            return _T('reti' if y == 1 else 'retn', 'c.iff1 = c.iff2; c.pc = pop16(c); c.wz = c.pc;', 14,
                      'reti' if y == 1 else 'retn')
        if z == 6:
            m = [0, 0, 1, 2][y & 3]
            return _T('im %d' % m, 'c.im = %d;' % m, 8)
        if y == 0:
            return _T('ld i, a', 'c.i = c.a;', 9)
        if y == 1:
            return _T('ld r, a', 'c.r = c.a;', 9)
        if y in (2, 3):
            s = 'i' if y == 2 else 'r'
            return _T('ld a, ' + s, 'c.a = c.%s; c.f = uint8_t((c.f & FC) | f_sz53(c.a) | (c.iff2 ? FP : 0));' % s, 9)
        if y in (4, 5):
            mn = 'rrd' if y == 4 else 'rld'
            return _T(mn, 'op_%s(c);' % mn, 18)
        return _T('nop*', '', 8)
    if x == 2 and z <= 3 and y >= 4:
        mn, body, rep = _BLK[(y, z)]
        if rep is None:
            return _T(mn, body, 16)
        wz = ' c.wz = uint16_t(%A + 1);' if z <= 1 else ''
        return _T(mn, body + ' if (' + rep + ') { c.pc = %A;' + wz + ' c.cyc += 5; }', 16, 'block_repeat')
    return _T('nop*', '', 8)


def _build():
    tab = {'': [None] * 256, 'cb': [None] * 256, 'ed': [None] * 256}
    for op in range(256):
        t = _main(op, None)
        tab[''][op] = t.placed(1, 1) if t else None
        tab['cb'][op] = _cb(op, None).placed(2, 2)
        tab['ed'][op] = _ed(op).placed(2, 2)
    for xy, pfx in (('ix', 'dd'), ('iy', 'fd')):
        tab[pfx] = [None] * 256
        tab[pfx + 'cb'] = [_cb(op, xy).placed(2, 2) for op in range(256)]
        for op in range(256):
            if op in (0xdd, 0xfd, 0xed):
                t = _T('nop* ; %s prefix' % pfx, '', 4)
                t = t.placed(1, 1)
                t.length = 1
            elif op == 0xcb:
                t = None
            else:
                tx, t0 = _main(op, xy), _main(op, None)
                t = tx.placed(2, 2) if tx.text != t0.text else t0.placed(2, 2, 4)
            tab[pfx][op] = t
    return tab


TAB = _build()


def lookup(read, addr):
    b0 = read(addr & 0xffff)
    if b0 in (0xcb, 0xed):
        g = 'cb' if b0 == 0xcb else 'ed'
        return g, TAB[g][read((addr + 1) & 0xffff)]
    if b0 in (0xdd, 0xfd):
        g = 'dd' if b0 == 0xdd else 'fd'
        b1 = read((addr + 1) & 0xffff)
        if b1 == 0xcb:
            return g + 'cb', TAB[g + 'cb'][read((addr + 3) & 0xffff)]
        return g, TAB[g][b1]
    return '', TAB[''][b0]


_PH = re.compile(r'%(NN|N|D|T|A|P)')


def subst(s, env):
    return _PH.sub(lambda m: env[m.group(1)], s)


def snippet(t, env):
    return '{ inc_r(c, %d); %s }' % (t.m1, subst(t.body, env)) if t.body else '{ inc_r(c, %d); }' % t.m1


def decode(read, addr):
    addr &= 0xffff
    g, t = lookup(read, addr)
    byts = [read((addr + i) & 0xffff) for i in range(t.length)]
    nxt = (addr + t.length) & 0xffff
    env = {'A': '0x%04x' % addr, 'P': '0x%04x' % ((nxt - 1) & 0xffff)}
    tenv = {}
    o = t.opoff
    if t.ops == 'n':
        env['N'] = '0x%02x' % byts[o]
        tenv['N'] = '$%02x' % byts[o]
    elif t.ops == 'nn':
        v = byts[o] | byts[o + 1] << 8
        env['NN'] = '0x%04x' % v
        tenv['NN'] = '$%04x' % v
    elif t.ops == 'e':
        e = byts[o] - 256 if byts[o] > 127 else byts[o]
        tg = (nxt + e) & 0xffff
        env['T'] = '0x%04x' % tg
        tenv['T'] = '$%04x' % tg
    if t.ops in ('d', 'dn', 'cbd'):
        d = byts[2] - 256 if byts[2] > 127 else byts[2]
        env['D'] = str(d)
        tenv['D'] = ('+$%02x' % d) if d >= 0 else ('-$%02x' % -d)
        if t.ops == 'dn':
            env['N'] = '0x%02x' % byts[3]
            tenv['N'] = '$%02x' % byts[3]
    if t.target == 'nn':
        target = int(env['NN'], 16)
    elif t.target == 'rel':
        target = int(env['T'], 16)
    else:
        target = t.target
    return Insn(addr=addr, length=t.length, bytes=byts, text=subst(t.text, tenv), cycles=t.cycles,
                code=snippet(t, env), flow=t.flow, target=target)


def _icase(t, k, op):
    o = t.opoff
    lines = []
    env = {'A': 'pc0', 'P': 'uint16_t(pc0 + %d)' % (t.length - 1)}
    if t.ops == 'n':
        lines.append('const uint8_t n = rd8(uint16_t(pc0 + %d));' % o)
        env['N'] = 'n'
    elif t.ops == 'nn':
        lines.append('const uint16_t nn = rd16(uint16_t(pc0 + %d));' % o)
        env['NN'] = 'nn'
    elif t.ops == 'e':
        lines.append('const uint16_t tgt = uint16_t(pc0 + %d + int8_t(rd8(uint16_t(pc0 + %d))));' % (t.length, o))
        env['T'] = 'tgt'
    elif t.ops in ('d', 'dn'):
        lines.append('const int8_t d = int8_t(rd8(uint16_t(pc0 + 2)));')
        if t.ops == 'dn':
            lines.append('const uint8_t n = rd8(uint16_t(pc0 + 3));')
            env['N'] = 'n'
    env['D'] = 'd'
    lines.append('c.pc = uint16_t(pc0 + %d);' % t.length)
    lines.append(snippet(t, env))
    lines.append('c.cyc += %d;' % t.cycles)
    pad = '    ' * k
    return pad + 'case 0x%02x: {\n' % op + '\n'.join(pad + '    ' + s for s in lines) + '\n' + pad + '} break;\n'


def _iswitch(group, sel, k, skip=()):
    out = '    ' * (k - 1) + 'switch (%s) {\n' % sel
    for op, t in enumerate(TAB[group]):
        if t is None or op in skip:
            continue
        out += _icase(t, k, op)
    return out


def _ends(group):
    return ', '.join('1' if (t is not None and t.flow not in ('seq', 'di')) else '0' for t in TAB[group])


_INTERP_HEAD = '''// Generated by tools/akgen/gen_interp.py from tools/akgen/z80tab.py. Do not edit.
#include "z80ops.h"

void z80_reset(Z80& c) {
    c = Z80{};
    c.a = c.f = 0xff;
    c.sp = 0xffff;
}

// HALT leaves pc on the 0x76 byte (halted=1); each step while halted is a 4-T nop (R+1). Accepting an
// interrupt clears halted and pushes the address after the halt (superzazu keeps pc past the halt instead).
int z80_irq(Z80& c) {
    if (!c.iff1 || c.ei_delay) return 0;
    if (c.halted) { c.halted = 0; c.pc++; }
    c.iff1 = c.iff2 = 0;
    inc_r(c, 1);
    int t;
    if (c.im == 2) {                    // vector from I and an idle (0xFF) data bus
        push16(c, c.pc);
        c.pc = rd16(uint16_t((c.i << 8) | 0xff));
        t = 19;
    } else {                            // IM 1; IM 0 sees 0xFF on the bus = rst 38h
        push16(c, c.pc);
        c.pc = 0x38;
        t = 13;
    }
    c.wz = c.pc;
    c.cyc += t;
    return t;
}

int z80_nmi(Z80& c) {
    if (c.halted) { c.halted = 0; c.pc++; }
    c.iff1 = 0;
    inc_r(c, 1);
    push16(c, c.pc);
    c.pc = c.wz = 0x66;
    c.cyc += 11;
    return 11;
}

'''


def gen_interp():
    out = _INTERP_HEAD
    for g in ('', 'cb', 'ed', 'dd', 'fd', 'ddcb', 'fdcb'):
        out += 'static const uint8_t ends_%s[256] = {%s};\n' % (g or 'base', _ends(g))
    out += '''
bool z80_ends_block(uint16_t pc) {
    const uint8_t op = rd8(pc);
    const uint8_t op2 = rd8(uint16_t(pc + 1));
    switch (op) {
    case 0xcb: return ends_cb[op2];
    case 0xed: return ends_ed[op2];
    case 0xdd: return op2 == 0xcb ? ends_ddcb[rd8(uint16_t(pc + 3))] : ends_dd[op2];
    case 0xfd: return op2 == 0xcb ? ends_fdcb[rd8(uint16_t(pc + 3))] : ends_fd[op2];
    }
    return ends_base[op];
}

int z80_step(Z80& c) {
    c.ei_delay = 0;
    if (c.halted) { inc_r(c, 1); c.cyc += 4; return 4; }
    const uint64_t t0 = c.cyc;
    const uint16_t pc0 = c.pc;
'''
    out += _iswitch('', 'rd8(pc0)', 1, skip=(0xcb, 0xed, 0xdd, 0xfd))
    out += '    case 0xcb:\n' + _iswitch('cb', 'rd8(uint16_t(pc0 + 1))', 2) + '        }\n        break;\n'
    out += '    case 0xed:\n' + _iswitch('ed', 'rd8(uint16_t(pc0 + 1))', 2) + '        }\n        break;\n'
    for g in ('dd', 'fd'):
        out += '    case 0x%s:\n' % g + _iswitch(g, 'rd8(uint16_t(pc0 + 1))', 2, skip=(0xcb,))
        out += ('        case 0xcb: {\n            const int8_t d = int8_t(rd8(uint16_t(pc0 + 2)));\n'
                + _iswitch(g + 'cb', 'rd8(uint16_t(pc0 + 3))', 4) + '            }\n        } break;\n'
                + '        }\n        break;\n')
    out += '    }\n    return int(c.cyc - t0);\n}\n'
    return out
