import re
import sys
from math import isqrt


class Fail(Exception):
    """Carries one of the error kinds from the task (REQUEST, CSV, COLUMN, FIELDS)."""

    def __init__(self, kind):
        super().__init__(kind)
        self.kind = kind


DENOM = 10 ** 8        # every number scaled by DENOM is an exact integer (max 6 decimals, then %)
KEY_SCALE = 10 ** 60   # floor(x * KEY_SCALE) keeps the order of exact rationals with denominators < 1e26
TOP_LIMIT = 10 ** 6
MISSING = ("-", None, True)

FUNCS = {"filled", "uniq", "sum", "mean", "min", "max", "median", "dev", "first", "last"}

NAME_RE = re.compile(r"[A-Za-z0-9_]+")
ITEM_FUNC_RE = re.compile(r"([A-Za-z0-9_]+)\(([A-Za-z0-9_]+)\)")
PFUNC_RE = re.compile(r"p(0|[1-9][0-9]*)")
SORT_RE = re.compile(r"-?[1-9][0-9]*")
TOP_RE = re.compile(r"[1-9][0-9]*")

_INT = r"(?:[0-9]{1,3}(?:,[0-9]{3})+|[0-9]+)"
SIGNED_NUM_RE = re.compile(r"([+-]?)(" + _INT + r")(?:\.([0-9]{1,6}))?(%?)")
PAREN_NUM_RE = re.compile(r"\((" + _INT + r")(?:\.([0-9]{1,6}))?(%?)\)")
SPECIAL_RE = re.compile(r"[,\n]")


# ---------------------------------------------------------------- request

def parse_names(s):
    names = s.split(",")
    for nm in names:
        if not NAME_RE.fullmatch(nm):
            raise Fail("REQUEST")
    return names


def parse_item(tok):
    if tok == "count":
        return ("count",)
    m = ITEM_FUNC_RE.fullmatch(tok)
    if m:
        fname, cname = m.group(1), m.group(2)
        if fname in FUNCS:
            return ("func", fname, cname, None)
        pm = PFUNC_RE.fullmatch(fname)
        if pm:
            digits = pm.group(1)
            if len(digits) > 3 or int(digits) > 100:
                raise Fail("REQUEST")
            return ("func", "p", cname, int(digits))
        raise Fail("REQUEST")
    if NAME_RE.fullmatch(tok):
        return ("plain", tok)
    raise Fail("REQUEST")


def parse_request(line):
    toks = line.split(" ")
    n = len(toks)
    i = 0
    key_names = []
    if i < n and toks[i] == "KEY":
        if i + 1 >= n:
            raise Fail("REQUEST")
        key_names = parse_names(toks[i + 1])
        i += 2
    if not (i < n and toks[i] == "SHOW") or i + 1 >= n:
        raise Fail("REQUEST")
    items = [parse_item(t) for t in toks[i + 1].split(",")]
    i += 2

    sort_specs = []
    if i < n and toks[i] == "SORT":
        if i + 1 >= n:
            raise Fail("REQUEST")
        for t in toks[i + 1].split(","):
            if not SORT_RE.fullmatch(t):
                raise Fail("REQUEST")
            digits = t.lstrip("-")
            if len(digits) > 9:
                raise Fail("REQUEST")
            k = int(digits)
            if k < 1 or k > len(items):
                raise Fail("REQUEST")
            sort_specs.append((k - 1, t.startswith("-")))
        i += 2

    top = None
    if i < n and toks[i] == "TOP":
        if i + 1 >= n:
            raise Fail("REQUEST")
        t = toks[i + 1]
        if not TOP_RE.fullmatch(t) or len(t) > 7:
            raise Fail("REQUEST")
        top = int(t)
        if top > TOP_LIMIT:
            raise Fail("REQUEST")
        i += 2

    if i != n:
        raise Fail("REQUEST")
    return key_names, items, sort_specs, top


# ---------------------------------------------------------------- CSV

