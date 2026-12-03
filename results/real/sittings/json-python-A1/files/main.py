import re
import sys
import threading

MAX_DEPTH = 2000

if hasattr(sys, "set_int_max_str_digits"):
    sys.set_int_max_str_digits(0)


class JSONError(Exception):
    pass


MISSING = object()


class Num:
    """Exact number: value = (-1)^neg * coef * 10^exp, coef >= 0."""

    __slots__ = ("neg", "coef", "exp")

    def __init__(self, neg, coef, exp):
        self.neg = neg
        self.coef = coef
        self.exp = exp

    def canon(self):
        return format_num(self.neg, str(self.coef), self.exp)


def format_num(neg, coef_str, exp):
    """Canonical number text for (-1)^neg * int(coef_str) * 10^exp."""
    s = coef_str.lstrip("0")
    if not s:
        return "0"
    t = s.rstrip("0")
    if len(t) != len(s):
        exp += len(s) - len(t)
        s = t
    n = len(s)
    e = n + exp  # value = 0.s * 10^e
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
    return ("-" + body) if neg else body


NUM_RE = re.compile(r"-?(?:0|[1-9][0-9]*)(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?")
STR_PLAIN_RE = re.compile(r'[^"\\\x00-\x1f]*')
HEX4_RE = re.compile(r"[0-9a-fA-F]{4}")
IDX_RE = re.compile(r"0|[1-9][0-9]*")
SIMPLE_ESC = {
    '"': '"',
    "\\": "\\",
    "/": "/",
    "b": "\b",
    "f": "\f",
    "n": "\n",
    "r": "\r",
    "t": "\t",
}


def make_num(tok):
    neg = tok[0] == "-"
    if neg:
        tok = tok[1:]
    ei = max(tok.find("e"), tok.find("E"))
    if ei >= 0:
        mant = tok[:ei]
        ev = int(tok[ei + 1:])
    else:
        mant = tok
        ev = 0
    dot = mant.find(".")
    if dot >= 0:
        ip = mant[:dot]
        fp = mant[dot + 1:]
    else:
        ip = mant
        fp = ""
    coef = int(ip + fp)
    return Num(neg, coef, ev - len(fp))


class Parser:
    def __init__(self, text):
        self.s = text
        self.n = len(text)

    def ws(self, i):
        s = self.s
        n = self.n
        while i < n and s[i] == " ":
            i += 1
        return i

    def value(self, i, depth):
        s = self.s
        n = self.n
        if i >= n:
            raise JSONError()
        c = s[i]
        if c == "{":
            return self.obj(i, depth + 1)
        if c == "[":
            return self.arr(i, depth + 1)
        if c == '"':
            return self.string(i + 1)
        if c == "t" and s.startswith("true", i):
            return True, i + 4
        if c == "f" and s.startswith("false", i):
            return False, i + 5
        if c == "n" and s.startswith("null", i):
            return None, i + 4
        if c == "-" or "0" <= c <= "9":
            m = NUM_RE.match(s, i)
            if m is not None:
                tok = m.group()
                if len(tok) > 400:
                    raise JSONError()
                ei = max(tok.find("e"), tok.find("E"))
                if ei >= 0 and len(tok[ei + 1:].lstrip("+-")) > 4:
                    raise JSONError()
                return make_num(tok), m.end()
        raise JSONError()

    def string(self, i):
        """i is the position just after the opening quote."""
        s = self.s
        n = self.n
        parts = []
        while True:
            j = STR_PLAIN_RE.match(s, i).end()
            if j > i:
                parts.append(s[i:j])
                i = j
            if i >= n:
                raise JSONError()
            c = s[i]
            if c == '"':
                return "".join(parts), i + 1
            if c != "\\" or i + 1 >= n:
                raise JSONError()
            e = s[i + 1]
            if e in SIMPLE_ESC:
                parts.append(SIMPLE_ESC[e])
                i += 2
            elif e == "u":
                h = s[i + 2:i + 6]
                if len(h) != 4 or HEX4_RE.fullmatch(h) is None:
                    raise JSONError()
                code = int(h, 16)
                i += 6
                if 0xD800 <= code <= 0xDBFF and s[i:i + 2] == "\\u":
                    h2 = s[i + 2:i + 6]
                    if len(h2) == 4 and HEX4_RE.fullmatch(h2) is not None:
                        lo = int(h2, 16)
                        if 0xDC00 <= lo <= 0xDFFF:
                            code = 0x10000 + ((code - 0xD800) << 10) + (lo - 0xDC00)
                            i += 6
                parts.append(chr(code))
            else:
                raise JSONError()

    def obj(self, i, depth):
        if depth > MAX_DEPTH:
            raise JSONError()
        s = self.s
        n = self.n
        d = {}
        i = self.ws(i + 1)
        if i < n and s[i] == "}":
            return d, i + 1
        while True:
            if i >= n or s[i] != '"':
                raise JSONError()
            key, i = self.string(i + 1)
            i = self.ws(i)
            if i >= n or s[i] != ":":
                raise JSONError()
            i = self.ws(i + 1)
            val, i = self.value(i, depth)
            d[key] = val
            i = self.ws(i)
            if i >= n:
                raise JSONError()
            c = s[i]
            if c == ",":
                i = self.ws(i + 1)
            elif c == "}":
                return d, i + 1
            else:
                raise JSONError()

    def arr(self, i, depth):
        if depth > MAX_DEPTH:
            raise JSONError()
        s = self.s
        n = self.n
        lst = []
        i = self.ws(i + 1)
        if i < n and s[i] == "]":
            return lst, i + 1
        while True:
            val, i = self.value(i, depth)
            lst.append(val)
            i = self.ws(i)
            if i >= n:
                raise JSONError()
            c = s[i]
            if c == ",":
                i = self.ws(i + 1)
            elif c == "]":
                return lst, i + 1
            else:
                raise JSONError()


