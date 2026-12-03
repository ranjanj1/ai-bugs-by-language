import sys
from bisect import bisect_left, bisect_right
from datetime import date
from operator import itemgetter

# Days are counted from BASE (1985-01-01); instants are minutes from that day.
Y0 = 1985
Y1 = 2067  # exclusive
BASE = date(Y0, 1, 1).toordinal()
BASE_WD = date(Y0, 1, 1).weekday()  # Monday = 0
LIMIT = date(2061, 1, 20).toordinal() - BASE  # last generated local date

# MONTH_START[i] = day number of the first day of the i-th month since Y0-01.
MONTH_START = [date(y, m, 1).toordinal() - BASE
               for y in range(Y0, Y1 + 1) for m in range(1, 13)]
DAY_STR = []
for _y in range(Y0, Y1):
    for _m in range(1, 13):
        _i = (_y - Y0) * 12 + _m - 1
        for _d in range(1, MONTH_START[_i + 1] - MONTH_START[_i] + 1):
            DAY_STR.append("%04d-%02d-%02dT" % (_y, _m, _d))
HM_STR = ["%02d:%02d" % (h, m) for h in range(24) for m in range(60)]

WEEKDAYS = {"MO": 0, "TU": 1, "WE": 2, "TH": 3, "FR": 4, "SA": 5, "SU": 6}


def parse_date(s):
    y, m, d = s.split("-")
    return date(int(y), int(m), int(d)).toordinal() - BASE


def parse_hm(s):
    h, m = s.split(":")
    return int(h) * 60 + int(m)


def parse_instant(s):
    d, t = s.split("T")
    return parse_date(d) * 1440 + parse_hm(t)


def parse_offset(s):
    v = parse_hm(s[1:])
    return -v if s[0] == "-" else v


