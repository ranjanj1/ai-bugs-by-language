"""Loan payment plans.

Reads loan blocks from standard input and prints the payment plan of each
loan. Arithmetic is exact (Fraction); money is rounded to cents, half away
from zero, only where the task says so.
"""

import math
import re
import sys
from bisect import bisect_right
from fractions import Fraction

HALF = Fraction(1, 2)
ZERO = Fraction(0)


# ---------------------------------------------------------------- dates

def is_leap(y):
    return y % 4 == 0 and (y % 100 != 0 or y % 400 == 0)


def year_len(y):
    return 366 if is_leap(y) else 365


def month_len(y, m):
    if m == 2:
        return 29 if is_leap(y) else 28
    if m in (4, 6, 9, 11):
        return 30
    return 31


def parse_date(text):
    y, m, d = text.split("-")
    return (int(y), int(m), int(d))


def fmt_date(d):
    return "%04d-%02d-%02d" % d


def day_number(d):
    """Consecutive day number of a date (proleptic Gregorian calendar)."""
    y, m, dd = d
    if m <= 2:
        y -= 1
    era = y // 400
    yoe = y - era * 400
    mp = (m + 9) % 12
    doy = (153 * mp + 2) // 5 + dd - 1
    doe = yoe * 365 + yoe // 4 - yoe // 100 + doy
    return era * 146097 + doe


def due_date(start, i, every, eom):
    """Due date of payment i: i*every months after start."""
    y, m, d = start
    idx = y * 12 + (m - 1) + i * every
    ny, nm = idx // 12, idx % 12 + 1
    if eom and d == month_len(y, m):
        nd = month_len(ny, nm)
    else:
        nd = min(d, month_len(ny, nm))
    return (ny, nm, nd)


# ------------------------------------------------------- year fractions

def days_30_360(a, b):
    d1 = 30 if a[2] == 31 else a[2]
    d2 = 30 if (b[2] == 31 and d1 == 30) else b[2]
    return 360 * (b[0] - a[0]) + 30 * (b[1] - a[1]) + (d2 - d1)


def act_act_position(d):
    """Cumulative ACT/ACT weight from year 1 up to d (each full year is 1)."""
    y = d[0]
    return (y - 1) + Fraction(day_number(d) - day_number((y, 1, 1)), year_len(y))


def year_fraction(basis, a, b):
    if basis == "30/360":
        return Fraction(days_30_360(a, b), 360)
    real = day_number(b) - day_number(a)
    if basis == "ACT/360":
        return Fraction(real, 360)
    if basis == "ACT/365":
        return Fraction(real, 365)
    return act_act_position(b) - act_act_position(a)


# ---------------------------------------------------------------- money

def rnd(x):
    """Round to cents, half away from zero. Returns a Fraction."""
    c = x * 100
    if c >= 0:
        n = math.floor(c + HALF)
    else:
        n = -math.floor(-c + HALF)
    return Fraction(n, 100)