def parse_text(text):
    p = Parser(text)
    i = p.ws(0)
    val, i = p.value(i, 0)
    i = p.ws(i)
    if i != p.n:
        raise JSONError()
    return val


_CANON_ESC_RE = re.compile(r'["\\\x00-\x1f\ud800-\udfff]')
_CANON_ESC = {
    '"': '\\"',
    "\\": "\\\\",
    "\b": "\\b",
    "\f": "\\f",
    "\n": "\\n",
    "\r": "\\r",
    "\t": "\\t",
}


def _canon_rep(m):
    c = m.group()
    r = _CANON_ESC.get(c)
    if r is None:
        r = "\\u%04x" % ord(c)
    return r


def quote(s):
    return '"' + _CANON_ESC_RE.sub(_canon_rep, s) + '"'


def emit(v, out):
    if v is None:
        out.append("null")
    elif v is True:
        out.append("true")
    elif v is False:
        out.append("false")
    elif isinstance(v, Num):
        out.append(v.canon())
    elif isinstance(v, str):
        out.append(quote(v))
    elif isinstance(v, list):
        out.append("[")
        first = True
        for x in v:
            if first:
                first = False
            else:
                out.append(",")
            emit(x, out)
        out.append("]")
    else:
        out.append("{")
        first = True
        for k in sorted(v):
            if first:
                first = False
            else:
                out.append(",")
            out.append(quote(k))
            out.append(":")
            emit(v[k], out)
        out.append("}")


def canon(v):
    out = []
    emit(v, out)
    return "".join(out)


_PTR_ESC_RE = re.compile(r"[~/\ud800-\udfff]")


def _ptr_rep(m):
    c = m.group()
    if c == "~":
        return "~0"
    if c == "/":
        return "~1"
    return "\\u%04x" % ord(c)


def ptr_escape(name):
    return _PTR_ESC_RE.sub(_ptr_rep, name)


def unescape_token(seg):
    if "~" not in seg:
        return seg
    out = []
    i = 0
    n = len(seg)
    while i < n:
        c = seg[i]
        if c == "~":
            if i + 1 < n and seg[i + 1] == "0":
                out.append("~")
            elif i + 1 < n and seg[i + 1] == "1":
                out.append("/")
            else:
                return None
            i += 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def parse_pointer(p):
    """Returns the list of unescaped tokens, or None if the pointer is invalid."""
    if p == "":
        return []
    if p[0] != "/":
        return None
    toks = []
    for seg in p[1:].split("/"):
        t = unescape_token(seg)
        if t is None:
            return None
        toks.append(t)
    return toks


