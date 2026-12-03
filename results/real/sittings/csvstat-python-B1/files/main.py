import re
import sys
from fractions import Fraction
from math import isqrt

# Numbers are kept exactly as integers scaled by 1e8 (every input number has
# at most 6 decimals, and a percent sign adds 2 more).
SC = 10 ** 8
NUM_RE = re.compile(r'(?:[0-9]{1,3}(?:,[0-9]{3})+|[0-9]+)(?:\.[0-9]{1,6})?')
SPECIAL_RE = re.compile(r'[,\n]')
FUNCS = {'sum', 'mean', 'min', 'max', 'median', 'dev', 'filled', 'uniq', 'first', 'last'}
DIGITS = '0123456789'


class Fail(Exception):
    def __init__(self, kind):
        super().__init__(kind)
        self.kind = kind


def is_name(s):
    return len(s) > 0 and all(c == '_' or c.isalnum() for c in s)


def is_digits(s):
    return len(s) > 0 and all(c in DIGITS for c in s)


# ---------------------------------------------------------------- request

def parse_names(tok):
    parts = tok.split(',')
    for p in parts:
        if not is_name(p):
            raise Fail('REQUEST')
    return parts


def parse_items(tok):
    res = []
    for part in tok.split(','):
        p = part.find('(')
        if p >= 0:
            if not part.endswith(')'):
                raise Fail('REQUEST')
            fname = part[:p]
            arg = part[p + 1:-1]
            if not is_name(arg):
                raise Fail('REQUEST')
            if fname in FUNCS:
                res.append(('fn', fname, arg, 0))
            elif (len(fname) >= 2 and fname[0] == 'p' and is_digits(fname[1:])
                  and (fname[1] != '0' or len(fname) == 2)
                  and int(fname[1:]) <= 100):
                res.append(('fn', 'p', arg, int(fname[1:])))
            else:
                raise Fail('REQUEST')
        else:
            if part == 'count':
                res.append(('count',))
            elif is_name(part):
                res.append(('col', part))
            else:
                raise Fail('REQUEST')
    return res


def parse_sort(tok, m):
    specs = []
    for part in tok.split(','):
        desc = part.startswith('-')
        num = part[1:] if desc else part
        if not is_digits(num) or num[0] == '0':
            raise Fail('REQUEST')
        v = int(num)
        if v < 1 or v > m:
            raise Fail('REQUEST')
        specs.append((v - 1, desc))
    return specs


def parse_top(tok):
    if not is_digits(tok) or tok[0] == '0':
        raise Fail('REQUEST')
    v = int(tok)
    if v < 1 or v > 10 ** 6:
        raise Fail('REQUEST')
    return v


def parse_request(line):
    toks = line.split(' ')
    n = len(toks)
    i = 0
    keys = []
    if toks[0] == 'KEY':
        if n < 2:
            raise Fail('REQUEST')
        keys = parse_names(toks[1])
        i = 2
    if i >= n or toks[i] != 'SHOW' or i + 1 >= n:
        raise Fail('REQUEST')
    items = parse_items(toks[i + 1])
    i += 2
    sort_specs = []
    if i < n and toks[i] == 'SORT':
        if i + 1 >= n:
            raise Fail('REQUEST')
        sort_specs = parse_sort(toks[i + 1], len(items))
        i += 2
    top = None
    if i < n and toks[i] == 'TOP':
        if i + 1 >= n:
            raise Fail('REQUEST')
        top = parse_top(toks[i + 1])
        i += 2
    if i != n:
        raise Fail('REQUEST')
    return keys, items, sort_specs, top


# -------------------------------------------------------------------- CSV

