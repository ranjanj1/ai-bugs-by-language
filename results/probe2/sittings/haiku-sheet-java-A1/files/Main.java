import java.io.BufferedReader;
import java.io.BufferedWriter;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.io.UncheckedIOException;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.NavigableMap;
import java.util.TreeMap;

public class Main {

    // ======================================================================
    // Values
    // ======================================================================

    static final int K_NUM = 0, K_TXT = 1, K_BOOL = 2, K_EMPTY = 3, K_ERR = 4;

    static final class Val {
        final int k;
        final long n;     // number, or 1/0 for truth values
        final String s;   // text, or error text such as "#NUM!"

        Val(int k, long n, String s) {
            this.k = k;
            this.n = n;
            this.s = s;
        }
    }

    static final Val EMPTY = new Val(K_EMPTY, 0, null);
    static final Val TRUE_V = new Val(K_BOOL, 1, null);
    static final Val FALSE_V = new Val(K_BOOL, 0, null);
    static final Val ERR_NUM = new Val(K_ERR, 0, "#NUM!");
    static final Val ERR_VALUE = new Val(K_ERR, 0, "#VALUE!");
    static final Val ERR_DIV0 = new Val(K_ERR, 0, "#DIV/0!");
    static final Val ERR_CYCLE = new Val(K_ERR, 0, "#CYCLE!");
    static final Val ERR_SYNTAX = new Val(K_ERR, 0, "#SYNTAX!");

    static Val num(long x) {
        return new Val(K_NUM, x, null);
    }

    static Val txt(String s) {
        return new Val(K_TXT, 0, s);
    }

    static Val bool(boolean b) {
        return b ? TRUE_V : FALSE_V;
    }

    static final class SyntaxErr extends RuntimeException {
        SyntaxErr() {
            super(null, null, false, false);
        }
    }

    // ======================================================================
    // Cell names and whole-number text
    // ======================================================================

    // Cell key = row << 10 | col, so ascending key order is row by row, then column.
    static int cellKey(String s) {
        int len = s.length();
        int p = 0;
        while (p < len && p < 2 && s.charAt(p) >= 'A' && s.charAt(p) <= 'Z') p++;
        if (p == 0 || p == len) return -1;
        if (len - p > 3) return -1;
        char first = s.charAt(p);
        if (first < '1' || first > '9') return -1;
        int row = 0;
        for (int i = p; i < len; i++) {
            char d = s.charAt(i);
            if (d < '0' || d > '9') return -1;
            row = row * 10 + (d - '0');
        }
        int col;
        if (p == 1) {
            col = s.charAt(0) - 'A' + 1;
        } else {
            col = (s.charAt(0) - 'A' + 1) * 26 + (s.charAt(1) - 'A' + 1);
        }
        return (row << 10) | col;
    }

    static String cellName(int key) {
        int row = key >> 10;
        int col = key & 1023;
        StringBuilder sb = new StringBuilder();
        int c = col;
        while (c > 0) {
            c--;
            sb.append((char) ('A' + c % 26));
            c /= 26;
        }
        sb.reverse();
        sb.append(row);
        return sb.toString();
    }

    static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    static boolean isLetter(char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    }

    // Optional minus sign followed by one or more digits.
    static boolean isIntForm(String s) {
        int n = s.length();
        int i = 0;
        if (n > 0 && s.charAt(0) == '-') i = 1;
        if (i >= n) return false;
        for (int j = i; j < n; j++) {
            if (!isDigit(s.charAt(j))) return false;
        }
        return true;
    }

    // Caller guarantees isIntForm(s).
    static Val parseIntText(String s) {
        BigInteger b = new BigInteger(s);
        if (b.bitLength() > 63) return ERR_NUM;
        return num(b.longValue());
    }

    // ======================================================================
    // Conversions
    // ======================================================================

    static Val toNum(Val v) {
        switch (v.k) {
            case K_NUM:
                return v;
            case K_EMPTY:
                return num(0);
            case K_BOOL:
                return num(v.n);
            case K_TXT:
                if (!isIntForm(v.s)) return ERR_VALUE;
                return parseIntText(v.s);
            default:
                return v;
        }
    }

