import re
import sys
from fractions import Fraction


NAME_RE = re.compile(r'[A-Za-z0-9]{1,12}')
CODE_RE = re.compile(r'[A-Z]{3}')
DIG_RE = re.compile(r'[0-8]')
AMT_RE = re.compile(r'([0-9]+)(?:\.([0-9]+))?')
PCT_RE = re.compile(r'(-?)([0-9]+)(?:\.([0-9]+))?')
WEIGHT_RE = re.compile(r'[0-9]{1,12}')


class Err(Exception):
    pass


# State
cur = {}      # code -> number of decimals
acc = {}      # name -> (code, limit_units)
bal = {}      # name -> balance in smallest units
rate = {}     # (from, to) -> Fraction (units of to per unit of from)
journal = []  # (dict, key, existed, old_value)
txstack = []  # journal length at each open BEGIN


def setv(dct, key, val):
    if txstack:
        journal.append((dct, key, key in dct, dct.get(key)))
    dct[key] = val


def rollback_to(idx):
    while len(journal) > idx:
        dct, key, existed, old = journal.pop()
        if existed:
            dct[key] = old
        else:
            dct.pop(key, None)


def amt_syntax(s):
    m = AMT_RE.fullmatch(s)
    if not m:
        raise Err('SYNTAX')
    return m.group(1), m.group(2) or ''


def units_for(s, d):
    """Units in smallest currency steps, or None if not valid for d decimals."""
    ip, fp = amt_syntax(s)
    fp2 = fp.rstrip('0')
    if len(fp2) > d:
        return None
    v = int(ip) * (10 ** d)
    if d > 0:
        v += int(fp2.ljust(d, '0'))
    return v


def fmt(v, d):
    sign = '-' if v < 0 else ''
    a = abs(v)
    if d == 0:
        return sign + str(a)
    ip = a // (10 ** d)
    fp = a % (10 ** d)
    return sign + str(ip) + '.' + str(fp).rjust(d, '0')


def name_syntax(s):
    if not NAME_RE.fullmatch(s):
        raise Err('SYNTAX')
    return s


def code_syntax(s):
    if not CODE_RE.fullmatch(s):
        raise Err('SYNTAX')
    return s


def need_acc(name):
    if name not in acc:
        raise Err('UNKNOWN')
    return acc[name]


def need_cur(code):
    if code not in cur:
        raise Err('UNKNOWN')
    return cur[code]


def cmd_cur(p):
    if len(p) != 3:
        raise Err('SYNTAX')
    code, digits = p[1], p[2]
    code_syntax(code)
    if not DIG_RE.fullmatch(digits):
        raise Err('SYNTAX')
    if code in cur:
        raise Err('EXISTS')
    setv(cur, code, int(digits))
    return 'OK'


def cmd_acc(p):
    if len(p) not in (3, 4):
        raise Err('SYNTAX')
    name = name_syntax(p[1])
    code = code_syntax(p[2])
    limit = p[3] if len(p) == 4 else '0'
    amt_syntax(limit)
    if name in acc:
        raise Err('EXISTS')
    d = need_cur(code)
    lim = units_for(limit, d)
    if lim is None:
        raise Err('AMOUNT')
    setv(acc, name, (code, lim))
    setv(bal, name, 0)
    return 'OK'


def cmd_rate(p):
    if len(p) != 4:
        raise Err('SYNTAX')
    f = code_syntax(p[1])
    t = code_syntax(p[2])
    m = AMT_RE.fullmatch(p[3])
    if not m:
        raise Err('SYNTAX')
    ip, fp = m.group(1), m.group(2) or ''
    if len(fp) > 20:
        raise Err('SYNTAX')
    num = int(ip + fp)
    if num == 0:
        raise Err('SYNTAX')
    need_cur(f)
    need_cur(t)
    setv(rate, (f, t), Fraction(num, 10 ** len(fp)))
    return 'OK'


def cmd_dep_wd(p, is_dep):
    if len(p) != 3:
        raise Err('SYNTAX')
    name = name_syntax(p[1])
    amt_syntax(p[2])
    code, lim = need_acc(name)
    d = cur[code]
    u = units_for(p[2], d)
    if u is None or u == 0:
        raise Err('AMOUNT')
    if is_dep:
        setv(bal, name, bal[name] + u)
    else:
        nb = bal[name] - u
        if nb < -lim:
            raise Err('FUNDS')
        setv(bal, name, nb)
    return 'OK'


