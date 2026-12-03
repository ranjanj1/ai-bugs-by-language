import re
import sys
import threading
from bisect import bisect_left, bisect_right, insort

MAXI = (1 << 63) - 1
MINI = -(1 << 63)


class Err:
    __slots__ = ("code",)

    def __init__(self, code):
        self.code = code


ERR_VALUE = Err("#VALUE!")
ERR_NUM = Err("#NUM!")
ERR_DIV0 = Err("#DIV/0!")
ERR_CYCLE = Err("#CYCLE!")
ERR_SYNTAX = Err("#SYNTAX!")


class SynErr(Exception):
    pass


WHOLE_RE = re.compile(r"-?[0-9]+")
CELL_RE = re.compile(r"([A-Z]{1,2})([1-9][0-9]{0,2})")
ROWNUM_RE = re.compile(r"[1-9][0-9]{0,2}")
UPPER_TBL = str.maketrans("abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ")
MISSING = object()
AGG_NAMES = ("SUM", "MIN", "MAX", "COUNT")
CMP_OPS = frozenset(["=", "<>", "<", "<=", ">", ">="])
FUNC_ARITY = {
    "SUM": (1, None),
    "MIN": (1, None),
    "MAX": (1, None),
    "COUNT": (1, None),
    "IF": (2, 3),
    "IFERROR": (2, 2),
    "AND": (1, None),
    "OR": (1, None),
    "NOT": (1, 1),
    "ABS": (1, 1),
    "LEN": (1, 1),
    "UPPER": (1, 1),
    "MID": (3, 3),
    "TEXTJOIN": (2, None),
}

# ---------------------------------------------------------------- cell names
# A cell index is row * 1000 + col, col 0 = A ... 701 = ZZ.
# Sorting indices gives row-major order.


def col_index(letters):
    if len(letters) == 1:
        return ord(letters) - 65
    return 26 + (ord(letters[0]) - 65) * 26 + (ord(letters[1]) - 65)


