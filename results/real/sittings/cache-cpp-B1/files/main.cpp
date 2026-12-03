#include <algorithm>
#include <charconv>
#include <cstdio>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <queue>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>
using namespace std;
typedef long long ll;

// Entry state. cnt/base are the stored use count and base time; they are kept
// current for every live entry with cnt > 0 by halving events (see processEvents),
// so the faded count at the current time is always just `cnt`.
struct Entry {
    string key;
    ll size = 0;
    bool hasExp = false;
    ll expiry = 0;
    ll cnt = 0;
    ll base = 0;
    ll last = 0;
    ll order = 0;
    bool pinned = false;
    bool alive = false;
    bool inSet = false;  // currently present in evs (evictable set)
    int ver = 0;         // invalidates older halving events for this entry
};

static ll C, W;
static vector<Entry> E;
static unordered_map<string, int> keyMap;
// Evictable (alive, unpinned) entries ordered by eviction priority.
static set<tuple<ll, ll, ll, int>> evs;  // (faded count, last use, order, id)
static set<pair<ll, int>> expSet;        // (expiry, id) for entries with expiry
// Halving events: (time, id, ver), min-heap by time.
static priority_queue<tuple<ll, int, int>, vector<tuple<ll, int, int>>,
                      greater<tuple<ll, int, int>>>
    events;
static ll bytesTotal = 0, pinnedBytes = 0, pinnedCount = 0;
static ll hits = 0, misses = 0, evictedCnt = 0, expiredCnt = 0;
static ll orderCounter = 0;

static void detach(int id) {
    Entry &e = E[id];
    if (e.inSet) {
        evs.erase(make_tuple(e.cnt, e.last, e.order, id));
        e.inSet = false;
    }
}

static void attach(int id) {
    Entry &e = E[id];
    if (e.alive && !e.pinned) {
        evs.insert(make_tuple(e.cnt, e.last, e.order, id));
        e.inSet = true;
    }
}

// Invalidate old events for the entry and schedule the next halving if cnt > 0.
static void scheduleEv(int id) {
    Entry &e = E[id];
    e.ver++;
    if (e.cnt > 0) events.push(make_tuple(e.base + W, id, e.ver));
}

// Apply all halvings that happened at or before t.
static void processEvents(ll t) {
    while (!events.empty() && get<0>(events.top()) <= t) {
        auto [T, id, ver] = events.top();
        events.pop();
        Entry &e = E[id];
        if (!e.alive || e.ver != ver) continue;
        detach(id);
        e.cnt >>= 1;
        e.base = T;
        attach(id);
        if (e.cnt > 0) events.push(make_tuple(e.base + W, id, ver));
    }
}

static void removeEntry(int id) {
    Entry &e = E[id];
    detach(id);
    if (e.pinned) {
        pinnedBytes -= e.size;
        pinnedCount--;
    }
    bytesTotal -= e.size;
    if (e.hasExp) {
        expSet.erase(make_pair(e.expiry, id));
        e.hasExp = false;
    }
    keyMap.erase(e.key);
    e.alive = false;
    e.ver++;
}

static void expireUpTo(ll t) {
    while (!expSet.empty() && expSet.begin()->first <= t) {
        int id = expSet.begin()->second;
        removeEntry(id);
        expiredCnt++;
    }
}

// Use of an entry at time t: fade, then count + 1 and last use t.
static void useEntry(int id, ll t) {
    detach(id);
    Entry &e = E[id];
    ll k = (t - e.base) / W;
    if (k > 0) {
        e.cnt = (k >= 63) ? 0 : (e.cnt >> k);
        e.base += k * W;
    }
    e.cnt += 1;
    e.last = t;
    attach(id);
    scheduleEv(id);
}

static void parseLine(string_view line, vector<string_view> &tok) {
    tok.clear();
    size_t i = 0, n = line.size();
    while (i < n) {
        while (i < n && isspace((unsigned char)line[i])) i++;
        size_t j = i;
        while (j < n && !isspace((unsigned char)line[j])) j++;
        if (j > i) tok.push_back(line.substr(i, j - i));
        i = j;
    }
}

