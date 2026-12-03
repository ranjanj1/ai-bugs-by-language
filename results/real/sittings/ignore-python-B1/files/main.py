import sys


def parse_class(seg, i):
    """Parse a bracket expression starting at seg[i] == '['.
    Returns (token, next_index) or None if there is no closing ']'."""
    n = len(seg)
    j = i + 1
    neg = False
    if j < n and seg[j] in '!^':
        neg = True
        j += 1
    ranges = []
    first = True
    while True:
        if j >= n:
            return None
        c = seg[j]
        if c == ']' and not first:
            j += 1
            break
        if c == '\\':
            if j + 1 >= n:
                return None
            lo = seg[j + 1]
            j += 2
        else:
            lo = c
            j += 1
        first = False
        # A '-' that is not last in the list makes a range.
        if j + 1 < n and seg[j] == '-' and seg[j + 1] != ']':
            if seg[j + 1] == '\\':
                if j + 2 >= n:
                    return None
                hi = seg[j + 2]
                j += 3
            else:
                hi = seg[j + 1]
                j += 2
            ranges.append((lo, hi))
        else:
            ranges.append((lo, lo))
    return ('[', neg, tuple(ranges)), j


def tokenize(seg):
    """Turn a part of a pattern into a tuple of tokens. Returns None if the
    part is dead (unused trailing backslash or unclosed bracket)."""
    toks = []
    i = 0
    n = len(seg)
    while i < n:
        c = seg[i]
        if c == '\\':
            if i + 1 >= n:
                return None
            toks.append(('c', seg[i + 1]))
            i += 2
        elif c == '*':
            if not toks or toks[-1][0] != '*':
                toks.append(('*',))
            i += 1
        elif c == '?':
            toks.append(('?',))
            i += 1
        elif c == '[':
            r = parse_class(seg, i)
            if r is None:
                return None
            toks.append(r[0])
            i = r[1]
        else:
            toks.append(('c', c))
            i += 1
    return tuple(toks)


def char_ok(tok, c):
    kind = tok[0]
    if kind == 'c':
        return c == tok[1]
    if kind == '?':
        return True
    inside = False
    for lo, hi in tok[2]:
        if lo <= c <= hi:
            inside = True
            break
    return inside != tok[1]


def seg_match(T, s):
    """Glob match of tokens T against one whole part s. Greedy with backtrack
    to the last star; correct because '*' is the only multi-char matcher."""
    m = len(T)
    n = len(s)
    i = 0
    k = 0
    sk = -1
    si = -1
    while i < n:
        if k < m and T[k][0] == '*':
            sk = k
            si = i
            k += 1
        elif k < m and char_ok(T[k], s[i]):
            i += 1
            k += 1
        elif sk != -1:
            k = sk + 1
            si += 1
            i = si
        else:
            return False
    while k < m and T[k][0] == '*':
        k += 1
    return k == m


def is_literal(toks):
    for t in toks:
        if t[0] != 'c':
            return False
    return True


def compile_glob(toks):
    """Return a function s -> bool that tells whether the tokens match the part s."""
    if all(t[0] in ('c', '*') for t in toks):
        pieces = ['']
        for t in toks:
            if t[0] == '*':
                pieces.append('')
            else:
                pieces[-1] += t[1]
        if len(pieces) == 1:
            lit = pieces[0]
            return lambda s: s == lit
        first = pieces[0]
        last = pieces[-1]
        mids = [p for p in pieces[1:-1] if p]
        lf = len(first)
        ll = len(last)

        def fn(s):
            n = len(s)
            if n < lf + ll or not (s.startswith(first) and s.endswith(last)):
                return False
            pos = lf
            end = n - ll
            for mp in mids:
                j = s.find(mp, pos, end)
                if j < 0:
                    return False
                pos = j + len(mp)
            return True
        return fn
    return lambda s: seg_match(toks, s)


def leading_run(toks):
    out = []
    for t in toks:
        if t[0] != 'c':
            break
        out.append(t[1])
    return ''.join(out)


def trailing_run(toks):
    out = []
    for t in reversed(toks):
        if t[0] != 'c':
            break
        out.append(t[1])
    return ''.join(reversed(out))


class GlobIndex:
    """Finds which glob token-tuples match a given part, without trying all of
    them for every part. items: list of (tokens, payload)."""

    def __init__(self, items):
        self.exact = {}
        self.suf = {}
        self.pre = {}
        self.free = []
        for toks, payload in items:
            if is_literal(toks):
                lit = ''.join(t[1] for t in toks)
                self.exact.setdefault(lit, []).append(payload)
                continue
            fn = compile_glob(toks)
            tr = trailing_run(toks)
            ld = leading_run(toks)
            if tr:
                self.suf.setdefault(tr, []).append((fn, payload))
            elif ld:
                self.pre.setdefault(ld, []).append((fn, payload))
            else:
                self.free.append((fn, payload))
        self.suf_lens = sorted({len(k) for k in self.suf})
        self.pre_lens = sorted({len(k) for k in self.pre})

    def match(self, s):
        res = []
        lst = self.exact.get(s)
        if lst:
            res.extend(lst)
        n = len(s)
        for L in self.suf_lens:
            if L <= n:
                lst = self.suf.get(s[n - L:])
                if lst:
                    for fn, pl in lst:
                        if fn(s):
                            res.append(pl)
        for L in self.pre_lens:
            if L <= n:
                lst = self.pre.get(s[:L])
                if lst:
                    for fn, pl in lst:
                        if fn(s):
                            res.append(pl)
        for fn, pl in self.free:
            if fn(s):
                res.append(pl)
        return res


