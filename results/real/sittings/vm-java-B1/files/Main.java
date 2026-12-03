import java.io.IOException;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

public class Main {

    static final long M32 = 0xFFFFFFFFL;
    static final int MEM_SIZE = 4096;
    static final int STEP_LIMIT = 200000;

    // ======================================================================
    // Expressions
    // ======================================================================

    static final class Node {
        final int kind;      // 0 number, 1 name, 2 unary, 3 binary
        final long val;
        final String text;   // name or operator
        final Node a, b;

        Node(int kind, long val, String text, Node a, Node b) {
            this.kind = kind;
            this.val = val;
            this.text = text;
            this.a = a;
            this.b = b;
        }
    }

    static boolean idStart(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    }

    static boolean idChar(char c) {
        return idStart(c) || (c >= '0' && c <= '9');
    }

    static boolean hexDigit(char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    }

    // binary operator levels, loosest first (C precedence)
    static final String[][] LEVELS = {
        {"|"}, {"^"}, {"&"}, {"<<", ">>"}, {"+", "-"}, {"*", "/", "%"}
    };

    static final class Parser {
        final String s;
        int pos;

        Parser(String s) {
            this.s = s;
        }

        void ws() {
            while (pos < s.length()) {
                char c = s.charAt(pos);
                if (c == ' ' || c == '\t' || c == '\r') pos++;
                else break;
            }
        }

        char peek() {
            ws();
            return pos < s.length() ? s.charAt(pos) : '\0';
        }

        boolean atEnd() {
            ws();
            return pos >= s.length();
        }

        // identifier at the current position (after spaces); "" if none
        String ident() {
            ws();
            int st = pos;
            if (pos < s.length() && idStart(s.charAt(pos))) {
                pos++;
                while (pos < s.length() && idChar(s.charAt(pos))) pos++;
            }
            return s.substring(st, pos);
        }

        Node parse() {
            return bin(0);
        }

        Node bin(int level) {
            if (level == LEVELS.length) return unary();
            Node left = bin(level + 1);
            while (true) {
                ws();
                String found = null;
                for (String op : LEVELS[level]) {
                    if (s.startsWith(op, pos)) {
                        found = op;
                        break;
                    }
                }
                if (found == null) return left;
                pos += found.length();
                Node right = bin(level + 1);
                left = new Node(3, 0, found, left, right);
            }
        }

        Node unary() {
            char c = peek();
            if (c == '-') {
                pos++;
                return new Node(2, 0, "-", unary(), null);
            }
            if (c == '~') {
                pos++;
                return new Node(2, 0, "~", unary(), null);
            }
            if (c == '+') {
                pos++;
                return unary();
            }
            return primary();
        }

        Node primary() {
            char c = peek();
            if (c == '(') {
                pos++;
                Node e = parse();
                if (peek() != ')') throw new IllegalStateException("')' expected: " + s);
                pos++;
                return e;
            }
            if (c >= '0' && c <= '9') return number();
            if (c == '\'') {
                pos++;
                int ch;
                if (s.charAt(pos) == '\\') {
                    pos++;
                    ch = escape(s.charAt(pos));
                    pos++;
                } else {
                    ch = s.codePointAt(pos);
                    pos += Character.charCount(ch);
                }
                if (pos < s.length() && s.charAt(pos) == '\'') pos++;
                return new Node(0, ch, null, null, null);
            }
            if (idStart(c)) return new Node(1, 0, ident(), null, null);
            throw new IllegalStateException("bad expression: " + s);
        }

        Node number() {
            long v;
            if (s.startsWith("0x", pos) || s.startsWith("0X", pos)) {
                pos += 2;
                int st = pos;
                while (pos < s.length() && hexDigit(s.charAt(pos))) pos++;
                v = new BigInteger(s.substring(st, pos), 16).longValue();
            } else if (s.startsWith("0b", pos) || s.startsWith("0B", pos)) {
                pos += 2;
                int st = pos;
                while (pos < s.length() && (s.charAt(pos) == '0' || s.charAt(pos) == '1')) pos++;
                v = new BigInteger(s.substring(st, pos), 2).longValue();
            } else {
                int st = pos;
                while (pos < s.length() && s.charAt(pos) >= '0' && s.charAt(pos) <= '9') pos++;
                v = new BigInteger(s.substring(st, pos)).longValue();
            }
            return new Node(0, v, null, null, null);
        }

