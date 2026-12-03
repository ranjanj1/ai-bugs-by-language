import java.io.BufferedReader;
import java.io.BufferedWriter;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.io.UncheckedIOException;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Locale;
import java.util.TreeMap;

public class Main {

    // ------------------------------------------------------------------ values

    static final int K_NUM = 0, K_TXT = 1, K_BOOL = 2, K_EMPTY = 3, K_ERR = 4;

    static final class Val {
        final int kind;
        final long num;    // number, or 1/0 for truth values
        final String str;  // text
        final String err;  // error name, e.g. "#NUM!"

        private Val(int kind, long num, String str, String err) {
            this.kind = kind;
            this.num = num;
            this.str = str;
            this.err = err;
        }

        static final Val EMPTY = new Val(K_EMPTY, 0, null, null);
        static final Val TRUE = new Val(K_BOOL, 1, null, null);
        static final Val FALSE = new Val(K_BOOL, 0, null, null);
        static final Val ERR_NUM = new Val(K_ERR, 0, null, "#NUM!");
        static final Val ERR_VALUE = new Val(K_ERR, 0, null, "#VALUE!");
        static final Val ERR_DIV0 = new Val(K_ERR, 0, null, "#DIV/0!");
        static final Val ERR_SYNTAX = new Val(K_ERR, 0, null, "#SYNTAX!");
        static final Val ERR_CYCLE = new Val(K_ERR, 0, null, "#CYCLE!");

        static Val num(long n) { return new Val(K_NUM, n, null, null); }
        static Val txt(String s) { return new Val(K_TXT, 0, s, null); }
        static Val bool(boolean b) { return b ? TRUE : FALSE; }
    }

    // ------------------------------------------------------------------- AST

    sealed interface Node permits Lit, Ref, Rng, Un, Bin, Call {}

    record Lit(Val v) implements Node {}
    record Ref(int key) implements Node {}                       // key = row*1000 + colIndex
    record Rng(int rLo, int rHi, int cLo, int cHi) implements Node {}
    record Un(char op, Node x) implements Node {}
    record Bin(String op, Node l, Node r) implements Node {}
    record Call(String name, Node[] args) implements Node {}

    // ----------------------------------------------------------------- errors

    static final class Syn extends RuntimeException {
        private static final long serialVersionUID = 1L;

        Syn() { super(null, null, false, false); }
    }

    static final Syn SYN = new Syn();

    // ------------------------------------------------------------ char helpers

