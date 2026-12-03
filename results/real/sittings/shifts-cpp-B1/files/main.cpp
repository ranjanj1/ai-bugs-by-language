#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdio>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace std;
typedef long long ll;

// Days from 1970-01-01 (Howard Hinnant's algorithm).
static ll daysFromCivil(ll y, ll m, ll d) {
    y -= m <= 2;
    ll era = (y >= 0 ? y : y - 399) / 400;
    ll yoe = y - era * 400;
    ll doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    ll doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

// Day index 0 = 1990-01-01, which is a Monday. So weekday = day % 7 (Mon=0 .. Sun=6).
static const ll EPOCH_DAYS = daysFromCivil(1990, 1, 1);

static ll parseDay(const string& s) {
    int y = 1990, m = 1, d = 1;
    sscanf(s.c_str(), "%d-%d-%d", &y, &m, &d);
    return daysFromCivil(y, m, d) - EPOCH_DAYS;
}

static ll parseHM(const string& s) {
    int h = 0, m = 0;
    sscanf(s.c_str(), "%d:%d", &h, &m);
    return h * 60 + m;
}

// Amount with up to two decimals -> cents.
static ll parseCents(const string& s) {
    ll ip = 0, fp = 0;
    size_t i = 0;
    for (; i < s.size() && s[i] != '.'; i++)
        if (isdigit((unsigned char)s[i])) ip = ip * 10 + (s[i] - '0');
    if (i < s.size() && s[i] == '.') {
        i++;
        int cnt = 0;
        for (; i < s.size() && cnt < 2; i++)
            if (isdigit((unsigned char)s[i])) {
                fp = fp * 10 + (s[i] - '0');
                cnt++;
            }
        while (cnt < 2) {
            fp *= 10;
            cnt++;
        }
    }
    return ip * 100 + fp;
}

struct RateEntry {
    ll from;  // LLONG_MIN when no FROM
    ll cents;
};

struct RawShift {
    ll day;
    ll st, en;
    ll brk;
    vector<pair<ll, ll>> ranges;  // minutes of day, [lo, hi) with hi possibly > 1440
};

struct Person {
    string name;
    vector<RawShift> shifts;
};

struct VShift {
    ll s, e, brk;
    vector<pair<ll, ll>> iv;  // absolute break intervals clipped to the shift
};

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    unordered_map<string, vector<RateEntry>> rates;
    vector<Person> persons;
    unordered_map<string, int> pid;
    set<ll> holidays;
    ll roundN = 1;

    string line;
    while (getline(cin, line)) {
        istringstream iss(line);
        vector<string> tk;
        string w;
        while (iss >> w) tk.push_back(w);
        if (tk.empty()) continue;
        const string& kw = tk[0];
        if (kw == "RATE" && tk.size() >= 3) {
            ll from = LLONG_MIN;
            if (tk.size() >= 5 && tk[3] == "FROM") from = parseDay(tk[4]);
            rates[tk[1]].push_back({from, parseCents(tk[2])});
        } else if (kw == "HOLIDAY" && tk.size() >= 2) {
            holidays.insert(parseDay(tk[1]));
        } else if (kw == "ROUND" && tk.size() >= 2) {
            roundN = stoll(tk[1]);
        } else if (kw == "SHIFT" && tk.size() >= 5) {
            int p;
            auto it = pid.find(tk[1]);
            if (it == pid.end()) {
                p = (int)persons.size();
                pid[tk[1]] = p;
                persons.push_back({tk[1], {}});
            } else {
                p = it->second;
            }
            RawShift rs;
            rs.day = parseDay(tk[2]);
            rs.st = parseHM(tk[3]);
            rs.en = parseHM(tk[4]);
            rs.brk = 0;
            for (size_t i = 5; i < tk.size();) {
                if (tk[i] == "BREAK" && i + 1 < tk.size()) {
                    rs.brk += stoll(tk[i + 1]);
                    i += 2;
                } else if (tk[i] == "BREAKS" && i + 1 < tk.size()) {
                    int a = 0, b = 0, c = 0, d = 0;
                    sscanf(tk[i + 1].c_str(), "%d:%d-%d:%d", &a, &b, &c, &d);
                    rs.ranges.push_back({(ll)a * 60 + b, (ll)c * 60 + d});
                    i += 2;
                } else {
                    i++;
                }
            }
            persons[p].shifts.push_back(rs);
        }
    }

    ll totalMin = 0, totalCents = 0;
    string out;

    for (auto& P : persons) {
        // Build valid (rounded, non-empty) shifts.
        vector<VShift> vs;
        for (auto& rs : P.shifts) {
            ll s = rs.day * 1440 + rs.st;
            ll e = rs.day * 1440 + rs.en;
            if (rs.en <= rs.st) e += 1440;
            ll n = roundN;
            ll a = (s + n - 1) / n * n;  // start rounded up
            ll b = e / n * n;            // end rounded down
            if (b <= a) continue;        // no time
            VShift v;
            v.s = a;
            v.e = b;
            v.brk = rs.brk;
            ll D0 = a / 1440;
            for (auto [lo, hi0] : rs.ranges) {
                ll hi = hi0 > lo ? hi0 : hi0 + 1440;
                for (ll k = 0; k < 2; k++) {
                    ll x = (D0 + k) * 1440 + lo;
                    ll y = (D0 + k) * 1440 + hi;
                    x = max(x, a);
                    y = min(y, b);
                    if (x < y) v.iv.push_back({x, y});
                }
            }
            vs.push_back(std::move(v));
        }
        stable_sort(vs.begin(), vs.end(), [](const VShift& x, const VShift& y) { return x.s < y.s; });

        // Rate lookup for a day.
        auto rit = rates.find(P.name);
        static const vector<RateEntry> noRates;
        const vector<RateEntry>& R = rit == rates.end() ? noRates : rit->second;
        auto rateOf = [&](ll day) -> ll {
            bool found = false;
            ll best = 0, bf = 0;
            for (const auto& e : R)
                if (e.from <= day && (!found || e.from >= bf)) {
                    found = true;
                    bf = e.from;
                    best = e.cents;
                }
            return best;
        };

        ll cDay = -1, cRate = 0;
        bool cHol = false;
        auto info = [&](ll day) {
            if (day != cDay) {
                cDay = day;
                cRate = rateOf(day);
                cHol = holidays.count(day) > 0;
            }
        };

        ll cMin = 0, cReg = 0, cNight = 0, cSun = 0, cHolM = 0, cOt = 0;
        ll sumP = 0;  // sum over minutes of rate_cents * (100 + supplement%)
        ll curWeek = -1, curCnt = 0;

        auto process = [&](ll S, ll E, ll K, const vector<pair<ll, ll>>& iv) {
            ll L = E - S;
            vector<char> inB(L, 0);
            ll Rb = 0;
            for (const auto& [x, y] : iv)
                for (ll t = x; t < y; t++)
                    if (!inB[t - S]) {
                        inB[t - S] = 1;
                        Rb++;
                    }
            ll M = L - Rb;  // minutes after break ranges
            vector<ll> tm;
            tm.reserve(M);
            for (ll t = S; t < E; t++)
                if (!inB[t - S]) tm.push_back(t);

            // Rule 2 base supplement per minute.
            vector<int> sp(M);
            for (ll j = 0; j < M; j++) {
                ll t = tm[j];
                ll day = t / 1440, mod = t % 1440;
                info(day);
                int s = 0;
                if (cHol)
                    s = 125;
                else if (day % 7 == 6)
                    s = 50;
                if (mod >= 1380 || mod < 360) {
                    if (mod < 240 && S < day * 1440)
                        s += 40;
                    else
                        s += 25;
                }
                sp[j] = s;
            }

            // Rule 1 and rule 4: amount of minutes to take away.
            ll taken = min(K, M);
            ll w = M - taken;
            ll b = Rb + taken;
            ll x = 0;
            if (w > 540 && b < 45) {
                x = min(45 - b, w - 540);
                if (x < 30 - b) x = 30 - b;
            } else if (w > 360 && w <= 540 && b < 30) {
                x = min(30 - b, w - 360);
            }
            if (x > w - 360) x = max(0LL, w - 360);
            if (x < 0) x = 0;
            ll r = taken + x;

            // Remove r minutes: lowest supplement first, among equals the latest.
            vector<char> rem(M, 0);
            if (r > 0) {
                vector<vector<int>> bk(256);
                for (ll j = 0; j < M; j++) bk[sp[j]].push_back((int)j);
                ll left = r;
                for (int v = 0; v < 256 && left > 0; v++)
                    for (auto it = bk[v].rbegin(); it != bk[v].rend() && left > 0; ++it) {
                        rem[*it] = 1;
                        left--;
                    }
            }

            // Worked minutes in time order.
            ll jw = 0;
            for (ll j = 0; j < M; j++) {
                if (rem[j]) continue;
                ll t = tm[j];
                ll day = t / 1440, mod = t % 1440;
                info(day);
                int shOt = jw < 480 ? 0 : (jw < 600 ? 25 : 50);
                jw++;
                ll wk = day / 7;  // Monday-based weeks, day 0 is a Monday
                if (wk != curWeek) {
                    curWeek = wk;
                    curCnt = 0;
                }
                curCnt++;
                int ot = shOt;
                if (ot == 0 && curCnt > 2400) ot = 25;
                int base = sp[j];
                bool night = mod >= 1380 || mod < 360;
                cMin++;
                if (ot > 0) cOt++;
                if (night) cNight++;
                if (cHol)
                    cHolM++;
                else if (day % 7 == 6)
                    cSun++;
                if (base == 0 && ot == 0) cReg++;
                sumP += cRate * (100 + base + ot);
            }
        };

        // Join overlapping or touching shifts.
        size_t i = 0;
        while (i < vs.size()) {
            ll S = vs[i].s, E = vs[i].e, K = vs[i].brk;
            vector<pair<ll, ll>> iv = vs[i].iv;
            size_t j = i + 1;
            while (j < vs.size() && vs[j].s <= E) {
                E = max(E, vs[j].e);
                K += vs[j].brk;
                iv.insert(iv.end(), vs[j].iv.begin(), vs[j].iv.end());
                j++;
            }
            process(S, E, K, iv);
            i = j;
        }

        // Round half up to cents: sumP / 6000 cents.
        ll payCents = (sumP + 3000) / 6000;
        totalMin += cMin;
        totalCents += payCents;
        out += P.name + " " + to_string(cMin) + " " + to_string(cReg) + " " + to_string(cNight) + " " +
               to_string(cSun) + " " + to_string(cHolM) + " " + to_string(cOt) + " " +
               to_string(payCents / 100) + "." + (payCents % 100 < 10 ? "0" : "") + to_string(payCents % 100) +
               "\n";
    }

    out += "TOTAL " + to_string(totalMin) + " " + to_string(totalCents / 100) + "." +
           (totalCents % 100 < 10 ? "0" : "") + to_string(totalCents % 100) + "\n";
    cout << out;
    return 0;
}
