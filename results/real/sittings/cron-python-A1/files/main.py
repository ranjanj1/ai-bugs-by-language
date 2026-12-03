"""Work out when jobs run.

Commands (one per input line):
  NEXT n from expression      next n run times at or after `from`
  COUNT from to expression    number of run times in [from, to)
  LAST before expression      last run time strictly before `before`

Cron-like expressions (6 or 7 fields), @keywords, and @every Ns/Nm/Nh are supported.
Only the standard library is used.
"""

import calendar
import re
import sys
from bisect import bisect_left
from datetime import datetime, timedelta


class Bad(Exception):
    """An invalid expression or command."""


FIRST_YEAR = 1900
LAST_YEAR = 2199
LO = datetime(FIRST_YEAR, 1, 1)              # earliest allowed moment
END = datetime(LAST_YEAR + 1, 1, 1)          # first moment after the allowed years
EPOCH = datetime(1970, 1, 1)
NMONTHS = (LAST_YEAR - FIRST_YEAR + 1) * 12  # months 1900-01 .. 2199-12

MONTH_NAMES = {'jan': 1, 'feb': 2, 'mar': 3, 'apr': 4, 'may': 5, 'jun': 6,
               'jul': 7, 'aug': 8, 'sep': 9, 'oct': 10, 'nov': 11, 'dec': 12}
DOW_NAMES = {'sun': 0, 'mon': 1, 'tue': 2, 'wed': 3, 'thu': 4, 'fri': 5, 'sat': 6}

# Allowed values per field kind (also the maximum used by "a/k").
VALUE_RANGE = {
    'sec': (0, 59),
    'min': (0, 59),
    'hour': (0, 23),
    'dom': (1, 31),
    'month': (1, 12),
    'dow': (0, 7),
    'year': (FIRST_YEAR, LAST_YEAR),
}
# Range matched by a bare "*".
STAR_RANGE = dict(VALUE_RANGE)
STAR_RANGE['dow'] = (0, 6)
# Fields where a > b wraps round the end: (top, bottom).
WRAP_RANGE = {
    'sec': (59, 0),
    'min': (59, 0),
    'hour': (23, 0),
    'month': (12, 1),
    'dow': (6, 0),
}
KEYWORDS = {
    '@yearly': '0 0 0 1 1 *',
    '@monthly': '0 0 0 1 * *',
    '@weekly': '0 0 0 * * 0',
    '@daily': '0 0 0 * * *',
    '@hourly': '0 0 * * * *',
}
EVERY_UNIT = {'s': 1, 'm': 60, 'h': 3600}

ITEM_RE = re.compile(r'(\*|[0-9a-z]+)(?:-([0-9a-z]+))?(?:/([0-9]+))?')

# Per-month constants, indexed by month index i = (year - 1900) * 12 + (month - 1).
MON_Y = []
MON_M = []
MON_KEY = []  # (days in month, cron weekday of the 1st: Sunday=0)
for _i in range(NMONTHS):
    _y = FIRST_YEAR + _i // 12
    _mo = _i % 12 + 1
    _first, _nd = calendar.monthrange(_y, _mo)  # Monday=0
    MON_Y.append(_y)
    MON_M.append(_mo)
    MON_KEY.append((_nd, (_first + 1) % 7))


# ---------------------------------------------------------------- parsing helpers

def parse_val(tok, kind):
    """A single value: digits, or a month/weekday name where allowed."""
    if re.fullmatch(r'[0-9]+', tok):
        v = int(tok)
    elif kind == 'month' and tok in MONTH_NAMES:
        v = MONTH_NAMES[tok]
    elif kind == 'dow' and tok in DOW_NAMES:
        v = DOW_NAMES[tok]
    else:
        raise Bad()
    lo, hi = VALUE_RANGE[kind]
    if not lo <= v <= hi:
        raise Bad()
    return v


def parse_item(item, kind):
    """One item of a plain field: *, v, a-b, each optionally with /k.

    Returns the list of values in order (the order matters for /k).
    """
    m = ITEM_RE.fullmatch(item)
    if not m:
        raise Bad()
    first, second, step = m.groups()
    k = None
    if step is not None:
        k = int(step)
        if not 1 <= k <= 9999:
            raise Bad()
    if first == '*':
        if second is not None:
            raise Bad()
        lo, hi = STAR_RANGE[kind]
        seq = list(range(lo, hi + 1))
    else:
        a = parse_val(first, kind)
        if second is None:
            if k is None:
                seq = [a]
            else:
                # a/k means a-max/k
                seq = list(range(a, VALUE_RANGE[kind][1] + 1))
        else:
            b = parse_val(second, kind)
            if kind == 'dow' and a == 7:
                a = 0  # a range that starts with 7 starts with 0
            if a <= b:
                seq = list(range(a, b + 1))
            else:
                if kind not in WRAP_RANGE:
                    raise Bad()
                top, bottom = WRAP_RANGE[kind]
                seq = list(range(a, top + 1)) + list(range(bottom, b + 1))
    if k is not None:
        seq = seq[::k]
    return seq


