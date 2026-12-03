import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

public class Main {
    static final int COLS = 702;
    static final int ROWS = 999;

    enum Err {
        VALUE("#VALUE!"), NUM("#NUM!"), DIV("#DIV/0!"), SYNTAX("#SYNTAX!"), CYCLE("#CYCLE!");
        final String text;
        Err(String t) { text = t; }
    }

    static final Object EMPTY = new Object();

    // ---------------- sheet ----------------
    static final class Cell {
        Node formula;      // null for constants
        Object value;
        int gen;
        int index, low;
        boolean onStack, selfLoop;
    }

    static final Cell[] grid = new Cell[COLS * ROWS];
    static int[] keys = new int[4096];
    static int size = 0;

    static int generation = 1;
    static int counter = 0;
    static Cell current = null;
    static Cell[] stack = new Cell[4096];
    static int top = 0;

    static Object read(Cell t) {
        if (t.formula == null) return t.value;
        if (t.gen != generation) {
            visit(t);
            if (t.onStack) {
                if (current != null && t.low < current.low) current.low = t.low;
                return Err.CYCLE;
            }
            return t.value;
        }
        if (t.onStack) {
            if (t.index < current.low) current.low = t.index;
            if (t == current) current.selfLoop = true;
            return Err.CYCLE;
        }
        return t.value;
    }

    static void visit(Cell c) {
        c.gen = generation;
        c.index = c.low = counter++;
        c.onStack = true;
        c.selfLoop = false;
        if (top == stack.length) stack = Arrays.copyOf(stack, top * 2);
        stack[top++] = c;
        Cell prev = current;
        current = c;
        Object v = c.formula.eval();
        current = prev;
        if (c.low == c.index) {
            if (stack[top - 1] != c || c.selfLoop) {
                while (true) {
                    Cell x = stack[--top];
                    x.onStack = false;
                    x.value = Err.CYCLE;
                    if (x == c) break;
                }
            } else {
                top--;
                c.onStack = false;
                c.value = v == EMPTY ? (Object) 0L : v;
            }
        }
    }

    static int lowerBound(int from, int key) {
        int r = Arrays.binarySearch(keys, from, size, key);
        return r >= 0 ? r : -r - 1;
    }

    // ---------------- conversions ----------------
    static boolean isWholeNumber(String s) {
        int n = s.length();
        int i = 0;
        if (n > 0 && s.charAt(0) == '-') i = 1;
        if (i >= n) return false;
        for (; i < n; i++) {
            char ch = s.charAt(i);
            if (ch < '0' || ch > '9') return false;
        }
        return true;
    }

    static Object parseWhole(String s) {
        try {
            return Long.parseLong(s);
        } catch (NumberFormatException e) {
            return Err.NUM;
        }
    }

    static Object toNum(Object v) {
        if (v instanceof Long) return v;
        if (v == EMPTY) return 0L;
        if (v instanceof Boolean b) return b ? 1L : 0L;
        if (v instanceof String s) {
            if (isWholeNumber(s)) return parseWhole(s);
            return Err.VALUE;
        }
        return v;
    }

    static Object toBool(Object v) {
        if (v instanceof Boolean) return v;
        if (v instanceof Long l) return l != 0;
        if (v == EMPTY) return Boolean.FALSE;
        if (v instanceof String) return Err.VALUE;
        return v;
    }

    static String toText(Object v) {
        if (v instanceof String s) return s;
        if (v instanceof Long l) return Long.toString(l);
        if (v instanceof Boolean b) return b ? "TRUE" : "FALSE";
        if (v instanceof Err e) return e.text;
        return "";
    }

    static int compareText(String a, String b) {
        int i = 0, j = 0;
        while (i < a.length() && j < b.length()) {
            int x = a.codePointAt(i), y = b.codePointAt(j);
            if (x != y) return x < y ? -1 : 1;
            i += Character.charCount(x);
            j += Character.charCount(y);
        }
        if (i < a.length()) return 1;
        if (j < b.length()) return -1;
        return 0;
    }

