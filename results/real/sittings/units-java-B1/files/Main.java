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

public class Main {

    // ------------------------------------------------------------------
    // Errors
    // ------------------------------------------------------------------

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

    // ------------------------------------------------------------------
    // Exact rationals
    // ------------------------------------------------------------------

    static final BigInteger TEN = BigInteger.TEN;

    static final class Rat {
        static final Rat ZERO = new Rat(BigInteger.ZERO, BigInteger.ONE);
        static final Rat ONE = new Rat(BigInteger.ONE, BigInteger.ONE);

        final BigInteger n;
        final BigInteger d; // d > 0, gcd(n, d) = 1

        private Rat(BigInteger n, BigInteger d) {
            this.n = n;
            this.d = d;
        }

        static Rat of(BigInteger n, BigInteger d) {
            if (d.signum() < 0) {
                n = n.negate();
                d = d.negate();
            }
            BigInteger g = n.gcd(d);
            if (g.signum() != 0 && !g.equals(BigInteger.ONE)) {
                n = n.divide(g);
                d = d.divide(g);
            }
            return new Rat(n, d);
        }

        static Rat of(long v) {
            return new Rat(BigInteger.valueOf(v), BigInteger.ONE);
        }

        Rat add(Rat o) {
            return of(n.multiply(o.d).add(o.n.multiply(d)), d.multiply(o.d));
        }

        Rat sub(Rat o) {
            return of(n.multiply(o.d).subtract(o.n.multiply(d)), d.multiply(o.d));
        }

        Rat mul(Rat o) {
            return of(n.multiply(o.n), d.multiply(o.d));
        }

        Rat div(Rat o) {
            return of(n.multiply(o.d), d.multiply(o.n));
        }

        Rat neg() {
            return new Rat(n.negate(), d);
        }

        Rat abs() {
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

        int cmp(Rat o) {
            return n.multiply(o.d).compareTo(o.n.multiply(d));
        }

        /** Integer power; base must be nonzero when e is negative. */
        Rat powInt(int e) {
            if (e >= 0) {
                return new Rat(n.pow(e), d.pow(e));
            }
            return of(d.pow(-e), n.pow(-e));
        }

        @Override
        public boolean equals(Object o) {
            return o instanceof Rat r && n.equals(r.n) && d.equals(r.d);
        }

        @Override
        public int hashCode() {
            return n.hashCode() * 31 + d.hashCode();
        }
    }

    // ------------------------------------------------------------------
    // Quantities and dimensions
    // ------------------------------------------------------------------

    static final int NB = 7;
    static final String[] BASE = {"m", "kg", "s", "A", "K", "mol", "bit"};

    /** A value (exact) with a dimension vector (exponent per base unit). Never mutated. */
    record Q(Rat v, Rat[] d) {}

    static Rat[] zeroDims() {
        Rat[] a = new Rat[NB];
        Arrays.fill(a, Rat.ZERO);
        return a;
    }

    static Rat[] addDims(Rat[] a, Rat[] b, int sign) {
        Rat[] c = new Rat[NB];
        for (int i = 0; i < NB; i++) {
            c[i] = sign > 0 ? a[i].add(b[i]) : a[i].sub(b[i]);
        }
        return c;
    }

    static Rat[] scaleDims(Rat[] a, Rat f) {
        Rat[] c = new Rat[NB];
        for (int i = 0; i < NB; i++) {
            c[i] = a[i].mul(f);
        }
        return c;
    }

    static boolean isDimless(Rat[] a) {
        for (Rat r : a) {
            if (!r.isZero()) return false;
        }
        return true;
    }

    static int baseIndex(String name) {
        for (int i = 0; i < NB; i++) {
            if (BASE[i].equals(name)) return i;
        }
        return -1;
    }

    // ------------------------------------------------------------------
    // Environment
    // ------------------------------------------------------------------

    static final Map<String, Q> units = new HashMap<>();
    static final Map<String, Rat> prefixes = new HashMap<>();
    static final Map<String, Q> vars = new HashMap<>();

