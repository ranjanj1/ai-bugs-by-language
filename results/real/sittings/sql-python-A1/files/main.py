import sys
import operator

# A small SQL-like engine. Each input line is one statement.
# Pipeline for SELECT: tokenize -> parse (SYNTAX errors) -> resolve and
# compile (NAME errors) -> execute (VALUE errors).

INT_MIN = -(1 << 63)
INT_MAX = (1 << 63) - 1
NUM_CAP = 10 ** 30


class SqlError(Exception):
    def __init__(self, kind):
        Exception.__init__(self, kind)
        self.kind = kind


def syntax():
    raise SqlError('SYNTAX')


def name_err():
    raise SqlError('NAME')


def chk(n):
    if n < INT_MIN or n > INT_MAX:
        raise SqlError('VALUE')
    return n


KEYWORDS = frozenset([
    'TABLE', 'INSERT', 'VALUES', 'SELECT', 'DISTINCT', 'FROM', 'WHERE',
    'GROUP', 'BY', 'HAVING', 'ORDER', 'LIMIT', 'OFFSET', 'AS', 'JOIN',
    'LEFT', 'ON', 'AND', 'OR', 'NOT', 'IS', 'NULL', 'IN', 'BETWEEN', 'LIKE',
    'CASE', 'WHEN', 'THEN', 'ELSE', 'END', 'ASC', 'DESC',
    'COALESCE', 'LENGTH', 'UPPER', 'ABS', 'COUNT', 'SUM', 'MIN', 'MAX',
])
FUNCS = frozenset(['COALESCE', 'LENGTH', 'UPPER', 'ABS', 'COUNT', 'SUM', 'MIN', 'MAX'])
AGGS = frozenset(['COUNT', 'SUM', 'MIN', 'MAX'])
CMP_OPS = frozenset(['=', '<>', '<', '<=', '>', '>='])
CMP_FN = {
    '=': operator.eq, '<>': operator.ne, '<': operator.lt,
    '<=': operator.le, '>': operator.gt, '>=': operator.ge,
}
DIGITS = frozenset('0123456789')
LETTERS = frozenset('abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ')
IDCHARS = LETTERS | DIGITS | frozenset('_')
WS = frozenset(' \t\r\f\v')
SINGLE_OPS = frozenset('=<>+-*/%(),.')
TWO_OPS = frozenset(['<>', '<=', '>=', '||'])
UPPER_TABLE = dict((c, c - 32) for c in range(ord('a'), ord('z') + 1))


class Tok(object):
    __slots__ = ('kind', 'val', 'c')

    def __init__(self, kind, val):
        self.kind = kind
        self.val = val
        self.c = (kind, val)


def tokenize(s):
    toks = []
    i = 0
    n = len(s)
    while i < n:
        ch = s[i]
        if ch in WS:
            i += 1
        elif ch in DIGITS:
            j = i
            while j < n and s[j] in DIGITS:
                j += 1
            digits = s[i:j].lstrip('0') or '0'
            if len(digits) > 30:
                val = NUM_CAP
            else:
                val = int(digits)
            toks.append(Tok('NUM', val))
            i = j
        elif ch in LETTERS:
            j = i
            while j < n and s[j] in IDCHARS:
                j += 1
            word = s[i:j]
            up = word.upper()
            if up in KEYWORDS:
                toks.append(Tok('KW', up))
            else:
                toks.append(Tok('ID', word))
            i = j
        elif ch == "'":
            j = i + 1
            buf = []
            while True:
                if j >= n:
                    syntax()
                c = s[j]
                if c == "'":
                    if j + 1 < n and s[j + 1] == "'":
                        buf.append("'")
                        j += 2
                    else:
                        j += 1
                        break
                else:
                    buf.append(c)
                    j += 1
            toks.append(Tok('STR', ''.join(buf)))
            i = j
        else:
            two = s[i:i + 2]
            if two in TWO_OPS:
                toks.append(Tok('OP', two))
                i += 2
            elif ch in SINGLE_OPS:
                toks.append(Tok('OP', ch))
                i += 1
            else:
                syntax()
    toks.append(Tok('EOF', None))
    return toks


class Node(object):
    __slots__ = ('op', 'kids', 'data', 'key')

    def __init__(self, op, kids, data, key):
        self.op = op
        self.kids = kids
        self.data = data
        self.key = key


