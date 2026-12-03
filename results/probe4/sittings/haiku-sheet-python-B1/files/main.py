import re
import sys
import threading
from bisect import bisect_left, insort


class Err:
    __slots__ = ("code",)

    def __init__(self, code):
        self.code = code


E_NUM = Err("#NUM!")
E_VALUE = Err("#VALUE!")
E_DIV0 = Err("#DIV/0!")
E_CYCLE = Err("#CYCLE!")
E_SYNTAX = Err("#SYNTAX!")

INT_MIN = -(1 << 63)
INT_MAX = (1 << 63) - 1

WHOLE_RE = re.compile(r"-?[0-9]+")
CELL_RE = re.compile(r"([A-Z]{1,2})([1-9][0-9]{0,2})")
UPPER_TABLE = {ord(c): ord(c) - 32 for c in "abcdefghijklmnopqrstuvwxyz"}

# name -> (min args, max args or None, first argument index that may be a range or None)
ARITY = {
    "SUM": (1, None, 0),
    "MIN": (1, None, 0),
    "MAX": (1, None, 0),
    "COUNT": (1, None, 0),
    "IF": (2, 3, None),
    "IFERROR": (2, 2, None),
    "AND": (1, None, None),
    "OR": (1, None, None),
    "NOT": (1, 1, None),
    "ABS": (1, 1, None),
    "LEN": (1, 1, None),
    "UPPER": (1, 1, None),
    "MID": (3, 3, None),
    "TEXTJOIN": (2, None, 1),
}


class ParseError(Exception):
    pass


MISSING = object()  # sentinel: value not cached yet


def checked(n):
    if INT_MIN <= n <= INT_MAX:
        return n
    return E_NUM


def parse_whole(s):
    """s has the form -?[0-9]+ (sign optional). Returns int or #NUM!."""
    neg = s.startswith("-")
    digits = (s[1:] if neg else s).lstrip("0")
    if digits == "":
        return 0
    if len(digits) > 19:
        return E_NUM
    n = int(digits)
    return checked(-n if neg else n)


def cell_key(name):
    m = CELL_RE.fullmatch(name)
    if m is None:
        return None
    col = 0
    for ch in m.group(1):
        col = col * 26 + (ord(ch) - 64)
    return (int(m.group(2)), col)  # (row, column) so that sorting gives DUMP order


def cell_name(key):
    row, col = key
    letters = []
    while col > 0:
        col, r = divmod(col - 1, 26)
        letters.append(chr(65 + r))
    return "".join(reversed(letters)) + str(row)


# ---------------------------------------------------------------- conversions

def to_number(v):
    t = type(v)
    if t is int:
        return v
    if v is None:
        return 0
    if t is bool:
        return 1 if v else 0
    if t is str:
        if WHOLE_RE.fullmatch(v):
            return parse_whole(v)
        return E_VALUE
    return v  # an Err


def to_text(v):
    t = type(v)
    if t is str:
        return v
    if t is int:
        return str(v)
    if v is None:
        return ""
    if t is bool:
        return "TRUE" if v else "FALSE"
    return v  # an Err (callers check first)


def to_truth(v):
    t = type(v)
    if t is bool:
        return v
    if t is int:
        return v != 0
    if v is None:
        return False
    if t is str:
        return E_VALUE
    return v  # an Err


def _rank(v):
    t = type(v)
    if t is bool:
        return 2
    if t is int:
        return 0
    return 1


def _default_like(v):
    t = type(v)
    if t is bool:
        return False
    if t is int:
        return 0
    return ""


def compare(a, b):
    """Both values are non-error. Returns -1, 0 or 1."""
    if a is None:
        if b is None:
            return 0
        a = _default_like(b)
    elif b is None:
        b = _default_like(a)
    ra = _rank(a)
    rb = _rank(b)
    if ra != rb:
        return -1 if ra < rb else 1
    return (a > b) - (a < b)


CMP_TESTS = {
    "=": lambda c: c == 0,
    "<>": lambda c: c != 0,
    "<": lambda c: c < 0,
    "<=": lambda c: c <= 0,
    ">": lambda c: c > 0,
    ">=": lambda c: c >= 0,
}


