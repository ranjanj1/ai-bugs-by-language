#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

using u64 = std::uint64_t;
using i64 = std::int64_t;

// ---------- Treap: price -> quantity, with subtree sums ----------
struct TNode {
    i64 key;
    i64 val;
    i64 sum;
    std::uint32_t pri;
    int l, r;
};

static std::vector<TNode> T(1, TNode{0, 0, 0, 0, 0, 0});
static std::vector<int> Tfree;

static std::uint32_t rnd() {
    static u64 s = 0x9E3779B97F4A7C15ULL;
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return static_cast<std::uint32_t>(s >> 16);
}

static void pull(int t) {
    T[t].sum = T[t].val + T[T[t].l].sum + T[T[t].r].sum;
}

static int tmerge(int a, int b) {
    if (!a) return b;
    if (!b) return a;
    if (T[a].pri > T[b].pri) {
        int m = tmerge(T[a].r, b);
        T[a].r = m;
        pull(a);
        return a;
    }
    int m = tmerge(a, T[b].l);
    T[b].l = m;
    pull(b);
    return b;
}

static int tadd(int t, i64 key, i64 delta) {
    if (!t) {
        TNode n{key, delta, delta, rnd(), 0, 0};
        if (!Tfree.empty()) {
            int i = Tfree.back();
            Tfree.pop_back();
            T[i] = n;
            return i;
        }
        T.push_back(n);
        return static_cast<int>(T.size()) - 1;
    }
    if (key == T[t].key) {
        T[t].val += delta;
        if (T[t].val == 0) {
            int m = tmerge(T[t].l, T[t].r);
            Tfree.push_back(t);
            return m;
        }
        T[t].sum += delta;
        return t;
    }
    if (key < T[t].key) {
        int c = tadd(T[t].l, key, delta);
        T[t].l = c;
        if (c && T[c].pri > T[t].pri) {
            T[t].l = T[c].r;
            T[c].r = t;
            pull(t);
            pull(c);
            return c;
        }
    } else {
        int c = tadd(T[t].r, key, delta);
        T[t].r = c;
        if (c && T[c].pri > T[t].pri) {
            T[t].r = T[c].l;
            T[c].l = t;
            pull(t);
            pull(c);
            return c;
        }
    }
    pull(t);
    return t;
}

// sum of values with key <= k
static i64 tprefix(int t, i64 k) {
    i64 res = 0;
    while (t) {
        if (T[t].key <= k) {
            res += T[T[t].l].sum + T[t].val;
            t = T[t].r;
        } else {
            t = T[t].l;
        }
    }
    return res;
}

// ---------- Order book ----------
enum Type { LIM, MKT, IOC, FOK, POST, ICE };

struct Level {
    i64 shown = 0;
    i64 count = 0;
    int head = -1;
    int tail = -1;
};

using Book = std::map<i64, Level>;

struct Order {
    u64 id;
    int trader;
    int side;
    Type type;
    i64 total;
    i64 shown;
    i64 peak;
    int prev, next;
    Book::iterator level;
};

struct IdHash {
    size_t operator()(u64 x) const {
        x += 0x9E3779B97F4A7C15ULL;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
        return static_cast<size_t>(x ^ (x >> 31));
    }
};

static Book books[2];                      // 0 = bids, 1 = asks
static int sideRoot[2] = {0, 0};
static std::vector<int> traderRoot[2];
static std::vector<Order> orders;
static std::vector<int> freeOrders;
static std::unordered_map<u64, int, IdHash> resting;
static std::string out;

static void flushOut() {
    std::fwrite(out.data(), 1, out.size(), stdout);
    out.clear();
}

static void putNum(u64 v) {
    char buf[24];
    auto res = std::to_chars(buf, buf + sizeof(buf), v);
    out.append(buf, res.ptr);
}

static void line2(char c, u64 a) {
    out += c;
    out += ' ';
    putNum(a);
    out += '\n';
    if (out.size() > (1u << 20)) flushOut();
}

static void line3(char c, u64 a, u64 b) {
    out += c;
    out += ' ';
    putNum(a);
    out += ' ';
    putNum(b);
    out += '\n';
    if (out.size() > (1u << 20)) flushOut();
}

