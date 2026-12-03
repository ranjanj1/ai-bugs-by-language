import sys
import threading
from functools import cmp_to_key

INT_MIN = -(1 << 63)
INT_MAX = (1 << 63) - 1
TWO63 = 1 << 63


class SqlError(Exception):
    def __init__(self, kind):
        super().__init__(kind)
        self.kind = kind


def fail(kind):
    raise SqlError(kind)


KEYWORDS = frozenset([
    'TABLE', 'INSERT', 'VALUES', 'SELECT', 'DISTINCT', 'FROM', 'WHERE', 'GROUP', 'BY',
    'HAVING', 'ORDER', 'LIMIT', 'OFFSET', 'AS', 'JOIN', 'LEFT', 'ON', 'AND', 'OR',
    'NOT', 'IS', 'NULL', 'IN', 'BETWEEN', 'LIKE', 'CASE', 'WHEN', 'THEN', 'ELSE', 'END',
    'ASC', 'DESC', 'COALESCE', 'LENGTH', 'UPPER', 'ABS', 'COUNT', 'SUM', 'MIN', 'MAX',
])
FUNCS = frozenset(['COALESCE', 'LENGTH', 'UPPER', 'ABS', 'COUNT', 'SUM', 'MIN', 'MAX'])
AGGS = frozenset(['COUNT', 'SUM', 'MIN', 'MAX'])
CMP_SET = frozenset(['=', '<>', '<', '<=', '>', '>='])
CMP_OPS = {
    '=': lambda c: c == 0,
    '<>': lambda c: c != 0,
    '<': lambda c: c < 0,
    '<=': lambda c: c <= 0,
    '>': lambda c: c > 0,
    '>=': lambda c: c >= 0,
}
UPPER_MAP = {ord(c): ord(c) - 32 for c in 'abcdefghijklmnopqrstuvwxyz'}
LETTERS = frozenset('ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz')
DIGITS = frozenset('0123456789')
IDCHARS = LETTERS | DIGITS | frozenset('_')
SPACES = frozenset(' \t\r\x0b\x0c')
SYMBOLS1 = frozenset('(),.*+-/%=<>')
SYMBOLS2 = frozenset(['||', '<>', '<=', '>='])
EOF_TOK = ('EOF', None)


# ---------------------------------------------------------------- tokenizer

def tokenize(s):
    toks = []
    i = 0
    n = len(s)
    while i < n:
        c = s[i]
        if c in SPACES:
            i += 1
        elif c in LETTERS:
            j = i + 1
            while j < n and s[j] in IDCHARS:
                j += 1
            word = s[i:j]
            up = word.upper()
            if up in KEYWORDS:
                toks.append(('KW', up))
            else:
                toks.append(('ID', word))
            i = j
        elif c in DIGITS:
            j = i
            while j < n and s[j] in DIGITS:
                j += 1
            digits = s[i:j].lstrip('0') or '0'
            # longer than any 64-bit value: mark as out of range
            val = int(digits) if len(digits) <= 20 else (1 << 64)
            toks.append(('NUM', val))
            i = j
        elif c == "'":
            j = i + 1
            buf = []
            while True:
                if j >= n:
                    fail('SYNTAX')
                ch = s[j]
                if ch == "'":
                    if j + 1 < n and s[j + 1] == "'":
                        buf.append("'")
                        j += 2
                        continue
                    j += 1
                    break
                buf.append(ch)
                j += 1
            toks.append(('STR', ''.join(buf)))
            i = j
        else:
            two = s[i:i + 2]
            if two in SYMBOLS2:
                toks.append(('OP', two))
                i += 2
            elif c in SYMBOLS1:
                toks.append(('OP', c))
                i += 1
            else:
                fail('SYNTAX')
    return toks


def tok_key(t):
    k, v = t
    if k == 'STR':
        return 'S' + repr(v)
    if k == 'NUM':
        return 'N' + str(v)
    return k[0] + str(v)  # KW, ID, OP


def canon_of(toks):
    return '\x01'.join(tok_key(t) for t in toks)


# ---------------------------------------------------------------- AST

class Node:
    __slots__ = ('kind', 'kids', 'val', 'extra', 'span', 'canon', 'idx')

    def __init__(self, kind, kids, val, extra, span, canon):
        self.kind = kind
        self.kids = kids
        self.val = val
        self.extra = extra
        self.span = span
        self.canon = canon
        self.idx = None


