#include <algorithm>
#include <cstdio>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace std;
using i128 = __int128;
using ll = long long;

struct YMD {
    ll y;
    ll m;
    ll d;
};

// ---------- calendar helpers ----------

static ll daysFromCivil(ll y, ll m, ll d) {
    if (m <= 2) y -= 1;
    ll era = (y >= 0 ? y : y - 399) / 400;
    ll yoe = y - era * 400;
    ll mp = m > 2 ? m - 3 : m + 9;
    ll doy = (153 * mp + 2) / 5 + d - 1;
    ll doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static YMD civilFromDays(ll z) {
    z += 719468;
    ll era = (z >= 0 ? z : z - 146096) / 146097;
    ll doe = z - era * 146097;
    ll yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    ll y = yoe + era * 400;
    ll doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    ll mp = (5 * doy + 2) / 153;
    ll d = doy - (153 * mp + 2) / 5 + 1;
    ll m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y += 1;
    return YMD{y, m, d};
}

static bool isLeap(ll y) {
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static ll dim(ll y, ll m) {
    static const int t[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && isLeap(y)) return 29;
    return t[m - 1];
}

// ---------- number parsing / formatting ----------

static bool isDigitC(char c) { return c >= '0' && c <= '9'; }

// Parses a decimal string into an integer scaled by 10^scale.
// Extra digits beyond the scale are rounded half away from zero.
static i128 parseScaled(const string& s, int scale) {
    size_t i = 0;
    bool neg = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
        neg = s[i] == '-';
        ++i;
    }
    i128 ip = 0;
    while (i < s.size() && isDigitC(s[i])) {
        ip = ip * 10 + (s[i] - '0');
        ++i;
    }
    string frac;
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size() && isDigitC(s[i])) frac += s[i++];
    }
    while ((int)frac.size() < scale + 1) frac += '0';
    i128 v = ip;
    for (int k = 0; k < scale; k++) v = v * 10 + (frac[k] - '0');
    if (frac[scale] >= '5') v += 1;
    return neg ? -v : v;
}

static ll parseDate(const string& s) {
    size_t a = s.find('-');
    size_t b = s.find('-', a + 1);
    ll y = stoll(s.substr(0, a));
    ll m = stoll(s.substr(a + 1, b - a - 1));
    ll d = stoll(s.substr(b + 1));
    return daysFromCivil(y, m, d);
}

static string i128ToString(i128 v) {
    if (v == 0) return "0";
    bool neg = v < 0;
    if (neg) v = -v;
    string s;
    while (v > 0) {
        s += char('0' + static_cast<int>(v % 10));
        v /= 10;
    }
    if (neg) s += '-';
    reverse(s.begin(), s.end());
    return s;
}

static string fmtMoney(i128 v) {
    bool neg = v < 0;
    if (neg) v = -v;
    i128 ip = v / 100;
    int fp = static_cast<int>(v % 100);
    string s = neg ? "-" : "";
    s += i128ToString(ip);
    s += '.';
    s += char('0' + fp / 10);
    s += char('0' + fp % 10);
    return s;
}

static string fmtDate(ll serial) {
    YMD x = civilFromDays(serial);
    char buf[64];
    snprintf(buf, sizeof buf, "%04lld-%02lld-%02lld", x.y, x.m, x.d);
    return buf;
}

// ---------- rounding helpers ----------

// n / d rounded half away from zero, d > 0
static i128 roundDiv(i128 n, i128 d) {
    if (n >= 0) return (2 * n + d) / (2 * d);
    return -((-2 * n + d) / (2 * d));
}

// smallest multiple of m (m > 0) that is >= t
static i128 ceilMul(i128 t, i128 m) {
    i128 r = t % m;
    if (r == 0) return t;
    if (t > 0) return t + (m - r);
    return t - r;
}

// ---------- day counting ----------

// 30/360 as specified, for the segment d1 -> d2 (serials)
static ll days30360(ll a, ll b) {
    YMD x = civilFromDays(a);
    YMD y = civilFromDays(b);
    ll D1 = x.d == 31 ? 30 : x.d;
    ll D2 = y.d;
    if (y.d == 31 && D1 == 30) D2 = 30;
    return 360 * (y.y - x.y) + 30 * (y.m - x.m) + (D2 - D1);
}

