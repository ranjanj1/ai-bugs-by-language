// Quickest trips in a time-dependent road network.
//
// Each query is answered by a label-setting search. A label is a partial trip
// described by (arrival time at the current town, total toll, roads used).
// Labels are popped in lexicographic order of (arrival, toll, roads). A label
// is discarded when an already-settled label at the same town is at least as
// good in both toll and roads (it is then also at least as early, because
// waiting is free). The first label popped at the destination is the answer.
//
// Per edge, only the earliest possible arrival matters for a given label,
// since the toll and road count of an edge do not depend on departure time.
// Departure times that can be optimal are: the arrival time itself, and every
// window boundary (OPEN/SLOW start or end) falling within the next 1440 minutes.

#include <algorithm>
#include <cctype>
#include <climits>
#include <deque>
#include <functional>
#include <iostream>
#include <queue>
#include <string>
#include <utility>
#include <vector>
using namespace std;
typedef long long ll;

static const ll INF = LLONG_MAX / 4;

struct Arc {
    int from, to;
    ll minutes, toll, pct;
    bool hasOpen, hasSlow;
    int of, ot, sf, st;
};

// Time-of-day window [f, t); wraps over midnight when f > t. Requires f != t.
static inline bool inWin(ll tod, int f, int t) {
    if (f < t) return tod >= f && tod < t;
    return tod >= f || tod < t;
}

static inline ll slowTime(const Arc& e) {
    // ceil(minutes * (100 + pct) / 100); the factor is always positive here.
    return (e.minutes * (100 + e.pct) + 99) / 100;
}

// Smallest travel time the road can ever take.
static inline ll minTravel(const Arc& e) {
    ll m = e.minutes;
    if (e.hasSlow) m = min(m, slowTime(e));
    return m;
}

// Earliest arrival at the far end of arc e, over all departures t >= a.
static ll extArrival(const Arc& e, ll a) {
    ll r = a % 1440;
    ll best = INF;
    auto consider = [&](ll d) {  // candidate departure a + d
        ll tod = (r + d) % 1440;
        if (e.hasOpen && e.of != e.ot && !inWin(tod, e.of, e.ot)) return;
        ll trav = e.minutes;
        if (e.hasSlow && (e.sf == e.st || inWin(tod, e.sf, e.st))) trav = slowTime(e);
        best = min(best, a + d + trav);
    };
    auto off = [&](int x) -> ll { return ((x - r) % 1440 + 1440) % 1440; };
    consider(0);
    if (e.hasOpen && e.of != e.ot) {
        consider(off(e.of));
        consider(off(e.ot));
    }
    if (e.hasSlow && e.sf != e.st) {
        consider(off(e.sf));
        consider(off(e.st));
    }
    return best;
}

struct Label {
    ll a, c;
    int h, v;
};

struct LabelGreater {
    bool operator()(const Label& x, const Label& y) const {
        if (x.a != y.a) return x.a > y.a;
        if (x.c != y.c) return x.c > y.c;
        return x.h > y.h;
    }
};

