import sys
from fractions import Fraction


def rhu(q):
    """Round to an integer, halves away from zero."""
    q = Fraction(q)
    neg = q < 0
    a = -q if neg else q
    n = (2 * a.numerator + a.denominator) // (2 * a.denominator)
    return -n if neg else n


def to_cents(s):
    return rhu(Fraction(s) * 100)


def fmt(c):
    sign = "-" if c < 0 else ""
    a = abs(c)
    return "%s%d.%02d" % (sign, a // 100, a % 100)


def fmt_date(d):
    return "%04d-%02d-%02d" % d


def parse_date(s):
    y, m, d = s.split("-")
    return (int(y), int(m), int(d))


def is_leap(y):
    return y % 4 == 0 and (y % 100 != 0 or y % 400 == 0)


def mdays(y, m):
    if m == 2:
        return 29 if is_leap(y) else 28
    return 30 if m in (4, 6, 9, 11) else 31


def to_ord(d):
    """Day number (proleptic Gregorian); only differences are used."""
    y, m, dd = d
    y2 = y - 1 if m <= 2 else y
    era = y2 // 400
    yoe = y2 - era * 400
    mp = (m + 9) % 12
    doy = (153 * mp + 2) // 5 + dd - 1
    doe = yoe * 365 + yoe // 4 - yoe // 100 + doy
    return era * 146097 + doe


def add_months(s, n, eom):
    y0, m0, d0 = s
    ym = y0 * 12 + (m0 - 1) + n
    y = ym // 12
    m = ym % 12 + 1
    last = mdays(y, m)
    if eom and d0 == mdays(y0, m0):
        d = last
    else:
        d = min(d0, last)
    return (y, m, d)


def d360(a, b):
    y1, m1, d1 = a
    y2, m2, d2 = b
    D1 = 30 if d1 == 31 else d1
    D2 = d2
    if d2 == 31 and D1 == 30:
        D2 = 30
    return 360 * (y2 - y1) + 30 * (m2 - m1) + (D2 - D1)


def actact(a, b):
    oa = to_ord(a)
    ob = to_ord(b)
    total = Fraction(0)
    if ob <= oa:
        return total
    for y in range(a[0], b[0] + 1):
        ys = to_ord((y, 1, 1))
        ye = to_ord((y + 1, 1, 1))
        lo = max(oa, ys)
        hi = min(ob, ye)
        if hi > lo:
            total += Fraction(hi - lo, 366 if is_leap(y) else 365)
    return total


def yearfrac(a, b, basis):
    if basis == "30/360":
        return Fraction(d360(a, b), 360)
    if basis == "ACT/360":
        return Fraction(to_ord(b) - to_ord(a), 360)
    if basis == "ACT/365":
        return Fraction(to_ord(b) - to_ord(a), 365)
    return actact(a, b)


def simulate(loan):
    out = [loan["name"]]
    S = loan["start"]
    basis = loan["basis"]
    n = loan["term"]
    k = loan["every"]
    eom = loan["eom"]
    method = loan["method"]
    p = loan["p"]
    amount = loan["amount"]
    skips = loan["skips"]
    fee = loan["fee"]
    rnd = loan["roundup"]
    stop = loan["stop"]
    rates = [(d, r) for d, _, r in sorted(loan["rates"], key=lambda e: (e[0], e[1]))]
    extras = [(d, a) for d, _, a in sorted(loan["extras"], key=lambda e: (e[0], e[1]))]
    nr = len(rates)
    ne = len(extras)
    eq_base = rhu(Fraction(amount, n)) if n > 0 else 0

    bal = amount
    rate = loan["rate"]
    rp = 0
    ex = 0
    taken = 0
    total_int = 0
    total_pay = 0
    rows = []
    last = None
    L = S

    def upd_rate(c):
        nonlocal rate, rp
        while rp < nr and rates[rp][0] <= c:
            rate = rates[rp][1]
            rp += 1

    def apply_extras(upto):
        nonlocal bal, ex, taken
        while ex < ne and extras[ex][0] <= upto:
            take = min(extras[ex][1], bal)
            bal -= take
            taken += take
            ex += 1

    for i in range(1, n + 1):
        D = add_months(S, i * k, eom)

        # Extras dated on the start of this period (already handled after the
        # previous payment, except for the very first period) take effect first.
        apply_extras(L)
        upd_rate(L)

        # Interest of the period [L, D), split at rate changes and extras.
        acc = Fraction(0)
        cur = L
        while cur < D:
            x = D
            if rp < nr and rates[rp][0] < x:
                x = rates[rp][0]
            if ex < ne and extras[ex][0] < x:
                x = extras[ex][0]
            acc += Fraction(bal) * rate / 100 * yearfrac(cur, x, basis)
            cur = x
            if cur < D:
                apply_extras(cur)
                upd_rate(cur)
        I = rhu(acc)

        # Plan ends: zero balance right before a due date and no interest due.
        if bal == 0 and I == 0:
            break

        # Skipped payment (the last payment is never skipped).
        if i in skips and i != n:
            bal += I
            total_int += I
            rows.append("%d %s %s SKIPPED %s" % (i, fmt_date(D), fmt(I), fmt(bal)))
            last = D
            apply_extras(D)
            L = D
            continue

        is_last = (i == n) or (stop is not None and i == stop)
        if is_last:
            P = bal
        elif method == "level":
            P = min(p - I, bal)
        elif method == "equal":
            P = min(eq_base, bal)
        else:
            P = 0

        ru = 0
        if rnd and not is_last:
            T = I + P + fee
            Tp = -((-T) // rnd) * rnd
            ru = min(Tp - T, bal - P)

        Pt = P + ru
        Tt = I + Pt + fee
        bal -= Pt
        total_int += I
        total_pay += Tt
        rows.append("%d %s %s %s %s %s %s" % (
            i, fmt_date(D), fmt(I), fmt(Pt), fmt(fee), fmt(Tt), fmt(bal)))
        last = D
        apply_extras(D)
        L = D
        if is_last:
            break

    days = (to_ord(last) - to_ord(S)) if last is not None else 0
    out.extend(rows)
    out.append("TOTAL %s %s %d" % (fmt(total_int), fmt(total_pay + taken), days))
    return out


def new_loan(t):
    return {
        "name": " ".join(t[1:-4]),
        "amount": to_cents(t[-4]),
        "start": parse_date(t[-3]),
        "rate": Fraction(t[-2]),
        "basis": t[-1].upper(),
        "term": 0,
        "every": 1,
        "eom": False,
        "method": "bullet",
        "p": 0,
        "skips": set(),
        "rates": [],
        "extras": [],
        "fee": 0,
        "roundup": 0,
        "stop": None,
    }


def parse(text):
    loans = []
    cur = None
    for raw in text.splitlines():
        t = raw.split()
        if not t:
            continue
        kw = t[0].upper()
        if kw == "LOAN" and len(t) >= 6:
            if cur is not None:
                loans.append(cur)
            cur = new_loan(t)
            continue
        if cur is None:
            continue
        if kw == "END":
            loans.append(cur)
            cur = None
        elif kw == "TERM":
            cur["term"] = int(t[1])
        elif kw == "EVERY":
            cur["every"] = int(t[1])
        elif kw == "EOM":
            cur["eom"] = True
        elif kw == "METHOD":
            mt = t[1].lower()
            cur["method"] = mt
            if mt == "level":
                cur["p"] = to_cents(t[2])
        elif kw == "SKIP":
            cur["skips"].update(int(x) for x in t[1:])
        elif kw == "RATE":
            cur["rates"].append((parse_date(t[1]), len(cur["rates"]), Fraction(t[2])))
        elif kw == "EXTRA":
            cur["extras"].append((parse_date(t[1]), len(cur["extras"]), to_cents(t[2])))
        elif kw == "FEE":
            cur["fee"] = to_cents(t[1])
        elif kw == "ROUNDUP":
            cur["roundup"] = to_cents(t[1])
        elif kw == "STOP":
            cur["stop"] = int(t[1])
    if cur is not None:
        loans.append(cur)
    return loans


def main():
    text = sys.stdin.read()
    out = []
    for loan in parse(text):
        out.extend(simulate(loan))
    if out:
        sys.stdout.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
