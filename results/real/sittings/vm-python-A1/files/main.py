import re
import sys

M32 = 0xFFFFFFFF
MEM_SIZE = 4096
STEP_LIMIT = 200000


class AsmError(Exception):
    pass


class Fault(Exception):
    def __init__(self, code):
        Exception.__init__(self)
        self.code = code


def s32(x):
    x &= M32
    return x - 0x100000000 if x & 0x80000000 else x


def s64(x):
    x &= 0xFFFFFFFFFFFFFFFF
    return x - 0x10000000000000000 if x & 0x8000000000000000 else x


def ovf(v):
    # 1 if a signed result v does not fit in 32 bits
    return 0 if -2147483648 <= v <= 2147483647 else 1


def tdiv(a, b):
    q = abs(a) // abs(b)
    return q if (a < 0) == (b < 0) else -q


def trem(a, b):
    return a - tdiv(a, b) * b


# ---------------------------------------------------------------- lexing

TOKEN_RE = re.compile(
    r"[ \t\r\f\v]+"
    r"|'(?P<ch>.)'"
    r"|(?P<num>0[xX][0-9a-fA-F]+|[0-9]+)"
    r"|(?P<id>[A-Za-z_][A-Za-z0-9_]*)"
    r"|(?P<op><<|>>|[-+*/%&^|~()\[\]#,])"
)
LABEL_RE = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)[ \t]*:")
DIR_RE = re.compile(r"\.([A-Za-z_]+)")
MNEM_RE = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
NAME_RE = re.compile(r"[ \t]*([A-Za-z_][A-Za-z0-9_]*)")

ALU2 = frozenset([
    "mov", "add", "sub", "adc", "sbc", "mul", "mulh", "div", "rem",
    "udiv", "urem", "and", "or", "xor", "shl", "shr", "sar", "ror",
    "cmp", "tst",
])
MEMOPS = frozenset(["ld", "ldb", "ldbs", "st", "stb", "lea"])
JUMPS = frozenset([
    "jmp", "jz", "jnz", "jc", "jnc", "jn", "jnn", "jv", "jnv",
    "jlt", "jge", "jgt", "jle", "jb", "jae", "ja", "jbe", "call", "trap",
])
OUTS = frozenset(["out", "outu", "outx", "outc"])


def strip_comment(line):
    # A ';' starts a comment unless it is inside a text literal.
    # A char literal 'c' is skipped as a unit so that e.g. '"' is not
    # mistaken for the start of a text literal.
    i = 0
    n = len(line)
    while i < n:
        c = line[i]
        if c == ";":
            return line[:i]
        if c == '"':
            i += 1
            while i < n and line[i] != '"':
                i += 2 if line[i] == "\\" else 1
            i += 1
        elif c == "'" and i + 2 < n and line[i + 2] == "'":
            i += 3
        else:
            i += 1
    return line


def tokenize(text):
    toks = []
    pos = 0
    n = len(text)
    while pos < n:
        m = TOKEN_RE.match(text, pos)
        if m is None:
            raise AsmError("bad token in: " + text)
        pos = m.end()
        if m.group("ch") is not None:
            toks.append(("num", ord(m.group("ch"))))
        elif m.group("num") is not None:
            t = m.group("num")
            toks.append(("num", int(t, 16) if t[:2] in ("0x", "0X") else int(t)))
        elif m.group("id") is not None:
            toks.append(("id", m.group("id")))
        elif m.group("op") is not None:
            toks.append(("op", m.group("op")))
    return toks


# ---------------------------------------------------------------- expressions

LEVELS = (("|",), ("^",), ("&",), ("<<", ">>"), ("+", "-"), ("*", "/", "%"))


class Parser:
    def __init__(self, toks):
        self.toks = toks
        self.pos = 0

    def peek(self):
        if self.pos < len(self.toks):
            return self.toks[self.pos]
        return None

    def parse(self, lvl=0):
        if lvl == len(LEVELS):
            return self.unary()
        node = self.parse(lvl + 1)
        ops = LEVELS[lvl]
        while True:
            t = self.peek()
            if t is None or t[0] != "op" or t[1] not in ops:
                return node
            self.pos += 1
            node = ("bin", t[1], node, self.parse(lvl + 1))

    def unary(self):
        t = self.peek()
        if t is not None and t[0] == "op" and t[1] in ("-", "~", "+"):
            self.pos += 1
            return ("un", t[1], self.unary())
        return self.primary()

    def primary(self):
        t = self.peek()
        if t is None:
            raise AsmError("expression expected")
        self.pos += 1
        if t[0] == "num":
            return ("num", t[1])
        if t[0] == "id":
            return ("name", t[1])
        if t == ("op", "("):
            node = self.parse(0)
            if self.peek() == ("op", ")"):
                self.pos += 1
            return node
        raise AsmError("bad expression")