static string solveQuery(int N, const vector<Arc>& arcs, const vector<vector<int>>& out,
                         const vector<vector<int>>& rev, int s, int d, ll start, ll budget,
                         ll maxr, const vector<char>& av) {
    bool hasK = maxr != -1, hasB = budget != -1;
    bool constrained = hasK || hasB;
    if (av[s] || av[d]) return "NO";
    if (s == d) return constrained ? to_string(start) + " 0 0" : to_string(start);

    using PLL = pair<ll, int>;

    ll Aup = INF;
    vector<ll> lbt;
    if (!constrained) {
        // Plain earliest arrival: this is the optimal arrival when nothing else is constrained.
        vector<ll> dist(N + 1, INF);
        priority_queue<PLL, vector<PLL>, greater<PLL>> pq;
        dist[s] = start;
        pq.push({start, s});
        while (!pq.empty()) {
            auto [du, u] = pq.top();
            pq.pop();
            if (du != dist[u]) continue;
            if (u == d) break;
            for (int id : out[u]) {
                const Arc& e = arcs[id];
                if (av[e.to]) continue;
                ll nd = extArrival(e, du);
                if (nd < dist[e.to]) {
                    dist[e.to] = nd;
                    pq.push({nd, e.to});
                }
            }
        }
        Aup = dist[d];
        if (Aup >= INF) return "NO";

        // Lower bound on remaining time from each town to d, ignoring windows and waiting.
        lbt.assign(N + 1, INF);
        priority_queue<PLL, vector<PLL>, greater<PLL>> rq;
        lbt[d] = 0;
        rq.push({0, d});
        while (!rq.empty()) {
            auto [du, u] = rq.top();
            rq.pop();
            if (du != lbt[u]) continue;
            for (int id : rev[u]) {
                const Arc& e = arcs[id];
                int w = e.from;
                if (av[w]) continue;
                ll nd = du + minTravel(e);
                if (nd < lbt[w]) {
                    lbt[w] = nd;
                    rq.push({nd, w});
                }
            }
        }
    }

    // Hop-count lower bound to d (only needed when roads are limited).
    vector<ll> hopd;
    if (hasK) {
        hopd.assign(N + 1, INF);
        deque<int> bq;
        hopd[d] = 0;
        bq.push_back(d);
        while (!bq.empty()) {
            int u = bq.front();
            bq.pop_front();
            for (int id : rev[u]) {
                int w = arcs[id].from;
                if (av[w] || hopd[w] < INF) continue;
                hopd[w] = hopd[u] + 1;
                bq.push_back(w);
            }
        }
    }

    // Toll lower bound to d (only needed when budget is limited).
    vector<ll> tolld;
    if (hasB) {
        tolld.assign(N + 1, INF);
        priority_queue<PLL, vector<PLL>, greater<PLL>> tq;
        tolld[d] = 0;
        tq.push({0, d});
        while (!tq.empty()) {
            auto [du, u] = tq.top();
            tq.pop();
            if (du != tolld[u]) continue;
            for (int id : rev[u]) {
                const Arc& e = arcs[id];
                int w = e.from;
                if (av[w]) continue;
                ll nd = du + e.toll;
                if (nd < tolld[w]) {
                    tolld[w] = nd;
                    tq.push({nd, w});
                }
            }
        }
        if (tolld[s] >= INF) return "NO";
    }

    priority_queue<Label, vector<Label>, LabelGreater> pq;
    vector<vector<pair<ll, int>>> settled(N + 1);  // (toll, roads) of settled labels per town
    pq.push({start, 0, 0, s});
    bool found = false;
    Label ans{};
    while (!pq.empty()) {
        Label cur = pq.top();
        pq.pop();
        if (cur.v == d) {
            found = true;
            ans = cur;
            break;
        }
        auto& S = settled[cur.v];
        bool dominated = false;
        for (const auto& pr : S) {
            if (pr.first <= cur.c && pr.second <= cur.h) {
                dominated = true;
                break;
            }
        }
        if (dominated) continue;
        S.push_back({cur.c, cur.h});

        for (int id : out[cur.v]) {
            const Arc& e = arcs[id];
            int to = e.to;
            if (av[to]) continue;
            ll h2 = cur.h + 1;
            ll c2 = cur.c + e.toll;
            if (hasK) {
                if (h2 > maxr) continue;
                if (hopd[to] >= INF || h2 + hopd[to] > maxr) continue;
            }
            if (hasB) {
                if (c2 > budget) continue;
                if (tolld[to] >= INF || c2 + tolld[to] > budget) continue;
            }
            ll arr = extArrival(e, cur.a);
            if (!constrained) {
                if (arr > Aup) continue;
                if (lbt[to] >= INF || arr + lbt[to] > Aup) continue;
            }
            pq.push({arr, c2, (int)h2, to});
        }
    }

    if (!found) return "NO";
    if (!constrained) return to_string(ans.a);
    return to_string(ans.a) + " " + to_string(ans.c) + " " + to_string(ans.h);
}

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    vector<string> tok;
    string w;
    while (cin >> w) tok.push_back(w);
    size_t p = 0;
    auto readLL = [&]() -> ll { return stoll(tok[p++]); };
    auto isNum = [](const string& s) {
        return !s.empty() && (isdigit((unsigned char)s[0]) || s[0] == '-');
    };

    int N = (int)readLL();
    int M = (int)readLL();
    int Q = (int)readLL();

    vector<Arc> arcs;
    arcs.reserve(2 * (size_t)M);
    for (int i = 0; i < M; i++) {
        p++;  // 'R'
        int a = (int)readLL();
        int b = (int)readLL();
        ll mn = readLL();
        ll tl = readLL();
        Arc e{};
        e.minutes = mn;
        e.toll = tl;
        e.pct = 0;
        e.hasOpen = e.hasSlow = false;
        e.of = e.ot = e.sf = e.st = 0;
        bool oneway = false;
        while (p < tok.size()) {
            const string& k = tok[p];
            if (k == "OPEN") {
                p++;
                e.hasOpen = true;
                e.of = (int)readLL();
                e.ot = (int)readLL();
            } else if (k == "SLOW") {
                p++;
                e.hasSlow = true;
                e.sf = (int)readLL();
                e.st = (int)readLL();
                e.pct = readLL();
            } else if (k == "ONEWAY") {
                p++;
                oneway = true;
            } else {
                break;
            }
        }
        if (a == b) continue;  // a self-loop never helps: it only adds time, toll and roads
        Arc f = e;
        f.from = a;
        f.to = b;
        arcs.push_back(f);
        if (!oneway) {
            Arc g = e;
            g.from = b;
            g.to = a;
            arcs.push_back(g);
        }
    }

    vector<vector<int>> out(N + 1), rev(N + 1);
    for (int i = 0; i < (int)arcs.size(); i++) {
        out[arcs[i].from].push_back(i);
        rev[arcs[i].to].push_back(i);
    }

    string result;
    for (int qi = 0; qi < Q; qi++) {
        p++;  // 'Q'
        int s = (int)readLL();
        int d = (int)readLL();
        ll start = readLL();
        ll budget = readLL();
        ll maxr = readLL();
        vector<int> avoid;
        if (p < tok.size() && tok[p] == "AVOID") {
            p++;
            while (p < tok.size() && isNum(tok[p])) avoid.push_back(stoi(tok[p++]));
        }
        vector<char> av(N + 1, 0);
        for (int x : avoid)
            if (x >= 1 && x <= N) av[x] = 1;
        result += solveQuery(N, arcs, out, rev, s, d, start, budget, maxr, av);
        result += '\n';
    }
    cout << result;
    return 0;
}