static void qtyChange(int side, int trader, i64 price, i64 delta) {
    if (delta == 0) return;
    sideRoot[side] = tadd(sideRoot[side], price, delta);
    traderRoot[side][trader] = tadd(traderRoot[side][trader], price, delta);
}

static void unlinkOrder(int i) {
    Order &o = orders[i];
    Level &lv = o.level->second;
    if (o.prev >= 0) orders[o.prev].next = o.next;
    else lv.head = o.next;
    if (o.next >= 0) orders[o.next].prev = o.prev;
    else lv.tail = o.prev;
    o.prev = o.next = -1;
}

static void pushBack(int i) {
    Order &o = orders[i];
    Level &lv = o.level->second;
    o.prev = lv.tail;
    o.next = -1;
    if (lv.tail >= 0) orders[lv.tail].next = i;
    else lv.head = i;
    lv.tail = i;
}

static void removeOrder(int i) {
    Order &o = orders[i];
    Level &lv = o.level->second;
    qtyChange(o.side, o.trader, o.level->first, -o.total);
    lv.shown -= o.shown;
    lv.count--;
    unlinkOrder(i);
    if (lv.count == 0) books[o.side].erase(o.level);
    resting.erase(o.id);
    freeOrders.push_back(i);
}

static void restOrder(u64 id, int trader, int side, Type type, i64 price, i64 qty, i64 peak) {
    int i;
    if (!freeOrders.empty()) {
        i = freeOrders.back();
        freeOrders.pop_back();
    } else {
        i = static_cast<int>(orders.size());
        orders.emplace_back();
    }
    auto it = books[side].try_emplace(price).first;
    Order &o = orders[i];
    o.id = id;
    o.trader = trader;
    o.side = side;
    o.type = type;
    o.total = qty;
    o.shown = (type == ICE) ? std::min(peak, qty) : qty;
    o.peak = peak;
    o.level = it;
    pushBack(i);
    it->second.shown += o.shown;
    it->second.count++;
    qtyChange(side, trader, price, qty);
    resting[id] = i;
}

static void incoming(u64 id, int trader, int side, Type type, i64 price, i64 qty, i64 peak) {
    int opp = 1 - side;
    Book &book = books[opp];

    auto acceptable = [&](i64 p) {
        if (type == MKT) return true;
        return side == 0 ? p <= price : p >= price;
    };
    auto best = [&]() { return opp == 1 ? book.begin() : std::prev(book.end()); };

    if (type == POST) {
        if (!book.empty() && acceptable(best()->first)) {
            line2('K', id);
            return;
        }
    }
    if (type == FOK) {
        i64 avail;
        int g = sideRoot[opp];
        int t = traderRoot[opp][trader];
        if (opp == 1) {
            avail = tprefix(g, price) - tprefix(t, price);
        } else {
            avail = (T[g].sum - tprefix(g, price - 1)) - (T[t].sum - tprefix(t, price - 1));
        }
        if (avail < qty) {
            line2('K', id);
            return;
        }
    }

    i64 rem = qty;
    if (type != POST) {
        while (rem > 0 && !book.empty()) {
            auto it = best();
            i64 p = it->first;
            if (!acceptable(p)) break;
            int i = it->second.head;
            Order &o = orders[i];
            if (o.trader == trader) {
                line3('X', o.id, o.total);
                removeOrder(i);
                continue;
            }
            i64 q = std::min(rem, o.shown);
            out += "T ";
            putNum(id);
            out += ' ';
            putNum(o.id);
            out += ' ';
            putNum(p);
            out += ' ';
            putNum(q);
            out += '\n';
            if (out.size() > (1u << 20)) flushOut();

            rem -= q;
            o.total -= q;
            o.shown -= q;
            it->second.shown -= q;
            qtyChange(opp, o.trader, p, -q);
            if (o.total == 0) {
                removeOrder(i);
            } else if (o.shown == 0) {
                o.shown = std::min(o.peak, o.total);
                it->second.shown += o.shown;
                unlinkOrder(i);
                pushBack(i);
            }
        }
    }

    if (rem > 0) {
        if (type == MKT || type == IOC) {
            line3('D', id, rem);
        } else if (type != FOK) {
            restOrder(id, trader, side, type, price, rem, peak);
            line3('R', id, rem);
        }
    }
}

