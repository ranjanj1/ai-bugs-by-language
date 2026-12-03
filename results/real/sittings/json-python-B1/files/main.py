import re
import sys

try:
    sys.set_int_max_str_digits(0)
except AttributeError:
    pass

sys.setrecursionlimit(20000)

MAX_DEPTH = 2000
MAX_NUM_CHARS = 400
MAX_EXP_DIGITS = 4


class JErr(Exception):
    pass


class JNum:
    """Exact number: value = (-1)^neg * M * 10^E, M >= 0 integer."""
    __slots__ = ("neg", "M", "E", "c")

    def __init__(self, neg, M, E):
        self.neg = neg
        self.M = M
        self.E = E
        self.c = None

    def canon(self):
        if self.c is None:
            self.c = canon_num(self.neg, self.M, self.E)
        return self.c


def canon_num(neg, M, E):
    if M == 0:
        return "0"
    s = str(M)
    t = s.rstrip("0")
    E += len(s) - len(t)
    s = t
    n = len(s)
    e = E + n  # value = 0.s * 10^e
    if -5 <= e <= 21:
        if e <= 0:
            body = "0." + "0" * (-e) + s
        elif e >= n:
            body = s + "0" * (e - n)
        else:
            body = s[:e] + "." + s[e:]
    else:
        x = e - 1
        body = s[0]
        if n > 1:
            body += "." + s[1:]
        body += "e" + ("+" if x >= 0 else "-") + str(abs(x))
    return "-" + body if neg else body


# ---------------------------------------------------------------- parsing

STR_RUN = re.compile(r'[^"\\\x00-\x1f]*')
NUM_RE = re.compile(r'(-?)(0|[1-9][0-9]*)(?:\.([0-9]+))?(?:[eE]([+-]?)([0-9]+))?')
HEX4 = re.compile(r'[0-9A-Fa-f]{4}')
SIMPLE_ESC = {'"': '"', '\\': '\\', '/': '/', 'b': '\b', 'f': '\f',
              'n': '\n', 'r': '\r', 't': '\t'}


class Parser:
    def __init__(self, s):
        self.s = s
        self.n = len(s)

    def ws(self, i):
        s = self.s
        n = self.n
        while i < n and s[i] == " ":
            i += 1
        return i

    def hex4(self, i):
        sub = self.s[i:i + 4]
        if len(sub) == 4 and HEX4.fullmatch(sub):
            return int(sub, 16)
        return None

    def value(self, i, depth):
        if i >= self.n:
            raise JErr()
        s = self.s
        c = s[i]
        if c == "{":
            return self.obj(i + 1, depth + 1)
        if c == "[":
            return self.arr(i + 1, depth + 1)
        if c == '"':
            return self.string(i + 1)
        if c == "t" and s.startswith("true", i):
            return True, i + 4
        if c == "f" and s.startswith("false", i):
            return False, i + 5
        if c == "n" and s.startswith("null", i):
            return None, i + 4
        if c == "-" or "0" <= c <= "9":
            return self.number(i)
        raise JErr()

    def obj(self, i, depth):
        if depth > MAX_DEPTH:
            raise JErr()
        s = self.s
        d = {}
        i = self.ws(i)
        if i < self.n and s[i] == "}":
            return d, i + 1
        while True:
            if i >= self.n or s[i] != '"':
                raise JErr()
            key, i = self.string(i + 1)
            i = self.ws(i)
            if i >= self.n or s[i] != ":":
                raise JErr()
            i = self.ws(i + 1)
            val, i = self.value(i, depth)
            d[key] = val  # last duplicate wins
            i = self.ws(i)
            if i >= self.n:
                raise JErr()
            if s[i] == ",":
                i = self.ws(i + 1)
            elif s[i] == "}":
                return d, i + 1
            else:
                raise JErr()

    def arr(self, i, depth):
        if depth > MAX_DEPTH:
            raise JErr()
        s = self.s
        lst = []
        i = self.ws(i)
        if i < self.n and s[i] == "]":
            return lst, i + 1
        while True:
            val, i = self.value(i, depth)
            lst.append(val)
            i = self.ws(i)
            if i >= self.n:
                raise JErr()
            if s[i] == ",":
                i = self.ws(i + 1)
            elif s[i] == "]":
                return lst, i + 1
            else:
                raise JErr()

    def string(self, i):
        # i is just after the opening quote
        s = self.s
        n = self.n
        parts = []
        while True:
            m = STR_RUN.match(s, i)
            if m.end() > i:
                parts.append(m.group())
                i = m.end()
            if i >= n:
                raise JErr()
            c = s[i]
            if c == '"':
                return "".join(parts), i + 1
            if c != "\\":
                raise JErr()  # control character
            i += 1
            if i >= n:
                raise JErr()
            e = s[i]
            if e in SIMPLE_ESC:
                parts.append(SIMPLE_ESC[e])
                i += 1
            elif e == "u":
                cp = self.hex4(i + 1)
                if cp is None:
                    raise JErr()
                i += 5
                if 0xD800 <= cp <= 0xDBFF and s.startswith("\\u", i):
                    lo = self.hex4(i + 2)
                    if lo is not None and 0xDC00 <= lo <= 0xDFFF:
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00)
                        i += 6
                parts.append(chr(cp))
            else:
                raise JErr()

    def number(self, i):
        m = NUM_RE.match(self.s, i)
        if m is None:
            raise JErr()
        if m.end() - i > MAX_NUM_CHARS:
            raise JErr()
        sign, ip, fp, esign, edig = m.groups()
        if edig is not None and len(edig) > MAX_EXP_DIGITS:
            raise JErr()
        fp = fp or ""
        ex = int(edig) if edig else 0
        if esign == "-":
            ex = -ex
        M = int(ip + fp)
        E = ex - len(fp)
        return JNum(sign == "-", M, E), m.end()


