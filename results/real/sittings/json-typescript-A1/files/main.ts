import * as fs from "node:fs";

// ---------------------------------------------------------------------------
// Types
// ---------------------------------------------------------------------------

// A number is stored exactly as  (-1)^neg * d * 10^p  with d a digit string
// that has no leading and no trailing zeros ("0" for zero, with neg = false).
type NumV = { t: "num"; neg: boolean; d: string; p: number };

type JV =
  | { t: "null" }
  | { t: "bool"; v: boolean }
  | NumV
  | { t: "str"; v: string }
  | { t: "arr"; items: JV[] }
  | { t: "obj"; map: Map<string, JV> };

class ParseError extends Error {}

const MAX_DEPTH = 2000;
const MAX_NUM_CHARS = 400;

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

function isDigitCode(c: number): boolean {
  return c >= 0x30 && c <= 0x39;
}

function hexVal(c: number): number {
  if (c >= 0x30 && c <= 0x39) return c - 0x30;
  if (c >= 0x41 && c <= 0x46) return c - 0x41 + 10;
  if (c >= 0x61 && c <= 0x66) return c - 0x61 + 10;
  return -1;
}

function hex4(c: number): string {
  return c.toString(16).padStart(4, "0");
}

// Code point order comparison of two JS strings.
function cmpStr(a: string, b: string): number {
  let i = 0;
  let j = 0;
  while (i < a.length && j < b.length) {
    const ca = a.codePointAt(i)!;
    const cb = b.codePointAt(j)!;
    if (ca !== cb) return ca < cb ? -1 : 1;
    i += ca > 0xffff ? 2 : 1;
    j += cb > 0xffff ? 2 : 1;
  }
  if (i < a.length) return 1;
  if (j < b.length) return -1;
  return 0;
}

// Builds a normalized number from a sign, a digit string and an exponent
// (value = digits * 10^p).
function makeNum(neg: boolean, digits: string, p: number): NumV {
  let i = 0;
  while (i < digits.length && digits.charCodeAt(i) === 0x30) i++;
  if (i === digits.length) return { t: "num", neg: false, d: "0", p: 0 };
  let j = digits.length;
  while (digits.charCodeAt(j - 1) === 0x30) j--;
  return { t: "num", neg, d: digits.slice(i, j), p: p + (digits.length - j) };
}

// ---------------------------------------------------------------------------
// JSON parser (strict, with the limits of the task)
// ---------------------------------------------------------------------------

