#include <algorithm>
#include <cstdio>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace std;
using i128 = __int128;
using i64 = long long;

namespace {

// ---------------- calendar ----------------

i64 days_from_civil(i64 y, i64 m, i64 d) {
    y -= m <= 2;
    const i64 era = (y >= 0 ? y : y - 399) / 400;
    const i64 yoe = y - era * 400;
    const i64 doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const i64 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void civil_from_days(i64 z, i64& y, i64& m, i64& d) {
    z += 719468;
    const i64 era = (z >= 0 ? z : z - 146096) / 146097;
    const i64 doe = z - era * 146097;
    const i64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + era * 400;
    const i64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const i64 mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y += (m <= 2);
}

bool is_leap(i64 y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

i64 days_in_month(i64 y, i64 m) {
    static const i64 t[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && is_leap(y)) return 29;
    return t[m - 1];
}

struct Date {
    i64 serial, y, m, d;
};

Date from_serial(i64 s) {
    Date r{};
    r.serial = s;
    civil_from_days(s, r.y, r.m, r.d);
    return r;
}

string date_str(const Date& d) {
    char buf[64];
    snprintf(buf, sizeof buf, "%04lld-%02lld-%02lld", d.y, d.m, d.d);
    return buf;
}

// ---------------- number helpers ----------------

string u128_str(i128 v) {
    if (v == 0) return "0";
    unsigned __int128 u = (unsigned __int128)v;
    string s;
    while (u > 0) {
        s += char('0' + (int)(u % 10));
        u /= 10;
    }
    reverse(s.begin(), s.end());
    return s;
}

// Amount in cents -> "[-]d.dd"
string amt_str(i128 v) {
    bool neg = v < 0;
    i128 a = neg ? -v : v;
    i128 ip = a / 100, fp = a % 100;
    string s = neg ? "-" : "";
    s += u128_str(ip);
    s += '.';
    if (fp < 10) s += '0';
    s += u128_str(fp);
    return s;
}

// round num/den (den > 0) half away from zero
i128 round_div(i128 num, i128 den) {
    if (num >= 0) return (2 * num + den) / (2 * den);
    return -((2 * (-num) + den) / (2 * den));
}

// ceil(a/b), b > 0
i128 ceil_div(i128 a, i128 b) {
    if (a >= 0) return (a + b - 1) / b;
    return -((-a) / b);
}

// Parse a decimal string into an integer scaled by 10^digits.
i128 parse_fixed(const string& s, int digits) {
    size_t p = 0;
    bool neg = false;
    if (p < s.size() && (s[p] == '-' || s[p] == '+')) {
        neg = s[p] == '-';
        ++p;
    }
    i128 ip = 0;
    while (p < s.size() && isdigit((unsigned char)s[p])) {
        ip = ip * 10 + (s[p] - '0');
        ++p;
    }
    i128 fp = 0;
    int cnt = 0;
    if (p < s.size() && s[p] == '.') {
        ++p;
        while (p < s.size() && isdigit((unsigned char)s[p])) {
            if (cnt < digits) {
                fp = fp * 10 + (s[p] - '0');
                ++cnt;
            }
            ++p;
        }
    }
    while (cnt < digits) {
        fp *= 10;
        ++cnt;
    }
    i128 scale = 1;
    for (int k = 0; k < digits; ++k) scale *= 10;
    i128 v = ip * scale + fp;
    return neg ? -v : v;
}

Date parse_date(const string& s) {
    i64 y = 0, m = 0, d = 0;
    sscanf(s.c_str(), "%lld-%lld-%lld", &y, &m, &d);
    return from_serial(days_from_civil(y, m, d));
}

// ---------------- loan model ----------------

enum Basis { B_30_360, B_ACT_360, B_ACT_365, B_ACT_ACT };
enum Method { M_LEVEL, M_EQUAL, M_BULLET };

struct Extra {
    i64 date;
    i128 amount;
};

struct Loan {
    string name;
    i128 amount = 0;   // cents
    Date start{};
    i128 rate = 0;     // percent scaled by 1e6
    Basis basis = B_30_360;
    int term = 0;
    int every = 1;
    bool eom = false;
    Method method = M_BULLET;
    i128 level = 0;    // cents
    set<int> skip;
    map<i64, i128> rates;   // date serial -> rate (scaled 1e6), last line wins
    vector<Extra> extras;   // in order of lines (sorted later, stable)
    i128 fee = 0;
    i128 roundup = 0;       // cents, 0 = none
    int stop = 0;
};

i64 days360(const Date& a, const Date& b) {
    i64 D1 = a.d;
    if (D1 == 31) D1 = 30;
    i64 D2 = b.d;
    if (D2 == 31 && D1 == 30) D2 = 30;
    return 360 * (b.y - a.y) + 30 * (b.m - a.m) + (D2 - D1);
}

// Sum over days in [s, t) of (365 if leap year else 366); the actual
// ACT/ACT fraction is this value divided by 365*366.
i64 act_act_N(i64 s, i64 t) {
    if (t <= s) return 0;
    i64 y0 = from_serial(s).y, y1 = from_serial(t - 1).y;
    i64 N = 0;
    for (i64 y = y0; y <= y1; ++y) {
        i64 lo = max(s, days_from_civil(y, 1, 1));
        i64 hi = min(t, days_from_civil(y + 1, 1, 1));
        if (hi > lo) N += (hi - lo) * (is_leap(y) ? 365 : 366);
    }
    return N;
}

string process(Loan& L) {
    string out = L.name + "\n";

    stable_sort(L.extras.begin(), L.extras.end(),
                [](const Extra& a, const Extra& b) { return a.date < b.date; });

    i64 denom;  // year length in days (ACT/ACT: 365*366 with per-day weights)
    switch (L.basis) {
        case B_30_360:
        case B_ACT_360: denom = 360; break;
        case B_ACT_365: denom = 365; break;
        default: denom = 365 * 366; break;
    }
    auto basis_N = [&](i64 s, i64 t) -> i64 {
        switch (L.basis) {
            case B_30_360: return days360(from_serial(s), from_serial(t));
            case B_ACT_360:
            case B_ACT_365: return t - s;
            default: return act_act_N(s, t);
        }
    };

    const Date start = L.start;
    const bool start_is_eom = start.d == days_in_month(start.y, start.m);
    const i128 q_equal = L.term > 0 ? round_div(L.amount, L.term) : 0;

    i128 bal = L.amount;
    size_t xi = 0;
    i128 taken_total = 0, interest_total = 0, pay_total = 0;

    // Apply every extra with date <= s that has not been applied yet.
    auto apply_upto = [&](i64 s) {
        while (xi < L.extras.size() && L.extras[xi].date <= s) {
            i128 t = min(L.extras[xi].amount, bal);
            bal -= t;
            taken_total += t;
            ++xi;
        }
    };

    auto rate_at = [&](i64 s) -> i128 {
        auto it = L.rates.upper_bound(s);
        if (it == L.rates.begin()) return L.rate;
        return prev(it)->second;
    };

    auto due = [&](int i) -> Date {
        i64 tot = start.y * 12 + (start.m - 1) + (i64)i * L.every;
        i64 ty = tot / 12, tm = tot % 12 + 1;
        i64 last = days_in_month(ty, tm);
        i64 day = (L.eom && start_is_eom) ? last : min(start.d, last);
        return from_serial(days_from_civil(ty, tm, day));
    };

    apply_upto(start.serial);
    Date prev_due = start;
    i64 last_due = -1;

    for (int i = 1; i <= L.term; ++i) {
        const Date D = due(i);
        const i64 s0 = prev_due.serial, s1 = D.serial;

        // Breakpoints inside (s0, s1): rate changes and extras.
        vector<i64> bp;
        bp.push_back(s0);
        for (auto it = L.rates.upper_bound(s0); it != L.rates.end() && it->first < s1; ++it)
            bp.push_back(it->first);
        for (size_t j = xi; j < L.extras.size() && L.extras[j].date < s1; ++j)
            bp.push_back(L.extras[j].date);
        bp.push_back(s1);
        sort(bp.begin(), bp.end());
        bp.erase(unique(bp.begin(), bp.end()), bp.end());

        i128 numer = 0;
        for (size_t k = 0; k + 1 < bp.size(); ++k) {
            apply_upto(bp[k]);
            numer += bal * rate_at(bp[k]) * (i128)basis_N(bp[k], bp[k + 1]);
        }
        const i128 I = round_div(numer, (i128)100000000 * denom);

        // Plan ends: no balance and no interest due.
        if (bal == 0 && I == 0) break;

        interest_total += I;
        const bool skipped = L.skip.count(i) && i != L.term;

        if (skipped) {
            bal += I;
            out += to_string(i) + " " + date_str(D) + " " + amt_str(I) + " SKIPPED " +
                   amt_str(bal) + "\n";
        } else {
            const bool final_pay = (i == L.term) || (L.stop == i);
            i128 principal = 0;
            if (final_pay) {
                principal = bal;
            } else if (L.method == M_LEVEL) {
                principal = min(L.level - I, bal);
            } else if (L.method == M_EQUAL) {
                principal = min(q_equal, bal);
            } else {
                principal = 0;
            }
            const i128 fee = L.fee;
            if (L.roundup > 0 && i != L.term) {
                i128 t0 = I + principal + fee;
                i128 target = ceil_div(t0, L.roundup) * L.roundup;
                i128 extra = target - t0;
                i128 cap = bal - principal;
                if (extra > cap) extra = cap;
                if (extra > 0) principal += extra;
            }
            bal -= principal;
            const i128 total = I + principal + fee;
            pay_total += total;
            out += to_string(i) + " " + date_str(D) + " " + amt_str(I) + " " +
                   amt_str(principal) + " " + amt_str(fee) + " " + amt_str(total) + " " +
                   amt_str(bal) + "\n";
        }

        last_due = s1;
        apply_upto(s1);  // extras on the due date are taken after the payment
        prev_due = D;
    }

    i64 days = last_due < 0 ? 0 : last_due - start.serial;
    out += "TOTAL " + amt_str(interest_total) + " " + amt_str(pay_total + taken_total) + " " +
           to_string(days) + "\n";
    return out;
}

vector<string> tokenize(const string& line) {
    istringstream is(line);
    vector<string> t;
    string w;
    while (is >> w) t.push_back(w);
    return t;
}

}  // namespace

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    string out;
    string line;
    bool in_block = false;
    Loan L;

    while (getline(cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        vector<string> t = tokenize(line);
        if (t.empty()) continue;
        const string& key = t[0];

        if (key == "LOAN" && t.size() >= 6) {
            L = Loan();
            L.name = t[1];
            L.amount = parse_fixed(t[2], 2);
            L.start = parse_date(t[3]);
            L.rate = parse_fixed(t[4], 6);
            const string& b = t[5];
            if (b == "30/360") L.basis = B_30_360;
            else if (b == "ACT/360") L.basis = B_ACT_360;
            else if (b == "ACT/365") L.basis = B_ACT_365;
            else L.basis = B_ACT_ACT;
            in_block = true;
        } else if (key == "END") {
            if (in_block) out += process(L);
            in_block = false;
        } else if (!in_block) {
            continue;
        } else if (key == "TERM" && t.size() >= 2) {
            L.term = stoi(t[1]);
        } else if (key == "EVERY" && t.size() >= 2) {
            L.every = stoi(t[1]);
        } else if (key == "EOM") {
            L.eom = true;
        } else if (key == "METHOD" && t.size() >= 2) {
            if (t[1] == "level") {
                L.method = M_LEVEL;
                L.level = t.size() >= 3 ? parse_fixed(t[2], 2) : 0;
            } else if (t[1] == "equal") {
                L.method = M_EQUAL;
            } else {
                L.method = M_BULLET;
            }
        } else if (key == "SKIP") {
            for (size_t k = 1; k < t.size(); ++k) L.skip.insert(stoi(t[k]));
        } else if (key == "RATE" && t.size() >= 3) {
            L.rates[parse_date(t[1]).serial] = parse_fixed(t[2], 6);
        } else if (key == "EXTRA" && t.size() >= 3) {
            L.extras.push_back({parse_date(t[1]).serial, parse_fixed(t[2], 2)});
        } else if (key == "FEE" && t.size() >= 2) {
            L.fee = parse_fixed(t[1], 2);
        } else if (key == "ROUNDUP" && t.size() >= 2) {
            L.roundup = parse_fixed(t[1], 2);
        } else if (key == "STOP" && t.size() >= 2) {
            L.stop = stoi(t[1]);
        }
    }
    if (in_block) out += process(L);

    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