def power(a, b):
    if b < 0:
        return E_NUM
    if b == 0:
        return 1
    if a == 0:
        return 0
    if a == 1:
        return 1
    if a == -1:
        return 1 if b % 2 == 0 else -1
    if b >= 64:
        return E_NUM
    return checked(a ** b)


def fmt(v):
    if v is None:
        return ""
    t = type(v)
    if t is str:
        return v
    if t is int:
        return str(v)
    if t is bool:
        return "TRUE" if v else "FALSE"
    return v.code


# ---------------------------------------------------------------- tokenizer

def tokenize(s):
    toks = []
    i = 0
    n = len(s)
    while i < n:
        c = s[i]
        if c == " ":
            i += 1
        elif c == '"':
            j = i + 1
            buf = []
            while True:
                if j >= n:
                    raise ParseError("unterminated string")
                if s[j] == '"':
                    if j + 1 < n and s[j + 1] == '"':
                        buf.append('"')
                        j += 2
                    else:
                        j += 1
                        break
                else:
                    buf.append(s[j])
                    j += 1
            toks.append(("str", "".join(buf)))
            i = j
        elif "0" <= c <= "9":
            j = i
            while j < n and "0" <= s[j] <= "9":
                j += 1
            toks.append(("num", parse_whole(s[i:j])))
            i = j
        elif ("a" <= c <= "z") or ("A" <= c <= "Z"):
            j = i
            while j < n and (("a" <= s[j] <= "z") or ("A" <= s[j] <= "Z") or ("0" <= s[j] <= "9")):
                j += 1
            toks.append(("id", s[i:j]))
            i = j
        else:
            two = s[i:i + 2]
            if two in ("<>", "<=", ">="):
                toks.append(("op", two))
                i += 2
            elif c in "+-*/%^&=<>(),:":
                toks.append(("op", c))
                i += 1
            else:
                raise ParseError("bad character")
    toks.append(("end", ""))
    return toks


# ---------------------------------------------------------------- parser
# AST nodes are tuples:
#   ("lit", value) ("ref", key) ("range", (r1, c1, r2, c2)) ("grp", node)
#   ("neg", node) ("pos", node) ("bin", op, left, right) ("func", NAME, args)