        static int escape(char e) {
            switch (e) {
                case 'n': return '\n';
                case 't': return '\t';
                case 'r': return '\r';
                case '0': return 0;
                default: return e;
            }
        }
    }

    static final class Env {
        final Map<String, Long> labels;   // labels defined so far in this layout run
        final Map<String, Long> prev;     // labels from the previous layout run
        final Map<String, Node> consts;

        Env(Map<String, Long> labels, Map<String, Long> prev, Map<String, Node> consts) {
            this.labels = labels;
            this.prev = prev;
            this.consts = consts;
        }

        long lookup(String name) {
            Node c = consts.get(name);
            if (c != null) return eval(c);
            Long v = labels.get(name);
            if (v == null) v = prev.get(name);
            return v == null ? 0 : v;
        }

        long eval(Node n) {
            switch (n.kind) {
                case 0:
                    return n.val;
                case 1:
                    return lookup(n.text);
                case 2: {
                    long a = eval(n.a);
                    return n.text.equals("-") ? -a : ~a;
                }
                default: {
                    long a = eval(n.a);
                    long b = eval(n.b);
                    switch (n.text) {
                        case "|": return a | b;
                        case "^": return a ^ b;
                        case "&": return a & b;
                        case "<<": return a << (b & 63);
                        case ">>": return a >> (b & 63);
                        case "+": return a + b;
                        case "-": return a - b;
                        case "*": return a * b;
                        case "/": return b == 0 ? 0 : a / b;
                        case "%": return b == 0 ? 0 : a % b;
                        default: throw new IllegalStateException("operator " + n.text);
                    }
                }
            }
        }
    }

    // ======================================================================
    // Instructions and data as parsed
    // ======================================================================

    enum K { NONE, DS, D, S, DM, T }

    enum Op {
        NOP(K.NONE), HALT(K.NONE), RET(K.NONE),
        MOV(K.DS), ADD(K.DS), SUB(K.DS), ADC(K.DS), SBC(K.DS), MUL(K.DS), MULH(K.DS),
        DIV(K.DS), REM(K.DS), UDIV(K.DS), UREM(K.DS), AND(K.DS), OR(K.DS), XOR(K.DS),
        SHL(K.DS), SHR(K.DS), SAR(K.DS), ROR(K.DS), CMP(K.DS), TST(K.DS),
        NOT(K.D), NEG(K.D), POP(K.D), OUT(K.D), OUTU(K.D), OUTX(K.D), OUTC(K.D), IN(K.D),
        CALLR(K.D), JMPR(K.D),
        PUSH(K.S),
        LD(K.DM), LDB(K.DM), LDBS(K.DM), ST(K.DM), STB(K.DM), LEA(K.DM),
        JMP(K.T), JZ(K.T), JNZ(K.T), JC(K.T), JNC(K.T), JN(K.T), JNN(K.T), JV(K.T), JNV(K.T),
        JLT(K.T), JGE(K.T), JGT(K.T), JLE(K.T), JB(K.T), JAE(K.T), JA(K.T), JBE(K.T),
        CALL(K.T), TRAP(K.T);

        final K kind;

        Op(K kind) {
            this.kind = kind;
        }
    }

    static final class Instr {
        Op op;
        int d = -1, rs = -1, mBase = -1;
        Node sNode, mNode, tNode;
        boolean mNeg;
    }

    static final int D_WORD = 0, D_BYTE = 1, D_TEXT = 2, D_SPACE = 3;

    static final class Data {
        final int kind;
        final long addr;
        List<Node> exprs;
        byte[] bytes;
        long count;

        Data(int kind, long addr) {
            this.kind = kind;
            this.addr = addr;
        }
    }

    static final class Layout {
        final Map<String, Long> labels = new HashMap<>();
        final Map<String, Node> consts = new HashMap<>();
        final List<Instr> instrs = new ArrayList<>();
        final List<Data> datas = new ArrayList<>();
        final List<Node> inputs = new ArrayList<>();
    }

