import { readFileSync } from "node:fs";

// Totals can exceed 2^53, so every sum is kept as two exact parts:
// value = hi * SPLIT + lo (no carrying needed, both parts stay small).
const SPLIT = 1000000;

interface Order {
  id: number;
  trader: number;
  side: number; // 0 = buy, 1 = sell
  type: string;
  price: number;
  rank: number; // price position on its own side, lower is better
  rem: number;
  shown: number;
  peak: number; // 0 unless iceberg
  prev: Order | null;
  next: Order | null;
}

interface Level {
  price: number;
  head: Order | null;
  tail: Order | null;
  count: number;
  hi: number; // shown total
  lo: number;
}

interface Pair {
  hi: number;
  lo: number;
}

function ctz(x: number): number {
  return 31 - Math.clz32(x & -x);
}

class BitSet {
  layers: Uint32Array[] = [];

  constructor(n: number) {
    let size = n;
    do {
      const words = Math.ceil(size / 32);
      this.layers.push(new Uint32Array(words));
      size = words;
    } while (size > 1);
  }

  set(i: number): void {
    for (const layer of this.layers) {
      const w = i >>> 5;
      const old = layer[w];
      layer[w] = old | (1 << (i & 31));
      if (old !== 0) break;
      i = w;
    }
  }

  clear(i: number): void {
    for (const layer of this.layers) {
      const w = i >>> 5;
      layer[w] &= ~(1 << (i & 31));
      if (layer[w] !== 0) break;
      i = w;
    }
  }

  // smallest set index >= i, or -1
  next(i: number): number {
    let l = 0;
    while (l < this.layers.length) {
      const layer = this.layers[l];
      const w = i >>> 5;
      if (w >= layer.length) return -1;
      const bits = (layer[w] & (-1 << (i & 31))) >>> 0;
      if (bits !== 0) {
        let r = w * 32 + ctz(bits);
        while (l > 0) {
          l--;
          r = r * 32 + ctz(this.layers[l][r]);
        }
        return r;
      }
      i = w + 1;
      l++;
    }
    return -1;
  }
}

