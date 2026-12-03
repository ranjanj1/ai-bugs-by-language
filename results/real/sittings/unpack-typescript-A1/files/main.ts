import { readFileSync } from "node:fs";

class Fail {
  readonly code: string;
  constructor(code: string) {
    this.code = code;
  }
}

function fail(code: string): never {
  throw new Fail(code);
}

// ---------------------------------------------------------------- state

let data: Uint8Array = new Uint8Array(0);
let totalBits = 0;
let bitPos = 0;

let version = 0;
let lastDist = 0; // 0 = no copy yet (version 2 distance symbol 0)

let out: Uint8Array = new Uint8Array(1 << 16);
let outLen = 0;

function ensure(extra: number): void {
  const need = outLen + extra;
  if (need <= out.length) return;
  let cap = out.length * 2;
  while (cap < need) cap *= 2;
  const grown = new Uint8Array(cap);
  grown.set(out.subarray(0, outLen));
  out = grown;
}

// ---------------------------------------------------------------- bits

function readBit(): number {
  if (bitPos >= totalBits) fail("END");
  const bit = (data[bitPos >>> 3] >>> (7 - (bitPos & 7))) & 1;
  bitPos++;
  return bit;
}

function readBits(k: number): number {
  if (bitPos + k > totalBits) fail("END");
  let v = 0;
  for (let i = 0; i < k; i++) v = v * 2 + readBit();
  return v;
}

function alignToByte(): void {
  bitPos = Math.ceil(bitPos / 8) * 8;
}

// ---------------------------------------------------------------- codes

interface Code {
  kind: "normal" | "single" | "empty";
  count: number[]; // count[len] for len 0..12
  symbols: number[]; // symbols sorted by (length, symbol)
  single: number; // the only symbol, for kind "single"
}

// Builds the canonical code. For the literal/length part (isDist = false)
// the code must be complete. For the distance part (isDist = true) the two
// special cases (no symbols; one symbol of length 1) are allowed.
function buildCode(lengths: number[], isDist: boolean): Code {
  const count: number[] = new Array<number>(13).fill(0);
  let used = 0;
  let space = 0; // sum of 2^-len scaled by 2^12
  let lastSym = 0;
  for (let s = 0; s < lengths.length; s++) {
    const l = lengths[s];
    if (l > 0) {
      count[l]++;
      used++;
      space += 1 << (12 - l);
      lastSym = s;
    }
  }
  const symbols: number[] = [];
  for (let l = 1; l <= 12; l++) {
    for (let s = 0; s < lengths.length; s++) {
      if (lengths[s] === l) symbols.push(s);
    }
  }
  if (isDist && used === 0) {
    return { kind: "empty", count, symbols, single: 0 };
  }
  if (isDist && used === 1 && lengths[lastSym] === 1) {
    return { kind: "single", count, symbols, single: lastSym };
  }
  if (space !== 4096) fail("TABLE");
  return { kind: "normal", count, symbols, single: 0 };
}

// Decodes one symbol from a complete code, reading bits one at a time.
function decodeSym(c: Code): number {
  let code = 0;
  let first = 0;
  let index = 0;
  for (let len = 1; len <= 12; len++) {
    code |= readBit();
    const cnt = c.count[len];
    if (code - first < cnt) return c.symbols[index + code - first];
    index += cnt;
    first = (first + cnt) << 1;
    code <<= 1;
  }
  // Not reached for complete codes.
  throw new Fail("CODE");
}

function decodeDist(c: Code): number {
  if (c.kind === "empty") fail("CODE");
  if (c.kind === "single") {
    if (readBit() === 1) fail("CODE");
    return c.single;
  }
  return decodeSym(c);
}

const fixedLitLens: number[] = [];
for (let s = 0; s < 384; s++) fixedLitLens.push(s < 256 ? 9 : 8);
const FIXED_LIT: Code = buildCode(fixedLitLens, false);
const FIXED_DIST: Code = buildCode(new Array<number>(32).fill(5), true);

// ---------------------------------------------------------------- blocks

function inflateBlock(lit: Code, dist: Code): void {
  for (;;) {
    const s = decodeSym(lit);
    if (s < 256) {
      ensure(1);
      out[outLen++] = s;
      continue;
    }
    if (s === 256) return;

    let length: number;
    if (s <= 264) {
      length = s - 254;
    } else {
      const t = s - 265;
      const q = Math.floor(t / 4);
      const r = t % 4;
      if (q > 15) fail("CODE");
      length = 11 + 8 * (2 ** q - 1) + r * 2 ** (q + 1) + readBits(q + 1);
    }

    const d = decodeDist(dist);
    let distance: number;
    if (version === 2 && d === 0) {
      if (lastDist === 0) fail("DISTANCE");
      distance = lastDist;
    } else if (d <= 3) {
      distance = d + 1;
    } else {
      const q = Math.floor((d - 4) / 2);
      const r = (d - 4) % 2;
      distance = 5 + 4 * (2 ** q - 1) + r * 2 ** (q + 1) + readBits(q + 1);
    }
    if (distance > outLen) fail("DISTANCE");
    lastDist = distance;

    ensure(length);
    for (let i = 0; i < length; i++) {
      out[outLen] = out[outLen - distance];
      outLen++;
    }
  }
}