    static Val truthVal(Val v) {
        switch (v.k) {
            case K_BOOL:
                return v;
            case K_NUM:
                return bool(v.n != 0);
            case K_EMPTY:
                return FALSE_V;
            case K_TXT:
                return ERR_VALUE;
            default:
                return v;
        }
    }

    // Text form used by &, LEN, UPPER, TEXTJOIN, MID and for output.
    static String textOf(Val v) {
        switch (v.k) {
            case K_NUM:
                return Long.toString(v.n);
            case K_TXT:
                return v.s;
            case K_BOOL:
                return v.n != 0 ? "TRUE" : "FALSE";
            case K_ERR:
                return v.s;
            default:
                return "";
        }
    }

    // ======================================================================
    // Operators
    // ======================================================================

    static Val concat(Val a, Val b) {
        if (a.k == K_ERR) return a;
        if (b.k == K_ERR) return b;
        return txt(textOf(a) + textOf(b));
    }

    static int cpCompare(String a, String b) {
        int i = 0, j = 0;
        while (i < a.length() && j < b.length()) {
            int ca = a.codePointAt(i);
            int cb = b.codePointAt(j);
            if (ca != cb) return ca < cb ? -1 : 1;
            i += Character.charCount(ca);
            j += Character.charCount(cb);
        }
        boolean aRest = i < a.length();
        boolean bRest = j < b.length();
        if (aRest == bRest) return 0;
        return aRest ? 1 : -1;
    }

    static Val defaultOf(int k) {
        if (k == K_NUM) return num(0);
        if (k == K_TXT) return txt("");
        return FALSE_V;
    }

    // Both values are non-error. Ranks: number < text < truth value.
    static int cmp(Val a, Val b) {
        if (a.k == K_EMPTY && b.k == K_EMPTY) return 0;
        if (a.k == K_EMPTY) a = defaultOf(b.k);
        else if (b.k == K_EMPTY) b = defaultOf(a.k);
        if (a.k != b.k) return a.k < b.k ? -1 : 1;
        if (a.k == K_TXT) return cpCompare(a.s, b.s);
        return Long.compare(a.n, b.n);
    }

    static Val compareOp(String op, Val a, Val b) {
        if (a.k == K_ERR) return a;
        if (b.k == K_ERR) return b;
        int c = cmp(a, b);
        switch (op) {
            case "=":
                return bool(c == 0);
            case "<>":
                return bool(c != 0);
            case "<":
                return bool(c < 0);
            case "<=":
                return bool(c <= 0);
            case ">":
                return bool(c > 0);
            default:
                return bool(c >= 0);
        }
    }

    // Floor division of exact integers.
    static BigInteger floorQuot(BigInteger a, BigInteger b) {
        BigInteger[] qr = a.divideAndRemainder(b);
        BigInteger q = qr[0];
        if (qr[1].signum() != 0 && qr[1].signum() != b.signum()) {
            q = q.subtract(BigInteger.ONE);
        }
        return q;
    }

    static Val power(long p, long q) {
        if (q < 0) return ERR_NUM;
        if (p == 0) return num(q == 0 ? 1 : 0);
        if (p == 1) return num(1);
        if (p == -1) return num((q & 1L) == 0 ? 1 : -1);
        if (q > 64) return ERR_NUM;
        BigInteger r = BigInteger.valueOf(p).pow((int) q);
        if (r.bitLength() > 63) return ERR_NUM;
        return num(r.longValue());
    }

    static Val arith(char op, Val a, Val b) {
        if (a.k == K_ERR) return a;
        if (b.k == K_ERR) return b;
        Val x = toNum(a);
        if (x.k == K_ERR) return x;
        Val y = toNum(b);
        if (y.k == K_ERR) return y;
        long p = x.n, q = y.n;
        switch (op) {
            case '+':
                try {
                    return num(Math.addExact(p, q));
                } catch (ArithmeticException e) {
                    return ERR_NUM;
                }
            case '-':
                try {
                    return num(Math.subtractExact(p, q));
                } catch (ArithmeticException e) {
                    return ERR_NUM;
                }
            case '*':
                try {
                    return num(Math.multiplyExact(p, q));
                } catch (ArithmeticException e) {
                    return ERR_NUM;
                }
            case '/': {
                if (q == 0) return ERR_DIV0;
                BigInteger quo = floorQuot(BigInteger.valueOf(p), BigInteger.valueOf(q));
                if (quo.bitLength() > 63) return ERR_NUM;
                return num(quo.longValue());
            }
            case '%': {
                if (q == 0) return ERR_DIV0;
                BigInteger bp = BigInteger.valueOf(p);
                BigInteger bq = BigInteger.valueOf(q);
                BigInteger quo = floorQuot(bp, bq);
                BigInteger rem = bp.subtract(bq.multiply(quo));
                if (rem.bitLength() > 63) return ERR_NUM;
                return num(rem.longValue());
            }
            default:
                return power(p, q);
        }
    }