function main(): void {
  const lines = readFileSync(0, "utf8").split("\n");
  const n = Number(lines[0]);
  const cmds: string[][] = [];
  for (let i = 1; i <= n; i++) {
    cmds.push((lines[i] ?? "").trim().split(" "));
  }

  // collect prices and trader names
  const priceSet = new Set<number>();
  const traderIds = new Map<string, number>();
  const fokTraders = new Set<number>();
  for (const c of cmds) {
    if (c[0] === "NEW") {
      let t = traderIds.get(c[2]);
      if (t === undefined) {
        t = traderIds.size;
        traderIds.set(c[2], t);
      }
      if (c[4] !== "MKT") priceSet.add(Number(c[5]));
      if (c[4] === "FOK") fokTraders.add(t);
    } else if (c[0] === "MOD") {
      priceSet.add(Number(c[2]));
    }
  }
  const prices = Float64Array.from(priceSet);
  prices.sort();
  const priceIndex = new Map<number, number>();
  for (let i = 0; i < prices.length; i++) priceIndex.set(prices[i], i);
  const P = Math.max(1, prices.length);

  const bits = [new BitSet(P), new BitSet(P)];
  const levels: (Level | undefined)[][] = [new Array(P), new Array(P)];
  // Fenwick trees over rank for full (shown + hidden) quantity
  const fHi = [new Float64Array(P + 1), new Float64Array(P + 1)];
  const fLo = [new Float64Array(P + 1), new Float64Array(P + 1)];
  // sparse Fenwick trees per (trader, side), only for traders that send FOK
  const own = new Map<number, Map<number, Pair>>();
  for (const t of fokTraders) {
    own.set(t * 2, new Map());
    own.set(t * 2 + 1, new Map());
  }
  const resting = new Map<number, Order>();

  let out: string[] = [];
  function print(s: string): void {
    out.push(s);
    if (out.length >= 8192) flush();
  }
  function flush(): void {
    if (out.length === 0) return;
    process.stdout.write(out.join("\n") + "\n");
    out = [];
  }

  function rankOf(side: number, pi: number): number {
    return side === 1 ? pi : P - 1 - pi;
  }

  function addShown(lv: Level, delta: number): void {
    const hi = Math.trunc(delta / SPLIT);
    lv.hi += hi;
    lv.lo += delta - hi * SPLIT;
  }

  function addFull(o: Order, delta: number): void {
    if (delta === 0) return;
    const hi = Math.trunc(delta / SPLIT);
    const lo = delta - hi * SPLIT;
    const a = fHi[o.side];
    const b = fLo[o.side];
    for (let i = o.rank + 1; i <= P; i += i & -i) {
      a[i] += hi;
      b[i] += lo;
    }
    if (own.size === 0) return;
    const m = own.get(o.trader * 2 + o.side);
    if (m === undefined) return;
    for (let i = o.rank + 1; i <= P; i += i & -i) {
      const p = m.get(i);
      if (p === undefined) m.set(i, { hi: hi, lo: lo });
      else {
        p.hi += hi;
        p.lo += lo;
      }
    }
  }

  // can the trader fill qty from side `side` at ranks <= limit?
  function available(side: number, limit: number, trader: number, qty: number): boolean {
    let hi = 0;
    let lo = 0;
    const a = fHi[side];
    const b = fLo[side];
    const m = own.get(trader * 2 + side);
    for (let i = limit + 1; i > 0; i -= i & -i) {
      hi += a[i];
      lo += b[i];
      if (m !== undefined) {
        const p = m.get(i);
        if (p !== undefined) {
          hi -= p.hi;
          lo -= p.lo;
        }
      }
    }
    return hi * SPLIT + lo >= qty;
  }

  function append(lv: Level, o: Order): void {
    o.prev = lv.tail;
    o.next = null;
    if (lv.tail !== null) lv.tail.next = o;
    else lv.head = o;
    lv.tail = o;
  }

  function unlink(lv: Level, o: Order): void {
    if (o.prev !== null) o.prev.next = o.next;
    else lv.head = o.next;
    if (o.next !== null) o.next.prev = o.prev;
    else lv.tail = o.prev;
    o.prev = null;
    o.next = null;
  }

  function insert(o: Order): void {
    let lv = levels[o.side][o.rank];
    if (lv === undefined) {
      lv = { price: o.price, head: null, tail: null, count: 0, hi: 0, lo: 0 };
      levels[o.side][o.rank] = lv;
    }
    append(lv, o);
    lv.count++;
    if (lv.count === 1) bits[o.side].set(o.rank);
    addShown(lv, o.shown);
    addFull(o, o.rem);
    resting.set(o.id, o);
  }

  function remove(o: Order): void {
    const lv = levels[o.side][o.rank]!;
    unlink(lv, o);
    lv.count--;
    addShown(lv, -o.shown);
    addFull(o, -o.rem);
    if (lv.count === 0) {
      bits[o.side].clear(o.rank);
      lv.hi = 0;
      lv.lo = 0;
    }
    resting.delete(o.id);
  }

  function incoming(
    id: number, trader: number, side: number, type: string,
    price: number, qty: number, peak: number,
  ): void {
    const opp = 1 - side;
    let pi = 0;
    let limit = P - 1;
    if (type !== "MKT") {
      pi = priceIndex.get(price)!;
      limit = rankOf(opp, pi);
    }
    let rem = qty;
    if (type === "POST") {
      const best = bits[opp].next(0);
      if (best >= 0 && best <= limit) {
        print("K " + id);
        return;
      }
    } else {
      if (type === "FOK" && !available(opp, limit, trader, qty)) {
        print("K " + id);
        return;
      }
      while (rem > 0) {
        const best = bits[opp].next(0);
        if (best < 0 || best > limit) break;
        const lv = levels[opp][best]!;
        const o = lv.head!;
        if (o.trader === trader) {
          print("X " + o.id + " " + o.rem);
          remove(o);
          continue;
        }
        const t = Math.min(rem, o.shown);
        print("T " + id + " " + o.id + " " + lv.price + " " + t);
        rem -= t;
        o.shown -= t;
        o.rem -= t;
        addShown(lv, -t);
        addFull(o, -t);
        if (o.rem === 0) {
          remove(o);
        } else if (o.shown === 0) {
          o.shown = Math.min(o.peak, o.rem);
          addShown(lv, o.shown);
          if (lv.tail !== o) {
            unlink(lv, o);
            append(lv, o);
          }
        }
      }
    }
    if (rem > 0) {
      if (type === "MKT" || type === "IOC" || type === "FOK") {
        print("D " + id + " " + rem);
      } else {
        insert({
          id: id,
          trader: trader,
          side: side,
          type: type,
          price: price,
          rank: rankOf(side, pi),
          rem: rem,
          shown: type === "ICE" ? Math.min(peak, rem) : rem,
          peak: type === "ICE" ? peak : 0,
          prev: null,
          next: null,
        });
        print("R " + id + " " + rem);
      }
    }
  }

  function total(hi: number, lo: number): string {
    const v = hi * SPLIT + lo;
    if (v < 8e15) return String(v);
    return String(BigInt(hi) * BigInt(SPLIT) + BigInt(lo));
  }

  for (const c of cmds) {
    if (c[0] === "NEW") {
      const id = Number(c[1]);
      if (resting.has(id)) {
        print("E " + id);
        continue;
      }
      const type = c[4];
      incoming(
        id,
        traderIds.get(c[2])!,
        c[3] === "B" ? 0 : 1,
        type,
        Number(c[5]),
        Number(c[6]),
        type === "ICE" ? Number(c[7]) : 0,
      );
    } else if (c[0] === "CXL") {
      const id = Number(c[1]);
      const o = resting.get(id);
      if (o === undefined) {
        print("E " + id);
      } else {
        print("C " + id + " " + o.rem);
        remove(o);
      }
    } else if (c[0] === "MOD") {
      const id = Number(c[1]);
      const o = resting.get(id);
      if (o === undefined) {
        print("E " + id);
        continue;
      }
      const price = Number(c[2]);
      const qty = Number(c[3]);
      if (price === o.price && qty <= o.rem) {
        const lv = levels[o.side][o.rank]!;
        const shown = Math.min(o.shown, qty);
        addShown(lv, shown - o.shown);
        addFull(o, qty - o.rem);
        o.shown = shown;
        o.rem = qty;
        print("M " + id + " " + qty);
      } else {
        remove(o);
        incoming(id, o.trader, o.side, o.type, price, qty, o.type === "ICE" ? Math.min(o.peak, qty) : 0);
      }
    } else if (c[0] === "TOP") {
      const k = Number(c[1]);
      let line = "TOP";
      for (let side = 0; side < 2; side++) {
        if (side === 1) line += " |";
        let r = bits[side].next(0);
        for (let j = 0; j < k && r >= 0; j++) {
          const lv = levels[side][r]!;
          line += " " + lv.price + ":" + total(lv.hi, lv.lo) + ":" + lv.count;
          r = bits[side].next(r + 1);
        }
      }
      print(line);
    }
  }
  flush();
}

main();
