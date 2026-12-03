// Multi-currency ledger with exact decimal arithmetic.
//
// Balances are signed big integers counted in the smallest unit of their
// currency. Big integers are stored as base-1e9 limbs. Transactions are kept
// with an undo log: BEGIN records the log position, ROLLBACK replays the log
// backwards to that position, COMMIT only discards the marker.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

namespace {

using V = std::vector<std::uint32_t>;  // base 1e9 limbs, little endian
constexpr std::uint32_t BASE = 1000000000u;

struct Big {
    bool neg = false;
    V d;  // magnitude; no high zero limbs; zero is empty
};

struct Fail {
    const char* reason;
};

[[noreturn]] void fail(const char* r) { throw Fail{r}; }
[[noreturn]] void syn() { fail("SYNTAX"); }

void trimV(V& v) {
    while (!v.empty() && v.back() == 0) v.pop_back();
}

Big makeBig(V d, bool neg = false) {
    trimV(d);
    Big r;
    r.d = std::move(d);
    r.neg = neg && !r.d.empty();
    return r;
}

// Digits only (no sign). Leading zeros allowed.
Big fromDigits(const std::string& s) {
    V d;
    for (std::size_t end = s.size(); end > 0;) {
        std::size_t start = end >= 9 ? end - 9 : 0;
        std::uint32_t v = 0;
        for (std::size_t i = start; i < end; ++i) v = v * 10 + static_cast<std::uint32_t>(s[i] - '0');
        d.push_back(v);
        end = start;
    }
    return makeBig(std::move(d));
}

std::string magToDec(const V& d) {
    if (d.empty()) return "0";
    std::string s = std::to_string(d.back());
    for (int i = static_cast<int>(d.size()) - 2; i >= 0; --i) {
        std::uint32_t v = d[static_cast<std::size_t>(i)];
        char tmp[9];
        for (int k = 8; k >= 0; --k) {
            tmp[k] = static_cast<char>('0' + v % 10);
            v /= 10;
        }
        s.append(tmp, 9);
    }
    return s;
}

int cmpMag(const V& a, const V& b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    for (std::size_t i = a.size(); i-- > 0;)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

V addMag(const V& a, const V& b) {
    V r(std::max(a.size(), b.size()) + 1, 0);
    std::uint64_t carry = 0;
    for (std::size_t i = 0; i < r.size(); ++i) {
        std::uint64_t s = carry;
        if (i < a.size()) s += a[i];
        if (i < b.size()) s += b[i];
        r[i] = static_cast<std::uint32_t>(s % BASE);
        carry = s / BASE;
    }
    trimV(r);
    return r;
}

// Requires a >= b.
V subMag(const V& a, const V& b) {
    V r(a.size(), 0);
    std::int64_t borrow = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        std::int64_t s = static_cast<std::int64_t>(a[i]) - borrow -
                         (i < b.size() ? static_cast<std::int64_t>(b[i]) : 0);
        if (s < 0) {
            s += BASE;
            borrow = 1;
        } else {
            borrow = 0;
        }
        r[i] = static_cast<std::uint32_t>(s);
    }
    trimV(r);
    return r;
}

V mulMag(const V& a, const V& b) {
    if (a.empty() || b.empty()) return {};
    std::vector<std::uint64_t> t(a.size() + b.size() + 1, 0);
    for (std::size_t i = 0; i < a.size(); ++i) {
        std::uint64_t carry = 0;
        for (std::size_t j = 0; j < b.size(); ++j) {
            std::uint64_t cur = t[i + j] + static_cast<std::uint64_t>(a[i]) * b[j] + carry;
            t[i + j] = cur % BASE;
            carry = cur / BASE;
        }
        std::size_t k = i + b.size();
        while (carry) {
            std::uint64_t cur = t[k] + carry;
            t[k] = cur % BASE;
            carry = cur / BASE;
            ++k;
        }
    }
    V r(t.size());
    for (std::size_t i = 0; i < t.size(); ++i) r[i] = static_cast<std::uint32_t>(t[i]);
    trimV(r);
    return r;
}

// Long division of magnitudes; b must be nonzero.
std::pair<V, V> divmodMag(const V& a, const V& b) {
    V q(a.size(), 0);
    V rem;
    for (std::size_t i = a.size(); i-- > 0;) {
        rem.insert(rem.begin(), a[i]);
        trimV(rem);
        std::uint32_t lo = 0, hi = BASE - 1;
        while (lo < hi) {
            std::uint32_t mid = lo + (hi - lo + 1) / 2;
            if (cmpMag(mulMag(b, V{mid}), rem) <= 0)
                lo = mid;
            else
                hi = mid - 1;
        }
        q[i] = lo;
        if (lo) rem = subMag(rem, mulMag(b, V{lo}));
    }
    trimV(q);
    return {q, rem};
}

Big add(const Big& a, const Big& b) {
    if (a.neg == b.neg) return makeBig(addMag(a.d, b.d), a.neg);
    int c = cmpMag(a.d, b.d);
    if (c == 0) return Big{};
    if (c > 0) return makeBig(subMag(a.d, b.d), a.neg);
    return makeBig(subMag(b.d, a.d), b.neg);
}

Big negate(Big a) {
    a.neg = !a.neg && !a.d.empty();
    return a;
}

Big sub(const Big& a, const Big& b) { return add(a, negate(b)); }

Big mul(const Big& a, const Big& b) { return makeBig(mulMag(a.d, b.d), a.neg != b.neg); }

Big pow10(int e) {
    V d(static_cast<std::size_t>(e / 9), 0);
    std::uint32_t p = 1;
    for (int i = 0; i < e % 9; ++i) p *= 10;
    d.push_back(p);
    return makeBig(std::move(d));
}

// Round magnitude x / 10^e to an integer, ties to even.
V roundDivPow10(const V& x, int e) {
    if (e == 0) return x;
    std::size_t ee = static_cast<std::size_t>(e);
    std::string s = magToDec(x);
    std::string head, tail;
    if (s.size() <= ee) {
        head = "0";
        tail = std::string(ee - s.size(), '0') + s;
    } else {
        head = s.substr(0, s.size() - ee);
        tail = s.substr(s.size() - ee);
    }
    std::string half = "5" + std::string(ee - 1, '0');
    int c = tail.compare(half);
    V q = fromDigits(head).d;
    bool odd = !q.empty() && (q[0] & 1u);
    if (c > 0 || (c == 0 && odd)) q = addMag(q, V{1});
    return q;
}

// Round magnitude p / q to an integer, ties to even. q must be nonzero.
V roundDivGeneral(const V& p, const V& q) {
    auto [qq, r] = divmodMag(p, q);
    V r2 = addMag(r, r);
    int c = cmpMag(r2, q);
    bool odd = !qq.empty() && (qq[0] & 1u);
    if (c > 0 || (c == 0 && odd)) qq = addMag(qq, V{1});
    return qq;
}

// ---------- syntax helpers ----------

struct Dec {
    bool neg = false;
    std::string ip, fp;
};

bool allDigits(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

// Form: digits, optionally "." followed by digits (both sides need a digit).
// With allowSign, a leading '-' is accepted.
bool parseDec(const std::string& s, bool allowSign, Dec& out) {
    out = Dec{};
    std::size_t i = 0;
    if (allowSign && !s.empty() && s[0] == '-') {
        out.neg = true;
        i = 1;
    }
    std::size_t dot = s.find('.', i);
    std::string ip, fp;
    if (dot == std::string::npos) {
        ip = s.substr(i);
    } else {
        ip = s.substr(i, dot - i);
        fp = s.substr(dot + 1);
        if (!allDigits(fp)) return false;
    }
    if (!allDigits(ip)) return false;
    out.ip = ip;
    out.fp = fp;
    return true;
}

bool isName(const std::string& s) {
    if (s.empty() || s.size() > 12) return false;
    for (char c : s) {
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (!ok) return false;
    }
    return true;
}

bool isCode(const std::string& s) {
    if (s.size() != 3) return false;
    for (char c : s)
        if (c < 'A' || c > 'Z') return false;
    return true;
}

bool isWeight(const std::string& s) { return s.size() >= 1 && s.size() <= 12 && allDigits(s); }

// Amount valid for a currency with `dec` decimals; sets its value in smallest units.
bool amountUnits(const Dec& x, int dec, Big& units) {
    std::string f = x.fp;
    while (!f.empty() && f.back() == '0') f.pop_back();
    if (static_cast<int>(f.size()) > dec) return false;
    units = fromDigits(x.ip + f + std::string(static_cast<std::size_t>(dec) - f.size(), '0'));
    return true;
}

std::string fmt(const Big& u, int dec) {
    std::string s = magToDec(u.d);
    std::string r;
    if (dec == 0) {
        r = s;
    } else {
        std::size_t dd = static_cast<std::size_t>(dec);
        if (s.size() <= dd) s = std::string(dd + 1 - s.size(), '0') + s;
        r = s.substr(0, s.size() - dd) + "." + s.substr(s.size() - dd);
    }
    return (u.neg ? "-" : "") + r;
}

// ---------- ledger state ----------

struct Rate {
    Big n;  // rate = n / 10^k
    int k = 0;
};

struct Account {
    std::string name;
    std::string cur;
    int dec;
    Big bal;
    Big limit;
};

struct Undo {
    int kind = 0;  // 0 currency added, 1 account added, 2 rate set, 3 balance changed
    std::string a, b;
    bool had = false;
    Rate old;
    std::size_t idx = 0;
    Big oldBal;
};

std::map<std::string, int> curDec;
std::vector<Account> accts;
std::map<std::string, std::size_t> accIdx;
std::map<std::pair<std::string, std::string>, Rate> rates;
std::vector<Undo> undoLog;
std::vector<std::size_t> marks;

bool logging() { return !marks.empty(); }

long findAcc(const std::string& name) {
    auto it = accIdx.find(name);
    return it == accIdx.end() ? -1 : static_cast<long>(it->second);
}

void addCurrency(const std::string& code, int dec) {
    curDec[code] = dec;
    if (logging()) {
        Undo u;
        u.kind = 0;
        u.a = code;
        undoLog.push_back(std::move(u));
    }
}

void addAccount(const std::string& name, const std::string& code, int dec, const Big& limit) {
    if (logging()) {
        Undo u;
        u.kind = 1;
        u.a = name;
        undoLog.push_back(std::move(u));
    }
    accIdx[name] = accts.size();
    accts.push_back(Account{name, code, dec, Big{}, limit});
}

void setRate(const std::string& from, const std::string& to, const Rate& r) {
    auto key = std::make_pair(from, to);
    if (logging()) {
        Undo u;
        u.kind = 2;
        u.a = from;
        u.b = to;
        auto it = rates.find(key);
        if (it != rates.end()) {
            u.had = true;
            u.old = it->second;
        }
        undoLog.push_back(std::move(u));
    }
    rates[key] = r;
}

void setBal(std::size_t idx, const Big& nb) {
    if (logging()) {
        Undo u;
        u.kind = 3;
        u.idx = idx;
        u.oldBal = accts[idx].bal;
        undoLog.push_back(std::move(u));
    }
    accts[idx].bal = nb;
}

void applyUndo(const Undo& u) {
    switch (u.kind) {
        case 0:
            curDec.erase(u.a);
            break;
        case 1:
            accIdx.erase(u.a);
            accts.pop_back();
            break;
        case 2: {
            auto key = std::make_pair(u.a, u.b);
            if (u.had)
                rates[key] = u.old;
            else
                rates.erase(key);
            break;
        }
        case 3:
            accts[u.idx].bal = u.oldBal;
            break;
        default:
            break;
    }
}

// ---------- command processing ----------

std::string run(const std::vector<std::string>& f) {
    const std::size_t n = f.size();
    const std::string& c = f[0];

    if (c == "CUR") {
        if (n != 3) syn();
        if (!isCode(f[1]) || f[2].size() != 1 || f[2][0] < '0' || f[2][0] > '8') syn();
        if (curDec.count(f[1])) fail("EXISTS");
        addCurrency(f[1], f[2][0] - '0');
        return "OK";
    }

    if (c == "ACC") {
        if (n != 3 && n != 4) syn();
        if (!isName(f[1]) || !isCode(f[2])) syn();
        Dec lim;
        if (n == 4 && !parseDec(f[3], false, lim)) syn();
        if (accIdx.count(f[1])) fail("EXISTS");
        auto it = curDec.find(f[2]);
        if (it == curDec.end()) fail("UNKNOWN");
        Big limit;
        if (n == 4 && !amountUnits(lim, it->second, limit)) fail("AMOUNT");
        addAccount(f[1], f[2], it->second, limit);
        return "OK";
    }

    if (c == "RATE") {
        if (n != 4) syn();
        if (!isCode(f[1]) || !isCode(f[2])) syn();
        Dec r;
        if (!parseDec(f[3], false, r) || r.fp.size() > 20) syn();
        Big N = fromDigits(r.ip + r.fp);
        if (N.d.empty()) syn();
        if (!curDec.count(f[1]) || !curDec.count(f[2])) fail("UNKNOWN");
        setRate(f[1], f[2], Rate{N, static_cast<int>(r.fp.size())});
        return "OK";
    }

    if (c == "DEP" || c == "WD") {
        if (n != 3) syn();
        if (!isName(f[1])) syn();
        Dec x;
        if (!parseDec(f[2], false, x)) syn();
        long la = findAcc(f[1]);
        if (la < 0) fail("UNKNOWN");
        std::size_t ia = static_cast<std::size_t>(la);
        Big A;
        if (!amountUnits(x, accts[ia].dec, A) || A.d.empty()) fail("AMOUNT");
        Big nb = (c == "DEP") ? add(accts[ia].bal, A) : sub(accts[ia].bal, A);
        if (c == "WD" && add(nb, accts[ia].limit).neg) fail("FUNDS");
        setBal(ia, nb);
        return "OK";
    }

    if (c == "XFER") {
        if (n != 4) syn();
        if (!isName(f[1]) || !isName(f[2])) syn();
        Dec x;
        if (!parseDec(f[3], false, x)) syn();
        long la = findAcc(f[1]);
        long lb = findAcc(f[2]);
        if (la < 0 || lb < 0) fail("UNKNOWN");
        std::size_t ia = static_cast<std::size_t>(la);
        std::size_t ib = static_cast<std::size_t>(lb);
        const std::string curA = accts[ia].cur;
        const std::string curB = accts[ib].cur;
        const int decA = accts[ia].dec;
        const int decB = accts[ib].dec;

        Rate rate;
        bool mulRate = false;
        if (curA != curB) {
            auto it = rates.find({curA, curB});
            if (it != rates.end()) {
                mulRate = true;
                rate = it->second;
            } else {
                auto it2 = rates.find({curB, curA});
                if (it2 == rates.end()) fail("NORATE");
                rate = it2->second;
            }
        }

        Big amt;
        if (!amountUnits(x, decA, amt) || amt.d.empty()) fail("AMOUNT");

        Big credit;
        if (curA == curB) {
            credit = amt;
        } else if (mulRate) {
            // credit = amt * n * 10^decB / 10^(decA + k), rounded
            Big p = mul(mul(amt, rate.n), pow10(decB));
            credit = makeBig(roundDivPow10(p.d, decA + rate.k));
        } else {
            // credit = amt * 10^(k + decB) / (n * 10^decA), rounded
            Big p = mul(amt, pow10(rate.k + decB));
            Big q = mul(rate.n, pow10(decA));
            credit = makeBig(roundDivGeneral(p.d, q.d));
        }

        Big nb = sub(accts[ia].bal, amt);
        if (add(nb, accts[ia].limit).neg) fail("FUNDS");
        setBal(ia, nb);
        setBal(ib, add(accts[ib].bal, credit));
        return "OK";
    }

    if (c == "SPLIT") {
        if (n < 4) syn();
        if (!isName(f[1])) syn();
        Dec x;
        if (!parseDec(f[2], false, x)) syn();
        std::vector<std::string> names, weights;
        for (std::size_t i = 3; i < n; ++i) {
            std::size_t colon = f[i].find(':');
            if (colon == std::string::npos) syn();
            std::string nm = f[i].substr(0, colon);
            std::string w = f[i].substr(colon + 1);
            if (!isName(nm) || !isWeight(w)) syn();
            names.push_back(nm);
            weights.push_back(w);
        }

        long la = findAcc(f[1]);
        if (la < 0) fail("UNKNOWN");
        std::size_t ia = static_cast<std::size_t>(la);
        std::vector<std::size_t> idxs;
        for (const auto& nm : names) {
            long k = findAcc(nm);
            if (k < 0) fail("UNKNOWN");
            idxs.push_back(static_cast<std::size_t>(k));
        }
        const std::string cur = accts[ia].cur;
        for (std::size_t k : idxs)
            if (accts[k].cur != cur) fail("CURRENCY");

        Big amt;
        if (!amountUnits(x, accts[ia].dec, amt) || amt.d.empty()) fail("AMOUNT");

        const std::size_t m = idxs.size();
        std::vector<Big> w(m);
        Big W;
        for (std::size_t i = 0; i < m; ++i) {
            w[i] = fromDigits(weights[i]);
            W = add(W, w[i]);
        }
        if (W.d.empty()) fail("WEIGHT");

        Big nb = sub(accts[ia].bal, amt);
        if (add(nb, accts[ia].limit).neg) fail("FUNDS");

        std::vector<Big> share(m), rem(m);
        Big sumShares;
        for (std::size_t i = 0; i < m; ++i) {
            auto [q, r] = divmodMag(mul(amt, w[i]).d, W.d);
            share[i] = makeBig(q);
            rem[i] = makeBig(r);
            sumShares = add(sumShares, share[i]);
        }
        // Leftover units (always fewer than m) go to largest fractions, ties to earlier entries.
        Big left = sub(amt, sumShares);
        std::size_t extra = left.d.empty() ? 0 : left.d[0];
        std::vector<std::size_t> order(m);
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::stable_sort(order.begin(), order.end(),
                         [&](std::size_t p, std::size_t q) { return cmpMag(rem[p].d, rem[q].d) > 0; });
        for (std::size_t k = 0; k < extra && k < m; ++k)
            share[order[k]] = add(share[order[k]], makeBig(V{1}));

        setBal(ia, nb);
        for (std::size_t i = 0; i < m; ++i) setBal(idxs[i], add(accts[idxs[i]].bal, share[i]));
        return "OK";
    }

    if (c == "INT") {
        if (n != 3) syn();
        if (!isName(f[1])) syn();
        Dec p;
        if (!parseDec(f[2], true, p) || p.fp.size() > 10) syn();
        long la = findAcc(f[1]);
        if (la < 0) fail("UNKNOWN");
        std::size_t ia = static_cast<std::size_t>(la);
        // percent * 10^10 as an integer
        Big P = fromDigits(p.ip + p.fp + std::string(10 - p.fp.size(), '0'));
        P.neg = p.neg && !P.d.empty();
        // interest in smallest units = bal * P / 10^12, rounded
        Big prod = mul(accts[ia].bal, P);
        Big interest = makeBig(roundDivPow10(prod.d, 12), prod.neg);
        setBal(ia, add(accts[ia].bal, interest));
        return "OK";
    }

    if (c == "BAL") {
        if (n != 2) syn();
        if (!isName(f[1])) syn();
        long la = findAcc(f[1]);
        if (la < 0) fail("UNKNOWN");
        const Account& ac = accts[static_cast<std::size_t>(la)];
        return fmt(ac.bal, ac.dec);
    }

    if (c == "TOTAL") {
        if (n != 2) syn();
        if (!isCode(f[1])) syn();
        auto it = curDec.find(f[1]);
        if (it == curDec.end()) fail("UNKNOWN");
        Big s;
        for (const auto& ac : accts)
            if (ac.cur == f[1]) s = add(s, ac.bal);
        return fmt(s, it->second);
    }

    if (c == "BEGIN") {
        if (n != 1) syn();
        marks.push_back(undoLog.size());
        return "OK";
    }

    if (c == "ROLLBACK") {
        if (n != 1) syn();
        if (marks.empty()) fail("UNKNOWN");
        std::size_t mark = marks.back();
        marks.pop_back();
        while (undoLog.size() > mark) {
            applyUndo(undoLog.back());
            undoLog.pop_back();
        }
        return "OK";
    }

    if (c == "COMMIT") {
        if (n != 1) syn();
        if (marks.empty()) fail("UNKNOWN");
        marks.pop_back();
        if (marks.empty()) undoLog.clear();
        return "OK";
    }

    syn();
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> r;
    std::string cur;
    for (char ch : s) {
        if (ch == sep) {
            r.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(ch);
        }
    }
    r.push_back(cur);
    return r;
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    std::string line, out;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        std::vector<std::string> f = split(line, ' ');
        try {
            out += run(f);
        } catch (const Fail& e) {
            out += "ERR ";
            out += e.reason;
        }
        out += '\n';
    }
    std::cout << out;
    return 0;
}