function parseJson(text: string): JV {
  const n = text.length;
  let pos = 0;

  function skipWs(): void {
    while (pos < n && text.charCodeAt(pos) === 0x20) pos++;
  }

  // text[pos] is the opening quote
  function parseString(): string {
    pos++;
    let out = "";
    let start = pos;
    for (;;) {
      if (pos >= n) throw new ParseError("unterminated string");
      const c = text.charCodeAt(pos);
      if (c === 0x22) {
        out += text.slice(start, pos);
        pos++;
        return out;
      }
      if (c < 0x20) throw new ParseError("control character");
      if (c !== 0x5c) {
        pos++;
        continue;
      }
      // escape sequence
      out += text.slice(start, pos);
      pos++;
      if (pos >= n) throw new ParseError("bad escape");
      const e = text.charCodeAt(pos);
      if (e === 0x22) out += '"';
      else if (e === 0x5c) out += "\\";
      else if (e === 0x2f) out += "/";
      else if (e === 0x62) out += "\b";
      else if (e === 0x66) out += "\f";
      else if (e === 0x6e) out += "\n";
      else if (e === 0x72) out += "\r";
      else if (e === 0x74) out += "\t";
      else if (e === 0x75) {
        if (pos + 4 >= n) throw new ParseError("bad unicode escape");
        let code = 0;
        for (let k = 1; k <= 4; k++) {
          const h = hexVal(text.charCodeAt(pos + k));
          if (h < 0) throw new ParseError("bad unicode escape");
          code = code * 16 + h;
        }
        out += String.fromCharCode(code);
        pos += 4;
      } else {
        throw new ParseError("bad escape");
      }
      pos++;
      start = pos;
    }
  }

  function parseNumber(): NumV {
    const startPos = pos;
    let neg = false;
    if (text.charCodeAt(pos) === 0x2d) {
      neg = true;
      pos++;
    }
    const intStart = pos;
    const c0 = text.charCodeAt(pos);
    if (c0 === 0x30) {
      pos++;
    } else if (c0 >= 0x31 && c0 <= 0x39) {
      while (pos < n && isDigitCode(text.charCodeAt(pos))) pos++;
    } else {
      throw new ParseError("bad number");
    }
    const intPart = text.slice(intStart, pos);

    let fracPart = "";
    if (text.charCodeAt(pos) === 0x2e) {
      pos++;
      const fStart = pos;
      while (pos < n && isDigitCode(text.charCodeAt(pos))) pos++;
      if (pos === fStart) throw new ParseError("bad fraction");
      fracPart = text.slice(fStart, pos);
    }

    let expVal = 0;
    const ec = text.charCodeAt(pos);
    if (ec === 0x65 || ec === 0x45) {
      pos++;
      let eneg = false;
      const sc = text.charCodeAt(pos);
      if (sc === 0x2b || sc === 0x2d) {
        eneg = sc === 0x2d;
        pos++;
      }
      const eStart = pos;
      while (pos < n && isDigitCode(text.charCodeAt(pos))) pos++;
      const eLen = pos - eStart;
      if (eLen === 0 || eLen > 4) throw new ParseError("bad exponent");
      expVal = parseInt(text.slice(eStart, pos), 10);
      if (eneg) expVal = -expVal;
    }

    if (pos - startPos > MAX_NUM_CHARS) throw new ParseError("number too long");
    return makeNum(neg, intPart + fracPart, expVal - fracPart.length);
  }

  function parseValue(depth: number): JV {
    skipWs();
    if (pos >= n) throw new ParseError("unexpected end");
    const c = text.charCodeAt(pos);

    if (c === 0x7b) {
      // object
      if (depth + 1 > MAX_DEPTH) throw new ParseError("too deep");
      pos++;
      const map = new Map<string, JV>();
      skipWs();
      if (text.charCodeAt(pos) === 0x7d) {
        pos++;
        return { t: "obj", map };
      }
      for (;;) {
        skipWs();
        if (text.charCodeAt(pos) !== 0x22) throw new ParseError("expected name");
        const key = parseString();
        skipWs();
        if (text.charCodeAt(pos) !== 0x3a) throw new ParseError("expected colon");
        pos++;
        const val = parseValue(depth + 1);
        map.set(key, val); // last value of a repeated name wins
        skipWs();
        const d = text.charCodeAt(pos);
        if (d === 0x2c) {
          pos++;
          continue;
        }
        if (d === 0x7d) {
          pos++;
          return { t: "obj", map };
        }
        throw new ParseError("expected , or }");
      }
    }

    if (c === 0x5b) {
      // array
      if (depth + 1 > MAX_DEPTH) throw new ParseError("too deep");
      pos++;
      const items: JV[] = [];
      skipWs();
      if (text.charCodeAt(pos) === 0x5d) {
        pos++;
        return { t: "arr", items };
      }
      for (;;) {
        items.push(parseValue(depth + 1));
        skipWs();
        const d = text.charCodeAt(pos);
        if (d === 0x2c) {
          pos++;
          continue;
        }
        if (d === 0x5d) {
          pos++;
          return { t: "arr", items };
        }
        throw new ParseError("expected , or ]");
      }
    }

    if (c === 0x22) {
      return { t: "str", v: parseString() };
    }
    if (text.startsWith("true", pos)) {
      pos += 4;
      return { t: "bool", v: true };
    }
    if (text.startsWith("false", pos)) {
      pos += 5;
      return { t: "bool", v: false };
    }
    if (text.startsWith("null", pos)) {
      pos += 4;
      return { t: "null" };
    }
    if (c === 0x2d || isDigitCode(c)) {
      return parseNumber();
    }
    throw new ParseError("unexpected character");
  }

  const value = parseValue(0);
  skipWs();
  if (pos !== n) throw new ParseError("trailing characters");
  return value;
}

// ---------------------------------------------------------------------------
// Canonical output
// ---------------------------------------------------------------------------

function numCanon(v: NumV): string {
  if (v.d === "0") return "0";
  const n = v.d.length;
  const e = v.p + n; // value = 0.DDD * 10^e
  let body: string;
  if (e >= -5 && e <= 21) {
    if (e <= 0) {
      body = "0." + "0".repeat(-e) + v.d;
    } else if (e < n) {
      body = v.d.slice(0, e) + "." + v.d.slice(e);
    } else {
      body = v.d + "0".repeat(e - n);
    }
  } else {
    const x = e - 1;
    body =
      v.d[0] +
      (n > 1 ? "." + v.d.slice(1) : "") +
      "e" +
      (x < 0 ? "-" : "+") +
      String(Math.abs(x));
  }
  return v.neg ? "-" + body : body;
}

