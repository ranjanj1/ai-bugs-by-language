import java.io.*;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.*;

public class Main {

    // ===================== errors =====================

    static final class SqlError extends RuntimeException {
        final String kind;

        SqlError(String kind) {
            super(kind, null, false, false);
            this.kind = kind;
        }
    }

    static SqlError syntax() { return new SqlError("SYNTAX"); }
    static SqlError nameErr() { return new SqlError("NAME"); }
    static SqlError valueErr() { return new SqlError("VALUE"); }

    // ===================== lexer =====================

    static final int T_ID = 0, T_KW = 1, T_NUM = 2, T_STR = 3, T_OP = 4, T_END = 5;

    static final Set<String> KEYWORDS = new HashSet<>(Arrays.asList(
            "TABLE", "INSERT", "VALUES", "SELECT", "DISTINCT", "FROM", "WHERE", "GROUP", "BY",
            "HAVING", "ORDER", "LIMIT", "OFFSET", "AS", "JOIN", "LEFT", "ON", "AND", "OR", "NOT",
            "IS", "NULL", "IN", "BETWEEN", "LIKE", "CASE", "WHEN", "THEN", "ELSE", "END", "ASC",
            "DESC", "COALESCE", "LENGTH", "UPPER", "ABS", "COUNT", "SUM", "MIN", "MAX"));

    static final BigInteger TWO63 = BigInteger.ONE.shiftLeft(63);

    static final class Tok {
        final int type;
        final String text; // KW: upper case; ID/NUM/OP: as written; STR: decoded value
        final String raw;  // source form, used for canonical (same tokens) comparison

        Tok(int type, String text, String raw) {
            this.type = type;
            this.text = text;
            this.raw = raw;
        }
    }

    static boolean isSpace(char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == 11;
    }

