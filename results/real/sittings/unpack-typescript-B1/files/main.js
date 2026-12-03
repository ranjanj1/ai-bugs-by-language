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
// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------
class Fail {
    code;
    constructor(code) {
        this.code = code;
    }
}
function fail(code) {
    throw new Fail(code);
}
// ---------------------------------------------------------------------------
// Hex input: only hex digits, space and newline are allowed; digits must pair up.
// ---------------------------------------------------------------------------
function parseHex(input) {
    const nibbles = [];
    for (let i = 0; i < input.length; i++) {
        const c = input[i];
        if (c === 0x20 || c === 0x0a)
            continue;
        if (c >= 0x30 && c <= 0x39)
            nibbles.push(c - 0x30);
        else if (c >= 0x61 && c <= 0x66)
            nibbles.push(c - 0x61 + 10);
        else if (c >= 0x41 && c <= 0x46)
            nibbles.push(c - 0x41 + 10);
        else
            fail("HEX");
    }
    if (nibbles.length % 2 !== 0)
        fail("HEX");
    const out = new Uint8Array(nibbles.length / 2);
    for (let i = 0; i < out.length; i++) {
        out[i] = nibbles[2 * i] * 16 + nibbles[2 * i + 1];
    }
    return out;
}
// ---------------------------------------------------------------------------
// Bit reader: highest bit of each byte first.
// ---------------------------------------------------------------------------
class BitReader {
    data;
    pos = 0; // position in bits
    total;
    constructor(data) {
        this.data = data;
        this.total = data.length * 8;
    }
    bit() {
        if (this.pos >= this.total)
            fail("END");
        const b = (this.data[this.pos >>> 3] >>> (7 - (this.pos & 7))) & 1;
        this.pos++;
        return b;
    }
    bits(n) {
        let v = 0;
        for (let i = 0; i < n; i++)
            v = v * 2 + this.bit();
        return v;
    }
    align() {
        this.pos = Math.ceil(this.pos / 8) * 8;
    }
    remaining() {
        return this.total - this.pos;
    }
}
// ---------------------------------------------------------------------------
// Output buffer
// ---------------------------------------------------------------------------
class Output {
    buf = new Uint8Array(1 << 16);
    len = 0;
    push(b) {
        if (this.len === this.buf.length) {
            const nb = new Uint8Array(this.buf.length * 2);
            nb.set(this.buf);
            this.buf = nb;
        }
        this.buf[this.len++] = b;
    }
}
// ---------------------------------------------------------------------------
// Canonical Huffman codes
// ---------------------------------------------------------------------------
const MAXLEN = 12;
const FULL = 1 << MAXLEN; // Kraft sum of a complete code, scaled by 2^MAXLEN
function buildTable(lens) {
    const count = new Array(MAXLEN + 1).fill(0);
    const first = new Array(MAXLEN + 1).fill(0);
    const offset = new Array(MAXLEN + 1).fill(0);
    let used = 0;
    let maxLen = 0;
    for (const l of lens) {
        if (l > 0) {
            count[l]++;
            used++;
            if (l > maxLen)
                maxLen = l;
        }
    }
    let code = 0;
    let off = 0;
    for (let L = 1; L <= MAXLEN; L++) {
        code = (code + count[L - 1]) * 2; // count[0] is always 0
        first[L] = code;
        offset[L] = off;
        off += count[L];
    }
    const syms = [];
    for (let L = 1; L <= MAXLEN; L++) {
        for (let s = 0; s < lens.length; s++) {
            if (lens[s] === L)
                syms.push(s);
        }
    }
    return { count, first, offset, syms, maxLen, used };
}
// Returns the decoded symbol, or -1 if no code matches (only possible for
// incomplete codes). Reads only as many bits as needed.
function decodeSym(r, t) {
    let code = 0;
    for (let L = 1; L <= t.maxLen; L++) {
        code = code * 2 + r.bit();
        const idx = code - t.first[L];
        if (idx >= 0 && idx < t.count[L])
            return t.syms[t.offset[L] + idx];
    }
    return -1;
}
function kraftSum(lens) {
    let s = 0;
    for (const l of lens)
        if (l > 0)
            s += 1 << (MAXLEN - l);
    return s;
}
// ---------------------------------------------------------------------------
// Block contents
// ---------------------------------------------------------------------------
// Type 2 header: returns literal/length and distance tables.
function readDynamic(r) {
    const aRaw = r.bits(9);
    if (aRaw > 255)
        fail("TABLE"); // A = aRaw + 257 must be at most 512
    const A = aRaw + 257;
    const B = r.bits(5) + 1;
    const total = A + B;
    const lens = new Array(total).fill(0);
    let idx = 0;
    let prev = -1; // previous code length, -1 if none yet
    while (idx < total) {
        const u = r.bits(4);
        if (u <= 12) {
            lens[idx++] = u;
            prev = u;
        }
        else if (u === 13) {
            if (prev < 0)
                fail("TABLE");
            const n = 3 + r.bits(2);
            if (idx + n > total)
                fail("TABLE");
            for (let k = 0; k < n; k++)
                lens[idx++] = prev;
        }
        else if (u === 14) {
            const n = 3 + r.bits(4);
            if (idx + n > total)
                fail("TABLE");
            for (let k = 0; k < n; k++)
                lens[idx++] = 0;
            prev = 0;
        }
        else {
            const n = 19 + r.bits(7);
            if (idx + n > total)
                fail("TABLE");
            for (let k = 0; k < n; k++)
                lens[idx++] = 0;
            prev = 0;
        }
    }
    const litLens = lens.slice(0, A);
    const distLens = lens.slice(A);
    // Literal/length part: must be complete and symbol 256 must have a length.
    if (litLens[256] === 0 || kraftSum(litLens) !== FULL)
        fail("TABLE");
    // Distance part: empty, or a single symbol of length 1, or complete.
    const distNonzero = distLens.filter((l) => l > 0);
    const distOk = distNonzero.length === 0 ||
        (distNonzero.length === 1 && distNonzero[0] === 1) ||
        kraftSum(distLens) === FULL;
    if (!distOk)
        fail("TABLE");
    return { lit: buildTable(litLens), dist: buildTable(distLens) };
}
// Decodes symbols of a type 1 or type 2 block up to and including symbol 256.
// dist === null means fixed distances (5 bits each).
function inflateBlock(r, out, version, st, lit, dist) {
    for (;;) {
        const s = decodeSym(r, lit);
        if (s < 0)
            fail("CODE");
        if (s < 256) {
            out.push(s);
            continue;
        }
        if (s === 256)
            return;
        // Length.
        let len;
        if (s <= 264) {
            len = s - 254;
        }
        else {
            const q = (s - 265) >> 2;
            const rr = (s - 265) & 3;
            if (q > 15)
                fail("CODE");
            len = 11 + 8 * ((1 << q) - 1) + rr * (1 << (q + 1)) + r.bits(q + 1);
        }
        // Distance symbol.
        let d;
        if (dist === null) {
            d = r.bits(5);
        }
        else {
            if (dist.used === 0)
                fail("CODE");
            d = decodeSym(r, dist);
            if (d < 0)
                fail("CODE");
        }
        // Distance value.
        let D;
        if (version === 2 && d === 0) {
            if (st.lastDist < 0)
                fail("DISTANCE");
            D = st.lastDist;
        }
        else if (d <= 3) {
            D = d + 1;
        }
        else {
            const q = (d - 4) >> 1;
            const rr = (d - 4) & 1;
            D = 5 + 4 * ((1 << q) - 1) + rr * (1 << (q + 1)) + r.bits(q + 1);
        }
        if (D > out.len)
            fail("DISTANCE");
        st.lastDist = D;
        for (let i = 0; i < len; i++)
            out.push(out.buf[out.len - D]);
    }
}
function checksum(out) {
    let a = 1;
    let b = 0;
    for (let i = 0; i < out.len; i++) {
        a = (a + out.buf[i]) % 65521;
        b = (b + a * 3) % 65521;
    }
    return b * 65536 + a;
}
// ---------------------------------------------------------------------------
// Whole stream
// ---------------------------------------------------------------------------
function unpack(data) {
    const r = new BitReader(data);
    if (r.bits(16) !== 0x5a4b)
        fail("MAGIC");
    const version = r.bits(8);
    if (version !== 1 && version !== 2)
        fail("VERSION");
    const out = new Output();
    const st = { lastDist: -1 };
    let last = 0;
    do {
        last = r.bits(1);
        const type = r.bits(2);
        if (type === 0) {
            r.align();
            const n = r.bits(16);
            const nn = r.bits(16);
            if ((n ^ nn) !== 0xffff)
                fail("LENGTH");
            for (let i = 0; i < n; i++)
                out.push(r.bits(8));
        }
        else if (type === 1) {
            const lens = [];
            for (let s = 0; s < 384; s++)
                lens.push(s < 256 ? 9 : 8);
            inflateBlock(r, out, version, st, buildTable(lens), null);
        }
        else if (type === 2) {
            const { lit, dist } = readDynamic(r);
            inflateBlock(r, out, version, st, lit, dist);
        }
        else {
            fail("TYPE");
        }
    } while (last === 0);
    r.align();
    const sum = r.bits(32);
    let expect = checksum(out);
    if (version === 2)
        expect = (~expect) >>> 0;
    if (sum !== expect)
        fail("SUM");
    const size = r.bits(32);
    if (size !== out.len)
        fail("SIZE");
    if (r.remaining() > 0)
        fail("EXTRA");
    return out;
}
// ---------------------------------------------------------------------------
// Report
// ---------------------------------------------------------------------------
function fnv1a(out) {
    let h = 0x811c9dc5 | 0;
    for (let i = 0; i < out.len; i++) {
        h = Math.imul(h ^ out.buf[i], 0x01000193);
    }
    return (h >>> 0).toString(16).padStart(8, "0");
}
function report(out) {
    let text = `OK ${out.len} ${fnv1a(out)}\n`;
    const n = Math.min(200, out.len);
    const lines = [];
    let cur = "";
    for (let i = 0; i < n; i++) {
        const b = out.buf[i];
        let tok;
        if (b === 0x5c)
            tok = "\\\\";
        else if (b === 0x0a)
            tok = "\\n";
        else if (b >= 32 && b <= 126)
            tok = String.fromCharCode(b);
        else
            tok = "\\x" + b.toString(16).padStart(2, "0");
        if (cur.length + tok.length > 64) {
            lines.push(cur);
            cur = "";
        }
        cur += tok;
    }
    if (cur.length > 0)
        lines.push(cur);
    for (const line of lines)
        text += line + "\n";
    return text;
}
function main() {
    let text;
    try {
        const data = parseHex(fs.readFileSync(0));
        text = report(unpack(data));
    }
    catch (e) {
        if (e instanceof Fail)
            text = `ERROR ${e.code}\n`;
        else
            throw e;
    }
    process.stdout.write(text);
}
main();