    static Val unary(char op, Val a) {
        if (a.k == K_ERR) return a;
        Val x = toNum(a);
        if (x.k == K_ERR) return x;
        if (op == '+') return x;
        if (x.n == Long.MIN_VALUE) return ERR_NUM;
        return num(-x.n);
    }

    // ======================================================================
    // AST
    // ======================================================================

    static abstract class Node {
        abstract Val eval();
    }

    static final class Lit extends Node {
        final Val v;

        Lit(Val v) {
            this.v = v;
        }

        Val eval() {
            return v;
        }
    }

    static final class Ref extends Node {
        final int key;

        Ref(int key) {
            this.key = key;
        }

        Val eval() {
            return cellValue(key);
        }
    }

    static final class Un extends Node {
        final char op;
        final Node a;

        Un(char op, Node a) {
            this.op = op;
            this.a = a;
        }

        Val eval() {
            return unary(op, a.eval());
        }
    }

    static final class Bin extends Node {
        final String op;
        final Node a, b;

        Bin(String op, Node a, Node b) {
            this.op = op;
            this.a = a;
            this.b = b;
        }

        Val eval() {
            Val x = a.eval();
            Val y = b.eval();
            switch (op) {
                case "&":
                    return concat(x, y);
                case "=":
                case "<>":
                case "<":
                case "<=":
                case ">":
                case ">=":
                    return compareOp(op, x, y);
                default:
                    return arith(op.charAt(0), x, y);
            }
        }
    }

    // An argument of a function: either an expression, or a range (a bare cell is a 1x1 range).
    static final class Arg {
        final Node expr;
        final int r1, r2, c1, c2;

        Arg(Node expr, int r1, int r2, int c1, int c2) {
            this.expr = expr;
            this.r1 = r1;
            this.r2 = r2;
            this.c1 = c1;
            this.c2 = c2;
        }

        static Arg ofExpr(Node e) {
            return new Arg(e, 0, 0, 0, 0);
        }

        static Arg ofRange(int k1, int k2) {
            int ra = k1 >> 10, ca = k1 & 1023;
            int rb = k2 >> 10, cb = k2 & 1023;
            return new Arg(null, Math.min(ra, rb), Math.max(ra, rb), Math.min(ca, cb), Math.max(ca, cb));
        }
    }

    static final class Evald {
        final Val[] ev;            // value for expression arguments, null for ranges
        final List<List<Val>> rv;  // non-empty cell values for range arguments, null for expressions

        Evald(int n) {
            ev = new Val[n];
            rv = new ArrayList<>(n);
        }
    }

    static final class Call extends Node {
        final String name;
        final List<Arg> args;

        Call(String name, List<Arg> args) {
            this.name = name;
            this.args = args;
        }

