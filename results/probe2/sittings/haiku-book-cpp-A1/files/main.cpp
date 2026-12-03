#include <algorithm>
#include <climits>
#include <iostream>
#include <iterator>
#include <list>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

using namespace std;
using ll = long long;

enum : int { LIM = 0, MKT = 1, IOC = 2, FOK = 3, POST = 4, ICE = 5 };

struct Cmd {
    int kind = 0;  // 0 NEW, 1 CXL, 2 MOD, 3 TOP
    ll id = 0;
    int trader = 0;
    int side = 0;  // 0 = bid (B), 1 = ask (S)
    int type = 0;
    ll price = 0;
    ll qty = 0;
    ll peak = 0;
    int n = 0;
};

struct Order {
    ll id = 0;
    int trader = 0;
    int side = 0;
    int type = 0;
    ll price = 0;
    ll rem = 0;    // total remaining (shown + hidden)
    ll shown = 0;  // currently shown quantity
    ll peak = 0;
    list<int>::iterator it;  // position in its level's queue
};

struct Level {
    ll price = 0;
    ll shown = 0;  // sum of shown quantity at this level
    int count = 0; // number of orders at this level
    list<int> q;   // slots of orders, front = first in queue
};

// ---------- dynamic segment tree of sums over compressed price indices ----------
static vector<ll> segSum(1, 0);
static vector<int> segL(1, 0);
static vector<int> segR(1, 0);

static int segNew() {
    segSum.push_back(0);
    segL.push_back(0);
    segR.push_back(0);
    return (int)segSum.size() - 1;
}

static int segUpd(int node, int l, int r, int pos, ll d) {
    if (node == 0) node = segNew();
    segSum[node] += d;
    if (l == r) return node;
    int m = l + (r - l) / 2;
    if (pos <= m) {
        int c = segUpd(segL[node], l, m, pos, d);
        segL[node] = c;
    } else {
        int c = segUpd(segR[node], m + 1, r, pos, d);
        segR[node] = c;
    }
    return node;
}

static ll segQuery(int node, int l, int r, int ql, int qr) {
    if (node == 0 || ql > qr || qr < l || r < ql) return 0;
    if (ql <= l && r <= qr) return segSum[node];
    int m = l + (r - l) / 2;
    ll a = segQuery(segL[node], l, m, ql, qr);
    ll b = segQuery(segR[node], m + 1, r, ql, qr);
    return a + b;
}

// ---------- global state ----------
static vector<ll> prices;          // sorted unique prices of all NEW/MOD commands
static int P = 1;                  // number of compressed prices (>= 1)
static vector<int> gRoot(2, 0);    // per side: total remaining by price
static vector<int> tRoot;          // per (trader, side): total remaining by price
static vector<Order> ords;         // every order record ever created
static unordered_map<ll, int> restMap;  // id -> slot, only for resting orders
static map<ll, Level> books[2];    // 0 = bid, 1 = ask; keyed by price
static string out;

static int pidx(ll price) {
    return (int)(lower_bound(prices.begin(), prices.end(), price) - prices.begin());
}

// Adds delta to the total remaining of (side, trader) at price.
static void addSum(int side, int trader, ll price, ll delta) {
    if (delta == 0) return;
    int idx = pidx(price);
    gRoot[side] = segUpd(gRoot[side], 0, P - 1, idx, delta);
    int ti = trader * 2 + side;
    tRoot[ti] = segUpd(tRoot[ti], 0, P - 1, idx, delta);
}

// Best level on a side: bids -> highest price, asks -> lowest price.
static Level* bestLevel(int side) {
    auto& m = books[side];
    if (m.empty()) return nullptr;
    if (side == 0) return &prev(m.end())->second;
    return &m.begin()->second;
}

// Removes a resting order from the book (level, queue, sums, id map).
static void removeFromBook(int slot) {
    Order& o = ords[slot];
    addSum(o.side, o.trader, o.price, -o.rem);
    auto& m = books[o.side];
    auto itL = m.find(o.price);
    Level& L = itL->second;
    L.shown -= o.shown;
    L.count--;
    L.q.erase(o.it);
    if (L.count == 0) m.erase(itL);
    restMap.erase(o.id);
}