    /** Base unit or defined unit with exactly this name. */
    static Q exactUnit(String name) {
        int bi = baseIndex(name);
        if (bi >= 0) {
            Rat[] d = zeroDims();
            d[bi] = Rat.ONE;
            return new Q(Rat.ONE, d);
        }
        return units.get(name);
    }

    static Q splitPrefix(String name) {
        // longest prefix first; rest must be a unit (no further prefix)
        for (int i = name.length() - 1; i >= 1; i--) {
            Rat p = prefixes.get(name.substring(0, i));
            if (p == null) continue;
            Q u = exactUnit(name.substring(i));
            if (u != null) {
                return new Q(p.mul(u.v()), u.d());
            }
        }
        return null;
    }

    /** Resolves a unit name; null if unknown. */
    static Q resolveUnit(String name) {
        Q q = exactUnit(name);
        if (q != null) return q;
        q = splitPrefix(name);
        if (q != null) return q;
        if (name.length() > 1 && name.endsWith("s")) {
            String n2 = name.substring(0, name.length() - 1);
            q = exactUnit(n2);
            if (q != null) return q;
            q = splitPrefix(n2);
            if (q != null) return q;
        }
        return null;
    }

    // ------------------------------------------------------------------
    // Lexer
    // ------------------------------------------------------------------

    enum T { NUM, IDENT, VAR, PLUS, MINUS, STAR, SLASH, CARET, LP, RP, COMMA, EQ, EOF }

    record Tok(T t, String text, Rat num) {}

