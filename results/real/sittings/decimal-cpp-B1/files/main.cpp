// Decimal calculator (see task). Reads commands on stdin, writes results on stdout.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using namespace std;
typedef long long ll;

struct ParseError {};

enum Mode { UP, DOWN, CEILING, FLOOR, HALF_UP, HALF_DOWN, HALF_EVEN };

static int PREC = 28;
static Mode MODE = HALF_EVEN;
static const ll EMAX = 9999;
static const ll EMIN = -9999;

// ============================ Big unsigned integers ============================
// Base 1e9, little-endian limbs, no leading zero limbs; zero = empty vector.
static const uint32_t BASE = 1000000000u;

struct Big {
    vector<uint32_t> v;
};

static void trimBig(Big& b) {
    while (!b.v.empty() && b.v.back() == 0) b.v.pop_back();
}

static Big bigFromU(uint64_t x) {
    Big r;
    while (x) {
        r.v.push_back((uint32_t)(x % BASE));
        x /= BASE;
    }
    return r;
}

static Big bigFromDec(const string& s) {
    Big r;
    size_t end = s.size();
    while (end > 0) {
        size_t start = end >= 9 ? end - 9 : 0;
        uint32_t x = 0;
        for (size_t i = start; i < end; i++) x = x * 10 + (uint32_t)(s[i] - '0');
        r.v.push_back(x);
        end = start;
    }
    trimBig(r);
    return r;
}

static string bigToDec(const Big& b) {
    if (b.v.empty()) return "0";
    string s = to_string(b.v.back());
    char buf[16];
    for (int i = (int)b.v.size() - 2; i >= 0; i--) {
        snprintf(buf, sizeof buf, "%09u", (unsigned)b.v[i]);
        s += buf;
    }
    return s;
}

static int bigCmp(const Big& a, const Big& b) {
    if (a.v.size() != b.v.size()) return a.v.size() < b.v.size() ? -1 : 1;
    for (size_t i = a.v.size(); i-- > 0;)
        if (a.v[i] != b.v[i]) return a.v[i] < b.v[i] ? -1 : 1;
    return 0;
}

static Big bigAdd(const Big& a, const Big& b) {
    Big r;
    size_t n = max(a.v.size(), b.v.size());
    uint64_t carry = 0;
    for (size_t i = 0; i < n; i++) {
        uint64_t s = carry;
        if (i < a.v.size()) s += a.v[i];
        if (i < b.v.size()) s += b.v[i];
        r.v.push_back((uint32_t)(s % BASE));
        carry = s / BASE;
    }
    if (carry) r.v.push_back((uint32_t)carry);
    trimBig(r);
    return r;
}

// requires a >= b
static Big bigSub(const Big& a, const Big& b) {
    Big r;
    int64_t borrow = 0;
    for (size_t i = 0; i < a.v.size(); i++) {
        int64_t x = (int64_t)a.v[i] - borrow;
        if (i < b.v.size()) x -= (int64_t)b.v[i];
        if (x < 0) {
            x += BASE;
            borrow = 1;
        } else {
            borrow = 0;
        }
        r.v.push_back((uint32_t)x);
    }
    trimBig(r);
    return r;
}

// Limb-vector arithmetic (base 1e9, little-endian, trimmed) used by Big and Karatsuba.
typedef vector<uint32_t> Limbs;

static void trimL(Limbs& a) {
    while (!a.empty() && a.back() == 0) a.pop_back();
}

static Limbs addL(const Limbs& a, const Limbs& b) {
    Limbs r;
    size_t n = max(a.size(), b.size());
    uint64_t carry = 0;
    for (size_t i = 0; i < n; i++) {
        uint64_t s = carry;
        if (i < a.size()) s += a[i];
        if (i < b.size()) s += b[i];
        r.push_back((uint32_t)(s % BASE));
        carry = s / BASE;
    }
    if (carry) r.push_back((uint32_t)carry);
    trimL(r);
    return r;
}

// requires a >= b
static Limbs subL(const Limbs& a, const Limbs& b) {
    Limbs r;
    int64_t borrow = 0;
    for (size_t i = 0; i < a.size(); i++) {
        int64_t x = (int64_t)a[i] - borrow;
        if (i < b.size()) x -= (int64_t)b[i];
        if (x < 0) {
            x += BASE;
            borrow = 1;
        } else {
            borrow = 0;
        }
        r.push_back((uint32_t)x);
    }
    trimL(r);
    return r;
}

