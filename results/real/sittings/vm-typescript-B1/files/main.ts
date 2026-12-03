// Assembler and emulator for the 32-bit machine described in the task.
// Reads the program from stdin, writes the run's output to stdout.
import * as fs from "node:fs";

const MEM_SIZE = 4096;
const STEP_LIMIT = 200000;
const TWO32 = 4294967296;
const INT_MAX = 2147483647;
const INT_MIN = -2147483648;

// ============================================================ lexer

type Tok =
  | { t: "id"; s: string }
  | { t: "dir"; s: string }
  | { t: "num"; v: bigint }
  | { t: "str"; s: string }
  | { t: "op"; s: string };

function isIdStart(c: string | undefined): boolean {
  return c !== undefined && ((c >= "a" && c <= "z") || (c >= "A" && c <= "Z") || c === "_");
}

function isDigit(c: string | undefined): boolean {
  return c !== undefined && c >= "0" && c <= "9";
}

function isIdChar(c: string | undefined): boolean {
  return isIdStart(c) || isDigit(c);
}

function parseNumber(text: string): bigint {
  if (/^0[xX][0-9a-fA-F]+$/.test(text)) return BigInt(text);
  if (/^[0-9]+$/.test(text)) return BigInt(text);
  return 0n;
}

// Splits one source line into tokens. A ';' outside a text or character
// literal starts a comment.
function lex(line: string): Tok[] {
  const toks: Tok[] = [];
  const n = line.length;
  let i = 0;
  while (i < n) {
    const c = line[i];
    if (c === " " || c === "\t" || c === "\r" || c === "\f" || c === "\v" || c === "﻿") {
      i++;
    } else if (c === ";") {
      break;
    } else if (isIdStart(c)) {
      let j = i + 1;
      while (j < n && isIdChar(line[j])) j++;
      toks.push({ t: "id", s: line.slice(i, j) });
      i = j;
    } else if (c === ".") {
      let j = i + 1;
      while (j < n && isIdChar(line[j])) j++;
      toks.push({ t: "dir", s: line.slice(i + 1, j).toLowerCase() });
      i = j;
    } else if (isDigit(c)) {
      let j = i + 1;
      while (j < n && isIdChar(line[j])) j++;
      toks.push({ t: "num", v: parseNumber(line.slice(i, j)) });
      i = j;
    } else if (c === "'") {
      // character literal: 'c' (one character)
      const cp = line.codePointAt(i + 1);
      if (cp !== undefined && i + 2 < n && line[i + 2] === "'") {
        toks.push({ t: "num", v: BigInt(cp) });
        i += 3;
      } else {
        i++;
      }
    } else if (c === '"') {
      let j = i + 1;
      let s = "";
      while (j < n && line[j] !== '"') {
        if (line[j] === "\\" && j + 1 < n) {
          const e = line[j + 1];
          s += e === "n" ? "\n" : e;
          j += 2;
        } else {
          s += line[j];
          j++;
        }
      }
      toks.push({ t: "str", s });
      i = j + 1;
    } else if ((c === "<" || c === ">") && line[i + 1] === c) {
      toks.push({ t: "op", s: c + c });
      i += 2;
    } else if ("+-*/%&^|~()[],#:".includes(c)) {
      toks.push({ t: "op", s: c });
      i++;
    } else {
      i++;
    }
  }
  return toks;
}

// ============================================================ expressions

type Ex =
  | { k: "num"; v: bigint }
  | { k: "name"; n: string }
  | { k: "un"; op: string; e: Ex }
  | { k: "bin"; op: string; l: Ex; r: Ex };

class ExprParser {
  pos = 0;
  readonly toks: Tok[];

  constructor(toks: Tok[]) {
    this.toks = toks;
  }

  private binary(next: () => Ex, ops: string[]): Ex {
    let l = next();
    for (;;) {
      const t = this.toks[this.pos];
      if (t !== undefined && t.t === "op" && ops.includes(t.s)) {
        this.pos++;
        const r = next();
        l = { k: "bin", op: t.s, l, r };
      } else {
        return l;
      }
    }
  }

  parseOr(): Ex {
    return this.binary(() => this.parseXor(), ["|"]);
  }

  parseXor(): Ex {
    return this.binary(() => this.parseAnd(), ["^"]);
  }

