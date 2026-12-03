#include <algorithm>
#include <cctype>
#include <climits>
#include <functional>
#include <iostream>
#include <queue>
#include <string>
#include <utility>
#include <vector>

using namespace std;
typedef long long ll;

static const ll DAY = 1440;
static const ll INF = LLONG_MAX / 4;

// A piece of one day (time of day in [l, r)) where the road is open,
// with a constant travel time tau when departing in that piece.
struct Piece {
    int l, r;
    ll tau;
};

struct Arc {
    int to;
    ll toll;
    int pb, pe;  // range into PC
};

struct Label {
    int v;
    ll A, c;
    int h;
};

struct Entry {
    ll A, c;
    int h;
};

static vector<Piece> PC;

// Is time-of-day t inside [f, to) with the wrap-around / equal rules?
static bool inWin(ll t, ll f, ll to) {
    if (f == to) return true;
    if (f < to) return f <= t && t < to;
    return t >= f || t < to;
}

// Earliest arrival at the head of arc e when we are at the tail at time A
// (we may wait at the tail for free).
static ll arrive(const Arc& e, ll A) {
    ll a = A % DAY;
    ll base = A - a;
    ll best = INF;
    for (int j = e.pb; j < e.pe; ++j) {
        const Piece& p = PC[j];
        ll cand;
        if (p.r > a) {
            cand = max(base + p.l, A) + p.tau;
        } else {
            cand = base + DAY + p.l + p.tau;
        }
        if (cand < best) best = cand;
    }
    return best;
}