def format_offset(o):
    a = abs(o)
    return "%s%02d:%02d" % ("-" if o < 0 else "+", a // 60, a % 60)


def nth_weekday(mi, w, wd):
    """Day number of the w-th weekday wd (Monday = 0) of month mi, or None."""
    first = MONTH_START[mi]
    last = MONTH_START[mi + 1] - 1
    if w > 0:
        r = first + (wd - (first + BASE_WD)) % 7 + 7 * (w - 1)
        return r if r <= last else None
    r = last - ((last + BASE_WD) - wd) % 7 - 7 * (-w - 1)
    return r if r >= first else None


class Zone:
    def __init__(self, trans, offs, dst):
        self.trans = trans  # UTC instants of changes, sorted
        self.offs = offs    # offs[i]: offset after i changes
        self.dst = dst
        self.off_strs = [format_offset(o) for o in offs]


def make_fixed(off):
    return Zone([], [off], off)


def parse_change(s):
    day, t = s.split("/")
    m, w, d = day.split(".")
    w = int(w)
    return int(m), (-1 if w == 5 else w), (int(d) + 6) % 7, parse_hm(t)


def make_zone(std, dst, start, end):
    events = []
    for kind, spec, before, after in ((0, start, std, dst), (1, end, dst, std)):
        m, w, wd, t = parse_change(spec)
        for y in range(Y0, Y1):
            d = nth_weekday((y - Y0) * 12 + m - 1, w, wd)
            events.append((d * 1440 + t - before, kind, after))
    events.sort()
    return Zone([e[0] for e in events], [std] + [e[2] for e in events], dst)


def rule_dates(rule, d0, year, month):
    p = rule.split("/")
    k = int(p[1])
    kind = p[0]
    if kind == "D":
        return list(range(d0, LIMIT + 1, k))
    res = []
    if kind == "W":
        wds = sorted({WEEKDAYS[x] for x in p[2].split(",")})
        monday = d0 - (d0 + BASE_WD) % 7
        for wk in range(monday, LIMIT + 1, 7 * k):
            for wd in wds:
                d = wk + wd
                if d >= d0:
                    res.append(d)
        return res
    m0 = (year - Y0) * 12 + month - 1
    m_end = len(MONTH_START) - 1
    if kind == "M":
        n = int(p[2])
        for mi in range(m0, m_end, k):
            d = MONTH_START[mi] + n - 1
            if d > LIMIT:
                break
            if d >= d0 and d < MONTH_START[mi + 1]:
                res.append(d)
        return res
    w = int(p[2][:-2])
    wd = WEEKDAYS[p[2][-2:]]
    for mi in range(m0, m_end, k):
        if MONTH_START[mi] > LIMIT:
            break
        d = nth_weekday(mi, w, wd)
        if d is not None and d0 <= d <= LIMIT:
            res.append(d)
    return res


class Meeting:
    def __init__(self, name, zone, tokens):
        self.name = name
        self.zone = zone
        d0 = parse_date(tokens[0])
        hm = parse_hm(tokens[1])
        self.dur = int(tokens[2])
        ymd = tokens[0].split("-")
        dates = rule_dates(tokens[3], d0, int(ymd[0]), int(ymd[1]))
        i = 4
        while i < len(tokens):
            opt = tokens[i]
            arg = tokens[i + 1]
            i += 2
            if opt == "COUNT":
                dates = dates[:int(arg)]
            elif opt == "UNTIL":
                dates = dates[:bisect_right(dates, parse_date(arg))]
            elif opt == "EXCEPT":
                ex = {parse_date(x) for x in arg.split(",")}
                dates = [d for d in dates if d not in ex]
        local = [d * 1440 + hm for d in dates]

        # Local -> UTC: u = L - offs[number of changes at or before L - dst].
        # This picks the first of two readings and shifts skipped times forward.
        starts = []
        pos = 0
        n = len(local)
        dst = zone.dst
        for t, off in zip(zone.trans, zone.offs):
            if pos >= n:
                break
            nxt = bisect_left(local, t + dst, pos)
            if nxt > pos:
                starts.extend([x - off for x in local[pos:nxt]])
                pos = nxt
        if pos < n:
            off = zone.offs[-1]
            starts.extend([x - off for x in local[pos:]])
        starts.sort()
        self.starts = starts

    def in_range(self, a, b):
        s = self.starts
        return s[bisect_right(s, a - self.dur):bisect_left(s, b)]


def do_range(meetings, a, b):
    rows = []
    days = DAY_STR
    hms = HM_STR
    for name in sorted(meetings):
        mt = meetings[name]
        dur = mt.dur
        trans = mt.zone.trans
        offs = mt.zone.offs
        ostr = mt.zone.off_strs
        for s in mt.in_range(a, b):
            e = s + dur
            i = bisect_right(trans, s)
            j = bisect_right(trans, e)
            ls = s + offs[i]
            le = e + offs[j]
            rows.append((s, f"{name} {days[s // 1440]}{hms[s % 1440]}Z "
                            f"{days[e // 1440]}{hms[e % 1440]}Z "
                            f"{days[ls // 1440]}{hms[ls % 1440]}{ostr[i]} "
                            f"{days[le // 1440]}{hms[le % 1440]}{ostr[j]}\n"))
    if not rows:
        return "NONE\n"
    rows.sort(key=itemgetter(0))
    return "".join([r[1] for r in rows])


def do_clash(meetings, a, b):
    starts = []
    ends = []
    for mt in meetings.values():
        part = mt.in_range(a, b)
        dur = mt.dur
        starts.extend(part)
        ends.extend([s + dur for s in part])
    starts.sort()
    ends.sort()
    n = len(starts)
    apart = 0
    i = 0
    for s in starts:
        # The largest end is after every start, so i stays below n.
        while ends[i] <= s:
            i += 1
        apart += i
    return "%d\n" % (n * (n - 1) // 2 - apart)


def main():
    zones = {}
    meetings = {}
    write = sys.stdout.write
    for line in sys.stdin:
        tok = line.split()
        if not tok:
            continue
        cmd = tok[0]
        if cmd == "FIXED":
            zones[tok[1]] = make_fixed(parse_offset(tok[2]))
        elif cmd == "ZONE":
            zones[tok[1]] = make_zone(parse_offset(tok[2]), parse_offset(tok[3]),
                                      tok[4], tok[5])
        elif cmd == "MEET":
            meetings[tok[1]] = Meeting(tok[1], zones[tok[2]], tok[3:])
        elif cmd == "RANGE":
            write(do_range(meetings, parse_instant(tok[1]), parse_instant(tok[2])))
        elif cmd == "CLASH":
            write(do_clash(meetings, parse_instant(tok[1]), parse_instant(tok[2])))


main()
