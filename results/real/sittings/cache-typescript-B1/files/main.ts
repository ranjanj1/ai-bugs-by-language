import { readFileSync } from "node:fs";

// ---------------------------------------------------------------------------
// Data model
//
// A use count is stored together with its base time: (c, b) means "the count
// is c as of time b". The count seen at time T is c >> floor((T - b) / W).
// Halving composes (floor(floor(c/2)/2) = floor(c/4) and the base moves by the
// same number of whole periods), so the result does not depend on how often
// the count was looked at.
//
// Eviction candidates (unpinned entries) live in an indexed min-heap keyed by
// (faded count, last use, order). A faded count only changes at boundaries
// b + j*W, so each entry with a positive count has one pending "fade event"
// at its next boundary. Processing these events before each command keeps the
// heap keys equal to the counts at the current time.
// ---------------------------------------------------------------------------

interface Entry {
  key: string;
  size: number;
  exp: number; // expiry time, -1 when there is none
  c: number; // use count as of base time b
  b: number; // base time
  last: number; // time of last use
  order: number; // creation order number
  pinned: boolean;
  f: number; // faded count at the current time (kept current for candidates)
  alive: boolean;
  gen: number; // bumped whenever (c, b) changes; invalidates old fade events
  pos: number; // index in the candidate heap, -1 if not in it
}

interface FadeEv {
  time: number;
  e: Entry;
  gen: number;
}

interface ExpEv {
  time: number;
  e: Entry;
}

// Eviction priority: smaller is evicted first.
function less(x: Entry, y: Entry): boolean {
  if (x.f !== y.f) return x.f < y.f;
  if (x.last !== y.last) return x.last < y.last;
  return x.order < y.order;
}

// floor(x / y) for integers 0 <= x < 2^53 and y >= 1, exact.
function fdiv(x: number, y: number): number {
  let q = Math.floor(x / y);
  while (q * y > x) q--;
  while ((q + 1) * y <= x) q++;
  return q;
}

// c halved k times (rounding down each time).
function shiftRight(c: number, k: number): number {
  if (k >= 53) return 0;
  return Math.floor(c / 2 ** k);
}

// Generic binary min-heap.
class MinHeap<T> {
  readonly a: T[] = [];
  constructor(private readonly lt: (x: T, y: T) => boolean) {}

  get size(): number {
    return this.a.length;
  }

  top(): T {
    return this.a[0];
  }

  push(x: T): void {
    const a = this.a;
    a.push(x);
    let i = a.length - 1;
    while (i > 0) {
      const p = (i - 1) >> 1;
      if (!this.lt(a[i], a[p])) break;
      const tmp = a[i];
      a[i] = a[p];
      a[p] = tmp;
      i = p;
    }
  }

  pop(): T {
    const a = this.a;
    const top = a[0];
    const last = a.pop() as T;
    if (a.length > 0) {
      a[0] = last;
      const n = a.length;
      let i = 0;
      for (;;) {
        const l = 2 * i + 1;
        const r = l + 1;
        let m = i;
        if (l < n && this.lt(a[l], a[m])) m = l;
        if (r < n && this.lt(a[r], a[m])) m = r;
        if (m === i) break;
        const tmp = a[i];
        a[i] = a[m];
        a[m] = tmp;
        i = m;
      }
    }
    return top;
  }
}

// Indexed min-heap of entries (ordered by `less`), supporting removal and
// key updates through each entry's `pos` field.
class CandHeap {
  readonly a: Entry[] = [];

  get size(): number {
    return this.a.length;
  }

  push(e: Entry): void {
    e.pos = this.a.length;
    this.a.push(e);
    this.siftUp(e.pos);
  }

  pop(): Entry {
    const top = this.a[0];
    this.remove(top);
    return top;
  }

  remove(e: Entry): void {
    const i = e.pos;
    e.pos = -1;
    const last = this.a.pop() as Entry;
    if (i < this.a.length) {
      this.a[i] = last;
      last.pos = i;
      this.fix(i);
    }
  }

  fix(i: number): void {
    const j = this.siftUp(i);
    this.siftDown(j);
  }

  private swap(i: number, j: number): void {
    const a = this.a;
    const x = a[i];
    a[i] = a[j];
    a[j] = x;
    a[i].pos = i;
    a[j].pos = j;
  }