        Val eval() {
            switch (name) {
                case "IF": {
                    Val c = truthVal(args.get(0).expr.eval());
                    if (c.k == K_ERR) return c;
                    if (c.n != 0) return args.get(1).expr.eval();
                    if (args.size() == 3) return args.get(2).expr.eval();
                    return FALSE_V;
                }
                case "IFERROR": {
                    Val x = args.get(0).expr.eval();
                    if (x.k != K_ERR) return x;
                    return args.get(1).expr.eval();
                }
                case "AND": {
                    for (Arg a : args) {
                        Val t = truthVal(a.expr.eval());
                        if (t.k == K_ERR) return t;
                        if (t.n == 0) return FALSE_V;
                    }
                    return TRUE_V;
                }
                case "OR": {
                    for (Arg a : args) {
                        Val t = truthVal(a.expr.eval());
                        if (t.k == K_ERR) return t;
                        if (t.n != 0) return TRUE_V;
                    }
                    return FALSE_V;
                }
                case "NOT": {
                    Val t = truthVal(args.get(0).expr.eval());
                    if (t.k == K_ERR) return t;
                    return bool(t.n == 0);
                }
                case "ABS": {
                    Val v = args.get(0).expr.eval();
                    if (v.k == K_ERR) return v;
                    Val x = toNum(v);
                    if (x.k == K_ERR) return x;
                    if (x.n == Long.MIN_VALUE) return ERR_NUM;
                    return num(Math.abs(x.n));
                }
                case "LEN": {
                    Val v = args.get(0).expr.eval();
                    if (v.k == K_ERR) return v;
                    String s = textOf(v);
                    return num(s.codePointCount(0, s.length()));
                }
                case "UPPER": {
                    Val v = args.get(0).expr.eval();
                    if (v.k == K_ERR) return v;
                    char[] cs = textOf(v).toCharArray();
                    for (int i = 0; i < cs.length; i++) {
                        if (cs[i] >= 'a' && cs[i] <= 'z') cs[i] = (char) (cs[i] - 32);
                    }
                    return txt(new String(cs));
                }
                case "MID": {
                    Val vt = args.get(0).expr.eval();
                    Val vs = args.get(1).expr.eval();
                    Val vc = args.get(2).expr.eval();
                    if (vt.k == K_ERR) return vt;
                    if (vs.k == K_ERR) return vs;
                    if (vc.k == K_ERR) return vc;
                    Val st = toNum(vs);
                    if (st.k == K_ERR) return st;
                    Val ct = toNum(vc);
                    if (ct.k == K_ERR) return ct;
                    if (st.n < 1 || ct.n < 0) return ERR_VALUE;
                    String s = textOf(vt);
                    int cpLen = s.codePointCount(0, s.length());
                    if (st.n > cpLen) return txt("");
                    long startIdx = st.n - 1;   // 0 <= startIdx < cpLen
                    long take = Math.min(ct.n, cpLen - startIdx);
                    int begin = s.offsetByCodePoints(0, (int) startIdx);
                    int end = s.offsetByCodePoints(begin, (int) take);
                    return txt(s.substring(begin, end));
                }
                case "TEXTJOIN":
                    return evalTextJoin(args);
                default:
                    return evalAgg(name, args);   // SUM, MIN, MAX, COUNT
            }
        }
    }

    // Evaluates all arguments left to right (ranges visit their non-empty cells by row, then column).
    static Evald evalArgs(List<Arg> args) {
        int n = args.size();
        Evald e = new Evald(n);
        for (int i = 0; i < n; i++) {
            Arg a = args.get(i);
            if (a.expr != null) {
                e.ev[i] = a.expr.eval();
                e.rv.add(null);
            } else {
                e.rv.add(rangeValues(a.r1, a.r2, a.c1, a.c2));
            }
        }
        return e;
    }

    // Leftmost error among the argument values (expression values and range cells).
    static Val firstError(Evald e) {
        int n = e.ev.length;
        for (int i = 0; i < n; i++) {
            if (e.ev[i] != null) {
                if (e.ev[i].k == K_ERR) return e.ev[i];
            } else {
                for (Val v : e.rv.get(i)) {
                    if (v.k == K_ERR) return v;
                }
            }
        }
        return null;
    }

    static Val evalAgg(String name, List<Arg> args) {
        Evald e = evalArgs(args);
        int n = args.size();
        if (!name.equals("COUNT")) {
            Val err = firstError(e);
            if (err != null) return err;
        }
        if (name.equals("SUM")) {
            BigInteger total = BigInteger.ZERO;
            for (int i = 0; i < n; i++) {
                if (e.ev[i] != null) {
                    Val x = toNum(e.ev[i]);
                    if (x.k == K_ERR) return x;
                    total = total.add(BigInteger.valueOf(x.n));
                } else {
                    for (Val v : e.rv.get(i)) {
                        if (v.k == K_NUM) total = total.add(BigInteger.valueOf(v.n));
                    }
                }
            }
            if (total.bitLength() > 63) return ERR_NUM;
            return num(total.longValue());
        }
        if (name.equals("MIN") || name.equals("MAX")) {
            boolean isMin = name.equals("MIN");
            boolean any = false;
            long best = 0;
            for (int i = 0; i < n; i++) {
                if (e.ev[i] != null) {
                    Val x = toNum(e.ev[i]);
                    if (x.k == K_ERR) return x;
                    if (!any || (isMin ? x.n < best : x.n > best)) best = x.n;
                    any = true;
                } else {
                    for (Val v : e.rv.get(i)) {
                        if (v.k == K_NUM) {
                            if (!any || (isMin ? v.n < best : v.n > best)) best = v.n;
                            any = true;
                        }
                    }
                }
            }
            return num(any ? best : 0);
        }
        // COUNT: errors are ignored, not passed on.
        long cnt = 0;
        for (int i = 0; i < n; i++) {
            if (e.ev[i] != null) {
                if (toNum(e.ev[i]).k == K_NUM) cnt++;
            } else {
                for (Val v : e.rv.get(i)) {
                    if (v.k == K_NUM) cnt++;
                }
            }
        }
        return num(cnt);
    }

