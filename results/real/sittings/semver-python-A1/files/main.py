import re
import sys

DIGITS_RE = re.compile(r'[0-9]+')
IDENT_RE = re.compile(r'[0-9A-Za-z-]+')
OPS = ('>=', '<=', '>', '<', '=', '~', '^')  # two-character operators first
ZERO = ['0']
EMPTY = frozenset()


# ---------------------------------------------------------------- versions

def valid_number(s):
    if len(s) > 30 or not DIGITS_RE.fullmatch(s):
        return False
    return s == '0' or s[0] != '0'


def parse_ids(s, strict):
    """Dot-separated identifiers. strict: digit-only parts may not have leading zeros."""
    if s == '':
        return None
    out = []
    for p in s.split('.'):
        if not IDENT_RE.fullmatch(p):
            return None
        if strict and len(p) > 1 and p[0] == '0' and DIGITS_RE.fullmatch(p):
            return None
        out.append(p)
    return out


def prekey(pre):
    # Sort key for the pre-release part. No pre-release is higher than any pre-release.
    if pre is None:
        return (1,)
    parts = []
    for p in pre:
        if DIGITS_RE.fullmatch(p):
            # no leading zeros, so (length, text) orders like the number
            parts.append((0, len(p), p))
        else:
            parts.append((1, p))
    return (0, tuple(parts))


def make_key(a, b, c, pre=None):
    return (a, b, c, prekey(pre))


def parse_partial(s, allow_v=True):
    """Return (level, major, minor, patch, pre) or None.
    level = number of leading numeric parts (0..3); 3 means a full version."""
    if allow_v and s.startswith('v'):
        s = s[1:]
    has_build = False
    if '+' in s:
        s, _, build = s.partition('+')
        if parse_ids(build, False) is None:
            return None
        has_build = True
    pre = None
    if '-' in s:
        s, _, pre_text = s.partition('-')
        pre = parse_ids(pre_text, True)
        if pre is None:
            return None
    parts = s.split('.')
    if len(parts) > 3:
        return None
    nums = [0, 0, 0]
    level = 0
    wild = False
    for i, p in enumerate(parts):
        if p in ('x', 'X', '*'):
            wild = True
        elif valid_number(p):
            if not wild:
                nums[i] = int(p)
                level += 1
        else:
            return None
    if level < 3 and (pre is not None or has_build):
        return None
    return (level, nums[0], nums[1], nums[2], pre)


def parse_version(s):
    """Full version (no v, no wildcards). Returns the sort key or None."""
    p = parse_partial(s, False)
    if p is None or p[0] != 3:
        return None
    return make_key(p[1], p[2], p[3], p[4])


# ---------------------------------------------------------------- predicates

def p_ge(x):
    return lambda k: k >= x


def p_gt(x):
    return lambda k: k > x


def p_lt(x):
    return lambda k: k < x


def p_le(x):
    return lambda k: k <= x


def p_eq(x):
    return lambda k: k == x


def p_both(f, g):
    return lambda k: f(k) and g(k)


def p_true(k):
    return True


def p_false(k):
    return False


def make_cond(op, p):
    """One condition with an operator (None for none). Returns (predicate, pre_mmp set).
    pre_mmp holds the (major, minor, patch) of the written version when it has a pre."""
    L, a, b, c, pre = p
    pm = frozenset([(a, b, c)]) if (L == 3 and pre is not None) else EMPTY
    base = make_key(a, b, c, pre)
    lo1 = make_key(a, 0, 0)
    lo2 = make_key(a, b, 0)
    up1 = make_key(a + 1, 0, 0, ZERO)
    up2 = make_key(a, b + 1, 0, ZERO)

    if op is None or op == '=':
        if L == 0:
            return p_true, EMPTY
        if L == 1:
            return p_both(p_ge(lo1), p_lt(up1)), EMPTY
        if L == 2:
            return p_both(p_ge(lo2), p_lt(up2)), EMPTY
        return p_eq(base), pm

    if op == '>=':
        if L == 0:
            return p_true, EMPTY
        if L == 1:
            return p_ge(lo1), EMPTY
        if L == 2:
            return p_ge(lo2), EMPTY
        return p_ge(base), pm

    if op == '>':
        if L == 0:
            return p_false, EMPTY
        if L == 1:
            return p_ge(make_key(a + 1, 0, 0)), EMPTY
        if L == 2:
            return p_ge(make_key(a, b + 1, 0)), EMPTY
        return p_gt(base), pm

    if op == '<':
        if L == 0:
            return p_false, EMPTY
        if L == 1:
            return p_lt(make_key(a, 0, 0, ZERO)), EMPTY
        if L == 2:
            return p_lt(make_key(a, b, 0, ZERO)), EMPTY
        return p_lt(base), pm

    if op == '<=':
        if L == 0:
            return p_true, EMPTY
        if L == 1:
            return p_lt(up1), EMPTY
        if L == 2:
            return p_lt(up2), EMPTY
        return p_le(base), pm

    if op == '~':
        if L == 0:
            return p_true, EMPTY
        if L == 1:
            return p_both(p_ge(lo1), p_lt(up1)), EMPTY
        if L == 2:
            return p_both(p_ge(lo2), p_lt(up2)), EMPTY
        return p_both(p_ge(base), p_lt(up2)), pm

    if op == '^':
        if L == 0:
            return p_true, EMPTY
        if L == 1:
            return p_both(p_ge(lo1), p_lt(up1)), EMPTY
        if L == 2:
            up = up1 if a > 0 else make_key(0, b + 1, 0, ZERO)
            return p_both(p_ge(lo2), p_lt(up)), EMPTY
        if a > 0:
            up = up1
        elif b > 0:
            up = make_key(0, b + 1, 0, ZERO)
        else:
            up = make_key(0, 0, c + 1, ZERO)
        return p_both(p_ge(base), p_lt(up)), pm

    return None