function quoteStr(s: string): string {
  const n = s.length;
  let out = '"';
  let start = 0;
  for (let i = 0; i < n; i++) {
    const c = s.charCodeAt(i);
    let rep: string | null = null;
    if (c === 0x22) {
      rep = '\\"';
    } else if (c === 0x5c) {
      rep = "\\\\";
    } else if (c < 0x20) {
      if (c === 0x08) rep = "\\b";
      else if (c === 0x0c) rep = "\\f";
      else if (c === 0x0a) rep = "\\n";
      else if (c === 0x0d) rep = "\\r";
      else if (c === 0x09) rep = "\\t";
      else rep = "\\u" + hex4(c);
    } else if (c >= 0xd800 && c <= 0xdbff) {
      const d = i + 1 < n ? s.charCodeAt(i + 1) : -1;
      if (d >= 0xdc00 && d <= 0xdfff) {
        // a proper pair: written directly
        i++;
        continue;
      }
      rep = "\\u" + hex4(c);
    } else if (c >= 0xdc00 && c <= 0xdfff) {
      rep = "\\u" + hex4(c);
    }
    if (rep !== null) {
      out += s.slice(start, i) + rep;
      start = i + 1;
    }
  }
  return out + s.slice(start) + '"';
}

function canon(v: JV): string {
  if (v.t === "null") return "null";
  if (v.t === "bool") return v.v ? "true" : "false";
  if (v.t === "num") return numCanon(v);
  if (v.t === "str") return quoteStr(v.v);
  if (v.t === "arr") {
    let s = "[";
    for (let i = 0; i < v.items.length; i++) {
      if (i > 0) s += ",";
      s += canon(v.items[i]);
    }
    return s + "]";
  }
  const keys = Array.from(v.map.keys()).sort(cmpStr);
  let s = "{";
  for (let i = 0; i < keys.length; i++) {
    if (i > 0) s += ",";
    s += quoteStr(keys[i]) + ":" + canon(v.map.get(keys[i])!);
  }
  return s + "}";
}

// ---------------------------------------------------------------------------
// Pointers
// ---------------------------------------------------------------------------

// Parses a pointer into unescaped segments; null if the pointer is invalid.
function parsePointer(p: string): string[] | null {
  if (p.length === 0) return [];
  if (p.charCodeAt(0) !== 0x2f) return null;
  const parts = p.slice(1).split("/");
  const out: string[] = [];
  for (const seg of parts) {
    let s = "";
    for (let i = 0; i < seg.length; i++) {
      const c = seg[i];
      if (c === "~") {
        const nx = seg[i + 1];
        if (nx === "0") s += "~";
        else if (nx === "1") s += "/";
        else return null;
        i++;
      } else {
        s += c;
      }
    }
    out.push(s);
  }
  return out;
}

function getPart(root: JV, ptr: string): JV | null {
  const segs = parsePointer(ptr);
  if (segs === null) return null;
  let cur: JV = root;
  for (const seg of segs) {
    if (cur.t === "obj") {
      const nx = cur.map.get(seg);
      if (nx === undefined) return null;
      cur = nx;
    } else if (cur.t === "arr") {
      if (!/^(0|[1-9][0-9]*)$/.test(seg)) return null;
      const idx = Number(seg);
      if (idx >= cur.items.length) return null;
      cur = cur.items[idx];
    } else {
      return null;
    }
  }
  return cur;
}