    static int regOf(String id) {
        if (id.isEmpty()) return -1;
        String l = id.toLowerCase(Locale.ROOT);
        if (l.equals("sp")) return 7;
        if (l.length() == 2 && l.charAt(0) == 'r' && l.charAt(1) >= '0' && l.charAt(1) <= '7') {
            return l.charAt(1) - '0';
        }
        return -1;
    }

    static int reg(Parser p) {
        int r = regOf(p.ident());
        if (r < 0) throw new IllegalStateException("register expected: " + p.s);
        return r;
    }

    static void comma(Parser p) {
        if (p.peek() != ',') throw new IllegalStateException("',' expected: " + p.s);
        p.pos++;
    }

    // s: register or #e (a bare expression is accepted too)
    static void parseS(Parser p, Instr x) {
        if (p.peek() == '#') {
            p.pos++;
            x.sNode = p.parse();
            return;
        }
        int save = p.pos;
        int r = regOf(p.ident());
        if (r >= 0) {
            x.rs = r;
            return;
        }
        p.pos = save;
        x.sNode = p.parse();
    }

    // m: [r], [r + e], [r - e] or [e]
    static void parseM(Parser p, Instr x) {
        if (p.peek() != '[') throw new IllegalStateException("'[' expected: " + p.s);
        p.pos++;
        int save = p.pos;
        int r = regOf(p.ident());
        if (r >= 0) {
            x.mBase = r;
            char c = p.peek();
            if (c == ']') {
                p.pos++;
                return;
            }
            if (c == '+' || c == '-') {
                p.pos++;
                x.mNeg = (c == '-');
                x.mNode = p.parse();
                if (p.peek() != ']') throw new IllegalStateException("']' expected: " + p.s);
                p.pos++;
                return;
            }
            throw new IllegalStateException("bad memory operand: " + p.s);
        }
        p.pos = save;
        x.mNode = p.parse();
        if (p.peek() != ']') throw new IllegalStateException("']' expected: " + p.s);
        p.pos++;
    }

    static Instr parseInstr(Parser p, Op op) {
        Instr x = new Instr();
        x.op = op;
        switch (op.kind) {
            case NONE:
                break;
            case DS:
                x.d = reg(p);
                comma(p);
                parseS(p, x);
                break;
            case D:
                x.d = reg(p);
                break;
            case S:
                parseS(p, x);
                break;
            case DM:
                x.d = reg(p);
                comma(p);
                parseM(p, x);
                break;
            case T:
                x.tNode = p.parse();
                break;
        }
        return x;
    }

    static List<Node> exprList(Parser p) {
        List<Node> list = new ArrayList<>();
        list.add(p.parse());
        while (p.peek() == ',') {
            p.pos++;
            list.add(p.parse());
        }
        return list;
    }

    static byte[] stringLit(Parser p) {
        p.ws();
        if (p.pos < p.s.length() && p.s.charAt(p.pos) == '"') p.pos++;
        StringBuilder sb = new StringBuilder();
        while (p.pos < p.s.length() && p.s.charAt(p.pos) != '"') {
            char ch = p.s.charAt(p.pos++);
            if (ch == '\\' && p.pos < p.s.length()) {
                char e = p.s.charAt(p.pos++);
                switch (e) {
                    case 'n': sb.append('\n'); break;
                    case '"': sb.append('"'); break;
                    case '\\': sb.append('\\'); break;
                    default: sb.append('\\').append(e); break;
                }
            } else {
                sb.append(ch);
            }
        }
        return sb.toString().getBytes(StandardCharsets.UTF_8);
    }

    // Removes a ';' comment. A ';' inside a text literal "..." or a char literal is kept.
    static String stripComment(String line) {
        int n = line.length();
        int i = 0;
        while (i < n) {
            char c = line.charAt(i);
            if (c == ';') return line.substring(0, i);
            if (c == '"') {
                i++;
                while (i < n && line.charAt(i) != '"') {
                    if (line.charAt(i) == '\\') i++;
                    i++;
                }
                i++;
                continue;
            }
            if (c == '\'') {
                if (i + 2 < n && line.charAt(i + 2) == '\'' && line.charAt(i + 1) != '\\') {
                    i += 3;
                    continue;
                }
                if (i + 3 < n && line.charAt(i + 1) == '\\' && line.charAt(i + 3) == '\'') {
                    i += 4;
                    continue;
                }
            }
            i++;
        }
        return line;
    }