// Puts an order at the back of the queue at its price.
static void restOrder(ll id, int trader, int side, int type, ll price, ll rem, ll peak) {
    Order o;
    o.id = id;
    o.trader = trader;
    o.side = side;
    o.type = type;
    o.price = price;
    o.rem = rem;
    o.shown = (type == ICE) ? min(peak, rem) : rem;
    o.peak = peak;
    Level& L = books[side][price];
    L.price = price;
    ords.push_back(o);
    int slot = (int)ords.size() - 1;
    L.q.push_back(slot);
    ords[slot].it = prev(L.q.end());
    L.shown += ords[slot].shown;
    L.count++;
    restMap[id] = slot;
    addSum(side, trader, price, rem);
}

// FOK feasibility: opposite-side quantity at acceptable prices, excluding own orders.
static bool fokOK(int s, int t, ll lim, ll qty) {
    int os = 1 - s;
    ll avail = 0;
    if (s == 0) {
        // buy: asks with price <= lim
        int ub = (int)(upper_bound(prices.begin(), prices.end(), lim) - prices.begin());
        if (ub == 0) return false;
        avail = segQuery(gRoot[os], 0, P - 1, 0, ub - 1) -
                segQuery(tRoot[t * 2 + os], 0, P - 1, 0, ub - 1);
    } else {
        // sell: bids with price >= lim
        int lb = pidx(lim);
        avail = segQuery(gRoot[os], 0, P - 1, lb, P - 1) -
                segQuery(tRoot[t * 2 + os], 0, P - 1, lb, P - 1);
    }
    return avail >= qty;
}

// Matches an incoming order (own side s, trader t) against the opposite side.
// Returns the remaining unmatched quantity.
static ll matchLoop(ll id, int t, int s, ll lim, ll rem) {
    int os = 1 - s;
    while (rem > 0) {
        Level* L = bestLevel(os);
        if (!L) break;
        bool cross = (s == 0) ? (L->price <= lim) : (L->price >= lim);
        if (!cross) break;
        int slot = L->q.front();
        Order& r = ords[slot];
        if (r.trader == t) {
            out += "X " + to_string(r.id) + " " + to_string(r.rem) + "\n";
            removeFromBook(slot);
            continue;
        }
        ll q = min(rem, r.shown);
        out += "T " + to_string(id) + " " + to_string(r.id) + " " +
               to_string(r.price) + " " + to_string(q) + "\n";
        rem -= q;
        r.rem -= q;
        r.shown -= q;
        L->shown -= q;
        addSum(os, r.trader, r.price, -q);
        if (r.shown == 0) {
            if (r.rem > 0) {
                // reshow next part and move to back of the queue
                ll ns = min(r.peak, r.rem);
                r.shown = ns;
                L->shown += ns;
                L->q.splice(L->q.end(), L->q, r.it);
            } else {
                removeFromBook(slot);
            }
        }
    }
    return rem;
}

// Processes an incoming order (NEW, or MOD that loses its place).
static void incoming(ll id, int t, int s, int type, ll price, ll qty, ll peak) {
    ll lim = (type == MKT) ? ((s == 0) ? LLONG_MAX : 0LL) : price;

    if (type == FOK) {
        if (!fokOK(s, t, lim, qty)) {
            out += "K " + to_string(id) + "\n";
            return;
        }
    }
    if (type == POST) {
        Level* L = bestLevel(1 - s);
        if (L && ((s == 0) ? (L->price <= lim) : (L->price >= lim))) {
            out += "K " + to_string(id) + "\n";
            return;
        }
    }

    ll rem = matchLoop(id, t, s, lim, qty);
    if (rem == 0) return;

    if (type == LIM || type == POST || type == ICE) {
        restOrder(id, t, s, type, price, rem, peak);
        out += "R " + to_string(id) + " " + to_string(rem) + "\n";
    } else {
        // MKT, IOC (FOK cannot reach here with rem > 0)
        out += "D " + to_string(id) + " " + to_string(rem) + "\n";
    }
}

