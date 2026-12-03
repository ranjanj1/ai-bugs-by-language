import sys
from heapq import heappush, heappop

INF = 1 << 80
BIG_ROADS = 1 << 30


def _in(x, a, b):
    # Time-of-day x in the window [a, b), wrapping past midnight when a > b.
    # a == b means the whole day.
    if a == b:
        return True
    if a < b:
        return a <= x < b
    return x >= a or x < b


def arrive(t, arc):
    """Earliest arrival at the far end of a non-plain arc, starting at time t or later.

    Waiting is free, so the candidate departure times are: t itself, and the
    earliest moment >= t at each breakpoint time-of-day (open start, slow start,
    slow end). Validity and travel time depend only on time-of-day, so the
    minimum over these candidates is the true earliest arrival.
    """
    mins = arc[1]
    of = arc[4]
    ot = arc[5]
    sf = arc[6]
    st = arc[7]
    slowt = arc[8]
    tod = t % 1440
    base = t - tod
    best = INF
    if _in(tod, of, ot):
        best = t + (slowt if _in(tod, sf, st) else mins)
    for b in (of, sf, st):
        if not _in(b, of, ot):
            continue
        c = base + b
        if c < t:
            c += 1440
        a = c + (slowt if _in(b, sf, st) else mins)
        if a < best:
            best = a
    return best


def earliest(N, adj, s, d, start, avoid):
    # No budget and no road limit: only the earliest arrival matters.
    # Earliest-arrival Dijkstra is exact because arrival is FIFO (waiting allowed).
    dist = [INF] * (N + 1)
    dist[s] = start
    heap = [(start, s)]
    while heap:
        t, v = heappop(heap)
        if t > dist[v]:
            continue
        if v == d:
            return t
        for arc in adj[v]:
            to = arc[0]
            if avoid[to]:
                continue
            if arc[3]:
                nt = t + arc[1]
            else:
                nt = arrive(t, arc)
            if nt < dist[to]:
                dist[to] = nt
                heappush(heap, (nt, to))
    return None


def constrained(N, adj, s, d, start, budget_lim, maxroads_lim, avoid):
    # Label-setting over (arrival, toll, roads) with Pareto dominance.
    # Labels are popped in arrival order, so any label already accepted at a
    # node has arrival <= the current one; dominance is then just a check on
    # (toll, roads). The destination is never expanded: a walk that reaches it
    # and continues is dominated by the walk that stops there.
    acc = [None] * (N + 1)
    bestT = INF
    bestC = 0
    bestK = 0
    heap = [(start, 0, 0, s)]
    while heap:
        t, c, k, v = heappop(heap)
        if t >= bestT:
            break
        L = acc[v]
        if L is None:
            acc[v] = [(c, k)]
        else:
            dom = False
            for c2, k2 in L:
                if c2 <= c and k2 <= k:
                    dom = True
                    break
            if dom:
                continue
            L.append((c, k))
        nk = k + 1
        if nk > maxroads_lim:
            continue
        for arc in adj[v]:
            to = arc[0]
            if avoid[to]:
                continue
            nc = c + arc[2]
            if nc > budget_lim:
                continue
            if arc[3]:
                nt = t + arc[1]
            else:
                nt = arrive(t, arc)
            if to == d:
                if nt < bestT or (nt == bestT and (nc < bestC or (nc == bestC and nk < bestK))):
                    bestT = nt
                    bestC = nc
                    bestK = nk
                continue
            if nt >= bestT:
                continue
            L = acc[to]
            if L is not None:
                dom = False
                for c2, k2 in L:
                    if c2 <= nc and k2 <= nk:
                        dom = True
                        break
                if dom:
                    continue
            heappush(heap, (nt, nc, nk, to))
    if bestT == INF:
        return None
    return (bestT, bestC, bestK)


def solve(N, adj, s, d, start, budget, maxroads, avoid_list):
    avoid = [False] * (N + 1)
    for x in avoid_list:
        if 1 <= x <= N:
            avoid[x] = True
    if avoid[s] or avoid[d]:
        return None
    if s == d:
        return (start, 0, 0)
    if budget == -1 and maxroads == -1:
        t = earliest(N, adj, s, d, start, avoid)
        return None if t is None else (t, 0, 0)
    budget_lim = INF if budget == -1 else budget
    maxroads_lim = BIG_ROADS if maxroads == -1 else maxroads
    return constrained(N, adj, s, d, start, budget_lim, maxroads_lim, avoid)


def fmt(res, budget, maxroads):
    if res is None:
        return "NO"
    T, c, k = res
    if budget == -1 and maxroads == -1:
        return str(T)
    return "%d %d %d" % (T, c, k)


def main():
    data = sys.stdin.read().split()
    if not data:
        return
    p = 0
    N = int(data[p])
    M = int(data[p + 1])
    Q = int(data[p + 2])
    p += 3

    adj = [[] for _ in range(N + 1)]
    for _ in range(M):
        p += 1  # 'R'
        a = int(data[p])
        b = int(data[p + 1])
        mins = int(data[p + 2])
        toll = int(data[p + 3])
        p += 4
        opn = False
        of = 0
        ot = 0
        slw = False
        sf = 0
        st = 0
        pct = 0
        oneway = False
        while p < len(data):
            kw = data[p].upper()
            if kw == 'OPEN':
                opn = True
                of = int(data[p + 1])
                ot = int(data[p + 2])
                p += 3
            elif kw == 'SLOW':
                slw = True
                sf = int(data[p + 1])
                st = int(data[p + 2])
                pct = int(data[p + 3])
                p += 4
            elif kw == 'ONEWAY':
                oneway = True
                p += 1
            else:
                break
        if a == b:
            continue  # a self-loop never helps
        plain = (not opn) and (not slw)
        if opn:
            ofa, ota = of, ot
        else:
            ofa, ota = 0, 0  # (0, 0) means always open
        if slw:
            sfa, sta = sf, st
            slowt = (mins * (100 + pct) + 99) // 100  # ceil
        else:
            sfa, sta = 0, 0  # (0, 0) means always slow; slowt == mins, so no effect
            slowt = mins
        adj[a].append((b, mins, toll, plain, ofa, ota, sfa, sta, slowt))
        if not oneway:
            adj[b].append((a, mins, toll, plain, ofa, ota, sfa, sta, slowt))

    out = []
    for _ in range(Q):
        p += 1  # 'Q'
        s = int(data[p])
        d = int(data[p + 1])
        start = int(data[p + 2])
        budget = int(data[p + 3])
        maxroads = int(data[p + 4])
        p += 5
        avoid_list = []
        if p < len(data) and data[p].upper() == 'AVOID':
            p += 1
            while p < len(data) and data[p].upper() != 'Q':
                avoid_list.append(int(data[p]))
                p += 1
        res = solve(N, adj, s, d, start, budget, maxroads, avoid_list)
        out.append(fmt(res, budget, maxroads))
    if out:
        sys.stdout.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
