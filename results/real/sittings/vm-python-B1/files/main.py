#!/usr/bin/env python3
"""Assembler and emulator for the small 32-bit machine.

Reads one program from standard input, assembles it, runs it and prints the
program output followed by the final state. Standard library only.
"""

import re
import sys

M32 = 0xFFFFFFFF
INT_MIN32 = -(1 << 31)
INT_MAX32 = (1 << 31) - 1
MEMSZ = 4096
STEP_LIMIT = 200000
HALT_NEXT = -1

REGS = {"r%d" % i: i for i in range(8)}
REGS["sp"] = 7

ALU2_OPS = frozenset([
    "mov", "add", "sub", "adc", "sbc", "mul", "mulh", "div", "rem",
    "udiv", "urem", "and", "or", "xor", "shl", "shr", "sar", "ror",
    "cmp", "tst",
])
ALU1_OPS = frozenset(["not", "neg"])
MEM_OPS = frozenset(["ld", "ldb", "ldbs", "lea", "st", "stb"])
COND_OPS = frozenset([
    "jz", "jnz", "jc", "jnc", "jn", "jnn", "jv", "jnv",
    "jlt", "jge", "jgt", "jle", "jb", "jae", "ja", "jbe",
])
TARGET_OPS = COND_OPS | frozenset(["jmp", "call", "trap"])
REG1_OPS = frozenset(["pop", "callr", "jmpr", "out", "outu", "outx", "outc", "in"])
NOARG_OPS = frozenset(["ret", "nop", "halt"])

IDENT_RE = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
LABEL_RE = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)\s*:")
DIR_RE = re.compile(r"\.([A-Za-z]+)")
MNEM_RE = re.compile(r"[A-Za-z]+")
CONST_RE = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)\s*,?\s*(.*)\Z", re.S)

IDSTART = frozenset("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_")
IDCHARS = IDSTART | frozenset("0123456789")
DEC = "0123456789"
HEX = "0123456789abcdefABCDEF"


class AsmError(Exception):
    pass


class Fault(Exception):
    def __init__(self, code):
        Exception.__init__(self, code)
        self.code = code


def wrap64(x):
    x &= 0xFFFFFFFFFFFFFFFF
    if x >> 63:
        x -= 1 << 64
    return x


def s32(x):
    x &= M32
    if x >> 31:
        x -= 1 << 32
    return x


# ---------------------------------------------------------------- lexing

def strip_comment(line):
    """Drop a ';' comment. ';' inside "..." or a 'c' character literal is kept."""
    out = []
    i = 0
    n = len(line)
    while i < n:
        c = line[i]
        if c == '"':
            j = i + 1
            while j < n and line[j] != '"':
                j += 2 if line[j] == "\\" else 1
            out.append(line[i:j + 1])
            i = j + 1
        elif c == "'" and i + 2 < n and line[i + 2] == "'":
            out.append(line[i:i + 3])
            i += 3
        elif c == ";":
            break
        else:
            out.append(c)
            i += 1
    return "".join(out)


def split_commas(text):
    """Split on commas that are not inside a character literal."""
    parts = []
    cur = []
    i = 0
    n = len(text)
    while i < n:
        c = text[i]
        if c == "'" and i + 2 < n and text[i + 2] == "'":
            cur.append(text[i:i + 3])
            i += 3
            continue
        if c == ",":
            parts.append("".join(cur).strip())
            cur = []
        else:
            cur.append(c)
        i += 1
    parts.append("".join(cur).strip())
    return parts


def parse_string(args):
    s = args.strip()
    if not s.startswith('"'):
        raise AsmError("string literal expected")
    buf = []
    i = 1
    n = len(s)
    while i < n and s[i] != '"':
        c = s[i]
        if c == "\\" and i + 1 < n:
            d = s[i + 1]
            buf.append({"n": "\n", '"': '"', "\\": "\\"}.get(d, "\\" + d))
            i += 2
        else:
            buf.append(c)
            i += 1
    return "".join(buf)


def parse_int(text):
    t = text.strip()
    try:
        return int(t, 10)
    except ValueError:
        return int(t, 0)


# ---------------------------------------------------------------- expressions