def parse_csv(text):
    records = []
    n = len(text)
    pos = 0
    while pos < n:
        ch = text[pos]
        if ch == "\n":                      # empty record: skip
            pos += 1
            continue
        if ch == "\r" and text.startswith("\n", pos + 1):
            pos += 2
            continue
        fields = []
        while True:
            if pos < n and text[pos] == '"':
                parts = []
                p = pos + 1
                while True:
                    q = text.find('"', p)
                    if q < 0:
                        raise Fail("CSV")
                    parts.append(text[p:q])
                    if text.startswith('"', q + 1):
                        parts.append('"')
                        p = q + 2
                    else:
                        pos = q + 1
                        break
                fields.append("".join(parts))
                if pos >= n:
                    records.append(fields)
                    break
                ch = text[pos]
                if ch == ",":
                    pos += 1
                    continue
                if ch == "\n":
                    pos += 1
                    records.append(fields)
                    break
                if ch == "\r" and text.startswith("\n", pos + 1):
                    pos += 2
                    records.append(fields)
                    break
                raise Fail("CSV")
            m = SPECIAL_RE.search(text, pos)
            end = m.start() if m else n
            field = text[pos:end]
            if end < n and text[end] == "\n" and field.endswith("\r"):
                field = field[:-1]
            fields.append(field)
            if end >= n:
                pos = n
                records.append(fields)
                break
            pos = end + 1
            if text[end] == ",":
                continue
            records.append(fields)
            break
    return records


# ---------------------------------------------------------------- values

def parse_number(text):
    """Return the exact value times 1e8 as an int, or None if the text is not a number."""
    s = text.strip(" ")
    if not s:
        return None
    m = SIGNED_NUM_RE.fullmatch(s)
    if m:
        sign, ip, fp, pct = m.groups()
        negative = sign == "-"
    else:
        m = PAREN_NUM_RE.fullmatch(s)
        if not m:
            return None
        ip, fp, pct = m.groups()
        negative = True
    digits = ip.replace(",", "")
    if len(digits) > 15:
        return None
    frac = (fp or "").ljust(6, "0")
    r = int(digits) * 1000000 + int(frac)   # value * 1e6
    v = r if pct else r * 100               # value * 1e8 (percent divides by 100)
    return -v if negative else v


def escape(t):
    if "\\" in t or "\n" in t or "\r" in t or "|" in t:
        t = (t.replace("\\", "\\\\").replace("\n", "\\n")
             .replace("\r", "\\r").replace("|", "\\|"))
    return t


def format4(n4, negative):
    """n4 is the value times 1e4, already rounded; print it without useless zeros."""
    ip, fp = divmod(n4, 10000)
    text = str(ip)
    if fp:
        text += "." + ("%04d" % fp).rstrip("0")
    if negative and n4:
        text = "-" + text
    return text


def format_rat(num, den):
    negative = num < 0
    a = -num if negative else num
    n4 = (2 * a * 10000 + den) // (2 * den)   # round half away from zero
    return format4(n4, negative)


def rat(num, den):
    """Result for the exact value num/den (den > 0): text, sort key, missing flag."""
    return format_rat(num, den), (num * KEY_SCALE) // den, False


