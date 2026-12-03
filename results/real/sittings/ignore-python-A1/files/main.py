import sys


def parse_class(p, i):
    """p[i] is '['. Return (neg, ranges, next_index), or None if the class is unclosed.
    ranges is a list of (lo_ord, hi_ord)."""
    n = len(p)
    j = i + 1
    neg = False
    if j < n and p[j] in '!^':
        neg = True
        j += 1
    ranges = []
    first = True
    while True:
        if j >= n:
            return None
        c = p[j]
        if c == ']' and not first:
            j += 1
            break
        first = False
        if c == '\\':
            if j + 1 >= n:
                return None
            lo = p[j + 1]
            j += 2
        else:
            lo = c
            j += 1
        if j + 1 < n and p[j] == '-' and p[j + 1] != ']':
            if p[j + 1] == '\\':
                if j + 2 >= n:
                    return None
                hi = p[j + 2]
                j += 3
            else:
                hi = p[j + 1]
                j += 2
        else:
            hi = lo
        ranges.append((ord(lo), ord(hi)))
    return neg, ranges, j


def tokenize(part):
    """Turn one pattern part into tokens. Return None if it matches nothing.
    Token kinds: 0 literal (value=char), 1 star, 2 any-one, 3 class (value=neg, extra=ranges)."""
    toks = []
    i = 0
    n = len(part)
    while i < n:
        c = part[i]
        if c == '\\':
            if i + 1 >= n:
                return None
            toks.append((0, part[i + 1], None))
            i += 2
        elif c == '*':
            toks.append((1, None, None))
            i += 1
        elif c == '?':
            toks.append((2, None, None))
            i += 1
        elif c == '[':
            res = parse_class(part, i)
            if res is None:
                return None
            neg, ranges, i = res
            toks.append((3, neg, ranges))
        else:
            toks.append((0, c, None))
            i += 1
    return toks


def tok_ok(t, ch):
    kind = t[0]
    if kind == 0:
        return t[1] == ch
    if kind == 2:
        return True
    o = ord(ch)
    inside = False
    for lo, hi in t[2]:
        if lo <= o <= hi:
            inside = True
            break
    return inside != t[1]


def glob_match(toks, s):
    """Whole-string match of a token list (no slashes in s)."""
    m = len(toks)
    n = len(s)
    i = 0
    j = 0
    star = -1
    mark = 0
    while i < n:
        if j < m and toks[j][0] == 1:
            star = j
            mark = i
            j += 1
        elif j < m and tok_ok(toks[j], s[i]):
            i += 1
            j += 1
        elif star != -1:
            j = star + 1
            mark += 1
            i = mark
        else:
            return False
    while j < m and toks[j][0] == 1:
        j += 1
    return j == m


def compile_line(line):
    """Return (neg, folder_only, anchored, compiled_parts, has_dstar), or None if the line
    has no effect or matches nothing. compiled_parts entries are token lists, or None for '**'."""
    s = line
    if s.strip(' ') == '' or s[0] == '#':
        return None
    # Drop trailing spaces, except a space directly preceded by a backslash.
    end = len(s)
    while end > 0 and s[end - 1] == ' ' and not (end >= 2 and s[end - 2] == '\\'):
        end -= 1
    s = s[:end]
    neg = False
    if s[0] == '!':
        neg = True
        s = s[1:]
    folder_only = False
    if s.endswith('/'):
        folder_only = True
        s = s[:-1]
    if s == '':
        return None
    anchored = '/' in s
    if anchored and s[0] == '/':
        s = s[1:]
    if s == '':
        return None
    raws = s.split('/') if anchored else [s]
    compiled = []
    has_dstar = False
    for raw in raws:
        if anchored and raw == '**':
            compiled.append(None)
            has_dstar = True
        else:
            t = tokenize(raw)
            if t is None:
                return None
            compiled.append(t)
    return neg, folder_only, anchored, compiled, has_dstar


def match_anch(parts_pat, has_dstar, S):
    """Anchored pattern (list of parts, None = '**') against whole path parts S."""
    k = len(S)
    m = len(parts_pat)
    if not has_dstar and m != k:
        return False
    cur = {0}
    for i in range(m):
        toks = parts_pat[i]
        if toks is None:
            lo = min(cur)
            if i == m - 1:
                # last '**': one or more whole parts
                if lo >= k:
                    return False
                cur = {k}
            else:
                # zero or more whole parts
                cur = set(range(lo, k + 1))
        else:
            nxt = set()
            for j in cur:
                if j < k and glob_match(toks, S[j]):
                    nxt.add(j + 1)
            if not nxt:
                return False
            cur = nxt
    return k in cur


def main():
    raw = sys.stdin.buffer.read().decode('utf-8', errors='surrogateescape')
    lines = raw.split('\n')
    if lines and lines[-1] == '':
        lines.pop()
    lines = [l[:-1] if l.endswith('\r') else l for l in lines]
    if not lines:
        return
    try:
        n = int(lines[0].strip())
    except ValueError:
        n = 0
    if n < 0:
        n = 0
    pat_lines = lines[1:1 + n]
    while len(pat_lines) < n:
        pat_lines.append('')
    path_lines = lines[1 + n:]

    neg_of = [False] * (n + 1)
    nonanch = []  # (idx, folder_only, tokens), ascending idx
    anch = []     # (idx, folder_only, parts, has_dstar), ascending idx
    for idx in range(1, n + 1):
        c = compile_line(pat_lines[idx - 1])
        if c is None:
            continue
        neg, fo, anchored, compiled, hd = c
        neg_of[idx] = neg
        if anchored:
            anch.append((idx, fo, compiled, hd))
        else:
            nonanch.append((idx, fo, compiled[0]))
    nonanch_rev = nonanch[::-1]
    anch_rev = anch[::-1]

    na_cache = {}

    def nonanch_best(name, is_folder):
        key = (name, is_folder)
        r = na_cache.get(key)
        if r is None:
            r = 0
            for idx, fo, toks in nonanch_rev:
                if fo and not is_folder:
                    continue
                if glob_match(toks, name):
                    r = idx
                    break
            na_cache[key] = r
        return r

    def decide(S, is_folder):
        """Index of the last matching pattern line for path parts S, or 0."""
        best = nonanch_best(S[-1], is_folder)
        for idx, fo, parts_pat, hd in anch_rev:
            if idx < best:
                break
            if fo and not is_folder:
                continue
            if match_anch(parts_pat, hd, S):
                return idx
        return best

    fcache = {}
    out = []
    for path in path_lines:
        if path == '':
            continue
        is_folder = path.endswith('/')
        body = path[:-1] if is_folder else path
        parts = body.split('/')
        k = len(parts)
        ans = None
        # Outermost ancestor folders first; the first ignored one decides.
        for d in range(1, k):
            key = tuple(parts[:d])
            r = fcache.get(key)
            if r is None:
                r = decide(parts[:d], True)
                fcache[key] = r
            if r and not neg_of[r]:
                ans = 'I %d' % r
                break
        if ans is None:
            if is_folder:
                key = tuple(parts)
                r = fcache.get(key)
                if r is None:
                    r = decide(parts, True)
                    fcache[key] = r
            else:
                r = decide(parts, False)
            if not r or neg_of[r]:
                ans = 'K %d' % r
            else:
                ans = 'I %d' % r
        out.append(ans)

    if out:
        sys.stdout.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