def make_hyphen(pa, pb):
    """Hyphen range a - b. Returns (list of predicates, pre_mmp set)."""
    La, a1, a2, a3, pra = pa
    Lb, b1, b2, b3, prb = pb
    preds = []
    pm = set()
    if La != 0:
        preds.append(p_ge(make_key(a1, a2, a3, pra)))
        if La == 3 and pra is not None:
            pm.add((a1, a2, a3))
    if Lb == 3:
        preds.append(p_le(make_key(b1, b2, b3, prb)))
        if prb is not None:
            pm.add((b1, b2, b3))
    elif Lb == 2:
        preds.append(p_lt(make_key(b1, b2 + 1, 0, ZERO)))
    elif Lb == 1:
        preds.append(p_lt(make_key(b1 + 1, 0, 0, ZERO)))
    return preds, frozenset(pm)


def parse_alt(text):
    """One alternative (conditions separated by spaces). Returns (preds, pre_mmp) or None."""
    toks = text.split()
    preds = []
    pm = set()
    n = len(toks)
    i = 0
    while i < n:
        t = toks[i]
        if i + 1 < n and toks[i + 1] == '-':
            if i + 2 >= n:
                return None
            pa = parse_partial(t)
            pb = parse_partial(toks[i + 2])
            if pa is None or pb is None:
                return None
            fs, m = make_hyphen(pa, pb)
            preds.extend(fs)
            pm |= m
            i += 3
            continue
        if t in OPS:
            if i + 1 >= n:
                return None
            op = t
            p = parse_partial(toks[i + 1])
            i += 2
        else:
            op = None
            for o in OPS:
                if t.startswith(o):
                    op = o
                    break
            p = parse_partial(t[len(op):] if op else t)
            i += 1
        if p is None:
            return None
        f, m = make_cond(op, p)
        preds.append(f)
        pm |= m
    return preds, frozenset(pm)


def parse_range(text):
    """Range: alternatives joined by ||. Returns a list of alternatives or None."""
    alts = []
    for piece in text.split('||'):
        alt = parse_alt(piece)
        if alt is None:
            return None
        alts.append(alt)
    return alts


def alt_fits(alt, k):
    preds, pm = alt
    for f in preds:
        if not f(k):
            return False
    if k[3][0] == 0:  # version has a pre-release
        return (k[0], k[1], k[2]) in pm
    return True


def range_fits(rng, k):
    for alt in rng:
        if alt_fits(alt, k):
            return True
    return False


def parse_req(piece):
    """'name range' -> (name, range) or None."""
    parts = piece.split(None, 1)
    if len(parts) != 2:
        return None
    rng = parse_range(parts[1])
    if rng is None:
        return None
    return parts[0], rng


# ---------------------------------------------------------------- state

class Entry:
    __slots__ = ('key', 'text', 'deps', 'idx')

    def __init__(self, key, text, deps, idx):
        self.key = key
        self.text = text
        self.deps = deps
        self.idx = idx


ENTRIES = {}
COUNTER = [0]


# ---------------------------------------------------------------- commands

def cmd_add(line):
    parts = line.split(None, 3)
    if len(parts) < 3:
        return 'BAD'
    name, vtext = parts[1], parts[2]
    key = parse_version(vtext)
    if key is None:
        return 'BAD'
    deps = []
    if len(parts) == 4 and parts[3].strip():
        for piece in parts[3].split(';'):
            req = parse_req(piece)
            if req is None:
                return 'BAD'
            deps.append(req)
    COUNTER[0] += 1
    ENTRIES.setdefault(name, []).append(Entry(key, vtext, deps, COUNTER[0]))
    return None


