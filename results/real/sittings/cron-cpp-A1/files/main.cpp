// Work out when jobs run: NEXT / COUNT / LAST over cron-like time expressions.
// Build: clang++ -std=c++23 -O2 -o main main.cpp
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace std;
typedef long long ll;
typedef unsigned long long ull;

// ---------------------------------------------------------------------------
// Calendar helpers (proleptic Gregorian; "days" are counted from 1970-01-01).
// Times are plain wall-clock seconds: t = days * 86400 + seconds-of-day.
// ---------------------------------------------------------------------------

static constexpr ll floordiv(ll a, ll b) {  // b > 0
    ll q = a / b;
    if (a % b != 0 && a < 0) --q;
    return q;
}

static constexpr ll ceildiv(ll a, ll b) {  // b > 0
    return -floordiv(-a, b);
}

static constexpr ll days_from_civil(ll y, ll m, ll d) {
    y -= (m <= 2) ? 1 : 0;
    const ll era = (y >= 0 ? y : y - 399) / 400;
    const ll yoe = y - era * 400;
    const ll doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const ll doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void civil_from_days(ll z, ll& y, ll& m, ll& d) {
    z += 719468;
    const ll era = (z >= 0 ? z : z - 146096) / 146097;
    const ll doe = z - era * 146097;
    const ll yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const ll doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const ll mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y = yoe + era * 400 + (m <= 2 ? 1 : 0);
}

// 0 = Sunday ... 6 = Saturday. 1970-01-01 was a Thursday.
static int weekday_of_day(ll z) {
    ll r = (z + 4) % 7;
    if (r < 0) r += 7;
    return (int)r;
}

static int days_in_month(ll y, ll m) {
    static const int dm[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return dm[m - 1];
}

static constexpr ll MINDAY = days_from_civil(1900, 1, 1);
static constexpr ll MAXDAY = days_from_civil(2199, 12, 31);
static constexpr ll MINT = MINDAY * 86400;            // 1900-01-01 00:00:00
static constexpr ll MAXT = MAXDAY * 86400 + 86399;    // 2199-12-31 23:59:59

// ---------------------------------------------------------------------------
// Small string helpers
// ---------------------------------------------------------------------------

static string upper(const string& s) {
    string r = s;
    for (char& ch : r) ch = (char)toupper((unsigned char)ch);
    return r;
}

static bool allDigits(const string& s) {
    if (s.empty()) return false;
    for (char ch : s)
        if (!isdigit((unsigned char)ch)) return false;
    return true;
}

// Parses a non-negative integer (leading zeros allowed). Caps huge values.
static bool parseNum(const string& s, ll& out) {
    if (!allDigits(s)) return false;
    ll v = 0;
    for (char ch : s) {
        v = v * 10 + (ch - '0');
        if (v > 1000000000LL) v = 1000000000LL;
    }
    out = v;
    return true;
}

static const char* const MON_NAMES[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                          "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
static const char* const DOW_NAMES[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};

// kind: 0 = numbers only, 1 = month names, 2 = day-of-week names.
static bool parseValue(const string& s, int lo, int hi, int kind, int& out) {
    if (allDigits(s)) {
        ll v = 0;
        parseNum(s, v);
        if (v < lo || v > hi) return false;
        out = (int)v;
        return true;
    }
    if (kind == 0 || s.size() != 3) return false;
    const string u = upper(s);
    if (kind == 1) {
        for (int i = 0; i < 12; ++i) {
            if (u == MON_NAMES[i]) {
                const int v = i + 1;
                if (v < lo || v > hi) return false;
                out = v;
                return true;
            }
        }
    } else {
        for (int i = 0; i < 7; ++i) {
            if (u == DOW_NAMES[i]) {
                const int v = i;
                if (v < lo || v > hi) return false;
                out = v;
                return true;
            }
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Field specifications
// ---------------------------------------------------------------------------

struct Spec {
    int lo, hi, kind;
    bool wrap;   // a > b allowed (goes round the end)
    bool isDow;  // day-of-week special rules (7 = Sunday, * is 0-6)
};

static const Spec SPEC_SEC{0, 59, 0, true, false};
static const Spec SPEC_MIN{0, 59, 0, true, false};
static const Spec SPEC_HOUR{0, 23, 0, true, false};
static const Spec SPEC_DOM{1, 31, 0, false, false};
static const Spec SPEC_MON{1, 12, 1, true, false};
static const Spec SPEC_DOW{0, 7, 2, true, true};
static const Spec SPEC_YEAR{1900, 2199, 0, false, false};

static vector<string> splitItems(const string& f) {
    vector<string> r;
    size_t st = 0;
    while (true) {
        const size_t p = f.find(',', st);
        if (p == string::npos) {
            r.push_back(f.substr(st));
            break;
        }
        r.push_back(f.substr(st, p - st));
        st = p + 1;
    }
    return r;
}

// Parses one plain item: "*", "v", "a-b", each optionally with "/k".
// Marks every selected value in pres (pres is sized hi+1).
static bool parseItem(const string& item, const Spec& sp, vector<bool>& pres) {
    string base = item;
    ll stepL = 1;
    bool hasStep = false;
    const size_t sl = item.find('/');
    if (sl != string::npos) {
        base = item.substr(0, sl);
        ll k = 0;
        if (!parseNum(item.substr(sl + 1), k) || k < 1 || k > 9999) return false;
        stepL = k;
        hasStep = true;
    }
    const int step = (int)stepL;
    if (base.empty()) return false;

    if (base == "*") {
        const int top = sp.isDow ? 6 : sp.hi;
        for (int v = sp.lo; v <= top; v += step) pres[v] = true;
        return true;
    }

    const size_t dash = base.find('-');
    if (dash != string::npos) {
        int a = 0, b = 0;
        if (!parseValue(base.substr(0, dash), sp.lo, sp.hi, sp.kind, a)) return false;
        if (!parseValue(base.substr(dash + 1), sp.lo, sp.hi, sp.kind, b)) return false;
        if (sp.isDow && a == 7) a = 0;  // a range starting with 7 starts with 0
        if (a <= b) {
            for (int v = a; v <= b; v += step) pres[v] = true;
            return true;
        }
        if (!sp.wrap) return false;
        // Wrap round the end of the field: a..hi, lo..b (in order, for /k).
        const int N = sp.hi - sp.lo + 1;
        const int len = ((b - a) % N + N) % N + 1;
        for (int p = 0; p < len; p += step) pres[sp.lo + ((a - sp.lo) + p) % N] = true;
        return true;
    }

    int a = 0;
    if (!parseValue(base, sp.lo, sp.hi, sp.kind, a)) return false;
    if (!hasStep) {
        pres[a] = true;
        return true;
    }
    if (sp.isDow && a == 7) {  // "7/k" is only 7
        pres[7] = true;
        return true;
    }
    for (int v = a; v <= sp.hi; v += step) pres[v] = true;  // a/k means a-max/k
    return true;
}

static bool parseSimple(const string& f, const Spec& sp, vector<bool>& pres) {
    pres.assign(sp.hi + 1, false);
    for (const string& item : splitItems(f))
        if (!parseItem(item, sp, pres)) return false;
    return true;
}

// ---------------------------------------------------------------------------
// Compiled expression
// ---------------------------------------------------------------------------

struct Cron {
    bool sec[60] = {};
    bool mins[60] = {};
    bool hrs[24] = {};
    bool mon[13] = {};      // index 1..12
    bool yr[300] = {};      // index year-1900
    bool dowSet[7] = {};    // plain day-of-week, 0 = Sunday (7 folded to 0)
    bool dowLast[7] = {};   // "dL": last weekday d of the month
    vector<pair<int, int>> nth;  // "d#n": (weekday 0..6, n 1..5)
    ull domPlain = 0;       // bit d set: day d (1..31)
    bool domL = false;      // "L"
    bool domLW = false;     // "LW"
    bool domLoff[31] = {};  // "L-n": index n (1..30)
    bool domNW[32] = {};    // "nW": index n (1..31)
    bool useAnd = false;    // both day fields must match
    bool isEvery = false;   // "@every"
    ll step = 0;            // seconds, for "@every"
    vector<int> Hs, Ms, Ss; // ascending value lists
};

// Day-of-month items: plain items plus L, L-n, nW, LW (no /k on these).
static bool parseDomField(const string& f, Cron& c) {
    for (const string& item : splitItems(f)) {
        const string u = upper(item);
        if (u == "L") {
            c.domL = true;
            continue;
        }
        if (u == "LW") {
            c.domLW = true;
            continue;
        }
        if (u.size() >= 2 && u[0] == 'L' && u[1] == '-') {
            ll n = 0;
            if (!parseNum(u.substr(2), n) || n < 1 || n > 30) return false;
            c.domLoff[n] = true;
            continue;
        }
        if (u.size() >= 2 && u.back() == 'W') {
            ll n = 0;
            if (!parseNum(u.substr(0, u.size() - 1), n) || n < 1 || n > 31) return false;
            c.domNW[n] = true;
            continue;
        }
        vector<bool> pres(32, false);
        if (!parseItem(item, SPEC_DOM, pres)) return false;
        for (int v = 1; v <= 31; ++v)
            if (pres[v]) c.domPlain |= 1ULL << v;
    }
    return true;
}

// Day-of-week items: plain items plus d#n and dL.
static bool parseDowField(const string& f, Cron& c) {
    for (const string& item : splitItems(f)) {
        const string u = upper(item);
        const size_t hp = u.find('#');
        if (hp != string::npos) {
            int d = 0;
            ll n = 0;
            if (!parseValue(u.substr(0, hp), 0, 7, 2, d)) return false;
            if (!parseNum(u.substr(hp + 1), n) || n < 1 || n > 5) return false;
            c.nth.push_back({d % 7, (int)n});
            continue;
        }
        if (u.size() >= 2 && u.back() == 'L') {
            int d = 0;
            if (!parseValue(u.substr(0, u.size() - 1), 0, 7, 2, d)) return false;
            c.dowLast[d % 7] = true;
            continue;
        }
        vector<bool> pres(8, false);
        if (!parseItem(item, SPEC_DOW, pres)) return false;
        for (int v = 0; v <= 7; ++v)
            if (pres[v]) c.dowSet[v % 7] = true;
    }
    return true;
}

static bool parseCronFields(const vector<string>& f, Cron& c) {
    if (f.size() != 6 && f.size() != 7) return false;

    vector<bool> vs, vm, vh, vmo, vy;
    if (!parseSimple(f[0], SPEC_SEC, vs)) return false;
    if (!parseSimple(f[1], SPEC_MIN, vm)) return false;
    if (!parseSimple(f[2], SPEC_HOUR, vh)) return false;
    if (!parseSimple(f[4], SPEC_MON, vmo)) return false;
    const string yf = (f.size() == 7) ? f[6] : string("*");
    if (!parseSimple(yf, SPEC_YEAR, vy)) return false;

    const string& df = f[3];
    const string& wf = f[5];
    const bool domQ = (df == "?");
    const bool dowQ = (wf == "?");
    if (domQ && dowQ) return false;
    const bool domStar = domQ || df[0] == '*';
    const bool dowStar = dowQ || wf[0] == '*';
    c.useAnd = domStar || dowStar;

    if (domQ) {
        for (int v = 1; v <= 31; ++v) c.domPlain |= 1ULL << v;
    } else if (!parseDomField(df, c)) {
        return false;
    }
    if (dowQ) {
        for (int d = 0; d < 7; ++d) c.dowSet[d] = true;
    } else if (!parseDowField(wf, c)) {
        return false;
    }

    for (int v = 0; v < 60; ++v) {
        c.sec[v] = vs[v];
        c.mins[v] = vm[v];
    }
    for (int v = 0; v < 24; ++v) c.hrs[v] = vh[v];
    for (int v = 1; v <= 12; ++v) c.mon[v] = vmo[v];
    for (int v = 1900; v <= 2199; ++v) c.yr[v - 1900] = vy[v];

    for (int v = 0; v < 24; ++v)
        if (c.hrs[v]) c.Hs.push_back(v);
    for (int v = 0; v < 60; ++v)
        if (c.mins[v]) c.Ms.push_back(v);
    for (int v = 0; v < 60; ++v)
        if (c.sec[v]) c.Ss.push_back(v);
    return true;
}

// Expression tokens: 6 or 7 cron fields, one "@macro", or "@every" + "Nunit".
static bool parseExpression(const vector<string>& t, Cron& c) {
    if (t.empty()) return false;
    if (t[0][0] == '@') {
        const string u = upper(t[0]);
        if (u == "@EVERY") {
            if (t.size() != 2) return false;
            const string v = upper(t[1]);
            if (v.size() < 2) return false;
            const char unit = v.back();
            ll mult = 0;
            if (unit == 'S') mult = 1;
            else if (unit == 'M') mult = 60;
            else if (unit == 'H') mult = 3600;
            else return false;
            ll n = 0;
            if (!parseNum(v.substr(0, v.size() - 1), n) || n < 1 || n > 1000000000LL) return false;
            c.isEvery = true;
            c.step = n * mult;
            return true;
        }
        if (t.size() != 1) return false;
        vector<string> f;
        if (u == "@YEARLY") f = {"0", "0", "0", "1", "1", "*"};
        else if (u == "@MONTHLY") f = {"0", "0", "0", "1", "*", "*"};
        else if (u == "@WEEKLY") f = {"0", "0", "0", "*", "*", "0"};
        else if (u == "@DAILY") f = {"0", "0", "0", "*", "*", "*"};
        else if (u == "@HOURLY") f = {"0", "0", "*", "*", "*", "*"};
        else return false;
        return parseCronFields(f, c);
    }
    if (t.size() != 6 && t.size() != 7) return false;
    return parseCronFields(t, c);
}

// ---------------------------------------------------------------------------
// Day matching
// ---------------------------------------------------------------------------

struct MonthInfo {
    int last;   // number of days in the month
    int wd1;    // weekday of the 1st (0 = Sunday)
    ll z1;      // days since epoch of the 1st
    ull mask;   // bit d set: day-of-month field matches day d
};

static MonthInfo monthInfo(const Cron& c, ll y, ll m) {
    MonthInfo mi{};
    mi.last = days_in_month(y, m);
    mi.z1 = days_from_civil(y, m, 1);
    mi.wd1 = weekday_of_day(mi.z1);
    const int last = mi.last;

    const ull valid = ((1ULL << (last + 1)) - 1) & ~1ULL;  // bits 1..last
    ull mask = c.domPlain & valid;
    if (c.domL) mask |= 1ULL << last;
    for (int n = 1; n <= 30; ++n)
        if (c.domLoff[n] && last - n >= 1) mask |= 1ULL << (last - n);
    for (int n = 1; n <= 31 && n <= last; ++n) {
        if (!c.domNW[n]) continue;
        const int wdn = (mi.wd1 + n - 1) % 7;
        int t;
        if (wdn == 6)       t = (n > 1) ? n - 1 : n + 2;     // Saturday
        else if (wdn == 0)  t = (n < last) ? n + 1 : n - 2;  // Sunday
        else                t = n;
        mask |= 1ULL << t;
    }
    if (c.domLW) {
        const int wdl = (mi.wd1 + last - 1) % 7;
        const int t = (wdl == 6) ? last - 1 : (wdl == 0 ? last - 2 : last);
        mask |= 1ULL << t;
    }
    mi.mask = mask;
    return mi;
}

static bool dayOk(const Cron& c, const MonthInfo& mi, int d) {
    const int wd = (mi.wd1 + d - 1) % 7;
    const bool domOk = ((mi.mask >> d) & 1ULL) != 0;
    bool dowOk = c.dowSet[wd];
    if (!dowOk) {
        for (const auto& pr : c.nth) {
            if (pr.first == wd && (d - 1) / 7 + 1 == pr.second) {
                dowOk = true;
                break;
            }
        }
    }
    if (!dowOk && c.dowLast[wd] && d + 7 > mi.last) dowOk = true;
    return c.useAnd ? (domOk && dowOk) : (domOk || dowOk);
}

// ---------------------------------------------------------------------------
// Cron queries
// ---------------------------------------------------------------------------

// Appends up to n times on day z (ascending, seconds-of-day >= lo).
static void emitDay(const Cron& c, ll z, ll lo, int n, vector<ll>& out) {
    for (int h : c.Hs)
        for (int mm : c.Ms)
            for (int s : c.Ss) {
                if ((int)out.size() >= n) return;
                const ll t = h * 3600LL + mm * 60LL + s;
                if (t >= lo) out.push_back(z * 86400 + t);
            }
}

static void nextCron(const Cron& c, ll from, int n, vector<ll>& out) {
    if (from < MINT) from = MINT;
    if (from > MAXT) return;
    const ll fz = floordiv(from, 86400);
    const ll fsod = from - fz * 86400;
    ll fy = 0, fm = 0, fd = 0;
    civil_from_days(fz, fy, fm, fd);
    const ll startIdx = (fy - 1900) * 12 + (fm - 1);

    for (ll idx = startIdx; idx < 3600 && (int)out.size() < n; ++idx) {
        const ll y = 1900 + idx / 12;
        const ll m = idx % 12 + 1;
        if (!c.yr[y - 1900] || !c.mon[m]) continue;
        const MonthInfo mi = monthInfo(c, y, m);
        const int dStart = (idx == startIdx) ? (int)fd : 1;
        for (int d = dStart; d <= mi.last && (int)out.size() < n; ++d) {
            if (!dayOk(c, mi, d)) continue;
            const ll z = mi.z1 + d - 1;
            const ll lo = (idx == startIdx && d == fd) ? fsod : 0;
            emitDay(c, z, lo, n, out);
        }
    }
}

// Latest time on day z with seconds-of-day <= hiS.
static bool lastInDay(const Cron& c, ll z, ll hiS, ll& res) {
    for (int i = (int)c.Hs.size() - 1; i >= 0; --i)
        for (int j = (int)c.Ms.size() - 1; j >= 0; --j)
            for (int k = (int)c.Ss.size() - 1; k >= 0; --k) {
                const ll t = c.Hs[i] * 3600LL + c.Ms[j] * 60LL + c.Ss[k];
                if (t <= hiS) {
                    res = z * 86400 + t;
                    return true;
                }
            }
    return false;
}

// Latest matching time strictly before 'before' (and within 1900..2199).
static bool lastCron(const Cron& c, ll before, ll& res) {
    const ll lim = min(before - 1, MAXT);
    if (lim < MINT) return false;
    const ll lz = floordiv(lim, 86400);
    const ll lsod = lim - lz * 86400;
    ll y = 0, m = 0, d = 0;
    civil_from_days(lz, y, m, d);
    const ll startIdx = (y - 1900) * 12 + (m - 1);

    for (ll idx = startIdx; idx >= 0; --idx) {
        const ll yy = 1900 + idx / 12;
        const ll mm = idx % 12 + 1;
        if (!c.yr[yy - 1900] || !c.mon[mm]) continue;
        const MonthInfo mi = monthInfo(c, yy, mm);
        const int dStart = (idx == startIdx) ? (int)min<ll>(d, mi.last) : mi.last;
        for (int dd = dStart; dd >= 1; --dd) {
            if (!dayOk(c, mi, dd)) continue;
            const ll z = mi.z1 + dd - 1;
            const ll hiS = (idx == startIdx && dd == d) ? lsod : 86399;
            if (lastInDay(c, z, hiS, res)) return true;
        }
    }
    return false;
}

// Number of times in [lo, hi] (seconds-of-day) on a partial day.
static ll partialCount(const Cron& c, ll lo, ll hi) {
    ll cnt = 0;
    for (int h : c.Hs)
        for (int mm : c.Ms)
            for (int s : c.Ss) {
                const ll t = h * 3600LL + mm * 60LL + s;
                if (t >= lo && t <= hi) ++cnt;
            }
    return cnt;
}

// Number of matching times in [A, B).
static ll countCron(const Cron& c, ll A, ll B) {
    A = max(A, MINT);
    B = min(B, MAXT + 1);
    if (A >= B) return 0;
    const ll lim = B - 1;
    const ll zA = floordiv(A, 86400);
    const ll sA = A - zA * 86400;
    const ll zB = floordiv(lim, 86400);
    const ll sB = lim - zB * 86400;

    ll y = 0, m = 0, d = 0;
    civil_from_days(zA, y, m, d);
    const ll idxA = (y - 1900) * 12 + (m - 1);
    civil_from_days(zB, y, m, d);
    const ll idxB = (y - 1900) * 12 + (m - 1);

    const ll full = (ll)c.Hs.size() * (ll)c.Ms.size() * (ll)c.Ss.size();
    ll total = 0;
    for (ll idx = idxA; idx <= idxB; ++idx) {
        const ll yy = 1900 + idx / 12;
        const ll mm = idx % 12 + 1;
        if (!c.yr[yy - 1900] || !c.mon[mm]) continue;
        const MonthInfo mi = monthInfo(c, yy, mm);
        for (int dd = 1; dd <= mi.last; ++dd) {
            const ll z = mi.z1 + dd - 1;
            if (z < zA || z > zB) continue;
            if (!dayOk(c, mi, dd)) continue;
            const ll lo = (z == zA) ? sA : 0;
            const ll hi = (z == zB) ? sB : 86399;
            if (lo == 0 && hi == 86399) total += full;
            else total += partialCount(c, lo, hi);
        }
    }
    return total;
}

// ---------------------------------------------------------------------------
// @every queries (multiples of step counted from 1970-01-01 00:00:00)
// ---------------------------------------------------------------------------

static ll countEvery(ll step, ll A, ll B) {
    A = max(A, MINT);
    B = min(B, MAXT + 1);
    if (A >= B) return 0;
    return floordiv(B - 1, step) - floordiv(A - 1, step);
}

// ---------------------------------------------------------------------------
// Formatting and parsing
// ---------------------------------------------------------------------------

static string fmtTime(ll t) {
    const ll z = floordiv(t, 86400);
    const ll sod = t - z * 86400;
    ll y = 0, m = 0, d = 0;
    civil_from_days(z, y, m, d);
    char buf[64];
    snprintf(buf, sizeof(buf), "%04lld-%02lld-%02lld %02lld:%02lld:%02lld", y, m, d,
             sod / 3600, (sod / 60) % 60, sod % 60);
    return string(buf);
}

static bool parseDateTime(const string& ds, const string& ts, ll& out) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (sscanf(ds.c_str(), "%d-%d-%d", &y, &mo, &d) != 3) return false;
    if (sscanf(ts.c_str(), "%d:%d:%d", &h, &mi, &s) != 3) return false;
    out = days_from_civil(y, mo, d) * 86400 + h * 3600LL + mi * 60LL + s;
    return true;
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    string out;
    string line;
    while (getline(cin, line)) {
        istringstream iss(line);
        vector<string> tok;
        string w;
        while (iss >> w) tok.push_back(w);
        if (tok.empty()) continue;

        const string cmd = upper(tok[0]);
        if (cmd == "NEXT") {
            // NEXT n from expression
            ll n = 0, from = 0;
            if (tok.size() < 5 || !parseNum(tok[1], n) || n < 1 || n > 50 ||
                !parseDateTime(tok[2], tok[3], from)) {
                out += "BAD\n";
                continue;
            }
            Cron c;
            if (!parseExpression(vector<string>(tok.begin() + 4, tok.end()), c)) {
                out += "BAD\n";
                continue;
            }
            if (c.isEvery) {
                ll t = ceildiv(max(from, MINT), c.step) * c.step;
                ll cnt = 0;
                while (cnt < n && t <= MAXT) {
                    out += fmtTime(t);
                    out += '\n';
                    t += c.step;
                    ++cnt;
                }
                if (cnt < n) out += "END\n";
            } else {
                vector<ll> res;
                nextCron(c, from, (int)n, res);
                for (ll t : res) {
                    out += fmtTime(t);
                    out += '\n';
                }
                if ((ll)res.size() < n) out += "END\n";
            }
        } else if (cmd == "COUNT") {
            // COUNT from to expression
            ll A = 0, B = 0;
            if (tok.size() < 6 || !parseDateTime(tok[1], tok[2], A) ||
                !parseDateTime(tok[3], tok[4], B)) {
                out += "BAD\n";
                continue;
            }
            Cron c;
            if (!parseExpression(vector<string>(tok.begin() + 5, tok.end()), c)) {
                out += "BAD\n";
                continue;
            }
            const ll cnt = c.isEvery ? countEvery(c.step, A, B) : countCron(c, A, B);
            out += to_string(cnt);
            out += '\n';
        } else if (cmd == "LAST") {
            // LAST before expression
            ll before = 0;
            if (tok.size() < 4 || !parseDateTime(tok[1], tok[2], before)) {
                out += "BAD\n";
                continue;
            }
            Cron c;
            if (!parseExpression(vector<string>(tok.begin() + 3, tok.end()), c)) {
                out += "BAD\n";
                continue;
            }
            ll res = 0;
            bool found = false;
            if (c.isEvery) {
                const ll lim = min(before - 1, MAXT);
                if (lim >= MINT) {
                    const ll t = floordiv(lim, c.step) * c.step;
                    if (t >= MINT) {
                        found = true;
                        res = t;
                    }
                }
            } else {
                found = lastCron(c, before, res);
            }
            if (found) {
                out += fmtTime(res);
                out += '\n';
            } else {
                out += "NONE\n";
            }
        } else {
            out += "BAD\n";
        }
    }

    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
