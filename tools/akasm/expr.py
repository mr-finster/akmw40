import re


class AsmError(Exception):
    pass


class Unresolved(Exception):
    def __init__(self, name):
        super().__init__(name)
        self.name = name


_TOKEN_RE = re.compile(r"""
    (?P<ws>\s+)
  | (?P<str>"[^"]*")
  | (?P<binlit>0[bB][01]+(?![\w.@]))
  | (?P<hex>\$[0-9A-Fa-f]+|0[xX][0-9A-Fa-f]+)
  | (?P<hexh>[0-9][0-9A-Fa-f]*[hH](?![\w.@]))
  | (?P<dec>[0-9]+(?![\w]))
  | (?P<ident>[A-Za-z_@][\w.@]*)
  | (?P<op><<|>>|[-+*/%|&^~!()<>:,])
""", re.X)


def tokenize(text):
    toks = []
    pos = 0
    n = len(text)
    while pos < n:
        m = _TOKEN_RE.match(text, pos)
        if not m:
            raise AsmError("bad character in expression: %r" % text[pos:])
        kind = m.lastgroup
        val = m.group(kind)
        pos = m.end()
        if kind == "ws":
            continue
        toks.append((kind, val))
    toks.append(("end", None))
    return toks


class Parser:
    LEVELS = [("|",), ("^", "~"), ("&",), ("<<", ">>"), ("+", "-"), ("*", "/", "%")]

    def __init__(self, text, scope=None, child_parent=None, anon=None):
        self.text = text
        self.toks = tokenize(text)
        self.i = 0
        self.scope = scope
        self.child_parent = child_parent
        self.anon = anon

    def peek(self, k=0):
        return self.toks[self.i + k]

    def next(self):
        t = self.toks[self.i]
        self.i += 1
        return t

    def at_end(self):
        return self.peek()[0] == "end"

    def expect(self, val):
        t = self.next()
        if t[1] != val:
            raise AsmError("expected %r in %r" % (val, self.text))

    def parse_expr(self, level=0):
        if level == len(self.LEVELS):
            return self.parse_unary()
        node = self.parse_expr(level + 1)
        while True:
            t = self.peek()
            if t[0] == "op" and t[1] in self.LEVELS[level]:
                self.next()
                rhs = self.parse_expr(level + 1)
                node = ("bin", t[1], node, rhs)
            else:
                return node

    def _anon_run(self):
        t = self.peek()
        if t[0] != "op" or t[1] not in "+-":
            return None
        sign = t[1]
        k = 0
        while self.peek(k) == ("op", sign):
            k += 1
        nxt = self.peek(k)
        if nxt[0] == "end" or nxt[1] in (",", ")"):
            self.i += k
            return sign, k
        return None

    def parse_unary(self):
        run = self._anon_run()
        if run:
            if not self.anon:
                raise AsmError("anonymous label reference not allowed here: %r" % self.text)
            return self.anon(*run)
        t = self.peek()
        if t[0] == "op":
            if t[1] == "%":
                nt = self.peek(1)
                if nt[0] in ("dec",) and set(nt[1]) <= {"0", "1"}:
                    self.i += 2
                    return ("num", int(nt[1], 2))
            if t[1] in ("-", "~", "!", "<", ">", ":", "+"):
                self.next()
                operand = self.parse_unary()
                if t[1] == "+":
                    return operand
                if t[1] == "-" and operand[0] == "num":
                    return ("num", -operand[1])
                return ("un", t[1], operand)
            if t[1] == "(":
                self.next()
                node = self.parse_expr()
                self.expect(")")
                return node
        return self.parse_primary()

    def parse_primary(self):
        kind, val = self.next()
        if kind == "hex":
            return ("num", int(val[1:] if val[0] == "$" else val[2:], 16))
        if kind == "binlit":
            return ("num", int(val[2:], 2))
        if kind == "hexh":
            return ("num", int(val[:-1], 16))
        if kind == "dec":
            return ("num", int(val))
        if kind == "str":
            return ("str", val[1:-1])
        if kind == "ident":
            return self._symbol(val)
        raise AsmError("unexpected %r in expression %r" % (val, self.text))

    def _symbol(self, name):
        if name.startswith("@"):
            if name.startswith("@@"):
                raise AsmError("nested child labels (@@) are not supported: %s" % name)
            if not self.child_parent:
                raise AsmError("child label %s referenced with no parent label" % name)
            name = self.child_parent + name
        return ("sym", name, self.scope)


def parse(text, scope=None, child_parent=None, anon=None):
    p = Parser(text, scope, child_parent, anon)
    node = p.parse_expr()
    if not p.at_end():
        raise AsmError("trailing junk in expression %r" % text)
    return node


def parse_list(text, scope=None, child_parent=None, anon=None):
    p = Parser(text, scope, child_parent, anon)
    items = []
    while not p.at_end():
        items.append(p.parse_expr())
        if p.peek() == ("op", ","):
            p.next()
    return items


def evaluate(node, lookup):
    kind = node[0]
    if kind == "num":
        return node[1]
    if kind == "sym":
        return lookup(node[1], node[2])
    if kind == "anon":
        return lookup(node[1], None)
    if kind == "un":
        op = node[1]
        if op == ":":
            sub = node[2]
            if sub[0] not in ("sym", "anon"):
                raise AsmError("':' (bank of) needs a label")
            return lookup(":" + sub[1], sub[2] if sub[0] == "sym" else None)
        v = evaluate(node[2], lookup)
        if op == "-":
            return -v
        if op == "~":
            return ~v
        if op == "!":
            return int(not v)
        if op == "<":
            return v & 0xFF
        if op == ">":
            return (v >> 8) & 0xFF
    if kind == "bin":
        a = evaluate(node[2], lookup)
        b = evaluate(node[3], lookup)
        op = node[1]
        if op == "+":
            return a + b
        if op == "-":
            return a - b
        if op == "*":
            return a * b
        if op == "/":
            if b == 0:
                raise AsmError("division by zero")
            return int(a / b)
        if op == "%":
            return a % b
        if op == "|":
            return a | b
        if op == "&":
            return a & b
        if op in ("^", "~"):
            return a ^ b
        if op == "<<":
            return a << b
        if op == ">>":
            return a >> b
    if kind == "str":
        raise AsmError("string used as a number")
    raise AsmError("bad expression node %r" % (node,))
