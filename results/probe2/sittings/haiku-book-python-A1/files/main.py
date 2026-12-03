import sys
from bisect import bisect_right
from collections import deque
from heapq import heappush, heappop

LIM, MKT, IOC, FOK, POST, ICE = range(6)
TYPES = {b'LIM': LIM, b'MKT': MKT, b'IOC': IOC, b'FOK': FOK, b'POST': POST, b'ICE': ICE}
BIG = 1 << 80


class Level:
    __slots__ = ('key', 'price', 'q', 'count', 'shown', 'rem')

    def __init__(self, key, price):
        self.key = key
        self.price = price
        self.q = deque()      # entries are (qid, order); valid iff order.alive and order.qid == qid
        self.count = 0        # live orders at this level
        self.shown = 0        # total shown quantity
        self.rem = 0          # total remaining quantity (shown + hidden)


class Order:
    __slots__ = ('id', 'trader', 'is_bid', 'typ', 'price', 'key', 'peak',
                 'shown', 'rem', 'alive', 'qid', 'level')


class SideBook:
    # keys: every possible key of this side, sorted ascending.
    # Bids use key = -price, asks use key = price, so the best level is always the smallest key.
    __slots__ = ('keys', 'idx', 'm', 'heap', 'levels', 'tree', 'ttree')

    def __init__(self, keys):
        self.keys = keys
        self.idx = {k: i + 1 for i, k in enumerate(keys)}
        self.m = len(keys)
        self.heap = []        # min-heap of keys; may hold stale or duplicate entries
        self.levels = {}      # key -> Level (only non-empty levels)
        self.tree = [0] * (self.m + 1)   # Fenwick tree of total remaining per key index
        self.ttree = {}       # trader -> sparse Fenwick tree (dict) of that trader's remaining