def tokenize(s):
    toks = []
    i = 0
    n = len(s)
    while i < n:
        c = s[i]
        if c in " \t":
            i += 1
        elif c in DEC:
            if c == "0" and i + 1 < n and s[i + 1] in "xX":
                j = i + 2
                while j < n and s[j] in HEX:
                    j += 1
                if j == i + 2:
                    raise AsmError("bad hex number")
                toks.append(("num", wrap64(int(s[i + 2:j], 16))))
            else:
                j = i
                while j < n and s[j] in DEC:
                    j += 1
                toks.append(("num", wrap64(int(s[i:j], 10))))
            i = j
        elif c == "'":
            if i + 2 < n and s[i + 2] == "'":
                toks.append(("num", ord(s[i + 1])))
                i += 3
            else:
                raise AsmError("bad character literal")
        elif c in IDSTART:
            j = i
            while j < n and s[j] in IDCHARS:
                j += 1
            toks.append(("name", s[i:j]))
            i = j
        elif s[i:i + 2] in ("<<", ">>"):
            toks.append(("op", s[i:i + 2]))
            i += 2
        elif c in "+-*/%&^|~()":
            toks.append(("op", c))
            i += 1
        else:
            raise AsmError("bad character %r in expression" % c)
    return toks


BIN_LEVELS = (("|",), ("^",), ("&",), ("<<", ">>"), ("+", "-"), ("*", "/", "%"))


def parse_expr(text):
    toks = tokenize(text)
    if not toks:
        raise AsmError("empty expression")
    node, pos = _parse_bin(toks, 0, 0)
    if pos != len(toks):
        raise AsmError("bad expression: " + text)
    return node


def _parse_bin(toks, pos, level):
    if level == len(BIN_LEVELS):
        return _parse_unary(toks, pos)
    node, pos = _parse_bin(toks, pos, level + 1)
    ops = BIN_LEVELS[level]
    while pos < len(toks) and toks[pos][0] == "op" and toks[pos][1] in ops:
        op = toks[pos][1]
        rhs, pos = _parse_bin(toks, pos + 1, level + 1)
        node = ("bin", op, node, rhs)
    return node, pos


def _parse_unary(toks, pos):
    if pos < len(toks) and toks[pos][0] == "op" and toks[pos][1] in ("-", "~", "+"):
        op = toks[pos][1]
        node, pos = _parse_unary(toks, pos + 1)
        return ("un", op, node), pos
    if pos >= len(toks):
        raise AsmError("unexpected end of expression")
    kind, val = toks[pos]
    if kind == "num":
        return ("num", val), pos + 1
    if kind == "name":
        return ("name", val), pos + 1
    if kind == "op" and val == "(":
        node, pos = _parse_bin(toks, pos + 1, 0)
        if pos >= len(toks) or toks[pos] != ("op", ")"):
            raise AsmError("missing )")
        return node, pos + 1
    raise AsmError("bad expression")


def ev(node, res):
    """Evaluate an expression tree with 64-bit signed wrap-around."""
    kind = node[0]
    if kind == "num":
        return node[1]
    if kind == "name":
        return res(node[1])
    if kind == "un":
        v = ev(node[2], res)
        if node[1] == "-":
            return wrap64(-v)
        if node[1] == "~":
            return wrap64(~v)
        return v
    a = ev(node[2], res)
    b = ev(node[3], res)
    op = node[1]
    if op == "+":
        r = a + b
    elif op == "-":
        r = a - b
    elif op == "*":
        r = a * b
    elif op == "/" or op == "%":
        if b == 0:
            raise AsmError("division by zero in expression")
        q = abs(a) // abs(b)
        if (a < 0) != (b < 0):
            q = -q
        r = q if op == "/" else a - b * q
    elif op == "<<":
        r = a << (b & 63)
    elif op == ">>":
        r = a >> (b & 63)
    elif op == "&":
        r = a & b
    elif op == "^":
        r = a ^ b
    else:
        r = a | b
    return wrap64(r)


# ---------------------------------------------------------------- parsing lines

def split_line(raw):
    """Return (labels, statement). statement is None or (kind, name, args)."""
    s = strip_comment(raw).strip()
    labels = []
    while True:
        m = LABEL_RE.match(s)
        if not m:
            break
        labels.append(m.group(1))
        s = s[m.end():].lstrip()
    if not s:
        return labels, None
    if s[0] == ".":
        m = DIR_RE.match(s)
        if not m:
            raise AsmError("bad directive: " + s)
        return labels, ("dir", m.group(1).lower(), s[m.end():].strip())
    m = MNEM_RE.match(s)
    if not m:
        raise AsmError("bad line: " + s)
    return labels, ("instr", m.group(0).lower(), s[m.end():].strip())