  parseAnd(): Ex {
    return this.binary(() => this.parseShift(), ["&"]);
  }

  parseShift(): Ex {
    return this.binary(() => this.parseAdd(), ["<<", ">>"]);
  }

  parseAdd(): Ex {
    return this.binary(() => this.parseMul(), ["+", "-"]);
  }

  parseMul(): Ex {
    return this.binary(() => this.parseUnary(), ["*", "/", "%"]);
  }

  parseUnary(): Ex {
    const t = this.toks[this.pos];
    if (t !== undefined && t.t === "op" && (t.s === "-" || t.s === "~")) {
      this.pos++;
      return { k: "un", op: t.s, e: this.parseUnary() };
    }
    return this.parsePrimary();
  }

  parsePrimary(): Ex {
    const t = this.toks[this.pos];
    this.pos++;
    if (t === undefined) return { k: "num", v: 0n };
    if (t.t === "num") return { k: "num", v: t.v };
    if (t.t === "id") return { k: "name", n: t.s };
    if (t.t === "op" && t.s === "(") {
      const e = this.parseOr();
      if (isOp(this.toks[this.pos], ")")) this.pos++;
      return e;
    }
    return { k: "num", v: 0n };
  }
}

function fullEx(toks: Tok[]): Ex {
  return new ExprParser(toks).parseOr();
}

function low32(v: bigint): number {
  return Number(BigInt.asUintN(32, v));
}

// Evaluates with 64-bit signed wrap-around. Unknown names read as 0 (they
// only occur while the symbol values are still being settled).
function evalEx(e: Ex, env: Map<string, bigint>): bigint {
  switch (e.k) {
    case "num":
      return BigInt.asIntN(64, e.v);
    case "name":
      return env.get(e.n) ?? 0n;
    case "un": {
      const v = evalEx(e.e, env);
      return e.op === "-" ? BigInt.asIntN(64, -v) : BigInt.asIntN(64, ~v);
    }
    case "bin": {
      const a = evalEx(e.l, env);
      const b = evalEx(e.r, env);
      switch (e.op) {
        case "+":
          return BigInt.asIntN(64, a + b);
        case "-":
          return BigInt.asIntN(64, a - b);
        case "*":
          return BigInt.asIntN(64, a * b);
        case "/":
          return b === 0n ? 0n : BigInt.asIntN(64, a / b);
        case "%":
          return b === 0n ? 0n : BigInt.asIntN(64, a % b);
        case "<<":
          return BigInt.asIntN(64, a << (b & 63n));
        case ">>":
          return a >> (b & 63n);
        case "&":
          return a & b;
        case "^":
          return a ^ b;
        case "|":
          return a | b;
        default:
          return 0n;
      }
    }
  }
  return 0n;
}

// ============================================================ statements

type POp =
  | { k: "reg"; r: number }
  | { k: "imm"; e: Ex }
  | { k: "mem"; base: number; sign: number; e: Ex | null };

type InsStmt = { k: "ins"; op: string; sig: string; ops: POp[] };

type Stmt =
  | { k: "word"; args: Ex[] }
  | { k: "byte"; args: Ex[] }
  | { k: "text"; bytes: Uint8Array }
  | { k: "space"; e: Ex }
  | { k: "org"; e: Ex }
  | { k: "const"; name: string; e: Ex }
  | { k: "nop" }
  | InsStmt;

interface Line {
  labels: string[];
  stmt: Stmt | null;
}

// Operand letters per mnemonic: d register, s register or #e, m memory,
// t expression (instruction number).
const SIGS = new Map<string, string>([
  ["mov", "ds"], ["add", "ds"], ["sub", "ds"], ["adc", "ds"], ["sbc", "ds"],
  ["mul", "ds"], ["mulh", "ds"], ["div", "ds"], ["rem", "ds"], ["udiv", "ds"], ["urem", "ds"],
  ["and", "ds"], ["or", "ds"], ["xor", "ds"], ["not", "d"], ["neg", "d"],
  ["shl", "ds"], ["shr", "ds"], ["sar", "ds"], ["ror", "ds"],
  ["cmp", "ds"], ["tst", "ds"],
  ["ld", "dm"], ["ldb", "dm"], ["ldbs", "dm"], ["st", "dm"], ["stb", "dm"], ["lea", "dm"],
  ["push", "s"], ["pop", "d"],
  ["jmp", "t"], ["jz", "t"], ["jnz", "t"], ["jc", "t"], ["jnc", "t"], ["jn", "t"], ["jnn", "t"],
  ["jv", "t"], ["jnv", "t"], ["jlt", "t"], ["jge", "t"], ["jgt", "t"], ["jle", "t"],
  ["jb", "t"], ["jae", "t"], ["ja", "t"], ["jbe", "t"],
  ["call", "t"], ["ret", ""], ["callr", "d"], ["jmpr", "d"], ["trap", "t"],
  ["out", "d"], ["outu", "d"], ["outx", "d"], ["outc", "d"], ["in", "d"],
  ["nop", ""], ["halt", ""],
]);

