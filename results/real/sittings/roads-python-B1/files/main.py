import sys
from heapq import heappush, heappop
from bisect import bisect_right

NO_LIMIT = 1 << 62   # stands in for "no budget"
K_LIMIT = 1 << 30    # stands in for "no road limit"


def in_win(x, a, b):
    """Is time of day x inside the window [a, b) with midnight wrap; a == b means always."""
    if a == b:
        return True
    if a < b:
        return a <= x < b
    return x >= a or x < b


def make_edge(w, m, tl, owin, swin):
    """Build an edge tuple (target, toll, min_travel, minutes, breakpoints, table).

    min_travel is a lower bound on the travel time of this edge. For a simple edge
    (always open, constant travel time) breakpoints is None and minutes is that time.
    """
    open_always = owin is None or owin[0] == owin[1]
    if swin is None:
        slow_mode = 0          # never slow
        sp = 0
    elif swin[0] == swin[1]:
        slow_mode = 2          # always slow
        sp = swin[2]
    else:
        slow_mode = 1          # slow in a window
        sp = swin[2]
    slow_tt = (m * (100 + sp) + 99) // 100   # ceil(m * (100+sp) / 100), value >= 1

    if open_always and slow_mode != 1:
        tt = slow_tt if slow_mode == 2 else m
        return (w, tl, tt, tt, None, None)

    bps_set = {0}
    if not open_always:
        bps_set.add(owin[0])
        bps_set.add(owin[1])
    if slow_mode == 1:
        bps_set.add(swin[0])
        bps_set.add(swin[1])
    bps = sorted(bps_set)
    L = len(bps)
    opens = []
    tts = []
    for b in bps:
        o = open_always or in_win(b, owin[0], owin[1])
        if slow_mode == 0:
            sl = False
        elif slow_mode == 2:
            sl = True
        else:
            sl = in_win(b, swin[0], swin[1])
        opens.append(o)
        tts.append(slow_tt if sl else m)
    # For a time of day x inside interval idx (bps[idx] <= x < bps[idx+1]) the earliest
    # arrival offset from x is min(tts[idx] if open there, C - x), where C is the minimum
    # of (A_j + tts[j]) over the other open regions j, with A_j = bps[j] if j > idx
    # (the region starts later today) and bps[j] + 1440 if j < idx (tomorrow).
    BIG = 1 << 62
    tab = []
    for idx in range(L):
        a = tts[idx] if opens[idx] else BIG
        C = BIG
        for j in range(L):
            if j == idx or not opens[j]:
                continue
            A = bps[j] if j > idx else bps[j] + 1440
            if A + tts[j] < C:
                C = A + tts[j]
        tab.append((a, C))
    return (w, tl, min(tts), m, bps, tab)


