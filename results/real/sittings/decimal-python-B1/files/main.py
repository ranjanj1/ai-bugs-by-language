#!/usr/bin/env python3
"""A calculator with decimal numbers (coefficient x 10^exponent).

Reads commands from standard input, writes results to standard output.
Standard library only.
"""

import math
import re
import sys

try:
    sys.set_int_max_str_digits(0)
except AttributeError:  # Python without the int/str digit limit
    pass
sys.setrecursionlimit(100000)

FIN, INF, NAN = 0, 1, 2
MODES = ('UP', 'DOWN', 'CEILING', 'FLOOR', 'HALF_UP', 'HALF_DOWN', 'HALF_EVEN')
LOG10_2 = 0.30102999566398120
LOG10_5 = 0.69897000433601880


class State:
    prec = 28
    mode = 'HALF_EVEN'


class ParseError(Exception):
    pass


class Dec:
    """A number: kind FIN (sign, coef, exp), INF (sign) or NAN."""
    __slots__ = ('kind', 'sign', 'coef', 'exp')

    def __init__(self, kind, sign, coef, exp):
        self.kind = kind
        self.sign = sign      # 0 = positive, 1 = negative
        self.coef = coef      # non-negative integer
        self.exp = exp


NAN_V = Dec(NAN, 0, 0, 0)
VARS = {}
_p10 = {}


def pow10(k):
    v = _p10.get(k)
    if v is None:
        if len(_p10) > 3000:
            _p10.clear()
        v = 10 ** k
        _p10[k] = v
    return v


def ndigits(c):
    """Number of decimal digits of a non-negative integer (0 has 1)."""
    if c < 10:
        return 1
    d = int((c.bit_length() - 1) * LOG10_2) + 1
    while c >= pow10(d):
        d += 1
    while d > 1 and c < pow10(d - 1):
        d -= 1
    return d


def clamp(e):
    if e < -9999:
        return -9999
    if e > 9999:
        return 9999
    return e


def inf_(sign):
    return Dec(INF, sign, 0, 0)


def is_zero(x):
    return x.kind == FIN and x.coef == 0


def drop_digits(sign, coef, k, sticky, mode):
    """Drop the last k (>= 1) digits of coef with rounding mode.

    The true value is (coef + frac) where frac > 0 iff sticky.
    Returns the rounded integer (quotient after dropping k digits).
    """
    p = pow10(k)
    q0, r = divmod(coef, p)
    h = p >> 1
    inexact = r != 0 or sticky
    if mode == 'UP':
        inc = inexact
    elif mode == 'DOWN':
        inc = False
    elif mode == 'CEILING':
        inc = inexact and sign == 0
    elif mode == 'FLOOR':
        inc = inexact and sign == 1
    elif mode == 'HALF_UP':
        inc = r >= h
    elif mode == 'HALF_DOWN':
        inc = r > h or (r == h and sticky)
    else:  # HALF_EVEN
        inc = r > h or (r == h and (sticky or (q0 & 1) == 1))
    return q0 + 1 if inc else q0


def finalize(sign, coef, exp, sticky=False, mode=None):
    """Round to the current precision and apply the overflow/underflow rules.

    coef/exp describe the value (coef + frac) * 10^exp, frac > 0 iff sticky.
    """
    if coef == 0:
        return Dec(FIN, sign, 0, clamp(exp))
    n = State.prec
    if mode is None:
        mode = State.mode
    d = ndigits(coef)
    if d > n:
        k = d - n
        coef = drop_digits(sign, coef, k, sticky, mode)
        exp += k
        if coef == pow10(n):      # carry gave n+1 digits
            coef //= 10
            exp += 1
    x = exp + ndigits(coef) - 1   # exponent of the first digit
    if x > 9999:
        return inf_(sign)
    if x < -9999:
        return Dec(FIN, sign, 0, -9999)
    return Dec(FIN, sign, coef, exp)


def scaled(x, emin):
    """Signed integer value of finite x in units of 10^emin."""
    if x.coef == 0:
        return 0
    v = x.coef * pow10(x.exp - emin)
    return -v if x.sign else v


def magnitude(x, emin):
    if x.coef == 0:
        return 0
    return x.coef * pow10(x.exp - emin)


