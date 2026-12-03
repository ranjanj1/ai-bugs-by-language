import java.io.BufferedReader;
import java.io.BufferedWriter;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.io.PrintWriter;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

public class Main {

    // ===================== errors =====================

    static final class SqlError extends RuntimeException {
        final String kind;

        SqlError(String kind) {
            super(null, null, false, false);
            this.kind = kind;
        }
    }

    static SqlError syntax() {
        return new SqlError("SYNTAX");
    }

    static SqlError nameErr() {
        return new SqlError("NAME");
    }

    static SqlError valueErr() {
        return new SqlError("VALUE");
    }

    // ===================== tokens =====================

    static final int T_KW = 0, T_ID = 1, T_NUM = 2, T_STR = 3, T_OP = 4, T_EOF = 5;

    static final class Token {
        final int kind;
        final String text;

        Token(int kind, String text) {
            this.kind = kind;
            this.text = text;
        }
    }

    static final Set<String> KEYWORDS = new HashSet<>(Arrays.asList(
            "TABLE", "INSERT", "VALUES", "SELECT", "DISTINCT", "FROM", "AS", "JOIN", "LEFT", "ON",
            "WHERE", "GROUP", "BY", "HAVING", "ORDER", "LIMIT", "OFFSET", "AND", "OR", "NOT", "IS",
            "NULL", "IN", "BETWEEN", "LIKE", "CASE", "WHEN", "THEN", "ELSE", "END", "ASC", "DESC",
            "COALESCE", "LENGTH", "UPPER", "ABS", "COUNT", "SUM", "MIN", "MAX"));

    static boolean isLetter(char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    }

