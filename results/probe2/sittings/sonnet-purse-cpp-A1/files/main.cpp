#include <algorithm>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>

using std::map;
using std::pair;
using std::string;
using std::vector;

// ---------- Unsigned big integers, base 1e9, little endian; zero is empty ----------

using Mag = vector<uint32_t>;
constexpr uint64_t BASE = 1000000000ULL;

static void trim(Mag &a) {
    while (!a.empty() && a.back() == 0) a.pop_back();
}

static int cmpMag(const Mag &a, const Mag &b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    for (size_t i = a.size(); i-- > 0;) {
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    }
    return 0;
}

static Mag addMag(const Mag &a, const Mag &b) {
    size_t n = std::max(a.size(), b.size());
    Mag r;
    r.reserve(n + 1);
    uint64_t carry = 0;
    for (size_t i = 0; i < n; i++) {
        uint64_t cur = carry;
        if (i < a.size()) cur += a[i];
        if (i < b.size()) cur += b[i];
        r.push_back(static_cast<uint32_t>(cur % BASE));
        carry = cur / BASE;
    }
    if (carry) r.push_back(static_cast<uint32_t>(carry));
    return r;
}

// requires a >= b
static Mag subMag(const Mag &a, const Mag &b) {
    Mag r(a.size());
    int64_t borrow = 0;
    for (size_t i = 0; i < a.size(); i++) {
        int64_t cur = static_cast<int64_t>(a[i]) - borrow;
        if (i < b.size()) cur -= b[i];
        if (cur < 0) {
            cur += static_cast<int64_t>(BASE);
            borrow = 1;
        } else {
            borrow = 0;
        }
        r[i] = static_cast<uint32_t>(cur);
    }
    trim(r);
    return r;
}

static Mag mulMag(const Mag &a, const Mag &b) {
    if (a.empty() || b.empty()) return {};
    Mag r(a.size() + b.size(), 0);
    for (size_t i = 0; i < a.size(); i++) {
        uint64_t carry = 0;
        for (size_t j = 0; j < b.size(); j++) {
            uint64_t cur = r[i + j] + static_cast<uint64_t>(a[i]) * b[j] + carry;
            r[i + j] = static_cast<uint32_t>(cur % BASE);
            carry = cur / BASE;
        }
        size_t k = i + b.size();
        while (carry) {
            uint64_t cur = r[k] + carry;
            r[k] = static_cast<uint32_t>(cur % BASE);
            carry = cur / BASE;
            k++;
        }
    }
    trim(r);
    return r;
}

