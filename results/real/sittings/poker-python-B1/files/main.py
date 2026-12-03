import sys
from itertools import combinations

RANKS = "23456789TJQKA"
SUITS = "cdhs"
RANK_IDX = {c: i for i, c in enumerate(RANKS)}
SUIT_IDX = {c: i for i, c in enumerate(SUITS)}

KIND_NAME = {
    10: "FIVE",
    9: "STRAIGHTFLUSH",
    8: "FOUR",
    7: "FULL",
    6: "FLUSH",
    5: "STRAIGHT",
    4: "THREE",
    3: "TWOPAIR",
    2: "PAIR",
    1: "HIGH",
}

# Straight windows, highest first. Each entry: (rank bitmask, tuple high->low).
WINDOWS = []
for _hi in range(12, 3, -1):
    _t = (_hi, _hi - 1, _hi - 2, _hi - 3, _hi - 4)
    _m = 0
    for _r in _t:
        _m |= 1 << _r
    WINDOWS.append((_m, _t))
_wt = (3, 2, 1, 0, 12)  # 5-4-3-2-A, the lowest straight
_wm = 0
for _r in _wt:
    _wm |= 1 << _r
WINDOWS.append((_wm, _wt))


def popcount(m):
    return bin(m).count("1")


def bits(m):
    return [r for r in range(13) if (m >> r) & 1]


def top_free(excl, n):
    """The n highest rank indices that are not in the bitmask excl."""
    res = []
    r = 12
    while r >= 0 and len(res) < n:
        if not (excl >> r) & 1:
            res.append(r)
        r -= 1
    return res


def eval_ranks(ranks, single):
    """Best hand value (strength, ranks tuple) when the fixed cards have the
    given rank multiset (ascending tuple) and `single` says whether they all
    share one suit. The 5 - len(ranks) remaining cards are jokers, free to be
    any card. Returns the maximum over all choices of those free cards."""
    f = len(ranks)
    k = 5 - f
    if f == 0:
        return (10, (12, 12, 12, 12, 12))
    cnt = [0] * 13
    smask = 0
    for r in ranks:
        cnt[r] += 1
        smask |= 1 << r
    nd = popcount(smask)

    # FIVE: all fixed cards share one rank
    if nd == 1:
        return (10, (ranks[0],) * 5)

    # STRAIGHTFLUSH: distinct ranks, one suit, inside a window
    if single and nd == f:
        for m, t in WINDOWS:
            if smask & ~m == 0:
                return (9, t)

    # FOUR / FULL: only two distinct fixed ranks a < b
    if nd == 2:
        a, b = bits(smask)
        if cnt[a] == 1:
            return (8, (b, b, b, b, a))
        if cnt[b] == 1:
            return (8, (a, a, a, a, b))
        if cnt[b] <= 3 and cnt[a] <= 2:
            return (7, (b, b, b, a, a))
        if cnt[a] <= 3 and cnt[b] <= 2:
            return (7, (a, a, a, b, b))

    # FLUSH: all fixed cards one suit; free cards are the suit and Aces
    if single:
        return (6, tuple(sorted(list(ranks) + [12] * k, reverse=True)))

    # STRAIGHT: distinct ranks inside a window (suits are not all equal here)
    if nd == f:
        for m, t in WINDOWS:
            if smask & ~m == 0:
                return (5, t)

    # THREE: group of 3 plus two single kickers
    if nd <= 3:
        for t in range(12, -1, -1):
            if cnt[t] > 3:
                continue
            D = smask & ~(1 << t)
            pc = popcount(D)
            if pc > 2:
                continue
            dl = bits(D)
            if any(cnt[r] != 1 for r in dl):
                continue
            kick = dl + top_free(D | (1 << t), 2 - pc)
            kick.sort(reverse=True)
            return (4, (t, t, t, kick[0], kick[1]))

        # TWOPAIR: two pairs plus one kicker
        for a in range(12, -1, -1):
            if cnt[a] > 2:
                continue
            for b in range(12, -1, -1):
                if b == a or cnt[b] > 2:
                    continue
                D = smask & ~((1 << a) | (1 << b))
                if D & (D - 1):
                    continue
                if D:
                    x = D.bit_length() - 1
                    if cnt[x] != 1:
                        continue
                else:
                    x = top_free((1 << a) | (1 << b), 1)[0]
                return (3, (a, a, b, b, x))

    # PAIR: one pair plus three kickers
    if nd <= 4:
        for p in range(12, -1, -1):
            if cnt[p] > 2:
                continue
            D = smask & ~(1 << p)
            pc = popcount(D)
            if pc > 3:
                continue
            dl = bits(D)
            if any(cnt[r] != 1 for r in dl):
                continue
            kick = dl + top_free(D | (1 << p), 3 - pc)
            kick.sort(reverse=True)
            return (2, (p, p, kick[0], kick[1], kick[2]))

    # HIGH (only reachable with five distinct fixed cards and no joker)
    return (1, tuple(sorted(list(ranks) + top_free(smask, k), reverse=True)))