    static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    static List<Token> lex(String s) {
        List<Token> out = new ArrayList<>();
        int i = 0, n = s.length();
        while (i < n) {
            char c = s.charAt(i);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f') {
                i++;
            } else if (isLetter(c)) {
                int st = i;
                while (i < n && (isLetter(s.charAt(i)) || isDigit(s.charAt(i)) || s.charAt(i) == '_')) {
                    i++;
                }
                String w = s.substring(st, i);
                String up = w.toUpperCase(Locale.ROOT);
                out.add(KEYWORDS.contains(up) ? new Token(T_KW, up) : new Token(T_ID, w));
            } else if (isDigit(c)) {
                int st = i;
                while (i < n && isDigit(s.charAt(i))) {
                    i++;
                }
                out.add(new Token(T_NUM, s.substring(st, i)));
            } else if (c == '\'') {
                StringBuilder sb = new StringBuilder();
                i++;
                while (true) {
                    if (i >= n) throw syntax();
                    char d = s.charAt(i);
                    if (d == '\'') {
                        if (i + 1 < n && s.charAt(i + 1) == '\'') {
                            sb.append('\'');
                            i += 2;
                        } else {
                            i++;
                            break;
                        }
                    } else {
                        sb.append(d);
                        i++;
                    }
                }
                out.add(new Token(T_STR, sb.toString()));
            } else {
                String two = i + 1 < n ? s.substring(i, i + 2) : "";
                if (two.equals("<>") || two.equals("<=") || two.equals(">=") || two.equals("||")) {
                    out.add(new Token(T_OP, two));
                    i += 2;
                } else if ("(),*+-/%=<>.".indexOf(c) >= 0) {
                    out.add(new Token(T_OP, String.valueOf(c)));
                    i++;
                } else {
                    throw syntax();
                }
            }
        }
        out.add(new Token(T_EOF, ""));
        return out;
    }

    static String canonOf(List<Token> ts, int from, int to) {
        StringBuilder sb = new StringBuilder();
        for (int i = from; i < to; i++) {
            Token t = ts.get(i);
            sb.append(t.kind).append(t.text).append('\u0001');
        }
        return sb.toString();
    }

    // ===================== AST =====================

    static final int OP_LIT = 0, OP_COL = 1, OP_NEG = 2, OP_NOT = 3, OP_AND = 4, OP_OR = 5, OP_CMP = 6,
            OP_ADD = 7, OP_SUB = 8, OP_MUL = 9, OP_DIV = 10, OP_MOD = 11, OP_CAT = 12,
            OP_ISNULL = 13, OP_IN = 14, OP_BETWEEN = 15, OP_LIKE = 16, OP_CASE = 17,
            OP_COALESCE = 18, OP_LENGTH = 19, OP_UPPER = 20, OP_ABS = 21, OP_AGG = 22;

    static final class Node {
        final int op;
        final Node[] kids;
        Object val;
        String qual, name, fn;
        String key = "";
        int col = -1;
        boolean neg, star, distinct, hasElse;

        Node(int op, Node[] kids) {
            this.op = op;
            this.kids = kids;
        }
    }

    static final class SrcAst {
        String table, alias;
        boolean left;
        Node on;
    }

    static final class ItemAst {
        Node expr;
        String alias;
    }

    static final class KeyAst {
        Node expr;
        boolean desc;
        boolean isPos;
        long pos;
        String bareName;
        String key;
    }

    static final class SelectAst {
        boolean distinct, star;
        final List<ItemAst> items = new ArrayList<>();
        final List<SrcAst> srcs = new ArrayList<>();
        Node where, having;
        final List<Node> groupBy = new ArrayList<>();
        final List<KeyAst> keys = new ArrayList<>();
        Long limit, offset;
    }

    static long parseNumLit(String digits) {
        BigInteger b = new BigInteger(digits);
        if (b.bitLength() > 63) throw syntax();
        return b.longValue();
    }

    // ===================== parser =====================

    static final class Parser {
        final List<Token> t;
        int p = 0;
        boolean aggOK = false;
        int inAgg = 0;

        Parser(List<Token> t) {
            this.t = t;
        }

        Token peek() {
            return t.get(p);
        }

        Token peekAt(int k) {
            return t.get(Math.min(p + k, t.size() - 1));
        }

        static boolean isKw(Token x, String k) {
            return x.kind == T_KW && x.text.equals(k);
        }

        static boolean isOp(Token x, String o) {
            return x.kind == T_OP && x.text.equals(o);
        }

        boolean atKw(String k) {
            return isKw(peek(), k);
        }

        boolean atOp(String o) {
            return isOp(peek(), o);
        }

        boolean acceptKw(String k) {
            if (atKw(k)) {
                p++;
                return true;
            }
            return false;
        }

        boolean acceptOp(String o) {
            if (atOp(o)) {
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
            Token x = peek();
            if (x.kind != T_ID) throw syntax();
            p++;
            return x.text;
        }

        void expectEnd() {
            if (peek().kind != T_EOF) throw syntax();
        }

        String canon(int from, int to) {
            return canonOf(t, from, to);
        }

        Node mk(int op, int st, Node... kids) {
            Node n = new Node(op, kids);
            n.key = canon(st, p);
            return n;
        }

        Node lit(Object v, int st) {
            Node n = mk(OP_LIT, st);
            n.val = v;
            return n;
        }

        Node parseExpr() {
            int st = p;
            Node n = parseAnd();
            while (acceptKw("OR")) {
                Node r = parseAnd();
                n = mk(OP_OR, st, n, r);
            }
            return n;
        }

        Node parseAnd() {
            int st = p;
            Node n = parseNot();
            while (acceptKw("AND")) {
                Node r = parseNot();
                n = mk(OP_AND, st, n, r);
            }
            return n;
        }

        Node parseNot() {
            int st = p;
            if (acceptKw("NOT")) {
                Node x = parseNot();
                return mk(OP_NOT, st, x);
            }
            return parseCmp();
        }

        boolean isCmpOp(Token k) {
            return k.kind == T_OP && (k.text.equals("=") || k.text.equals("<>") || k.text.equals("<")
                    || k.text.equals("<=") || k.text.equals(">") || k.text.equals(">="));
        }

        Node parseCmp() {
            int st = p;
            Node l = parseAdd();
            if (isCmpOp(peek())) {
                Token k = peek();
                p++;
                Node r = parseAdd();
                Node n = mk(OP_CMP, st, l, r);
                n.fn = k.text;
                return n;
            }
            if (acceptKw("IS")) {
                boolean isNeg = acceptKw("NOT");
                expectKw("NULL");
                Node n = mk(OP_ISNULL, st, l);
                n.neg = isNeg;
                return n;
            }
            boolean neg = false;
            if (atKw("NOT")) {
                Token nx = peekAt(1);
                if (isKw(nx, "IN") || isKw(nx, "BETWEEN") || isKw(nx, "LIKE")) {
                    p++;
                    neg = true;
                } else {
                    return l;
                }
            }
            if (acceptKw("IN")) {
                expectOp("(");
                List<Node> ks = new ArrayList<>();
                ks.add(l);
                do {
                    ks.add(parseExpr());
                } while (acceptOp(","));
                expectOp(")");
                Node n = mk(OP_IN, st, ks.toArray(new Node[0]));
                n.neg = neg;
                return n;
            }
            if (acceptKw("BETWEEN")) {
                Node lo = parseAdd();
                expectKw("AND");
                Node hi = parseAdd();
                Node n = mk(OP_BETWEEN, st, l, lo, hi);
                n.neg = neg;
                return n;
            }
            if (acceptKw("LIKE")) {
                Node pat = parseAdd();
                Node n = mk(OP_LIKE, st, l, pat);
                n.neg = neg;
                return n;
            }
            return l;
        }

        Node parseAdd() {
            int st = p;
            Node n = parseMul();
            while (true) {
                Token k = peek();
                int op;
                if (isOp(k, "+")) op = OP_ADD;
                else if (isOp(k, "-")) op = OP_SUB;
                else if (isOp(k, "||")) op = OP_CAT;
                else break;
                p++;
                Node r = parseMul();
                n = mk(op, st, n, r);
            }
            return n;
        }

        Node parseMul() {
            int st = p;
            Node n = parseUnary();
            while (true) {
                Token k = peek();
                int op;
                if (isOp(k, "*")) op = OP_MUL;
                else if (isOp(k, "/")) op = OP_DIV;
                else if (isOp(k, "%")) op = OP_MOD;
                else break;
                p++;
                Node r = parseUnary();
                n = mk(op, st, n, r);
            }
            return n;
        }

        Node parseUnary() {
            int st = p;
            if (acceptOp("-")) {
                Node x = parseUnary();
                return mk(OP_NEG, st, x);
            }
            return parsePrimary();
        }

        boolean isFuncWord(String w) {
            return w.equals("COALESCE") || w.equals("LENGTH") || w.equals("UPPER") || w.equals("ABS")
                    || w.equals("COUNT") || w.equals("SUM") || w.equals("MIN") || w.equals("MAX");
        }

        Node parsePrimary() {
            int st = p;
            Token k = peek();
            if (k.kind == T_NUM) {
                p++;
                return lit(parseNumLit(k.text), st);
            }
            if (k.kind == T_STR) {
                p++;
                return lit(k.text, st);
            }
            if (k.kind == T_ID) {
                p++;
                if (acceptOp(".")) {
                    String col = expectId();
                    Node n = mk(OP_COL, st);
                    n.qual = k.text;
                    n.name = col;
                    return n;
                }
                if (atOp("(")) throw syntax();
                Node n = mk(OP_COL, st);
                n.name = k.text;
                return n;
            }
            if (k.kind == T_KW) {
                if (k.text.equals("NULL")) {
                    p++;
                    return lit(null, st);
                }
                if (k.text.equals("CASE")) return parseCase();
                if (isFuncWord(k.text)) return parseFunc();
                throw syntax();
            }
            if (isOp(k, "(")) {
                p++;
                Node e = parseExpr();
                expectOp(")");
                return e;
            }
            throw syntax();
        }

        Node parseCase() {
            int st = p;
            p++;
            List<Node> ks = new ArrayList<>();
            if (!atKw("WHEN")) throw syntax();
            while (acceptKw("WHEN")) {
                ks.add(parseExpr());
                expectKw("THEN");
                ks.add(parseExpr());
            }
            boolean hasElse = acceptKw("ELSE");
            if (hasElse) ks.add(parseExpr());
            expectKw("END");
            Node n = mk(OP_CASE, st, ks.toArray(new Node[0]));
            n.hasElse = hasElse;
            return n;
        }

        Node parseFunc() {
            int st = p;
            String f = peek().text;
            p++;
            expectOp("(");
            if (f.equals("COUNT") || f.equals("SUM") || f.equals("MIN") || f.equals("MAX")) {
                if (!aggOK || inAgg > 0) throw syntax();
                boolean star = false, distinct = false;
                Node arg = null;
                if (acceptOp("*")) {
                    if (!f.equals("COUNT")) throw syntax();
                    star = true;
                } else {
                    if (acceptKw("DISTINCT")) {
                        if (!f.equals("COUNT")) throw syntax();
                        distinct = true;
                    }
                    inAgg++;
                    arg = parseExpr();
                    inAgg--;
                }
                expectOp(")");
                Node n = arg == null ? mk(OP_AGG, st) : mk(OP_AGG, st, arg);
                n.fn = f;
                n.star = star;
                n.distinct = distinct;
                return n;
            }
            if (f.equals("COALESCE")) {
                List<Node> args = new ArrayList<>();
                do {
                    args.add(parseExpr());
                } while (acceptOp(","));
                expectOp(")");
                return mk(OP_COALESCE, st, args.toArray(new Node[0]));
            }
            Node a = parseExpr();
            expectOp(")");
            int op = f.equals("LENGTH") ? OP_LENGTH : (f.equals("UPPER") ? OP_UPPER : OP_ABS);
            return mk(op, st, a);
        }

        Object literal() {
            if (acceptOp("-")) {
                Token x = peek();
                if (x.kind != T_NUM) throw syntax();
                p++;
                BigInteger b = new BigInteger(x.text).negate();
                if (b.bitLength() > 63) throw syntax();
                return b.longValue();
            }
            Token x = peek();
            if (x.kind == T_NUM) {
                p++;
                return parseNumLit(x.text);
            }
            if (x.kind == T_STR) {
                p++;
                return x.text;
            }
            if (atKw("NULL")) {
                p++;
                return null;
            }
            throw syntax();
        }

        // ---- SELECT ----

        SelectAst parseSelect() {
            expectKw("SELECT");
            SelectAst s = new SelectAst();
            s.distinct = acceptKw("DISTINCT");
            aggOK = true;
            if (acceptOp("*")) {
                s.star = true;
            } else {
                do {
                    ItemAst it = new ItemAst();
                    it.expr = parseExpr();
                    if (acceptKw("AS")) it.alias = expectId();
                    s.items.add(it);
                } while (acceptOp(","));
            }
            expectKw("FROM");
            s.srcs.add(parseTableRef(false));
            while (atKw("JOIN") || (atKw("LEFT") && isKw(peekAt(1), "JOIN"))) {
                boolean left = acceptKw("LEFT");
                expectKw("JOIN");
                SrcAst a = parseTableRef(left);
                expectKw("ON");
                aggOK = false;
                a.on = parseExpr();
                s.srcs.add(a);
            }
            if (acceptKw("WHERE")) {
                aggOK = false;
                s.where = parseExpr();
            }
            if (acceptKw("GROUP")) {
                expectKw("BY");
                aggOK = false;
                do {
                    s.groupBy.add(parseExpr());
                } while (acceptOp(","));
            }
            if (acceptKw("HAVING")) {
                aggOK = true;
                s.having = parseExpr();
            }
            if (acceptKw("ORDER")) {
                expectKw("BY");
                aggOK = true;
                do {
                    KeyAst k = new KeyAst();
                    int st = p;
                    Token first = peek();
                    k.expr = parseExpr();
                    int used = p - st;
                    k.key = k.expr.key;
                    if (used == 1 && first.kind == T_NUM) {
                        k.isPos = true;
                        k.pos = (Long) k.expr.val;
                    } else if (used == 1 && first.kind == T_ID) {
                        k.bareName = first.text;
                    }
                    if (acceptKw("DESC")) {
                        k.desc = true;
                    } else {
                        acceptKw("ASC");
                    }
                    s.keys.add(k);
                } while (acceptOp(","));
            }
            if (acceptKw("LIMIT")) {
                s.limit = numTok();
                if (acceptKw("OFFSET")) s.offset = numTok();
            }
            expectEnd();
            return s;
        }

        SrcAst parseTableRef(boolean left) {
            SrcAst a = new SrcAst();
            a.table = expectId();
            a.alias = a.table;
            if (acceptKw("AS")) a.alias = expectId();
            a.left = left;
            return a;
        }

        long numTok() {
            Token x = peek();
            if (x.kind != T_NUM) throw syntax();
            p++;
            return parseNumLit(x.text);
        }

        // @@PARSER@@
    }

    // ===================== tables and statements =====================

    static final class Table {
        final String[] cols;
        final List<Object[]> rows = new ArrayList<>();

        Table(String[] cols) {
            this.cols = cols;
        }

        int colIndex(String c) {
            for (int i = 0; i < cols.length; i++) {
                if (cols[i].equals(c)) return i;
            }
            return -1;
        }
    }

    static final Map<String, Table> tables = new HashMap<>();

    static void doTable(List<Token> toks) {
        Parser ps = new Parser(toks);
        ps.expectKw("TABLE");
        String name = ps.expectId();
        ps.expectOp("(");
        List<String> cols = new ArrayList<>();
        do {
            cols.add(ps.expectId());
        } while (ps.acceptOp(","));
        ps.expectOp(")");
        ps.expectEnd();
        tables.put(name, new Table(cols.toArray(new String[0])));
    }

    static void doInsert(List<Token> toks) {
        Parser ps = new Parser(toks);
        ps.expectKw("INSERT");
        String name = ps.expectId();
        ps.expectKw("VALUES");
        Table tb = tables.get(name);
        if (tb == null) throw nameErr();
        List<Object[]> newRows = new ArrayList<>();
        do {
            ps.expectOp("(");
            List<Object> vals = new ArrayList<>();
            do {
                vals.add(ps.literal());
            } while (ps.acceptOp(","));
            ps.expectOp(")");
            Object[] r = new Object[tb.cols.length];
            for (int i = 0; i < r.length && i < vals.size(); i++) {
                r[i] = vals.get(i);
            }
            newRows.add(r);
        } while (ps.acceptOp(","));
        ps.expectEnd();
        tb.rows.addAll(newRows);
    }

    // ===================== name resolution =====================

    static final class Source {
        final Table tb;
        final String alias;
        final int off;

        Source(Table tb, String alias, int off) {
            this.tb = tb;
            this.alias = alias;
            this.off = off;
        }
    }

    static void resolve(Node n, Source[] src, int vis) {
        if (n.op == OP_COL) {
            resolveCol(n, src, vis);
            return;
        }
        for (Node k : n.kids) {
            resolve(k, src, vis);
        }
    }

    static void resolveCol(Node n, Source[] src, int vis) {
        if (n.qual != null) {
            for (int i = 0; i < vis; i++) {
                if (src[i].alias.equals(n.qual)) {
                    int c = src[i].tb.colIndex(n.name);
                    if (c < 0) throw nameErr();
                    n.col = src[i].off + c;
                    return;
                }
            }
            throw nameErr();
        }
        int found = -1, cnt = 0;
        for (int i = 0; i < vis; i++) {
            int c = src[i].tb.colIndex(n.name);
            if (c >= 0) {
                cnt++;
                found = src[i].off + c;
            }
        }
        if (cnt != 1) throw nameErr();
        n.col = found;
    }

    static boolean hasAgg(Node n) {
        if (n.op == OP_AGG) return true;
        for (Node k : n.kids) {
            if (hasAgg(k)) return true;
        }
        return false;
    }

    static void checkGrouped(Node n, Set<String> gk) {
        if (gk.contains(n.key)) return;
        if (n.op == OP_AGG) return;
        if (n.op == OP_COL) throw nameErr();
        for (Node k : n.kids) {
            checkGrouped(k, gk);
        }
    }

    // ===================== values =====================

    static long num(Object v) {
        if (v instanceof Long x) return x;
        throw valueErr();
    }

    static String toText(Object v) {
        return v instanceof Long ? v.toString() : (String) v;
    }

    static int cpCompare(String a, String b) {
        int i = 0, j = 0;
        while (i < a.length() && j < b.length()) {
            int ca = a.codePointAt(i), cb = b.codePointAt(j);
            if (ca != cb) return ca < cb ? -1 : 1;
            i += Character.charCount(ca);
            j += Character.charCount(cb);
        }
        boolean ea = i >= a.length(), eb = j >= b.length();
        if (ea && eb) return 0;
        return ea ? -1 : 1;
    }

    // Both values non-null. Numbers sort before texts.
    static int cmpVals(Object a, Object b) {
        if (a instanceof Long x) {
            if (b instanceof Long y) return Long.compare(x, y);
            return -1;
        }
        if (b instanceof String t) return cpCompare((String) a, t);
        return 1;
    }

    // NULL first in ascending order.
    static int cmpSort(Object a, Object b) {
        if (a == null) return b == null ? 0 : -1;
        if (b == null) return 1;
        return cmpVals(a, b);
    }

    static Boolean truth(Object v) {
        if (v == null) return null;
        if (v instanceof Long x) return x != 0;
        throw valueErr();
    }

    static boolean isTrue(Object v) {
        return Boolean.TRUE.equals(truth(v));
    }

    static Boolean not3(Boolean a) {
        return a == null ? null : !a;
    }

    static Boolean and3(Boolean a, Boolean b) {
        if (Boolean.FALSE.equals(a) || Boolean.FALSE.equals(b)) return Boolean.FALSE;
        if (a == null || b == null) return null;
        return Boolean.TRUE;
    }

    static Boolean or3(Boolean a, Boolean b) {
        if (Boolean.TRUE.equals(a) || Boolean.TRUE.equals(b)) return Boolean.TRUE;
        if (a == null || b == null) return null;
        return Boolean.FALSE;
    }

    static Object b2v(Boolean b) {
        return b == null ? null : (Object) (b ? 1L : 0L);
    }

    static Object arith(int op, Object a, Object b) {
        if (a == null || b == null) return null;
        long x = num(a), y = num(b);
        try {
            switch (op) {
                case OP_ADD:
                    return Math.addExact(x, y);
                case OP_SUB:
                    return Math.subtractExact(x, y);
                case OP_MUL:
                    return Math.multiplyExact(x, y);
                case OP_DIV:
                    if (y == 0) return null;
                    if (x == Long.MIN_VALUE && y == -1) throw valueErr();
                    return x / y;
                default:
                    if (y == 0) return null;
                    return x % y;
            }
        } catch (ArithmeticException e) {
            throw valueErr();
        }
    }

    static boolean like(String s, String pat) {
        int[] a = s.codePoints().toArray();
        int[] b = pat.codePoints().toArray();
        int i = 0, j = 0, star = -1, mark = 0;
        while (i < a.length) {
            if (j < b.length && b[j] == '%') {
                star = j++;
                mark = i;
            } else if (j < b.length && (b[j] == '_' || b[j] == a[i])) {
                i++;
                j++;
            } else if (star >= 0) {
                j = star + 1;
                i = ++mark;
            } else {
                return false;
            }
        }
        while (j < b.length && b[j] == '%') {
            j++;
        }
        return j == b.length;
    }

    static Object aggregate(Node n, List<Object[]> grp) {
        if (n.star) return (long) grp.size();
        List<Object> vals = new ArrayList<>();
        for (Object[] r : grp) {
            Object v = eval(n.kids[0], r, null);
            if (v != null) vals.add(v);
        }
        switch (n.fn) {
            case "COUNT":
                if (n.distinct) return (long) (new HashSet<>(vals).size());
                return (long) vals.size();
            case "SUM": {
                if (vals.isEmpty()) return null;
                BigInteger s = BigInteger.ZERO;
                for (Object v : vals) {
                    if (v instanceof String) throw valueErr();
                    s = s.add(BigInteger.valueOf((Long) v));
                }
                if (s.bitLength() > 63) throw valueErr();
                return s.longValue();
            }
            case "MIN":
            case "MAX": {
                boolean isMin = n.fn.equals("MIN");
                Object best = null;
                for (Object v : vals) {
                    if (best == null) {
                        best = v;
                    } else {
                        int c = cmpVals(v, best);
                        if (isMin ? c < 0 : c > 0) best = v;
                    }
                }
                return best;
            }
            default:
                throw new IllegalStateException();
        }
    }

    // ===================== expression evaluation =====================

    static Object eval(Node n, Object[] row, List<Object[]> grp) {
        switch (n.op) {
            case OP_LIT:
                return n.val;
            case OP_COL:
                return row[n.col];
            case OP_NEG: {
                Object v = eval(n.kids[0], row, grp);
                if (v == null) return null;
                long x = num(v);
                if (x == Long.MIN_VALUE) throw valueErr();
                return -x;
            }
            case OP_NOT:
                return b2v(not3(truth(eval(n.kids[0], row, grp))));
            case OP_AND: {
                Boolean a = truth(eval(n.kids[0], row, grp));
                Boolean b = truth(eval(n.kids[1], row, grp));
                return b2v(and3(a, b));
            }
            case OP_OR: {
                Boolean a = truth(eval(n.kids[0], row, grp));
                Boolean b = truth(eval(n.kids[1], row, grp));
                return b2v(or3(a, b));
            }
            case OP_CMP: {
                Object a = eval(n.kids[0], row, grp);
                Object b = eval(n.kids[1], row, grp);
                if (a == null || b == null) return null;
                int c = cmpVals(a, b);
                boolean r;
                switch (n.fn) {
                    case "=":
                        r = c == 0;
                        break;
                    case "<>":
                        r = c != 0;
                        break;
                    case "<":
                        r = c < 0;
                        break;
                    case "<=":
                        r = c <= 0;
                        break;
                    case ">":
                        r = c > 0;
                        break;
                    default:
                        r = c >= 0;
                        break;
                }
                return r ? 1L : 0L;
            }
            case OP_ADD:
            case OP_SUB:
            case OP_MUL:
            case OP_DIV:
            case OP_MOD: {
                Object a = eval(n.kids[0], row, grp);
                Object b = eval(n.kids[1], row, grp);
                return arith(n.op, a, b);
            }
            case OP_CAT: {
                Object a = eval(n.kids[0], row, grp);
                Object b = eval(n.kids[1], row, grp);
                if (a == null || b == null) return null;
                return toText(a) + toText(b);
            }
            case OP_ISNULL: {
                Object v = eval(n.kids[0], row, grp);
                return (v == null) != n.neg ? 1L : 0L;
            }
            case OP_IN: {
                Object x = eval(n.kids[0], row, grp);
                boolean found = false, anyNull = false;
                for (int i = 1; i < n.kids.length; i++) {
                    Object v = eval(n.kids[i], row, grp);
                    if (v == null) {
                        anyNull = true;
                    } else if (x != null && cmpVals(x, v) == 0) {
                        found = true;
                    }
                }
                Boolean r;
                if (found) r = Boolean.TRUE;
                else if (x == null || anyNull) r = null;
                else r = Boolean.FALSE;
                if (n.neg) r = not3(r);
                return b2v(r);
            }
            case OP_BETWEEN: {
                Object x = eval(n.kids[0], row, grp);
                Object lo = eval(n.kids[1], row, grp);
                Object hi = eval(n.kids[2], row, grp);
                Boolean ge = (x == null || lo == null) ? null : Boolean.valueOf(cmpVals(x, lo) >= 0);
                Boolean le = (x == null || hi == null) ? null : Boolean.valueOf(cmpVals(x, hi) <= 0);
                Boolean r = and3(ge, le);
                if (n.neg) r = not3(r);
                return b2v(r);
            }
            case OP_LIKE: {
                Object x = eval(n.kids[0], row, grp);
                Object pt = eval(n.kids[1], row, grp);
                if (x == null || pt == null) return null;
                boolean m = like(toText(x), toText(pt));
                if (n.neg) m = !m;
                return m ? 1L : 0L;
            }
            case OP_CASE: {
                int m = n.kids.length;
                int pairs = n.hasElse ? (m - 1) / 2 : m / 2;
                for (int i = 0; i < pairs; i++) {
                    if (isTrue(eval(n.kids[2 * i], row, grp))) {
                        return eval(n.kids[2 * i + 1], row, grp);
                    }
                }
                if (n.hasElse) return eval(n.kids[m - 1], row, grp);
                return null;
            }
            case OP_COALESCE: {
                for (Node k : n.kids) {
                    Object v = eval(k, row, grp);
                    if (v != null) return v;
                }
                return null;
            }
            case OP_LENGTH: {
                Object v = eval(n.kids[0], row, grp);
                if (v == null) return null;
                String s = toText(v);
                return (long) s.codePointCount(0, s.length());
            }
            case OP_UPPER: {
                Object v = eval(n.kids[0], row, grp);
                if (v == null) return null;
                String s = toText(v);
                StringBuilder sb = new StringBuilder(s.length());
                for (int i = 0; i < s.length(); i++) {
                    char c = s.charAt(i);
                    sb.append(c >= 'a' && c <= 'z' ? (char) (c - 32) : c);
                }
                return sb.toString();
            }
            case OP_ABS: {
                Object v = eval(n.kids[0], row, grp);
                if (v == null) return null;
                long x = num(v);
                if (x == Long.MIN_VALUE) throw valueErr();
                return Math.abs(x);
            }
            case OP_AGG:
                return aggregate(n, grp != null ? grp : Collections.singletonList(row));
            default:
                throw new IllegalStateException();
        }
    }

    // ===================== query execution =====================

    static final class Rec {
        final Object[] vals;
        final Object[] keys;

        Rec(Object[] vals, Object[] keys) {
            this.vals = vals;
            this.keys = keys;
        }
    }

    static final class KeyOut {
        boolean desc;
        int itemRef = -1;
        Node expr;
    }

    static Rec project(Node[] ie, KeyOut[] ko, Object[] row, List<Object[]> grp) {
        Object[] vals = new Object[ie.length];
        for (int i = 0; i < ie.length; i++) {
            vals[i] = eval(ie[i], row, grp);
        }
        Object[] kv = new Object[ko.length];
        for (int j = 0; j < ko.length; j++) {
            kv[j] = ko[j].itemRef >= 0 ? vals[ko[j].itemRef] : eval(ko[j].expr, row, grp);
        }
        return new Rec(vals, kv);
    }

    static List<String> runSelect(SelectAst s) {
        int nS = s.srcs.size();
        Source[] src = new Source[nS];
        Set<String> aliases = new HashSet<>();
        int W = 0;
        for (int i = 0; i < nS; i++) {
            SrcAst a = s.srcs.get(i);
            Table tb = tables.get(a.table);
            if (tb == null) throw nameErr();
            if (!aliases.add(a.alias)) throw nameErr();
            src[i] = new Source(tb, a.alias, W);
            W += tb.cols.length;
        }
        for (int i = 1; i < nS; i++) {
            resolve(s.srcs.get(i).on, src, i + 1);
        }
        if (s.where != null) resolve(s.where, src, nS);
        for (Node g : s.groupBy) resolve(g, src, nS);
        if (s.having != null) resolve(s.having, src, nS);

        // select list
        List<Node> ieL = new ArrayList<>();
        List<String> inm = new ArrayList<>();
        List<String> ikeys = new ArrayList<>();
        if (s.star) {
            for (Source so : src) {
                for (int c = 0; c < so.tb.cols.length; c++) {
                    String cn = so.tb.cols[c];
                    Node n = new Node(OP_COL, new Node[0]);
                    n.qual = so.alias;
                    n.name = cn;
                    n.col = so.off + c;
                    n.key = canonOf(List.of(new Token(T_ID, so.alias), new Token(T_OP, "."),
                            new Token(T_ID, cn)), 0, 3);
                    ieL.add(n);
                    inm.add(cn);
                    ikeys.add(n.key);
                }
            }
        } else {
            for (ItemAst it : s.items) {
                resolve(it.expr, src, nS);
                ieL.add(it.expr);
                inm.add(it.alias != null ? it.alias : (it.expr.op == OP_COL ? it.expr.name : null));
                ikeys.add(it.expr.key);
            }
        }
        Node[] ie = ieL.toArray(new Node[0]);
        int ni = ie.length;

        // order keys
        KeyOut[] ko = new KeyOut[s.keys.size()];
        for (int j = 0; j < ko.length; j++) {
            KeyAst k = s.keys.get(j);
            KeyOut o = new KeyOut();
            o.desc = k.desc;
            ko[j] = o;
            if (k.isPos) {
                if (k.pos < 1 || k.pos > ni) throw nameErr();
                o.itemRef = (int) (k.pos - 1);
                continue;
            }
            int f = -1;
            if (k.bareName != null) {
                for (int i = 0; i < ni && f < 0; i++) {
                    if (k.bareName.equals(inm.get(i))) f = i;
                }
            } else {
                for (int i = 0; i < ni && f < 0; i++) {
                    if (k.key.equals(ikeys.get(i))) f = i;
                }
            }
            if (f >= 0) {
                o.itemRef = f;
                continue;
            }
            if (s.distinct) throw nameErr();
            resolve(k.expr, src, nS);
            o.expr = k.expr;
        }

        // grouping checks
        boolean anyAgg = s.having != null && hasAgg(s.having);
        for (Node n : ie) {
            if (hasAgg(n)) anyAgg = true;
        }
        for (KeyOut o : ko) {
            if (o.expr != null && hasAgg(o.expr)) anyAgg = true;
        }
        boolean grouped = !s.groupBy.isEmpty() || anyAgg;
        if (grouped) {
            Set<String> gk = new HashSet<>();
            for (Node g : s.groupBy) gk.add(g.key);
            for (Node n : ie) checkGrouped(n, gk);
            if (s.having != null) checkGrouped(s.having, gk);
            for (KeyOut o : ko) {
                if (o.expr != null) checkGrouped(o.expr, gk);
            }
        }

        // joins
        List<Object[]> rows = new ArrayList<>();
        for (Object[] r : src[0].tb.rows) {
            Object[] c = new Object[W];
            System.arraycopy(r, 0, c, 0, r.length);
            rows.add(c);
        }
        for (int i = 1; i < nS; i++) {
            Source sj = src[i];
            SrcAst sa = s.srcs.get(i);
            List<Object[]> next = new ArrayList<>();
            Object[] scratch = new Object[W];
            for (Object[] left : rows) {
                boolean matched = false;
                for (Object[] r : sj.tb.rows) {
                    System.arraycopy(left, 0, scratch, 0, W);
                    System.arraycopy(r, 0, scratch, sj.off, r.length);
                    if (isTrue(eval(sa.on, scratch, null))) {
                        next.add(scratch.clone());
                        matched = true;
                    }
                }
                if (!matched && sa.left) next.add(left.clone());
            }
            rows = next;
        }

        // where
        if (s.where != null) {
            List<Object[]> f = new ArrayList<>();
            for (Object[] r : rows) {
                if (isTrue(eval(s.where, r, null))) f.add(r);
            }
            rows = f;
        }

        // groups / projection
        List<Rec> recs = new ArrayList<>();
        if (grouped) {
            List<List<Object[]>> groups = new ArrayList<>();
            if (s.groupBy.isEmpty()) {
                groups.add(rows);
            } else {
                Map<List<Object>, List<Object[]>> m = new LinkedHashMap<>();
                for (Object[] r : rows) {
                    List<Object> gkey = new ArrayList<>(s.groupBy.size());
                    for (Node g : s.groupBy) gkey.add(eval(g, r, null));
                    List<Object[]> l = m.get(gkey);
                    if (l == null) {
                        l = new ArrayList<>();
                        m.put(gkey, l);
                    }
                    l.add(r);
                }
                groups.addAll(m.values());
            }
            for (List<Object[]> g : groups) {
                Object[] first = g.isEmpty() ? new Object[W] : g.get(0);
                if (s.having != null && !isTrue(eval(s.having, first, g))) continue;
                recs.add(project(ie, ko, first, g));
            }
        } else {
            for (Object[] r : rows) {
                if (s.having != null && !isTrue(eval(s.having, r, null))) continue;
                recs.add(project(ie, ko, r, null));
            }
        }

        // distinct
        if (s.distinct) {
            Set<List<Object>> seen = new HashSet<>();
            List<Rec> d = new ArrayList<>();
            for (Rec r : recs) {
                if (seen.add(Arrays.asList(r.vals))) d.add(r);
            }
            recs = d;
        }

        // order by (stable)
        if (ko.length > 0) {
            recs.sort((a, b) -> {
                for (int j = 0; j < ko.length; j++) {
                    int c = cmpSort(a.keys[j], b.keys[j]);
                    if (ko[j].desc) c = -c;
                    if (c != 0) return c;
                }
                return 0;
            });
        }

        // offset / limit
        int cnt = recs.size();
        int from = 0;
        if (s.offset != null) from = (int) Math.min(s.offset, (long) cnt);
        int to = cnt;
        if (s.limit != null) {
            long avail = cnt - from;
            to = s.limit >= avail ? cnt : from + s.limit.intValue();
        }

        List<String> lines = new ArrayList<>();
        for (int i = from; i < to; i++) {
            Object[] v = recs.get(i).vals;
            StringBuilder sb = new StringBuilder();
            for (int j = 0; j < v.length; j++) {
                if (j > 0) sb.append('|');
                sb.append(v[j] == null ? "NULL" : v[j].toString());
            }
            lines.add(sb.toString());
        }
        return lines;
    }

    // ===================== main =====================

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        PrintWriter out = new PrintWriter(new BufferedWriter(new OutputStreamWriter(System.out, StandardCharsets.UTF_8)));
        String line;
        while ((line = in.readLine()) != null) {
            if (line.isBlank()) continue;
            try {
                List<Token> toks = lex(line);
                Token first = toks.get(0);
                if (Parser.isKw(first, "TABLE")) {
                    doTable(toks);
                } else if (Parser.isKw(first, "INSERT")) {
                    doInsert(toks);
                } else if (Parser.isKw(first, "SELECT")) {
                    SelectAst sel = new Parser(toks).parseSelect();
                    List<String> rows = runSelect(sel);
                    for (String r : rows) {
                        out.print(r);
                        out.print('\n');
                    }
                    out.print("(" + rows.size() + " rows)\n");
                } else {
                    throw syntax();
                }
            } catch (SqlError e) {
                out.print("ERROR " + e.kind + "\n");
            }
        }
        out.flush();
    }
}
}
