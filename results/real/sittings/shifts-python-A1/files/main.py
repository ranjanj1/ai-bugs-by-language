import bisect
import sys
from datetime import date
from decimal import Decimal, ROUND_HALF_UP

DAY = 1440


def parse_date(text):
    year, month, day = text.split("-")
    return date(int(year), int(month), int(day)).toordinal()


def parse_hm(text):
    hours, minutes = text.split(":")
    return int(hours) * 60 + int(minutes)


def weekday_of(day):
    # day is a date.toordinal() value; result is 0 for Monday .. 6 for Sunday
    return (day + 6) % 7


def cents_text(cents):
    return "%d.%02d" % (cents // 100, cents % 100)


def build_groups(entries, round_n):
    """Turn raw SHIFT entries of one person into joined shifts.

    Returns a list of [start, end, break_total, ranges] in time order, where
    start/end are absolute minutes (day ordinal * 1440 + minute of day) and
    ranges is a list of (a, b) absolute intervals removed by BREAKS ranges.
    """
    comps = []
    for day, st, et, brk, ranges in entries:
        s = day * DAY + st
        dur = (et - st) % DAY
        if dur == 0:
            dur = DAY
        e = s + dur
        if round_n > 1:
            s = -((-s) // round_n) * round_n  # start rounded up
            e = (e // round_n) * round_n      # end rounded down
        if e <= s:
            continue  # no time at all
        sday = s // DAY
        rint = []
        for rs, re_ in ranges:
            rlen = (re_ - rs) % DAY
            if rlen == 0:
                rlen = DAY
            for k in (sday, sday + 1):
                a = k * DAY + rs
                b = a + rlen
                if a < s:
                    a = s
                if b > e:
                    b = e
                if a < b:
                    rint.append((a, b))
        comps.append((s, e, brk, rint))

    comps.sort(key=lambda c: c[0])
    groups = []
    for s, e, brk, rint in comps:
        if groups and s <= groups[-1][1]:
            g = groups[-1]
            if e > g[1]:
                g[1] = e
            g[2] += brk
            g[3].extend(rint)
        else:
            groups.append([s, e, brk, list(rint)])
    return groups


def split_base(a, b, joined_start, holidays, out):
    """Split the worked interval [a, b) into pieces that lie in one calendar
    day and have one time-of-day class. Each piece is
    [start, end, rule2_supplement, is_night]."""
    d = a // DAY
    while d * DAY < b:
        ds = d * DAY
        lo = max(a, ds)
        hi = min(b, ds + DAY)
        if d in holidays:
            base = 125
        elif weekday_of(d) == 6:
            base = 50
        else:
            base = 0
        night_0_4 = 40 if joined_start < ds else 25
        for rel_a, rel_b, is_night, night_sup in (
            (0, 240, True, night_0_4),
            (240, 360, True, 25),
            (360, 1380, False, 0),
            (1380, 1440, True, 25),
        ):
            x = max(lo, ds + rel_a)
            y = min(hi, ds + rel_b)
            if x < y:
                out.append([x, y, base + night_sup, is_night])
        d += 1


def take_low(pieces, amount):
    """Remove `amount` minutes from the lowest supplement first; among equal
    supplements the latest minutes go first."""
    if amount <= 0:
        return pieces
    order = sorted(range(len(pieces)), key=lambda i: (pieces[i][2], -pieces[i][0]))
    left = amount
    for i in order:
        if left <= 0:
            break
        p = pieces[i]
        cut = min(p[1] - p[0], left)
        p[1] -= cut
        left -= cut
    return [p for p in pieces if p[1] > p[0]]


def worked_pieces(start, end, brk_total, rint, holidays):
    """Worked pieces of one joined shift after all breaks (rules 1 and 4)."""
    rint.sort()
    merged = []
    for a, b in rint:
        if merged and a <= merged[-1][1]:
            if b > merged[-1][1]:
                merged[-1][1] = b
        else:
            merged.append([a, b])

    spans = []
    cur = start
    for a, b in merged:
        if a > cur:
            spans.append((cur, a))
        if b > cur:
            cur = b
    if cur < end:
        spans.append((cur, end))

    pieces = []
    for a, b in spans:
        split_base(a, b, start, holidays, pieces)

    w0 = sum(p[1] - p[0] for p in pieces)
    range_removed = (end - start) - w0
    brk_removed = min(brk_total, w0)
    w1 = w0 - brk_removed
    taken = range_removed + brk_removed

    extra = 0
    if w1 > 540 and taken < 45:
        extra = min(45 - taken, w1 - 540)
        if extra < 30 - taken:
            extra = 30 - taken
    elif 360 < w1 <= 540 and taken < 30:
        extra = min(30 - taken, w1 - 360)
    extra = max(0, min(extra, w1 - 360))

    return take_low(pieces, brk_removed + extra)


def rate_at(rate_list, rate_effs, day):
    pos = bisect.bisect_right(rate_effs, day) - 1
    if pos < 0:
        return 0
    return rate_list[pos][2]


def add_minutes(acc, m, sup, is_night, day, ots, otw, rate, holidays):
    # acc: [minutes, regular, night, sunday, holiday, overtime, numer]
    # numer = sum of minutes * rate_cents * percent; cents = numer / 6000
    acc[0] += m
    if day in holidays:
        acc[4] += m
    elif weekday_of(day) == 6:
        acc[3] += m
    if is_night:
        acc[2] += m
    if sup == 0 and ots == 0 and otw == 0:
        acc[1] += m
    if ots or otw:
        acc[5] += m
    acc[6] += m * rate * (100 + sup + ots + otw)


def main():
    rates = {}
    holidays = set()
    round_n = 1
    persons = []
    entries = {}
    rate_seq = 0

    for raw in sys.stdin.read().splitlines():
        parts = raw.split()
        if not parts:
            continue
        cmd = parts[0]
        if cmd == "RATE" and len(parts) >= 3:
            name = parts[1]
            cents = int((Decimal(parts[2]) * 100).to_integral_value(rounding=ROUND_HALF_UP))
            eff = 0
            if len(parts) >= 5 and parts[3] == "FROM":
                eff = parse_date(parts[4])
            rates.setdefault(name, []).append((eff, rate_seq, cents))
            rate_seq += 1
        elif cmd == "HOLIDAY" and len(parts) >= 2:
            holidays.add(parse_date(parts[1]))
        elif cmd == "ROUND" and len(parts) >= 2:
            round_n = int(parts[1])
        elif cmd == "SHIFT" and len(parts) >= 5:
            name = parts[1]
            day = parse_date(parts[2])
            start_m = parse_hm(parts[3])
            end_m = parse_hm(parts[4])
            brk = 0
            ranges = []
            i = 5
            while i < len(parts):
                tok = parts[i]
                if tok == "BREAK" and i + 1 < len(parts):
                    brk += int(parts[i + 1])
                    i += 2
                elif tok == "BREAKS" and i + 1 < len(parts):
                    rs, re_ = parts[i + 1].split("-")
                    ranges.append((parse_hm(rs), parse_hm(re_)))
                    i += 2
                else:
                    i += 1
            if name not in entries:
                entries[name] = []
                persons.append(name)
            entries[name].append((day, start_m, end_m, brk, ranges))

    out = []
    total_minutes = 0
    total_cents = 0
    for name in persons:
        groups = build_groups(entries[name], round_n)
        rate_list = sorted(rates.get(name, []))
        rate_effs = [r[0] for r in rate_list]
        acc = [0, 0, 0, 0, 0, 0, 0]
        cur_week = None
        week_count = 0

        for start, end, brk_total, rint in groups:
            pieces = worked_pieces(start, end, brk_total, rint, holidays)
            idx = 0  # worked-minute index within this joined shift
            for x, y, sup, is_night in pieces:
                day = x // DAY
                rate = rate_at(rate_list, rate_effs, day)
                week_key = day - weekday_of(day)
                if week_key != cur_week:
                    cur_week = week_key
                    week_count = 0
                left = y - x
                while left > 0:
                    if idx < 480:
                        ots = 0
                        seg = min(left, 480 - idx)
                    elif idx < 600:
                        ots = 25
                        seg = min(left, 600 - idx)
                    else:
                        ots = 50
                        seg = left
                    if week_count < 2400:
                        pre = min(seg, 2400 - week_count)
                    else:
                        pre = 0
                    post = seg - pre
                    if pre:
                        add_minutes(acc, pre, sup, is_night, day, ots, 0, rate, holidays)
                    if post:
                        otw = 25 if ots == 0 else 0
                        add_minutes(acc, post, sup, is_night, day, ots, otw, rate, holidays)
                    week_count += seg
                    idx += seg
                    left -= seg

        minutes, regular, night, sunday, holiday, overtime, numer = acc
        cents = (numer + 3000) // 6000  # half up to whole cents
        out.append("%s %d %d %d %d %d %d %s" % (
            name, minutes, regular, night, sunday, holiday, overtime, cents_text(cents)))
        total_minutes += minutes
        total_cents += cents

    out.append("TOTAL %d %s" % (total_minutes, cents_text(total_cents)))
    sys.stdout.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
