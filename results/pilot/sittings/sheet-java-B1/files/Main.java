import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

public class Main {
    // ---------- values: Long, Boolean, Text, Err, EMPTY ----------
    static final class Err {
        final String s;
        Err(String s) { this.s = s; }
    }
    static final Err NUM = new Err("#NUM!"), VALUE = new Err("#VALUE!"), DIV0 = new Err("#DIV/0!"),
            SYNTAX = new Err("#SYNTAX!"), CYCLE = new Err("#CYCLE!");
    static final Object EMPTY = new Object();
    static final Long ZERO = 0L;

    /** Text, possibly a lazily joined pair. */
    static final class Text {
        String s;
        Text l, r;
        final long len; // code points
        Text(String s) { this.s = s; this.len = s.codePointCount(0, s.length()); }
        Text(Text l, Text r, long len) { this.l = l; this.r = r; this.len = len; }
        String str() {
            if (s != null) return s;
            StringBuilder sb = new StringBuilder();
            ArrayDeque<Text> st = new ArrayDeque<>();
            st.push(this);
            while (!st.isEmpty()) {
                Text t = st.pop();
                while (t.s == null) { st.push(t.r); t = t.l; }
                sb.append(t.s);
            }
            s = sb.toString();
            l = r = null;
            return s;
        }
    }
    static final Text EMPTY_TEXT = new Text("");

    static Text concat(Text a, Text b) {
        if (a.len == 0) return b;
        if (b.len == 0) return a;
        long n = a.len + b.len;
        if (n < 0) n = Long.MAX_VALUE;
        if (n <= 100) return new Text(a.str() + b.str());
        return new Text(a, b, n);
    }

    /** Whole-number form: Long, NUM when out of range, null when not of that form. */
    static Object wholeNumber(String s) {
        int n = s.length(), i = 0;
        boolean neg = false;
        if (n > 0 && s.charAt(0) == '-') { neg = true; i = 1; }
        if (i >= n) return null;
        for (int k = i; k < n; k++) {
            char c = s.charAt(k);
            if (c < '0' || c > '9') return null;
        }
        while (i < n && s.charAt(i) == '0') i++;
        if (i == n) return ZERO;
        if (n - i > 19) return NUM;
        try {
            return Long.parseLong((neg ? "-" : "") + s.substring(i));
        } catch (NumberFormatException e) {
            return NUM;
        }
    }

    static Object toNum(Object v) {
        if (v instanceof Long) return v;
        if (v == EMPTY) return ZERO;
        if (v instanceof Boolean) return ((Boolean) v) ? 1L : 0L;
        if (v instanceof Text) {
            Object o = wholeNumber(((Text) v).str());
            return o == null ? VALUE : o;
        }
        return v;
    }

    static Text toText(Object v) {
        if (v instanceof Text) return (Text) v;
        if (v == EMPTY) return EMPTY_TEXT;
        return new Text(show(v));
    }

    static String show(Object v) {
        if (v instanceof Long) return v.toString();
        if (v instanceof Text) return ((Text) v).str();
        if (v instanceof Boolean) return ((Boolean) v) ? "TRUE" : "FALSE";
        if (v instanceof Err) return ((Err) v).s;
        return "";
    }

    /** Boolean or Err. */
    static Object toBool(Object v) {
        if (v instanceof Boolean || v instanceof Err) return v;
        if (v == EMPTY) return Boolean.FALSE;
        if (v instanceof Long) return ((Long) v) != 0;
        return VALUE;
    }

    static int cmpText(String a, String b) {
        int n = Math.min(a.length(), b.length());
        for (int i = 0; i < n; i++) {
            char x = a.charAt(i), y = b.charAt(i);
            if (x != y) {
                boolean sx = Character.isSurrogate(x), sy = Character.isSurrogate(y);
                if (sx != sy) return sx ? 1 : -1;
                return x < y ? -1 : 1;
            }
        }
        return Integer.compare(a.length(), b.length());
    }

    static int rank(Object v) { return v instanceof Long ? 0 : v instanceof Text ? 1 : 2; }

    static Object emptyLike(Object o) {
        if (o instanceof Long) return ZERO;
        if (o instanceof Text) return EMPTY_TEXT;
        return Boolean.FALSE;
    }

    static int compare(Object a, Object b) {
        if (a == EMPTY && b == EMPTY) return 0;
        if (a == EMPTY) a = emptyLike(b);
        if (b == EMPTY) b = emptyLike(a);
        int ra = rank(a), rb = rank(b);
        if (ra != rb) return ra < rb ? -1 : 1;
        if (ra == 0) return Long.compare((Long) a, (Long) b);
        if (ra == 1) return a == b ? 0 : cmpText(((Text) a).str(), ((Text) b).str());
        return Boolean.compare((Boolean) a, (Boolean) b);
    }