    static boolean isLetter(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    static Rat parseNumber(String intPart, String fracPart, long exp) {
        BigInteger digits = new BigInteger(intPart + fracPart);
        long e10 = exp - fracPart.length();
        if (Math.abs(e10) > 100000) throw err("SYNTAX");
        if (e10 >= 0) {
            return Rat.of(digits.multiply(TEN.pow((int) e10)), BigInteger.ONE);
        }
        return Rat.of(digits, TEN.pow((int) -e10));
    }

    static List<Tok> lex(String s) {
        List<Tok> out = new ArrayList<>();
        int n = s.length();
        int i = 0;
        while (i < n) {
            char c = s.charAt(i);
            if (c == ' ' || c == '\t') {
                i++;
            } else if (isLetter(c)) {
                int j = i;
                while (j < n && isLetter(s.charAt(j))) j++;
                out.add(new Tok(T.IDENT, s.substring(i, j), null));
                i = j;
            } else if (c == '$') {
                int j = i + 1;
                while (j < n && isLetter(s.charAt(j))) j++;
                if (j == i + 1) throw err("SYNTAX");
                out.add(new Tok(T.VAR, s.substring(i, j), null));
                i = j;
            } else if (isDigit(c)) {
                int j = i;
                while (j < n && isDigit(s.charAt(j))) j++;
                String ip = s.substring(i, j);
                String fp = "";
                if (j + 1 < n && s.charAt(j) == '.' && isDigit(s.charAt(j + 1))) {
                    int k = j + 1;
                    while (k < n && isDigit(s.charAt(k))) k++;
                    fp = s.substring(j + 1, k);
                    j = k;
                }
                long exp = 0;
                if (j < n && s.charAt(j) == 'e') {
                    int k = j + 1;
                    boolean neg = false;
                    if (k < n && (s.charAt(k) == '+' || s.charAt(k) == '-')) {
                        neg = s.charAt(k) == '-';
                        k++;
                    }
                    if (k < n && isDigit(s.charAt(k))) {
                        int st = k;
                        while (k < n && isDigit(s.charAt(k))) k++;
                        String es = s.substring(st, k);
                        if (es.length() > 9) throw err("SYNTAX");
                        exp = Long.parseLong(es);
                        if (neg) exp = -exp;
                        j = k;
                    }
                }
                out.add(new Tok(T.NUM, s.substring(i, j), parseNumber(ip, fp, exp)));
                i = j;
            } else {
                T t;
                switch (c) {
                    case '+' -> t = T.PLUS;
                    case '-' -> t = T.MINUS;
                    case '*' -> t = T.STAR;
                    case '/' -> t = T.SLASH;
                    case '^' -> t = T.CARET;
                    case '(' -> t = T.LP;
                    case ')' -> t = T.RP;
                    case ',' -> t = T.COMMA;
                    case '=' -> t = T.EQ;
                    default -> throw err("SYNTAX");
                }
                out.add(new Tok(t, String.valueOf(c), null));
                i++;
            }
        }
        out.add(new Tok(T.EOF, "", null));
        return out;
    }

    // ------------------------------------------------------------------
    // AST
    // ------------------------------------------------------------------

    sealed interface Node permits Num, UnitRef, VarRef, Neg, Bin, Pow, Abs {}

    record Num(Rat v) implements Node {}

    record UnitRef(String name) implements Node {}

    record VarRef(String name) implements Node {}

    record Neg(Node e) implements Node {}

    record Bin(char op, Node l, Node r) implements Node {}

    record Pow(Node b, Rat e) implements Node {}

    record Abs(Node e) implements Node {}

    // ------------------------------------------------------------------
    // Parser
    // ------------------------------------------------------------------

    static final class Parser {
        final List<Tok> toks;
        int pos = 0;

        Parser(List<Tok> toks) {
            this.toks = toks;
        }

        Tok peek() {
            return toks.get(pos);
        }

        Tok next() {
            Tok t = toks.get(pos);
            if (t.t() != T.EOF) pos++;
            return t;
        }

        static boolean kw(Tok t, String w) {
            return t.t() == T.IDENT && t.text().equals(w);
        }

        void expect(T want) {
            if (peek().t() != want) throw err("SYNTAX");
            next();
        }

        void expectEnd() {
            if (peek().t() != T.EOF) throw err("SYNTAX");
        }

        // sum: product { (+|-) product }
        Node parseSum() {
            Node l = parseProduct();
            while (peek().t() == T.PLUS || peek().t() == T.MINUS) {
                char op = next().t() == T.PLUS ? '+' : '-';
                Node r = parseProduct();
                l = new Bin(op, l, r);
            }
            return l;
        }

        // product: factor { (* | / | per) factor }   left to right
        Node parseProduct() {
            Node l = parseFactor();
            while (true) {
                Tok t = peek();
                if (t.t() == T.STAR) {
                    next();
                    Node r = parseFactor();
                    l = new Bin('*', l, r);
                } else if (t.t() == T.SLASH || kw(t, "per")) {
                    next();
                    Node r = parseFactor();
                    l = new Bin('/', l, r);
                } else {
                    return l;
                }
            }
        }

        // factor: sign factor | juxta
        Node parseFactor() {
            Tok t = peek();
            if (t.t() == T.MINUS) {
                next();
                return new Neg(parseFactor());
            }
            if (t.t() == T.PLUS) {
                next();
                return parseFactor();
            }
            return parseJuxta();
        }

        // juxta: power { power }   (adjacent values multiply; a number may only stand first)
        Node parseJuxta() {
            Node l = parsePower();
            while (true) {
                Tok t = peek();
                if (t.t() == T.NUM) throw err("SYNTAX");
                boolean start = t.t() == T.VAR || t.t() == T.LP
                        || (t.t() == T.IDENT && !kw(t, "per") && !kw(t, "IN"));
                if (!start) return l;
                Node r = parsePower();
                l = new Bin('*', l, r);
            }
        }

        // power: atom [ ^ exponent ]
        Node parsePower() {
            Node a = parseAtom();
            if (peek().t() == T.CARET) {
                next();
                Rat e = parseExponent();
                return new Pow(a, e);
            }
            return a;
        }

        // atom: number | unit | $variable | ( sum ) | sqrt( sum ) | abs( sum )
        Node parseAtom() {
            Tok t = next();
            if (t.t() == T.NUM) {
                return new Num(t.num());
            }
            if (t.t() == T.VAR) {
                return new VarRef(t.text());
            }
            if (t.t() == T.LP) {
                Node e = parseSum();
                expect(T.RP);
                return e;
            }
            if (t.t() == T.IDENT) {
                String w = t.text();
                if (w.equals("per") || w.equals("IN")) throw err("SYNTAX");
                if ((w.equals("sqrt") || w.equals("abs")) && peek().t() == T.LP) {
                    next();
                    Node e = parseSum();
                    expect(T.RP);
                    if (w.equals("sqrt")) {
                        return new Pow(e, Rat.of(BigInteger.ONE, BigInteger.TWO));
                    }
                    return new Abs(e);
                }
                return new UnitRef(w);
            }
            throw err("SYNTAX");
        }

        Rat wholeNum() {
            Tok t = next();
            if (t.t() != T.NUM || !t.num().isInt()) throw err("SYNTAX");
            return t.num();
        }

        // exponent: whole number with optional '-', or fraction in parentheses (p/q)
        Rat parseExponent() {
            Rat e;
            if (peek().t() == T.LP) {
                next();
                boolean neg = false;
                if (peek().t() == T.MINUS) {
                    next();
                    neg = true;
                }
                Rat p = wholeNum();
                if (neg) p = p.neg();
                expect(T.SLASH);
                Rat q = wholeNum();
                expect(T.RP);
                if (q.isZero()) throw err("SYNTAX");
                e = Rat.of(p.n, q.n);
                if (!e.isInt() && e.d.compareTo(BigInteger.valueOf(9)) > 0) throw err("SYNTAX");
            } else {
                boolean neg = false;
                if (peek().t() == T.MINUS) {
                    next();
                    neg = true;
                }
                e = wholeNum();
                if (neg) e = e.neg();
            }
            if (e.cmp(Rat.of(-60)) < 0 || e.cmp(Rat.of(60)) > 0) throw err("SYNTAX");
            return e;
        }
    }

    // ------------------------------------------------------------------
    // Name checking (before any calculation)
    // ------------------------------------------------------------------

    static void checkNames(Node n) {
        if (n instanceof Num) {
            return;
        }
        if (n instanceof UnitRef u) {
            if (resolveUnit(u.name()) == null) throw err("NAME");
            return;
        }
        if (n instanceof VarRef v) {
            if (!vars.containsKey(v.name())) throw err("NAME");
            return;
        }
        if (n instanceof Neg g) {
            checkNames(g.e());
            return;
        }
        if (n instanceof Bin b) {
            checkNames(b.l());
            checkNames(b.r());
            return;
        }
        if (n instanceof Pow p) {
            checkNames(p.b());
            return;
        }
        if (n instanceof Abs a) {
            checkNames(a.e());
        }
    }

    // ------------------------------------------------------------------
    // Evaluation
    // ------------------------------------------------------------------

    static Q eval(Node n) {
        if (n instanceof Num x) {
            return new Q(x.v(), zeroDims());
        }
        if (n instanceof UnitRef u) {
            return resolveUnit(u.name());
        }
        if (n instanceof VarRef v) {
            return vars.get(v.name());
        }
        if (n instanceof Neg g) {
            Q q = eval(g.e());
            return new Q(q.v().neg(), q.d());
        }
        if (n instanceof Bin b) {
            Q l = eval(b.l());
            Q r = eval(b.r());
            switch (b.op()) {
                case '+', '-' -> {
                    if (!Arrays.equals(l.d(), r.d())) throw err("DIMENSION");
                    Rat v = b.op() == '+' ? l.v().add(r.v()) : l.v().sub(r.v());
                    return new Q(v, l.d());
                }
                case '*' -> {
                    return new Q(l.v().mul(r.v()), addDims(l.d(), r.d(), 1));
                }
                default -> {
                    if (r.v().isZero()) throw err("DIVZERO");
                    return new Q(l.v().div(r.v()), addDims(l.d(), r.d(), -1));
                }
            }
        }
        if (n instanceof Pow p) {
            return powQ(eval(p.b()), p.e());
        }
        Abs a = (Abs) n;
        Q q = eval(a.e());
        return new Q(q.v().abs(), q.d());
    }

    static Q powQ(Q q, Rat e) {
        Rat v;
        if (e.isInt()) {
            int k = e.n.intValueExact();
            if (q.v().isZero()) {
                if (k < 0) throw err("DIVZERO");
                v = k == 0 ? Rat.ONE : Rat.ZERO;
            } else {
                v = q.v().powInt(k);
            }
            return new Q(v, scaleDims(q.d(), Rat.of(k)));
        }
        int qq = e.d.intValueExact();
        if (q.v().isZero()) {
            if (e.signum() < 0) throw err("DIVZERO");
            v = Rat.ZERO;
        } else {
            if (qq % 2 == 0 && q.v().signum() < 0) throw err("DOMAIN");
            Rat w = q.v().powInt(e.n.intValueExact());
            v = exactRoot(w, qq);
            if (v == null) throw err("IRRATIONAL");
        }
        return new Q(v, scaleDims(q.d(), e));
    }

    /** Exact q-th root of a rational (q odd when w is negative); null if not exact. */
    static Rat exactRoot(Rat w, int q) {
        if (w.isZero()) return Rat.ZERO;
        boolean neg = w.signum() < 0;
        BigInteger ra = iroot(w.n.abs(), q);
        BigInteger rb = iroot(w.d, q);
        if (ra == null || rb == null) return null;
        Rat r = Rat.of(ra, rb);
        return neg ? r.neg() : r;
    }

    /** Exact integer q-th root of x >= 0, or null. */
    static BigInteger iroot(BigInteger x, int q) {
        if (x.signum() == 0) return BigInteger.ZERO;
        BigInteger r = BigInteger.ZERO;
        for (int b = x.bitLength() / q + 1; b >= 0; b--) {
            BigInteger cand = r.setBit(b);
            if (cand.pow(q).compareTo(x) <= 0) {
                r = cand;
            }
        }
        return r.pow(q).equals(x) ? r : null;
    }

    // ------------------------------------------------------------------
    // Number formatting
    // ------------------------------------------------------------------

    record Sig(BigInteger N, int E) {}

    static int cmpPow10(BigInteger a, BigInteger d, int e) {
        // compare a/d with 10^e
        if (e >= 0) {
            return a.compareTo(d.multiply(TEN.pow(e)));
        }
        return a.multiply(TEN.pow(-e)).compareTo(d);
    }

    static BigInteger roundHalfEven(BigInteger num, BigInteger den) {
        BigInteger[] qr = num.divideAndRemainder(den);
        BigInteger q = qr[0];
        int c = qr[1].shiftLeft(1).compareTo(den);
        if (c > 0 || (c == 0 && q.testBit(0))) {
            q = q.add(BigInteger.ONE);
        }
        return q;
    }

    /** Rounds a/d (a > 0, d > 0) to 12 significant digits: N * 10^(E-11), 10^11 <= N < 10^12. */
    static Sig roundSig(BigInteger a, BigInteger d) {
        int e = a.toString().length() - d.toString().length();
        while (cmpPow10(a, d, e) < 0) e--;
        while (cmpPow10(a, d, e + 1) >= 0) e++;
        int sc = 11 - e;
        BigInteger num = a;
        BigInteger den = d;
        if (sc >= 0) {
            num = a.multiply(TEN.pow(sc));
        } else {
            den = d.multiply(TEN.pow(-sc));
        }
        BigInteger n = roundHalfEven(num, den);
        if (n.equals(TEN.pow(12))) {
            n = TEN.pow(11);
            e++;
        }
        return new Sig(n, e);
    }

    static String stripZeros(String s) {
        int end = s.length();
        while (end > 1 && s.charAt(end - 1) == '0') end--;
        return s.substring(0, end);
    }

    static String render(String digits, int e) {
        if (e < -6 || e > 14) {
            String mant = digits.substring(0, 1) + (digits.length() > 1 ? "." + digits.substring(1) : "");
            return mant + "e" + e;
        }
        if (e >= 0) {
            if (digits.length() <= e + 1) {
                return digits + "0".repeat(e + 1 - digits.length());
            }
            return digits.substring(0, e + 1) + "." + digits.substring(e + 1);
        }
        return "0." + "0".repeat(-e - 1) + digits;
    }

    static String formatNumber(Rat v) {
        if (v.isZero()) return "0";
        Sig sg = roundSig(v.n.abs(), v.d);
        String body = render(stripZeros(sg.N().toString()), sg.E());
        return v.signum() < 0 ? "-" + body : body;
    }

    /** Plain decimal for U / 10^s, no trailing zeros in the fraction. */
    static String plainDecimal(BigInteger u, int s) {
        String str = u.toString();
        if (s == 0) return str;
        while (str.length() <= s) str = "0" + str;
        String ip = str.substring(0, str.length() - s);
        String fp = str.substring(str.length() - s);
        int end = fp.length();
        while (end > 0 && fp.charAt(end - 1) == '0') end--;
        fp = fp.substring(0, end);
        return fp.isEmpty() ? ip : ip + "." + fp;
    }

    static String formatDims(Rat[] d) {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < NB; i++) {
            if (d[i].isZero()) continue;
            if (sb.length() > 0) sb.append(' ');
            sb.append(BASE[i]);
            if (!d[i].equals(Rat.ONE)) {
                sb.append('^');
                if (d[i].isInt()) {
                    sb.append(d[i].n);
                } else {
                    sb.append('(').append(d[i].n).append('/').append(d[i].d).append(')');
                }
            }
        }
        return sb.toString();
    }