class Table(object):
    def __init__(self, cols):
        self.cols = cols
        self.rows = []


class Parser(object):
    def __init__(self, toks):
        self.t = toks
        self.p = 0
        self.allow_agg = False
        self.in_agg = False

    # ---- token helpers ----
    def peek(self):
        return self.t[self.p]

    def at_kw(self, word):
        t = self.t[self.p]
        return t.kind == 'KW' and t.val == word

    def at_op(self, op):
        t = self.t[self.p]
        return t.kind == 'OP' and t.val == op

    def expect_kw(self, word):
        if not self.at_kw(word):
            syntax()
        self.p += 1

    def expect_op(self, op):
        if not self.at_op(op):
            syntax()
        self.p += 1

    def ident(self):
        t = self.t[self.p]
        if t.kind != 'ID':
            syntax()
        self.p += 1
        return t.val

    def number(self):
        t = self.t[self.p]
        if t.kind != 'NUM' or t.val > INT_MAX:
            syntax()
        self.p += 1
        return t.val

    def key(self, start):
        return tuple([t.c for t in self.t[start:self.p]])

    def mk(self, op, kids, data, start):
        return Node(op, kids, data, self.key(start))

    # ---- expressions ----
    def expr(self):
        start = self.p
        left = self.and_()
        while self.at_kw('OR'):
            self.p += 1
            right = self.and_()
            left = self.mk('or', [left, right], None, start)
        return left

    def and_(self):
        start = self.p
        left = self.not_()
        while self.at_kw('AND'):
            self.p += 1
            right = self.not_()
            left = self.mk('and', [left, right], None, start)
        return left

    def not_(self):
        start = self.p
        if self.at_kw('NOT'):
            self.p += 1
            kid = self.not_()
            return self.mk('not', [kid], None, start)
        return self.cmp()

    def cmp(self):
        start = self.p
        left = self.add()
        t = self.peek()
        if t.kind == 'OP' and t.val in CMP_OPS:
            self.p += 1
            right = self.add()
            return self.mk('cmp', [left, right], t.val, start)
        if self.at_kw('IS'):
            self.p += 1
            neg = False
            if self.at_kw('NOT'):
                self.p += 1
                neg = True
            self.expect_kw('NULL')
            return self.mk('isnull', [left], neg, start)
        neg = False
        if self.at_kw('NOT'):
            nxt = self.t[self.p + 1]
            if not (nxt.kind == 'KW' and nxt.val in ('IN', 'BETWEEN', 'LIKE')):
                return left
            neg = True
            self.p += 1
        if self.at_kw('IN'):
            self.p += 1
            self.expect_op('(')
            kids = [left, self.expr()]
            while self.at_op(','):
                self.p += 1
                kids.append(self.expr())
            self.expect_op(')')
            return self.mk('in', kids, neg, start)
        if self.at_kw('BETWEEN'):
            self.p += 1
            lo = self.add()
            self.expect_kw('AND')
            hi = self.add()
            return self.mk('between', [left, lo, hi], neg, start)
        if self.at_kw('LIKE'):
            self.p += 1
            pat = self.add()
            return self.mk('like', [left, pat], neg, start)
        return left

    def add(self):
        start = self.p
        left = self.mul()
        while True:
            t = self.peek()
            if t.kind == 'OP' and t.val in ('+', '-', '||'):
                self.p += 1
                right = self.mul()
                left = self.mk('bin', [left, right], t.val, start)
            else:
                return left

    def mul(self):
        start = self.p
        left = self.unary()
        while True:
            t = self.peek()
            if t.kind == 'OP' and t.val in ('*', '/', '%'):
                self.p += 1
                right = self.unary()
                left = self.mk('bin', [left, right], t.val, start)
            else:
                return left

    def unary(self):
        start = self.p
        if self.at_op('-'):
            self.p += 1
            t = self.peek()
            if t.kind == 'NUM':
                if t.val > INT_MAX + 1:
                    syntax()
                self.p += 1
                return self.mk('lit', [], -t.val, start)
            kid = self.unary()
            return self.mk('neg', [kid], None, start)
        return self.primary()

    def primary(self):
        start = self.p
        t = self.peek()
        k = t.kind
        if k == 'NUM':
            if t.val > INT_MAX:
                syntax()
            self.p += 1
            return self.mk('lit', [], t.val, start)
        if k == 'STR':
            self.p += 1
            return self.mk('lit', [], t.val, start)
        if k == 'KW':
            if t.val == 'NULL':
                self.p += 1
                return self.mk('lit', [], None, start)
            if t.val == 'CASE':
                return self.case()
            if t.val in FUNCS:
                nxt = self.t[self.p + 1]
                if nxt.kind == 'OP' and nxt.val == '(':
                    return self.func()
            syntax()
        if k == 'OP' and t.val == '(':
            self.p += 1
            e = self.expr()
            self.expect_op(')')
            return e
        if k == 'ID':
            self.p += 1
            if self.at_op('.'):
                self.p += 1
                col = self.ident()
                return self.mk('col', [], (t.val, col), start)
            return self.mk('col', [], (None, t.val), start)
        syntax()

    def func(self):
        start = self.p
        name = self.t[self.p].val
        self.p += 2  # function name and '('
        if name in AGGS:
            if not self.allow_agg or self.in_agg:
                syntax()
            saved = self.in_agg
            self.in_agg = True
            try:
                if name == 'COUNT' and self.at_op('*'):
                    self.p += 1
                    self.expect_op(')')
                    return self.mk('agg', [], ('COUNT', False, True), start)
                distinct = False
                if self.at_kw('DISTINCT'):
                    if name != 'COUNT':
                        syntax()
                    self.p += 1
                    distinct = True
                arg = self.expr()
                self.expect_op(')')
            finally:
                self.in_agg = saved
            return self.mk('agg', [arg], (name, distinct, False), start)
        args = [self.expr()]
        while self.at_op(','):
            self.p += 1
            args.append(self.expr())
        self.expect_op(')')
        if name != 'COALESCE' and len(args) != 1:
            syntax()
        return self.mk('func', args, name, start)

    def case(self):
        start = self.p
        self.p += 1  # CASE
        kids = []
        nwhen = 0
        while self.at_kw('WHEN'):
            self.p += 1
            c = self.expr()
            self.expect_kw('THEN')
            r = self.expr()
            kids.append(c)
            kids.append(r)
            nwhen += 1
        if nwhen == 0:
            syntax()
        has_else = False
        if self.at_kw('ELSE'):
            self.p += 1
            kids.append(self.expr())
            has_else = True
        self.expect_kw('END')
        return self.mk('case', kids, (nwhen, has_else), start)

    # ---- statements ----
    def select_stmt(self):
        self.expect_kw('SELECT')
        distinct = False
        if self.at_kw('DISTINCT'):
            self.p += 1
            distinct = True
        star = False
        items = []
        if self.at_op('*') and self.t[self.p + 1].kind == 'KW' and self.t[self.p + 1].val == 'FROM':
            self.p += 1
            star = True
        else:
            self.allow_agg = True
            while True:
                start = self.p
                e = self.expr()
                span = self.p - start
                just = (e.op == 'col' and span in (1, 3) and self.t[start].kind == 'ID')
                alias = None
                if self.at_kw('AS'):
                    self.p += 1
                    alias = self.ident()
                if alias is not None:
                    name = alias
                elif just:
                    name = e.data[1]
                else:
                    name = None
                items.append((e, name))
                if self.at_op(','):
                    self.p += 1
                else:
                    break

        self.expect_kw('FROM')
        sources = []
        tname = self.ident()
        alias = tname
        if self.at_kw('AS'):
            self.p += 1
            alias = self.ident()
        sources.append((tname, alias, 'from', None))
        while True:
            if self.at_kw('JOIN'):
                self.p += 1
                kind = 'join'
            elif self.at_kw('LEFT'):
                self.p += 1
                self.expect_kw('JOIN')
                kind = 'left'
            else:
                break
            tname = self.ident()
            alias = tname
            if self.at_kw('AS'):
                self.p += 1
                alias = self.ident()
            self.expect_kw('ON')
            self.allow_agg = False
            on = self.expr()
            sources.append((tname, alias, kind, on))

        where = None
        if self.at_kw('WHERE'):
            self.p += 1
            self.allow_agg = False
            where = self.expr()

        group = []
        if self.at_kw('GROUP'):
            self.p += 1
            self.expect_kw('BY')
            self.allow_agg = False
            while True:
                start = self.p
                g = self.expr()
                group.append((g, self.key(start)))
                if self.at_op(','):
                    self.p += 1
                else:
                    break

        having = None
        if self.at_kw('HAVING'):
            self.p += 1
            self.allow_agg = True
            having = self.expr()

        orders = []
        if self.at_kw('ORDER'):
            self.p += 1
            self.expect_kw('BY')
            self.allow_agg = True
            while True:
                start = self.p
                e = self.expr()
                span = self.p - start
                t0 = self.t[start]
                if e.op == 'lit' and isinstance(e.data, int) and (
                        (span == 1 and t0.kind == 'NUM') or
                        (span == 2 and t0.kind == 'OP' and t0.val == '-')):
                    kind = 'pos'
                    val = e.data
                elif span == 1 and t0.kind == 'ID':
                    kind = 'name'
                    val = t0.val
                else:
                    kind = 'expr'
                    val = None
                desc = False
                if self.at_kw('ASC'):
                    self.p += 1
                elif self.at_kw('DESC'):
                    self.p += 1
                    desc = True
                orders.append((e, kind, val, desc))
                if self.at_op(','):
                    self.p += 1
                else:
                    break

        limit = None
        offset = 0
        if self.at_kw('LIMIT'):
            self.p += 1
            limit = self.number()
            if self.at_kw('OFFSET'):
                self.p += 1
                offset = self.number()

        if self.peek().kind != 'EOF':
            syntax()
        return {
            'distinct': distinct,
            'star': star,
            'items': items,
            'sources': sources,
            'where': where,
            'group': group,
            'having': having,
            'orders': orders,
            'limit': limit,
            'offset': offset,
        }

    def literal(self):
        neg = False
        if self.at_op('-'):
            self.p += 1
            neg = True
        t = self.peek()
        if t.kind == 'NUM':
            if t.val > INT_MAX + (1 if neg else 0):
                syntax()
            self.p += 1
            return -t.val if neg else t.val
        if neg:
            syntax()
        if t.kind == 'STR':
            self.p += 1
            return t.val
        if t.kind == 'KW' and t.val == 'NULL':
            self.p += 1
            return None
        syntax()


