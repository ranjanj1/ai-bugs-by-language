import { readFileSync } from "node:fs";

// ---------------------------------------------------------------------------
// Data types
// ---------------------------------------------------------------------------

interface Entry {
  key: string;
  size: number;
  exp: number; // expiry time, Infinity = no expiry
  cnt: number; // use count as stored at base time
  base: number; // base time (faded lazily)
  lastUse: number;
  pin: boolean;
  ord: number; // order number (creation sequence)
  curEff: number; // faded count at current time; valid while in H
  hidx: number; // index in eviction heap H, -1 if not in H
  ver: number; // bumped on every use; invalidates old fade events
  alive: boolean;
}

interface FadeEv {
  time: number;
  e: Entry;
  ver: number;
}

interface ExpEv {
  time: number;
  e: Entry;
}

class MinHeap<T> {
  private readonly a: T[] = [];
  private readonly lt: (x: T, y: T) => boolean;

  constructor(lt: (x: T, y: T) => boolean) {
    this.lt = lt;
  }

  get length(): number {
    return this.a.length;
  }

  peek(): T {
    return this.a[0];
  }

  push(x: T): void {
    const a = this.a;
    let i = a.length;
    a.push(x);
    while (i > 0) {
      const p = (i - 1) >> 1;
      if (!this.lt(x, a[p])) break;
      a[i] = a[p];
      i = p;
    }
    a[i] = x;
  }

  pop(): T {
    const a = this.a;
    const top = a[0];
    const last = a.pop() as T;
    const n = a.length;
    if (n > 0) {
      let i = 0;
      for (;;) {
        let c = 2 * i + 1;
        if (c >= n) break;
        if (c + 1 < n && this.lt(a[c + 1], a[c])) c++;
        if (!this.lt(a[c], last)) break;
        a[i] = a[c];
        i = c;
      }
      a[i] = last;
    }
    return top;
  }
}

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

let W = 1; // half-life in seconds
let C = 0; // capacity in bytes

const map = new Map<string, Entry>();

// Eviction heap: unpinned, alive entries, ordered by
// (faded count, last use, order number). Min is the next eviction victim.
const H: Entry[] = [];

// Fade events: at base + j*W the faded count of an entry may change.
const fadeQ = new MinHeap<FadeEv>((x, y) => x.time < y.time);
// Expiry events.
const expQ = new MinHeap<ExpEv>((x, y) => x.time < y.time);

let total = 0; // sum of sizes of all alive entries
let pinnedSum = 0; // sum of sizes of pinned entries
let pinnedCount = 0;
let hits = 0;
let misses = 0;
let evictedCnt = 0;
let expiredCnt = 0;
let nextOrd = 1;

// ---------------------------------------------------------------------------
// Fading
// ---------------------------------------------------------------------------

// Faded use count of e at time t (t >= e.base). Equivalent to applying the
// halvings lazily, because halvings compose: floor(floor(c/2^a)/2^b) = floor(c/2^(a+b)).
function effAt(e: Entry, t: number): number {
  const d = t - e.base;
  const k = (d - (d % W)) / W; // exact integer number of full W periods
  return k >= 60 ? 0 : Math.floor(e.cnt / Math.pow(2, k));
}

// Schedule the times at which the faded count can change: base + j*W for
// j = 1..bitlength(cnt). Beyond that the count is 0 and stays 0.
function scheduleFade(e: Entry): void {
  let bits = 0;
  for (let c = e.cnt; c > 0; c = Math.floor(c / 2)) bits++;
  for (let j = 1; j <= bits; j++) {
    fadeQ.push({ time: e.base + j * W, e, ver: e.ver });
  }
}

// ---------------------------------------------------------------------------
// Eviction heap H
// ---------------------------------------------------------------------------

function hLess(a: Entry, b: Entry): boolean {
  if (a.curEff !== b.curEff) return a.curEff < b.curEff;
  if (a.lastUse !== b.lastUse) return a.lastUse < b.lastUse;
  return a.ord < b.ord;
}

function hUp(i: number): void {
  const x = H[i];
  while (i > 0) {
    const p = (i - 1) >> 1;
    const y = H[p];
    if (!hLess(x, y)) break;
    H[i] = y;
    y.hidx = i;
    i = p;
  }
  H[i] = x;
  x.hidx = i;
}

