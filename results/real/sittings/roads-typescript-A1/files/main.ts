import { readFileSync } from "node:fs";

// ============================================================ input
const tokens: string[] = readFileSync(0, "utf8").split(/\s+/).filter((t) => t.length > 0);
let pos = 0;

function peek(): string {
  return pos < tokens.length ? (tokens[pos] as string) : "";
}
function nextTok(): string {
  const t = peek();
  pos++;
  return t;
}
function nextNum(): number {
  return Number(nextTok());
}
function isIntToken(t: string): boolean {
  return /^-?\d+$/.test(t);
}

// ============================================================ heap
class MinHeap<T> {
  private readonly h: T[] = [];
  private readonly less: (x: T, y: T) => boolean;

  constructor(less: (x: T, y: T) => boolean) {
    this.less = less;
  }

  size(): number {
    return this.h.length;
  }

  push(x: T): void {
    const h = this.h;
    let i = h.length;
    h.push(x);
    while (i > 0) {
      const p = (i - 1) >> 1;
      const hp = h[p] as T;
      if (this.less(x, hp)) {
        h[i] = hp;
        i = p;
      } else {
        break;
      }
    }
    h[i] = x;
  }

  pop(): T {
    const h = this.h;
    const top = h[0] as T;
    const last = h.pop() as T;
    const n = h.length;
    if (n > 0) {
      let i = 0;
      for (;;) {
        let c = 2 * i + 1;
        if (c >= n) break;
        if (c + 1 < n && this.less(h[c + 1] as T, h[c] as T)) c++;
        const hc = h[c] as T;
        if (this.less(hc, last)) {
          h[i] = hc;
          i = c;
        } else {
          break;
        }
      }
      h[i] = last;
    }
    return top;
  }
}

// ============================================================ network
const N = nextNum();
const M = nextNum();
const Q = nextNum();

// Adjacency as linked arcs. Each arc points to a road index.
const head = new Int32Array(N + 1).fill(-1);
const arcTo = new Int32Array(2 * M);
const arcRoad = new Int32Array(2 * M);
const arcNext = new Int32Array(2 * M);
let arcCount = 0;

function addArc(u: number, w: number, road: number): void {
  arcTo[arcCount] = w;
  arcRoad[arcCount] = road;
  arcNext[arcCount] = head[u];
  head[u] = arcCount;
  arcCount++;
}

// Per-road data
const rm = new Float64Array(M); // minutes
const rt = new Float64Array(M); // toll
const hasOpen = new Uint8Array(M);
const oF = new Int32Array(M);
const oT = new Int32Array(M);
const hasSlow = new Uint8Array(M);
const sF = new Int32Array(M);
const sT = new Int32Array(M);
const sP = new Float64Array(M);
// Time-of-day breakpoints where the open/slow status can change (at most 4).
const bpCnt = new Uint8Array(M);
const bpVal = new Int32Array(M * 4);

for (let i = 0; i < M; i++) {
  nextTok(); // "R"
  const a = nextNum();
  const b = nextNum();
  rm[i] = nextNum();
  rt[i] = nextNum();
  let oneway = false;
  for (;;) {
    const kw = peek();
    if (kw === "OPEN") {
      nextTok();
      hasOpen[i] = 1;
      oF[i] = nextNum();
      oT[i] = nextNum();
    } else if (kw === "SLOW") {
      nextTok();
      hasSlow[i] = 1;
      sF[i] = nextNum();
      sT[i] = nextNum();
      sP[i] = nextNum();
    } else if (kw === "ONEWAY") {
      nextTok();
      oneway = true;
    } else {
      break;
    }
  }
  addArc(a, b, i);
  if (!oneway && a !== b) addArc(b, a, i);

  let c = 0;
  if (hasOpen[i] === 1 && oF[i] !== oT[i]) {
    bpVal[i * 4 + c] = oF[i];
    c++;
    bpVal[i * 4 + c] = oT[i];
    c++;
  }
  if (hasSlow[i] === 1 && sF[i] !== sT[i]) {
    bpVal[i * 4 + c] = sF[i];
    c++;
    bpVal[i * 4 + c] = sT[i];
    c++;
  }
  bpCnt[i] = c;
}

function isOpen(i: number, tod: number): boolean {
  if (hasOpen[i] === 0) return true;
  const f = oF[i];
  const t = oT[i];
  if (f === t) return true;
  return f < t ? tod >= f && tod < t : tod >= f || tod < t;
}

function isSlow(i: number, tod: number): boolean {
  if (hasSlow[i] === 0) return false;
  const f = sF[i];
  const t = sT[i];
  if (f === t) return true;
  return f < t ? tod >= f && tod < t : tod >= f || tod < t;
}

function travelTime(i: number, slow: boolean): number {
  if (!slow) return rm[i];
  // ceil(minutes * (100 + percent) / 100); numerator is positive since percent >= -90
  return Math.floor((rm[i] * (100 + sP[i]) + 99) / 100);
}