static vector<string> splitTokens(const string& line) {
    vector<string> out;
    string cur;
    for (char ch : line) {
        if (isspace((unsigned char)ch)) {
            if (!cur.empty()) {
                out.push_back(cur);
                cur.clear();
            }
        } else {
            cur.push_back(ch);
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

static void addRoad(const vector<string>& t, vector<vector<Arc>>& adj) {
    int a = stoi(t[1]);
    int b = stoi(t[2]);
    ll minutes = stoll(t[3]);
    ll toll = stoll(t[4]);

    bool hasOpen = false, hasSlow = false, oneway = false;
    ll of = 0, ot = 0, sf = 0, st = 0, sp = 0;
    size_t i = 5;
    while (i < t.size()) {
        if (t[i] == "OPEN" && i + 2 < t.size()) {
            hasOpen = true;
            of = stoll(t[i + 1]) % DAY;
            ot = stoll(t[i + 2]) % DAY;
            i += 3;
        } else if (t[i] == "SLOW" && i + 3 < t.size()) {
            hasSlow = true;
            sf = stoll(t[i + 1]) % DAY;
            st = stoll(t[i + 2]) % DAY;
            sp = stoll(t[i + 3]);
            i += 4;
        } else if (t[i] == "ONEWAY") {
            oneway = true;
            i += 1;
        } else {
            i += 1;
        }
    }

    // Breakpoints of the day where open / slow status may change.
    vector<ll> bp = {0, DAY};
    if (hasOpen) {
        bp.push_back(of);
        bp.push_back(ot);
    }
    if (hasSlow) {
        bp.push_back(sf);
        bp.push_back(st);
    }
    sort(bp.begin(), bp.end());
    bp.erase(unique(bp.begin(), bp.end()), bp.end());

    int pb = (int)PC.size();
    for (size_t k = 0; k + 1 < bp.size(); ++k) {
        ll l = bp[k], r = bp[k + 1];
        if (l >= r) continue;
        bool open = !hasOpen || inWin(l, of, ot);
        if (!open) continue;
        bool slow = hasSlow && inWin(l, sf, st);
        ll tau = slow ? (minutes * (100 + sp) + 99) / 100 : minutes;
        PC.push_back(Piece{(int)l, (int)r, tau});
    }
    int pe = (int)PC.size();
    if (pe == pb) return;

    adj[a].push_back(Arc{b, toll, pb, pe});
    if (!oneway) adj[b].push_back(Arc{a, toll, pb, pe});
}

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    vector<vector<string>> rows;
    string line;
    while (getline(cin, line)) {
        vector<string> t = splitTokens(line);
        if (!t.empty()) rows.push_back(std::move(t));
    }
    if (rows.empty()) return 0;

    int N = stoi(rows[0][0]);

    vector<vector<Arc>> adj(N + 1);
    vector<vector<string>> questions;
    for (size_t idx = 1; idx < rows.size(); ++idx) {
        const vector<string>& t = rows[idx];
        char kind = (char)toupper((unsigned char)t[0][0]);
        if (kind == 'R') {
            addRoad(t, adj);
        } else if (kind == 'Q') {
            questions.push_back(t);
        }
    }

    vector<char> avoid(N + 1, 0);
    vector<vector<Entry>> arch(N + 1);
    vector<int> touched;
    string out;

    for (const vector<string>& t : questions) {
        int s = stoi(t[1]);
        int d = stoi(t[2]);
        ll start = stoll(t[3]);
        ll budget = stoll(t[4]);
        ll maxrL = stoll(t[5]);

        vector<int> avoided;
        for (size_t i = 6; i < t.size(); ++i) {
            if (t[i] == "AVOID") continue;
            int x = stoi(t[i]);
            if (x >= 1 && x <= N) {
                avoid[x] = 1;
                avoided.push_back(x);
            }
        }

        bool onlyArrival = (budget == -1 && maxrL == -1);
        string res;

        if (avoid[s] || avoid[d]) {
            res = "NO";
        } else if (onlyArrival) {
            // Plain earliest arrival (waiting allowed, no limits).
            vector<ll> dist(N + 1, INF);
            priority_queue<pair<ll, int>, vector<pair<ll, int>>, greater<pair<ll, int>>> pq;
            dist[s] = start;
            pq.push({start, s});
            while (!pq.empty()) {
                pair<ll, int> top = pq.top();
                pq.pop();
                ll A = top.first;
                int v = top.second;
                if (A != dist[v]) continue;
                if (v == d) break;
                for (const Arc& e : adj[v]) {
                    if (avoid[e.to]) continue;
                    ll nA = arrive(e, A);
                    if (nA < dist[e.to]) {
                        dist[e.to] = nA;
                        pq.push({nA, e.to});
                    }
                }
            }
            res = (dist[d] < INF) ? to_string(dist[d]) : string("NO");
        } else {
            // Hop-limited search with labels (arrival, toll, roads).
            // Labels are processed in nondecreasing hop order (FIFO queue),
            // and a label is discarded if some archived label at the same
            // town has arrival <= and toll <= (it then also has <= roads).
            int K = (maxrL > 0) ? (int)maxrL : 10;
            vector<Label> q;
            q.reserve(1024);
            arch[s].push_back(Entry{start, 0, 0});
            touched.push_back(s);
            q.push_back(Label{s, start, 0, 0});

            for (size_t qi = 0; qi < q.size(); ++qi) {
                Label L = q[qi];
                if (L.h >= K) continue;
                for (const Arc& e : adj[L.v]) {
                    if (avoid[e.to]) continue;
                    ll nc = L.c + e.toll;
                    if (budget != -1 && nc > budget) continue;
                    ll nA = arrive(e, L.A);
                    vector<Entry>& ar = arch[e.to];
                    bool dom = false;
                    for (const Entry& x : ar) {
                        if (x.A <= nA && x.c <= nc) {
                            dom = true;
                            break;
                        }
                    }
                    if (dom) continue;
                    if (ar.empty()) touched.push_back(e.to);
                    ar.push_back(Entry{nA, nc, L.h + 1});
                    q.push_back(Label{e.to, nA, nc, L.h + 1});
                }
            }

            bool found = false;
            ll bA = 0, bc = 0;
            int bh = 0;
            for (const Entry& x : arch[d]) {
                bool better = !found || x.A < bA ||
                              (x.A == bA && (x.c < bc || (x.c == bc && x.h < bh)));
                if (better) {
                    found = true;
                    bA = x.A;
                    bc = x.c;
                    bh = x.h;
                }
            }
            if (!found) {
                res = "NO";
            } else {
                res = to_string(bA) + " " + to_string(bc) + " " + to_string(bh);
            }

            for (int v : touched) arch[v].clear();
            touched.clear();
        }

        out += res;
        out += '\n';
        for (int x : avoided) avoid[x] = 0;
    }

    cout << out;
    return 0;
}
