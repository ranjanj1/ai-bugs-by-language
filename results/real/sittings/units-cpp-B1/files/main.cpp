// A calculator that knows units.
// Exact rational arithmetic on arbitrary-precision integers; dimensions are
// rational exponents of the seven base units.

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace std;

// ============================================================================
// Magnitudes: little-endian vectors of base-1e9 limbs (no leading zero limbs).
// ============================================================================
typedef vector<uint32_t> Mag;
static const uint32_t BASE = 1000000000u;

static void trimMag(Mag& a) {
    while (!a.empty() && a.back() == 0) a.pop_back();
}

static int cmpMag(const Mag& a, const Mag& b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    for (size_t i = a.size(); i-- > 0;)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

static Mag addMag(const Mag& a, const Mag& b) {
    Mag r(max(a.size(), b.size()) + 1, 0);
    uint64_t carry = 0;
    for (size_t i = 0; i < r.size(); ++i) {
        uint64_t s = carry;
        if (i < a.size()) s += a[i];
        if (i < b.size()) s += b[i];
        r[i] = (uint32_t)(s % BASE);
        carry = s / BASE;
    }
    trimMag(r);
    return r;
}

// requires a >= b
static Mag subMag(const Mag& a, const Mag& b) {
    Mag r(a.size(), 0);
    int64_t borrow = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        int64_t s = (int64_t)a[i] - borrow - (i < b.size() ? (int64_t)b[i] : 0);
        if (s < 0) {
            s += BASE;
            borrow = 1;
        } else {
            borrow = 0;
        }
        r[i] = (uint32_t)s;
    }
    trimMag(r);
    return r;
}

static Mag mulSmall(const Mag& a, uint32_t m) {
    Mag r(a.size() + 1, 0);
    uint64_t carry = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        uint64_t cur = (uint64_t)a[i] * m + carry;
        r[i] = (uint32_t)(cur % BASE);
        carry = cur / BASE;
    }
    r[a.size()] = (uint32_t)carry;
    trimMag(r);
    return r;
}

static Mag mulMag(const Mag& a, const Mag& b) {
    if (a.empty() || b.empty()) return Mag();
    Mag r(a.size() + b.size(), 0);
    for (size_t i = 0; i < a.size(); ++i) {
        uint64_t carry = 0;
        for (size_t j = 0; j < b.size(); ++j) {
            uint64_t cur = r[i + j] + (uint64_t)a[i] * b[j] + carry;
            r[i + j] = (uint32_t)(cur % BASE);
            carry = cur / BASE;
        }
        r[i + b.size()] = (uint32_t)carry;
    }
    trimMag(r);
    return r;
}

// q = a / b, r = a % b. b must be nonzero. q and r must not alias a or b.
static void divmodMag(const Mag& a, const Mag& b, Mag& q, Mag& r) {
    if (cmpMag(a, b) < 0) {
        q.clear();
        r = a;
        return;
    }
    if (b.size() == 1) {
        uint64_t d = b[0], rem = 0;
        q.assign(a.size(), 0);
        for (size_t i = a.size(); i-- > 0;) {
            uint64_t cur = rem * BASE + a[i];
            q[i] = (uint32_t)(cur / d);
            rem = cur % d;
        }
        trimMag(q);
        r.clear();
        if (rem) r.push_back((uint32_t)rem);
        return;
    }
    q.assign(a.size(), 0);
    Mag rem;
    for (size_t i = a.size(); i-- > 0;) {
        rem.insert(rem.begin(), a[i]);
        trimMag(rem);
        if (cmpMag(rem, b) < 0) {
            q[i] = 0;
            continue;
        }
        uint32_t lo = 0, hi = BASE - 1;
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo + 1) / 2;
            if (cmpMag(mulSmall(b, mid), rem) <= 0)
                lo = mid;
            else
                hi = mid - 1;
        }
        q[i] = lo;
        rem = subMag(rem, mulSmall(b, lo));
    }
    trimMag(q);
    r = rem;
}

static Mag gcdMag(Mag a, Mag b) {
    while (!b.empty()) {
        Mag q, r;
        divmodMag(a, b, q, r);
        a = std::move(b);
        b = std::move(r);
    }
    return a;
}

static Mag magFromDigits(const string& s) {
    Mag r;
    for (long long end = (long long)s.size(); end > 0; end -= 9) {
        long long st = max(0LL, end - 9);
        uint32_t v = 0;
        for (long long i = st; i < end; ++i) v = v * 10 + (uint32_t)(s[(size_t)i] - '0');
        r.push_back(v);
    }
    trimMag(r);
    return r;
}