# ---- value helpers ----

def tos(v):
    if isinstance(v, str):
        return v
    return str(v)


def fmt(v):
    if v is None:
        return 'NULL'
    if isinstance(v, str):
        return v
    return str(v)


def truth(v):
    if v is None:
        return None
    if isinstance(v, str):
        raise SqlError('VALUE')
    return v != 0


def to_val(t):
    if t is None:
        return None
    return 1 if t else 0


def and3(x, y):
    if x is False or y is False:
        return False
    if x is None or y is None:
        return None
    return True


def or3(x, y):
    if x is True or y is True:
        return True
    if x is None or y is None:
        return None
    return False


def not3(x):
    if x is None:
        return None
    return not x


def vkey(v):
    # numbers sort before texts; texts by code point
    if isinstance(v, int):
        return (1, v)
    return (2, v)


def sk(v):
    # ordering key that also puts NULL first
    if v is None:
        return (0,)
    return vkey(v)


def cmpb(op, x, y):
    if x is None or y is None:
        return None
    return CMP_FN[op](vkey(x), vkey(y))


def _div(a, b):
    if b == 0:
        return None
    q = abs(a) // abs(b)
    if (a < 0) != (b < 0):
        q = -q
    return chk(q)


def _mod(a, b):
    if b == 0:
        return None
    r = abs(a) % abs(b)
    return -r if a < 0 else r


