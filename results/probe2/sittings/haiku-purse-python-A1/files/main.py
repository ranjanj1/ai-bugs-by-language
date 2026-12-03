import re
import sys

try:
    sys.set_int_max_str_digits(0)
except AttributeError:
    pass

# ---------------------------------------------------------------------------
# Syntax patterns (ASCII only; fullmatch is used everywhere)
# ---------------------------------------------------------------------------
NAME_RE = re.compile(r"[A-Za-z0-9]{1,12}")
CODE_RE = re.compile(r"[A-Z]{3}")
DIGITS_RE = re.compile(r"[0-8]")
AMT_RE = re.compile(r"[0-9]+(?:\.[0-9]+)?")
RATE_RE = re.compile(r"[0-9]+(?:\.[0-9]{1,20})?")
PCT_RE = re.compile(r"-?[0-9]+(?:\.[0-9]{1,10})?")
WEIGHT_RE = re.compile(r"[0-9]{1,12}")

SYNTAX = "ERR SYNTAX"
EXISTS = "ERR EXISTS"
UNKNOWN = "ERR UNKNOWN"
CURRENCY = "ERR CURRENCY"
NORATE = "ERR NORATE"
AMOUNT = "ERR AMOUNT"
WEIGHT = "ERR WEIGHT"
FUNDS = "ERR FUNDS"
OK = "OK"

# ---------------------------------------------------------------------------
# State
#   currencies: code -> number of decimals
#   accounts:   name -> (currency code, limit in smallest units, balance in smallest units)
#   rates:      (from code, to code) -> (n, k) meaning value n / 10**k
# Undo journal: entries (dict, key, old value or MISSING), recorded only
# while a transaction is open. marks holds the journal length at each BEGIN.
# ---------------------------------------------------------------------------
MISSING = object()
currencies = {}
accounts = {}
rates = {}
journal = []
marks = []


def setd(d, k, v):
    if marks:
        journal.append((d, k, d.get(k, MISSING)))
    d[k] = v


def undo_to(m):
    while len(journal) > m:
        d, k, old = journal.pop()
        if old is MISSING:
            d.pop(k, None)
        else:
            d[k] = old


# ---------------------------------------------------------------------------
# Number helpers (all exact, integer based)
# ---------------------------------------------------------------------------
def valid_amount(s, d):
    """s matches AMT_RE. Valid if at most d decimals remain after dropping trailing zeros."""
    _, _, f = s.partition(".")
    return len(f.rstrip("0")) <= d


def to_units(s, d):
    """Amount string (valid for d decimals) -> integer count of smallest units."""
    i, _, f = s.partition(".")
    f = (f + "0" * d)[:d]
    u = int(i) * 10 ** d
    if f:
        u += int(f)
    return u


def parse_dec(s):
    """Signed decimal string -> (n, k) with value n / 10**k."""
    neg = s.startswith("-")
    body = s[1:] if neg else s
    i, _, f = body.partition(".")
    n = int(i + f)
    return (-n if neg else n), len(f)


def rdiv(p, q):
    """Integer p / q (q > 0) rounded to nearest, ties to even."""
    n, r = divmod(p, q)
    t = 2 * r
    if t > q:
        return n + 1
    if t < q:
        return n
    return n if n % 2 == 0 else n + 1


def fmt(u, d):
    neg = u < 0
    s = str(abs(u))
    if d > 0:
        s = s.rjust(d + 1, "0")
        s = s[:-d] + "." + s[-d:]
    return ("-" if neg else "") + s


# ---------------------------------------------------------------------------
# Commands. Each validates everything first, then mutates.
# ---------------------------------------------------------------------------
def cmd_CUR(f):
    if len(f) != 3:
        return SYNTAX
    code, dg = f[1], f[2]
    if not CODE_RE.fullmatch(code) or not DIGITS_RE.fullmatch(dg):
        return SYNTAX
    if code in currencies:
        return EXISTS
    setd(currencies, code, int(dg))
    return OK