class Query:
    def __init__(self):
        self.distinct = False
        self.star = False
        self.items = []      # (expr, as-name or None)
        self.first = None    # (table, alias)
        self.joins = []      # (is_left, table, alias, cond)
        self.where = None
        self.group = []
        self.having = None
        self.order = []      # (expr, desc)
        self.limit = None
        self.offset = 0


# ---------------------------------------------------------------- parser

class Parser:
    def __init__(self, toks):
        self.t = toks
        self.p = 0

    def peek(self, k=0):
        i = self.p + k
        return self.t[i] if i < len(self.t) else EOF_TOK

    def isk(self, word, k=0):
        return self.peek(k) == ('KW', word)

    def iso(self, sym):
        return self.peek() == ('OP', sym)

    def expect_kw(self, word):
        if not self.isk(word):
            fail('SYNTAX')
        self.p += 1

    def expect_op(self, sym):
        if not self.iso(sym):
            fail('SYNTAX')
        self.p += 1

    def expect_id(self):
        t = self.peek()
        if t[0] != 'ID':
            fail('SYNTAX')
        self.p += 1
        return t[1]

    def done(self):
        return self.p >= len(self.t)

    def mk(self, kind, kids, s, val=None, extra=None):
        e = self.p
        return Node(kind, kids, val, extra, (s, e), canon_of(self.t[s:e]))

    # expressions, loosest first
    def parse_expr(self, agg):
        s = self.p
        left = self.parse_and(agg)
        while self.isk('OR'):
            self.p += 1
            right = self.parse_and(agg)
            left = self.mk('or', [left, right], s)
        return left

    def parse_and(self, agg):
        s = self.p
        left = self.parse_not(agg)
        while self.isk('AND'):
            self.p += 1
            right = self.parse_not(agg)
            left = self.mk('and', [left, right], s)
        return left

    def parse_not(self, agg):
        s = self.p
        if self.isk('NOT'):
            self.p += 1
            e = self.parse_not(agg)
            return self.mk('not', [e], s)
        return self.parse_cmp(agg)

    def parse_cmp(self, agg):
        s = self.p
        left = self.parse_add(agg)
        t = self.peek()
        if t[0] == 'OP' and t[1] in CMP_SET:
            self.p += 1
            right = self.parse_add(agg)
            return self.mk('cmp', [left, right], s, val=t[1])
        if t == ('KW', 'IS'):
            self.p += 1
            neg = False
            if self.isk('NOT'):
                self.p += 1
                neg = True
            self.expect_kw('NULL')
            return self.mk('isnull', [left], s, val=neg)
        neg = False
        if t == ('KW', 'NOT') and self.peek(1)[0] == 'KW' and self.peek(1)[1] in ('IN', 'BETWEEN', 'LIKE'):
            neg = True
            self.p += 1
            t = self.peek()
        if t == ('KW', 'IN'):
            self.p += 1
            self.expect_op('(')
            items = [self.parse_expr(agg)]
            while self.iso(','):
                self.p += 1
                items.append(self.parse_expr(agg))
            self.expect_op(')')
            return self.mk('in', [left] + items, s, val=neg)
        if t == ('KW', 'BETWEEN'):
            self.p += 1
            lo = self.parse_add(agg)
            self.expect_kw('AND')
            hi = self.parse_add(agg)
            return self.mk('between', [left, lo, hi], s, val=neg)
        if t == ('KW', 'LIKE'):
            self.p += 1
            pat = self.parse_add(agg)
            return self.mk('like', [left, pat], s, val=neg)
        return left

    def parse_add(self, agg):
        s = self.p
        left = self.parse_mul(agg)
        while True:
            t = self.peek()
            if t[0] == 'OP' and t[1] in ('+', '-', '||'):
                self.p += 1
                right = self.parse_mul(agg)
                left = self.mk('arith', [left, right], s, val=t[1])
            else:
                break
        return left

    def parse_mul(self, agg):
        s = self.p
        left = self.parse_unary(agg)
        while True:
            t = self.peek()
            if t[0] == 'OP' and t[1] in ('*', '/', '%'):
                self.p += 1
                right = self.parse_unary(agg)
                left = self.mk('arith', [left, right], s, val=t[1])
            else:
                break
        return left

    def parse_unary(self, agg):
        s = self.p
        if self.iso('-'):
            self.p += 1
            e = self.parse_unary(agg)
            return self.mk('neg', [e], s)
        return self.parse_primary(agg)

    def parse_primary(self, agg):
        s = self.p
        t = self.peek()
        k, v = t
        if k == 'NUM':
            if v > INT_MAX:
                fail('SYNTAX')
            self.p += 1
            return self.mk('lit', [], s, val=v)
        if k == 'STR':
            self.p += 1
            return self.mk('lit', [], s, val=v)
        if t == ('KW', 'NULL'):
            self.p += 1
            return self.mk('lit', [], s, val=None)
        if t == ('OP', '('):
            self.p += 1
            e = self.parse_expr(agg)
            self.expect_op(')')
            return e
        if t == ('KW', 'CASE'):
            return self.parse_case(agg)
        if k == 'KW' and v in FUNCS:
            self.p += 1
            self.expect_op('(')
            return self.parse_call(v, agg, s)
        if k == 'ID':
            self.p += 1
            if self.iso('('):
                self.p += 1
                args = []
                if not self.iso(')'):
                    args.append(self.parse_expr(agg))
                    while self.iso(','):
                        self.p += 1
                        args.append(self.parse_expr(agg))
                self.expect_op(')')
                return self.mk('unknown', args, s, val=v)
            if self.iso('.'):
                self.p += 1
                col = self.expect_id()
                return self.mk('col', [], s, val=(v, col))
            return self.mk('col', [], s, val=(None, v))
        fail('SYNTAX')

    def parse_call(self, fname, agg, s):
        if fname in AGGS:
            if not agg:
                fail('SYNTAX')
            if fname == 'COUNT' and self.iso('*'):
                self.p += 1
                self.expect_op(')')
                return self.mk('agg', [], s, val='COUNT', extra='star')
            extra = None
            if fname == 'COUNT' and self.isk('DISTINCT'):
                self.p += 1
                extra = 'distinct'
            arg = self.parse_expr(False)
            self.expect_op(')')
            return self.mk('agg', [arg], s, val=fname, extra=extra)
        args = []
        if not self.iso(')'):
            args.append(self.parse_expr(agg))
            while self.iso(','):
                self.p += 1
                args.append(self.parse_expr(agg))
        self.expect_op(')')
        if fname == 'COALESCE':
            ok = len(args) >= 1
        else:  # LENGTH, UPPER, ABS
            ok = len(args) == 1
        if not ok:
            fail('SYNTAX')
        return self.mk('func', args, s, val=fname)

    def parse_case(self, agg):
        s = self.p
        self.p += 1
        kids = []
        if not self.isk('WHEN'):
            fail('SYNTAX')
        while self.isk('WHEN'):
            self.p += 1
            c = self.parse_expr(agg)
            self.expect_kw('THEN')
            r = self.parse_expr(agg)
            kids.append(c)
            kids.append(r)
        has_else = False
        if self.isk('ELSE'):
            self.p += 1
            kids.append(self.parse_expr(agg))
            has_else = True
        self.expect_kw('END')
        return self.mk('case', kids, s, val=has_else)