// r += x * BASE^shift (r must be large enough for the result)
static void addShiftInto(Limbs& r, const Limbs& x, size_t shift) {
    uint64_t carry = 0;
    size_t i = 0;
    for (; i < x.size(); i++) {
        uint64_t s = (uint64_t)r[i + shift] + x[i] + carry;
        r[i + shift] = (uint32_t)(s % BASE);
        carry = s / BASE;
    }
    size_t k = i + shift;
    while (carry) {
        uint64_t s = (uint64_t)r[k] + carry;
        r[k] = (uint32_t)(s % BASE);
        carry = s / BASE;
        k++;
    }
}

static Limbs mulSchool(const Limbs& a, const Limbs& b) {
    if (a.empty() || b.empty()) return Limbs();
    vector<uint64_t> t(a.size() + b.size() + 1, 0);
    for (size_t i = 0; i < a.size(); i++) {
        uint64_t carry = 0;
        for (size_t j = 0; j < b.size(); j++) {
            uint64_t cur = t[i + j] + (uint64_t)a[i] * b[j] + carry;
            t[i + j] = cur % BASE;
            carry = cur / BASE;
        }
        size_t k = i + b.size();
        while (carry) {
            uint64_t cur = t[k] + carry;
            t[k] = cur % BASE;
            carry = cur / BASE;
            k++;
        }
    }
    Limbs r(t.size());
    for (size_t i = 0; i < t.size(); i++) r[i] = (uint32_t)t[i];
    trimL(r);
    return r;
}

static Limbs mulKara(const Limbs& a, const Limbs& b) {
    if (a.empty() || b.empty()) return Limbs();
    if (a.size() < 48 || b.size() < 48) return mulSchool(a, b);
    size_t m = max(a.size(), b.size()) / 2;
    Limbs a0(a.begin(), a.begin() + (long)min(m, a.size()));
    Limbs a1;
    if (a.size() > m) a1.assign(a.begin() + (long)m, a.end());
    Limbs b0(b.begin(), b.begin() + (long)min(m, b.size()));
    Limbs b1;
    if (b.size() > m) b1.assign(b.begin() + (long)m, b.end());
    trimL(a0);
    trimL(a1);
    trimL(b0);
    trimL(b1);
    Limbs z0 = mulKara(a0, b0);
    Limbs z2 = mulKara(a1, b1);
    Limbs z1 = mulKara(addL(a0, a1), addL(b0, b1));
    z1 = subL(subL(z1, z0), z2);
    Limbs r(a.size() + b.size() + 2, 0);
    addShiftInto(r, z0, 0);
    addShiftInto(r, z1, m);
    addShiftInto(r, z2, 2 * m);
    trimL(r);
    return r;
}

static Big bigMul(const Big& a, const Big& b) {
    Big r;
    r.v = mulKara(a.v, b.v);
    return r;
}

static Big bigMulSmall(const Big& a, uint32_t m) {
    Big r;
    uint64_t carry = 0;
    for (uint32_t x : a.v) {
        uint64_t cur = (uint64_t)x * m + carry;
        r.v.push_back((uint32_t)(cur % BASE));
        carry = cur / BASE;
    }
    while (carry) {
        r.v.push_back((uint32_t)(carry % BASE));
        carry /= BASE;
    }
    trimBig(r);
    return r;
}

// Left-to-right binary exponentiation: squarings of the growing result, multiplications by the small base.
static Big bigPow(const Big& base, ll e) {
    Big r = bigFromU(1);
    int top = 0;
    while ((e >> (top + 1)) > 0) top++;
    for (int bit = top; bit >= 0; bit--) {
        r = bigMul(r, r);
        if ((e >> bit) & 1) r = bigMul(r, base);
    }
    return r;
}

// ============================ Digit-string helpers ============================
static string zeros(ll k) { return string((size_t)(k < 0 ? 0 : k), '0'); }

static string normalize(const string& s) {
    size_t i = 0;
    while (i < s.size() && s[i] == '0') i++;
    if (i == s.size()) return "0";
    return s.substr(i);
}

// increments a decimal digit string; "" becomes "1", "99" becomes "100"
static string incStr(string s) {
    int i = (int)s.size() - 1;
    while (i >= 0) {
        if (s[i] == '9') {
            s[i] = '0';
            i--;
        } else {
            s[i]++;
            return s;
        }
    }
    return "1" + s;
}

static string addMag(const string& a, const string& b) {
    string r;
    int i = (int)a.size() - 1, j = (int)b.size() - 1, c = 0;
    while (i >= 0 || j >= 0 || c) {
        int s = c;
        if (i >= 0) s += a[i--] - '0';
        if (j >= 0) s += b[j--] - '0';
        r.push_back((char)('0' + s % 10));
        c = s / 10;
    }
    reverse(r.begin(), r.end());
    return normalize(r);
}