    static Val evalTextJoin(List<Arg> args) {
        Evald e = evalArgs(args);
        Val err = firstError(e);
        if (err != null) return err;
        String sep = textOf(e.ev[0]);
        StringBuilder sb = new StringBuilder();
        boolean first = true;
        for (int i = 1; i < args.size(); i++) {
            if (e.ev[i] != null) {
                if (e.ev[i].k != K_EMPTY) {
                    if (!first) sb.append(sep);
                    sb.append(textOf(e.ev[i]));
                    first = false;
                }
            } else {
                for (Val v : e.rv.get(i)) {
                    if (v.k != K_EMPTY) {
                        if (!first) sb.append(sep);
                        sb.append(textOf(v));
                        first = false;
                    }
                }
            }
        }
        return txt(sb.toString());
    }

    // ======================================================================
    // Tokenizer and parser
    // ======================================================================

    static final int T_NUM = 0, T_STR = 1, T_CELL = 2, T_WORD = 3, T_OP = 4,
            T_LP = 5, T_RP = 6, T_COMMA = 7, T_COLON = 8, T_END = 9;

    static final class Tok {
        final int t;
        final String s;
        final int key;

        Tok(int t, String s, int key) {
            this.t = t;
            this.s = s;
            this.key = key;
        }
    }

    static List<Tok> tokenize(String f) {
        List<Tok> out = new ArrayList<>();
        int n = f.length();
        int i = 0;
        while (i < n) {
            char c = f.charAt(i);
            if (c == ' ' || c == '\t') {
                i++;
            } else if (isDigit(c)) {
                int j = i;
                while (j < n && isDigit(f.charAt(j))) j++;
                out.add(new Tok(T_NUM, f.substring(i, j), 0));
                i = j;
            } else if (isLetter(c)) {
                int j = i;
                while (j < n && isLetter(f.charAt(j))) j++;
                int k = j;
                while (k < n && isDigit(f.charAt(k))) k++;
                if (k > j) {
                    String name = f.substring(i, k);
                    int key = cellKey(name);
                    if (key < 0) throw new SyntaxErr();
                    out.add(new Tok(T_CELL, name, key));
                } else {
                    out.add(new Tok(T_WORD, f.substring(i, j), 0));
                }
                i = k;
            } else if (c == '"') {
                StringBuilder sb = new StringBuilder();
                int j = i + 1;
                boolean closed = false;
                while (j < n) {
                    char d = f.charAt(j);
                    if (d == '"') {
                        if (j + 1 < n && f.charAt(j + 1) == '"') {
                            sb.append('"');
                            j += 2;
                        } else {
                            closed = true;
                            j++;
                            break;
                        }
                    } else {
                        sb.append(d);
                        j++;
                    }
                }
                if (!closed) throw new SyntaxErr();
                out.add(new Tok(T_STR, sb.toString(), 0));
                i = j;
            } else if (c == '<' && i + 1 < n && f.charAt(i + 1) == '>') {
                out.add(new Tok(T_OP, "<>", 0));
                i += 2;
            } else if (c == '<' && i + 1 < n && f.charAt(i + 1) == '=') {
                out.add(new Tok(T_OP, "<=", 0));
                i += 2;
            } else if (c == '>' && i + 1 < n && f.charAt(i + 1) == '=') {
                out.add(new Tok(T_OP, ">=", 0));
                i += 2;
            } else {
                switch (c) {
                    case '=':
                    case '+':
                    case '-':
                    case '*':
                    case '/':
                    case '%':
                    case '^':
                    case '&':
                    case '<':
                    case '>':
                        out.add(new Tok(T_OP, String.valueOf(c), 0));
                        break;
                    case '(':
                        out.add(new Tok(T_LP, "(", 0));
                        break;
                    case ')':
                        out.add(new Tok(T_RP, ")", 0));
                        break;
                    case ',':
                        out.add(new Tok(T_COMMA, ",", 0));
                        break;
                    case ':':
                        out.add(new Tok(T_COLON, ":", 0));
                        break;
                    default:
                        throw new SyntaxErr();
                }
                i++;
            }
        }
        out.add(new Tok(T_END, "", 0));
        return out;
    }

