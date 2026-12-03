import * as fs from "node:fs";

const KEY = 4096; // token ids are < 4096, so pair key = x * KEY + y

interface Entry {
  c: number;
  x: number;
  y: number;
}

// ---------------------------------------------------------------- input

const input = fs.readFileSync(0);
const lines: Uint8Array[] = [];
{
  let start = 0;
  for (let i = 0; i < input.length; i++) {
    if (input[i] === 10) {
      lines.push(input.subarray(start, i));
      start = i + 1;
    }
  }
  if (start < input.length) lines.push(input.subarray(start));
}

function bytesToStr(b: ArrayLike<number>): string {
  let s = "";
  for (let i = 0; i < b.length; i++) s += String.fromCharCode(b[i]);
  return s;
}

function stripCR(b: Uint8Array): Uint8Array {
  return b.length > 0 && b[b.length - 1] === 13 ? b.subarray(0, b.length - 1) : b;
}

function isMarker(b: Uint8Array, s: string): boolean {
  const t = stripCR(b);
  if (t.length !== s.length) return false;
  for (let i = 0; i < s.length; i++) if (t[i] !== s.charCodeAt(i)) return false;
  return true;
}

// A new word starts at every space byte; the first word starts at byte 0.
function splitWords(line: Uint8Array): Uint8Array[] {
  const res: Uint8Array[] = [];
  const n = line.length;
  if (n === 0) return res;
  let start = 0;
  for (let i = 1; i < n; i++) {
    if (line[i] === 32) {
      res.push(line.subarray(start, i));
      start = i;
    }
  }
  res.push(line.subarray(start, n));
  return res;
}

// ---------------------------------------------------------------- sections

let k = 0;
let p = 0;
if (lines.length > 0) {
  const m = /^TRAIN\s+(\d+)/.exec(bytesToStr(stripCR(lines[0])));
  if (m) k = parseInt(m[1], 10);
  p = 1;
}
let trainEnd = p;
while (trainEnd < lines.length && !isMarker(lines[trainEnd], "---")) trainEnd++;
const encStart = Math.min(trainEnd + 1, lines.length);
let encEnd = encStart;
while (encEnd < lines.length && !isMarker(lines[encEnd], "===")) encEnd++;
const decStart = Math.min(encEnd + 1, lines.length);

// ---------------------------------------------------------------- training

const tokStr: string[] = [];
for (let b = 0; b < 256; b++) tokStr.push(String.fromCharCode(b));

// distinct words with their frequencies
const wordFreq = new Map<string, number>();
for (let li = p; li < trainEnd; li++) {
  for (const w of splitWords(lines[li])) {
    const key = bytesToStr(w);
    wordFreq.set(key, (wordFreq.get(key) ?? 0) + 1);
  }
}

const seqs: number[][] = [];
const wfreq: number[] = [];
let maxLen = 1;
for (const [key, f] of wordFreq) {
  const s: number[] = [];
  for (let i = 0; i < key.length; i++) s.push(key.charCodeAt(i));
  seqs.push(s);
  wfreq.push(f);
  if (s.length > maxLen) maxLen = s.length;
}

// pair -> total count over all (weighted) word sequences
const pairCount = new Map<number, number>();
// pair -> indices of words that may contain the pair
const pairWords = new Map<number, number[]>();
// keys whose count changed during the current merge
let changed = new Set<number>();

function bump(key: number, d: number): void {
  const v = (pairCount.get(key) ?? 0) + d;
  if (v === 0) pairCount.delete(key);
  else pairCount.set(key, v);
  changed.add(key);
}

function addWordRef(key: number, w: number): void {
  let list = pairWords.get(key);
  if (list === undefined) {
    list = [];
    pairWords.set(key, list);
  }
  if (list.length === 0 || list[list.length - 1] !== w) list.push(w);
}

for (let w = 0; w < seqs.length; w++) {
  const s = seqs[w];
  const f = wfreq[w];
  for (let i = 0; i + 1 < s.length; i++) {
    const key = s[i] * KEY + s[i + 1];
    bump(key, f);
    addWordRef(key, w);
  }
}
changed = new Set<number>();