def parse_expr(text):
    return Parser(tokenize(text)).parse(0)


class Env:
    def __init__(self, labels, consts):
        self.labels = labels
        self.consts = consts
        self.memo = {}
        self.busy = set()
        self.final = False

    def lookup(self, name):
        if name in self.labels:
            return self.labels[name]
        if name in self.consts:
            if name in self.memo:
                return self.memo[name]
            if name in self.busy:
                return 0
            self.busy.add(name)
            v = eval_ast(self.consts[name], self)
            self.busy.discard(name)
            if self.final:
                self.memo[name] = v
            return v
        return 0


def eval_ast(node, env):
    k = node[0]
    if k == "num":
        return s64(node[1])
    if k == "name":
        return env.lookup(node[1])
    if k == "un":
        v = eval_ast(node[2], env)
        op = node[1]
        if op == "-":
            return s64(-v)
        if op == "~":
            return s64(~v)
        return v
    a = eval_ast(node[2], env)
    b = eval_ast(node[3], env)
    op = node[1]
    if op == "+":
        r = a + b
    elif op == "-":
        r = a - b
    elif op == "*":
        r = a * b
    elif op == "/":
        r = tdiv(a, b) if b != 0 else 0
    elif op == "%":
        r = trem(a, b) if b != 0 else 0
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
    return s64(r)


# ---------------------------------------------------------------- operands

def regidx(t):
    tl = t.strip().lower()
    if tl == "sp":
        return 7
    if len(tl) == 2 and tl[0] == "r" and tl[1] in "01234567":
        return int(tl[1])
    return None


def reg(t):
    r = regidx(t)
    return r if r is not None else 0


def parse_src(text):
    # register, or #expression (a bare expression is accepted too)
    t = text.strip()
    if t.startswith("#"):
        return ("i", parse_expr(t[1:]))
    r = regidx(t)
    if r is not None:
        return ("r", r)
    return ("i", parse_expr(t))


def parse_mem(text):
    # returns (base register or -1, sign, expression)
    toks = tokenize(text.strip())
    if toks and toks[0] == ("op", "["):
        toks = toks[1:]
        if toks and toks[-1] == ("op", "]"):
            toks = toks[:-1]
    if toks and toks[0][0] == "id" and regidx(toks[0][1]) is not None:
        base = regidx(toks[0][1])
        rest = toks[1:]
        if not rest:
            return base, 1, ("num", 0)
        sign = -1 if rest[0] == ("op", "-") else 1
        return base, sign, Parser(rest[1:]).parse(0)
    return -1, 1, Parser(toks).parse(0)


def split_commas(rest):
    if not rest.strip():
        return []
    return [x.strip() for x in rest.split(",")]


def parse_text(rest):
    s = rest.strip()
    if not s.startswith('"'):
        return b""
    out = bytearray()
    i = 1
    n = len(s)
    while i < n and s[i] != '"':
        c = s[i]
        if c == "\\" and i + 1 < n:
            nx = s[i + 1]
            if nx == "n":
                out += b"\n"
            elif nx == '"':
                out += b'"'
            elif nx == "\\":
                out += b"\\"
            else:
                out += (c + nx).encode("utf-8", "replace")
            i += 2
        else:
            out += c.encode("utf-8", "replace")
            i += 1
    return bytes(out)


def parse_instr(mn, rest):
    name = mn.lower()
    ops = split_commas(rest)
    if name in ALU2:
        return ("alu2", name, reg(ops[0]), parse_src(ops[1]))
    if name in ("not", "neg"):
        return ("alu1", name, reg(ops[0]))
    if name in MEMOPS:
        base, sign, ast = parse_mem(ops[1])
        return ("mem", name, reg(ops[0]), base, sign, ast)
    if name == "push":
        return ("push", parse_src(ops[0]))
    if name == "pop":
        return ("pop", reg(ops[0]))
    if name in JUMPS:
        return ("jump", name, parse_expr(ops[0]))
    if name in ("callr", "jmpr"):
        return ("jreg", name, reg(ops[0]))
    if name in OUTS:
        return ("out", name, reg(ops[0]))
    if name == "in":
        return ("in", reg(ops[0]))
    if name == "ret":
        return ("ret",)
    if name == "halt":
        return ("halt",)
    return ("nop",)