    static void bind(Layout L, List<String> pending, long value) {
        for (String name : pending) L.labels.put(name, value);
        pending.clear();
    }

    // One layout run. Label values of names not yet defined come from prev.
    static Layout layout(String[] lines, Map<String, Long> prev) {
        Layout L = new Layout();
        Env env = new Env(L.labels, prev, L.consts);
        List<String> pending = new ArrayList<>();
        long addr = 0;
        for (String raw : lines) {
            Parser p = new Parser(stripComment(raw));
            while (true) {
                p.ws();
                int save = p.pos;
                String id = p.ident();
                if (id.isEmpty()) break;
                if (p.peek() == ':') {
                    p.pos++;
                    pending.add(id);
                } else {
                    p.pos = save;
                    break;
                }
            }
            if (p.atEnd()) continue;

            if (p.peek() == '.') {
                p.pos++;
                String dir = p.ident().toLowerCase(Locale.ROOT);
                switch (dir) {
                    case "word": {
                        bind(L, pending, addr);
                        Data d = new Data(D_WORD, addr);
                        d.exprs = exprList(p);
                        L.datas.add(d);
                        addr += 4L * d.exprs.size();
                        break;
                    }
                    case "byte": {
                        bind(L, pending, addr);
                        Data d = new Data(D_BYTE, addr);
                        d.exprs = exprList(p);
                        L.datas.add(d);
                        addr += d.exprs.size();
                        break;
                    }
                    case "text": {
                        bind(L, pending, addr);
                        Data d = new Data(D_TEXT, addr);
                        d.bytes = stringLit(p);
                        L.datas.add(d);
                        addr += d.bytes.length;
                        break;
                    }
                    case "space": {
                        bind(L, pending, addr);
                        long cnt = env.eval(p.parse());
                        if (cnt < 0) cnt = 0;
                        Data d = new Data(D_SPACE, addr);
                        d.count = cnt;
                        L.datas.add(d);
                        addr += cnt;
                        break;
                    }
                    case "org": {
                        bind(L, pending, addr);
                        addr = env.eval(p.parse());
                        break;
                    }
                    case "const": {
                        String name = p.ident();
                        Node e = p.parse();
                        bind(L, pending, addr);
                        L.consts.put(name, e);
                        break;
                    }
                    case "input": {
                        bind(L, pending, addr);
                        L.inputs.addAll(exprList(p));
                        break;
                    }
                    default:
                        throw new IllegalStateException("unknown directive " + dir);
                }
            } else {
                Op op = Op.valueOf(p.ident().toUpperCase(Locale.ROOT));
                bind(L, pending, L.instrs.size());
                L.instrs.add(parseInstr(p, op));
            }
        }
        bind(L, pending, L.instrs.size());
        return L;
    }

    // ======================================================================
    // Machine
    // ======================================================================

    static final class Ins {
        Op op;
        int d = -1, rs = -1, imm, mBase = -1, mOff, tgt;
    }

    static final class Fault extends RuntimeException {
        final int code;

        Fault(int code) {
            super(null, null, false, false);
            this.code = code;
        }
    }

    static final class Machine {
        final int[] r = new int[8];
        boolean fz, fn, fc, fv;
        final byte[] mem;
        final Ins[] prog;
        final int n;
        final int[] input;
        int inPos = 0;
        int pc = 0;
        boolean hasHandler = false;
        int handler = 0;
        final StringBuilder out = new StringBuilder();
        String status = "";

        Machine(byte[] mem, Ins[] prog, int[] input) {
            this.mem = mem;
            this.prog = prog;
            this.n = prog.length;
            this.input = input;
            r[7] = MEM_SIZE;
        }

        void setZN(int val) {
            fz = val == 0;
            fn = val < 0;
        }

        // a + b + cin, flags Z N C V
        int add(int a, int b, int cin) {
            long ua = a & M32;
            long ub = b & M32;
            long us = ua + ub + cin;
            long ss = (long) a + b + cin;
            int res = (int) us;
            setZN(res);
            fc = us > M32;
            fv = ss != (long) (int) ss;
            return res;
        }