    static String formatShow(Q q) {
        String num = formatNumber(q.v());
        String dims = formatDims(q.d());
        return dims.isEmpty() ? num : num + " " + dims;
    }

    static String formatIn(Q q, List<String> names, List<Q> uqs) {
        for (Q u : uqs) {
            if (!Arrays.equals(q.d(), u.d())) throw err("DIMENSION");
        }
        int k = names.size();
        if (k == 1) {
            Q u = uqs.get(0);
            if (u.v().isZero()) throw err("DIVZERO");
            return formatNumber(q.v().div(u.v())) + " " + names.get(0);
        }
        for (int i = 0; i + 1 < k; i++) {
            Rat a = uqs.get(i).v();
            Rat b = uqs.get(i + 1).v();
            if (a.isZero() || b.isZero()) throw err("UNITS");
            Rat r = a.div(b);
            if (r.signum() <= 0 || !r.isInt()) throw err("UNITS");
        }
        Rat fk = uqs.get(k - 1).v();
        Rat scaled = q.v().abs().div(fk.abs());
        BigInteger rem;
        int s;
        if (scaled.isZero()) {
            rem = BigInteger.ZERO;
            s = 0;
        } else {
            Sig sg = roundSig(scaled.n, scaled.d);
            s = Math.max(0, 11 - sg.E());
            rem = sg.N().multiply(TEN.pow(sg.E() - 11 + s));
        }
        List<String> parts = new ArrayList<>();
        for (int i = 0; i + 1 < k; i++) {
            Rat ratio = uqs.get(i).v().div(fk); // positive whole number
            BigInteger unit = ratio.n.multiply(TEN.pow(s));
            BigInteger[] qr = rem.divideAndRemainder(unit);
            rem = qr[1];
            if (qr[0].signum() != 0) {
                parts.add(qr[0] + " " + names.get(i));
            }
        }
        parts.add(plainDecimal(rem, s) + " " + names.get(k - 1));
        String out = String.join(" ", parts);
        return q.v().signum() < 0 ? "-" + out : out;
    }