    static final class Parser {
        final List<Tok> toks;
        int p = 0;

        Parser(List<Tok> toks) {
            this.toks = toks;
        }

        Tok peek() {
            return toks.get(p);
        }

        Tok peekAt(int k) {
            return toks.get(Math.min(p + k, toks.size() - 1));
        }

        Tok next() {
            Tok t = toks.get(p);
            if (t.t != T_END) p++;
            return t;
        }

        static boolean isOp(Tok t, String s) {
            return t.t == T_OP && t.s.equals(s);
        }

        Node parseTop() {
            Node e = parseCmp();
            if (peek().t != T_END) throw new SyntaxErr();
            return e;
        }

        Node parseCmp() {
            Node l = parseConcat();
            while (peek().t == T_OP) {
                String s = peek().s;
                if (!(s.equals("=") || s.equals("<>") || s.equals("<") || s.equals("<=")
                        || s.equals(">") || s.equals(">="))) {
                    break;
                }
                p++;
                Node r = parseConcat();
                l = new Bin(s, l, r);
            }
            return l;
        }

        Node parseConcat() {
            Node l = parseAdd();
            while (isOp(peek(), "&")) {
                p++;
                Node r = parseAdd();
                l = new Bin("&", l, r);
            }
            return l;
        }

        Node parseAdd() {
            Node l = parseMul();
            while (isOp(peek(), "+") || isOp(peek(), "-")) {
                String s = next().s;
                Node r = parseMul();
                l = new Bin(s, l, r);
            }
            return l;
        }

        Node parseMul() {
            Node l = parseUnary();
            while (isOp(peek(), "*") || isOp(peek(), "/") || isOp(peek(), "%")) {
                String s = next().s;
                Node r = parseUnary();
                l = new Bin(s, l, r);
            }
            return l;
        }

        Node parseUnary() {
            Tok t = peek();
            if (isOp(t, "+") || isOp(t, "-")) {
                p++;
                return new Un(t.s.charAt(0), parseUnary());
            }
            return parsePow();
        }

        // Right-associative; the right operand may carry signs.
        Node parsePow() {
            Node base = parsePrimary();
            if (isOp(peek(), "^")) {
                p++;
                return new Bin("^", base, parsePowRhs());
            }
            return base;
        }

        Node parsePowRhs() {
            Tok t = peek();
            if (isOp(t, "+") || isOp(t, "-")) {
                p++;
                return new Un(t.s.charAt(0), parsePowRhs());
            }
            return parsePow();
        }

        Node parsePrimary() {
            Tok t = next();
            switch (t.t) {
                case T_NUM: {
                    BigInteger b = new BigInteger(t.s);
                    if (b.bitLength() > 63) return new Lit(ERR_NUM);
                    return new Lit(num(b.longValue()));
                }
                case T_STR:
                    return new Lit(txt(t.s));
                case T_CELL:
                    return new Ref(t.key);
                case T_LP: {
                    Node e = parseCmp();
                    if (next().t != T_RP) throw new SyntaxErr();
                    return e;
                }
                case T_WORD: {
                    if (peek().t == T_LP) {
                        p++;
                        return parseCall(t.s);
                    }
                    String u = t.s.toUpperCase(Locale.ROOT);
                    if (u.equals("TRUE")) return new Lit(TRUE_V);
                    if (u.equals("FALSE")) return new Lit(FALSE_V);
                    throw new SyntaxErr();
                }
                default:
                    throw new SyntaxErr();
            }
        }

