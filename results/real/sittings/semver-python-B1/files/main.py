import re
import sys

NUM_RE = re.compile(r'0|[1-9][0-9]*')
ID_RE = re.compile(r'[0-9A-Za-z-]+')
OP_RE = re.compile(r'(<=|>=|<|>|=|~|\^)?')
MIN_PRE = ((0, 0),)  # the pre-release "0", the lowest possible pre-release


# ---------------------------------------------------------------- versions

def vkey(major, minor, patch, pre=None):
    """Comparable key of a version. Build metadata is not part of it."""
    if pre is None:
        return (major, minor, patch, 1, ())
    return (major, minor, patch, 0, pre)


def valid_build(text):
    return all(ID_RE.fullmatch(p) for p in text.split('.'))


def parse_pre(text):
    out = []
    for p in text.split('.'):
        if ID_RE.fullmatch(p) is None:
            return None
        if p.isdigit():
            if NUM_RE.fullmatch(p) is None:
                return None
            out.append((0, int(p)))
        else:
            out.append((1, p))
    return tuple(out)


def parse_partial(s, allow_partial, allow_v):
    """Parse a (partial) version.

    Returns (major, minor, patch, pre) with None for missing or wildcard
    parts, or None if the text is not valid.
    """
    if allow_v and s.startswith('v'):
        s = s[1:]
    extra = False
    if '+' in s:
        s, build = s.split('+', 1)
        if not valid_build(build):
            return None
        extra = True
    pre = None
    if '-' in s:
        s, pre_text = s.split('-', 1)
        pre = parse_pre(pre_text)
        if pre is None:
            return None
        extra = True
    parts = s.split('.')
    if len(parts) > 3:
        return None
    vals = [None, None, None]
    for i, part in enumerate(parts):
        if part in ('x', 'X', '*'):
            break  # all following parts count as missing
        if NUM_RE.fullmatch(part) is None or len(part) > 30:
            return None
        vals[i] = int(part)
    full = None not in vals
    if extra and not full:
        return None
    if not full and not allow_partial:
        return None
    return (vals[0], vals[1], vals[2], pre)


class Ver:
    def __init__(self, text, pv, idx=0, name=''):
        major, minor, patch, pre = pv
        self.text = text
        self.key = vkey(major, minor, patch, pre)
        self.mmp = (major, minor, patch)
        self.haspre = pre is not None
        self.idx = idx
        self.name = name
        self.deps = []


# ---------------------------------------------------------------- ranges
# A range is a list of alternatives. An alternative is (comps, pmms):
# comps is a list of (op, key) that must all hold, pmms is the list of
# (major, minor, patch) of the conditions written with a pre-release.

def partial_hi(major, minor):
    """Next version after a partial version, as a pre-release: X.Y.0-0."""
    if minor is None:
        return vkey(major + 1, 0, 0, MIN_PRE)
    return vkey(major, minor + 1, 0, MIN_PRE)


def partial_nxt(major, minor):
    """Next version after a partial version: X.Y.0 without pre-release."""
    if minor is None:
        return vkey(major + 1, 0, 0)
    return vkey(major, minor + 1, 0)


def caret_upper(given):
    idx = len(given) - 1
    for i, x in enumerate(given):
        if x != 0:
            idx = i
            break
    new = list(given[:idx]) + [given[idx] + 1]
    new += [0] * (3 - len(new))
    return vkey(new[0], new[1], new[2], MIN_PRE)


def op_parts(op, pv):
    major, minor, patch, pre = pv
    if major is None:
        if op in ('<', '>'):
            return [('F', None)], []
        return [], []
    pmms = [(major, minor, patch)] if pre is not None else []
    if minor is not None and patch is not None:
        v = vkey(major, minor, patch, pre)
        if op in ('', '='):
            comps = [('=', v)]
        elif op == '>=':
            comps = [('>=', v)]
        elif op == '<=':
            comps = [('<=', v)]
        elif op == '>':
            comps = [('>', v)]
        elif op == '<':
            comps = [('<', v)]
        elif op == '~':
            comps = [('>=', v), ('<', vkey(major, minor + 1, 0, MIN_PRE))]
        else:  # '^'
            comps = [('>=', v), ('<', caret_upper([major, minor, patch]))]
        return comps, pmms
    lo = vkey(major, minor or 0, patch or 0)
    if op in ('', '=', '~'):
        comps = [('>=', lo), ('<', partial_hi(major, minor))]
    elif op == '>=':
        comps = [('>=', lo)]
    elif op == '<=':
        comps = [('<', partial_hi(major, minor))]
    elif op == '>':
        comps = [('>=', partial_nxt(major, minor))]
    elif op == '<':
        comps = [('<', vkey(major, minor or 0, patch or 0, MIN_PRE))]
    else:  # '^'
        given = [x for x in (major, minor, patch) if x is not None]
        comps = [('>=', lo), ('<', caret_upper(given))]
    return comps, pmms


