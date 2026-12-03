import * as fs from "node:fs";

// ---------------------------------------------------------------------------
// Fixed machine parameters
// ---------------------------------------------------------------------------

const TWO32 = 4294967296;
const INT32_MIN = -2147483648;
const INT32_MAX = 2147483647;
const MEM_SIZE = 4096;
const STEP_LIMIT = 200000;
const HALTED = -1; // returned by exec() for `halt`

// ---------------------------------------------------------------------------
// Lexing one line (a `;` outside a literal starts a comment)
// ---------------------------------------------------------------------------

type Tok =
  | { k: "id"; s: string }
  | { k: "dir"; s: string }
  | { k: "num"; v: bigint }
  | { k: "str"; s: string }
  | { k: "p"; s: string };

const CHAR_ESCAPES: Record<string, number | undefined> = {
  n: 10,
  t: 9,
  r: 13,
  "0": 0,
  "\\": 92,
  "'": 39,
  '"': 34,
};

const PUNCT_CHARS = "+-*/%&^|~()[],#:";

function isDigit(c: string | undefined): boolean {
  return c !== undefined && c >= "0" && c <= "9";
}

function isHexDigit(c: string | undefined): boolean {
  return (
    c !== undefined &&
    ((c >= "0" && c <= "9") || (c >= "a" && c <= "f") || (c >= "A" && c <= "F"))
  );
}

function isIdStart(c: string | undefined): boolean {
  return (
    c !== undefined && ((c >= "a" && c <= "z") || (c >= "A" && c <= "Z") || c === "_")
  );
}

function isIdChar(c: string | undefined): boolean {
  return isIdStart(c) || isDigit(c);
}

function lexLine(line: string): Tok[] {
  const toks: Tok[] = [];
  const n = line.length;
  let i = 0;
  while (i < n) {
    const c = line[i];
    if (c === " " || c === "\t" || c === "\r") {
      i++;
      continue;
    }
    if (c === ";") break;

    if (c === '"') {
      let j = i + 1;
      let s = "";
      let closed = false;
      while (j < n) {
        const ch = line[j];
        if (ch === '"') {
          closed = true;
          j++;
          break;
        }
        if (ch === "\\" && j + 1 < n) {
          const nx = line[j + 1];
          if (nx === "n" || nx === '"' || nx === "\\") {
            s += nx === "n" ? "\n" : nx;
            j += 2;
            continue;
          }
        }
        s += ch;
        j++;
      }
      if (!closed) throw new Error("unterminated text literal");
      toks.push({ k: "str", s });
      i = j;
      continue;
    }

    if (c === "'") {
      if (line[i + 1] === "\\" && line[i + 3] === "'") {
        const e = line[i + 2];
        const esc = CHAR_ESCAPES[e];
        toks.push({ k: "num", v: BigInt(esc !== undefined ? esc : e.charCodeAt(0)) });
        i += 4;
        continue;
      }
      if (i + 1 < n && line[i + 2] === "'") {
        toks.push({ k: "num", v: BigInt(line.codePointAt(i + 1) ?? 0) });
        i += 3;
        continue;
      }
      throw new Error("bad character literal");
    }

    if (isDigit(c)) {
      let j = i;
      let v: bigint;
      if (c === "0" && (line[i + 1] === "x" || line[i + 1] === "X")) {
        j = i + 2;
        while (j < n && isHexDigit(line[j])) j++;
        if (j === i + 2) throw new Error("bad hex literal");
        v = BigInt("0x" + line.slice(i + 2, j));
      } else {
        while (j < n && isDigit(line[j])) j++;
        v = BigInt(line.slice(i, j));
      }
      toks.push({ k: "num", v });
      i = j;
      continue;
    }

    if (isIdStart(c)) {
      let j = i + 1;
      while (j < n && isIdChar(line[j])) j++;
      toks.push({ k: "id", s: line.slice(i, j) });
      i = j;
      continue;
    }

    if (c === ".") {
      let j = i + 1;
      while (j < n && isIdChar(line[j])) j++;
      toks.push({ k: "dir", s: line.slice(i + 1, j).toLowerCase() });
      i = j;
      continue;
    }

    if ((c === "<" || c === ">") && line[i + 1] === c) {
      toks.push({ k: "p", s: c + c });
      i += 2;
      continue;
    }

    if (PUNCT_CHARS.includes(c)) {
      toks.push({ k: "p", s: c });
      i++;
      continue;
    }

    throw new Error("unexpected character " + c);
  }
  return toks;
}