def parse_lit(p):
    neg = False
    if p.iso('-'):
        p.p += 1
        neg = True
    t = p.peek()
    if t[0] == 'NUM':
        p.p += 1
        v = t[1]
        if neg:
            if v > TWO63:
                fail('SYNTAX')
            return -v
        if v > INT_MAX:
            fail('SYNTAX')
        return v
    if not neg and t[0] == 'STR':
        p.p += 1
        return t[1]
    if not neg and t == ('KW', 'NULL'):
        p.p += 1
        return None
    fail('SYNTAX')


def parse_tref(p):
    name = p.expect_id()
    alias = name
    if p.isk('AS'):
        p.p += 1
        alias = p.expect_id()
    return name, alias


def parse_select(toks):
    p = Parser(toks)
    p.expect_kw('SELECT')
    q = Query()
    if p.isk('DISTINCT'):
        p.p += 1
        q.distinct = True
    if p.iso('*'):
        p.p += 1
        q.star = True
    else:
        q.items.append(parse_item(p))
        while p.iso(','):
            p.p += 1
            q.items.append(parse_item(p))
    p.expect_kw('FROM')
    q.first = parse_tref(p)
    while True:
        if p.isk('JOIN'):
            p.p += 1
            is_left = False
        elif p.isk('LEFT'):
            p.p += 1
            p.expect_kw('JOIN')
            is_left = True
        else:
            break
        name, alias = parse_tref(p)
        p.expect_kw('ON')
        cond = p.parse_expr(False)
        q.joins.append((is_left, name, alias, cond))
    if p.isk('WHERE'):
        p.p += 1
        q.where = p.parse_expr(False)
    if p.isk('GROUP'):
        p.p += 1
        p.expect_kw('BY')
        q.group.append(p.parse_expr(False))
        while p.iso(','):
            p.p += 1
            q.group.append(p.parse_expr(False))
    if p.isk('HAVING'):
        p.p += 1
        q.having = p.parse_expr(True)
    if p.isk('ORDER'):
        p.p += 1
        p.expect_kw('BY')
        while True:
            e = p.parse_expr(True)
            desc = False
            if p.isk('ASC'):
                p.p += 1
            elif p.isk('DESC'):
                p.p += 1
                desc = True
            q.order.append((e, desc))
            if p.iso(','):
                p.p += 1
                continue
            break
    if p.isk('LIMIT'):
        p.p += 1
        t = p.peek()
        if t[0] != 'NUM' or t[1] > INT_MAX:
            fail('SYNTAX')
        p.p += 1
        q.limit = t[1]
        if p.isk('OFFSET'):
            p.p += 1
            t = p.peek()
            if t[0] != 'NUM' or t[1] > INT_MAX:
                fail('SYNTAX')
            p.p += 1
            q.offset = t[1]
    if not p.done():
        fail('SYNTAX')
    return q