// 10^k for k >= 0
static Mag pow10Mag(long long k) {
    Mag r((size_t)(k / 9), 0);
    uint32_t t = 1;
    for (long long i = 0; i < k % 9; ++i) t *= 10;
    r.push_back(t);
    return r;
}

static string magStr(const Mag& a) {
    if (a.empty()) return "0";
    string s = to_string(a.back());
    for (size_t i = a.size() - 1; i-- > 0;) {
        string part = to_string(a[i]);
        s += string(9 - part.size(), '0') + part;
    }
    return s;
}

// number of decimal digits of a magnitude (0 for zero)
static long long ndig(const Mag& a) {
    if (a.empty()) return 0;
    return (long long)(a.size() - 1) * 9 + (long long)to_string(a.back()).size();
}

// ============================================================================
// Errors
// ============================================================================
struct Err {
    string kind;
};
[[noreturn]] static void fail(const char* k) { throw Err{string(k)}; }

// ============================================================================
// Signed big integers
// ============================================================================
struct Big {
    bool neg = false;
    Mag m;
    Big() {}
    Big(bool n, Mag mm) : neg(n), m(std::move(mm)) {
        trimMag(m);
        if (m.empty()) neg = false;
    }
    static Big fromU(uint64_t v) {
        Mag r;
        while (v) {
            r.push_back((uint32_t)(v % BASE));
            v /= BASE;
        }
        return Big(false, r);
    }
};

static Big bigOne() { return Big::fromU(1); }

static Big bigNeg(Big a) {
    if (!a.m.empty()) a.neg = !a.neg;
    return a;
}

static Big bigAdd(const Big& a, const Big& b) {
    if (a.neg == b.neg) return Big(a.neg, addMag(a.m, b.m));
    int c = cmpMag(a.m, b.m);
    if (c == 0) return Big();
    if (c > 0) return Big(a.neg, subMag(a.m, b.m));
    return Big(b.neg, subMag(b.m, a.m));
}

static Big bigSub(const Big& a, const Big& b) { return bigAdd(a, bigNeg(b)); }

static Big bigMul(const Big& a, const Big& b) { return Big(a.neg != b.neg, mulMag(a.m, b.m)); }

static int bigCmp(const Big& a, const Big& b) {
    if (a.neg != b.neg) return a.neg ? -1 : 1;
    int c = cmpMag(a.m, b.m);
    return a.neg ? -c : c;
}

static string bigStr(const Big& a) { return string(a.neg ? "-" : "") + magStr(a.m); }

// Value of a small integer (caller guarantees it is small).
static long long bigSmall(const Big& a) {
    long long v = 0;
    for (size_t i = a.m.size(); i-- > 0;) v = v * (long long)BASE + a.m[i];
    return a.neg ? -v : v;
}

// true if 0 <= a <= lim
static bool bigSmallBelow(const Big& a, long long lim) {
    if (a.neg || a.m.size() > 1) return false;
    long long v = a.m.empty() ? 0 : a.m[0];
    return v <= lim;
}

// ============================================================================
// Exact rationals (denominator > 0, always reduced)
// ============================================================================
struct Rat {
    Big n, d;
    Rat() : n(), d(bigOne()) {}  // zero
};

static Rat makeRat(Big n, Big d) {
    if (d.neg) {
        d.neg = false;
        n = bigNeg(n);
    }
    if (n.m.empty()) return Rat();
    Mag g = gcdMag(n.m, d.m);
    if (!(g.size() == 1 && g[0] == 1)) {
        Mag q, r;
        divmodMag(n.m, g, q, r);
        n.m = q;
        divmodMag(d.m, g, q, r);
        d.m = q;
    }
    Rat res;
    res.n = n;
    res.d = d;
    return res;
}

static bool ratZero(const Rat& a) { return a.n.m.empty(); }
static bool ratIsNeg(const Rat& a) { return a.n.neg; }
static bool ratIsInt(const Rat& a) { return a.d.m.size() == 1 && a.d.m[0] == 1; }
static bool ratEqual(const Rat& a, const Rat& b) {
    return a.n.neg == b.n.neg && a.n.m == b.n.m && a.d.m == b.d.m;
}

