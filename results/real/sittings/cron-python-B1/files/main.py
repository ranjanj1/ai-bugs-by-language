#!/usr/bin/env python3
"""Work out when jobs run: NEXT, COUNT and LAST over cron-like time expressions.

Times are naive local wall-clock times in the range 1900-01-01 .. 2199-12-31.
"""
import sys
import re
import bisect
import datetime
from itertools import accumulate

START_T = (1900, 1, 1, 0, 0, 0)
END_T = (2200, 1, 1, 0, 0, 0)   # exclusive upper bound of the job range
NMONTHS = 300 * 12              # months from 1900-01 to 2199-12
EPOCH_ORD = datetime.date(1970, 1, 1).toordinal()


class Bad(Exception):
    pass


MONTH_NAMES = {'JAN': 1, 'FEB': 2, 'MAR': 3, 'APR': 4, 'MAY': 5, 'JUN': 6,
               'JUL': 7, 'AUG': 8, 'SEP': 9, 'OCT': 10, 'NOV': 11, 'DEC': 12}
DOW_NAMES = {'SUN': 0, 'MON': 1, 'TUE': 2, 'WED': 3, 'THU': 4, 'FRI': 5, 'SAT': 6}
MACROS = {
    '@YEARLY': '0 0 0 1 1 *',
    '@MONTHLY': '0 0 0 1 * *',
    '@WEEKLY': '0 0 0 * * 0',
    '@DAILY': '0 0 0 * * *',
    '@HOURLY': '0 0 * * * *',
}

# Per month index (0 = 1900-01): pattern id = (days in month - 28) * 7 + weekday of the 1st
# (0 = Sunday .. 6 = Saturday). All day-of-month logic depends only on this pattern.
PAT_ID = []
for _idx in range(NMONTHS):
    _y = 1900 + _idx // 12
    _mo = _idx % 12 + 1
    _first = datetime.date(_y, _mo, 1)
    _nxt = datetime.date(_y + 1, 1, 1) if _mo == 12 else datetime.date(_y, _mo + 1, 1)
    _nd = (_nxt - _first).days
    _fwd = _first.isoweekday() % 7
    PAT_ID.append((_nd - 28) * 7 + _fwd)


def secs_of(t):
    """Seconds since 1970-01-01 00:00:00 (naive)."""
    y, mo, d, h, mi, s = t
    return (datetime.date(y, mo, d).toordinal() - EPOCH_ORD) * 86400 + h * 3600 + mi * 60 + s


START_S = secs_of(START_T)
END_S = secs_of(END_T)


def fmt_t(t):
    return "%04d-%02d-%02d %02d:%02d:%02d" % t


def fmt_s(x):
    dt = datetime.datetime(1970, 1, 1) + datetime.timedelta(seconds=x)
    return fmt_t((dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second))


# ---------------------------------------------------------------- parsing helpers

def parse_val(tok, lo, hi, names):
    if re.fullmatch(r'[0-9]+', tok):
        v = int(tok)
    elif names is not None and tok in names:
        v = names[tok]
    else:
        raise Bad
    if v < lo or v > hi:
        raise Bad
    return v


def parse_k(tok):
    if not re.fullmatch(r'[0-9]+', tok):
        raise Bad
    k = int(tok)
    if not 1 <= k <= 9999:
        raise Bad
    return k


def expand_item(item, lo, hi, names, wrap, dow):
    """Expand one list item into its ordered value sequence (before the /k step)."""
    parts = item.split('/')
    if len(parts) > 2:
        raise Bad
    base = parts[0]
    k = parse_k(parts[1]) if len(parts) == 2 else None
    if base == '*':
        seq = list(range(lo, (6 if dow else hi) + 1))
    elif '-' in base:
        ab = base.split('-')
        if len(ab) != 2:
            raise Bad
        a = parse_val(ab[0], lo, hi, names)
        b = parse_val(ab[1], lo, hi, names)
        if dow and a == 7:
            a = 0
        if a <= b:
            seq = list(range(a, b + 1))
        elif wrap:
            seq = list(range(a, hi + 1)) + list(range(lo, b + 1))
        else:
            raise Bad
    else:
        a = parse_val(base, lo, hi, names)
        seq = list(range(a, hi + 1)) if k is not None else [a]
    if k is not None:
        seq = seq[::k]
    return seq