    // ---------- code ----------
    static final int PUSH = 0, LOAD = 1, RANGE_AGG = 2, RANGE_JOIN = 3, BIN = 4, UN = 5, JMP = 6, IFC = 7, IFERR = 8,
            ANDSTEP = 9, ORSTEP = 10, CALL = 11, RET = 12;
    static final int EQ = 0, NE = 1, LT = 2, LE = 3, GT = 4, GE = 5, CAT = 6, ADD = 7, SUB = 8, MUL = 9, DIV = 10,
            MOD = 11, POW = 12;
    static final int F_SUM = 0, F_MIN = 1, F_MAX = 2, F_COUNT = 3, F_IF = 4, F_IFERROR = 5, F_AND = 6, F_OR = 7,
            F_NOT = 8, F_ABS = 9, F_LEN = 10, F_UPPER = 11, F_MID = 12, F_TEXTJOIN = 13;
    static final Map<String, Integer> FUNCS = new HashMap<>();
    static {
        String[] f = {"SUM", "MIN", "MAX", "COUNT", "IF", "IFERROR", "AND", "OR", "NOT", "ABS", "LEN", "UPPER", "MID",
                "TEXTJOIN"};
        for (int i = 0; i < f.length; i++) FUNCS.put(f[i], i);
    }

    static final class Ins {
        final int op;
        int a, b;
        Object o;
        Ins(int op, int a, int b, Object o) { this.op = op; this.a = a; this.b = b; this.o = o; }
    }

    static final class Range {
        final int r1, c1, r2, c2;
        Range(int p, int q) {
            int pr = p / 1000, pc = p % 1000, qr = q / 1000, qc = q % 1000;
            r1 = Math.min(pr, qr); r2 = Math.max(pr, qr);
            c1 = Math.min(pc, qc); c2 = Math.max(pc, qc);
        }
        boolean contains(int key) {
            int r = key / 1000, c = key % 1000;
            return r >= r1 && r <= r2 && c >= c1 && c <= c2;
        }
    }

    static final class Agg {
        long cnt, sh, sl, mn = Long.MAX_VALUE, mx = Long.MIN_VALUE;
        Cell err;
        int minOn = Integer.MAX_VALUE;
    }

    // ---------- cells ----------
    static final class Cell {
        final int key;
        Object constant; // non-null when the value does not depend on evaluation
        Ins[] code;
        int state; // 0 new, 1 on stack, 2 done
        Object value;
        int pc, index, low;
        boolean self;
        Line line;
        int leaf;
        Cell(int key) { this.key = key; }
    }

    /** key = row*1000 + col, col from 0; -1 if not a cell name. */
    static int parseCell(String s) {
        int n = s.length(), i = 0, col = 0;
        while (i < n && s.charAt(i) >= 'A' && s.charAt(i) <= 'Z') {
            if (i >= 2) return -1;
            col = col * 26 + (s.charAt(i) - 'A' + 1);
            i++;
        }
        if (i == 0 || i == n || n - i > 3 || s.charAt(i) == '0') return -1;
        int row = 0;
        for (; i < n; i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') return -1;
            row = row * 10 + (c - '0');
        }
        return row * 1000 + col - 1;
    }

    static String cellName(int key) {
        int c = key % 1000, r = key / 1000;
        String s = c < 26 ? "" + (char) ('A' + c) : "" + (char) ('A' + c / 26 - 1) + (char) ('A' + c % 26);
        return s + r;
    }

    // ---------- parser ----------
    static final class SyntaxEx extends RuntimeException {
        SyntaxEx() { super(null, null, false, false); }
    }

    static boolean anyRange = false;

    static final class Parser {
        final String s;
        int p;
        // current token: 'n' number, 's' string, 'w' word, 'c' cell, 'e' end, 'o' operator
        char type;
        String text;
        int cellKey;
        final ArrayList<Ins> code = new ArrayList<>();

        Parser(String s, int from) { this.s = s; this.p = from; next(); }

        static boolean letter(char c) { return c >= 'A' && c <= 'Z' || c >= 'a' && c <= 'z'; }
        static boolean digit(char c) { return c >= '0' && c <= '9'; }