// ---------------------------------------------------------------------------
// Syntax trees
// ---------------------------------------------------------------------------

type Expr =
  | { k: "num"; v: bigint }
  | { k: "name"; name: string }
  | { k: "un"; op: string; e: Expr }
  | { k: "bin"; op: string; l: Expr; r: Expr };

interface Src {
  reg: number; // register index, or -1 for an immediate
  e: Expr | null;
}

interface Mem {
  base: number; // register index, or -1 for [e]
  sign: number; // 0 for [r] and [e], 1 for [r + e], -1 for [r - e]
  e: Expr | null;
}

type Body =
  | { k: "word"; exprs: Expr[] }
  | { k: "byte"; exprs: Expr[] }
  | { k: "text"; bytes: Uint8Array }
  | { k: "space"; e: Expr }
  | { k: "org"; e: Expr }
  | { k: "const"; name: string; e: Expr }
  | { k: "input"; vals: bigint[] }
  | {
      k: "ins";
      op: string;
      d: number;
      src: Src | null;
      mem: Mem | null;
      t: Expr | null;
    };

type InsBody = Extract<Body, { k: "ins" }>;

interface Stmt {
  labels: string[];
  body: Body | null; // null: labels alone at the end of the program
}

// Operand shapes per mnemonic:
//   ""   no operands
//   "d"  register
//   "dS" register, register-or-#expr
//   "dM" register, memory
//   "S"  register-or-#expr
//   "T"  expression (instruction number)
const SHAPE_LIST: [string, string][] = [
  ["mov", "dS"], ["add", "dS"], ["sub", "dS"], ["adc", "dS"], ["sbc", "dS"],
  ["mul", "dS"], ["mulh", "dS"], ["div", "dS"], ["rem", "dS"],
  ["udiv", "dS"], ["urem", "dS"],
  ["and", "dS"], ["or", "dS"], ["xor", "dS"],
  ["shl", "dS"], ["shr", "dS"], ["sar", "dS"], ["ror", "dS"],
  ["cmp", "dS"], ["tst", "dS"],
  ["not", "d"], ["neg", "d"],
  ["ld", "dM"], ["ldb", "dM"], ["ldbs", "dM"],
  ["st", "dM"], ["stb", "dM"], ["lea", "dM"],
  ["push", "S"], ["pop", "d"],
  ["jmp", "T"], ["jz", "T"], ["jnz", "T"], ["jc", "T"], ["jnc", "T"],
  ["jn", "T"], ["jnn", "T"], ["jv", "T"], ["jnv", "T"],
  ["jlt", "T"], ["jge", "T"], ["jgt", "T"], ["jle", "T"],
  ["jb", "T"], ["jae", "T"], ["ja", "T"], ["jbe", "T"],
  ["call", "T"], ["ret", ""], ["callr", "d"], ["jmpr", "d"], ["trap", "T"],
  ["out", "d"], ["outu", "d"], ["outx", "d"], ["outc", "d"], ["in", "d"],
  ["nop", ""], ["halt", ""],
];
const SHAPES = new Map<string, string>(SHAPE_LIST);

const BIN_LEVELS: string[][] = [
  ["|"],
  ["^"],
  ["&"],
  ["<<", ">>"],
  ["+", "-"],
  ["*", "/", "%"],
];

function regNumber(name: string): number {
  const l = name.toLowerCase();
  if (l === "sp") return 7;
  if (l.length === 2 && l[0] === "r" && l[1] >= "0" && l[1] <= "7") {
    return l.charCodeAt(1) - 48;
  }
  return -1;
}

// ---------------------------------------------------------------------------
// Parser over one line's tokens
// ---------------------------------------------------------------------------

class TokParser {
  readonly toks: Tok[];
  p = 0;

  constructor(toks: Tok[]) {
    this.toks = toks;
  }

  peek(off = 0): Tok | undefined {
    return this.toks[this.p + off];
  }

  atEnd(): boolean {
    return this.p >= this.toks.length;
  }

  isPunct(s: string): boolean {
    const t = this.peek();
    return t !== undefined && t.k === "p" && t.s === s;
  }