def parse_simple(s, kind):
    """A field made only of plain items (seconds, minutes, hours, month, year)."""
    vals = set()
    for item in s.split(','):
        vals.update(parse_item(item, kind))
    return vals


def parse_dom(s):
    """Day-of-month field.

    Returns (plain values, L flag, set of n for L-n, set of n for nW, LW flag).
    """
    if s == '?':
        return set(range(1, 32)), False, set(), set(), False
    plain = set()
    last = False
    lminus = set()
    nw = set()
    lw = False
    for item in s.split(','):
        if item == 'l':
            last = True
            continue
        if item == 'lw':
            lw = True
            continue
        m = re.fullmatch(r'l-([0-9]+)', item)
        if m:
            n = int(m.group(1))
            if not 1 <= n <= 30:
                raise Bad()
            lminus.add(n)
            continue
        m = re.fullmatch(r'([0-9]+)w', item)
        if m:
            n = int(m.group(1))
            if not 1 <= n <= 31:
                raise Bad()
            nw.add(n)
            continue
        plain.update(parse_item(item, 'dom'))
    return plain, last, lminus, nw, lw


def parse_dow(s):
    """Day-of-week field.

    Returns (plain weekdays 0..6 with Sunday=0, set of (weekday, n) for d#n,
    set of weekdays for dL).
    """
    if s == '?':
        return set(range(7)), set(), set()
    plain = set()
    nth = set()
    last = set()
    for item in s.split(','):
        if '#' in item:
            m = re.fullmatch(r'([0-9a-z]+)#([0-9]+)', item)
            if not m:
                raise Bad()
            n = int(m.group(2))
            if not 1 <= n <= 5:
                raise Bad()
            nth.add((parse_val(m.group(1), 'dow') % 7, n))
            continue
        m = re.fullmatch(r'([0-9a-z]+)l', item)
        if m:
            last.add(parse_val(m.group(1), 'dow') % 7)
            continue
        plain.update(v % 7 for v in parse_item(item, 'dow'))
    return plain, nth, last


def nearest_weekday(n, ndays, w1):
    """Weekday (Mon-Fri) nearest to day n of a month (n <= ndays)."""
    wd = (w1 + n - 1) % 7
    if wd == 6:  # Saturday: the day before, or the Monday after at the start of the month
        return n - 1 if n > 1 else n + 2
    if wd == 0:  # Sunday: the day after, or the Friday before at the end of the month
        return n + 1 if n < ndays else n - 2
    return n


def last_weekday(ndays, w1):
    wd = (w1 + ndays - 1) % 7
    if wd == 6:
        return ndays - 1
    if wd == 0:
        return ndays - 2
    return ndays