// b must be non-zero. Returns {quotient, remainder}.
static pair<Mag, Mag> divMod(const Mag &a, const Mag &b) {
    if (cmpMag(a, b) < 0) return {Mag{}, a};
    if (b.size() == 1) {
        Mag q(a.size());
        uint64_t rem = 0;
        for (size_t i = a.size(); i-- > 0;) {
            uint64_t cur = rem * BASE + a[i];
            q[i] = static_cast<uint32_t>(cur / b[0]);
            rem = cur % b[0];
        }
        trim(q);
        Mag r;
        if (rem) r.push_back(static_cast<uint32_t>(rem));
        return {q, r};
    }
    size_t n = b.size();
    size_t m = a.size() - n;
    uint32_t d = static_cast<uint32_t>(BASE / (static_cast<uint64_t>(b.back()) + 1));
    Mag scale{d};
    Mag u = mulMag(a, scale);
    Mag v = mulMag(b, scale);
    u.resize(a.size() + 1, 0);
    Mag q(m + 1, 0);
    for (size_t j = m + 1; j-- > 0;) {
        uint64_t num = static_cast<uint64_t>(u[j + n]) * BASE + u[j + n - 1];
        uint64_t qhat = num / v[n - 1];
        uint64_t rhat = num % v[n - 1];
        while (qhat >= BASE || qhat * v[n - 2] > rhat * BASE + u[j + n - 2]) {
            qhat--;
            rhat += v[n - 1];
            if (rhat >= BASE) break;
        }
        uint64_t carry = 0;
        int64_t borrow = 0;
        for (size_t i = 0; i < n; i++) {
            uint64_t p = qhat * v[i] + carry;
            carry = p / BASE;
            int64_t t = static_cast<int64_t>(u[i + j]) - static_cast<int64_t>(p % BASE) - borrow;
            if (t < 0) {
                t += static_cast<int64_t>(BASE);
                borrow = 1;
            } else {
                borrow = 0;
            }
            u[i + j] = static_cast<uint32_t>(t);
        }
        int64_t t = static_cast<int64_t>(u[j + n]) - static_cast<int64_t>(carry) - borrow;
        if (t < 0) {
            // add back
            qhat--;
            uint64_t c = 0;
            for (size_t i = 0; i < n; i++) {
                uint64_t cur = static_cast<uint64_t>(u[i + j]) + v[i] + c;
                u[i + j] = static_cast<uint32_t>(cur % BASE);
                c = cur / BASE;
            }
            t += static_cast<int64_t>(c);
            if (t < 0) t += static_cast<int64_t>(BASE);
            u[j + n] = static_cast<uint32_t>(static_cast<uint64_t>(t) % BASE);
        } else {
            u[j + n] = static_cast<uint32_t>(t);
        }
        q[j] = static_cast<uint32_t>(qhat);
    }
    trim(q);
    Mag r(u.begin(), u.begin() + n);
    trim(r);
    // undo normalisation
    Mag rq(r.size());
    uint64_t rem = 0;
    for (size_t i = r.size(); i-- > 0;) {
        uint64_t cur = rem * BASE + r[i];
        rq[i] = static_cast<uint32_t>(cur / d);
        rem = cur % d;
    }
    trim(rq);
    return {q, rq};
}

static Mag roundDivHalfEven(const Mag &num, const Mag &den) {
    auto [q, r] = divMod(num, den);
    Mag twice = addMag(r, r);
    int c = cmpMag(twice, den);
    if (c > 0 || (c == 0 && !q.empty() && (q[0] & 1))) q = addMag(q, Mag{1});
    return q;
}

static Mag fromDigits(const string &s) {
    Mag r;
    size_t end = s.size();
    while (end > 0) {
        size_t start = end >= 9 ? end - 9 : 0;
        uint32_t v = 0;
        for (size_t i = start; i < end; i++) v = v * 10 + static_cast<uint32_t>(s[i] - '0');
        r.push_back(v);
        end = start;
    }
    trim(r);
    return r;
}

static string toDigits(const Mag &a) {
    if (a.empty()) return "0";
    string s = std::to_string(a.back());
    for (size_t i = a.size() - 1; i-- > 0;) {
        string part = std::to_string(a[i]);
        s.append(9 - part.size(), '0');
        s += part;
    }
    return s;
}

static Mag pow10Mag(size_t k) {
    return fromDigits("1" + string(k, '0'));
}

// ---------- Signed ----------

struct Num {
    bool neg = false;
    Mag m;
};

static Num makeNum(bool neg, Mag m) {
    Num r;
    r.m = std::move(m);
    r.neg = neg && !r.m.empty();
    return r;
}

static Num addNum(const Num &a, const Num &b) {
    if (a.neg == b.neg) return makeNum(a.neg, addMag(a.m, b.m));
    if (cmpMag(a.m, b.m) >= 0) return makeNum(a.neg, subMag(a.m, b.m));
    return makeNum(b.neg, subMag(b.m, a.m));
}

static string formatNum(const Num &a, int d) {
    string s = toDigits(a.m);
    if (d > 0) {
        size_t width = static_cast<size_t>(d) + 1;
        if (s.size() < width) s = string(width - s.size(), '0') + s;
        s.insert(s.size() - d, ".");
    }
    if (a.neg && !a.m.empty()) s = "-" + s;
    return s;
}

// ---------- Parsing ----------

struct Decimal {
    bool neg = false;
    string ip, fp;
};

static bool isDigit(char c) { return c >= '0' && c <= '9'; }

static bool allDigits(const string &s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!isDigit(c)) return false;
    return true;
}

