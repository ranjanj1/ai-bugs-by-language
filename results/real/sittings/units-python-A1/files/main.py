import math
import re
import sys
from collections import namedtuple
from fractions import Fraction

BASE = ['m', 'kg', 's', 'A', 'K', 'mol', 'bit']
NB = len(BASE)
ZERO = tuple(Fraction(0) for _ in range(NB))
ONE = Fraction(1)
LOG10_2 = math.log10(2)
RESERVED = frozenset(['per', 'IN'])
Q = namedtuple('Q', ['v', 'd'])

units = {}
prefixes = {}
variables = {}


class CalcError(Exception):
    def __init__(self, kind):
        super().__init__(kind)
        self.kind = kind


def fail(kind):
    raise CalcError(kind)


# ---------------------------------------------------------------- tokenizer

TOKEN_RE = re.compile(
    r'(?P<num>[0-9]+(?:\.[0-9]+)?(?:e[+-]?[0-9]+)?)'
    r'|(?P<var>\$[A-Za-z]+)'
    r'|(?P<word>[A-Za-z]+)'
    r'|(?P<op>[-+*/^(),=])'
)


def tokenize(s):
    toks = []
    pos = 0
    n = len(s)
    while True:
        while pos < n and s[pos] in ' \t\r\f\v':
            pos += 1
        if pos >= n:
            break
        m = TOKEN_RE.match(s, pos)
        if m is None:
            fail('SYNTAX')
        kind = m.lastgroup
        text = m.group(kind)
        if kind == 'num':
            toks.append(('num', Fraction(text)))
        else:
            toks.append((kind, text))
        pos = m.end()
    return toks


# ---------------------------------------------------------------- parser

class Parser:
    def __init__(self, toks):
        self.toks = toks
        self.pos = 0

    def peek(self, k=0):
        i = self.pos + k
        if i < len(self.toks):
            return self.toks[i]
        return ('end', None)

    def expect_op(self, s):
        if self.peek() != ('op', s):
            fail('SYNTAX')
        self.pos += 1

    def expect_end(self):
        if self.pos != len(self.toks):
            fail('SYNTAX')

    def unit_word(self):
        kind, val = self.peek()
        if kind != 'word' or val in RESERVED:
            fail('SYNTAX')
        self.pos += 1
        return val

    # sum: product { (+|-) product }
    def parse_sum(self):
        node = self.parse_product()
        while True:
            t = self.peek()
            if t == ('op', '+') or t == ('op', '-'):
                self.pos += 1
                node = ('bin', t[1], node, self.parse_product())
            else:
                return node

    # product: factor { (* | / | per) factor }   left to right
    def parse_product(self):
        node = self.parse_factor()
        while True:
            t = self.peek()
            if t == ('op', '*'):
                op = '*'
            elif t == ('op', '/') or t == ('word', 'per'):
                op = '/'
            else:
                return node
            self.pos += 1
            node = ('bin', op, node, self.parse_factor())

    # factor: sign factor | juxta
    def parse_factor(self):
        t = self.peek()
        if t == ('op', '-'):
            self.pos += 1
            return ('neg', self.parse_factor())
        if t == ('op', '+'):
            self.pos += 1
            return self.parse_factor()
        return self.parse_juxta()

    def starts_atom(self, t):
        kind, val = t
        if kind in ('num', 'var'):
            return True
        if kind == 'op':
            return val == '('
        if kind == 'word':
            return val not in RESERVED
        return False

    # juxta: power { power }   (a number may only stand first)
    def parse_juxta(self):
        node = self.parse_power()
        while self.starts_atom(self.peek()):
            if self.peek()[0] == 'num':
                fail('SYNTAX')
            node = ('bin', '*', node, self.parse_power())
        return node

    # power: atom [ ^ exponent ]
    def parse_power(self):
        base = self.parse_atom()
        if self.peek() == ('op', '^'):
            self.pos += 1
            return ('pow', base, self.parse_exponent())
        return base

    # atom: number | unit | $variable | ( sum ) | sqrt( sum ) | abs( sum )
    def parse_atom(self):
        kind, val = self.peek()
        if kind == 'num':
            self.pos += 1
            return ('num', val)
        if kind == 'var':
            self.pos += 1
            return ('var', val)
        if kind == 'op' and val == '(':
            self.pos += 1
            node = self.parse_sum()
            self.expect_op(')')
            return node
        if kind == 'word':
            if val in ('sqrt', 'abs') and self.peek(1) == ('op', '('):
                self.pos += 2
                node = self.parse_sum()
                self.expect_op(')')
                return ('func', val, node)
            if val in RESERVED:
                fail('SYNTAX')
            self.pos += 1
            return ('unit', val)
        fail('SYNTAX')

    def int_token(self):
        kind, val = self.peek()
        if kind != 'num' or val.denominator != 1:
            fail('SYNTAX')
        self.pos += 1
        return val.numerator

    def check_exp(self, e):
        if abs(e) > 60:
            fail('SYNTAX')
        return e

    # exponent: whole number with optional -, or (p/q) with optional - in p
    def parse_exponent(self):
        t = self.peek()
        if t == ('op', '-'):
            self.pos += 1
            return self.check_exp(-Fraction(self.int_token()))
        if t[0] == 'num':
            return self.check_exp(Fraction(self.int_token()))
        if t == ('op', '('):
            self.pos += 1
            neg = False
            if self.peek() == ('op', '-'):
                neg = True
                self.pos += 1
            p = self.int_token()
            if neg:
                p = -p
            self.expect_op('/')
            q = self.int_token()
            self.expect_op(')')
            if q == 0:
                fail('SYNTAX')
            e = Fraction(p, q)
            if e.denominator != 1 and not (2 <= e.denominator <= 9):
                fail('SYNTAX')
            return self.check_exp(e)
        fail('SYNTAX')


