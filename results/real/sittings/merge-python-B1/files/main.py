import sys
from heapq import heappush, heappop, heapreplace, heapify
from collections import defaultdict


def split_words(s):
    """Split a line (bytes, no newline) into words as defined by the task."""
    n = len(s)
    if n == 0:
        return []
    words = []
    i = 0
    if s[0] != 32:
        j = s.find(b' ')
        if j == -1:
            return [s]
        words.append(s[:j])
        i = j
    while i < n:
        # s[i] is a space here
        if i + 1 == n or s[i + 1] == 32:
            words.append(b' ')
            i += 1
        else:
            j = s.find(b' ', i + 1)
            if j == -1:
                j = n
            words.append(s[i:j])
            i = j
    return words


def train(items, k):
    """items: list of (word_bytes, frequency). Returns (learned, tb).

    learned[i] = (a, b, count) for token id 256 + i.
    tb[id] = byte string of token id.

    Pair counts are kept incrementally on a doubly linked list of token
    nodes, so each merge only touches the occurrences of the merged pair.
    Keys of pairs are (a << 16) | b.
    """
    tb = [bytes([i]) for i in range(256)]
    learned = []
    if k <= 0 or not items:
        return learned, tb

    tok = []
    nf = []
    starts = []
    ends = []
    for w, f in items:
        starts.append(len(tok))
        tok.extend(w)
        nf.extend([f] * len(w))
        ends.append(len(tok) - 1)
    N = len(tok)
    nxt = list(range(1, N + 1))
    for e in ends:
        nxt[e] = -1
    prv = list(range(-1, N - 1))
    for s in starts:
        prv[s] = -1

    count = {}
    cget = count.get
    occ = defaultdict(list)
    for x in range(N):
        y = nxt[x]
        if y < 0:
            continue
        key = (tok[x] << 16) | tok[y]
        count[key] = cget(key, 0) + nf[x]
        occ[key].append(x)

    # Heap entries: (-count_at_push, bytes(a), a, bytes(b), b).
    # An entry may hold a count larger than the current one (stale); such
    # entries are re-pushed with the current count when they reach the top.
    # Every pair with a positive count always has an entry >= its count.
    heap = [(-c, tb[key >> 16], key >> 16, tb[key & 0xFFFF], key & 0xFFFF)
            for key, c in count.items()]
    heapify(heap)

    touched = set()
    while len(learned) < k:
        best = 0
        a = b = 0
        key = 0
        while heap:
            negc, ba, a, bb, b = heap[0]
            key = (a << 16) | b
            cur = cget(key, 0)
            if cur == -negc:
                heappop(heap)
                best = cur
                break
            if cur == 0:
                heappop(heap)
            else:
                heapreplace(heap, (-cur, ba, a, bb, b))
        if best < 2:
            break

        X = 256 + len(learned)
        learned.append((a, b, best))
        tb.append(tb[a] + tb[b])

        lst = occ.pop(key, [])
        lst.sort()
        for x in lst:
            if tok[x] != a:
                continue
            y = nxt[x]
            if y < 0 or tok[y] != b:
                continue
            f = nf[x]
            p = prv[x]
            q = nxt[y]
            # remove the links (p, x) and (y, q)
            if p >= 0:
                count[(tok[p] << 16) | a] -= f
            if q >= 0:
                count[(b << 16) | tok[q]] -= f
            # merge x and y into X
            tok[x] = X
            tok[y] = -1
            nxt[x] = q
            if q >= 0:
                prv[q] = x
            # add the links (p, X) and (X, q)
            if p >= 0:
                k3 = (tok[p] << 16) | X
                count[k3] = cget(k3, 0) + f
                occ[k3].append(p)
                touched.add(k3)
            if q >= 0:
                k4 = (X << 16) | tok[q]
                count[k4] = cget(k4, 0) + f
                occ[k4].append(x)
                touched.add(k4)
        # every occurrence of the merged pair was replaced
        count[key] = 0

        for k3 in touched:
            c = count[k3]
            if c > 0:
                ka = k3 >> 16
                kb = k3 & 0xFFFF
                heappush(heap, (-c, tb[ka], ka, tb[kb], kb))
        touched.clear()

    return learned, tb