static ll toLL(string_view s) {
    ll v = 0;
    from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

int main() {
    ios::sync_with_stdio(false);
    string input((istreambuf_iterator<char>(cin)), istreambuf_iterator<char>());

    string out;
    vector<string_view> tok;
    size_t pos = 0;
    bool gotHeader = false;
    ll N = 0;
    ll processed = 0;

    while (pos < input.size()) {
        size_t nl = input.find('\n', pos);
        if (nl == string::npos) nl = input.size();
        string_view line(input.data() + pos, nl - pos);
        pos = nl + 1;
        parseLine(line, tok);
        if (tok.empty()) continue;

        if (!gotHeader) {
            N = toLL(tok[0]);
            C = toLL(tok[1]);
            W = toLL(tok[2]);
            gotHeader = true;
            E.reserve(200005);
            continue;
        }
        if (processed >= N) break;
        processed++;

        ll t = toLL(tok[0]);
        string_view op = tok[1];
        processEvents(t);
        expireUpTo(t);

        if (op == "SET" && tok.size() >= 4) {
            string k(tok[2]);
            ll s = toLL(tok[3]);
            bool hasTtl = tok.size() >= 5;
            ll ttl = hasTtl ? toLL(tok[4]) : 0;

            auto it = keyMap.find(k);
            int self = (it == keyMap.end()) ? -1 : it->second;
            ll others = bytesTotal - (self >= 0 ? E[self].size : 0);
            ll pinOthers =
                pinnedBytes - ((self >= 0 && E[self].pinned) ? E[self].size : 0);
            if (pinOthers + s > C) {
                out += "REJECT\n";
                continue;
            }
            // The entry being set is never evicted by its own SET.
            if (self >= 0) detach(self);
            vector<string> evKeys;
            while (others + s > C && !evs.empty()) {
                int id = get<3>(*evs.begin());
                others -= E[id].size;
                evKeys.push_back(E[id].key);
                removeEntry(id);
                evictedCnt++;
            }
            out += "OK";
            for (auto &ek : evKeys) {
                out += ' ';
                out += ek;
            }
            out += '\n';

            if (self >= 0) {
                Entry &e = E[self];
                bytesTotal += s - e.size;
                if (e.pinned) pinnedBytes += s - e.size;
                e.size = s;
                if (e.hasExp) {
                    expSet.erase(make_pair(e.expiry, self));
                    e.hasExp = false;
                }
                if (hasTtl) {
                    e.hasExp = true;
                    e.expiry = t + ttl;
                    expSet.insert(make_pair(e.expiry, self));
                }
                useEntry(self, t);
            } else {
                int id = (int)E.size();
                E.emplace_back();
                Entry &e = E[id];
                e.key = k;
                e.size = s;
                e.cnt = 1;
                e.base = t;
                e.last = t;
                e.order = ++orderCounter;
                e.alive = true;
                if (hasTtl) {
                    e.hasExp = true;
                    e.expiry = t + ttl;
                    expSet.insert(make_pair(e.expiry, id));
                }
                keyMap[k] = id;
                bytesTotal += s;
                attach(id);
                scheduleEv(id);
            }
        } else if (op == "GET" && tok.size() >= 3) {
            auto it = keyMap.find(string(tok[2]));
            if (it == keyMap.end()) {
                misses++;
                out += "MISS\n";
            } else {
                int id = it->second;
                hits++;
                ll sz = E[id].size;
                useEntry(id, t);
                out += "HIT " + to_string(sz) + "\n";
            }
        } else if (op == "TOUCH" && tok.size() >= 4) {
            auto it = keyMap.find(string(tok[2]));
            if (it == keyMap.end()) {
                out += "MISS\n";
            } else {
                int id = it->second;
                Entry &e = E[id];
                ll ttl = toLL(tok[3]);
                if (e.hasExp) {
                    expSet.erase(make_pair(e.expiry, id));
                    e.hasExp = false;
                }
                if (ttl > 0) {
                    e.hasExp = true;
                    e.expiry = t + ttl;
                    expSet.insert(make_pair(e.expiry, id));
                }
                out += "OK\n";
            }
        } else if (op == "DEL" && tok.size() >= 3) {
            auto it = keyMap.find(string(tok[2]));
            if (it == keyMap.end()) {
                out += "MISS\n";
            } else {
                removeEntry(it->second);
                out += "OK\n";
            }
        } else if (op == "PIN" && tok.size() >= 3) {
            auto it = keyMap.find(string(tok[2]));
            if (it == keyMap.end()) {
                out += "MISS\n";
            } else {
                int id = it->second;
                Entry &e = E[id];
                if (!e.pinned) {
                    detach(id);
                    e.pinned = true;
                    pinnedBytes += e.size;
                    pinnedCount++;
                }
                out += "OK\n";
            }
        } else if (op == "UNPIN" && tok.size() >= 3) {
            auto it = keyMap.find(string(tok[2]));
            if (it == keyMap.end()) {
                out += "MISS\n";
            } else {
                int id = it->second;
                Entry &e = E[id];
                if (e.pinned) {
                    e.pinned = false;
                    pinnedBytes -= e.size;
                    pinnedCount--;
                    attach(id);
                }
                out += "OK\n";
            }
        } else if (op == "RENAME" && tok.size() >= 4) {
            string a(tok[2]), b(tok[3]);
            auto it = keyMap.find(a);
            if (a == b) {
                out += (it != keyMap.end()) ? "OK\n" : "MISS\n";
            } else if (it == keyMap.end()) {
                out += "MISS\n";
            } else {
                int id = it->second;
                auto jt = keyMap.find(b);
                if (jt != keyMap.end()) {
                    int other = jt->second;
                    removeEntry(other);
                }
                keyMap.erase(a);
                E[id].key = b;
                keyMap[b] = id;
                out += "OK\n";
            }
        } else if (op == "STAT") {
            out += to_string(keyMap.size()) + ' ' + to_string(bytesTotal) + ' ' +
                   to_string(pinnedCount) + ' ' + to_string(hits) + ' ' +
                   to_string(misses) + ' ' + to_string(evictedCnt) + ' ' +
                   to_string(expiredCnt) + '\n';
        } else if (op == "DUMP" && tok.size() >= 3) {
            ll n = toLL(tok[2]);
            out += "DUMP";
            ll printed = 0;
            for (auto &tp : evs) {
                if (printed >= n) break;
                int id = get<3>(tp);
                out += ' ';
                out += E[id].key;
                out += ':';
                out += to_string(get<0>(tp));
                printed++;
            }
            out += '\n';
        }
    }

    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