def hyphen_parts(a, b):
    comps = []
    pmms = []
    major, minor, patch, pre = a
    if major is not None:
        comps.append(('>=', vkey(major, minor or 0, patch or 0, pre)))
        if pre is not None:
            pmms.append((major, minor, patch))
    major, minor, patch, pre = b
    if major is not None:
        if minor is not None and patch is not None:
            comps.append(('<=', vkey(major, minor, patch, pre)))
        else:
            comps.append(('<', partial_hi(major, minor)))
        if pre is not None:
            pmms.append((major, minor, patch))
    return comps, pmms


def parse_alt(text):
    toks = text.split()
    comps = []
    pmms = []
    i = 0
    n = len(toks)
    while i < n:
        t = toks[i]
        if t == '-':
            return None
        op = OP_RE.match(t).group(1) or ''
        rest = t[len(op):]
        if rest == '':
            # operator, then the version in the next token
            if i + 1 >= n:
                return None
            pv = parse_partial(toks[i + 1], True, True)
            if pv is None:
                return None
            c, pm = op_parts(op, pv)
            i += 2
        elif op == '' and i + 1 < n and toks[i + 1] == '-':
            # hyphen range a - b
            if i + 2 >= n:
                return None
            a = parse_partial(rest, True, True)
            b = parse_partial(toks[i + 2], True, True)
            if a is None or b is None:
                return None
            c, pm = hyphen_parts(a, b)
            i += 3
        else:
            pv = parse_partial(rest, True, True)
            if pv is None:
                return None
            c, pm = op_parts(op, pv)
            i += 1
        comps += c
        pmms += pm
    return comps, pmms


def parse_range(text):
    alts = []
    for part in text.split('||'):
        alt = parse_alt(part.strip())
        if alt is None:
            return None
        alts.append(alt)
    return alts


def cmp_holds(op, k, v):
    if op == '>=':
        return v >= k
    if op == '<=':
        return v <= k
    if op == '<':
        return v < k
    if op == '>':
        return v > k
    if op == '=':
        return v == k
    return False  # 'F': never holds


def alt_fits(alt, ver):
    comps, pmms = alt
    for op, k in comps:
        if not cmp_holds(op, k, ver.key):
            return False
    if ver.haspre and ver.mmp not in pmms:
        return False
    return True


def fits_range(rng, ver):
    return any(alt_fits(alt, ver) for alt in rng)


# ---------------------------------------------------------------- solver

def solve(question, packages):
    """Return {name: Ver} for the first solution in the required order, or None."""
    cand_cache = {}

    def candidates(name):
        if name not in cand_cache:
            vs = packages.get(name, [])
            cand_cache[name] = sorted(vs, key=lambda v: (v.key, v.idx),
                                      reverse=True)
        return cand_cache[name]

    def forward(ch, cons):
        # every undecided needed package must still have a usable version
        for n, rs in cons.items():
            if n in ch:
                continue
            ok = False
            for v in candidates(n):
                if not all(fits_range(r, v) for r in rs):
                    continue
                if all(dn not in ch or fits_range(rg, ch[dn])
                       for dn, rg in v.deps):
                    ok = True
                    break
            if not ok:
                return False
        return True

    def dfs(ch, cons):
        pending = [n for n in cons if n not in ch]
        if not pending:
            return ch
        name = min(pending)
        for v in candidates(name):
            if not all(fits_range(r, v) for r in cons[name]):
                continue
            nch = dict(ch)
            nch[name] = v
            ncons = {k: list(x) for k, x in cons.items()}
            for dn, rg in v.deps:
                ncons.setdefault(dn, []).append(rg)
            if any(dn in nch and not fits_range(rg, nch[dn])
                   for dn, rg in v.deps):
                continue
            if not forward(nch, ncons):
                continue
            r = dfs(nch, ncons)
            if r is not None:
                return r
        return None

    cons = {}
    for name, rng in question:
        cons.setdefault(name, []).append(rng)
    return dfs({}, cons)