def exact_with_ideal(sign, c, e_last, ideal, n):
    """Exact value c * 10^e_last (c has no trailing zeros) with the exponent
    closest to `ideal` that still holds it in n digits.  Returns the result,
    or None when it does not fit in n digits."""
    dc = ndigits(c)
    if dc > n:
        return None
    lower = e_last + dc - n
    e = max(lower, min(ideal, e_last))
    return finalize(sign, c * pow10(e_last - e), e)


def flip(x):
    if x.kind == NAN:
        return x
    return Dec(x.kind, 1 - x.sign, x.coef, x.exp)


# ---------------------------------------------------------------- arithmetic

def add(a, b, subtract=False):
    if subtract:
        b = flip(b)
    if a.kind == NAN or b.kind == NAN:
        return NAN_V
    if a.kind == INF or b.kind == INF:
        if a.kind == INF and b.kind == INF:
            return inf_(a.sign) if a.sign == b.sign else NAN_V
        return inf_(a.sign if a.kind == INF else b.sign)
    emin = min(a.exp, b.exp)
    s = scaled(a, emin) + scaled(b, emin)
    if s == 0:
        if (a.sign == 1 and b.sign == 1) or (
                a.sign != b.sign and State.mode == 'FLOOR'):
            sign = 1
        else:
            sign = 0
        return Dec(FIN, sign, 0, clamp(emin))
    return finalize(1 if s < 0 else 0, abs(s), emin)


def mul(a, b):
    if a.kind == NAN or b.kind == NAN:
        return NAN_V
    sign = a.sign ^ b.sign
    if a.kind == INF or b.kind == INF:
        if is_zero(a) or is_zero(b):
            return NAN_V
        return inf_(sign)
    return finalize(sign, a.coef * b.coef, a.exp + b.exp)


