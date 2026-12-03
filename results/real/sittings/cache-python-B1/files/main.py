import sys
from heapq import heappush, heappop


class Entry:
    __slots__ = ("key", "size", "expiry", "cnt", "base", "last",
                 "pinned", "order", "ver", "alive")


class Cache:
    """
    Use counts are stored with a base time; the stored count is valid at `base`
    and halves at base + W, base + 2W, ...  Halvings are processed as events
    (self.tm) when time advances, so self.ev always reflects faded counts at the
    current time.  Stale heap items are skipped by comparing version numbers.
    """

    def __init__(self, capacity, half_life):
        self.C = capacity
        self.W = half_life
        self.entries = {}
        self.ev = []   # (cnt, last, order, ver, entry): eviction candidates (non-pinned)
        self.tm = []   # (time, ver, entry): next halving of an entry with cnt > 0
        self.ex = []   # (expiry, ver, entry)
        self.ver = 0
        self.order = 0
        self.total = 0
        self.pinned_n = 0
        self.pinned_b = 0
        self.hits = 0
        self.misses = 0
        self.evicted = 0
        self.expired = 0

    def newver(self):
        self.ver += 1
        return self.ver

    def refresh(self, e):
        """Invalidate all heap items of e and push items for its current state."""
        e.ver = self.newver()
        if not e.pinned:
            heappush(self.ev, (e.cnt, e.last, e.order, e.ver, e))
        if e.cnt > 0:
            heappush(self.tm, (e.base + self.W, e.ver, e))

    def fade(self, e, t):
        k = (t - e.base) // self.W
        if k > 0:
            e.cnt = (e.cnt >> k) if k < 64 else 0
            e.base += k * self.W

    def sync(self, t):
        tm = self.tm
        while tm and tm[0][0] <= t:
            _, ver, e = heappop(tm)
            if e.alive and e.ver == ver:
                e.cnt >>= 1
                e.base += self.W
                self.refresh(e)

    def expire(self, t):
        ex = self.ex
        while ex and ex[0][0] <= t:
            exp, _, e = heappop(ex)
            if e.alive and e.expiry == exp:
                self.remove(e)
                self.expired += 1

    def remove(self, e):
        e.alive = False
        del self.entries[e.key]
        self.total -= e.size
        if e.pinned:
            self.pinned_n -= 1
            self.pinned_b -= e.size

    def set_expiry(self, e, when):
        e.expiry = when
        if when is not None:
            heappush(self.ex, (when, self.newver(), e))

    def pop_victim(self):
        ev = self.ev
        while True:
            _, _, _, ver, e = heappop(ev)
            if e.alive and e.ver == ver:
                return e

    def top(self, n):
        ev = self.ev
        got = []
        while ev and len(got) < n:
            item = heappop(ev)
            if item[4].alive and item[4].ver == item[3]:
                got.append(item)
        for item in got:
            heappush(ev, item)
        return " ".join("%s:%d" % (it[4].key, it[0]) for it in got)

    def set_cmd(self, t, key, size, ttl):
        e = self.entries.get(key)
        if e is None:
            others = self.total
            fixed = self.pinned_b
        else:
            others = self.total - e.size
            fixed = self.pinned_b - (e.size if e.pinned else 0)

        evicted = []
        if others + size > self.C:
            # Feasible only if the pinned entries (other than self) plus the new size fit.
            if fixed + size > self.C:
                return "REJECT"
            if e is not None:
                # Hide the set entry's candidate items so it is never evicted by its own SET.
                e.ver = self.newver()
            while others + size > self.C:
                v = self.pop_victim()
                evicted.append(v.key)
                others -= v.size
                self.remove(v)
                self.evicted += 1

        if e is None:
            self.order += 1
            e = Entry()
            e.key = key
            e.size = size
            e.expiry = None
            e.cnt = 1
            e.base = t
            e.last = t
            e.pinned = False
            e.order = self.order
            e.alive = True
            e.ver = 0
            self.entries[key] = e
            self.total += size
        else:
            self.fade(e, t)
            e.cnt += 1
            e.last = t
            self.total += size - e.size
            if e.pinned:
                self.pinned_b += size - e.size
            e.size = size

        self.set_expiry(e, None if ttl is None else t + ttl)
        self.refresh(e)
        if evicted:
            return "OK " + " ".join(evicted)
        return "OK"

    def rename(self, key, new):
        e = self.entries.get(key)
        if e is None:
            return "MISS"
        if key == new:
            return "OK"
        o = self.entries.get(new)
        if o is not None:
            self.remove(o)
        del self.entries[key]
        e.key = new
        self.entries[new] = e
        return "OK"


def main():
    rows = [r.split() for r in sys.stdin.read().split("\n")]
    rows = [r for r in rows if r]
    N, C, W = int(rows[0][0]), int(rows[0][1]), int(rows[0][2])
    cache = Cache(C, W)
    entries = cache.entries
    out = []

    for r in rows[1:N + 1]:
        t = int(r[0])
        op = r[1].upper()
        cache.expire(t)
        cache.sync(t)

        if op == "SET":
            ttl = int(r[4]) if len(r) > 4 else None
            out.append(cache.set_cmd(t, r[2], int(r[3]), ttl))

        elif op == "GET":
            e = entries.get(r[2])
            if e is None:
                cache.misses += 1
                out.append("MISS")
            else:
                cache.hits += 1
                cache.fade(e, t)
                e.cnt += 1
                e.last = t
                cache.refresh(e)
                out.append("HIT %d" % e.size)

        elif op == "TOUCH":
            e = entries.get(r[2])
            if e is None:
                out.append("MISS")
            else:
                ttl = int(r[3])
                cache.set_expiry(e, t + ttl if ttl > 0 else None)
                out.append("OK")

        elif op == "DEL":
            e = entries.get(r[2])
            if e is None:
                out.append("MISS")
            else:
                cache.remove(e)
                out.append("OK")

        elif op == "PIN":
            e = entries.get(r[2])
            if e is None:
                out.append("MISS")
            else:
                if not e.pinned:
                    e.pinned = True
                    cache.pinned_n += 1
                    cache.pinned_b += e.size
                    cache.refresh(e)
                out.append("OK")

        elif op == "UNPIN":
            e = entries.get(r[2])
            if e is None:
                out.append("MISS")
            else:
                if e.pinned:
                    e.pinned = False
                    cache.pinned_n -= 1
                    cache.pinned_b -= e.size
                    cache.refresh(e)
                out.append("OK")

        elif op == "RENAME":
            out.append(cache.rename(r[2], r[3]))

        elif op == "STAT":
            out.append("%d %d %d %d %d %d %d" % (
                len(entries), cache.total, cache.pinned_n, cache.hits,
                cache.misses, cache.evicted, cache.expired))

        elif op == "DUMP":
            s = cache.top(int(r[2]))
            out.append("DUMP" + (" " + s if s else ""))

    if out:
        sys.stdout.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
