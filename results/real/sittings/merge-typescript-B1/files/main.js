"use strict";
var __createBinding = (this && this.__createBinding) || (Object.create ? (function(o, m, k, k2) {
    if (k2 === undefined) k2 = k;
    var desc = Object.getOwnPropertyDescriptor(m, k);
    if (!desc || ("get" in desc ? !m.__esModule : desc.writable || desc.configurable)) {
      desc = { enumerable: true, get: function() { return m[k]; } };
    }
    Object.defineProperty(o, k2, desc);
}) : (function(o, m, k, k2) {
    if (k2 === undefined) k2 = k;
    o[k2] = m[k];
}));
var __setModuleDefault = (this && this.__setModuleDefault) || (Object.create ? (function(o, v) {
    Object.defineProperty(o, "default", { enumerable: true, value: v });
}) : function(o, v) {
    o["default"] = v;
});
var __importStar = (this && this.__importStar) || (function () {
    var ownKeys = function(o) {
        ownKeys = Object.getOwnPropertyNames || function (o) {
            var ar = [];
            for (var k in o) if (Object.prototype.hasOwnProperty.call(o, k)) ar[ar.length] = k;
            return ar;
        };
        return ownKeys(o);
    };
    return function (mod) {
        if (mod && mod.__esModule) return mod;
        var result = {};
        if (mod != null) for (var k = ownKeys(mod), i = 0; i < k.length; i++) if (k[i] !== "default") __createBinding(result, mod, k[i]);
        __setModuleDefault(result, mod);
        return result;
    };
})();
Object.defineProperty(exports, "__esModule", { value: true });
const fs = __importStar(require("node:fs"));
// Token ids are always < MAXV (256 + at most 3000 merges < 4096).
const MAXV = 4096;
const SHIFT = 12;
const MASK = MAXV - 1;
// ---------- byte-level input helpers ----------
function splitLines(buf) {
    const lines = [];
    let start = 0;
    for (let i = 0; i < buf.length; i++) {
        if (buf[i] === 10) {
            lines.push(buf.subarray(start, i));
            start = i + 1;
        }
    }
    if (start < buf.length)
        lines.push(buf.subarray(start));
    return lines;
}
function lineIs(l, s) {
    if (l.length !== s.length)
        return false;
    for (let i = 0; i < s.length; i++) {
        if (l[i] !== s.charCodeAt(i))
            return false;
    }
    return true;
}
function latin1(l) {
    return Buffer.from(l).toString("latin1");
}
// A word starts at every space; the first word starts at byte 0 whatever it is.
// So "a  b" -> "a", " ", " b".
function forEachWord(line, fn) {
    const n = line.length;
    if (n === 0)
        return;
    let start = 0;
    for (let i = 1; i < n; i++) {
        if (line[i] === 32) {
            fn(line.subarray(start, i));
            start = i;
        }
    }
    fn(line.subarray(start, n));
}
// ---------- token state ----------
// Byte string of every token id.
const tokBytes = [];
for (let i = 0; i < 256; i++)
    tokBytes.push(Uint8Array.of(i));