        // a - b - cin, flags Z N C V (C = borrow)
        int sub(int a, int b, int cin) {
            long ua = a & M32;
            long ub = b & M32;
            long ud = ua - ub - cin;
            long sd = (long) a - b - cin;
            int res = (int) ud;
            setZN(res);
            fc = ud < 0;
            fv = sd != (long) (int) sd;
            return res;
        }

        int addrOk(int addr, int size) {
            long ua = addr & M32;
            if (ua + size > MEM_SIZE) throw new Fault(3);
            return (int) ua;
        }

        int read8(int addr) {
            return mem[addrOk(addr, 1)] & 0xFF;
        }

        int read32(int addr) {
            int a = addrOk(addr, 4);
            return (mem[a] & 0xFF)
                | ((mem[a + 1] & 0xFF) << 8)
                | ((mem[a + 2] & 0xFF) << 16)
                | ((mem[a + 3] & 0xFF) << 24);
        }

        void write8(int addr, int val) {
            mem[addrOk(addr, 1)] = (byte) val;
        }

        void write32(int addr, int val) {
            int a = addrOk(addr, 4);
            mem[a] = (byte) val;
            mem[a + 1] = (byte) (val >>> 8);
            mem[a + 2] = (byte) (val >>> 16);
            mem[a + 3] = (byte) (val >>> 24);
        }

        int checkTarget(int t) {
            if (t < 0 || t >= n) throw new Fault(4);
            return t;
        }

        int src(Ins x) {
            return x.rs >= 0 ? r[x.rs] : x.imm;
        }

        int ea(Ins x) {
            return x.mBase >= 0 ? r[x.mBase] + x.mOff : x.mOff;
        }

        boolean cond(Op op) {
            switch (op) {
                case JMP: return true;
                case JZ: return fz;
                case JNZ: return !fz;
                case JC: case JB: return fc;
                case JNC: case JAE: return !fc;
                case JN: return fn;
                case JNN: return !fn;
                case JV: return fv;
                case JNV: return !fv;
                case JLT: return fn != fv;
                case JGE: return fn == fv;
                case JGT: return !fz && fn == fv;
                case JLE: return fz || fn != fv;
                case JA: return !fc && !fz;
                case JBE: return fc || fz;
                default: throw new IllegalStateException("not a jump");
            }
        }

