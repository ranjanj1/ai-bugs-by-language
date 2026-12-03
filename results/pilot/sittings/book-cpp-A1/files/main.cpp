#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

using ll = long long;

enum Type : int8_t { LIM, MKT, IOC, FOK, POST, ICE };
enum Kind : int8_t { CNEW, CCXL, CMOD, CTOP };

struct Cmd {
    ll id = 0, price = 0, qty = 0, peak = 0;
    int trader = 0;
    int8_t kind = CTOP, side = 0, type = LIM;
};

struct Order {
    ll rem = 0, shown = 0, peak = 0;
    int price = 0, trader = 0, prev = -1, next = -1;
    int8_t side = 0, type = LIM;
    bool resting = false;
};

struct Level {
    int head = -1, tail = -1, count = 0;
    ll shown = 0;
};

// ---------- output ----------
static std::string out;

static void flushOut() {
    fwrite(out.data(), 1, out.size(), stdout);
    out.clear();
}
static void putNum(ll v) {
    char b[24];
    auto r = std::to_chars(b, b + sizeof b, v);
    out.append(b, r.ptr);
}
static void endLine() {
    out.push_back('\n');
    if (out.size() > (1u << 20)) flushOut();
}
static void line1(char c, ll a) {
    out.push_back(c);
    out.push_back(' ');
    putNum(a);
    endLine();
}
static void line2(char c, ll a, ll b) {
    out.push_back(c);
    out.push_back(' ');
    putNum(a);
    out.push_back(' ');
    putNum(b);
    endLine();
}

// ---------- book ----------
static std::vector<ll> ids, prices;     // compressed values
static std::vector<Order> orders;       // indexed by compressed id
static std::vector<Level> levels[2];    // 0 = bids, 1 = asks
static std::set<int> active[2];

// ---------- quantity sums per (trader, side) over prices, for FOK ----------
struct Node {
    int l = 0, r = 0;
    ll sum = 0;
};
static std::vector<Node> pool(1);       // node 0 is the empty node
static std::vector<int> roots;          // side + 2 * (trader + 1); trader -1 = everyone
static bool needSums = false;

static int newNode() {
    pool.emplace_back();
    return (int)pool.size() - 1;
}

static void addTo(int root, int p, ll d) {
    if (!roots[root]) roots[root] = newNode();
    int node = roots[root], lo = 0, hi = (int)prices.size() - 1;
    for (;;) {
        pool[node].sum += d;
        if (lo == hi) break;
        int mid = (lo + hi) / 2;
        if (p <= mid) {
            if (!pool[node].l) {
                int k = newNode();
                pool[node].l = k;
            }
            node = pool[node].l;
            hi = mid;
        } else {
            if (!pool[node].r) {
                int k = newNode();
                pool[node].r = k;
            }
            node = pool[node].r;
            lo = mid + 1;
        }
    }
}

static void addQty(int trader, int side, int p, ll d) {
    if (!needSums || d == 0) return;
    addTo(side, p, d);
    addTo(side + 2 * (trader + 1), p, d);
}

// sum over price indices <= p
static ll prefixSum(int root, int p) {
    ll res = 0;
    if (p < 0) return 0;
    int node = roots[root], lo = 0, hi = (int)prices.size() - 1;
    while (node) {
        if (p >= hi) {
            res += pool[node].sum;
            break;
        }
        int mid = (lo + hi) / 2;
        if (p <= mid) {
            node = pool[node].l;
            hi = mid;
        } else {
            res += pool[pool[node].l].sum;
            node = pool[node].r;
            lo = mid + 1;
        }
    }
    return res;
}

// quantity on side `opp` reachable with limit index p
static ll reachable(int trader, int opp, int p) {
    int root = opp + 2 * (trader + 1);
    if (opp == 1) return prefixSum(root, p);
    return pool[roots[root]].sum - prefixSum(root, p - 1);
}

static void linkBack(Level& L, int o) {
    Order& x = orders[o];
    x.prev = L.tail;
    x.next = -1;
    if (L.tail >= 0)
        orders[L.tail].next = o;
    else
        L.head = o;
    L.tail = o;
}