def cmd_cmp(rest):
    toks = rest.split()
    if len(toks) != 2:
        return 'BAD'
    a = parse_version(toks[0])
    b = parse_version(toks[1])
    if a is None or b is None:
        return 'BAD'
    if a < b:
        return '-1'
    if a > b:
        return '1'
    return '0'


def cmd_sort(rest):
    keyed = []
    for t in rest.split():
        k = parse_version(t)
        if k is None:
            return 'BAD'
        keyed.append((k, t))
    keyed.sort(key=lambda x: x[0])  # stable
    return ' '.join(t for _, t in keyed)


def cmd_fit(rest):
    rtext, sep, vtext = rest.partition(':')
    if not sep:
        return 'BAD'
    rng = parse_range(rtext)
    if rng is None:
        return 'BAD'
    fit = []
    for t in vtext.split():
        k = parse_version(t)
        if k is None:
            return 'BAD'
        if range_fits(rng, k):
            fit.append(t)
    return ' '.join(fit) if fit else '-'


def cmd_best(rest):
    parts = rest.split(None, 1)
    if len(parts) != 2:
        return 'BAD'
    name, rtext = parts
    rng = parse_range(rtext)
    if rng is None:
        return 'BAD'
    best = None
    for e in ENTRIES.get(name, []):
        if range_fits(rng, e.key):
            if best is None or (e.key, e.idx) > (best.key, best.idx):
                best = e
    return best.text if best is not None else '-'


def cmd_solve(rest):
    question = []
    for piece in rest.split(';'):
        req = parse_req(piece)
        if req is None:
            return 'BAD'
        question.append(req)

    # Candidates per package: highest version first, ties: added last first.
    order = {}
    referenced = set()
    for name, lst in ENTRIES.items():
        order[name] = sorted(lst, key=lambda e: (e.key, e.idx), reverse=True)
        for e in lst:
            for d, _ in e.deps:
                referenced.add(d)

    failed = set()

    def candidates(name, rngs):
        return [e for e in order.get(name, [])
                if all(range_fits(r, e.key) for r in rngs)]

    def state_key(assign, cons):
        # The rest of the search depends only on the undecided packages with their
        # ranges, and on the decided versions that some dependency points to.
        u = tuple(sorted((n, tuple(sorted(id(r) for r in rs)))
                         for n, rs in cons.items() if n not in assign))
        d = tuple(sorted((n, e.key) for n, e in assign.items() if n in referenced))
        return (u, d)

    def dfs(assign, cons):
        undecided = [n for n in cons if n not in assign]
        if not undecided:
            return assign
        key = state_key(assign, cons)
        if key in failed:
            return None
        name = min(undecided)
        for e in candidates(name, cons[name]):
            new_assign = dict(assign)
            new_assign[name] = e
            new_cons = dict(cons)
            ok = True
            for dname, rng in e.deps:
                if dname in new_assign:
                    if not range_fits(rng, new_assign[dname].key):
                        ok = False
                        break
                else:
                    new_cons[dname] = new_cons.get(dname, []) + [rng]
            if not ok:
                continue
            # forward check: every still-undecided package needs a candidate
            for m in new_cons:
                if m not in new_assign and not candidates(m, new_cons[m]):
                    ok = False
                    break
            if not ok:
                continue
            res = dfs(new_assign, new_cons)
            if res is not None:
                return res
        failed.add(key)
        return None

    cons = {}
    for name, rng in question:
        cons[name] = cons.get(name, []) + [rng]
    res = dfs({}, cons)
    if res is None:
        return 'NONE'
    return ', '.join('%s %s' % (n, res[n].text) for n in sorted(res))


# ---------------------------------------------------------------- main

def main():
    data = sys.stdin.read()
    out = []
    for raw in data.splitlines():
        line = raw.strip()
        if not line:
            continue
        parts = line.split(None, 1)
        cmd = parts[0]
        rest = parts[1] if len(parts) > 1 else ''
        if cmd == 'ADD':
            r = cmd_add(line)
        elif cmd == 'CMP':
            r = cmd_cmp(rest)
        elif cmd == 'SORT':
            r = cmd_sort(rest)
        elif cmd == 'FIT':
            r = cmd_fit(rest)
        elif cmd == 'BEST':
            r = cmd_best(rest)
        elif cmd == 'SOLVE':
            r = cmd_solve(rest)
        else:
            r = 'BAD'
        if r is not None:
            out.append(r)
    if out:
        sys.stdout.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