def cmd_ACC(f):
    if len(f) not in (3, 4):
        return SYNTAX
    name, code = f[1], f[2]
    lim = f[3] if len(f) == 4 else None
    if not NAME_RE.fullmatch(name) or not CODE_RE.fullmatch(code):
        return SYNTAX
    if lim is not None and not AMT_RE.fullmatch(lim):
        return SYNTAX
    if name in accounts:
        return EXISTS
    if code not in currencies:
        return UNKNOWN
    d = currencies[code]
    limit = 0
    if lim is not None:
        if not valid_amount(lim, d):
            return AMOUNT
        limit = to_units(lim, d)
    setd(accounts, name, (code, limit, 0))
    return OK


def cmd_RATE(f):
    if len(f) != 4:
        return SYNTAX
    a, b, r = f[1], f[2], f[3]
    if not (CODE_RE.fullmatch(a) and CODE_RE.fullmatch(b) and RATE_RE.fullmatch(r)):
        return SYNTAX
    n, k = parse_dec(r)
    if n == 0:
        return SYNTAX
    if a not in currencies or b not in currencies:
        return UNKNOWN
    setd(rates, (a, b), (n, k))
    return OK


def _cash(f, withdraw):
    if len(f) != 3:
        return SYNTAX
    name, amt = f[1], f[2]
    if not NAME_RE.fullmatch(name) or not AMT_RE.fullmatch(amt):
        return SYNTAX
    if name not in accounts:
        return UNKNOWN
    code, limit, bal = accounts[name]
    d = currencies[code]
    if not valid_amount(amt, d):
        return AMOUNT
    u = to_units(amt, d)
    if u == 0:
        return AMOUNT
    if withdraw:
        nb = bal - u
        if nb < -limit:
            return FUNDS
    else:
        nb = bal + u
    setd(accounts, name, (code, limit, nb))
    return OK


def cmd_DEP(f):
    return _cash(f, False)


def cmd_WD(f):
    return _cash(f, True)


def cmd_XFER(f):
    if len(f) != 4:
        return SYNTAX
    a, b, amt = f[1], f[2], f[3]
    if not (NAME_RE.fullmatch(a) and NAME_RE.fullmatch(b) and AMT_RE.fullmatch(amt)):
        return SYNTAX
    if a not in accounts or b not in accounts:
        return UNKNOWN
    ca, la, ba = accounts[a]
    cb, _, _ = accounts[b]
    da = currencies[ca]
    db = currencies[cb]
    mode = None
    rate = None
    if ca != cb:
        if (ca, cb) in rates:
            mode, rate = "mul", rates[(ca, cb)]
        elif (cb, ca) in rates:
            mode, rate = "div", rates[(cb, ca)]
        else:
            return NORATE
    if not valid_amount(amt, da):
        return AMOUNT
    u = to_units(amt, da)
    if u == 0:
        return AMOUNT
    if ba - u < -la:
        return FUNDS
    if ca == cb:
        recv = u
    else:
        n, k = rate
        if mode == "mul":
            # 1 unit of ca = n/10**k units of cb
            recv = rdiv(u * n * 10 ** db, 10 ** (da + k))
        else:
            # 1 unit of cb = n/10**k units of ca
            recv = rdiv(u * 10 ** (k + db), 10 ** da * n)
    setd(accounts, a, (ca, la, ba - u))
    cb2, lb2, bb2 = accounts[b]
    setd(accounts, b, (cb2, lb2, bb2 + recv))
    return OK


