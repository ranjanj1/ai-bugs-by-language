// Job scheduling time calculator: NEXT / COUNT / LAST over cron-like expressions.
// Times are naive local wall-clock times; the search domain is years 1900..2199.

#include <algorithm>
#include <bitset>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace std;
using i64 = long long;

namespace {

constexpr i64 DAY = 86400;

// Floor division for b > 0.
i64 fdiv(i64 a, i64 b) {
    i64 q = a / b;
    if (a % b != 0 && a < 0) --q;
    return q;
}

// Howard Hinnant's civil <-> day-number algorithms (proleptic Gregorian).
i64 daysFromCivil(i64 y, i64 m, i64 d) {
    y -= (m <= 2);
    const i64 era = (y >= 0 ? y : y - 399) / 400;
    const i64 yoe = y - era * 400;
    const i64 doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const i64 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void civilFromDays(i64 z, i64& y, int& m, int& d) {
    z += 719468;
    const i64 era = (z >= 0 ? z : z - 146096) / 146097;
    const i64 doe = z - era * 146097;
    const i64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const i64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const i64 mp = (5 * doy + 2) / 153;
    d = (int)(doy - (153 * mp + 2) / 5 + 1);
    m = (int)(mp < 10 ? mp + 3 : mp - 9);
    y = yoe + era * 400 + (m <= 2);
}

bool isLeap(i64 y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

int daysIn(i64 y, int m) {
    static const int dm[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return (m == 2 && isLeap(y)) ? 29 : dm[m - 1];
}

// 0 = Sunday ... 6 = Saturday. Day 0 (1970-01-01) is a Thursday.
int weekdayOf(i64 D) {
    i64 w = (D + 4) % 7;
    if (w < 0) w += 7;
    return (int)w;
}

const i64 DOM_MIN = daysFromCivil(1900, 1, 1) * DAY;  // inclusive
const i64 DOM_END = daysFromCivil(2200, 1, 1) * DAY;  // exclusive

struct ParseError {};
[[noreturn]] void fail() { throw ParseError{}; }

// Digits only -> value (capped); otherwise -1. Empty -> -1.
i64 digitsValue(const string& s) {
    if (s.empty()) return -1;
    i64 v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return -1;
        v = min<i64>(v * 10 + (c - '0'), 1000000000000LL);
    }
    return v;
}

enum Kind { SEC, MINUTE, HOUR, DOM, MON, DOW, YEAR };

i64 lowOf(Kind k) {
    switch (k) {
        case DOM: case MON: return 1;
        case YEAR: return 1900;
        default: return 0;
    }
}

i64 highOf(Kind k) {
    switch (k) {
        case SEC: case MINUTE: return 59;
        case HOUR: return 23;
        case DOM: return 31;
        case MON: return 12;
        case DOW: return 7;
        case YEAR: return 2199;
    }
    return 0;
}

int monthName(const string& s) {
    static const char* names[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                  "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    for (int i = 0; i < 12; ++i)
        if (s == names[i]) return i + 1;
    return -1;
}

int dowName(const string& s) {
    static const char* names[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    for (int i = 0; i < 7; ++i)
        if (s == names[i]) return i;
    return -1;
}

// Value of a single token (number, or month/day name where allowed). -1 if invalid.
i64 parseValue(const string& s, Kind k) {
    i64 v = digitsValue(s);
    if (v >= 0) return v;
    if (k == MON) return monthName(s);
    if (k == DOW) return dowName(s);
    return -1;
}

vector<string> splitBy(const string& s, char c) {
    vector<string> out;
    string cur;
    for (char ch : s) {
        if (ch == c) {
            out.push_back(cur);
            cur.clear();
        } else {
            cur += ch;
        }
    }
    out.push_back(cur);
    return out;
}

// Comma-separated items; empty items are invalid.
vector<string> splitItems(const string& field) {
    vector<string> items = splitBy(field, ',');
    for (const string& it : items)
        if (it.empty()) fail();
    return items;
}

// Expands one plain numeric item ("*", "a", "a-b", each optionally with "/k")
// into its values in order. Wrapping ranges (a > b) are allowed except for DOM/YEAR.
vector<int> expandItem(const string& item, Kind k) {
    const i64 lo = lowOf(k), hi = highOf(k);
    string base = item;
    i64 step = 1;
    bool hasStep = false;
    const size_t sl = item.find('/');
    if (sl != string::npos) {
        base = item.substr(0, sl);
        const i64 sv = digitsValue(item.substr(sl + 1));
        if (sv < 1 || sv > 9999 || base.empty()) fail();
        step = sv;
        hasStep = true;
    }

    vector<i64> seq;
    if (base == "*") {
        const i64 top = (k == DOW) ? 6 : hi;
        for (i64 v = lo; v <= top; ++v) seq.push_back(v);
    } else {
        const size_t dash = base.find('-');
        if (dash == string::npos) {
            const i64 a = parseValue(base, k);
            if (a < lo || a > hi) fail();
            if (!hasStep) return {(int)a};
            if (k == DOW && a == 7) return {7};  // "7/k" is only 7
            for (i64 v = a; v <= hi; ++v) seq.push_back(v);  // a/k = a-max/k
        } else {
            i64 a = parseValue(base.substr(0, dash), k);
            const i64 b = parseValue(base.substr(dash + 1), k);
            if (a < lo || a > hi || b < lo || b > hi) fail();
            if (k == DOW && a == 7) a = 0;  // a range starting with 7 starts with 0
            if (a <= b) {
                for (i64 v = a; v <= b; ++v) seq.push_back(v);
            } else {
                if (k == DOM || k == YEAR) fail();
                for (i64 v = a; v <= hi; ++v) seq.push_back(v);
                for (i64 v = lo; v <= b; ++v) seq.push_back(v);
            }
        }
    }

    vector<int> out;
    for (size_t i = 0; i < seq.size(); i += (size_t)step) out.push_back((int)seq[i]);
    return out;
}

vector<int> expandList(const string& field, Kind k) {
    vector<int> out;
    for (const string& item : splitItems(field))
        for (int v : expandItem(item, k)) out.push_back(v);
    return out;
}

struct Expr {
    bitset<60> sec, mnt;
    bitset<24> hr;
    bitset<13> mon;
    bitset<300> yr;  // index = year - 1900
    bool domAnd = false;
    bitset<32> domNum;   // day numbers 1..31
    bool domL = false;   // L
    bool domLW = false;  // LW
    bitset<31> domLneg;  // L-n, n in 1..30
    bitset<32> domNW;    // nW, n in 1..31
    bitset<7> dowNum;    // weekdays 0..6
    bitset<7> dowLast;   // dL
    vector<pair<int, int>> dowNth;  // (weekday, n) for d#n
    vector<int> H, M, S;  // sorted allowed hours / minutes / seconds
};

Expr buildExpr(vector<string> f) {
    if (f.size() == 6) f.push_back("*");
    if (f.size() != 7) fail();
    for (const string& s : f)
        if (s.empty()) fail();

    Expr e;
    for (int v : expandList(f[0], SEC)) e.sec.set((size_t)v);
    for (int v : expandList(f[1], MINUTE)) e.mnt.set((size_t)v);
    for (int v : expandList(f[2], HOUR)) e.hr.set((size_t)v);
    for (int v : expandList(f[4], MON)) e.mon.set((size_t)v);
    for (int v : expandList(f[6], YEAR)) e.yr.set((size_t)(v - 1900));

    // Day of month
    const string dom = f[3];
    const bool domQ = dom == "?";
    const string dowS = f[5];
    const bool dowQ = dowS == "?";
    if (domQ && dowQ) fail();
    const bool domStar = domQ || dom[0] == '*';
    const bool dowStar = dowQ || dowS[0] == '*';
    e.domAnd = domStar || dowStar;

    for (const string& item : splitItems(domQ ? string("*") : dom)) {
        if (item == "L") {
            e.domL = true;
        } else if (item == "LW") {
            e.domLW = true;
        } else if (item.size() >= 2 && item[0] == 'L' && item[1] == '-') {
            const i64 n = digitsValue(item.substr(2));
            if (n < 1 || n > 30) fail();
            e.domLneg.set((size_t)n);
        } else if (item[0] == 'L') {
            fail();
        } else if (item.size() >= 2 && item.back() == 'W') {
            const i64 n = digitsValue(item.substr(0, item.size() - 1));
            if (n < 1 || n > 31) fail();
            e.domNW.set((size_t)n);
        } else {
            for (int v : expandItem(item, DOM)) e.domNum.set((size_t)v);
        }
    }

    // Day of week
    for (const string& item : splitItems(dowQ ? string("*") : dowS)) {
        const size_t hash = item.find('#');
        if (hash != string::npos) {
            const i64 wd = parseValue(item.substr(0, hash), DOW);
            const i64 n = digitsValue(item.substr(hash + 1));
            if (wd < 0 || wd > 7 || n < 1 || n > 5) fail();
            e.dowNth.push_back({(int)(wd % 7), (int)n});
        } else if (item.size() >= 2 && item.back() == 'L') {
            const i64 wd = parseValue(item.substr(0, item.size() - 1), DOW);
            if (wd < 0 || wd > 7) fail();
            e.dowLast.set((size_t)(wd % 7));
        } else {
            for (int v : expandItem(item, DOW)) e.dowNum.set((size_t)(v % 7));
        }
    }

    for (int v = 0; v < 60; ++v) {
        if (e.sec[v]) e.S.push_back(v);
        if (e.mnt[v]) e.M.push_back(v);
    }
    for (int v = 0; v < 24; ++v)
        if (e.hr[v]) e.H.push_back(v);
    return e;
}

vector<string> macroFields(const string& w) {
    if (w == "@YEARLY") return {"0", "0", "0", "1", "1", "*"};
    if (w == "@MONTHLY") return {"0", "0", "0", "1", "*", "*"};
    if (w == "@WEEKLY") return {"0", "0", "0", "*", "*", "0"};
    if (w == "@DAILY") return {"0", "0", "0", "*", "*", "*"};
    if (w == "@HOURLY") return {"0", "0", "*", "*", "*", "*"};
    fail();
}

// Month mask: bit d set when day d of month (y, m) matches the job.
uint64_t monthMask(const Expr& e, i64 y, int m) {
    const int nd = daysIn(y, m);
    const int fw = weekdayOf(daysFromCivil(y, m, 1));
    uint64_t valid = 0;
    for (int d = 1; d <= nd; ++d) valid |= 1ULL << d;

    uint64_t dm = 0;
    for (int d = 1; d <= nd; ++d)
        if (e.domNum[(size_t)d]) dm |= 1ULL << d;
    if (e.domL) dm |= 1ULL << nd;
    for (int k = 1; k <= 30; ++k)
        if (e.domLneg[(size_t)k] && nd - k >= 1) dm |= 1ULL << (nd - k);
    for (int n = 1; n <= nd; ++n) {
        if (!e.domNW[(size_t)n]) continue;
        const int wd = weekdayOf(daysFromCivil(y, m, n));
        int day = n;
        if (wd == 6) day = (n >= 2) ? n - 1 : n + 2;        // Saturday
        else if (wd == 0) day = (n + 1 <= nd) ? n + 1 : n - 2;  // Sunday
        dm |= 1ULL << day;
    }
    if (e.domLW) {
        int day = nd;
        while (true) {
            const int w = (fw + day - 1) % 7;
            if (w != 0 && w != 6) break;
            --day;
        }
        dm |= 1ULL << day;
    }

    uint64_t wm = 0;
    for (int d = 1; d <= nd; ++d) {
        const int w = (fw + d - 1) % 7;
        bool ok = e.dowNum[(size_t)w] || (e.dowLast[(size_t)w] && d + 7 > nd);
        if (!ok) {
            for (const auto& [wd, n] : e.dowNth) {
                if (wd == w && (d - 1) / 7 + 1 == n) {
                    ok = true;
                    break;
                }
            }
        }
        if (ok) wm |= 1ULL << d;
    }

    dm &= valid;
    wm &= valid;
    return e.domAnd ? (dm & wm) : (dm | wm);
}

// First `n` run times >= from (within the domain).
vector<i64> cronNext(const Expr& e, i64 from, size_t n) {
    vector<i64> res;
    const i64 start = max(from, DOM_MIN);
    if (start >= DOM_END || n == 0) return res;
    const i64 d0 = fdiv(start, DAY);
    i64 y;
    int m, d;
    civilFromDays(d0, y, m, d);
    while (y <= 2199 && res.size() < n) {
        if (e.yr[(size_t)(y - 1900)] && e.mon[(size_t)m]) {
            const uint64_t mask = monthMask(e, y, m);
            const int nd = daysIn(y, m);
            for (int dd = 1; dd <= nd; ++dd) {
                if (!((mask >> dd) & 1)) continue;
                const i64 D = daysFromCivil(y, m, dd);
                if (D < d0) continue;
                const i64 base = D * DAY;
                for (int h : e.H)
                    for (int mi : e.M)
                        for (int s : e.S) {
                            if (res.size() >= n) return res;
                            const i64 t = base + h * 3600LL + mi * 60LL + s;
                            if (t >= start) res.push_back(t);
                        }
            }
        }
        if (++m > 12) {
            m = 1;
            ++y;
        }
    }
    return res;
}

// Last run time strictly before `before`.
optional<i64> cronLast(const Expr& e, i64 before) {
    const i64 upper = min(before, DOM_END);
    if (upper <= DOM_MIN) return nullopt;
    const i64 D0 = fdiv(upper - 1, DAY);
    i64 y;
    int m, d;
    civilFromDays(D0, y, m, d);
    while (y >= 1900) {
        if (e.yr[(size_t)(y - 1900)] && e.mon[(size_t)m]) {
            const uint64_t mask = monthMask(e, y, m);
            for (int dd = daysIn(y, m); dd >= 1; --dd) {
                if (!((mask >> dd) & 1)) continue;
                const i64 D = daysFromCivil(y, m, dd);
                if (D > D0) continue;
                const i64 base = D * DAY;
                for (size_t i = e.H.size(); i-- > 0;)
                    for (size_t j = e.M.size(); j-- > 0;)
                        for (size_t k = e.S.size(); k-- > 0;) {
                            const i64 t = base + e.H[i] * 3600LL + e.M[j] * 60LL + e.S[k];
                            if (t < upper) return t;
                        }
            }
        }
        if (--m < 1) {
            m = 12;
            --y;
        }
    }
    return nullopt;
}

i64 partialCount(const Expr& e, i64 base, i64 lo, i64 hi) {
    i64 c = 0;
    for (int h : e.H)
        for (int mi : e.M)
            for (int s : e.S) {
                const i64 t = base + h * 3600LL + mi * 60LL + s;
                if (t >= lo && t < hi) ++c;
            }
    return c;
}

// Number of run times in [lo, hi).
i64 cronCount(const Expr& e, i64 lo, i64 hi) {
    lo = max(lo, DOM_MIN);
    hi = min(hi, DOM_END);
    if (lo >= hi) return 0;
    const i64 perDay = (i64)e.H.size() * (i64)e.M.size() * (i64)e.S.size();
    const i64 dLo = fdiv(lo, DAY), dHi = fdiv(hi - 1, DAY);
    i64 y;
    int m, d;
    civilFromDays(dLo, y, m, d);
    i64 total = 0;
    while (y <= 2199 && daysFromCivil(y, m, 1) <= dHi) {
        if (e.yr[(size_t)(y - 1900)] && e.mon[(size_t)m]) {
            const uint64_t mask = monthMask(e, y, m);
            const int nd = daysIn(y, m);
            for (int dd = 1; dd <= nd; ++dd) {
                if (!((mask >> dd) & 1)) continue;
                const i64 D = daysFromCivil(y, m, dd);
                if (D < dLo || D > dHi) continue;
                const i64 base = D * DAY;
                if (base >= lo && base + DAY <= hi)
                    total += perDay;
                else
                    total += partialCount(e, base, lo, hi);
            }
        }
        if (++m > 12) {
            m = 1;
            ++y;
        }
    }
    return total;
}

struct Job {
    bool every = false;
    i64 period = 0;
    Expr e;
};

Job parseJob(const vector<string>& t, size_t from) {
    const size_t cnt = t.size() - from;
    Job job;
    if (cnt == 0) fail();
    const string& first = t[from];
    if (first[0] == '@') {
        if (first == "@EVERY") {
            if (cnt != 2) fail();
            const string& spec = t[from + 1];
            if (spec.size() < 2) fail();
            i64 mult = 0;
            switch (spec.back()) {
                case 'S': mult = 1; break;
                case 'M': mult = 60; break;
                case 'H': mult = 3600; break;
                default: fail();
            }
            const i64 n = digitsValue(spec.substr(0, spec.size() - 1));
            if (n < 1 || n > 1000000000LL) fail();
            job.every = true;
            job.period = n * mult;
            return job;
        }
        if (cnt != 1) fail();
        job.e = buildExpr(macroFields(first));
        return job;
    }
    if (cnt != 6 && cnt != 7) fail();
    job.e = buildExpr(vector<string>(t.begin() + (long)from, t.end()));
    return job;
}

// @every helpers: run times are multiples of the period (counted from 1970).
vector<i64> everyNext(i64 P, i64 from, size_t n) {
    vector<i64> res;
    const i64 start = max(from, DOM_MIN);
    if (start >= DOM_END) return res;
    const i64 k = -fdiv(-start, P);  // ceil(start / P)
    i64 t = k * P;
    while (res.size() < n && t < DOM_END) {
        res.push_back(t);
        t += P;
    }
    return res;
}

optional<i64> everyLast(i64 P, i64 before) {
    const i64 upper = min(before, DOM_END);
    if (upper <= DOM_MIN) return nullopt;
    const i64 t = fdiv(upper - 1, P) * P;
    if (t < DOM_MIN) return nullopt;
    return t;
}

i64 everyCount(i64 P, i64 lo, i64 hi) {
    lo = max(lo, DOM_MIN);
    hi = min(hi, DOM_END);
    if (lo >= hi) return 0;
    return fdiv(hi - 1, P) - fdiv(lo - 1, P);
}

// Parses "YYYY-MM-DD" and "HH:MM:SS" into a naive timestamp.
bool parseDateTime(const string& ds, const string& ts, i64& out) {
    const vector<string> dp = splitBy(ds, '-');
    const vector<string> tp = splitBy(ts, ':');
    if (dp.size() != 3 || tp.size() != 3) return false;
    const i64 y = digitsValue(dp[0]), mo = digitsValue(dp[1]), da = digitsValue(dp[2]);
    const i64 h = digitsValue(tp[0]), mi = digitsValue(tp[1]), s = digitsValue(tp[2]);
    if (y < 0 || mo < 1 || mo > 12 || da < 1 || h < 0 || h > 23 || mi < 0 || mi > 59 ||
        s < 0 || s > 59)
        return false;
    if (da > daysIn(y, (int)mo)) return false;
    out = daysFromCivil(y, mo, da) * DAY + h * 3600 + mi * 60 + s;
    return true;
}

string fmtTime(i64 t) {
    const i64 D = fdiv(t, DAY);
    const i64 rem = t - D * DAY;
    i64 y;
    int m, d;
    civilFromDays(D, y, m, d);
    char buf[64];
    snprintf(buf, sizeof buf, "%04lld-%02d-%02d %02d:%02d:%02d\n", y, m, d,
             (int)(rem / 3600), (int)(rem / 60 % 60), (int)(rem % 60));
    return buf;
}

vector<string> tokenize(const string& line) {
    vector<string> out;
    string cur;
    for (char c : line) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f') {
            if (!cur.empty()) {
                out.push_back(cur);
                cur.clear();
            }
        } else {
            cur += (char)toupper((unsigned char)c);
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

string process(const vector<string>& t) {
    try {
        const string& cmd = t[0];
        if (cmd == "NEXT") {
            if (t.size() < 5) fail();
            const i64 n = digitsValue(t[1]);
            if (n < 1 || n > 50) fail();
            i64 from;
            if (!parseDateTime(t[2], t[3], from)) fail();
            const Job job = parseJob(t, 4);
            const vector<i64> res = job.every ? everyNext(job.period, from, (size_t)n)
                                              : cronNext(job.e, from, (size_t)n);
            string out;
            for (i64 x : res) out += fmtTime(x);
            if ((i64)res.size() < n) out += "END\n";
            return out;
        }
        if (cmd == "COUNT") {
            if (t.size() < 6) fail();
            i64 a, b;
            if (!parseDateTime(t[1], t[2], a) || !parseDateTime(t[3], t[4], b)) fail();
            const Job job = parseJob(t, 5);
            const i64 c = job.every ? everyCount(job.period, a, b) : cronCount(job.e, a, b);
            return to_string(c) + "\n";
        }
        if (cmd == "LAST") {
            if (t.size() < 4) fail();
            i64 x;
            if (!parseDateTime(t[1], t[2], x)) fail();
            const Job job = parseJob(t, 3);
            const optional<i64> r = job.every ? everyLast(job.period, x) : cronLast(job.e, x);
            return r ? fmtTime(*r) : string("NONE\n");
        }
        fail();
    } catch (const ParseError&) {
        return "BAD\n";
    }
}

}  // namespace

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);
    string line, out;
    while (getline(cin, line)) {
        const vector<string> t = tokenize(line);
        if (t.empty()) continue;
        out += process(t);
    }
    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