static Rat ratFromInt(long long v) {
    Rat r;
    uint64_t u = v < 0 ? (uint64_t)(-v) : (uint64_t)v;
    r.n = Big::fromU(u);
    if (v < 0) r.n = bigNeg(r.n);
    return r;
}

static Rat ratAdd(const Rat& a, const Rat& b) {
    return makeRat(bigAdd(bigMul(a.n, b.d), bigMul(b.n, a.d)), bigMul(a.d, b.d));
}
static Rat ratSub(const Rat& a, const Rat& b) {
    return makeRat(bigSub(bigMul(a.n, b.d), bigMul(b.n, a.d)), bigMul(a.d, b.d));
}
static Rat ratMul(const Rat& a, const Rat& b) { return makeRat(bigMul(a.n, b.n), bigMul(a.d, b.d)); }
// b must be nonzero
static Rat ratDiv(const Rat& a, const Rat& b) { return makeRat(bigMul(a.n, b.d), bigMul(a.d, b.n)); }
static Rat ratNeg(Rat a) {
    a.n = bigNeg(a.n);
    return a;
}
static Rat ratAbs(Rat a) {
    a.n.neg = false;
    return a;
}
static int ratCmp(const Rat& a, const Rat& b) { return bigCmp(bigMul(a.n, b.d), bigMul(b.n, a.d)); }

// 10^k as a rational (k may be negative)
static Rat pow10Rat(long long k) {
    if (k >= 0) return makeRat(Big(false, pow10Mag(k)), bigOne());
    return makeRat(bigOne(), Big(false, pow10Mag(-k)));
}

// x^k for an integer k; x^0 = 1; zero to a negative power is DIVZERO.
static Rat ratIpow(const Rat& x, long long k) {
    if (k == 0) return ratFromInt(1);
    if (ratZero(x)) {
        if (k < 0) fail("DIVZERO");
        return Rat();
    }
    unsigned long long kk = (unsigned long long)(k < 0 ? -k : k);
    Big pn = bigOne(), pd = bigOne();
    for (unsigned long long i = 0; i < kk; ++i) {
        pn = bigMul(pn, x.n);
        pd = bigMul(pd, x.d);
    }
    // x is reduced, so pn/pd is reduced too
    if (k < 0) swap(pn, pd);
    if (pd.neg) {
        pd.neg = false;
        pn = bigNeg(pn);
    }
    Rat r;
    r.n = pn;
    r.d = pd;
    return r;
}

// Exact integer q-th root of a magnitude (q >= 2), or nullopt if not exact.
static optional<Mag> exactRoot(const Mag& A, int q) {
    if (A.empty()) return Mag();
    long long dg = ndig(A);
    long long e = (dg + q - 1) / q;
    Mag x = pow10Mag(e);  // x >= floor(root)
    Mag qm{(uint32_t)q};
    while (true) {
        Mag xp{1u};
        for (int i = 0; i < q - 1; ++i) xp = mulMag(xp, x);
        Mag t, rem;
        divmodMag(A, xp, t, rem);
        Mag y = addMag(mulSmall(x, (uint32_t)(q - 1)), t);
        Mag yq, yr;
        divmodMag(y, qm, yq, yr);
        if (cmpMag(yq, x) >= 0) break;
        x = yq;
    }
    Mag p{1u};
    for (int i = 0; i < q; ++i) p = mulMag(p, x);
    if (cmpMag(p, A) == 0) return x;
    return nullopt;
}

// Exact rational root w^(1/q) for q >= 2, or nullopt if not exact.
// Caller handles the sign rules (even root of negative -> DOMAIN).
static optional<Rat> rootRat(const Rat& w, int q) {
    auto rn = exactRoot(w.n.m, q);
    if (!rn) return nullopt;
    auto rd = exactRoot(w.d.m, q);
    if (!rd) return nullopt;
    return makeRat(Big(w.n.neg, *rn), Big(false, *rd));
}

// ============================================================================
// Number formatting
// ============================================================================