def cmd_SPLIT(f):
    if len(f) < 4:
        return SYNTAX
    a, amt = f[1], f[2]
    if not NAME_RE.fullmatch(a) or not AMT_RE.fullmatch(amt):
        return SYNTAX
    targets = []
    for tok in f[3:]:
        parts = tok.split(":")
        if len(parts) != 2:
            return SYNTAX
        nm, w = parts
        if not NAME_RE.fullmatch(nm) or not WEIGHT_RE.fullmatch(w):
            return SYNTAX
        targets.append((nm, int(w)))
    if a not in accounts or any(nm not in accounts for nm, _ in targets):
        return UNKNOWN
    ca, la, ba = accounts[a]
    for nm, _ in targets:
        if accounts[nm][0] != ca:
            return CURRENCY
    d = currencies[ca]
    if not valid_amount(amt, d):
        return AMOUNT
    t = to_units(amt, d)
    if t == 0:
        return AMOUNT
    total_w = sum(w for _, w in targets)
    if total_w == 0:
        return WEIGHT
    if ba - t < -la:
        return FUNDS
    floors = []
    rems = []
    for _, w in targets:
        p = t * w
        floors.append(p // total_w)
        rems.append(p % total_w)
    left = t - sum(floors)
    shares = list(floors)
    order = sorted(range(len(targets)), key=lambda i: (-rems[i], i))
    for i in order[:left]:
        shares[i] += 1
    setd(accounts, a, (ca, la, ba - t))
    for (nm, _), s in zip(targets, shares):
        c, l, bal = accounts[nm]
        setd(accounts, nm, (c, l, bal + s))
    return OK


def cmd_INT(f):
    if len(f) != 3:
        return SYNTAX
    name, p = f[1], f[2]
    if not NAME_RE.fullmatch(name) or not PCT_RE.fullmatch(p):
        return SYNTAX
    if name not in accounts:
        return UNKNOWN
    code, limit, bal = accounts[name]
    n, k = parse_dec(p)
    interest = rdiv(bal * n, 100 * 10 ** k)
    setd(accounts, name, (code, limit, bal + interest))
    return OK


def cmd_BAL(f):
    if len(f) != 2:
        return SYNTAX
    name = f[1]
    if not NAME_RE.fullmatch(name):
        return SYNTAX
    if name not in accounts:
        return UNKNOWN
    code, _, bal = accounts[name]
    return fmt(bal, currencies[code])


def cmd_TOTAL(f):
    if len(f) != 2:
        return SYNTAX
    code = f[1]
    if not CODE_RE.fullmatch(code):
        return SYNTAX
    if code not in currencies:
        return UNKNOWN
    total = 0
    for c, _, bal in accounts.values():
        if c == code:
            total += bal
    return fmt(total, currencies[code])


def cmd_BEGIN(f):
    if len(f) != 1:
        return SYNTAX
    marks.append(len(journal))
    return OK


def cmd_ROLLBACK(f):
    if len(f) != 1:
        return SYNTAX
    if not marks:
        return UNKNOWN
    undo_to(marks.pop())
    if not marks:
        journal.clear()
    return OK


def cmd_COMMIT(f):
    if len(f) != 1:
        return SYNTAX
    if not marks:
        return UNKNOWN
    marks.pop()
    if not marks:
        journal.clear()
    return OK


HANDLERS = {
    "CUR": cmd_CUR,
    "ACC": cmd_ACC,
    "RATE": cmd_RATE,
    "DEP": cmd_DEP,
    "WD": cmd_WD,
    "XFER": cmd_XFER,
    "SPLIT": cmd_SPLIT,
    "INT": cmd_INT,
    "BAL": cmd_BAL,
    "TOTAL": cmd_TOTAL,
    "BEGIN": cmd_BEGIN,
    "ROLLBACK": cmd_ROLLBACK,
    "COMMIT": cmd_COMMIT,
}


def dispatch(f):
    h = HANDLERS.get(f[0])
    if h is None:
        return SYNTAX
    return h(f)


def main():
    raw = sys.stdin.buffer.read().decode("latin-1")
    lines = raw.split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    out = []
    for line in lines:
        if line.endswith("\r"):
            line = line[:-1]
        out.append(dispatch(line.split(" ")))
    if out:
        sys.stdout.write("\n".join(out) + "\n")


main()