# ---------------------------------------------------------------- commands

def cmd_add(rest, packages, idx):
    toks = rest.split(None, 2)
    if len(toks) < 2:
        return 'BAD'
    name, vtext = toks[0], toks[1]
    pv = parse_partial(vtext, False, False)
    if pv is None:
        return 'BAD'
    deps = []
    dtext = toks[2].strip() if len(toks) > 2 else ''
    if dtext:
        for piece in dtext.split(';'):
            piece = piece.strip()
            if not piece:
                return 'BAD'
            sp = piece.split(None, 1)
            rng = parse_range(sp[1].strip() if len(sp) > 1 else '')
            if rng is None:
                return 'BAD'
            deps.append((sp[0], rng))
    v = Ver(vtext, pv, idx, name)
    v.deps = deps
    packages.setdefault(name, []).append(v)
    return None


def cmd_cmp(rest):
    toks = rest.split()
    if len(toks) != 2:
        return 'BAD'
    vers = []
    for t in toks:
        pv = parse_partial(t, False, False)
        if pv is None:
            return 'BAD'
        vers.append(Ver(t, pv))
    a, b = vers[0].key, vers[1].key
    return '-1' if a < b else ('1' if a > b else '0')


def cmd_sort(rest):
    vers = []
    for t in rest.split():
        pv = parse_partial(t, False, False)
        if pv is None:
            return 'BAD'
        vers.append(Ver(t, pv))
    vers.sort(key=lambda v: v.key)
    return ' '.join(v.text for v in vers)


def cmd_fit(rest):
    if ':' not in rest:
        return 'BAD'
    rtext, vtext = rest.split(':', 1)
    rng = parse_range(rtext.strip())
    if rng is None:
        return 'BAD'
    vers = []
    for t in vtext.split():
        pv = parse_partial(t, False, False)
        if pv is None:
            return 'BAD'
        vers.append(Ver(t, pv))
    sel = [v.text for v in vers if fits_range(rng, v)]
    return ' '.join(sel) if sel else '-'


def cmd_best(rest, packages):
    sp = rest.split(None, 1)
    if not sp:
        return 'BAD'
    rng = parse_range(sp[1].strip() if len(sp) > 1 else '')
    if rng is None:
        return 'BAD'
    best = None
    for v in packages.get(sp[0], []):
        if not fits_range(rng, v):
            continue
        if best is None or (v.key, v.idx) > (best.key, best.idx):
            best = v
    return best.text if best is not None else '-'


def cmd_solve(rest, packages):
    question = []
    if rest.strip():
        for piece in rest.split(';'):
            piece = piece.strip()
            if not piece:
                return 'BAD'
            sp = piece.split(None, 1)
            rng = parse_range(sp[1].strip() if len(sp) > 1 else '')
            if rng is None:
                return 'BAD'
            question.append((sp[0], rng))
    res = solve(question, packages)
    if res is None:
        return 'NONE'
    return ', '.join(f'{n} {res[n].text}' for n in sorted(res))


def main():
    packages = {}
    counter = 0
    out = []
    for raw in sys.stdin.read().splitlines():
        line = raw.strip()
        if not line:
            continue
        parts = line.split(None, 1)
        cmd = parts[0]
        rest = parts[1] if len(parts) > 1 else ''
        if cmd == 'ADD':
            counter += 1
            res = cmd_add(rest, packages, counter)
        elif cmd == 'CMP':
            res = cmd_cmp(rest)
        elif cmd == 'SORT':
            res = cmd_sort(rest)
        elif cmd == 'FIT':
            res = cmd_fit(rest)
        elif cmd == 'BEST':
            res = cmd_best(rest, packages)
        elif cmd == 'SOLVE':
            res = cmd_solve(rest, packages)
        else:
            res = 'BAD'
        if res is not None:
            out.append(res)
    if out:
        sys.stdout.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