function isOp(t: Tok | undefined, s: string): boolean {
  return t !== undefined && t.t === "op" && t.s === s;
}

// Register number for r0..r7 and sp (any letter case), otherwise -1.
function regIndex(name: string): number {
  const s = name.toLowerCase();
  if (s === "sp") return 7;
  if (s.length === 2 && s[0] === "r" && s[1] >= "0" && s[1] <= "7") return s.charCodeAt(1) - 48;
  return -1;
}

function regOf(toks: Tok[]): number {
  if (toks.length !== 1) return -1;
  const t = toks[0];
  return t.t === "id" ? regIndex(t.s) : -1;
}

function splitArgs(toks: Tok[]): Tok[][] {
  if (toks.length === 0) return [];
  const out: Tok[][] = [[]];
  for (const t of toks) {
    if (t.t === "op" && t.s === ",") out.push([]);
    else out[out.length - 1].push(t);
  }
  return out;
}

function parseMem(toks: Tok[]): POp {
  let inner = toks;
  if (isOp(inner[0], "[")) inner = inner.slice(1);
  if (inner.length > 0 && isOp(inner[inner.length - 1], "]")) inner = inner.slice(0, -1);
  const first = inner[0];
  if (first !== undefined && first.t === "id" && regIndex(first.s) >= 0) {
    const base = regIndex(first.s);
    const rest = inner.slice(1);
    if (rest.length === 0) return { k: "mem", base, sign: 1, e: null };
    const sign = isOp(rest[0], "-") ? -1 : 1;
    return { k: "mem", base, sign, e: fullEx(rest.slice(1)) };
  }
  return { k: "mem", base: -1, sign: 1, e: fullEx(inner) };
}

function parseOperand(c: string, toks: Tok[]): POp {
  if (c === "d") return { k: "reg", r: Math.max(0, regOf(toks)) };
  if (c === "m") return parseMem(toks);
  if (c === "s") {
    const r = regOf(toks);
    if (r >= 0) return { k: "reg", r };
  }
  const body = isOp(toks[0], "#") ? toks.slice(1) : toks;
  return { k: "imm", e: fullEx(body) };
}

function parseInstruction(name: string, rest: Tok[]): Stmt {
  const sig = SIGS.get(name);
  if (sig === undefined) return { k: "nop" };
  const parts = splitArgs(rest);
  const ops: POp[] = [];
  for (let k = 0; k < sig.length; k++) {
    ops.push(parseOperand(sig[k], k < parts.length ? parts[k] : []));
  }
  return { k: "ins", op: name, sig, ops };
}

function parseDirective(name: string, rest: Tok[], inputs: number[]): Stmt {
  switch (name) {
    case "word":
      return { k: "word", args: splitArgs(rest).map((a) => fullEx(a)) };
    case "byte":
      return { k: "byte", args: splitArgs(rest).map((a) => fullEx(a)) };
    case "text": {
      let s = "";
      for (const t of rest) if (t.t === "str") s += t.s;
      return { k: "text", bytes: Buffer.from(s, "utf8") };
    }
    case "space":
      return { k: "space", e: fullEx(rest) };
    case "org":
      return { k: "org", e: fullEx(rest) };
    case "const": {
      const nameTok = rest[0];
      let body = rest.slice(1);
      if (isOp(body[0], ",")) body = body.slice(1);
      const name2 = nameTok !== undefined && nameTok.t === "id" ? nameTok.s : "";
      return { k: "const", name: name2, e: fullEx(body) };
    }
    case "input": {
      let neg = false;
      for (const t of rest) {
        if (t.t === "op") {
          neg = t.s === "-";
        } else if (t.t === "num") {
          const v = neg ? -t.v : t.v;
          inputs.push(low32(v));
          neg = false;
        }
      }
      return { k: "nop" };
    }
    default:
      return { k: "nop" };
  }
}