def parse_item(p):
    e = p.parse_expr(True)
    name = None
    if p.isk('AS'):
        p.p += 1
        name = p.expect_id()
    return (e, name)


def parse_table(toks):
    p = Parser(toks)
    p.p = 1
    name = p.expect_id()
    p.expect_op('(')
    cols = [p.expect_id()]
    while p.iso(','):
        p.p += 1
        cols.append(p.expect_id())
    p.expect_op(')')
    if not p.done():
        fail('SYNTAX')
    return name, cols


def parse_insert(toks):
    p = Parser(toks)
    p.p = 1
    name = p.expect_id()
    p.expect_kw('VALUES')
    rows = []
    while True:
        p.expect_op('(')
        row = [parse_lit(p)]
        while p.iso(','):
            p.p += 1
            row.append(parse_lit(p))
        p.expect_op(')')
        rows.append(row)
        if p.iso(','):
            p.p += 1
            continue
        break
    if not p.done():
        fail('SYNTAX')
    return name, rows


# ---------------------------------------------------------------- values

def truth(v):
    if v is None:
        return None
    if type(v) is str:
        fail('VALUE')
    return 1 if v != 0 else 0


def and3(a, b):
    if a == 0 or b == 0:
        return 0
    if a is None or b is None:
        return None
    return 1


def or3(a, b):
    if a == 1 or b == 1:
        return 1
    if a is None or b is None:
        return None
    return 0


def not3(a):
    if a is None:
        return None
    return 1 - a


def vcmp(a, b):
    """Total order on non-NULL values: numbers before texts."""
    ta = type(a) is str
    tb = type(b) is str
    if ta != tb:
        return 1 if ta else -1
    if a < b:
        return -1
    if a > b:
        return 1
    return 0


def vcmp_null(a, b):
    """ORDER BY order: NULL before everything."""
    if a is None:
        return 0 if b is None else -1
    if b is None:
        return 1
    return vcmp(a, b)


def cmp3(a, b, op):
    if a is None or b is None:
        return None
    return 1 if CMP_OPS[op](vcmp(a, b)) else 0


def keyof(v):
    if v is None:
        return (0, 0)
    if type(v) is str:
        return (2, v)
    return (1, v)


def text(v):
    return v if type(v) is str else str(v)


def chk(r):
    if r < INT_MIN or r > INT_MAX:
        fail('VALUE')
    return r


def arith(op, a, b):
    if op == '||':
        if a is None or b is None:
            return None
        return text(a) + text(b)
    if a is None or b is None:
        return None
    if type(a) is str or type(b) is str:
        fail('VALUE')
    if op == '+':
        return chk(a + b)
    if op == '-':
        return chk(a - b)
    if op == '*':
        return chk(a * b)
    if b == 0:
        return None
    if op == '/':
        q = abs(a) // abs(b)
        if (a < 0) != (b < 0):
            q = -q
        return chk(q)
    r = abs(a) % abs(b)  # '%': sign of the dividend
    if a < 0:
        r = -r
    return r


