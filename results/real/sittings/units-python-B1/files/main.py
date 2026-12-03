#!/usr/bin/env python3
"""A calculator that knows units.

Reads commands from standard input (one per line) and writes results to
standard output. All arithmetic is exact (fractions), and every quantity
carries a dimension: exact fractional exponents of the base units.
"""

import re
import sys
from fractions import Fraction

try:
    sys.set_int_max_str_digits(0)  # no limit on big integer <-> str conversion
except AttributeError:
    pass

BASE_UNITS = ['m', 'kg', 's', 'A', 'K', 'mol', 'bit']
NDIM = len(BASE_UNITS)
ZERO = Fraction(0)
ONE = Fraction(1)
ZERO_DIM = (ZERO,) * NDIM
MAX_EXP = 60
MAX_DENOM = 9
KEYWORDS = ('UNIT', 'PREFIX', 'LET', 'SHOW')

NUM_RE = re.compile(r'[0-9]+(?:\.[0-9]+)?(?:e[+-]?[0-9]+)?')
VAR_RE = re.compile(r'\$[A-Za-z]+')
WORD_RE = re.compile(r'[A-Za-z]+')
OP_CHARS = '+-*/^()=,'
UNIT_NAME_MAX = 12


class CalcError(Exception):
    def __init__(self, kind):
        super().__init__(kind)
        self.kind = kind


def err(kind):
    return CalcError(kind)


class Q:
    """An exact quantity: value in SI base units, and dimension exponents."""
    __slots__ = ('v', 'd')

    def __init__(self, v, d):
        self.v = v  # Fraction
        self.d = d  # tuple of NDIM Fractions


def base_quantity(index):
    d = [ZERO] * NDIM
    d[index] = ONE
    return Q(ONE, tuple(d))


BASE = {name: base_quantity(i) for i, name in enumerate(BASE_UNITS)}
UNITS = {}     # defined unit name -> Q
PREFIXES = {}  # prefix name -> Fraction (pure number)
VARS = {}      # '$name' -> Q


class Node:
    def __init__(self, kind, **fields):
        self.kind = kind
        self.__dict__.update(fields)


# ---------------------------------------------------------------- tokens

def tokenize(line):
    toks = []
    pos = 0
    n = len(line)
    while pos < n:
        c = line[pos]
        if c.isspace():
            pos += 1
            continue
        m = NUM_RE.match(line, pos)
        if m:
            toks.append(('num', m.group()))
            pos = m.end()
            continue
        m = VAR_RE.match(line, pos)
        if m:
            toks.append(('var', m.group()))
            pos = m.end()
            continue
        m = WORD_RE.match(line, pos)
        if m:
            toks.append(('word', m.group()))
            pos = m.end()
            continue
        if c in OP_CHARS:
            toks.append(('op', c))
            pos += 1
            continue
        raise err('SYNTAX')
    return toks


# ---------------------------------------------------------------- parser