def parse_json(s):
    p = Parser(s)
    i = p.ws(0)
    v, i = p.value(i, 0)
    i = p.ws(i)
    if i != p.n:
        raise JErr()
    return v


# ---------------------------------------------------------------- output

STR_TABLE = {}
for _c in range(0x20):
    STR_TABLE[_c] = "\\u%04x" % _c
STR_TABLE.update({0x22: '\\"', 0x5C: "\\\\", 0x08: "\\b", 0x0C: "\\f",
                  0x0A: "\\n", 0x0D: "\\r", 0x09: "\\t"})
for _c in range(0xD800, 0xE000):
    STR_TABLE[_c] = "\\u%04x" % _c
SURR_TABLE = {_c: "\\u%04x" % _c for _c in range(0xD800, 0xE000)}


def emit(v, out):
    if v is None:
        out.append("null")
    elif v is True:
        out.append("true")
    elif v is False:
        out.append("false")
    elif isinstance(v, JNum):
        out.append(v.canon())
    elif isinstance(v, str):
        out.append('"')
        out.append(v.translate(STR_TABLE))
        out.append('"')
    elif isinstance(v, list):
        out.append("[")
        first = True
        for x in v:
            if not first:
                out.append(",")
            first = False
            emit(x, out)
        out.append("]")
    else:
        out.append("{")
        first = True
        for k in sorted(v):
            if not first:
                out.append(",")
            first = False
            out.append('"')
            out.append(k.translate(STR_TABLE))
            out.append('":')
            emit(v[k], out)
        out.append("}")


def canon(v):
    out = []
    emit(v, out)
    return "".join(out)


# ---------------------------------------------------------------- merge

def merge(target, patch):
    if not isinstance(patch, dict):
        return patch
    if not isinstance(target, dict):
        target = {}
    for k, v in patch.items():
        if v is None:
            target.pop(k, None)
        else:
            target[k] = merge(target.get(k), v)
    return target


# ---------------------------------------------------------------- diff

def ptr_escape(name):
    return name.replace("~", "~0").replace("/", "~1").translate(SURR_TABLE)


def scalar_equal(a, b):
    if a is None or b is None:
        return a is None and b is None
    if isinstance(a, bool) or isinstance(b, bool):
        return a is b
    if isinstance(a, JNum):
        return isinstance(b, JNum) and a.canon() == b.canon()
    if isinstance(a, str):
        return isinstance(b, str) and a == b
    return False


