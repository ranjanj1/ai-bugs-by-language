import sys
from heapq import heappush, heappop


class Entry:
    __slots__ = ("key", "size", "exp", "cnt", "base", "last", "ord",
                 "pinned", "alive", "ver")

    def __init__(self, key, size, cnt, base, last, order):
        self.key = key
        self.size = size
        self.exp = None
        self.cnt = cnt
        self.base = base
        self.last = last
        self.ord = order
        self.pinned = False
        self.alive = True
        # Bumped on every change; heap items carrying an old version are stale.
        self.ver = 0


class Cache:
    """
    Use counts fade lazily: an entry's stored (cnt, base) are brought up to
    date by commit(). Fade "events" are scheduled at base + W for every entry
    with cnt > 0, so that the stored count is always the faded count at the
    current time once advance(t) has run. This keeps the eviction heap keyed
    by the exact faded count.
    """

    def __init__(self, cap, half):
        self.cap = cap
        self.half = half
        self.store = {}
        self.total = 0
        self.pinned_n = 0
        self.pinned_bytes = 0
        self.hits = 0
        self.misses = 0
        self.evicted = 0
        self.expired = 0
        self.next_ord = 1
        self.seq = 0
        self.expq = []   # (expiry time, seq, entry)
        self.evq = []    # (fade time, seq, entry, version)
        self.evh = []    # (cnt, last, ord, seq, entry, version) for unpinned entries
        self.out = []

    def _seq(self):
        self.seq += 1
        return self.seq

    def commit(self, e, t):
        k = (t - e.base) // self.half
        if k > 0:
            if k < 64:
                e.cnt >>= k
            else:
                e.cnt = 0
            e.base += k * self.half

    def refresh(self, e):
        """Invalidate old heap items for e and push fresh ones."""
        e.ver += 1
        if not e.pinned:
            heappush(self.evh, (e.cnt, e.last, e.ord, self._seq(), e, e.ver))
        if e.cnt > 0:
            heappush(self.evq, (e.base + self.half, self._seq(), e, e.ver))

    def remove(self, e):
        del self.store[e.key]
        e.alive = False
        e.ver += 1
        self.total -= e.size
        if e.pinned:
            self.pinned_n -= 1
            self.pinned_bytes -= e.size

    def set_exp(self, e, exp):
        e.exp = exp
        if exp is not None:
            heappush(self.expq, (exp, self._seq(), e))

    def advance(self, t):
        expq = self.expq
        while expq and expq[0][0] <= t:
            x, _, e = heappop(expq)
            if e.alive and e.exp == x:
                self.remove(e)
                self.expired += 1
        evq = self.evq
        while evq and evq[0][0] <= t:
            T, _, e, v = heappop(evq)
            if e.alive and e.ver == v:
                self.commit(e, T)
                self.refresh(e)

    def op_set(self, t, key, size, ttl):
        cap = self.cap
        e = self.store.get(key)
        if e is not None:
            old_size = e.size
            old_pin = old_size if e.pinned else 0
        else:
            old_size = 0
            old_pin = 0
        # Even evicting every unpinned entry (other than this key) must fit.
        if self.pinned_bytes - old_pin + size > cap:
            self.out.append("REJECT")
            return
        if e is not None:
            # Make this key's heap items stale so it is never evicted by its own SET.
            e.ver += 1
        evh = self.evh
        evicted = []
        while self.total - old_size + size > cap and evh:
            item = heappop(evh)
            obj = item[4]
            if obj.alive and obj.ver == item[5] and not obj.pinned:
                self.remove(obj)
                evicted.append(obj.key)
        self.evicted += len(evicted)
        exp = t + ttl if ttl is not None else None
        if e is not None:
            self.commit(e, t)
            delta = size - old_size
            self.total += delta
            if e.pinned:
                self.pinned_bytes += delta
            e.size = size
            e.cnt += 1
            e.last = t
            self.set_exp(e, exp)
            self.refresh(e)
        else:
            e = Entry(key, size, 1, t, t, self.next_ord)
            self.next_ord += 1
            self.store[key] = e
            self.total += size
            self.set_exp(e, exp)
            self.refresh(e)
        if evicted:
            self.out.append("OK " + " ".join(evicted))
        else:
            self.out.append("OK")

    def op_get(self, t, key):
        e = self.store.get(key)
        if e is None:
            self.misses += 1
            self.out.append("MISS")
            return
        self.commit(e, t)
        e.cnt += 1
        e.last = t
        self.refresh(e)
        self.hits += 1
        self.out.append("HIT %d" % e.size)

    def op_touch(self, t, key, ttl):
        e = self.store.get(key)
        if e is None:
            self.out.append("MISS")
            return
        self.set_exp(e, t + ttl if ttl > 0 else None)
        self.out.append("OK")

    def op_del(self, key):
        e = self.store.get(key)
        if e is None:
            self.out.append("MISS")
            return
        self.remove(e)
        self.out.append("OK")

    def op_pin(self, t, key):
        e = self.store.get(key)
        if e is None:
            self.out.append("MISS")
            return
        if not e.pinned:
            self.commit(e, t)
            e.pinned = True
            self.pinned_n += 1
            self.pinned_bytes += e.size
            self.refresh(e)
        self.out.append("OK")

    def op_unpin(self, t, key):
        e = self.store.get(key)
        if e is None:
            self.out.append("MISS")
            return
        if e.pinned:
            self.commit(e, t)
            e.pinned = False
            self.pinned_n -= 1
            self.pinned_bytes -= e.size
            self.refresh(e)
        self.out.append("OK")

    def op_rename(self, old, new):
        e = self.store.get(old)
        if e is None:
            self.out.append("MISS")
            return
        if old != new:
            f = self.store.get(new)
            if f is not None:
                self.remove(f)
            del self.store[old]
            e.key = new
            self.store[new] = e
        self.out.append("OK")

    def op_stat(self):
        self.out.append("%d %d %d %d %d %d %d" % (
            len(self.store), self.total, self.pinned_n,
            self.hits, self.misses, self.evicted, self.expired))

    def op_dump(self, n):
        evh = self.evh
        got = []
        while len(got) < n and evh:
            item = heappop(evh)
            obj = item[4]
            if obj.alive and obj.ver == item[5] and not obj.pinned:
                got.append(item)
        for item in got:
            heappush(evh, item)
        self.out.append("DUMP" + "".join(
            " %s:%d" % (it[4].key, it[4].cnt) for it in got))