class Parser:
    def __init__(self, toks):
        self.toks = toks
        self.pos = 0

    def peek(self):
        return self.toks[self.pos] if self.pos < len(self.toks) else None

    def advance(self):
        tok = self.peek()
        if tok is None:
            raise err('SYNTAX')
        self.pos += 1
        return tok

    def at_op(self, ch):
        return self.peek() == ('op', ch)

    def at_word(self, w):
        return self.peek() == ('word', w)

    def expect_op(self, ch):
        if not self.at_op(ch):
            raise err('SYNTAX')
        self.pos += 1

    def finished(self):
        return self.pos >= len(self.toks)

    # sum: product { (+|-) product }
    def parse_sum(self):
        node = self.parse_product()
        while self.at_op('+') or self.at_op('-'):
            op = self.advance()[1]
            right = self.parse_product()
            node = Node('bin', op=op, l=node, r=right)
        return node

    # product: factor { (* | / | per) factor }
    def parse_product(self):
        node = self.parse_factor()
        while True:
            if self.at_op('*') or self.at_op('/'):
                op = self.advance()[1]
            elif self.at_word('per'):
                self.advance()
                op = '/'
            else:
                return node
            right = self.parse_factor()
            node = Node('bin', op=op, l=node, r=right)

    # factor: sign factor | juxta
    def parse_factor(self):
        if self.at_op('-') or self.at_op('+'):
            op = self.advance()[1]
            x = self.parse_factor()
            return Node('neg', x=x) if op == '-' else x
        return self.parse_juxta()

    # juxta: power { power }   (a number may only stand first)
    def parse_juxta(self):
        items = [self.parse_power()]
        while True:
            tok = self.peek()
            if tok is None:
                break
            kind, text = tok
            if kind == 'num':
                raise err('SYNTAX')
            if kind == 'var' or (kind == 'word' and text != 'per') or tok == ('op', '('):
                items.append(self.parse_power())
            else:
                break
        if len(items) == 1:
            return items[0]
        return Node('juxta', items=items)

    # power: atom [ ^ exponent ]
    def parse_power(self):
        base = self.parse_atom()
        if self.at_op('^'):
            self.advance()
            return Node('pow', x=base, p=self.parse_exponent())
        return base

    def parse_atom(self):
        tok = self.advance()
        kind, text = tok
        if kind == 'num':
            return Node('num', v=Fraction(text))
        if kind == 'var':
            return Node('var', name=text)
        if tok == ('op', '('):
            x = self.parse_sum()
            self.expect_op(')')
            return x
        if kind == 'word':
            if text == 'per':
                raise err('SYNTAX')
            if text in ('sqrt', 'abs') and self.at_op('('):
                self.advance()
                x = self.parse_sum()
                self.expect_op(')')
                return Node('func', fn=text, x=x)
            return Node('unit', name=text)
        raise err('SYNTAX')

    def take_minus(self):
        if self.at_op('-'):
            self.advance()
            return True
        return False

    def int_literal(self):
        tok = self.advance()
        if tok[0] != 'num' or not tok[1].isdigit():
            raise err('SYNTAX')
        return int(tok[1])

    # exponent: [-]whole | ( [-]whole / whole )
    def parse_exponent(self):
        if self.at_op('('):
            self.advance()
            neg = self.take_minus()
            num = self.int_literal()
            self.expect_op('/')
            den = self.int_literal()
            self.expect_op(')')
            if den == 0:
                raise err('SYNTAX')
            p = Fraction(-num if neg else num, den)
            if p.denominator > MAX_DENOM:
                raise err('SYNTAX')
        else:
            neg = self.take_minus()
            num = self.int_literal()
            p = Fraction(-num if neg else num)
        if p < -MAX_EXP or p > MAX_EXP:
            raise err('SYNTAX')
        return p


def parse_expr(toks):
    p = Parser(toks)
    node = p.parse_sum()
    if not p.finished():
        raise err('SYNTAX')
    return node


def parse_in_list(toks):
    """Parses `unit {, unit}` after IN; returns the names as written."""
    if not toks or toks[0][0] != 'word' or toks[0][1] == 'per':
        raise err('SYNTAX')
    names = [toks[0][1]]
    j = 1
    while j < len(toks):
        if toks[j] != ('op', ','):
            raise err('SYNTAX')
        if j + 1 >= len(toks) or toks[j + 1][0] != 'word' or toks[j + 1][1] == 'per':
            raise err('SYNTAX')
        names.append(toks[j + 1][1])
        j += 2
    return names


# ---------------------------------------------------------------- names

def direct_unit(name):
    if name in UNITS:
        return UNITS[name]
    return BASE.get(name)


def prefixed_unit(name):
    # Longest prefix whose rest is a (directly named) unit; only one prefix.
    for i in range(len(name) - 1, 0, -1):
        pre = name[:i]
        if pre in PREFIXES:
            u = direct_unit(name[i:])
            if u is not None:
                return Q(PREFIXES[pre] * u.v, u.d)
    return None


def resolve_unit(name):
    q = direct_unit(name)
    if q is None:
        q = prefixed_unit(name)
    if q is None and len(name) > 1 and name.endswith('s'):
        stem = name[:-1]
        q = direct_unit(stem)
        if q is None:
            q = prefixed_unit(stem)
    return q


def check_names(node):
    """Resolves every unit and variable name in the tree (NAME errors)."""
    k = node.kind
    if k == 'num':
        return
    if k == 'unit':
        q = resolve_unit(node.name)
        if q is None:
            raise err('NAME')
        node.q = q
    elif k == 'var':
        if node.name not in VARS:
            raise err('NAME')
        node.q = VARS[node.name]
    elif k == 'juxta':
        for item in node.items:
            check_names(item)
    elif k == 'bin':
        check_names(node.l)
        check_names(node.r)
    else:  # neg, pow, func
        check_names(node.x)


# ---------------------------------------------------------------- arithmetic