        // Executes one instruction. Throws Fault before changing anything.
        // Returns true for halt.
        boolean exec(Ins x) {
            int next = pc + 1;
            int d = x.d;
            switch (x.op) {
                case NOP:
                    break;
                case HALT:
                    return true;
                case MOV: {
                    int s = src(x);
                    r[d] = s;
                    setZN(s);
                    break;
                }
                case ADD:
                    r[d] = add(r[d], src(x), 0);
                    break;
                case ADC: {
                    int s = src(x);
                    int cin = fc ? 1 : 0;
                    r[d] = add(r[d], s, cin);
                    break;
                }
                case SUB:
                    r[d] = sub(r[d], src(x), 0);
                    break;
                case SBC: {
                    int s = src(x);
                    int cin = fc ? 1 : 0;
                    r[d] = sub(r[d], s, cin);
                    break;
                }
                case CMP:
                    sub(r[d], src(x), 0);
                    break;
                case MUL: {
                    int val = r[d] * src(x);
                    r[d] = val;
                    setZN(val);
                    break;
                }
                case MULH: {
                    int val = (int) (((long) r[d] * (long) src(x)) >> 32);
                    r[d] = val;
                    setZN(val);
                    break;
                }
                case DIV:
                case REM:
                case UDIV:
                case UREM: {
                    int a = r[d];
                    int b = src(x);
                    if (b == 0) throw new Fault(1);
                    int val;
                    if (x.op == Op.UDIV) {
                        val = Integer.divideUnsigned(a, b);
                    } else if (x.op == Op.UREM) {
                        val = Integer.remainderUnsigned(a, b);
                    } else {
                        if (a == Integer.MIN_VALUE && b == -1) throw new Fault(2);
                        val = (x.op == Op.DIV) ? a / b : a % b;
                    }
                    r[d] = val;
                    setZN(val);
                    break;
                }
                case AND: {
                    int val = r[d] & src(x);
                    r[d] = val;
                    setZN(val);
                    break;
                }
                case OR: {
                    int val = r[d] | src(x);
                    r[d] = val;
                    setZN(val);
                    break;
                }
                case XOR: {
                    int val = r[d] ^ src(x);
                    r[d] = val;
                    setZN(val);
                    break;
                }
                case TST:
                    setZN(r[d] & src(x));
                    break;
                case NOT: {
                    int val = ~r[d];
                    r[d] = val;
                    setZN(val);
                    break;
                }
                case NEG:
                    r[d] = sub(0, r[d], 0);
                    break;
                case SHL:
                case SHR:
                case SAR:
                case ROR: {
                    int a = r[d];
                    int k = src(x) & 31;
                    if (k == 0) {
                        setZN(a);
                        break;
                    }
                    boolean cout = ((a >>> (k - 1)) & 1) != 0;
                    int val;
                    if (x.op == Op.SHL) {
                        val = a << k;
                        cout = ((a >>> (32 - k)) & 1) != 0;
                    } else if (x.op == Op.SHR) {
                        val = a >>> k;
                    } else if (x.op == Op.SAR) {
                        val = a >> k;
                    } else {
                        val = Integer.rotateRight(a, k);
                    }
                    r[d] = val;
                    fc = cout;
                    setZN(val);
                    break;
                }
                case LD:
                    r[d] = read32(ea(x));
                    break;
                case LDB:
                    r[d] = read8(ea(x));
                    break;
                case LDBS:
                    r[d] = (byte) read8(ea(x));
                    break;
                case ST:
                    write32(ea(x), r[d]);
                    break;
                case STB:
                    write8(ea(x), r[d]);
                    break;
                case LEA:
                    r[d] = ea(x);
                    break;
                case PUSH: {
                    int val = src(x);
                    int nsp = r[7] - 4;
                    write32(nsp, val);
                    r[7] = nsp;
                    break;
                }
                case POP: {
                    int val = read32(r[7]);
                    r[7] += 4;
                    r[d] = val;
                    break;
                }
                case JMP:
                case JZ:
                case JNZ:
                case JC:
                case JNC:
                case JN:
                case JNN:
                case JV:
                case JNV:
                case JLT:
                case JGE:
                case JGT:
                case JLE:
                case JB:
                case JAE:
                case JA:
                case JBE:
                    if (cond(x.op)) next = checkTarget(x.tgt);
                    break;
                case JMPR:
                    next = checkTarget(r[d]);
                    break;
                case CALL:
                case CALLR: {
                    int t = checkTarget(x.op == Op.CALL ? x.tgt : r[d]);
                    int nsp = r[7] - 4;
                    write32(nsp, pc + 1);
                    r[7] = nsp;
                    next = t;
                    break;
                }
                case RET: {
                    int val = read32(r[7]);
                    next = checkTarget(val);
                    r[7] += 4;
                    break;
                }
                case TRAP:
                    if (x.tgt == -1) {
                        hasHandler = false;
                    } else {
                        hasHandler = true;
                        handler = x.tgt;
                    }
                    break;
                case OUT:
                    out.append(r[d]).append('\n');
                    break;
                case OUTU:
                    out.append(Integer.toUnsignedString(r[d])).append('\n');
                    break;
                case OUTX:
                    out.append(hex8(r[d])).append('\n');
                    break;
                case OUTC: {
                    long cp = r[d] & M32;
                    if (cp > 0x10FFFFL || (cp >= 0xD800L && cp <= 0xDFFFL)) throw new Fault(5);
                    out.appendCodePoint((int) cp);
                    break;
                }
                case IN:
                    if (inPos < input.length) {
                        r[d] = input[inPos++];
                        fc = false;
                    } else {
                        r[d] = 0;
                        fc = true;
                    }
                    break;
                default:
                    throw new IllegalStateException("bad op " + x.op);
            }
            pc = next;
            return false;
        }

        static String hex8(int v) {
            String h = Integer.toHexString(v);
            return "00000000".substring(h.length()) + h;
        }

        // Handles a fault at instruction 'at'. Returns true if execution continues.
        boolean fault(int code, int at) {
            if (!hasHandler) {
                status = "FAULT " + code + " at " + at;
                return false;
            }
            hasHandler = false;
            if (handler < 0 || handler >= n) {
                status = "FAULT 4 at " + at;
                return false;
            }
            r[0] = code;
            r[1] = at;
            pc = handler;
            return true;
        }

