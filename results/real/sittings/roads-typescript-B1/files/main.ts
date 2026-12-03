import { readFileSync } from "node:fs";

const DAY = 1440;
const INF = Number.POSITIVE_INFINITY;

interface Road {
  a: number;
  b: number;
  m: number;
  toll: number;
  oa: number;
  ob: number;
  hasSlow: boolean;
  sa: number;
  sb: number;
  sp: number;
  oneway: boolean;
}

// Directed edges in CSR order (grouped by tail town). Filled in main().
let eTo = new Int32Array(0);
let eToll = new Float64Array(0);
let eM = new Float64Array(0);
let eOa = new Int32Array(0);
let eOb = new Int32Array(0);
let eHas = new Uint8Array(0);
let eSa = new Int32Array(0);
let eSb = new Int32Array(0);
let eSd = new Float64Array(0);

class MinHeap {
  private readonly ks: number[] = [];
  private readonly vs: number[] = [];

  size(): number {
    return this.ks.length;
  }

  topKey(): number {
    return this.ks[0];
  }

  push(key: number, val: number): void {
    const ks = this.ks;
    const vs = this.vs;
    let i = ks.length;
    ks.push(key);
    vs.push(val);
    while (i > 0) {
      const p = (i - 1) >> 1;
      if (ks[p] <= key) break;
      ks[i] = ks[p];
      vs[i] = vs[p];
      i = p;
    }
    ks[i] = key;
    vs[i] = val;
  }

  pop(): number {
    const ks = this.ks;
    const vs = this.vs;
    const top = vs[0];
    const lastK = ks.pop() as number;
    const lastV = vs.pop() as number;
    const n = ks.length;
    if (n > 0) {
      let i = 0;
      for (;;) {
        let c = 2 * i + 1;
        if (c >= n) break;
        if (c + 1 < n && ks[c + 1] < ks[c]) c++;
        if (ks[c] >= lastK) break;
        ks[i] = ks[c];
        vs[i] = vs[c];
        i = c;
      }
      ks[i] = lastK;
      vs[i] = lastV;
    }
    return top;
  }
}

/** Earliest t >= T whose time of day lies in the arc [a, b). a === b means the whole day. */
function nextIn(T: number, a: number, b: number): number {
  if (a === b) return T;
  const x = T % DAY;
  const base = T - x;
  if (a < b) {
    if (x < a) return base + a;
    if (x < b) return T;
    return base + DAY + a;
  }
  // wrapping arc [a, DAY) U [0, b)
  if (x >= a || x < b) return T;
  return base + a;
}

/** Earliest t >= T lying in both arcs (a1,b1) and (a2,b2); -1 if there is none. */
function firstIn(T: number, a1: number, b1: number, a2: number, b2: number): number {
  const limit = T + DAY; // the intersection is periodic, so if non-empty it starts before limit
  let t = T;
  for (;;) {
    const x = nextIn(t, a1, b1);
    if (x >= limit) return -1;
    const y = nextIn(x, a2, b2);
    if (y === x) return x;
    if (y >= limit) return -1;
    t = y;
  }
}

/**
 * Earliest arrival at the head of directed edge p when leaving its tail at time >= T.
 * Only two departures can be optimal: the first open-and-slow minute (slow duration)
 * and the first open-and-fast minute (normal duration).
 */
function edgeArrival(p: number, T: number): number {
  const m = eM[p];
  if (eHas[p] === 0) return nextIn(T, eOa[p], eOb[p]) + m;
  const oa = eOa[p];
  const ob = eOb[p];
  const sa = eSa[p];
  const sb = eSb[p];
  let best = INF;
  const ts = firstIn(T, oa, ob, sa, sb);
  if (ts >= 0) best = ts + eSd[p];
  if (sa !== sb) {
    // complement of the slow arc [sa, sb) is the arc [sb, sa)
    const tf = firstIn(T, oa, ob, sb, sa);
    if (tf >= 0 && tf + m < best) best = tf + m;
  }
  return best;
}

/** True if a settled label (flat list of [toll, roads] pairs) dominates (C, R). */
function dominated(f: number[] | undefined, C: number, R: number): boolean {
  if (f === undefined) return false;
  for (let i = 0; i < f.length; i += 2) {
    if (f[i] <= C && f[i + 1] <= R) return true;
  }
  return false;
}