static void unlink(Level& L, int o) {
    Order& x = orders[o];
    if (x.prev >= 0)
        orders[x.prev].next = x.next;
    else
        L.head = x.next;
    if (x.next >= 0)
        orders[x.next].prev = x.prev;
    else
        L.tail = x.prev;
    x.prev = x.next = -1;
}

static void removeOrder(int o) {
    Order& x = orders[o];
    Level& L = levels[x.side][x.price];
    unlink(L, o);
    L.shown -= x.shown;
    if (--L.count == 0) active[x.side].erase(x.price);
    addQty(x.trader, x.side, x.price, -x.rem);
    x.resting = false;
}

static void restOrder(int o, int trader, int side, int type, int p, ll qty, ll peak) {
    Order& x = orders[o];
    x.rem = qty;
    x.shown = type == ICE ? std::min(peak, qty) : qty;
    x.peak = peak;
    x.price = p;
    x.trader = trader;
    x.side = (int8_t)side;
    x.type = (int8_t)type;
    x.resting = true;
    Level& L = levels[side][p];
    linkBack(L, o);
    L.shown += x.shown;
    if (L.count++ == 0) active[side].insert(p);
    addQty(trader, side, p, qty);
}

static int bestOf(int side) {
    return side == 1 ? *active[1].begin() : *active[0].rbegin();
}

static void incoming(int o, int trader, int side, int type, int p, ll qty, ll peak) {
    int opp = 1 - side;
    int lim = p;
    if (type == MKT) lim = side == 0 ? (int)prices.size() - 1 : 0;
    auto crosses = [&]() {
        if (active[opp].empty()) return false;
        int b = bestOf(opp);
        return side == 0 ? b <= lim : b >= lim;
    };

    if (type == POST && crosses()) {
        line1('K', ids[o]);
        return;
    }
    if (type == FOK) {
        ll avail = reachable(-1, opp, lim) - reachable(trader, opp, lim);
        if (avail < qty) {
            line1('K', ids[o]);
            return;
        }
    }

    while (qty > 0 && crosses()) {
        int b = bestOf(opp);
        Level& L = levels[opp][b];
        while (qty > 0 && L.head >= 0) {
            int h = L.head;
            Order& x = orders[h];
            if (x.trader == trader) {
                line2('X', ids[h], x.rem);
                removeOrder(h);
                continue;
            }
            ll t = std::min(qty, x.shown);
            out.append("T ");
            putNum(ids[o]);
            out.push_back(' ');
            putNum(ids[h]);
            out.push_back(' ');
            putNum(prices[b]);
            out.push_back(' ');
            putNum(t);
            endLine();
            qty -= t;
            x.rem -= t;
            x.shown -= t;
            L.shown -= t;
            addQty(x.trader, opp, b, -t);
            if (x.shown == 0) {
                if (x.rem == 0) {
                    removeOrder(h);
                } else {
                    x.shown = std::min(x.peak, x.rem);
                    L.shown += x.shown;
                    if (L.tail != h) {
                        unlink(L, h);
                        linkBack(L, h);
                    }
                }
            }
        }
    }

    if (qty == 0) return;
    if (type == MKT || type == IOC || type == FOK) {
        line2('D', ids[o], qty);
        return;
    }
    restOrder(o, trader, side, type, p, qty, peak);
    line2('R', ids[o], qty);
}

static void putLevel(int side, int p) {
    const Level& L = levels[side][p];
    out.push_back(' ');
    putNum(prices[p]);
    out.push_back(':');
    putNum(L.shown);
    out.push_back(':');
    putNum(L.count);
}