// Round a non-negative rational to 12 significant digits, half to even.
// Returns (M, E) with value = M * 10^E, M having at most 12 digits.
static pair<Mag, long long> round12(const Rat& a) {
    if (ratZero(a)) return {Mag(), 0LL};
    long long e = ndig(a.n.m) - ndig(a.d.m);
    while (ratCmp(a, pow10Rat(e)) < 0) --e;
    while (ratCmp(a, pow10Rat(e + 1)) >= 0) ++e;
    // now 10^e <= a < 10^(e+1); scale to [1e11, 1e12)
    long long s = 11 - e;
    Big num = a.n, den = a.d;
    if (s >= 0)
        num = bigMul(num, Big(false, pow10Mag(s)));
    else
        den = bigMul(den, Big(false, pow10Mag(-s)));
    Mag q, r;
    divmodMag(num.m, den.m, q, r);
    int c = cmpMag(addMag(r, r), den.m);
    if (c > 0 || (c == 0 && !q.empty() && (q[0] & 1u))) q = addMag(q, Mag{1u});
    long long E = e - 11;
    if (cmpMag(q, pow10Mag(12)) >= 0) {
        q = pow10Mag(11);
        E += 1;
    }
    return {q, E};
}

// Format a rational as the task requires (12 significant digits, no trailing
// zeros, exponent form outside [1e-6, 1e15)).
static string formatNum(const Rat& x) {
    if (ratZero(x)) return "0";
    bool neg = x.n.neg;
    Rat a = ratAbs(x);
    auto [M, E0] = round12(a);
    long long E = E0;
    string D = magStr(M);
    while (D.size() > 1 && D.back() == '0') {
        D.pop_back();
        ++E;
    }
    long long nd = (long long)D.size();
    long long X = E + nd - 1;  // exponent of the first digit
    string body;
    if (X < -6 || X > 14) {
        body = D.substr(0, 1);
        if (nd > 1) body += "." + D.substr(1);
        body += "e" + to_string(X);
    } else if (E >= 0) {
        body = D + string((size_t)E, '0');
    } else {
        long long k = -E;
        if (nd > k) {
            body = D.substr(0, (size_t)(nd - k)) + "." + D.substr((size_t)(nd - k));
        } else {
            body = "0." + string((size_t)(k - nd), '0') + D;
        }
    }
    return string(neg ? "-" : "") + body;
}

// X / 10^K as a plain decimal without trailing zeros.
static string decStr(const Mag& X, long long K) {
    string s = magStr(X);
    if (K == 0) return s;
    if ((long long)s.size() <= K) s = string((size_t)(K + 1) - s.size(), '0') + s;
    size_t split = s.size() - (size_t)K;
    string ip = s.substr(0, split), fp = s.substr(split);
    while (!fp.empty() && fp.back() == '0') fp.pop_back();
    return fp.empty() ? ip : ip + "." + fp;
}

// ============================================================================
// Quantities, units, prefixes, variables
// ============================================================================
static const char* const BNAMES[7] = {"m", "kg", "s", "A", "K", "mol", "bit"};

static int baseIdx(const string& s) {
    for (int i = 0; i < 7; ++i)
        if (s == BNAMES[i]) return i;
    return -1;
}

struct Q {
    Rat v;
    array<Rat, 7> dim;
};

static map<string, Q> unitDefs;
static map<string, Rat> prefixDefs;
static map<string, Q> varDefs;

static bool dimEq(const array<Rat, 7>& a, const array<Rat, 7>& b) {
    for (int i = 0; i < 7; ++i)
        if (!ratEqual(a[i], b[i])) return false;
    return true;
}

static bool dimZero(const array<Rat, 7>& a) {
    for (int i = 0; i < 7; ++i)
        if (!ratZero(a[i])) return false;
    return true;
}

static optional<Q> directUnit(const string& name) {
    int b = baseIdx(name);
    if (b >= 0) {
        Q q;
        q.v = ratFromInt(1);
        q.dim[b] = ratFromInt(1);
        return q;
    }
    auto it = unitDefs.find(name);
    if (it != unitDefs.end()) return it->second;
    return nullopt;
}

// name = prefix + unit (exactly one prefix); longest prefix wins.
static optional<Q> prefixSplit(const string& name) {
    for (size_t i = name.size(); i-- > 1;) {
        string pre = name.substr(0, i), rest = name.substr(i);
        auto pit = prefixDefs.find(pre);
        if (pit == prefixDefs.end()) continue;
        auto u = directUnit(rest);
        if (!u) continue;
        Q r = *u;
        r.v = ratMul(pit->second, r.v);
        return r;
    }
    return nullopt;
}

static optional<Q> resolveUnit(const string& name) {
    if (auto d = directUnit(name)) return d;
    if (auto p = prefixSplit(name)) return p;
    if (name.size() > 1 && name.back() == 's') {
        string s2 = name.substr(0, name.size() - 1);
        if (auto d = directUnit(s2)) return d;
        if (auto p = prefixSplit(s2)) return p;
    }
    return nullopt;
}