// requires a >= b (both normalized)
static string subMag(const string& a, const string& b) {
    string r;
    int i = (int)a.size() - 1, j = (int)b.size() - 1, br = 0;
    while (i >= 0) {
        int s = (a[i--] - '0') - br;
        if (j >= 0) s -= b[j--] - '0';
        if (s < 0) {
            s += 10;
            br = 1;
        } else {
            br = 0;
        }
        r.push_back((char)('0' + s));
    }
    reverse(r.begin(), r.end());
    return normalize(r);
}

static int cmpMag(const string& a, const string& b) {  // normalized inputs
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    if (a == b) return 0;
    return a < b ? -1 : 1;
}

// ============================ Numbers ============================
// kind: 0 finite (d = coefficient digits without leading zeros, "0" for zero), 1 infinity, 2 NaN
struct Num {
    int kind = 0;
    bool neg = false;
    string d = "0";
    ll e = 0;
};

static Num mkNaN() {
    Num r;
    r.kind = 2;
    return r;
}

static Num mkInf(bool neg) {
    Num r;
    r.kind = 1;
    r.neg = neg;
    return r;
}

static Num mkZero(bool neg, ll e) {
    Num r;
    r.neg = neg;
    r.d = "0";
    r.e = e < EMIN ? EMIN : (e > EMAX ? EMAX : e);
    return r;
}

static Num mkOne() {
    Num r;
    r.d = "1";
    r.e = 0;
    return r;
}

static bool isZeroNum(const Num& x) { return x.kind == 0 && x.d == "0"; }

// Decides whether the kept digits get incremented (magnitude grows) for a dropped part
// whose first digit is `first`, with `restNZ` saying whether any later dropped digit is nonzero.
static bool incDecision(Mode m, bool neg, char first, bool restNZ, const string& K) {
    bool anyNZ = first != '0' || restNZ;
    bool odd = !K.empty() && ((K.back() - '0') % 2 == 1);
    switch (m) {
        case UP: return anyNZ;
        case DOWN: return false;
        case CEILING: return anyNZ && !neg;
        case FLOOR: return anyNZ && neg;
        case HALF_UP: return first >= '5';
        case HALF_DOWN: return first > '5' || (first == '5' && restNZ);
        case HALF_EVEN: return first > '5' || (first == '5' && (restNZ || odd));
    }
    return false;
}

// Rounds the exact value (-1)^neg * D * 10^E (plus `sticky` = nonzero tail below D) to n digits,
// then applies the overflow / underflow rules.
static Num roundSig(bool neg, const string& D, ll E, bool sticky, Mode m, int n) {
    if (D == "0") return mkZero(neg, E);
    string K = D;
    ll E2 = E;
    if ((ll)D.size() > n) {
        ll k = (ll)D.size() - n;
        K = D.substr(0, (size_t)n);
        char first = D[(size_t)n];
        bool restNZ = sticky;
        for (size_t i = (size_t)n + 1; i < D.size() && !restNZ; i++)
            if (D[i] != '0') restNZ = true;
        E2 += k;
        if (incDecision(m, neg, first, restNZ, K)) {
            K = incStr(K);
            if ((ll)K.size() > n) {
                K.pop_back();
                E2 += 1;
            }
        }
    }
    ll x = E2 + (ll)K.size() - 1;
    if (x > EMAX) return mkInf(neg);
    if (x < -9999) return mkZero(neg, -9999);
    Num r;
    r.neg = neg;
    r.d = K;
    r.e = E2;
    return r;
}

// Coefficient of the value D*10^E expressed with exponent T (for round(x,k)).
static string roundToExp(const string& D, ll E, ll T, Mode m, bool neg) {
    if (D == "0") return "0";
    if (E >= T) return D + zeros(E - T);
    ll k = T - E;
    ll L = (ll)D.size();
    string K, dropped;
    if (k <= L) {
        K = D.substr(0, (size_t)(L - k));
        dropped = D.substr((size_t)(L - k));
    } else {
        dropped = zeros(k - L) + D;
    }
    bool restNZ = false;
    for (size_t i = 1; i < dropped.size() && !restNZ; i++)
        if (dropped[i] != '0') restNZ = true;
    if (incDecision(m, neg, dropped[0], restNZ, K)) return incStr(K);
    return K.empty() ? "0" : K;
}

// Exact sum of two finite numbers (no rounding). Zero results have d == "0"; sign is set by caller.
static Num addExact(const Num& a, const Num& b) {
    ll E = min(a.e, b.e);
    string A = normalize(a.d + zeros(a.e - E));
    string B = normalize(b.d + zeros(b.e - E));
    Num r;
    r.e = E;
    if (a.neg == b.neg) {
        r.d = addMag(A, B);
        r.neg = a.neg;
    } else {
        int c = cmpMag(A, B);
        if (c == 0) {
            r.d = "0";
            r.neg = false;
        } else if (c > 0) {
            r.d = subMag(A, B);
            r.neg = a.neg;
        } else {
            r.d = subMag(B, A);
            r.neg = b.neg;
        }
    }
    return r;
}

