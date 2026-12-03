import sys
import calendar
from bisect import bisect_left, bisect_right
from datetime import date

# Last ordinal (proleptic Gregorian day number) for which rule dates are generated.
HORIZON = date(2075, 1, 1).toordinal()

DAY_SUN = {'SU': 0, 'MO': 1, 'TU': 2, 'WE': 3, 'TH': 4, 'FR': 5, 'SA': 6}
DAY_MON = {k: (v - 1) % 7 for k, v in DAY_SUN.items()}  # Monday = 0

# Slack (minutes) for offsets when computing candidate rule-date windows.
OFFSET_SLACK = 4320


# ---------- parsing / formatting helpers ----------

def parse_offset(s):
    sign = 1
    if s[0] == '-':
        sign = -1
        s = s[1:]
    elif s[0] == '+':
        s = s[1:]
    hh, mm = s.split(':')
    return sign * (int(hh) * 60 + int(mm))


def parse_date(s):
    y, m, d = s.split('-')
    return date(int(y), int(m), int(d)).toordinal()


def parse_hm(s):
    hh, mm = s.split(':')
    return int(hh) * 60 + int(mm)


def parse_instant(s):
    dp, tp = s.split('T')
    return parse_date(dp) * 1440 + parse_hm(tp)


def parse_rule_time(s):
    dp, tp = s.split('/')
    m, w, d = (int(x) for x in dp.split('.'))
    return (m, w, d, parse_hm(tp))


def fmt_date(o):
    d = date.fromordinal(o)
    return "%04d-%02d-%02d" % (d.year, d.month, d.day)


