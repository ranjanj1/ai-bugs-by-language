import sys

RANK_CHARS = "23456789TJQKA"
RANK_OF = {c: i + 2 for i, c in enumerate(RANK_CHARS)}
CHAR_OF = {v: c for c, v in RANK_OF.items()}
SUIT_OF = {"c": 0, "d": 1, "h": 2, "s": 3}

HIGH, PAIR, TWOPAIR, THREE, STRAIGHT, FLUSH, FULL, FOUR, STRAIGHTFLUSH, FIVE = range(1, 11)

KIND_NAME = {
    HIGH: "HIGH",
    PAIR: "PAIR",
    TWOPAIR: "TWOPAIR",
    THREE: "THREE",
    STRAIGHT: "STRAIGHT",
    FLUSH: "FLUSH",
    FULL: "FULL",
    FOUR: "FOUR",
    STRAIGHTFLUSH: "STRAIGHTFLUSH",
    FIVE: "FIVE",
}

# Straight windows from best to worst: (high card, ranks in the window).
WINDOWS = [(h, tuple(range(h - 4, h + 1))) for h in range(14, 5, -1)]
WINDOWS.append((5, (14, 2, 3, 4, 5)))


def best_groups(sizes, n, j):
    """Best hand made of rank groups with the given sizes (non-increasing).

    Groups get distinct ranks; groups of equal size get strictly decreasing
    ranks. n[r] = number of non-joker cards of rank r, j = number of jokers.
    A group of size s on rank x costs max(0, s - n[x]) jokers; the hand is
    possible when the total cost is at most j. Returns the 5 ranks in
    printing order (groups expanded, larger group first), or None.
    """
    G = len(sizes)
    chosen = [0] * G

    def dfs(g, used, cost):
        if g == G:
            return True
        sz = sizes[g]
        if g > 0 and sizes[g - 1] == sz:
            top = chosen[g - 1] - 1
        else:
            top = 14
        for x in range(top, 1, -1):
            if (used >> x) & 1:
                continue
            d = sz - n[x]
            c = cost + d if d > 0 else cost
            if c > j:
                continue
            chosen[g] = x
            if dfs(g + 1, used | (1 << x), c):
                return True
        return False

    if not dfs(0, 0, 0):
        return None
    out = []
    for g in range(G):
        out.extend([chosen[g]] * sizes[g])
    return tuple(out)


def evaluate(nonj, j):
    """Best hand (category, key) for the 7 cards: nonj = list of (rank, suit)
    for the non-joker cards, j = number of jokers among them.

    A hand H (5 cards) is possible iff the jokers cover the cards of H that
    the non-joker cards do not provide. Categories are tried from best to
    worst; the first category with a possible hand gives the answer, and
    inside it the largest key. Key is a 5-tuple of ranks in printing order,
    except straights (1-tuple: high card).
    """
    n = [0] * 15
    ns = [[0] * 15 for _ in range(4)]
    suit_ranks = [[], [], [], []]
    for r, s in nonj:
        n[r] += 1
        ns[s][r] += 1
        suit_ranks[s].append(r)
    need = 5 - j

    # FIVE: five cards of one rank.
    for r in range(14, 1, -1):
        if 5 - n[r] <= j:
            return (FIVE, (r, r, r, r, r))

    # STRAIGHTFLUSH: a window of 5 ranks all in one suit.
    best_h = 0
    for s in range(4):
        if len(suit_ranks[s]) < need:
            continue
        row = ns[s]
        for h, W in WINDOWS:
            if h <= best_h:
                break
            cost = 0
            for x in W:
                if row[x] == 0:
                    cost += 1
            if cost <= j:
                best_h = h
                break
    if best_h:
        return (STRAIGHTFLUSH, (best_h,))

    # FOUR: four of one rank plus one other card.
    res = best_groups((4, 1), n, j)
    if res is not None:
        return (FOUR, res)

    # FULL: three of one rank and two of another.
    res = best_groups((3, 2), n, j)
    if res is not None:
        return (FULL, res)

    # FLUSH: five cards of one suit (ranks may repeat).
    # Optimal form: the t best matched suit cards plus (5 - t) jokers as aces.
    lo = need if need > 0 else 0
    best = None
    for s in range(4):
        rs = suit_ranks[s]
        rs.sort(reverse=True)
        hi = min(5, len(rs))
        for t in range(lo, hi + 1):
            key = tuple(sorted(rs[:t] + [14] * (5 - t), reverse=True))
            if best is None or key > best:
                best = key
    if best is not None:
        return (FLUSH, best)

    # STRAIGHT: five consecutive ranks, any suits.
    for h, W in WINDOWS:
        cost = 0
        for x in W:
            if n[x] == 0:
                cost += 1
        if cost <= j:
            return (STRAIGHT, (h,))

    # THREE, TWOPAIR, PAIR, HIGH.
    for sizes, cat in (
        ((3, 1, 1), THREE),
        ((2, 2, 1), TWOPAIR),
        ((2, 1, 1, 1), PAIR),
        ((1, 1, 1, 1, 1), HIGH),
    ):
        res = best_groups(sizes, n, j)
        if res is not None:
            return (cat, res)

    # Not reached: some 5-card hand always exists among the 7 cards.
    return (HIGH, (14, 13, 12, 11, 10))