    static Object defaultFor(Object other) {
        if (other instanceof Long) return 0L;
        if (other instanceof String) return "";
        return Boolean.FALSE;
    }

    static int rank(Object v) {
        if (v instanceof Long) return 0;
        if (v instanceof String) return 1;
        return 2;
    }

    static int compare(Object a, Object b) {
        if (a == EMPTY && b == EMPTY) return 0;
        if (a == EMPTY) a = defaultFor(b);
        if (b == EMPTY) b = defaultFor(a);
        int ra = rank(a), rb = rank(b);
        if (ra != rb) return Integer.compare(ra, rb);
        if (ra == 0) return Long.compare((Long) a, (Long) b);
        if (ra == 1) return compareText((String) a, (String) b);
        return Boolean.compare((Boolean) a, (Boolean) b);
    }

    // ---------------- AST ----------------
    static abstract class Node {
        abstract Object eval();
    }

    static final class Lit extends Node {
        final Object v;
        Lit(Object v) { this.v = v; }
        Object eval() { return v; }
    }

    static final class Ref extends Node {
        final int key;
        Ref(int key) { this.key = key; }
        Object eval() {
            Cell c = grid[key];
            if (c == null) return EMPTY;
            return read(c);
        }
    }

    static final class Paren extends Node {
        final Node inner;
        Paren(Node inner) { this.inner = inner; }
        Object eval() { return inner.eval(); }
    }

    static final class RangeNode extends Node {
        final int r1, r2, c1, c2;
        RangeNode(int a, int b) {
            r1 = Math.min(a / COLS, b / COLS);
            r2 = Math.max(a / COLS, b / COLS);
            c1 = Math.min(a % COLS, b % COLS);
            c2 = Math.max(a % COLS, b % COLS);
        }
        Object eval() { return Err.SYNTAX; }
    }

    static final class Unary extends Node {
        final boolean neg;
        final Node a;
        Unary(boolean neg, Node a) { this.neg = neg; this.a = a; }
        Object eval() {
            Object v = a.eval();
            if (v instanceof Err) return v;
            v = toNum(v);
            if (v instanceof Err || !neg) return v;
            long x = (Long) v;
            if (x == Long.MIN_VALUE) return Err.NUM;
            return -x;
        }
    }

    static final int EQ = 0, NE = 1, LT = 2, LE = 3, GT = 4, GE = 5, CAT = 6, ADD = 7, SUB = 8, MUL = 9, DIV = 10, MOD = 11, POW = 12;

    static final class Binary extends Node {
        final int op;
        final Node l, r;
        Binary(int op, Node l, Node r) { this.op = op; this.l = l; this.r = r; }
        Object eval() {
            Object a = l.eval();
            Object b = r.eval();
            return apply(op, a, b);
        }
    }

    static Object apply(int op, Object a, Object b) {
        if (a instanceof Err) return a;
        if (b instanceof Err) return b;
        switch (op) {
            case EQ: return compare(a, b) == 0;
            case NE: return compare(a, b) != 0;
            case LT: return compare(a, b) < 0;
            case LE: return compare(a, b) <= 0;
            case GT: return compare(a, b) > 0;
            case GE: return compare(a, b) >= 0;
            case CAT: {
                String x = toText(a), y = toText(b);
                return x.concat(y);
            }
            default:
        }
        Object na = toNum(a);
        if (na instanceof Err) return na;
        Object nb = toNum(b);
        if (nb instanceof Err) return nb;
        long x = (Long) na, y = (Long) nb;
        switch (op) {
            case ADD: {
                long s = x + y;
                if (((x ^ s) & (y ^ s)) < 0) return Err.NUM;
                return s;
            }
            case SUB: {
                long s = x - y;
                if (((x ^ y) & (x ^ s)) < 0) return Err.NUM;
                return s;
            }
            case MUL: {
                long hi = Math.multiplyHigh(x, y);
                long lo = x * y;
                if (hi != (lo >> 63)) return Err.NUM;
                return lo;
            }
            case DIV:
                if (y == 0) return Err.DIV;
                if (x == Long.MIN_VALUE && y == -1) return Err.NUM;
                return Math.floorDiv(x, y);
            case MOD:
                if (y == 0) return Err.DIV;
                if (y == -1) return 0L;
                return Math.floorMod(x, y);
            default:
                return power(x, y);
        }
    }