function parseLine(toks: Tok[], inputs: number[]): Line {
  const labels: string[] = [];
  let i = 0;
  while (i + 1 < toks.length) {
    const a = toks[i];
    const b = toks[i + 1];
    if (a.t === "id" && b.t === "op" && b.s === ":") {
      labels.push(a.s);
      i += 2;
    } else {
      break;
    }
  }
  if (i >= toks.length) return { labels, stmt: null };
  const head = toks[i];
  const rest = toks.slice(i + 1);
  if (head.t === "dir") return { labels, stmt: parseDirective(head.s, rest, inputs) };
  if (head.t === "id") return { labels, stmt: parseInstruction(head.s.toLowerCase(), rest) };
  return { labels, stmt: null };
}

// ============================================================ assembler

interface Ins {
  op: string;
  d: number; // destination register, or -1
  isReg: boolean; // source operand: register (sv = index) or immediate (sv = value)
  sv: number;
  base: number; // memory base register, or -1 for an absolute address
  off: number; // memory offset (u32), or absolute address
  t: number; // jump / trap target (u32)
}

function resolveIns(st: InsStmt, env: Map<string, bigint>): Ins {
  const ins: Ins = { op: st.op, d: -1, isReg: false, sv: 0, base: -1, off: 0, t: 0 };
  for (let k = 0; k < st.sig.length && k < st.ops.length; k++) {
    const c = st.sig[k];
    const p = st.ops[k];
    if (p.k === "reg") {
      if (c === "d") {
        ins.d = p.r;
      } else {
        ins.isReg = true;
        ins.sv = p.r;
      }
    } else if (p.k === "imm") {
      const v = low32(evalEx(p.e, env));
      if (c === "t") {
        ins.t = v;
      } else {
        ins.isReg = false;
        ins.sv = v;
      }
    } else {
      ins.base = p.base;
      if (p.e === null) {
        ins.off = 0;
      } else {
        const v = evalEx(p.e, env);
        ins.off = low32(p.sign > 0 || p.base < 0 ? v : -v);
      }
    }
  }
  return ins;
}

// One layout pass over the program. Sets label and constant values in env.
// In the final pass it also fills memory and builds the instruction list.
function layout(
  lines: Line[],
  env: Map<string, bigint>,
  final: boolean,
  mem: Uint8Array,
  prog: Ins[],
): void {
  let loc = 0;
  let ic = 0;
  let pending: string[] = [];
  const put = (a: number, v: number): void => {
    if (final && a >= 0 && a < MEM_SIZE) mem[a] = v & 0xff;
  };
  for (const ln of lines) {
    const names = pending.concat(ln.labels);
    pending = [];
    const st = ln.stmt;
    if (st === null) {
      pending = names;
      continue;
    }
    if (st.k === "ins") {
      for (const nm of names) env.set(nm, BigInt(ic));
      if (final) prog.push(resolveIns(st, env));
      ic++;
      continue;
    }
    for (const nm of names) env.set(nm, BigInt(loc));
    switch (st.k) {
      case "word":
        for (const e of st.args) {
          const v = low32(evalEx(e, env));
          for (let b = 0; b < 4; b++) put(loc + b, v >>> (8 * b));
          loc += 4;
        }
        break;
      case "byte":
        for (const e of st.args) {
          put(loc, low32(evalEx(e, env)));
          loc += 1;
        }
        break;
      case "text":
        for (let k = 0; k < st.bytes.length; k++) put(loc + k, st.bytes[k]);
        loc += st.bytes.length;
        break;
      case "space": {
        const n = Number(evalEx(st.e, env));
        if (final) for (let k = 0; k < n && k < MEM_SIZE; k++) put(loc + k, 0);
        loc += n;
        break;
      }
      case "org":
        loc = Number(evalEx(st.e, env));
        break;
      case "const":
        env.set(st.name, evalEx(st.e, env));
        break;
      case "nop":
        break;
    }
  }
  for (const nm of pending) env.set(nm, BigInt(ic));
}

