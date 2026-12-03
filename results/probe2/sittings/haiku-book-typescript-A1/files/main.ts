export {};

type Side = "B" | "S";
type Kind = "LIM" | "MKT" | "IOC" | "FOK" | "POST" | "ICE";

class Level {
  readonly price: number;
  head: Order | null = null;
  tail: Order | null = null;
  count = 0;
  shown = 0n;
  total = 0n;
  readonly byTrader = new Map<string, bigint>();

  constructor(price: number) {
    this.price = price;
  }
}

class Order {
  readonly id: string;
  readonly trader: string;
  readonly side: Side;
  readonly kind: Kind;
  readonly price: number;
  readonly peak: bigint;
  total: bigint;
  shown: bigint;
  prev: Order | null;
  next: Order | null;
  level: Level | null;

  constructor(
    id: string,
    trader: string,
    side: Side,
    kind: Kind,
    price: number,
    total: bigint,
    peak: bigint
  ) {
    this.id = id;
    this.trader = trader;
    this.side = side;
    this.kind = kind;
    this.price = price;
    this.total = total;
    this.peak = peak;
    this.shown = 0n;
    this.prev = null;
    this.next = null;
    this.level = null;
  }
}

function addTrader(L: Level, trader: string, delta: bigint): void {
  const cur = L.byTrader.get(trader) ?? 0n;
  const nv = cur + delta;
  if (nv === 0n) {
    L.byTrader.delete(trader);
  } else {
    L.byTrader.set(trader, nv);
  }
}

// One side of the book. Price levels live in a map; a heap of prices with
// lazy deletion gives the best level. Invariant: every live level has at
// least one entry in the heap (entries may be stale or duplicated).
class SideBook {
  readonly isBid: boolean;
  readonly levels = new Map<number, Level>();
  private readonly heap: number[] = [];

  constructor(isBid: boolean) {
    this.isBid = isBid;
  }

  // true if a should be closer to the top than b
  private before(a: number, b: number): boolean {
    return this.isBid ? a > b : a < b;
  }

  private pushHeap(p: number): void {
    const h = this.heap;
    h.push(p);
    let i = h.length - 1;
    while (i > 0) {
      const parent = (i - 1) >> 1;
      if (!this.before(h[i], h[parent])) break;
      const tmp = h[i];
      h[i] = h[parent];
      h[parent] = tmp;
      i = parent;
    }
  }

  private popHeap(): void {
    const h = this.heap;
    const last = h.pop();
    if (last === undefined || h.length === 0) return;
    h[0] = last;
    const n = h.length;
    let i = 0;
    for (;;) {
      const l = 2 * i + 1;
      const r = l + 1;
      let best = i;
      if (l < n && this.before(h[l], h[best])) best = l;
      if (r < n && this.before(h[r], h[best])) best = r;
      if (best === i) break;
      const tmp = h[i];
      h[i] = h[best];
      h[best] = tmp;
      i = best;
    }
  }

  // Best live level, or undefined if the side is empty.
  best(): Level | undefined {
    while (this.heap.length > 0) {
      const L = this.levels.get(this.heap[0]);
      if (L !== undefined) return L;
      this.popHeap();
    }
    return undefined;
  }

  getOrCreate(price: number): Level {
    let L = this.levels.get(price);
    if (L === undefined) {
      L = new Level(price);
      this.levels.set(price, L);
      this.pushHeap(price);
    }
    return L;
  }

  // True if levels that cross the price limit, taken best first, hold at
  // least `need` quantity not belonging to `trader` (hidden counts).
  fillable(need: bigint, trader: string, crosses: (p: number) => boolean): boolean {
    const picked: Level[] = [];
    let sum = 0n;
    let ok = false;
    let last = NaN;
    for (;;) {
      const L = this.best();
      if (L === undefined || !crosses(L.price)) break;
      this.popHeap();
      if (L.price === last) continue; // duplicate heap entry
      last = L.price;
      picked.push(L);
      sum += L.total - (L.byTrader.get(trader) ?? 0n);
      if (sum >= need) {
        ok = true;
        break;
      }
    }
    for (const L of picked) this.pushHeap(L.price);
    return ok;
  }