    static Object power(long b, long e) {
        if (e < 0) return Err.NUM;
        if (e == 0) return 1L;
        if (b == 0) return 0L;
        if (b == 1) return 1L;
        if (b == -1) return (e & 1) == 0 ? 1L : -1L;
        if (e > 64) return Err.NUM;
        long res = 1;
        for (int i = 0; i < e; i++) {
            long hi = Math.multiplyHigh(res, b);
            long lo = res * b;
            if (hi != (lo >> 63)) return Err.NUM;
            res = lo;
        }
        return res;
    }

    static final String[] NAMES = {"SUM", "MIN", "MAX", "COUNT", "IF", "IFERROR", "AND", "OR", "NOT", "ABS", "LEN", "UPPER", "MID", "TEXTJOIN"};
    static final int F_SUM = 0, F_MIN = 1, F_MAX = 2, F_COUNT = 3, F_IF = 4, F_IFERROR = 5, F_AND = 6, F_OR = 7,
            F_NOT = 8, F_ABS = 9, F_LEN = 10, F_UPPER = 11, F_MID = 12, F_TEXTJOIN = 13;

    static final class Acc {
        long lo, hi, count;
        long min = Long.MAX_VALUE, max = Long.MIN_VALUE;
        Object error, convError;

        void add(long v) {
            long n = lo + v;
            hi += (v >> 63) + (Long.compareUnsigned(n, lo) < 0 ? 1 : 0);
            lo = n;
            count++;
            if (v < min) min = v;
            if (v > max) max = v;
        }

        void referenced(Object v) {
            if (v instanceof Long l) add(l);
            else if (v instanceof Err && error == null) error = v;
        }
    }

    static final class Joiner {
        final String sep;
        final StringBuilder sb = new StringBuilder();
        boolean any = false;
        Object error;
        Joiner(String sep) { this.sep = sep; }
        void add(Object v) {
            if (v instanceof Err) {
                if (error == null) error = v;
                return;
            }
            if (v == EMPTY || error != null) return;
            if (any) sb.append(sep);
            sb.append(toText(v));
            any = true;
        }
    }

    static final class Call extends Node {
        final int fn;
        final Node[] args;
        Call(int fn, Node[] args) { this.fn = fn; this.args = args; }

        Object eval() {
            switch (fn) {
                case F_SUM:
                case F_MIN:
                case F_MAX:
                case F_COUNT:
                    return aggregate();
                case F_IF: {
                    Object c = args[0].eval();
                    if (c instanceof Err) return c;
                    c = toBool(c);
                    if (c instanceof Err) return c;
                    if ((Boolean) c) return args[1].eval();
                    if (args.length > 2) return args[2].eval();
                    return Boolean.FALSE;
                }
                case F_IFERROR: {
                    Object x = args[0].eval();
                    if (x instanceof Err) return args[1].eval();
                    return x;
                }
                case F_AND:
                case F_OR: {
                    boolean isOr = fn == F_OR;
                    for (Node a : args) {
                        Object v = a.eval();
                        if (v instanceof Err) return v;
                        v = toBool(v);
                        if (v instanceof Err) return v;
                        if ((Boolean) v == isOr) return isOr;
                    }
                    return !isOr;
                }
                case F_NOT: {
                    Object v = args[0].eval();
                    if (v instanceof Err) return v;
                    v = toBool(v);
                    if (v instanceof Err) return v;
                    return !(Boolean) v;
                }
                case F_ABS: {
                    Object v = args[0].eval();
                    if (v instanceof Err) return v;
                    v = toNum(v);
                    if (v instanceof Err) return v;
                    long x = (Long) v;
                    if (x == Long.MIN_VALUE) return Err.NUM;
                    return Math.abs(x);
                }
                case F_LEN: {
                    Object v = args[0].eval();
                    if (v instanceof Err) return v;
                    String s = toText(v);
                    return (long) s.codePointCount(0, s.length());
                }
                case F_UPPER: {
                    Object v = args[0].eval();
                    if (v instanceof Err) return v;
                    char[] cs = toText(v).toCharArray();
                    for (int i = 0; i < cs.length; i++) {
                        if (cs[i] >= 'a' && cs[i] <= 'z') cs[i] -= 32;
                    }
                    return new String(cs);
                }
                case F_MID: {
                    Object t = args[0].eval();
                    Object s = args[1].eval();
                    Object n = args[2].eval();
                    return mid(t, s, n);
                }
                default:
                    return textJoin();
            }
        }