def finalize(rec, env):
    # evaluate all expressions (labels and constants are known now)
    k = rec[0]
    if k == "alu2":
        _, name, d, s = rec
        if s[0] == "r":
            return ("alu2", name, d, True, s[1])
        return ("alu2", name, d, False, eval_ast(s[1], env) & M32)
    if k == "mem":
        _, name, d, base, sign, ast = rec
        return ("mem", name, d, base, (sign * eval_ast(ast, env)) & M32)
    if k == "push":
        s = rec[1]
        if s[0] == "r":
            return ("push", True, s[1])
        return ("push", False, eval_ast(s[1], env) & M32)
    if k == "jump":
        return ("jump", rec[1], eval_ast(rec[2], env) & M32)
    return rec


def assemble(lines):
    labels = {}
    consts = {}
    env = Env(labels, consts)
    inputs = []      # expressions, evaluated at the end
    dataops = []     # ('word'|'byte', addr, expr) / ('bytes', addr, bytes) / ('zero', addr, count)
    recs = []        # instruction records (unevaluated)
    pending = []     # labels waiting for the next directive or instruction
    addr = 0

    def flush(a):
        for nm in pending:
            labels[nm] = a
        del pending[:]

    for raw in lines:
        s = strip_comment(raw).strip()
        while True:
            m = LABEL_RE.match(s)
            if m is None:
                break
            pending.append(m.group(1))
            s = s[m.end():].lstrip()
        if not s:
            continue
        if s[0] == ".":
            m = DIR_RE.match(s)
            if m is None:
                continue
            kind = m.group(1).lower()
            rest = s[m.end():]
            if kind == "input":
                for item in split_commas(rest):
                    inputs.append(parse_expr(item))
            elif kind == "word":
                flush(addr)
                for item in split_commas(rest):
                    dataops.append(("word", addr, parse_expr(item)))
                    addr += 4
            elif kind == "byte":
                flush(addr)
                for item in split_commas(rest):
                    dataops.append(("byte", addr, parse_expr(item)))
                    addr += 1
            elif kind == "text":
                flush(addr)
                bs = parse_text(rest)
                dataops.append(("bytes", addr, bs))
                addr += len(bs)
            elif kind == "space":
                flush(addr)
                cnt = eval_ast(parse_expr(rest), env)
                if cnt > 0:
                    dataops.append(("zero", addr, cnt))
                    addr += cnt
            elif kind == "org":
                flush(addr)
                addr = eval_ast(parse_expr(rest), env)
            elif kind == "const":
                flush(addr)
                m2 = NAME_RE.match(rest)
                if m2 is not None:
                    consts[m2.group(1)] = parse_expr(
                        rest[m2.end():].lstrip(" \t\r=,"))
            continue
        m = MNEM_RE.match(s)
        if m is None:
            continue
        for nm in pending:
            labels[nm] = len(recs)
        del pending[:]
        recs.append(parse_instr(m.group(0), s[m.end():]))

    for nm in pending:
        labels[nm] = len(recs)
    del pending[:]
    return env, inputs, dataops, recs


def build_memory(dataops, env):
    mem = bytearray(MEM_SIZE)
    for op in dataops:
        kind, a = op[0], op[1]
        if kind == "zero":
            lo = max(a, 0)
            hi = min(a + op[2], MEM_SIZE)
            if hi > lo:
                mem[lo:hi] = bytes(hi - lo)
            continue
        if kind == "word":
            bs = (eval_ast(op[2], env) & M32).to_bytes(4, "little")
        elif kind == "byte":
            bs = bytes([eval_ast(op[2], env) & 0xFF])
        else:
            bs = op[2]
        for i, byte in enumerate(bs):
            p = a + i
            if 0 <= p < MEM_SIZE:
                mem[p] = byte
    return mem


# ---------------------------------------------------------------- machine