// ============================================================================
// Lexer
// ============================================================================
enum TT { T_NUM, T_IDENT, T_VAR, T_PER, T_IN, T_OP, T_LP, T_RP, T_COMMA, T_EQ, T_END };

struct Tok {
    TT t = T_END;
    string text;
    Rat val;
    bool intLit = false;
};

static bool isDig(char c) { return c >= '0' && c <= '9'; }
static bool isLet(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

static vector<Tok> lex(const string& s) {
    vector<Tok> out;
    size_t i = 0, n = s.size();
    while (true) {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) ++i;
        if (i >= n) break;
        char c = s[i];
        if (isDig(c)) {
            size_t st = i;
            while (i < n && isDig(s[i])) ++i;
            string ip = s.substr(st, i - st), fp;
            bool isInt = true;
            if (i + 1 < n && s[i] == '.' && isDig(s[i + 1])) {
                ++i;
                size_t fs = i;
                while (i < n && isDig(s[i])) ++i;
                fp = s.substr(fs, i - fs);
                isInt = false;
            }
            long long ex = 0;
            if (i < n && s[i] == 'e') {
                size_t j = i + 1;
                bool eneg = false;
                if (j < n && (s[j] == '+' || s[j] == '-')) {
                    eneg = s[j] == '-';
                    ++j;
                }
                if (j < n && isDig(s[j])) {
                    size_t es = j;
                    while (j < n && isDig(s[j])) ++j;
                    string etxt = s.substr(es, j - es);
                    if (etxt.size() > 9) fail("SYNTAX");
                    ex = stoll(etxt);
                    if (eneg) ex = -ex;
                    isInt = false;
                    i = j;
                }
            }
            Tok t;
            t.t = T_NUM;
            t.text = s.substr(st, i - st);
            t.intLit = isInt;
            Big num(false, magFromDigits(ip + fp));
            long long e10 = ex - (long long)fp.size();
            Big den = bigOne();
            if (e10 >= 0)
                num = bigMul(num, Big(false, pow10Mag(e10)));
            else
                den = Big(false, pow10Mag(-e10));
            t.val = makeRat(num, den);
            out.push_back(std::move(t));
        } else if (isLet(c)) {
            size_t st = i;
            while (i < n && isLet(s[i])) ++i;
            Tok t;
            t.text = s.substr(st, i - st);
            if (t.text == "per")
                t.t = T_PER;
            else if (t.text == "IN")
                t.t = T_IN;
            else
                t.t = T_IDENT;
            out.push_back(std::move(t));
        } else if (c == '$') {
            ++i;
            size_t st = i;
            while (i < n && isLet(s[i])) ++i;
            if (i == st) fail("SYNTAX");
            Tok t;
            t.t = T_VAR;
            t.text = "$" + s.substr(st, i - st);
            out.push_back(std::move(t));
        } else if (c == '+' || c == '-' || c == '*' || c == '/' || c == '^') {
            ++i;
            Tok t;
            t.t = T_OP;
            t.text = string(1, c);
            out.push_back(std::move(t));
        } else if (c == '(' || c == ')' || c == ',' || c == '=') {
            ++i;
            Tok t;
            t.t = c == '(' ? T_LP : c == ')' ? T_RP : c == ',' ? T_COMMA : T_EQ;
            t.text = string(1, c);
            out.push_back(std::move(t));
        } else {
            fail("SYNTAX");
        }
    }
    Tok e;
    e.t = T_END;
    out.push_back(e);
    return out;
}

// ============================================================================
// AST and parser
// ============================================================================
enum NK { N_LIT, N_UNIT, N_VAR, N_NEG, N_ADD, N_SUB, N_MUL, N_DIV, N_POW, N_ABS, N_SQRT };

struct Node;
typedef unique_ptr<Node> NodeP;

struct Node {
    NK k = N_LIT;
    Rat lit;
    string name;
    Q val;
    Rat ex;
    NodeP a, b;
};

static NodeP mkNode(NK k, NodeP a = nullptr, NodeP b = nullptr) {
    NodeP p = make_unique<Node>();
    p->k = k;
    p->a = std::move(a);
    p->b = std::move(b);
    return p;
}

static bool inExpRange(const Rat& e) { return ratCmp(ratAbs(e), ratFromInt(60)) <= 0; }

struct Parser {
    vector<Tok>& t;
    size_t p = 0;
    explicit Parser(vector<Tok>& tk) : t(tk) {}