// token order: by byte string (prefix is smaller), then by id
function tokLess(a: number, b: number): boolean {
  const sa = tokStr[a];
  const sb = tokStr[b];
  if (sa !== sb) return sa < sb;
  return a < b;
}

// pair order: larger count first; then first token, then second token
function entryBefore(a: Entry, b: Entry): boolean {
  if (a.c !== b.c) return a.c > b.c;
  if (a.x !== b.x) return tokLess(a.x, b.x);
  return tokLess(a.y, b.y);
}

const heap: Entry[] = [];

function heapPush(e: Entry): void {
  heap.push(e);
  let i = heap.length - 1;
  while (i > 0) {
    const par = (i - 1) >> 1;
    if (entryBefore(heap[i], heap[par])) {
      const tmp = heap[i];
      heap[i] = heap[par];
      heap[par] = tmp;
      i = par;
    } else break;
  }
}

function heapPop(): Entry | undefined {
  if (heap.length === 0) return undefined;
  const top = heap[0];
  const last = heap.pop() as Entry;
  if (heap.length > 0) {
    heap[0] = last;
    const n = heap.length;
    let i = 0;
    for (;;) {
      const l = 2 * i + 1;
      const r = l + 1;
      let m = i;
      if (l < n && entryBefore(heap[l], heap[m])) m = l;
      if (r < n && entryBefore(heap[r], heap[m])) m = r;
      if (m === i) break;
      const tmp = heap[i];
      heap[i] = heap[m];
      heap[m] = tmp;
      i = m;
    }
  }
  return top;
}

// pops entries until one matches the current count of its pair
function popValid(): Entry | undefined {
  for (;;) {
    const e = heapPop();
    if (e === undefined) return undefined;
    if (pairCount.get(e.x * KEY + e.y) === e.c) return e;
  }
}

for (const [key, c] of pairCount) {
  if (c >= 2) heapPush({ c, x: Math.floor(key / KEY), y: key % KEY });
}

const mergeX: number[] = [];
const mergeY: number[] = [];
// pairTab[x*KEY+y] = new token id of that pair, or -1
const pairTab = new Int32Array(KEY * KEY).fill(-1);
const outLines: string[] = [];
const cov = new Uint8Array(maxLen + 2);

for (let t = 0; t < k; t++) {
  const best = popValid();
  if (best === undefined || best.c < 2) break;

  const x = best.x;
  const y = best.y;
  const c = best.c;
  const P = x * KEY + y;
  const N = 256 + t;

  mergeX.push(x);
  mergeY.push(y);
  pairTab[P] = N;
  tokStr.push(tokStr[x] + tokStr[y]);
  outLines.push(`${N} ${x} ${y} ${c}`);

  const affected = pairWords.get(P) ?? [];
  pairWords.delete(P);
  changed = new Set<number>();

  for (const w of affected) {
    const old = seqs[w];
    const L = old.length;

    // mark greedy, left-to-right, non-overlapping occurrences of (x, y)
    let occ = false;
    let i = 0;
    while (i + 1 < L) {
      if (old[i] === x && old[i + 1] === y) {
        cov[i] = 1;
        cov[i + 1] = 1;
        occ = true;
        i += 2;
      } else {
        i++;
      }
    }
    if (!occ) continue;

    const f = wfreq[w];

    // adjacencies touching a replaced position disappear
    for (let j = 0; j + 1 < L; j++) {
      if (cov[j] === 1 || cov[j + 1] === 1) bump(old[j] * KEY + old[j + 1], -f);
    }

    // build the new sequence
    const nw: number[] = [];
    i = 0;
    while (i < L) {
      if (cov[i] === 1) {
        cov[i] = 0;
        cov[i + 1] = 0;
        nw.push(N);
        i += 2;
      } else {
        nw.push(old[i]);
        i++;
      }
    }

    // adjacencies touching the new token appear
    for (let q = 0; q < nw.length; q++) {
      if (nw[q] !== N) continue;
      if (q > 0) {
        const key = nw[q - 1] * KEY + N;
        bump(key, f);
        addWordRef(key, w);
      }
      if (q + 1 < nw.length && nw[q + 1] !== N) {
        const key = N * KEY + nw[q + 1];
        bump(key, f);
        addWordRef(key, w);
      }
    }

    seqs[w] = nw;
  }

  pairCount.delete(P);

  for (const key of changed) {
    const cc = pairCount.get(key);
    if (cc !== undefined && cc >= 2) {
      heapPush({ c: cc, x: Math.floor(key / KEY), y: key % KEY });
    }
  }
}