function storedBlock(): void {
  alignToByte();
  const n = readBits(16);
  const nc = readBits(16);
  if ((n ^ nc) !== 0xffff) fail("LENGTH");
  if (bitPos + n * 8 > totalBits) fail("END");
  ensure(n);
  const start = bitPos >>> 3;
  for (let i = 0; i < n; i++) out[outLen++] = data[start + i];
  bitPos += n * 8;
}

function dynamicBlock(): void {
  const a9 = readBits(9);
  if (a9 > 255) fail("TABLE");
  const A = a9 + 257;
  const B = readBits(5) + 1;
  const N = A + B;

  const lens: number[] = new Array<number>(N).fill(0);
  let i = 0;
  while (i < N) {
    const v = readBits(4);
    if (v <= 12) {
      lens[i++] = v;
    } else if (v === 13) {
      const cnt = 3 + readBits(2);
      if (i === 0 || i + cnt > N) fail("TABLE");
      const prev = lens[i - 1];
      for (let k = 0; k < cnt; k++) lens[i++] = prev;
    } else {
      const cnt = v === 14 ? 3 + readBits(4) : 19 + readBits(7);
      if (i + cnt > N) fail("TABLE");
      for (let k = 0; k < cnt; k++) lens[i++] = 0;
    }
  }

  const litCode = buildCode(lens.slice(0, A), false);
  if (lens[256] === 0) fail("TABLE");
  const distCode = buildCode(lens.slice(A), true);
  inflateBlock(litCode, distCode);
}

// ---------------------------------------------------------------- stream

function decodeAll(): void {
  if (readBits(16) !== 0x5a4b) fail("MAGIC");
  version = readBits(8);
  if (version !== 1 && version !== 2) fail("VERSION");

  for (;;) {
    const last = readBit();
    const type = readBits(2);
    if (type === 0) {
      storedBlock();
    } else if (type === 1) {
      inflateBlock(FIXED_LIT, FIXED_DIST);
    } else if (type === 2) {
      dynamicBlock();
    } else {
      fail("TYPE");
    }
    if (last === 1) break;
  }

  alignToByte();
  const sumVal = readBits(32);
  let a = 1;
  let b = 0;
  for (let i = 0; i < outLen; i++) {
    a = (a + out[i]) % 65521;
    b = (b + a * 3) % 65521;
  }
  let sum = b * 65536 + a;
  if (version === 2) sum = 0xffffffff - sum;
  if (sumVal !== sum) fail("SUM");

  const sizeVal = readBits(32);
  if (sizeVal !== outLen) fail("SIZE");

  if (bitPos !== totalBits) fail("EXTRA");
}

// ---------------------------------------------------------------- output

function previewLines(): string[] {
  const lines: string[] = [];
  let cur = "";
  let curLen = 0;
  const lim = Math.min(outLen, 200);
  for (let i = 0; i < lim; i++) {
    const x = out[i];
    let tok: string;
    if (x === 0x5c) tok = "\\\\";
    else if (x === 0x0a) tok = "\\n";
    else if (x >= 32 && x <= 126) tok = String.fromCharCode(x);
    else tok = "\\x" + x.toString(16).padStart(2, "0");
    if (curLen + tok.length > 64) {
      lines.push(cur);
      cur = "";
      curLen = 0;
    }
    cur += tok;
    curLen += tok.length;
  }
  if (curLen > 0) lines.push(cur);
  return lines;
}

function main(): void {
  const input = readFileSync(0);

  // Hex parsing: spaces and newlines are skipped; anything else is an error.
  const bytes = new Uint8Array(Math.ceil(input.length / 2));
  let nb = 0;
  let hi = -1;
  let ok = true;
  for (let i = 0; i < input.length; i++) {
    const c = input[i];
    if (c === 0x20 || c === 0x0a) continue;
    let v: number;
    if (c >= 0x30 && c <= 0x39) v = c - 0x30;
    else if (c >= 0x61 && c <= 0x66) v = c - 0x61 + 10;
    else if (c >= 0x41 && c <= 0x46) v = c - 0x41 + 10;
    else {
      ok = false;
      break;
    }
    if (hi < 0) {
      hi = v;
    } else {
      bytes[nb++] = hi * 16 + v;
      hi = -1;
    }
  }
  if (!ok || hi >= 0) {
    process.stdout.write("ERROR HEX\n");
    return;
  }

  data = bytes.subarray(0, nb);
  totalBits = nb * 8;
  bitPos = 0;

  try {
    decodeAll();
  } catch (e) {
    if (e instanceof Fail) {
      process.stdout.write(`ERROR ${e.code}\n`);
      return;
    }
    throw e;
  }

  let h = 0x811c9dc5;
  for (let i = 0; i < outLen; i++) {
    h = Math.imul(h ^ out[i], 16777619) >>> 0;
  }
  const hash = h.toString(16).padStart(8, "0");

  const parts: string[] = [`OK ${outLen} ${hash}`, ...previewLines()];
  process.stdout.write(parts.join("\n") + "\n");
}

main();