def _add(a, b):
    return chk(a + b)


def _sub(a, b):
    return chk(a - b)


def _mul(a, b):
    return chk(a * b)


ARITH = {'+': _add, '-': _sub, '*': _mul, '/': _div, '%': _mod}


def like_match(s, p):
    n = len(s)
    m = len(p)
    i = 0
    j = 0
    star = -1
    mark = 0
    while i < n:
        if j < m and p[j] == '%':
            star = j
            mark = i
            j += 1
        elif j < m and (p[j] == '_' or p[j] == s[i]):
            i += 1
            j += 1
        elif star != -1:
            j = star + 1
            mark += 1
            i = mark
        else:
            return False
    while j < m and p[j] == '%':
        j += 1
    return j == m


# ---- static analysis helpers ----

def resolve(data, scope):
    alias, name = data
    found = []
    for a, c, i in scope:
        if c == name and (alias is None or a == alias):
            found.append(i)
    if len(found) != 1:
        name_err()
    return found[0]


def has_agg(node):
    if node.op == 'agg':
        return True
    for k in node.kids:
        if has_agg(k):
            return True
    return False


def check_grouped(node, gkeys):
    if node.op == 'agg':
        return
    if node.key in gkeys:
        return
    if node.op == 'col':
        name_err()
    for k in node.kids:
        check_grouped(k, gkeys)