    const Tok& cur() const { return t[p]; }
    bool isOp(char c) const { return t[p].t == T_OP && t[p].text[0] == c; }
    void adv() {
        if (t[p].t != T_END) ++p;
    }
    void expect(TT tt) {
        if (t[p].t != tt) fail("SYNTAX");
        adv();
    }
    void expectEnd() {
        if (t[p].t != T_END) fail("SYNTAX");
    }

    // sum: product { (+|-) product }
    NodeP parseSum() {
        NodeP l = parseProduct();
        while (isOp('+') || isOp('-')) {
            bool plus = isOp('+');
            adv();
            NodeP r = parseProduct();
            l = mkNode(plus ? N_ADD : N_SUB, std::move(l), std::move(r));
        }
        return l;
    }

    // product: factor { (* | / | per) factor }
    NodeP parseProduct() {
        NodeP l = parseFactor();
        while (isOp('*') || isOp('/') || cur().t == T_PER) {
            bool div = !isOp('*');
            adv();
            NodeP r = parseFactor();
            l = mkNode(div ? N_DIV : N_MUL, std::move(l), std::move(r));
        }
        return l;
    }

    // factor: sign factor | juxta
    NodeP parseFactor() {
        if (isOp('-')) {
            adv();
            return mkNode(N_NEG, parseFactor());
        }
        if (isOp('+')) {
            adv();
            return parseFactor();
        }
        return parseJuxta();
    }

    // juxta: power { power }  (a number may only stand first)
    NodeP parseJuxta() {
        NodeP l = parsePower();
        while (true) {
            TT tt = cur().t;
            if (tt == T_NUM) fail("SYNTAX");
            if (tt == T_VAR || tt == T_IDENT || tt == T_LP) {
                NodeP r = parsePower();
                l = mkNode(N_MUL, std::move(l), std::move(r));
            } else {
                break;
            }
        }
        return l;
    }

    // power: atom [ ^ exponent ]
    NodeP parsePower() {
        NodeP a = parseAtom();
        if (isOp('^')) {
            adv();
            Rat e = parseExponent();
            NodeP nd = mkNode(N_POW, std::move(a));
            nd->ex = e;
            return nd;
        }
        return a;
    }

    // exponent: whole number with optional '-', or (p/q) with optional '-' in p
    Rat parseExponent() {
        if (cur().t == T_LP) {
            adv();
            bool neg = false;
            if (isOp('-')) {
                neg = true;
                adv();
            }
            if (cur().t != T_NUM || !cur().intLit) fail("SYNTAX");
            Big pn = cur().val.n;
            adv();
            if (!isOp('/')) fail("SYNTAX");
            adv();
            if (cur().t != T_NUM || !cur().intLit) fail("SYNTAX");
            Big qn = cur().val.n;
            adv();
            expect(T_RP);
            if (qn.m.empty()) fail("SYNTAX");
            if (neg) pn = bigNeg(pn);
            Rat e = makeRat(pn, qn);
            if (!bigSmallBelow(e.d, 9)) fail("SYNTAX");
            if (!inExpRange(e)) fail("SYNTAX");
            return e;
        }
        bool neg = false;
        if (isOp('-')) {
            neg = true;
            adv();
        }
        if (cur().t != T_NUM || !cur().intLit) fail("SYNTAX");
        Rat e = cur().val;
        adv();
        if (neg) e = ratNeg(e);
        if (!inExpRange(e)) fail("SYNTAX");
        return e;
    }

    // atom: number | unit | $variable | ( sum ) | sqrt( sum ) | abs( sum )
    NodeP parseAtom() {
        if (cur().t == T_NUM) {
            NodeP nd = mkNode(N_LIT);
            nd->lit = cur().val;
            adv();
            return nd;
        }
        if (cur().t == T_VAR) {
            NodeP nd = mkNode(N_VAR);
            nd->name = cur().text;
            adv();
            return nd;
        }
        if (cur().t == T_IDENT) {
            string name = cur().text;
            adv();
            if (cur().t == T_LP && (name == "sqrt" || name == "abs")) {
                adv();
                NodeP inner = parseSum();
                expect(T_RP);
                return mkNode(name == "sqrt" ? N_SQRT : N_ABS, std::move(inner));
            }
            NodeP nd = mkNode(N_UNIT);
            nd->name = name;
            return nd;
        }
        if (cur().t == T_LP) {
            adv();
            NodeP inner = parseSum();
            expect(T_RP);
            return inner;
        }
        fail("SYNTAX");
    }
};

