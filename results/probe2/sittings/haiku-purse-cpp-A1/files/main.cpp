// Multi-currency ledger with exact decimal arithmetic.
// Build: clang++ -std=c++23 -O2 -o main main.cpp
//
// All amounts are stored as integers in the smallest unit of their currency,
// using decimal digit strings as big integers (no leading zeros, zero = "0").

#include <algorithm>
#include <iostream>
#include <map>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

using namespace std;

// ---------------------------------------------------------------------------
// Unsigned big-integer helpers on decimal digit strings.
// ---------------------------------------------------------------------------

static string normMag(const string& s) {
    size_t i = s.find_first_not_of('0');
    if (i == string::npos) return "0";
    return s.substr(i);
}

static string zeros(int n) {
    return n > 0 ? string((size_t)n, '0') : string();
}

// Both arguments must be normalized.
static int cmpMag(const string& a, const string& b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    int c = a.compare(b);
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

static string addMag(const string& a, const string& b) {
    string r;
    int i = (int)a.size() - 1, j = (int)b.size() - 1, carry = 0;
    while (i >= 0 || j >= 0 || carry) {
        int s = carry;
        if (i >= 0) s += a[i--] - '0';
        if (j >= 0) s += b[j--] - '0';
        r.push_back(char('0' + s % 10));
        carry = s / 10;
    }
    reverse(r.begin(), r.end());
    return normMag(r);
}

// Requires a >= b.
static string subMag(const string& a, const string& b) {
    string r;
    int i = (int)a.size() - 1, j = (int)b.size() - 1, borrow = 0;
    while (i >= 0) {
        int d = (a[i--] - '0') - borrow;
        if (j >= 0) d -= (b[j--] - '0');
        if (d < 0) {
            d += 10;
            borrow = 1;
        } else {
            borrow = 0;
        }
        r.push_back(char('0' + d));
    }
    reverse(r.begin(), r.end());
    return normMag(r);
}

static string mulMag(const string& a, const string& b) {
    if (a == "0" || b == "0") return "0";
    size_t n = a.size(), m = b.size();
    vector<int> r(n + m, 0);  // r[k] = coefficient of 10^k
    for (size_t i = 0; i < n; ++i) {
        int da = a[n - 1 - i] - '0';
        for (size_t j = 0; j < m; ++j) r[i + j] += da * (b[m - 1 - j] - '0');
    }
    int carry = 0;
    for (size_t k = 0; k < n + m; ++k) {
        int v = r[k] + carry;
        r[k] = v % 10;
        carry = v / 10;
    }
    string s;
    s.reserve(n + m);
    for (size_t k = n + m; k-- > 0;) s.push_back(char('0' + r[k]));
    return normMag(s);
}

// a * d for a single digit d in 0..9.
static string mulDigit(const string& a, int d) {
    if (d == 0 || a == "0") return "0";
    string r;
    int carry = 0;
    for (size_t i = a.size(); i-- > 0;) {
        int v = (a[i] - '0') * d + carry;
        r.push_back(char('0' + v % 10));
        carry = v / 10;
    }
    while (carry) {
        r.push_back(char('0' + carry % 10));
        carry /= 10;
    }
    reverse(r.begin(), r.end());
    return normMag(r);
}

// Long division. b must be nonzero. Returns (quotient, remainder).
static pair<string, string> divmodMag(const string& a, const string& b) {
    string q, rem = "0";
    for (char c : a) {
        if (rem == "0") rem.assign(1, c);
        else rem.push_back(c);
        int d = 0;
        for (int t = 9; t >= 1; --t) {
            string p = mulDigit(b, t);
            if (cmpMag(p, rem) <= 0) {
                d = t;
                rem = subMag(rem, p);
                break;
            }
        }
        q.push_back(char('0' + d));
    }
    return {normMag(q), normMag(rem)};
}

// num / den rounded half-to-even. den must be nonzero.
static string roundDivMag(const string& num, const string& den) {
    auto qr = divmodMag(num, den);
    const string& q = qr.first;
    string r2 = addMag(qr.second, qr.second);
    int c = cmpMag(r2, den);
    bool up = c > 0 || (c == 0 && ((q.back() - '0') % 2 == 1));
    return up ? addMag(q, "1") : q;
}

// M / 10^e rounded half-to-even (M is an unsigned magnitude).
static string roundDivPow10(const string& M0, int e) {
    string M = normMag(M0);
    if (e <= 0) return M;
    string p = M;
    if ((int)p.size() < e) p = zeros(e - (int)p.size()) + p;
    string head = p.substr(0, p.size() - (size_t)e);
    string tail = p.substr(p.size() - (size_t)e);
    bool up;
    if (tail[0] > '5') {
        up = true;
    } else if (tail[0] < '5') {
        up = false;
    } else if (tail.find_first_not_of('0', 1) != string::npos) {
        up = true;
    } else {
        up = !head.empty() && ((head.back() - '0') % 2 == 1);
    }
    head = normMag(head);
    return up ? addMag(head, "1") : head;
}

// ---------------------------------------------------------------------------
// Signed big integers.
// ---------------------------------------------------------------------------

struct SInt {
    bool neg = false;
    string mag = "0";
};

static SInt mkS(bool neg, const string& mag) {
    SInt s;
    s.mag = normMag(mag);
    s.neg = neg && s.mag != "0";
    return s;
}

static SInt addS(const SInt& a, const SInt& b) {
    if (a.neg == b.neg) return mkS(a.neg, addMag(a.mag, b.mag));
    int c = cmpMag(a.mag, b.mag);
    if (c == 0) return SInt{};
    if (c > 0) return mkS(a.neg, subMag(a.mag, b.mag));
    return mkS(b.neg, subMag(b.mag, a.mag));
}

static SInt subS(const SInt& a, const SInt& b) {
    return addS(a, mkS(!b.neg, b.mag));
}

// True if balance is not below minus the limit (limit is a magnitude).
static bool fundsOK(const SInt& bal, const string& limit) {
    return !bal.neg || cmpMag(bal.mag, limit) <= 0;
}

// Prints a value with exactly `dec` decimals.
static string fmtS(const SInt& v, int dec) {
    string m = v.mag;
    size_t need = (size_t)dec + 1;
    if (m.size() < need) m = zeros((int)(need - m.size())) + m;
    size_t split = m.size() - (size_t)dec;
    string res;
    if (v.neg) res = "-";
    res += normMag(m.substr(0, split));
    if (dec > 0) {
        res += '.';
        res += m.substr(split);
    }
    return res;
}

// ---------------------------------------------------------------------------
// Input parsing helpers.
// ---------------------------------------------------------------------------

static bool isDigitChar(char c) { return c >= '0' && c <= '9'; }
static bool isUpperChar(char c) { return c >= 'A' && c <= 'Z'; }
static bool isAlnumChar(char c) {
    return isDigitChar(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool isDigits(const string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!isDigitChar(c)) return false;
    return true;
}

static bool validName(const string& s) {
    if (s.empty() || s.size() > 12) return false;
    for (char c : s)
        if (!isAlnumChar(c)) return false;
    return true;
}

static bool validCode(const string& s) {
    if (s.size() != 3) return false;
    for (char c : s)
        if (!isUpperChar(c)) return false;
    return true;
}

// Decimal literal: digits, optionally followed by '.' and digits.
struct Dec {
    string ip;
    string fp;
};

static bool parseDec(const string& s, Dec& d) {
    size_t dot = s.find('.');
    if (dot == string::npos) {
        d.ip = s;
        d.fp.clear();
        return isDigits(d.ip);
    }
    d.ip = s.substr(0, dot);
    d.fp = s.substr(dot + 1);
    return isDigits(d.ip) && isDigits(d.fp);
}

// Converts an amount to smallest units of a currency with `dec` decimals.
// Returns false if the amount has more significant decimals than allowed.
static bool toUnits(const Dec& d, int dec, string& out) {
    string f = d.fp;
    while (!f.empty() && f.back() == '0') f.pop_back();
    if ((int)f.size() > dec) return false;
    out = normMag(d.ip + f + zeros(dec - (int)f.size()));
    return true;
}

static vector<string> splitSpaces(const string& s) {
    vector<string> r;
    string cur;
    for (char c : s) {
        if (c == ' ') {
            r.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    r.push_back(cur);
    return r;
}

// ---------------------------------------------------------------------------
// Ledger state.
// ---------------------------------------------------------------------------

struct Account {
    string cur;
    string limit = "0";  // magnitude in smallest units
    SInt bal;
};

struct Rate {
    string R;  // rate = R / 10^k
    int k = 0;
};

using RateKey = pair<string, string>;

static map<string, int> curs;          // code -> decimals
static map<string, Account> accs;      // name -> account
static map<RateKey, Rate> rates;       // (from, to) -> rate

// Undo journal for transactions. Each entry stores the prior state of one map
// entry; rollback replays them in reverse order.
struct Undo {
    int kind = 0;  // 0 currency, 1 account, 2 rate
    string s1, s2;
    bool existed = false;
    int dec = 0;
    Account acc;
    Rate rate;
};

static vector<Undo> journal;
static vector<size_t> marks;  // journal size at each open BEGIN

static bool journaling() { return !marks.empty(); }

static void recCur(const string& code) {
    if (!journaling()) return;
    Undo u;
    u.kind = 0;
    u.s1 = code;
    auto it = curs.find(code);
    if (it != curs.end()) {
        u.existed = true;
        u.dec = it->second;
    }
    journal.push_back(std::move(u));
}

static void recAcc(const string& name) {
    if (!journaling()) return;
    Undo u;
    u.kind = 1;
    u.s1 = name;
    auto it = accs.find(name);
    if (it != accs.end()) {
        u.existed = true;
        u.acc = it->second;
    }
    journal.push_back(std::move(u));
}

static void recRate(const string& from, const string& to) {
    if (!journaling()) return;
    Undo u;
    u.kind = 2;
    u.s1 = from;
    u.s2 = to;
    auto it = rates.find(RateKey(from, to));
    if (it != rates.end()) {
        u.existed = true;
        u.rate = it->second;
    }
    journal.push_back(std::move(u));
}

static void undoOne(const Undo& u) {
    if (u.kind == 0) {
        if (u.existed) curs[u.s1] = u.dec;
        else curs.erase(u.s1);
    } else if (u.kind == 1) {
        if (u.existed) accs[u.s1] = u.acc;
        else accs.erase(u.s1);
    } else {
        RateKey key(u.s1, u.s2);
        if (u.existed) rates[key] = u.rate;
        else rates.erase(key);
    }
}

// ---------------------------------------------------------------------------
// Commands. Each validates everything before changing any state.
// ---------------------------------------------------------------------------

static string doCur(const vector<string>& f) {
    if (f.size() != 3) return "ERR SYNTAX";
    const string& code = f[1];
    const string& digs = f[2];
    if (!validCode(code) || digs.size() != 1 || digs[0] < '0' || digs[0] > '8')
        return "ERR SYNTAX";
    if (curs.count(code)) return "ERR EXISTS";
    recCur(code);
    curs[code] = digs[0] - '0';
    return "OK";
}

static string doAcc(const vector<string>& f) {
    if (f.size() != 3 && f.size() != 4) return "ERR SYNTAX";
    const string& name = f[1];
    const string& code = f[2];
    if (!validName(name) || !validCode(code)) return "ERR SYNTAX";
    bool hasLimit = f.size() == 4;
    Dec lim;
    if (hasLimit && !parseDec(f[3], lim)) return "ERR SYNTAX";
    if (accs.count(name)) return "ERR EXISTS";
    auto cit = curs.find(code);
    if (cit == curs.end()) return "ERR UNKNOWN";
    string limit = "0";
    if (hasLimit && !toUnits(lim, cit->second, limit)) return "ERR AMOUNT";
    Account a;
    a.cur = code;
    a.limit = limit;
    recAcc(name);
    accs[name] = a;
    return "OK";
}

static string doRate(const vector<string>& f) {
    if (f.size() != 4) return "ERR SYNTAX";
    if (!validCode(f[1]) || !validCode(f[2])) return "ERR SYNTAX";
    Dec d;
    if (!parseDec(f[3], d) || d.fp.size() > 20) return "ERR SYNTAX";
    string R = normMag(d.ip + d.fp);
    if (R == "0") return "ERR SYNTAX";
    if (!curs.count(f[1]) || !curs.count(f[2])) return "ERR UNKNOWN";
    recRate(f[1], f[2]);
    Rate rt;
    rt.R = R;
    rt.k = (int)d.fp.size();
    rates[RateKey(f[1], f[2])] = rt;
    return "OK";
}

// DEP (deposit = true) and WD (deposit = false).
static string doMove(const vector<string>& f, bool deposit) {
    if (f.size() != 3 || !validName(f[1])) return "ERR SYNTAX";
    Dec d;
    if (!parseDec(f[2], d)) return "ERR SYNTAX";
    auto it = accs.find(f[1]);
    if (it == accs.end()) return "ERR UNKNOWN";
    string T;
    if (!toUnits(d, curs.at(it->second.cur), T) || T == "0") return "ERR AMOUNT";
    SInt amt = mkS(false, T);
    SInt nb = deposit ? addS(it->second.bal, amt) : subS(it->second.bal, amt);
    if (!deposit && !fundsOK(nb, it->second.limit)) return "ERR FUNDS";
    recAcc(f[1]);
    it->second.bal = nb;
    return "OK";
}

static string doXfer(const vector<string>& f) {
    if (f.size() != 4) return "ERR SYNTAX";
    if (!validName(f[1]) || !validName(f[2])) return "ERR SYNTAX";
    Dec d;
    if (!parseDec(f[3], d)) return "ERR SYNTAX";
    auto ia = accs.find(f[1]);
    if (ia == accs.end()) return "ERR UNKNOWN";
    auto ib = accs.find(f[2]);
    if (ib == accs.end()) return "ERR UNKNOWN";
    const string ca = ia->second.cur;
    const string cb = ib->second.cur;

    bool multiply = false;
    Rate rt;
    if (ca != cb) {
        auto r1 = rates.find(RateKey(ca, cb));
        if (r1 != rates.end()) {
            multiply = true;
            rt = r1->second;
        } else {
            auto r2 = rates.find(RateKey(cb, ca));
            if (r2 == rates.end()) return "ERR NORATE";
            rt = r2->second;
        }
    }

    int da = curs.at(ca), db = curs.at(cb);
    string T;
    if (!toUnits(d, da, T) || T == "0") return "ERR AMOUNT";
    SInt newA = subS(ia->second.bal, mkS(false, T));
    if (!fundsOK(newA, ia->second.limit)) return "ERR FUNDS";

    string C;
    if (ca == cb) {
        C = T;
    } else if (multiply) {
        // T/10^da * R/10^k * 10^db  =  T * R * 10^db / 10^(da+k)
        C = roundDivPow10(mulMag(T, rt.R) + zeros(db), da + rt.k);
    } else {
        // T/10^da / (R/10^k) * 10^db  =  T * 10^(k+db) / (R * 10^da)
        string num = T + zeros(rt.k + db);
        string den = rt.R + zeros(da);
        C = roundDivMag(num, den);
    }

    recAcc(f[1]);
    ia->second.bal = newA;
    recAcc(f[2]);
    ib->second.bal = addS(ib->second.bal, mkS(false, C));
    return "OK";
}

static string doSplit(const vector<string>& f) {
    if (f.size() < 4) return "ERR SYNTAX";
    if (!validName(f[1])) return "ERR SYNTAX";
    Dec d;
    if (!parseDec(f[2], d)) return "ERR SYNTAX";
    vector<string> names, weights;
    for (size_t i = 3; i < f.size(); ++i) {
        size_t c = f[i].find(':');
        if (c == string::npos) return "ERR SYNTAX";
        string nm = f[i].substr(0, c);
        string w = f[i].substr(c + 1);
        if (!validName(nm) || !isDigits(w) || w.size() > 12) return "ERR SYNTAX";
        names.push_back(nm);
        weights.push_back(normMag(w));
    }

    auto ia = accs.find(f[1]);
    if (ia == accs.end()) return "ERR UNKNOWN";
    vector<map<string, Account>::iterator> its;
    for (const string& nm : names) {
        auto it = accs.find(nm);
        if (it == accs.end()) return "ERR UNKNOWN";
        its.push_back(it);
    }
    const string ca = ia->second.cur;
    for (const auto& it : its)
        if (it->second.cur != ca) return "ERR CURRENCY";

    int da = curs.at(ca);
    string T;
    if (!toUnits(d, da, T) || T == "0") return "ERR AMOUNT";

    string W = "0";
    for (const string& w : weights) W = addMag(W, w);
    if (W == "0") return "ERR WEIGHT";

    SInt newA = subS(ia->second.bal, mkS(false, T));
    if (!fundsOK(newA, ia->second.limit)) return "ERR FUNDS";

    // Largest-remainder allocation, per listed entry.
    size_t n = weights.size();
    vector<string> share(n), rem(n);
    string sumQ = "0";
    for (size_t i = 0; i < n; ++i) {
        auto qr = divmodMag(mulMag(T, weights[i]), W);
        share[i] = qr.first;
        rem[i] = qr.second;
        sumQ = addMag(sumQ, qr.first);
    }
    string leftStr = subMag(T, sumQ);
    size_t left = 0;
    for (char c : leftStr) left = left * 10 + (size_t)(c - '0');

    vector<size_t> order(n);
    iota(order.begin(), order.end(), size_t(0));
    stable_sort(order.begin(), order.end(), [&rem](size_t x, size_t y) {
        return cmpMag(rem[x], rem[y]) > 0;
    });
    for (size_t k = 0; k < left && k < n; ++k)
        share[order[k]] = addMag(share[order[k]], "1");

    recAcc(f[1]);
    ia->second.bal = newA;
    for (size_t i = 0; i < n; ++i) {
        recAcc(names[i]);
        Account& acc = its[i]->second;
        acc.bal = addS(acc.bal, mkS(false, share[i]));
    }
    return "OK";
}

static string doInt(const vector<string>& f) {
    if (f.size() != 3 || !validName(f[1])) return "ERR SYNTAX";
    string s = f[2];
    bool neg = false;
    if (!s.empty() && s[0] == '-') {
        neg = true;
        s.erase(0, 1);
    }
    Dec d;
    if (!parseDec(s, d) || d.fp.size() > 10) return "ERR SYNTAX";
    auto it = accs.find(f[1]);
    if (it == accs.end()) return "ERR UNKNOWN";
    // percent = P / 10^10, interest = balance * percent / 100 = B * P / 10^12
    string P = normMag(d.ip + d.fp + zeros(10 - (int)d.fp.size()));
    string M = roundDivPow10(mulMag(it->second.bal.mag, P), 12);
    SInt interest = mkS(neg != it->second.bal.neg, M);
    recAcc(f[1]);
    it->second.bal = addS(it->second.bal, interest);
    return "OK";
}

static string doBal(const vector<string>& f) {
    if (f.size() != 2 || !validName(f[1])) return "ERR SYNTAX";
    auto it = accs.find(f[1]);
    if (it == accs.end()) return "ERR UNKNOWN";
    return fmtS(it->second.bal, curs.at(it->second.cur));
}

static string doTotal(const vector<string>& f) {
    if (f.size() != 2 || !validCode(f[1])) return "ERR SYNTAX";
    auto cit = curs.find(f[1]);
    if (cit == curs.end()) return "ERR UNKNOWN";
    SInt tot;
    for (const auto& kv : accs)
        if (kv.second.cur == f[1]) tot = addS(tot, kv.second.bal);
    return fmtS(tot, cit->second);
}

static string execute(const vector<string>& f) {
    const string& c = f[0];
    if (c == "CUR") return doCur(f);
    if (c == "ACC") return doAcc(f);
    if (c == "RATE") return doRate(f);
    if (c == "DEP") return doMove(f, true);
    if (c == "WD") return doMove(f, false);
    if (c == "XFER") return doXfer(f);
    if (c == "SPLIT") return doSplit(f);
    if (c == "INT") return doInt(f);
    if (c == "BAL") return doBal(f);
    if (c == "TOTAL") return doTotal(f);
    if (c == "BEGIN") {
        if (f.size() != 1) return "ERR SYNTAX";
        marks.push_back(journal.size());
        return "OK";
    }
    if (c == "ROLLBACK") {
        if (f.size() != 1) return "ERR SYNTAX";
        if (marks.empty()) return "ERR UNKNOWN";
        size_t m = marks.back();
        marks.pop_back();
        while (journal.size() > m) {
            undoOne(journal.back());
            journal.pop_back();
        }
        if (marks.empty()) journal.clear();
        return "OK";
    }
    if (c == "COMMIT") {
        if (f.size() != 1) return "ERR SYNTAX";
        if (marks.empty()) return "ERR UNKNOWN";
        marks.pop_back();
        if (marks.empty()) journal.clear();
        return "OK";
    }
    return "ERR SYNTAX";
}

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);
    string line;
    while (getline(cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        cout << execute(splitSpaces(line)) << '\n';
    }
    return 0;
}