        Object aggregate() {
            Acc acc = new Acc();
            for (Node a : args) {
                if (a instanceof RangeNode g) {
                    int idx = lowerBound(0, g.r1 * COLS + g.c1);
                    while (idx < size) {
                        int k = keys[idx];
                        int r = k / COLS, c = k - r * COLS;
                        if (r > g.r2) break;
                        if (c < g.c1) {
                            idx = lowerBound(idx + 1, r * COLS + g.c1);
                        } else if (c > g.c2) {
                            idx = lowerBound(idx + 1, (r + 1) * COLS + g.c1);
                        } else {
                            acc.referenced(read(grid[k]));
                            idx++;
                        }
                    }
                } else if (a instanceof Ref) {
                    acc.referenced(a.eval());
                } else {
                    Object v = a.eval();
                    if (v instanceof Err) {
                        if (acc.error == null) acc.error = v;
                    } else {
                        v = toNum(v);
                        if (v instanceof Long l) acc.add(l);
                        else if (acc.convError == null) acc.convError = v;
                    }
                }
            }
            if (fn == F_COUNT) return acc.count;
            if (acc.error != null) return acc.error;
            if (acc.convError != null) return acc.convError;
            if (fn == F_SUM) {
                if (acc.hi != (acc.lo >> 63)) return Err.NUM;
                return acc.lo;
            }
            if (acc.count == 0) return 0L;
            return fn == F_MIN ? acc.min : acc.max;
        }

        Object textJoin() {
            Object sv = args[0].eval();
            Joiner j = new Joiner(sv instanceof Err ? "" : toText(sv));
            if (sv instanceof Err) j.error = sv;
            for (int i = 1; i < args.length; i++) {
                Node a = args[i];
                if (a instanceof RangeNode g) {
                    int idx = lowerBound(0, g.r1 * COLS + g.c1);
                    while (idx < size) {
                        int k = keys[idx];
                        int r = k / COLS, c = k - r * COLS;
                        if (r > g.r2) break;
                        if (c < g.c1) {
                            idx = lowerBound(idx + 1, r * COLS + g.c1);
                        } else if (c > g.c2) {
                            idx = lowerBound(idx + 1, (r + 1) * COLS + g.c1);
                        } else {
                            j.add(read(grid[k]));
                            idx++;
                        }
                    }
                } else {
                    j.add(a.eval());
                }
            }
            if (j.error != null) return j.error;
            return j.sb.toString();
        }
    }

    static Object mid(Object t, Object s, Object n) {
        if (t instanceof Err) return t;
        if (s instanceof Err) return s;
        if (n instanceof Err) return n;
        String text = toText(t);
        Object sn = toNum(s);
        if (sn instanceof Err) return sn;
        Object nn = toNum(n);
        if (nn instanceof Err) return nn;
        long start = (Long) sn, cnt = (Long) nn;
        if (start < 1 || cnt < 0) return Err.VALUE;
        int len = text.codePointCount(0, text.length());
        if (start > len) return "";
        int skip = (int) (start - 1);
        int take = (int) Math.min(cnt, (long) (len - skip));
        int from = text.offsetByCodePoints(0, skip);
        int to = text.offsetByCodePoints(from, take);
        return text.substring(from, to);
    }

