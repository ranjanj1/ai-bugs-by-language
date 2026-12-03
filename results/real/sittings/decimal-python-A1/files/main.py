import re
import sys
from math import gcd, isqrt

try:
    sys.set_int_max_str_digits(0)
except AttributeError:
    pass


class CalcError(Exception):
    pass


class Dec:
    """k: 'F' finite (c == 0 is a zero), 'I' infinity, 'N' NaN.
    s: sign (1 = negative). c: coefficient (int >= 0). e: exponent (int)."""
    __slots__ = ('k', 's', 'c', 'e')

    def __init__(self, k, s, c, e):
        self.k = k
        self.s = s
        self.c = c
        self.e = e


CFG = {'prec': 28, 'mode': 'HALF_EVEN'}
ENV = {}
MODES = ('UP', 'DOWN', 'CEILING', 'FLOOR', 'HALF_UP', 'HALF_DOWN', 'HALF_EVEN')
FUNC_ARITY = {'abs': 1, 'neg': 1, 'round': 2, 'strip': 1,
              'min': 2, 'max': 2, 'cmp': 2, 'sqrt': 1}
NAN = Dec('N', 0, 0, 0)


# ---------------------------------------------------------------- construction

def make_inf(s):
    return Dec('I', s, 0, 0)


def make_zero(s, e):
    if e > 9999:
        e = 9999
    if e < -9999:
        e = -9999
    return Dec('F', s, 0, e)


def finalize(s, c, e):
    """c >= 1 already rounded to the precision; apply overflow/underflow."""
    adj = e + len(str(c)) - 1
    if adj > 9999:
        return make_inf(s)
    if adj < -9999:
        return Dec('F', s, 0, -9999)
    return Dec('F', s, c, e)


def want_inc(mode, sg, inexact, cmpv, odd):
    """cmpv: 0 below half, 1 exactly half, 2 above half.
    inexact: dropped part is nonzero. odd: kept last digit is odd."""
    if mode == 'UP':
        return inexact
    if mode == 'DOWN':
        return False
    if mode == 'CEILING':
        return inexact and sg == 0
    if mode == 'FLOOR':
        return inexact and sg == 1
    if mode == 'HALF_UP':
        return cmpv >= 1
    if mode == 'HALF_DOWN':
        return cmpv == 2
    return cmpv == 2 or (cmpv == 1 and odd)


def rround(sg, digs, e, sticky=False, mode=None):
    """Round the exact value (digs as string, no leading zeros, nonzero)
    times 10^e to the current precision. sticky means the exact value is
    additionally some amount strictly between 0 and one unit of the last digit."""
    n = CFG['prec']
    if mode is None:
        mode = CFG['mode']
    L = len(digs)
    if L <= n:
        if not sticky:
            return finalize(sg, int(digs), e)
        pad = n + 1 - L
        digs = digs + '0' * pad
        e -= pad
        L = n + 1
    d = L - n
    rest = digs[n:]
    f = rest[0]
    tail_nz = sticky or rest[1:].strip('0') != ''
    inexact = sticky or rest.strip('0') != ''
    if f > '5':
        cmpv = 2
    elif f == '5':
        cmpv = 2 if tail_nz else 1
    else:
        cmpv = 0
    k = int(digs[:n])
    if want_inc(mode, sg, inexact, cmpv, k % 2 == 1):
        k += 1
    e2 = e + d
    if k == 10 ** n:
        k = 10 ** (n - 1)
        e2 += 1
    return finalize(sg, k, e2)


def round_big(sg, P, e):
    """P >= 1 exact integer; value is P * 10^e. Rounds without converting
    the whole of P to a string when it is very long."""
    n = CFG['prec']
    B = P.bit_length()
    L = int((B - 1) * 0.30102999566398120) + 1
    while P >= 10 ** L:
        L += 1
    while L > 1 and P < 10 ** (L - 1):
        L -= 1
    if L <= n + 2:
        return rround(sg, str(P), e)
    shift = L - (n + 2)
    q, r = divmod(P, 10 ** shift)
    return rround(sg, str(q), e + shift, sticky=(r != 0))


def round_copy(x):
    if x.k != 'F':
        return x
    if x.c == 0:
        return make_zero(x.s, x.e)
    return rround(x.s, str(x.c), x.e)


# -------------------------------------------------------------------- literals

LIT_RE = re.compile(r'([0-9]*)(?:\.([0-9]*))?(?:[eE]([+-]?)([0-9]+))?')