        void run() {
            int steps = 0;
            while (true) {
                if (steps >= STEP_LIMIT) {
                    status = "LIMIT";
                    return;
                }
                if (pc >= n) {
                    // ran past the last instruction; the last executed one is n - 1
                    if (!fault(4, n - 1)) return;
                    continue;
                }
                steps++;
                try {
                    if (exec(prog[pc])) {
                        status = "HALT";
                        return;
                    }
                } catch (Fault f) {
                    if (!fault(f.code, pc)) return;
                }
            }
        }

        String finish() {
            StringBuilder sb = new StringBuilder(out);
            if (sb.length() > 0 && sb.charAt(sb.length() - 1) != '\n') sb.append('\n');
            sb.append(status).append('\n');
            for (int i = 0; i < 8; i++) {
                if (i > 0) sb.append(' ');
                sb.append('r').append(i).append('=').append(r[i]);
            }
            sb.append('\n');
            sb.append("flags=")
                .append(fz ? 'Z' : '-')
                .append(fn ? 'N' : '-')
                .append(fc ? 'C' : '-')
                .append(fv ? 'V' : '-')
                .append('\n');
            return sb.toString();
        }
    }

    // ======================================================================
    // Main
    // ======================================================================

    static Ins resolve(Instr x, Env env) {
        Ins r = new Ins();
        r.op = x.op;
        r.d = x.d;
        r.rs = x.rs;
        r.mBase = x.mBase;
        if (x.sNode != null) r.imm = (int) env.eval(x.sNode);
        if (x.mNode != null) {
            int off = (int) env.eval(x.mNode);
            r.mOff = x.mNeg ? -off : off;
        }
        if (x.tNode != null) r.tgt = (int) env.eval(x.tNode);
        return r;
    }

    static void poke(byte[] mem, long addr, int val) {
        if (addr >= 0 && addr < mem.length) mem[(int) addr] = (byte) val;
    }

    public static void main(String[] args) throws IOException {
        String text = new String(System.in.readAllBytes(), StandardCharsets.UTF_8);
        String[] lines = text.split("\n", -1);

        // Layout is repeated until label values are stable, so that .space/.org/.const
        // may refer to names whose values are only known after the layout.
        Map<String, Long> prev = new HashMap<>();
        Layout L = null;
        for (int it = 0; it < 64; it++) {
            L = layout(lines, prev);
            if (L.labels.equals(prev)) break;
            prev = new HashMap<>(L.labels);
        }
        Env env = new Env(L.labels, L.labels, L.consts);

        byte[] mem = new byte[MEM_SIZE];
        for (Data d : L.datas) {
            switch (d.kind) {
                case D_WORD:
                    for (int k = 0; k < d.exprs.size(); k++) {
                        int val = (int) env.eval(d.exprs.get(k));
                        for (int b = 0; b < 4; b++) {
                            poke(mem, d.addr + 4L * k + b, (val >>> (8 * b)) & 0xFF);
                        }
                    }
                    break;
                case D_BYTE:
                    for (int k = 0; k < d.exprs.size(); k++) {
                        int val = (int) env.eval(d.exprs.get(k));
                        poke(mem, d.addr + k, val & 0xFF);
                    }
                    break;
                case D_TEXT:
                    for (int k = 0; k < d.bytes.length; k++) {
                        poke(mem, d.addr + k, d.bytes[k] & 0xFF);
                    }
                    break;
                default:
                    for (long k = 0; k < d.count; k++) {
                        poke(mem, d.addr + k, 0);
                    }
                    break;
            }
        }

        Ins[] prog = new Ins[L.instrs.size()];
        for (int i = 0; i < prog.length; i++) prog[i] = resolve(L.instrs.get(i), env);

        int[] input = new int[L.inputs.size()];
        for (int i = 0; i < input.length; i++) input[i] = (int) env.eval(L.inputs.get(i));

        Machine m = new Machine(mem, prog, input);
        m.run();
        byte[] bytes = m.finish().getBytes(StandardCharsets.UTF_8);
        System.out.write(bytes, 0, bytes.length);
        System.out.flush();
    }
}