def ranks_text(cat, key):
    if cat == STRAIGHT or cat == STRAIGHTFLUSH:
        h = key[0]
        if h == 5:
            seq = (5, 4, 3, 2, 14)
        else:
            seq = (h, h - 1, h - 2, h - 3, h - 4)
        return "".join(CHAR_OF[x] for x in seq)
    return "".join(CHAR_OF[x] for x in key)


def process_hand(lines, cache):
    board = lines[0].split()[1:6]
    players = []  # (name, chips, is_in, cards)
    for line in lines[1:]:
        tok = line.split()
        is_in = tok[2] == "IN"
        players.append((tok[0], int(tok[1]), is_in, tok[3:] if is_in else []))
    P = len(players)
    chips = [p[1] for p in players]
    in_idx = [i for i in range(P) if players[i][2]]
    won = [0] * P
    pots = []  # (amount, [winner names])
    vals = {}

    def value(i):
        j = 0
        nonj = []
        for tok in players[i][3] + board:
            if tok == "*":
                j += 1
            else:
                nonj.append((RANK_OF[tok[0].upper()], SUIT_OF[tok[1].lower()]))
        nonj.sort()
        key = (tuple(nonj), j)
        r = cache.get(key)
        if r is None:
            r = evaluate(nonj, j)
            cache[key] = r
        return r

    if len(in_idx) >= 2:
        for i in in_idx:
            vals[i] = value(i)

    if in_idx:
        levels = sorted(set(chips[i] for i in in_idx))
        last = len(levels) - 1
        prev = 0
        for li, L in enumerate(levels):
            amount = 0
            for i in range(P):
                c = chips[i]
                amount += min(c, L) - min(c, prev)
            if li == last:
                for i in range(P):
                    if not players[i][2] and chips[i] > L:
                        amount += chips[i] - L
            eligible = [i for i in in_idx if chips[i] >= L]
            if len(eligible) == 1:
                winners = eligible
            else:
                best = max(vals[i] for i in eligible)
                winners = [i for i in eligible if vals[i] == best]
            share, rem = divmod(amount, len(winners))
            for pos, i in enumerate(winners):
                won[i] += share + (1 if pos < rem else 0)
            pots.append((amount, [players[i][0] for i in winners]))
            prev = L

    out = []
    if len(in_idx) == 1:
        i = in_idx[0]
        out.append(f"{players[i][0]} - - {won[i]}")
    else:
        for i in in_idx:
            cat, key = vals[i]
            out.append(f"{players[i][0]} {KIND_NAME[cat]} {ranks_text(cat, key)} {won[i]}")
    parts = ["POTS"]
    for amount, names in pots:
        if amount > 0:
            parts.append(str(amount) + ":" + "+".join(names))
    out.append(" ".join(parts))
    return out


def main():
    text = sys.stdin.read()
    blocks = []
    cur = []
    for raw in text.split("\n"):
        line = raw.strip()
        if line:
            cur.append(line)
        elif cur:
            blocks.append(cur)
            cur = []
    if cur:
        blocks.append(cur)

    cache = {}
    out = []
    for bi, block in enumerate(blocks):
        if bi > 0:
            out.append("")
        out.extend(process_hand(block, cache))
    if out:
        sys.stdout.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