def parse_literal(text):
    m = LIT_RE.fullmatch(text)
    if m is None:
        raise CalcError('bad literal')
    intp = m.group(1) or ''
    frac = m.group(2) or ''
    digits = intp + frac
    if digits == '':
        raise CalcError('bad literal')
    expo = 0
    if m.group(4) is not None:
        expo = int(m.group(4))
        if m.group(3) == '-':
            expo = -expo
    exp = expo - len(frac)
    coef = int(digits)
    if coef == 0:
        return make_zero(0, exp)
    return rround(0, str(coef), exp)


def whole(d):
    """Integer value of d if it is finite and whole, else None.
    Large magnitudes return a sentinel outside every allowed range."""
    if d.k != 'F':
        return None
    if d.c == 0:
        return 0
    c = d.c
    e = d.e
    while e < 0:
        if c % 10:
            return None
        c //= 10
        e += 1
    if e > 4:
        v = 10 ** 5
    else:
        v = c * 10 ** e
    return -v if d.s else v


# ------------------------------------------------------------------ arithmetic

def add(a, b, sub):
    bs = (1 - b.s) if sub else b.s
    if a.k == 'N' or b.k == 'N':
        return NAN
    if a.k == 'I':
        if b.k == 'I' and bs != a.s:
            return NAN
        return make_inf(a.s)
    if b.k == 'I':
        return make_inf(bs)
    e = min(a.e, b.e)
    A = a.c * 10 ** (a.e - e)
    if a.s:
        A = -A
    B = b.c * 10 ** (b.e - e)
    if bs:
        B = -B
    S = A + B
    if S == 0:
        if a.s == 1 and bs == 1:
            sg = 1
        elif a.s != bs and CFG['mode'] == 'FLOOR':
            sg = 1
        else:
            sg = 0
        return make_zero(sg, e)
    return rround(1 if S < 0 else 0, str(abs(S)), e)


def mul(a, b):
    if a.k == 'N' or b.k == 'N':
        return NAN
    sg = a.s ^ b.s
    if a.k == 'I' or b.k == 'I':
        if (a.k == 'F' and a.c == 0) or (b.k == 'F' and b.c == 0):
            return NAN
        return make_inf(sg)
    c = a.c * b.c
    e = a.e + b.e
    if c == 0:
        return make_zero(sg, e)
    return rround(sg, str(c), e)


def fdiv(a, b, sg):
    """Both operands finite and nonzero."""
    n = CFG['prec']
    ca = a.c
    cb = b.c
    E0 = a.e - b.e
    g = gcd(ca, cb)
    p = ca // g
    q = cb // g
    i = 0
    j = 0
    while q % 2 == 0:
        q //= 2
        i += 1
    while q % 5 == 0:
        q //= 5
        j += 1
    if q == 1:
        # quotient terminates: value = Q * 10^F exactly
        k = max(i, j)
        Q = p * 2 ** (k - i) * 5 ** (k - j)
        F = E0 - k
        while Q % 10 == 0:
            Q //= 10
            F += 1
        digs = str(Q)
        if len(digs) <= n:
            E_low = F + len(digs) - n
            Ex = min(max(E0, E_low), F)
            return finalize(sg, Q * 10 ** (F - Ex), Ex)
    s = n + 3 + len(str(cb))
    num = ca * 10 ** s
    Qi, rem = divmod(num, cb)
    return rround(sg, str(Qi), E0 - s, sticky=(rem != 0))


def div(a, b):
    if a.k == 'N' or b.k == 'N':
        return NAN
    sg = a.s ^ b.s
    if a.k == 'I':
        if b.k == 'I':
            return NAN
        return make_inf(sg)
    if b.k == 'I':
        return make_zero(sg, -9999)
    if b.c == 0:
        if a.c == 0:
            return NAN
        return make_inf(sg)
    if a.c == 0:
        return make_zero(sg, a.e - b.e)
    return fdiv(a, b, sg)


def idiv(a, b):
    if a.k == 'N' or b.k == 'N':
        return NAN
    sg = a.s ^ b.s
    if a.k == 'I':
        if b.k == 'I':
            return NAN
        return make_inf(sg)
    if b.k == 'I':
        return make_zero(sg, 0)
    if b.c == 0:
        if a.c == 0:
            return NAN
        return make_inf(sg)
    if a.c == 0:
        return make_zero(sg, 0)
    d = a.e - b.e
    if d >= 0:
        q = (a.c * 10 ** d) // b.c
    else:
        q = a.c // (b.c * 10 ** (-d))
    if len(str(q)) > CFG['prec']:
        return NAN
    if q == 0:
        return make_zero(sg, 0)
    return Dec('F', sg, q, 0)