static Num negateNum(Num x) {
    if (x.kind != 2) x.neg = !x.neg;
    return x;
}

static Num addOp(const Num& a, const Num& b) {
    if (a.kind == 2 || b.kind == 2) return mkNaN();
    if (a.kind == 1 || b.kind == 1) {
        if (a.kind == 1 && b.kind == 1) return a.neg == b.neg ? mkInf(a.neg) : mkNaN();
        return a.kind == 1 ? mkInf(a.neg) : mkInf(b.neg);
    }
    Num s = addExact(a, b);
    if (s.d == "0") {
        bool neg = (a.neg && b.neg) || (a.neg != b.neg && MODE == FLOOR);
        return mkZero(neg, s.e);
    }
    return roundSig(s.neg, s.d, s.e, false, MODE, PREC);
}

static Num subOp(const Num& a, const Num& b) { return addOp(a, negateNum(b)); }

static Num mulOp(const Num& a, const Num& b) {
    if (a.kind == 2 || b.kind == 2) return mkNaN();
    bool neg = a.neg != b.neg;
    if (a.kind == 1 || b.kind == 1) {
        const Num& o = (a.kind == 1) ? b : a;
        if (o.kind == 0 && isZeroNum(o)) return mkNaN();
        return mkInf(neg);
    }
    if (isZeroNum(a) || isZeroNum(b)) return mkZero(neg, a.e + b.e);
    string P = bigToDec(bigMul(bigFromDec(a.d), bigFromDec(b.d)));
    return roundSig(neg, P, a.e + b.e, false, MODE, PREC);
}

// Long division: Q = floor(N / D) where D is the decimal string Ds (normalized, nonzero).
// Returns the remainder; Q gets the normalized quotient digits.
static Big divmodStr(const string& N, const string& Ds, string& Q) {
    Big D = bigFromDec(Ds);
    size_t L = Ds.size();
    Q.clear();
    if (N.size() < L) {
        Q = "0";
        return bigFromDec(N);
    }
    Big rem = bigFromDec(N.substr(0, L - 1));
    for (size_t i = L - 1; i < N.size(); i++) {
        rem = bigMulSmall(rem, 10);
        rem = bigAdd(rem, bigFromU((uint64_t)(N[i] - '0')));
        int q = 0;
        while (bigCmp(rem, D) >= 0) {
            rem = bigSub(rem, D);
            q++;
        }
        Q.push_back((char)('0' + q));
    }
    Q = normalize(Q);
    return rem;
}

// a / b for finite nonzero a and b.
static Num divNonZero(bool neg, const Num& a, const Num& b) {
    ll n = PREC;
    ll t = a.e - b.e;
    ll L = (ll)b.d.size(), LA = (ll)a.d.size();
    ll s = max(0LL, n + 2 + L - LA);
    string N = a.d + zeros(s);
    string Q;
    Big R = divmodStr(N, b.d, Q);
    ll E = t - s;
    bool exact = R.v.empty();
    if (exact) {
        string Qs = Q;
        ll tz = 0;
        while (Qs.size() > 1 && Qs.back() == '0') {
            Qs.pop_back();
            tz++;
        }
        ll vlow = E + tz;
        ll xtop = E + (ll)Q.size() - 1;
        if ((ll)Qs.size() <= n) {
            ll lo = xtop - n + 1, hi = vlow;
            ll Ep = min(max(t, lo), hi);
            string coef = Qs + zeros(vlow - Ep);
            return roundSig(neg, coef, Ep, false, MODE, PREC);
        }
    }
    return roundSig(neg, Q, E, !exact, MODE, PREC);
}

static Num divOp(const Num& a, const Num& b) {
    if (a.kind == 2 || b.kind == 2) return mkNaN();
    bool neg = a.neg != b.neg;
    if (a.kind == 1) return b.kind == 1 ? mkNaN() : mkInf(neg);
    if (b.kind == 1) return mkZero(neg, EMIN);
    if (isZeroNum(b)) return isZeroNum(a) ? mkNaN() : mkInf(neg);
    if (isZeroNum(a)) return mkZero(neg, a.e - b.e);
    return divNonZero(neg, a, b);
}