class Engine:
    def __init__(self, prices):
        self.bids = SideBook(sorted(-p for p in prices))
        self.asks = SideBook(sorted(prices))
        self.orders = {}      # id -> resting Order
        self.qcounter = 0
        self.out = []

    def _side(self, is_bid):
        return self.bids if is_bid else self.asks

    # ---------- Fenwick helpers ----------

    def _update(self, sb, trader, i, delta):
        if delta == 0:
            return
        m = sb.m
        t = sb.tree
        j = i
        while j <= m:
            t[j] += delta
            j += j & -j
        tt = sb.ttree.get(trader)
        if tt is None:
            tt = {}
            sb.ttree[trader] = tt
        j = i
        while j <= m:
            tt[j] = tt.get(j, 0) + delta
            j += j & -j

    def _avail(self, sb, trader, k):
        # total remaining of resting orders with index <= k that do not belong to trader
        s = 0
        t = sb.tree
        j = k
        while j > 0:
            s += t[j]
            j -= j & -j
        tt = sb.ttree.get(trader)
        if tt:
            j = k
            while j > 0:
                s -= tt.get(j, 0)
                j -= j & -j
        return s

    # ---------- book structure helpers ----------

    def _best(self, sb):
        heap = sb.heap
        levels = sb.levels
        while heap and heap[0] not in levels:
            heappop(heap)
        return heap[0] if heap else None

    def _front(self, lvl):
        q = lvl.q
        while True:
            qid, o = q[0]
            if o.alive and o.qid == qid:
                return o
            q.popleft()

    def _rest(self, o, sb):
        key = o.key
        lvl = sb.levels.get(key)
        if lvl is None:
            lvl = Level(key, o.price)
            sb.levels[key] = lvl
            heappush(sb.heap, key)
        self.qcounter += 1
        o.qid = self.qcounter
        o.alive = True
        o.level = lvl
        lvl.q.append((o.qid, o))
        lvl.count += 1
        lvl.shown += o.shown
        lvl.rem += o.rem
        self._update(sb, o.trader, sb.idx[key], o.rem)
        self.orders[o.id] = o

    def _unrest(self, o, sb):
        lvl = o.level
        o.alive = False
        lvl.count -= 1
        lvl.shown -= o.shown
        lvl.rem -= o.rem
        if o.rem:
            self._update(sb, o.trader, sb.idx[o.key], -o.rem)
        del self.orders[o.id]
        if lvl.count == 0:
            del sb.levels[lvl.key]

    # ---------- matching ----------

    def _match(self, o, L):
        # Match incoming o against opposite side levels with key <= L, best first.
        opp = self.asks if o.is_bid else self.bids
        out = self.out
        while o.rem > 0:
            bk = self._best(opp)
            if bk is None or bk > L:
                break
            lvl = opp.levels[bk]
            r = self._front(lvl)
            if r.trader == o.trader:
                out.append("X %d %d" % (r.id, r.rem))
                self._unrest(r, opp)
                continue
            q = o.rem if o.rem < r.shown else r.shown
            out.append("T %d %d %d %d" % (o.id, r.id, r.price, q))
            o.rem -= q
            r.shown -= q
            r.rem -= q
            lvl.shown -= q
            lvl.rem -= q
            self._update(opp, r.trader, opp.idx[bk], -q)
            if r.shown == 0:
                if r.rem == 0:
                    self._unrest(r, opp)
                else:
                    # iceberg: show next part and move to back of the queue
                    ns = r.peak if r.peak < r.rem else r.rem
                    r.shown = ns
                    lvl.shown += ns
                    self.qcounter += 1
                    r.qid = self.qcounter
                    lvl.q.append((r.qid, r))

    def _rest_new(self, o):
        if o.typ == ICE:
            o.shown = o.peak if o.peak < o.rem else o.rem
        else:
            o.shown = o.rem
        self._rest(o, self._side(o.is_bid))
        self.out.append("R %d %d" % (o.id, o.rem))

    def _submit(self, id_, trader, is_bid, typ, price, qty, peak):
        o = Order()
        o.id = id_
        o.trader = trader
        o.is_bid = is_bid
        o.typ = typ
        o.price = price
        o.key = -price if is_bid else price
        o.peak = peak
        o.rem = qty
        o.shown = 0
        o.alive = False
        o.qid = 0
        o.level = None
        # Limit for crossing: opposite key <= L.  For a buy, L = price; for a sell, L = -price.
        L = BIG if typ == MKT else -o.key
        opp = self.asks if is_bid else self.bids
        out = self.out

        if typ == FOK:
            k = bisect_right(opp.keys, L)
            if self._avail(opp, trader, k) >= qty:
                self._match(o, L)
            else:
                out.append("K %d" % id_)
            return

        if typ == POST:
            bk = self._best(opp)
            if bk is not None and bk <= L:
                out.append("K %d" % id_)
                return
            self._rest_new(o)
            return

        self._match(o, L)
        if o.rem > 0:
            if typ == MKT or typ == IOC:
                out.append("D %d %d" % (id_, o.rem))
            else:
                self._rest_new(o)

    # ---------- commands ----------

    def new(self, id_, trader, is_bid, typ, price, qty, peak):
        if id_ in self.orders:
            self.out.append("E %d" % id_)
            return
        self._submit(id_, trader, is_bid, typ, price, qty, peak)

    def cancel(self, id_):
        o = self.orders.get(id_)
        if o is None:
            self.out.append("E %d" % id_)
            return
        self.out.append("C %d %d" % (id_, o.rem))
        self._unrest(o, self._side(o.is_bid))

    def modify(self, id_, price, qty):
        o = self.orders.get(id_)
        if o is None:
            self.out.append("E %d" % id_)
            return
        sb = self._side(o.is_bid)
        if price == o.price and qty <= o.rem:
            # keeps its place in the queue; hidden part reduced first, then shown part
            lvl = o.level
            newshown = o.shown if qty >= o.shown else qty
            dshown = newshown - o.shown
            drem = qty - o.rem
            o.shown = newshown
            o.rem = qty
            lvl.shown += dshown
            lvl.rem += drem
            self._update(sb, o.trader, sb.idx[o.key], drem)
            self.out.append("M %d %d" % (id_, qty))
        else:
            self._unrest(o, sb)
            peak = min(o.peak, qty) if o.typ == ICE else 0
            self._submit(id_, o.trader, o.is_bid, o.typ, price, qty, peak)

    def _top_levels(self, sb, n):
        heap = sb.heap
        levels = sb.levels
        got = []
        seen = set()
        popped = []
        while heap and len(got) < n:
            k = heappop(heap)
            if k in levels and k not in seen:
                seen.add(k)
                got.append(levels[k])
                popped.append(k)
        for k in popped:
            heappush(heap, k)
        return got

    def top(self, n):
        bids = self._top_levels(self.bids, n)
        asks = self._top_levels(self.asks, n)
        parts = ["TOP"]
        for lv in bids:
            parts.append(" %d:%d:%d" % (lv.price, lv.shown, lv.count))
        parts.append(" |")
        for lv in asks:
            parts.append(" %d:%d:%d" % (lv.price, lv.shown, lv.count))
        return "".join(parts)


def main():
    data = sys.stdin.buffer.read().split()
    if not data:
        return
    total = int(data[0])
    pos = 1
    cmds = []
    prices = set()
    for _ in range(total):
        t = data[pos]
        if t == b'NEW':
            id_ = int(data[pos + 1])
            trader = data[pos + 2]
            is_bid = data[pos + 3] == b'B'
            typ = TYPES[data[pos + 4]]
            price = int(data[pos + 5])
            qty = int(data[pos + 6])
            pos += 7
            peak = 0
            if typ == ICE:
                peak = int(data[pos])
                pos += 1
            if typ != MKT:
                prices.add(price)
            cmds.append((0, id_, trader, is_bid, typ, price, qty, peak))
        elif t == b'CXL':
            cmds.append((1, int(data[pos + 1])))
            pos += 2
        elif t == b'MOD':
            id_ = int(data[pos + 1])
            price = int(data[pos + 2])
            qty = int(data[pos + 3])
            prices.add(price)
            cmds.append((2, id_, price, qty))
            pos += 4
        else:  # TOP
            cmds.append((3, int(data[pos + 1])))
            pos += 2

    eng = Engine(prices)
    for c in cmds:
        k = c[0]
        if k == 0:
            eng.new(c[1], c[2], c[3], c[4], c[5], c[6], c[7])
        elif k == 1:
            eng.cancel(c[1])
        elif k == 2:
            eng.modify(c[1], c[2], c[3])
        else:
            eng.out.append(eng.top(c[1]))

    if eng.out:
        sys.stdout.write("\n".join(eng.out) + "\n")


main()
