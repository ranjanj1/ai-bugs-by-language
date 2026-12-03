import sys
import heapq
from collections import Counter
from operator import add


def split_words(line):
    # A word starts at the beginning of the line (if the line does not start
    # with a space) and at every space; it runs up to the next space.
    if not line:
        return []
    pieces = line.split(b' ')
    words = []
    if pieces[0]:
        words.append(pieces[0])
    for piece in pieces[1:]:
        words.append(b' ' + piece)
    return words


def encode_word(w, rules):
    # rules: (a * 4096 + b) -> new token id (its learn order).
    # Repeatedly apply the lowest-ranked rule present in the word.
    # Ranks of newly created pairs are always larger than the current rank,
    # so processing occurrences in (rank, position) order is equivalent to
    # the pass-by-pass definition.
    tok = list(w)
    m = len(tok)
    if m < 2 or not rules:
        return tok
    get = rules.get
    nxt = list(range(1, m + 1))
    nxt[m - 1] = -1
    prv = list(range(-1, m - 1))
    alive = [True] * m
    heap = []
    for i in range(m - 1):
        r = get(tok[i] * 4096 + tok[i + 1])
        if r is not None:
            heap.append((r, i))
    if not heap:
        return tok
    heapq.heapify(heap)
    heappush = heapq.heappush
    heappop = heapq.heappop
    while heap:
        r, i = heappop(heap)
        if not alive[i]:
            continue
        j = nxt[i]
        if j < 0 or get(tok[i] * 4096 + tok[j]) != r:
            continue
        tok[i] = r
        alive[j] = False
        k2 = nxt[j]
        nxt[i] = k2
        if k2 >= 0:
            prv[k2] = i
        p = prv[i]
        if p >= 0:
            rr = get(tok[p] * 4096 + r)
            if rr is not None:
                heappush(heap, (rr, p))
        if k2 >= 0:
            rr = get(r * 4096 + tok[k2])
            if rr is not None:
                heappush(heap, (rr, i))
    out = []
    i = 0
    while i >= 0:
        out.append(tok[i])
        i = nxt[i]
    return out


def main():
    data = sys.stdin.buffer.read()
    lines = data.split(b'\n')
    if lines and lines[-1] == b'':
        lines.pop()
    n = len(lines)
    if n == 0:
        return

    parts = lines[0].split()
    k = int(parts[1].decode('ascii')) if len(parts) > 1 else 0

    idx = 1
    train_lines = []
    while idx < n and lines[idx].rstrip(b'\r') != b'---':
        train_lines.append(lines[idx])
        idx += 1
    idx += 1
    enc_lines = []
    while idx < n and lines[idx].rstrip(b'\r') != b'===':
        enc_lines.append(lines[idx])
        idx += 1
    idx += 1
    dec_lines = lines[idx:] if idx < n else []

    # ---- training ----
    freq = {}
    for line in train_lines:
        for w in split_words(line):
            freq[w] = freq.get(w, 0) + 1
    words = list(freq.keys())
    wfreq = [freq[w] for w in words]
    strs = [w.decode('latin-1') for w in words]
    del freq

    cnt = {}
    index = {}
    for wid in range(len(strs)):
        s = strs[wid]
        if len(s) < 2:
            continue
        f = wfreq[wid]
        for p, c in Counter(map(add, s, s[1:])).items():
            cnt[p] = cnt.get(p, 0) + c * f
            st = index.get(p)
            if st is None:
                index[p] = {wid}
            else:
                st.add(wid)

    tokbytes = [bytes([i]) for i in range(256)]
    merges = []  # (new_id, a, b, count)

    heap = []
    for p, c in cnt.items():
        if c >= 2:
            a = ord(p[0])
            b = ord(p[1])
            heap.append((-c, tokbytes[a], a, tokbytes[b], b))
    heapq.heapify(heap)
    heappush = heapq.heappush
    heappop = heapq.heappop

    t = 0
    while t < k:
        found = None
        while heap:
            negc, _, a, _, b = heappop(heap)
            p = chr(a) + chr(b)
            if cnt.get(p, 0) == -negc:
                found = (p, a, b, -negc)
                break
        if found is None:
            break
        p, a, b, c = found
        if c < 2:
            break
        z = 256 + t
        nc = chr(z)
        tokbytes.append(tokbytes[a] + tokbytes[b])
        merges.append((z, a, b, c))

        changed = set()
        wids = index.pop(p, ())
        for wid in wids:
            s_old = strs[wid]
            if p not in s_old:
                continue
            f = wfreq[wid]
            s_new = s_old.replace(p, nc)
            for q, m in Counter(map(add, s_old, s_old[1:])).items():
                cnt[q] = cnt.get(q, 0) - m * f
                changed.add(q)
            for q, m in Counter(map(add, s_new, s_new[1:])).items():
                cnt[q] = cnt.get(q, 0) + m * f
                changed.add(q)
                st = index.get(q)
                if st is None:
                    index[q] = {wid}
                else:
                    st.add(wid)
            strs[wid] = s_new

        cnt.pop(p, None)
        for q in changed:
            cq = cnt.get(q, 0)
            if cq >= 2:
                x = ord(q[0])
                y = ord(q[1])
                heappush(heap, (-cq, tokbytes[x], x, tokbytes[y], y))
            elif cq <= 0:
                cnt.pop(q, None)
                index.pop(q, None)
        t += 1

    rules = {}
    for z, a, b, c in merges:
        rules[a * 4096 + b] = z

    # ---- output ----
    out = []
    for z, a, b, c in merges:
        out.append("%d %d %d %d" % (z, a, b, c))

    enc_cache = {}
    for line in enc_lines:
        ids = []
        for w in split_words(line):
            r = enc_cache.get(w)
            if r is None:
                r = encode_word(w, rules)
                enc_cache[w] = r
            ids.extend(r)
        out.append(' '.join(map(str, ids)))

    ntok = len(tokbytes)
    for line in dec_lines:
        s = line.strip()
        if not s:
            out.append('')
            continue
        buf = []
        bad = False
        for part in s.split(b' '):
            if not part.isdigit():
                bad = True
                break
            v = int(part)
            if v >= ntok:
                bad = True
                break
            buf.append(tokbytes[v])
        if bad:
            out.append('BAD')
            continue
        text = b''.join(buf).decode('utf-8', 'replace')
        text = text.replace('\n', '\\n').replace('\r', '\\r').replace('\t', '\\t')
        out.append(text)

    if out:
        sys.stdout.buffer.write(('\n'.join(out) + '\n').encode('utf-8'))


if __name__ == '__main__':
    main()
