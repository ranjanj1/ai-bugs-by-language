import { readFileSync } from "node:fs";

// ---------------------------------------------------------------------------
// Data model
// ---------------------------------------------------------------------------

// A number is neg? -1 : 1 times d * 10^e, where d is a digit string with no
// leading and no trailing zeros (or "" for zero). Such a form is unique.
type Num = { neg: boolean; d: string; e: number };

type Value =
  | { t: "null" }
  | { t: "bool"; v: boolean }
  | { t: "num"; n: Num }
  | { t: "str"; v: string }
  | { t: "arr"; v: Value[] }
  | { t: "obj"; m: Map<string, Value> };

class JsonError extends Error {}

function fail(): never {
  throw new JsonError("invalid");
}

const MAX_DEPTH = 2000;
const MAX_NUM_LEN = 400;

function isDigit(c: number): boolean {
  return c >= 0x30 && c <= 0x39;
}

// ---------------------------------------------------------------------------
// Parser (strict RFC 8259, only U+0020 counts as white space)
// ---------------------------------------------------------------------------

function parseJson(text: string): Value {
  const n = text.length;
  let pos = 0;

  const skip = (): void => {
    while (pos < n && text.charCodeAt(pos) === 0x20) pos++;
  };

  const literal = (w: string): void => {
    if (text.startsWith(w, pos)) pos += w.length;
    else fail();
  };

  const parseString = (): string => {
    // precondition: text[pos] is '"'
    pos++;
    const parts: string[] = [];
    let start = pos;
    for (;;) {
      if (pos >= n) fail();
      const c = text.charCodeAt(pos);
      if (c === 0x22) {
        parts.push(text.slice(start, pos));
        pos++;
        break;
      }
      if (c < 0x20) fail();
      if (c === 0x5c) {
        parts.push(text.slice(start, pos));
        const esc = text.charCodeAt(pos + 1);
        pos += 2;
        switch (esc) {
          case 0x22: parts.push('"'); break;
          case 0x5c: parts.push("\\"); break;
          case 0x2f: parts.push("/"); break;
          case 0x62: parts.push("\b"); break;
          case 0x66: parts.push("\f"); break;
          case 0x6e: parts.push("\n"); break;
          case 0x72: parts.push("\r"); break;
          case 0x74: parts.push("\t"); break;
          case 0x75: {
            const hex = text.slice(pos, pos + 4);
            if (!/^[0-9a-fA-F]{4}$/.test(hex)) fail();
            parts.push(String.fromCharCode(parseInt(hex, 16)));
            pos += 4;
            break;
          }
          default:
            fail();
        }
        start = pos;
      } else {
        pos++;
      }
    }
    return parts.join("");
  };

  const parseNumber = (): Num => {
    const start = pos;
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
      while (pos < n && isDigit(text.charCodeAt(pos))) pos++;
    } else {
      fail();
    }
    const intPart = text.slice(intStart, pos);

    let fracPart = "";
    if (text.charCodeAt(pos) === 0x2e) {
      pos++;
      const fs = pos;
      while (pos < n && isDigit(text.charCodeAt(pos))) pos++;
      if (pos === fs) fail();
      fracPart = text.slice(fs, pos);
    }

    let exp = 0;
    const ce = text.charCodeAt(pos);
    if (ce === 0x65 || ce === 0x45) {
      pos++;
      let eneg = false;
      const cs = text.charCodeAt(pos);
      if (cs === 0x2b) {
        pos++;
      } else if (cs === 0x2d) {
        eneg = true;
        pos++;
      }
      const ds = pos;
      while (pos < n && isDigit(text.charCodeAt(pos))) pos++;
      const len = pos - ds;
      if (len === 0 || len > 4) fail();
      exp = parseInt(text.slice(ds, pos), 10);
      if (eneg) exp = -exp;
    }

    if (pos - start > MAX_NUM_LEN) fail();

    const digits = intPart + fracPart;
    let lo = 0;
    while (lo < digits.length && digits[lo] === "0") lo++;
    if (lo === digits.length) return { neg: false, d: "", e: 0 };
    let hi = digits.length;
    while (digits[hi - 1] === "0") hi--;
    return {
      neg,
      d: digits.slice(lo, hi),
      e: exp - fracPart.length + (digits.length - hi),
    };
  };

  const parseValue = (depth: number): Value => {
    if (pos >= n) fail();
    const c = text.charCodeAt(pos);

    if (c === 0x7b) {
      // object
      if (depth + 1 > MAX_DEPTH) fail();
      pos++;
      const m = new Map<string, Value>();
      skip();
      if (text.charCodeAt(pos) === 0x7d) {
        pos++;
        return { t: "obj", m };
      }
      for (;;) {
        skip();
        if (text.charCodeAt(pos) !== 0x22) fail();
        const key = parseString();
        skip();
        if (text.charCodeAt(pos) !== 0x3a) fail();
        pos++;
        skip();
        const v = parseValue(depth + 1);
        m.set(key, v); // last occurrence wins
        skip();
        const d = text.charCodeAt(pos);
        if (d === 0x2c) {
          pos++;
          continue;
        }
        if (d === 0x7d) {
          pos++;
          break;
        }
        fail();
      }
      return { t: "obj", m };
    }

    if (c === 0x5b) {
      // array
      if (depth + 1 > MAX_DEPTH) fail();
      pos++;
      const arr: Value[] = [];
      skip();
      if (text.charCodeAt(pos) === 0x5d) {
        pos++;
        return { t: "arr", v: arr };
      }
      for (;;) {
        skip();
        arr.push(parseValue(depth + 1));
        skip();
        const d = text.charCodeAt(pos);
        if (d === 0x2c) {
          pos++;
          continue;
        }
        if (d === 0x5d) {
          pos++;
          break;
        }
        fail();
      }
      return { t: "arr", v: arr };
    }

    if (c === 0x22) return { t: "str", v: parseString() };
    if (c === 0x74) {
      literal("true");
      return { t: "bool", v: true };
    }
    if (c === 0x66) {
      literal("false");
      return { t: "bool", v: false };
    }
    if (c === 0x6e) {
      literal("null");
      return { t: "null" };
    }
    if (c === 0x2d || isDigit(c)) return { t: "num", n: parseNumber() };
    fail();
  };

  skip();
  const v = parseValue(0);
  skip();
  if (pos !== n) fail();
  return v;
}