class Parser:
    def __init__(self, toks):
        self.t = toks
        self.p = 0

    def is_op(self, v):
        tk = self.t[self.p]
        return tk[0] == "op" and tk[1] == v

    def parse(self):
        node = self.comparison()
        if self.t[self.p][0] != "end":
            raise ParseError("trailing tokens")
        return node

    def comparison(self):
        left = self.concat()
        while True:
            tk = self.t[self.p]
            if tk[0] == "op" and tk[1] in ("=", "<>", "<", "<=", ">", ">="):
                self.p += 1
                left = ("bin", tk[1], left, self.concat())
            else:
                return left

    def concat(self):
        left = self.sumexpr()
        while self.is_op("&"):
            self.p += 1
            left = ("bin", "&", left, self.sumexpr())
        return left

    def sumexpr(self):
        left = self.product()
        while self.is_op("+") or self.is_op("-"):
            op = self.t[self.p][1]
            self.p += 1
            left = ("bin", op, left, self.product())
        return left

    def product(self):
        left = self.unary()
        while self.is_op("*") or self.is_op("/") or self.is_op("%"):
            op = self.t[self.p][1]
            self.p += 1
            left = ("bin", op, left, self.unary())
        return left

    def unary(self):
        if self.is_op("-") or self.is_op("+"):
            op = self.t[self.p][1]
            self.p += 1
            return ("neg" if op == "-" else "pos", self.unary())
        return self.power()

    def power(self):
        base = self.primary()
        if self.is_op("^"):
            self.p += 1
            return ("bin", "^", base, self.signed())
        return base

    def signed(self):
        # right operand of ^: a sign may come in front of a power
        if self.is_op("-") or self.is_op("+"):
            op = self.t[self.p][1]
            self.p += 1
            return ("neg" if op == "-" else "pos", self.signed())
        return self.power()

    def primary(self):
        kind, val = self.t[self.p]
        if kind == "num" or kind == "str":
            self.p += 1
            return ("lit", val)
        if kind == "op" and val == "(":
            self.p += 1
            e = self.comparison()
            if not self.is_op(")"):
                raise ParseError("expected )")
            self.p += 1
            return ("grp", e)
        if kind == "id":
            nxt = self.t[self.p + 1]
            if nxt[0] == "op" and nxt[1] == "(":
                up = val.upper()
                if up not in ARITY:
                    raise ParseError("unknown function")
                self.p += 2
                return ("func", up, self.arguments(up))
            self.p += 1
            up = val.upper()
            if up == "TRUE":
                return ("lit", True)
            if up == "FALSE":
                return ("lit", False)
            key = cell_key(val)
            if key is not None:
                return ("ref", key)
            raise ParseError("bad name")
        raise ParseError("unexpected token")

    def arguments(self, name):
        mn, mx, rng_from = ARITY[name]
        t = self.t
        args = []
        if self.is_op(")"):
            self.p += 1
        else:
            while True:
                p = self.p
                idx = len(args)
                if (
                    rng_from is not None
                    and idx >= rng_from
                    and t[p][0] == "id"
                    and t[p + 1] == ("op", ":")
                    and t[p + 2][0] == "id"
                    and cell_key(t[p][1]) is not None
                    and cell_key(t[p + 2][1]) is not None
                    and t[p + 3][0] == "op"
                    and t[p + 3][1] in (",", ")")
                ):
                    k1 = cell_key(t[p][1])
                    k2 = cell_key(t[p + 2][1])
                    r1, r2 = sorted((k1[0], k2[0]))
                    c1, c2 = sorted((k1[1], k2[1]))
                    args.append(("range", (r1, c1, r2, c2)))
                    self.p += 3
                else:
                    args.append(self.comparison())
                if self.is_op(","):
                    self.p += 1
                elif self.is_op(")"):
                    self.p += 1
                    break
                else:
                    raise ParseError("bad argument list")
        n = len(args)
        if n < mn or (mx is not None and n > mx):
            raise ParseError("wrong number of arguments")
        return args


def parse_formula(text):
    return Parser(tokenize(text)).parse()


# ---------------------------------------------------------------- functions

def gather(sh, args):
    """Evaluate every argument. Returns list of (is_ref, values).
    is_ref is True for a range or a bare cell name (values are cell values),
    False for any other argument (single value)."""
    items = []
    for a in args:
        k = a[0]
        if k == "range":
            items.append((True, sh.range_values(a[1])))
        elif k == "ref":
            items.append((True, [sh.eval_cell(a[1])]))
        else:
            items.append((False, [sh.ev(a)]))
    return items


def first_error(items):
    for _, vals in items:
        for v in vals:
            if type(v) is Err:
                return v
    return None


def f_sum(sh, args):
    items = gather(sh, args)
    e = first_error(items)
    if e is not None:
        return e
    total = 0
    for is_ref, vals in items:
        if is_ref:
            for v in vals:
                if type(v) is int:
                    total += v
        else:
            n = to_number(vals[0])
            if type(n) is Err:
                return n
            total += n
    return checked(total)


def f_minmax(sh, args, want_max):
    items = gather(sh, args)
    e = first_error(items)
    if e is not None:
        return e
    nums = []
    for is_ref, vals in items:
        if is_ref:
            nums.extend(v for v in vals if type(v) is int)
        else:
            n = to_number(vals[0])
            if type(n) is Err:
                return n
            nums.append(n)
    if not nums:
        return 0
    return max(nums) if want_max else min(nums)


def f_min(sh, args):
    return f_minmax(sh, args, False)


def f_max(sh, args):
    return f_minmax(sh, args, True)


def f_count(sh, args):
    items = gather(sh, args)
    cnt = 0
    for is_ref, vals in items:
        if is_ref:
            for v in vals:
                if type(v) is int:
                    cnt += 1
        else:
            if type(to_number(vals[0])) is int:
                cnt += 1
    return cnt


def f_textjoin(sh, args):
    sep = sh.ev(args[0])
    items = gather(sh, args[1:])
    if type(sep) is Err:
        return sep
    e = first_error(items)
    if e is not None:
        return e
    parts = []
    for _, vals in items:
        for v in vals:
            if v is not None:
                parts.append(to_text(v))
    return to_text(sep).join(parts)


