// Decimal calculator with General-Decimal-Arithmetic style semantics.
// Single file, C++23, standard library only.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>

using namespace std;
typedef long long ll;
typedef unsigned long long ull;

static bool isD(char c) { return c >= '0' && c <= '9'; }
static bool isA(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// ---------------------------------------------------------------------------
// Big integers: base 1e9, little endian, normalized (no high zero limbs).
// ---------------------------------------------------------------------------
typedef vector<uint32_t> Big;
static const uint32_t BASE = 1000000000u;

static void trimB(Big& a) {
    while (!a.empty() && a.back() == 0) a.pop_back();
}

static Big toBig(const string& s) {
    Big r;
    for (ll end = (ll)s.size(); end > 0; end -= 9) {
        ll start = max(0LL, end - 9);
        uint32_t v = 0;
        for (ll i = start; i < end; i++) v = v * 10 + (uint32_t)(s[i] - '0');
        r.push_back(v);
    }
    trimB(r);
    return r;
}

static string fromBig(const Big& a) {
    if (a.empty()) return "0";
    string s = to_string(a.back());
    char buf[16];
    for (ll i = (ll)a.size() - 2; i >= 0; i--) {
        snprintf(buf, sizeof buf, "%09u", (unsigned)a[i]);
        s += buf;
    }
    return s;
}

static Big mulSchool(const Big& a, const Big& b) {
    if (a.empty() || b.empty()) return Big();
    vector<ull> t(a.size() + b.size() + 1, 0);
    for (size_t i = 0; i < a.size(); i++) {
        ull carry = 0, ai = a[i];
        for (size_t j = 0; j < b.size(); j++) {
            ull cur = t[i + j] + ai * b[j] + carry;
            t[i + j] = cur % BASE;
            carry = cur / BASE;
        }
        size_t k = i + b.size();
        while (carry) {
            ull cur = t[k] + carry;
            t[k] = cur % BASE;
            carry = cur / BASE;
            k++;
        }
    }
    Big r(t.size());
    for (size_t i = 0; i < t.size(); i++) r[i] = (uint32_t)t[i];
    trimB(r);
    return r;
}

static Big addB(const Big& a, const Big& b) {
    Big r;
    ull carry = 0;
    for (size_t i = 0; i < max(a.size(), b.size()) || carry; i++) {
        ull cur = carry;
        if (i < a.size()) cur += a[i];
        if (i < b.size()) cur += b[i];
        r.push_back((uint32_t)(cur % BASE));
        carry = cur / BASE;
    }
    trimB(r);
    return r;
}

// requires a >= b
static Big subB(const Big& a, const Big& b) {
    Big r(a.size());
    ll borrow = 0;
    for (size_t i = 0; i < a.size(); i++) {
        ll cur = (ll)a[i] - borrow - (i < b.size() ? (ll)b[i] : 0LL);
        if (cur < 0) {
            cur += BASE;
            borrow = 1;
        } else {
            borrow = 0;
        }
        r[i] = (uint32_t)cur;
    }
    trimB(r);
    return r;
}

static Big shiftB(const Big& a, size_t k) {
    if (a.empty()) return a;
    Big r(k, 0);
    r.insert(r.end(), a.begin(), a.end());
    return r;
}

static Big mulKara(const Big& a, const Big& b) {
    if (a.size() < 40 || b.size() < 40) return mulSchool(a, b);
    size_t m = max(a.size(), b.size()) / 2;
    Big a0(a.begin(), a.begin() + min(m, a.size()));
    Big b0(b.begin(), b.begin() + min(m, b.size()));
    Big a1, b1;
    if (a.size() > m) a1.assign(a.begin() + m, a.end());
    if (b.size() > m) b1.assign(b.begin() + m, b.end());
    trimB(a0);
    trimB(b0);
    Big z0 = mulKara(a0, b0);
    Big z2 = mulKara(a1, b1);
    Big z1 = subB(subB(mulKara(addB(a0, a1), addB(b0, b1)), z0), z2);
    return addB(addB(z0, shiftB(z1, m)), shiftB(z2, 2 * m));
}

static Big mulBig(const Big& a, const Big& b) { return mulKara(a, b); }

static Big powBig(Big b, ll k) {
    Big r{1};
    while (k > 0) {
        if (k & 1) r = mulBig(r, b);
        k >>= 1;
        if (k) b = mulBig(b, b);
    }
    return r;
}

// ---------------------------------------------------------------------------
// Decimal digit-string helpers. Strings are normalized: no leading zeros,
// zero is "0".
// ---------------------------------------------------------------------------
static string normStr(const string& s) {
    size_t p = s.find_first_not_of('0');
    return p == string::npos ? string("0") : s.substr(p);
}

static int cmpStr(const string& a, const string& b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    int c = a.compare(b);
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

static string addStr(const string& a, const string& b) {
    string r;
    ll i = (ll)a.size() - 1, j = (ll)b.size() - 1;
    int c = 0;
    while (i >= 0 || j >= 0 || c) {
        int s = c;
        if (i >= 0) s += a[i--] - '0';
        if (j >= 0) s += b[j--] - '0';
        r.push_back((char)('0' + s % 10));
        c = s / 10;
    }
    reverse(r.begin(), r.end());
    return normStr(r);
}

// requires a >= b
static string subStr(const string& a, const string& b) {
    string r;
    ll i = (ll)a.size() - 1, j = (ll)b.size() - 1;
    int br = 0;
    while (i >= 0) {
        int s = (a[i] - '0') - br;
        if (j >= 0) s -= (b[j] - '0');
        i--;
        if (j >= 0) j--;
        if (s < 0) {
            s += 10;
            br = 1;
        } else {
            br = 0;
        }
        r.push_back((char)('0' + s));
    }
    reverse(r.begin(), r.end());
    return normStr(r);
}

static string mulStr(const string& a, const string& b) {
    return fromBig(mulBig(toBig(a), toBig(b)));
}

static string powStr(const string& a, ll k) {
    return fromBig(powBig(toBig(a), k));
}

// quotient and remainder of A / B (B nonzero)
static pair<string, string> divStr(const string& A, const string& B) {
    string q, r = "0";
    for (char ch : A) {
        if (r == "0") r = string(1, ch);
        else r.push_back(ch);
        int dq = 0;
        while (cmpStr(r, B) >= 0) {
            r = subStr(r, B);
            dq++;
        }
        q.push_back((char)('0' + dq));
    }
    return {normStr(q), r};
}

// floor(sqrt(N))
static string isqrtStr(const string& N) {
    size_t R = (N.size() + 1) / 2;
    string r(R, '0');
    for (size_t i = 0; i < R; i++) {
        int lo = 0, hi = 9;
        while (lo < hi) {
            int mid = (lo + hi + 1) / 2;
            r[i] = (char)('0' + mid);
            string nr = normStr(r);
            string sq = mulStr(nr, nr);
            if (cmpStr(sq, N) <= 0) lo = mid;
            else hi = mid - 1;
        }
        r[i] = (char)('0' + lo);
    }
    return normStr(r);
}

// ---------------------------------------------------------------------------
// Context and decimal values
// ---------------------------------------------------------------------------
enum Mode { UP, DOWN, CEILING, FLOOR, HALF_UP, HALF_DOWN, HALF_EVEN };

static ll prec = 28;
static Mode rmode = HALF_EVEN;

// kind: 0 finite, 1 infinity, 2 NaN. Finite: value = c * 10^e, c normalized.
struct Dec {
    int kind;
    bool neg;
    string c;
    ll e;
};

static Dec NaNv() { return Dec{2, false, "0", 0}; }
static Dec InfV(bool neg) { return Dec{1, neg, "0", 0}; }
static Dec ZeroV(bool neg, ll e) {
    return Dec{0, neg, "0", max(-9999LL, min(9999LL, e))};
}
static bool isZeroF(const Dec& x) { return x.kind == 0 && x.c == "0"; }

// s + 1 for a digit string
static string addOne(string s) {
    ll i = (ll)s.size() - 1;
    while (i >= 0 && s[i] == '9') {
        s[i] = '0';
        i--;
    }
    if (i < 0) return "1" + s;
    s[i]++;
    return s;
}

// Drop the last 'drop' digits of c (drop >= 1) using rounding mode m.
// sticky: the true value has further nonzero digits below c.
// Returns the kept digits (maybe grown by one digit on carry), or "0".
static string roundDrop(string c, ll drop, bool sticky, bool neg, Mode m) {
    if (drop > (ll)c.size()) c = string((size_t)(drop - (ll)c.size()), '0') + c;
    size_t keep = c.size() - (size_t)drop;
    string kept = c.substr(0, keep);
    int g = c[keep] - '0';
    bool restNZ = sticky;
    for (size_t i = keep + 1; i < c.size(); i++) {
        if (c[i] != '0') {
            restNZ = true;
            break;
        }
    }
    bool anyNZ = (g != 0) || restNZ;
    bool above = (g > 5) || (g == 5 && restNZ);
    bool half = (g == 5 && !restNZ);
    int last = kept.empty() ? 0 : kept.back() - '0';
    bool inc = false;
    switch (m) {
        case UP: inc = anyNZ; break;
        case DOWN: inc = false; break;
        case CEILING: inc = anyNZ && !neg; break;
        case FLOOR: inc = anyNZ && neg; break;
        case HALF_UP: inc = above || half; break;
        case HALF_DOWN: inc = above; break;
        case HALF_EVEN: inc = above || (half && (last % 2 == 1)); break;
    }
    if (kept.empty()) kept = "0";
    if (inc) kept = addOne(kept);
    return kept;
}

// Build a result: round coefficient c (with sticky) to precision using mode m,
// then apply overflow / underflow rules.
static Dec mkM(bool neg, string c, ll e, bool sticky, Mode m) {
    c = normStr(c);
    if (c == "0") return ZeroV(neg, e);
    ll n = prec;
    if ((ll)c.size() > n) {
        ll drop = (ll)c.size() - n;
        c = roundDrop(c, drop, sticky, neg, m);
        e += drop;
        if ((ll)c.size() > n) {
            c.pop_back();
            e += 1;
        }
    }
    ll x = e + (ll)c.size() - 1;
    if (x > 9999) return InfV(neg);
    if (x < -9999) return ZeroV(neg, -9999);
    return Dec{0, neg, c, e};
}

static Dec mk(bool neg, const string& c, ll e, bool sticky = false) {
    return mkM(neg, c, e, sticky, rmode);
}

// Literal: digits with optional dot, optional exponent. Rounded like a result.
static Dec parseLiteral(const string& t) {
    size_t i = 0;
    string ip, fp;
    ll ex = 0;
    while (i < t.size() && isD(t[i])) ip += t[i++];
    if (i < t.size() && t[i] == '.') {
        i++;
        while (i < t.size() && isD(t[i])) fp += t[i++];
    }
    if (i < t.size() && (t[i] == 'e' || t[i] == 'E')) {
        i++;
        bool eneg = false;
        if (i < t.size() && (t[i] == '+' || t[i] == '-')) {
            eneg = (t[i] == '-');
            i++;
        }
        for (; i < t.size(); i++) ex = ex * 10 + (t[i] - '0');
        if (eneg) ex = -ex;
    }
    string coef = normStr(ip + fp);
    return mk(false, coef, ex - (ll)fp.size());
}

static string fmt(const Dec& x) {
    if (x.kind == 2) return "NaN";
    if (x.kind == 1) return x.neg ? "-Infinity" : "Infinity";
    const string& D = x.c;
    ll L = (ll)D.size();
    ll e = x.e;
    ll X = e + L - 1;
    string r;
    if (e <= 0 && X >= -6) {
        ll f = -e;
        if (f == 0) {
            r = D;
        } else if (f < L) {
            r = D.substr(0, (size_t)(L - f)) + "." + D.substr((size_t)(L - f));
        } else {
            r = "0." + string((size_t)(f - L), '0') + D;
        }
    } else {
        r = D.substr(0, 1);
        if (L > 1) r += "." + D.substr(1);
        r += "E";
        r += (X < 0) ? "-" : "+";
        r += to_string(X < 0 ? -X : X);
    }
    return (x.neg ? string("-") : string("")) + r;
}

// ---------------------------------------------------------------------------
// Exact arithmetic on finite values
// ---------------------------------------------------------------------------
// Exact sum of (-1)^na * ma * 10^ea and (-1)^nb * mb * 10^eb.
// Result exponent is min(ea, eb). rm == "0" means exact zero (sign not set).
static void exactAdd(bool na, const string& ma, ll ea, bool nb, const string& mb, ll eb,
                     bool& rn, string& rm, ll& re) {
    ll e = min(ea, eb);
    string A = (ma == "0") ? string("0") : ma + string((size_t)(ea - e), '0');
    string B = (mb == "0") ? string("0") : mb + string((size_t)(eb - e), '0');
    re = e;
    if (A == "0" && B == "0") {
        rn = false;
        rm = "0";
        return;
    }
    if (A == "0") {
        rn = nb;
        rm = B;
        return;
    }
    if (B == "0") {
        rn = na;
        rm = A;
        return;
    }
    if (na == nb) {
        rn = na;
        rm = addStr(A, B);
        return;
    }
    int c = cmpStr(A, B);
    if (c == 0) {
        rn = false;
        rm = "0";
        return;
    }
    if (c > 0) {
        rn = na;
        rm = subStr(A, B);
    } else {
        rn = nb;
        rm = subStr(B, A);
    }
}

// Quotient of a/b truncated toward zero (both finite, b nonzero).
// Returns false if it has more than prec digits (NaN).
static bool intQuot(const Dec& a, const Dec& b, string& q) {
    if (a.c == "0") {
        q = "0";
        return true;
    }
    ll d = a.e - b.e;
    ll lenA = (ll)a.c.size() + max(0LL, d);
    ll lenB = (ll)b.c.size() + max(0LL, -d);
    ll diff = lenA - lenB;
    if (diff > prec) return false;
    if (diff < 0) {
        q = "0";
        return true;
    }
    string A = a.c + string((size_t)max(0LL, d), '0');
    string B = b.c + string((size_t)max(0LL, -d), '0');
    q = divStr(A, B).first;
    return (ll)q.size() <= prec;
}

// ---------------------------------------------------------------------------
// Division of finite nonzero values: ca*10^ea / (cb*10^eb)
// ---------------------------------------------------------------------------
static Dec divFinite(bool sg, const string& ca, ll ea, const string& cb, ll eb) {
    ll ideal = ea - eb;
    ll k = 4 * (ll)cb.size() + prec + 2;
    string A = ca + string((size_t)k, '0');
    pair<string, string> qr = divStr(A, cb);
    const string& X = qr.first;
    bool sticky = (qr.second != "0");
    if (!sticky) {
        size_t t = X.size() - X.find_last_not_of('0') - 1;
        string M = X.substr(0, X.size() - t);
        ll p = ideal - k + (ll)t;
        ll S = (ll)M.size();
        if (S <= prec) {
            ll lo = p + S - prec;
            ll hi = p;
            ll e = min(max(ideal, lo), hi);
            return mk(sg, M + string((size_t)(p - e), '0'), e);
        }
    }
    return mk(sg, X, ideal - k, sticky);
}

// 1 / (pc * 10^pe) with pc normalized (no trailing zeros) and nonzero.
static Dec recipPow(bool neg, const string& pc, ll pe) {
    ll L = (ll)pc.size();
    if (L <= 200) return divFinite(neg, "1", 0, pc, pe);
    // Long divisor: exact representation is impossible, so only the
    // leading digits and a sticky flag are needed. Use bounds from the
    // leading digits of pc.
    ll w = min(L, prec + 40);
    ll s = L - w;
    string T = pc.substr(0, (size_t)w);
    ll m = prec + 2 + w;
    string oneM = "1" + string((size_t)m, '0');
    string hiQ = divStr(oneM, T).first;
    string loQ = divStr(oneM, addStr(T, "1")).first;
    if (loQ == hiQ) return mk(neg, hiQ, -(s + m) - pe, true);
    return divFinite(neg, "1", 0, pc, pe);
}

// ---------------------------------------------------------------------------
// Arithmetic operators
// ---------------------------------------------------------------------------
static Dec addDec(const Dec& a, const Dec& b, bool sub) {
    bool bn = sub ? !b.neg : b.neg;
    if (a.kind == 2 || b.kind == 2) return NaNv();
    if (a.kind == 1 && b.kind == 1) return (a.neg == bn) ? InfV(a.neg) : NaNv();
    if (a.kind == 1) return InfV(a.neg);
    if (b.kind == 1) return InfV(bn);
    bool rn;
    string rm;
    ll re;
    exactAdd(a.neg, a.c, a.e, bn, b.c, b.e, rn, rm, re);
    if (rm == "0") {
        bool sg = (a.neg && bn) || (a.neg != bn && rmode == FLOOR);
        return mkM(sg, "0", re, false, rmode);
    }
    return mk(rn, rm, re);
}

static Dec mulDec(const Dec& a, const Dec& b) {
    if (a.kind == 2 || b.kind == 2) return NaNv();
    bool sg = a.neg != b.neg;
    if ((a.kind == 1 && isZeroF(b)) || (b.kind == 1 && isZeroF(a))) return NaNv();
    if (a.kind == 1 || b.kind == 1) return InfV(sg);
    return mk(sg, mulStr(a.c, b.c), a.e + b.e);
}

static Dec divDec(const Dec& a, const Dec& b) {
    if (a.kind == 2 || b.kind == 2) return NaNv();
    bool sg = a.neg != b.neg;
    if (a.kind == 1) {
        if (b.kind == 1) return NaNv();
        return InfV(sg);
    }
    if (b.kind == 1) return ZeroV(sg, -9999);
    bool az = isZeroF(a), bz = isZeroF(b);
    if (bz) {
        if (az) return NaNv();
        return InfV(sg);
    }
    if (az) return mk(sg, "0", a.e - b.e);
    return divFinite(sg, a.c, a.e, b.c, b.e);
}

static Dec idivDec(const Dec& a, const Dec& b) {
    if (a.kind == 2 || b.kind == 2) return NaNv();
    bool sg = a.neg != b.neg;
    if (a.kind == 1) {
        if (b.kind == 1) return NaNv();
        return InfV(sg);
    }
    if (b.kind == 1) return ZeroV(sg, 0);
    bool az = isZeroF(a), bz = isZeroF(b);
    if (bz) {
        if (az) return NaNv();
        return InfV(sg);
    }
    if (az) return ZeroV(sg, 0);
    string q;
    if (!intQuot(a, b, q)) return NaNv();
    return mk(sg, q, 0);
}

static Dec remDec(const Dec& a, const Dec& b) {
    if (a.kind == 2 || b.kind == 2) return NaNv();
    if (a.kind == 1) return NaNv();
    if (isZeroF(b)) return NaNv();
    if (b.kind == 1) return mk(a.neg, a.c, a.e);
    string q;
    if (!intQuot(a, b, q)) return NaNv();
    // r = a - b*q exactly, exponent min(ea, eb), then rounded
    string bq = mulStr(b.c, q);
    bool rn;
    string rm;
    ll re;
    exactAdd(a.neg, a.c, a.e, !a.neg, bq, b.e, rn, rm, re);
    if (rm == "0") return mkM(a.neg, "0", re, false, rmode);
    return mk(rn, rm, re);
}

// Whole number value of b in [-999, 999] (or any whole number, returns false if too big)
static bool wholeVal(const Dec& b, ll& v) {
    if (isZeroF(b)) {
        v = 0;
        return true;
    }
    if (b.kind != 0) return false;
    ll len = (ll)b.c.size();
    ll e = b.e;
    string s;
    if (e >= 0) {
        if (len + e > 3) return false;
        s = b.c + string((size_t)e, '0');
    } else {
        ll z = -e;
        if (z >= len) return false;
        if (b.c.substr((size_t)(len - z)) != string((size_t)z, '0')) return false;
        s = b.c.substr(0, (size_t)(len - z));
    }
    if (s.size() > 3) return false;
    v = stoll(s);
    if (b.neg) v = -v;
    return true;
}

static Dec powDec(const Dec& a, const Dec& b) {
    if (a.kind == 2 || b.kind == 2) return NaNv();
    ll v = 0;
    if (!wholeVal(b, v) || v > 999 || v < -999) return NaNv();
    if (v == 0) {
        if (isZeroF(a)) return NaNv();
        return mk(false, "1", 0);
    }
    ll k = v < 0 ? -v : v;
    bool odd = (k % 2) == 1;
    bool pneg = a.neg && odd;
    if (a.kind == 1) {
        if (v > 0) return InfV(pneg);
        return ZeroV(pneg, 0);
    }
    if (isZeroF(a)) {
        if (v > 0) return mk(pneg, "0", a.e * k);
        return InfV(pneg);
    }
    size_t tz = a.c.size() - a.c.find_last_not_of('0') - 1;
    string cp = a.c.substr(0, a.c.size() - tz);
    ll pe = (a.e + (ll)tz) * k;
    if (v > 0) return mk(pneg, powStr(cp, k), pe);
    return recipPow(pneg, powStr(cp, k), pe);
}

// Unary sign: flip=true for "-x", false for "+x". Zero results are positive.
static Dec signedOp(const Dec& x, bool flip) {
    if (x.kind == 2) return x;
    if (x.kind == 1) return InfV(flip ? !x.neg : x.neg);
    if (x.c == "0") return mk(false, "0", x.e);
    return mk(flip ? !x.neg : x.neg, x.c, x.e);
}

// ---------------------------------------------------------------------------
// Functions
// ---------------------------------------------------------------------------
static Dec sqrtDec(const Dec& x) {
    if (x.kind == 2) return x;
    if (x.kind == 1) return x.neg ? NaNv() : InfV(false);
    ll ideal = (x.e >= 0) ? x.e / 2 : -((-x.e + 1) / 2);  // floor(e/2)
    if (isZeroF(x)) return ZeroV(x.neg, ideal);
    if (x.neg) return NaNv();
    string c = x.c;
    if (x.e % 2 != 0) c += "0";
    string s = isqrtStr(c);
    if (mulStr(s, s) == c) return mkM(false, s, ideal, false, HALF_EVEN);
    ll t = prec + 2;
    string n2 = c + string((size_t)(2 * t), '0');
    string s2 = isqrtStr(n2);
    return mkM(false, s2, ideal - t, true, HALF_EVEN);
}

static Dec absFn(const Dec& x) {
    if (x.kind == 2) return x;
    if (x.kind == 1) return InfV(false);
    return mk(false, x.c, x.e);
}

static Dec negFn(const Dec& x) {
    if (x.kind == 2) return x;
    if (x.kind == 1) return InfV(!x.neg);
    return Dec{0, !x.neg, x.c, x.e};
}

static Dec stripFn(const Dec& x) {
    if (x.kind != 0) return x;
    if (x.c == "0") return ZeroV(x.neg, 0);
    size_t tz = x.c.size() - x.c.find_last_not_of('0') - 1;
    return Dec{0, x.neg, x.c.substr(0, x.c.size() - tz), x.e + (ll)tz};
}

// Rounds with the current mode, keeping the sign (used by min/max).
static Dec roundDec(const Dec& x) {
    if (x.kind != 0) return x;
    return mk(x.neg, x.c, x.e);
}

static Dec roundFn(const Dec& x, const Dec& k) {
    ll kv = 0;
    if (!wholeVal(k, kv) || kv < -99 || kv > 99) return NaNv();
    if (x.kind == 2) return NaNv();
    if (x.kind == 1) return x;
    ll T = -kv;
    if (x.c == "0") return ZeroV(x.neg, T);
    string kept;
    if (x.e >= T) {
        if ((ll)x.c.size() + (x.e - T) > prec) return NaNv();
        kept = x.c + string((size_t)(x.e - T), '0');
    } else {
        kept = roundDrop(x.c, T - x.e, false, x.neg, rmode);
        if ((ll)kept.size() > prec) return NaNv();
    }
    kept = normStr(kept);
    if (kept == "0") return ZeroV(x.neg, T);
    return Dec{0, x.neg, kept, T};
}

// -1, 0, 1 by value; both operands must not be NaN.
static int cmpVal(const Dec& a, const Dec& b) {
    if (a.kind == 1 || b.kind == 1) {
        if (a.kind == 1 && b.kind == 1) return (a.neg == b.neg) ? 0 : (a.neg ? -1 : 1);
        if (a.kind == 1) return a.neg ? -1 : 1;
        return b.neg ? 1 : -1;
    }
    bool rn;
    string rm;
    ll re;
    exactAdd(a.neg, a.c, a.e, !b.neg, b.c, b.e, rn, rm, re);
    if (rm == "0") return 0;
    return rn ? -1 : 1;
}

static Dec minmaxFn(const Dec& a, const Dec& b, bool isMin) {
    if (a.kind == 2 || b.kind == 2) return NaNv();
    int c = cmpVal(a, b);
    const Dec& pick = isMin ? ((c <= 0) ? a : b) : ((c >= 0) ? a : b);
    return roundDec(pick);
}

static Dec cmpFn(const Dec& a, const Dec& b) {
    if (a.kind == 2 || b.kind == 2) return NaNv();
    int c = cmpVal(a, b);
    return Dec{0, c < 0, string(1, (char)('0' + abs(c))), 0};
}

// ---------------------------------------------------------------------------
// Tokenizer, parser, commands
// ---------------------------------------------------------------------------
enum TT { T_NUM, T_NAME, T_OP, T_END };
struct Tok {
    TT t;
    string s;
};

static bool tokenize(const string& line, vector<Tok>& out) {
    size_t i = 0, n = line.size();
    for (;;) {
        while (i < n && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) i++;
        if (i >= n) break;
        char ch = line[i];
        if (isD(ch) || (ch == '.' && i + 1 < n && isD(line[i + 1]))) {
            size_t st = i;
            bool dot = false;
            while (i < n && (isD(line[i]) || (line[i] == '.' && !dot))) {
                if (line[i] == '.') dot = true;
                i++;
            }
            if (i < n && (line[i] == 'e' || line[i] == 'E')) {
                size_t j = i + 1;
                if (j < n && (line[j] == '+' || line[j] == '-')) j++;
                size_t ds = j;
                while (j < n && isD(line[j])) j++;
                if (j > ds) {
                    if (j - ds > 4) return false;
                    i = j;
                }
            }
            out.push_back({T_NUM, line.substr(st, i - st)});
            continue;
        }
        if (isA(ch) || ch == '_') {
            size_t st = i;
            while (i < n && (isA(line[i]) || line[i] == '_')) i++;
            out.push_back({T_NAME, line.substr(st, i - st)});
            continue;
        }
        if (ch == '/' && i + 1 < n && line[i + 1] == '/') {
            out.push_back({T_OP, "//"});
            i += 2;
            continue;
        }
        if (string("+-*/%^(),").find(ch) != string::npos) {
            out.push_back({T_OP, string(1, ch)});
            i++;
            continue;
        }
        return false;
    }
    out.push_back({T_END, ""});
    return true;
}

struct ParseError {};

static map<string, Dec> vars;

static string lowerStr(string s) {
    for (char& ch : s) ch = (char)tolower((unsigned char)ch);
    return s;
}

static bool isFuncName(const string& s) {
    static const char* names[] = {"abs", "neg", "round", "strip", "min", "max", "cmp", "sqrt"};
    for (const char* nm : names)
        if (s == nm) return true;
    return false;
}

static Dec callFunc(const string& f, const vector<Dec>& a) {
    auto need = [&](size_t k) {
        if (a.size() != k) throw ParseError{};
    };
    if (f == "abs") { need(1); return absFn(a[0]); }
    if (f == "neg") { need(1); return negFn(a[0]); }
    if (f == "strip") { need(1); return stripFn(a[0]); }
    if (f == "sqrt") { need(1); return sqrtDec(a[0]); }
    if (f == "round") { need(2); return roundFn(a[0], a[1]); }
    if (f == "min") { need(2); return minmaxFn(a[0], a[1], true); }
    if (f == "max") { need(2); return minmaxFn(a[0], a[1], false); }
    if (f == "cmp") { need(2); return cmpFn(a[0], a[1]); }
    throw ParseError{};
}

struct Parser {
    vector<Tok> T;
    size_t p = 0;

    bool op(const char* s) const { return T[p].t == T_OP && T[p].s == s; }
    void expect(const char* s) {
        if (!op(s)) throw ParseError{};
        p++;
    }

    // + and - (left to right)
    Dec expr() {
        Dec v = term();
        while (op("+") || op("-")) {
            bool minus = op("-");
            p++;
            Dec r = term();
            v = addDec(v, r, minus);
        }
        return v;
    }

    // * / // % (left to right)
    Dec term() {
        Dec v = unary();
        while (op("*") || op("/") || op("//") || op("%")) {
            string o = T[p].s;
            p++;
            Dec r = unary();
            if (o == "*") v = mulDec(v, r);
            else if (o == "/") v = divDec(v, r);
            else if (o == "//") v = idivDec(v, r);
            else v = remDec(v, r);
        }
        return v;
    }

    // sign in front
    Dec unary() {
        if (op("-")) {
            p++;
            Dec x = unary();
            return signedOp(x, true);
        }
        if (op("+")) {
            p++;
            Dec x = unary();
            return signedOp(x, false);
        }
        return power();
    }

    // ^ (right to left); a sign is allowed on its right
    Dec power() {
        Dec b = atom();
        if (op("^")) {
            p++;
            Dec x = powRhs();
            return powDec(b, x);
        }
        return b;
    }

    Dec powRhs() {
        if (op("-")) {
            p++;
            Dec x = powRhs();
            return signedOp(x, true);
        }
        if (op("+")) {
            p++;
            Dec x = powRhs();
            return signedOp(x, false);
        }
        return power();
    }

    Dec atom() {
        Tok t = T[p];
        if (t.t == T_NUM) {
            p++;
            return parseLiteral(t.s);
        }
        if (t.t == T_OP && t.s == "(") {
            p++;
            Dec v = expr();
            expect(")");
            return v;
        }
        if (t.t == T_NAME) {
            p++;
            if (op("(")) {
                p++;
                vector<Dec> args;
                if (!op(")")) {
                    args.push_back(expr());
                    while (op(",")) {
                        p++;
                        args.push_back(expr());
                    }
                }
                expect(")");
                return callFunc(t.s, args);
            }
            string low = lowerStr(t.s);
            if (low == "nan") return NaNv();
            if (low == "inf") return InfV(false);
            auto it = vars.find(t.s);
            if (it == vars.end()) throw ParseError{};
            return it->second;
        }
        throw ParseError{};
    }
};

// Parses toks[start..] as a whole expression.
static Dec parseFrom(const vector<Tok>& toks, size_t start) {
    Parser P;
    P.T = toks;
    P.p = start;
    Dec v = P.expr();
    if (P.T[P.p].t != T_END) throw ParseError{};
    return v;
}

static void handleLine(const string& line, string& out) {
    vector<Tok> toks;
    if (!tokenize(line, toks)) {
        out += "ERROR\n";
        return;
    }
    try {
        if (toks[0].t == T_NAME && toks[0].s == "PREC") {
            if (toks.size() != 3 || toks[1].t != T_NUM) throw ParseError{};
            for (char ch : toks[1].s)
                if (!isD(ch)) throw ParseError{};
            string d = normStr(toks[1].s);
            if (d.size() > 2) throw ParseError{};
            int v = stoi(d);
            if (v < 1 || v > 60) throw ParseError{};
            prec = v;
            return;
        }
        if (toks[0].t == T_NAME && toks[0].s == "ROUND") {
            if (toks.size() != 3 || toks[1].t != T_NAME) throw ParseError{};
            static const pair<const char*, Mode> modes[] = {
                {"UP", UP},         {"DOWN", DOWN},         {"CEILING", CEILING},
                {"FLOOR", FLOOR},   {"HALF_UP", HALF_UP},   {"HALF_DOWN", HALF_DOWN},
                {"HALF_EVEN", HALF_EVEN}};
            for (const auto& md : modes) {
                if (toks[1].s == md.first) {
                    rmode = md.second;
                    return;
                }
            }
            throw ParseError{};
        }
        if (toks[0].t == T_NAME && toks[0].s == "LET") {
            if (toks.size() < 3 || toks[1].t != T_NAME) throw ParseError{};
            string name = toks[1].s;
            for (char ch : name)
                if (!isA(ch)) throw ParseError{};
            string low = lowerStr(name);
            if (low == "nan" || low == "inf" || isFuncName(name)) throw ParseError{};
            Dec v = parseFrom(toks, 2);
            vars[name] = v;
            return;
        }
        Dec v = parseFrom(toks, 0);
        out += fmt(v);
        out += "\n";
    } catch (ParseError&) {
        out += "ERROR\n";
    }
}

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);
    string line, out;
    while (getline(cin, line)) handleLine(line, out);
    cout << out;
    return 0;
}