// ============================================================================
// Name resolution (NAME errors, before any evaluation)
// ============================================================================
static void resolveNames(Node* n) {
    if (!n) return;
    if (n->k == N_UNIT) {
        auto q = resolveUnit(n->name);
        if (!q) fail("NAME");
        n->val = *q;
    } else if (n->k == N_VAR) {
        auto it = varDefs.find(n->name);
        if (it == varDefs.end()) fail("NAME");
        n->val = it->second;
    }
    resolveNames(n->a.get());
    resolveNames(n->b.get());
}

// ============================================================================
// Evaluation
// ============================================================================
static Q powQ(const Q& a, const Rat& e) {
    Q r;
    if (ratIsInt(e)) {
        long long k = bigSmall(e.n);
        r.v = ratIpow(a.v, k);
    } else {
        long long p = bigSmall(e.n);
        int q = (int)bigSmall(e.d);
        if (ratZero(a.v)) {
            if (p < 0) fail("DIVZERO");
            r.v = Rat();
        } else {
            if (ratIsNeg(a.v) && q % 2 == 0) fail("DOMAIN");
            Rat w = ratIpow(a.v, p);
            auto rt = rootRat(w, q);
            if (!rt) fail("IRRATIONAL");
            r.v = *rt;
        }
    }
    for (int i = 0; i < 7; ++i) r.dim[i] = ratMul(a.dim[i], e);
    return r;
}

static Q evalNode(const Node* n) {
    switch (n->k) {
        case N_LIT: {
            Q q;
            q.v = n->lit;
            return q;
        }
        case N_UNIT:
        case N_VAR:
            return n->val;
        case N_NEG: {
            Q a = evalNode(n->a.get());
            a.v = ratNeg(a.v);
            return a;
        }
        case N_ABS: {
            Q a = evalNode(n->a.get());
            a.v = ratAbs(a.v);
            return a;
        }
        case N_ADD:
        case N_SUB: {
            Q a = evalNode(n->a.get());
            Q b = evalNode(n->b.get());
            if (!dimEq(a.dim, b.dim)) fail("DIMENSION");
            a.v = n->k == N_ADD ? ratAdd(a.v, b.v) : ratSub(a.v, b.v);
            return a;
        }
        case N_MUL: {
            Q a = evalNode(n->a.get());
            Q b = evalNode(n->b.get());
            a.v = ratMul(a.v, b.v);
            for (int i = 0; i < 7; ++i) a.dim[i] = ratAdd(a.dim[i], b.dim[i]);
            return a;
        }
        case N_DIV: {
            Q a = evalNode(n->a.get());
            Q b = evalNode(n->b.get());
            if (ratZero(b.v)) fail("DIVZERO");
            a.v = ratDiv(a.v, b.v);
            for (int i = 0; i < 7; ++i) a.dim[i] = ratSub(a.dim[i], b.dim[i]);
            return a;
        }
        case N_SQRT: {
            Q a = evalNode(n->a.get());
            return powQ(a, ratDiv(ratFromInt(1), ratFromInt(2)));
        }
        case N_POW: {
            Q a = evalNode(n->a.get());
            return powQ(a, n->ex);
        }
    }
    fail("SYNTAX");
}

// ============================================================================
// Output
// ============================================================================
static string expStr(const Rat& e) {
    if (ratIsInt(e)) {
        if (!e.n.neg && e.n.m.size() == 1 && e.n.m[0] == 1) return "";
        return "^" + bigStr(e.n);
    }
    return "^(" + bigStr(e.n) + "/" + bigStr(e.d) + ")";
}

// value followed by base units
static string formatPlain(const Q& v) {
    string s = formatNum(v.v);
    for (int i = 0; i < 7; ++i)
        if (!ratZero(v.dim[i])) s += " " + string(BNAMES[i]) + expStr(v.dim[i]);
    return s;
}