def parse_csv(text):
    n = len(text)
    pos = 0
    records = []
    while pos < n:
        ch = text[pos]
        if ch == '\n':
            pos += 1
            continue
        if ch == '\r' and pos + 1 < n and text[pos + 1] == '\n':
            pos += 2
            continue
        fields = []
        while True:
            if pos < n and text[pos] == '"':
                parts = []
                i = pos + 1
                while True:
                    j = text.find('"', i)
                    if j < 0:
                        raise Fail('CSV')
                    parts.append(text[i:j])
                    if j + 1 < n and text[j + 1] == '"':
                        parts.append('"')
                        i = j + 2
                    else:
                        i = j + 1
                        break
                fields.append(''.join(parts))
                pos = i
                if pos >= n:
                    end = 'end'
                elif text[pos] == ',':
                    pos += 1
                    end = 'comma'
                elif text[pos] == '\n':
                    pos += 1
                    end = 'nl'
                elif text.startswith('\r\n', pos):
                    pos += 2
                    end = 'nl'
                else:
                    raise Fail('CSV')
            else:
                m = SPECIAL_RE.search(text, pos)
                if m is None:
                    e = n
                    term = ''
                else:
                    e = m.start()
                    term = text[e]
                fe = e
                if term == '\n' and e - 1 >= pos and text[e - 1] == '\r':
                    fe = e - 1
                fields.append(text[pos:fe])
                if term == ',':
                    pos = e + 1
                    end = 'comma'
                elif term == '\n':
                    pos = e + 1
                    end = 'nl'
                else:
                    pos = n
                    end = 'end'
            if end != 'comma':
                break
        records.append(fields)
    return records


# ---------------------------------------------------------- number format

def parse_number(s):
    """Value scaled by 1e8 as an int, or None if the text is not a number."""
    t = s.strip(' ')
    paren = len(t) >= 2 and t[0] == '(' and t[-1] == ')'
    neg = False
    if paren:
        t = t[1:-1]
        neg = True
    pct = t.endswith('%')
    if pct:
        t = t[:-1]
    if not paren and t[:1] in ('+', '-'):
        neg = t[0] == '-'
        t = t[1:]
    if NUM_RE.fullmatch(t) is None:
        return None
    ip, _, fp = t.partition('.')
    digits = ip.replace(',', '')
    if len(digits) > 15:
        return None
    m = int(digits + fp.ljust(6, '0'))
    v = m if pct else m * 100
    return -v if neg else v


def fmt_units(k, neg):
    """k is a count of 1e-4 units (k >= 0)."""
    ip, fp = divmod(k, 10000)
    s = str(ip)
    if fp:
        s += '.' + ('%04d' % fp).rstrip('0')
    if neg and k != 0:
        s = '-' + s
    return s


def fmt_frac(r):
    neg = r < 0
    a = -r if neg else r
    k = (2 * a.numerator * 10000 + a.denominator) // (2 * a.denominator)
    return fmt_units(k, neg)