// ACT/ACT in units of 1/133590 year:
// a day in a leap year counts 1/366 = 365/133590, otherwise 1/365 = 366/133590.
static ll actActWeight(ll a, ll b) {
    if (b <= a) return 0;
    ll ya = civilFromDays(a).y;
    ll yb = civilFromDays(b - 1).y;
    ll sum = 0;
    for (ll y = ya; y <= yb; y++) {
        ll ys = daysFromCivil(y, 1, 1);
        ll ye = daysFromCivil(y + 1, 1, 1);
        ll lo = max(a, ys);
        ll hi = min(b, ye);
        if (hi > lo) sum += (hi - lo) * (isLeap(y) ? 365 : 366);
    }
    return sum;
}

// basis: 0 = 30/360, 1 = ACT/360, 2 = ACT/365, 3 = ACT/ACT
static ll weightOf(int basis, ll a, ll b) {
    switch (basis) {
        case 0:
            return days30360(a, b);
        case 1:
        case 2:
            return b - a;
        default:
            return actActWeight(a, b);
    }
}

static ll basisDenom(int basis) {
    if (basis == 0 || basis == 1) return 360;
    if (basis == 2) return 365;
    return 133590;
}

// ---------- loan block ----------

struct Extra {
    ll date;
    i128 amount;
};

struct Block {
    string name;
    i128 amount = 0;
    ll start = 0;
    i128 rate0 = 0;  // percent scaled by 10^6
    int basis = 0;
    int term = 0;
    int every = 1;
    bool eom = false;
    int method = 0;  // 0 level, 1 equal, 2 bullet
    i128 levelPay = 0;
    set<ll> skips;
    map<ll, i128> rates;  // date -> rate (scaled 10^6), last line wins
    vector<Extra> extras;
    i128 fee = 0;
    i128 roundup = 0;
    ll stopN = 0;
};

static string runBlock(Block& bk) {
    string out = bk.name + "\n";

    YMD s = civilFromDays(bk.start);
    bool startIsEom = (s.d == dim(s.y, s.m));

    auto dueDate = [&](ll i) -> ll {
        ll tot = (s.y * 12 + (s.m - 1)) + i * bk.every;
        ll ty = tot / 12;
        ll tm = tot % 12 + 1;
        ll last = dim(ty, tm);
        ll day = (bk.eom && startIsEom) ? last : min(s.d, last);
        return daysFromCivil(ty, tm, day);
    };

    stable_sort(bk.extras.begin(), bk.extras.end(),
                [](const Extra& x, const Extra& y) { return x.date < y.date; });

    const ll den = basisDenom(bk.basis);
    const i128 denom = (i128)100000000 * den;  // rate scale 1e8 times basis

    i128 base = 0;
    if (bk.method == 1 && bk.term > 0) base = roundDiv(bk.amount, bk.term);

    auto rateAt = [&](ll t) -> i128 {
        auto it = bk.rates.upper_bound(t);
        if (it == bk.rates.begin()) return bk.rate0;
        return prev(it)->second;
    };

    i128 B = bk.amount;
    ll P = bk.start;
    ll lastHappened = bk.start;
    i128 totalInterest = 0;
    i128 totalPaid = 0;
    i128 extrasTaken = 0;
    size_t ep = 0;
    const size_t nExtra = bk.extras.size();

    for (ll i = 1; i <= bk.term; i++) {
        ll D = dueDate(i);

        // Events inside [P, D): rate changes and extras (extras at P are included).
        vector<pair<ll, ll>> ev;  // (date, extra index or -1)
        for (auto it = bk.rates.upper_bound(P); it != bk.rates.end() && it->first < D; ++it)
            ev.push_back({it->first, -1});
        size_t j = ep;
        while (j < nExtra && bk.extras[j].date < D) {
            ev.push_back({bk.extras[j].date, (ll)j});
            ++j;
        }
        stable_sort(ev.begin(), ev.end(),
                    [](const pair<ll, ll>& x, const pair<ll, ll>& y) { return x.first < y.first; });

        i128 N = 0;  // sum of balance * rate * weight, exact
        ll cur = P;
        for (auto& [date, idx] : ev) {
            if (date > cur) {
                N += B * rateAt(cur) * weightOf(bk.basis, cur, date);
                cur = date;
            }
            if (idx >= 0) {
                i128 take = min(bk.extras[idx].amount, B);
                B -= take;
                extrasTaken += take;
            }
        }
        if (D > cur) {
            N += B * rateAt(cur) * weightOf(bk.basis, cur, D);
            cur = D;
        }
        ep = j;
        i128 I = roundDiv(N, denom);

        if (B == 0 && I == 0) break;  // plan ends

        bool isLast = (i == bk.term);
        if (!isLast && bk.skips.count(i)) {
            B += I;
            totalInterest += I;
            out += to_string(i) + " " + fmtDate(D) + " " + fmtMoney(I) + " SKIPPED " + fmtMoney(B) + "\n";
            lastHappened = D;
        } else {
            bool whole = isLast || (bk.stopN == i);
            i128 principal;
            if (whole) {
                principal = B;
            } else if (bk.method == 0) {
                principal = min(bk.levelPay - I, B);
            } else if (bk.method == 1) {
                principal = min(base, B);
            } else {
                principal = 0;
            }

            i128 extra = 0;
            if (!whole && bk.roundup > 0) {
                i128 pre = I + principal + bk.fee;
                i128 rounded = ceilMul(pre, bk.roundup);
                extra = rounded - pre;
                i128 room = B - principal;
                if (extra > room) extra = room;
                if (extra < 0) extra = 0;
            }

            i128 prTotal = principal + extra;
            i128 total = I + prTotal + bk.fee;
            B -= prTotal;
            totalInterest += I;
            totalPaid += total;
            out += to_string(i) + " " + fmtDate(D) + " " + fmtMoney(I) + " " + fmtMoney(prTotal) + " " +
                   fmtMoney(bk.fee) + " " + fmtMoney(total) + " " + fmtMoney(B) + "\n";
            lastHappened = D;
        }

        // Extras on this due date are taken after the payment of the day.
        while (ep < nExtra && bk.extras[ep].date <= D) {
            i128 take = min(bk.extras[ep].amount, B);
            B -= take;
            extrasTaken += take;
            ++ep;
        }
        P = D;
    }

    ll days = lastHappened - bk.start;
    out += "TOTAL " + fmtMoney(totalInterest) + " " + fmtMoney(totalPaid + extrasTaken) + " " +
           to_string(days) + "\n";
    return out;
}