function hDown(i: number): void {
  const x = H[i];
  const n = H.length;
  for (;;) {
    let c = 2 * i + 1;
    if (c >= n) break;
    if (c + 1 < n && hLess(H[c + 1], H[c])) c++;
    if (!hLess(H[c], x)) break;
    H[i] = H[c];
    H[i].hidx = i;
    i = c;
  }
  H[i] = x;
  x.hidx = i;
}

function hFix(i: number): void {
  if (i > 0 && hLess(H[i], H[(i - 1) >> 1])) hUp(i);
  else hDown(i);
}

function hInsert(e: Entry): void {
  H.push(e);
  hUp(H.length - 1);
}

function hRemoveAt(i: number): void {
  H[i].hidx = -1;
  const last = H.pop() as Entry;
  if (i < H.length) {
    H[i] = last;
    last.hidx = i;
    hFix(i);
  }
}

// ---------------------------------------------------------------------------
// Entry operations
// ---------------------------------------------------------------------------

// Remove an entry completely (expiry, eviction, DEL, RENAME overwrite).
function removeEntry(e: Entry): void {
  e.alive = false;
  map.delete(e.key);
  if (e.hidx >= 0) hRemoveAt(e.hidx);
  total -= e.size;
  if (e.pin) {
    pinnedSum -= e.size;
    pinnedCount--;
  }
}

// Register a use of e at time t: fade, add one, set last use and base.
function useEntry(e: Entry, t: number): void {
  if (e.hidx >= 0) hRemoveAt(e.hidx);
  const d = t - e.base;
  const r = d % W;
  const k = (d - r) / W;
  const eff = k >= 60 ? 0 : Math.floor(e.cnt / Math.pow(2, k));
  e.cnt = eff + 1;
  e.base = t - r; // base moves on by k*W
  e.lastUse = t;
  e.ver++;
  scheduleFade(e);
  if (!e.pin) {
    e.curEff = e.cnt; // at time t the faded count equals cnt
    hInsert(e);
  }
}

// Process all expiry events due at time t.
function processExpiry(t: number): void {
  while (expQ.length > 0 && expQ.peek().time <= t) {
    const ev = expQ.pop();
    const e = ev.e;
    if (e.alive && e.exp === ev.time) {
      removeEntry(e);
      expiredCnt++;
    }
  }
}