// value split into whole parts of the given units (n >= 2), last part remainder
static string formatList(const Q& v, const vector<pair<string, Q>>& us) {
    size_t n = us.size();
    for (size_t i = 0; i < n; ++i)
        if (ratIsNeg(us[i].second.v) || ratZero(us[i].second.v)) fail("UNITS");
    for (size_t i = 0; i + 1 < n; ++i) {
        Rat r = ratDiv(us[i].second.v, us[i + 1].second.v);
        if (!ratIsInt(r)) fail("UNITS");
    }
    const Rat last = us[n - 1].second.v;
    Rat V = ratDiv(ratAbs(v.v), last);
    auto [M, E] = round12(V);
    long long K = max(0LL, -E);
    Mag X = M;
    if (E > 0) X = mulMag(M, pow10Mag(E));
    Mag p10K = pow10Mag(K);
    vector<string> parts;
    for (size_t i = 0; i + 1 < n; ++i) {
        Rat m = ratDiv(us[i].second.v, last);  // a positive whole number
        Mag D = mulMag(m.n.m, p10K);
        Mag c, rem;
        divmodMag(X, D, c, rem);
        X = rem;
        if (!c.empty()) parts.push_back(magStr(c) + " " + us[i].first);
    }
    parts.push_back(decStr(X, K) + " " + us[n - 1].first);
    string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += " ";
        out += parts[i];
    }
    return string(v.v.n.neg ? "-" : "") + out;
}

// ============================================================================
// Command processing
// ============================================================================
static void expectNameIdent(const Parser& ps) {
    if (ps.cur().t != T_IDENT) fail("SYNTAX");
}

static string run(const string& line) {
    vector<Tok> toks = lex(line);
    if (toks.size() == 1) return "";  // blank line
    if (toks[0].t != T_IDENT) fail("SYNTAX");
    const string kw = toks[0].text;
    Parser ps(toks);
    ps.p = 1;

    if (kw == "UNIT") {
        expectNameIdent(ps);
        string name = ps.cur().text;
        if (name.size() > 12) fail("SYNTAX");
        ps.adv();
        ps.expect(T_EQ);
        NodeP e = ps.parseSum();
        ps.expectEnd();
        if (baseIdx(name) >= 0 || unitDefs.count(name)) fail("NAME");
        resolveNames(e.get());
        Q v = evalNode(e.get());
        unitDefs[name] = v;
        return "";
    }

    if (kw == "PREFIX") {
        expectNameIdent(ps);
        string name = ps.cur().text;
        ps.adv();
        ps.expect(T_EQ);
        NodeP e = ps.parseSum();
        ps.expectEnd();
        if (prefixDefs.count(name)) fail("NAME");
        resolveNames(e.get());
        Q v = evalNode(e.get());
        if (!dimZero(v.dim)) fail("DIMENSION");
        if (ratZero(v.v)) fail("DIVZERO");
        prefixDefs[name] = v.v;
        return "";
    }

    if (kw == "LET") {
        if (ps.cur().t != T_VAR) fail("SYNTAX");
        string name = ps.cur().text;
        ps.adv();
        ps.expect(T_EQ);
        NodeP e = ps.parseSum();
        ps.expectEnd();
        resolveNames(e.get());
        Q v = evalNode(e.get());
        varDefs[name] = v;
        return "";
    }

    if (kw == "SHOW") {
        NodeP e = ps.parseSum();
        bool hasIn = false;
        vector<string> names;
        if (ps.cur().t == T_IN) {
            hasIn = true;
            ps.adv();
            if (ps.cur().t != T_IDENT) fail("SYNTAX");
            names.push_back(ps.cur().text);
            ps.adv();
            while (ps.cur().t == T_COMMA) {
                ps.adv();
                if (ps.cur().t != T_IDENT) fail("SYNTAX");
                names.push_back(ps.cur().text);
                ps.adv();
            }
        }
        ps.expectEnd();
        resolveNames(e.get());
        vector<pair<string, Q>> us;
        for (const auto& nm : names) {
            auto q = resolveUnit(nm);
            if (!q) fail("NAME");
            us.push_back({nm, *q});
        }
        Q v = evalNode(e.get());
        if (!hasIn) return formatPlain(v);
        if (us.size() == 1) {
            if (!dimEq(v.dim, us[0].second.dim)) fail("DIMENSION");
            if (ratZero(us[0].second.v)) fail("DIVZERO");
            return formatNum(ratDiv(v.v, us[0].second.v)) + " " + us[0].first;
        }
        for (const auto& u : us)
            if (!dimEq(v.dim, u.second.dim)) fail("DIMENSION");
        return formatList(v, us);
    }

    fail("SYNTAX");
}

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);
    string line;
    while (getline(cin, line)) {
        try {
            string out = run(line);
            if (!out.empty()) cout << out << '\n';
        } catch (const Err& e) {
            cout << "ERROR " << e.kind << '\n';
        }
    }
    return 0;
}