def like_match(s, p):
    si = 0
    pi = 0
    sn = len(s)
    pn = len(p)
    star_p = -1
    star_s = 0
    while si < sn:
        if pi < pn and p[pi] == '%':
            star_p = pi
            star_s = si
            pi += 1
        elif pi < pn and (p[pi] == '_' or p[pi] == s[si]):
            si += 1
            pi += 1
        elif star_p != -1:
            pi = star_p + 1
            star_s += 1
            si = star_s
        else:
            return False
    while pi < pn and p[pi] == '%':
        pi += 1
    return pi == pn


# ---------------------------------------------------------------- evaluation

def ev(n, row, grp, cache):
    k = n.kind
    if k == 'col':
        return row[n.idx]
    if k == 'lit':
        return n.val
    kids = n.kids
    if k == 'arith':
        a = ev(kids[0], row, grp, cache)
        b = ev(kids[1], row, grp, cache)
        return arith(n.val, a, b)
    if k == 'cmp':
        a = ev(kids[0], row, grp, cache)
        b = ev(kids[1], row, grp, cache)
        if a is None or b is None:
            return None
        return 1 if CMP_OPS[n.val](vcmp(a, b)) else 0
    if k == 'and':
        a = truth(ev(kids[0], row, grp, cache))
        b = truth(ev(kids[1], row, grp, cache))
        return and3(a, b)
    if k == 'or':
        a = truth(ev(kids[0], row, grp, cache))
        b = truth(ev(kids[1], row, grp, cache))
        return or3(a, b)
    if k == 'not':
        return not3(truth(ev(kids[0], row, grp, cache)))
    if k == 'neg':
        a = ev(kids[0], row, grp, cache)
        if a is None:
            return None
        if type(a) is str:
            fail('VALUE')
        return chk(-a)
    if k == 'isnull':
        a = ev(kids[0], row, grp, cache)
        r = a is None
        if n.val:
            r = not r
        return 1 if r else 0
    if k == 'in':
        a = ev(kids[0], row, grp, cache)
        vals = [ev(x, row, grp, cache) for x in kids[1:]]
        if a is None:
            r = None
        elif any(v is not None and vcmp(a, v) == 0 for v in vals):
            r = 1
        elif any(v is None for v in vals):
            r = None
        else:
            r = 0
        if n.val:
            r = not3(r)
        return r
    if k == 'between':
        a = ev(kids[0], row, grp, cache)
        lo = ev(kids[1], row, grp, cache)
        hi = ev(kids[2], row, grp, cache)
        r = and3(cmp3(a, lo, '>='), cmp3(a, hi, '<='))
        if n.val:
            r = not3(r)
        return r
    if k == 'like':
        a = ev(kids[0], row, grp, cache)
        p = ev(kids[1], row, grp, cache)
        if a is None or p is None:
            r = None
        else:
            r = 1 if like_match(text(a), text(p)) else 0
        if n.val:
            r = not3(r)
        return r
    if k == 'case':
        has_else = n.val
        npairs = (len(kids) - 1) // 2 if has_else else len(kids) // 2
        for i in range(npairs):
            if truth(ev(kids[2 * i], row, grp, cache)) == 1:
                return ev(kids[2 * i + 1], row, grp, cache)
        if has_else:
            return ev(kids[-1], row, grp, cache)
        return None
    if k == 'func':
        name = n.val
        if name == 'COALESCE':
            for x in kids:
                v = ev(x, row, grp, cache)
                if v is not None:
                    return v
            return None
        a = ev(kids[0], row, grp, cache)
        if a is None:
            return None
        if name == 'LENGTH':
            return len(text(a))
        if name == 'UPPER':
            return text(a).translate(UPPER_MAP)
        # ABS
        if type(a) is str:
            fail('VALUE')
        return chk(abs(a))
    if k == 'agg':
        if n in cache:
            return cache[n]
        r = compute_agg(n, grp)
        cache[n] = r
        return r
    fail('VALUE')