        void next() {
            int n = s.length();
            while (p < n && s.charAt(p) == ' ') p++;
            if (p >= n) { type = 'e'; text = ""; return; }
            char c = s.charAt(p);
            int st = p;
            if (digit(c)) {
                while (p < n && digit(s.charAt(p))) p++;
                type = 'n';
                text = s.substring(st, p);
            } else if (letter(c)) {
                while (p < n && letter(s.charAt(p))) p++;
                int le = p;
                while (p < n && digit(s.charAt(p))) p++;
                text = s.substring(st, p);
                if (p > le) {
                    type = 'c';
                    cellKey = parseCell(text);
                    if (cellKey < 0) throw new SyntaxEx();
                } else {
                    type = 'w';
                    text = text.toUpperCase(Locale.ROOT);
                }
            } else if (c == '"') {
                StringBuilder sb = new StringBuilder();
                p++;
                while (true) {
                    if (p >= n) throw new SyntaxEx();
                    char d = s.charAt(p++);
                    if (d == '"') {
                        if (p < n && s.charAt(p) == '"') { sb.append('"'); p++; }
                        else break;
                    } else sb.append(d);
                }
                type = 's';
                text = sb.toString();
            } else {
                type = 'o';
                if (s.startsWith("<>", p) || s.startsWith("<=", p) || s.startsWith(">=", p)) {
                    text = s.substring(p, p + 2);
                    p += 2;
                } else if ("=<>&+-*/%^(),:".indexOf(c) >= 0) {
                    text = String.valueOf(c);
                    p++;
                } else throw new SyntaxEx();
            }
        }

        boolean isOp(String t) { return type == 'o' && text.equals(t); }
        void expect(String t) { if (!isOp(t)) throw new SyntaxEx(); next(); }
        Ins emit(int op, int a, int b, Object o) { Ins i = new Ins(op, a, b, o); code.add(i); return i; }

        Ins[] parse() {
            expr();
            if (type != 'e') throw new SyntaxEx();
            emit(RET, 0, 0, null);
            return code.toArray(new Ins[0]);
        }

        void expr() {
            join();
            while (type == 'o') {
                int op;
                switch (text) {
                    case "=": op = EQ; break;
                    case "<>": op = NE; break;
                    case "<": op = LT; break;
                    case "<=": op = LE; break;
                    case ">": op = GT; break;
                    case ">=": op = GE; break;
                    default: return;
                }
                next();
                join();
                emit(BIN, op, 0, null);
            }
        }

        void join() {
            sum();
            while (isOp("&")) { next(); sum(); emit(BIN, CAT, 0, null); }
        }

        void sum() {
            product();
            while (true) {
                int op;
                if (isOp("+")) op = ADD;
                else if (isOp("-")) op = SUB;
                else return;
                next();
                product();
                emit(BIN, op, 0, null);
            }
        }

        void product() {
            sign();
            while (true) {
                int op;
                if (isOp("*")) op = MUL;
                else if (isOp("/")) op = DIV;
                else if (isOp("%")) op = MOD;
                else return;
                next();
                sign();
                emit(BIN, op, 0, null);
            }
        }

        void sign() {
            if (isOp("-")) { next(); sign(); emit(UN, 1, 0, null); }
            else if (isOp("+")) { next(); sign(); emit(UN, 0, 0, null); }
            else power();
        }

        void power() {
            primary();
            if (isOp("^")) { next(); sign(); emit(BIN, POW, 0, null); }
        }

        void primary() {
            switch (type) {
                case 'n': emit(PUSH, 0, 0, wholeNumber(text)); next(); return;
                case 's': emit(PUSH, 0, 0, new Text(text)); next(); return;
                case 'c': emit(LOAD, cellKey, 0, null); next(); return;
                case 'w': {
                    if (text.equals("TRUE")) { emit(PUSH, 0, 0, Boolean.TRUE); next(); return; }
                    if (text.equals("FALSE")) { emit(PUSH, 0, 0, Boolean.FALSE); next(); return; }
                    Integer f = FUNCS.get(text);
                    if (f == null) throw new SyntaxEx();
                    next();
                    expect("(");
                    call(f);
                    return;
                }
                default:
                    expect("(");
                    expr();
                    expect(")");
            }
        }

        /** Returns true when the argument is just a cell name. */
        boolean rangeArg(int rangeOp) {
            if (type != 'c') { expr(); return false; }
            int key = cellKey;
            int saveP = p;
            String saveT = text;
            next();
            if (isOp(":")) {
                next();
                if (type != 'c') throw new SyntaxEx();
                emit(rangeOp, 0, 0, new Range(key, cellKey));
                anyRange = true;
                next();
                return false;
            }
            if (isOp(",") || isOp(")")) { emit(LOAD, key, 0, null); return true; }
            p = saveP;
            type = 'c';
            text = saveT;
            cellKey = key;
            expr();
            return false;
        }