def diff(a, b, ptr, out):
    if isinstance(a, dict) and isinstance(b, dict):
        for k in sorted(set(a) | set(b)):
            p = ptr + "/" + ptr_escape(k)
            if k not in b:
                out.append("-" + p)
            elif k not in a:
                out.append("+" + p)
            else:
                diff(a[k], b[k], p, out)
    elif isinstance(a, list) and isinstance(b, list):
        for i in range(max(len(a), len(b))):
            p = ptr + "/" + str(i)
            if i >= len(b):
                out.append("-" + p)
            elif i >= len(a):
                out.append("+" + p)
            else:
                diff(a[i], b[i], p, out)
    elif not scalar_equal(a, b):
        out.append("*" + ptr)


# ---------------------------------------------------------------- pointers

INDEX_RE = re.compile(r"0|[1-9][0-9]*")
MISSING = object()


def parse_pointer(p):
    """Return list of unescaped names, or None if the pointer is invalid."""
    if p == "":
        return []
    if p[0] != "/":
        return None
    names = []
    for seg in p[1:].split("/"):
        buf = []
        i = 0
        while i < len(seg):
            c = seg[i]
            if c == "~":
                if i + 1 < len(seg) and seg[i + 1] == "0":
                    buf.append("~")
                elif i + 1 < len(seg) and seg[i + 1] == "1":
                    buf.append("/")
                else:
                    return None
                i += 2
            else:
                buf.append(c)
                i += 1
        names.append("".join(buf))
    return names


def get_part(j, names):
    cur = j
    for nm in names:
        if isinstance(cur, dict):
            if nm not in cur:
                return MISSING
            cur = cur[nm]
        elif isinstance(cur, list):
            if INDEX_RE.fullmatch(nm) is None:
                return MISSING
            idx = int(nm)
            if idx >= len(cur):
                return MISSING
            cur = cur[idx]
        else:
            return MISSING
    return cur


# ---------------------------------------------------------------- sum

def sum_all(v):
    nums = []
    stack = [v]
    while stack:
        x = stack.pop()
        if isinstance(x, JNum):
            if x.M:
                nums.append(x)
        elif isinstance(x, list):
            stack.extend(x)
        elif isinstance(x, dict):
            stack.extend(x.values())
    if not nums:
        return "0"
    emin = min(x.E for x in nums)
    by_exp = {}
    for x in nums:
        t = x.M if not x.neg else -x.M
        by_exp[x.E] = by_exp.get(x.E, 0) + t
    # total = sum of S_E * 10^(E - emin); walk exponents upwards, keeping
    # the power of ten incrementally instead of recomputing it each time.
    total = 0
    p = 1
    prev = emin
    for E in sorted(by_exp):
        if E != prev:
            p *= 10 ** (E - prev)
            prev = E
        S = by_exp[E]
        if S:
            total += S * p
    return canon_num(total < 0, abs(total), emin)


# ---------------------------------------------------------------- commands

def run(line):
    f = line.split("\t")
    cmd = f[0]
    args = f[1:]

    def arg(i):
        return args[i] if i < len(args) else ""

    try:
        if cmd == "CANON":
            return canon(parse_json(arg(0)))
        if cmd == "GET":
            j = parse_json(arg(1))
            names = parse_pointer(arg(0))
            if names is None:
                return "NONE"
            r = get_part(j, names)
            if r is MISSING:
                return "NONE"
            return canon(r)
        if cmd == "MERGE":
            j = parse_json(arg(0))
            k = parse_json(arg(1))
            return canon(merge(j, k))
        if cmd == "DIFF":
            j = parse_json(arg(0))
            k = parse_json(arg(1))
            out = []
            diff(j, k, "", out)
            return "\n".join(out) if out else "SAME"
        if cmd == "SUM":
            return sum_all(parse_json(arg(0)))
    except JErr:
        return "ERROR"
    return "ERROR"


def main():
    data = sys.stdin.buffer.read().decode("utf-8")
    out = []
    for line in data.split("\n"):
        if line.endswith("\r"):
            line = line[:-1]
        if line == "":
            continue
        out.append(run(line))
    if out:
        sys.stdout.buffer.write(("\n".join(out) + "\n").encode("utf-8"))


if __name__ == "__main__":
    main()