// Escapes a name for use inside a pointer in DIFF output: "~" and "/" as
// ~0 and ~1, lone surrogate halves as \uxxxx, everything else as characters.
function escPtr(name: string): string {
  const n = name.length;
  let out = "";
  for (let i = 0; i < n; i++) {
    const c = name.charCodeAt(i);
    if (c === 0x7e) {
      out += "~0";
    } else if (c === 0x2f) {
      out += "~1";
    } else if (c >= 0xd800 && c <= 0xdbff) {
      const d = i + 1 < n ? name.charCodeAt(i + 1) : -1;
      if (d >= 0xdc00 && d <= 0xdfff) {
        out += name[i] + name[i + 1];
        i++;
      } else {
        out += "\\u" + hex4(c);
      }
    } else if (c >= 0xdc00 && c <= 0xdfff) {
      out += "\\u" + hex4(c);
    } else {
      out += name[i];
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// MERGE (JSON merge patch, RFC 7396)
// ---------------------------------------------------------------------------

function mergeVal(j: JV | undefined, k: JV): JV {
  if (k.t !== "obj") return k;
  const base: Map<string, JV> =
    j !== undefined && j.t === "obj" ? new Map<string, JV>(j.map) : new Map<string, JV>();
  for (const [name, v] of k.map) {
    if (v.t === "null") {
      base.delete(name);
    } else {
      base.set(name, mergeVal(base.get(name), v));
    }
  }
  return { t: "obj", map: base };
}

// ---------------------------------------------------------------------------
// DIFF
// ---------------------------------------------------------------------------

function scalarEqual(a: JV, b: JV): boolean {
  if (a.t === "null") return b.t === "null";
  if (a.t === "bool") return b.t === "bool" && a.v === b.v;
  if (a.t === "num") return b.t === "num" && a.neg === b.neg && a.d === b.d && a.p === b.p;
  if (a.t === "str") return b.t === "str" && a.v === b.v;
  return false;
}

function diffVals(j: JV, k: JV, ptr: string, out: string[]): void {
  if (j.t === "obj" && k.t === "obj") {
    const keys = Array.from(new Set<string>([...j.map.keys(), ...k.map.keys()])).sort(cmpStr);
    for (const key of keys) {
      const jv = j.map.get(key);
      const kv = k.map.get(key);
      const cp = ptr + "/" + escPtr(key);
      if (jv === undefined && kv !== undefined) {
        out.push("+" + cp);
      } else if (jv !== undefined && kv === undefined) {
        out.push("-" + cp);
      } else if (jv !== undefined && kv !== undefined) {
        diffVals(jv, kv, cp, out);
      }
    }
    return;
  }
  if (j.t === "arr" && k.t === "arr") {
    const n = Math.max(j.items.length, k.items.length);
    for (let i = 0; i < n; i++) {
      const cp = ptr + "/" + String(i);
      if (i >= j.items.length) {
        out.push("+" + cp);
      } else if (i >= k.items.length) {
        out.push("-" + cp);
      } else {
        diffVals(j.items[i], k.items[i], cp, out);
      }
    }
    return;
  }
  if (!scalarEqual(j, k)) out.push("*" + ptr);
}

// ---------------------------------------------------------------------------
// SUM (exact)
// ---------------------------------------------------------------------------

function sumInto(v: JV, acc: Map<number, bigint>): void {
  if (v.t === "num") {
    const mag = BigInt(v.d);
    const sval = v.neg ? -mag : mag;
    acc.set(v.p, (acc.get(v.p) ?? 0n) + sval);
  } else if (v.t === "arr") {
    for (const x of v.items) sumInto(x, acc);
  } else if (v.t === "obj") {
    for (const x of v.map.values()) sumInto(x, acc);
  }
}

function sumCanon(root: JV): string {
  // acc maps an exponent p to the exact sum of the coefficients with that exponent
  const acc = new Map<number, bigint>();
  sumInto(root, acc);
  if (acc.size === 0) return "0";
  let emin = Infinity;
  for (const p of acc.keys()) {
    if (p < emin) emin = p;
  }
  // total = (sum) * 10^(-emin), computed exactly
  let total = 0n;
  for (const [p, s] of acc) {
    if (s !== 0n) total += s * 10n ** BigInt(p - emin);
  }
  if (total === 0n) return "0";
  const neg = total < 0n;
  const mag = neg ? -total : total;
  return numCanon(makeNum(neg, mag.toString(), emin));
}

// ---------------------------------------------------------------------------
// Command dispatch
// ---------------------------------------------------------------------------

function runCommand(line: string): string {
  const f = line.split("\t");
  try {
    const cmd = f[0];
    if (cmd === "CANON" && f.length === 2) {
      return canon(parseJson(f[1]));
    }
    if (cmd === "GET" && f.length === 3) {
      const root = parseJson(f[1]);
      const found = getPart(root, f[2]);
      return found === null ? "NONE" : canon(found);
    }
    if (cmd === "MERGE" && f.length === 3) {
      const j = parseJson(f[1]);
      const k = parseJson(f[2]);
      return canon(mergeVal(j, k));
    }
    if (cmd === "DIFF" && f.length === 3) {
      const j = parseJson(f[1]);
      const k = parseJson(f[2]);
      const out: string[] = [];
      diffVals(j, k, "", out);
      return out.length === 0 ? "SAME" : out.join("\n");
    }
    if (cmd === "SUM" && f.length === 2) {
      return sumCanon(parseJson(f[1]));
    }
    return "ERROR";
  } catch {
    return "ERROR";
  }
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

const raw = fs.readFileSync(0, "utf8");
const pieces = raw.split("\n");
const results: string[] = [];
for (const piece of pieces) {
  const line = piece.endsWith("\r") ? piece.slice(0, -1) : piece;
  if (line.length === 0) continue;
  results.push(runCommand(line));
}
process.stdout.write(results.map((r) => r + "\n").join(""));