function sameEnv(a: Map<string, bigint>, b: Map<string, bigint>): boolean {
  if (a.size !== b.size) return false;
  for (const [k, v] of a) {
    if (b.get(k) !== v) return false;
  }
  return true;
}

// ============================================================ emulator

class Fault {
  readonly code: number;
  constructor(code: number) {
    this.code = code;
  }
}

class Machine {
  readonly regs = new Uint32Array(8);
  Z = 0;
  N = 0;
  C = 0;
  V = 0;
  handler = -1; // trap handler instruction number, -1 when none
  target = 0; // where execution goes after a handled fault
  nextPc = 0;
  readonly out: string[] = [];
  private inPos = 0;
  readonly prog: Ins[];
  readonly mem: Uint8Array;
  readonly inputs: number[];

  constructor(prog: Ins[], mem: Uint8Array, inputs: number[]) {
    this.prog = prog;
    this.mem = mem;
    this.inputs = inputs;
    this.regs[7] = MEM_SIZE;
  }

  private rdByte(a: number): number {
    if (a >= MEM_SIZE) throw new Fault(3);
    return this.mem[a];
  }

  private rdWord(a: number): number {
    if (a + 3 >= MEM_SIZE) throw new Fault(3);
    const m = this.mem;
    return (m[a] | (m[a + 1] << 8) | (m[a + 2] << 16) | (m[a + 3] << 24)) >>> 0;
  }

  private wrByte(a: number, v: number): void {
    if (a >= MEM_SIZE) throw new Fault(3);
    this.mem[a] = v & 0xff;
  }

  private wrWord(a: number, v: number): void {
    if (a + 3 >= MEM_SIZE) throw new Fault(3);
    const m = this.mem;
    m[a] = v & 0xff;
    m[a + 1] = (v >>> 8) & 0xff;
    m[a + 2] = (v >>> 16) & 0xff;
    m[a + 3] = (v >>> 24) & 0xff;
  }

  private setZN(res: number): void {
    this.Z = res === 0 ? 1 : 0;
    this.N = res >>> 31;
  }

  private src(ins: Ins): number {
    return ins.isReg ? this.regs[ins.sv] : ins.sv;
  }

  private ea(ins: Ins): number {
    return ins.base < 0 ? ins.off : (this.regs[ins.base] + ins.off) >>> 0;
  }

  private push(v: number): void {
    const sp = this.regs[7];
    const na = (sp - 4) >>> 0;
    this.wrWord(na, v);
    this.regs[7] = na;
  }

  private cond(op: string): boolean {
    const Z = this.Z === 1;
    const N = this.N === 1;
    const C = this.C === 1;
    const V = this.V === 1;
    switch (op) {
      case "jmp": return true;
      case "jz": return Z;
      case "jnz": return !Z;
      case "jc": return C;
      case "jnc": return !C;
      case "jn": return N;
      case "jnn": return !N;
      case "jv": return V;
      case "jnv": return !V;
      case "jlt": return N !== V;
      case "jge": return N === V;
      case "jgt": return !Z && N === V;
      case "jle": return Z || N !== V;
      case "jb": return C;
      case "jae": return !C;
      case "ja": return !C && !Z;
      case "jbe": return C || Z;
      default: return false;
    }
  }