  private siftUp(i: number): number {
    const a = this.a;
    while (i > 0) {
      const p = (i - 1) >> 1;
      if (!less(a[i], a[p])) break;
      this.swap(i, p);
      i = p;
    }
    return i;
  }

  private siftDown(i: number): void {
    const a = this.a;
    const n = a.length;
    for (;;) {
      const l = 2 * i + 1;
      const r = l + 1;
      let m = i;
      if (l < n && less(a[l], a[m])) m = l;
      if (r < n && less(a[r], a[m])) m = r;
      if (m === i) return;
      this.swap(i, m);
      i = m;
    }
  }
}

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

const input = readFileSync(0, "utf8");
const lines = input.split("\n");
let lineIdx = 0;

function nextLine(): string | null {
  while (lineIdx < lines.length) {
    const s = lines[lineIdx++].trim();
    if (s.length > 0) return s;
  }
  return null;
}

const header = (nextLine() ?? "0 1 1").split(/\s+/).map(Number);
const N = header[0];
const C = header[1];
const W = header[2];

const entries = new Map<string, Entry>();
const cand = new CandHeap();
const fadeQ = new MinHeap<FadeEv>((x, y) => x.time < y.time);
const expQ = new MinHeap<ExpEv>((x, y) => x.time < y.time);

let totalSize = 0;
let pinnedSize = 0;
let pinnedCount = 0;
let hits = 0;
let misses = 0;
let evictedCount = 0;
let expiredCount = 0;
let orderCounter = 0;

// Remove an entry from every structure.
function removeEntry(e: Entry): void {
  e.alive = false;
  if (e.pos >= 0) cand.remove(e);
  entries.delete(e.key);
  totalSize -= e.size;
  if (e.pinned) {
    pinnedSize -= e.size;
    pinnedCount--;
  }
}

function setExp(e: Entry, exp: number): void {
  e.exp = exp;
  if (exp >= 0) expQ.push({ time: exp, e });
}

function scheduleFade(e: Entry, time: number): void {
  fadeQ.push({ time, e, gen: e.gen });
}

// Count of e as seen at time t (no state change).
function fadedAt(e: Entry, t: number): number {
  return shiftRight(e.c, fdiv(t - e.b, W));
}

// Apply a use of e at time t: fade, add one, record last use.
function useEntry(e: Entry, t: number): void {
  const k = fdiv(t - e.b, W);
  const f = shiftRight(e.c, k);
  e.c = f + 1;
  e.b += k * W;
  e.last = t;
  e.f = e.c;
  e.gen++;
  if (e.pos >= 0) cand.fix(e.pos);
  scheduleFade(e, e.b + W);
}

// Remove entries whose expiry time is at or before t.
function processExpiry(t: number): void {
  while (expQ.size > 0 && expQ.top().time <= t) {
    const ev = expQ.pop();
    const e = ev.e;
    if (e.alive && e.exp === ev.time) {
      removeEntry(e);
      expiredCount++;
    }
  }
}