def fmt_dev(v):
    """v is the exact variance (>= 0); prints sqrt(v) rounded to 4 decimals.

    k = floor(sqrt(v) * 1e4 + 1/2) is the largest m with (2m-1)^2 <= 4e8 * v.
    """
    x = (4 * SC * v.numerator) // v.denominator
    u = isqrt(x)
    return fmt_units((u + 1) // 2, False)


def esc(s):
    return (s.replace('\\', '\\\\').replace('\n', '\\n')
            .replace('\r', '\\r').replace('|', '\\|'))


# ------------------------------------------------------------------- main

def run(data):
    nl = data.find('\n')
    if nl < 0:
        line, rest = data, ''
    else:
        line, rest = data[:nl], data[nl + 1:]
    if line.endswith('\r'):
        line = line[:-1]
    keys, items, sort_specs, top = parse_request(line)

    records = parse_csv(rest)
    if not records:
        raise Fail('CSV')
    header = records[0]
    body = records[1:]

    hidx = {}
    for i, h in enumerate(header):
        hidx.setdefault(h.strip(' '), i)

    key_cols = []
    for k in keys:
        if k not in hidx:
            raise Fail('COLUMN')
        key_cols.append(hidx[k])
    kset = set(key_cols)

    res_items = []
    for it in items:
        if it[0] == 'count':
            res_items.append(('count',))
        elif it[0] == 'col':
            c = hidx.get(it[1])
            if c is None or c not in kset:
                raise Fail('COLUMN')
            res_items.append(('key', c))
        else:
            _, f, name, N = it
            c = hidx.get(name)
            if c is None:
                raise Fail('COLUMN')
            res_items.append(('fn', f, c, N))

    H = len(header)
    for rec in body:
        if len(rec) > H:
            raise Fail('FIELDS')
    rows = [rec if len(rec) == H else rec + [''] * (H - len(rec)) for rec in body]

    if key_cols:
        gmap = {}
        for ri, row in enumerate(rows):
            k = tuple([row[c] for c in key_cols])
            g = gmap.get(k)
            if g is None:
                gmap[k] = [ri]
            else:
                g.append(ri)
        groups = list(gmap.values())
    else:
        groups = [list(range(len(rows)))]

    numcache = {}

    def num_col(c):
        col = numcache.get(c)
        if col is None:
            col = [parse_number(row[c]) for row in rows]
            numcache[c] = col
        return col

    def value(item, idx):
        kind = item[0]
        if kind == 'count':
            return len(idx)
        if kind == 'key':
            return rows[idx[0]][item[1]]
        _, f, c, N = item
        if f == 'filled':
            return sum(1 for r in idx if rows[r][c] != '')
        if f == 'uniq':
            return len({rows[r][c] for r in idx} - {''})
        if f == 'first':
            for r in idx:
                t = rows[r][c]
                if t != '':
                    return t
            return None
        if f == 'last':
            for r in reversed(idx):
                t = rows[r][c]
                if t != '':
                    return t
            return None
        col = num_col(c)
        vals = [col[r] for r in idx if col[r] is not None]
        cnt = len(vals)
        if cnt == 0:
            return None
        if f == 'sum':
            return Fraction(sum(vals), SC)
        if f == 'mean':
            return Fraction(sum(vals), cnt * SC)
        if f == 'min':
            return Fraction(min(vals), SC)
        if f == 'max':
            return Fraction(max(vals), SC)
        if f == 'dev':
            if cnt < 2:
                return None
            s1 = sum(vals)
            s2 = sum(v * v for v in vals)
            return Fraction(cnt * s2 - s1 * s1, 10 ** 16 * cnt * (cnt - 1))
        vals.sort()
        if f == 'median':
            h = cnt // 2
            if cnt % 2:
                return Fraction(vals[h], SC)
            return Fraction(vals[h - 1] + vals[h], 2 * SC)
        # pN
        r = max(1, (N * cnt + 99) // 100)
        return Fraction(vals[r - 1], SC)

    def disp(item, v):
        kind = item[0]
        if kind == 'count':
            return str(v)
        if kind == 'key':
            return esc(v)
        f = item[1]
        if f in ('filled', 'uniq'):
            return str(v)
        if f in ('first', 'last'):
            return '-' if v is None else esc(v)
        if v is None:
            return '-'
        if f == 'dev':
            return fmt_dev(v)
        return fmt_frac(v)

    def is_text(item):
        return item[0] == 'key' or (item[0] == 'fn' and item[1] in ('first', 'last'))

    order = list(range(len(groups)))
    for ii, desc in reversed(sort_specs):
        item = res_items[ii]
        ph = '' if is_text(item) else 0
        vals = [value(item, g) for g in groups]
        if desc:
            order.sort(key=lambda g, v=vals, p=ph:
                       (v[g] is not None, v[g] if v[g] is not None else p),
                       reverse=True)
        else:
            order.sort(key=lambda g, v=vals, p=ph:
                       (v[g] is None, v[g] if v[g] is not None else p))
    if top is not None:
        order = order[:top]

    out = []
    for g in order:
        idx = groups[g]
        out.append('|'.join(disp(item, value(item, idx)) for item in res_items))
    return ''.join(line + '\n' for line in out)


def main():
    data = sys.stdin.buffer.read().decode('utf-8', 'replace')
    try:
        out = run(data)
    except Fail as e:
        out = 'ERROR ' + e.kind + '\n'
    sys.stdout.buffer.write(out.encode('utf-8', 'replace'))


if __name__ == '__main__':
    main()