def fmt_instant(a):
    # a is absolute minutes (ordinal * 1440 + minute of day)
    o, mi = divmod(a, 1440)
    return "%sT%02d:%02d" % (fmt_date(o), mi // 60, mi % 60)


def fmt_off(off):
    sign = '-' if off < 0 else '+'
    a = abs(off)
    return "%s%02d:%02d" % (sign, a // 60, a % 60)


# ---------- time zones ----------

def rule_day(year, month, week, dow):
    """Ordinal of the day given by 'month.week.day' in a year (dow Sunday=0)."""
    first = date(year, month, 1).toordinal()
    if week == 5:
        last = first + calendar.monthrange(year, month)[1] - 1
        return last - (last % 7 - dow) % 7
    return first + (dow - first % 7) % 7 + 7 * (week - 1)


class Zone:
    def __init__(self, std, dst=None, rs=None, re_=None):
        self.std = std          # fixed offset, or standard offset for ZONE
        self.dst = dst
        self.fixed = dst is None
        self.times = []         # sorted UTC minutes of transitions
        self.states = []        # DST flag in force from each transition
        if not self.fixed:
            m1, w1, d1, t1 = rs
            m2, w2, d2, t2 = re_
            trans = []
            for y in range(1985, 2076):
                s_loc = rule_day(y, m1, w1, d1) * 1440 + t1
                e_loc = rule_day(y, m2, w2, d2) * 1440 + t2
                trans.append((s_loc - std, True))   # start: local standard time
                trans.append((e_loc - dst, False))  # end: local daylight time
            trans.sort()
            self.times = [t for t, _ in trans]
            self.states = [s for _, s in trans]

    def offset_at(self, u):
        if self.fixed:
            return self.std
        i = bisect_right(self.times, u) - 1
        if i < 0:
            flag = not self.states[0]
        else:
            flag = self.states[i]
        return self.dst if flag else self.std

    def to_utc(self, L):
        """Local naive minutes -> UTC minutes, with gap/overlap rules."""
        if self.fixed:
            return L - self.std
        best = None
        for o in (self.std, self.dst):
            u = L - o
            if self.offset_at(u) == o and (best is None or u < best):
                best = u
        if best is None:
            # Skipped local time: use the offset in force before the gap.
            return L - self.std
        return best


# ---------- rule date generators (ascending ordinals) ----------

def gen_daily(d0, k):
    o = d0
    while o <= HORIZON:
        yield o
        o += k


def gen_weekly(d0, k, offs):
    base = d0 - (d0 - 1) % 7  # Monday of the week containing d0
    while base <= HORIZON:
        for off in offs:
            o = base + off
            if d0 <= o <= HORIZON:
                yield o
        base += 7 * k


def gen_monthly(d0, k, n):
    d = date.fromordinal(d0)
    base = d.year * 12 + d.month - 1
    j = 0
    while True:
        y, mi = divmod(base + k * j, 12)
        first = date(y, mi + 1, 1).toordinal()
        if first > HORIZON:
            return
        if n <= calendar.monthrange(y, mi + 1)[1]:
            o = first + n - 1
            if o >= d0:
                yield o
        j += 1


def gen_nth(d0, k, w, dsun):
    d = date.fromordinal(d0)
    base = d.year * 12 + d.month - 1
    j = 0
    while True:
        y, mi = divmod(base + k * j, 12)
        first = date(y, mi + 1, 1).toordinal()
        if first > HORIZON:
            return
        dim = calendar.monthrange(y, mi + 1)[1]
        days = []
        t = first + (dsun - first % 7) % 7
        while t < first + dim:
            days.append(t)
            t += 7
        cnt = len(days)
        if 1 <= w <= cnt:
            o = days[w - 1]
        elif -cnt <= w <= -1:
            o = days[cnt + w]
        else:
            o = None
        if o is not None and o >= d0:
            yield o
        j += 1


def make_rule_gen(rule, d0):
    p = rule.split('/')
    k = int(p[1])
    if p[0] == 'D':
        return gen_daily(d0, k)
    if p[0] == 'W':
        offs = sorted(set(DAY_MON[x] for x in p[2].split(',')))
        return gen_weekly(d0, k, offs)
    if p[0] == 'M':
        return gen_monthly(d0, k, int(p[2]))
    wd = p[2]
    return gen_nth(d0, k, int(wd[:-2]), DAY_SUN[wd[-2:]])


# ---------- meetings ----------

class Meeting:
    def __init__(self, mid, zone, tmin, dur, gen, limit, until, excepts):
        self.mid = mid
        self.zone = zone
        self.tmin = tmin
        self.dur = dur
        self.gen = gen
        self.limit = limit
        self.until = until
        self.excepts = excepts
        self.R = []                    # rule dates, ascending
        self.cache = {}                # index -> occurrence tuple or None
        self.done = limit is not None and limit <= 0

    def ensure(self, hi_day):
        R = self.R
        while not self.done and (not R or R[-1] <= hi_day):
            o = next(self.gen, None)
            if o is None:
                self.done = True
                break
            R.append(o)
            if self.limit is not None and len(R) >= self.limit:
                self.done = True

    def occurrence(self, i):
        cache = self.cache
        if i in cache:
            return cache[i]
        z = self.zone
        L = self.R[i] * 1440 + self.tmin
        u = z.to_utc(L)
        so = z.offset_at(u)
        sl = u + so
        e = u + self.dur
        eo = z.offset_at(e)
        el = e + eo
        ld = sl // 1440
        res = None
        if (self.until is None or ld <= self.until) and ld not in self.excepts:
            res = (u, e, sl, el, so, eo)
        cache[i] = res
        return res

    def in_range(self, f, t):
        """Occurrences covering at least one minute of [f, t)."""
        lo_day = (f - self.dur - OFFSET_SLACK) // 1440 - 1
        hi_day = (t + OFFSET_SLACK) // 1440 + 1
        self.ensure(hi_day)
        R = self.R
        out = []
        for i in range(bisect_left(R, lo_day), bisect_right(R, hi_day)):
            r = self.occurrence(i)
            if r is not None and r[0] < t and r[1] > f:
                out.append(r)
        return out


def make_meeting(tk, zones):
    mid, zn, dt, tm, mins, rule = tk[1:7]
    zone = zones[zn]
    d0 = parse_date(dt)
    tmin = parse_hm(tm)
    dur = int(mins)
    limit = None
    until = None
    excepts = set()
    j = 7
    while j < len(tk):
        w = tk[j]
        if w == 'COUNT':
            limit = int(tk[j + 1])
            j += 2
        elif w == 'UNTIL':
            until = parse_date(tk[j + 1])
            j += 2
        elif w == 'EXCEPT':
            excepts.update(parse_date(x) for x in tk[j + 1].split(',') if x)
            j += 2
        else:
            j += 1
    gen = make_rule_gen(rule, d0)
    return Meeting(mid, zone, tmin, dur, gen, limit, until, excepts)


# ---------- main ----------

def main():
    zones = {}
    meetings = []
    out = []
    for raw in sys.stdin.read().splitlines():
        tk = raw.split()
        if not tk:
            continue
        cmd = tk[0]
        if cmd == 'FIXED':
            zones[tk[1]] = Zone(parse_offset(tk[2]))
        elif cmd == 'ZONE':
            zones[tk[1]] = Zone(parse_offset(tk[2]), parse_offset(tk[3]),
                                parse_rule_time(tk[4]), parse_rule_time(tk[5]))
        elif cmd == 'MEET':
            meetings.append(make_meeting(tk, zones))
        elif cmd == 'RANGE':
            f = parse_instant(tk[1])
            t = parse_instant(tk[2])
            items = []
            for m in meetings:
                for r in m.in_range(f, t):
                    # r = (u, e, sl, el, so, eo)
                    items.append((r[0], m.mid, r[1], r[2], r[4], r[3], r[5]))
            if not items:
                out.append("NONE")
            else:
                items.sort(key=lambda x: (x[0], x[1]))
                for (u, mid, e, sl, so, el, eo) in items:
                    out.append("%s %sZ %sZ %s%s %s%s" % (
                        mid, fmt_instant(u), fmt_instant(e),
                        fmt_instant(sl), fmt_off(so),
                        fmt_instant(el), fmt_off(eo)))
        elif cmd == 'CLASH':
            f = parse_instant(tk[1])
            t = parse_instant(tk[2])
            starts = []
            ends = []
            for m in meetings:
                for r in m.in_range(f, t):
                    starts.append(r[0])
                    ends.append(r[1])
            n = len(starts)
            ends.sort()
            # Pairs that do not share a minute: exactly one of them ends
            # at or before the other starts.
            nonov = 0
            for s in starts:
                nonov += bisect_right(ends, s)
            out.append(str(n * (n - 1) // 2 - nonov))
    if out:
        sys.stdout.write("\n".join(out) + "\n")


if __name__ == '__main__':
    main()