/**
 * Earliest arrival at the far end of road i when we are at its near end at time T
 * (we may wait anywhere). Candidate departure times are T itself and the first
 * occurrence at or after T of every breakpoint time-of-day; within each constant
 * segment the arrival is increasing in departure time, so segment starts suffice.
 * Departures at or after T + 1440 are never better than the same time-of-day one day earlier.
 */
function arrival(i: number, T: number): number {
  const tod0 = T % 1440;
  let best = Infinity;
  if (isOpen(i, tod0)) {
    best = T + travelTime(i, isSlow(i, tod0));
  }
  const cnt = bpCnt[i];
  for (let j = 0; j < cnt; j++) {
    const p = bpVal[i * 4 + j];
    if (p === tod0) continue;
    if (!isOpen(i, p)) continue;
    const d = (p - tod0 + 1440) % 1440;
    const a = T + d + travelTime(i, isSlow(i, p));
    if (a < best) best = a;
  }
  return best;
}

// ============================================================ solvers

// Unconstrained (no budget, no road limit): time-dependent Dijkstra.
// Returns the earliest arrival, or -1 if impossible.
function solveFree(s: number, d: number, start: number, avoid: Uint8Array): number {
  const dist = new Float64Array(N + 1).fill(Infinity);
  dist[s] = start;
  const heap = new MinHeap<{ t: number; v: number }>((x, y) => x.t < y.t);
  heap.push({ t: start, v: s });
  while (heap.size() > 0) {
    const cur = heap.pop();
    if (cur.t > dist[cur.v]) continue;
    if (cur.v === d) return cur.t;
    for (let e = head[cur.v]; e !== -1; e = arcNext[e]) {
      const w = arcTo[e];
      if (avoid[w] === 1) continue;
      const A = arrival(arcRoad[e], cur.t);
      if (A < dist[w]) {
        dist[w] = A;
        heap.push({ t: A, v: w });
      }
    }
  }
  return -1;
}

interface Label {
  t: number; // arrival time at v
  c: number; // total toll so far
  r: number; // roads used so far
  v: number; // town
}

function labelLess(x: Label, y: Label): boolean {
  if (x.t !== y.t) return x.t < y.t;
  if (x.c !== y.c) return x.c < y.c;
  return x.r < y.r;
}

interface Result {
  arr: number;
  toll: number;
  roads: number;
}

// Constrained: at most K roads, toll at most budget (Infinity if unlimited).
// Label-setting over (time, toll, roads) with Pareto pruning. Labels are popped in
// lexicographic (time, toll, roads) order, so the first label popped at d is the answer.
function solveLimited(
  s: number,
  d: number,
  start: number,
  budget: number,
  K: number,
  avoid: Uint8Array,
): Result | null {
  const W = K + 1;
  // bestC[v*W + r] = min toll over settled labels at v with roads <= r
  const bestC = new Float64Array((N + 1) * W).fill(Infinity);
  const heap = new MinHeap<Label>(labelLess);
  heap.push({ t: start, c: 0, r: 0, v: s });

  while (heap.size() > 0) {
    const L = heap.pop();
    if (L.v === d) {
      return { arr: L.t, toll: L.c, roads: L.r };
    }
    const base = L.v * W;
    // Dominated by a settled label (which has time <= L.t, toll <= L.c, roads <= L.r)?
    if (bestC[base + L.r] <= L.c) continue;
    // Settle.
    for (let r2 = L.r; r2 <= K; r2++) {
      if (bestC[base + r2] > L.c) bestC[base + r2] = L.c;
    }
    if (L.r === K) continue;

    for (let e = head[L.v]; e !== -1; e = arcNext[e]) {
      const w = arcTo[e];
      if (avoid[w] === 1) continue;
      const road = arcRoad[e];
      const nc = L.c + rt[road];
      if (nc > budget) continue;
      const nr = L.r + 1;
      if (bestC[w * W + nr] <= nc) continue;
      const nt = arrival(road, L.t);
      heap.push({ t: nt, c: nc, r: nr, v: w });
    }
  }
  return null;
}

// ============================================================ queries
const out: string[] = [];

for (let q = 0; q < Q; q++) {
  nextTok(); // "Q"
  const s = nextNum();
  const d = nextNum();
  const start = nextNum();
  const budget = nextNum();
  const maxr = nextNum();

  const avoidList: number[] = [];
  if (peek() === "AVOID") {
    nextTok();
    while (pos < tokens.length && isIntToken(peek())) {
      avoidList.push(nextNum());
    }
  }

  const avoid = new Uint8Array(N + 1);
  for (const x of avoidList) {
    if (x >= 1 && x <= N) avoid[x] = 1;
  }

  if (avoid[s] === 1 || avoid[d] === 1) {
    out.push("NO");
    continue;
  }

  if (maxr === -1) {
    // Spec: budget is -1 as well in this case; only the arrival is printed.
    const A = solveFree(s, d, start, avoid);
    out.push(A < 0 ? "NO" : String(A));
  } else {
    const B = budget === -1 ? Infinity : budget;
    const res = solveLimited(s, d, start, B, maxr, avoid);
    if (res === null) {
      out.push("NO");
    } else {
      out.push(`${res.arr} ${res.toll} ${res.roads}`);
    }
  }
}

process.stdout.write(out.join("\n") + "\n");