def main():
    data = sys.stdin.read().split("\n")
    n_lines = len(data)
    pos = 0
    while pos < n_lines and not data[pos].strip():
        pos += 1
    if pos >= n_lines:
        return
    hdr = data[pos].split()
    pos += 1
    N = int(hdr[0])
    C = int(hdr[1])
    W = int(hdr[2])
    cache = Cache(C, W)
    done = 0
    for i in range(pos, n_lines):
        if done >= N:
            break
        parts = data[i].split()
        if not parts:
            continue
        done += 1
        t = int(parts[0])
        op = parts[1].upper()
        cache.advance(t)
        if op == "SET":
            ttl = int(parts[4]) if len(parts) > 4 else None
            cache.op_set(t, parts[2], int(parts[3]), ttl)
        elif op == "GET":
            cache.op_get(t, parts[2])
        elif op == "TOUCH":
            cache.op_touch(t, parts[2], int(parts[3]))
        elif op == "DEL":
            cache.op_del(parts[2])
        elif op == "PIN":
            cache.op_pin(t, parts[2])
        elif op == "UNPIN":
            cache.op_unpin(t, parts[2])
        elif op == "RENAME":
            cache.op_rename(parts[2], parts[3])
        elif op == "STAT":
            cache.op_stat()
        elif op == "DUMP":
            cache.op_dump(int(parts[2]))
    if cache.out:
        sys.stdout.write("\n".join(cache.out) + "\n")


main()