def compute_agg(n, grp):
    name = n.val
    if n.extra == 'star':
        return len(grp)
    vals = []
    arg = n.kids[0]
    for r in grp:
        v = ev(arg, r, None, None)
        if v is not None:
            vals.append(v)
    if name == 'COUNT':
        if n.extra == 'distinct':
            return len({keyof(v) for v in vals})
        return len(vals)
    if name == 'SUM':
        if any(type(v) is str for v in vals):
            fail('VALUE')
        if not vals:
            return None
        return chk(sum(vals))
    if not vals:
        return None
    best = vals[0]
    if name == 'MIN':
        for v in vals[1:]:
            if vcmp(v, best) < 0:
                best = v
    else:  # MAX
        for v in vals[1:]:
            if vcmp(v, best) > 0:
                best = v
    return best


# ---------------------------------------------------------------- SELECT

class Src:
    __slots__ = ('alias', 'cols', 'pos', 'offset', 'rows')

    def __init__(self, alias, cols, pos, offset, rows):
        self.alias = alias
        self.cols = cols
        self.pos = pos
        self.offset = offset
        self.rows = rows


def has_agg(n):
    if n.kind == 'agg':
        return True
    return any(has_agg(k) for k in n.kids)


def cover(n, gb, covered):
    """Every column outside aggregates must sit inside a GROUP BY expression."""
    if n.canon in gb:
        covered = True
    if n.kind == 'agg':
        return
    if n.kind == 'col' and not covered:
        fail('NAME')
    for k in n.kids:
        cover(k, gb, covered)


def run_select(q, tables):
    srcs = []
    seen = set()
    refs = [q.first] + [(name, alias) for (_, name, alias, _) in q.joins]
    off = 0
    for name, alias in refs:
        if name not in tables:
            fail('NAME')
        if alias in seen:
            fail('NAME')
        seen.add(alias)
        tb = tables[name]
        srcs.append(Src(alias, tb['cols'], tb['pos'], off, tb['rows']))
        off += len(tb['cols'])
    total = off

    def lookup(alias, name, nvis):
        if alias is None:
            found = []
            for s in srcs[:nvis]:
                k = s.pos.get(name)
                if k is not None:
                    found.append(s.offset + k)
            if len(found) != 1:
                fail('NAME')
            return found[0]
        for s in srcs[:nvis]:
            if s.alias == alias:
                k = s.pos.get(name)
                if k is None:
                    fail('NAME')
                return s.offset + k
        fail('NAME')

    def resolve(n, nvis):
        if n.kind == 'unknown':
            fail('NAME')
        if n.kind == 'col':
            alias, name = n.val
            n.idx = lookup(alias, name, nvis)
        for k in n.kids:
            resolve(k, nvis)

    # select items (with * expanded)
    items = []
    if q.star:
        for s in srcs:
            for cname in s.cols:
                node = Node('col', [], (s.alias, cname), None, (0, 0), 'I' + cname)
                node.idx = s.offset + s.pos[cname]
                items.append((node, cname))
    else:
        for e, asname in q.items:
            resolve(e, total)
            if asname is None and e.kind == 'col':
                asname = e.val[1]
            items.append((e, asname))

    # join conditions: each sees only the sources up to its own
    for j, (_, _, _, cond) in enumerate(q.joins):
        resolve(cond, j + 2)
    if q.where is not None:
        resolve(q.where, total)
    for g in q.group:
        resolve(g, total)
    if q.having is not None:
        resolve(q.having, total)

    # ORDER BY keys: ('item', index, desc) or ('expr', node, desc)
    okeys = []
    for e, desc in q.order:
        single = e.span[1] - e.span[0] == 1
        if single and e.kind == 'lit' and type(e.val) is int:
            n = e.val
            if n < 1 or n > len(items):
                fail('NAME')
            okeys.append(('item', n - 1, desc))
        elif single and e.kind == 'col' and e.val[0] is None:
            idx = None
            for i, it in enumerate(items):
                if it[1] == e.val[1]:
                    idx = i
                    break
            if idx is not None:
                okeys.append(('item', idx, desc))
            else:
                resolve(e, total)
                okeys.append(('expr', e, desc))
        else:
            resolve(e, total)
            okeys.append(('expr', e, desc))

    grouped = bool(q.group) or any(has_agg(it[0]) for it in items) \
        or (q.having is not None and has_agg(q.having)) \
        or any(k[0] == 'expr' and has_agg(k[1]) for k in okeys)

    if grouped:
        gb = set(g.canon for g in q.group)
        for it in items:
            cover(it[0], gb, False)
        if q.having is not None:
            cover(q.having, gb, False)
        for k in okeys:
            if k[0] == 'expr':
                cover(k[1], gb, False)

    if q.distinct:
        for k in okeys:
            if k[0] != 'item':
                fail('NAME')

    # FROM and JOIN
    rows = srcs[0].rows
    for j, (is_left, _, _, cond) in enumerate(q.joins):
        right = srcs[j + 1].rows
        nr = len(srcs[j + 1].cols)
        new = []
        for L in rows:
            matched = False
            for R in right:
                comb = L + R
                if truth(ev(cond, comb, None, None)) == 1:
                    new.append(comb)
                    matched = True
            if is_left and not matched:
                new.append(L + [None] * nr)
        rows = new

    if q.where is not None:
        w = q.where
        rows = [r for r in rows if truth(ev(w, r, None, None)) == 1]

    # grouping
    if grouped:
        if q.group:
            gm = {}
            for r in rows:
                key = tuple(keyof(ev(g, r, None, None)) for g in q.group)
                lst = gm.get(key)
                if lst is None:
                    gm[key] = [r]
                else:
                    lst.append(r)
            groups = list(gm.values())
        else:
            groups = [rows]
    else:
        groups = [[r] for r in rows]

    out = []  # (values, keys)
    for g in groups:
        rep = g[0] if g else None
        cache = {}
        if q.having is not None:
            if truth(ev(q.having, rep, g, cache)) != 1:
                continue
        vals = [ev(it[0], rep, g, cache) for it in items]
        keys = []
        for kind, x, _ in okeys:
            if kind == 'item':
                keys.append(vals[x])
            else:
                keys.append(ev(x, rep, g, cache))
        out.append((vals, keys))

    if q.distinct:
        seen_rows = set()
        kept = []
        for vals, keys in out:
            k = tuple(keyof(v) for v in vals)
            if k not in seen_rows:
                seen_rows.add(k)
                kept.append((vals, keys))
        out = kept

    if okeys:
        descs = [k[2] for k in okeys]

        def cmpf(a, b):
            ka = a[1]
            kb = b[1]
            for i, d in enumerate(descs):
                c = vcmp_null(ka[i], kb[i])
                if c:
                    return -c if d else c
            return 0

        out.sort(key=cmp_to_key(cmpf))

    if q.limit is None:
        out = out[q.offset:]
    else:
        out = out[q.offset:q.offset + q.limit]

    lines = []
    for vals, _ in out:
        lines.append('|'.join('NULL' if v is None else (v if type(v) is str else str(v)) for v in vals))
    lines.append('(%d rows)' % len(out))
    return lines