    // ---------------- parser ----------------
    static final class SyntaxError extends RuntimeException {
        SyntaxError() { super(null, null, false, false); }
    }

    static final int T_NUM = 0, T_STR = 1, T_ID = 2, T_OP = 3, T_END = 4;

    static final class Token {
        final int type;
        final String s;
        Token(int type, String s) { this.type = type; this.s = s; }
    }

    static boolean isLetter(char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    }

    static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    static int cellKey(String s) {
        int n = s.length();
        int i = 0;
        while (i < n && s.charAt(i) >= 'A' && s.charAt(i) <= 'Z') i++;
        if (i < 1 || i > 2) return -1;
        int digits = n - i;
        if (digits < 1 || digits > 3) return -1;
        if (s.charAt(i) == '0') return -1;
        int row = 0;
        for (int j = i; j < n; j++) {
            if (!isDigit(s.charAt(j))) return -1;
            row = row * 10 + (s.charAt(j) - '0');
        }
        int col;
        if (i == 1) col = s.charAt(0) - 'A';
        else col = 26 + (s.charAt(0) - 'A') * 26 + (s.charAt(1) - 'A');
        return (row - 1) * COLS + col;
    }

    static String cellName(int key) {
        int row = key / COLS + 1, col = key % COLS;
        StringBuilder sb = new StringBuilder();
        if (col < 26) {
            sb.append((char) ('A' + col));
        } else {
            col -= 26;
            sb.append((char) ('A' + col / 26));
            sb.append((char) ('A' + col % 26));
        }
        sb.append(row);
        return sb.toString();
    }

    static List<Token> lex(String s, int from) {
        List<Token> out = new ArrayList<>();
        int n = s.length();
        int i = from;
        while (i < n) {
            char c = s.charAt(i);
            if (c == ' ') {
                i++;
            } else if (isDigit(c)) {
                int j = i;
                while (j < n && isDigit(s.charAt(j))) j++;
                out.add(new Token(T_NUM, s.substring(i, j)));
                i = j;
            } else if (isLetter(c)) {
                int j = i;
                while (j < n && (isLetter(s.charAt(j)) || isDigit(s.charAt(j)))) j++;
                out.add(new Token(T_ID, s.substring(i, j)));
                i = j;
            } else if (c == '"') {
                StringBuilder sb = new StringBuilder();
                int j = i + 1;
                while (true) {
                    if (j >= n) throw new SyntaxError();
                    char d = s.charAt(j);
                    if (d == '"') {
                        if (j + 1 < n && s.charAt(j + 1) == '"') {
                            sb.append('"');
                            j += 2;
                        } else {
                            j++;
                            break;
                        }
                    } else {
                        sb.append(d);
                        j++;
                    }
                }
                out.add(new Token(T_STR, sb.toString()));
                i = j;
            } else if (c == '<') {
                if (i + 1 < n && (s.charAt(i + 1) == '>' || s.charAt(i + 1) == '=')) {
                    out.add(new Token(T_OP, s.substring(i, i + 2)));
                    i += 2;
                } else {
                    out.add(new Token(T_OP, "<"));
                    i++;
                }
            } else if (c == '>') {
                if (i + 1 < n && s.charAt(i + 1) == '=') {
                    out.add(new Token(T_OP, ">="));
                    i += 2;
                } else {
                    out.add(new Token(T_OP, ">"));
                    i++;
                }
            } else if ("=&+-*/%^(),:".indexOf(c) >= 0) {
                out.add(new Token(T_OP, String.valueOf(c)));
                i++;
            } else {
                throw new SyntaxError();
            }
        }
        out.add(new Token(T_END, ""));
        return out;
    }