  // Executes one instruction. Returns true for halt. Throws Fault before
  // changing anything when the instruction faults.
  private exec(ins: Ins, i: number): boolean {
    const r = this.regs;
    const d = ins.d;
    const nInstr = this.prog.length;
    const ovf = (x: number): number => (x > INT_MAX || x < INT_MIN ? 1 : 0);
    switch (ins.op) {
      case "nop":
        return false;
      case "halt":
        return true;
      case "mov": {
        const v = this.src(ins);
        r[d] = v;
        this.setZN(v);
        return false;
      }
      case "add":
      case "adc": {
        const a = r[d];
        const b = this.src(ins);
        const cin = ins.op === "adc" ? this.C : 0;
        const sum = a + b + cin;
        const res = sum >>> 0;
        this.C = sum >= TWO32 ? 1 : 0;
        this.V = ovf((a | 0) + (b | 0) + cin);
        r[d] = res;
        this.setZN(res);
        return false;
      }
      case "sub":
      case "sbc":
      case "cmp": {
        const a = r[d];
        const b = this.src(ins);
        const cin = ins.op === "sbc" ? this.C : 0;
        const diff = a - b - cin;
        const res = diff >>> 0;
        this.C = diff < 0 ? 1 : 0;
        this.V = ovf((a | 0) - (b | 0) - cin);
        if (ins.op !== "cmp") r[d] = res;
        this.setZN(res);
        return false;
      }
      case "neg": {
        const b = r[d];
        const res = (-b) >>> 0;
        this.C = b !== 0 ? 1 : 0;
        this.V = ovf(-(b | 0));
        r[d] = res;
        this.setZN(res);
        return false;
      }
      case "mul": {
        const res = Math.imul(r[d], this.src(ins)) >>> 0;
        r[d] = res;
        this.setZN(res);
        return false;
      }
      case "mulh": {
        const p = BigInt(r[d] | 0) * BigInt(this.src(ins) | 0);
        const res = Number(BigInt.asUintN(32, p >> 32n));
        r[d] = res;
        this.setZN(res);
        return false;
      }
      case "div":
      case "rem": {
        const sa = r[d] | 0;
        const sb = this.src(ins) | 0;
        if (sb === 0) throw new Fault(1);
        if (sa === INT_MIN && sb === -1) throw new Fault(2);
        const q = ins.op === "div" ? Math.trunc(sa / sb) : sa % sb;
        const res = q >>> 0;
        r[d] = res;
        this.setZN(res);
        return false;
      }
      case "udiv":
      case "urem": {
        const ua = r[d];
        const ub = this.src(ins);
        if (ub === 0) throw new Fault(1);
        const res = ins.op === "udiv" ? Math.floor(ua / ub) : ua % ub;
        r[d] = res;
        this.setZN(res);
        return false;
      }
      case "and":
      case "or":
      case "xor":
      case "tst": {
        const a = r[d];
        const b = this.src(ins);
        let res: number;
        if (ins.op === "or") res = (a | b) >>> 0;
        else if (ins.op === "xor") res = (a ^ b) >>> 0;
        else res = (a & b) >>> 0;
        if (ins.op !== "tst") r[d] = res;
        this.setZN(res);
        return false;
      }
      case "not": {
        const res = (~r[d]) >>> 0;
        r[d] = res;
        this.setZN(res);
        return false;
      }
      case "shl":
      case "shr":
      case "sar":
      case "ror": {
        const a = r[d];
        const k = this.src(ins) & 31;
        let res = a;
        if (k !== 0) {
          switch (ins.op) {
            case "shl":
              res = (a << k) >>> 0;
              this.C = (a >>> (32 - k)) & 1;
              break;
            case "shr":
              res = a >>> k;
              this.C = (a >>> (k - 1)) & 1;
              break;
            case "sar":
              res = ((a | 0) >> k) >>> 0;
              this.C = (a >>> (k - 1)) & 1;
              break;
            default:
              res = ((a >>> k) | (a << (32 - k))) >>> 0;
              this.C = (a >>> (k - 1)) & 1;
              break;
          }
        }
        r[d] = res;
        this.setZN(res);
        return false;
      }
      case "ld": {
        const v = this.rdWord(this.ea(ins));
        r[d] = v;
        return false;
      }
      case "ldb": {
        const v = this.rdByte(this.ea(ins));
        r[d] = v;
        return false;
      }
      case "ldbs": {
        let v = this.rdByte(this.ea(ins));
        if (v & 0x80) v -= 0x100;
        r[d] = v;
        return false;
      }
      case "st": {
        this.wrWord(this.ea(ins), r[d]);
        return false;
      }
      case "stb": {
        this.wrByte(this.ea(ins), r[d]);
        return false;
      }
      case "lea": {
        r[d] = this.ea(ins);
        return false;
      }
      case "push": {
        this.push(this.src(ins));
        return false;
      }
      case "pop": {
        const sp = r[7];
        const v = this.rdWord(sp);
        r[7] = (sp + 4) >>> 0;
        r[d] = v;
        return false;
      }
      case "jmp":
      case "jz":
      case "jnz":
      case "jc":
      case "jnc":
      case "jn":
      case "jnn":
      case "jv":
      case "jnv":
      case "jlt":
      case "jge":
      case "jgt":
      case "jle":
      case "jb":
      case "jae":
      case "ja":
      case "jbe": {
        if (this.cond(ins.op)) {
          if (ins.t >= nInstr) throw new Fault(4);
          this.nextPc = ins.t;
        }
        return false;
      }
      case "call": {
        if (ins.t >= nInstr) throw new Fault(4);
        this.push(i + 1);
        this.nextPc = ins.t;
        return false;
      }
      case "callr": {
        const t = r[d];
        if (t >= nInstr) throw new Fault(4);
        this.push(i + 1);
        this.nextPc = t;
        return false;
      }
      case "jmpr": {
        const t = r[d];
        if (t >= nInstr) throw new Fault(4);
        this.nextPc = t;
        return false;
      }
      case "ret": {
        const sp = r[7];
        const t = this.rdWord(sp);
        if (t >= nInstr) throw new Fault(4);
        r[7] = (sp + 4) >>> 0;
        this.nextPc = t;
        return false;
      }
      case "trap": {
        this.handler = ins.t === 0xffffffff ? -1 : ins.t;
        return false;
      }
      case "in": {
        if (this.inPos < this.inputs.length) {
          r[d] = this.inputs[this.inPos];
          this.inPos++;
          this.C = 0;
        } else {
          r[d] = 0;
          this.C = 1;
        }
        return false;
      }
      case "out":
        this.out.push(`${r[d] | 0}\n`);
        return false;
      case "outu":
        this.out.push(`${r[d]}\n`);
        return false;
      case "outx":
        this.out.push(r[d].toString(16).padStart(8, "0") + "\n");
        return false;
      case "outc": {
        const c = r[d];
        if (c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) throw new Fault(5);
        this.out.push(String.fromCodePoint(c));
        return false;
      }
      default:
        return false;
    }
  }

