import re
import sys
from fractions import Fraction

NAME_RE = re.compile(r"[A-Za-z0-9]{1,12}")
CODE_RE = re.compile(r"[A-Z]{3}")
AMT_RE = re.compile(r"[0-9]+(?:\.[0-9]+)?")
SGN_DEC_RE = re.compile(r"-?[0-9]+(?:\.[0-9]+)?")
WEIGHT_RE = re.compile(r"[0-9]{1,12}")

# State. Amounts are integers in the smallest unit of their currency.
cur = {}   # code -> number of decimals
acc = {}   # name -> [currency code, limit (units, >= 0), balance (units)]
rate = {}  # (from, to) -> Fraction: one unit of from = rate units of to
txn = []   # stack of snapshots, one per open BEGIN


def snapshot():
    return (dict(cur), {k: list(v) for k, v in acc.items()}, dict(rate))


def restore(snap):
    global cur, acc, rate
    cur, acc, rate = snap


def is_name(s):
    return NAME_RE.fullmatch(s) is not None


def is_code(s):
    return CODE_RE.fullmatch(s) is not None


def is_amt(s):
    return AMT_RE.fullmatch(s) is not None


def frac_digits(s):
    return len(s.partition(".")[2])


def units(s, d):
    """Amount string (already SYNTAX-checked) to integer units of a currency
    with d decimals. Returns None if the amount is not valid for it."""
    ip, _, fp = s.partition(".")
    fp = fp.rstrip("0")
    if len(fp) > d:
        return None
    return int(ip + fp + "0" * (d - len(fp)))


def to_frac(s):
    """Unsigned decimal string to an exact Fraction."""
    ip, _, fp = s.partition(".")
    return Fraction(int(ip + fp), 10 ** len(fp))


def rnd(fr):
    """Round a Fraction to an integer, ties to even."""
    n, d = fr.numerator, fr.denominator
    f = n // d
    rem = n - f * d
    if 2 * rem > d or (2 * rem == d and f % 2 == 1):
        f += 1
    return f


def fmt(u, d):
    sign = "-" if u < 0 else ""
    a = str(abs(u))
    if d == 0:
        return sign + a
    s = a.rjust(d + 1, "0")
    return sign + s[:-d] + "." + s[-d:]


def convert(u, ca, cb):
    """Convert u units of currency ca into units of currency cb (ca != cb).
    Caller has checked that a rate exists in one direction."""
    da, db = cur[ca], cur[cb]
    if (ca, cb) in rate:
        val = Fraction(u) * rate[(ca, cb)] * 10 ** db / 10 ** da
    else:
        val = Fraction(u) * 10 ** db / (10 ** da * rate[(cb, ca)])
    return rnd(val)


def cmd_CUR(f):
    if len(f) != 3 or not is_code(f[1]) or len(f[2]) != 1 or f[2] not in "012345678":
        return "ERR SYNTAX"
    if f[1] in cur:
        return "ERR EXISTS"
    cur[f[1]] = int(f[2])
    return "OK"


def cmd_ACC(f):
    if len(f) not in (3, 4):
        return "ERR SYNTAX"
    name, code = f[1], f[2]
    if not is_name(name) or not is_code(code):
        return "ERR SYNTAX"
    if len(f) == 4 and not is_amt(f[3]):
        return "ERR SYNTAX"
    if name in acc:
        return "ERR EXISTS"
    if code not in cur:
        return "ERR UNKNOWN"
    limit = 0
    if len(f) == 4:
        limit = units(f[3], cur[code])
        if limit is None:
            return "ERR AMOUNT"
    acc[name] = [code, limit, 0]
    return "OK"


def cmd_RATE(f):
    if len(f) != 4 or not is_code(f[1]) or not is_code(f[2]) or not is_amt(f[3]):
        return "ERR SYNTAX"
    if frac_digits(f[3]) > 20:
        return "ERR SYNTAX"
    r = to_frac(f[3])
    if r == 0:
        return "ERR SYNTAX"
    if f[1] not in cur or f[2] not in cur:
        return "ERR UNKNOWN"
    rate[(f[1], f[2])] = r
    return "OK"


def cmd_DEP(f):
    if len(f) != 3 or not is_name(f[1]) or not is_amt(f[2]):
        return "ERR SYNTAX"
    if f[1] not in acc:
        return "ERR UNKNOWN"
    a = acc[f[1]]
    u = units(f[2], cur[a[0]])
    if u is None or u == 0:
        return "ERR AMOUNT"
    a[2] += u
    return "OK"


