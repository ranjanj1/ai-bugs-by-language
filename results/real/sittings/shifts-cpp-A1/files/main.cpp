#include <algorithm>
#include <climits>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <numeric>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace std;
typedef long long ll;

static const ll DAY = 1440;

struct RateEntry {
    ll date;
    int idx;
    ll cents;
};

struct Person {
    string name;
    ll base = 0;
    vector<RateEntry> from;
};

struct RawShift {
    int pid = 0;
    ll day = 0, sTod = 0, eTod = 0, brk = 0;
    vector<pair<ll, ll>> ranges;  // (start tod, end tod), end already adjusted to be after start
};

struct Shift {
    int pid;
    ll s, e, brk;  // absolute minutes, already rounded
    vector<pair<ll, ll>> ranges;
};

struct Result {
    string name;
    ll minutes = 0, regular = 0, night = 0, sunday = 0, holiday = 0, overtime = 0, payCents = 0;
};

struct DayInfo {
    ll day = LLONG_MIN;
    bool hol = false;
    bool sunSupp = false;  // Sunday supplement applies (Sunday and not a holiday)
    ll rate = 0;           // cents per hour
};

// Days since 1970-01-01 (proleptic Gregorian).
static ll daysFromCivil(ll y, ll m, ll d) {
    y -= (m <= 2) ? 1 : 0;
    ll era = (y >= 0 ? y : y - 399) / 400;
    ll yoe = y - era * 400;
    ll doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    ll doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static ll parseDate(const string& s) {
    ll y = 1970, m = 1, d = 1;
    sscanf(s.c_str(), "%lld-%lld-%lld", &y, &m, &d);
    return daysFromCivil(y, m, d);
}

static ll parseTod(const string& s) {
    ll h = 0, m = 0;
    sscanf(s.c_str(), "%lld:%lld", &h, &m);
    return h * 60 + m;
}

static ll parseCents(const string& s) {
    size_t dot = s.find('.');
    string ip = (dot == string::npos) ? s : s.substr(0, dot);
    string fp = (dot == string::npos) ? string() : s.substr(dot + 1);
    ll ipv = ip.empty() ? 0 : stoll(ip);
    ll fpv = 0;
    if (!fp.empty()) {
        fp = (fp + "00").substr(0, 2);
        fpv = stoll(fp);
    }
    return ipv * 100 + fpv;
}

static ll rateFor(const Person& p, ll D) {
    auto it = upper_bound(p.from.begin(), p.from.end(), D,
                          [](ll d, const RateEntry& r) { return d < r.date; });
    if (it == p.from.begin()) return p.base;
    return prev(it)->cents;
}

static string fmtCents(ll c) {
    ll ip = c / 100, fp = c % 100;
    string s = to_string(ip) + ".";
    if (fp < 10) s += '0';
    s += to_string(fp);
    return s;
}

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    ll roundN = 1;
    vector<ll> holidays;
    unordered_map<string, int> pidOf;
    vector<Person> people;
    vector<char> seenShift;
    vector<int> order;
    vector<RawShift> raws;

    auto getPid = [&](const string& nm) -> int {
        auto it = pidOf.find(nm);
        if (it != pidOf.end()) return it->second;
        int id = (int)people.size();
        Person p;
        p.name = nm;
        people.push_back(p);
        pidOf.emplace(nm, id);
        seenShift.push_back(0);
        return id;
    };

    // ---- Parse all input ----
    string line;
    while (getline(cin, line)) {
        istringstream iss(line);
        vector<string> t;
        string w;
        while (iss >> w) t.push_back(w);
        if (t.empty()) continue;
        const string kw = t[0];
        if (kw == "RATE" && t.size() >= 3) {
            int pid = getPid(t[1]);
            ll cents = parseCents(t[2]);
            if (t.size() >= 5 && t[3] == "FROM") {
                RateEntry re;
                re.date = parseDate(t[4]);
                re.idx = (int)people[pid].from.size();
                re.cents = cents;
                people[pid].from.push_back(re);
            } else {
                people[pid].base = cents;
            }
        } else if (kw == "HOLIDAY" && t.size() >= 2) {
            holidays.push_back(parseDate(t[1]));
        } else if (kw == "ROUND" && t.size() >= 2) {
            roundN = stoll(t[1]);
        } else if (kw == "SHIFT" && t.size() >= 5) {
            int pid = getPid(t[1]);
            if (!seenShift[pid]) {
                seenShift[pid] = 1;
                order.push_back(pid);
            }
            RawShift r;
            r.pid = pid;
            r.day = parseDate(t[2]);
            r.sTod = parseTod(t[3]);
            r.eTod = parseTod(t[4]);
            size_t i = 5;
            while (i < t.size()) {
                if (t[i] == "BREAK" && i + 1 < t.size()) {
                    r.brk += stoll(t[i + 1]);
                    i += 2;
                } else if (t[i] == "BREAKS" && i + 1 < t.size()) {
                    ll a = 0, b = 0, c = 0, d = 0;
                    sscanf(t[i + 1].c_str(), "%lld:%lld-%lld:%lld", &a, &b, &c, &d);
                    ll sa = a * 60 + b;
                    ll sb = c * 60 + d;
                    if (sb <= sa) sb += DAY;
                    r.ranges.push_back({sa, sb});
                    i += 2;
                } else {
                    i++;
                }
            }
            raws.push_back(std::move(r));
        }
    }

    sort(holidays.begin(), holidays.end());
    holidays.erase(unique(holidays.begin(), holidays.end()), holidays.end());

    // ---- Build shifts (apply ROUND; drop shifts with no time) ----
    vector<Shift> shifts;
    shifts.reserve(raws.size());
    for (auto& r : raws) {
        ll s0 = r.day * DAY + r.sTod;
        ll e0 = r.day * DAY + r.eTod;
        if (r.eTod <= r.sTod) e0 += DAY;
        ll s = (s0 + roundN - 1) / roundN * roundN;
        ll e = (e0 / roundN) * roundN;
        if (e <= s) continue;
        shifts.push_back(Shift{r.pid, s, e, r.brk, std::move(r.ranges)});
    }

    vector<vector<int>> byPerson(people.size());
    for (int i = 0; i < (int)shifts.size(); ++i) byPerson[shifts[i].pid].push_back(i);

    // ---- Compute per person ----
    vector<Result> results;
    for (int pid : order) {
        Person& P = people[pid];
        sort(P.from.begin(), P.from.end(), [](const RateEntry& a, const RateEntry& b) {
            return a.date != b.date ? a.date < b.date : a.idx < b.idx;
        });

        Result res;
        res.name = P.name;

        vector<int> vs = byPerson[pid];
        sort(vs.begin(), vs.end(), [&](int a, int b) {
            if (shifts[a].s != shifts[b].s) return shifts[a].s < shifts[b].s;
            return shifts[a].e < shifts[b].e;
        });

        // Join overlapping / touching shifts.
        vector<pair<ll, ll>> groups;
        vector<vector<int>> gmem;
        for (int si : vs) {
            const Shift& sh = shifts[si];
            if (groups.empty() || sh.s > groups.back().second) {
                groups.push_back({sh.s, sh.e});
                gmem.push_back(vector<int>{si});
            } else {
                groups.back().second = max(groups.back().second, sh.e);
                gmem.back().push_back(si);
            }
        }

        ll T = 0;  // sum over minutes of rateCents * (100 + supplement%)
        ll curWeek = LLONG_MIN, weekCnt = 0;
        DayInfo di;

        auto load = [&](ll D) {
            if (di.day == D) return;
            di.day = D;
            di.hol = binary_search(holidays.begin(), holidays.end(), D);
            ll wd = ((D + 4) % 7 + 7) % 7;  // 0 = Sunday (1970-01-01 was a Thursday)
            di.sunSupp = (wd == 0) && !di.hol;
            di.rate = rateFor(P, D);
        };

        // Supplement percent (rule 2, without overtime) of one minute.
        auto supOf = [&](ll absMin, ll gs) -> int {
            ll D = absMin / DAY;
            ll tod = absMin - D * DAY;
            load(D);
            int base = di.hol ? 125 : (di.sunSupp ? 50 : 0);
            int nt = 0;
            if (tod >= 1380) {
                nt = 25;
            } else if (tod < 240) {
                nt = (gs < D * DAY) ? 40 : 25;
            } else if (tod < 360) {
                nt = 25;
            }
            return base + nt;
        };

        for (size_t g = 0; g < groups.size(); ++g) {
            ll gs = groups[g].first, ge = groups[g].second;
            ll L = ge - gs;

            // Minutes removed by BREAKS ranges (clipped to own shift).
            vector<int> diff(static_cast<size_t>(L + 1), 0);
            ll k = 0;  // BREAK minutes
            for (int si : gmem[g]) {
                const Shift& sh = shifts[si];
                k += sh.brk;
                ll D0 = sh.s / DAY;
                for (const auto& rg : sh.ranges) {
                    for (ll dd = D0; dd <= D0 + 1; ++dd) {
                        ll l = max(dd * DAY + rg.first, sh.s);
                        ll r = min(dd * DAY + rg.second, sh.e);
                        if (l < r) {
                            diff[static_cast<size_t>(l - gs)]++;
                            diff[static_cast<size_t>(r - gs)]--;
                        }
                    }
                }
            }

            vector<int> avail;
            avail.reserve(static_cast<size_t>(L));
            {
                ll run = 0;
                for (ll i = 0; i < L; ++i) {
                    run += diff[static_cast<size_t>(i)];
                    if (run == 0) avail.push_back(static_cast<int>(i));
                }
            }
            ll A = (ll)avail.size();

            // Rule 1: BREAK minutes.
            ll r1 = min(k, A);
            ll w1 = A - r1;   // worked after ranges and BREAK
            ll bb = L - w1;   // minutes taken away so far

            // Rule 4: extra break minutes.
            ll x = 0;
            if (w1 > 540 && bb < 45) {
                x = max(min(45 - bb, w1 - 540), 30 - bb);
            } else if (w1 > 360 && w1 <= 540 && bb < 30) {
                x = min(30 - bb, w1 - 360);
            }
            if (x > 0) x = min(x, w1 - 360);

            ll rem = r1 + x;  // total minutes removed from avail (lowest supplement first)

            vector<int> sup(static_cast<size_t>(A));
            for (ll p = 0; p < A; ++p) sup[static_cast<size_t>(p)] = supOf(gs + avail[static_cast<size_t>(p)], gs);

            vector<int> ord(static_cast<size_t>(A));
            iota(ord.begin(), ord.end(), 0);
            sort(ord.begin(), ord.end(), [&](int p, int q) {
                if (sup[p] != sup[q]) return sup[p] < sup[q];
                return p > q;  // among equals, latest first
            });
            vector<char> removed(static_cast<size_t>(A), 0);
            for (ll t2 = 0; t2 < rem; ++t2) removed[ord[static_cast<size_t>(t2)]] = 1;

            // Worked minutes in time order.
            ll pos = 0;
            for (ll p = 0; p < A; ++p) {
                if (removed[static_cast<size_t>(p)]) continue;
                ++pos;
                ll sp = sup[static_cast<size_t>(p)];
                ll absMin = gs + avail[static_cast<size_t>(p)];
                ll D = absMin / DAY;
                ll tod = absMin - D * DAY;
                load(D);

                // Rule 3: shift overtime.
                ll shiftOT = pos > 600 ? 50 : (pos > 480 ? 25 : 0);

                // Rule 3: weekly overtime (Monday-Sunday weeks).
                ll wd = ((D + 4) % 7 + 7) % 7;
                ll mon = D - ((wd + 6) % 7);
                if (mon != curWeek) {
                    curWeek = mon;
                    weekCnt = 0;
                }
                weekCnt++;
                ll weekOT = (weekCnt > 2400 && shiftOT == 0) ? 25 : 0;

                ll ot = shiftOT ? shiftOT : weekOT;
                ll mult = 100 + sp + ot;
                T += di.rate * mult;

                res.minutes++;
                if (sp == 0 && ot == 0) res.regular++;
                if (tod >= 1380 || tod < 360) res.night++;
                if (di.sunSupp) res.sunday++;
                if (di.hol) res.holiday++;
                if (ot > 0) res.overtime++;
            }
        }

        res.payCents = (T + 3000) / 6000;  // round half up to cents
        results.push_back(res);
    }

    // ---- Output ----
    string out;
    ll totMin = 0, totPay = 0;
    for (const auto& r : results) {
        totMin += r.minutes;
        totPay += r.payCents;
        out += r.name + " " + to_string(r.minutes) + " " + to_string(r.regular) + " " +
               to_string(r.night) + " " + to_string(r.sunday) + " " + to_string(r.holiday) + " " +
               to_string(r.overtime) + " " + fmtCents(r.payCents) + "\n";
    }
    out += "TOTAL " + to_string(totMin) + " " + fmtCents(totPay) + "\n";
    cout << out;
    return 0;
}
