// Cache simulation with fading use counts and pinned entries.
// Standard library only. Build: clang++ -std=c++23 -O2 -o main main.cpp
//
// Approach:
//  - Entries live in a vector indexed by id; byKey maps key -> id.
//  - Unpinned live entries sit in orderSet, keyed by (faded count, last use,
//    order number, id). The first element is the next eviction victim.
//  - Use counts are halved at multiples of W from the base time. Each halving
//    of an unpinned entry with a non-zero count is a "fade event" in fadeHeap,
//    processed (in time order) before every operation. This keeps the stored
//    counts equal to the counts faded at the current time, so orderSet is
//    always correct for eviction and DUMP.
//  - Expiry times are kept in expHeap with lazy validation.

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <queue>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using ll = long long;

// Eviction order key of an unpinned entry: (faded use count, last use, order, id).
using OrderKey = std::tuple<ll, ll, ll, int>;
// Heap event: (time, id).
using Event = std::pair<ll, int>;
using MinHeap = std::priority_queue<Event, std::vector<Event>, std::greater<Event>>;

struct Entry {
    std::string key;
    ll size = 0;
    bool hasExp = false;
    ll exp = 0;
    ll cnt = 0;       // use count, valid as of `base`
    ll base = 0;      // base time for halving
    ll last = 0;      // time of last use
    ll order = 0;     // creation order number
    bool pinned = false;
    bool alive = false;
    bool inSet = false;
    OrderKey skey{};  // key under which the entry sits in orderSet (valid if inSet)
};

ll W = 1;
ll C = 0;
std::vector<Entry> entries;
std::unordered_map<std::string, int> byKey;
std::set<OrderKey> orderSet;  // unpinned live entries in eviction order
MinHeap fadeHeap;             // scheduled halvings
MinHeap expHeap;              // scheduled expiries
ll totalBytes = 0;
ll pinnedBytes = 0;
ll pinnedCount = 0;
ll hits = 0;
ll misses = 0;
ll evictedCnt = 0;
ll expiredCnt = 0;
ll orderCounter = 0;

ll toLL(const std::string& s) {
    return std::strtoll(s.c_str(), nullptr, 10);
}

std::vector<std::string> splitWs(const std::string& s) {
    auto isWs = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    std::vector<std::string> r;
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        while (i < n && isWs(s[i])) ++i;
        if (i >= n) break;
        size_t j = i;
        while (j < n && !isWs(s[j])) ++j;
        r.push_back(s.substr(i, j - i));
        i = j;
    }
    return r;
}

// Removes the entry from orderSet (if present). Must be called before any
// change to the entry's cnt/last/order/pinned state.
void unsetOrder(int id) {
    Entry& e = entries[id];
    if (e.inSet) {
        orderSet.erase(e.skey);
        e.inSet = false;
    }
}

// Inserts an unpinned live entry into orderSet and schedules its next halving.
void setOrder(int id) {
    Entry& e = entries[id];
    if (!e.alive || e.pinned) return;
    e.skey = OrderKey(e.cnt, e.last, e.order, id);
    orderSet.insert(e.skey);
    e.inSet = true;
    if (e.cnt > 0) fadeHeap.push(Event(e.base + W, id));
}

// Applies every halving between the entry's base time and t, moving the base.
void fadeTo(Entry& e, ll t) {
    if (t <= e.base) return;
    ll k = (t - e.base) / W;
    if (k <= 0) return;
    e.cnt = (k >= 63) ? 0 : (e.cnt >> k);
    e.base += k * W;
}

// Removes a live entry from every structure (no stats are changed here).
void removeEntry(int id) {
    unsetOrder(id);
    Entry& e = entries[id];
    byKey.erase(e.key);
    totalBytes -= e.size;
    if (e.pinned) {
        pinnedBytes -= e.size;
        --pinnedCount;
    }
    e.alive = false;
}

// Evicts the current victim (smallest unpinned order key). Returns false if none.
bool evictOne(std::vector<std::string>& evicted) {
    if (orderSet.empty()) return false;
    int id = std::get<3>(*orderSet.begin());
    evicted.push_back(entries[id].key);
    removeEntry(id);
    ++evictedCnt;
    return true;
}

