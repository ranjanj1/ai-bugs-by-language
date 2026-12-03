import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * A calculator that knows units. Reads commands from stdin, writes results to stdout.
 */
public class Main {

    static final int NB = 7;
    static final String[] BASE = {"m", "kg", "s", "A", "K", "mol", "bit"};
    static final BigInteger TEN = BigInteger.TEN;

    // ===================== errors =====================

    static final class CalcError extends RuntimeException {
        final String kind;

        CalcError(String kind) {
            super(kind, null, false, false);
            this.kind = kind;
        }
    }

    static CalcError err(String kind) {
        return new CalcError(kind);
    }

    // ===================== exact fractions =====================

    static final class Frac {
        static final Frac ZERO = new Frac(BigInteger.ZERO, BigInteger.ONE);
        static final Frac ONE = new Frac(BigInteger.ONE, BigInteger.ONE);

        final BigInteger n;
        final BigInteger d; // d > 0, gcd(|n|, d) = 1

        Frac(BigInteger n, BigInteger d) {
            if (d.signum() == 0) {
                throw new ArithmeticException("zero denominator");
            }
            if (d.signum() < 0) {
                n = n.negate();
                d = d.negate();
            }
            BigInteger g = n.gcd(d);
            if (!g.equals(BigInteger.ONE)) {
                n = n.divide(g);
                d = d.divide(g);
            }
            this.n = n;
            this.d = d;
        }

        static Frac of(long x) {
            return new Frac(BigInteger.valueOf(x), BigInteger.ONE);
        }

        static Frac of(BigInteger x) {
            return new Frac(x, BigInteger.ONE);
        }

        Frac add(Frac o) {
            return new Frac(n.multiply(o.d).add(o.n.multiply(d)), d.multiply(o.d));
        }

        Frac sub(Frac o) {
            return new Frac(n.multiply(o.d).subtract(o.n.multiply(d)), d.multiply(o.d));
        }

        Frac mul(Frac o) {
            return new Frac(n.multiply(o.n), d.multiply(o.d));
        }

        Frac div(Frac o) { // o must be nonzero
            return new Frac(n.multiply(o.d), d.multiply(o.n));
        }

        Frac neg() {
            return new Frac(n.negate(), d);
        }

        Frac abs() {
            return n.signum() < 0 ? neg() : this;
        }

        int signum() {
            return n.signum();
        }

        boolean isZero() {
            return n.signum() == 0;
        }

        boolean isInt() {
            return d.equals(BigInteger.ONE);
        }

        int cmp(Frac o) {
            return n.multiply(o.d).compareTo(o.n.multiply(d));
        }

        Frac pow(int k) { // this must be nonzero when k < 0
            if (k == 0) return ONE;
            if (k > 0) return new Frac(n.pow(k), d.pow(k));
            return new Frac(d.pow(-k), n.pow(-k));
        }

        BigInteger floor() {
            BigInteger[] qr = n.divideAndRemainder(d);
            BigInteger q = qr[0];
            if (qr[1].signum() < 0) q = q.subtract(BigInteger.ONE);
            return q;
        }
    }

    static Frac pow10(int e) {
        return e >= 0 ? Frac.of(TEN.pow(e)) : new Frac(BigInteger.ONE, TEN.pow(-e));
    }

    // ===================== quantities =====================

    /** A quantity: exact value (in base units) with dimension exponents. */
    static final class Q {
        final Frac v;
        final Frac[] dim;

        Q(Frac v, Frac[] dim) {
            this.v = v;
            this.dim = dim;
        }
    }

    static Frac[] zeroDim() {
        Frac[] d = new Frac[NB];
        Arrays.fill(d, Frac.ZERO);
        return d;
    }

    static Frac[] addDims(Frac[] a, Frac[] b, boolean plus) {
        Frac[] r = new Frac[NB];
        for (int i = 0; i < NB; i++) {
            r[i] = plus ? a[i].add(b[i]) : a[i].sub(b[i]);
        }
        return r;
    }

    static Frac[] scaleDims(Frac[] a, Frac f) {
        Frac[] r = new Frac[NB];
        for (int i = 0; i < NB; i++) {
            r[i] = a[i].mul(f);
        }
        return r;
    }