        Node parseCall(String name) {
            String u = name.toUpperCase(Locale.ROOT);
            int min = 0, max = 0;
            boolean ranges = false;
            switch (u) {
                case "SUM":
                case "MIN":
                case "MAX":
                case "COUNT":
                    min = 1;
                    max = Integer.MAX_VALUE;
                    ranges = true;
                    break;
                case "TEXTJOIN":
                    min = 2;
                    max = Integer.MAX_VALUE;
                    ranges = true;
                    break;
                case "AND":
                case "OR":
                    min = 1;
                    max = Integer.MAX_VALUE;
                    break;
                case "IF":
                    min = 2;
                    max = 3;
                    break;
                case "IFERROR":
                    min = 2;
                    max = 2;
                    break;
                case "NOT":
                case "ABS":
                case "LEN":
                case "UPPER":
                    min = 1;
                    max = 1;
                    break;
                case "MID":
                    min = 3;
                    max = 3;
                    break;
                default:
                    throw new SyntaxErr();
            }
            List<Arg> args = new ArrayList<>();
            if (peek().t == T_RP) {
                p++;
            } else {
                while (true) {
                    boolean rangeOk = ranges && !(u.equals("TEXTJOIN") && args.isEmpty());
                    args.add(parseArg(rangeOk));
                    Tok t = next();
                    if (t.t == T_COMMA) continue;
                    if (t.t == T_RP) break;
                    throw new SyntaxErr();
                }
            }
            if (args.size() < min || args.size() > max) throw new SyntaxErr();
            return new Call(u, args);
        }

        Arg parseArg(boolean rangeOk) {
            Tok t0 = peek();
            if (t0.t == T_CELL) {
                Tok t1 = peekAt(1);
                if (t1.t == T_COLON && peekAt(2).t == T_CELL
                        && (peekAt(3).t == T_COMMA || peekAt(3).t == T_RP)) {
                    if (!rangeOk) throw new SyntaxErr();
                    Tok t2 = peekAt(2);
                    p += 3;
                    return Arg.ofRange(t0.key, t2.key);
                }
                if (rangeOk && (t1.t == T_COMMA || t1.t == T_RP)) {
                    p++;
                    return Arg.ofRange(t0.key, t0.key);
                }
            }
            return Arg.ofExpr(parseCmp());
        }
    }

    // ======================================================================
    // Evaluation engine
    // ======================================================================

    // Cells are evaluated lazily with Tarjan's strongly-connected-components algorithm.
    // A cell whose SCC has a cycle (more than one member, or a self-reference) is #CYCLE!.
    // Requests to cells that are not yet finalized return #CYCLE!; such cells are always
    // in the same SCC as the requester, so the value is never seen outside a cycle.

    static final int S_UNVIS = 0, S_ON = 1, S_OPEN = 2, S_DONE = 3;

    static final class Cell {
        final int key;
        final String name;
        boolean isFormula;
        boolean syntaxErr;
        Node ast;
        Val constVal;
        int epoch = -1;      // evaluation epoch the state below belongs to
        int state = S_UNVIS;
        int index, low;
        boolean selfRef;
        Val value;

        Cell(int key) {
            this.key = key;
            this.name = cellName(key);
        }
    }

    static final TreeMap<Integer, Cell> cells = new TreeMap<>();
    static int epoch = 0;          // incremented by every SET
    static Cell curCell = null;    // formula currently being evaluated
    static int counter = 0;
    static final ArrayList<Cell> tstack = new ArrayList<>();

    // Value of a cell as requested by the formula currently being evaluated.
    static Val cellValue(int key) {
        Cell y = cells.get(key);
        if (y == null) return EMPTY;
        if (!y.isFormula) return y.constVal;
        if (y.epoch != epoch) {
            y.epoch = epoch;
            y.state = S_UNVIS;
        }
        if (y.state == S_DONE) return y.value;
        Cell x = curCell;
        if (y.state == S_UNVIS) {
            evaluate(y);
            if (y.state == S_DONE) return y.value;
            // Still open: y is in the same SCC as x.
            if (x != null) x.low = Math.min(x.low, y.low);
            return ERR_CYCLE;
        }
        // y is on the Tarjan stack (in progress or finished but not yet closed).
        if (x != null) {
            if (x == y) x.selfRef = true;
            x.low = Math.min(x.low, y.index);
        }
        return ERR_CYCLE;
    }