class Pat:
    __slots__ = ('idx', 'neg', 'folder_only', 'anchored', 'segs')

    def __init__(self, idx, neg, folder_only, anchored, segs):
        self.idx = idx
        self.neg = neg
        self.folder_only = folder_only
        self.anchored = anchored
        # list of (tokens or None, is_double_star)
        self.segs = segs


def parse_line(raw, idx):
    """Returns a Pat, or None if the line has no effect or matches nothing
    (both behave the same: such a pattern never decides anything)."""
    if raw.strip(' ') == '':
        return None
    if raw.startswith('#'):
        return None
    s = raw
    # Drop trailing spaces, except a space that has a backslash right before it.
    while s and s[-1] == ' ' and not (len(s) >= 2 and s[-2] == '\\'):
        s = s[:-1]
    neg = False
    if s.startswith('!'):
        neg = True
        s = s[1:]
    folder_only = False
    if s.endswith('/'):
        folder_only = True
        s = s[:-1]
    if s == '':
        return None
    anchored = '/' in s
    if s.startswith('/'):
        s = s[1:]
    if s == '':
        return None
    if anchored:
        segs = []
        for rp in s.split('/'):
            if rp == '**':
                segs.append((None, True))
            else:
                toks = tokenize(rp)
                if toks is None:
                    return None
                segs.append((toks, False))
    else:
        toks = tokenize(s)
        if toks is None:
            return None
        segs = [(toks, False)]
    return Pat(idx, neg, folder_only, anchored, segs)


def main():
    data = sys.stdin.buffer.read().decode('utf-8')
    lines = data.split('\n')
    lines = [l[:-1] if l.endswith('\r') else l for l in lines]
    if not lines or lines[0].strip() == '':
        return
    n = int(lines[0].strip())
    pat_lines = lines[1:1 + n]
    path_lines = [p for p in lines[1 + n:] if p != '']

    pats = {}
    na_items = []     # (tokens, pattern) for non-anchored patterns
    anch = []         # anchored patterns, in line order
    for i, raw in enumerate(pat_lines, 1):
        p = parse_line(raw, i)
        if p is None:
            continue
        pats[i] = p
        if not p.anchored:
            na_items.append((p.segs[0][0], p))
        else:
            anch.append(p)
    gi_na = GlobIndex(na_items)

    # Bit-parallel NFA over all anchored patterns. Each pattern owns a block of
    # bits: positions 0..k-1 are "pattern parts consumed so far" and position k
    # is the accepting state. Blocks are laid out in line order, so the highest
    # set accepting bit belongs to the highest-numbered matching pattern.
    STAR = 0       # positions of '**' segments (they stay put when consuming)
    ZERO = 0       # '**' positions that are not last (may consume zero parts)
    LASTSTAR = 0   # position of a last '**' segment (consuming moves to accept)
    ACC = 0        # accepting positions
    FO = 0         # accepting positions of folder-only patterns
    INIT = 0       # start positions
    BIT2PAT = {}
    np_pos = {}    # token tuple -> bits of normal positions with that part
    base = 0
    for p in anch:
        k = len(p.segs)
        for i, (toks, st2) in enumerate(p.segs):
            pos = base + i
            if st2:
                STAR |= 1 << pos
                if i < k - 1:
                    ZERO |= 1 << pos
                else:
                    LASTSTAR |= 1 << pos
            else:
                np_pos[toks] = np_pos.get(toks, 0) | (1 << pos)
        INIT |= 1 << base
        ACC |= 1 << (base + k)
        BIT2PAT[base + k] = p
        if p.folder_only:
            FO |= 1 << (base + k)
        base += k + 1
    NONFO_ACC = ACC & ~FO
    gi_np = GlobIndex(list(np_pos.items()))
    np_memo = {}

    def closure(x):
        while True:
            y = x | ((x & ZERO) << 1)
            if y == x:
                return x
            x = y

    def step(cur, s):
        L = np_memo.get(s)
        if L is None:
            L = 0
            for mk in gi_np.match(s):
                L |= mk
            np_memo[s] = L
        nxt = ((cur & L) << 1) | (cur & STAR) | ((cur & LASTSTAR) << 1)
        return closure(nxt)

    INIT0 = closure(INIT)

    na_memo = {}

    def na_best(part):
        """(best non-anchored pattern any, best among non-folder-only)."""
        r = na_memo.get(part)
        if r is None:
            ms = gi_na.match(part)
            any_ = 0
            file_ = 0
            for p in ms:
                if p.idx > any_:
                    any_ = p.idx
                if not p.folder_only and p.idx > file_:
                    file_ = p.idx
            r = (any_, file_)
            na_memo[part] = r
        return r

    out = []
    for line in path_lines:
        is_folder = line.endswith('/')
        body = line[:-1] if is_folder else line
        parts = body.split('/')
        m = len(parts)
        cur = INIT0
        ans = None
        for t in range(1, m + 1):
            s = parts[t - 1]
            if cur:
                cur = step(cur, s)
            last = (t == m)
            f = is_folder if last else True   # is this prefix a folder?
            any_, file_ = na_best(s)
            nb = file_ if (last and not is_folder) else any_
            acc = cur & (ACC if f else NONFO_ACC)
            ab = BIT2PAT[acc.bit_length() - 1].idx if acc else 0
            best = nb if nb > ab else ab
            ign = (not pats[best].neg) if best else False
            if last:
                ans = ('I ' if ign else 'K ') + str(best)
            elif ign:
                # Ancestor folder is ignored: the path is ignored by its decider.
                ans = 'I ' + str(best)
                break
        out.append(ans)

    if out:
        sys.stdout.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