def compile_expr(node, scope):
    op = node.op
    kids = node.kids
    if op == 'lit':
        v = node.data
        return lambda r, g: v
    if op == 'col':
        idx = resolve(node.data, scope)
        return lambda r, g: r[idx]
    if op == 'neg':
        a = compile_expr(kids[0], scope)

        def f_neg(r, g):
            v = a(r, g)
            if v is None:
                return None
            if isinstance(v, str):
                raise SqlError('VALUE')
            return chk(-v)
        return f_neg
    if op == 'bin':
        o = node.data
        a = compile_expr(kids[0], scope)
        b = compile_expr(kids[1], scope)
        if o == '||':
            def f_cat(r, g):
                x = a(r, g)
                y = b(r, g)
                if x is None or y is None:
                    return None
                return tos(x) + tos(y)
            return f_cat
        fn = ARITH[o]

        def f_arith(r, g):
            x = a(r, g)
            y = b(r, g)
            if x is None or y is None:
                return None
            if isinstance(x, str) or isinstance(y, str):
                raise SqlError('VALUE')
            return fn(x, y)
        return f_arith
    if op == 'cmp':
        o = node.data
        a = compile_expr(kids[0], scope)
        b = compile_expr(kids[1], scope)

        def f_cmp(r, g):
            x = a(r, g)
            y = b(r, g)
            return to_val(cmpb(o, x, y))
        return f_cmp
    if op == 'isnull':
        a = compile_expr(kids[0], scope)
        neg = node.data

        def f_isnull(r, g):
            v = a(r, g)
            return 1 if ((v is None) != neg) else 0
        return f_isnull
    if op == 'not':
        a = compile_expr(kids[0], scope)

        def f_not(r, g):
            return to_val(not3(truth(a(r, g))))
        return f_not
    if op == 'and':
        a = compile_expr(kids[0], scope)
        b = compile_expr(kids[1], scope)

        def f_and(r, g):
            x = truth(a(r, g))
            y = truth(b(r, g))
            return to_val(and3(x, y))
        return f_and
    if op == 'or':
        a = compile_expr(kids[0], scope)
        b = compile_expr(kids[1], scope)

        def f_or(r, g):
            x = truth(a(r, g))
            y = truth(b(r, g))
            return to_val(or3(x, y))
        return f_or
    if op == 'in':
        x_fn = compile_expr(kids[0], scope)
        elems = [compile_expr(k, scope) for k in kids[1:]]
        neg = node.data

        def f_in(r, g):
            xv = x_fn(r, g)
            evs = [e(r, g) for e in elems]
            if xv is None:
                res = None
            elif any(v is not None and v == xv for v in evs):
                res = True
            elif any(v is None for v in evs):
                res = None
            else:
                res = False
            if neg:
                res = not3(res)
            return to_val(res)
        return f_in
    if op == 'between':
        x_fn = compile_expr(kids[0], scope)
        lo_fn = compile_expr(kids[1], scope)
        hi_fn = compile_expr(kids[2], scope)
        neg = node.data

        def f_between(r, g):
            xv = x_fn(r, g)
            lv = lo_fn(r, g)
            hv = hi_fn(r, g)
            res = and3(cmpb('>=', xv, lv), cmpb('<=', xv, hv))
            if neg:
                res = not3(res)
            return to_val(res)
        return f_between
    if op == 'like':
        x_fn = compile_expr(kids[0], scope)
        p_fn = compile_expr(kids[1], scope)
        neg = node.data

        def f_like(r, g):
            xv = x_fn(r, g)
            pv = p_fn(r, g)
            if xv is None or pv is None:
                return None
            m = like_match(tos(xv), tos(pv))
            if neg:
                m = not m
            return 1 if m else 0
        return f_like
    if op == 'case':
        nwhen, has_else = node.data
        cks = [compile_expr(k, scope) for k in kids]
        pairs = [(cks[2 * i], cks[2 * i + 1]) for i in range(nwhen)]
        else_fn = cks[2 * nwhen] if has_else else None

        def f_case(r, g):
            for c, res in pairs:
                if truth(c(r, g)) is True:
                    return res(r, g)
            if else_fn is not None:
                return else_fn(r, g)
            return None
        return f_case
    if op == 'func':
        name = node.data
        fns = [compile_expr(k, scope) for k in kids]
        if name == 'COALESCE':
            def f_coalesce(r, g):
                for fn in fns:
                    v = fn(r, g)
                    if v is not None:
                        return v
                return None
            return f_coalesce
        a = fns[0]
        if name == 'LENGTH':
            def f_length(r, g):
                v = a(r, g)
                if v is None:
                    return None
                return len(tos(v))
            return f_length
        if name == 'UPPER':
            def f_upper(r, g):
                v = a(r, g)
                if v is None:
                    return None
                return tos(v).translate(UPPER_TABLE)
            return f_upper
        # ABS
        def f_abs(r, g):
            v = a(r, g)
            if v is None:
                return None
            if isinstance(v, str):
                raise SqlError('VALUE')
            return chk(abs(v))
        return f_abs
    if op == 'agg':
        name, distinct, star = node.data
        if star:
            return lambda r, g: len(g)
        a = compile_expr(kids[0], scope)
        if name == 'COUNT' and distinct:
            def f_cntd(r, g):
                s = set()
                for x in g:
                    v = a(x, None)
                    if v is not None:
                        s.add(v)
                return len(s)
            return f_cntd
        if name == 'COUNT':
            def f_cnt(r, g):
                n = 0
                for x in g:
                    if a(x, None) is not None:
                        n += 1
                return n
            return f_cnt

        def f_agg(r, g):
            vals = []
            for x in g:
                v = a(x, None)
                if v is not None:
                    vals.append(v)
            if not vals:
                return None
            if name == 'SUM':
                for v in vals:
                    if isinstance(v, str):
                        raise SqlError('VALUE')
                return chk(sum(vals))
            if name == 'MIN':
                return min(vals, key=vkey)
            return max(vals, key=vkey)
        return f_agg
    raise SqlError('SYNTAX')