static void startBlock(const vector<string>& t, Block& bk) {
    bk = Block();
    size_t n = t.size();
    const string& basis = t[n - 1];
    bk.rate0 = parseScaled(t[n - 2], 6);
    bk.start = parseDate(t[n - 3]);
    bk.amount = parseScaled(t[n - 4], 2);
    string name;
    for (size_t k = 1; k + 4 < n; k++) {
        if (!name.empty()) name += ' ';
        name += t[k];
    }
    bk.name = name;
    if (basis == "30/360") bk.basis = 0;
    else if (basis == "ACT/360") bk.basis = 1;
    else if (basis == "ACT/365") bk.basis = 2;
    else bk.basis = 3;
}

static void processOption(const vector<string>& t, Block& bk) {
    const string& k = t[0];
    if (k == "TERM" && t.size() >= 2) {
        bk.term = stoi(t[1]);
    } else if (k == "EVERY" && t.size() >= 2) {
        bk.every = stoi(t[1]);
    } else if (k == "EOM") {
        bk.eom = true;
    } else if (k == "METHOD" && t.size() >= 2) {
        if (t[1] == "level" && t.size() >= 3) {
            bk.method = 0;
            bk.levelPay = parseScaled(t[2], 2);
        } else if (t[1] == "equal") {
            bk.method = 1;
        } else {
            bk.method = 2;
        }
    } else if (k == "SKIP") {
        for (size_t x = 1; x < t.size(); x++) bk.skips.insert(stoll(t[x]));
    } else if (k == "RATE" && t.size() >= 3) {
        bk.rates[parseDate(t[1])] = parseScaled(t[2], 6);
    } else if (k == "EXTRA" && t.size() >= 3) {
        bk.extras.push_back(Extra{parseDate(t[1]), parseScaled(t[2], 2)});
    } else if (k == "FEE" && t.size() >= 2) {
        bk.fee = parseScaled(t[1], 2);
    } else if (k == "ROUNDUP" && t.size() >= 2) {
        bk.roundup = parseScaled(t[1], 2);
    } else if (k == "STOP" && t.size() >= 2) {
        bk.stopN = stoll(t[1]);
    }
}

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    string out;
    Block bk;
    bool inBlock = false;
    string line;
    while (getline(cin, line)) {
        vector<string> t;
        istringstream ss(line);
        string w;
        while (ss >> w) t.push_back(w);
        if (t.empty()) continue;

        if (!inBlock) {
            if (t[0] == "LOAN" && t.size() >= 5) {
                startBlock(t, bk);
                inBlock = true;
            }
            continue;
        }

        if (t[0] == "END") {
            out += runBlock(bk);
            inBlock = false;
        } else {
            processOption(t, bk);
        }
    }
    if (inBlock) out += runBlock(bk);

    cout << out;
    return 0;
}