// ---------------------------------------------------------------------------
// Comparison and escaping helpers
// ---------------------------------------------------------------------------

// Compare strings by code point.
function cmpCp(a: string, b: string): number {
  let i = 0;
  let j = 0;
  while (i < a.length && j < b.length) {
    const ca = a.codePointAt(i) as number;
    const cb = b.codePointAt(j) as number;
    if (ca !== cb) return ca < cb ? -1 : 1;
    i += ca > 0xffff ? 2 : 1;
    j += cb > 0xffff ? 2 : 1;
  }
  if (i < a.length) return 1;
  if (j < b.length) return -1;
  return 0;
}

function hex4(c: number): string {
  return "\\u" + c.toString(16).padStart(4, "0");
}

// Canonical JSON string escaping.
function escStr(s: string): string {
  let out = '"';
  for (let i = 0; i < s.length; i++) {
    const c = s.charCodeAt(i);
    if (c >= 0xd800 && c <= 0xdfff) {
      if (c <= 0xdbff && i + 1 < s.length) {
        const d = s.charCodeAt(i + 1);
        if (d >= 0xdc00 && d <= 0xdfff) {
          out += s[i] + s[i + 1];
          i++;
          continue;
        }
      }
      out += hex4(c);
      continue;
    }
    switch (c) {
      case 0x22: out += '\\"'; break;
      case 0x5c: out += "\\\\"; break;
      case 0x08: out += "\\b"; break;
      case 0x0c: out += "\\f"; break;
      case 0x0a: out += "\\n"; break;
      case 0x0d: out += "\\r"; break;
      case 0x09: out += "\\t"; break;
      default:
        out += c < 0x20 ? hex4(c) : s[i];
    }
  }
  return out + '"';
}