class VM:
    def __init__(self, prog, n, inputs, mem):
        self.prog = prog
        self.n = n
        self.inputs = inputs
        self.inp = 0
        self.mem = mem
        self.regs = [0] * 8
        self.regs[7] = 4096
        self.Z = 0
        self.N = 0
        self.C = 0
        self.V = 0
        self.handler = None
        self.out = []
        self.need_nl = False

    def set_zn(self, r):
        self.Z = 1 if r == 0 else 0
        self.N = (r >> 31) & 1

    def rd_word(self, a):
        if a > MEM_SIZE - 4:
            raise Fault(3)
        m = self.mem
        return m[a] | (m[a + 1] << 8) | (m[a + 2] << 16) | (m[a + 3] << 24)

    def rd_byte(self, a):
        if a >= MEM_SIZE:
            raise Fault(3)
        return self.mem[a]

    def wr_word(self, a, v):
        if a > MEM_SIZE - 4:
            raise Fault(3)
        m = self.mem
        m[a] = v & 0xFF
        m[a + 1] = (v >> 8) & 0xFF
        m[a + 2] = (v >> 16) & 0xFF
        m[a + 3] = (v >> 24) & 0xFF

    def wr_byte(self, a, v):
        if a >= MEM_SIZE:
            raise Fault(3)
        self.mem[a] = v & 0xFF

    def cond(self, name):
        Z = self.Z
        N = self.N
        C = self.C
        V = self.V
        if name == "jmp":
            return True
        if name == "jz":
            return Z == 1
        if name == "jnz":
            return Z == 0
        if name == "jc" or name == "jb":
            return C == 1
        if name == "jnc" or name == "jae":
            return C == 0
        if name == "jn":
            return N == 1
        if name == "jnn":
            return N == 0
        if name == "jv":
            return V == 1
        if name == "jnv":
            return V == 0
        if name == "jlt":
            return N != V
        if name == "jge":
            return N == V
        if name == "jgt":
            return Z == 0 and N == V
        if name == "jle":
            return Z == 1 or N != V
        if name == "ja":
            return C == 0 and Z == 0
        if name == "jbe":
            return C == 1 or Z == 1
        return False

    def execute(self, ins, pc):
        """Run one instruction. Returns the next pc, or -1 for halt.
        Raises Fault before changing any state when it faults."""
        regs = self.regs
        k = ins[0]
        nxt = pc + 1

        if k == "alu2":
            name = ins[1]
            d = ins[2]
            b = regs[ins[4]] if ins[3] else ins[4]
            a = regs[d]
            if name == "mov":
                self.set_zn(b)
                regs[d] = b
            elif name in ("add", "adc", "sub", "sbc", "cmp"):
                if name == "add":
                    full = a + b
                    sres = s32(a) + s32(b)
                    self.C = full >> 32
                elif name == "adc":
                    cin = self.C
                    full = a + b + cin
                    sres = s32(a) + s32(b) + cin
                    self.C = full >> 32
                elif name == "sbc":
                    cin = self.C
                    full = a - b - cin
                    sres = s32(a) - s32(b) - cin
                    self.C = 1 if full < 0 else 0
                else:
                    full = a - b
                    sres = s32(a) - s32(b)
                    self.C = 1 if full < 0 else 0
                r = full & M32
                self.V = ovf(sres)
                self.set_zn(r)
                if name != "cmp":
                    regs[d] = r
            elif name in ("mul", "mulh", "div", "rem", "udiv", "urem"):
                if name == "mul":
                    r = (a * b) & M32
                elif name == "mulh":
                    r = ((s32(a) * s32(b)) >> 32) & M32
                elif name == "udiv" or name == "urem":
                    if b == 0:
                        raise Fault(1)
                    r = (a // b) if name == "udiv" else (a % b)
                else:
                    sa = s32(a)
                    sb = s32(b)
                    if sb == 0:
                        raise Fault(1)
                    if sa == -2147483648 and sb == -1:
                        raise Fault(2)
                    r = (tdiv(sa, sb) if name == "div" else trem(sa, sb)) & M32
                self.set_zn(r)
                regs[d] = r
            elif name in ("and", "or", "xor", "tst"):
                if name == "or":
                    r = a | b
                elif name == "xor":
                    r = a ^ b
                else:
                    r = a & b
                self.set_zn(r)
                if name != "tst":
                    regs[d] = r
            else:
                # shl, shr, sar, ror
                kk = b & 31
                if kk == 0:
                    r = a
                elif name == "shl":
                    r = (a << kk) & M32
                    self.C = (a >> (32 - kk)) & 1
                elif name == "shr":
                    r = a >> kk
                    self.C = (a >> (kk - 1)) & 1
                elif name == "sar":
                    r = (s32(a) >> kk) & M32
                    self.C = (a >> (kk - 1)) & 1
                else:
                    r = ((a >> kk) | (a << (32 - kk))) & M32
                    self.C = (a >> (kk - 1)) & 1
                self.set_zn(r)
                regs[d] = r
            return nxt

        if k == "mem":
            name = ins[1]
            d = ins[2]
            base = ins[3]
            off = ins[4]
            ea = ((regs[base] if base >= 0 else 0) + off) & M32
            if name == "ld":
                v = self.rd_word(ea)
                regs[d] = v
            elif name == "ldb":
                regs[d] = self.rd_byte(ea)
            elif name == "ldbs":
                v = self.rd_byte(ea)
                regs[d] = (v | 0xFFFFFF00) if (v & 0x80) else v
            elif name == "st":
                self.wr_word(ea, regs[d])
            elif name == "stb":
                self.wr_byte(ea, regs[d])
            else:
                # lea
                regs[d] = ea
            return nxt

        if k == "alu1":
            name = ins[1]
            d = ins[2]
            a = regs[d]
            if name == "not":
                r = (~a) & M32
            else:
                # neg: 0 - d with all four flags
                r = (-a) & M32
                self.C = 1 if a else 0
                self.V = ovf(-s32(a))
            self.set_zn(r)
            regs[d] = r
            return nxt

        if k == "jump":
            name = ins[1]
            val = ins[2]
            if name == "trap":
                self.handler = None if val == M32 else val
                return nxt
            if name == "call":
                if val >= self.n:
                    raise Fault(4)
                sp = (regs[7] - 4) & M32
                self.wr_word(sp, nxt)
                regs[7] = sp
                return val
            if self.cond(name):
                if val >= self.n:
                    raise Fault(4)
                return val
            return nxt

        if k == "push":
            v = regs[ins[2]] if ins[1] else ins[2]
            sp = (regs[7] - 4) & M32
            self.wr_word(sp, v)
            regs[7] = sp
            return nxt

        if k == "pop":
            d = ins[1]
            sp = regs[7]
            v = self.rd_word(sp)
            regs[7] = (sp + 4) & M32
            regs[d] = v
            return nxt

        if k == "ret":
            sp = regs[7]
            t = self.rd_word(sp)
            if t >= self.n:
                raise Fault(4)
            regs[7] = (sp + 4) & M32
            return t

        if k == "jreg":
            name = ins[1]
            t = regs[ins[2]]
            if t >= self.n:
                raise Fault(4)
            if name == "callr":
                sp = (regs[7] - 4) & M32
                self.wr_word(sp, nxt)
                regs[7] = sp
            return t

        if k == "out":
            name = ins[1]
            v = regs[ins[2]]
            if name == "outc":
                if v > 0x10FFFF or 0xD800 <= v <= 0xDFFF:
                    raise Fault(5)
                self.out.append(chr(v))
                self.need_nl = (v != 10)
            else:
                if name == "out":
                    text = "%d\n" % s32(v)
                elif name == "outu":
                    text = "%d\n" % v
                else:
                    text = "%08x\n" % v
                self.out.append(text)
                self.need_nl = False
            return nxt

        if k == "in":
            d = ins[1]
            if self.inp < len(self.inputs):
                regs[d] = self.inputs[self.inp]
                self.inp += 1
                self.C = 0
            else:
                regs[d] = 0
                self.C = 1
            return nxt

        if k == "halt":
            return -1

        return nxt  # nop

    def run(self):
        prog = self.prog
        n = self.n
        regs = self.regs
        pc = 0
        last = 0
        steps = 0
        while True:
            if steps >= STEP_LIMIT:
                return "LIMIT", 0, 0
            if pc >= n:
                # ran past the last instruction
                code = 4
                at = last
            else:
                steps += 1
                last = pc
                try:
                    npc = self.execute(prog[pc], pc)
                except Fault as f:
                    code = f.code
                    at = pc
                else:
                    if npc < 0:
                        return "HALT", 0, 0
                    pc = npc
                    continue
            # a fault happened
            h = self.handler
            self.handler = None
            if h is None:
                return "FAULT", code, at
            if h < n:
                regs[0] = code
                regs[1] = at
                pc = h
                continue
            return "FAULT", 4, at


# ---------------------------------------------------------------- main

def main():
    raw = sys.stdin.buffer.read().decode("utf-8", errors="replace")
    env, input_asts, dataops, recs = assemble(raw.split("\n"))
    env.final = True
    mem = build_memory(dataops, env)
    inputs = [eval_ast(e, env) & M32 for e in input_asts]
    prog = [finalize(r, env) for r in recs]

    vm = VM(prog, len(prog), inputs, mem)
    status, code, at = vm.run()

    parts = list(vm.out)
    if vm.need_nl:
        parts.append("\n")
    if status == "HALT":
        parts.append("HALT\n")
    elif status == "LIMIT":
        parts.append("LIMIT\n")
    else:
        parts.append("FAULT %d at %d\n" % (code, at))
    parts.append(" ".join("r%d=%d" % (k, s32(vm.regs[k])) for k in range(8)) + "\n")
    parts.append("flags=" + ("Z" if vm.Z else "-") + ("N" if vm.N else "-")
                 + ("C" if vm.C else "-") + ("V" if vm.V else "-") + "\n")
    sys.stdout.buffer.write("".join(parts).encode("utf-8", "replace"))
    sys.stdout.buffer.flush()


if __name__ == "__main__":
    main()