def cmd_xfer(p):
    if len(p) != 4:
        raise Err('SYNTAX')
    a = name_syntax(p[1])
    b = name_syntax(p[2])
    amt_syntax(p[3])
    ca, lima = need_acc(a)
    cb, _ = need_acc(b)
    da = cur[ca]
    db = cur[cb]
    fwd = None
    back = None
    if ca != cb:
        fwd = rate.get((ca, cb))
        if fwd is None:
            back = rate.get((cb, ca))
            if back is None:
                raise Err('NORATE')
    u = units_for(p[3], da)
    if u is None or u == 0:
        raise Err('AMOUNT')
    na = bal[a] - u
    if na < -lima:
        raise Err('FUNDS')
    if ca == cb:
        conv = u
    elif fwd is not None:
        conv = round(Fraction(u) * fwd * Fraction(10) ** (db - da))
    else:
        conv = round(Fraction(u) * Fraction(10) ** (db - da) / back)
    setv(bal, a, na)
    setv(bal, b, bal[b] + conv)
    return 'OK'


def cmd_split(p):
    if len(p) < 4:
        raise Err('SYNTAX')
    a = name_syntax(p[1])
    amt_syntax(p[2])
    entries = []
    for e in p[3:]:
        parts = e.split(':')
        if len(parts) != 2:
            raise Err('SYNTAX')
        bn = name_syntax(parts[0])
        if not WEIGHT_RE.fullmatch(parts[1]):
            raise Err('SYNTAX')
        entries.append((bn, int(parts[1])))
    ca, lima = need_acc(a)
    for bn, _ in entries:
        need_acc(bn)
    for bn, _ in entries:
        if acc[bn][0] != ca:
            raise Err('CURRENCY')
    d = cur[ca]
    u = units_for(p[2], d)
    if u is None or u == 0:
        raise Err('AMOUNT')
    total_w = sum(w for _, w in entries)
    if total_w == 0:
        raise Err('WEIGHT')
    na = bal[a] - u
    if na < -lima:
        raise Err('FUNDS')
    shares = []
    fracs = []
    for _, w in entries:
        prod = u * w
        shares.append(prod // total_w)
        fracs.append(prod % total_w)
    leftover = u - sum(shares)
    order = sorted(range(len(entries)), key=lambda i: (-fracs[i], i))
    for i in order[:leftover]:
        shares[i] += 1
    setv(bal, a, na)
    for (bn, _), s in zip(entries, shares):
        setv(bal, bn, bal[bn] + s)
    return 'OK'


def cmd_int(p):
    if len(p) != 3:
        raise Err('SYNTAX')
    name = name_syntax(p[1])
    m = PCT_RE.fullmatch(p[2])
    if not m:
        raise Err('SYNTAX')
    sign, ip, fp = m.group(1), m.group(2), m.group(3) or ''
    if len(fp) > 10:
        raise Err('SYNTAX')
    pv = int(ip + fp.ljust(10, '0'))
    if sign == '-':
        pv = -pv
    need_acc(name)
    b = bal[name]
    interest = round(Fraction(b * pv, 10 ** 12))
    setv(bal, name, b + interest)
    return 'OK'


def cmd_bal(p):
    if len(p) != 2:
        raise Err('SYNTAX')
    name = name_syntax(p[1])
    code, _ = need_acc(name)
    return fmt(bal[name], cur[code])


def cmd_total(p):
    if len(p) != 2:
        raise Err('SYNTAX')
    code = code_syntax(p[1])
    d = need_cur(code)
    total = 0
    for n, (c, _) in acc.items():
        if c == code:
            total += bal[n]
    return fmt(total, d)


def cmd_begin(p):
    if len(p) != 1:
        raise Err('SYNTAX')
    txstack.append(len(journal))
    return 'OK'


def cmd_rollback(p):
    if len(p) != 1:
        raise Err('SYNTAX')
    if not txstack:
        raise Err('UNKNOWN')
    idx = txstack.pop()
    rollback_to(idx)
    if not txstack:
        journal.clear()
    return 'OK'


def cmd_commit(p):
    if len(p) != 1:
        raise Err('SYNTAX')
    if not txstack:
        raise Err('UNKNOWN')
    txstack.pop()
    if not txstack:
        journal.clear()
    return 'OK'


HANDLERS = {
    'CUR': cmd_cur,
    'ACC': cmd_acc,
    'RATE': cmd_rate,
    'DEP': lambda p: cmd_dep_wd(p, True),
    'WD': lambda p: cmd_dep_wd(p, False),
    'XFER': cmd_xfer,
    'SPLIT': cmd_split,
    'INT': cmd_int,
    'BAL': cmd_bal,
    'TOTAL': cmd_total,
    'BEGIN': cmd_begin,
    'ROLLBACK': cmd_rollback,
    'COMMIT': cmd_commit,
}


def main():
    data = sys.stdin.read()
    lines = data.split('\n')
    if lines and lines[-1] == '':
        lines.pop()
    out = []
    for line in lines:
        if line.endswith('\r'):
            line = line[:-1]
        parts = line.split(' ')
        handler = HANDLERS.get(parts[0])
        try:
            if handler is None:
                raise Err('SYNTAX')
            out.append(handler(parts))
        except Err as e:
            out.append('ERR ' + e.args[0])
    if out:
        sys.stdout.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