        void call(int f) {
            switch (f) {
                case F_SUM: case F_MIN: case F_MAX: case F_COUNT: {
                    BitSet bare = new BitSet();
                    int n = 0;
                    while (true) {
                        if (rangeArg(RANGE_AGG)) bare.set(n);
                        n++;
                        if (!isOp(",")) break;
                        next();
                    }
                    expect(")");
                    emit(CALL, f, n, bare);
                    return;
                }
                case F_TEXTJOIN: {
                    expr();
                    int n = 1;
                    expect(",");
                    while (true) {
                        rangeArg(RANGE_JOIN);
                        n++;
                        if (!isOp(",")) break;
                        next();
                    }
                    expect(")");
                    emit(CALL, f, n, null);
                    return;
                }
                case F_IF: {
                    expr();
                    Ins c = emit(IFC, 0, 0, null);
                    expect(",");
                    expr();
                    Ins j = emit(JMP, 0, 0, null);
                    c.a = code.size();
                    if (isOp(",")) { next(); expr(); }
                    else emit(PUSH, 0, 0, Boolean.FALSE);
                    expect(")");
                    j.a = c.b = code.size();
                    return;
                }
                case F_IFERROR: {
                    expr();
                    Ins c = emit(IFERR, 0, 0, null);
                    expect(",");
                    expr();
                    expect(")");
                    c.a = code.size();
                    return;
                }
                case F_AND: case F_OR: {
                    ArrayList<Ins> steps = new ArrayList<>();
                    while (true) {
                        expr();
                        steps.add(emit(f == F_AND ? ANDSTEP : ORSTEP, 0, 0, null));
                        if (!isOp(",")) break;
                        next();
                    }
                    expect(")");
                    emit(PUSH, 0, 0, f == F_AND ? Boolean.TRUE : Boolean.FALSE);
                    for (Ins i : steps) i.a = code.size();
                    return;
                }
                default: {
                    int n = f == F_MID ? 3 : 1;
                    for (int i = 0; i < n; i++) {
                        if (i > 0) expect(",");
                        expr();
                    }
                    expect(")");
                    emit(CALL, f, n, null);
                }
            }
        }
    }

    // ---------- sheet index ----------
    /** The non-empty cells of one column (or row) with a segment tree over them. */
    static final class Line {
        int coord, n;
        int[] pos;
        Cell[] cells;
        int[] pend, minOn, err, cnt;
        long[] sh, sl, mn, mx;

        void leaf(int i) {
            Cell c = cells[i];
            int k = i + n;
            pend[k] = c.state == 0 ? 1 : 0;
            minOn[k] = c.state == 1 ? c.index : Integer.MAX_VALUE;
            err[k] = c.state == 1 || c.state == 2 && c.value instanceof Err ? i : Integer.MAX_VALUE;
            if (c.state == 2 && c.value instanceof Long) {
                long v = (Long) c.value;
                cnt[k] = 1;
                sh[k] = v >> 32;
                sl[k] = v & 0xffffffffL;
                mn[k] = mx[k] = v;
            } else {
                cnt[k] = 0;
                sh[k] = sl[k] = 0;
                mn[k] = Long.MAX_VALUE;
                mx[k] = Long.MIN_VALUE;
            }
        }

        void pull(int k) {
            int a = 2 * k, b = a + 1;
            pend[k] = pend[a] + pend[b];
            minOn[k] = Math.min(minOn[a], minOn[b]);
            err[k] = Math.min(err[a], err[b]);
            cnt[k] = cnt[a] + cnt[b];
            sh[k] = sh[a] + sh[b];
            sl[k] = sl[a] + sl[b];
            mn[k] = Math.min(mn[a], mn[b]);
            mx[k] = Math.max(mx[a], mx[b]);
        }

        void alloc() {
            pend = new int[2 * n]; minOn = new int[2 * n]; err = new int[2 * n]; cnt = new int[2 * n];
            sh = new long[2 * n]; sl = new long[2 * n]; mn = new long[2 * n]; mx = new long[2 * n];
        }

        void build() {
            for (int i = 0; i < n; i++) leaf(i);
            for (int k = n - 1; k >= 1; k--) pull(k);
        }

        void update(int i) {
            leaf(i);
            for (int k = (i + n) >> 1; k >= 1; k >>= 1) pull(k);
        }

        int lower(int x) {
            int lo = 0, hi = n;
            while (lo < hi) {
                int m = (lo + hi) >>> 1;
                if (pos[m] < x) lo = m + 1; else hi = m;
            }
            return lo;
        }