def mod(a, b):
    if a.k == 'N' or b.k == 'N':
        return NAN
    if a.k == 'I':
        return NAN
    if b.k == 'I':
        return round_copy(a)
    if b.c == 0:
        return NAN
    e = min(a.e, b.e)
    A = a.c * 10 ** (a.e - e)
    B = b.c * 10 ** (b.e - e)
    q, R = divmod(A, B)
    if len(str(q)) > CFG['prec']:
        return NAN
    if R == 0:
        return make_zero(a.s, e)
    return rround(a.s, str(R), e)


def unary(op, x):
    if x.k == 'N':
        return NAN
    if x.k == 'I':
        return make_inf((1 - x.s) if op == '-' else x.s)
    if x.c == 0:
        return make_zero(0, x.e)
    sg = (1 - x.s) if op == '-' else x.s
    return rround(sg, str(x.c), x.e)


def recip_pow(sg, c, ea, k):
    """Value 1 / (c^k * 10^(ea*k)) for c >= 1, k >= 1; sg is its sign."""
    n = CFG['prec']
    E = ea * k
    cc = c
    x2 = 0
    x5 = 0
    while cc % 2 == 0:
        cc //= 2
        x2 += 1
    while cc % 5 == 0:
        cc //= 5
        x5 += 1
    if cc == 1:
        xk = x2 * k
        yk = x5 * k
        M = max(xk, yk)
        pa = M - xk
        pb = M - yk
        if max(pa, pb) <= 400:
            Q = 2 ** pa * 5 ** pb
            digs = str(Q)
            if len(digs) <= n:
                F = -M - E
                E_low = F + len(digs) - n
                Ex = min(max(-E, E_low), F)
                return finalize(sg, Q * 10 ** (F - Ex), Ex)
    Dn = c ** k
    dd = Dn.bit_length() * 302 // 1000 + 2
    s = n + 2 + dd
    Qi, rem = divmod(10 ** s, Dn)
    return rround(sg, str(Qi), -E - s, sticky=(rem != 0))


def power(a, b):
    if a.k == 'N' or b.k == 'N':
        return NAN
    bv = whole(b)
    if bv is None or abs(bv) > 999:
        return NAN
    if bv == 0:
        if a.k == 'F' and a.c == 0:
            return NAN
        return Dec('F', 0, 1, 0)
    odd = (bv % 2 == 1)
    if a.k == 'I':
        if bv > 0:
            return make_inf(a.s if odd else 0)
        return make_zero(a.s if odd else 0, 0)
    sg = a.s if odd else 0
    if a.c == 0:
        if bv > 0:
            return make_zero(sg, a.e * bv)
        return make_inf(sg)
    if bv > 0:
        P = a.c ** bv
        return round_big(sg, P, a.e * bv)
    return recip_pow(sg, a.c, a.e, -bv)


# ------------------------------------------------------------------- functions

def fn_abs(x):
    if x.k == 'N':
        return NAN
    if x.k == 'I':
        return make_inf(0)
    if x.c == 0:
        return make_zero(0, x.e)
    return rround(0, str(x.c), x.e)


def fn_neg(x):
    if x.k == 'N':
        return NAN
    if x.k == 'I':
        return make_inf(1 - x.s)
    return Dec('F', 1 - x.s, x.c, x.e)


def fn_round(x, kd):
    if x.k == 'N' or kd.k == 'N':
        return NAN
    kv = whole(kd)
    if kv is None or kv < -99 or kv > 99:
        return NAN
    t = -kv
    if x.k == 'I':
        return x
    if x.c == 0:
        return make_zero(x.s, t)
    n = CFG['prec']
    L = len(str(x.c))
    e = x.e
    if e >= t:
        if L + (e - t) > n:
            return NAN
        return Dec('F', x.s, x.c * 10 ** (e - t), t)
    d = t - e
    if d > L:
        q = 0
        cmpv = 0
        inexact = True
    else:
        q, r = divmod(x.c, 10 ** d)
        half = 5 * 10 ** (d - 1)
        if r > half:
            cmpv = 2
        elif r == half:
            cmpv = 1
        else:
            cmpv = 0
        inexact = r != 0
    inc = want_inc(CFG['mode'], x.s, inexact, cmpv, q % 2 == 1)
    kept = q + (1 if inc else 0)
    if kept == 0:
        return make_zero(x.s, t)
    if len(str(kept)) > n:
        return NAN
    return Dec('F', x.s, kept, t)