def iroot(n, k):
    """Exact integer k-th root of n >= 0, or None if not exact."""
    if n < 2:
        return n
    x = 1 << ((n.bit_length() + k - 1) // k)  # an upper bound on the root
    while True:
        y = ((k - 1) * x + n // (x ** (k - 1))) // k
        if y >= x:
            break
        x = y
    return x if x ** k == n else None


def exact_root(w, k):
    """Exact k-th root of a rational w (k odd if w < 0), or None."""
    if w < 0:
        r = exact_root(-w, k)
        return None if r is None else -r
    a = iroot(w.numerator, k)
    b = iroot(w.denominator, k)
    if a is None or b is None:
        return None
    return Fraction(a, b)


def qpow(x, p):
    """x ^ p for a reduced Fraction p = n/q."""
    n = p.numerator
    q = p.denominator
    if x.v == 0 and n < 0:
        raise err('DIVZERO')
    w = x.v ** n
    d = tuple(e * p for e in x.d)
    if q == 1:
        return Q(w, d)
    if w < 0 and q % 2 == 0:
        raise err('DOMAIN')
    r = exact_root(w, q)
    if r is None:
        raise err('IRRATIONAL')
    return Q(r, d)


def ev(node):
    k = node.kind
    if k == 'num':
        return Q(node.v, ZERO_DIM)
    if k == 'unit' or k == 'var':
        return node.q
    if k == 'neg':
        x = ev(node.x)
        return Q(-x.v, x.d)
    if k == 'func':
        x = ev(node.x)
        if node.fn == 'abs':
            return Q(abs(x.v), x.d)
        return qpow(x, Fraction(1, 2))
    if k == 'pow':
        return qpow(ev(node.x), node.p)
    if k == 'juxta':
        acc = ev(node.items[0])
        for item in node.items[1:]:
            b = ev(item)
            acc = Q(acc.v * b.v, tuple(x + y for x, y in zip(acc.d, b.d)))
        return acc
    # binary operator: left operand, right operand, then the operation
    a = ev(node.l)
    b = ev(node.r)
    op = node.op
    if op == '+' or op == '-':
        if a.d != b.d:
            raise err('DIMENSION')
        return Q(a.v + b.v if op == '+' else a.v - b.v, a.d)
    if op == '*':
        return Q(a.v * b.v, tuple(x + y for x, y in zip(a.d, b.d)))
    if b.v == 0:
        raise err('DIVZERO')
    return Q(a.v / b.v, tuple(x - y for x, y in zip(a.d, b.d)))


# ---------------------------------------------------------------- formatting

def round12(a):
    """For a > 0: returns (N, E) with 10^11 <= N < 10^12 such that a rounded to
    12 significant digits (half to even) equals N * 10^(E-11)."""
    num, den = a.numerator, a.denominator
    E = int((num.bit_length() - den.bit_length()) * 0.30102999566398120)
    while a < Fraction(10) ** E:
        E -= 1
    while a >= Fraction(10) ** (E + 1):
        E += 1
    s = 11 - E
    if s >= 0:
        m, d = num * 10 ** s, den
    else:
        m, d = num, den * 10 ** (-s)
    q, r = divmod(m, d)
    if 2 * r > d or (2 * r == d and q % 2 == 1):
        q += 1
    if q == 10 ** 12:
        q = 10 ** 11
        E += 1
    return q, E


def fmt_num(v):
    """A number rounded to 12 significant digits, in the required notation."""
    if v == 0:
        return '0'
    sign = '-' if v < 0 else ''
    a = -v if v < 0 else v
    N, E = round12(a)
    if E < -6 or E > 14:
        digits = str(N).rstrip('0')
        mant = digits[0] + ('.' + digits[1:] if len(digits) > 1 else '')
        body = '%se%d' % (mant, E)
    else:
        k = E - 11  # exponent of the last digit of N
        if k >= 0:
            body = str(N) + '0' * k
        else:
            d = -k
            s = str(N).rjust(d + 1, '0')
            ip = s[:-d]
            fp = s[-d:].rstrip('0')
            body = ip + ('.' + fp if fp else '')
    return sign + body


def plain_exact(x):
    """A non-negative Fraction with a finite decimal expansion, in plain
    notation without trailing zeros in the decimals."""
    if x.denominator == 1:
        return str(x.numerator)
    den = x.denominator
    a = 0
    t = den
    while t % 2 == 0:
        t //= 2
        a += 1
    b = 0
    while t % 5 == 0:
        t //= 5
        b += 1
    d = max(a, b)
    n = x.numerator * 10 ** d // den
    s = str(n).rjust(d + 1, '0')
    ip = s[:-d]
    fp = s[-d:].rstrip('0')
    return ip + ('.' + fp if fp else '')


def units_str(d):
    parts = []
    for name, e in zip(BASE_UNITS, d):
        if e == 0:
            continue
        if e == 1:
            parts.append(name)
        elif e.denominator == 1:
            parts.append('%s^%d' % (name, e.numerator))
        else:
            parts.append('%s^(%d/%d)' % (name, e.numerator, e.denominator))
    return ' '.join(parts)


def format_list(v, in_units):
    """Value split into whole parts of several units, the last one rounded."""
    last_name, last_u = in_units[-1]
    scale = abs(last_u.v)
    a = abs(v) / scale
    if a == 0:
        r = ZERO
    else:
        N, E = round12(a)
        r = Fraction(N) * Fraction(10) ** (E - 11)
    rem = r
    out = []
    for name, u in in_units[:-1]:
        c = abs(u.v) / scale  # a positive whole number
        p = rem // c
        rem = rem - p * c
        if p != 0:
            out.append('%d %s' % (p, name))
    out.append('%s %s' % (plain_exact(rem), last_name))
    s = ' '.join(out)
    if v < 0:
        s = '-' + s
    return s


def format_show(x, in_units):
    if in_units is None:
        s = fmt_num(x.v)
        u = units_str(x.d)
        return s + (' ' + u if u else '')
    for _, u in in_units:
        if u.d != x.d:
            raise err('DIMENSION')
    if len(in_units) == 1:
        name, u = in_units[0]
        if u.v == 0:
            raise err('DIVZERO')
        return fmt_num(x.v / u.v) + ' ' + name
    for (_, u1), (_, u2) in zip(in_units, in_units[1:]):
        if u2.v == 0:
            raise err('UNITS')
        ratio = u1.v / u2.v
        if ratio <= 0 or ratio.denominator != 1:
            raise err('UNITS')
    return format_list(x.v, in_units)


# ---------------------------------------------------------------- commands

def handle(line):
    """Runs one command line. Returns the output line, or None if it prints nothing."""
    toks = tokenize(line)
    if not toks:
        return None
    if toks[0][0] != 'word' or toks[0][1] not in KEYWORDS:
        raise err('SYNTAX')
    kw = toks[0][1]

    if kw in ('UNIT', 'PREFIX'):
        if len(toks) < 3 or toks[1][0] != 'word' or toks[2] != ('op', '='):
            raise err('SYNTAX')
        name = toks[1][1]
        if name == 'per' or (kw == 'UNIT' and len(name) > UNIT_NAME_MAX):
            raise err('SYNTAX')
        expr = parse_expr(toks[3:])
        if kw == 'UNIT':
            if name in UNITS or name in BASE:
                raise err('NAME')
            check_names(expr)
            UNITS[name] = ev(expr)
        else:
            if name in PREFIXES:
                raise err('NAME')
            check_names(expr)
            q = ev(expr)
            if q.d != ZERO_DIM:
                raise err('DIMENSION')
            if q.v == 0:
                raise err('DIVZERO')
            PREFIXES[name] = q.v
        return None

    if kw == 'LET':
        if len(toks) < 3 or toks[1][0] != 'var' or toks[2] != ('op', '='):
            raise err('SYNTAX')
        expr = parse_expr(toks[3:])
        check_names(expr)
        VARS[toks[1][1]] = ev(expr)
        return None

    # SHOW expr [IN unit {, unit}]
    cut = None
    for j, tok in enumerate(toks):
        if tok == ('word', 'IN'):
            cut = j
            break
    if cut is None:
        expr = parse_expr(toks[1:])
        in_names = None
    else:
        expr = parse_expr(toks[1:cut])
        in_names = parse_in_list(toks[cut + 1:])
    check_names(expr)
    in_units = None
    if in_names is not None:
        in_units = []
        for name in in_names:
            q = resolve_unit(name)
            if q is None:
                raise err('NAME')
            in_units.append((name, q))
    x = ev(expr)
    return format_show(x, in_units)


def main():
    sys.setrecursionlimit(20000)
    raw = sys.stdin.buffer.read().decode('utf-8', errors='replace')
    out = []
    for line in raw.split('\n'):
        line = line.rstrip('\r')
        if not line.strip():
            continue
        try:
            res = handle(line)
        except CalcError as e:
            res = 'ERROR ' + e.kind
        if res is not None:
            out.append(res)
    if out:
        sys.stdout.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