def main():
    data = sys.stdin.read().split()
    ntok = len(data)
    N = int(data[0])
    M = int(data[1])
    Q = int(data[2])
    pos = 3

    adj = [[] for _ in range(N + 1)]
    for _ in range(M):
        pos += 1  # 'R'
        a = int(data[pos])
        b = int(data[pos + 1])
        m = int(data[pos + 2])
        tl = int(data[pos + 3])
        pos += 4
        owin = None
        swin = None
        oneway = False
        while pos < ntok:
            kw = data[pos].upper()
            if kw == 'OPEN':
                owin = (int(data[pos + 1]), int(data[pos + 2]))
                pos += 3
            elif kw == 'SLOW':
                swin = (int(data[pos + 1]), int(data[pos + 2]), int(data[pos + 3]))
                pos += 4
            elif kw == 'ONEWAY':
                oneway = True
                pos += 1
            else:
                break
        if a == b:
            continue  # a self-loop never helps: it only adds time, tolls and roads
        adj[a].append(make_edge(b, m, tl, owin, swin))
        if not oneway:
            adj[b].append(make_edge(a, m, tl, owin, swin))

    queries = []
    for _ in range(Q):
        pos += 1  # 'Q'
        s = int(data[pos])
        d = int(data[pos + 1])
        st = int(data[pos + 2])
        bud = int(data[pos + 3])
        mr = int(data[pos + 4])
        pos += 5
        avoid = []
        if pos < ntok and data[pos].upper() == 'AVOID':
            pos += 1
            while pos < ntok and (data[pos][0].isdigit() or data[pos][0] == '-'):
                avoid.append(int(data[pos]))
                pos += 1
        queries.append((s, d, st, bud, mr, avoid))

    def fast_search(s, start, avoid_nodes, targets):
        """Earliest arrival only (no budget, no road limit). Returns {town: arrival}."""
        INF = NO_LIMIT
        dist = [INF] * (N + 1)
        for x in avoid_nodes:
            dist[x] = -1          # blocked: never improves, so always skipped
        dist[s] = start
        heap = [(start << 16) | s]
        found = {}
        remaining = len(targets)
        while heap:
            key = heappop(heap)
            T = key >> 16
            v = key & 0xFFFF
            if T > dist[v]:
                continue
            if v in targets and v not in found:
                found[v] = T
                remaining -= 1
                if remaining == 0:
                    break
            x = T % 1440
            for w, tl, lb, m, bps, tab in adj[v]:
                if dist[w] <= T + lb:
                    continue          # cannot improve (settled, blocked, or already good)
                if bps is None:
                    T2 = T + m
                else:
                    a, c = tab[bisect_right(bps, x) - 1]
                    c -= x
                    T2 = T + (a if a < c else c)
                dist[w] = T2
                heappush(heap, (T2 << 16) | w)
        return found

    def label_search(s, d, start, budget, K, blocked):
        """Lexicographic (arrival, toll, roads) search with Pareto-pruned labels.

        Labels are (arrival, toll, roads) per town; a label dominates another if it is
        no later, no more expensive, and uses no more roads. Returns the first label
        popped at d, which is the lexicographic minimum, or None.
        """
        if s == d:
            return (start, 0, 0)
        accepted = {s: [(start, 0, 0)]}
        dead = set()
        heap = [(start, 0, 0, s)]
        while heap:
            lab = heappop(heap)
            if lab in dead:
                continue
            T, c, k, v = lab
            if v == d:
                return (T, c, k)
            if k >= K:
                continue
            k2 = k + 1
            x = T % 1440
            for w, tl, lb, m, bps, tab in adj[v]:
                if blocked[w]:
                    continue
                c2 = c + tl
                if c2 > budget:
                    continue
                if bps is None:
                    T2 = T + m
                else:
                    a, cc = tab[bisect_right(bps, x) - 1]
                    cc -= x
                    T2 = T + (a if a < cc else cc)
                lst = accepted.get(w)
                if lst is None:
                    accepted[w] = [(T2, c2, k2)]
                    heappush(heap, (T2, c2, k2, w))
                    continue
                dom = False
                for a, b, e in lst:
                    if a <= T2 and b <= c2 and e <= k2:
                        dom = True
                        break
                if dom:
                    continue
                newlst = []
                for lab2 in lst:
                    a, b, e = lab2
                    if T2 <= a and c2 <= b and k2 <= e:
                        dead.add((a, b, e, w))
                    else:
                        newlst.append(lab2)
                newlst.append((T2, c2, k2))
                accepted[w] = newlst
                heappush(heap, (T2, c2, k2, w))
        return None

    answers = ["NO"] * Q
    groups = {}
    for qi, (s, d, st, bud, mr, avoid) in enumerate(queries):
        blocked = [False] * (N + 1)
        for x in avoid:
            if 0 <= x <= N:
                blocked[x] = True
        if blocked[s] or blocked[d]:
            continue
        if bud == -1 and mr == -1:
            key = (s, st, tuple(sorted(set(avoid))))
            g = groups.get(key)
            if g is None:
                g = (s, st, avoid, set(), [])
                groups[key] = g
            g[3].add(d)
            g[4].append((qi, d))
        else:
            budget = bud if bud != -1 else NO_LIMIT
            K = mr if mr != -1 else K_LIMIT
            res = label_search(s, d, st, budget, K, blocked)
            if res is not None:
                answers[qi] = "%d %d %d" % res

    for s, st, avoid_nodes, targets, lst in groups.values():
        found = fast_search(s, st, avoid_nodes, targets)
        for qi, d in lst:
            if d in found:
                answers[qi] = str(found[d])

    sys.stdout.write("\n".join(answers) + "\n")


main()