function main(): void {
  const text = readFileSync(0, "utf8");
  let header: string[] | null = null;
  const roadToks: string[][] = [];
  const queryToks: string[][] = [];
  for (const line of text.split("\n")) {
    const t = line.trim();
    if (t === "") continue;
    const tok = t.split(/\s+/);
    if (header === null) {
      header = tok;
      continue;
    }
    const kw = tok[0].toUpperCase();
    if (kw === "R") roadToks.push(tok);
    else if (kw === "Q") queryToks.push(tok);
  }
  if (header === null) return;
  const N = Number(header[0]);

  const roads: Road[] = [];
  for (const t of roadToks) {
    const r: Road = {
      a: Number(t[1]) - 1,
      b: Number(t[2]) - 1,
      m: Number(t[3]),
      toll: Number(t[4]),
      oa: 0,
      ob: 0,
      hasSlow: false,
      sa: 0,
      sb: 0,
      sp: 0,
      oneway: false,
    };
    let i = 5;
    while (i < t.length) {
      const kw = t[i].toUpperCase();
      if (kw === "OPEN") {
        r.oa = Number(t[i + 1]);
        r.ob = Number(t[i + 2]);
        i += 3;
      } else if (kw === "SLOW") {
        r.hasSlow = true;
        r.sa = Number(t[i + 1]);
        r.sb = Number(t[i + 2]);
        r.sp = Number(t[i + 3]);
        i += 4;
      } else if (kw === "ONEWAY") {
        r.oneway = true;
        i += 1;
      } else {
        i += 1;
      }
    }
    roads.push(r);
  }

  // Directed edges (self-loops are useless: they never improve any label).
  const dFrom: number[] = [];
  const dTo: number[] = [];
  const dRoad: number[] = [];
  for (let i = 0; i < roads.length; i++) {
    const r = roads[i];
    if (r.a === r.b) continue;
    dFrom.push(r.a);
    dTo.push(r.b);
    dRoad.push(i);
    if (!r.oneway) {
      dFrom.push(r.b);
      dTo.push(r.a);
      dRoad.push(i);
    }
  }
  const E = dFrom.length;

  const outStart = new Int32Array(N + 1);
  for (let i = 0; i < E; i++) outStart[dFrom[i] + 1]++;
  for (let v = 0; v < N; v++) outStart[v + 1] += outStart[v];
  const outFill = outStart.slice(0, N);
  const order = new Int32Array(E);
  for (let i = 0; i < E; i++) order[outFill[dFrom[i]]++] = i;

  const eFrom = new Int32Array(E);
  const eMin = new Float64Array(E);
  eTo = new Int32Array(E);
  eToll = new Float64Array(E);
  eM = new Float64Array(E);
  eOa = new Int32Array(E);
  eOb = new Int32Array(E);
  eHas = new Uint8Array(E);
  eSa = new Int32Array(E);
  eSb = new Int32Array(E);
  eSd = new Float64Array(E);
  for (let p = 0; p < E; p++) {
    const i = order[p];
    const r = roads[dRoad[i]];
    eFrom[p] = dFrom[i];
    eTo[p] = dTo[i];
    eM[p] = r.m;
    eToll[p] = r.toll;
    eOa[p] = r.oa;
    eOb[p] = r.ob;
    eHas[p] = r.hasSlow ? 1 : 0;
    eSa[p] = r.sa;
    eSb[p] = r.sb;
    if (r.hasSlow) {
      const sd = Math.floor((r.m * (100 + r.sp) + 99) / 100); // ceil(m*(100+p)/100), numerator > 0
      eSd[p] = sd;
      eMin[p] = Math.min(r.m, sd);
    } else {
      eSd[p] = 0;
      eMin[p] = r.m;
    }
  }

  // Reverse adjacency (edge ids grouped by head town), used for lower-bound distances.
  const inStart = new Int32Array(N + 1);
  for (let p = 0; p < E; p++) inStart[eTo[p] + 1]++;
  for (let v = 0; v < N; v++) inStart[v + 1] += inStart[v];
  const inFill = inStart.slice(0, N);
  const inList = new Int32Array(E);
  for (let p = 0; p < E; p++) inList[inFill[eTo[p]]++] = p;

  const solve = (tok: string[]): string => {
    const s = Number(tok[1]) - 1;
    const d = Number(tok[2]) - 1;
    const start = Number(tok[3]);
    const budget = Number(tok[4]);
    const maxroads = Number(tok[5]);
    const unlimited = budget === -1 && maxroads === -1;
    const hasBudget = budget !== -1;
    const hasRoads = maxroads !== -1;

    const avoid = new Uint8Array(N);
    let k = 6;
    while (k < tok.length && tok[k].toUpperCase() !== "AVOID") k++;
    for (let j = k + 1; j < tok.length; j++) {
      const x = Number(tok[j]) - 1;
      if (x >= 0 && x < N) avoid[x] = 1;
    }
    if (avoid[s] === 1 || avoid[d] === 1) return "NO";

    // Without budget/roads limits the earliest arrival is exact: compute it up front for pruning.
    let Ub = INF;
    if (unlimited) {
      const dist = new Float64Array(N).fill(INF);
      const done = new Uint8Array(N);
      dist[s] = start;
      const fh = new MinHeap();
      fh.push(start, s);
      while (fh.size() > 0) {
        const T = fh.topKey();
        const u = fh.pop();
        if (done[u] === 1) continue;
        done[u] = 1;
        if (u === d) break;
        for (let p = outStart[u]; p < outStart[u + 1]; p++) {
          const v = eTo[p];
          if (avoid[v] === 1 || done[v] === 1) continue;
          const arr = edgeArrival(p, T);
          if (arr < dist[v]) {
            dist[v] = arr;
            fh.push(arr, v);
          }
        }
      }
      if (dist[d] === INF) return "NO";
      Ub = dist[d];
    }

    // h[v]: lower bound on the remaining travel time from v to d (min durations, avoid respected).
    // With the exact earliest arrival known (unlimited case) only values up to Ub - start matter:
    // larger ones are left at INF, which prunes exactly the same labels.
    const h = new Float64Array(N).fill(INF);
    h[d] = 0;
    const bound = unlimited ? Ub - start : INF;
    const hh = new MinHeap();
    hh.push(0, d);
    while (hh.size() > 0) {
      const D = hh.topKey();
      if (D > bound) break;
      const v = hh.pop();
      if (D > h[v]) continue;
      for (let q = inStart[v]; q < inStart[v + 1]; q++) {
        const p = inList[q];
        const u = eFrom[p];
        if (avoid[u] === 1) continue;
        const nd = D + eMin[p];
        if (nd < h[u]) {
          h[u] = nd;
          hh.push(nd, u);
        }
      }
    }
    if (h[s] === INF) return "NO";

    // Label-setting search over (arrival, toll, roads) with Pareto dominance per town.
    const lT: number[] = [];
    const lC: number[] = [];
    const lR: number[] = [];
    const lU: number[] = [];
    const heap = new MinHeap();
    const newLabel = (T: number, C: number, R: number, u: number): void => {
      const id = lT.length;
      lT.push(T);
      lC.push(C);
      lR.push(R);
      lU.push(u);
      heap.push(T, id);
    };
    const front: (number[] | undefined)[] = new Array<number[] | undefined>(N).fill(undefined);

    let bestT = INF;
    let bestC = INF;
    let bestR = INF;
    newLabel(start, 0, 0, s);
    while (heap.size() > 0) {
      if (heap.topKey() > Ub) break;
      const id = heap.pop();
      const T = lT[id];
      const C = lC[id];
      const R = lR[id];
      const u = lU[id];
      if (T + h[u] > Ub) continue;

      if (u === d) {
        if (T < bestT) {
          bestT = T;
          bestC = C;
          bestR = R;
          if (T < Ub) Ub = T;
        } else if (T === bestT && (C < bestC || (C === bestC && R < bestR))) {
          bestC = C;
          bestR = R;
        }
        continue;
      }

      let f = front[u];
      if (dominated(f, C, R)) continue;
      if (f === undefined) {
        f = [];
        front[u] = f;
      }
      f.push(C, R);

      for (let p = outStart[u]; p < outStart[u + 1]; p++) {
        const v = eTo[p];
        if (avoid[v] === 1) continue;
        const nr = R + 1;
        if (hasRoads && nr > maxroads) continue;
        const nc = C + eToll[p];
        if (hasBudget && nc > budget) continue;
        const hv = h[v];
        if (hv === INF) continue;
        const arr = edgeArrival(p, T);
        if (arr + hv > Ub) continue;
        if (dominated(front[v], nc, nr)) continue;
        newLabel(arr, nc, nr, v);
      }
    }

    if (bestT === INF) return "NO";
    return unlimited ? String(bestT) : `${bestT} ${bestC} ${bestR}`;
  };

  const out: string[] = [];
  for (const tok of queryToks) out.push(solve(tok));
  process.stdout.write(out.join("\n") + "\n");
}

main();