    static Val computeFormula(Cell y) {
        if (y.syntaxErr) return ERR_SYNTAX;
        Val v = y.ast.eval();
        if (v.k == K_EMPTY) return num(0);
        return v;
    }

    static void evaluate(Cell y) {
        y.state = S_ON;
        y.index = counter;
        y.low = counter;
        counter++;
        y.selfRef = false;
        tstack.add(y);
        Cell saved = curCell;
        curCell = y;
        Val v = computeFormula(y);
        curCell = saved;
        if (y.low == y.index) {
            int pos = tstack.size() - 1;
            while (tstack.get(pos) != y) pos--;
            boolean cyclic = (tstack.size() - pos) > 1 || y.selfRef;
            for (int i = pos; i < tstack.size(); i++) {
                Cell m = tstack.get(i);
                m.state = S_DONE;
                m.value = cyclic ? ERR_CYCLE : v;
            }
            tstack.subList(pos, tstack.size()).clear();
        } else {
            y.state = S_OPEN;
        }
    }

    // Value of a cell for GET and DUMP (top-level request).
    static Val topValue(int key) {
        Cell y = cells.get(key);
        if (y == null) return EMPTY;
        if (!y.isFormula) return y.constVal;
        if (y.epoch != epoch) {
            y.epoch = epoch;
            y.state = S_UNVIS;
        }
        if (y.state == S_DONE) return y.value;
        tstack.clear();
        counter = 0;
        curCell = null;
        evaluate(y);
        return y.state == S_DONE ? y.value : ERR_CYCLE;
    }

    static List<Val> rangeValues(int r1, int r2, int c1, int c2) {
        List<Integer> keys = new ArrayList<>();
        NavigableMap<Integer, Cell> sub = cells.subMap(r1 << 10, true, (r2 << 10) | 1023, true);
        for (int k : sub.keySet()) {
            int col = k & 1023;
            if (col >= c1 && col <= c2) keys.add(k);
        }
        List<Val> out = new ArrayList<>(keys.size());
        for (int k : keys) {
            out.add(cellValue(k));
        }
        return out;
    }

    // ======================================================================
    // Commands
    // ======================================================================

    static void doSet(String cellStr, String content) {
        int key = cellKey(cellStr);
        if (key < 0) return;
        epoch++;
        if (content.isEmpty()) {
            cells.remove(key);
            return;
        }
        Cell c = new Cell(key);
        if (content.charAt(0) == '=') {
            c.isFormula = true;
            try {
                c.ast = new Parser(tokenize(content.substring(1))).parseTop();
            } catch (SyntaxErr e) {
                c.syntaxErr = true;
            }
        } else if (isIntForm(content)) {
            c.constVal = parseIntText(content);
        } else {
            c.constVal = txt(content);
        }
        cells.put(key, c);
    }

    static void run() throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        BufferedWriter out = new BufferedWriter(new OutputStreamWriter(System.out, StandardCharsets.UTF_8));
        try {
            String line;
            while ((line = in.readLine()) != null) {
                if (line.startsWith("SET ")) {
                    String rest = line.substring(4);
                    int sp = rest.indexOf(' ');
                    String cellStr = sp < 0 ? rest : rest.substring(0, sp);
                    String content = sp < 0 ? "" : rest.substring(sp + 1);
                    doSet(cellStr, content);
                } else if (line.startsWith("GET ")) {
                    int key = cellKey(line.substring(4).trim());
                    String text = key < 0 ? "" : textOf(topValue(key));
                    out.write(text);
                    out.write('\n');
                } else if (line.trim().equals("DUMP")) {
                    for (Cell c : cells.values()) {
                        out.write(c.name);
                        out.write(": ");
                        out.write(textOf(topValue(c.key)));
                        out.write('\n');
                    }
                }
            }
        } finally {
            out.flush();
        }
    }

    public static void main(String[] args) throws InterruptedException {
        // Deep reference chains need deep recursion; run on a thread with a large stack.
        Thread worker = new Thread(null, () -> {
            try {
                run();
            } catch (IOException e) {
                throw new UncheckedIOException(e);
            }
        }, "worker", 256L * 1024 * 1024);
        worker.start();
        worker.join();
    }
}