  // Up to n best live levels, best first.
  top(n: number): Level[] {
    const picked: Level[] = [];
    let last = NaN;
    while (picked.length < n) {
      const L = this.best();
      if (L === undefined) break;
      this.popHeap();
      if (L.price === last) continue; // duplicate heap entry
      last = L.price;
      picked.push(L);
    }
    for (const L of picked) this.pushHeap(L.price);
    return picked;
  }
}

class Engine {
  readonly bids = new SideBook(true);
  readonly asks = new SideBook(false);
  readonly orders = new Map<string, Order>();
  readonly out: string[] = [];

  sideOf(s: Side): SideBook {
    return s === "B" ? this.bids : this.asks;
  }

  opposite(s: Side): SideBook {
    return s === "B" ? this.asks : this.bids;
  }

  // Append o to the back of level L.
  append(L: Level, o: Order): void {
    o.level = L;
    o.prev = L.tail;
    o.next = null;
    if (L.tail !== null) {
      L.tail.next = o;
    } else {
      L.head = o;
    }
    L.tail = o;
    L.count++;
    L.shown += o.shown;
    L.total += o.total;
    addTrader(L, o.trader, o.total);
  }

  // Unlink o from its level. The level is returned and kept even if empty.
  detach(o: Order): Level {
    const L = o.level as Level;
    if (o.prev !== null) {
      o.prev.next = o.next;
    } else {
      L.head = o.next;
    }
    if (o.next !== null) {
      o.next.prev = o.prev;
    } else {
      L.tail = o.prev;
    }
    o.prev = null;
    o.next = null;
    o.level = null;
    L.count--;
    L.shown -= o.shown;
    L.total -= o.total;
    addTrader(L, o.trader, -o.total);
    return L;
  }

  // Take a resting order out of the book entirely.
  remove(o: Order): void {
    const L = this.detach(o);
    if (L.count === 0) {
      this.sideOf(o.side).levels.delete(L.price);
    }
    this.orders.delete(o.id);
  }

  // Rest o (o.shown already set) at the back of its price level.
  rest(o: Order): void {
    const L = this.sideOf(o.side).getOrCreate(o.price);
    this.append(L, o);
    this.orders.set(o.id, o);
  }

  // Change shown and total of a resting order in place.
  adjust(o: Order, dShown: bigint, dTotal: bigint): void {
    const L = o.level as Level;
    o.shown += dShown;
    o.total += dTotal;
    L.shown += dShown;
    L.total += dTotal;
    addTrader(L, o.trader, dTotal);
  }

  // Match incoming order o against the opposite side.
  match(o: Order, opp: SideBook, crosses: (p: number) => boolean): void {
    while (o.total > 0n) {
      const L = opp.best();
      if (L === undefined || !crosses(L.price)) return;
      const r = L.head as Order;
      if (r.trader === o.trader) {
        this.out.push(`X ${r.id} ${r.total}`);
        this.remove(r);
        continue;
      }
      const t = o.total < r.shown ? o.total : r.shown;
      this.out.push(`T ${o.id} ${r.id} ${L.price} ${t}`);
      o.total -= t;
      this.adjust(r, -t, -t);
      if (r.total === 0n) {
        this.remove(r);
      } else if (r.shown === 0n) {
        // iceberg: shown part used up, show next part at the back of the queue
        const L2 = this.detach(r);
        r.shown = r.peak < r.total ? r.peak : r.total;
        this.append(L2, r);
      }
    }
  }