// Pointer name escaping: ~ -> ~0, / -> ~1, lone surrogates -> \uxxxx,
// everything else written as its characters.
function escPtr(s: string): string {
  let out = "";
  for (let i = 0; i < s.length; i++) {
    const c = s.charCodeAt(i);
    if (c >= 0xd800 && c <= 0xdfff) {
      if (c <= 0xdbff && i + 1 < s.length) {
        const d = s.charCodeAt(i + 1);
        if (d >= 0xdc00 && d <= 0xdfff) {
          out += s[i] + s[i + 1];
          i++;
          continue;
        }
      }
      out += hex4(c);
    } else if (c === 0x7e) {
      out += "~0";
    } else if (c === 0x2f) {
      out += "~1";
    } else {
      out += s[i];
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// Numbers
// ---------------------------------------------------------------------------

// value = 0.d * 10^e, with d nonempty and without trailing zeros.
function fmtNum(neg: boolean, d: string, e: number): string {
  const nd = d.length;
  let s: string;
  if (e >= -5 && e <= 21) {
    if (e <= 0) s = "0." + "0".repeat(-e) + d;
    else if (e < nd) s = d.slice(0, e) + "." + d.slice(e);
    else s = d + "0".repeat(e - nd);
  } else {
    const x = e - 1;
    s =
      d.slice(0, 1) +
      (nd > 1 ? "." + d.slice(1) : "") +
      "e" +
      (x < 0 ? "-" : "+") +
      Math.abs(x).toString();
  }
  return neg ? "-" + s : s;
}

function numCanon(x: Num): string {
  if (x.d === "") return "0";
  // d * 10^e = 0.d * 10^(len(d) + e)
  return fmtNum(x.neg, x.d, x.d.length + x.e);
}

// ---------------------------------------------------------------------------
// Canonical output
// ---------------------------------------------------------------------------

function writeCanon(v: Value, out: string[]): void {
  switch (v.t) {
    case "null":
      out.push("null");
      return;
    case "bool":
      out.push(v.v ? "true" : "false");
      return;
    case "num":
      out.push(numCanon(v.n));
      return;
    case "str":
      out.push(escStr(v.v));
      return;
    case "arr": {
      out.push("[");
      for (let i = 0; i < v.v.length; i++) {
        if (i > 0) out.push(",");
        writeCanon(v.v[i] as Value, out);
      }
      out.push("]");
      return;
    }
    case "obj": {
      const keys = [...v.m.keys()].sort(cmpCp);
      out.push("{");
      for (let i = 0; i < keys.length; i++) {
        const k = keys[i] as string;
        if (i > 0) out.push(",");
        out.push(escStr(k), ":");
        writeCanon(v.m.get(k) as Value, out);
      }
      out.push("}");
      return;
    }
  }
}

function canonStr(v: Value): string {
  const out: string[] = [];
  writeCanon(v, out);
  return out.join("");
}

// ---------------------------------------------------------------------------
// Merge patch
// ---------------------------------------------------------------------------

function merge(j: Value | undefined, k: Value): Value {
  if (k.t !== "obj") return k;
  const target = new Map<string, Value>(
    j !== undefined && j.t === "obj" ? j.m : undefined,
  );
  for (const [name, v] of k.m) {
    if (v.t === "null") target.delete(name);
    else target.set(name, merge(target.get(name), v));
  }
  return { t: "obj", m: target };
}

// ---------------------------------------------------------------------------
// Diff
// ---------------------------------------------------------------------------

function scalarEq(a: Value, b: Value): boolean {
  if (a.t !== b.t) return false;
  if (a.t === "null") return true;
  if (a.t === "bool" && b.t === "bool") return a.v === b.v;
  if (a.t === "num" && b.t === "num") {
    return a.n.neg === b.n.neg && a.n.d === b.n.d && a.n.e === b.n.e;
  }
  if (a.t === "str" && b.t === "str") return a.v === b.v;
  return false;
}

function diffVals(a: Value, b: Value, ptr: string, out: string[]): void {
  if (a.t === "obj" && b.t === "obj") {
    const names = new Set<string>(a.m.keys());
    for (const k of b.m.keys()) names.add(k);
    const sorted = [...names].sort(cmpCp);
    for (const name of sorted) {
      const cp = ptr + "/" + escPtr(name);
      const av = a.m.get(name);
      const bv = b.m.get(name);
      if (av === undefined && bv !== undefined) out.push("+" + cp);
      else if (av !== undefined && bv === undefined) out.push("-" + cp);
      else if (av !== undefined && bv !== undefined) diffVals(av, bv, cp, out);
    }
    return;
  }
  if (a.t === "arr" && b.t === "arr") {
    const len = Math.max(a.v.length, b.v.length);
    for (let i = 0; i < len; i++) {
      const cp = ptr + "/" + i.toString();
      if (i >= a.v.length) out.push("+" + cp);
      else if (i >= b.v.length) out.push("-" + cp);
      else diffVals(a.v[i] as Value, b.v[i] as Value, cp, out);
    }
    return;
  }
  if (!scalarEq(a, b)) out.push("*" + ptr);
}

// ---------------------------------------------------------------------------
// Sum (exact)
// ---------------------------------------------------------------------------

function sumNums(v: Value, acc: Map<number, bigint>): void {
  switch (v.t) {
    case "num": {
      const x = v.n;
      if (x.d === "") return;
      const big = BigInt(x.d) * (x.neg ? -1n : 1n);
      acc.set(x.e, (acc.get(x.e) ?? 0n) + big);
      return;
    }
    case "arr":
      for (const el of v.v) sumNums(el, acc);
      return;
    case "obj":
      for (const el of v.m.values()) sumNums(el, acc);
      return;
    default:
      return;
  }
}

// acc maps exponent e to the sum of coefficients S_e, meaning sum S_e * 10^e.
function sumCanon(acc: Map<number, bigint>): string {
  const ks = [...acc.keys()].sort((a, b) => a - b);
  if (ks.length === 0) return "0";
  // Horner from the highest exponent down to the lowest:
  // total = sum S_e * 10^(e - minE)
  let total = 0n;
  let prev = 0;
  for (let i = ks.length - 1; i >= 0; i--) {
    const e = ks[i] as number;
    const s = acc.get(e) as bigint;
    total = i === ks.length - 1 ? s : total * 10n ** BigInt(prev - e) + s;
    prev = e;
  }
  if (total === 0n) return "0";
  const neg = total < 0n;
  const digits = (neg ? -total : total).toString();
  let end = digits.length;
  while (digits[end - 1] === "0") end--;
  const d = digits.slice(0, end);
  const k = digits.length - end;
  const minE = ks[0] as number;
  return fmtNum(neg, d, d.length + minE + k);
}

// ---------------------------------------------------------------------------
// Pointers
// ---------------------------------------------------------------------------

function unescapePtr(s: string): string | null {
  if (!s.includes("~")) return s;
  let out = "";
  for (let i = 0; i < s.length; i++) {
    const c = s[i];
    if (c === "~") {
      const nx = s[i + 1];
      if (nx === "0") out += "~";
      else if (nx === "1") out += "/";
      else return null;
      i++;
    } else {
      out += c;
    }
  }
  return out;
}

// Returns the list of names, or null if the pointer is invalid.
function parsePointer(p: string): string[] | null {
  if (p === "") return [];
  if (p.charCodeAt(0) !== 0x2f) return null;
  const names: string[] = [];
  for (const part of p.slice(1).split("/")) {
    const u = unescapePtr(part);
    if (u === null) return null;
    names.push(u);
  }
  return names;
}

function getAt(root: Value, names: string[]): Value | null {
  let cur = root;
  for (const name of names) {
    if (cur.t === "obj") {
      const nx = cur.m.get(name);
      if (nx === undefined) return null;
      cur = nx;
    } else if (cur.t === "arr") {
      if (!/^(0|[1-9][0-9]*)$/.test(name)) return null;
      const idx = Number(name);
      if (idx >= cur.v.length) return null;
      cur = cur.v[idx] as Value;
    } else {
      return null;
    }
  }
  return cur;
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

function handle(line: string): string {
  const f = line.split("\t");
  const arg = (i: number): string => {
    if (i >= f.length) fail();
    return f[i] as string;
  };
  try {
    switch (f[0]) {
      case "CANON":
        return canonStr(parseJson(arg(1)));
      case "GET": {
        const ptr = arg(1);
        const root = parseJson(arg(2));
        const names = parsePointer(ptr);
        if (names === null) return "NONE";
        const found = getAt(root, names);
        if (found === null) return "NONE";
        return canonStr(found);
      }
      case "MERGE": {
        const j = parseJson(arg(1));
        const k = parseJson(arg(2));
        return canonStr(merge(j, k));
      }
      case "DIFF": {
        const j = parseJson(arg(1));
        const k = parseJson(arg(2));
        const out: string[] = [];
        diffVals(j, k, "", out);
        return out.length === 0 ? "SAME" : out.join("\n");
      }
      case "SUM": {
        const j = parseJson(arg(1));
        const acc = new Map<number, bigint>();
        sumNums(j, acc);
        return sumCanon(acc);
      }
      default:
        return "ERROR";
    }
  } catch {
    return "ERROR";
  }
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

const input = readFileSync(0, "utf8");
const results: string[] = [];
for (let line of input.split("\n")) {
  if (line.endsWith("\r")) line = line.slice(0, -1);
  if (line === "") continue;
  results.push(handle(line));
}
process.stdout.write(results.map((r) => r + "\n").join(""));