static bool parseDecimal(const string &s, Decimal &out) {
    size_t dot = s.find('.');
    if (dot == string::npos) {
        out.ip = s;
        out.fp.clear();
        return allDigits(out.ip);
    }
    out.ip = s.substr(0, dot);
    out.fp = s.substr(dot + 1);
    return allDigits(out.ip) && allDigits(out.fp);
}

static bool isName(const string &s) {
    if (s.empty() || s.size() > 12) return false;
    for (char c : s) {
        if (!(isDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return false;
    }
    return true;
}

static bool isCode(const string &s) {
    if (s.size() != 3) return false;
    for (char c : s)
        if (c < 'A' || c > 'Z') return false;
    return true;
}

// Converts an amount to smallest units; false if too many decimals.
static bool toUnits(const Decimal &a, int d, Mag &out) {
    size_t len = a.fp.size();
    while (len > 0 && a.fp[len - 1] == '0') len--;
    if (len > static_cast<size_t>(d)) return false;
    out = fromDigits(a.ip + a.fp.substr(0, len) + string(d - len, '0'));
    return true;
}

// ---------- State ----------

struct Account {
    string code;
    Num bal;
    Mag limit;
};

struct Rate {
    Mag value;
    size_t scale = 0;
};

static map<string, int> currencies;
static map<string, Account> accounts;
static map<pair<string, string>, Rate> rates;
static vector<std::function<void()>> undoLog;
static vector<size_t> marks;

static void setBalance(const string &name, Num value) {
    Account &acc = accounts.at(name);
    if (!marks.empty()) {
        undoLog.push_back([name, old = acc.bal]() { accounts.at(name).bal = old; });
    }
    acc.bal = std::move(value);
}

static bool fundsOk(const Account &acc, const Num &after) {
    return !(after.neg && cmpMag(after.m, acc.limit) > 0);
}

static const string OK = "OK";
static const string E_SYNTAX = "ERR SYNTAX";
static const string E_EXISTS = "ERR EXISTS";
static const string E_UNKNOWN = "ERR UNKNOWN";
static const string E_CURRENCY = "ERR CURRENCY";
static const string E_NORATE = "ERR NORATE";
static const string E_AMOUNT = "ERR AMOUNT";
static const string E_WEIGHT = "ERR WEIGHT";
static const string E_FUNDS = "ERR FUNDS";

static string execute(const vector<string> &f) {
    const string &cmd = f[0];
    size_t n = f.size();

    if (cmd == "CUR") {
        if (n != 3 || !isCode(f[1]) || f[2].size() != 1 || f[2][0] < '0' || f[2][0] > '8') return E_SYNTAX;
        if (currencies.count(f[1])) return E_EXISTS;
        string code = f[1];
        currencies[code] = f[2][0] - '0';
        if (!marks.empty()) undoLog.push_back([code]() { currencies.erase(code); });
        return OK;
    }

    if (cmd == "ACC") {
        if (n != 3 && n != 4) return E_SYNTAX;
        if (!isName(f[1]) || !isCode(f[2])) return E_SYNTAX;
        Decimal lim;
        if (n == 4 && !parseDecimal(f[3], lim)) return E_SYNTAX;
        if (accounts.count(f[1])) return E_EXISTS;
        auto c = currencies.find(f[2]);
        if (c == currencies.end()) return E_UNKNOWN;
        Account acc;
        acc.code = f[2];
        if (n == 4 && !toUnits(lim, c->second, acc.limit)) return E_AMOUNT;
        string name = f[1];
        accounts[name] = std::move(acc);
        if (!marks.empty()) undoLog.push_back([name]() { accounts.erase(name); });
        return OK;
    }

    if (cmd == "RATE") {
        if (n != 4 || !isCode(f[1]) || !isCode(f[2])) return E_SYNTAX;
        Decimal r;
        if (!parseDecimal(f[3], r) || r.fp.size() > 20) return E_SYNTAX;
        Rate rate;
        rate.value = fromDigits(r.ip + r.fp);
        rate.scale = r.fp.size();
        if (rate.value.empty()) return E_SYNTAX;
        if (!currencies.count(f[1]) || !currencies.count(f[2])) return E_UNKNOWN;
        pair<string, string> key{f[1], f[2]};
        if (!marks.empty()) {
            auto it = rates.find(key);
            if (it == rates.end()) {
                undoLog.push_back([key]() { rates.erase(key); });
            } else {
                undoLog.push_back([key, old = it->second]() { rates[key] = old; });
            }
        }
        rates[key] = std::move(rate);
        return OK;
    }

    if (cmd == "DEP" || cmd == "WD") {
        Decimal a;
        if (n != 3 || !isName(f[1]) || !parseDecimal(f[2], a)) return E_SYNTAX;
        auto it = accounts.find(f[1]);
        if (it == accounts.end()) return E_UNKNOWN;
        Mag units;
        if (!toUnits(a, currencies.at(it->second.code), units) || units.empty()) return E_AMOUNT;
        bool withdraw = cmd == "WD";
        Num after = addNum(it->second.bal, makeNum(withdraw, units));
        if (withdraw && !fundsOk(it->second, after)) return E_FUNDS;
        setBalance(f[1], std::move(after));
        return OK;
    }

    if (cmd == "XFER") {
        Decimal a;
        if (n != 4 || !isName(f[1]) || !isName(f[2]) || !parseDecimal(f[3], a)) return E_SYNTAX;
        auto x = accounts.find(f[1]);
        auto y = accounts.find(f[2]);
        if (x == accounts.end() || y == accounts.end()) return E_UNKNOWN;
        const string &cx = x->second.code;
        const string &cy = y->second.code;
        const Rate *rate = nullptr;
        bool divide = false;
        if (cx != cy) {
            auto r = rates.find({cx, cy});
            if (r != rates.end()) {
                rate = &r->second;
            } else {
                r = rates.find({cy, cx});
                if (r == rates.end()) return E_NORATE;
                rate = &r->second;
                divide = true;
            }
        }
        int dx = currencies.at(cx);
        int dy = currencies.at(cy);
        Mag units;
        if (!toUnits(a, dx, units) || units.empty()) return E_AMOUNT;
        Num after = addNum(x->second.bal, makeNum(true, units));
        if (!fundsOk(x->second, after)) return E_FUNDS;
        Mag received;
        if (!rate) {
            received = units;
        } else if (!divide) {
            Mag num = mulMag(mulMag(units, rate->value), pow10Mag(dy));
            received = roundDivHalfEven(num, pow10Mag(dx + rate->scale));
        } else {
            Mag num = mulMag(units, pow10Mag(rate->scale + dy));
            Mag den = mulMag(rate->value, pow10Mag(dx));
            received = roundDivHalfEven(num, den);
        }
        setBalance(f[1], std::move(after));
        setBalance(f[2], addNum(accounts.at(f[2]).bal, makeNum(false, received)));
        return OK;
    }

    if (cmd == "SPLIT") {
        Decimal a;
        if (n < 4 || !isName(f[1]) || !parseDecimal(f[2], a)) return E_SYNTAX;
        vector<string> names;
        vector<uint64_t> weights;
        for (size_t i = 3; i < n; i++) {
            size_t colon = f[i].find(':');
            if (colon == string::npos) return E_SYNTAX;
            string name = f[i].substr(0, colon);
            string w = f[i].substr(colon + 1);
            if (!isName(name) || !allDigits(w) || w.size() > 12) return E_SYNTAX;
            names.push_back(name);
            weights.push_back(std::stoull(w));
        }
        auto src = accounts.find(f[1]);
        if (src == accounts.end()) return E_UNKNOWN;
        for (const string &name : names)
            if (!accounts.count(name)) return E_UNKNOWN;
        for (const string &name : names)
            if (accounts.at(name).code != src->second.code) return E_CURRENCY;
        Mag units;
        if (!toUnits(a, currencies.at(src->second.code), units) || units.empty()) return E_AMOUNT;
        uint64_t total = 0;
        for (uint64_t w : weights) total += w;
        if (total == 0) return E_WEIGHT;
        Num after = addNum(src->second.bal, makeNum(true, units));
        if (!fundsOk(src->second, after)) return E_FUNDS;

        Mag totalMag = fromDigits(std::to_string(total));
        size_t k = names.size();
        vector<Mag> share(k), frac(k);
        Mag given;
        for (size_t i = 0; i < k; i++) {
            auto qr = divMod(mulMag(units, fromDigits(std::to_string(weights[i]))), totalMag);
            share[i] = std::move(qr.first);
            frac[i] = std::move(qr.second);
            given = addMag(given, share[i]);
        }
        Mag leftMag = subMag(units, given);
        // leftover is smaller than the number of recipients
        uint64_t left = 0;
        for (size_t i = leftMag.size(); i-- > 0;) left = left * BASE + leftMag[i];
        vector<size_t> order(k);
        for (size_t i = 0; i < k; i++) order[i] = i;
        std::stable_sort(order.begin(), order.end(),
                         [&](size_t p, size_t q) { return cmpMag(frac[p], frac[q]) > 0; });
        for (size_t i = 0; i < k && i < left; i++) share[order[i]] = addMag(share[order[i]], Mag{1});

        map<string, Mag> received;
        for (size_t i = 0; i < k; i++) {
            Mag &r = received[names[i]];
            r = addMag(r, share[i]);
        }
        setBalance(f[1], std::move(after));
        for (auto &[name, amount] : received) {
            if (amount.empty()) continue;
            setBalance(name, addNum(accounts.at(name).bal, makeNum(false, amount)));
        }
        return OK;
    }

    if (cmd == "INT") {
        if (n != 3 || !isName(f[1])) return E_SYNTAX;
        string p = f[2];
        bool neg = false;
        if (!p.empty() && p[0] == '-') {
            neg = true;
            p.erase(0, 1);
        }
        Decimal d;
        if (!parseDecimal(p, d) || d.fp.size() > 10) return E_SYNTAX;
        auto it = accounts.find(f[1]);
        if (it == accounts.end()) return E_UNKNOWN;
        const Num &bal = it->second.bal;
        Mag num = mulMag(bal.m, fromDigits(d.ip + d.fp));
        Mag interest = roundDivHalfEven(num, pow10Mag(d.fp.size() + 2));
        Num after = addNum(bal, makeNum(bal.neg != neg, interest));
        setBalance(f[1], std::move(after));
        return OK;
    }

    if (cmd == "BAL") {
        if (n != 2 || !isName(f[1])) return E_SYNTAX;
        auto it = accounts.find(f[1]);
        if (it == accounts.end()) return E_UNKNOWN;
        return formatNum(it->second.bal, currencies.at(it->second.code));
    }

    if (cmd == "TOTAL") {
        if (n != 2 || !isCode(f[1])) return E_SYNTAX;
        auto c = currencies.find(f[1]);
        if (c == currencies.end()) return E_UNKNOWN;
        Mag pos, negative;
        for (const auto &[name, acc] : accounts) {
            if (acc.code != f[1] || acc.bal.m.empty()) continue;
            if (acc.bal.neg)
                negative = addMag(negative, acc.bal.m);
            else
                pos = addMag(pos, acc.bal.m);
        }
        Num sum = addNum(makeNum(false, pos), makeNum(true, negative));
        return formatNum(sum, c->second);
    }

    if (cmd == "BEGIN") {
        if (n != 1) return E_SYNTAX;
        marks.push_back(undoLog.size());
        return OK;
    }

    if (cmd == "ROLLBACK") {
        if (n != 1) return E_SYNTAX;
        if (marks.empty()) return E_UNKNOWN;
        size_t mark = marks.back();
        while (undoLog.size() > mark) {
            undoLog.back()();
            undoLog.pop_back();
        }
        marks.pop_back();
        return OK;
    }

    if (cmd == "COMMIT") {
        if (n != 1) return E_SYNTAX;
        if (marks.empty()) return E_UNKNOWN;
        marks.pop_back();
        if (marks.empty()) undoLog.clear();
        return OK;
    }

    return E_SYNTAX;
}

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        vector<string> fields;
        size_t start = 0;
        while (true) {
            size_t sp = line.find(' ', start);
            if (sp == string::npos) {
                fields.push_back(line.substr(start));
                break;
            }
            fields.push_back(line.substr(start, sp - start));
            start = sp + 1;
        }
        std::cout << execute(fields) << '\n';
    }
    return 0;
}