// Removes all entries whose expiry time is at or before t.
void processExpiry(ll t) {
    while (!expHeap.empty() && expHeap.top().first <= t) {
        Event ev = expHeap.top();
        expHeap.pop();
        const Entry& e = entries[ev.second];
        if (!e.alive || !e.hasExp || e.exp != ev.first) continue;
        removeEntry(ev.second);
        ++expiredCnt;
    }
}

// Applies every scheduled halving at or before t to unpinned entries.
void processFade(ll t) {
    while (!fadeHeap.empty() && fadeHeap.top().first <= t) {
        Event ev = fadeHeap.top();
        fadeHeap.pop();
        int id = ev.second;
        const Entry& e = entries[id];
        if (!e.alive || e.pinned || e.cnt == 0 || e.base + W != ev.first) continue;
        unsetOrder(id);
        Entry& m = entries[id];
        m.cnt >>= 1;
        m.base += W;
        setOrder(id);
    }
}

void doSet(ll t, const std::string& key, ll size, bool hasTtl, ll ttl, std::string& out) {
    std::vector<std::string> evicted;
    auto it = byKey.find(key);
    if (it == byKey.end()) {
        // New entry: pinned bytes can never be evicted.
        if (pinnedBytes + size > C) {
            out += "REJECT\n";
            return;
        }
        while (totalBytes + size > C && evictOne(evicted)) {
        }
        Entry ne;
        ne.key = key;
        ne.size = size;
        ne.cnt = 1;
        ne.base = t;
        ne.last = t;
        ne.order = ++orderCounter;
        ne.alive = true;
        if (hasTtl) {
            ne.hasExp = true;
            ne.exp = t + ttl;
        }
        int id = static_cast<int>(entries.size());
        entries.push_back(std::move(ne));
        byKey[key] = id;
        totalBytes += size;
        setOrder(id);
        if (hasTtl) expHeap.push(Event(t + ttl, id));
    } else {
        int id = it->second;
        ll oldSize = entries[id].size;
        bool wasPinned = entries[id].pinned;
        // Everything except this key that stays in the cache must fit with the new size.
        if (pinnedBytes - (wasPinned ? oldSize : 0) + size > C) {
            out += "REJECT\n";
            return;
        }
        // The key being set is never an eviction candidate.
        unsetOrder(id);
        totalBytes -= oldSize;
        if (wasPinned) pinnedBytes -= oldSize;
        while (totalBytes + size > C && evictOne(evicted)) {
        }
        Entry& e = entries[id];
        fadeTo(e, t);
        e.cnt += 1;
        e.last = t;
        e.size = size;
        totalBytes += size;
        if (wasPinned) pinnedBytes += size;
        e.hasExp = hasTtl;
        if (hasTtl) {
            e.exp = t + ttl;
            expHeap.push(Event(e.exp, id));
        }
        setOrder(id);
    }
    out += "OK";
    for (const auto& k : evicted) {
        out += ' ';
        out += k;
    }
    out += '\n';
}

void doGet(ll t, const std::string& key, std::string& out) {
    auto it = byKey.find(key);
    if (it == byKey.end()) {
        ++misses;
        out += "MISS\n";
        return;
    }
    int id = it->second;
    ++hits;
    unsetOrder(id);
    Entry& e = entries[id];
    fadeTo(e, t);
    e.cnt += 1;
    e.last = t;
    out += "HIT " + std::to_string(e.size) + "\n";
    setOrder(id);
}

void doTouch(ll t, const std::string& key, ll ttl, std::string& out) {
    auto it = byKey.find(key);
    if (it == byKey.end()) {
        out += "MISS\n";
        return;
    }
    int id = it->second;
    Entry& e = entries[id];
    if (ttl > 0) {
        e.hasExp = true;
        e.exp = t + ttl;
        expHeap.push(Event(e.exp, id));
    } else {
        e.hasExp = false;
    }
    out += "OK\n";
}