def make_day_pattern(ndays, w1, dom, dow, use_or):
    """Bitmask of matching days for a month: bit (d-1) set means day d matches."""
    dom_plain, dom_last, dom_lminus, dom_nw, dom_lw = dom
    dow_plain, dow_nth, dow_last = dow
    targets = set(dom_plain)
    if dom_last:
        targets.add(ndays)
    for n in dom_lminus:
        if ndays - n >= 1:
            targets.add(ndays - n)
    for n in dom_nw:
        if n <= ndays:
            targets.add(nearest_weekday(n, ndays, w1))
    if dom_lw:
        targets.add(last_weekday(ndays, w1))
    pattern = 0
    for d in range(1, ndays + 1):
        wd = (w1 + d - 1) % 7
        dom_ok = d in targets
        dow_ok = (wd in dow_plain
                  or (wd, (d - 1) // 7 + 1) in dow_nth
                  or (wd in dow_last and d + 7 > ndays))
        if use_or:
            ok = dom_ok or dow_ok
        else:
            ok = dom_ok and dow_ok
        if ok:
            pattern |= 1 << (d - 1)
    return pattern


def month_index(X):
    return (X.year - FIRST_YEAR) * 12 + X.month - 1


def time_of_day(X):
    return X.hour * 3600 + X.minute * 60 + X.second


def make_dt(y, mo, d, tod):
    return datetime(y, mo, d, tod // 3600, tod % 3600 // 60, tod % 60)


def fmt(t):
    return (f"{t.year:04d}-{t.month:02d}-{t.day:02d} "
            f"{t.hour:02d}:{t.minute:02d}:{t.second:02d}")


# ---------------------------------------------------------------- cron expressions

class Cron:
    def __init__(self, sec_s, min_s, hour_s, dom_s, mon_s, dow_s, year_s='*'):
        if dom_s == '?' and dow_s == '?':
            raise Bad()
        self.secs = sorted(parse_simple(sec_s, 'sec'))
        self.mins = sorted(parse_simple(min_s, 'min'))
        self.hours = sorted(parse_simple(hour_s, 'hour'))
        months = parse_simple(mon_s, 'month')
        years = parse_simple(year_s, 'year')
        dom = parse_dom(dom_s)
        dow = parse_dow(dow_s)
        dom_star = dom_s.startswith('*') or dom_s == '?'
        dow_star = dow_s.startswith('*') or dow_s == '?'
        use_or = not dom_star and not dow_star

        # Time-of-day counts. A matching time is (hour, minute, second) from the sets.
        self.ns = len(self.secs)
        self.nm = len(self.mins)
        self.nms = self.nm * self.ns
        self.T = len(self.hours) * self.nms  # matching times per matching day

        # Per-month day bitmasks and helper arrays for fast range queries.
        masks = [0] * NMONTHS
        patterns = {}
        for i in range(NMONTHS):
            if MON_Y[i] in years and MON_M[i] in months:
                key = MON_KEY[i]
                pat = patterns.get(key)
                if pat is None:
                    pat = make_day_pattern(key[0], key[1], dom, dow, use_or)
                    patterns[key] = pat
                masks[i] = pat
        self.masks = masks

        pre = [0] * (NMONTHS + 1)  # matching days in months before i
        acc = 0
        for i in range(NMONTHS):
            acc += masks[i].bit_count()
            pre[i + 1] = acc
        self.pre = pre

        nxt = [NMONTHS] * (NMONTHS + 1)  # first month >= i with a matching day
        for i in range(NMONTHS - 1, -1, -1):
            nxt[i] = i if masks[i] else nxt[i + 1]
        self.nxt = nxt

        prv = [-1] * NMONTHS  # last month <= i with a matching day, or -1
        last = -1
        for i in range(NMONTHS):
            if masks[i]:
                last = i
            prv[i] = last
        self.prv = prv

    def tod_at(self, k):
        """The k-th (0-based) matching time of day, in seconds."""
        hi, rem = divmod(k, self.nms)
        mi, si = divmod(rem, self.ns)
        return self.hours[hi] * 3600 + self.mins[mi] * 60 + self.secs[si]

    def tod_count_less(self, x):
        """How many matching times of day are strictly below x seconds."""
        if x <= 0:
            return 0
        cnt = 0
        for h in self.hours:
            base = h * 3600
            if base >= x:
                break
            if base + 3600 <= x:
                cnt += self.nms
                continue
            r = x - base
            for m in self.mins:
                mb = m * 60
                if mb >= r:
                    break
                if mb + 60 <= r:
                    cnt += self.ns
                else:
                    cnt += bisect_left(self.secs, r - mb)
        return cnt

    def count_before(self, X):
        """Number of matching times strictly before X (X is clipped to the allowed years)."""
        if X <= LO:
            return 0
        if X >= END:
            return self.pre[NMONTHS] * self.T
        i = month_index(X)
        d = X.day
        mk = self.masks[i]
        total = (self.pre[i] + (mk & ((1 << (d - 1)) - 1)).bit_count()) * self.T
        if (mk >> (d - 1)) & 1:
            total += self.tod_count_less(time_of_day(X))
        return total

    def count(self, a, b):
        if b <= a:
            return 0
        return self.count_before(b) - self.count_before(a)

    def next_times(self, n, X):
        if X >= END:
            return []
        if X < LO:
            X = LO
        i0 = month_index(X)
        d0 = X.day
        tod0 = time_of_day(X)
        res = []
        i = i0
        while i < NMONTHS and len(res) < n:
            mk = self.masks[i]
            if i == i0:
                mk &= ~((1 << (d0 - 1)) - 1)  # keep days >= d0
            y = FIRST_YEAR + i // 12
            mo = i % 12 + 1
            while mk and len(res) < n:
                low = mk & -mk
                dd = low.bit_length()
                mk ^= low
                start = self.tod_count_less(tod0) if (i == i0 and dd == d0) else 0
                for idx in range(start, self.T):
                    res.append(make_dt(y, mo, dd, self.tod_at(idx)))
                    if len(res) >= n:
                        break
            i = self.nxt[i + 1]
        return res

    def last(self, X):
        if X <= LO:
            return None
        if X >= END:
            i0 = NMONTHS - 1
            d0 = 0
            tod0 = 0
            restrict = False
        else:
            i0 = month_index(X)
            d0 = X.day
            tod0 = time_of_day(X)
            restrict = True
        i = i0
        while i >= 0:
            mk = self.masks[i]
            if restrict and i == i0:
                mk &= (1 << d0) - 1  # keep days <= d0
            y = FIRST_YEAR + i // 12
            mo = i % 12 + 1
            while mk:
                dd = mk.bit_length()  # highest matching day in this month
                if restrict and i == i0 and dd == d0:
                    c = self.tod_count_less(tod0)
                else:
                    c = self.T
                if c > 0:
                    return make_dt(y, mo, dd, self.tod_at(c - 1))
                mk ^= 1 << (dd - 1)
            i = self.prv[i - 1] if i > 0 else -1
        return None


def secs_since_epoch(t):
    return (t - EPOCH) // timedelta(seconds=1)


class Every:
    """@every: run times are the multiples of a period counted from 1970-01-01 00:00:00."""

    def __init__(self, period):
        self.p = period
        self.lo = secs_since_epoch(LO)
        self.hi = secs_since_epoch(END)

    def next_times(self, n, X):
        p = self.p
        s = max(secs_since_epoch(X), self.lo)
        t = -((-s) // p) * p  # first multiple >= s
        res = []
        while len(res) < n and t < self.hi:
            res.append(EPOCH + timedelta(seconds=t))
            t += p
        return res

    def count(self, a, b):
        p = self.p
        lo_s = max(secs_since_epoch(a), self.lo)
        hi_s = min(secs_since_epoch(b), self.hi)
        if hi_s <= lo_s:
            return 0
        return (-((-hi_s) // p)) - (-((-lo_s) // p))

    def last(self, X):
        p = self.p
        b = min(secs_since_epoch(X), self.hi)
        t = ((b - 1) // p) * p  # largest multiple < b
        if t < self.lo:
            return None
        return EPOCH + timedelta(seconds=t)


# ---------------------------------------------------------------- commands

_EXPR_CACHE = {}


def build_expr(toks):
    if not toks:
        raise Bad()
    head = toks[0]
    if head.startswith('@'):
        if head == '@every':
            if len(toks) != 2:
                raise Bad()
            m = re.fullmatch(r'([0-9]+)([smh])', toks[1])
            if not m:
                raise Bad()
            count = int(m.group(1))
            if not 1 <= count <= 10 ** 9:
                raise Bad()
            return Every(count * EVERY_UNIT[m.group(2)])
        if len(toks) != 1 or head not in KEYWORDS:
            raise Bad()
        return Cron(*KEYWORDS[head].split())
    if len(toks) not in (6, 7):
        raise Bad()
    return Cron(*toks)


def get_expr(tokens):
    key = tuple(t.lower() for t in tokens)
    obj = _EXPR_CACHE.get(key)
    if obj is None:
        obj = build_expr(list(key))
        _EXPR_CACHE[key] = obj
    return obj


def parse_when(date_s, time_s):
    y, mo, d = (int(x) for x in date_s.split('-'))
    hh, mi, ss = (int(x) for x in time_s.split(':'))
    return datetime(y, mo, d, hh, mi, ss)


def handle(parts):
    cmd = parts[0].upper()
    if cmd == 'NEXT':
        n = int(parts[1])
        if not 1 <= n <= 50:
            raise Bad()
        start = parse_when(parts[2], parts[3])
        obj = get_expr(parts[4:])
        found = obj.next_times(n, start)
        lines = [fmt(t) for t in found]
        if len(found) < n:
            lines.append('END')
        return lines
    if cmd == 'COUNT':
        a = parse_when(parts[1], parts[2])
        b = parse_when(parts[3], parts[4])
        obj = get_expr(parts[5:])
        return [str(obj.count(a, b))]
    if cmd == 'LAST':
        before = parse_when(parts[1], parts[2])
        obj = get_expr(parts[3:])
        found = obj.last(before)
        return ['NONE' if found is None else fmt(found)]
    raise Bad()


def main():
    out = []
    for line in sys.stdin:
        parts = line.split()
        if not parts:
            continue
        try:
            out.extend(handle(parts))
        except (Bad, ValueError, IndexError):
            out.append('BAD')
    if out:
        sys.stdout.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