    static boolean sameDim(Frac[] a, Frac[] b) {
        for (int i = 0; i < NB; i++) {
            if (a[i].cmp(b[i]) != 0) return false;
        }
        return true;
    }

    static boolean isPure(Frac[] a) {
        for (int i = 0; i < NB; i++) {
            if (!a[i].isZero()) return false;
        }
        return true;
    }

    static final Map<String, Q> baseUnits = new HashMap<>();
    static final Map<String, Q> units = new HashMap<>();
    static final Map<String, Frac> prefixes = new HashMap<>();
    static final Map<String, Q> vars = new HashMap<>();

    static {
        for (int i = 0; i < NB; i++) {
            Frac[] dim = zeroDim();
            dim[i] = Frac.ONE;
            baseUnits.put(BASE[i], new Q(Frac.ONE, dim));
        }
    }

    // ===================== integer roots =====================

    /** Floor of the q-th root of x (x >= 0, q >= 1). */
    static BigInteger iroot(BigInteger x, int q) {
        if (x.signum() == 0) return BigInteger.ZERO;
        if (q == 1) return x;
        int bl = x.bitLength();
        BigInteger lo = BigInteger.ZERO;
        BigInteger hi = BigInteger.ONE.shiftLeft(bl / q + 1); // hi^q > x
        while (lo.compareTo(hi) < 0) {
            BigInteger mid = lo.add(hi).add(BigInteger.ONE).shiftRight(1);
            if (mid.pow(q).compareTo(x) <= 0) {
                lo = mid;
            } else {
                hi = mid.subtract(BigInteger.ONE);
            }
        }
        return lo;
    }

    // ===================== number formatting =====================

    static final class Rnd {
        final BigInteger digits; // 10^11 <= digits < 10^12
        final int exp;           // exponent of the first digit

        Rnd(BigInteger digits, int exp) {
            this.digits = digits;
            this.exp = exp;
        }

        Frac value() {
            return new Frac(digits, BigInteger.ONE).mul(pow10(exp - 11));
        }
    }

    /** Rounds x > 0 to 12 significant digits, half to even. */
    static Rnd round12(Frac x) {
        int e = x.n.toString().length() - x.d.toString().length();
        while (x.cmp(pow10(e)) < 0) e--;
        while (x.cmp(pow10(e + 1)) >= 0) e++;
        Frac scaled = x.mul(pow10(11 - e));
        BigInteger[] qr = scaled.n.divideAndRemainder(scaled.d);
        BigInteger nd = qr[0];
        int c = qr[1].shiftLeft(1).compareTo(scaled.d);
        if (c > 0 || (c == 0 && nd.testBit(0))) {
            nd = nd.add(BigInteger.ONE);
        }
        if (nd.equals(TEN.pow(12))) {
            nd = TEN.pow(11);
            e++;
        }
        return new Rnd(nd, e);
    }

    /** General number format: 12 significant digits, scientific if the first digit's exponent is < -6 or > 14. */
    static String fmt(Frac x) {
        if (x.isZero()) return "0";
        boolean neg = x.signum() < 0;
        Rnd r = round12(x.abs());
        String ds = r.digits.toString();
        int end = ds.length();
        while (end > 1 && ds.charAt(end - 1) == '0') end--;
        ds = ds.substring(0, end);
        int e = r.exp;
        String s;
        if (e < -6 || e > 14) {
            s = ds.substring(0, 1) + (ds.length() > 1 ? "." + ds.substring(1) : "") + "e" + e;
        } else if (e >= 0) {
            String ip;
            String fp;
            if (ds.length() <= e + 1) {
                ip = ds + "0".repeat(e + 1 - ds.length());
                fp = "";
            } else {
                ip = ds.substring(0, e + 1);
                fp = ds.substring(e + 1);
            }
            s = fp.isEmpty() ? ip : ip + "." + fp;
        } else {
            s = "0." + "0".repeat(-e - 1) + ds;
        }
        return (neg ? "-" : "") + s;
    }

