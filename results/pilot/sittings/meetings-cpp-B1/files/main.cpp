#include <algorithm>
#include <cstdio>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
using namespace std;
typedef long long ll;

static ll daysFromCivil(ll y, int m, int d) {
    y -= m <= 2;
    ll era = (y >= 0 ? y : y - 399) / 400;
    ll yoe = y - era * 400;
    ll doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    ll doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static void civilFromDays(ll z, int& y, int& m, int& d) {
    z += 719468;
    ll era = (z >= 0 ? z : z - 146096) / 146097;
    ll doe = z - era * 146097;
    ll yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    ll doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    ll mp = (5 * doy + 2) / 153;
    d = int(doy - (153 * mp + 2) / 5 + 1);
    m = int(mp < 10 ? mp + 3 : mp - 9);
    y = int(yoe + era * 400 + (m <= 2));
}
static int monthLen(int y, int m) {
    static const int L[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return L[m - 1];
}
// Monday = 0
static int dow(ll days) { return int(((days + 3) % 7 + 7) % 7); }

static int parseOff(const string& s) {
    size_t i = 0;
    int sg = 1;
    if (s[0] == '+' || s[0] == '-') { sg = s[0] == '-' ? -1 : 1; i = 1; }
    int h = 0, m = 0;
    sscanf(s.c_str() + i, "%d:%d", &h, &m);
    return sg * (h * 60 + m);
}
static ll parseDate(const string& s) {
    int y = 0, m = 0, d = 0;
    sscanf(s.c_str(), "%d-%d-%d", &y, &m, &d);
    return daysFromCivil(y, m, d);
}
static int parseTime(const string& s) {
    int h = 0, m = 0;
    sscanf(s.c_str(), "%d:%d", &h, &m);
    return h * 60 + m;
}
static ll parseInstant(const string& s) {
    return parseDate(s.substr(0, 10)) * 1440 + parseTime(s.substr(11));
}
static int parseDow(const string& s) {
    static const char* N[] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
    for (int i = 0; i < 7; i++) if (s == N[i]) return i;
    return 0;
}
// w-th weekday wd of the month; 0 if there is none
static int nthWeekday(int y, int m, int w, int wd) {
    int len = monthLen(y, m), d;
    if (w > 0) {
        int f = dow(daysFromCivil(y, m, 1));
        d = 1 + (wd - f + 7) % 7 + 7 * (w - 1);
    } else {
        int l = dow(daysFromCivil(y, m, len));
        d = len - (l - wd + 7) % 7 - 7 * (-w - 1);
    }
    return d >= 1 && d <= len ? d : 0;
}

struct Zone {
    bool fixed = true;
    int std_ = 0, dst = 0;
    vector<pair<ll, int>> tr;
    int offsetAt(ll u) const {
        if (fixed) return std_;
        auto it = upper_bound(tr.begin(), tr.end(), u,
                              [](ll v, const pair<ll, int>& p) { return v < p.first; });
        if (it == tr.begin()) return std_;
        return prev(it)->second;
    }
    ll toUtc(ll L) const {
        if (fixed) return L - std_;
        ll u = L - dst;
        if (offsetAt(u) == dst) return u;
        return L - std_;  // ordinary standard time, or skipped (moved by the gap)
    }
};
struct TransRule {
    int m, w, d, t;
    ll local(int y) const {
        int wd = (d + 6) % 7;
        int day = nthWeekday(y, m, w == 5 ? -1 : w, wd);
        return daysFromCivil(y, m, day) * 1440 + t;
    }
};
static TransRule parseTR(const string& s) {
    TransRule r{};
    int h = 0, mi = 0;
    sscanf(s.c_str(), "%d.%d.%d/%d:%d", &r.m, &r.w, &r.d, &h, &mi);
    r.t = h * 60 + mi;
    return r;
}
struct Meet {
    string id;
    int zone = 0;
    ll minutes = 0;
    vector<ll> starts;
};
static vector<string> split(const string& s, char c) {
    vector<string> r;
    string cur;
    stringstream ss(s);
    while (getline(ss, cur, c)) r.push_back(cur);
    return r;
}

static string out;
static void put2(int v) { out.push_back(char('0' + v / 10)); out.push_back(char('0' + v % 10)); }
static void putInstant(ll t) {
    ll d = t >= 0 ? t / 1440 : -((-t + 1439) / 1440);
    int r = int(t - d * 1440), y, m, dd;
    civilFromDays(d, y, m, dd);
    put2(y / 100); put2(y % 100);
    out.push_back('-'); put2(m); out.push_back('-'); put2(dd);
    out.push_back('T'); put2(r / 60); out.push_back(':'); put2(r % 60);
}
static void putOff(int o) {
    out.push_back(o < 0 ? '-' : '+');
    if (o < 0) o = -o;
    put2(o / 60); out.push_back(':'); put2(o % 60);
}
static void flushOut() { fwrite(out.data(), 1, out.size(), stdout); out.clear(); }

int main() {
    ios::sync_with_stdio(false);
    vector<Zone> zones;
    map<string, int> zid;
    vector<Meet> meets;
    const ll LIMIT = daysFromCivil(2061, 3, 1);
    string line;
    while (getline(cin, line)) {
        stringstream ss(line);
        vector<string> f;
        string tok;
        while (ss >> tok) f.push_back(tok);
        if (f.empty()) continue;
        if (f[0] == "FIXED") {
            Zone z;
            z.std_ = z.dst = parseOff(f[2]);
            zid[f[1]] = (int)zones.size();
            zones.push_back(z);
        } else if (f[0] == "ZONE") {
            Zone z;
            z.fixed = false;
            z.std_ = parseOff(f[2]);
            z.dst = parseOff(f[3]);
            TransRule a = parseTR(f[4]), b = parseTR(f[5]);
            for (int y = 1986; y <= 2064; y++) {
                z.tr.push_back({a.local(y) - z.std_, z.dst});
                z.tr.push_back({b.local(y) - z.dst, z.std_});
            }
            sort(z.tr.begin(), z.tr.end());
            zid[f[1]] = (int)zones.size();
            zones.push_back(z);
        } else if (f[0] == "MEET") {
            Meet M;
            M.id = f[1];
            M.zone = zid[f[2]];
            const Zone& Z = zones[M.zone];
            ll date = parseDate(f[3]);
            int time = parseTime(f[4]);
            M.minutes = stoll(f[5]);
            ll count = -1, until = LIMIT;
            vector<ll> ex;
            for (size_t i = 7; i + 1 < f.size(); i += 2) {
                if (f[i] == "COUNT") count = stoll(f[i + 1]);
                else if (f[i] == "UNTIL") until = min(until, parseDate(f[i + 1]));
                else if (f[i] == "EXCEPT")
                    for (auto& e : split(f[i + 1], ',')) ex.push_back(parseDate(e));
            }
            sort(ex.begin(), ex.end());
            ll used = 0;
            auto emit = [&](ll d) -> bool {  // false = stop
                if (d < date) return true;
                if (d > until) return false;
                if (count >= 0 && used >= count) return false;
                used++;
                if (!binary_search(ex.begin(), ex.end(), d))
                    M.starts.push_back(Z.toUtc(d * 1440 + time));
                return true;
            };
            vector<string> r = split(f[6], '/');
            ll k = stoll(r[1]);
            if (r[0] == "D") {
                for (ll d = date; emit(d); d += k) {}
            } else if (r[0] == "W") {
                int mask = 0;
                for (auto& s : split(r[2], ',')) mask |= 1 << parseDow(s);
                bool go = true;
                for (ll w = date - dow(date); go && w <= until; w += 7 * k)
                    for (int i = 0; i < 7 && go; i++)
                        if (mask >> i & 1) go = emit(w + i);
            } else {
                int y, m, dd;
                civilFromDays(date, y, m, dd);
                int n = 0, w = 0, wd = 0;
                if (r[0] == "M") n = stoi(r[2]);
                else {
                    w = stoi(r[2].substr(0, r[2].size() - 2));
                    wd = parseDow(r[2].substr(r[2].size() - 2));
                }
                bool go = true;
                for (ll mi = y * 12LL + m - 1; go && mi < 2062 * 12LL; mi += k) {
                    int yy = int(mi / 12), mm = int(mi % 12) + 1, day;
                    if (r[0] == "M") day = n <= monthLen(yy, mm) ? n : 0;
                    else day = nthWeekday(yy, mm, w, wd);
                    if (day) go = emit(daysFromCivil(yy, mm, day));
                }
            }
            sort(M.starts.begin(), M.starts.end());
            meets.push_back(std::move(M));
        } else if (f[0] == "RANGE" || f[0] == "CLASH") {
            ll from = parseInstant(f[1]), to = parseInstant(f[2]);
            auto each = [&](const Meet& M, auto&& fn) {
                auto lo = upper_bound(M.starts.begin(), M.starts.end(), from - M.minutes);
                auto hi = lower_bound(M.starts.begin(), M.starts.end(), to);
                for (; lo < hi; ++lo) fn(*lo);
            };
            if (f[0] == "RANGE") {
                vector<int> ord(meets.size());
                for (size_t i = 0; i < ord.size(); i++) ord[i] = (int)i;
                stable_sort(ord.begin(), ord.end(),
                            [&](int a, int b) { return meets[a].id < meets[b].id; });
                vector<pair<ll, int>> v;
                for (int i = 0; i < (int)ord.size(); i++)
                    each(meets[ord[i]], [&](ll s) { v.push_back({s, i}); });
                sort(v.begin(), v.end());
                if (v.empty()) out += "NONE\n";
                for (auto& p : v) {
                    const Meet& M = meets[ord[p.second]];
                    const Zone& Z = zones[M.zone];
                    ll s = p.first, e = s + M.minutes;
                    int os = Z.offsetAt(s), oe = Z.offsetAt(e);
                    out += M.id;
                    out += ' '; putInstant(s); out += 'Z';
                    out += ' '; putInstant(e); out += 'Z';
                    out += ' '; putInstant(s + os); putOff(os);
                    out += ' '; putInstant(e + oe); putOff(oe);
                    out += '\n';
                    if (out.size() > (1u << 20)) flushOut();
                }
            } else {
                vector<ll> S, E;
                for (auto& M : meets) each(M, [&](ll s) { S.push_back(s); E.push_back(s + M.minutes); });
                sort(S.begin(), S.end());
                sort(E.begin(), E.end());
                ll total = 0;
                size_t e = 0;
                for (size_t j = 0; j < S.size(); j++) {
                    while (e < E.size() && E[e] <= S[j]) e++;
                    total += (ll)j - (ll)e;
                }
                out += to_string(total);
                out += '\n';
            }
        }
    }
    flushOut();
}