def cmd_WD(f):
    if len(f) != 3 or not is_name(f[1]) or not is_amt(f[2]):
        return "ERR SYNTAX"
    if f[1] not in acc:
        return "ERR UNKNOWN"
    a = acc[f[1]]
    u = units(f[2], cur[a[0]])
    if u is None or u == 0:
        return "ERR AMOUNT"
    if a[2] - u < -a[1]:
        return "ERR FUNDS"
    a[2] -= u
    return "OK"


def cmd_XFER(f):
    if len(f) != 4 or not is_name(f[1]) or not is_name(f[2]) or not is_amt(f[3]):
        return "ERR SYNTAX"
    if f[1] not in acc or f[2] not in acc:
        return "ERR UNKNOWN"
    src, dst = acc[f[1]], acc[f[2]]
    ca, cb = src[0], dst[0]
    if ca != cb and (ca, cb) not in rate and (cb, ca) not in rate:
        return "ERR NORATE"
    u = units(f[3], cur[ca])
    if u is None or u == 0:
        return "ERR AMOUNT"
    if src[2] - u < -src[1]:
        return "ERR FUNDS"
    conv = u if ca == cb else convert(u, ca, cb)
    src[2] -= u
    dst[2] += conv
    return "OK"


def cmd_SPLIT(f):
    if len(f) < 4 or not is_name(f[1]) or not is_amt(f[2]):
        return "ERR SYNTAX"
    entries = []
    for pair in f[3:]:
        p = pair.split(":")
        if len(p) != 2 or not is_name(p[0]) or not WEIGHT_RE.fullmatch(p[1]):
            return "ERR SYNTAX"
        entries.append((p[0], int(p[1])))
    if f[1] not in acc or any(name not in acc for name, _ in entries):
        return "ERR UNKNOWN"
    src = acc[f[1]]
    ca = src[0]
    if any(acc[name][0] != ca for name, _ in entries):
        return "ERR CURRENCY"
    u = units(f[2], cur[ca])
    if u is None or u == 0:
        return "ERR AMOUNT"
    total_w = sum(w for _, w in entries)
    if total_w == 0:
        return "ERR WEIGHT"
    if src[2] - u < -src[1]:
        return "ERR FUNDS"
    shares = [u * w // total_w for _, w in entries]
    fracs = [u * w % total_w for _, w in entries]
    left = u - sum(shares)
    order = sorted(range(len(entries)), key=lambda i: (-fracs[i], i))
    for i in order[:left]:
        shares[i] += 1
    src[2] -= u
    for (name, _), s in zip(entries, shares):
        acc[name][2] += s
    return "OK"


def cmd_INT(f):
    if len(f) != 3 or not is_name(f[1]) or not SGN_DEC_RE.fullmatch(f[2]):
        return "ERR SYNTAX"
    body = f[2][1:] if f[2].startswith("-") else f[2]
    if frac_digits(body) > 10:
        return "ERR SYNTAX"
    if f[1] not in acc:
        return "ERR UNKNOWN"
    p = to_frac(body)
    if f[2].startswith("-"):
        p = -p
    a = acc[f[1]]
    a[2] += rnd(Fraction(a[2]) * p / 100)
    return "OK"


def cmd_BAL(f):
    if len(f) != 2 or not is_name(f[1]):
        return "ERR SYNTAX"
    if f[1] not in acc:
        return "ERR UNKNOWN"
    a = acc[f[1]]
    return fmt(a[2], cur[a[0]])


def cmd_TOTAL(f):
    if len(f) != 2 or not is_code(f[1]):
        return "ERR SYNTAX"
    if f[1] not in cur:
        return "ERR UNKNOWN"
    total = sum(a[2] for a in acc.values() if a[0] == f[1])
    return fmt(total, cur[f[1]])


def cmd_BEGIN(f):
    if len(f) != 1:
        return "ERR SYNTAX"
    txn.append(snapshot())
    return "OK"


def cmd_COMMIT(f):
    if len(f) != 1:
        return "ERR SYNTAX"
    if not txn:
        return "ERR UNKNOWN"
    txn.pop()
    return "OK"


def cmd_ROLLBACK(f):
    if len(f) != 1:
        return "ERR SYNTAX"
    if not txn:
        return "ERR UNKNOWN"
    restore(txn.pop())
    return "OK"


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
    "COMMIT": cmd_COMMIT,
    "ROLLBACK": cmd_ROLLBACK,
}


def handle(line):
    f = line.split(" ")
    h = HANDLERS.get(f[0])
    if h is None:
        return "ERR SYNTAX"
    return h(f)


def main():
    data = sys.stdin.buffer.read().decode("latin-1")
    lines = data.split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    out = []
    for line in lines:
        if line.endswith("\r"):
            line = line[:-1]
        out.append(handle(line))
    if out:
        sys.stdout.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