    /** Plain decimal notation of a nonnegative terminating decimal, no trailing zeros. */
    static String plain(Frac t) {
        if (t.isZero()) return "0";
        int m = 0;
        BigInteger p = BigInteger.ONE;
        while (p.mod(t.d).signum() != 0) {
            p = p.multiply(TEN);
            m++;
        }
        String s = t.n.multiply(p.divide(t.d)).toString();
        if (m == 0) return s;
        if (s.length() < m + 1) {
            s = "0".repeat(m + 1 - s.length()) + s;
        }
        String ip = s.substring(0, s.length() - m);
        String fp = s.substring(s.length() - m);
        int end = fp.length();
        while (end > 0 && fp.charAt(end - 1) == '0') end--;
        fp = fp.substring(0, end);
        return fp.isEmpty() ? ip : ip + "." + fp;
    }

    static String expStr(Frac e) {
        if (e.isInt()) return e.n.toString();
        return "(" + e.n + "/" + e.d + ")";
    }

    /** Base unit part of a SHOW line, e.g. " m^2 kg s^-2". */
    static String dimStr(Frac[] dim) {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < NB; i++) {
            if (dim[i].isZero()) continue;
            sb.append(' ').append(BASE[i]);
            if (!(dim[i].isInt() && dim[i].n.equals(BigInteger.ONE))) {
                sb.append('^').append(expStr(dim[i]));
            }
        }
        return sb.toString();
    }

    // ===================== lexer =====================

    static final int T_NUM = 0, T_IDENT = 1, T_VAR = 2, T_LP = 3, T_RP = 4, T_PLUS = 5, T_MINUS = 6,
            T_STAR = 7, T_SLASH = 8, T_CARET = 9, T_COMMA = 10, T_EQ = 11, T_EOF = 12;

    static final class Tok {
        final int type;
        final String text;

        Tok(int type, String text) {
            this.type = type;
            this.text = text;
        }
    }

    static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    static boolean isLetter(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    static List<Tok> lex(String s) {
        List<Tok> out = new ArrayList<>();
        int n = s.length();
        int i = 0;
        while (i < n) {
            char c = s.charAt(i);
            if (c == ' ' || c == '\t') {
                i++;
            } else if (isDigit(c)) {
                int st = i;
                while (i < n && isDigit(s.charAt(i))) i++;
                if (i + 1 < n && s.charAt(i) == '.' && isDigit(s.charAt(i + 1))) {
                    i++;
                    while (i < n && isDigit(s.charAt(i))) i++;
                }
                if (i < n && s.charAt(i) == 'e') {
                    int j = i + 1;
                    if (j < n && (s.charAt(j) == '+' || s.charAt(j) == '-')) j++;
                    if (j < n && isDigit(s.charAt(j))) {
                        i = j;
                        while (i < n && isDigit(s.charAt(i))) i++;
                    }
                }
                out.add(new Tok(T_NUM, s.substring(st, i)));
            } else if (isLetter(c)) {
                int st = i;
                while (i < n && isLetter(s.charAt(i))) i++;
                out.add(new Tok(T_IDENT, s.substring(st, i)));
            } else if (c == '$') {
                int st = i;
                i++;
                int ls = i;
                while (i < n && isLetter(s.charAt(i))) i++;
                if (i == ls) throw err("SYNTAX");
                out.add(new Tok(T_VAR, s.substring(st, i)));
            } else {
                int type;
                switch (c) {
                    case '+': type = T_PLUS; break;
                    case '-': type = T_MINUS; break;
                    case '*': type = T_STAR; break;
                    case '/': type = T_SLASH; break;
                    case '^': type = T_CARET; break;
                    case '(': type = T_LP; break;
                    case ')': type = T_RP; break;
                    case ',': type = T_COMMA; break;
                    case '=': type = T_EQ; break;
                    default: throw err("SYNTAX");
                }
                out.add(new Tok(type, String.valueOf(c)));
                i++;
            }
        }
        out.add(new Tok(T_EOF, ""));
        return out;
    }

    static Frac parseNumber(String s) {
        int ei = s.indexOf('e');
        String mant = ei >= 0 ? s.substring(0, ei) : s;
        BigInteger ex = ei >= 0 ? new BigInteger(s.substring(ei + 1)) : BigInteger.ZERO;
        int dot = mant.indexOf('.');
        String ip = dot >= 0 ? mant.substring(0, dot) : mant;
        String fp = dot >= 0 ? mant.substring(dot + 1) : "";
        BigInteger digits = new BigInteger(ip + fp);
        BigInteger scale = ex.subtract(BigInteger.valueOf(fp.length()));
        if (scale.abs().compareTo(BigInteger.valueOf(100000)) > 0) throw err("SYNTAX");
        int sc = scale.intValue();
        if (sc >= 0) return new Frac(digits.multiply(TEN.pow(sc)), BigInteger.ONE);
        return new Frac(digits, TEN.pow(-sc));
    }

    // ===================== AST and parser =====================

    static final class Node {
        static final int NUM = 0, UNIT = 1, VAR = 2, NEG = 3, ABS = 4, BIN = 5, POW = 6;

        final int kind;
        Frac num;        // NUM
        String name;     // UNIT, VAR
        Q resolved;      // UNIT, VAR (filled by resolve)
        char op;         // BIN: + - * /
        Node a, b;       // children
        BigInteger ep, eq; // POW: exponent ep/eq, reduced, eq >= 1

        Node(int kind) {
            this.kind = kind;
        }
    }

    static Node bin(char op, Node a, Node b) {
        Node n = new Node(Node.BIN);
        n.op = op;
        n.a = a;
        n.b = b;
        return n;
    }

    static boolean isWord(Tok t, String w) {
        return t.type == T_IDENT && t.text.equals(w);
    }

    /** Can this token start an atom (inside a juxtaposition)? */
    static boolean startsAtom(Tok t) {
        if (t.type == T_NUM || t.type == T_VAR || t.type == T_LP) return true;
        return t.type == T_IDENT && !t.text.equals("per") && !t.text.equals("IN");
    }

    static final class Parser {
        private final List<Tok> toks;
        private int pos = 0;

        Parser(List<Tok> toks) {
            this.toks = toks;
        }

        Tok peek() {
            return toks.get(pos);
        }

        Tok peekAt(int k) {
            return toks.get(Math.min(pos + k, toks.size() - 1));
        }

        Tok next() {
            Tok t = toks.get(pos);
            if (t.type != T_EOF) pos++;
            return t;
        }

        Tok expect(int type) {
            Tok t = next();
            if (t.type != type) throw err("SYNTAX");
            return t;
        }

        void expectEnd() {
            if (peek().type != T_EOF) throw err("SYNTAX");
        }

        boolean atIn() {
            return isWord(peek(), "IN");
        }

        // sum: product { (+|-) product }
        Node sum() {
            Node left = product();
            while (peek().type == T_PLUS || peek().type == T_MINUS) {
                char op = next().type == T_PLUS ? '+' : '-';
                Node right = product();
                left = bin(op, left, right);
            }
            return left;
        }

        // product: factor { (* | / | per) factor }, left to right
        Node product() {
            Node left = factor();
            while (true) {
                Tok t = peek();
                if (t.type == T_STAR) {
                    next();
                    Node right = factor();
                    left = bin('*', left, right);
                } else if (t.type == T_SLASH || isWord(t, "per")) {
                    next();
                    Node right = factor();
                    left = bin('/', left, right);
                } else {
                    return left;
                }
            }
        }

        // factor: sign factor | juxta
        Node factor() {
            Tok t = peek();
            if (t.type == T_MINUS) {
                next();
                Node inner = factor();
                Node n = new Node(Node.NEG);
                n.a = inner;
                return n;
            }
            if (t.type == T_PLUS) {
                next();
                return factor();
            }
            return juxta();
        }

        // juxta: power { power }; a bare number may only stand first
        Node juxta() {
            if (!startsAtom(peek())) throw err("SYNTAX");
            Node acc = power();
            while (startsAtom(peek())) {
                if (peek().type == T_NUM) throw err("SYNTAX");
                Node p = power();
                acc = bin('*', acc, p);
            }
            return acc;
        }

        // power: atom [ ^ exponent ]
        Node power() {
            Node base = atom();
            if (peek().type == T_CARET) {
                next();
                Node n = new Node(Node.POW);
                n.a = base;
                parseExponent(n);
                return n;
            }
            return base;
        }

        // exponent: whole number with optional '-', or (p/q) with optional '-' on p
        void parseExponent(Node node) {
            if (peek().type == T_LP) {
                next();
                boolean neg = false;
                if (peek().type == T_MINUS) {
                    next();
                    neg = true;
                }
                BigInteger num = digitsValue(expect(T_NUM));
                if (neg) num = num.negate();
                expect(T_SLASH);
                BigInteger den = digitsValue(expect(T_NUM));
                expect(T_RP);
                setExp(node, num, den);
            } else {
                boolean neg = false;
                if (peek().type == T_MINUS) {
                    next();
                    neg = true;
                }
                BigInteger v = digitsValue(expect(T_NUM));
                if (neg) v = v.negate();
                setExp(node, v, BigInteger.ONE);
            }
        }

        BigInteger digitsValue(Tok t) {
            for (int i = 0; i < t.text.length(); i++) {
                if (!isDigit(t.text.charAt(i))) throw err("SYNTAX");
            }
            return new BigInteger(t.text);
        }

        void setExp(Node node, BigInteger num, BigInteger den) {
            if (den.signum() == 0) throw err("SYNTAX");
            Frac f = new Frac(num, den);
            if (f.cmp(Frac.of(60)) > 0 || f.cmp(Frac.of(-60)) < 0) throw err("SYNTAX");
            if (!f.isInt() && f.d.compareTo(BigInteger.valueOf(9)) > 0) throw err("SYNTAX");
            node.ep = f.n;
            node.eq = f.d;
        }

        // atom: number | unit | $variable | ( sum ) | sqrt( sum ) | abs( sum )
        Node atom() {
            Tok tk = peek();
            if (tk.type == T_NUM) {
                next();
                Node n = new Node(Node.NUM);
                n.num = parseNumber(tk.text);
                return n;
            }
            if (tk.type == T_VAR) {
                next();
                Node n = new Node(Node.VAR);
                n.name = tk.text;
                return n;
            }
            if (tk.type == T_LP) {
                next();
                Node inner = sum();
                expect(T_RP);
                return inner;
            }
            if (tk.type == T_IDENT) {
                if ((tk.text.equals("sqrt") || tk.text.equals("abs")) && peekAt(1).type == T_LP) {
                    next(); // function name
                    next(); // (
                    Node inner = sum();
                    expect(T_RP);
                    if (tk.text.equals("abs")) {
                        Node n = new Node(Node.ABS);
                        n.a = inner;
                        return n;
                    }
                    Node n = new Node(Node.POW);
                    n.a = inner;
                    n.ep = BigInteger.ONE;
                    n.eq = BigInteger.valueOf(2);
                    return n;
                }
                if (!startsAtom(tk)) throw err("SYNTAX");
                next();
                Node n = new Node(Node.UNIT);
                n.name = tk.text;
                return n;
            }
            throw err("SYNTAX");
        }
    }

    // ===================== names =====================

    static Q lookupExact(String name) {
        Q q = baseUnits.get(name);
        if (q == null) q = units.get(name);
        return q;
    }

    /** Exact unit, or one prefix followed by an exact unit (longest prefix first). */
    static Q lookupStep12(String name) {
        Q q = lookupExact(name);
        if (q != null) return q;
        for (int len = name.length() - 1; len >= 1; len--) {
            Frac pv = prefixes.get(name.substring(0, len));
            if (pv == null) continue;
            Q u = lookupExact(name.substring(len));
            if (u != null) return new Q(pv.mul(u.v), u.dim);
        }
        return null;
    }

    static Q lookupUnit(String name) {
        Q q = lookupStep12(name);
        if (q != null) return q;
        if (name.length() > 1 && name.endsWith("s")) {
            return lookupStep12(name.substring(0, name.length() - 1));
        }
        return null;
    }

    /** NAME checks: every unit and variable in the tree must be known. */
    static void resolve(Node n) {
        if (n.kind == Node.UNIT) {
            n.resolved = lookupUnit(n.name);
            if (n.resolved == null) throw err("NAME");
        } else if (n.kind == Node.VAR) {
            n.resolved = vars.get(n.name);
            if (n.resolved == null) throw err("NAME");
        } else if (n.kind == Node.NUM) {
            // nothing to resolve
        } else if (n.kind == Node.BIN) {
            resolve(n.a);
            resolve(n.b);
        } else {
            resolve(n.a);
        }
    }

    // ===================== evaluation =====================

    static Q power(Q b, BigInteger p, BigInteger q) {
        if (q.equals(BigInteger.ONE)) {
            int k = p.intValue();
            if (b.v.isZero()) {
                if (k < 0) throw err("DIVZERO");
                if (k == 0) return new Q(Frac.ONE, zeroDim());
                return new Q(Frac.ZERO, scaleDims(b.dim, Frac.of((long) k)));
            }
            return new Q(b.v.pow(k), scaleDims(b.dim, Frac.of((long) k)));
        }
        int qi = q.intValue();
        if (b.v.signum() < 0 && qi % 2 == 0) throw err("DOMAIN");
        BigInteger an = b.v.n.abs();
        BigInteger ad = b.v.d;
        BigInteger rn = iroot(an, qi);
        BigInteger rd = iroot(ad, qi);
        if (!rn.pow(qi).equals(an) || !rd.pow(qi).equals(ad)) throw err("IRRATIONAL");
        if (b.v.signum() < 0) rn = rn.negate();
        Frac root = new Frac(rn, rd);
        Frac value;
        if (root.isZero()) {
            if (p.signum() < 0) throw err("DIVZERO");
            value = Frac.ZERO;
        } else {
            value = root.pow(p.intValue());
        }
        Frac fe = new Frac(p, q);
        return new Q(value, scaleDims(b.dim, fe));
    }

    static Q eval(Node n) {
        if (n.kind == Node.NUM) return new Q(n.num, zeroDim());
        if (n.kind == Node.UNIT || n.kind == Node.VAR) return n.resolved;
        if (n.kind == Node.NEG) {
            Q a = eval(n.a);
            return new Q(a.v.neg(), a.dim);
        }
        if (n.kind == Node.ABS) {
            Q a = eval(n.a);
            return new Q(a.v.abs(), a.dim);
        }
        if (n.kind == Node.POW) {
            Q a = eval(n.a);
            return power(a, n.ep, n.eq);
        }
        // BIN: left operand, right operand, then the operation
        Q a = eval(n.a);
        Q b = eval(n.b);
        if (n.op == '+' || n.op == '-') {
            if (!sameDim(a.dim, b.dim)) throw err("DIMENSION");
            return new Q(n.op == '+' ? a.v.add(b.v) : a.v.sub(b.v), a.dim);
        }
        if (n.op == '*') {
            return new Q(a.v.mul(b.v), addDims(a.dim, b.dim, true));
        }
        // '/'
        if (b.v.isZero()) throw err("DIVZERO");
        return new Q(a.v.div(b.v), addDims(a.dim, b.dim, false));
    }

    // ===================== conversion for SHOW ... IN =====================

    static String convert(Q v, List<String> names, List<Q> us) {
        int n = us.size();
        Q u0 = us.get(0);
        if (!sameDim(v.dim, u0.dim)) throw err("DIMENSION");
        if (n == 1) {
            if (u0.v.isZero()) throw err("DIVZERO");
            return fmt(v.v.div(u0.v)) + " " + names.get(0);
        }
        for (int i = 1; i < n; i++) {
            if (!sameDim(us.get(i).dim, u0.dim)) throw err("UNITS");
        }
        for (int i = 0; i + 1 < n; i++) {
            Q b = us.get(i + 1);
            if (b.v.isZero()) throw err("UNITS");
            Frac r = us.get(i).v.div(b.v);
            if (r.signum() <= 0 || !r.isInt()) throw err("UNITS");
        }

        Frac last = us.get(n - 1).v;
        Frac x = v.v.abs().div(last);
        Frac t = x.isZero() ? Frac.ZERO : round12(x).value();

        List<String> parts = new ArrayList<>();
        for (int i = 0; i + 1 < n; i++) {
            Frac size = us.get(i).v.div(last); // positive whole number
            BigInteger k = t.div(size).floor();
            t = t.sub(size.mul(Frac.of(k)));
            if (k.signum() != 0) {
                parts.add(k.toString() + " " + names.get(i));
            }
        }
        parts.add(plain(t) + " " + names.get(n - 1));
        if (v.v.signum() < 0) {
            parts.set(0, "-" + parts.get(0));
        }
        return String.join(" ", parts);
    }

    // ===================== commands =====================

    static void handleUnit(List<Tok> toks) {
        Parser p = new Parser(toks);
        p.next(); // UNIT
        String name = p.expect(T_IDENT).text;
        if (name.length() > 12 || name.equals("per")) throw err("SYNTAX");
        p.expect(T_EQ);
        Node e = p.sum();
        p.expectEnd();
        if (baseUnits.containsKey(name) || units.containsKey(name)) throw err("NAME");
        resolve(e);
        units.put(name, eval(e));
    }

    static void handlePrefix(List<Tok> toks) {
        Parser p = new Parser(toks);
        p.next(); // PREFIX
        String name = p.expect(T_IDENT).text;
        p.expect(T_EQ);
        Node e = p.sum();
        p.expectEnd();
        if (prefixes.containsKey(name)) throw err("NAME");
        resolve(e);
        Q q = eval(e);
        if (!isPure(q.dim)) throw err("DIMENSION");
        if (q.v.isZero()) throw err("DIVZERO");
        prefixes.put(name, q.v);
    }

    static void handleLet(List<Tok> toks) {
        Parser p = new Parser(toks);
        p.next(); // LET
        String name = p.expect(T_VAR).text;
        p.expect(T_EQ);
        Node e = p.sum();
        p.expectEnd();
        resolve(e);
        vars.put(name, eval(e));
    }

    static String handleShow(List<Tok> toks) {
        Parser p = new Parser(toks);
        p.next(); // SHOW
        Node e = p.sum();
        List<String> names = null;
        if (p.atIn()) {
            p.next();
            names = new ArrayList<>();
            names.add(p.expect(T_IDENT).text);
            while (p.peek().type == T_COMMA) {
                p.next();
                names.add(p.expect(T_IDENT).text);
            }
        }
        p.expectEnd();

        resolve(e);
        List<Q> us = new ArrayList<>();
        if (names != null) {
            for (String nm : names) {
                Q u = lookupUnit(nm);
                if (u == null) throw err("NAME");
                us.add(u);
            }
        }

        Q v = eval(e);
        if (names == null) {
            return fmt(v.v) + dimStr(v.dim);
        }
        return convert(v, names, us);
    }

    static String processLine(String raw) {
        String line = raw.strip();
        if (line.isEmpty()) return null;
        List<Tok> toks = lex(line);
        Tok first = toks.get(0);
        if (first.type != T_IDENT) throw err("SYNTAX");
        switch (first.text) {
            case "UNIT":
                handleUnit(toks);
                return null;
            case "PREFIX":
                handlePrefix(toks);
                return null;
            case "LET":
                handleLet(toks);
                return null;
            case "SHOW":
                return handleShow(toks);
            default:
                throw err("SYNTAX");
        }
    }

    static void runAll() {
        StringBuilder out = new StringBuilder();
        try (BufferedReader br = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8))) {
            String line;
            while ((line = br.readLine()) != null) {
                try {
                    String r = processLine(line);
                    if (r != null) out.append(r).append('\n');
                } catch (CalcError ce) {
                    out.append("ERROR ").append(ce.kind).append('\n');
                } catch (RuntimeException re) {
                    out.append("ERROR SYNTAX").append('\n');
                }
            }
        } catch (IOException ioe) {
            // input failure: print what we have
        }
        System.out.print(out);
        System.out.flush();
    }

    public static void main(String[] args) throws InterruptedException {
        // Large stack so deeply nested input cannot overflow the recursive parser.
        Thread worker = new Thread(null, Main::runAll, "calc", 1L << 28);
        worker.start();
        worker.join();
    }
}