    // ------------------------------------------------------------------
    // Commands
    // ------------------------------------------------------------------

    static void doUnit(Parser ps) {
        Tok nameTok = ps.next();
        if (nameTok.t() != T.IDENT || nameTok.text().length() > 12 || nameTok.text().equals("per")) {
            throw err("SYNTAX");
        }
        String name = nameTok.text();
        ps.expect(T.EQ);
        Node e = ps.parseSum();
        ps.expectEnd();
        if (baseIndex(name) >= 0 || units.containsKey(name)) throw err("NAME");
        checkNames(e);
        units.put(name, eval(e));
    }

    static void doPrefix(Parser ps) {
        Tok nameTok = ps.next();
        if (nameTok.t() != T.IDENT || nameTok.text().equals("per")) throw err("SYNTAX");
        String name = nameTok.text();
        ps.expect(T.EQ);
        Node e = ps.parseSum();
        ps.expectEnd();
        if (prefixes.containsKey(name)) throw err("NAME");
        checkNames(e);
        Q q = eval(e);
        if (!isDimless(q.d())) throw err("DIMENSION");
        if (q.v().isZero()) throw err("DIVZERO");
        prefixes.put(name, q.v());
    }

    static void doLet(Parser ps) {
        Tok nameTok = ps.next();
        if (nameTok.t() != T.VAR) throw err("SYNTAX");
        ps.expect(T.EQ);
        Node e = ps.parseSum();
        ps.expectEnd();
        checkNames(e);
        vars.put(nameTok.text(), eval(e));
    }