// a // b : truncated quotient as a whole number (exponent 0)
static Num intDivOp(const Num& a, const Num& b) {
    if (a.kind == 2 || b.kind == 2) return mkNaN();
    bool neg = a.neg != b.neg;
    if (a.kind == 1) return b.kind == 1 ? mkNaN() : mkInf(neg);
    if (b.kind == 1) return mkZero(neg, 0);
    if (isZeroNum(b)) return isZeroNum(a) ? mkNaN() : mkInf(neg);
    if (isZeroNum(a)) return mkZero(neg, 0);
    ll n = PREC;
    ll t = a.e - b.e;
    string N = a.d, D = b.d;
    if (t >= 0) N += zeros(t);
    else D += zeros(-t);
    if ((ll)N.size() - (ll)D.size() >= n + 1) return mkNaN();
    string Q;
    divmodStr(N, D, Q);
    if (Q == "0") return mkZero(neg, 0);
    if ((ll)Q.size() > n) return mkNaN();
    Num r;
    r.neg = neg;
    r.d = Q;
    r.e = 0;
    return r;
}

static Num roundValue(const Num& x) {
    if (x.kind != 0) return x;
    if (isZeroNum(x)) return mkZero(x.neg, x.e);
    return roundSig(x.neg, x.d, x.e, false, MODE, PREC);
}

static Num modOp(const Num& a, const Num& b) {
    if (a.kind == 2 || b.kind == 2) return mkNaN();
    if (a.kind == 1) return mkNaN();
    if (b.kind == 1) return roundValue(a);
    if (isZeroNum(b)) return mkNaN();
    Num q = intDivOp(a, b);
    if (q.kind == 2) return mkNaN();
    // p = b * q exactly, and r = a - p
    Num p;
    p.neg = !(b.neg != q.neg);  // negated: we subtract p
    p.e = b.e;
    if (isZeroNum(q)) p.d = "0";
    else p.d = bigToDec(bigMul(bigFromDec(b.d), bigFromDec(q.d)));
    Num r = addExact(a, p);
    if (r.d == "0") return mkZero(a.neg, min(a.e, b.e));
    return roundSig(r.neg, r.d, r.e, false, MODE, PREC);
}

// x is a whole number with |x| small enough to matter; returns false otherwise.
static bool getWhole(const Num& x, ll& v) {
    if (x.kind != 0) return false;
    if (isZeroNum(x)) {
        v = 0;
        return true;
    }
    string d = x.d;
    ll e = x.e;
    while (e < 0 && !d.empty() && d.back() == '0') {
        d.pop_back();
        e++;
    }
    if (e < 0) return false;
    if ((ll)d.size() + e > 7) return false;
    ll val = stoll(d);
    for (ll i = 0; i < e; i++) val *= 10;
    v = x.neg ? -val : val;
    return true;
}

static Num powOp(const Num& a, const Num& b) {
    if (a.kind == 2 || b.kind == 2) return mkNaN();
    ll k;
    if (!getWhole(b, k) || k > 999 || k < -999) return mkNaN();
    if (k == 0) {
        if (isZeroNum(a)) return mkNaN();
        return mkOne();
    }
    bool oddB = (k % 2) != 0;
    bool negRes = a.neg && oddB;
    if (a.kind == 1) return k > 0 ? mkInf(negRes) : mkZero(negRes, 0);
    if (isZeroNum(a)) return k > 0 ? mkZero(negRes, a.e * k) : mkInf(negRes);
    ll ak = k < 0 ? -k : k;
    Num pv;
    pv.neg = negRes;
    pv.d = bigToDec(bigPow(bigFromDec(a.d), ak));
    pv.e = a.e * ak;
    if (k > 0) return roundSig(negRes, pv.d, pv.e, false, MODE, PREC);
    return divOp(mkOne(), pv);
}

// Exponent-closest exact or rounded square root (HALF_EVEN). Digits of root of N (normalized).
static bool isqrtDec(const string& N, string& root) {
    Big NB = bigFromDec(N);
    size_t rd = (N.size() + 1) / 2;
    string r(rd, '0');
    for (size_t i = 0; i < rd; i++) {
        for (int dg = 9; dg >= 1; dg--) {
            r[i] = (char)('0' + dg);
            Big c = bigFromDec(r);
            if (bigCmp(bigMul(c, c), NB) <= 0) break;
            r[i] = '0';
        }
    }
    Big c = bigFromDec(r);
    bool exact = bigCmp(bigMul(c, c), NB) == 0;
    root = normalize(r);
    return exact;
}