  eatPunct(s: string): boolean {
    if (this.isPunct(s)) {
      this.p++;
      return true;
    }
    return false;
  }

  expectPunct(s: string): void {
    if (!this.eatPunct(s)) throw new Error("expected '" + s + "'");
  }

  regOpt(): number {
    const t = this.peek();
    if (t !== undefined && t.k === "id") {
      const r = regNumber(t.s);
      if (r >= 0) {
        this.p++;
        return r;
      }
    }
    return -1;
  }

  parseExpr(): Expr {
    return this.parseBin(0);
  }

  private parseBin(level: number): Expr {
    if (level === BIN_LEVELS.length) return this.parseUnary();
    let l = this.parseBin(level + 1);
    for (;;) {
      const t = this.peek();
      if (t === undefined || t.k !== "p" || !BIN_LEVELS[level].includes(t.s)) return l;
      this.p++;
      const r = this.parseBin(level + 1);
      l = { k: "bin", op: t.s, l, r };
    }
  }

  private parseUnary(): Expr {
    const t = this.peek();
    if (t !== undefined && t.k === "p" && (t.s === "-" || t.s === "~" || t.s === "+")) {
      this.p++;
      return { k: "un", op: t.s, e: this.parseUnary() };
    }
    return this.parsePrimary();
  }

  private parsePrimary(): Expr {
    const t = this.peek();
    if (t === undefined) throw new Error("unexpected end of line");
    if (t.k === "num") {
      this.p++;
      return { k: "num", v: t.v };
    }
    if (t.k === "id") {
      this.p++;
      return { k: "name", name: t.s };
    }
    if (t.k === "p" && t.s === "(") {
      this.p++;
      const e = this.parseExpr();
      this.expectPunct(")");
      return e;
    }
    throw new Error("bad expression");
  }
}

function dstReg(tp: TokParser): number {
  const r = tp.regOpt();
  if (r < 0) throw new Error("register expected");
  return r;
}

function parseSrc(tp: TokParser): Src {
  if (tp.eatPunct("#")) return { reg: -1, e: tp.parseExpr() };
  const r = tp.regOpt();
  if (r >= 0) return { reg: r, e: null };
  return { reg: -1, e: tp.parseExpr() };
}

function parseMem(tp: TokParser): Mem {
  tp.expectPunct("[");
  const base = tp.regOpt();
  let sign = 0;
  let e: Expr | null = null;
  if (base >= 0) {
    if (tp.eatPunct("+")) sign = 1;
    else if (tp.eatPunct("-")) sign = -1;
    if (sign !== 0) e = tp.parseExpr();
  } else {
    e = tp.parseExpr();
  }
  tp.expectPunct("]");
  return { base, sign, e };
}

function parseExprList(tp: TokParser): Expr[] {
  const list: Expr[] = [tp.parseExpr()];
  while (tp.eatPunct(",")) list.push(tp.parseExpr());
  return list;
}

function parseInstruction(op: string, tp: TokParser): Body {
  const shape = SHAPES.get(op);
  if (shape === undefined) throw new Error("unknown instruction " + op);
  let d = -1;
  let src: Src | null = null;
  let mem: Mem | null = null;
  let t: Expr | null = null;
  switch (shape) {
    case "":
      break;
    case "d":
      d = dstReg(tp);
      break;
    case "dS":
      d = dstReg(tp);
      tp.expectPunct(",");
      src = parseSrc(tp);
      break;
    case "dM":
      d = dstReg(tp);
      tp.expectPunct(",");
      mem = parseMem(tp);
      break;
    case "S":
      src = parseSrc(tp);
      break;
    case "T":
      t = tp.parseExpr();
      break;
    default:
      throw new Error("bad operand shape");
  }
  return { k: "ins", op, d, src, mem, t };
}