        /** Adds [p1..p2] to the aggregate, or returns a cell not evaluated yet. */
        Cell query(int p1, int p2, Agg g) {
            int l = lower(p1) + n, r = lower(p2 + 1) + n;
            int e = Integer.MAX_VALUE;
            while (l < r) {
                if ((l & 1) == 1) {
                    if (pend[l] > 0) return findPending(l);
                    add(l, g);
                    e = Math.min(e, err[l]);
                    l++;
                }
                if ((r & 1) == 1) {
                    r--;
                    if (pend[r] > 0) return findPending(r);
                    add(r, g);
                    e = Math.min(e, err[r]);
                }
                l >>= 1;
                r >>= 1;
            }
            if (e != Integer.MAX_VALUE) {
                Cell c = cells[e];
                if (g.err == null || c.key < g.err.key) g.err = c;
            }
            return null;
        }

        void add(int k, Agg g) {
            g.cnt += cnt[k];
            g.sh += sh[k];
            g.sl += sl[k];
            if (mn[k] < g.mn) g.mn = mn[k];
            if (mx[k] > g.mx) g.mx = mx[k];
            if (minOn[k] < g.minOn) g.minOn = minOn[k];
        }

        Cell findPending(int k) {
            while (k < n) {
                k *= 2;
                if (pend[k] == 0) k++;
            }
            return cells[k - n];
        }
    }

    static final Cell[] grid = new Cell[1000 * 1000];
    static final TreeMap<Integer, Cell> cells = new TreeMap<>();
    static boolean structDirty = true, valuesDirty = true;
    static Cell[] all = new Cell[0]; // row-major
    static final int[] rowStart = new int[1002];
    static Line[] lines = new Line[0];
    static boolean linesAreCols, linesBuilt;

    static void buildLines() {
        boolean[] ru = new boolean[1000], cu = new boolean[1000];
        int nr = 0, nc = 0;
        for (Cell c : all) {
            int r = c.key / 1000, k = c.key % 1000;
            if (!ru[r]) { ru[r] = true; nr++; }
            if (!cu[k]) { cu[k] = true; nc++; }
        }
        linesAreCols = nc <= nr;
        int[] count = new int[1000];
        for (Cell c : all) count[linesAreCols ? c.key % 1000 : c.key / 1000]++;
        Line[] by = new Line[1000];
        lines = new Line[linesAreCols ? nc : nr];
        int m = 0;
        for (int i = 0; i < 1000; i++) {
            if (count[i] == 0) continue;
            Line ln = new Line();
            ln.coord = i;
            ln.pos = new int[count[i]];
            ln.cells = new Cell[count[i]];
            by[i] = ln;
            lines[m++] = ln;
        }
        for (Cell c : all) {
            int r = c.key / 1000, k = c.key % 1000;
            Line ln = by[linesAreCols ? k : r];
            ln.pos[ln.n] = linesAreCols ? r : k;
            ln.cells[ln.n] = c;
            c.line = ln;
            c.leaf = ln.n++;
        }
        for (Line ln : lines) ln.alloc();
        linesBuilt = true;
    }

    static void prepare() {
        if (structDirty) {
            all = cells.values().toArray(new Cell[0]);
            int i = 0;
            for (int r = 0; r <= 1001; r++) {
                while (i < all.length && all[i].key / 1000 < r) i++;
                rowStart[r] = i;
            }
            structDirty = false;
            linesBuilt = false;
            valuesDirty = true;
        }
        if (valuesDirty) {
            for (Cell c : all) {
                if (c.constant != null) { c.state = 2; c.value = c.constant; }
                else { c.state = 0; c.value = null; }
            }
            if (anyRange) {
                if (!linesBuilt) buildLines();
                for (Line ln : lines) ln.build();
            }
            valuesDirty = false;
        }
    }

    static Cell queryRange(Range g, Agg a) {
        int l1 = linesAreCols ? g.c1 : g.r1, l2 = linesAreCols ? g.c2 : g.r2;
        int p1 = linesAreCols ? g.r1 : g.c1, p2 = linesAreCols ? g.r2 : g.c2;
        int lo = 0, hi = lines.length;
        while (lo < hi) {
            int m = (lo + hi) >>> 1;
            if (lines[m].coord < l1) lo = m + 1; else hi = m;
        }
        for (; lo < lines.length && lines[lo].coord <= l2; lo++) {
            Cell c = lines[lo].query(p1, p2, a);
            if (c != null) return c;
        }
        return null;
    }