def f_if(sh, args):
    t = to_truth(sh.ev(args[0]))
    if type(t) is Err:
        return t
    if t:
        return sh.ev(args[1])
    if len(args) == 3:
        return sh.ev(args[2])
    return False


def f_iferror(sh, args):
    x = sh.ev(args[0])
    if type(x) is Err:
        return sh.ev(args[1])
    return x


def f_and(sh, args):
    for a in args:
        t = to_truth(sh.ev(a))
        if type(t) is Err:
            return t
        if not t:
            return False
    return True


def f_or(sh, args):
    for a in args:
        t = to_truth(sh.ev(a))
        if type(t) is Err:
            return t
        if t:
            return True
    return False


def f_not(sh, args):
    t = to_truth(sh.ev(args[0]))
    if type(t) is Err:
        return t
    return not t


def f_abs(sh, args):
    n = to_number(sh.ev(args[0]))
    if type(n) is Err:
        return n
    return checked(abs(n))


def f_len(sh, args):
    v = sh.ev(args[0])
    if type(v) is Err:
        return v
    return len(to_text(v))


def f_upper(sh, args):
    v = sh.ev(args[0])
    if type(v) is Err:
        return v
    return to_text(v).translate(UPPER_TABLE)


def f_mid(sh, args):
    vals = [sh.ev(a) for a in args]
    for v in vals:
        if type(v) is Err:
            return v
    text = to_text(vals[0])
    start = to_number(vals[1])
    if type(start) is Err:
        return start
    count = to_number(vals[2])
    if type(count) is Err:
        return count
    if start < 1 or count < 0:
        return E_VALUE
    return text[start - 1:start - 1 + count]


FUNC_IMPL = {
    "SUM": f_sum,
    "MIN": f_min,
    "MAX": f_max,
    "COUNT": f_count,
    "IF": f_if,
    "IFERROR": f_iferror,
    "AND": f_and,
    "OR": f_or,
    "NOT": f_not,
    "ABS": f_abs,
    "LEN": f_len,
    "UPPER": f_upper,
    "MID": f_mid,
    "TEXTJOIN": f_textjoin,
}


# ---------------------------------------------------------------- sheet