// mergeOf[a * MAXV + b] = id of the token learned for pair (a, b), or -1.
// Ids are assigned in learning order, so a smaller id means learned earlier.
const mergeOf = new Int32Array(MAXV * MAXV).fill(-1);
const trainOut = [];
// Order on tokens: by byte string (prefix smaller), then by id.
function cmpTok(x, y) {
    if (x === y)
        return 0;
    const a = tokBytes[x];
    const b = tokBytes[y];
    const n = a.length < b.length ? a.length : b.length;
    for (let i = 0; i < n; i++) {
        const d = a[i] - b[i];
        if (d !== 0)
            return d;
    }
    if (a.length !== b.length)
        return a.length - b.length;
    return x - y;
}
// Order on pairs: first token, then second token.
function cmpPair(p, q) {
    const c = cmpTok(p >> SHIFT, q >> SHIFT);
    if (c !== 0)
        return c;
    return cmpTok(p & MASK, q & MASK);
}
// ---------- training ----------
function train(k, wordBytes, wordFreq) {
    if (k <= 0 || wordBytes.length === 0)
        return;
    // One node per byte of every distinct word, in a doubly linked list per word.
    let N = 0;
    for (const w of wordBytes)
        N += w.length;
    const tok = new Int32Array(N);
    const nxt = new Int32Array(N);
    const prv = new Int32Array(N);
    const nf = new Int32Array(N); // frequency of the node's word
    const alive = new Uint8Array(N);
    {
        let base = 0;
        for (let wi = 0; wi < wordBytes.length; wi++) {
            const w = wordBytes[wi];
            const L = w.length;
            for (let j = 0; j < L; j++) {
                const i = base + j;
                tok[i] = w[j];
                nxt[i] = j + 1 < L ? i + 1 : -1;
                prv[i] = j > 0 ? i - 1 : -1;
                nf[i] = wordFreq[wi];
                alive[i] = 1;
            }
            base += L;
        }
    }
    // pairCnt: weighted count of each adjacent pair.
    // occ: node indices where a pair was (at some time) adjacent; validated on use.
    const pairCnt = new Int32Array(MAXV * MAXV);
    const stamp = new Int32Array(MAXV * MAXV);
    const occ = new Map();
    const addOcc = (kk, i) => {
        let arr = occ.get(kk);
        if (arr === undefined) {
            arr = [];
            occ.set(kk, arr);
        }
        arr.push(i);
    };
    for (let i = 0; i < N; i++) {
        if (nxt[i] >= 0) {
            const kk = tok[i] * MAXV + tok[nxt[i]];
            pairCnt[kk] += nf[i];
            addOcc(kk, i);
        }
    }
    // Max-heap of (count, pair key), ties by the pair order above.
    // Entries may be stale; an entry is valid iff its count equals pairCnt.
    const hc = [];
    const hk = [];
    const less = (i, j) => {
        if (hc[i] !== hc[j])
            return hc[i] > hc[j];
        return cmpPair(hk[i], hk[j]) < 0;
    };
    const swap = (i, j) => {
        const c = hc[i];
        hc[i] = hc[j];
        hc[j] = c;
        const q = hk[i];
        hk[i] = hk[j];
        hk[j] = q;
    };
    const heapPush = (c, kk) => {
        hc.push(c);
        hk.push(kk);
        let i = hc.length - 1;
        while (i > 0) {
            const p = (i - 1) >> 1;
            if (!less(i, p))
                break;
            swap(i, p);
            i = p;
        }
    };
    const heapPop = () => {
        const last = hc.length - 1;
        swap(0, last);
        hc.pop();
        hk.pop();
        const n = hc.length;
        let i = 0;
        for (;;) {
            const l = 2 * i + 1;
            const r = l + 1;
            let best = i;
            if (l < n && less(l, best))
                best = l;
            if (r < n && less(r, best))
                best = r;
            if (best === i)
                break;
            swap(i, best);
            i = best;
        }
    };
    for (const kk of occ.keys()) {
        if (pairCnt[kk] > 0)
            heapPush(pairCnt[kk], kk);
    }
    let nextId = 256;
    let stepId = 0;
    const dirty = [];
    const markDirty = (kk) => {
        if (stamp[kk] !== stepId) {
            stamp[kk] = stepId;
            dirty.push(kk);
        }
    };
    for (let step = 0; step < k; step++) {
        // Largest valid entry.
        let bestKey = -1;
        let bestCnt = 0;
        while (hc.length > 0) {
            const c = hc[0];
            const kk = hk[0];
            heapPop();
            if (pairCnt[kk] === c) {
                bestKey = kk;
                bestCnt = c;
                break;
            }
        }
        if (bestKey < 0 || bestCnt < 2)
            break;
        const a = bestKey >> SHIFT;
        const b = bestKey & MASK;
        const n = nextId++;
        const merged = new Uint8Array(tokBytes[a].length + tokBytes[b].length);
        merged.set(tokBytes[a], 0);
        merged.set(tokBytes[b], tokBytes[a].length);
        tokBytes.push(merged);
        mergeOf[bestKey] = n;
        trainOut.push(`${n} ${a} ${b} ${bestCnt}`);
        // Occurrences in increasing node order = left to right within each word.
        const listArr = occ.get(bestKey);
        occ.delete(bestKey);
        const list = listArr !== undefined ? Int32Array.from(listArr) : new Int32Array(0);
        list.sort();
        stepId++;
        dirty.length = 0;
        for (let t = 0; t < list.length; t++) {
            const x = list[t];
            if (alive[x] === 0 || tok[x] !== a)
                continue;
            const y = nxt[x];
            if (y < 0 || tok[y] !== b)
                continue;
            // Non-overlapping: an occurrence whose first node was consumed is skipped above.
            const f = nf[x];
            const p = prv[x];
            const q = nxt[y];
            pairCnt[bestKey] -= f;
            markDirty(bestKey);
            if (p >= 0) {
                const kk = tok[p] * MAXV + a;
                pairCnt[kk] -= f;
                markDirty(kk);
            }
            if (q >= 0) {
                const kk = b * MAXV + tok[q];
                pairCnt[kk] -= f;
                markDirty(kk);
            }
            tok[x] = n;
            alive[y] = 0;
            nxt[x] = q;
            if (q >= 0)
                prv[q] = x;
            if (p >= 0) {
                const kk = tok[p] * MAXV + n;
                pairCnt[kk] += f;
                markDirty(kk);
                addOcc(kk, p);
            }
            if (q >= 0) {
                const kk = n * MAXV + tok[q];
                pairCnt[kk] += f;
                markDirty(kk);
                addOcc(kk, x);
            }
        }
        for (const kk of dirty) {
            if (pairCnt[kk] > 0)
                heapPush(pairCnt[kk], kk);
        }
    }
}
// ---------- encoding ----------
function encodeWord(w) {
    let seq = Array.from(w);
    for (;;) {
        // Learned pair present with the smallest id (= learned first).
        let bestId = -1;
        let ba = -1;
        let bb = -1;
        for (let i = 0; i + 1 < seq.length; i++) {
            const m = mergeOf[seq[i] * MAXV + seq[i + 1]];
            if (m >= 0 && (bestId < 0 || m < bestId)) {
                bestId = m;
                ba = seq[i];
                bb = seq[i + 1];
            }
        }
        if (bestId < 0)
            break;
        const out = [];
        let i = 0;
        while (i < seq.length) {
            if (i + 1 < seq.length && seq[i] === ba && seq[i + 1] === bb) {
                out.push(bestId);
                i += 2;
            }
            else {
                out.push(seq[i]);
                i += 1;
            }
        }
        seq = out;
    }
    return seq;
}
// ---------- decoding ----------
function asciiText(b) {
    if (b === 10)
        return "\\n";
    if (b === 13)
        return "\\r";
    if (b === 9)
        return "\\t";
    return String.fromCharCode(b);
}
// UTF-8 decoding with maximal-subpart replacement (WHATWG rules).
function bytesToText(bs) {
    const out = [];
    let needed = 0;
    let seen = 0;
    let cp = 0;
    let lower = 0x80;
    let upper = 0xbf;
    let i = 0;
    const n = bs.length;
    while (i < n) {
        const b = bs[i];
        if (needed === 0) {
            if (b < 0x80) {
                out.push(asciiText(b));
                i++;
            }
            else if (b >= 0xc2 && b <= 0xdf) {
                needed = 1;
                cp = b & 0x1f;
                i++;
            }
            else if (b >= 0xe0 && b <= 0xef) {
                if (b === 0xe0)
                    lower = 0xa0;
                if (b === 0xed)
                    upper = 0x9f;
                needed = 2;
                cp = b & 0x0f;
                i++;
            }
            else if (b >= 0xf0 && b <= 0xf4) {
                if (b === 0xf0)
                    lower = 0x90;
                if (b === 0xf4)
                    upper = 0x8f;
                needed = 3;
                cp = b & 0x07;
                i++;
            }
            else {
                out.push("�");
                i++;
            }
        }
        else if (b < lower || b > upper) {
            // Broken sequence: one U+FFFD for the valid part; reprocess this byte.
            out.push("�");
            needed = 0;
            seen = 0;
            cp = 0;
            lower = 0x80;
            upper = 0xbf;
        }
        else {
            lower = 0x80;
            upper = 0xbf;
            cp = (cp << 6) | (b & 0x3f);
            seen++;
            i++;
            if (seen === needed) {
                out.push(String.fromCodePoint(cp));
                needed = 0;
                seen = 0;
                cp = 0;
            }
        }
    }
    if (needed !== 0)
        out.push("�");
    return out.join("");
}
function decodeLine(line, nextId) {
    if (line === "")
        return "";
    const bytes = [];
    for (const s of line.split(" ")) {
        if (!/^[0-9]+$/.test(s))
            return "BAD";
        const id = Number(s);
        if (id >= nextId)
            return "BAD";
        for (const b of tokBytes[id])
            bytes.push(b);
    }
    return bytesToText(bytes);
}
// ---------- main ----------
const lines = splitLines(fs.readFileSync(0));
let li = 0;
let k = 0;
if (lines.length > 0) {
    const m = /^\s*TRAIN\s+(\d+)/.exec(latin1(lines[0]));
    if (m) {
        k = parseInt(m[1], 10);
        li = 1;
    }
}
const trainLines = [];
while (li < lines.length && !lineIs(lines[li], "---"))
    trainLines.push(lines[li++]);