    // ---------- evaluation (explicit stacks; strongly connected components) ----------
    static Object[] st = new Object[1024];
    static int sp = 0;
    static final ArrayList<Cell> frames = new ArrayList<>();
    static final ArrayList<Cell> scc = new ArrayList<>();
    static int counter;

    static void touched(Cell c) { if (anyRange) c.line.update(c.leaf); }

    static void enter(Cell c) {
        c.state = 1;
        c.pc = 0;
        c.index = c.low = counter++;
        c.self = false;
        frames.add(c);
        scc.add(c);
        touched(c);
        if (sp + 1000 > st.length) st = Arrays.copyOf(st, st.length * 2 + 1000);
    }

    static Object valueOf(Cell root) {
        if (root.state == 2) return root.value;
        counter = 0;
        sp = 0;
        enter(root);
        while (!frames.isEmpty()) {
            Cell f = frames.get(frames.size() - 1);
            Cell need = run(f);
            if (need != null) { enter(need); continue; }
            Object res = st[--sp];
            if (res == EMPTY) res = ZERO;
            frames.remove(frames.size() - 1);
            if (!frames.isEmpty()) {
                Cell par = frames.get(frames.size() - 1);
                if (f.low < par.low) par.low = f.low;
            }
            if (f.low == f.index) {
                Cell top = scc.remove(scc.size() - 1);
                if (top == f) {
                    f.value = f.self ? CYCLE : res;
                    f.state = 2;
                    touched(f);
                } else {
                    while (true) {
                        top.value = CYCLE;
                        top.state = 2;
                        touched(top);
                        if (top == f) break;
                        top = scc.remove(scc.size() - 1);
                    }
                }
            }
        }
        return root.value;
    }

    /** Runs until the formula ends (null) or an unevaluated cell is needed. */
    static Cell run(Cell f) {
        Ins[] code = f.code;
        int pc = f.pc;
        while (true) {
            Ins in = code[pc];
            switch (in.op) {
                case PUSH: st[sp++] = in.o; pc++; break;
                case LOAD: {
                    Cell c = grid[in.a];
                    if (c == null) st[sp++] = EMPTY;
                    else if (c.state == 2) st[sp++] = c.value;
                    else if (c.state == 1) {
                        if (c == f) f.self = true;
                        if (c.index < f.low) f.low = c.index;
                        st[sp++] = CYCLE;
                    } else { f.pc = pc; return c; }
                    pc++;
                    break;
                }
                case RANGE_AGG: case RANGE_JOIN: {
                    Range r = (Range) in.o;
                    Agg a = new Agg();
                    Cell c = queryRange(r, a);
                    if (c != null) { f.pc = pc; return c; }
                    if (a.minOn < f.low) f.low = a.minOn;
                    if (r.contains(f.key)) f.self = true;
                    st[sp++] = in.op == RANGE_AGG ? a : r;
                    pc++;
                    break;
                }
                case BIN: {
                    Object b = st[--sp];
                    st[sp - 1] = binary(in.a, st[sp - 1], b);
                    pc++;
                    break;
                }
                case UN: {
                    Object v = toNum(st[sp - 1]);
                    if (in.a == 1 && v instanceof Long) {
                        long x = (Long) v;
                        v = x == Long.MIN_VALUE ? NUM : (Object) (-x);
                    }
                    st[sp - 1] = v;
                    pc++;
                    break;
                }
                case JMP: pc = in.a; break;
                case IFC: {
                    Object c = toBool(st[sp - 1]);
                    if (c instanceof Err) { st[sp - 1] = c; pc = in.b; }
                    else { sp--; pc = (Boolean) c ? pc + 1 : in.a; }
                    break;
                }
                case IFERR:
                    if (st[sp - 1] instanceof Err) { sp--; pc++; }
                    else pc = in.a;
                    break;
                case ANDSTEP: case ORSTEP: {
                    Object c = toBool(st[sp - 1]);
                    if (c instanceof Err || (Boolean) c == (in.op == ORSTEP)) { st[sp - 1] = c; pc = in.a; }
                    else { sp--; pc++; }
                    break;
                }
                case CALL: {
                    int base = sp - in.b;
                    Object v = call(in.a, base, in.b, (BitSet) in.o);
                    st[base] = v;
                    sp = base + 1;
                    pc++;
                    break;
                }
                default: // RET
                    return null;
            }
        }
    }