# ---- SELECT execution ----

def run_select(sel, db):
    scope = []
    srcs = []
    aliases = set()
    off = 0
    for tname, alias, kind, on in sel['sources']:
        if tname not in db:
            name_err()
        if alias in aliases:
            name_err()
        aliases.add(alias)
        tb = db[tname]
        for k, c in enumerate(tb.cols):
            scope.append((alias, c, off + k))
        off += len(tb.cols)
        on_fn = compile_expr(on, list(scope)) if on is not None else None
        srcs.append((tb, kind, on_fn))

    if sel['star']:
        items = []
        for alias, c, _ in scope:
            items.append((Node('col', [], (alias, c), (('ID', c),)), c))
    else:
        items = sel['items']

    distinct = sel['distinct']
    group = sel['group']
    having = sel['having']
    gkeys = set([k for _, k in group])

    ord_plan = []
    for e, kind, val, desc in sel['orders']:
        if kind == 'pos':
            if val < 1 or val > len(items):
                name_err()
            ord_plan.append(('item', val - 1, desc))
        elif kind == 'name':
            found = -1
            for i in range(len(items)):
                if items[i][1] is not None and items[i][1] == val:
                    found = i
                    break
            if found >= 0:
                ord_plan.append(('item', found, desc))
            else:
                ord_plan.append(('expr', e, desc))
        else:
            ord_plan.append(('expr', e, desc))
    if distinct:
        for kind, x, desc in ord_plan:
            if kind == 'expr':
                name_err()

    expr_nodes = [x for kind, x, desc in ord_plan if kind == 'expr']
    all_nodes = [n for n, _ in items] + expr_nodes
    if having is not None:
        all_nodes.append(having)
    grouped = bool(group) or any(has_agg(n) for n in all_nodes)
    if grouped:
        for n in all_nodes:
            check_grouped(n, gkeys)

    where_fn = compile_expr(sel['where'], scope) if sel['where'] is not None else None
    group_fns = [compile_expr(g, scope) for g, _ in group]
    having_fn = compile_expr(having, scope) if having is not None else None
    item_fns = [compile_expr(n, scope) for n, _ in items]
    ord_fns = []
    for kind, x, desc in ord_plan:
        if kind == 'item':
            ord_fns.append(('item', x, desc))
        else:
            ord_fns.append(('expr', compile_expr(x, scope), desc))

    # joins
    tb0 = srcs[0][0]
    rows = list(tb0.rows)
    for tb, jkind, on_fn in srcs[1:]:
        nulls = (None,) * len(tb.cols)
        is_left = (jkind == 'left')
        right_rows = tb.rows
        new_rows = []
        for L in rows:
            matched = False
            for R in right_rows:
                c = L + R
                if truth(on_fn(c, None)) is True:
                    new_rows.append(c)
                    matched = True
            if is_left and not matched:
                new_rows.append(L + nulls)
        rows = new_rows

    if where_fn is not None:
        rows = [r for r in rows if truth(where_fn(r, None)) is True]

    # grouping
    if grouped:
        if group_fns:
            buckets = {}
            for r in rows:
                k = tuple([gf(r, None) for gf in group_fns])
                lst = buckets.get(k)
                if lst is None:
                    buckets[k] = [r]
                else:
                    lst.append(r)
            entries = [(lst[0], lst) for lst in buckets.values()]
        else:
            entries = [(rows[0] if rows else (), rows)]
    else:
        entries = [(r, None) for r in rows]

    if having_fn is not None:
        entries = [en for en in entries if truth(having_fn(en[0], en[1])) is True]

    # projection
    out = []
    for rep, grp in entries:
        vals = tuple([f(rep, grp) for f in item_fns])
        keys = []
        for kind, x, desc in ord_fns:
            if kind == 'item':
                keys.append(vals[x])
            else:
                keys.append(x(rep, grp))
        out.append((vals, keys))

    if distinct:
        seen = set()
        uniq = []
        for ent in out:
            if ent[0] not in seen:
                seen.add(ent[0])
                uniq.append(ent)
        out = uniq

    # stable multi-key sort, last key first
    for i in range(len(ord_fns) - 1, -1, -1):
        desc = ord_fns[i][2]
        out.sort(key=lambda en, idx=i: sk(en[1][idx]), reverse=desc)

    limit = sel['limit']
    offset = sel['offset']
    if limit is not None:
        out = out[offset:offset + limit]
    else:
        out = out[offset:]

    lines = []
    for vals, _ in out:
        lines.append('|'.join([fmt(v) for v in vals]))
    lines.append('(%d rows)' % len(out))
    return lines