# ---------------------------------------------------------------- driver

def make_table(cols):
    return {'cols': cols, 'pos': {c: i for i, c in enumerate(cols)}, 'rows': []}


def main():
    raw = sys.stdin.buffer.read().decode('utf-8', 'surrogateescape')
    tables = {}
    out = []
    for line in raw.split('\n'):
        if line.endswith('\r'):
            line = line[:-1]
        try:
            toks = tokenize(line)
            if not toks:
                continue
            head = toks[0]
            if head == ('KW', 'TABLE'):
                name, cols = parse_table(toks)
                tables[name] = make_table(cols)
            elif head == ('KW', 'INSERT'):
                name, rows = parse_insert(toks)
                if name not in tables:
                    fail('NAME')
                tb = tables[name]
                for r in rows:
                    if len(r) != len(tb['cols']):
                        fail('SYNTAX')
                for r in rows:
                    tb['rows'].append(r)
            elif head == ('KW', 'SELECT'):
                q = parse_select(toks)
                out.extend(run_select(q, tables))
            else:
                fail('SYNTAX')
        except SqlError as e:
            out.append('ERROR ' + e.kind)
    data = ''.join(line + '\n' for line in out)
    sys.stdout.buffer.write(data.encode('utf-8', 'surrogateescape'))
    sys.stdout.buffer.flush()


def _entry():
    main()


if __name__ == '__main__':
    sys.setrecursionlimit(200000)
    threading.stack_size(256 * 1024 * 1024)
    th = threading.Thread(target=_entry)
    th.start()
    th.join()