    static Object binary(int op, Object a, Object b) {
        if (a instanceof Err) return a;
        if (b instanceof Err) return b;
        switch (op) {
            case EQ: return compare(a, b) == 0;
            case NE: return compare(a, b) != 0;
            case LT: return compare(a, b) < 0;
            case LE: return compare(a, b) <= 0;
            case GT: return compare(a, b) > 0;
            case GE: return compare(a, b) >= 0;
            case CAT: return concat(toText(a), toText(b));
        }
        a = toNum(a);
        if (a instanceof Err) return a;
        b = toNum(b);
        if (b instanceof Err) return b;
        long x = (Long) a, y = (Long) b;
        switch (op) {
            case ADD: {
                long r = x + y;
                return ((x ^ r) & (y ^ r)) < 0 ? NUM : (Object) r;
            }
            case SUB: {
                long r = x - y;
                return ((x ^ y) & (x ^ r)) < 0 ? NUM : (Object) r;
            }
            case MUL: return mul(x, y);
            case DIV:
                if (y == 0) return DIV0;
                if (y == -1 && x == Long.MIN_VALUE) return NUM;
                return Math.floorDiv(x, y);
            case MOD:
                if (y == 0) return DIV0;
                if (y == -1) return ZERO;
                return Math.floorMod(x, y);
            default:
                return pow(x, y);
        }
    }

    static Object mul(long x, long y) {
        long hi = Math.multiplyHigh(x, y), lo = x * y;
        return hi == (lo >> 63) ? (Object) lo : NUM;
    }

    static Object pow(long x, long y) {
        if (y < 0) return NUM;
        if (y == 0 || x == 1) return 1L;
        if (x == 0) return ZERO;
        if (x == -1) return (y & 1) == 0 ? 1L : -1L;
        if (y > 63) return NUM;
        long r = 1;
        for (int i = 0; i < y; i++) {
            Object o = mul(r, x);
            if (o == NUM) return NUM;
            r = (Long) o;
        }
        return r;
    }

    static Object seen(Cell c) { return c.state == 2 ? c.value : CYCLE; }

    static Object call(int f, int base, int n, BitSet bare) {
        if (f <= F_COUNT) return aggregate(f, base, n, bare);
        if (f == F_TEXTJOIN) return textJoin(base, n);
        for (int i = 0; i < n; i++) if (st[base + i] instanceof Err) return st[base + i];
        Object x = st[base];
        switch (f) {
            case F_NOT: {
                Object b = toBool(x);
                return b instanceof Err ? b : (Object) !((Boolean) b);
            }
            case F_ABS: {
                Object v = toNum(x);
                if (v instanceof Err) return v;
                long a = (Long) v;
                if (a >= 0) return v;
                return a == Long.MIN_VALUE ? NUM : (Object) (-a);
            }
            case F_LEN: return toText(x).len;
            case F_UPPER: {
                char[] c = toText(x).str().toCharArray();
                for (int i = 0; i < c.length; i++) if (c[i] >= 'a' && c[i] <= 'z') c[i] -= 32;
                return new Text(new String(c));
            }
            default: { // MID
                Text t = toText(x);
                Object a = toNum(st[base + 1]);
                if (a instanceof Err) return a;
                Object b = toNum(st[base + 2]);
                if (b instanceof Err) return b;
                long start = (Long) a, count = (Long) b;
                if (start < 1 || count < 0) return VALUE;
                if (start > t.len || count == 0) return EMPTY_TEXT;
                start--;
                count = Math.min(count, t.len - start);
                if (start == 0 && count == t.len) return t;
                String s = t.str();
                if (s.length() == t.len) return new Text(s.substring((int) start, (int) (start + count)));
                int i = s.offsetByCodePoints(0, (int) start);
                int j = s.offsetByCodePoints(i, (int) count);
                return new Text(s.substring(i, j));
            }
        }
    }

    static Object aggregate(int f, int base, int n, BitSet bare) {
        if (f != F_COUNT) {
            for (int i = 0; i < n; i++) {
                Object v = st[base + i];
                if (v instanceof Err) return v;
                if (v instanceof Agg && ((Agg) v).err != null) return seen(((Agg) v).err);
            }
        }
        long cnt = 0, sh = 0, sl = 0, mn = Long.MAX_VALUE, mx = Long.MIN_VALUE;
        for (int i = 0; i < n; i++) {
            Object v = st[base + i];
            if (v instanceof Agg) {
                Agg a = (Agg) v;
                cnt += a.cnt;
                sh += a.sh;
                sl += a.sl;
                mn = Math.min(mn, a.mn);
                mx = Math.max(mx, a.mx);
                continue;
            }
            if (bare.get(i)) {
                if (!(v instanceof Long)) continue;
            } else {
                v = toNum(v);
                if (v instanceof Err) {
                    if (f == F_COUNT) continue;
                    return v;
                }
            }
            long x = (Long) v;
            cnt++;
            sh += x >> 32;
            sl += x & 0xffffffffL;
            mn = Math.min(mn, x);
            mx = Math.max(mx, x);
        }
        switch (f) {
            case F_COUNT: return cnt;
            case F_MIN: return cnt == 0 ? ZERO : (Long) mn;
            case F_MAX: return cnt == 0 ? ZERO : (Long) mx;
            default:
                sh += sl >> 32;
                sl &= 0xffffffffL;
                if (sh < Integer.MIN_VALUE || sh > Integer.MAX_VALUE) return NUM;
                return (sh << 32) | sl;
        }
    }