    static final class Parser {
        final List<Token> toks;
        int pos = 0;
        Parser(List<Token> toks) { this.toks = toks; }

        Token peek() { return toks.get(pos); }

        boolean isOp(String op) {
            Token t = toks.get(pos);
            return t.type == T_OP && t.s.equals(op);
        }

        void expect(String op) {
            if (!isOp(op)) throw new SyntaxError();
            pos++;
        }

        Node comparison() {
            Node l = concat();
            while (true) {
                Token t = peek();
                if (t.type != T_OP) return l;
                int op;
                switch (t.s) {
                    case "=": op = EQ; break;
                    case "<>": op = NE; break;
                    case "<": op = LT; break;
                    case "<=": op = LE; break;
                    case ">": op = GT; break;
                    case ">=": op = GE; break;
                    default: return l;
                }
                pos++;
                l = new Binary(op, l, concat());
            }
        }

        Node concat() {
            Node l = sum();
            while (isOp("&")) {
                pos++;
                l = new Binary(CAT, l, sum());
            }
            return l;
        }

        Node sum() {
            Node l = product();
            while (isOp("+") || isOp("-")) {
                int op = isOp("+") ? ADD : SUB;
                pos++;
                l = new Binary(op, l, product());
            }
            return l;
        }

        Node product() {
            Node l = unary();
            while (isOp("*") || isOp("/") || isOp("%")) {
                int op = isOp("*") ? MUL : isOp("/") ? DIV : MOD;
                pos++;
                l = new Binary(op, l, unary());
            }
            return l;
        }

        Node unary() {
            if (isOp("-") || isOp("+")) {
                boolean neg = isOp("-");
                pos++;
                return new Unary(neg, unary());
            }
            return power();
        }

        Node power() {
            Node b = primary();
            if (isOp("^")) {
                pos++;
                return new Binary(POW, b, unary());
            }
            return b;
        }

        Node primary() {
            Token t = peek();
            if (t.type == T_NUM) {
                pos++;
                return new Lit(parseWhole(t.s));
            }
            if (t.type == T_STR) {
                pos++;
                return new Lit(t.s);
            }
            if (t.type == T_ID) {
                pos++;
                String up = t.s.toUpperCase(Locale.ROOT);
                if (isOp("(")) {
                    return call(up);
                }
                if (up.equals("TRUE")) return new Lit(Boolean.TRUE);
                if (up.equals("FALSE")) return new Lit(Boolean.FALSE);
                int k = cellKey(t.s);
                if (k < 0) throw new SyntaxError();
                return new Ref(k);
            }
            if (isOp("(")) {
                pos++;
                Node e = comparison();
                expect(")");
                return e;
            }
            throw new SyntaxError();
        }

        Node call(String name) {
            int fn = -1;
            for (int i = 0; i < NAMES.length; i++) {
                if (NAMES[i].equals(name)) fn = i;
            }
            if (fn < 0) throw new SyntaxError();
            expect("(");
            List<Node> args = new ArrayList<>();
            if (!isOp(")")) {
                while (true) {
                    boolean rangeAllowed = fn <= F_COUNT || (fn == F_TEXTJOIN && !args.isEmpty());
                    args.add(argument(rangeAllowed));
                    if (isOp(",")) {
                        pos++;
                        continue;
                    }
                    break;
                }
            }
            expect(")");
            int n = args.size();
            boolean ok;
            switch (fn) {
                case F_SUM: case F_MIN: case F_MAX: case F_COUNT: case F_AND: case F_OR: ok = n >= 1; break;
                case F_IF: ok = n == 2 || n == 3; break;
                case F_IFERROR: ok = n == 2; break;
                case F_NOT: case F_ABS: case F_LEN: case F_UPPER: ok = n == 1; break;
                case F_MID: ok = n == 3; break;
                default: ok = n >= 2;
            }
            if (!ok) throw new SyntaxError();
            return new Call(fn, args.toArray(new Node[0]));
        }