def parse_command(toks):
    p = Parser(toks)
    head = p.peek()
    if head == ('word', 'UNIT'):
        p.pos += 1
        name = p.unit_word()
        if len(name) > 12:
            fail('SYNTAX')
        p.expect_op('=')
        expr = p.parse_sum()
        p.expect_end()
        return ('UNIT', name, expr)
    if head == ('word', 'PREFIX'):
        p.pos += 1
        name = p.unit_word()
        p.expect_op('=')
        expr = p.parse_sum()
        p.expect_end()
        return ('PREFIX', name, expr)
    if head == ('word', 'LET'):
        p.pos += 1
        kind, val = p.peek()
        if kind != 'var':
            fail('SYNTAX')
        p.pos += 1
        p.expect_op('=')
        expr = p.parse_sum()
        p.expect_end()
        return ('LET', val, expr)
    if head == ('word', 'SHOW'):
        p.pos += 1
        expr = p.parse_sum()
        names = None
        if p.peek() == ('word', 'IN'):
            p.pos += 1
            names = [p.unit_word()]
            while p.peek() == ('op', ','):
                p.pos += 1
                names.append(p.unit_word())
        p.expect_end()
        return ('SHOW', expr, names)
    fail('SYNTAX')


# ---------------------------------------------------------------- units

def lookup_unit(name):
    """Exact defined/base unit, or prefix + unit (one prefix, longest first)."""
    if name in units:
        return units[name]
    for i in range(len(name) - 1, 0, -1):
        pre = name[:i]
        if pre in prefixes:
            rest = name[i:]
            if rest in units:
                u = units[rest]
                return Q(prefixes[pre] * u.v, u.d)
    return None


def resolve_unit(name):
    q = lookup_unit(name)
    if q is None and len(name) > 1 and name.endswith('s'):
        q = lookup_unit(name[:-1])
    return q


for _i, _b in enumerate(BASE):
    _d = [Fraction(0)] * NB
    _d[_i] = Fraction(1)
    units[_b] = Q(ONE, tuple(_d))


# ---------------------------------------------------------------- binding (NAME checks)

def bind(node):
    kind = node[0]
    if kind == 'num':
        return ('q', Q(node[1], ZERO))
    if kind == 'var':
        if node[1] not in variables:
            fail('NAME')
        return ('q', variables[node[1]])
    if kind == 'unit':
        u = resolve_unit(node[1])
        if u is None:
            fail('NAME')
        return ('q', u)
    if kind == 'neg':
        return ('neg', bind(node[1]))
    if kind == 'bin':
        return ('bin', node[1], bind(node[2]), bind(node[3]))
    if kind == 'pow':
        return ('pow', bind(node[1]), node[2])
    if kind == 'func':
        return ('func', node[1], bind(node[2]))
    raise RuntimeError(kind)