int main() {
    std::string in;
    {
        std::vector<char> buf(1 << 16);
        size_t k;
        while ((k = fread(buf.data(), 1, buf.size(), stdin)) > 0) in.append(buf.data(), k);
    }
    size_t pos = 0;
    auto token = [&]() -> std::string_view {
        while (pos < in.size() && (unsigned char)in[pos] <= ' ') pos++;
        size_t s = pos;
        while (pos < in.size() && (unsigned char)in[pos] > ' ') pos++;
        return std::string_view(in).substr(s, pos - s);
    };
    auto number = [&]() -> ll {
        std::string_view t = token();
        ll v = 0;
        for (char c : t)
            if (c >= '0' && c <= '9') v = v * 10 + (c - '0');
        return v;
    };

    ll n = number();
    std::vector<Cmd> cmds;
    cmds.reserve((size_t)n);
    std::unordered_map<std::string, int> traders;
    for (ll i = 0; i < n; i++) {
        std::string_view t = token();
        if (t.empty()) break;
        Cmd c;
        if (t == "NEW") {
            c.kind = CNEW;
            c.id = number();
            std::string name(token());
            c.trader = traders.try_emplace(name, (int)traders.size()).first->second;
            c.side = token() == "B" ? 0 : 1;
            std::string_view ty = token();
            if (ty == "LIM") c.type = LIM;
            else if (ty == "MKT") c.type = MKT;
            else if (ty == "IOC") c.type = IOC;
            else if (ty == "FOK") c.type = FOK;
            else if (ty == "POST") c.type = POST;
            else c.type = ICE;
            c.price = number();
            c.qty = number();
            if (c.type == ICE) c.peak = number();
            if (c.type == FOK) needSums = true;
            ids.push_back(c.id);
            prices.push_back(c.price);
        } else if (t == "CXL") {
            c.kind = CCXL;
            c.id = number();
            ids.push_back(c.id);
        } else if (t == "MOD") {
            c.kind = CMOD;
            c.id = number();
            c.price = number();
            c.qty = number();
            ids.push_back(c.id);
            prices.push_back(c.price);
        } else {
            c.kind = CTOP;
            c.qty = number();
        }
        cmds.push_back(c);
    }

    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    std::sort(prices.begin(), prices.end());
    prices.erase(std::unique(prices.begin(), prices.end()), prices.end());
    orders.resize(ids.size());
    levels[0].resize(prices.size());
    levels[1].resize(prices.size());
    roots.assign(2 * (traders.size() + 1), 0);

    auto idIndex = [](ll v) {
        return (int)(std::lower_bound(ids.begin(), ids.end(), v) - ids.begin());
    };
    auto priceIndex = [](ll v) {
        return (int)(std::lower_bound(prices.begin(), prices.end(), v) - prices.begin());
    };

    for (const Cmd& c : cmds) {
        if (c.kind == CTOP) {
            out.append("TOP");
            ll k = c.qty;
            for (auto it = active[0].rbegin(); it != active[0].rend() && k > 0; ++it, --k)
                putLevel(0, *it);
            out.append(" |");
            k = c.qty;
            for (auto it = active[1].begin(); it != active[1].end() && k > 0; ++it, --k)
                putLevel(1, *it);
            endLine();
            continue;
        }
        int o = idIndex(c.id);
        Order& x = orders[o];
        if (c.kind == CNEW) {
            if (x.resting) {
                line1('E', c.id);
                continue;
            }
            incoming(o, c.trader, c.side, c.type, priceIndex(c.price), c.qty, c.peak);
            continue;
        }
        if (!x.resting) {
            line1('E', c.id);
            continue;
        }
        if (c.kind == CCXL) {
            line2('C', c.id, x.rem);
            removeOrder(o);
            continue;
        }
        // MOD
        int p = priceIndex(c.price);
        if (p == x.price && c.qty <= x.rem) {
            ll shown = std::min(x.shown, c.qty);
            levels[x.side][p].shown -= x.shown - shown;
            addQty(x.trader, x.side, p, c.qty - x.rem);
            x.shown = shown;
            x.rem = c.qty;
            line2('M', c.id, c.qty);
        } else {
            int trader = x.trader, side = x.side, type = x.type;
            ll peak = std::min(x.peak, c.qty);
            removeOrder(o);
            incoming(o, trader, side, type, p, c.qty, peak);
        }
    }
    flushOut();
    return 0;
}