static void printTop(int n) {
    out += "TOP";
    int k = 0;
    for (auto it = books[0].rbegin(); it != books[0].rend() && k < n; ++it, ++k) {
        const Level& L = it->second;
        out += ' ';
        out += to_string(L.price);
        out += ':';
        out += to_string(L.shown);
        out += ':';
        out += to_string(L.count);
    }
    out += " |";
    k = 0;
    for (auto it = books[1].begin(); it != books[1].end() && k < n; ++it, ++k) {
        const Level& L = it->second;
        out += ' ';
        out += to_string(L.price);
        out += ':';
        out += to_string(L.shown);
        out += ':';
        out += to_string(L.count);
    }
    out += '\n';
}

static int typeOf(const string& ty) {
    if (ty == "MKT") return MKT;
    if (ty == "IOC") return IOC;
    if (ty == "FOK") return FOK;
    if (ty == "POST") return POST;
    if (ty == "ICE") return ICE;
    return LIM;
}

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    int N = 0;
    if (!(cin >> N)) return 0;

    // ---- read all commands ----
    vector<Cmd> cmds;
    cmds.reserve(N > 0 ? N : 0);
    unordered_map<string, int> traderIds;

    for (int i = 0; i < N; i++) {
        string kw;
        if (!(cin >> kw)) break;
        Cmd c;
        if (kw == "NEW") {
            c.kind = 0;
            string tr, sd, ty;
            cin >> c.id >> tr >> sd >> ty >> c.price >> c.qty;
            auto f = traderIds.find(tr);
            if (f == traderIds.end()) {
                c.trader = (int)traderIds.size();
                traderIds.emplace(tr, c.trader);
            } else {
                c.trader = f->second;
            }
            c.side = (sd == "B") ? 0 : 1;
            c.type = typeOf(ty);
            if (c.type == ICE) cin >> c.peak;
        } else if (kw == "CXL") {
            c.kind = 1;
            cin >> c.id;
        } else if (kw == "MOD") {
            c.kind = 2;
            cin >> c.id >> c.price >> c.qty;
        } else if (kw == "TOP") {
            c.kind = 3;
            cin >> c.n;
        } else {
            continue;
        }
        cmds.push_back(c);
    }

    // ---- compress prices ----
    for (const Cmd& c : cmds) {
        if (c.kind == 0 && c.type != MKT) prices.push_back(c.price);
        else if (c.kind == 2) prices.push_back(c.price);
    }
    sort(prices.begin(), prices.end());
    prices.erase(unique(prices.begin(), prices.end()), prices.end());
    P = max(1, (int)prices.size());
    tRoot.assign(2 * traderIds.size() + 2, 0);

    // ---- process ----
    for (const Cmd& c : cmds) {
        if (c.kind == 0) {
            if (restMap.count(c.id)) {
                out += "E " + to_string(c.id) + "\n";
            } else {
                incoming(c.id, c.trader, c.side, c.type, c.price, c.qty, c.peak);
            }
        } else if (c.kind == 1) {
            auto it = restMap.find(c.id);
            if (it == restMap.end()) {
                out += "E " + to_string(c.id) + "\n";
            } else {
                int slot = it->second;
                out += "C " + to_string(c.id) + " " + to_string(ords[slot].rem) + "\n";
                removeFromBook(slot);
            }
        } else if (c.kind == 2) {
            auto it = restMap.find(c.id);
            if (it == restMap.end()) {
                out += "E " + to_string(c.id) + "\n";
            } else {
                int slot = it->second;
                Order& o = ords[slot];
                if (o.price == c.price && c.qty <= o.rem) {
                    // keeps its place: hidden reduced first, then shown
                    ll newRem = c.qty;
                    ll newShown = min(o.shown, newRem);
                    addSum(o.side, o.trader, o.price, newRem - o.rem);
                    books[o.side].find(o.price)->second.shown += newShown - o.shown;
                    o.shown = newShown;
                    o.rem = newRem;
                    out += "M " + to_string(c.id) + " " + to_string(newRem) + "\n";
                } else {
                    ll id = o.id;
                    int t = o.trader;
                    int s = o.side;
                    int type = o.type;
                    ll oldPeak = o.peak;
                    removeFromBook(slot);
                    ll newPeak = (type == ICE) ? min(oldPeak, c.qty) : 0;
                    incoming(id, t, s, type, c.price, c.qty, newPeak);
                }
            }
        } else if (c.kind == 3) {
            printTop(c.n);
        }
    }

    cout << out;
    return 0;
}