# ---------------------------------------------------------------- evaluation

def dadd(a, b):
    return tuple(x + y for x, y in zip(a, b))


def dsub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def dscale(a, k):
    return tuple(x * k for x in a)


def iroot(n, k):
    """floor of the k-th root of n >= 0."""
    if n < 2:
        return n
    x = 1 << ((n.bit_length() + k - 1) // k)
    while True:
        y = ((k - 1) * x + n // (x ** (k - 1))) // k
        if y >= x:
            return x
        x = y


def qpow(a, e):
    """a ** e for a Fraction exponent e (whole, or p/q with 2 <= q <= 9)."""
    if e.denominator == 1:
        n = e.numerator
        if a.v == 0 and n < 0:
            fail('DIVZERO')
        return Q(a.v ** n, dscale(a.d, n))
    p = e.numerator
    q = e.denominator
    if a.v == 0:
        if p < 0:
            fail('DIVZERO')
        return Q(Fraction(0), dscale(a.d, e))
    w = a.v ** p
    neg = w < 0
    if neg and q % 2 == 0:
        fail('DOMAIN')
    m = -w if neg else w
    rn = iroot(m.numerator, q)
    if rn ** q != m.numerator:
        fail('IRRATIONAL')
    rd = iroot(m.denominator, q)
    if rd ** q != m.denominator:
        fail('IRRATIONAL')
    r = Fraction(rn, rd)
    if neg:
        r = -r
    return Q(r, dscale(a.d, e))


def ev(node):
    kind = node[0]
    if kind == 'q':
        return node[1]
    if kind == 'neg':
        a = ev(node[1])
        return Q(-a.v, a.d)
    if kind == 'bin':
        op = node[1]
        a = ev(node[2])
        b = ev(node[3])
        if op == '+' or op == '-':
            if a.d != b.d:
                fail('DIMENSION')
            return Q(a.v + b.v if op == '+' else a.v - b.v, a.d)
        if op == '*':
            return Q(a.v * b.v, dadd(a.d, b.d))
        # division
        if b.v == 0:
            fail('DIVZERO')
        return Q(a.v / b.v, dsub(a.d, b.d))
    if kind == 'pow':
        return qpow(ev(node[1]), node[2])
    if kind == 'func':
        a = ev(node[2])
        if node[1] == 'abs':
            return Q(abs(a.v), a.d)
        return qpow(a, Fraction(1, 2))
    raise RuntimeError(kind)


# ---------------------------------------------------------------- formatting

def floor_log10(a):
    """floor(log10(a)) for a Fraction a > 0, without huge str() calls."""
    est = int(math.floor((a.numerator.bit_length() - a.denominator.bit_length()) * LOG10_2))
    e = est
    while Fraction(10) ** e > a:
        e -= 1
    while Fraction(10) ** (e + 1) <= a:
        e += 1
    return e


def round_sig(a):
    """a > 0. Returns (m, e): m is a 12-digit integer, value ~ m * 10**(e-11)."""
    e = floor_log10(a)
    scaled = a * Fraction(10) ** (11 - e)
    m = round(scaled)  # half to even
    if m >= 10 ** 12:
        m //= 10
        e += 1
    return m, e


def fmt_num(x):
    if x == 0:
        return '0'
    neg = x < 0
    a = -x if neg else x
    m, e = round_sig(a)
    D = str(m)
    if e < -6 or e > 14:
        frac = D[1:].rstrip('0')
        body = D[0] + ('.' + frac if frac else '') + 'e' + str(e)
    else:
        p = e + 1
        if p <= 0:
            ip = '0'
            fp = '0' * (-p) + D
        elif p >= 12:
            ip = D + '0' * (p - 12)
            fp = ''
        else:
            ip = D[:p]
            fp = D[p:]
        fp = fp.rstrip('0')
        body = ip + ('.' + fp if fp else '')
    return '-' + body if neg else body


def fmt_plain(x):
    """Exact plain decimal notation of a terminating decimal Fraction."""
    neg = x < 0
    a = -x if neg else x
    ip = a.numerator // a.denominator
    rem = a - ip
    digits = []
    while rem != 0:
        rem *= 10
        dg = rem.numerator // rem.denominator
        digits.append(str(dg))
        rem -= dg
    s = str(ip)
    if digits:
        s += '.' + ''.join(digits)
    if neg and s != '0':
        s = '-' + s
    return s


def fmt_exp(e):
    if e.denominator == 1:
        return str(e.numerator)
    return '(%d/%d)' % (e.numerator, e.denominator)


def dim_parts(d):
    out = []
    for name, e in zip(BASE, d):
        if e == 0:
            continue
        if e == 1:
            out.append(name)
        else:
            out.append(name + '^' + fmt_exp(e))
    return out


def fmt_list(q, names, qs):
    """SHOW expr IN u1, u2, ...  (units already checked)."""
    A = abs(q.v)
    mags = [abs(u.v) for u in qs]
    last = mags[-1]
    x = A / last
    if x == 0:
        T = Fraction(0)
    else:
        m, e = round_sig(x)
        T = Fraction(m) * Fraction(10) ** (e - 11)
    rem = T
    parts = []
    for i in range(len(qs) - 1):
        K = mags[i] / last  # whole number by the UNITS check
        cnt = rem // K
        rem -= cnt * K
        if cnt != 0:
            parts.append(str(cnt) + ' ' + names[i])
    parts.append(fmt_plain(rem) + ' ' + names[-1])
    if q.v < 0:
        parts[0] = '-' + parts[0]
    return ' '.join(parts)


def do_show(expr, names):
    bound = bind(expr)
    qs = None
    if names is not None:
        qs = []
        for n in names:
            u = resolve_unit(n)
            if u is None:
                fail('NAME')
            qs.append(u)
    q = ev(bound)
    if names is None:
        return ' '.join([fmt_num(q.v)] + dim_parts(q.d))
    for u in qs:
        if u.d != q.d:
            fail('DIMENSION')
    if len(qs) == 1:
        u = qs[0]
        if u.v == 0:
            fail('DIVZERO')
        return fmt_num(q.v / u.v) + ' ' + names[0]
    for i in range(len(qs) - 1):
        a = qs[i].v
        b = qs[i + 1].v
        if b == 0:
            fail('UNITS')
        r = a / b
        if r <= 0 or r.denominator != 1:
            fail('UNITS')
    return fmt_list(q, names, qs)


# ---------------------------------------------------------------- commands

def execute(cmd):
    kind = cmd[0]
    if kind == 'UNIT':
        _, name, expr = cmd
        if name in units:
            fail('NAME')
        units[name] = ev(bind(expr))
        return None
    if kind == 'PREFIX':
        _, name, expr = cmd
        if name in prefixes:
            fail('NAME')
        q = ev(bind(expr))
        if q.d != ZERO:
            fail('DIMENSION')
        if q.v == 0:
            fail('DIVZERO')
        prefixes[name] = q.v
        return None
    if kind == 'LET':
        _, name, expr = cmd
        variables[name] = ev(bind(expr))
        return None
    if kind == 'SHOW':
        return do_show(cmd[1], cmd[2])
    raise RuntimeError(kind)


def run_line(line):
    toks = tokenize(line)
    if not toks:
        return None
    cmd = parse_command(toks)
    return execute(cmd)


def main():
    if hasattr(sys, 'set_int_max_str_digits'):
        sys.set_int_max_str_digits(0)
    sys.setrecursionlimit(20000)
    data = sys.stdin.read()
    out = []
    for raw in data.split('\n'):
        line = raw.rstrip('\r')
        if not line.strip():
            continue
        try:
            res = run_line(line)
        except CalcError as err:
            res = 'ERROR ' + err.kind
        except RecursionError:
            res = 'ERROR SYNTAX'
        except ZeroDivisionError:
            res = 'ERROR DIVZERO'
        if res is not None:
            out.append(res)
    if out:
        sys.stdout.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