class Sheet:
    def __init__(self):
        self.cells = {}      # key -> (is_formula, ast or constant value)
        self.keys = []       # sorted list of keys of non-empty cells
        self.cache = {}      # key -> value, valid until the next SET
        self.in_prog = {}    # key -> index in stack, for cells being evaluated
        self.stack = []
        # Stack positions that lie on a detected cycle, as disjoint (lo, hi) intervals
        # in increasing order. Only the last interval can contain the top of the stack.
        self.cycles = []

    def set_cell(self, key, content):
        if content == "":
            if key in self.cells:
                del self.cells[key]
                del self.keys[bisect_left(self.keys, key)]
        else:
            if content.startswith("="):
                try:
                    entry = (True, parse_formula(content[1:]))
                except ParseError:
                    entry = (False, E_SYNTAX)
            elif WHOLE_RE.fullmatch(content):
                entry = (False, parse_whole(content))
            else:
                entry = (False, content)
            if key not in self.cells:
                insort(self.keys, key)
            self.cells[key] = entry
        self.cache = {}

    def eval_cell(self, key):
        cache = self.cache
        if key in cache:
            return cache[key]
        in_prog = self.in_prog
        stack = self.stack
        if key in in_prog:
            # The stack from this cell up to the top is a cycle: mark it.
            s = in_prog[key]
            t = len(stack) - 1
            iv = self.cycles
            lo = s
            while iv and iv[-1][1] >= s:
                if iv[-1][0] < lo:
                    lo = iv[-1][0]
                iv.pop()
            iv.append((lo, t))
            return E_CYCLE
        entry = self.cells.get(key)
        if entry is None:
            return None
        is_formula, data = entry
        if not is_formula:
            cache[key] = data
            return data
        idx = len(stack)
        in_prog[key] = idx
        stack.append(key)
        v = self.ev(data)
        stack.pop()
        del in_prog[key]
        iv = self.cycles
        if iv and iv[-1][1] == idx:
            # This cell lies on a cycle, so its value is #CYCLE! whatever it computed.
            v = E_CYCLE
            lo, _ = iv.pop()
            if lo < idx:
                iv.append((lo, idx - 1))
        elif v is None:
            v = 0
        cache[key] = v
        return v

    def range_values(self, rect):
        """Values of the non-empty cells in the rectangle, by row then column."""
        r1, c1, r2, c2 = rect
        keys = self.keys
        lo = bisect_left(keys, (r1, 0))
        hi = bisect_left(keys, (r2 + 1, 0))
        cells = self.cells
        cache = self.cache
        evalc = self.eval_cell
        out = []
        if (r2 - r1 + 1) * (c2 - c1 + 1) <= hi - lo:
            for r in range(r1, r2 + 1):
                for c in range(c1, c2 + 1):
                    key = (r, c)
                    if key in cells:
                        v = cache.get(key, MISSING)
                        out.append(v if v is not MISSING else evalc(key))
        else:
            for key in keys[lo:hi]:
                if c1 <= key[1] <= c2:
                    v = cache.get(key, MISSING)
                    out.append(v if v is not MISSING else evalc(key))
        return out

    def ev(self, n):
        tag = n[0]
        if tag == "ref":
            return self.eval_cell(n[1])
        if tag == "lit":
            return n[1]
        if tag == "bin":
            return self.binop(n[1], n[2], n[3])
        if tag == "func":
            return FUNC_IMPL[n[1]](self, n[2])
        if tag == "grp":
            return self.ev(n[1])
        if tag == "neg":
            v = to_number(self.ev(n[1]))
            return v if type(v) is Err else checked(-v)
        if tag == "pos":
            return to_number(self.ev(n[1]))
        raise RuntimeError("bad node")

    def binop(self, op, a, b):
        x = self.ev(a)
        y = self.ev(b)
        if type(x) is Err:
            return x
        if type(y) is Err:
            return y
        if op == "&":
            return to_text(x) + to_text(y)
        if op in CMP_TESTS:
            return CMP_TESTS[op](compare(x, y))
        p = to_number(x)
        if type(p) is Err:
            return p
        q = to_number(y)
        if type(q) is Err:
            return q
        if op == "+":
            return checked(p + q)
        if op == "-":
            return checked(p - q)
        if op == "*":
            return checked(p * q)
        if op == "/":
            if q == 0:
                return E_DIV0
            return checked(p // q)
        if op == "%":
            if q == 0:
                return E_DIV0
            return p % q
        return power(p, q)  # "^"


# ---------------------------------------------------------------- driver

def run(raw):
    text = raw.decode("utf-8", errors="surrogateescape")
    if text.startswith("﻿"):
        text = text[1:]
    sh = Sheet()
    out = []
    for line in text.split("\n"):
        if line.endswith("\r"):
            line = line[:-1]
        cmd = line.split(" ", 1)[0]
        if cmd == "SET":
            rest = line[4:]
            sp = rest.find(" ")
            if sp < 0:
                name, content = rest, ""
            else:
                name, content = rest[:sp], rest[sp + 1:]
            key = cell_key(name)
            if key is not None:
                sh.set_cell(key, content)
        elif cmd == "GET":
            key = cell_key(line[3:].strip(" "))
            v = sh.eval_cell(key) if key is not None else None
            out.append(fmt(v) + "\n")
        elif cmd == "DUMP":
            for key in list(sh.keys):
                v = sh.eval_cell(key)
                if v is not None:
                    out.append(cell_name(key) + ": " + fmt(v) + "\n")
    return "".join(out)


def main():
    raw = sys.stdin.buffer.read()
    result = {}

    def target():
        result["out"] = run(raw)

    sys.setrecursionlimit(1000000)
    threading.stack_size(512 * 1024 * 1024)
    t = threading.Thread(target=target)
    t.start()
    t.join()
    sys.stdout.buffer.write(result.get("out", "").encode("utf-8", errors="surrogateescape"))
    sys.stdout.flush()


if __name__ == "__main__":
    main()
