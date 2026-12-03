#!/usr/bin/env python3
"""Shift pay calculator. Reads the whole input from stdin, writes the report to stdout.

Work is handled in runs of minutes instead of single minutes: a run is a stretch
inside one calendar day and one time-of-day band (00-04, 04-06, 06-23, 23-24),
so every run has one constant supplement, rate and weekday.
"""
import sys
from bisect import bisect_right
from datetime import date, timedelta
from decimal import Decimal

BASE = date(1990, 1, 1)
NEG_INF = -10 ** 9
MIN_DAY = 1440

# Time-of-day bands: (from minute, to minute, kind)
# kind 0: 00:00-04:00 (night, gets 40 instead of 25 if the joined shift began before this midnight)
# kind 1: 04:00-06:00 (night, 25)
# kind 2: 06:00-23:00 (no night)
# kind 3: 23:00-24:00 (night, 25)
SEGS = ((0, 240, 0), (240, 360, 1), (360, 1380, 2), (1380, 1440, 3))


def day_index(s):
    y, m, d = s.split('-')
    return (date(int(y), int(m), int(d)) - BASE).days


def hm(s):
    h, m = s.split(':')
    return int(h) * 60 + int(m)


def to_cents(s):
    return int((Decimal(s) * 100).to_integral_value())