// Bring candidate keys up to time t by processing every halving boundary <= t.
function processFades(t: number): void {
  while (fadeQ.size > 0 && fadeQ.top().time <= t) {
    const ev = fadeQ.pop();
    const e = ev.e;
    if (!e.alive || ev.gen !== e.gen) continue;
    const j = (ev.time - e.b) / W; // exact: boundaries are b + j*W
    const f = shiftRight(e.c, j);
    e.f = f;
    if (e.pos >= 0) cand.fix(e.pos);
    if (f > 0) scheduleFade(e, ev.time + W);
  }
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

const out: string[] = [];

for (let n = 0; n < N; n++) {
  const line = nextLine();
  if (line === null) break;
  const parts = line.split(/\s+/);
  const t = Number(parts[0]);
  const op = parts[1];

  processExpiry(t);
  processFades(t);

  switch (op) {
    case "SET": {
      const key = parts[2];
      const size = Number(parts[3]);
      const ttl = parts.length > 4 ? Number(parts[4]) : 0;
      const exp = ttl > 0 ? t + ttl : -1;
      const self = entries.get(key);

      if (self) {
        const selfSize = self.size;
        const selfPinnedSize = self.pinned ? selfSize : 0;
        // Everything except this entry must fit alongside the new size,
        // once the unpinned others are evicted.
        if (pinnedSize - selfPinnedSize + size > C) {
          out.push("REJECT");
          break;
        }
        const evicted: string[] = [];
        if (self.pos >= 0) cand.remove(self); // the set entry is never evicted
        while (totalSize - selfSize + size > C) {
          const v = cand.pop();
          evicted.push(v.key);
          removeEntry(v);
          evictedCount++;
        }
        const k = fdiv(t - self.b, W);
        const f = shiftRight(self.c, k);
        self.c = f + 1;
        self.b += k * W;
        self.last = t;
        self.gen++;
        totalSize += size - selfSize;
        if (self.pinned) pinnedSize += size - selfSize;
        self.size = size;
        setExp(self, exp);
        self.f = self.c;
        if (!self.pinned) cand.push(self);
        scheduleFade(self, self.b + W);
        out.push(["OK", ...evicted].join(" "));
      } else {
        if (pinnedSize + size > C) {
          out.push("REJECT");
          break;
        }
        const evicted: string[] = [];
        while (totalSize + size > C) {
          const v = cand.pop();
          evicted.push(v.key);
          removeEntry(v);
          evictedCount++;
        }
        const e: Entry = {
          key,
          size,
          exp: -1,
          c: 1,
          b: t,
          last: t,
          order: ++orderCounter,
          pinned: false,
          f: 1,
          alive: true,
          gen: 0,
          pos: -1,
        };
        entries.set(key, e);
        totalSize += size;
        setExp(e, exp);
        cand.push(e);
        scheduleFade(e, t + W);
        out.push(["OK", ...evicted].join(" "));
      }
      break;
    }

    case "GET": {
      const e = entries.get(parts[2]);
      if (e) {
        hits++;
        out.push("HIT " + e.size);
        useEntry(e, t);
      } else {
        misses++;
        out.push("MISS");
      }
      break;
    }

    case "TOUCH": {
      const e = entries.get(parts[2]);
      const ttl = Number(parts[3]);
      if (e) {
        setExp(e, ttl > 0 ? t + ttl : -1);
        out.push("OK");
      } else {
        out.push("MISS");
      }
      break;
    }

    case "DEL": {
      const e = entries.get(parts[2]);
      if (e) {
        removeEntry(e);
        out.push("OK");
      } else {
        out.push("MISS");
      }
      break;
    }

    case "PIN": {
      const e = entries.get(parts[2]);
      if (e) {
        if (!e.pinned) {
          e.pinned = true;
          pinnedSize += e.size;
          pinnedCount++;
          if (e.pos >= 0) cand.remove(e);
        }
        out.push("OK");
      } else {
        out.push("MISS");
      }
      break;
    }

    case "UNPIN": {
      const e = entries.get(parts[2]);
      if (e) {
        if (e.pinned) {
          e.pinned = false;
          pinnedSize -= e.size;
          pinnedCount--;
          e.f = fadedAt(e, t);
          cand.push(e);
        }
        out.push("OK");
      } else {
        out.push("MISS");
      }
      break;
    }

    case "RENAME": {
      const oldKey = parts[2];
      const newKey = parts[3];
      const e = entries.get(oldKey);
      if (!e) {
        out.push("MISS");
      } else if (oldKey !== newKey) {
        const other = entries.get(newKey);
        if (other) removeEntry(other);
        entries.delete(oldKey);
        e.key = newKey;
        entries.set(newKey, e);
        out.push("OK");
      } else {
        out.push("OK");
      }
      break;
    }

    case "STAT": {
      out.push(
        [
          entries.size,
          totalSize,
          pinnedCount,
          hits,
          misses,
          evictedCount,
          expiredCount,
        ].join(" "),
      );
      break;
    }

    case "DUMP": {
      const want = Number(parts[2]);
      const res = ["DUMP"];
      const arr = cand.a;
      if (want > 0 && arr.length > 0) {
        // Walk the heap best-first: a frontier of indices ordered by key.
        const frontier = new MinHeap<number>((x, y) => less(arr[x], arr[y]));
        frontier.push(0);
        for (let i = 0; i < want && frontier.size > 0; i++) {
          const idx = frontier.pop();
          const e = arr[idx];
          res.push(e.key + ":" + e.f);
          const l = 2 * idx + 1;
          const r = l + 1;
          if (l < arr.length) frontier.push(l);
          if (r < arr.length) frontier.push(r);
        }
      }
      out.push(res.join(" "));
      break;
    }

    default:
      break;
  }
}

if (out.length > 0) {
  process.stdout.write(out.join("\n") + "\n");
}