        Node argument(boolean rangeAllowed) {
            if (rangeAllowed && peek().type == T_ID) {
                Token next = toks.get(pos + 1);
                if (next.type == T_OP && next.s.equals(":")) {
                    int a = cellKey(peek().s);
                    if (a < 0) throw new SyntaxError();
                    pos += 2;
                    if (peek().type != T_ID) throw new SyntaxError();
                    int b = cellKey(peek().s);
                    if (b < 0) throw new SyntaxError();
                    pos++;
                    if (!isOp(",") && !isOp(")")) throw new SyntaxError();
                    return new RangeNode(a, b);
                }
            }
            int start = pos;
            Node e = comparison();
            if (e instanceof Ref && pos - start > 1) e = new Paren(e);
            return e;
        }
    }

    static Node parseFormula(String content) {
        try {
            Parser p = new Parser(lex(content, 1));
            Node e = p.comparison();
            if (p.peek().type != T_END) throw new SyntaxError();
            return e;
        } catch (SyntaxError ex) {
            return new Lit(Err.SYNTAX);
        }
    }

    // ---------------- commands ----------------
    static void set(int key, String content) {
        generation++;
        counter = 0;
        int idx = Arrays.binarySearch(keys, 0, size, key);
        if (content.isEmpty()) {
            if (idx >= 0) {
                System.arraycopy(keys, idx + 1, keys, idx, size - idx - 1);
                size--;
                grid[key] = null;
            }
            return;
        }
        if (idx < 0) {
            int at = -idx - 1;
            if (size == keys.length) keys = Arrays.copyOf(keys, size * 2);
            System.arraycopy(keys, at, keys, at + 1, size - at);
            keys[at] = key;
            size++;
        }
        Cell c = new Cell();
        if (content.charAt(0) == '=') {
            c.formula = parseFormula(content);
        } else if (isWholeNumber(content)) {
            c.value = parseWhole(content);
        } else {
            c.value = content;
        }
        grid[key] = c;
    }

    static void process() throws IOException {
        String input = new String(System.in.readAllBytes(), StandardCharsets.UTF_8);
        BufferedWriter out = new BufferedWriter(new OutputStreamWriter(new FileOutputStream(FileDescriptor.out), StandardCharsets.UTF_8), 1 << 16);
        int n = input.length();
        int pos = 0;
        while (pos < n) {
            int nl = input.indexOf('\n', pos);
            if (nl < 0) nl = n;
            int end = nl;
            if (end > pos && input.charAt(end - 1) == '\r') end--;
            String line = input.substring(pos, end);
            pos = nl + 1;
            if (line.startsWith("SET ")) {
                int sp = line.indexOf(' ', 4);
                String name = sp < 0 ? line.substring(4) : line.substring(4, sp);
                String content = sp < 0 ? "" : line.substring(sp + 1);
                int key = cellKey(name.trim());
                if (key >= 0) set(key, content);
            } else if (line.startsWith("GET ")) {
                int key = cellKey(line.substring(4).trim());
                if (key >= 0) {
                    Cell c = grid[key];
                    if (c != null) out.write(toText(read(c)));
                    out.write('\n');
                }
            } else if (line.trim().equals("DUMP")) {
                for (int i = 0; i < size; i++) {
                    int key = keys[i];
                    Object v = read(grid[key]);
                    out.write(cellName(key));
                    out.write(": ");
                    out.write(toText(v));
                    out.write('\n');
                }
            }
        }
        out.flush();
    }

    public static void main(String[] args) throws Exception {
        final Throwable[] failure = new Throwable[1];
        Thread t = new Thread(null, () -> {
            try {
                process();
            } catch (Throwable e) {
                failure[0] = e;
            }
        }, "eval", 768L << 20);
        t.start();
        t.join();
        if (failure[0] != null) {
            failure[0].printStackTrace();
            System.exit(1);
        }
    }
}
