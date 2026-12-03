#include <algorithm>
#include <cstdio>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using ll = long long;

static const ll MPD = 1440;  // minutes per day

// ---------------------------------------------------------------------------
// Calendar helpers (proleptic Gregorian, days since 1970-01-01)
// ---------------------------------------------------------------------------

static ll floordiv(ll a, ll b) {
    ll q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
    return q;
}

static ll floormod(ll a, ll b) { return a - floordiv(a, b) * b; }

static ll daysFromCivil(ll y, ll m, ll d) {
    if (m <= 2) y -= 1;
    ll era = (y >= 0 ? y : y - 399) / 400;
    ll yoe = y - era * 400;
    ll doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    ll doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

struct Civil {
    ll y, m, d;
};

static Civil civilFromDays(ll z) {
    z += 719468;
    ll era = (z >= 0 ? z : z - 146096) / 146097;
    ll doe = z - era * 146097;
    ll yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    ll y = yoe + era * 400;
    ll doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    ll mp = (5 * doy + 2) / 153;
    ll d = doy - (153 * mp + 2) / 5 + 1;
    ll m = mp < 10 ? mp + 3 : mp - 9;
    return Civil{m <= 2 ? y + 1 : y, m, d};
}

// 0 = Sunday ... 6 = Saturday. 1970-01-01 was a Thursday (4).
static ll weekdaySun0(ll days) { return floormod(days + 4, 7); }

static ll daysInMonth(ll y, ll m) {
    static const int dim[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2) {
        bool leap = (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
        return leap ? 29 : 28;
    }
    return dim[m - 1];
}

// ---------------------------------------------------------------------------
// Formatting
// ---------------------------------------------------------------------------

// Minutes since epoch (naive) -> "YYYY-MM-DDTHH:MM"
static std::string fmtNaive(ll m) {
    ll days = floordiv(m, MPD);
    ll rem = m - days * MPD;
    Civil c = civilFromDays(days);
    char buf[64];
    snprintf(buf, sizeof buf, "%04lld-%02lld-%02lldT%02lld:%02lld", c.y, c.m, c.d, rem / 60, rem % 60);
    return buf;
}

// Offset minutes -> "+HH:MM" / "-HH:MM"
static std::string fmtOff(ll off) {
    char buf[16];
    ll a = off < 0 ? -off : off;
    snprintf(buf, sizeof buf, "%c%02lld:%02lld", off < 0 ? '-' : '+', a / 60, a % 60);
    return buf;
}

// ---------------------------------------------------------------------------
// Parsing helpers
// ---------------------------------------------------------------------------

static std::vector<std::string> splitStr(const std::string& s, char delim) {
    std::vector<std::string> r;
    std::string cur;
    for (char c : s) {
        if (c == delim) {
            r.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    r.push_back(cur);
    return r;
}

// "+05:30" / "-03:00" -> minutes
static ll parseOffset(const std::string& s) {
    ll sign = 1;
    size_t i = 0;
    if (!s.empty() && s[0] == '+') {
        i = 1;
    } else if (!s.empty() && s[0] == '-') {
        sign = -1;
        i = 1;
    }
    auto parts = splitStr(s.substr(i), ':');
    ll h = std::stoll(parts[0]);
    ll m = parts.size() > 1 ? std::stoll(parts[1]) : 0;
    return sign * (h * 60 + m);
}

// "HH:MM" -> minutes since midnight
static ll parseTime(const std::string& s) {
    auto parts = splitStr(s, ':');
    ll h = std::stoll(parts[0]);
    ll m = parts.size() > 1 ? std::stoll(parts[1]) : 0;
    return h * 60 + m;
}

// "YYYY-MM-DD" -> day number
static ll parseDate(const std::string& s) {
    auto p = splitStr(s, '-');
    return daysFromCivil(std::stoll(p[0]), std::stoll(p[1]), std::stoll(p[2]));
}

// "YYYY-MM-DDTHH:MM" -> UTC minutes
static ll parseDateTime(const std::string& s) {
    size_t t = s.find('T');
    return parseDate(s.substr(0, t)) * MPD + parseTime(s.substr(t + 1));
}

// "month.week.day/HH:MM"
struct Rule {
    ll month = 1, week = 1, wday = 0, minutes = 0;
};

static Rule parseRule(const std::string& s) {
    size_t sl = s.find('/');
    auto p = splitStr(s.substr(0, sl), '.');
    Rule r;
    r.month = std::stoll(p[0]);
    r.week = std::stoll(p[1]);
    r.wday = std::stoll(p[2]);
    r.minutes = parseTime(s.substr(sl + 1));
    return r;
}

static int dayCode(const std::string& s) {
    static const char* names[] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
    for (int i = 0; i < 7; ++i)
        if (s == names[i]) return i;
    return -1;
}

// ---------------------------------------------------------------------------
// Zones
// ---------------------------------------------------------------------------

struct Zone {
    bool fixed = false;
    ll stdOff = 0;  // for FIXED zones: the fixed offset
    ll dstOff = 0;
    Rule startR, endR;
};

// Day number of the transition rule in year y.
static ll ruleDay(ll y, const Rule& r) {
    if (r.week == 5) {
        ll ny = r.month == 12 ? y + 1 : y;
        ll nm = r.month == 12 ? 1 : r.month + 1;
        ll last = daysFromCivil(ny, nm, 1) - 1;
        return last - floormod(weekdaySun0(last) - r.wday, 7);
    }
    ll first = daysFromCivil(y, r.month, 1);
    return first + floormod(r.wday - weekdaySun0(first), 7) + 7 * (r.week - 1);
}

// Start of DST in UTC minutes (start rule is in standard local time).
static ll dstStartUtc(const Zone& z, ll y) {
    return ruleDay(y, z.startR) * MPD + z.startR.minutes - z.stdOff;
}

// End of DST in UTC minutes (end rule is in daylight local time).
static ll dstEndUtc(const Zone& z, ll y) {
    return ruleDay(y, z.endR) * MPD + z.endR.minutes - z.dstOff;
}

// Is daylight time in force at UTC instant t (minutes)?
static bool isDstAt(const Zone& z, ll t) {
    ll y = civilFromDays(floordiv(t, MPD)).y;
    bool found = false, st = false;
    ll best = 0;
    // The most recent transition at or before t decides the state.
    for (ll yy = y - 2; yy <= y + 2; ++yy) {
        ll s = dstStartUtc(z, yy);
        ll e = dstEndUtc(z, yy);
        if (s <= t && (!found || s > best)) {
            found = true;
            best = s;
            st = true;
        }
        if (e <= t && (!found || e > best)) {
            found = true;
            best = e;
            st = false;
        }
    }
    return st;
}

static ll offsetAt(const Zone& z, ll t) {
    if (z.fixed) return z.stdOff;
    return isDstAt(z, t) ? z.dstOff : z.stdOff;
}

// Local wall-clock minutes (naive) -> UTC minutes.
// Ambiguous (repeated) times take the first (daylight) instance.
// Skipped (gap) times use the standard offset, which shifts them later
// by the length of the gap.
static ll localToUtc(const Zone& z, ll L) {
    if (z.fixed) return L - z.stdOff;
    ll tDst = L - z.dstOff;
    if (isDstAt(z, tDst)) return tDst;
    return L - z.stdOff;
}

// ---------------------------------------------------------------------------
// Meetings
// ---------------------------------------------------------------------------

struct Meeting {
    std::string id, zone;
    ll startDay = 0, startMin = 0, dur = 0;
    char kind = 'D';
    ll k = 1;
    ll n = 0;          // M: day of month; N: occurrence number w
    int wd = 0;        // N: weekday (0 = Sunday)
    unsigned wmask = 0;  // W: bitmask of weekdays (bit 0 = Sunday)
    ll startYM = 0;    // year*12 + (month-1) of the start date
    bool hasCount = false;
    ll count = 0;
    bool hasUntil = false;
    ll untilDay = 0;
    std::set<ll> except;
};

// Does the candidate day D (D >= startDay) fit the meeting's rule?
static bool matches(const Meeting& M, ll D) {
    switch (M.kind) {
        case 'D':
            return (D - M.startDay) % M.k == 0;
        case 'W': {
            ll wdSun = weekdaySun0(D);
            ll monIdxD = floormod(wdSun + 6, 7);  // Monday = 0
            ll weekStartD = D - monIdxD;
            ll monIdxS = floormod(weekdaySun0(M.startDay) + 6, 7);
            ll weekStartS = M.startDay - monIdxS;
            ll wi = (weekStartD - weekStartS) / 7;
            return wi % M.k == 0 && ((M.wmask >> wdSun) & 1u);
        }
        case 'M':
        case 'N': {
            Civil c = civilFromDays(D);
            ll mi = c.y * 12 + (c.m - 1) - M.startYM;
            if (mi < 0 || mi % M.k != 0) return false;
            if (M.kind == 'M') return c.d == M.n;
            if (weekdaySun0(D) != M.wd) return false;
            if (M.n > 0) return (c.d - 1) / 7 + 1 == M.n;
            ll dim = daysInMonth(c.y, c.m);
            return (dim - c.d) / 7 + 1 == -M.n;
        }
        default:
            return false;
    }
}

struct Occ {
    ll s;   // start, UTC minutes
    ll e;   // end, UTC minutes (exclusive)
    int mi;  // meeting index
    const Zone* z;
};

// Collects the occurrences of meeting M that cover at least one minute of [from, to).
static void collect(const Meeting& M, const Zone& Z, int mi, ll from, ll to, std::vector<Occ>& out) {
    ll count = 0;  // number of candidate occurrences seen so far (COUNT counter)
    for (ll D = M.startDay;; ++D) {
        if (M.hasCount && count >= M.count) break;
        ll L = D * MPD + M.startMin;  // naive local start
        // Every later candidate starts at or after 'to' even allowing for offsets up to a day.
        if (L - 2 * MPD >= to) break;
        // Adjusted local start date is never before D, so later candidates fail UNTIL too.
        if (M.hasUntil && D > M.untilDay) break;
        if (!matches(M, D)) continue;
        ++count;
        // Cannot overlap the range: its end is before 'from'.
        if (L + 2 * MPD + M.dur <= from) continue;
        ll S = localToUtc(Z, L);
        ll E = S + M.dur;
        ll localDay = floordiv(S + offsetAt(Z, S), MPD);
        if (M.hasUntil && localDay > M.untilDay) continue;
        if (M.except.count(localDay)) continue;
        if (S < to && from < E) out.push_back(Occ{S, E, mi, &Z});
    }
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

int main() {
    std::ios::sync_with_stdio(false);

    std::map<std::string, Zone> zones;
    std::vector<Meeting> meetings;
    std::string out;
    std::string line;

    while (std::getline(std::cin, line)) {
        std::istringstream iss(line);
        std::vector<std::string> tok;
        std::string t;
        while (iss >> t) tok.push_back(t);
        if (tok.empty()) continue;
        const std::string& cmd = tok[0];

        if (cmd == "FIXED" && tok.size() >= 3) {
            Zone z;
            z.fixed = true;
            z.stdOff = parseOffset(tok[2]);
            zones[tok[1]] = z;
        } else if (cmd == "ZONE" && tok.size() >= 6) {
            Zone z;
            z.stdOff = parseOffset(tok[2]);
            z.dstOff = parseOffset(tok[3]);
            z.startR = parseRule(tok[4]);
            z.endR = parseRule(tok[5]);
            zones[tok[1]] = z;
        } else if (cmd == "MEET" && tok.size() >= 7) {
            Meeting M;
            M.id = tok[1];
            M.zone = tok[2];
            M.startDay = parseDate(tok[3]);
            M.startMin = parseTime(tok[4]);
            M.dur = std::stoll(tok[5]);

            const std::string& rs = tok[6];
            M.kind = rs[0];
            auto p = splitStr(rs, '/');
            M.k = std::stoll(p[1]);
            if (M.kind == 'W') {
                for (const std::string& code : splitStr(p[2], ',')) {
                    int c = dayCode(code);
                    if (c >= 0) M.wmask |= 1u << c;
                }
            } else if (M.kind == 'M') {
                M.n = std::stoll(p[2]);
            } else if (M.kind == 'N') {
                const std::string& c = p[2];
                M.wd = dayCode(c.substr(c.size() - 2));
                M.n = std::stoll(c.substr(0, c.size() - 2));
            }
            Civil sc = civilFromDays(M.startDay);
            M.startYM = sc.y * 12 + (sc.m - 1);

            size_t i = 7;
            while (i < tok.size()) {
                if (tok[i] == "COUNT" && i + 1 < tok.size()) {
                    M.hasCount = true;
                    M.count = std::stoll(tok[i + 1]);
                    i += 2;
                } else if (tok[i] == "UNTIL" && i + 1 < tok.size()) {
                    M.hasUntil = true;
                    M.untilDay = parseDate(tok[i + 1]);
                    i += 2;
                } else if (tok[i] == "EXCEPT" && i + 1 < tok.size()) {
                    for (const std::string& d : splitStr(tok[i + 1], ',')) {
                        if (!d.empty()) M.except.insert(parseDate(d));
                    }
                    i += 2;
                } else {
                    ++i;
                }
            }
            meetings.push_back(M);
        } else if (cmd == "RANGE" && tok.size() >= 3) {
            ll from = parseDateTime(tok[1]);
            ll to = parseDateTime(tok[2]);

            std::vector<Occ> occ;
            for (size_t i = 0; i < meetings.size(); ++i) {
                auto it = zones.find(meetings[i].zone);
                if (it == zones.end()) continue;
                collect(meetings[i], it->second, static_cast<int>(i), from, to, occ);
            }
            std::stable_sort(occ.begin(), occ.end(), [&](const Occ& a, const Occ& b) {
                if (a.s != b.s) return a.s < b.s;
                return meetings[a.mi].id < meetings[b.mi].id;
            });

            if (occ.empty()) out += "NONE\n";
            for (const Occ& o : occ) {
                const Meeting& M = meetings[o.mi];
                ll oS = offsetAt(*o.z, o.s);
                ll oE = offsetAt(*o.z, o.e);
                out += M.id;
                out += ' ';
                out += fmtNaive(o.s) + "Z ";
                out += fmtNaive(o.e) + "Z ";
                out += fmtNaive(o.s + oS) + fmtOff(oS) + " ";
                out += fmtNaive(o.e + oE) + fmtOff(oE) + "\n";
            }
        } else if (cmd == "CLASH" && tok.size() >= 3) {
            ll from = parseDateTime(tok[1]);
            ll to = parseDateTime(tok[2]);

            std::vector<Occ> occ;
            for (size_t i = 0; i < meetings.size(); ++i) {
                auto it = zones.find(meetings[i].zone);
                if (it == zones.end()) continue;
                collect(meetings[i], it->second, static_cast<int>(i), from, to, occ);
            }
            std::sort(occ.begin(), occ.end(), [](const Occ& a, const Occ& b) { return a.s < b.s; });

            // Count pairs (i before j by start) with E_i > S_j.
            std::vector<ll> Es;
            Es.reserve(occ.size());
            for (const Occ& o : occ) Es.push_back(o.e);
            std::sort(Es.begin(), Es.end());
            Es.erase(std::unique(Es.begin(), Es.end()), Es.end());

            size_t n = Es.size();
            std::vector<ll> bit(n + 1, 0);
            auto add = [&](size_t idx) {
                for (size_t i = idx + 1; i <= n; i += i & (~i + 1)) bit[i] += 1;
            };
            auto query = [&](size_t cnt) {  // number inserted with index < cnt
                ll s = 0;
                for (size_t i = cnt; i > 0; i -= i & (~i + 1)) s += bit[i];
                return s;
            };

            ll total = 0, ans = 0;
            for (const Occ& o : occ) {
                size_t pos = static_cast<size_t>(std::upper_bound(Es.begin(), Es.end(), o.s) - Es.begin());
                ans += total - query(pos);
                size_t idx = static_cast<size_t>(std::lower_bound(Es.begin(), Es.end(), o.e) - Es.begin());
                add(idx);
                total += 1;
            }
            out += std::to_string(ans) + "\n";
        }
    }

    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