def parse_mem(t):
    if not t.endswith("]"):
        raise AsmError("bad memory operand: " + t)
    inner = t[1:-1].strip()
    m = IDENT_RE.match(inner)
    if m and m.group(0).lower() in REGS:
        base = REGS[m.group(0).lower()]
        rest = inner[m.end():].strip()
        if rest == "":
            return ("mem", base, 1, None)
        if rest[0] == "+":
            return ("mem", base, 1, parse_expr(rest[1:]))
        if rest[0] == "-":
            return ("mem", base, -1, parse_expr(rest[1:]))
        raise AsmError("bad memory operand: " + t)
    return ("mem", None, 1, parse_expr(inner))


def parse_operand(text):
    t = text.strip()
    if not t:
        raise AsmError("missing operand")
    if t[0] == "[":
        return parse_mem(t)
    if t[0] == "#":
        return ("imm", parse_expr(t[1:]))
    low = t.lower()
    if low in REGS:
        return ("reg", REGS[low])
    return ("expr", parse_expr(t))


def parse_directive(name, args):
    if name in ("word", "byte"):
        if not args:
            raise AsmError("." + name + " needs values")
        return [parse_expr(p) for p in split_commas(args)]
    if name == "text":
        return parse_string(args).encode("utf-8", "surrogateescape")
    if name in ("space", "org"):
        return parse_expr(args)
    if name == "const":
        m = CONST_RE.match(args)
        if not m:
            raise AsmError("bad .const")
        return (m.group(1), parse_expr(m.group(2)))
    if name == "input":
        if not args.strip():
            return []
        return [parse_int(p) for p in split_commas(args)]
    raise AsmError("unknown directive ." + name)


# ---------------------------------------------------------------- assembler

def compile_instr(name, ops, res):
    def need(k):
        if len(ops) != k:
            raise AsmError("wrong number of operands for " + name)

    def reg(o):
        if o[0] != "reg":
            raise AsmError("register expected for " + name)
        return o[1]

    def src(o):
        if o[0] == "reg":
            return 0, o[1]
        if o[0] in ("imm", "expr"):
            return 1, ev(o[1], res) & M32
        raise AsmError("bad source operand for " + name)

    def mem(o):
        if o[0] != "mem":
            raise AsmError("memory operand expected for " + name)
        _, base, sign, node = o
        off = 0
        if node is not None:
            v = ev(node, res)
            off = (v if sign > 0 else -v) & M32
        return (-1 if base is None else base), off

    if name in ALU2_OPS:
        need(2)
        d = reg(ops[0])
        k, v = src(ops[1])
        return (name, d, k, v)
    if name in ALU1_OPS or name in REG1_OPS:
        need(1)
        return (name, reg(ops[0]))
    if name in MEM_OPS:
        need(2)
        d = reg(ops[0])
        base, off = mem(ops[1])
        return (name, d, base, off)
    if name == "push":
        need(1)
        k, v = src(ops[0])
        return (name, k, v)
    if name in TARGET_OPS:
        need(1)
        if ops[0][0] not in ("expr", "imm"):
            raise AsmError("target expected for " + name)
        return (name, ev(ops[0][1], res) & M32)
    if name in NOARG_OPS:
        need(0)
        return (name,)
    raise AsmError("unknown instruction " + name)