# ---- statements ----

def do_table(toks, db):
    p = Parser(toks)
    p.p = 1
    name = p.ident()
    p.expect_op('(')
    cols = [p.ident()]
    while p.at_op(','):
        p.p += 1
        cols.append(p.ident())
    p.expect_op(')')
    db[name] = Table(cols)


def do_insert(toks, db):
    p = Parser(toks)
    p.p = 1
    name = p.ident()
    p.expect_kw('VALUES')
    tb = db[name]
    while True:
        p.expect_op('(')
        vals = [p.literal()]
        while p.at_op(','):
            p.p += 1
            vals.append(p.literal())
        p.expect_op(')')
        tb.rows.append(tuple(vals))
        if p.at_op(','):
            p.p += 1
        else:
            break


def process(line, db, out):
    try:
        toks = tokenize(line)
    except SqlError:
        out.append('ERROR SYNTAX')
        return
    head = toks[0]
    if head.kind == 'EOF':
        return
    if head.kind == 'KW' and head.val == 'TABLE':
        try:
            do_table(toks, db)
        except Exception:
            pass
        return
    if head.kind == 'KW' and head.val == 'INSERT':
        try:
            do_insert(toks, db)
        except Exception:
            pass
        return
    try:
        if head.kind == 'KW' and head.val == 'SELECT':
            sel = Parser(toks).select_stmt()
            out.extend(run_select(sel, db))
        else:
            syntax()
    except SqlError as e:
        out.append('ERROR ' + e.kind)
    except Exception:
        pass


def main():
    sys.setrecursionlimit(20000)
    raw = sys.stdin.buffer.read()
    text = raw.decode('utf-8', 'surrogateescape')
    db = {}
    out = []
    for line in text.split('\n'):
        if line.endswith('\r'):
            line = line[:-1]
        if line.strip(' \t\r') == '':
            continue
        process(line, db, out)
    data = ''
    if out:
        data = '\n'.join(out) + '\n'
    sys.stdout.buffer.write(data.encode('utf-8', 'surrogateescape'))
    sys.stdout.flush()


if __name__ == '__main__':
    main()