    static String doShow(Parser ps) {
        Node e = ps.parseSum();
        List<String> names = null;
        if (Parser.kw(ps.peek(), "IN")) {
            ps.next();
            names = new ArrayList<>();
            while (true) {
                Tok t = ps.next();
                if (t.t() != T.IDENT || t.text().equals("per") || t.text().equals("IN")) {
                    throw err("SYNTAX");
                }
                names.add(t.text());
                if (ps.peek().t() == T.COMMA) {
                    ps.next();
                } else {
                    break;
                }
            }
        }
        ps.expectEnd();
        checkNames(e);
        List<Q> uqs = new ArrayList<>();
        if (names != null) {
            for (String nm : names) {
                Q u = resolveUnit(nm);
                if (u == null) throw err("NAME");
                uqs.add(u);
            }
        }
        Q q = eval(e);
        if (names == null) return formatShow(q);
        return formatIn(q, names, uqs);
    }

    /** Runs one line; returns the output line, or null when nothing is printed. */
    static String run(String line) {
        String s = line.strip();
        if (s.isEmpty()) return null;
        Parser ps = new Parser(lex(s));
        Tok head = ps.next();
        if (head.t() != T.IDENT) throw err("SYNTAX");
        String cmd = head.text();
        if (cmd.equals("UNIT")) {
            doUnit(ps);
            return null;
        }
        if (cmd.equals("PREFIX")) {
            doPrefix(ps);
            return null;
        }
        if (cmd.equals("LET")) {
            doLet(ps);
            return null;
        }
        if (cmd.equals("SHOW")) {
            return doShow(ps);
        }
        throw err("SYNTAX");
    }

    // ------------------------------------------------------------------
    // Main
    // ------------------------------------------------------------------

    static void realMain() throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        StringBuilder out = new StringBuilder();
        String line;
        while ((line = in.readLine()) != null) {
            try {
                String r = run(line);
                if (r != null) {
                    out.append(r).append('\n');
                }
            } catch (CalcError e) {
                out.append("ERROR ").append(e.kind).append('\n');
            }
        }
        System.out.print(out);
        System.out.flush();
    }

    public static void main(String[] args) throws InterruptedException {
        Thread worker = new Thread(null, () -> {
            try {
                realMain();
            } catch (IOException e) {
                throw new RuntimeException(e);
            }
        }, "calc", 1L << 29);
        worker.start();
        worker.join();
    }
}