    static Object textJoin(int base, int n) {
        for (int i = 0; i < n; i++) {
            Object v = st[base + i];
            if (v instanceof Err) return v;
            if (v instanceof Range) {
                Agg a = new Agg();
                queryRange((Range) v, a);
                if (a.err != null) return seen(a.err);
            }
        }
        String sep = toText(st[base]).str();
        StringBuilder sb = new StringBuilder();
        boolean first = true;
        for (int i = 1; i < n; i++) {
            Object v = st[base + i];
            if (v instanceof Range) {
                Range g = (Range) v;
                for (int r = g.r1; r <= g.r2; r++) {
                    int lo = rowStart[r], end = rowStart[r + 1];
                    if (lo == end) continue;
                    int hi = end, from = r * 1000 + g.c1, to = r * 1000 + g.c2;
                    while (lo < hi) {
                        int m = (lo + hi) >>> 1;
                        if (all[m].key < from) lo = m + 1; else hi = m;
                    }
                    for (; lo < end && all[lo].key <= to; lo++) {
                        if (!first) sb.append(sep);
                        first = false;
                        Object w = all[lo].value;
                        if (w instanceof Long) sb.append(((Long) w).longValue());
                        else sb.append(show(w));
                    }
                }
            } else if (v != EMPTY) {
                if (!first) sb.append(sep);
                first = false;
                sb.append(show(v));
            }
        }
        return new Text(sb.toString());
    }

    // ---------- commands ----------
    static void set(int key, String content) {
        valuesDirty = true;
        if (content.isEmpty()) {
            if (grid[key] != null) {
                grid[key] = null;
                cells.remove(key);
                structDirty = true;
            }
            return;
        }
        Cell c = grid[key];
        if (c == null) {
            c = new Cell(key);
            grid[key] = c;
            cells.put(key, c);
            structDirty = true;
        }
        c.code = null;
        c.constant = null;
        if (content.charAt(0) == '=') {
            try {
                c.code = new Parser(content, 1).parse();
            } catch (SyntaxEx e) {
                c.constant = SYNTAX;
            }
        } else {
            Object o = wholeNumber(content);
            c.constant = o != null ? o : new Text(content);
        }
    }

    static void solve() throws IOException {
        byte[] data = System.in.readAllBytes();
        OutputStream out = new BufferedOutputStream(new FileOutputStream(FileDescriptor.out), 1 << 16);
        int p = 0;
        while (p < data.length) {
            int e = p;
            while (e < data.length && data[e] != '\n') e++;
            String line = new String(data, p, e - p, StandardCharsets.UTF_8);
            p = e + 1;
            if (line.startsWith("SET ")) {
                int sp2 = line.indexOf(' ', 4);
                String name = sp2 < 0 ? line.substring(4).trim() : line.substring(4, sp2);
                int key = parseCell(name);
                if (key >= 0) set(key, sp2 < 0 ? "" : line.substring(sp2 + 1));
            } else if (line.startsWith("GET ")) {
                int key = parseCell(line.substring(4).trim());
                if (key < 0) continue;
                prepare();
                Cell c = grid[key];
                if (c != null) out.write(show(valueOf(c)).getBytes(StandardCharsets.UTF_8));
                out.write('\n');
            } else if (line.trim().equals("DUMP")) {
                prepare();
                for (Cell c : all) {
                    out.write(cellName(c.key).getBytes(StandardCharsets.UTF_8));
                    out.write(':');
                    out.write(' ');
                    out.write(show(valueOf(c)).getBytes(StandardCharsets.UTF_8));
                    out.write('\n');
                }
            }
        }
        out.flush();
    }

    public static void main(String[] args) throws Exception {
        Thread t = new Thread(null, () -> {
            try {
                solve();
            } catch (IOException e) {
                throw new UncheckedIOException(e);
            }
        }, "main2", 64L << 20);
        t.start();
        t.join();
    }
}