static Num sqrtOp(const Num& x) {
    if (x.kind == 2) return mkNaN();
    if (x.kind == 1) return x.neg ? mkNaN() : mkInf(false);
    ll n = PREC;
    ll par = ((x.e % 2) + 2) % 2;
    ll H = (x.e - par) / 2;  // exponent / 2 rounded down
    if (isZeroNum(x)) return mkZero(x.neg, H);
    if (x.neg) return mkNaN();
    string M = x.d + (par ? "0" : "");
    ll need = 2 * (n + 1) - (ll)M.size();
    ll k = need > 0 ? (need + 1) / 2 : 0;
    M += zeros(2 * k);
    ll X = H - k;  // sqrt(x) = sqrt(M) * 10^X
    string r;
    bool exact = isqrtDec(M, r);
    if (exact) {
        string Rs = r;
        ll tz = 0;
        while (Rs.size() > 1 && Rs.back() == '0') {
            Rs.pop_back();
            tz++;
        }
        ll vlow = X + tz;
        ll xtop = X + (ll)r.size() - 1;
        if ((ll)Rs.size() <= n) {
            ll lo = xtop - n + 1, hi = vlow;
            ll Ep = min(max(H, lo), hi);
            string coef = Rs + zeros(vlow - Ep);
            return roundSig(false, coef, Ep, false, HALF_EVEN, PREC);
        }
    }
    return roundSig(false, r, X, !exact, HALF_EVEN, PREC);
}

// -1, 0, 1 by value; 2 if either is NaN
static int cmpVal(const Num& a, const Num& b) {
    if (a.kind == 2 || b.kind == 2) return 2;
    if (a.kind == 1 || b.kind == 1) {
        if (a.kind == 1 && b.kind == 1) return a.neg == b.neg ? 0 : (a.neg ? -1 : 1);
        if (a.kind == 1) return a.neg ? -1 : 1;
        return b.neg ? 1 : -1;
    }
    Num nb = negateNum(b);
    Num diff = addExact(a, nb);
    if (diff.d == "0") return 0;
    return diff.neg ? -1 : 1;
}

static Num minmax(const Num& a, const Num& b, bool isMin) {
    int c = cmpVal(a, b);
    if (c == 2) return mkNaN();
    if (isMin) return roundValue(c <= 0 ? a : b);
    return roundValue(c >= 0 ? a : b);
}

static Num cmpFunc(const Num& a, const Num& b) {
    int c = cmpVal(a, b);
    if (c == 2) return mkNaN();
    Num r = mkOne();
    if (c == 0) {
        r.d = "0";
    } else {
        r.neg = c < 0;
    }
    return r;
}

static Num absOp(const Num& x) {
    if (x.kind == 2) return x;
    if (x.kind == 1) return mkInf(false);
    if (isZeroNum(x)) return mkZero(false, x.e);
    return roundSig(false, x.d, x.e, false, MODE, PREC);
}

static Num negFunc(const Num& x) { return negateNum(x); }

static Num stripOp(const Num& x) {
    if (x.kind != 0) return x;
    if (isZeroNum(x)) return mkZero(x.neg, 0);
    string d = x.d;
    ll e = x.e;
    while (d.size() > 1 && d.back() == '0') {
        d.pop_back();
        e++;
    }
    Num r = x;
    r.d = d;
    r.e = e;
    return r;
}

static Num roundFunc(const Num& x, const Num& kx) {
    ll k;
    if (!getWhole(kx, k) || k < -99 || k > 99) return mkNaN();
    if (x.kind == 2) return mkNaN();
    if (x.kind == 1) return x;
    ll T = -k;
    string K = roundToExp(x.d, x.e, T, MODE, x.neg);
    if ((ll)K.size() > PREC) return mkNaN();
    Num r;
    r.neg = x.neg;
    r.d = K;
    r.e = T;
    return r;
}

// unary minus / plus: round, and zero always becomes positive zero
static Num unaryMinus(const Num& x) {
    if (x.kind == 2) return x;
    if (x.kind == 1) return mkInf(!x.neg);
    if (isZeroNum(x)) return mkZero(false, x.e);
    return roundSig(!x.neg, x.d, x.e, false, MODE, PREC);
}

static Num unaryPlus(const Num& x) {
    if (x.kind == 2) return x;
    if (x.kind == 1) return x;
    if (isZeroNum(x)) return mkZero(false, x.e);
    return roundSig(x.neg, x.d, x.e, false, MODE, PREC);
}

static Num literal(const string& t) {
    size_t i = 0;
    string digits;
    ll frac = 0;
    while (i < t.size() && isdigit((unsigned char)t[i])) digits += t[i++];
    if (i < t.size() && t[i] == '.') {
        i++;
        while (i < t.size() && isdigit((unsigned char)t[i])) {
            digits += t[i++];
            frac++;
        }
    }
    ll ex = 0;
    if (i < t.size() && (t[i] == 'e' || t[i] == 'E')) {
        i++;
        bool eneg = false;
        if (i < t.size() && (t[i] == '+' || t[i] == '-')) {
            eneg = t[i] == '-';
            i++;
        }
        ll v = 0;
        while (i < t.size()) {
            v = v * 10 + (t[i] - '0');
            i++;
        }
        ex = eneg ? -v : v;
    }
    return roundSig(false, normalize(digits), ex - frac, false, MODE, PREC);
}