    static boolean isLetter(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

    static boolean isDigit(char c) { return c >= '0' && c <= '9'; }

    /** Whole-number form: optional '-' followed by one or more ASCII digits. */
    static boolean isWhole(String s) {
        int i = 0, n = s.length();
        if (n > 0 && s.charAt(0) == '-') i = 1;
        if (i >= n) return false;
        for (; i < n; i++) {
            if (!isDigit(s.charAt(i))) return false;
        }
        return true;
    }

    /** Whole-number text to value; #NUM! if outside the 64-bit range. */
    static Val parseWhole(String s) {
        try {
            return Val.num(Long.parseLong(s));
        } catch (NumberFormatException e) {
            return Val.ERR_NUM;
        }
    }

    /** Cell key from letters (1-2 capitals) and digits (no leading zero, 1..999). -1 if invalid. */
    static int cellKey(String letters, String digits) {
        int L = letters.length();
        if (L < 1 || L > 2) return -1;
        for (int i = 0; i < L; i++) {
            char c = letters.charAt(i);
            if (c < 'A' || c > 'Z') return -1;
        }
        int D = digits.length();
        if (D < 1 || D > 3 || digits.charAt(0) == '0') return -1;
        for (int i = 0; i < D; i++) {
            if (!isDigit(digits.charAt(i))) return -1;
        }
        int row = Integer.parseInt(digits);
        int col = (L == 1)
                ? letters.charAt(0) - 'A'
                : 26 + (letters.charAt(0) - 'A') * 26 + (letters.charAt(1) - 'A');
        return row * 1000 + col;
    }

    /** Cell name such as "AB12" as used by SET/GET. -1 if invalid. */
    static int cellNameKey(String name) {
        int i = 0;
        while (i < name.length() && isLetter(name.charAt(i))) i++;
        return cellKey(name.substring(0, i), name.substring(i));
    }

    static String colName(int c) {
        if (c < 26) return String.valueOf((char) ('A' + c));
        int d = c - 26;
        return "" + (char) ('A' + d / 26) + (char) ('A' + d % 26);
    }

    // ------------------------------------------------------------------ parser

    static final class Parser {
        private final String s;
        private final int len;
        int pos;

        Parser(String s) {
            this.s = s;
            this.len = s.length();
        }

        static Node parseFormula(String src) {
            Parser p = new Parser(src);
            Node n = p.comparison();
            p.skip();
            if (p.pos != p.len) throw SYN;
            checkRanges(n, false);
            return n;
        }

        void skip() {
            while (pos < len && s.charAt(pos) == ' ') pos++;
        }

        char peek() {
            return pos < len ? s.charAt(pos) : '\0';
        }

        Node comparison() {
            Node left = concat();
            while (true) {
                skip();
                String op;
                if (s.startsWith("<>", pos)) op = "<>";
                else if (s.startsWith("<=", pos)) op = "<=";
                else if (s.startsWith(">=", pos)) op = ">=";
                else if (s.startsWith("<", pos)) op = "<";
                else if (s.startsWith(">", pos)) op = ">";
                else if (s.startsWith("=", pos)) op = "=";
                else return left;
                pos += op.length();
                Node right = concat();
                left = new Bin(op, left, right);
            }
        }

        Node concat() {
            Node left = additive();
            while (true) {
                skip();
                if (peek() != '&') return left;
                pos++;
                Node right = additive();
                left = new Bin("&", left, right);
            }
        }

        Node additive() {
            Node left = multiplicative();
            while (true) {
                skip();
                char c = peek();
                if (c != '+' && c != '-') return left;
                pos++;
                Node right = multiplicative();
                left = new Bin(String.valueOf(c), left, right);
            }
        }

        Node multiplicative() {
            Node left = sign();
            while (true) {
                skip();
                char c = peek();
                if (c != '*' && c != '/' && c != '%') return left;
                pos++;
                Node right = sign();
                left = new Bin(String.valueOf(c), left, right);
            }
        }

        Node sign() {
            skip();
            char c = peek();
            if (c == '-' || c == '+') {
                pos++;
                return new Un(c, sign());
            }
            return power();
        }

        Node power() {
            Node base = primary();
            skip();
            if (peek() == '^') {
                pos++;
                Node exp = sign();   // a sign is allowed on the right; right-associative
                return new Bin("^", base, exp);
            }
            return base;
        }

        Node primary() {
            skip();
            if (pos >= len) throw SYN;
            char c = s.charAt(pos);
            if (isDigit(c)) {
                int st = pos;
                while (pos < len && isDigit(s.charAt(pos))) pos++;
                return new Lit(parseWhole(s.substring(st, pos)));
            }
            if (c == '"') {
                return new Lit(Val.txt(readString()));
            }
            if (c == '(') {
                pos++;
                Node e = comparison();
                skip();
                if (peek() != ')') throw SYN;
                pos++;
                return e;
            }
            if (isLetter(c)) return nameOrRef();
            throw SYN;
        }

        String readString() {
            pos++; // opening quote
            StringBuilder sb = new StringBuilder();
            while (true) {
                if (pos >= len) throw SYN;
                char c = s.charAt(pos);
                if (c == '"') {
                    if (pos + 1 < len && s.charAt(pos + 1) == '"') {
                        sb.append('"');
                        pos += 2;
                    } else {
                        pos++;
                        return sb.toString();
                    }
                } else {
                    sb.append(c);
                    pos++;
                }
            }
        }

        Node nameOrRef() {
            int st = pos;
            while (pos < len && isLetter(s.charAt(pos))) pos++;
            String name = s.substring(st, pos);

            if (pos < len && isDigit(s.charAt(pos))) {
                int ds = pos;
                while (pos < len && isDigit(s.charAt(pos))) pos++;
                int key = cellKey(name, s.substring(ds, pos));
                if (key < 0) throw SYN;
                int save = pos;
                skip();
                if (peek() == ':') {
                    pos++;
                    skip();
                    int st2 = pos;
                    while (pos < len && isLetter(s.charAt(pos))) pos++;
                    String n2 = s.substring(st2, pos);
                    int ds2 = pos;
                    while (pos < len && isDigit(s.charAt(pos))) pos++;
                    int key2 = cellKey(n2, s.substring(ds2, pos));
                    if (key2 < 0) throw SYN;
                    return makeRange(key, key2);
                }
                pos = save;
                return new Ref(key);
            }

            int save = pos;
            skip();
            if (peek() == '(') {
                pos++;
                return callArgs(name.toUpperCase(Locale.ROOT));
            }
            pos = save;
            if (name.equalsIgnoreCase("TRUE")) return new Lit(Val.TRUE);
            if (name.equalsIgnoreCase("FALSE")) return new Lit(Val.FALSE);
            throw SYN;
        }

        static Node makeRange(int k1, int k2) {
            int r1 = k1 / 1000, c1 = k1 % 1000, r2 = k2 / 1000, c2 = k2 % 1000;
            return new Rng(Math.min(r1, r2), Math.max(r1, r2), Math.min(c1, c2), Math.max(c1, c2));
        }

        Node callArgs(String name) {
            ArrayList<Node> args = new ArrayList<>();
            skip();
            if (peek() == ')') {
                pos++;
            } else {
                while (true) {
                    args.add(comparison());
                    skip();
                    char c = peek();
                    if (c == ',') {
                        pos++;
                    } else if (c == ')') {
                        pos++;
                        break;
                    } else {
                        throw SYN;
                    }
                }
            }
            Node[] arr = args.toArray(new Node[0]);
            if (!arityOk(name, arr.length)) throw SYN;
            return new Call(name, arr);
        }
    }

    static boolean arityOk(String name, int n) {
        switch (name) {
            case "SUM": case "MIN": case "MAX": case "COUNT": case "AND": case "OR":
                return n >= 1;
            case "TEXTJOIN":
                return n >= 2;
            case "IF":
                return n == 2 || n == 3;
            case "IFERROR":
                return n == 2;
            case "NOT": case "ABS": case "LEN": case "UPPER":
                return n == 1;
            case "MID":
                return n == 3;
            default:
                return false; // unknown function
        }
    }

    static boolean isRangeFunc(String name) {
        return name.equals("SUM") || name.equals("MIN") || name.equals("MAX")
                || name.equals("COUNT") || name.equals("TEXTJOIN");
    }

    /** A range may appear only as a direct argument of SUM, MIN, MAX, COUNT, TEXTJOIN (not as the separator). */
    static void checkRanges(Node n, boolean rangeOk) {
        if (n instanceof Rng) {
            if (!rangeOk) throw SYN;
        } else if (n instanceof Call c) {
            boolean rf = isRangeFunc(c.name());
            for (int i = 0; i < c.args().length; i++) {
                boolean ok = rf && !(c.name().equals("TEXTJOIN") && i == 0);
                checkRanges(c.args()[i], ok);
            }
        } else if (n instanceof Un u) {
            checkRanges(u.x(), false);
        } else if (n instanceof Bin b) {
            checkRanges(b.l(), false);
            checkRanges(b.r(), false);
        }
    }

    // ------------------------------------------------------------------ cells

    static final class Cell {
        Node ast;      // formula, or null for a constant
        Val lit;       // constant value when ast == null
        long doneEpoch = -1;
        Val value;     // final value when doneEpoch == epoch
        int state;     // 0 idle, 1 being evaluated, 2 finished but still on the Tarjan stack
        int index;
    }

    static final class Frame {
        final Cell cell;
        final int index;
        int low;
        boolean selfLoop;

        Frame(Cell cell, int index) {
            this.cell = cell;
            this.index = index;
            this.low = index;
        }
    }

    static final TreeMap<Integer, Cell> cells = new TreeMap<>();
    static long epoch = 0;                       // bumped on every SET; invalidates cached values
    static final ArrayList<Frame> frames = new ArrayList<>();
    static final ArrayList<Cell> tstack = new ArrayList<>();
    static int counter = 0;

    // sorted snapshot of non-empty cells, used for range scans
    static boolean snapDirty = true;
    static int[] snapKeys = new int[0];
    static Cell[] snapCells = new Cell[0];

    static void rebuildSnap() {
        snapKeys = new int[cells.size()];
        snapCells = new Cell[cells.size()];
        int i = 0;
        for (var e : cells.entrySet()) {
            snapKeys[i] = e.getKey();
            snapCells[i] = e.getValue();
            i++;
        }
        snapDirty = false;
    }

    static int lowerBound(int k) {
        int lo = 0, hi = snapKeys.length;
        while (lo < hi) {
            int mid = (lo + hi) >>> 1;
            if (snapKeys[mid] < k) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    /** Non-empty cells of a range, in row-then-column order. */
    static Cell[] rangeCells(Rng r) {
        if (snapDirty) rebuildSnap();
        int lo = lowerBound(r.rLo() * 1000);
        int hiKey = r.rHi() * 1000 + 999;
        ArrayList<Cell> out = new ArrayList<>();
        for (int i = lo; i < snapKeys.length && snapKeys[i] <= hiKey; i++) {
            int col = snapKeys[i] % 1000;
            if (col >= r.cLo() && col <= r.cHi()) out.add(snapCells[i]);
        }
        return out.toArray(new Cell[0]);
    }

    static Cell cellAt(int key) {
        return cells.get(key);
    }

    /**
     * Value of a cell, with cycle detection. Uses Tarjan-style lowlinks over the
     * dynamic dependency graph: every cell in a strongly connected component of
     * size > 1 (or with a self-reference) is #CYCLE!; other cells see it as an error.
     */
    static Val ref(Cell c) {
        if (c == null) return Val.EMPTY;
        if (c.ast == null) return c.lit;
        if (c.doneEpoch == epoch) return c.value;
        if (c.state != 0) {
            // Already on the evaluation path (cycle) or finished but not yet settled.
            if (frames.isEmpty()) return Val.ERR_CYCLE;
            Frame cur = frames.get(frames.size() - 1);
            if (cur.cell == c) cur.selfLoop = true;
            if (c.index < cur.low) cur.low = c.index;
            return Val.ERR_CYCLE;
        }

        Frame f = new Frame(c, counter++);
        frames.add(f);
        tstack.add(c);
        c.state = 1;
        c.index = f.index;

        Val v = eval(c.ast);
        if (v.kind == K_EMPTY) v = Val.num(0);

        frames.remove(frames.size() - 1);

        if (f.low < f.index) {
            // Not the root of its component: it lies on a cycle.
            c.state = 2;
            c.value = Val.ERR_CYCLE;
        } else {
            // Root of its component: settle every member.
            int p = tstack.size() - 1;
            while (tstack.get(p) != c) p--;
            boolean cyc = (tstack.size() - p) > 1 || f.selfLoop;
            for (int i = p; i < tstack.size(); i++) {
                Cell m = tstack.get(i);
                m.state = 0;
                m.doneEpoch = epoch;
                m.value = cyc ? Val.ERR_CYCLE : v;
            }
            tstack.subList(p, tstack.size()).clear();
        }

        if (!frames.isEmpty()) {
            Frame parent = frames.get(frames.size() - 1);
            if (f.low < parent.low) parent.low = f.low;
        }
        return c.value;
    }

    // ------------------------------------------------------------- conversions

    static Val toNum(Val v) {
        switch (v.kind) {
            case K_NUM:
                return v;
            case K_BOOL:
                return Val.num(v.num);
            case K_EMPTY:
                return Val.num(0);
            case K_TXT:
                return isWhole(v.str) ? parseWhole(v.str) : Val.ERR_VALUE;
            default:
                return v; // error
        }
    }

    static String toText(Val v) {
        switch (v.kind) {
            case K_NUM: return Long.toString(v.num);
            case K_TXT: return v.str;
            case K_BOOL: return v.num != 0 ? "TRUE" : "FALSE";
            default: return "";
        }
    }

    /** Truth value as used by IF, AND, OR, NOT. Returns TRUE, FALSE or an error. */
    static Val truth(Val v) {
        switch (v.kind) {
            case K_NUM: return Val.bool(v.num != 0);
            case K_BOOL: return v;
            case K_EMPTY: return Val.FALSE;
            case K_TXT: return Val.ERR_VALUE;
            default: return v;
        }
    }

    static Val zeroLike(int kind) {
        switch (kind) {
            case K_NUM: return Val.num(0);
            case K_TXT: return Val.txt("");
            default: return Val.FALSE;
        }
    }

    static int cmpCodePoints(String a, String b) {
        int i = 0, j = 0;
        while (i < a.length() && j < b.length()) {
            int ca = a.codePointAt(i), cb = b.codePointAt(j);
            if (ca != cb) return Integer.compare(ca, cb);
            i += Character.charCount(ca);
            j += Character.charCount(cb);
        }
        boolean ea = i >= a.length(), eb = j >= b.length();
        if (ea && eb) return 0;
        return ea ? -1 : 1;
    }

    /** Compare two non-error values. Order: number < text < truth value. */
    static int cmpVals(Val a, Val b) {
        if (a.kind == K_EMPTY && b.kind == K_EMPTY) return 0;
        if (a.kind == K_EMPTY) a = zeroLike(b.kind);
        else if (b.kind == K_EMPTY) b = zeroLike(a.kind);
        if (a.kind != b.kind) return Integer.compare(a.kind, b.kind);
        switch (a.kind) {
            case K_NUM:
            case K_BOOL:
                return Long.compare(a.num, b.num);
            case K_TXT:
                return cmpCodePoints(a.str, b.str);
            default:
                return 0;
        }
    }

    static Val power(long a, long b) {
        if (b < 0) return Val.ERR_NUM;
        if (b == 0) return Val.num(1);
        if (a == 0) return Val.num(0);
        if (a == 1) return Val.num(1);
        if (a == -1) return Val.num(b % 2 == 0 ? 1 : -1);
        long r = 1;
        for (long i = 0; i < b; i++) {
            try {
                r = Math.multiplyExact(r, a);
            } catch (ArithmeticException e) {
                return Val.ERR_NUM;
            }
        }
        return Val.num(r);
    }

    // -------------------------------------------------------------- evaluation

    static Val eval(Node n) {
        if (n instanceof Lit l) return l.v();
        if (n instanceof Ref r) return ref(cellAt(r.key()));
        if (n instanceof Un u) return evalUn(u);
        if (n instanceof Bin b) return evalBin(b);
        if (n instanceof Call c) return evalCall(c);
        return Val.ERR_SYNTAX; // a range outside an allowed position
    }

    static Val evalUn(Un u) {
        Val x = eval(u.x());
        if (x.kind == K_ERR) return x;
        Val n = toNum(x);
        if (n.kind == K_ERR) return n;
        if (u.op() == '+') return n;
        if (n.num == Long.MIN_VALUE) return Val.ERR_NUM;
        return Val.num(-n.num);
    }

    static Val evalBin(Bin b) {
        Val a = eval(b.l());
        Val c = eval(b.r());
        if (a.kind == K_ERR) return a;
        if (c.kind == K_ERR) return c;
        String op = b.op();
        switch (op) {
            case "=": case "<>": case "<": case "<=": case ">": case ">=": {
                int r = cmpVals(a, c);
                boolean res;
                switch (op) {
                    case "=": res = r == 0; break;
                    case "<>": res = r != 0; break;
                    case "<": res = r < 0; break;
                    case "<=": res = r <= 0; break;
                    case ">": res = r > 0; break;
                    default: res = r >= 0; break;
                }
                return Val.bool(res);
            }
            case "&":
                return Val.txt(toText(a) + toText(c));
            default:
                break;
        }
        Val x = toNum(a);
        if (x.kind == K_ERR) return x;
        Val y = toNum(c);
        if (y.kind == K_ERR) return y;
        long p = x.num, q = y.num;
        try {
            switch (op) {
                case "+": return Val.num(Math.addExact(p, q));
                case "-": return Val.num(Math.subtractExact(p, q));
                case "*": return Val.num(Math.multiplyExact(p, q));
                case "/":
                    if (q == 0) return Val.ERR_DIV0;
                    if (p == Long.MIN_VALUE && q == -1) return Val.ERR_NUM;
                    return Val.num(Math.floorDiv(p, q));
                case "%":
                    if (q == 0) return Val.ERR_DIV0;
                    return Val.num(Math.floorMod(p, q));
                case "^":
                    return power(p, q);
                default:
                    return Val.ERR_SYNTAX;
            }
        } catch (ArithmeticException e) {
            return Val.ERR_NUM;
        }
    }

    /** Values an argument contributes: a range gives its non-empty cells, a cell gives itself. */
    static Val[] argValues(Node n) {
        if (n instanceof Rng r1) {
            Cell[] cs = rangeCells(r1);
            Val[] out = new Val[cs.length];
            for (int i = 0; i < cs.length; i++) out[i] = ref(cs[i]);
            return out;
        }
        if (n instanceof Ref r2) {
            return new Val[]{ref(cellAt(r2.key()))};
        }
        return new Val[]{eval(n)};
    }

    static final class Acc {
        final boolean isCount;
        Val firstErr;
        long sumL;              // running sum while it fits in a long
        BigInteger sumB;        // running sum once it has overflowed (null while sumL is valid)
        long count;
        long mn, mx;

        Acc(boolean isCount) { this.isCount = isCount; }

        void err(Val e) {
            if (!isCount && firstErr == null) firstErr = e;
        }

        void use(long x) {
            if (count == 0) {
                mn = x;
                mx = x;
            } else {
                mn = Math.min(mn, x);
                mx = Math.max(mx, x);
            }
            count++;
            if (sumB != null) {
                sumB = sumB.add(BigInteger.valueOf(x));
            } else {
                try {
                    sumL = Math.addExact(sumL, x);
                } catch (ArithmeticException e) {
                    sumB = BigInteger.valueOf(sumL).add(BigInteger.valueOf(x));
                }
            }
        }

        BigInteger total() {
            return sumB != null ? sumB : BigInteger.valueOf(sumL);
        }
    }

    static Val aggregate(String name, Node[] args) {
        Acc acc = new Acc(name.equals("COUNT"));
        for (Node n : args) {
            boolean direct = (n instanceof Rng) || (n instanceof Ref);
            for (Val v : argValues(n)) {
                if (v.kind == K_ERR) {
                    acc.err(v);
                } else if (direct) {
                    if (v.kind == K_NUM) acc.use(v.num);
                } else {
                    Val x = toNum(v);
                    if (x.kind == K_ERR) acc.err(x);
                    else acc.use(x.num);
                }
            }
        }
        if (acc.firstErr != null) return acc.firstErr;
        switch (name) {
            case "SUM":
                if (acc.sumB == null) return Val.num(acc.sumL);
                return acc.total().bitLength() > 63 ? Val.ERR_NUM : Val.num(acc.total().longValue());
            case "MIN":
                return Val.num(acc.count == 0 ? 0 : acc.mn);
            case "MAX":
                return Val.num(acc.count == 0 ? 0 : acc.mx);
            default:
                return Val.num(acc.count);
        }
    }

    static Val textJoin(Node[] args) {
        Val sepV = eval(args[0]);
        Val firstErr = sepV.kind == K_ERR ? sepV : null;
        ArrayList<String> parts = new ArrayList<>();
        for (int i = 1; i < args.length; i++) {
            for (Val v : argValues(args[i])) {
                if (v.kind == K_ERR) {
                    if (firstErr == null) firstErr = v;
                } else if (v.kind != K_EMPTY) {
                    parts.add(toText(v));
                }
            }
        }
        if (firstErr != null) return firstErr;
        return Val.txt(String.join(toText(sepV), parts));
    }

    static Val evalCall(Call c) {
        Node[] a = c.args();
        switch (c.name()) {
            case "IF": {
                Val t = truth(eval(a[0]));
                if (t.kind == K_ERR) return t;
                if (t.num != 0) return eval(a[1]);
                return a.length == 3 ? eval(a[2]) : Val.FALSE;
            }
            case "IFERROR": {
                Val x = eval(a[0]);
                return x.kind == K_ERR ? eval(a[1]) : x;
            }
            case "AND":
            case "OR": {
                boolean isAnd = c.name().equals("AND");
                for (Node n : a) {
                    Val t = truth(eval(n));
                    if (t.kind == K_ERR) return t;
                    if (isAnd && t.num == 0) return Val.FALSE;
                    if (!isAnd && t.num != 0) return Val.TRUE;
                }
                return Val.bool(isAnd);
            }
            case "NOT": {
                Val t = truth(eval(a[0]));
                if (t.kind == K_ERR) return t;
                return Val.bool(t.num == 0);
            }
            case "ABS": {
                Val x = eval(a[0]);
                if (x.kind == K_ERR) return x;
                Val n = toNum(x);
                if (n.kind == K_ERR) return n;
                if (n.num == Long.MIN_VALUE) return Val.ERR_NUM;
                return Val.num(Math.abs(n.num));
            }
            case "LEN": {
                Val x = eval(a[0]);
                if (x.kind == K_ERR) return x;
                String s = toText(x);
                return Val.num(s.codePointCount(0, s.length()));
            }
            case "UPPER": {
                Val x = eval(a[0]);
                if (x.kind == K_ERR) return x;
                char[] cs = toText(x).toCharArray();
                for (int i = 0; i < cs.length; i++) {
                    if (cs[i] >= 'a' && cs[i] <= 'z') cs[i] = (char) (cs[i] - 32);
                }
                return Val.txt(new String(cs));
            }
            case "MID": {
                Val t = eval(a[0]);
                Val s = eval(a[1]);
                Val k = eval(a[2]);
                if (t.kind == K_ERR) return t;
                if (s.kind == K_ERR) return s;
                if (k.kind == K_ERR) return k;
                Val sn = toNum(s);
                if (sn.kind == K_ERR) return sn;
                Val kn = toNum(k);
                if (kn.kind == K_ERR) return kn;
                if (sn.num < 1 || kn.num < 0) return Val.ERR_VALUE;
                int[] cps = toText(t).codePoints().toArray();
                long from = sn.num - 1;
                if (from >= cps.length) return Val.txt("");
                long avail = cps.length - from;
                long take = Math.min(kn.num, avail);
                return Val.txt(new String(cps, (int) from, (int) take));
            }
            case "SUM":
            case "MIN":
            case "MAX":
            case "COUNT":
                return aggregate(c.name(), a);
            case "TEXTJOIN":
                return textJoin(a);
            default:
                return Val.ERR_SYNTAX;
        }
    }

    // ------------------------------------------------------------- commands

    static void setCell(int key, String content) {
        epoch++;
        snapDirty = true;
        if (content.isEmpty()) {
            cells.remove(key);
            return;
        }
        Cell c = new Cell();
        if (content.charAt(0) == '=') {
            try {
                c.ast = Parser.parseFormula(content.substring(1));
            } catch (Syn e) {
                c.lit = Val.ERR_SYNTAX;
            }
        } else if (isWhole(content)) {
            c.lit = parseWhole(content);
        } else {
            c.lit = Val.txt(content);
        }
        cells.put(key, c);
    }

    static String format(Val v) {
        switch (v.kind) {
            case K_NUM: return Long.toString(v.num);
            case K_TXT: return v.str;
            case K_BOOL: return v.num != 0 ? "TRUE" : "FALSE";
            case K_ERR: return v.err;
            default: return "";
        }
    }

    static void handleLine(String line, BufferedWriter out) throws IOException {
        if (line.startsWith("SET ")) {
            String rest = line.substring(4);
            int sp = rest.indexOf(' ');
            String name = sp < 0 ? rest : rest.substring(0, sp);
            String content = sp < 0 ? "" : rest.substring(sp + 1);
            int key = cellNameKey(name);
            if (key >= 0) setCell(key, content);
        } else if (line.startsWith("GET ")) {
            int key = cellNameKey(line.substring(4).trim());
            Val v = key >= 0 ? ref(cellAt(key)) : Val.EMPTY;
            out.write(format(v));
            out.write('\n');
        } else if (line.trim().equals("DUMP")) {
            for (var e : cells.entrySet()) {
                int key = e.getKey();
                Val v = ref(e.getValue());
                out.write(colName(key % 1000));
                out.write(Integer.toString(key / 1000));
                out.write(": ");
                out.write(format(v));
                out.write('\n');
            }
        }
    }

    static void run() throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        BufferedWriter out = new BufferedWriter(new OutputStreamWriter(System.out, StandardCharsets.UTF_8));
        String line;
        while ((line = in.readLine()) != null) {
            handleLine(line, out);
        }
        out.flush();
    }

    public static void main(String[] args) throws Exception {
        // Run on a thread with a large stack: long reference chains recurse deeply.
        Thread t = new Thread(null, () -> {
            try {
                run();
            } catch (IOException e) {
                throw new UncheckedIOException(e);
            }
        }, "main-eval", 512L * 1024 * 1024);
        t.start();
        t.join();
    }
}