def numeric_result(fname, n_arg, vals):
    m = len(vals)
    if fname == "sum":
        if m == 0:
            return MISSING
        return rat(sum(vals), DENOM)
    if fname == "mean":
        if m == 0:
            return MISSING
        return rat(sum(vals), m * DENOM)
    if fname == "min":
        if m == 0:
            return MISSING
        return rat(min(vals), DENOM)
    if fname == "max":
        if m == 0:
            return MISSING
        return rat(max(vals), DENOM)
    if fname == "median":
        if m == 0:
            return MISSING
        sv = sorted(vals)
        h = m // 2
        if m % 2 == 1:
            return rat(sv[h], DENOM)
        return rat(sv[h - 1] + sv[h], 2 * DENOM)
    if fname == "p":
        if m == 0:
            return MISSING
        sv = sorted(vals)
        r = max(1, (n_arg * m + 99) // 100)
        return rat(sv[r - 1], DENOM)
    if fname == "dev":
        if m < 2:
            return MISSING
        s1 = sum(vals)
        s2 = sum(v * v for v in vals)
        # exact variance = (m*s2 - s1^2) / (m*(m-1)*DENOM^2)
        num = m * s2 - s1 * s1
        den = m * (m - 1) * DENOM * DENOM
        # dev = sqrt(num/den); with u = 4e8*num/den and J = isqrt(floor(u)),
        # round(dev * 1e4) = (J + 1) // 2 exactly (half away from zero, dev >= 0).
        root_floor = isqrt((4 * DENOM * num) // den)
        mr = (root_floor + 1) // 2
        return format4(mr, False), (num * KEY_SCALE) // den, False
    raise Fail("REQUEST")


def evaluate(item, members, rows, numeric_column, numvals):
    kind = item[0]
    if kind == "count":
        n = len(members)
        return str(n), n, False
    if kind == "key":
        text = rows[members[0]][item[1]]
        return escape(text), text, False
    _, fname, c, n_arg = item
    if fname == "filled":
        cnt = 0
        for r in members:
            if rows[r][c]:
                cnt += 1
        return str(cnt), cnt, False
    if fname == "uniq":
        seen = {rows[r][c] for r in members}
        seen.discard("")
        return str(len(seen)), len(seen), False
    if fname == "first":
        for r in members:
            v = rows[r][c]
            if v:
                return escape(v), v, False
        return MISSING
    if fname == "last":
        for r in reversed(members):
            v = rows[r][c]
            if v:
                return escape(v), v, False
        return MISSING
    vals = numvals.get(c)
    if vals is None:
        col = numeric_column(c)
        vals = [col[r] for r in members]
        vals = [v for v in vals if v is not None]
        numvals[c] = vals
    return numeric_result(fname, n_arg, vals)


# ---------------------------------------------------------------- main logic

def run(data):
    nl = data.find("\n")
    if nl < 0:
        request_line, body = data, ""
    else:
        request_line, body = data[:nl], data[nl + 1:]
    if request_line.endswith("\r"):
        request_line = request_line[:-1]

    key_names, items, sort_specs, top = parse_request(request_line)

    records = parse_csv(body)
    if not records:
        raise Fail("CSV")
    header = records[0]
    ncols = len(header)
    colmap = {}
    for i, h in enumerate(header):
        colmap.setdefault(h.strip(" "), i)

    key_set = set(key_names)
    key_cols = []
    for name in key_names:
        if name not in colmap:
            raise Fail("COLUMN")
        key_cols.append(colmap[name])

    resolved = []
    for item in items:
        if item[0] == "count":
            resolved.append(("count",))
        elif item[0] == "plain":
            if item[1] not in key_set:
                raise Fail("COLUMN")
            resolved.append(("key", colmap[item[1]]))
        else:
            _, fname, cname, n_arg = item
            if cname not in colmap:
                raise Fail("COLUMN")
            resolved.append(("func", fname, colmap[cname], n_arg))

    body_records = records[1:]
    for rec in body_records:
        if len(rec) > ncols:
            raise Fail("FIELDS")
    rows = [rec if len(rec) == ncols else rec + [""] * (ncols - len(rec))
            for rec in body_records]

    num_cache = {}

    def numeric_column(c):
        col = num_cache.get(c)
        if col is None:
            col = [parse_number(row[c]) for row in rows]
            num_cache[c] = col
        return col

    if key_cols:
        index = {}
        groups = []
        for ri, row in enumerate(rows):
            k = tuple([row[c] for c in key_cols])
            g = index.get(k)
            if g is None:
                index[k] = len(groups)
                groups.append([ri])
            else:
                groups[g].append(ri)
    else:
        groups = [list(range(len(rows)))]

    evaluated = []
    for members in groups:
        numvals = {}
        cells = [evaluate(item, members, rows, numeric_column, numvals)
                 for item in resolved]
        evaluated.append(([c[0] for c in cells],
                          [c[1] for c in cells],
                          [c[2] for c in cells]))

    # Stable multi-key sort: apply keys from the last to the first.
    for idx, desc in reversed(sort_specs):
        present = [g for g in evaluated if not g[2][idx]]
        absent = [g for g in evaluated if g[2][idx]]
        present.sort(key=lambda g, i=idx: g[1][i], reverse=desc)
        evaluated = present + absent

    if top is not None:
        evaluated = evaluated[:top]

    return "".join("|".join(g[0]) + "\n" for g in evaluated)


def main():
    data = sys.stdin.buffer.read().decode("utf-8", errors="surrogateescape")
    try:
        out = run(data)
    except Fail as exc:
        out = "ERROR " + exc.kind + "\n"
    sys.stdout.buffer.write(out.encode("utf-8", errors="surrogateescape"))
    sys.stdout.flush()


if __name__ == "__main__":
    main()