// ---------------------------------------------------------------- encoding

function encodeWord(bytes: Uint8Array): number[] {
  let seq: number[] = [];
  for (let i = 0; i < bytes.length; i++) seq.push(bytes[i]);
  for (;;) {
    const len = seq.length;
    let best = -1;
    for (let i = 0; i + 1 < len; i++) {
      const n = pairTab[seq[i] * KEY + seq[i + 1]];
      if (n >= 0 && (best < 0 || n < best)) best = n;
    }
    if (best < 0) return seq;
    const x = mergeX[best - 256];
    const y = mergeY[best - 256];
    const out: number[] = [];
    let i = 0;
    while (i < len) {
      if (i + 1 < len && seq[i] === x && seq[i + 1] === y) {
        out.push(best);
        i += 2;
      } else {
        out.push(seq[i]);
        i++;
      }
    }
    seq = out;
  }
}

for (let li = encStart; li < encEnd; li++) {
  const ids: number[] = [];
  for (const w of splitWords(lines[li])) {
    for (const id of encodeWord(w)) ids.push(id);
  }
  outLines.push(ids.join(" "));
}

// ---------------------------------------------------------------- decoding

// WHATWG-style UTF-8 decoding with maximal-subpart replacement
function decodeBytes(b: number[]): string {
  const out: string[] = [];
  const emit = (cp: number): void => {
    if (cp === 10) out.push("\\n");
    else if (cp === 13) out.push("\\r");
    else if (cp === 9) out.push("\\t");
    else out.push(String.fromCodePoint(cp));
  };
  const n = b.length;
  let i = 0;
  while (i < n) {
    const c = b[i];
    if (c < 0x80) {
      emit(c);
      i++;
      continue;
    }
    let need = 0;
    let cp = 0;
    let lo = 0x80;
    let hi = 0xbf;
    if (c >= 0xc2 && c <= 0xdf) {
      need = 1;
      cp = c & 0x1f;
    } else if (c >= 0xe0 && c <= 0xef) {
      need = 2;
      cp = c & 0x0f;
      if (c === 0xe0) lo = 0xa0;
      if (c === 0xed) hi = 0x9f;
    } else if (c >= 0xf0 && c <= 0xf4) {
      need = 3;
      cp = c & 0x07;
      if (c === 0xf0) lo = 0x90;
      if (c === 0xf4) hi = 0x8f;
    } else {
      emit(0xfffd);
      i++;
      continue;
    }
    let j = i + 1;
    let ok = true;
    for (let s = 0; s < need; s++) {
      if (j >= n) {
        ok = false;
        break;
      }
      const d = b[j];
      if (d < lo || d > hi) {
        ok = false;
        break;
      }
      lo = 0x80;
      hi = 0xbf;
      cp = (cp << 6) | (d & 0x3f);
      j++;
    }
    if (ok) emit(cp);
    else emit(0xfffd);
    i = j;
  }
  return out.join("");
}

const tokCount = 256 + mergeX.length;

for (let li = decStart; li < lines.length; li++) {
  const s = bytesToStr(stripCR(lines[li]));
  const parts = s.split(" ").filter((q) => q.length > 0);
  const ids: number[] = [];
  let bad = false;
  for (const q of parts) {
    if (!/^\d+$/.test(q)) {
      bad = true;
      break;
    }
    const id = Number(q);
    if (id >= tokCount) {
      bad = true;
      break;
    }
    ids.push(id);
  }
  if (bad) {
    outLines.push("BAD");
    continue;
  }
  const bytes: number[] = [];
  for (const id of ids) {
    const ts = tokStr[id];
    for (let j = 0; j < ts.length; j++) bytes.push(ts.charCodeAt(j));
  }
  outLines.push(decodeBytes(bytes));
}

// ---------------------------------------------------------------- output

if (outLines.length > 0) {
  process.stdout.write(outLines.join("\n") + "\n");
}
