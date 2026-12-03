import java.io.IOException;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

public class Main {

    // ------------------------------------------------------------------
    // Constants
    // ------------------------------------------------------------------
    static final int MEM = 4096;
    static final long LIMIT = 200000L;
    static final long M32 = 0xffffffffL;
    static final int HALTED = -1;

    // token kinds
    static final int T_ID = 0, T_NUM = 1, T_STR = 2, T_OP = 3;
    // line kinds
    static final int K_NONE = 0, K_DIR = 1, K_INS = 2, K_INPUT = 3, K_CONST = 4;
    // operand formats
    static final int F_DS = 0, F_D = 1, F_DM = 2, F_S = 3, F_T = 4, F_NONE = 5;

    static final Map<String, Integer> FMT = new HashMap<>();

    static {
        for (String s : new String[]{"mov", "add", "sub", "adc", "sbc", "mul", "mulh", "div", "rem",
                "udiv", "urem", "and", "or", "xor", "shl", "shr", "sar", "ror", "cmp", "tst"}) {
            FMT.put(s, F_DS);
        }
        for (String s : new String[]{"not", "neg", "out", "outu", "outx", "outc", "in", "pop", "callr", "jmpr"}) {
            FMT.put(s, F_D);
        }
        for (String s : new String[]{"ld", "ldb", "ldbs", "st", "stb", "lea"}) {
            FMT.put(s, F_DM);
        }
        FMT.put("push", F_S);
        for (String s : new String[]{"jmp", "jz", "jnz", "jc", "jnc", "jn", "jnn", "jv", "jnv", "jlt", "jge",
                "jgt", "jle", "jb", "jae", "ja", "jbe", "call", "trap"}) {
            FMT.put(s, F_T);
        }
        for (String s : new String[]{"ret", "nop", "halt"}) {
            FMT.put(s, F_NONE);
        }
    }

    // assembler state
    static final List<Line> lines = new ArrayList<>();
    static final Map<String, Long> labelVal = new HashMap<>();
    static final Map<String, Expr> constExpr = new HashMap<>();
    static final Map<String, Long> constMemo = new HashMap<>();
    static final List<Long> inputs = new ArrayList<>();
    static final List<DataRec> dataRecs = new ArrayList<>();
    static boolean pass2 = false;
    static long ninst = 0;

    // machine state
    static Ins[] P = new Ins[0];
    static int n = 0;
    static final int[] R = new int[8];
    static boolean fZ, fN, fC, fV;
    static final byte[] mem = new byte[MEM];
    static int handler = -1;          // -1 = no handler
    static int pc = 0, nextPc = 0;
    static int inPos = 0;
    static final StringBuilder out = new StringBuilder();
    static boolean lastNL = true;     // true unless last output was outc of a non-newline
    static int stopF, stopAt;

    // ------------------------------------------------------------------
    // Tokens and lexer
    // ------------------------------------------------------------------
    static final class Tok {
        final int type;
        final String s;
        final long num;

        Tok(int type, String s, long num) {
            this.type = type;
            this.s = s;
            this.num = num;
        }
    }