def assemble(src):
    """Return (program, input_list, memory_image)."""
    values = {}     # label name -> number, constant name -> number (memoised)
    consts = {}     # constant name -> expression tree
    items = []      # ("instr", name, operands) or ("dir", name, payload, labels)
    pending = []    # labels waiting for the next directive or instruction
    icount = 0

    # Pass 1: parse lines; instruction labels get their number right away.
    for raw in src.split("\n"):
        labels, stmt = split_line(raw)
        pending.extend(labels)
        if stmt is None:
            continue
        kind, name, args = stmt
        if kind == "instr":
            for lab in pending:
                values[lab] = icount
            pending = []
            ops = [parse_operand(p) for p in split_commas(args)] if args else []
            items.append(("instr", name, ops))
            icount += 1
        else:
            payload = parse_directive(name, args)
            if name == "const":
                cname, cexpr = payload
                consts[cname] = cexpr
                payload = None
            items.append(("dir", name, payload, pending))
            pending = []
    for lab in pending:
        values[lab] = icount

    busy = set()

    def res(name):
        if name in values:
            return values[name]
        if name in consts:
            if name in busy:
                raise AsmError("circular definition of " + name)
            busy.add(name)
            v = ev(consts[name], res)
            busy.discard(name)
            values[name] = v
            return v
        raise AsmError("unknown name " + name)

    # Pass 2: layout. Addresses of data labels and sizes of .space/.org.
    loc = 0
    writes = []     # (address, kind, payload) written in pass 3
    inputs = []
    for item in items:
        if item[0] == "instr":
            continue
        _, name, payload, labs = item
        for lab in labs:
            values[lab] = loc
        if name == "org":
            loc = ev(payload, res)
        elif name == "space":
            n = ev(payload, res)
            if n < 0:
                raise AsmError("negative .space")
            writes.append((loc, "zero", n))
            loc += n
        elif name == "word":
            writes.append((loc, "word", payload))
            loc += 4 * len(payload)
        elif name == "byte":
            writes.append((loc, "byte", payload))
            loc += len(payload)
        elif name == "text":
            writes.append((loc, "raw", payload))
            loc += len(payload)
        elif name == "input":
            inputs.extend(payload)
        # .const places nothing

    # Pass 3: fill memory now that every name is known.
    mem = bytearray(MEMSZ)
    for addr, kind, payload in writes:
        if kind == "word":
            data = b"".join((ev(e, res) & M32).to_bytes(4, "little") for e in payload)
        elif kind == "byte":
            data = bytes(ev(e, res) & 0xFF for e in payload)
        elif kind == "zero":
            data = bytes(min(payload, MEMSZ))
        else:
            data = payload
        if addr < 0 or addr >= MEMSZ:
            continue
        data = data[:MEMSZ - addr]
        mem[addr:addr + len(data)] = data

    # Pass 4: resolve instruction operands.
    prog = []
    for item in items:
        if item[0] == "instr":
            prog.append(compile_instr(item[1], item[2], res))

    return prog, [v & M32 for v in inputs], mem


# ---------------------------------------------------------------- machine

def _cond(op, z, n, c, v):
    if op == "jz":
        return z
    if op == "jnz":
        return not z
    if op == "jc" or op == "jb":
        return c
    if op == "jnc" or op == "jae":
        return not c
    if op == "jn":
        return n
    if op == "jnn":
        return not n
    if op == "jv":
        return v
    if op == "jnv":
        return not v
    if op == "jlt":
        return n != v
    if op == "jge":
        return n == v
    if op == "jgt":
        return (not z) and n == v
    if op == "jle":
        return z or n != v
    if op == "ja":
        return (not c) and (not z)
    return c or z  # jbe