def div_finite(sign, A, ea, B, eb):
    """Quotient of two positive integers scaled by 10^ea and 10^eb (A, B > 0)."""
    n = State.prec
    E = ea - eb
    g = math.gcd(A, B)
    A1 = A // g
    B1 = B // g
    # The quotient terminates iff B1 has only the factors 2 and 5.
    p = 0
    t = B1
    while t % 2 == 0:
        t //= 2
        p += 1
    q5 = 0
    while t % 5 == 0:
        t //= 5
        q5 += 1
    if t == 1:
        M = max(p, q5)
        N = A1 * (pow10(M) // B1)       # quotient = N * 10^(E - M)
        tz = 0
        while N % 10 == 0:
            N //= 10
            tz += 1
        res = exact_with_ideal(sign, N, E - M + tz, E, n)
        if res is not None:
            return res
    # Not exact in n digits: compute n+2 or more digits plus a sticky flag.
    s = n + 2 + ndigits(B) - ndigits(A)
    if s >= 0:
        q, r = divmod(A * pow10(s), B)
    else:
        q, r = divmod(A, B * pow10(-s))
    return finalize(sign, q, E - s, r != 0)


def div(a, b):
    if a.kind == NAN or b.kind == NAN:
        return NAN_V
    sign = a.sign ^ b.sign
    if a.kind == INF:
        if b.kind == INF:
            return NAN_V
        return inf_(sign)
    if b.kind == INF:
        return Dec(FIN, sign, 0, -9999)
    if a.coef == 0:
        if b.coef == 0:
            return NAN_V
        return Dec(FIN, sign, 0, clamp(a.exp - b.exp))
    if b.coef == 0:
        return inf_(sign)
    return div_finite(sign, a.coef, a.exp, b.coef, b.exp)


def trunc_quot(a, b):
    """Magnitude of the quotient a/b cut toward zero (finite, b nonzero)."""
    E = a.exp - b.exp
    if E >= 0:
        return (a.coef * pow10(E)) // b.coef
    return a.coef // (b.coef * pow10(-E))


def floordiv(a, b):
    if a.kind == NAN or b.kind == NAN:
        return NAN_V
    sign = a.sign ^ b.sign
    if a.kind == INF:
        if b.kind == INF:
            return NAN_V
        return inf_(sign)
    if b.kind == INF:
        return Dec(FIN, sign, 0, 0)
    if b.coef == 0:
        if a.coef == 0:
            return NAN_V
        return inf_(sign)
    if a.coef == 0:
        return Dec(FIN, sign, 0, 0)
    q = trunc_quot(a, b)
    if ndigits(q) > State.prec:
        return NAN_V
    return Dec(FIN, sign, q, 0)


def remainder(a, b):
    if a.kind == NAN or b.kind == NAN:
        return NAN_V
    if is_zero(b):
        return NAN_V
    if a.kind == INF:
        return NAN_V
    if b.kind == INF:
        return finalize(a.sign, a.coef, a.exp)
    q = floordiv(a, b)
    if q.kind == NAN:
        return NAN_V
    emin = min(a.exp, b.exp)
    m = magnitude(a, emin) - magnitude(b, emin) * q.coef
    return finalize(a.sign, m, emin)


def as_whole(x):
    """Integer value of x if it is a whole number (clamped to a big
    out-of-range value), else None."""
    if x.kind != FIN:
        return None
    if x.coef == 0:
        return 0
    c = x.coef
    t = 0
    while c % 10 == 0:
        c //= 10
        t += 1
    e2 = x.exp + t
    if e2 < 0:
        return None
    v = 10 ** 5 if e2 > 4 else c * 10 ** e2
    return -v if x.sign else v


def pow_neg(sign, ca, ea, m):
    """1 / (ca^m * 10^(ea*m)) for ca > 0, m > 0, rounded once."""
    n = State.prec
    Ep = ea * m
    ideal = -Ep
    # Exact case: 1/P terminates iff ca has only the factors 2 and 5.
    x2 = 0
    t = ca
    while t % 2 == 0:
        t //= 2
        x2 += 1
    x5 = 0
    while t % 5 == 0:
        t //= 5
        x5 += 1
    if t == 1:
        xm = x2 * m
        ym = x5 * m
        M = max(xm, ym)
        p2 = M - xm
        p5 = M - ym
        tt = min(p2, p5)
        a2 = p2 - tt
        a5 = p5 - tt
        # 1/P = c * 10^(tt - M) with c = 2^a2 * 5^a5 (one of a2, a5 is 0)
        est = a2 * LOG10_2 + a5 * LOG10_5
        if est < n + 2:
            c = (2 ** a2) * (5 ** a5)
            res = exact_with_ideal(sign, c, tt - M - Ep, ideal, n)
            if res is not None:
                return res
    P = ca ** m
    s = n + 2 + ndigits(P)
    q, r = divmod(pow10(s), P)
    return finalize(sign, q, -s - Ep, r != 0)


def power(a, b):
    if a.kind == NAN or b.kind == NAN:
        return NAN_V
    k = as_whole(b)
    if k is None or abs(k) > 999:
        return NAN_V
    if k == 0:
        if is_zero(a):
            return NAN_V
        return Dec(FIN, 0, 1, 0)
    odd = (k % 2) == 1
    sign = 1 if (a.sign and odd) else 0
    if a.kind == INF:
        if k > 0:
            return inf_(sign)
        return Dec(FIN, sign, 0, 0)
    if a.coef == 0:
        if k > 0:
            return finalize(sign, 0, a.exp * k)
        return inf_(sign)
    if k > 0:
        return finalize(sign, a.coef ** k, a.exp * k)
    return pow_neg(sign, a.coef, a.exp, -k)


def sqrt_fn(a):
    if a.kind == NAN:
        return NAN_V
    if a.kind == INF:
        return NAN_V if a.sign else inf_(0)
    if a.coef == 0:
        return Dec(FIN, a.sign, 0, clamp(a.exp // 2))
    if a.sign:
        return NAN_V
    n = State.prec
    c = a.coef
    e = a.exp
    if e % 2:
        c *= 10
        e -= 1
    E0 = e // 2                      # ideal exponent: exponent/2 rounded down
    s = math.isqrt(c)
    if s * s == c:
        tz = 0
        cc = s
        while cc % 10 == 0:
            cc //= 10
            tz += 1
        res = exact_with_ideal(0, cc, E0 + tz, E0, n)
        if res is not None:
            return res
    j = n + 2
    scaled_c = c * pow10(2 * j)
    R = math.isqrt(scaled_c)
    return finalize(0, R, E0 - j, R * R != scaled_c, 'HALF_EVEN')


# ------------------------------------------------------- unary and functions

def neg_round(x):
    """Unary minus: changes the sign and rounds; zero becomes positive."""
    if x.kind == NAN:
        return NAN_V
    if x.kind == INF:
        return inf_(1 - x.sign)
    if x.coef == 0:
        return finalize(0, 0, x.exp)
    return finalize(1 - x.sign, x.coef, x.exp)


def pos_round(x):
    """Unary plus: rounds; zero becomes positive."""
    if x.kind == NAN:
        return NAN_V
    if x.kind == INF:
        return x
    if x.coef == 0:
        return finalize(0, 0, x.exp)
    return finalize(x.sign, x.coef, x.exp)


def abs_fn(x):
    if x.kind == NAN:
        return NAN_V
    if x.kind == INF:
        return inf_(0)
    return finalize(0, x.coef, x.exp)


def neg_fn(x):
    return flip(x)


def strip_fn(x):
    if x.kind != FIN:
        return x
    if x.coef == 0:
        return Dec(FIN, x.sign, 0, 0)
    c = x.coef
    t = 0
    while c % 10 == 0:
        c //= 10
        t += 1
    return Dec(FIN, x.sign, c, x.exp + t)


def round_fn(x, kd):
    if x.kind == NAN or kd.kind == NAN:
        return NAN_V
    k = as_whole(kd)
    if k is None or abs(k) > 99:
        return NAN_V
    if x.kind == INF:
        return x
    T = -k
    if x.coef == 0:
        return Dec(FIN, x.sign, 0, T)
    if x.exp >= T:
        if ndigits(x.coef) + (x.exp - T) > State.prec:
            return NAN_V
        return Dec(FIN, x.sign, x.coef * pow10(x.exp - T), T)
    q = drop_digits(x.sign, x.coef, T - x.exp, False, State.mode)
    if ndigits(q) > State.prec:
        return NAN_V
    return Dec(FIN, x.sign, q, T)


def compare(a, b):
    """-1, 0 or 1 by value; both must not be NaN."""
    if a.kind == INF or b.kind == INF:
        if a.kind == INF and b.kind == INF:
            if a.sign == b.sign:
                return 0
            return -1 if a.sign else 1
        if a.kind == INF:
            return -1 if a.sign else 1
        return 1 if b.sign else -1
    emin = min(a.exp, b.exp)
    va = scaled(a, emin)
    vb = scaled(b, emin)
    return (va > vb) - (va < vb)


def cmp_fn(a, b):
    if a.kind == NAN or b.kind == NAN:
        return NAN_V
    c = compare(a, b)
    return Dec(FIN, 1 if c < 0 else 0, 1 if c != 0 else 0, 0)


def minmax_fn(a, b, want_max):
    if a.kind == NAN or b.kind == NAN:
        return NAN_V
    c = compare(b, a)
    if want_max:
        pick = b if c > 0 else a
    else:
        pick = b if c < 0 else a
    if pick.kind == INF:
        return pick
    return finalize(pick.sign, pick.coef, pick.exp)


FUNCS = {
    'abs': (1, lambda a: abs_fn(a[0])),
    'neg': (1, lambda a: neg_fn(a[0])),
    'round': (2, lambda a: round_fn(a[0], a[1])),
    'strip': (1, lambda a: strip_fn(a[0])),
    'min': (2, lambda a: minmax_fn(a[0], a[1], False)),
    'max': (2, lambda a: minmax_fn(a[0], a[1], True)),
    'cmp': (2, lambda a: cmp_fn(a[0], a[1])),
    'sqrt': (1, lambda a: sqrt_fn(a[0])),
}


# ------------------------------------------------------------------ parsing

TOKEN_RE = re.compile(r'''
    (?P<ws>[ \t]+)
  | (?P<num>(?:[0-9]+\.?[0-9]*|\.[0-9]+)(?:[eE][+-]?[0-9]{1,4})?)
  | (?P<word>[A-Za-z_][A-Za-z_0-9]*)
  | (?P<op>//|[-+*/%^(),])
''', re.VERBOSE)

NAME_RE = re.compile(r'[A-Za-z]+')


def tokenize(s):
    toks = []
    pos = 0
    n = len(s)
    while pos < n:
        m = TOKEN_RE.match(s, pos)
        if m is None:
            raise ParseError()
        pos = m.end()
        kind = m.lastgroup
        if kind != 'ws':
            toks.append((kind, m.group(0)))
    return toks


def literal(text):
    low = text.lower()
    if 'e' in low:
        i = low.index('e')
        mant = text[:i]
        ex = int(text[i + 1:])
    else:
        mant = text
        ex = 0
    if '.' in mant:
        ip, fp = mant.split('.', 1)
    else:
        ip, fp = mant, ''
    coef = int(ip + fp)
    return finalize(0, coef, ex - len(fp))


def lookup_name(text):
    low = text.lower()
    if low == 'nan':
        return NAN_V
    if low == 'inf':
        return inf_(0)
    if not NAME_RE.fullmatch(text) or text not in VARS:
        raise ParseError()
    return VARS[text]


OPERATORS = {'*': mul, '/': div, '//': floordiv, '%': remainder}


class Parser:
    def __init__(self, toks):
        self.toks = toks
        self.i = 0

    def peek_op(self, *ops):
        if self.i < len(self.toks):
            kind, text = self.toks[self.i]
            return kind == 'op' and text in ops
        return False

    def take(self):
        tok = self.toks[self.i]
        self.i += 1
        return tok

    def expr(self):
        v = self.term()
        while self.peek_op('+', '-'):
            op = self.take()[1]
            w = self.term()
            v = add(v, w, subtract=(op == '-'))
        return v

    def term(self):
        v = self.factor()
        while self.peek_op('*', '/', '//', '%'):
            op = self.take()[1]
            w = self.factor()
            v = OPERATORS[op](v, w)
        return v

    def factor(self):
        if self.peek_op('-'):
            self.take()
            return neg_round(self.factor())
        if self.peek_op('+'):
            self.take()
            return pos_round(self.factor())
        return self.power()

    def power(self):
        base = self.atom()
        if self.peek_op('^'):
            self.take()
            exponent = self.factor()      # right associative, sign allowed
            return power(base, exponent)
        return base

    def atom(self):
        if self.i >= len(self.toks):
            raise ParseError()
        kind, text = self.toks[self.i]
        if kind == 'num':
            self.take()
            return literal(text)
        if kind == 'word':
            self.take()
            if self.peek_op('('):
                self.take()
                args = [self.expr()]
                while self.peek_op(','):
                    self.take()
                    args.append(self.expr())
                if not self.peek_op(')'):
                    raise ParseError()
                self.take()
                if text not in FUNCS or FUNCS[text][0] != len(args):
                    raise ParseError()
                return FUNCS[text][1](args)
            return lookup_name(text)
        if kind == 'op' and text == '(':
            self.take()
            v = self.expr()
            if not self.peek_op(')'):
                raise ParseError()
            self.take()
            return v
        raise ParseError()


def parse_whole(toks):
    p = Parser(toks)
    v = p.expr()
    if p.i != len(toks):
        raise ParseError()
    return v


# ---------------------------------------------------------------- output

def fmt(x):
    if x.kind == NAN:
        return 'NaN'
    if x.kind == INF:
        return '-Infinity' if x.sign else 'Infinity'
    digs = str(x.coef)
    nd = len(digs)
    e = x.exp
    adj = e + nd - 1
    if e <= 0 and adj >= -6:
        k = -e
        if k == 0:
            body = digs
        else:
            padded = digs.rjust(k + 1, '0')
            body = padded[:-k] + '.' + padded[-k:]
    else:
        body = digs[0]
        if nd > 1:
            body += '.' + digs[1:]
        body += 'E' + ('+' if adj >= 0 else '-') + str(abs(adj))
    return ('-' if x.sign else '') + body


def process(line):
    """Runs one command line; returns the text to print or None."""
    toks = tokenize(line)
    if not toks:
        raise ParseError()
    kind0, word0 = toks[0]
    if kind0 == 'word' and word0 == 'PREC':
        if len(toks) != 2 or toks[1][0] != 'num' or not toks[1][1].isdigit():
            raise ParseError()
        n = int(toks[1][1])
        if not 1 <= n <= 60:
            raise ParseError()
        State.prec = n
        return None
    if kind0 == 'word' and word0 == 'ROUND':
        if len(toks) != 2 or toks[1][0] != 'word' or toks[1][1] not in MODES:
            raise ParseError()
        State.mode = toks[1][1]
        return None
    if kind0 == 'word' and word0 == 'LET':
        if len(toks) < 3 or toks[1][0] != 'word':
            raise ParseError()
        name = toks[1][1]
        if (not NAME_RE.fullmatch(name) or name in FUNCS
                or name.lower() in ('nan', 'inf')):
            raise ParseError()
        VARS[name] = parse_whole(toks[2:])
        return None
    return fmt(parse_whole(toks))


def main():
    data = sys.stdin.buffer.read().decode('utf-8', errors='replace')
    lines = data.split('\n')
    if lines and lines[-1] == '':
        lines.pop()
    out = []
    for raw in lines:
        line = raw.rstrip('\r')
        try:
            res = process(line)
        except ParseError:
            out.append('ERROR')
            continue
        if res is not None:
            out.append(res)
    if out:
        sys.stdout.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