void doDel(const std::string& key, std::string& out) {
    auto it = byKey.find(key);
    if (it == byKey.end()) {
        out += "MISS\n";
        return;
    }
    removeEntry(it->second);
    out += "OK\n";
}

void doPin(ll t, const std::string& key, bool pin, std::string& out) {
    auto it = byKey.find(key);
    if (it == byKey.end()) {
        out += "MISS\n";
        return;
    }
    int id = it->second;
    Entry& e = entries[id];
    if (pin) {
        if (!e.pinned) {
            unsetOrder(id);
            e.pinned = true;
            pinnedBytes += e.size;
            ++pinnedCount;
        }
    } else {
        if (e.pinned) {
            e.pinned = false;
            pinnedBytes -= e.size;
            --pinnedCount;
            fadeTo(e, t);
            setOrder(id);
        }
    }
    out += "OK\n";
}

void doRename(const std::string& oldKey, const std::string& newKey, std::string& out) {
    auto it = byKey.find(oldKey);
    if (it == byKey.end()) {
        out += "MISS\n";
        return;
    }
    if (oldKey == newKey) {
        out += "OK\n";
        return;
    }
    int id = it->second;
    auto jt = byKey.find(newKey);
    if (jt != byKey.end()) {
        removeEntry(jt->second);
    }
    byKey.erase(oldKey);
    byKey[newKey] = id;
    entries[id].key = newKey;
    out += "OK\n";
}

void doStat(std::string& out) {
    out += std::to_string(byKey.size()) + " " + std::to_string(totalBytes) + " " +
           std::to_string(pinnedCount) + " " + std::to_string(hits) + " " +
           std::to_string(misses) + " " + std::to_string(evictedCnt) + " " +
           std::to_string(expiredCnt) + "\n";
}

void doDump(ll n, std::string& out) {
    out += "DUMP";
    ll printed = 0;
    for (auto it = orderSet.begin(); it != orderSet.end() && printed < n; ++it, ++printed) {
        int id = std::get<3>(*it);
        const Entry& e = entries[id];
        out += ' ';
        out += e.key;
        out += ':';
        out += std::to_string(e.cnt);
    }
    out += '\n';
}

void runCommand(ll t, const std::vector<std::string>& tk, std::string& out) {
    const std::string& cmd = tk[1];
    const size_t n = tk.size();
    if (cmd == "SET" && n >= 4) {
        bool hasTtl = n >= 5;
        ll ttl = hasTtl ? toLL(tk[4]) : 0;
        doSet(t, tk[2], toLL(tk[3]), hasTtl, ttl, out);
    } else if (cmd == "GET" && n >= 3) {
        doGet(t, tk[2], out);
    } else if (cmd == "TOUCH" && n >= 4) {
        doTouch(t, tk[2], toLL(tk[3]), out);
    } else if (cmd == "DEL" && n >= 3) {
        doDel(tk[2], out);
    } else if (cmd == "PIN" && n >= 3) {
        doPin(t, tk[2], true, out);
    } else if (cmd == "UNPIN" && n >= 3) {
        doPin(t, tk[2], false, out);
    } else if (cmd == "RENAME" && n >= 4) {
        doRename(tk[2], tk[3], out);
    } else if (cmd == "STAT") {
        doStat(out);
    } else if (cmd == "DUMP" && n >= 3) {
        doDump(toLL(tk[2]), out);
    }
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    std::string line;
    ll total = 0;
    while (std::getline(std::cin, line)) {
        auto tk = splitWs(line);
        if (tk.empty()) continue;
        total = toLL(tk[0]);
        C = toLL(tk[1]);
        W = toLL(tk[2]);
        break;
    }
    if (W < 1) W = 1;
    if (total > 0) entries.reserve(static_cast<size_t>(total) + 1);

    std::string out;
    ll done = 0;
    while (done < total && std::getline(std::cin, line)) {
        auto tk = splitWs(line);
        if (tk.size() < 2) continue;
        ++done;
        ll t = toLL(tk[0]);
        processExpiry(t);
        processFade(t);
        runCommand(t, tk, out);
    }
    std::fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