// Process all fade events due at time t: refresh eviction keys.
function processFade(t: number): void {
  while (fadeQ.length > 0 && fadeQ.peek().time <= t) {
    const ev = fadeQ.pop();
    const e = ev.e;
    if (!e.alive || e.ver !== ev.ver || e.pin || e.hidx < 0) continue;
    const eff = effAt(e, t);
    if (eff !== e.curEff) {
      e.curEff = eff;
      hFix(e.hidx);
    }
  }
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

function doSet(
  t: number,
  key: string,
  size: number,
  ttl: number | null,
  out: string[],
): void {
  const old = map.get(key);
  const oldSize = old !== undefined ? old.size : 0;
  const pinnedOthers = pinnedSum - (old !== undefined && old.pin ? old.size : 0);

  // Even evicting every evictable entry cannot make room: reject, change nothing.
  if (pinnedOthers + size > C) {
    out.push("REJECT");
    return;
  }

  // The entry being set must never be evicted by its own SET.
  if (old !== undefined && old.hidx >= 0) hRemoveAt(old.hidx);

  const evicted: string[] = [];
  while (total - oldSize + size > C && H.length > 0) {
    const v = H[0];
    hRemoveAt(0);
    removeEntry(v);
    evicted.push(v.key);
    evictedCnt++;
  }

  const exp = ttl === null ? Infinity : t + ttl;
  if (old !== undefined) {
    total += size - oldSize;
    if (old.pin) pinnedSum += size - oldSize;
    old.size = size;
    old.exp = exp;
    if (exp !== Infinity) expQ.push({ time: exp, e: old });
    useEntry(old, t);
  } else {
    const e: Entry = {
      key,
      size,
      exp,
      cnt: 1,
      base: t,
      lastUse: t,
      pin: false,
      ord: nextOrd++,
      curEff: 1,
      hidx: -1,
      ver: 0,
      alive: true,
    };
    map.set(key, e);
    total += size;
    if (exp !== Infinity) expQ.push({ time: exp, e });
    scheduleFade(e);
    hInsert(e);
  }

  out.push(evicted.length === 0 ? "OK" : "OK " + evicted.join(" "));
}

function dumpLine(t: number, n: number): string {
  const res: string[] = [];
  // Best-first walk over the heap yields entries in eviction order.
  const cand: number[] = [];
  if (H.length > 0 && n > 0) cand.push(0);
  while (res.length < n && cand.length > 0) {
    let bi = 0;
    for (let i = 1; i < cand.length; i++) {
      if (hLess(H[cand[i]], H[cand[bi]])) bi = i;
    }
    const idx = cand[bi];
    cand[bi] = cand[cand.length - 1];
    cand.pop();
    const e = H[idx];
    res.push(" " + e.key + ":" + effAt(e, t));
    const l = 2 * idx + 1;
    if (l < H.length) cand.push(l);
    if (l + 1 < H.length) cand.push(l + 1);
  }
  return "DUMP" + res.join("");
}

function runCommand(line: string, out: string[]): void {
  const tk = line.split(/\s+/);
  const t = Number(tk[0]);
  const op = tk[1];

  processExpiry(t);
  processFade(t);

  switch (op) {
    case "SET": {
      const ttl = tk.length >= 5 ? Number(tk[4]) : null;
      doSet(t, tk[2], Number(tk[3]), ttl, out);
      break;
    }
    case "GET": {
      const e = map.get(tk[2]);
      if (e === undefined) {
        misses++;
        out.push("MISS");
      } else {
        hits++;
        useEntry(e, t);
        out.push("HIT " + e.size);
      }
      break;
    }
    case "TOUCH": {
      const e = map.get(tk[2]);
      if (e === undefined) {
        out.push("MISS");
      } else {
        const ttl = Number(tk[3]);
        e.exp = ttl > 0 ? t + ttl : Infinity;
        if (e.exp !== Infinity) expQ.push({ time: e.exp, e });
        out.push("OK");
      }
      break;
    }
    case "DEL": {
      const e = map.get(tk[2]);
      if (e === undefined) {
        out.push("MISS");
      } else {
        removeEntry(e);
        out.push("OK");
      }
      break;
    }
    case "PIN": {
      const e = map.get(tk[2]);
      if (e === undefined) {
        out.push("MISS");
      } else {
        if (!e.pin) {
          if (e.hidx >= 0) hRemoveAt(e.hidx);
          e.pin = true;
          pinnedSum += e.size;
          pinnedCount++;
        }
        out.push("OK");
      }
      break;
    }
    case "UNPIN": {
      const e = map.get(tk[2]);
      if (e === undefined) {
        out.push("MISS");
      } else {
        if (e.pin) {
          e.pin = false;
          pinnedSum -= e.size;
          pinnedCount--;
          e.curEff = effAt(e, t);
          hInsert(e);
        }
        out.push("OK");
      }
      break;
    }
    case "RENAME": {
      const e = map.get(tk[2]);
      const nk = tk[3];
      if (e === undefined) {
        out.push("MISS");
      } else {
        if (nk !== e.key) {
          const other = map.get(nk);
          if (other !== undefined) removeEntry(other);
          map.delete(e.key);
          e.key = nk;
          map.set(nk, e);
        }
        out.push("OK");
      }
      break;
    }
    case "STAT": {
      out.push(
        `${map.size} ${total} ${pinnedCount} ${hits} ${misses} ${evictedCnt} ${expiredCnt}`,
      );
      break;
    }
    case "DUMP": {
      out.push(dumpLine(t, Number(tk[2])));
      break;
    }
    default:
      break;
  }
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

const input = readFileSync(0, "utf8");
const lines = input.split("\n");
let li = 0;
while (li < lines.length && lines[li].trim() === "") li++;
const hdr = lines[li].trim().split(/\s+/);
li++;
const N = Number(hdr[0]);
C = Number(hdr[1]);
W = Number(hdr[2]);

const out: string[] = [];
let done = 0;
for (; li < lines.length && done < N; li++) {
  const line = lines[li].trim();
  if (line === "") continue;
  done++;
  runCommand(line, out);
}

if (out.length > 0) process.stdout.write(out.join("\n") + "\n");