function parseDirective(name: string, tp: TokParser): Body {
  switch (name) {
    case "word":
      return { k: "word", exprs: parseExprList(tp) };
    case "byte":
      return { k: "byte", exprs: parseExprList(tp) };
    case "text": {
      let s = "";
      for (;;) {
        const t = tp.peek();
        if (t === undefined || t.k !== "str") throw new Error(".text needs a string");
        tp.p++;
        s += t.s;
        if (!tp.eatPunct(",")) break;
      }
      return { k: "text", bytes: Buffer.from(s, "utf8") };
    }
    case "space":
      return { k: "space", e: tp.parseExpr() };
    case "org":
      return { k: "org", e: tp.parseExpr() };
    case "const": {
      const t = tp.peek();
      if (t === undefined || t.k !== "id") throw new Error(".const needs a name");
      tp.p++;
      return { k: "const", name: t.s, e: tp.parseExpr() };
    }
    case "input": {
      const vals: bigint[] = [];
      while (!tp.atEnd()) {
        const neg = tp.eatPunct("-");
        const t = tp.peek();
        if (t === undefined || t.k !== "num") throw new Error("bad .input list");
        tp.p++;
        vals.push(neg ? -t.v : t.v);
        if (!tp.eatPunct(",")) break;
      }
      return { k: "input", vals };
    }
    default:
      throw new Error("unknown directive ." + name);
  }
}

function parseBody(tp: TokParser): Body {
  const t = tp.peek();
  if (t === undefined) throw new Error("missing statement");
  tp.p++;
  if (t.k === "dir") return parseDirective(t.s, tp);
  if (t.k === "id") return parseInstruction(t.s.toLowerCase(), tp);
  throw new Error("expected a directive or an instruction");
}

function parseProgram(text: string): Stmt[] {
  const stmts: Stmt[] = [];
  let pending: string[] = [];
  for (const line of text.split("\n")) {
    const toks = lexLine(line);
    if (toks.length === 0) continue;
    const tp = new TokParser(toks);
    const labels = pending.slice();
    for (;;) {
      const a = tp.peek();
      const b = tp.peek(1);
      if (a !== undefined && a.k === "id" && b !== undefined && b.k === "p" && b.s === ":") {
        labels.push(a.s);
        tp.p += 2;
      } else {
        break;
      }
    }
    if (tp.atEnd()) {
      pending = labels;
      continue;
    }
    const body = parseBody(tp);
    stmts.push({ labels, body });
    pending = [];
  }
  if (pending.length > 0) stmts.push({ labels: pending, body: null });
  return stmts;
}

// ---------------------------------------------------------------------------
// Expression evaluation (64-bit signed wrap-around, BigInt)
// ---------------------------------------------------------------------------

function wrap64(v: bigint): bigint {
  return BigInt.asIntN(64, v);
}

function applyBin(op: string, a: bigint, b: bigint): bigint {
  switch (op) {
    case "|":
      return a | b;
    case "^":
      return a ^ b;
    case "&":
      return a & b;
    case "<<":
      return wrap64(a << BigInt.asUintN(6, b));
    case ">>":
      return a >> BigInt.asUintN(6, b);
    case "+":
      return wrap64(a + b);
    case "-":
      return wrap64(a - b);
    case "*":
      return wrap64(a * b);
    case "/":
      return b === 0n ? 0n : wrap64(a / b);
    case "%":
      return b === 0n ? 0n : wrap64(a % b);
    default:
      throw new Error("bad operator " + op);
  }
}

class Assembler {
  labels = new Map<string, bigint>();
  consts = new Map<string, Expr>();
  private constMemo = new Map<string, bigint>();
  private constBusy = new Set<string>();
  private unresolved = 0;

  lookup(name: string): bigint {
    const lab = this.labels.get(name);
    if (lab !== undefined) return lab;
    if (this.consts.has(name)) return this.constValue(name);
    this.unresolved++;
    return 0n;
  }

  constValue(name: string): bigint {
    const memo = this.constMemo.get(name);
    if (memo !== undefined) return memo;
    const e = this.consts.get(name);
    if (e === undefined) return 0n;
    if (this.constBusy.has(name)) {
      this.unresolved++;
      return 0n;
    }
    this.constBusy.add(name);
    const before = this.unresolved;
    const v = this.evalExpr(e);
    this.constBusy.delete(name);
    // Only cache values that did not depend on a not-yet-defined label.
    if (this.unresolved === before) this.constMemo.set(name, v);
    return v;
  }

  evalExpr(e: Expr): bigint {
    if (e.k === "num") return wrap64(e.v);
    if (e.k === "name") return this.lookup(e.name);
    if (e.k === "un") {
      const v = this.evalExpr(e.e);
      if (e.op === "-") return wrap64(-v);
      if (e.op === "~") return ~v;
      return v;
    }
    const a = this.evalExpr(e.l);
    const b = this.evalExpr(e.r);
    return applyBin(e.op, a, b);
  }
}