def parse_simple(text, lo, hi, names=None, wrap=False, dow=False):
    vals = set()
    for item in text.split(','):
        for v in expand_item(item, lo, hi, names, wrap, dow):
            vals.add(v % 7 if dow else v)
    return sorted(vals)


def parse_dom(text):
    """Returns (numbers, last, last-n set, nW set, LW flag)."""
    nums = set()
    last = False
    lastminus = set()
    nw = set()
    lw = False
    if text == '?':
        text = '*'
    for item in text.split(','):
        if item == 'L':
            last = True
            continue
        if item == 'LW':
            lw = True
            continue
        m = re.fullmatch(r'L-([0-9]+)', item)
        if m:
            n = int(m.group(1))
            if not 1 <= n <= 30:
                raise Bad
            lastminus.add(n)
            continue
        m = re.fullmatch(r'([0-9]+)W', item)
        if m:
            n = int(m.group(1))
            if not 1 <= n <= 31:
                raise Bad
            nw.add(n)
            continue
        nums.update(expand_item(item, 1, 31, None, False, False))
    return nums, last, lastminus, nw, lw


def parse_dow(text):
    """Returns (weekday set 0..6, list of (weekday, n) for d#n, list of weekdays for dL)."""
    if text == '?':
        text = '*'
    vals = set()
    nth = []
    lastd = []
    for item in text.split(','):
        if '#' in item:
            m = re.fullmatch(r'(.+)#([0-9]+)', item)
            if not m:
                raise Bad
            d = parse_val(m.group(1), 0, 7, DOW_NAMES) % 7
            n = int(m.group(2))
            if not 1 <= n <= 5:
                raise Bad
            nth.append((d, n))
        elif len(item) > 1 and item[-1] == 'L':
            d = parse_val(item[:-1], 0, 7, DOW_NAMES) % 7
            lastd.append(d)
        else:
            for v in expand_item(item, 0, 7, DOW_NAMES, True, True):
                vals.add(v % 7)
    return vals, nth, lastd


class Expr:
    kind = 'cron'


def compile_expr(toks):
    if not toks:
        raise Bad
    e = Expr()
    if toks[0].startswith('@'):
        if toks[0] == '@EVERY':
            if len(toks) != 2:
                raise Bad
            m = re.fullmatch(r'([0-9]+)([SMH])', toks[1])
            if not m:
                raise Bad
            n = int(m.group(1))
            if not 1 <= n <= 10 ** 9:
                raise Bad
            e.kind = 'every'
            e.period = n * {'S': 1, 'M': 60, 'H': 3600}[m.group(2)]
            return e
        if len(toks) != 1 or toks[0] not in MACROS:
            raise Bad
        fields = MACROS[toks[0]].split()
    else:
        if len(toks) not in (6, 7):
            raise Bad
        fields = list(toks)
    if len(fields) == 6:
        fields.append('*')
    sec_t, min_t, hr_t, dom_t, mon_t, dow_t, yr_t = fields
    if dom_t == '?' and dow_t == '?':
        raise Bad
    e.secs = parse_simple(sec_t, 0, 59, None, True, False)
    e.mins = parse_simple(min_t, 0, 59, None, True, False)
    e.hours = parse_simple(hr_t, 0, 23, None, True, False)
    e.months = parse_simple(mon_t, 1, 12, MONTH_NAMES, True, False)
    e.years = parse_simple(yr_t, 1900, 2199, None, False, False)
    (e.dom_nums, e.dom_last, e.dom_lastminus, e.dom_nw, e.dom_lw) = parse_dom(dom_t)
    e.dowset, e.nth, e.lastd = parse_dow(dow_t)
    dom_star = dom_t.startswith('*') or dom_t == '?'
    dow_star = dow_t.startswith('*') or dow_t == '?'
    e.or_mode = not (dom_star or dow_star)
    e.perday = len(e.hours) * len(e.mins) * len(e.secs)
    e.valid = [(y - 1900) * 12 + mo - 1 for y in e.years for mo in e.months]
    e.pl = [None] * 28
    e.cum = None
    return e


# ---------------------------------------------------------------- calendar logic

def nearest_weekday(n, nd, fwd):
    wd = (fwd + n - 1) % 7
    if 1 <= wd <= 5:
        return n
    if wd == 6:                 # Saturday: Friday before, or Monday after if that is outside the month
        return n - 1 if n - 1 >= 1 else n + 2
    # Sunday: Monday after, or Friday before if that is outside the month
    return n + 1 if n + 1 <= nd else n - 2