def col_name(c):
    if c < 26:
        return chr(65 + c)
    c -= 26
    return chr(65 + c // 26) + chr(65 + c % 26)


def cell_name(idx):
    return col_name(idx % 1000) + str(idx // 1000)


def parse_cell(s):
    m = CELL_RE.fullmatch(s)
    if m is None:
        return None
    return int(m.group(2)) * 1000 + col_index(m.group(1))


# ---------------------------------------------------------------- values


def int_from_text(s):
    """s must match WHOLE_RE. Returns int, or None if outside 64-bit range."""
    neg = s[0] == "-"
    d = s[1:] if neg else s
    d = d.lstrip("0")
    if len(d) > 19:
        return None
    n = int(d) if d else 0
    if neg:
        n = -n
    if MINI <= n <= MAXI:
        return n
    return None


def fits(n):
    return MINI <= n <= MAXI


def to_num(v):
    """Arithmetic conversion. Returns int or Err. Errors pass through."""
    if v is None:
        return 0
    t = type(v)
    if t is bool:
        return 1 if v else 0
    if t is int:
        return v
    if t is str:
        if WHOLE_RE.fullmatch(v) is None:
            return ERR_VALUE
        n = int_from_text(v)
        return ERR_NUM if n is None else n
    return v


def text_of(v):
    if v is None:
        return ""
    t = type(v)
    if t is bool:
        return "TRUE" if v else "FALSE"
    if t is int:
        return str(v)
    return v


def truth(v):
    """Truth value conversion. Returns bool or Err."""
    if v is None:
        return False
    t = type(v)
    if t is bool:
        return v
    if t is int:
        return v != 0
    if t is str:
        return ERR_VALUE
    return v


def rank(v):
    t = type(v)
    if t is bool:
        return 2
    if t is str:
        return 1
    return 0


def dflt(v):
    t = type(v)
    if t is str:
        return ""
    if t is bool:
        return False
    return 0


def cmp_vals(a, b):
    """Returns -1, 0 or 1. Neither operand may be an error."""
    if a is None:
        if b is None:
            return 0
        a = dflt(b)
    elif b is None:
        b = dflt(a)
    ra = rank(a)
    rb = rank(b)
    if ra != rb:
        return -1 if ra < rb else 1
    return (a > b) - (a < b)


def power(a, b):
    if b < 0:
        return ERR_NUM
    if b == 0:
        return 1
    if a == 0:
        return 0
    if a == 1:
        return 1
    if a == -1:
        return 1 if b % 2 == 0 else -1
    if b > 64:
        return ERR_NUM
    r = a ** b
    return r if fits(r) else ERR_NUM


def arith(op, x, y):
    if op == "+":
        r = x + y
    elif op == "-":
        r = x - y
    elif op == "*":
        r = x * y
    elif op == "/":
        if y == 0:
            return ERR_DIV0
        r = x // y
    else:
        if y == 0:
            return ERR_DIV0
        r = x % y
    return r if fits(r) else ERR_NUM


def lit_num(digits):
    d = digits.lstrip("0")
    if len(d) > 19:
        return ERR_NUM
    n = int(d) if d else 0
    return n if n <= MAXI else ERR_NUM


# ---------------------------------------------------------------- tokenizer


def tokenize(s):
    toks = []
    n = len(s)
    i = 0
    while i < n:
        c = s[i]
        if c == " " or c == "\t":
            i += 1
        elif c == '"':
            j = i + 1
            buf = []
            while True:
                if j >= n:
                    raise SynErr()
                ch = s[j]
                if ch == '"':
                    if j + 1 < n and s[j + 1] == '"':
                        buf.append('"')
                        j += 2
                    else:
                        j += 1
                        break
                else:
                    buf.append(ch)
                    j += 1
            toks.append(("str", "".join(buf)))
            i = j
        elif "0" <= c <= "9":
            j = i
            while j < n and "0" <= s[j] <= "9":
                j += 1
            toks.append(("num", s[i:j]))
            i = j
        elif ("A" <= c <= "Z") or ("a" <= c <= "z"):
            j = i
            while j < n and (("A" <= s[j] <= "Z") or ("a" <= s[j] <= "z")):
                j += 1
            k = j
            while k < n and "0" <= s[k] <= "9":
                k += 1
            letters = s[i:j]
            if k > j:
                digits = s[j:k]
                if (
                    letters != letters.upper()
                    or len(letters) > 2
                    or ROWNUM_RE.fullmatch(digits) is None
                ):
                    raise SynErr()
                toks.append(("cell", int(digits) * 1000 + col_index(letters)))
                i = k
            else:
                toks.append(("id", letters.upper()))
                i = j
        elif c in "+-*/%^&(),:=":
            toks.append(("op", c))
            i += 1
        elif c == "<":
            if i + 1 < n and s[i + 1] == ">":
                op = "<>"
            elif i + 1 < n and s[i + 1] == "=":
                op = "<="
            else:
                op = "<"
            toks.append(("op", op))
            i += len(op)
        elif c == ">":
            if i + 1 < n and s[i + 1] == "=":
                op = ">="
            else:
                op = ">"
            toks.append(("op", op))
            i += len(op)
        else:
            raise SynErr()
    return toks


# ---------------------------------------------------------------- parser
# AST nodes are tuples whose first item is the kind:
#   ("lit", value) ("ref", idx) ("range", r1, c1, r2, c2) ("group", x)
#   ("neg", x) ("pos", x) ("bin", op, a, b) ("pow", a, b) ("cat", a, b)
#   ("cmp", op, a, b) ("call", NAME, [args])


class Parser:
    def __init__(self, toks):
        self.t = toks
        self.n = len(toks)
        self.p = 0
        self.rng_made = 0
        self.rng_ok = 0

    def cur_op(self):
        if self.p < self.n:
            k, x = self.t[self.p]
            if k == "op":
                return x
        return None

    def parse(self):
        node = self.expr()
        if self.p != self.n or self.rng_made != self.rng_ok:
            raise SynErr()
        return node

    def expr(self):
        left = self.join()
        while True:
            op = self.cur_op()
            if op is not None and op in CMP_OPS:
                self.p += 1
                left = ("cmp", op, left, self.join())
            else:
                return left

    def join(self):
        left = self.addsub()
        while self.cur_op() == "&":
            self.p += 1
            left = ("cat", left, self.addsub())
        return left

    def addsub(self):
        left = self.muldiv()
        while True:
            op = self.cur_op()
            if op == "+" or op == "-":
                self.p += 1
                left = ("bin", op, left, self.muldiv())
            else:
                return left

    def muldiv(self):
        left = self.sign()
        while True:
            op = self.cur_op()
            if op == "*" or op == "/" or op == "%":
                self.p += 1
                left = ("bin", op, left, self.sign())
            else:
                return left

    def sign(self):
        op = self.cur_op()
        if op == "-":
            self.p += 1
            return ("neg", self.sign())
        if op == "+":
            self.p += 1
            return ("pos", self.sign())
        return self.power()

    def power(self):
        base = self.primary()
        if self.cur_op() == "^":
            self.p += 1
            return ("pow", base, self.sign())
        return base

    def primary(self):
        if self.p >= self.n:
            raise SynErr()
        k, x = self.t[self.p]
        if k == "num":
            self.p += 1
            return ("lit", lit_num(x))
        if k == "str":
            self.p += 1
            return ("lit", x)
        if k == "cell":
            self.p += 1
            if (
                self.cur_op() == ":"
                and self.p + 1 < self.n
                and self.t[self.p + 1][0] == "cell"
            ):
                idx2 = self.t[self.p + 1][1]
                self.p += 2
                r1, c1 = x // 1000, x % 1000
                r2, c2 = idx2 // 1000, idx2 % 1000
                self.rng_made += 1
                return ("range", min(r1, r2), min(c1, c2), max(r1, r2), max(c1, c2))
            return ("ref", x)
        if k == "id":
            self.p += 1
            if self.cur_op() == "(":
                self.p += 1
                args = []
                if self.cur_op() == ")":
                    self.p += 1
                else:
                    while True:
                        args.append(self.expr())
                        op = self.cur_op()
                        if op == ",":
                            self.p += 1
                            continue
                        if op == ")":
                            self.p += 1
                            break
                        raise SynErr()
                ar = FUNC_ARITY.get(x)
                if ar is None:
                    raise SynErr()
                lo, hi = ar
                if len(args) < lo or (hi is not None and len(args) > hi):
                    raise SynErr()
                for i, a in enumerate(args):
                    if a[0] == "range" and (
                        x in AGG_NAMES or (x == "TEXTJOIN" and i >= 1)
                    ):
                        self.rng_ok += 1
                return ("call", x, args)
            if x == "TRUE":
                return ("lit", True)
            if x == "FALSE":
                return ("lit", False)
            raise SynErr()
        if k == "op" and x == "(":
            self.p += 1
            inner = self.expr()
            if self.cur_op() != ")":
                raise SynErr()
            self.p += 1
            return ("group", inner)
        raise SynErr()


def parse_formula(s):
    return Parser(tokenize(s)).parse()


# ---------------------------------------------------------------- engine state
# content: idx -> (is_formula, payload). payload is an AST (None = syntax error)
#          for formulas, or the constant value for other cells.
# keys:    sorted idx of all non-empty cells.
# cache:   idx -> value of a cell that is evaluated and valid (None = empty).
# deps:    idx -> set of cells read while computing idx (cached cells only).
# rdeps:   idx -> set of cached cells that read idx.
# rects:   idx -> list of rectangles read as ranges (cached cells only).
# marked:  cells found to lie on a cycle.
# stack/pos: the evaluation stack and the position of each cell on it.

content = {}
keys = []
cache = {}
deps = {}
rdeps = {}
rects = {}
marked = set()
stack = []
pos = {}
ctx_deps = set()
ctx_rects = []


def invalidate(start):
    """Drop cached values of start and of every cached cell that depends on it."""
    work = [start]
    while work:
        x = work.pop()
        dl = rdeps.pop(x, None)
        if dl:
            work.extend(dl)
        if x in cache:
            del cache[x]
            marked.discard(x)
            rects.pop(x, None)
            ds = deps.pop(x, None)
            if ds:
                for d in ds:
                    s = rdeps.get(d)
                    if s is not None:
                        s.discard(x)


def compute(entry):
    is_formula, payload = entry
    if not is_formula:
        return payload
    if payload is None:
        return ERR_SYNTAX
    v = ev(payload)
    if v is None:
        return 0
    return v


def get_value(idx):
    """Value of a cell (None if empty). Records a dependency for the current cell."""
    global ctx_deps, ctx_rects
    ctx_deps.add(idx)
    v = cache.get(idx, MISSING)
    if v is not MISSING:
        return v
    p = pos.get(idx)
    if p is not None:
        # idx is on the stack: every cell from idx to the top is on a cycle.
        for j in range(p, len(stack)):
            marked.add(stack[j])
        return ERR_CYCLE
    entry = content.get(idx)
    if entry is None:
        cache[idx] = None
        return None
    marked.discard(idx)
    saved_deps = ctx_deps
    saved_rects = ctx_rects
    ctx_deps = set()
    ctx_rects = []
    pos[idx] = len(stack)
    stack.append(idx)
    v = compute(entry)
    stack.pop()
    del pos[idx]
    if idx in marked:
        v = ERR_CYCLE
    my_deps = ctx_deps
    my_rects = ctx_rects
    ctx_deps = saved_deps
    ctx_rects = saved_rects
    cache[idx] = v
    deps[idx] = my_deps
    for d in my_deps:
        s = rdeps.get(d)
        if s is None:
            rdeps[d] = {idx}
        else:
            s.add(idx)
    if my_rects:
        rects[idx] = my_rects
    return v


def top_get(idx):
    global ctx_deps, ctx_rects
    ctx_deps = set()
    ctx_rects = []
    return get_value(idx)


def range_cells(r1, c1, r2, c2):
    """Non-empty cells in the rectangle, in row-then-column order."""
    lo = bisect_left(keys, r1 * 1000)
    hi = bisect_right(keys, r2 * 1000 + 999)
    out = []
    for idx in keys[lo:hi]:
        c = idx % 1000
        if c1 <= c <= c2:
            out.append(idx)
    return out


# ---------------------------------------------------------------- evaluation


def ev(node):
    k = node[0]
    if k == "lit":
        return node[1]
    if k == "ref":
        return get_value(node[1])
    if k == "bin":
        a = ev(node[2])
        b = ev(node[3])
        if isinstance(a, Err):
            return a
        if isinstance(b, Err):
            return b
        x = to_num(a)
        if isinstance(x, Err):
            return x
        y = to_num(b)
        if isinstance(y, Err):
            return y
        return arith(node[1], x, y)
    if k == "pow":
        a = ev(node[1])
        b = ev(node[2])
        if isinstance(a, Err):
            return a
        if isinstance(b, Err):
            return b
        x = to_num(a)
        if isinstance(x, Err):
            return x
        y = to_num(b)
        if isinstance(y, Err):
            return y
        return power(x, y)
    if k == "cat":
        a = ev(node[1])
        b = ev(node[2])
        if isinstance(a, Err):
            return a
        if isinstance(b, Err):
            return b
        return text_of(a) + text_of(b)
    if k == "cmp":
        a = ev(node[2])
        b = ev(node[3])
        if isinstance(a, Err):
            return a
        if isinstance(b, Err):
            return b
        c = cmp_vals(a, b)
        op = node[1]
        if op == "=":
            return c == 0
        if op == "<>":
            return c != 0
        if op == "<":
            return c < 0
        if op == "<=":
            return c <= 0
        if op == ">":
            return c > 0
        return c >= 0
    if k == "neg":
        v = ev(node[1])
        if isinstance(v, Err):
            return v
        x = to_num(v)
        if isinstance(x, Err):
            return x
        r = -x
        return r if fits(r) else ERR_NUM
    if k == "pos":
        v = ev(node[1])
        if isinstance(v, Err):
            return v
        return to_num(v)
    if k == "group":
        return ev(node[1])
    if k == "call":
        return call(node)
    return ERR_SYNTAX


def aggregate(name, args):
    items = []  # (is_from_range_or_cell, value)
    for a in args:
        k = a[0]
        if k == "range":
            r1, c1, r2, c2 = a[1], a[2], a[3], a[4]
            ctx_rects.append((r1, c1, r2, c2))
            for idx in range_cells(r1, c1, r2, c2):
                items.append((True, get_value(idx)))
        elif k == "ref":
            items.append((True, get_value(a[1])))
        else:
            items.append((False, ev(a)))
    if name != "COUNT":
        for _, v in items:
            if isinstance(v, Err):
                return v
    nums = []
    for raw, v in items:
        if raw:
            if type(v) is int:
                nums.append(v)
        else:
            n = to_num(v)
            if isinstance(n, Err):
                if name == "COUNT":
                    continue
                return n
            nums.append(n)
    if name == "COUNT":
        return len(nums)
    if name == "SUM":
        t = sum(nums)
        return t if fits(t) else ERR_NUM
    if not nums:
        return 0
    if name == "MIN":
        return min(nums)
    return max(nums)


def textjoin(args):
    v0 = ev(args[0])
    allv = [v0]
    for a in args[1:]:
        k = a[0]
        if k == "range":
            r1, c1, r2, c2 = a[1], a[2], a[3], a[4]
            ctx_rects.append((r1, c1, r2, c2))
            for idx in range_cells(r1, c1, r2, c2):
                allv.append(get_value(idx))
        elif k == "ref":
            allv.append(get_value(a[1]))
        else:
            allv.append(ev(a))
    for v in allv:
        if isinstance(v, Err):
            return v
    sep = text_of(v0)
    return sep.join([text_of(v) for v in allv[1:] if v is not None])


def mid(args):
    a0 = ev(args[0])
    a1 = ev(args[1])
    a2 = ev(args[2])
    for v in (a0, a1, a2):
        if isinstance(v, Err):
            return v
    n1 = to_num(a1)
    if isinstance(n1, Err):
        return n1
    n2 = to_num(a2)
    if isinstance(n2, Err):
        return n2
    s = text_of(a0)
    if n1 < 1 or n2 < 0:
        return ERR_VALUE
    return s[n1 - 1 : n1 - 1 + n2]


def call(node):
    name = node[1]
    args = node[2]
    if name in AGG_NAMES:
        return aggregate(name, args)
    if name == "IF":
        c = ev(args[0])
        if isinstance(c, Err):
            return c
        t = truth(c)
        if isinstance(t, Err):
            return t
        if t:
            return ev(args[1])
        if len(args) == 3:
            return ev(args[2])
        return False
    if name == "IFERROR":
        x = ev(args[0])
        if isinstance(x, Err):
            return ev(args[1])
        return x
    if name == "AND" or name == "OR":
        want = name == "OR"
        for a in args:
            v = ev(a)
            if isinstance(v, Err):
                return v
            t = truth(v)
            if isinstance(t, Err):
                return t
            if t == want:
                return want
        return not want
    if name == "TEXTJOIN":
        return textjoin(args)
    if name == "MID":
        return mid(args)
    v = ev(args[0])
    if isinstance(v, Err):
        return v
    if name == "NOT":
        t = truth(v)
        if isinstance(t, Err):
            return t
        return not t
    if name == "ABS":
        x = to_num(v)
        if isinstance(x, Err):
            return x
        r = abs(x)
        return r if fits(r) else ERR_NUM
    if name == "LEN":
        return len(text_of(v))
    if name == "UPPER":
        return text_of(v).translate(UPPER_TBL)
    return ERR_SYNTAX


# ---------------------------------------------------------------- commands


def build_entry(text):
    if text == "":
        return None
    if text[0] == "=":
        try:
            ast = parse_formula(text[1:])
        except SynErr:
            ast = None
        return (True, ast)
    if WHOLE_RE.fullmatch(text) is not None:
        n = int_from_text(text)
        return (False, ERR_NUM if n is None else n)
    return (False, text)


def invalidate_for_change(idx):
    invalidate(idx)
    r = idx // 1000
    c = idx % 1000
    for x, rl in list(rects.items()):
        for r1, c1, r2, c2 in rl:
            if r1 <= r <= r2 and c1 <= c <= c2:
                invalidate(x)
                break


def do_set(idx, entry):
    if entry is None:
        if idx in content:
            del content[idx]
            del keys[bisect_left(keys, idx)]
    else:
        if idx not in content:
            insort(keys, idx)
        content[idx] = entry
    invalidate_for_change(idx)


def fmt(v):
    if v is None:
        return ""
    if isinstance(v, Err):
        return v.code
    t = type(v)
    if t is bool:
        return "TRUE" if v else "FALSE"
    if t is int:
        return str(v)
    return v


def run():
    data = sys.stdin.buffer.read().decode("utf-8", "surrogateescape")
    if data.startswith("﻿"):
        data = data[1:]
    out = []
    for line in data.split("\n"):
        if line.endswith("\r"):
            line = line[:-1]
        if line.startswith("SET "):
            rest = line[4:]
            sp = rest.find(" ")
            if sp < 0:
                cname = rest
                content_text = ""
            else:
                cname = rest[:sp]
                content_text = rest[sp + 1 :]
            idx = parse_cell(cname)
            if idx is None:
                continue
            do_set(idx, build_entry(content_text))
        elif line.startswith("GET "):
            idx = parse_cell(line[4:].strip())
            if idx is None:
                continue
            out.append(fmt(top_get(idx)))
        elif line.strip() == "DUMP":
            for idx in list(keys):
                out.append(cell_name(idx) + ": " + fmt(top_get(idx)))
    text = "".join(s + "\n" for s in out)
    sys.stdout.buffer.write(text.encode("utf-8", "surrogateescape"))
    sys.stdout.buffer.flush()


if __name__ == "__main__":
    sys.setrecursionlimit(200000)
    try:
        threading.stack_size(256 * 1024 * 1024)
    except (ValueError, RuntimeError):
        pass
    th = threading.Thread(target=run)
    th.start()
    th.join()