def fn_strip(x):
    if x.k != 'F':
        return x
    if x.c == 0:
        return make_zero(x.s, 0)
    c = x.c
    e = x.e
    while c % 10 == 0:
        c //= 10
        e += 1
    return Dec('F', x.s, c, e)


def cmp_val(a, b):
    if a.k == 'I' or b.k == 'I':
        if a.k == 'I' and b.k == 'I':
            va = -1 if a.s else 1
            vb = -1 if b.s else 1
            return (va > vb) - (va < vb)
        if a.k == 'I':
            return -1 if a.s else 1
        return 1 if b.s else -1
    m = min(a.e, b.e)
    A = a.c * 10 ** (a.e - m)
    if a.s:
        A = -A
    B = b.c * 10 ** (b.e - m)
    if b.s:
        B = -B
    return (A > B) - (A < B)


def fn_minmax(a, b, is_min):
    if a.k == 'N' or b.k == 'N':
        return NAN
    c = cmp_val(a, b)
    if is_min:
        pick = a if c <= 0 else b
    else:
        pick = a if c >= 0 else b
    return round_copy(pick)


def fn_cmp(a, b):
    if a.k == 'N' or b.k == 'N':
        return NAN
    c = cmp_val(a, b)
    return Dec('F', 1 if c < 0 else 0, 1 if c != 0 else 0, 0)