  // Handles a fault. Returns the final status line if the program stops,
  // or null if it continues at the handler (then this.target is set).
  private raise(code: number, at: number): string | null {
    const h = this.handler;
    if (h < 0) return `FAULT ${code} at ${at}`;
    this.handler = -1;
    if (h >= this.prog.length) return `FAULT 4 at ${at}`;
    this.regs[0] = code;
    this.regs[1] = at;
    this.target = h;
    return null;
  }

  run(): string {
    const nInstr = this.prog.length;
    let pc = 0;
    let steps = 0;
    let last = -1;
    for (;;) {
      if (steps >= STEP_LIMIT) return "LIMIT";
      if (pc >= nInstr) {
        // Ran past the last instruction: fault 4 at the last executed one.
        const stop = this.raise(4, last);
        if (stop !== null) return stop;
        pc = this.target;
        continue;
      }
      steps++;
      last = pc;
      this.nextPc = pc + 1;
      try {
        if (this.exec(this.prog[pc], pc)) return "HALT";
        pc = this.nextPc;
      } catch (e) {
        if (!(e instanceof Fault)) throw e;
        const stop = this.raise(e.code, pc);
        if (stop !== null) return stop;
        pc = this.target;
      }
    }
  }
}

// ============================================================ main

function main(): void {
  const src = fs.readFileSync(0, "utf8");
  const inputs: number[] = [];
  const lines = src.split("\n").map((l) => parseLine(lex(l), inputs));

  // Settle label and constant values: repeat layout passes until they stop changing.
  const env = new Map<string, bigint>();
  const scratch = new Uint8Array(MEM_SIZE);
  for (let it = 0; it < 100; it++) {
    const before = new Map(env);
    layout(lines, env, false, scratch, []);
    if (sameEnv(before, env)) break;
  }

  const mem = new Uint8Array(MEM_SIZE);
  const prog: Ins[] = [];
  layout(lines, env, true, mem, prog);

  const machine = new Machine(prog, mem, inputs);
  const status = machine.run();

  let text = machine.out.join("");
  if (text.length > 0 && !text.endsWith("\n")) text += "\n";
  const regLine = [0, 1, 2, 3, 4, 5, 6, 7].map((k) => `r${k}=${machine.regs[k] | 0}`).join(" ");
  const flags =
    "flags=" +
    (machine.Z ? "Z" : "-") +
    (machine.N ? "N" : "-") +
    (machine.C ? "C" : "-") +
    (machine.V ? "V" : "-");
  process.stdout.write(text + status + "\n" + regLine + "\n" + flags + "\n");
}

main();