def fmt(x):
    n = int(rnd(x) * 100)
    sign = "-" if n < 0 else ""
    n = abs(n)
    return "%s%d.%02d" % (sign, n // 100, n % 100)


# -------------------------------------------------------------- parsing

LOAN_RE = re.compile(r"\s*\S+\s+(.*\S)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s*$")


def new_loan(line):
    m = LOAN_RE.match(line)
    if m:
        name, amount, start, rate, basis = m.groups()
    else:
        tok = line.split()
        name, amount, start, rate, basis = tok[1], tok[2], tok[3], tok[4], tok[5]
    return {
        "name": name,
        "amount": Fraction(amount),
        "start": parse_date(start),
        "rate": Fraction(rate) / 100,
        "basis": basis.upper(),
        "term": 0,
        "every": 1,
        "eom": False,
        "method": "bullet",
        "level": ZERO,
        "skips": set(),
        "rates": {},
        "extras": [],
        "fee": ZERO,
        "roundup": None,
        "stop": None,
    }


def apply_option(loan, tok, key):
    if key == "TERM":
        loan["term"] = int(tok[1])
    elif key == "EVERY":
        loan["every"] = int(tok[1])
    elif key == "EOM":
        loan["eom"] = True
    elif key == "METHOD":
        loan["method"] = tok[1].lower()
        if loan["method"] == "level":
            loan["level"] = Fraction(tok[2])
    elif key == "SKIP":
        loan["skips"].update(int(x) for x in tok[1:])
    elif key == "RATE":
        loan["rates"][parse_date(tok[1])] = Fraction(tok[2]) / 100
    elif key == "EXTRA":
        loan["extras"].append((parse_date(tok[1]), Fraction(tok[2])))
    elif key == "FEE":
        loan["fee"] = Fraction(tok[1])
    elif key == "ROUNDUP":
        loan["roundup"] = Fraction(tok[1])
    elif key == "STOP":
        loan["stop"] = int(tok[1])


def parse_input(text):
    loans = []
    cur = None
    for raw in text.splitlines():
        line = raw.strip()
        if not line:
            continue
        tok = line.split()
        key = tok[0].upper()
        if key == "LOAN":
            if cur is not None:
                loans.append(cur)
            cur = new_loan(line)
            continue
        if cur is None:
            continue
        if key == "END":
            loans.append(cur)
            cur = None
        else:
            apply_option(cur, tok, key)
    if cur is not None:
        loans.append(cur)
    return loans


# ----------------------------------------------------------- simulation

def simulate(loan):
    name = loan["name"]
    start = loan["start"]
    basis = loan["basis"]
    r0 = loan["rate"]
    term = loan["term"]
    every = loan["every"]
    eom = loan["eom"]
    method = loan["method"]
    level = loan["level"]
    skips = loan["skips"]
    fee = loan["fee"]
    roundup = loan["roundup"]
    stop = loan["stop"]

    extras_by_date = {}
    for d, amt in loan["extras"]:
        extras_by_date.setdefault(d, []).append(amt)

    rate_dates = sorted(loan["rates"])
    rate_vals = [loan["rates"][d] for d in rate_dates]
    change_dates = set(rate_dates) | set(extras_by_date)

    def rate_at(t):
        idx = bisect_right(rate_dates, t)
        return rate_vals[idx - 1] if idx else r0

    def accrue(d1, d2, bal):
        """Interest on [d1, d2) with balance changes (extras) and rate changes.

        Returns (exact interest, balance at d2 before the d2 payment,
        extras really taken inside the period).
        """
        acc = ZERO
        taken = ZERO
        seg = d1
        bounds = sorted(d for d in change_dates if d1 < d < d2)
        for b in bounds + [d2]:
            if bal:
                acc += bal * rate_at(seg) * year_fraction(basis, seg, b)
            seg = b
            if b != d2:
                for amt in extras_by_date.get(b, []):
                    t = min(amt, bal)
                    bal -= t
                    taken += t
        return acc, bal, taken

    out = [name]
    bal = loan["amount"]
    taken_total = ZERO
    pay_total = ZERO
    int_total = ZERO

    # Extras on the start date act before the first interest is counted.
    for amt in extras_by_date.get(start, []):
        t = min(amt, bal)
        bal -= t
        taken_total += t

    equal_q = rnd(loan["amount"] / term) if (method == "equal" and term > 0) else ZERO

    prev = start
    last_due = None
    for i in range(1, term + 1):
        due = due_date(start, i, every, eom)
        acc, bal, taken = accrue(prev, due, bal)
        taken_total += taken
        interest = rnd(acc)

        if bal == 0 and interest == 0:
            break

        is_last = i == term
        if i in skips and not is_last:
            bal = bal + interest
            out.append("%d %s %s SKIPPED %s" % (i, fmt_date(due), fmt(interest), fmt(bal)))
            int_total += interest
        else:
            if is_last or i == stop:
                princ = bal
            elif method == "level":
                princ = min(level - interest, bal)
            elif method == "equal":
                princ = min(equal_q, bal)
            else:
                princ = ZERO

            if roundup and roundup > 0 and not is_last:
                total_before = interest + princ + fee
                rounded = math.ceil(total_before / roundup) * roundup
                extra_principal = min(rounded - total_before, bal - princ)
                princ += extra_principal

            total = interest + princ + fee
            bal = bal - princ
            out.append("%d %s %s %s %s %s %s" % (
                i, fmt_date(due), fmt(interest), fmt(princ), fmt(fee),
                fmt(total), fmt(bal)))
            int_total += interest
            pay_total += total

        for amt in extras_by_date.get(due, []):
            t = min(amt, bal)
            bal -= t
            taken_total += t

        last_due = due
        prev = due

    days = 0 if last_due is None else day_number(last_due) - day_number(start)
    out.append("TOTAL %s %s %d" % (fmt(int_total), fmt(pay_total + taken_total), days))
    return out


def main():
    text = sys.stdin.read()
    out = []
    for loan in parse_input(text):
        out.extend(simulate(loan))
    if out:
        sys.stdout.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