    static boolean isLetter(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    static List<Tok> lex(String s) {
        List<Tok> out = new ArrayList<>();
        int i = 0;
        int n = s.length();
        while (true) {
            while (i < n && isSpace(s.charAt(i))) i++;
            if (i >= n) break;
            char c = s.charAt(i);
            if (isLetter(c)) {
                int j = i + 1;
                while (j < n && (isLetter(s.charAt(j)) || isDigit(s.charAt(j)) || s.charAt(j) == '_')) j++;
                String w = s.substring(i, j);
                String up = w.toUpperCase(Locale.ROOT);
                if (KEYWORDS.contains(up)) out.add(new Tok(T_KW, up, up));
                else out.add(new Tok(T_ID, w, w));
                i = j;
            } else if (isDigit(c)) {
                int j = i + 1;
                while (j < n && isDigit(s.charAt(j))) j++;
                String d = s.substring(i, j);
                out.add(new Tok(T_NUM, d, d));
                i = j;
            } else if (c == '\'') {
                StringBuilder sb = new StringBuilder();
                int j = i + 1;
                boolean closed = false;
                while (j < n) {
                    char d = s.charAt(j);
                    if (d == '\'') {
                        if (j + 1 < n && s.charAt(j + 1) == '\'') {
                            sb.append('\'');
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
                if (!closed) throw syntax();
                out.add(new Tok(T_STR, sb.toString(), s.substring(i, j)));
                i = j;
            } else {
                String op = null;
                if (i + 1 < n) {
                    String two = s.substring(i, i + 2);
                    if (two.equals("<>") || two.equals("<=") || two.equals(">=") || two.equals("||")) op = two;
                }
                if (op == null && "(),.*+-/%=<>".indexOf(c) >= 0) op = String.valueOf(c);
                if (op == null) throw syntax();
                out.add(new Tok(T_OP, op, op));
                i += op.length();
            }
        }
        out.add(new Tok(T_END, "", ""));
        return out;
    }

    // ===================== expressions =====================

    static final int E_LIT = 0, E_COL = 1, E_NEG = 2, E_NOT = 3, E_BIN = 4, E_AND = 5, E_OR = 6,
            E_ISNULL = 7, E_IN = 8, E_BETWEEN = 9, E_LIKE = 10, E_CASE = 11, E_FUNC = 12, E_AGG = 13;

    static final class Expr {
        final int kind;
        Object lit;          // E_LIT
        String qual;         // E_COL qualifier (alias) or null
        String name;         // E_COL column name; E_FUNC/E_AGG function name (upper case)
        int idx = -1;        // E_COL index in the combined row
        String op;           // E_BIN operator
        boolean neg;         // NOT form of ISNULL / IN / BETWEEN / LIKE
        boolean distinct;    // COUNT(DISTINCT x)
        boolean star;        // COUNT(*)
        Expr a, b, c;        // children
        List<Expr> list = new ArrayList<>();    // IN list, function args, CASE conditions
        List<Expr> results = new ArrayList<>(); // CASE results
        Expr elseE;          // CASE ELSE
        String canon = "";   // canonical token text, used for GROUP BY matching

        Expr(int kind) {
            this.kind = kind;
        }
    }

    static Expr lit(Object v) {
        Expr e = new Expr(E_LIT);
        e.lit = v;
        return e;
    }

    static Expr bin(String op, Expr a, Expr b) {
        Expr e = new Expr(E_BIN);
        e.op = op;
        e.a = a;
        e.b = b;
        return e;
    }

    static List<Expr> kids(Expr e) {
        List<Expr> r = new ArrayList<>(4);
        if (e.a != null) r.add(e.a);
        if (e.b != null) r.add(e.b);
        if (e.c != null) r.add(e.c);
        r.addAll(e.list);
        r.addAll(e.results);
        if (e.elseE != null) r.add(e.elseE);
        return r;
    }

    // ===================== statements =====================

    static final class SrcDef {
        String table;
        String alias;
        Expr on;
        boolean left;
    }

    static final class Item {
        Expr e;
        String alias;
        String name; // output name used by ORDER BY, may be null
    }

    static final class OrdKey {
        Expr e;
        boolean desc;
        boolean singleNum;
        long numVal;
        boolean singleId;
        String idName;
        int itemIdx = -1;
    }

    static final class Select {
        boolean distinct;
        boolean star;
        List<Item> items = new ArrayList<>();
        List<SrcDef> srcs = new ArrayList<>();
        Expr where;
        boolean hasGroup;
        List<Expr> groupBy = new ArrayList<>();
        Expr having;
        List<OrdKey> order = new ArrayList<>();
        boolean hasLimit;
        long limit;
        long offset;
    }

    static final class Table {
        final String name;
        final List<String> cols;
        final List<Object[]> rows = new ArrayList<>();

        Table(String name, List<String> cols) {
            this.name = name;
            this.cols = cols;
        }
    }

    static final class Src {
        String alias;
        Table tbl;
        int offset;
    }

    static final class OutRow {
        final Object[] vals;
        final Object[] keys;

        OutRow(Object[] vals, Object[] keys) {
            this.vals = vals;
            this.keys = keys;
        }
    }

    // ===================== parser =====================

    static final class Parser {
        final List<Tok> t;
        int p = 0;
        boolean aggOk = false; // aggregates allowed in the clause being parsed

        Parser(List<Tok> t) {
            this.t = t;
        }

        Tok peek() {
            return t.get(p);
        }

        Tok peekAt(int k) {
            return t.get(Math.min(p + k, t.size() - 1));
        }

        boolean isKw(String k) {
            Tok x = t.get(p);
            return x.type == T_KW && x.text.equals(k);
        }

        boolean isOp(String o) {
            Tok x = t.get(p);
            return x.type == T_OP && x.text.equals(o);
        }

        boolean acceptKw(String k) {
            if (isKw(k)) {
                p++;
                return true;
            }
            return false;
        }

        boolean acceptOp(String o) {
            if (isOp(o)) {
                p++;
                return true;
            }
            return false;
        }

        void expectKw(String k) {
            if (!acceptKw(k)) throw syntax();
        }

        void expectOp(String o) {
            if (!acceptOp(o)) throw syntax();
        }

        String expectId() {
            Tok x = t.get(p);
            if (x.type != T_ID) throw syntax();
            p++;
            return x.text;
        }

        void expectEnd() {
            if (t.get(p).type != T_END) throw syntax();
        }

        String span(int s) {
            StringBuilder sb = new StringBuilder();
            for (int i = s; i < p; i++) {
                if (i > s) sb.append(' ');
                sb.append(t.get(i).raw);
            }
            return sb.toString();
        }

        Expr fin(Expr e, int s) {
            e.canon = span(s);
            return e;
        }

        long takeNumber() {
            Tok x = t.get(p);
            if (x.type != T_NUM) throw syntax();
            p++;
            return numValue(x.text);
        }

        static long numValue(String digits) {
            BigInteger b = new BigInteger(digits);
            if (b.bitLength() > 63) throw syntax();
            return b.longValue();
        }

        // ---- statements ----

        Select parseSelect() {
            expectKw("SELECT");
            Select q = new Select();
            q.distinct = acceptKw("DISTINCT");
            aggOk = true;
            if (acceptOp("*")) {
                q.star = true;
            } else {
                do {
                    Item it = new Item();
                    it.e = parseExpr();
                    if (acceptKw("AS")) it.alias = expectId();
                    q.items.add(it);
                } while (acceptOp(","));
            }
            expectKw("FROM");
            SrcDef first = new SrcDef();
            first.table = expectId();
            first.alias = first.table;
            if (acceptKw("AS")) first.alias = expectId();
            q.srcs.add(first);
            while (true) {
                boolean left = false;
                if (acceptKw("LEFT")) {
                    expectKw("JOIN");
                    left = true;
                } else if (!acceptKw("JOIN")) {
                    break;
                }
                SrcDef d = new SrcDef();
                d.left = left;
                d.table = expectId();
                d.alias = d.table;
                if (acceptKw("AS")) d.alias = expectId();
                expectKw("ON");
                aggOk = false;
                d.on = parseExpr();
                q.srcs.add(d);
            }
            if (acceptKw("WHERE")) {
                aggOk = false;
                q.where = parseExpr();
            }
            if (acceptKw("GROUP")) {
                expectKw("BY");
                q.hasGroup = true;
                aggOk = false;
                do {
                    q.groupBy.add(parseExpr());
                } while (acceptOp(","));
            }
            if (acceptKw("HAVING")) {
                aggOk = true;
                q.having = parseExpr();
            }
            if (acceptKw("ORDER")) {
                expectKw("BY");
                aggOk = true;
                do {
                    OrdKey k = new OrdKey();
                    int s = p;
                    k.e = parseExpr();
                    if (p - s == 1) {
                        Tok t0 = t.get(s);
                        if (t0.type == T_NUM) {
                            k.singleNum = true;
                            k.numVal = numValue(t0.text);
                        } else if (t0.type == T_ID) {
                            k.singleId = true;
                            k.idName = t0.text;
                        }
                    }
                    if (acceptKw("DESC")) k.desc = true;
                    else acceptKw("ASC");
                    q.order.add(k);
                } while (acceptOp(","));
            }
            if (acceptKw("LIMIT")) {
                q.hasLimit = true;
                q.limit = takeNumber();
                if (acceptKw("OFFSET")) q.offset = takeNumber();
            }
            expectEnd();
            return q;
        }

        Object parseLiteral() {
            boolean neg = acceptOp("-");
            Tok x = t.get(p);
            if (x.type == T_NUM) {
                p++;
                BigInteger b = new BigInteger(x.text);
                if (neg) b = b.negate();
                if (b.bitLength() > 63) throw syntax();
                return b.longValue();
            }
            if (!neg && x.type == T_STR) {
                p++;
                return x.text;
            }
            if (!neg && x.type == T_KW && x.text.equals("NULL")) {
                p++;
                return null;
            }
            throw syntax();
        }

        // ---- expressions, loosest first ----

        Expr parseExpr() {
            return parseOr();
        }

        Expr parseOr() {
            int s = p;
            Expr l = parseAnd();
            while (acceptKw("OR")) {
                Expr e = new Expr(E_OR);
                e.a = l;
                e.b = parseAnd();
                l = fin(e, s);
            }
            return fin(l, s);
        }

        Expr parseAnd() {
            int s = p;
            Expr l = parseNot();
            while (acceptKw("AND")) {
                Expr e = new Expr(E_AND);
                e.a = l;
                e.b = parseNot();
                l = fin(e, s);
            }
            return fin(l, s);
        }

        Expr parseNot() {
            int s = p;
            if (acceptKw("NOT")) {
                Expr e = new Expr(E_NOT);
                e.a = parseNot();
                return fin(e, s);
            }
            return fin(parseCmp(), s);
        }

        boolean isCmpOp(Tok x) {
            if (x.type != T_OP) return false;
            switch (x.text) {
                case "=": case "<>": case "<": case "<=": case ">": case ">=":
                    return true;
                default:
                    return false;
            }
        }

        Expr parseCmp() {
            int s = p;
            Expr l = parseAdd();
            Tok x = peek();
            if (isCmpOp(x)) {
                p++;
                Expr r = parseAdd();
                return fin(bin(x.text, l, r), s);
            }
            if (acceptKw("IS")) {
                boolean neg = acceptKw("NOT");
                expectKw("NULL");
                Expr e = new Expr(E_ISNULL);
                e.a = l;
                e.neg = neg;
                return fin(e, s);
            }
            boolean neg = false;
            if (isKw("NOT")) {
                Tok nx = peekAt(1);
                if (nx.type == T_KW && (nx.text.equals("IN") || nx.text.equals("BETWEEN") || nx.text.equals("LIKE"))) {
                    p++;
                    neg = true;
                }
            }
            if (acceptKw("IN")) {
                expectOp("(");
                Expr e = new Expr(E_IN);
                e.a = l;
                e.neg = neg;
                do {
                    e.list.add(parseExpr());
                } while (acceptOp(","));
                expectOp(")");
                return fin(e, s);
            }
            if (acceptKw("BETWEEN")) {
                Expr e = new Expr(E_BETWEEN);
                e.a = l;
                e.neg = neg;
                e.b = parseAdd();
                expectKw("AND");
                e.c = parseAdd();
                return fin(e, s);
            }
            if (acceptKw("LIKE")) {
                Expr e = new Expr(E_LIKE);
                e.a = l;
                e.neg = neg;
                e.b = parseAdd();
                return fin(e, s);
            }
            return fin(l, s);
        }

        Expr parseAdd() {
            int s = p;
            Expr l = parseMul();
            while (true) {
                Tok x = peek();
                if (x.type == T_OP && (x.text.equals("+") || x.text.equals("-") || x.text.equals("||"))) {
                    p++;
                    Expr r = parseMul();
                    l = fin(bin(x.text, l, r), s);
                } else {
                    break;
                }
            }
            return fin(l, s);
        }

        Expr parseMul() {
            int s = p;
            Expr l = parseUnary();
            while (true) {
                Tok x = peek();
                if (x.type == T_OP && (x.text.equals("*") || x.text.equals("/") || x.text.equals("%"))) {
                    p++;
                    Expr r = parseUnary();
                    l = fin(bin(x.text, l, r), s);
                } else {
                    break;
                }
            }
            return fin(l, s);
        }

        Expr parseUnary() {
            int s = p;
            if (isOp("-")) {
                p++;
                Tok x = peek();
                if (x.type == T_NUM && new BigInteger(x.text).equals(TWO63)) {
                    // -9223372036854775808 is a value inside 64 bits
                    p++;
                    return fin(lit(Long.MIN_VALUE), s);
                }
                Expr e = new Expr(E_NEG);
                e.a = parseUnary();
                return fin(e, s);
            }
            return fin(parsePrimary(), s);
        }

        List<Expr> parseArgs() {
            expectOp("(");
            List<Expr> r = new ArrayList<>();
            if (acceptOp(")")) return r;
            do {
                r.add(parseExpr());
            } while (acceptOp(","));
            expectOp(")");
            return r;
        }

        Expr parsePrimary() {
            Tok x = peek();
            if (x.type == T_NUM) {
                p++;
                return lit(numValue(x.text));
            }
            if (x.type == T_STR) {
                p++;
                return lit(x.text);
            }
            if (x.type == T_ID) {
                p++;
                if (isOp("(")) {
                    Expr e = new Expr(E_FUNC);
                    e.name = x.text;
                    e.list = parseArgs();
                    return e;
                }
                if (acceptOp(".")) {
                    Expr e = new Expr(E_COL);
                    e.qual = x.text;
                    e.name = expectId();
                    return e;
                }
                Expr e = new Expr(E_COL);
                e.name = x.text;
                return e;
            }
            if (x.type == T_OP && x.text.equals("(")) {
                p++;
                Expr e = parseExpr();
                expectOp(")");
                return e;
            }
            if (x.type == T_KW) {
                switch (x.text) {
                    case "NULL":
                        p++;
                        return lit(null);
                    case "CASE":
                        return parseCase();
                    case "COALESCE":
                    case "LENGTH":
                    case "UPPER":
                    case "ABS": {
                        p++;
                        Expr e = new Expr(E_FUNC);
                        e.name = x.text;
                        e.list = parseArgs();
                        int n = e.list.size();
                        if (x.text.equals("COALESCE")) {
                            if (n < 1) throw syntax();
                        } else if (n != 1) {
                            throw syntax();
                        }
                        return e;
                    }
                    case "COUNT":
                    case "SUM":
                    case "MIN":
                    case "MAX":
                        return parseAgg();
                    default:
                        throw syntax();
                }
            }
            throw syntax();
        }

        Expr parseCase() {
            p++; // CASE
            Expr e = new Expr(E_CASE);
            expectKw("WHEN");
            while (true) {
                e.list.add(parseExpr());
                expectKw("THEN");
                e.results.add(parseExpr());
                if (!acceptKw("WHEN")) break;
            }
            if (acceptKw("ELSE")) e.elseE = parseExpr();
            expectKw("END");
            return e;
        }

        Expr parseAgg() {
            Tok x = peek();
            p++;
            if (!aggOk) throw syntax();
            expectOp("(");
            Expr e = new Expr(E_AGG);
            e.name = x.text;
            boolean saved = aggOk;
            aggOk = false;
            if (acceptOp("*")) {
                if (!x.text.equals("COUNT")) throw syntax();
                e.star = true;
            } else {
                if (x.text.equals("COUNT") && acceptKw("DISTINCT")) e.distinct = true;
                e.a = parseExpr();
            }
            aggOk = saved;
            expectOp(")");
            return e;
        }
    }

    // ===================== evaluation helpers =====================

    // Values: Long, String, or null (NULL).

    static long asNum(Object v) {
        if (v instanceof String) throw valueErr();
        return (Long) v;
    }

    static String text(Object v) {
        return v instanceof String ? (String) v : v.toString();
    }

    // Three-valued truth: null = unknown, 0 = false, 1 = true. Text is a value error.
    static Integer tri(Object v) {
        if (v == null) return null;
        if (v instanceof String) throw valueErr();
        return ((Long) v) != 0 ? 1 : 0;
    }

    static boolean isTrue(Object v) {
        Integer t = tri(v);
        return t != null && t == 1;
    }

    static Integer not3(Integer t) {
        if (t == null) return null;
        return t == 0 ? 1 : 0;
    }

    static Integer and3(Integer x, Integer y) {
        if ((x != null && x == 0) || (y != null && y == 0)) return 0;
        if (x == null || y == null) return null;
        return 1;
    }

    static Integer or3(Integer x, Integer y) {
        if ((x != null && x == 1) || (y != null && y == 1)) return 1;
        if (x == null || y == null) return null;
        return 0;
    }

    static Object fromTri(Integer t) {
        if (t == null) return null;
        return Long.valueOf(t.longValue());
    }

    static int cmpText(String a, String b) {
        int i = 0, j = 0;
        while (i < a.length() && j < b.length()) {
            int ca = a.codePointAt(i);
            int cb = b.codePointAt(j);
            if (ca != cb) return ca < cb ? -1 : 1;
            i += Character.charCount(ca);
            j += Character.charCount(cb);
        }
        boolean ra = i < a.length();
        boolean rb = j < b.length();
        if (ra == rb) return 0;
        return ra ? 1 : -1;
    }

    // Comparison order for non-null values: numbers < texts; numbers numerically, texts by code point.
    static int cmp(Object a, Object b) {
        if (a instanceof Long && b instanceof Long) return Long.compare((Long) a, (Long) b);
        if (a instanceof String && b instanceof String) return cmpText((String) a, (String) b);
        return (a instanceof Long) ? -1 : 1;
    }

    static int cmpNullable(Object a, Object b) {
        if (a == null && b == null) return 0;
        if (a == null) return -1;
        if (b == null) return 1;
        return cmp(a, b);
    }

    static Object arith(String op, long a, long b) {
        try {
            switch (op) {
                case "+":
                    return Math.addExact(a, b);
                case "-":
                    return Math.subtractExact(a, b);
                case "*":
                    return Math.multiplyExact(a, b);
                case "/":
                    if (b == 0) return null;
                    if (a == Long.MIN_VALUE && b == -1) throw valueErr();
                    return a / b;
                default: // %
                    if (b == 0) return null;
                    if (b == -1) return 0L;
                    return a % b;
            }
        } catch (ArithmeticException ex) {
            throw valueErr();
        }
    }

    static String upperAscii(String s) {
        char[] cs = s.toCharArray();
        for (int i = 0; i < cs.length; i++) {
            if (cs[i] >= 'a' && cs[i] <= 'z') cs[i] = (char) (cs[i] - 32);
        }
        return new String(cs);
    }

    static boolean like(String s, String pat) {
        int[] a = s.codePoints().toArray();
        int[] b = pat.codePoints().toArray();
        int n = a.length, m = b.length;
        int i = 0, j = 0, star = -1, mark = 0;
        while (i < n) {
            if (j < m && b[j] == '%') {
                star = j;
                mark = i;
                j++;
            } else if (j < m && (b[j] == '_' || b[j] == a[i])) {
                i++;
                j++;
            } else if (star != -1) {
                j = star + 1;
                mark++;
                i = mark;
            } else {
                return false;
            }
        }
        while (j < m && b[j] == '%') j++;
        return j == m;
    }

    static String fmt(Object v) {
        if (v == null) return "NULL";
        return v.toString();
    }

    // ===================== evaluation =====================

    // grp is the list of rows of the current group (null outside grouped evaluation).
    static Object eval(Expr e, Object[] row, List<Object[]> grp) {
        switch (e.kind) {
            case E_LIT:
                return e.lit;
            case E_COL:
                return row[e.idx];
            case E_NEG: {
                Object v = eval(e.a, row, grp);
                if (v == null) return null;
                long x = asNum(v);
                if (x == Long.MIN_VALUE) throw valueErr();
                return -x;
            }
            case E_NOT:
                return fromTri(not3(tri(eval(e.a, row, grp))));
            case E_AND: {
                Integer x = tri(eval(e.a, row, grp));
                Integer y = tri(eval(e.b, row, grp));
                return fromTri(and3(x, y));
            }
            case E_OR: {
                Integer x = tri(eval(e.a, row, grp));
                Integer y = tri(eval(e.b, row, grp));
                return fromTri(or3(x, y));
            }
            case E_BIN: {
                Object x = eval(e.a, row, grp);
                Object y = eval(e.b, row, grp);
                switch (e.op) {
                    case "||":
                        if (x == null || y == null) return null;
                        return text(x) + text(y);
                    case "=":
                    case "<>":
                    case "<":
                    case "<=":
                    case ">":
                    case ">=": {
                        if (x == null || y == null) return null;
                        int c = cmp(x, y);
                        boolean r;
                        switch (e.op) {
                            case "=": r = c == 0; break;
                            case "<>": r = c != 0; break;
                            case "<": r = c < 0; break;
                            case "<=": r = c <= 0; break;
                            case ">": r = c > 0; break;
                            default: r = c >= 0; break;
                        }
                        return r ? 1L : 0L;
                    }
                    default:
                        if (x == null || y == null) return null;
                        if (x instanceof String || y instanceof String) throw valueErr();
                        return arith(e.op, (Long) x, (Long) y);
                }
            }
            case E_ISNULL: {
                boolean isNull = eval(e.a, row, grp) == null;
                return (e.neg ? !isNull : isNull) ? 1L : 0L;
            }
            case E_IN: {
                Object x = eval(e.a, row, grp);
                boolean found = false, sawNull = false;
                for (Expr el : e.list) {
                    Object v = eval(el, row, grp);
                    if (v == null) sawNull = true;
                    else if (x != null && cmp(x, v) == 0) found = true;
                }
                Integer t;
                if (found) t = 1;
                else if (x == null || sawNull) t = null;
                else t = 0;
                if (e.neg) t = not3(t);
                return fromTri(t);
            }
            case E_BETWEEN: {
                Object x = eval(e.a, row, grp);
                Object lo = eval(e.b, row, grp);
                Object hi = eval(e.c, row, grp);
                Integer ge = null, le = null;
                if (x != null && lo != null) ge = cmp(x, lo) >= 0 ? 1 : 0;
                if (x != null && hi != null) le = cmp(x, hi) <= 0 ? 1 : 0;
                Integer t = and3(ge, le);
                if (e.neg) t = not3(t);
                return fromTri(t);
            }
            case E_LIKE: {
                Object x = eval(e.a, row, grp);
                Object pat = eval(e.b, row, grp);
                Integer t = null;
                if (x != null && pat != null) t = like(text(x), text(pat)) ? 1 : 0;
                if (e.neg) t = not3(t);
                return fromTri(t);
            }
            case E_CASE: {
                for (int i = 0; i < e.list.size(); i++) {
                    Integer t = tri(eval(e.list.get(i), row, grp));
                    if (t != null && t == 1) return eval(e.results.get(i), row, grp);
                }
                return e.elseE == null ? null : eval(e.elseE, row, grp);
            }
            case E_FUNC: {
                switch (e.name) {
                    case "COALESCE":
                        for (Expr arg : e.list) {
                            Object v = eval(arg, row, grp);
                            if (v != null) return v;
                        }
                        return null;
                    case "LENGTH": {
                        Object v = eval(e.list.get(0), row, grp);
                        if (v == null) return null;
                        String s = text(v);
                        return (long) s.codePointCount(0, s.length());
                    }
                    case "UPPER": {
                        Object v = eval(e.list.get(0), row, grp);
                        if (v == null) return null;
                        return upperAscii(text(v));
                    }
                    case "ABS": {
                        Object v = eval(e.list.get(0), row, grp);
                        if (v == null) return null;
                        long x = asNum(v);
                        if (x == Long.MIN_VALUE) throw valueErr();
                        return Math.abs(x);
                    }
                    default:
                        throw nameErr();
                }
            }
            case E_AGG:
                return evalAgg(e, grp);
            default:
                throw new IllegalStateException();
        }
    }

    static Object evalAgg(Expr e, List<Object[]> grp) {
        if (grp == null) throw valueErr(); // cannot happen: aggregates only occur in grouped evaluation
        switch (e.name) {
            case "COUNT": {
                if (e.star) return (long) grp.size();
                if (e.distinct) {
                    HashSet<Object> seen = new HashSet<>();
                    for (Object[] r : grp) {
                        Object v = eval(e.a, r, null);
                        if (v != null) seen.add(v);
                    }
                    return (long) seen.size();
                }
                long cnt = 0;
                for (Object[] r : grp) {
                    if (eval(e.a, r, null) != null) cnt++;
                }
                return cnt;
            }
            case "SUM": {
                BigInteger sum = null;
                for (Object[] r : grp) {
                    Object v = eval(e.a, r, null);
                    if (v == null) continue;
                    if (v instanceof String) throw valueErr();
                    BigInteger bv = BigInteger.valueOf((Long) v);
                    sum = (sum == null) ? bv : sum.add(bv);
                }
                if (sum == null) return null;
                if (sum.bitLength() > 63) throw valueErr();
                return sum.longValue();
            }
            default: { // MIN, MAX
                boolean isMin = e.name.equals("MIN");
                Object best = null;
                for (Object[] r : grp) {
                    Object v = eval(e.a, r, null);
                    if (v == null) continue;
                    if (best == null) {
                        best = v;
                    } else {
                        int c = cmp(v, best);
                        if ((isMin && c < 0) || (!isMin && c > 0)) best = v;
                    }
                }
                return best;
            }
        }
    }

    // ===================== static checks =====================

    static boolean isBuiltinFunc(String n) {
        return n.equals("COALESCE") || n.equals("LENGTH") || n.equals("UPPER") || n.equals("ABS");
    }

    // Resolves column references against the given scope; sets idx. NAME errors.
    static void resolve(Expr e, List<Src> scope) {
        if (e.kind == E_COL) {
            if (e.qual != null) {
                Src found = null;
                for (Src s : scope) {
                    if (s.alias.equals(e.qual)) {
                        found = s;
                        break;
                    }
                }
                if (found == null) throw nameErr();
                int ci = found.tbl.cols.indexOf(e.name);
                if (ci < 0) throw nameErr();
                e.idx = found.offset + ci;
            } else {
                int hits = 0, at = -1;
                for (Src s : scope) {
                    int ci = s.tbl.cols.indexOf(e.name);
                    if (ci >= 0) {
                        hits++;
                        at = s.offset + ci;
                    }
                }
                if (hits != 1) throw nameErr();
                e.idx = at;
            }
            return;
        }
        if (e.kind == E_FUNC && !isBuiltinFunc(e.name)) throw nameErr();
        for (Expr k : kids(e)) resolve(k, scope);
    }

    static boolean hasAgg(Expr e) {
        if (e.kind == E_AGG) return true;
        for (Expr k : kids(e)) {
            if (hasAgg(k)) return true;
        }
        return false;
    }

    // In a grouped query, columns outside aggregates must sit inside a GROUP BY expression (same tokens).
    static void checkGrouped(Expr e, Set<String> gset) {
        if (e.kind == E_LIT) return;
        if (gset.contains(e.canon)) return;
        if (e.kind == E_AGG) return;
        if (e.kind == E_COL) throw nameErr();
        for (Expr k : kids(e)) checkGrouped(k, gset);
    }

    // ===================== SELECT execution =====================

    static List<Object[]> buildRows(Select q, List<Src> srcs, int width) {
        Src s0 = srcs.get(0);
        List<Object[]> cur = new ArrayList<>();
        for (Object[] r : s0.tbl.rows) {
            Object[] c = new Object[width];
            System.arraycopy(r, 0, c, s0.offset, r.length);
            cur.add(c);
        }
        for (int k = 1; k < srcs.size(); k++) {
            Src sk = srcs.get(k);
            SrcDef d = q.srcs.get(k);
            List<Object[]> next = new ArrayList<>();
            for (Object[] c : cur) {
                boolean matched = false;
                Object[] m = c.clone();
                for (Object[] r : sk.tbl.rows) {
                    System.arraycopy(r, 0, m, sk.offset, r.length);
                    if (isTrue(eval(d.on, m, null))) {
                        next.add(m.clone());
                        matched = true;
                    }
                }
                if (!matched && d.left) next.add(c);
            }
            cur = next;
        }
        return cur;
    }

    static List<String> runSelect(Select q, Map<String, Table> tables) {
        // sources
        List<Src> srcs = new ArrayList<>();
        Set<String> aliases = new HashSet<>();
        int width = 0;
        for (SrcDef d : q.srcs) {
            Table t = tables.get(d.table);
            if (t == null) throw nameErr();
            if (!aliases.add(d.alias)) throw nameErr();
            Src s = new Src();
            s.alias = d.alias;
            s.tbl = t;
            s.offset = width;
            width += t.cols.size();
            srcs.add(s);
        }

        // items
        List<Item> items = new ArrayList<>();
        if (q.star) {
            for (Src s : srcs) {
                for (int ci = 0; ci < s.tbl.cols.size(); ci++) {
                    String cn = s.tbl.cols.get(ci);
                    int cnt = 0;
                    for (Src s2 : srcs) {
                        if (s2.tbl.cols.contains(cn)) cnt++;
                    }
                    Expr e = new Expr(E_COL);
                    e.name = cn;
                    e.idx = s.offset + ci;
                    e.canon = cnt == 1 ? cn : s.alias + " . " + cn;
                    Item it = new Item();
                    it.e = e;
                    it.name = cn;
                    items.add(it);
                }
            }
        } else {
            for (Item it : q.items) {
                resolve(it.e, srcs);
                it.name = it.alias != null ? it.alias : (it.e.kind == E_COL ? it.e.name : null);
                items.add(it);
            }
        }

        // clauses
        if (q.where != null) resolve(q.where, srcs);
        for (int k = 1; k < srcs.size(); k++) {
            resolve(q.srcs.get(k).on, srcs.subList(0, k + 1));
        }
        for (Expr g : q.groupBy) resolve(g, srcs);
        if (q.having != null) resolve(q.having, srcs);

        boolean grouped = q.hasGroup;
        for (Item it : items) {
            if (hasAgg(it.e)) grouped = true;
        }
        if (q.having != null && hasAgg(q.having)) grouped = true;
        for (OrdKey k : q.order) {
            if (hasAgg(k.e)) grouped = true;
        }

        // ORDER BY keys
        for (OrdKey k : q.order) {
            if (k.singleNum) {
                if (k.numVal < 1 || k.numVal > items.size()) throw nameErr();
                k.itemIdx = (int) (k.numVal - 1);
                continue;
            }
            if (k.singleId) {
                for (int i = 0; i < items.size(); i++) {
                    if (k.idName.equals(items.get(i).name)) {
                        k.itemIdx = i;
                        break;
                    }
                }
            }
            if (k.itemIdx < 0) {
                for (int i = 0; i < items.size(); i++) {
                    if (items.get(i).e.canon.equals(k.e.canon)) {
                        k.itemIdx = i;
                        break;
                    }
                }
            }
            if (k.itemIdx < 0) {
                if (q.distinct) throw nameErr();
                resolve(k.e, srcs);
            }
        }

        // grouping rules
        Set<String> gset = new HashSet<>();
        for (Expr g : q.groupBy) gset.add(g.canon);
        if (grouped) {
            for (Item it : items) checkGrouped(it.e, gset);
            if (q.having != null) checkGrouped(q.having, gset);
            for (OrdKey k : q.order) {
                if (k.itemIdx < 0) checkGrouped(k.e, gset);
            }
        }

        // rows
        List<Object[]> cur = buildRows(q, srcs, width);
        List<Object[]> kept = new ArrayList<>();
        for (Object[] r : cur) {
            if (q.where != null && !isTrue(eval(q.where, r, null))) continue;
            if (!grouped && q.having != null && !isTrue(eval(q.having, r, null))) continue;
            kept.add(r);
        }

        // units: rows (ungrouped) or groups
        List<Object[]> reps = new ArrayList<>();
        List<List<Object[]>> grps = new ArrayList<>();
        if (!grouped) {
            for (Object[] r : kept) {
                reps.add(r);
                grps.add(null);
            }
        } else if (!q.hasGroup) {
            reps.add(kept.isEmpty() ? new Object[width] : kept.get(0));
            grps.add(kept);
        } else {
            Map<List<Object>, List<Object[]>> map = new LinkedHashMap<>();
            for (Object[] r : kept) {
                List<Object> key = new ArrayList<>(q.groupBy.size());
                for (Expr g : q.groupBy) key.add(eval(g, r, null));
                List<Object[]> bucket = map.get(key);
                if (bucket == null) {
                    bucket = new ArrayList<>();
                    map.put(key, bucket);
                }
                bucket.add(r);
            }
            for (List<Object[]> bucket : map.values()) {
                reps.add(bucket.get(0));
                grps.add(bucket);
            }
        }

        List<OutRow> outs = new ArrayList<>();
        for (int u = 0; u < reps.size(); u++) {
            Object[] rep = reps.get(u);
            List<Object[]> grp = grps.get(u);
            if (grouped && q.having != null && !isTrue(eval(q.having, rep, grp))) continue;
            Object[] vals = new Object[items.size()];
            for (int i = 0; i < vals.length; i++) {
                vals[i] = eval(items.get(i).e, rep, grp);
            }
            Object[] keys = new Object[q.order.size()];
            for (int j = 0; j < keys.length; j++) {
                OrdKey k = q.order.get(j);
                keys[j] = k.itemIdx >= 0 ? vals[k.itemIdx] : eval(k.e, rep, grp);
            }
            outs.add(new OutRow(vals, keys));
        }

        // DISTINCT
        if (q.distinct) {
            Set<List<Object>> seen = new HashSet<>();
            List<OutRow> d = new ArrayList<>();
            for (OutRow o : outs) {
                if (seen.add(Arrays.asList(o.vals))) d.add(o);
            }
            outs = d;
        }

        // ORDER BY (stable)
        if (!q.order.isEmpty()) {
            outs.sort((x, y) -> {
                for (int j = 0; j < q.order.size(); j++) {
                    int c = cmpNullable(x.keys[j], y.keys[j]);
                    if (q.order.get(j).desc) c = -c;
                    if (c != 0) return c;
                }
                return 0;
            });
        }

        // OFFSET / LIMIT
        long start = Math.min(q.offset, (long) outs.size());
        long end = outs.size();
        if (q.hasLimit) end = start + Math.min(q.limit, end - start);

        List<String> lines = new ArrayList<>();
        for (long i = start; i < end; i++) {
            Object[] vals = outs.get((int) i).vals;
            StringBuilder sb = new StringBuilder();
            for (int c = 0; c < vals.length; c++) {
                if (c > 0) sb.append('|');
                sb.append(fmt(vals[c]));
            }
            lines.add(sb.toString());
        }
        lines.add("(" + (end - start) + " rows)");
        return lines;
    }

    // ===================== TABLE / INSERT =====================

    static void doTable(Parser ps, Map<String, Table> tables) {
        ps.expectKw("TABLE");
        String name = ps.expectId();
        ps.expectOp("(");
        List<String> cols = new ArrayList<>();
        do {
            cols.add(ps.expectId());
        } while (ps.acceptOp(","));
        ps.expectOp(")");
        ps.expectEnd();
        tables.put(name, new Table(name, cols));
    }

    static void doInsert(Parser ps, Map<String, Table> tables) {
        ps.expectKw("INSERT");
        String name = ps.expectId();
        ps.expectKw("VALUES");
        List<List<Object>> rows = new ArrayList<>();
        do {
            ps.expectOp("(");
            List<Object> vals = new ArrayList<>();
            do {
                vals.add(ps.parseLiteral());
            } while (ps.acceptOp(","));
            ps.expectOp(")");
            rows.add(vals);
        } while (ps.acceptOp(","));
        ps.expectEnd();
        Table t = tables.get(name);
        if (t == null) throw nameErr();
        for (List<Object> vals : rows) {
            if (vals.size() != t.cols.size()) throw syntax();
        }
        for (List<Object> vals : rows) {
            t.rows.add(vals.toArray());
        }
    }

    // ===================== main =====================

    static List<String> execute(String line, Map<String, Table> tables) {
        List<Tok> toks = lex(line);
        Parser ps = new Parser(toks);
        Tok first = ps.peek();
        if (first.type == T_KW) {
            switch (first.text) {
                case "TABLE":
                    doTable(ps, tables);
                    return Collections.emptyList();
                case "INSERT":
                    doInsert(ps, tables);
                    return Collections.emptyList();
                case "SELECT":
                    return runSelect(ps.parseSelect(), tables);
                default:
                    break;
            }
        }
        throw syntax();
    }

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        Writer out = new BufferedWriter(
                new OutputStreamWriter(new FileOutputStream(FileDescriptor.out), StandardCharsets.UTF_8), 1 << 16);
        Map<String, Table> tables = new HashMap<>();
        String line;
        while ((line = in.readLine()) != null) {
            if (line.isBlank()) continue;
            List<String> result;
            try {
                result = execute(line, tables);
            } catch (SqlError err) {
                result = Collections.singletonList("ERROR " + err.kind);
            }
            for (String s : result) {
                out.write(s);
                out.write('\n');
            }
        }
        out.flush();
    }
}