def fmt_money(c):
    return "%d.%02d" % (c // 100, c % 100)


def solve(shifts, ents, holidays, n):
    """shifts: list of (day, start_min, end_min, break_minutes, ranges).
    ents: sorted list of (effective_day, index, cents).
    Returns (minutes, regular, night, sunday, holiday, overtime, pay_cents)."""
    effs = [e[0] for e in ents]
    rate_cache = {}
    info_cache = {}

    def rate_of(d):
        r = rate_cache.get(d)
        if r is None:
            i = bisect_right(effs, d) - 1
            r = ents[i][2] if i >= 0 else 0
            rate_cache[d] = r
        return r

    def info_of(d):
        v = info_cache.get(d)
        if v is None:
            wd = (BASE + timedelta(days=d)).weekday()
            v = (wd, d in holidays)
            info_cache[d] = v
        return v

    # Absolute start/end, then ROUND (start up, end down). Shifts without time are dropped.
    sh = []
    for (D, st, et, bm, ranges) in shifts:
        S = D * MIN_DAY + st
        E = D * MIN_DAY + et
        if et <= st:
            E += MIN_DAY
        if n > 1:
            S = -(-S // n) * n
            E = (E // n) * n
        if E <= S:
            continue
        sh.append((S, E, bm, ranges))
    sh.sort(key=lambda x: (x[0], x[1]))

    # Join shifts that overlap or touch.
    groups = []
    for s in sh:
        if groups and s[0] <= groups[-1][1]:
            g = groups[-1]
            if s[1] > g[1]:
                g[1] = s[1]
            g[2].append(s)
        else:
            groups.append([s[0], s[1], [s]])

    # parts: (minutes, week_key, supplement, rate, night, sunday, holiday, daily_overtime)
    parts = []
    for GS, GE, mem in groups:
        # Minutes taken by BREAKS ranges (each range belongs to its own shift).
        ivs = []
        K = 0
        for (S, E, bm, ranges) in mem:
            K += bm
            dr = S // MIN_DAY
            for (s, e) in ranges:
                ln = (e - s) % MIN_DAY
                if ln == 0:
                    ln = MIN_DAY
                for k in (0, 1):
                    a = (dr + k) * MIN_DAY + s
                    b = a + ln
                    if a < S:
                        a = S
                    if b > E:
                        b = E
                    if a < b:
                        ivs.append((a, b))
        ivs.sort()
        merged = []
        for a, b in ivs:
            if merged and a <= merged[-1][1]:
                if b > merged[-1][1]:
                    merged[-1][1] = b
            else:
                merged.append([a, b])
        R = 0
        base = []
        cur = GS
        for a, b in merged:
            R += b - a
            if a > cur:
                base.append((cur, a))
            if b > cur:
                cur = b
        if cur < GE:
            base.append((cur, GE))

        # BREAK minutes, then the extra minutes of rule 4.
        avail = (GE - GS) - R
        k1 = min(K, avail)
        w1 = avail - k1
        b1 = R + k1
        x = 0
        if w1 > 540 and b1 < 45:
            x = min(45 - b1, w1 - 540)
            if x < 30 - b1:
                x = 30 - b1
        elif 360 < w1 <= 540 and b1 < 30:
            x = min(30 - b1, w1 - 360)
        if x < 0:
            x = 0
        T = min(k1 + x, avail)

        # Runs of the joined shift's time, with their supplement.
        GSd = GS // MIN_DAY
        pieces = []  # [start, end, supplement, rate, night, sunday, holiday, weekday, day]
        for a, b in base:
            for d in range(a // MIN_DAY, (b - 1) // MIN_DAY + 1):
                ds = d * MIN_DAY
                wd, hol = info_of(d)
                rate = rate_of(d)
                dc = 125 if hol else (50 if wd == 6 else 0)
                sun = (wd == 6 and not hol)
                for t0, t1, kind in SEGS:
                    pa = a if a > ds + t0 else ds + t0
                    pb = b if b < ds + t1 else ds + t1
                    if pa < pb:
                        if kind == 0:
                            nc = 40 if d > GSd else 25
                        elif kind == 2:
                            nc = 0
                        else:
                            nc = 25
                        pieces.append([pa, pb, nc + dc, rate, kind != 2, sun, hol, wd, d])

        # Take T minutes from the lowest supplement, latest first among equals.
        rem = T
        if rem > 0:
            for pc in sorted(pieces, key=lambda q: (q[2], -q[0])):
                if rem <= 0:
                    break
                L = pc[1] - pc[0]
                take = L if L < rem else rem
                pc[1] -= take
                rem -= take
        kept = [pc for pc in pieces if pc[1] > pc[0]]

        # Daily overtime by position in the joined shift's worked minutes.
        idx = 0
        for pa, pb, sup, rate, night, sun, hol, wd, d in kept:
            L = pb - pa
            o0 = min(idx + L, 480) - idx
            if o0 < 0:
                o0 = 0
            o25 = min(idx + L, 600) - max(idx, 480)
            if o25 < 0:
                o25 = 0
            o50 = L - o0 - o25
            idx += L
            wk = d - wd
            if o0:
                parts.append((o0, wk, sup, rate, night, sun, hol, 0))
            if o25:
                parts.append((o25, wk, sup, rate, night, sun, hol, 25))
            if o50:
                parts.append((o50, wk, sup, rate, night, sun, hol, 50))

    # Weekly overtime (minutes beyond 40 hours in a Monday-Sunday week) and totals.
    minutes = regular = night_c = sunday = holiday = overtime = 0
    payu = 0  # pay in units of 1/6000 cent
    cur_wk = None
    wc = 0
    for cnt, wk, sup, rate, night, sun, hol, otd in parts:
        if wk != cur_wk:
            cur_wk = wk
            wc = 0
        if otd == 0:
            nw = wc + cnt - max(wc, 2400)
            if nw < 0:
                nw = 0
            seg = ((cnt - nw, 0), (nw, 25))
        else:
            seg = ((cnt, otd),)
        wc += cnt
        for L, ot in seg:
            if L <= 0:
                continue
            minutes += L
            if sup == 0 and ot == 0:
                regular += L
            if night:
                night_c += L
            if sun:
                sunday += L
            if hol:
                holiday += L
            if ot:
                overtime += L
            payu += L * rate * (100 + sup + ot)

    cents = (2 * payu + 6000) // 12000  # half up
    return minutes, regular, night_c, sunday, holiday, overtime, cents


def main():
    text = sys.stdin.read()
    order = []
    shifts_of = {}
    rates_of = {}
    holidays = set()
    n = 1
    for line in text.splitlines():
        t = line.split()
        if not t:
            continue
        kw = t[0]
        if kw == 'RATE':
            name = t[1]
            cents = to_cents(t[2])
            eff = NEG_INF
            if len(t) >= 5 and t[3] == 'FROM':
                eff = day_index(t[4])
            lst = rates_of.setdefault(name, [])
            lst.append((eff, len(lst), cents))
        elif kw == 'HOLIDAY':
            holidays.add(day_index(t[1]))
        elif kw == 'ROUND':
            n = int(t[1])
        elif kw == 'SHIFT':
            name = t[1]
            if name not in shifts_of:
                shifts_of[name] = []
                order.append(name)
            D = day_index(t[2])
            st = hm(t[3])
            et = hm(t[4])
            bm = 0
            ranges = []
            i = 5
            while i + 1 < len(t):
                if t[i] == 'BREAK':
                    bm += int(t[i + 1])
                    i += 2
                elif t[i] == 'BREAKS':
                    a, b = t[i + 1].split('-')
                    ranges.append((hm(a), hm(b)))
                    i += 2
                else:
                    i += 1
            shifts_of[name].append((D, st, et, bm, ranges))

    out = []
    TM = 0
    TC = 0
    for name in order:
        ents = sorted(rates_of.get(name, []))
        mins, reg, ni, su, ho, ov, cents = solve(shifts_of[name], ents, holidays, n)
        out.append("%s %d %d %d %d %d %d %s" % (name, mins, reg, ni, su, ho, ov, fmt_money(cents)))
        TM += mins
        TC += cents
    out.append("TOTAL %d %s" % (TM, fmt_money(TC)))
    sys.stdout.write("\n".join(out) + "\n")


if __name__ == '__main__':
    main()