li++; // skip the "---" line
const encLines = [];
while (li < lines.length && !lineIs(lines[li], "==="))
    encLines.push(lines[li++]);
li++; // skip the "===" line
const decLines = li < lines.length ? lines.slice(li) : [];
// Distinct training words with their number of occurrences.
const wordIndex = new Map();
const wordBytes = [];
const wordFreq = [];
for (const line of trainLines) {
    forEachWord(line, (w) => {
        const key = latin1(w);
        const idx = wordIndex.get(key);
        if (idx === undefined) {
            wordIndex.set(key, wordBytes.length);
            wordBytes.push(w);
            wordFreq.push(1);
        }
        else {
            wordFreq[idx]++;
        }
    });
}
train(k, wordBytes, wordFreq);
const nextId = 256 + trainOut.length;
const out = [...trainOut];
const memo = new Map();
for (const line of encLines) {
    const parts = [];
    forEachWord(line, (w) => {
        const key = latin1(w);
        let ids = memo.get(key);
        if (ids === undefined) {
            ids = encodeWord(w);
            memo.set(key, ids);
        }
        for (const id of ids)
            parts.push(String(id));
    });
    out.push(parts.join(" "));
}
for (const line of decLines) {
    out.push(decodeLine(latin1(line), nextId));
}
process.stdout.write(out.map((l) => l + "\n").join(""));