def encode_word(w, rank, pa, pb):
    """Encode one word (bytes) with the learned merges."""
    L = len(w)
    if L == 1:
        return [w[0]]
    tok = list(w)
    nxt = list(range(1, L + 1))
    nxt[L - 1] = -1
    prv = list(range(-1, L - 1))
    rget = rank.get
    occ = {}
    for x in range(L - 1):
        r = rget((tok[x] << 16) | tok[x + 1])
        if r is not None:
            lst = occ.get(r)
            if lst is None:
                occ[r] = [x]
            else:
                lst.append(x)
    # heap of ranks of pairs that may be present; each rank is in the heap
    # exactly when it is pending (inheap)
    heap = list(occ)
    heapify(heap)
    inheap = set(heap)
    while heap:
        r = heappop(heap)
        inheap.discard(r)
        lst = occ.pop(r, None)
        if not lst:
            continue
        a = pa[r]
        b = pb[r]
        X = 256 + r
        lst.sort()
        for x in lst:
            if tok[x] != a:
                continue
            y = nxt[x]
            if y < 0 or tok[y] != b:
                continue
            p = prv[x]
            q = nxt[y]
            tok[x] = X
            tok[y] = -1
            nxt[x] = q
            if q >= 0:
                prv[q] = x
            if p >= 0:
                s = rget((tok[p] << 16) | X)
                if s is not None:
                    lst2 = occ.get(s)
                    if lst2 is None:
                        occ[s] = [p]
                    else:
                        lst2.append(p)
                    if s not in inheap:
                        inheap.add(s)
                        heappush(heap, s)
            if q >= 0:
                s = rget((X << 16) | tok[q])
                if s is not None:
                    lst2 = occ.get(s)
                    if lst2 is None:
                        occ[s] = [x]
                    else:
                        lst2.append(x)
                    if s not in inheap:
                        inheap.add(s)
                        heappush(heap, s)
    res = []
    i = 0
    while i >= 0:
        res.append(tok[i])
        i = nxt[i]
    return res


def show(bs):
    s = bs.decode('utf-8', 'replace')
    if '\n' in s or '\r' in s or '\t' in s:
        s = s.replace('\n', '\\n').replace('\r', '\\r').replace('\t', '\\t')
    return s


def main():
    data = sys.stdin.buffer.read()
    if not data:
        return
    lines = data.split(b'\n')
    if data.endswith(b'\n'):
        lines.pop()
    n = len(lines)

    parts = lines[0].split()
    k = int(parts[1]) if len(parts) >= 2 else 0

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

    freq = {}
    for line in train_lines:
        for w in split_words(line):
            freq[w] = freq.get(w, 0) + 1

    learned, tb = train(list(freq.items()), k)

    rank = {}
    pa = []
    pb = []
    out = []
    for i, (a, b, c) in enumerate(learned):
        rank[(a << 16) | b] = i
        pa.append(a)
        pb.append(b)
        out.append("%d %d %d %d" % (256 + i, a, b, c))

    memo = {}
    for line in enc_lines:
        ids = []
        for w in split_words(line):
            r = memo.get(w)
            if r is None:
                r = encode_word(w, rank, pa, pb)
                memo[w] = r
            ids.extend(r)
        out.append(" ".join(map(str, ids)))

    ntok = len(tb)
    for line in dec_lines:
        try:
            ids = [int(p) for p in line.split()]
        except ValueError:
            ids = None
        if ids is None or any(i < 0 or i >= ntok for i in ids):
            out.append("BAD")
        else:
            out.append(show(b''.join(tb[i] for i in ids)))

    if out:
        sys.stdout.buffer.write(("\n".join(out) + "\n").encode('utf-8'))


main()