    static boolean isLetter(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    static int hexVal(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    static long escVal(char e) {
        switch (e) {
            case 'n': return 10;
            case 't': return 9;
            case 'r': return 13;
            case '0': return 0;
            default: return e;
        }
    }

    static List<Tok> lex(String line) {
        List<Tok> out = new ArrayList<>();
        int len = line.length();
        int i = 0;
        while (i < len) {
            char c = line.charAt(i);
            if (c == ';') break;                       // comment
            if (Character.isWhitespace(c)) {
                i++;
                continue;
            }
            // identifiers (also directives starting with '.')
            if (isLetter(c) || c == '_' || (c == '.' && i + 1 < len && isLetter(line.charAt(i + 1)))) {
                int j = i + 1;
                while (j < len && (isLetter(line.charAt(j)) || isDigit(line.charAt(j)) || line.charAt(j) == '_')) {
                    j++;
                }
                out.add(new Tok(T_ID, line.substring(i, j), 0));
                i = j;
                continue;
            }
            // numbers
            if (isDigit(c)) {
                long v;
                int j;
                if (c == '0' && i + 1 < len && (line.charAt(i + 1) == 'x' || line.charAt(i + 1) == 'X')) {
                    j = i + 2;
                    int st = j;
                    while (j < len && hexVal(line.charAt(j)) >= 0) j++;
                    v = (j > st) ? new BigInteger(line.substring(st, j), 16).longValue() : 0L;
                } else {
                    j = i;
                    while (j < len && isDigit(line.charAt(j))) j++;
                    v = new BigInteger(line.substring(i, j)).longValue();
                }
                out.add(new Tok(T_NUM, null, v));
                i = j;
                continue;
            }
            // character literal
            if (c == '\'') {
                int j = i + 1;
                long v = 0;
                if (j < len && line.charAt(j) == '\\' && j + 1 < len) {
                    v = escVal(line.charAt(j + 1));
                    j += 2;
                } else if (j < len) {
                    int cp = line.codePointAt(j);
                    v = cp;
                    j += Character.charCount(cp);
                }
                if (j < len && line.charAt(j) == '\'') j++;
                out.add(new Tok(T_NUM, null, v));
                i = j;
                continue;
            }
            // text literal
            if (c == '"') {
                StringBuilder sb = new StringBuilder();
                int j = i + 1;
                while (j < len && line.charAt(j) != '"') {
                    char ch = line.charAt(j);
                    if (ch == '\\' && j + 1 < len) {
                        char esc = line.charAt(j + 1);
                        if (esc == 'n') sb.append('\n');
                        else if (esc == '"') sb.append('"');
                        else if (esc == '\\') sb.append('\\');
                        else sb.append('\\').append(esc);
                        j += 2;
                    } else {
                        sb.append(ch);
                        j++;
                    }
                }
                if (j < len) j++;   // closing quote
                out.add(new Tok(T_STR, sb.toString(), 0));
                i = j;
                continue;
            }
            // two-character operators
            if ((c == '<' || c == '>') && i + 1 < len && line.charAt(i + 1) == c) {
                out.add(new Tok(T_OP, line.substring(i, i + 2), 0));
                i += 2;
                continue;
            }
            if ("+-*/%&^|~()[],:#".indexOf(c) >= 0) {
                out.add(new Tok(T_OP, String.valueOf(c), 0));
                i++;
                continue;
            }
            i++;   // unknown character: skip
        }
        return out;
    }

    // ------------------------------------------------------------------
    // Expressions
    // ------------------------------------------------------------------
    // kind: 0 number, 1 name, 2 unary, 3 binary
    static final class Expr {
        final int kind;
        final long val;
        final String name;
        final String op;
        final Expr a, b;

        Expr(int kind, long val, String name, String op, Expr a, Expr b) {
            this.kind = kind;
            this.val = val;
            this.name = name;
            this.op = op;
            this.a = a;
            this.b = b;
        }
    }

    static Expr numE(long v) {
        return new Expr(0, v, null, null, null, null);
    }

    static Expr nameE(String s) {
        return new Expr(1, 0, s, null, null, null);
    }

    static Expr unE(String op, Expr a) {
        return new Expr(2, 0, null, op, a, null);
    }

    static Expr binE(String op, Expr a, Expr b) {
        return new Expr(3, 0, null, op, a, b);
    }

    static long ev(Expr e, int depth) {
        switch (e.kind) {
            case 0:
                return e.val;
            case 1:
                return lookup(e.name, depth);
            case 2: {
                long a = ev(e.a, depth);
                return e.op.equals("neg") ? -a : ~a;
            }
            default: {
                long a = ev(e.a, depth);
                long b = ev(e.b, depth);
                switch (e.op) {
                    case "*": return a * b;
                    case "/": return b == 0 ? 0 : a / b;
                    case "%": return b == 0 ? 0 : a % b;
                    case "+": return a + b;
                    case "-": return a - b;
                    case "<<": return a << (b & 63);
                    case ">>": return a >> (b & 63);
                    case "&": return a & b;
                    case "^": return a ^ b;
                    case "|": return a | b;
                    default: return 0;
                }
            }
        }
    }

    static long lookup(String nm, int depth) {
        Long v = labelVal.get(nm);
        if (v != null) return v;
        Expr ce = constExpr.get(nm);
        if (ce == null || depth > 200) return 0;
        if (pass2) {
            Long m = constMemo.get(nm);
            if (m != null) return m;
            long x = ev(ce, depth + 1);
            constMemo.put(nm, x);
            return x;
        }
        return ev(ce, depth + 1);
    }

    // ------------------------------------------------------------------
    // Parser
    // ------------------------------------------------------------------
    static int regIdx(String s) {
        String l = s.toLowerCase(Locale.ROOT);
        if (l.equals("sp")) return 7;
        if (l.length() == 2 && l.charAt(0) == 'r' && l.charAt(1) >= '0' && l.charAt(1) <= '7') {
            return l.charAt(1) - '0';
        }
        return -1;
    }

    static final class Parser {
        final List<Tok> t;
        int p = 0;

        Parser(List<Tok> t) {
            this.t = t;
        }

        Tok cur() {
            return p < t.size() ? t.get(p) : null;
        }

        boolean at(String s) {
            Tok k = cur();
            return k != null && k.type == T_OP && k.s.equals(s);
        }

        boolean colonNext() {
            if (p + 1 >= t.size()) return false;
            Tok k = t.get(p + 1);
            return k.type == T_OP && k.s.equals(":");
        }

        void expect(String s) {
            if (at(s)) p++;
        }

        Expr expr() {
            return orE();
        }

        Expr orE() {
            Expr a = xorE();
            while (at("|")) {
                p++;
                a = binE("|", a, xorE());
            }
            return a;
        }

        Expr xorE() {
            Expr a = andE();
            while (at("^")) {
                p++;
                a = binE("^", a, andE());
            }
            return a;
        }

        Expr andE() {
            Expr a = shiftE();
            while (at("&")) {
                p++;
                a = binE("&", a, shiftE());
            }
            return a;
        }

        Expr shiftE() {
            Expr a = addE();
            while (at("<<") || at(">>")) {
                String o = cur().s;
                p++;
                a = binE(o, a, addE());
            }
            return a;
        }

        Expr addE() {
            Expr a = mulE();
            while (at("+") || at("-")) {
                String o = cur().s;
                p++;
                a = binE(o, a, mulE());
            }
            return a;
        }

        Expr mulE() {
            Expr a = unaryE();
            while (at("*") || at("/") || at("%")) {
                String o = cur().s;
                p++;
                a = binE(o, a, unaryE());
            }
            return a;
        }

        Expr unaryE() {
            if (at("-")) {
                p++;
                return unE("neg", unaryE());
            }
            if (at("~")) {
                p++;
                return unE("not", unaryE());
            }
            if (at("+")) {
                p++;
                return unaryE();
            }
            return primary();
        }

        Expr primary() {
            Tok k = cur();
            if (k == null) return numE(0);
            if (k.type == T_NUM) {
                p++;
                return numE(k.num);
            }
            if (k.type == T_ID) {
                p++;
                return nameE(k.s);
            }
            if (at("(")) {
                p++;
                Expr e = expr();
                expect(")");
                return e;
            }
            p++;
            return numE(0);
        }

        boolean curIsReg() {
            Tok k = cur();
            return k != null && k.type == T_ID && regIdx(k.s) >= 0;
        }

        int reg() {
            Tok k = cur();
            if (k == null || k.type != T_ID) return 0;
            p++;
            int r = regIdx(k.s);
            return r < 0 ? 0 : r;
        }

        // s: register or #e
        void src(Line L) {
            if (at("#")) {
                p++;
                L.immE = expr();
            } else if (curIsReg()) {
                L.s = reg();
            } else {
                L.immE = expr();
            }
        }

        // m: [r], [r + e], [r - e], [e]
        void mem(Line L) {
            expect("[");
            if (curIsReg()) {
                L.mBase = reg();
                if (at("+")) {
                    p++;
                    L.offE = expr();
                } else if (at("-")) {
                    p++;
                    L.offE = unE("neg", expr());
                } else {
                    L.offE = numE(0);
                }
            } else {
                L.mBase = -1;
                L.offE = expr();
            }
            expect("]");
        }
    }

    static void exprList(Parser ps, List<Expr> into) {
        into.add(ps.expr());
        while (ps.at(",")) {
            ps.p++;
            into.add(ps.expr());
        }
    }

    // ------------------------------------------------------------------
    // Lines
    // ------------------------------------------------------------------
    static final class Line {
        final List<String> labels = new ArrayList<>();
        int kind = K_NONE;
        String dir;                 // lowercase directive name
        final List<Expr> exprs = new ArrayList<>();
        String cname;               // constant name
        byte[] text;                // .text bytes
        String op;                  // instruction mnemonic (lowercase)
        int d = -1, s = -1, mBase = -1;
        Expr immE, offE;
    }

    static Line parseLine(List<Tok> toks) {
        Line L = new Line();
        Parser ps = new Parser(toks);
        while (ps.cur() != null && ps.cur().type == T_ID && ps.colonNext()) {
            L.labels.add(ps.cur().s);
            ps.p += 2;
        }
        Tok k = ps.cur();
        if (k == null || k.type != T_ID) return L;
        ps.p++;
        if (k.s.startsWith(".")) {
            String dn = k.s.toLowerCase(Locale.ROOT);
            switch (dn) {
                case ".word":
                case ".byte":
                    L.kind = K_DIR;
                    L.dir = dn;
                    exprList(ps, L.exprs);
                    break;
                case ".text": {
                    L.kind = K_DIR;
                    L.dir = dn;
                    Tok sk = ps.cur();
                    if (sk != null && sk.type == T_STR) {
                        L.text = sk.s.getBytes(StandardCharsets.UTF_8);
                        ps.p++;
                    } else {
                        L.text = new byte[0];
                    }
                    break;
                }
                case ".space":
                case ".org":
                    L.kind = K_DIR;
                    L.dir = dn;
                    L.exprs.add(ps.expr());
                    break;
                case ".const": {
                    L.kind = K_CONST;
                    Tok nk = ps.cur();
                    if (nk != null && nk.type == T_ID) {
                        L.cname = nk.s;
                        ps.p++;
                    }
                    ps.expect(",");
                    L.exprs.add(ps.expr());
                    break;
                }
                case ".input":
                    L.kind = K_INPUT;
                    exprList(ps, L.exprs);
                    break;
                default:
                    break;
            }
        } else {
            String op = k.s.toLowerCase(Locale.ROOT);
            L.kind = K_INS;
            L.op = op;
            int fmt = FMT.getOrDefault(op, F_NONE);
            switch (fmt) {
                case F_DS:
                    L.d = ps.reg();
                    ps.expect(",");
                    ps.src(L);
                    break;
                case F_D:
                    L.d = ps.reg();
                    break;
                case F_DM:
                    L.d = ps.reg();
                    ps.expect(",");
                    ps.mem(L);
                    break;
                case F_S:
                    ps.src(L);
                    break;
                case F_T:
                    L.immE = ps.expr();
                    break;
                default:
                    break;
            }
        }
        return L;
    }

    // ------------------------------------------------------------------
    // Pass 1: layout, labels, constants, input list
    // ------------------------------------------------------------------
    static final class DataRec {
        final long addr;
        final long len;
        final Line line;

        DataRec(long addr, long len, Line line) {
            this.addr = addr;
            this.len = len;
            this.line = line;
        }
    }

    static void pass1() {
        long addr = 0;
        long icount = 0;
        List<String> pending = new ArrayList<>();
        for (Line L : lines) {
            pending.addAll(L.labels);
            switch (L.kind) {
                case K_INPUT:
                    for (Expr e : L.exprs) inputs.add(ev(e, 0));
                    break;
                case K_CONST:
                    for (String nm : pending) labelVal.put(nm, addr);
                    pending.clear();
                    if (L.cname != null && !L.exprs.isEmpty()) {
                        constExpr.put(L.cname, L.exprs.get(0));
                    }
                    break;
                case K_DIR:
                    for (String nm : pending) labelVal.put(nm, addr);
                    pending.clear();
                    if (L.dir.equals(".word")) {
                        long len = 4L * L.exprs.size();
                        dataRecs.add(new DataRec(addr, len, L));
                        addr += len;
                    } else if (L.dir.equals(".byte")) {
                        long len = L.exprs.size();
                        dataRecs.add(new DataRec(addr, len, L));
                        addr += len;
                    } else if (L.dir.equals(".text")) {
                        long len = L.text.length;
                        dataRecs.add(new DataRec(addr, len, L));
                        addr += len;
                    } else if (L.dir.equals(".space")) {
                        long len = ev(L.exprs.get(0), 0);
                        if (len < 0) len = 0;
                        dataRecs.add(new DataRec(addr, len, L));
                        addr += len;
                    } else if (L.dir.equals(".org")) {
                        addr = ev(L.exprs.get(0), 0);
                    }
                    break;
                case K_INS:
                    for (String nm : pending) labelVal.put(nm, icount);
                    pending.clear();
                    icount++;
                    break;
                default:
                    break;
            }
        }
        for (String nm : pending) labelVal.put(nm, icount);
        pending.clear();
        ninst = icount;
    }

    // ------------------------------------------------------------------
    // Pass 2: write data, build instructions
    // ------------------------------------------------------------------
    static void putByte(long a, int v) {
        if (a >= 0 && a < MEM) mem[(int) a] = (byte) v;
    }

    static void writeData() {
        for (DataRec rec : dataRecs) {
            Line L = rec.line;
            if (L.dir.equals(".word")) {
                for (int k = 0; k < L.exprs.size(); k++) {
                    int v = (int) ev(L.exprs.get(k), 0);
                    for (int b = 0; b < 4; b++) {
                        putByte(rec.addr + 4L * k + b, (v >>> (8 * b)) & 0xff);
                    }
                }
            } else if (L.dir.equals(".byte")) {
                for (int k = 0; k < L.exprs.size(); k++) {
                    int v = (int) ev(L.exprs.get(k), 0);
                    putByte(rec.addr + k, v & 0xff);
                }
            } else if (L.dir.equals(".text")) {
                for (int k = 0; k < L.text.length; k++) {
                    putByte(rec.addr + k, L.text[k] & 0xff);
                }
            } else if (L.dir.equals(".space")) {
                for (long k = 0; k < rec.len; k++) {
                    long a = rec.addr + k;
                    if (a >= MEM) break;
                    putByte(a, 0);
                }
            }
        }
    }

    static final class Ins {
        String op;
        int d = -1, s = -1, mBase = -1, imm = 0, mOff = 0;
    }

    static Ins[] buildProgram() {
        List<Ins> prog = new ArrayList<>();
        for (Line L : lines) {
            if (L.kind != K_INS) continue;
            Ins I = new Ins();
            I.op = L.op;
            I.d = L.d;
            I.s = L.s;
            I.mBase = L.mBase;
            I.imm = (L.immE == null) ? 0 : (int) ev(L.immE, 0);
            I.mOff = (L.offE == null) ? 0 : (int) ev(L.offE, 0);
            prog.add(I);
        }
        return prog.toArray(new Ins[0]);
    }

    // ------------------------------------------------------------------
    // Machine
    // ------------------------------------------------------------------
    static int srcVal(Ins I) {
        return I.s >= 0 ? R[I.s] : I.imm;
    }

    static int ea(Ins I) {
        return I.mBase >= 0 ? R[I.mBase] + I.mOff : I.mOff;
    }

    static void setZN(int v) {
        fZ = (v == 0);
        fN = (v < 0);
    }

    // a + b + cin with flags Z N C V
    static int addF(int a, int b, int cin) {
        int res = a + b + cin;
        long ua = a & M32, ub = b & M32;
        fC = ua + ub + cin > M32;
        fV = (long) res != (long) a + b + cin;
        setZN(res);
        return res;
    }

    // a - b - cin with flags Z N C V (C = borrow)
    static int subF(int a, int b, int cin) {
        int res = a - b - cin;
        long ua = a & M32, ub = b & M32;
        fC = ua < ub + cin;
        fV = (long) res != (long) a - b - cin;
        setZN(res);
        return res;
    }

    static boolean validTarget(int t) {
        return Integer.toUnsignedLong(t) < n;
    }

    static boolean inMem(int a, int size) {
        return Integer.toUnsignedLong(a) + size <= MEM;
    }

    static int ld32(int a) {
        return (mem[a] & 0xff)
                | ((mem[a + 1] & 0xff) << 8)
                | ((mem[a + 2] & 0xff) << 16)
                | ((mem[a + 3] & 0xff) << 24);
    }

    static void st32(int a, int v) {
        for (int k = 0; k < 4; k++) {
            mem[a + k] = (byte) (v >>> (8 * k));
        }
    }

    static int jumpIf(Ins I, boolean cond) {
        if (!cond) return 0;
        if (!validTarget(I.imm)) return 4;
        nextPc = I.imm;
        return 0;
    }

    // Executes one instruction at pc. Returns 0 on success (nextPc set),
    // HALTED for halt, or a fault number (state unchanged).
    static int exec(Ins I) {
        int d = I.d;
        switch (I.op) {
            case "mov": {
                int v = srcVal(I);
                R[d] = v;
                setZN(v);
                return 0;
            }
            case "add": {
                R[d] = addF(R[d], srcVal(I), 0);
                return 0;
            }
            case "adc": {
                R[d] = addF(R[d], srcVal(I), fC ? 1 : 0);
                return 0;
            }
            case "sub": {
                R[d] = subF(R[d], srcVal(I), 0);
                return 0;
            }
            case "sbc": {
                R[d] = subF(R[d], srcVal(I), fC ? 1 : 0);
                return 0;
            }
            case "cmp": {
                subF(R[d], srcVal(I), 0);
                return 0;
            }
            case "mul": {
                int v = R[d] * srcVal(I);
                R[d] = v;
                setZN(v);
                return 0;
            }
            case "mulh": {
                int v = (int) (((long) R[d] * (long) srcVal(I)) >> 32);
                R[d] = v;
                setZN(v);
                return 0;
            }
            case "div": {
                int a = R[d];
                int b = srcVal(I);
                if (b == 0) return 1;
                if (a == Integer.MIN_VALUE && b == -1) return 2;
                int v = a / b;
                R[d] = v;
                setZN(v);
                return 0;
            }
            case "rem": {
                int a = R[d];
                int b = srcVal(I);
                if (b == 0) return 1;
                if (a == Integer.MIN_VALUE && b == -1) return 2;
                int v = a % b;
                R[d] = v;
                setZN(v);
                return 0;
            }
            case "udiv": {
                int a = R[d];
                int b = srcVal(I);
                if (b == 0) return 1;
                int v = Integer.divideUnsigned(a, b);
                R[d] = v;
                setZN(v);
                return 0;
            }
            case "urem": {
                int a = R[d];
                int b = srcVal(I);
                if (b == 0) return 1;
                int v = Integer.remainderUnsigned(a, b);
                R[d] = v;
                setZN(v);
                return 0;
            }
            case "and": {
                int v = R[d] & srcVal(I);
                R[d] = v;
                setZN(v);
                return 0;
            }
            case "or": {
                int v = R[d] | srcVal(I);
                R[d] = v;
                setZN(v);
                return 0;
            }
            case "xor": {
                int v = R[d] ^ srcVal(I);
                R[d] = v;
                setZN(v);
                return 0;
            }
            case "not": {
                int v = ~R[d];
                R[d] = v;
                setZN(v);
                return 0;
            }
            case "neg": {
                R[d] = subF(0, R[d], 0);
                return 0;
            }
            case "shl":
            case "shr":
            case "sar":
            case "ror": {
                int k = srcVal(I) & 31;
                int a = R[d];
                int v = a;
                if (k != 0) {
                    if (I.op.equals("shl")) {
                        v = a << k;
                        fC = ((a >>> (32 - k)) & 1) != 0;
                    } else if (I.op.equals("shr")) {
                        v = a >>> k;
                        fC = ((a >>> (k - 1)) & 1) != 0;
                    } else if (I.op.equals("sar")) {
                        v = a >> k;
                        fC = ((a >> (k - 1)) & 1) != 0;
                    } else {
                        v = Integer.rotateRight(a, k);
                        fC = ((a >>> (k - 1)) & 1) != 0;
                    }
                }
                R[d] = v;
                setZN(v);
                return 0;
            }
            case "tst": {
                int v = R[d] & srcVal(I);
                setZN(v);
                return 0;
            }
            case "ld": {
                int a = ea(I);
                if (!inMem(a, 4)) return 3;
                R[d] = ld32(a);
                return 0;
            }
            case "ldb": {
                int a = ea(I);
                if (!inMem(a, 1)) return 3;
                R[d] = mem[a] & 0xff;
                return 0;
            }
            case "ldbs": {
                int a = ea(I);
                if (!inMem(a, 1)) return 3;
                R[d] = mem[a];
                return 0;
            }
            case "st": {
                int a = ea(I);
                if (!inMem(a, 4)) return 3;
                st32(a, R[d]);
                return 0;
            }
            case "stb": {
                int a = ea(I);
                if (!inMem(a, 1)) return 3;
                mem[a] = (byte) R[d];
                return 0;
            }
            case "lea": {
                R[d] = ea(I);
                return 0;
            }
            case "push": {
                int v = srcVal(I);
                int a = R[7] - 4;
                if (!inMem(a, 4)) return 3;
                st32(a, v);
                R[7] = a;
                return 0;
            }
            case "pop": {
                int a = R[7];
                if (!inMem(a, 4)) return 3;
                int v = ld32(a);
                R[7] = a + 4;
                R[d] = v;
                return 0;
            }
            case "jmp":
                return jumpIf(I, true);
            case "jz":
                return jumpIf(I, fZ);
            case "jnz":
                return jumpIf(I, !fZ);
            case "jc":
            case "jb":
                return jumpIf(I, fC);
            case "jnc":
            case "jae":
                return jumpIf(I, !fC);
            case "jn":
                return jumpIf(I, fN);
            case "jnn":
                return jumpIf(I, !fN);
            case "jv":
                return jumpIf(I, fV);
            case "jnv":
                return jumpIf(I, !fV);
            case "jlt":
                return jumpIf(I, fN != fV);
            case "jge":
                return jumpIf(I, fN == fV);
            case "jgt":
                return jumpIf(I, !fZ && fN == fV);
            case "jle":
                return jumpIf(I, fZ || fN != fV);
            case "ja":
                return jumpIf(I, !fC && !fZ);
            case "jbe":
                return jumpIf(I, fC || fZ);
            case "call": {
                if (!validTarget(I.imm)) return 4;
                int a = R[7] - 4;
                if (!inMem(a, 4)) return 3;
                st32(a, pc + 1);
                R[7] = a;
                nextPc = I.imm;
                return 0;
            }
            case "ret": {
                int a = R[7];
                if (!inMem(a, 4)) return 3;
                int t = ld32(a);
                if (!validTarget(t)) return 4;
                R[7] = a + 4;
                nextPc = t;
                return 0;
            }
            case "callr": {
                int t = R[d];
                if (!validTarget(t)) return 4;
                int a = R[7] - 4;
                if (!inMem(a, 4)) return 3;
                st32(a, pc + 1);
                R[7] = a;
                nextPc = t;
                return 0;
            }
            case "jmpr": {
                int t = R[d];
                if (!validTarget(t)) return 4;
                nextPc = t;
                return 0;
            }
            case "trap": {
                handler = I.imm;
                return 0;
            }
            case "out": {
                out.append(R[d]).append('\n');
                lastNL = true;
                return 0;
            }
            case "outu": {
                out.append(Integer.toUnsignedString(R[d])).append('\n');
                lastNL = true;
                return 0;
            }
            case "outx": {
                String h = Integer.toHexString(R[d]);
                for (int k = h.length(); k < 8; k++) out.append('0');
                out.append(h).append('\n');
                lastNL = true;
                return 0;
            }
            case "outc": {
                long u = R[d] & M32;
                if (u > 0x10FFFFL || (u >= 0xD800L && u <= 0xDFFFL)) return 5;
                out.appendCodePoint((int) u);
                lastNL = (u == 10);
                return 0;
            }
            case "in": {
                if (inPos < inputs.size()) {
                    long v = inputs.get(inPos++);
                    R[d] = (int) v;
                    fC = false;
                } else {
                    R[d] = 0;
                    fC = true;
                }
                return 0;
            }
            case "nop":
                return 0;
            case "halt":
                return HALTED;
            default:
                return 0;
        }
    }

    // Raise fault f at instruction 'at'. Returns true if execution continues
    // at a handler; false if the program stops (stopF/stopAt set).
    static boolean raise(int f, int at) {
        if (handler != -1) {
            int h = handler;
            handler = -1;
            if (validTarget(h)) {
                R[0] = f;
                R[1] = at;
                pc = h;
                return true;
            }
            stopF = 4;
            stopAt = at;
            return false;
        }
        stopF = f;
        stopAt = at;
        return false;
    }

    static String run() {
        long steps = 0;
        int last = -1;
        while (true) {
            if (steps >= LIMIT) return "LIMIT";
            if (pc < 0 || pc >= n) {
                // running past the end: fault 4, not an instruction, no step
                if (!raise(4, last)) return "FAULT " + stopF + " at " + stopAt;
                continue;
            }
            steps++;
            Ins I = P[pc];
            nextPc = pc + 1;
            int f = exec(I);
            last = pc;
            if (f == HALTED) return "HALT";
            if (f == 0) {
                pc = nextPc;
            } else if (!raise(f, pc)) {
                return "FAULT " + stopF + " at " + stopAt;
            }
        }
    }

    // ------------------------------------------------------------------
    // Main
    // ------------------------------------------------------------------
    public static void main(String[] args) throws IOException {
        byte[] data = System.in.readAllBytes();
        String text = new String(data, StandardCharsets.UTF_8);
        for (String raw : text.split("\n", -1)) {
            lines.add(parseLine(lex(raw)));
        }

        pass1();

        pass2 = true;
        writeData();
        P = buildProgram();
        n = P.length;

        R[7] = MEM;   // sp starts at 4096
        String status = run();

        if (!lastNL) out.append('\n');
        out.append(status).append('\n');
        for (int i = 0; i < 8; i++) {
            if (i > 0) out.append(' ');
            out.append('r').append(i).append('=').append(R[i]);
        }
        out.append('\n');
        out.append("flags=");
        out.append(fZ ? 'Z' : '-');
        out.append(fN ? 'N' : '-');
        out.append(fC ? 'C' : '-');
        out.append(fV ? 'V' : '-');
        out.append('\n');

        byte[] bytes = out.toString().getBytes(StandardCharsets.UTF_8);
        System.out.write(bytes, 0, bytes.length);
        System.out.flush();
    }
}