// ============================ Formatting ============================
static string fmt(const Num& x) {
    if (x.kind == 2) return "NaN";
    if (x.kind == 1) return x.neg ? "-Infinity" : "Infinity";
    string s = x.neg ? "-" : "";
    ll nd = (ll)x.d.size();
    ll e = x.e;
    ll X = e + nd - 1;
    if (e <= 0 && X >= -6) {
        if (e == 0) {
            s += x.d;
        } else {
            ll fr = -e;
            if (nd > fr) s += x.d.substr(0, (size_t)(nd - fr)) + "." + x.d.substr((size_t)(nd - fr));
            else s += "0." + zeros(fr - nd) + x.d;
        }
    } else {
        s += x.d.substr(0, 1);
        if (nd > 1) s += "." + x.d.substr(1);
        s += "E";
        s += (X >= 0) ? "+" : "-";
        s += to_string(X >= 0 ? X : -X);
    }
    return s;
}

// ============================ Lexer and parser ============================
enum { TNUM, TNAME, TOP, TLP, TRP, TCOMMA };

struct Tok {
    int type;
    string text;
};

static bool isDigitC(char c) { return c >= '0' && c <= '9'; }
static bool isLetterC(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

static vector<Tok> lexLine(const string& s) {
    vector<Tok> out;
    size_t i = 0, n = s.size();
    while (i < n) {
        char c = s[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v') {
            i++;
            continue;
        }
        if (isDigitC(c) || (c == '.' && i + 1 < n && isDigitC(s[i + 1]))) {
            size_t st = i;
            while (i < n && isDigitC(s[i])) i++;
            if (i < n && s[i] == '.') {
                i++;
                while (i < n && isDigitC(s[i])) i++;
            }
            if (i < n && (s[i] == 'e' || s[i] == 'E')) {
                size_t j = i + 1;
                if (j < n && (s[j] == '+' || s[j] == '-')) j++;
                if (j < n && isDigitC(s[j])) {
                    size_t ds = j;
                    while (j < n && isDigitC(s[j])) j++;
                    if (j - ds > 4) throw ParseError{};
                    i = j;
                }
            }
            out.push_back({TNUM, s.substr(st, i - st)});
            continue;
        }
        if (isLetterC(c)) {
            size_t st = i;
            while (i < n && isLetterC(s[i])) i++;
            out.push_back({TNAME, s.substr(st, i - st)});
            continue;
        }
        if (c == '/') {
            if (i + 1 < n && s[i + 1] == '/') {
                out.push_back({TOP, "//"});
                i += 2;
            } else {
                out.push_back({TOP, "/"});
                i++;
            }
            continue;
        }
        if (c == '+' || c == '-' || c == '*' || c == '%' || c == '^') {
            out.push_back({TOP, string(1, c)});
            i++;
            continue;
        }
        if (c == '(') {
            out.push_back({TLP, "("});
            i++;
            continue;
        }
        if (c == ')') {
            out.push_back({TRP, ")"});
            i++;
            continue;
        }
        if (c == ',') {
            out.push_back({TCOMMA, ","});
            i++;
            continue;
        }
        throw ParseError{};
    }
    return out;
}

static map<string, Num> VARS;

static bool isFuncName(const string& s) {
    return s == "abs" || s == "neg" || s == "round" || s == "strip" || s == "min" || s == "max" ||
           s == "cmp" || s == "sqrt";
}

static string lowerStr(string s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

static Num callFunc(const string& name, const vector<Num>& a) {
    size_t n = a.size();
    if (name == "abs" && n == 1) return absOp(a[0]);
    if (name == "neg" && n == 1) return negFunc(a[0]);
    if (name == "strip" && n == 1) return stripOp(a[0]);
    if (name == "sqrt" && n == 1) return sqrtOp(a[0]);
    if (name == "round" && n == 2) return roundFunc(a[0], a[1]);
    if (name == "min" && n == 2) return minmax(a[0], a[1], true);
    if (name == "max" && n == 2) return minmax(a[0], a[1], false);
    if (name == "cmp" && n == 2) return cmpFunc(a[0], a[1]);
    throw ParseError{};
}

// Grammar:
//   expr   := term (('+'|'-') term)*
//   term   := unary (('*'|'/'|'//'|'%') unary)*
//   unary  := ('+'|'-') unary | power
//   power  := atom ('^' unary)?
//   atom   := NUMBER | NAME | NAME '(' args ')' | '(' expr ')'
struct Parser {
    const vector<Tok>& t;
    size_t p = 0;
    explicit Parser(const vector<Tok>& toks) : t(toks) {}

    bool isOp(const char* s) const { return p < t.size() && t[p].type == TOP && t[p].text == s; }
    bool isType(int ty) const { return p < t.size() && t[p].type == ty; }
    void expect(int ty) {
        if (!isType(ty)) throw ParseError{};
        p++;
    }

    Num expr() {
        Num v = term();
        while (isOp("+") || isOp("-")) {
            bool plus = isOp("+");
            p++;
            Num r = term();
            v = plus ? addOp(v, r) : subOp(v, r);
        }
        return v;
    }

    Num term() {
        Num v = unary();
        for (;;) {
            if (isOp("*")) {
                p++;
                Num r = unary();
                v = mulOp(v, r);
            } else if (isOp("/")) {
                p++;
                Num r = unary();
                v = divOp(v, r);
            } else if (isOp("//")) {
                p++;
                Num r = unary();
                v = intDivOp(v, r);
            } else if (isOp("%")) {
                p++;
                Num r = unary();
                v = modOp(v, r);
            } else {
                break;
            }
        }
        return v;
    }

    Num unary() {
        if (isOp("-")) {
            p++;
            Num v = unary();
            return unaryMinus(v);
        }
        if (isOp("+")) {
            p++;
            Num v = unary();
            return unaryPlus(v);
        }
        return power();
    }

    Num power() {
        Num base = atom();
        if (isOp("^")) {
            p++;
            Num ex = unary();
            return powOp(base, ex);
        }
        return base;
    }

    Num atom() {
        if (p >= t.size()) throw ParseError{};
        Tok k = t[p];
        if (k.type == TNUM) {
            p++;
            return literal(k.text);
        }
        if (k.type == TLP) {
            p++;
            Num v = expr();
            expect(TRP);
            return v;
        }
        if (k.type == TNAME) {
            p++;
            if (isType(TLP)) {
                p++;
                vector<Num> args;
                args.push_back(expr());
                while (isType(TCOMMA)) {
                    p++;
                    args.push_back(expr());
                }
                expect(TRP);
                return callFunc(k.text, args);
            }
            string low = lowerStr(k.text);
            if (low == "nan") return mkNaN();
            if (low == "inf") return mkInf(false);
            auto it = VARS.find(k.text);
            if (it == VARS.end()) throw ParseError{};
            return it->second;
        }
        throw ParseError{};
    }
};

static Num evalTokens(const vector<Tok>& toks, size_t start) {
    vector<Tok> sub(toks.begin() + (long)start, toks.end());
    if (sub.empty()) throw ParseError{};
    Parser ps(sub);
    Num v = ps.expr();
    if (ps.p != sub.size()) throw ParseError{};
    return v;
}

// Processes one input line. Returns true if something must be printed (into out).
static bool processLine(const string& line, string& out) {
    try {
        vector<Tok> toks = lexLine(line);
        if (toks.empty()) throw ParseError{};
        if (toks[0].type == TNAME && toks[0].text == "PREC") {
            if (toks.size() != 2 || toks[1].type != TNUM) throw ParseError{};
            ll v = 0;
            for (char c : toks[1].text) {
                if (!isDigitC(c)) throw ParseError{};
                v = min<ll>(v * 10 + (c - '0'), 100000);
            }
            if (v < 1 || v > 60) throw ParseError{};
            PREC = (int)v;
            return false;
        }
        if (toks[0].type == TNAME && toks[0].text == "ROUND") {
            if (toks.size() != 2 || toks[1].type != TNAME) throw ParseError{};
            static const map<string, Mode> names = {
                {"UP", UP},
                {"DOWN", DOWN},
                {"CEILING", CEILING},
                {"FLOOR", FLOOR},
                {"HALF_UP", HALF_UP},
                {"HALF_DOWN", HALF_DOWN},
                {"HALF_EVEN", HALF_EVEN},
            };
            auto it = names.find(toks[1].text);
            if (it == names.end()) throw ParseError{};
            MODE = it->second;
            return false;
        }
        if (toks[0].type == TNAME && toks[0].text == "LET") {
            if (toks.size() < 3 || toks[1].type != TNAME) throw ParseError{};
            const string nm = toks[1].text;
            for (char c : nm)
                if (!isalpha((unsigned char)c)) throw ParseError{};
            if (isFuncName(nm) || lowerStr(nm) == "nan" || lowerStr(nm) == "inf") throw ParseError{};
            Num v = evalTokens(toks, 2);
            VARS[nm] = v;
            return false;
        }
        Num v = evalTokens(toks, 0);
        out = fmt(v);
        return true;
    } catch (const ParseError&) {
        out = "ERROR";
        return true;
    }
}

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);
    string line, outBuf;
    while (getline(cin, line)) {
        string res;
        if (processLine(line, res)) {
            outBuf += res;
            outBuf += '\n';
        }
    }
    cout << outBuf;
    return 0;
}