def run(prog, inputs, mem):
    """Run the program. Returns (output pieces, status, regs, Z, N, C, V)."""
    n_instr = len(prog)
    regs = [0] * 8
    regs[7] = MEMSZ
    zf = nf = cf = vf = False
    handler = None
    ip = 0
    pc = 0
    last = 0
    steps = 0
    out = []
    while True:
        if steps >= STEP_LIMIT:
            status = ("LIMIT",)
            break
        if pc >= n_instr:
            # Ran past the last instruction: fault 4 at the last executed one.
            code, at = 4, last
        else:
            last = pc
            steps += 1
            ins = prog[pc]
            op = ins[0]
            nxt = pc + 1
            try:
                if op == "mov":
                    d = ins[1]
                    v = regs[ins[3]] if ins[2] == 0 else ins[3]
                    regs[d] = v
                    zf = v == 0
                    nf = bool(v & 0x80000000)
                elif op == "add" or op == "adc":
                    d = ins[1]
                    a = regs[d]
                    b = regs[ins[3]] if ins[2] == 0 else ins[3]
                    cin = 1 if (op == "adc" and cf) else 0
                    t = a + b + cin
                    r = t & M32
                    cf = t > M32
                    sv = s32(a) + s32(b) + cin
                    vf = not (INT_MIN32 <= sv <= INT_MAX32)
                    regs[d] = r
                    zf = r == 0
                    nf = bool(r & 0x80000000)
                elif op == "sub" or op == "sbc" or op == "cmp":
                    d = ins[1]
                    a = regs[d]
                    b = regs[ins[3]] if ins[2] == 0 else ins[3]
                    cin = 1 if (op == "sbc" and cf) else 0
                    t = a - b - cin
                    r = t & M32
                    cf = t < 0
                    sv = s32(a) - s32(b) - cin
                    vf = not (INT_MIN32 <= sv <= INT_MAX32)
                    zf = r == 0
                    nf = bool(r & 0x80000000)
                    if op != "cmp":
                        regs[d] = r
                elif op == "and" or op == "or" or op == "xor" or op == "tst":
                    d = ins[1]
                    a = regs[d]
                    b = regs[ins[3]] if ins[2] == 0 else ins[3]
                    if op == "and" or op == "tst":
                        r = a & b
                    elif op == "or":
                        r = a | b
                    else:
                        r = a ^ b
                    zf = r == 0
                    nf = bool(r & 0x80000000)
                    if op != "tst":
                        regs[d] = r
                elif op == "mul":
                    d = ins[1]
                    a = regs[d]
                    b = regs[ins[3]] if ins[2] == 0 else ins[3]
                    r = (a * b) & M32
                    regs[d] = r
                    zf = r == 0
                    nf = bool(r & 0x80000000)
                elif op == "mulh":
                    d = ins[1]
                    a = regs[d]
                    b = regs[ins[3]] if ins[2] == 0 else ins[3]
                    r = ((s32(a) * s32(b)) >> 32) & M32
                    regs[d] = r
                    zf = r == 0
                    nf = bool(r & 0x80000000)
                elif op == "div" or op == "rem" or op == "udiv" or op == "urem":
                    d = ins[1]
                    a = regs[d]
                    b = regs[ins[3]] if ins[2] == 0 else ins[3]
                    if op == "div" or op == "rem":
                        sa = s32(a)
                        sb = s32(b)
                        if sb == 0:
                            raise Fault(1)
                        if sa == INT_MIN32 and sb == -1:
                            raise Fault(2)
                        q = abs(sa) // abs(sb)
                        if (sa < 0) != (sb < 0):
                            q = -q
                        r = q if op == "div" else sa - q * sb
                    else:
                        if b == 0:
                            raise Fault(1)
                        r = a // b if op == "udiv" else a % b
                    r &= M32
                    regs[d] = r
                    zf = r == 0
                    nf = bool(r & 0x80000000)
                elif op == "shl" or op == "shr" or op == "sar" or op == "ror":
                    d = ins[1]
                    a = regs[d]
                    k = (regs[ins[3]] if ins[2] == 0 else ins[3]) & 31
                    if k == 0:
                        r = a
                    elif op == "shl":
                        r = (a << k) & M32
                        cf = bool((a >> (32 - k)) & 1)
                    elif op == "shr":
                        r = a >> k
                        cf = bool((a >> (k - 1)) & 1)
                    elif op == "sar":
                        r = (s32(a) >> k) & M32
                        cf = bool((a >> (k - 1)) & 1)
                    else:
                        r = ((a >> k) | (a << (32 - k))) & M32
                        cf = bool((a >> (k - 1)) & 1)
                    regs[d] = r
                    zf = r == 0
                    nf = bool(r & 0x80000000)
                elif op == "not":
                    d = ins[1]
                    r = (~regs[d]) & M32
                    regs[d] = r
                    zf = r == 0
                    nf = bool(r & 0x80000000)
                elif op == "neg":
                    d = ins[1]
                    a = regs[d]
                    t = -a
                    r = t & M32
                    cf = t < 0
                    vf = not (INT_MIN32 <= -s32(a) <= INT_MAX32)
                    regs[d] = r
                    zf = r == 0
                    nf = bool(r & 0x80000000)
                elif op == "ld":
                    d = ins[1]
                    base = ins[2]
                    addr = ((regs[base] + ins[3]) & M32) if base >= 0 else ins[3]
                    if addr + 4 > MEMSZ:
                        raise Fault(3)
                    regs[d] = int.from_bytes(mem[addr:addr + 4], "little")
                elif op == "ldb" or op == "ldbs":
                    d = ins[1]
                    base = ins[2]
                    addr = ((regs[base] + ins[3]) & M32) if base >= 0 else ins[3]
                    if addr >= MEMSZ:
                        raise Fault(3)
                    v = mem[addr]
                    if op == "ldbs" and (v & 0x80):
                        v |= 0xFFFFFF00
                    regs[d] = v
                elif op == "lea":
                    d = ins[1]
                    base = ins[2]
                    regs[d] = ((regs[base] + ins[3]) & M32) if base >= 0 else ins[3]
                elif op == "st":
                    d = ins[1]
                    base = ins[2]
                    addr = ((regs[base] + ins[3]) & M32) if base >= 0 else ins[3]
                    if addr + 4 > MEMSZ:
                        raise Fault(3)
                    mem[addr:addr + 4] = regs[d].to_bytes(4, "little")
                elif op == "stb":
                    d = ins[1]
                    base = ins[2]
                    addr = ((regs[base] + ins[3]) & M32) if base >= 0 else ins[3]
                    if addr >= MEMSZ:
                        raise Fault(3)
                    mem[addr] = regs[d] & 0xFF
                elif op == "push":
                    v = regs[ins[2]] if ins[1] == 0 else ins[2]
                    na = (regs[7] - 4) & M32
                    if na + 4 > MEMSZ:
                        raise Fault(3)
                    mem[na:na + 4] = v.to_bytes(4, "little")
                    regs[7] = na
                elif op == "pop":
                    d = ins[1]
                    sp = regs[7]
                    if sp + 4 > MEMSZ:
                        raise Fault(3)
                    v = int.from_bytes(mem[sp:sp + 4], "little")
                    regs[7] = (sp + 4) & M32
                    regs[d] = v
                elif op == "jmp":
                    t = ins[1]
                    if t >= n_instr:
                        raise Fault(4)
                    nxt = t
                elif op in COND_OPS:
                    if _cond(op, zf, nf, cf, vf):
                        t = ins[1]
                        if t >= n_instr:
                            raise Fault(4)
                        nxt = t
                elif op == "call" or op == "callr":
                    t = ins[1] if op == "call" else regs[ins[1]]
                    if t >= n_instr:
                        raise Fault(4)
                    na = (regs[7] - 4) & M32
                    if na + 4 > MEMSZ:
                        raise Fault(3)
                    mem[na:na + 4] = (pc + 1).to_bytes(4, "little")
                    regs[7] = na
                    nxt = t
                elif op == "jmpr":
                    t = regs[ins[1]]
                    if t >= n_instr:
                        raise Fault(4)
                    nxt = t
                elif op == "ret":
                    sp = regs[7]
                    if sp + 4 > MEMSZ:
                        raise Fault(3)
                    t = int.from_bytes(mem[sp:sp + 4], "little")
                    if t >= n_instr:
                        raise Fault(4)
                    regs[7] = (sp + 4) & M32
                    nxt = t
                elif op == "trap":
                    t = ins[1]
                    handler = None if t == M32 else t
                elif op == "out":
                    out.append("%d\n" % s32(regs[ins[1]]))
                elif op == "outu":
                    out.append("%d\n" % regs[ins[1]])
                elif op == "outx":
                    out.append("%08x\n" % regs[ins[1]])
                elif op == "outc":
                    v = regs[ins[1]]
                    if v > 0x10FFFF or 0xD800 <= v <= 0xDFFF:
                        raise Fault(5)
                    out.append(chr(v))
                elif op == "in":
                    d = ins[1]
                    if ip < len(inputs):
                        regs[d] = inputs[ip]
                        ip += 1
                        cf = False
                    else:
                        regs[d] = 0
                        cf = True
                elif op == "halt":
                    nxt = HALT_NEXT
                # nop: nothing to do
            except Fault as f:
                code, at = f.code, pc
            else:
                if nxt < 0:
                    status = ("HALT",)
                    break
                pc = nxt
                continue

        # A fault: use the handler if one is set (it is removed when used).
        if handler is None:
            status = ("FAULT", code, at)
            break
        target = handler
        handler = None
        if target >= n_instr:
            status = ("FAULT", 4, at)
            break
        regs[0] = code
        regs[1] = at
        pc = target

    return out, status, regs, zf, nf, cf, vf


def main():
    data = sys.stdin.buffer.read().decode("utf-8", "surrogateescape")
    if data.startswith("﻿"):
        data = data[1:]
    try:
        prog, inputs, mem = assemble(data)
    except Exception as e:  # report assembly errors without a traceback
        sys.stderr.write("error: %s\n" % e)
        sys.exit(1)
    out, status, regs, zf, nf, cf, vf = run(prog, inputs, mem)

    text = "".join(out)
    if text and not text.endswith("\n"):
        text += "\n"
    if status[0] == "FAULT":
        last_line = "FAULT %d at %d" % (status[1], status[2])
    else:
        last_line = status[0]
    regs_line = " ".join("r%d=%d" % (i, s32(regs[i])) for i in range(8))
    flags_line = "flags=" + ("Z" if zf else "-") + ("N" if nf else "-") \
        + ("C" if cf else "-") + ("V" if vf else "-")
    result = text + last_line + "\n" + regs_line + "\n" + flags_line + "\n"
    sys.stdout.buffer.write(result.encode("utf-8", "surrogateescape"))
    sys.stdout.flush()


if __name__ == "__main__":
    main()