def fn_sqrt(x):
    if x.k == 'N':
        return NAN
    if x.k == 'I':
        return NAN if x.s else make_inf(0)
    if x.c == 0:
        return make_zero(x.s, x.e // 2)
    if x.s:
        return NAN
    n = CFG['prec']
    c = x.c
    e = x.e
    if e % 2:
        c *= 10
        e -= 1
    E0 = e // 2
    r = isqrt(c)
    if r * r == c:
        Q = r
        F = E0
        while Q % 10 == 0:
            Q //= 10
            F += 1
        digs = str(Q)
        if len(digs) <= n:
            E_low = F + len(digs) - n
            Ex = min(max(E0, E_low), F)
            return finalize(0, Q * 10 ** (F - Ex), Ex)
    s = n + 2
    N = c * 10 ** (2 * s)
    Qi = isqrt(N)
    return rround(0, str(Qi), E0 - s, sticky=(Qi * Qi != N), mode='HALF_EVEN')


def call_function(name, args):
    if name == 'abs':
        return fn_abs(args[0])
    if name == 'neg':
        return fn_neg(args[0])
    if name == 'round':
        return fn_round(args[0], args[1])
    if name == 'strip':
        return fn_strip(args[0])
    if name == 'min':
        return fn_minmax(args[0], args[1], True)
    if name == 'max':
        return fn_minmax(args[0], args[1], False)
    if name == 'cmp':
        return fn_cmp(args[0], args[1])
    if name == 'sqrt':
        return fn_sqrt(args[0])
    raise CalcError('unknown function')


# ---------------------------------------------------------------- tokens/parse

NUM_RE = re.compile(r'(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]{1,4})?')
NAME_RE = re.compile(r'[A-Za-z]+')


def tokenize(s):
    toks = []
    i = 0
    n = len(s)
    while i < n:
        ch = s[i]
        if ch in ' \t':
            i += 1
            continue
        m = NUM_RE.match(s, i)
        if m:
            toks.append(('num', m.group(0)))
            i = m.end()
            continue
        m = NAME_RE.match(s, i)
        if m:
            toks.append(('name', m.group(0)))
            i = m.end()
            continue
        if s.startswith('//', i):
            toks.append(('op', '//'))
            i += 2
            continue
        if ch in '+-*/%^(),':
            toks.append(('op', ch))
            i += 1
            continue
        raise CalcError('bad character')
    return toks


class Parser:
    def __init__(self, toks):
        self.toks = toks
        self.pos = 0

    def peek(self):
        if self.pos < len(self.toks):
            return self.toks[self.pos]
        return None

    def take(self):
        t = self.peek()
        if t is None:
            raise CalcError('unexpected end')
        self.pos += 1
        return t

    def is_op(self, *ops):
        t = self.peek()
        return t is not None and t[0] == 'op' and t[1] in ops

    def expect_op(self, op):
        t = self.take()
        if t != ('op', op):
            raise CalcError('expected ' + op)

    def parse_expr(self):
        left = self.parse_term()
        while self.is_op('+', '-'):
            op = self.take()[1]
            right = self.parse_term()
            left = add(left, right, op == '-')
        return left

    def parse_term(self):
        left = self.parse_unary()
        while self.is_op('*', '/', '//', '%'):
            op = self.take()[1]
            right = self.parse_unary()
            if op == '*':
                left = mul(left, right)
            elif op == '/':
                left = div(left, right)
            elif op == '//':
                left = idiv(left, right)
            else:
                left = mod(left, right)
        return left

    def parse_unary(self):
        if self.is_op('+', '-'):
            op = self.take()[1]
            x = self.parse_unary()
            return unary(op, x)
        return self.parse_power()

    def parse_power(self):
        base = self.parse_atom()
        if self.is_op('^'):
            self.take()
            ex = self.parse_unary()
            return power(base, ex)
        return base

    def parse_atom(self):
        kind, text = self.take()
        if kind == 'num':
            return parse_literal(text)
        if kind == 'name':
            nxt = self.peek()
            if nxt == ('op', '('):
                if text not in FUNC_ARITY:
                    raise CalcError('unknown function')
                self.take()
                args = [self.parse_expr()]
                while self.is_op(','):
                    self.take()
                    args.append(self.parse_expr())
                self.expect_op(')')
                if len(args) != FUNC_ARITY[text]:
                    raise CalcError('wrong argument count')
                return call_function(text, args)
            low = text.lower()
            if low == 'nan':
                return NAN
            if low == 'inf':
                return make_inf(0)
            if text in ENV:
                return ENV[text]
            raise CalcError('unknown name')
        if kind == 'op' and text == '(':
            v = self.parse_expr()
            self.expect_op(')')
            return v
        raise CalcError('syntax error')


def evaluate(text):
    toks = tokenize(text)
    if not toks:
        raise CalcError('empty')
    p = Parser(toks)
    v = p.parse_expr()
    if p.pos != len(toks):
        raise CalcError('trailing tokens')
    return v


# ---------------------------------------------------------------------- output

def fmt(d):
    if d.k == 'N':
        return 'NaN'
    if d.k == 'I':
        return '-Infinity' if d.s else 'Infinity'
    digs = str(d.c)
    L = len(digs)
    e = d.e
    x = e + L - 1
    sign = '-' if d.s else ''
    if e <= 0 and x >= -6:
        p = -e
        if p == 0:
            return sign + digs
        digs = digs.rjust(p + 1, '0')
        return sign + digs[:-p] + '.' + digs[-p:]
    mant = digs[0]
    if L > 1:
        mant += '.' + digs[1:]
    return sign + mant + 'E' + ('+' if x >= 0 else '-') + str(abs(x))


# -------------------------------------------------------------------- commands

KEYWORD_RE = re.compile(r'(PREC|ROUND|LET)(?![A-Za-z_0-9])')
PREC_RE = re.compile(r'[ \t]*([0-9]+)[ \t]*')
LET_RE = re.compile(r'[ \t]+([A-Za-z]+)[ \t]+(.*)', re.S)


def process(line):
    """Returns the text to print, or None when nothing is printed."""
    s = line.strip(' \t\r\n')
    m = KEYWORD_RE.match(s)
    if m:
        kw = m.group(1)
        rest = s[m.end():]
        if kw == 'PREC':
            mm = PREC_RE.fullmatch(rest)
            if mm is None:
                raise CalcError('bad PREC')
            v = int(mm.group(1))
            if v < 1 or v > 60:
                raise CalcError('PREC out of range')
            CFG['prec'] = v
            return None
        if kw == 'ROUND':
            mode = rest.strip(' \t')
            if mode not in MODES:
                raise CalcError('bad ROUND')
            CFG['mode'] = mode
            return None
        mm = LET_RE.fullmatch(rest)
        if mm is None:
            raise CalcError('bad LET')
        name = mm.group(1)
        if name in FUNC_ARITY or name.lower() in ('nan', 'inf'):
            raise CalcError('reserved name')
        val = evaluate(mm.group(2))
        ENV[name] = val
        return None
    return fmt(evaluate(s))


def main():
    data = sys.stdin.read()
    lines = data.split('\n')
    if lines and lines[-1] == '':
        lines.pop()
    out = []
    for raw in lines:
        line = raw.rstrip('\r')
        try:
            res = process(line)
        except Exception:
            res = 'ERROR'
        if res is not None:
            out.append(res)
    if out:
        sys.stdout.write('\n'.join(out) + '\n')


main()