  // Handle an incoming order (NEW, or a MOD that re-enters) that is not in the book.
  incoming(o: Order): void {
    const opp = this.opposite(o.side);
    const crosses = (p: number): boolean =>
      o.kind === "MKT" || (o.side === "B" ? p <= o.price : p >= o.price);

    if (o.kind === "POST") {
      const b = opp.best();
      if (b !== undefined && crosses(b.price)) {
        this.out.push(`K ${o.id}`);
        return;
      }
    } else if (o.kind === "FOK") {
      if (!opp.fillable(o.total, o.trader, crosses)) {
        this.out.push(`K ${o.id}`);
        return;
      }
    }

    this.match(o, opp, crosses);
    if (o.total === 0n) return;

    if (o.kind === "MKT" || o.kind === "IOC") {
      this.out.push(`D ${o.id} ${o.total}`);
      return;
    }

    // LIM, POST, ICE rest in the book
    o.shown = o.kind === "ICE" && o.peak < o.total ? o.peak : o.total;
    this.rest(o);
    this.out.push(`R ${o.id} ${o.total}`);
  }

  newOrder(
    id: string,
    trader: string,
    side: Side,
    kind: Kind,
    price: number,
    qty: bigint,
    peak: bigint
  ): void {
    if (this.orders.has(id)) {
      this.out.push(`E ${id}`);
      return;
    }
    const o = new Order(id, trader, side, kind, price, qty, kind === "ICE" ? peak : qty);
    this.incoming(o);
  }

  cancel(id: string): void {
    const o = this.orders.get(id);
    if (o === undefined) {
      this.out.push(`E ${id}`);
      return;
    }
    this.out.push(`C ${id} ${o.total}`);
    this.remove(o);
  }

  modify(id: string, price: number, qty: bigint): void {
    const o = this.orders.get(id);
    if (o === undefined) {
      this.out.push(`E ${id}`);
      return;
    }
    if (price === o.price && qty <= o.total) {
      // keeps its place: hidden part is reduced first, then shown part
      const newShown = o.shown < qty ? o.shown : qty;
      this.adjust(o, newShown - o.shown, qty - o.total);
      this.out.push(`M ${id} ${qty}`);
      return;
    }
    // taken out and comes in again as a new incoming order
    const kind = o.kind;
    const trader = o.trader;
    const side = o.side;
    const peak = o.peak < qty ? o.peak : qty;
    this.remove(o);
    const n = new Order(id, trader, side, kind, price, qty, peak);
    this.incoming(n);
  }

  top(n: number): void {
    const bids = this.bids.top(n);
    const asks = this.asks.top(n);
    let line = "TOP";
    for (const L of bids) {
      line += ` ${L.price}:${L.shown}:${L.count}`;
    }
    line += " |";
    for (const L of asks) {
      line += ` ${L.price}:${L.shown}:${L.count}`;
    }
    this.out.push(line);
  }
}

function runProgram(text: string): void {
  const lines = text.split("\n");
  let li = 0;
  const nextLine = (): string | null => {
    while (li < lines.length) {
      const s = lines[li++].trim();
      if (s.length > 0) return s;
    }
    return null;
  };

  const header = nextLine();
  if (header === null) return;
  const count = parseInt(header, 10);

  const eng = new Engine();
  for (let i = 0; i < count; i++) {
    const line = nextLine();
    if (line === null) break;
    const f = line.split(/\s+/);
    switch (f[0]) {
      case "NEW":
        eng.newOrder(
          f[1],
          f[2],
          f[3] as Side,
          f[4] as Kind,
          Number(f[5]),
          BigInt(f[6]),
          f.length > 7 ? BigInt(f[7]) : 0n
        );
        break;
      case "CXL":
        eng.cancel(f[1]);
        break;
      case "MOD":
        eng.modify(f[1], Number(f[2]), BigInt(f[3]));
        break;
      case "TOP":
        eng.top(parseInt(f[1], 10));
        break;
      default:
        break;
    }
  }

  process.stdout.write(eng.out.length > 0 ? eng.out.join("\n") + "\n" : "");
}

const chunks: Buffer[] = [];
process.stdin.on("data", (chunk: Buffer) => {
  chunks.push(chunk);
});
process.stdin.on("end", () => {
  runProgram(Buffer.concat(chunks).toString("utf8"));
});