def get_part(v, toks):
    cur = v
    for t in toks:
        if isinstance(cur, dict):
            if t in cur:
                cur = cur[t]
            else:
                return MISSING
        elif isinstance(cur, list):
            if IDX_RE.fullmatch(t) is None or int(t) >= len(cur):
                return MISSING
            cur = cur[int(t)]
        else:
            return MISSING
    return cur


def merge(j, k):
    if not isinstance(k, dict):
        return k
    res = dict(j) if isinstance(j, dict) else {}
    for name, kv in k.items():
        if kv is None:
            res.pop(name, None)
        else:
            res[name] = merge(res.get(name), kv)
    return res


def scalar_equal(a, b):
    if a is None or b is None:
        return a is b
    if isinstance(a, bool) or isinstance(b, bool):
        return a is b
    if isinstance(a, Num):
        return isinstance(b, Num) and a.canon() == b.canon()
    if isinstance(a, str):
        return isinstance(b, str) and a == b
    return False


def diff(a, b, path, out):
    if isinstance(a, dict) and isinstance(b, dict):
        for name in sorted(set(a) | set(b)):
            p = path + "/" + ptr_escape(name)
            if name not in b:
                out.append("-" + p)
            elif name not in a:
                out.append("+" + p)
            else:
                diff(a[name], b[name], p, out)
    elif isinstance(a, list) and isinstance(b, list):
        for i in range(max(len(a), len(b))):
            p = path + "/" + str(i)
            if i >= len(b):
                out.append("-" + p)
            elif i >= len(a):
                out.append("+" + p)
            else:
                diff(a[i], b[i], p, out)
    elif not scalar_equal(a, b):
        out.append("*" + path)


def sum_all(v):
    coefs = {}
    stack = [v]
    while stack:
        x = stack.pop()
        if isinstance(x, Num):
            if x.coef:
                c = -x.coef if x.neg else x.coef
                coefs[x.exp] = coefs.get(x.exp, 0) + c
        elif isinstance(x, list):
            stack.extend(x)
        elif isinstance(x, dict):
            stack.extend(x.values())
    exps = sorted((e for e, c in coefs.items() if c != 0), reverse=True)
    if not exps:
        return "0"
    # Horner evaluation of sum(coefs[e] * 10^e) with exponents descending.
    acc = coefs[exps[0]]
    cur = exps[0]
    for e in exps[1:]:
        acc = acc * 10 ** (cur - e) + coefs[e]
        cur = e
    return format_num(acc < 0, str(abs(acc)), cur)


def run(data):
    out = []
    for raw in data.split("\n"):
        if raw.endswith("\r"):
            raw = raw[:-1]
        if raw.strip(" ") == "":
            continue
        parts = raw.split("\t")

        def field(k):
            return parts[k] if k < len(parts) else ""

        cmd = parts[0].strip(" ")
        try:
            if cmd == "CANON":
                out.append(canon(parse_text(field(1))))
            elif cmd == "GET":
                p = field(1).strip(" ")
                v = parse_text(field(2))
                toks = parse_pointer(p)
                res = MISSING if toks is None else get_part(v, toks)
                out.append("NONE" if res is MISSING else canon(res))
            elif cmd == "MERGE":
                j = parse_text(field(1))
                k = parse_text(field(2))
                out.append(canon(merge(j, k)))
            elif cmd == "DIFF":
                j = parse_text(field(1))
                k = parse_text(field(2))
                lines = []
                diff(j, k, "", lines)
                if lines:
                    out.extend(lines)
                else:
                    out.append("SAME")
            elif cmd == "SUM":
                out.append(sum_all(parse_text(field(1))))
        except JSONError:
            out.append("ERROR")
    return out


def main():
    data = sys.stdin.buffer.read().decode("utf-8")
    out = run(data)
    if out:
        sys.stdout.buffer.write(("\n".join(out) + "\n").encode("utf-8"))
    sys.stdout.buffer.flush()


if __name__ == "__main__":
    sys.setrecursionlimit(100000)
    try:
        threading.stack_size(256 * 1024 * 1024)
    except (ValueError, RuntimeError):
        pass
    t = threading.Thread(target=main)
    t.start()
    t.join()