function u32(v: bigint): number {
  return Number(BigInt.asUintN(32, v));
}

function i32(v: bigint): number {
  return Number(BigInt.asIntN(32, v));
}

// ---------------------------------------------------------------------------
// Layout (pass 1): label values, data placement, input list
// ---------------------------------------------------------------------------

type DataOp =
  | { k: "word"; addr: number; exprs: Expr[] }
  | { k: "byte"; addr: number; exprs: Expr[] }
  | { k: "bytes"; addr: number; bytes: Uint8Array }
  | { k: "zero"; addr: number; count: number };

function layout(
  asm: Assembler,
  stmts: Stmt[],
  inputs: number[],
): { data: DataOp[]; insList: InsBody[] } {
  const data: DataOp[] = [];
  const insList: InsBody[] = [];
  let addr = 0;

  for (const st of stmts) {
    const body = st.body;
    if (body === null) {
      // Labels at the end of the program: number of instructions.
      for (const name of st.labels) asm.labels.set(name, BigInt(insList.length));
      continue;
    }
    if (body.k === "ins") {
      for (const name of st.labels) asm.labels.set(name, BigInt(insList.length));
      insList.push(body);
      continue;
    }
    for (const name of st.labels) asm.labels.set(name, BigInt(addr));
    switch (body.k) {
      case "word":
        data.push({ k: "word", addr, exprs: body.exprs });
        addr += 4 * body.exprs.length;
        break;
      case "byte":
        data.push({ k: "byte", addr, exprs: body.exprs });
        addr += body.exprs.length;
        break;
      case "text":
        data.push({ k: "bytes", addr, bytes: body.bytes });
        addr += body.bytes.length;
        break;
      case "space": {
        const count = Math.max(0, Number(asm.evalExpr(body.e)));
        data.push({ k: "zero", addr, count });
        addr += count;
        break;
      }
      case "org":
        addr = Number(asm.evalExpr(body.e));
        break;
      case "const":
        asm.consts.set(body.name, body.e);
        break;
      case "input":
        for (const v of body.vals) inputs.push(u32(v));
        break;
      default:
        break;
    }
  }
  return { data, insList };
}

// ---------------------------------------------------------------------------
// Compiled instructions (pass 2)
// ---------------------------------------------------------------------------

interface Ins {
  op: string;
  d: number; // destination / operand register, -1 if none
  sreg: number; // source register, -1 if immediate
  imm: number; // immediate source (uint32)
  base: number; // memory base register, -1 for absolute
  off: number; // memory offset (uint32, already negated for [r - e])
  t: number; // jump/call/trap target (int32)
}

function compileIns(asm: Assembler, b: InsBody): Ins {
  const ins: Ins = { op: b.op, d: b.d, sreg: -1, imm: 0, base: -1, off: 0, t: 0 };
  if (b.src !== null) {
    if (b.src.reg >= 0) {
      ins.sreg = b.src.reg;
    } else if (b.src.e !== null) {
      ins.imm = u32(asm.evalExpr(b.src.e));
    }
  }
  if (b.mem !== null) {
    ins.base = b.mem.base;
    let off = b.mem.e !== null ? u32(asm.evalExpr(b.mem.e)) : 0;
    if (b.mem.sign < 0) off = (TWO32 - off) % TWO32;
    ins.off = off;
  }
  if (b.t !== null) ins.t = i32(asm.evalExpr(b.t));
  return ins;
}

function setMem(mem: Uint8Array, a: number, v: number): void {
  if (a >= 0 && a < MEM_SIZE) mem[a] = v & 255;
}

// ---------------------------------------------------------------------------
// The machine
// ---------------------------------------------------------------------------

class Fault {
  code: number;
  constructor(code: number) {
    this.code = code;
  }
}

type Stop = { k: "HALT" } | { k: "LIMIT" } | { k: "FAULT"; code: number; at: number };