def last_weekday(nd, fwd):
    wd = (fwd + nd - 1) % 7
    if 1 <= wd <= 5:
        return nd
    if wd == 6:
        return nd - 1
    return nd - 2


def compute_pattern(e, nd, fwd):
    dd = set(e.dom_nums)
    if e.dom_last:
        dd.add(nd)
    for n in e.dom_lastminus:
        if nd - n >= 1:
            dd.add(nd - n)
    for n in e.dom_nw:
        if n <= nd:
            dd.add(nearest_weekday(n, nd, fwd))
    if e.dom_lw:
        dd.add(last_weekday(nd, fwd))
    out = []
    for d in range(1, nd + 1):
        wd = (fwd + d - 1) % 7
        dm = d in dd
        wm = wd in e.dowset
        if not wm and e.nth:
            occ = (d - 1) // 7 + 1
            for dw, n in e.nth:
                if dw == wd and n == occ:
                    wm = True
                    break
        if not wm and e.lastd:
            for dw in e.lastd:
                if dw == wd and d + 7 > nd:
                    wm = True
                    break
        if (dm or wm) if e.or_mode else (dm and wm):
            out.append(d)
    return out


def pattern_days(e, pid):
    r = e.pl[pid]
    if r is None:
        r = compute_pattern(e, 28 + pid // 7, pid % 7)
        e.pl[pid] = r
    return r


def last_tod_before(e, bound):
    """Largest (h, m, s) in the time-of-day set strictly before bound, or None."""
    bh, bm, bs = bound
    H, M, S = e.hours, e.mins, e.secs
    i = bisect.bisect_left(H, bh)
    if i < len(H) and H[i] == bh:
        # Same hour first: the latest time in this hour that is still before the bound.
        j = bisect.bisect_left(M, bm)
        if j < len(M) and M[j] == bm:
            k = bisect.bisect_left(S, bs)
            if k > 0:
                return (bh, bm, S[k - 1])
        if j > 0:
            return (bh, M[j - 1], S[-1])
    if i > 0:
        return (H[i - 1], M[-1], S[-1])
    return None


def gen_times(e, lb):
    """Time-of-day values >= lb, in increasing order."""
    bh, bm, bs = lb
    H, M, S = e.hours, e.mins, e.secs
    for i in range(bisect.bisect_left(H, bh), len(H)):
        h = H[i]
        same_h = (h == bh)
        j0 = bisect.bisect_left(M, bm) if same_h else 0
        for j in range(j0, len(M)):
            m = M[j]
            k0 = bisect.bisect_left(S, bs) if (same_h and m == bm) else 0
            for k in range(k0, len(S)):
                yield (h, m, S[k])


def G(e, h, mi, s):
    """Number of time-of-day values strictly less than (h, mi, s)."""
    H, M, S = e.hours, e.mins, e.secs
    a = bisect.bisect_left(H, h)
    res = a * len(M) * len(S)
    if a < len(H) and H[a] == h:
        c = bisect.bisect_left(M, mi)
        res += c * len(S)
        if c < len(M) and M[c] == mi:
            res += bisect.bisect_left(S, s)
    return res


# ---------------------------------------------------------------- queries (cron)

def do_next(e, n, frm):
    y, mo, d, h, mi, s = frm
    start = (y - 1900) * 12 + mo - 1
    out = []
    valid = e.valid
    for j in range(bisect.bisect_left(valid, start), len(valid)):
        idx = valid[j]
        for day in pattern_days(e, PAT_ID[idx]):
            if idx == start:
                if day < d:
                    continue
                lb = (h, mi, s) if day == d else (0, 0, 0)
            else:
                lb = (0, 0, 0)
            for tod in gen_times(e, lb):
                out.append((1900 + idx // 12, idx % 12 + 1, day) + tod)
                if len(out) >= n:
                    return out
    return out


def do_last(e, bt):
    y, mo, d, h, mi, s = bt
    valid = e.valid
    if bt >= END_T:
        start = NMONTHS - 1
        lim_day = 32
        lim_t = None
    else:
        start = (y - 1900) * 12 + mo - 1
        lim_day = d
        lim_t = (h, mi, s)
    j = bisect.bisect_right(valid, start) - 1
    while j >= 0:
        idx = valid[j]
        for day in reversed(pattern_days(e, PAT_ID[idx])):
            if idx == start:
                if day > lim_day:
                    continue
                if day == lim_day:
                    tod = last_tod_before(e, lim_t)
                    if tod is None:
                        continue
                    return (1900 + idx // 12, idx % 12 + 1, day) + tod
            return (1900 + idx // 12, idx % 12 + 1, day, e.hours[-1], e.mins[-1], e.secs[-1])
        j -= 1
    return None


def prepare_count(e):
    cnt = [len(pattern_days(e, pid)) for pid in range(28)]
    e.cum = [0] + list(accumulate(cnt[PAT_ID[i]] for i in e.valid))


def count_before(e, T):
    """Number of matching times t with START_T <= t < T, for T within [START_T, END_T]."""
    if T >= END_T:
        return e.cum[-1] * e.perday
    y, mo, d, h, mi, s = T
    idx = (y - 1900) * 12 + mo - 1
    k = bisect.bisect_left(e.valid, idx)
    ndays_before = e.cum[k]
    if k < len(e.valid) and e.valid[k] == idx:
        days = pattern_days(e, PAT_ID[idx])
        j = bisect.bisect_left(days, d)
        total = (ndays_before + j) * e.perday
        if j < len(days) and days[j] == d:
            total += G(e, h, mi, s)
        return total
    return ndays_before * e.perday


# ---------------------------------------------------------------- input handling

def parse_dt(dtok, ttok):
    m = re.fullmatch(r'([0-9]{4})-([0-9]{2})-([0-9]{2})', dtok)
    m2 = re.fullmatch(r'([0-9]{2}):([0-9]{2}):([0-9]{2})', ttok)
    if not m or not m2:
        raise Bad
    y, mo, d = (int(x) for x in m.groups())
    h, mi, s = (int(x) for x in m2.groups())
    try:
        datetime.date(y, mo, d)
    except ValueError:
        raise Bad
    if h > 23 or mi > 59 or s > 59:
        raise Bad
    return (y, mo, d, h, mi, s)


def run_command(toks):
    cmd = toks[0].upper()
    if cmd == 'NEXT':
        if len(toks) < 5 or not re.fullmatch(r'[0-9]+', toks[1]):
            raise Bad
        n = int(toks[1])
        if not 1 <= n <= 50:
            raise Bad
        frm = parse_dt(toks[2], toks[3])
        e = compile_expr([t.upper() for t in toks[4:]])
        if e.kind == 'every':
            P = e.period
            a = max(secs_of(frm), START_S)
            t = -((-a) // P) * P
            res = []
            while len(res) < n and t < END_S:
                res.append(fmt_s(t))
                t += P
        else:
            if frm < START_T:
                frm = START_T
            res = [fmt_t(x) for x in do_next(e, n, frm)]
        if len(res) < n:
            res.append('END')
        return res
    if cmd == 'COUNT':
        if len(toks) < 6:
            raise Bad
        a_t = parse_dt(toks[1], toks[2])
        b_t = parse_dt(toks[3], toks[4])
        e = compile_expr([t.upper() for t in toks[5:]])
        if e.kind == 'every':
            P = e.period
            a = max(secs_of(a_t), START_S)
            b = min(secs_of(b_t), END_S)
            if a >= b:
                return ['0']
            return [str((-((-b) // P)) - (-((-a) // P)))]
        a_t = max(a_t, START_T)
        b_t = min(b_t, END_T)
        if a_t >= b_t:
            return ['0']
        prepare_count(e)
        return [str(count_before(e, b_t) - count_before(e, a_t))]
    if cmd == 'LAST':
        if len(toks) < 4:
            raise Bad
        bt = parse_dt(toks[1], toks[2])
        e = compile_expr([t.upper() for t in toks[3:]])
        if e.kind == 'every':
            P = e.period
            b = min(secs_of(bt), END_S)
            t = ((b - 1) // P) * P
            return [fmt_s(t) if t >= START_S else 'NONE']
        r = do_last(e, bt)
        return [fmt_t(r) if r is not None else 'NONE']
    raise Bad


def process_line(line):
    toks = line.split()
    if not toks:
        return []
    try:
        return run_command(toks)
    except (Bad, IndexError, ValueError):
        return ['BAD']


def main():
    out = []
    for line in sys.stdin.read().splitlines():
        out.extend(process_line(line))
    if out:
        sys.stdout.write("\n".join(out) + "\n")


if __name__ == '__main__':
    main()
