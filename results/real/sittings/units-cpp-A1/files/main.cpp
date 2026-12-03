// A calculator that knows units. Standard library only.
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

using namespace std;

typedef unsigned int u32;
typedef unsigned long long u64;
typedef long long ll;

static const u32 BASE = 1000000000u;

struct Err {
    const char* k;
};

[[noreturn]] static void fail(const char* k) { throw Err{k}; }

// ===================== arbitrary precision integers =====================
// sign-magnitude, base 1e9, little endian limbs, no leading zero limbs.
// Zero has an empty magnitude and neg == false.
struct Big {
    bool neg = false;
    vector<u32> d;
    Big() {}
    Big(ll v) {
        neg = v < 0;
        u64 m = v < 0 ? (u64)(-(v + 1)) + 1 : (u64)v;
        while (m) {
            d.push_back((u32)(m % BASE));
            m /= BASE;
        }
    }
    bool zero() const { return d.empty(); }
    void trim() {
        while (!d.empty() && d.back() == 0) d.pop_back();
        if (d.empty()) neg = false;
    }
};

static int cmpMag(const vector<u32>& a, const vector<u32>& b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    for (size_t i = a.size(); i-- > 0;)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

static vector<u32> addMag(const vector<u32>& a, const vector<u32>& b) {
    vector<u32> r;
    u64 c = 0;
    for (size_t i = 0; i < max(a.size(), b.size()) || c; i++) {
        u64 s = c;
        if (i < a.size()) s += a[i];
        if (i < b.size()) s += b[i];
        r.push_back((u32)(s % BASE));
        c = s / BASE;
    }
    return r;
}

// requires a >= b
static vector<u32> subMag(const vector<u32>& a, const vector<u32>& b) {
    vector<u32> r(a.size());
    ll c = 0;
    for (size_t i = 0; i < a.size(); i++) {
        ll s = (ll)a[i] - c - (i < b.size() ? (ll)b[i] : 0);
        if (s < 0) {
            s += BASE;
            c = 1;
        } else {
            c = 0;
        }
        r[i] = (u32)s;
    }
    while (!r.empty() && r.back() == 0) r.pop_back();
    return r;
}

static vector<u32> mulMag(const vector<u32>& a, const vector<u32>& b) {
    if (a.empty() || b.empty()) return {};
    vector<u32> r(a.size() + b.size(), 0);
    for (size_t i = 0; i < a.size(); i++) {
        u64 c = 0;
        for (size_t j = 0; j < b.size(); j++) {
            u64 cur = (u64)r[i + j] + (u64)a[i] * b[j] + c;
            r[i + j] = (u32)(cur % BASE);
            c = cur / BASE;
        }
        size_t k = i + b.size();
        while (c) {
            u64 cur = (u64)r[k] + c;
            r[k] = (u32)(cur % BASE);
            c = cur / BASE;
            k++;
        }
    }
    while (!r.empty() && r.back() == 0) r.pop_back();
    return r;
}

static vector<u32> mulSmall(const vector<u32>& a, u32 m) {
    vector<u32> r;
    u64 c = 0;
    for (u32 x : a) {
        u64 cur = (u64)x * m + c;
        r.push_back((u32)(cur % BASE));
        c = cur / BASE;
    }
    while (c) {
        r.push_back((u32)(c % BASE));
        c /= BASE;
    }
    while (!r.empty() && r.back() == 0) r.pop_back();
    return r;
}

// magnitude division: q = a / b, r = a % b (b nonzero)
static void divMag(const vector<u32>& a, const vector<u32>& b, vector<u32>& q, vector<u32>& r) {
    q.assign(a.size(), 0);
    r.clear();
    for (size_t i = a.size(); i-- > 0;) {
        r.insert(r.begin(), a[i]);
        while (!r.empty() && r.back() == 0) r.pop_back();
        if (cmpMag(r, b) < 0) {
            q[i] = 0;
            continue;
        }
        u32 lo = 0, hi = BASE - 1;
        while (lo < hi) {
            u32 mid = lo + (hi - lo + 1) / 2;
            if (cmpMag(mulSmall(b, mid), r) <= 0)
                lo = mid;
            else
                hi = mid - 1;
        }
        q[i] = lo;
        if (lo) r = subMag(r, mulSmall(b, lo));
    }
    while (!q.empty() && q.back() == 0) q.pop_back();
}

Big operator-(const Big& a) {
    Big r = a;
    if (!r.zero()) r.neg = !r.neg;
    return r;
}

Big operator+(const Big& a, const Big& b) {
    Big r;
    if (a.neg == b.neg) {
        r.d = addMag(a.d, b.d);
        r.neg = a.neg;
    } else if (cmpMag(a.d, b.d) >= 0) {
        r.d = subMag(a.d, b.d);
        r.neg = a.neg;
    } else {
        r.d = subMag(b.d, a.d);
        r.neg = b.neg;
    }
    r.trim();
    return r;
}

Big operator-(const Big& a, const Big& b) { return a + (-b); }

Big operator*(const Big& a, const Big& b) {
    Big r;
    r.d = mulMag(a.d, b.d);
    r.neg = a.neg != b.neg;
    r.trim();
    return r;
}

int cmpBig(const Big& a, const Big& b) {
    if (a.neg != b.neg) return a.neg ? -1 : 1;
    int c = cmpMag(a.d, b.d);
    return a.neg ? -c : c;
}

bool operator==(const Big& a, const Big& b) { return cmpBig(a, b) == 0; }
bool operator!=(const Big& a, const Big& b) { return cmpBig(a, b) != 0; }

// truncated division: q = a / b, r = a - q*b (C++ semantics)
static void qr(const Big& a, const Big& b, Big& q, Big& r) {
    divMag(a.d, b.d, q.d, r.d);
    q.neg = (a.neg != b.neg);
    r.neg = a.neg;
    q.trim();
    r.trim();
}

static Big bdiv(const Big& a, const Big& b) {
    Big q, r;
    qr(a, b, q, r);
    return q;
}

static Big gcdB(Big a, Big b) {
    a.neg = false;
    b.neg = false;
    while (!b.zero()) {
        Big q, r;
        qr(a, b, q, r);
        a = b;
        b = r;
    }
    return a;
}

static Big bpow(Big b, ll e) {
    Big r(1);
    while (e > 0) {
        if (e & 1) r = r * b;
        e >>= 1;
        if (e > 0) b = b * b;
    }
    return r;
}

static Big pw10(ll k) { return bpow(Big(10), k); }

static string toStr(const Big& a) {
    if (a.zero()) return "0";
    string s = a.neg ? "-" : "";
    s += to_string(a.d.back());
    for (size_t i = a.d.size() - 1; i-- > 0;) {
        char buf[16];
        snprintf(buf, sizeof buf, "%09u", (unsigned)a.d[i]);
        s += buf;
    }
    return s;
}

static Big fromDigits(const string& s) {
    Big r;
    for (char c : s) r = r * Big(10) + Big(c - '0');
    return r;
}

static bool toLL(const Big& a, ll& out) {
    if (a.d.size() > 2) return false;
    ll v = 0;
    for (size_t i = a.d.size(); i-- > 0;) v = v * BASE + a.d[i];
    out = a.neg ? -v : v;
    return true;
}

// ===================== exact rationals =====================
struct Rat {
    Big n;
    Big d = Big(1);  // always > 0 when normalized
};

static Rat mkRat(Big n, Big d) {
    if (d.neg) {
        n = -n;
        d = -d;
    }
    if (n.zero()) return Rat{Big(0), Big(1)};
    Big g = gcdB(n, d);
    if (!(g == Big(1))) {
        Big q, r;
        qr(n, g, q, r);
        n = q;
        qr(d, g, q, r);
        d = q;
    }
    return Rat{n, d};
}

static Rat radd(const Rat& a, const Rat& b) { return mkRat(a.n * b.d + b.n * a.d, a.d * b.d); }
static Rat rsub(const Rat& a, const Rat& b) { return mkRat(a.n * b.d - b.n * a.d, a.d * b.d); }
static Rat rmul(const Rat& a, const Rat& b) { return mkRat(a.n * b.n, a.d * b.d); }
static Rat rdiv(const Rat& a, const Rat& b) { return mkRat(a.n * b.d, a.d * b.n); }  // b != 0
static Rat rneg(Rat a) {
    a.n = -a.n;
    return a;
}
static Rat rabs(Rat a) {
    if (a.n.neg) a.n = -a.n;
    return a;
}
static Rat rinv(const Rat& a) { return mkRat(a.d, a.n); }
static Rat rpow(const Rat& a, ll e) { return Rat{bpow(a.n, e), bpow(a.d, e)}; }  // a normalized

static Big rfloor(const Rat& a) {
    Big q, r;
    qr(a.n, a.d, q, r);
    if (r.neg) q = q - Big(1);
    return q;
}

static Rat pow10Rat(ll e) {
    if (e >= 0) return Rat{pw10(e), Big(1)};
    return mkRat(Big(1), pw10(-e));
}

// k-th root of a nonnegative integer when it exists (floor otherwise)
static Big kroot(const Big& n, ll q) {
    if (n.zero()) return Big(0);
    ll digs = (ll)toStr(n).size();
    ll k = (digs + q - 1) / q;
    Big lo(0), hi = pw10(k);
    while (true) {
        Big diff = hi - lo;
        if (cmpBig(diff, Big(1)) <= 0) break;
        Big mid = bdiv(lo + hi, Big(2));
        if (cmpBig(bpow(mid, q), n) <= 0)
            lo = mid;
        else
            hi = mid;
    }
    return lo;
}

// ===================== dimensions =====================
struct Fr {
    ll n = 0;
    ll d = 1;
};

bool operator==(const Fr& a, const Fr& b) { return a.n == b.n && a.d == b.d; }

static Fr fmk(ll n, ll d) {
    if (d < 0) {
        n = -n;
        d = -d;
    }
    ll g = std::gcd(n < 0 ? -n : n, d);
    return Fr{n / g, d / g};
}

static Fr fadd(const Fr& a, const Fr& b) { return fmk(a.n * b.d + b.n * a.d, a.d * b.d); }
static Fr fmul(const Fr& a, const Fr& b) { return fmk(a.n * b.n, a.d * b.d); }

typedef array<Fr, 7> Dim;

static const char* const BASEU[7] = {"m", "kg", "s", "A", "K", "mol", "bit"};

static Dim dimAdd(const Dim& a, const Dim& b) {
    Dim r;
    for (int i = 0; i < 7; i++) r[i] = fadd(a[i], b[i]);
    return r;
}

static Dim dimNeg(const Dim& a) {
    Dim r;
    for (int i = 0; i < 7; i++) r[i] = Fr{-a[i].n, a[i].d};
    return r;
}

static Dim dimScale(const Dim& a, ll p, ll q) {
    Dim r;
    Fr f = fmk(p, q);
    for (int i = 0; i < 7; i++) r[i] = fmul(a[i], f);
    return r;
}

static bool isDimZero(const Dim& a) {
    for (int i = 0; i < 7; i++)
        if (a[i].n != 0) return false;
    return true;
}

// ===================== quantities =====================
struct Q {
    Rat v;
    Dim d;
};

static Q baseQ(int i) {
    Q q;
    q.d[i] = Fr{1, 1};
    return q;
}

// ===================== unit & prefix state =====================
static map<string, Q> userUnits;
static map<string, Rat> prefixes;
static map<string, Q> vars;

static bool isBaseName(const string& nm) {
    for (int i = 0; i < 7; i++)
        if (nm == BASEU[i]) return true;
    return false;
}

static bool directUnit(const string& nm, Q& out) {
    for (int i = 0; i < 7; i++) {
        if (nm == BASEU[i]) {
            out = baseQ(i);
            return true;
        }
    }
    auto it = userUnits.find(nm);
    if (it != userUnits.end()) {
        out = it->second;
        return true;
    }
    return false;
}

// direct unit, or one prefix + direct unit (longest prefix first)
static bool resolveOnce(const string& nm, Q& out) {
    if (directUnit(nm, out)) return true;
    for (size_t len = nm.size() - 1; len >= 1; len--) {
        string p = nm.substr(0, len);
        string u = nm.substr(len);
        auto pit = prefixes.find(p);
        if (pit == prefixes.end()) continue;
        Q t;
        if (directUnit(u, t)) {
            out.v = rmul(pit->second, t.v);
            out.d = t.d;
            return true;
        }
    }
    return false;
}

static bool resolveUnit(const string& nm, Q& out) {
    if (resolveOnce(nm, out)) return true;
    if (nm.size() > 1 && nm.back() == 's') return resolveOnce(nm.substr(0, nm.size() - 1), out);
    return false;
}

// ===================== powers =====================
static Q powQ(const Q& a, ll p, ll q) {
    Q res;
    if (q == 1) {
        if (p == 0) {
            res.v = Rat{Big(1), Big(1)};
            return res;
        }
        if (a.v.n.zero()) {
            if (p < 0) fail("DIVZERO");
            res.d = dimScale(a.d, p, 1);
            return res;
        }
        Rat v = rpow(a.v, p < 0 ? -p : p);
        if (p < 0) v = rinv(v);
        res.v = v;
        res.d = dimScale(a.d, p, 1);
        return res;
    }
    if (a.v.n.neg && q % 2 == 0) fail("DOMAIN");
    if (a.v.n.zero()) {
        if (p < 0) fail("DIVZERO");
        res.d = dimScale(a.d, p, q);
        return res;
    }
    Rat y = rpow(a.v, p < 0 ? -p : p);
    if (p < 0) y = rinv(y);
    bool ng = y.n.neg;
    Big N = y.n;
    N.neg = false;
    Big D = y.d;
    Big rn = kroot(N, q), rd = kroot(D, q);
    if (!(bpow(rn, q) == N) || !(bpow(rd, q) == D)) fail("IRRATIONAL");
    Rat r = mkRat(rn, rd);
    if (ng) r = rneg(r);
    res.v = r;
    res.d = dimScale(a.d, p, q);
    return res;
}

// ===================== number formatting =====================
// compares N/D with 10^E
static int cmpPow10(const Big& N, const Big& D, ll E) {
    if (E >= 0) return cmpBig(N, D * pw10(E));
    return cmpBig(N * pw10(-E), D);
}

// v >= 0: M has 12 digits and v rounded to 12 significant digits = M * 10^(E-11)
static void sigRound(const Rat& v, Big& M, ll& E) {
    if (v.n.zero()) {
        M = Big(0);
        E = 0;
        return;
    }
    const Big N = v.n;
    const Big D = v.d;
    E = (ll)toStr(N).size() - (ll)toStr(D).size();
    while (cmpPow10(N, D, E) < 0) E--;
    while (cmpPow10(N, D, E + 1) >= 0) E++;
    ll k = 11 - E;
    Big num = N, den = D;
    if (k >= 0)
        num = N * pw10(k);
    else
        den = D * pw10(-k);
    Big q, r;
    qr(num, den, q, r);
    Big tw = r * Big(2);
    int c = cmpBig(tw, den);
    if (c > 0 || (c == 0 && (q.d[0] & 1u))) q = q + Big(1);
    if (cmpBig(q, pw10(12)) >= 0) {
        q = pw10(11);
        E++;
    }
    M = q;
}

static string fmtNum(const Rat& v) {
    Big M;
    ll E;
    sigRound(rabs(v), M, E);
    if (M.zero()) return "0";
    string dig = toStr(M);
    string sign = v.n.neg ? "-" : "";
    if (E < -6 || E > 14) {
        string f = dig.substr(1);
        while (!f.empty() && f.back() == '0') f.pop_back();
        string m = dig.substr(0, 1);
        if (!f.empty()) m += "." + f;
        return sign + m + "e" + to_string(E);
    }
    string ip, fp;
    if (E >= 0) {
        if (E >= 11) {
            ip = dig + string(E - 11, '0');
        } else {
            ip = dig.substr(0, E + 1);
            fp = dig.substr(E + 1);
        }
    } else {
        ip = "0";
        fp = string(-E - 1, '0') + dig;
    }
    while (!fp.empty() && fp.back() == '0') fp.pop_back();
    return sign + ip + (fp.empty() ? "" : "." + fp);
}

// exact plain decimal of a nonnegative rational with a finite decimal expansion
static string exactDec(const Rat& T) {
    Big ip = rfloor(T);
    Rat f = rsub(T, Rat{ip, Big(1)});
    string fp;
    Rat ten{Big(10), Big(1)};
    int guard = 0;
    while (!f.n.zero() && guard++ < 4000) {
        f = rmul(f, ten);
        Big dg = rfloor(f);
        fp += toStr(dg);
        f = rsub(f, Rat{dg, Big(1)});
    }
    return toStr(ip) + (fp.empty() ? "" : "." + fp);
}

static string fmtDims(const Dim& d) {
    string s;
    for (int i = 0; i < 7; i++) {
        if (d[i].n == 0) continue;
        s += " ";
        s += BASEU[i];
        if (d[i].d == 1 && d[i].n == 1) continue;
        s += "^";
        if (d[i].d == 1)
            s += to_string(d[i].n);
        else
            s += "(" + to_string(d[i].n) + "/" + to_string(d[i].d) + ")";
    }
    return s;
}

// ===================== tokens =====================
enum TT { T_NUM, T_WORD, T_VAR, T_OP, T_END };

struct Tok {
    TT t = T_END;
    string s;
    Rat v;
};

static bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool isDig(char c) { return c >= '0' && c <= '9'; }

static vector<Tok> lex(const string& s) {
    vector<Tok> out;
    size_t i = 0, n = s.size();
    while (i < n) {
        char c = s[i];
        if (c == ' ' || c == '\t') {
            i++;
            continue;
        }
        if (isDig(c)) {
            string mant;
            ll fracLen = 0;
            while (i < n && isDig(s[i])) mant += s[i++];
            if (i + 1 < n && s[i] == '.' && isDig(s[i + 1])) {
                i++;
                while (i < n && isDig(s[i])) {
                    mant += s[i++];
                    fracLen++;
                }
            }
            ll ex = 0;
            if (i < n && s[i] == 'e') {
                size_t j = i + 1;
                ll sg = 1;
                if (j < n && (s[j] == '+' || s[j] == '-')) {
                    if (s[j] == '-') sg = -1;
                    j++;
                }
                if (j < n && isDig(s[j])) {
                    string es;
                    i = j;
                    while (i < n && isDig(s[i])) es += s[i++];
                    if (es.size() > 6) fail("SYNTAX");
                    ex = sg * stoll(es);
                }
            }
            ll e10 = ex - fracLen;
            if (e10 > 3000 || e10 < -3000) fail("SYNTAX");
            Big m = fromDigits(mant);
            Tok t;
            t.t = T_NUM;
            t.v = e10 >= 0 ? Rat{m * pw10(e10), Big(1)} : mkRat(m, pw10(-e10));
            out.push_back(t);
            continue;
        }
        if (isLetter(c)) {
            size_t st = i;
            while (i < n && isLetter(s[i])) i++;
            Tok t;
            t.t = T_WORD;
            t.s = s.substr(st, i - st);
            out.push_back(t);
            continue;
        }
        if (c == '$') {
            size_t st = i;
            i++;
            while (i < n && isLetter(s[i])) i++;
            Tok t;
            t.t = T_VAR;
            t.s = s.substr(st, i - st);
            out.push_back(t);
            continue;
        }
        if (string("+-*/^(),=").find(c) != string::npos) {
            Tok t;
            t.t = T_OP;
            t.s = string(1, c);
            out.push_back(t);
            i++;
            continue;
        }
        fail("SYNTAX");
    }
    Tok e;
    e.t = T_END;
    out.push_back(e);
    return out;
}

// ===================== AST =====================
enum NK { K_CONST, K_ADD, K_SUB, K_MUL, K_DIV, K_NEG, K_POW, K_ABS };

struct Node {
    NK k = K_CONST;
    int l = -1, r = -1;
    ll pn = 0, pq = 1;
    Q q;
};

static vector<Node> pool;
static vector<Tok> toks;
static size_t P = 0;
static bool nameErr = false;

static int mkNode(NK k, int l, int r) {
    Node nd;
    nd.k = k;
    nd.l = l;
    nd.r = r;
    pool.push_back(nd);
    return (int)pool.size() - 1;
}

static int mkConst(const Q& q) {
    Node nd;
    nd.k = K_CONST;
    nd.q = q;
    pool.push_back(nd);
    return (int)pool.size() - 1;
}

static int mkPow(int a, ll pn, ll pq) {
    int i = mkNode(K_POW, a, -1);
    pool[i].pn = pn;
    pool[i].pq = pq;
    return i;
}

// ===================== parser =====================
static bool isOp(const char* s) { return toks[P].t == T_OP && toks[P].s == s; }
static bool isWord(const char* s) { return toks[P].t == T_WORD && toks[P].s == s; }

static void expectOp(const char* s) {
    if (!isOp(s)) fail("SYNTAX");
    P++;
}

static ll takeInt() {
    if (toks[P].t != T_NUM || toks[P].v.d != Big(1)) fail("SYNTAX");
    ll x;
    if (!toLL(toks[P].v.n, x)) fail("SYNTAX");
    P++;
    return x;
}

// exponent after '^': whole number with optional '-', or (p/q) / (-p/q)
static void parseExp(ll& pn, ll& pq) {
    if (isOp("(")) {
        P++;
        ll sg = 1;
        if (isOp("-")) {
            sg = -1;
            P++;
        }
        ll p = takeInt();
        expectOp("/");
        ll q = takeInt();
        expectOp(")");
        if (q == 0) fail("SYNTAX");
        p *= sg;
        ll g = std::gcd(p < 0 ? -p : p, q);
        p /= g;
        q /= g;
        if (q != 1 && (q < 2 || q > 9)) fail("SYNTAX");
        if ((p < 0 ? -p : p) > 60 * q) fail("SYNTAX");
        pn = p;
        pq = q;
        return;
    }
    ll sg = 1;
    if (isOp("-")) {
        sg = -1;
        P++;
    }
    ll p = takeInt();
    if (p > 60) fail("SYNTAX");
    pn = sg * p;
    pq = 1;
}

static int parseSum();

static int parseAtom() {
    Tok t = toks[P];
    if (t.t == T_NUM) {
        P++;
        Q q;
        q.v = t.v;
        return mkConst(q);
    }
    if (t.t == T_VAR) {
        P++;
        auto it = vars.find(t.s);
        if (it == vars.end()) {
            nameErr = true;
            return mkConst(Q{});
        }
        return mkConst(it->second);
    }
    if (t.t == T_WORD) {
        if ((t.s == "sqrt" || t.s == "abs") && toks[P + 1].t == T_OP && toks[P + 1].s == "(") {
            P += 2;
            int c = parseSum();
            expectOp(")");
            if (t.s == "sqrt") return mkPow(c, 1, 2);
            return mkNode(K_ABS, c, -1);
        }
        if (t.s == "per" || t.s == "IN") fail("SYNTAX");
        P++;
        Q u;
        if (resolveUnit(t.s, u)) return mkConst(u);
        nameErr = true;
        return mkConst(Q{});
    }
    if (t.t == T_OP && t.s == "(") {
        P++;
        int s = parseSum();
        expectOp(")");
        return s;
    }
    fail("SYNTAX");
}

static int parsePower() {
    int a = parseAtom();
    if (isOp("^")) {
        P++;
        ll pn, pq;
        parseExp(pn, pq);
        return mkPow(a, pn, pq);
    }
    return a;
}

static bool startsPower() {
    const Tok& t = toks[P];
    if (t.t == T_NUM || t.t == T_VAR) return true;
    if (t.t == T_OP && t.s == "(") return true;
    if (t.t == T_WORD && t.s != "per" && t.s != "IN") return true;
    return false;
}

static int parseJuxta() {
    int l = parsePower();
    while (startsPower()) {
        if (toks[P].t == T_NUM) fail("SYNTAX");
        int r = parsePower();
        l = mkNode(K_MUL, l, r);
    }
    return l;
}

static int parseFactor() {
    if (isOp("-")) {
        P++;
        int c = parseFactor();
        return mkNode(K_NEG, c, -1);
    }
    if (isOp("+")) {
        P++;
        return parseFactor();
    }
    return parseJuxta();
}

static int parseProduct() {
    int l = parseFactor();
    for (;;) {
        if (isOp("*")) {
            P++;
            int r = parseFactor();
            l = mkNode(K_MUL, l, r);
        } else if (isOp("/") || isWord("per")) {
            P++;
            int r = parseFactor();
            l = mkNode(K_DIV, l, r);
        } else {
            return l;
        }
    }
}

static int parseSum() {
    int l = parseProduct();
    while (isOp("+") || isOp("-")) {
        bool plus = isOp("+");
        P++;
        int r = parseProduct();
        l = mkNode(plus ? K_ADD : K_SUB, l, r);
    }
    return l;
}

// ===================== evaluation =====================
static Q evalNode(int i) {
    const Node& nd = pool[i];
    Q res;
    switch (nd.k) {
        case K_CONST:
            return nd.q;
        case K_ADD:
        case K_SUB: {
            Q a = evalNode(nd.l);
            Q b = evalNode(nd.r);
            if (!(a.d == b.d)) fail("DIMENSION");
            res.v = nd.k == K_ADD ? radd(a.v, b.v) : rsub(a.v, b.v);
            res.d = a.d;
            return res;
        }
        case K_MUL: {
            Q a = evalNode(nd.l);
            Q b = evalNode(nd.r);
            res.v = rmul(a.v, b.v);
            res.d = dimAdd(a.d, b.d);
            return res;
        }
        case K_DIV: {
            Q a = evalNode(nd.l);
            Q b = evalNode(nd.r);
            if (b.v.n.zero()) fail("DIVZERO");
            res.v = rdiv(a.v, b.v);
            res.d = dimAdd(a.d, dimNeg(b.d));
            return res;
        }
        case K_NEG: {
            Q a = evalNode(nd.l);
            a.v = rneg(a.v);
            return a;
        }
        case K_ABS: {
            Q a = evalNode(nd.l);
            a.v = rabs(a.v);
            return a;
        }
        case K_POW: {
            Q a = evalNode(nd.l);
            return powQ(a, nd.pn, nd.pq);
        }
    }
    fail("SYNTAX");
}

// ===================== commands =====================
static string doUnit() {
    if (toks[P].t != T_WORD) fail("SYNTAX");
    string name = toks[P].s;
    P++;
    if (name.size() > 12 || name == "per" || name == "IN") fail("SYNTAX");
    expectOp("=");
    int root = parseSum();
    if (toks[P].t != T_END) fail("SYNTAX");
    if (nameErr) fail("NAME");
    if (isBaseName(name) || userUnits.count(name)) fail("NAME");
    Q v = evalNode(root);
    userUnits[name] = v;
    return "";
}

static string doPrefix() {
    if (toks[P].t != T_WORD) fail("SYNTAX");
    string name = toks[P].s;
    P++;
    if (name == "per" || name == "IN") fail("SYNTAX");
    expectOp("=");
    int root = parseSum();
    if (toks[P].t != T_END) fail("SYNTAX");
    if (nameErr) fail("NAME");
    if (prefixes.count(name)) fail("NAME");
    Q v = evalNode(root);
    if (!isDimZero(v.d)) fail("DIMENSION");
    if (v.v.n.zero()) fail("DIVZERO");
    prefixes[name] = v.v;
    return "";
}

static string doLet() {
    if (toks[P].t != T_WORD && toks[P].t != T_VAR) fail("SYNTAX");
    string name = toks[P].s;
    P++;
    expectOp("=");
    int root = parseSum();
    if (toks[P].t != T_END) fail("SYNTAX");
    if (nameErr) fail("NAME");
    Q v = evalNode(root);
    vars[name] = v;
    return "";
}

static string doShow() {
    int root = parseSum();
    bool hasIn = false;
    vector<pair<string, Q>> us;
    if (isWord("IN")) {
        hasIn = true;
        P++;
        for (;;) {
            if (toks[P].t != T_WORD || toks[P].s == "IN" || toks[P].s == "per") fail("SYNTAX");
            string nm = toks[P].s;
            P++;
            Q u;
            if (!resolveUnit(nm, u)) {
                nameErr = true;
                u = Q{};
            }
            us.push_back(make_pair(nm, u));
            if (isOp(",")) {
                P++;
                continue;
            }
            break;
        }
    }
    if (toks[P].t != T_END) fail("SYNTAX");
    if (nameErr) fail("NAME");

    Q x = evalNode(root);
    if (!hasIn) return fmtNum(x.v) + fmtDims(x.d);

    for (const auto& pr : us)
        if (!(pr.second.d == x.d)) fail("DIMENSION");

    if (us.size() == 1) {
        const Q& u = us[0].second;
        if (u.v.n.zero()) fail("DIVZERO");
        return fmtNum(rdiv(x.v, u.v)) + " " + us[0].first;
    }

    size_t n = us.size();
    for (size_t i = 0; i + 1 < n; i++) {
        const Rat& wn = us[i + 1].second.v;
        if (wn.n.zero()) fail("UNITS");
        Rat ratio = rdiv(us[i].second.v, wn);
        if (ratio.n.neg || ratio.n.zero() || !(ratio.d == Big(1))) fail("UNITS");
    }

    Rat aLast = rabs(us[n - 1].second.v);
    Rat Y = rdiv(rabs(x.v), aLast);
    Big M;
    ll E;
    sigRound(Y, M, E);
    Rat T = rmul(Rat{M, Big(1)}, pow10Rat(E - 11));

    vector<string> parts;
    for (size_t i = 0; i + 1 < n; i++) {
        Rat mi = rdiv(rabs(us[i].second.v), aLast);
        Big k = rfloor(rdiv(T, mi));
        if (!k.zero()) {
            parts.push_back(toStr(k) + " " + us[i].first);
            T = rsub(T, rmul(mi, Rat{k, Big(1)}));
        }
    }
    parts.push_back(exactDec(T) + " " + us[n - 1].first);

    string out = x.v.n.neg ? "-" : "";
    for (size_t i = 0; i < parts.size(); i++) {
        if (i) out += ' ';
        out += parts[i];
    }
    return out;
}

static string runLine(const string& line) {
    pool.clear();
    nameErr = false;
    P = 1;
    try {
        toks = lex(line);
        if (toks[0].t != T_WORD) fail("SYNTAX");
        const string cmd = toks[0].s;
        if (cmd == "UNIT") return doUnit();
        if (cmd == "PREFIX") return doPrefix();
        if (cmd == "LET") return doLet();
        if (cmd == "SHOW") return doShow();
        fail("SYNTAX");
    } catch (const Err& e) {
        return string("ERROR ") + e.k;
    }
    return "ERROR SYNTAX";
}

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);
    string line;
    string outbuf;
    while (getline(cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        bool blank = true;
        for (char c : line)
            if (!isspace((unsigned char)c)) blank = false;
        if (blank) continue;
        string r = runLine(line);
        if (!r.empty()) {
            outbuf += r;
            outbuf += '\n';
        }
    }
    fwrite(outbuf.data(), 1, outbuf.size(), stdout);
    return 0;
}