function runVM(prog: Ins[], mem: Uint8Array, inputs: number[]): string {
  const n = prog.length;
  const regs = new Uint32Array(8);
  regs[7] = MEM_SIZE; // sp

  let Z = false as boolean;
  let N = false as boolean;
  let C = false as boolean;
  let V = false as boolean;
  let handler = null as number | null;
  let pc = 0;
  let steps = 0;
  let stop = null as Stop | null;
  let needNewline = false;
  let inPos = 0;
  const out: string[] = [];

  const setZN = (r: number): void => {
    Z = r === 0;
    N = r >= 2147483648;
  };

  // a + b + cin, flags Z N C V
  const addFlags = (a: number, b: number, cin: number): number => {
    const sum = a + b + cin;
    const r = sum % TWO32;
    C = sum >= TWO32;
    const ss = (a | 0) + (b | 0) + cin;
    V = ss > INT32_MAX || ss < INT32_MIN;
    setZN(r);
    return r;
  };

  // a - b - cin, flags Z N C V (C = borrow)
  const subFlags = (a: number, b: number, cin: number): number => {
    const diff = a - b - cin;
    const r = ((diff % TWO32) + TWO32) % TWO32;
    C = diff < 0;
    const ss = (a | 0) - (b | 0) - cin;
    V = ss > INT32_MAX || ss < INT32_MIN;
    setZN(r);
    return r;
  };

  // Shift by k (0..31); flags: C = last bit shifted out (unchanged if k == 0)
  const shiftOp = (op: string, a: number, k: number): number => {
    if (k === 0) return a;
    let r: number;
    let bit: number;
    switch (op) {
      case "shl":
        bit = (a >>> (32 - k)) & 1;
        r = (a << k) >>> 0;
        break;
      case "shr":
        bit = (a >>> (k - 1)) & 1;
        r = a >>> k;
        break;
      case "sar":
        bit = (a >>> (k - 1)) & 1;
        r = ((a | 0) >> k) >>> 0;
        break;
      default: // ror
        bit = (a >>> (k - 1)) & 1;
        r = ((a >>> k) | (a << (32 - k))) >>> 0;
        break;
    }
    C = bit === 1;
    return r;
  };

  const condHolds = (op: string): boolean => {
    switch (op) {
      case "jz":
        return Z;
      case "jnz":
        return !Z;
      case "jc":
        return C;
      case "jnc":
        return !C;
      case "jn":
        return N;
      case "jnn":
        return !N;
      case "jv":
        return V;
      case "jnv":
        return !V;
      case "jlt":
        return N !== V;
      case "jge":
        return N === V;
      case "jgt":
        return !Z && N === V;
      case "jle":
        return Z || N !== V;
      case "jb":
        return C;
      case "jae":
        return !C;
      case "ja":
        return !C && !Z;
      default: // jbe
        return C || Z;
    }
  };

  const srcVal = (ins: Ins): number => (ins.sreg >= 0 ? regs[ins.sreg] : ins.imm);

  const ea = (ins: Ins): number =>
    ins.base < 0 ? ins.off : (regs[ins.base] + ins.off) % TWO32;

  const needByte = (a: number): void => {
    if (a >= MEM_SIZE) throw new Fault(3);
  };

  const needWord = (a: number): void => {
    if (a + 4 > MEM_SIZE) throw new Fault(3);
  };

  const rd32 = (a: number): number =>
    (mem[a] | (mem[a + 1] << 8) | (mem[a + 2] << 16) | (mem[a + 3] << 24)) >>> 0;

  const wr32 = (a: number, v: number): void => {
    mem[a] = v & 255;
    mem[a + 1] = (v >>> 8) & 255;
    mem[a + 2] = (v >>> 16) & 255;
    mem[a + 3] = (v >>> 24) & 255;
  };

  const pushWord = (v: number): void => {
    const na = (regs[7] + TWO32 - 4) % TWO32;
    needWord(na);
    wr32(na, v);
    regs[7] = na;
  };

  const target = (t: number): number => {
    if (t < 0 || t >= n) throw new Fault(4);
    return t;
  };

  // Executes one instruction; returns the next pc, or HALTED.
  // Throws Fault before changing any state.
  const exec = (ins: Ins, here: number): number => {
    const d = ins.d;
    switch (ins.op) {
      case "mov": {
        const s = srcVal(ins);
        regs[d] = s;
        setZN(s);
        return here + 1;
      }
      case "add":
        regs[d] = addFlags(regs[d], srcVal(ins), 0);
        return here + 1;
      case "adc":
        regs[d] = addFlags(regs[d], srcVal(ins), C ? 1 : 0);
        return here + 1;
      case "sub":
        regs[d] = subFlags(regs[d], srcVal(ins), 0);
        return here + 1;
      case "sbc":
        regs[d] = subFlags(regs[d], srcVal(ins), C ? 1 : 0);
        return here + 1;
      case "cmp":
        subFlags(regs[d], srcVal(ins), 0);
        return here + 1;
      case "neg":
        regs[d] = subFlags(0, regs[d], 0);
        return here + 1;
      case "mul": {
        const r = Math.imul(regs[d], srcVal(ins)) >>> 0;
        regs[d] = r;
        setZN(r);
        return here + 1;
      }
      case "mulh": {
        const p = BigInt(regs[d] | 0) * BigInt(srcVal(ins) | 0);
        const r = Number(BigInt.asUintN(32, p >> 32n));
        regs[d] = r;
        setZN(r);
        return here + 1;
      }
      case "div":
      case "rem": {
        const a = regs[d] | 0;
        const b = srcVal(ins) | 0;
        if (b === 0) throw new Fault(1);
        if (a === INT32_MIN && b === -1) throw new Fault(2);
        const q = ins.op === "div" ? Math.trunc(a / b) : a % b;
        const r = q >>> 0;
        regs[d] = r;
        setZN(r);
        return here + 1;
      }
      case "udiv":
      case "urem": {
        const a = regs[d];
        const b = srcVal(ins);
        if (b === 0) throw new Fault(1);
        const r = ins.op === "udiv" ? Math.floor(a / b) : a % b;
        regs[d] = r;
        setZN(r);
        return here + 1;
      }
      case "and": {
        const r = (regs[d] & srcVal(ins)) >>> 0;
        regs[d] = r;
        setZN(r);
        return here + 1;
      }
      case "or": {
        const r = (regs[d] | srcVal(ins)) >>> 0;
        regs[d] = r;
        setZN(r);
        return here + 1;
      }
      case "xor": {
        const r = (regs[d] ^ srcVal(ins)) >>> 0;
        regs[d] = r;
        setZN(r);
        return here + 1;
      }
      case "tst": {
        const r = (regs[d] & srcVal(ins)) >>> 0;
        setZN(r);
        return here + 1;
      }
      case "not": {
        const r = (~regs[d]) >>> 0;
        regs[d] = r;
        setZN(r);
        return here + 1;
      }
      case "shl":
      case "shr":
      case "sar":
      case "ror": {
        const r = shiftOp(ins.op, regs[d], srcVal(ins) & 31);
        regs[d] = r;
        setZN(r);
        return here + 1;
      }
      case "ld": {
        const a = ea(ins);
        needWord(a);
        regs[d] = rd32(a);
        return here + 1;
      }
      case "ldb": {
        const a = ea(ins);
        needByte(a);
        regs[d] = mem[a];
        return here + 1;
      }
      case "ldbs": {
        const a = ea(ins);
        needByte(a);
        regs[d] = ((mem[a] << 24) >> 24) >>> 0;
        return here + 1;
      }
      case "st": {
        const a = ea(ins);
        needWord(a);
        wr32(a, regs[d]);
        return here + 1;
      }
      case "stb": {
        const a = ea(ins);
        needByte(a);
        mem[a] = regs[d] & 255;
        return here + 1;
      }
      case "lea":
        regs[d] = ea(ins);
        return here + 1;
      case "push":
        pushWord(srcVal(ins));
        return here + 1;
      case "pop": {
        const sp = regs[7];
        needWord(sp);
        const v = rd32(sp);
        regs[7] = sp + 4;
        regs[d] = v;
        return here + 1;
      }
      case "jmp":
        return target(ins.t);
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
      case "jbe":
        return condHolds(ins.op) ? target(ins.t) : here + 1;
      case "call": {
        const t = target(ins.t);
        pushWord(here + 1);
        return t;
      }
      case "callr": {
        const t = target(regs[d] | 0);
        pushWord(here + 1);
        return t;
      }
      case "jmpr":
        return target(regs[d] | 0);
      case "ret": {
        const sp = regs[7];
        needWord(sp);
        const v = rd32(sp);
        const t = target(v | 0);
        regs[7] = sp + 4;
        return t;
      }
      case "trap":
        handler = ins.t === -1 ? null : ins.t;
        return here + 1;
      case "out":
        out.push((regs[d] | 0) + "\n");
        needNewline = false;
        return here + 1;
      case "outu":
        out.push(regs[d] + "\n");
        needNewline = false;
        return here + 1;
      case "outx":
        out.push(regs[d].toString(16).padStart(8, "0") + "\n");
        needNewline = false;
        return here + 1;
      case "outc": {
        const cp = regs[d];
        if (cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) throw new Fault(5);
        out.push(String.fromCodePoint(cp));
        needNewline = cp !== 10;
        return here + 1;
      }
      case "in": {
        if (inPos < inputs.length) {
          regs[d] = inputs[inPos];
          inPos++;
          C = false;
        } else {
          regs[d] = 0;
          C = true;
        }
        return here + 1;
      }
      case "nop":
        return here + 1;
      case "halt":
        return HALTED;
      default:
        throw new Error("unknown instruction " + ins.op);
    }
  };

  // Handles a fault raised at instruction `at`. Returns true if execution
  // continues at the handler, false if the program stops (stop is set).
  const takeFault = (code: number, at: number): boolean => {
    const h = handler;
    if (h === null) {
      stop = { k: "FAULT", code, at };
      return false;
    }
    handler = null;
    if (h < 0 || h >= n) {
      stop = { k: "FAULT", code: 4, at };
      return false;
    }
    regs[0] = code;
    regs[1] = at;
    pc = h;
    return true;
  };

  for (;;) {
    if (steps >= STEP_LIMIT) {
      stop = { k: "LIMIT" };
      break;
    }
    if (pc < 0 || pc >= n) {
      // Ran past the last instruction: fault 4 at the last executed one.
      if (!takeFault(4, pc - 1)) break;
      continue;
    }
    const ins = prog[pc];
    steps++;
    let next = HALTED;
    try {
      next = exec(ins, pc);
    } catch (e) {
      if (e instanceof Fault) {
        if (!takeFault(e.code, pc)) break;
        continue;
      }
      throw e;
    }
    if (next === HALTED) {
      stop = { k: "HALT" };
      break;
    }
    pc = next;
  }

  if (stop === null) throw new Error("internal error: no stop reason");
  if (needNewline) out.push("\n");
  if (stop.k === "HALT") {
    out.push("HALT\n");
  } else if (stop.k === "LIMIT") {
    out.push("LIMIT\n");
  } else {
    out.push("FAULT " + stop.code + " at " + stop.at + "\n");
  }
  const regLine: string[] = [];
  for (let i = 0; i < 8; i++) regLine.push("r" + i + "=" + (regs[i] | 0));
  out.push(regLine.join(" ") + "\n");
  out.push(
    "flags=" + (Z ? "Z" : "-") + (N ? "N" : "-") + (C ? "C" : "-") + (V ? "V" : "-") + "\n",
  );
  return out.join("");
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

function main(): void {
  let source = fs.readFileSync(0, "utf8");
  if (source.charCodeAt(0) === 0xfeff) source = source.slice(1);

  const stmts = parseProgram(source);
  const asm = new Assembler();
  const inputs: number[] = [];
  const { data, insList } = layout(asm, stmts, inputs);

  // Memory image (pass 2: expressions may use any label).
  const mem = new Uint8Array(MEM_SIZE);
  for (const dop of data) {
    if (dop.k === "word") {
      for (let k = 0; k < dop.exprs.length; k++) {
        const v = u32(asm.evalExpr(dop.exprs[k]));
        for (let b = 0; b < 4; b++) {
          setMem(mem, dop.addr + 4 * k + b, (v >>> (8 * b)) & 255);
        }
      }
    } else if (dop.k === "byte") {
      for (let k = 0; k < dop.exprs.length; k++) {
        const v = Number(BigInt.asUintN(8, asm.evalExpr(dop.exprs[k])));
        setMem(mem, dop.addr + k, v);
      }
    } else if (dop.k === "bytes") {
      for (let k = 0; k < dop.bytes.length; k++) {
        setMem(mem, dop.addr + k, dop.bytes[k]);
      }
    } else {
      const end = Math.min(dop.addr + dop.count, MEM_SIZE);
      for (let a = Math.max(dop.addr, 0); a < end; a++) setMem(mem, a, 0);
    }
  }

  const prog = insList.map((b) => compileIns(asm, b));
  const result = runVM(prog, mem, inputs);
  process.stdout.write(result);
}

main();