// ---------- Input ----------
static std::string input;
static size_t pos = 0;

static std::string_view token() {
    while (pos < input.size() && static_cast<unsigned char>(input[pos]) <= ' ') pos++;
    size_t start = pos;
    while (pos < input.size() && static_cast<unsigned char>(input[pos]) > ' ') pos++;
    return std::string_view(input).substr(start, pos - start);
}

static u64 number() {
    std::string_view s = token();
    u64 v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

int main() {
    {
        static char buf[1 << 16];
        size_t got;
        while ((got = std::fread(buf, 1, sizeof(buf), stdin)) > 0) input.append(buf, got);
    }
    out.reserve((1u << 20) + 256);
    resting.reserve(1 << 18);
    std::unordered_map<std::string, int> traders;

    u64 n = number();
    for (u64 c = 0; c < n; c++) {
        std::string_view cmd = token();
        if (cmd.empty()) break;
        if (cmd == "NEW") {
            u64 id = number();
            std::string name(token());
            std::string_view sideStr = token();
            int side = sideStr == "B" ? 0 : 1;
            std::string_view ts = token();
            Type type = LIM;
            if (ts == "MKT") type = MKT;
            else if (ts == "IOC") type = IOC;
            else if (ts == "FOK") type = FOK;
            else if (ts == "POST") type = POST;
            else if (ts == "ICE") type = ICE;
            i64 price = static_cast<i64>(number());
            i64 qty = static_cast<i64>(number());
            i64 peak = 0;
            if (type == ICE) peak = static_cast<i64>(number());
            if (resting.count(id)) {
                line2('E', id);
                continue;
            }
            auto ins = traders.try_emplace(std::move(name), static_cast<int>(traders.size()));
            if (ins.second) {
                traderRoot[0].push_back(0);
                traderRoot[1].push_back(0);
            }
            incoming(id, ins.first->second, side, type, price, qty, peak);
        } else if (cmd == "CXL") {
            u64 id = number();
            auto it = resting.find(id);
            if (it == resting.end()) {
                line2('E', id);
                continue;
            }
            int i = it->second;
            line3('C', id, orders[i].total);
            removeOrder(i);
        } else if (cmd == "MOD") {
            u64 id = number();
            i64 price = static_cast<i64>(number());
            i64 qty = static_cast<i64>(number());
            auto it = resting.find(id);
            if (it == resting.end()) {
                line2('E', id);
                continue;
            }
            int i = it->second;
            Order &o = orders[i];
            if (price == o.level->first && qty <= o.total) {
                i64 delta = qty - o.total;
                i64 newShown = std::min(o.shown, qty);
                o.level->second.shown += newShown - o.shown;
                o.shown = newShown;
                o.total = qty;
                qtyChange(o.side, o.trader, price, delta);
                line3('M', id, qty);
            } else {
                int trader = o.trader;
                int side = o.side;
                Type type = o.type;
                i64 peak = type == ICE ? std::min(o.peak, qty) : 0;
                removeOrder(i);
                incoming(id, trader, side, type, price, qty, peak);
            }
        } else if (cmd == "TOP") {
            u64 k = number();
            out += "TOP";
            auto emit = [&](const Book::value_type &kv) {
                out += ' ';
                putNum(kv.first);
                out += ':';
                putNum(kv.second.shown);
                out += ':';
                putNum(kv.second.count);
            };
            u64 used = 0;
            for (auto it = books[0].rbegin(); it != books[0].rend() && used < k; ++it, ++used) emit(*it);
            out += " |";
            used = 0;
            for (auto it = books[1].begin(); it != books[1].end() && used < k; ++it, ++used) emit(*it);
            out += '\n';
            if (out.size() > (1u << 20)) flushOut();
        }
    }
    flushOut();
    return 0;
}