EVAL_MEMO = {}


def eval_cached(ranks, single):
    key = (ranks, single)
    v = EVAL_MEMO.get(key)
    if v is None:
        v = eval_ranks(ranks, single)
        EVAL_MEMO[key] = v
    return v


def best_of_seven(cards):
    """cards: list of 7 card strings (jokers are '*')."""
    fixed = sorted((RANK_IDX[c[0]], SUIT_IDX[c[1]]) for c in cards if c != "*")
    n_fixed = len(fixed)
    jokers = len(cards) - n_fixed
    best = None
    # Choose which fixed cards are in the hand; the other cards of the hand
    # are jokers. Each subset is evaluated with its free cards maximised.
    for f in range(max(0, 5 - jokers), min(5, n_fixed) + 1):
        for combo in combinations(fixed, f):
            ranks = tuple(r for r, _ in combo)
            single = len({s for _, s in combo}) <= 1
            v = eval_cached(ranks, single)
            if best is None or v > best:
                best = v
    return best


PLAYER_MEMO = {}


def solve(board, players):
    """players: list of (name, chips, status, cards) in seat order."""
    n = len(players)
    ins = [i for i in range(n) if players[i][2] == "IN"]
    val = {}
    if len(ins) >= 2:
        for i in ins:
            cards = players[i][3] + board
            key = tuple(sorted(cards))
            v = PLAYER_MEMO.get(key)
            if v is None:
                v = best_of_seven(cards)
                PLAYER_MEMO[key] = v
            val[i] = v

    won = [0] * n
    pots = []
    levels = sorted(set(players[i][1] for i in ins))
    prev = 0
    for j, a in enumerate(levels):
        last = j == len(levels) - 1
        amount = 0
        for p in players:
            c = p[1]
            top = c if last else min(c, a)
            if top > prev:
                amount += top - prev
        elig = [i for i in ins if players[i][1] >= a]
        if len(elig) == 1:
            winners = elig
        else:
            best = max(val[i] for i in elig)
            winners = [i for i in elig if val[i] == best]
        q, rem = divmod(amount, len(winners))
        for idx, w in enumerate(winners):
            won[w] += q + (1 if idx < rem else 0)
        if amount > 0:
            pots.append("%d:%s" % (amount, "+".join(players[w][0] for w in winners)))
        prev = a

    lines = []
    for i in ins:
        name = players[i][0]
        if len(ins) == 1:
            lines.append("%s - - %d" % (name, won[i]))
        else:
            strength, tup = val[i]
            ranks_str = "".join(RANKS[r] for r in tup)
            lines.append("%s %s %s %d" % (name, KIND_NAME[strength], ranks_str, won[i]))
    lines.append(" ".join(["POTS"] + pots))
    return lines


def main():
    text = sys.stdin.read()
    hands = []
    board = None
    players = None
    for raw in text.splitlines():
        parts = raw.split()
        if not parts:
            continue
        if parts[0] == "BOARD" and len(parts) >= 2 and not parts[1].isdigit():
            board = parts[1:6]
            players = []
            hands.append((board, players))
        elif players is not None:
            name = parts[0]
            chips = int(parts[1])
            status = parts[2]
            cards = parts[3:]
            players.append((name, chips, status, cards))

    out = []
    for idx, (brd, plist) in enumerate(hands):
        if idx:
            out.append("")
        out.extend(solve(brd, plist))
    sys.stdout.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
