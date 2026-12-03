import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

public class Main {

    enum Mode { UP, DOWN, CEILING, FLOOR, HALF_UP, HALF_DOWN, HALF_EVEN }

    static final int FIN = 0, INF = 1, NAN = 2;
    static final int EMAX = 9999;
    static final BigInteger TEN = BigInteger.TEN;
    static final BigInteger ONE = BigInteger.ONE;
    static final BigInteger ZERO = BigInteger.ZERO;

    static final int T_NUM = 0, T_NAME = 1, T_OP = 2;

    static final Set<String> FUNCS = Set.of("abs", "neg", "round", "strip", "min", "max", "cmp", "sqrt");
    static final Map<String, Dec> vars = new HashMap<>();
    static int prec = 28;
    static Mode mode = Mode.HALF_EVEN;

    /** Decimal value: kind FIN/INF/NAN; coef is a non-negative magnitude; value = coef * 10^exp. */
    static final class Dec {
        final int kind;
        final boolean neg;
        final BigInteger coef;
        final int exp;

        Dec(int kind, boolean neg, BigInteger coef, int exp) {
            this.kind = kind;
            this.neg = neg;
            this.coef = coef;
            this.exp = exp;
        }
    }

    static final Dec NAN_V = new Dec(NAN, false, ZERO, 0);

    static final class ParseError extends RuntimeException {
        ParseError() {
            super();
        }
    }

    static ParseError err() {
        return new ParseError();
    }

    static final class Tok {
        final int type;
        final String text;

        Tok(int type, String text) {
            this.type = type;
            this.text = text;
        }
    }

    // ------------------------------------------------------------------
    // Basic constructors and helpers
    // ------------------------------------------------------------------

    static Dec inf(boolean neg) {
        return new Dec(INF, neg, ZERO, 0);
    }

    static Dec zero(boolean neg, int exp) {
        return new Dec(FIN, neg, ZERO, Math.max(-EMAX, Math.min(EMAX, exp)));
    }

    static Dec one() {
        return new Dec(FIN, false, ONE, 0);
    }

    static BigInteger signed(boolean neg, BigInteger c) {
        return neg ? c.negate() : c;
    }

    static int numDigits(BigInteger x) {
        return x.signum() == 0 ? 1 : x.abs().toString().length();
    }

    /** Drops the lowest d digits of coef (coef >= 0) according to the rounding mode. */
    static BigInteger dropDigits(BigInteger coef, int d, boolean neg, Mode m) {
        BigInteger p = TEN.pow(d);
        BigInteger[] qr = coef.divideAndRemainder(p);
        BigInteger q = qr[0];
        BigInteger r = qr[1];
        if (r.signum() == 0) {
            return q;
        }
        int c = r.shiftLeft(1).compareTo(p);   // compares discarded part with one half
        boolean inc;
        switch (m) {
            case UP: inc = true; break;
            case DOWN: inc = false; break;
            case CEILING: inc = !neg; break;
            case FLOOR: inc = neg; break;
            case HALF_UP: inc = c >= 0; break;
            case HALF_DOWN: inc = c > 0; break;
            default: inc = c > 0 || (c == 0 && q.testBit(0)); break;
        }
        return inc ? q.add(ONE) : q;
    }

    static Dec finish(boolean neg, BigInteger coef, int exp) {
        return finish(neg, coef, exp, mode);
    }

    /** Rounds to the precision, then applies the overflow / underflow rules. */
    static Dec finish(boolean neg, BigInteger coef, int exp, Mode m) {
        if (coef.signum() == 0) {
            return zero(neg, exp);
        }
        int digits = numDigits(coef);
        if (digits > prec) {
            int d = digits - prec;
            coef = dropDigits(coef, d, neg, m);
            exp += d;
            if (numDigits(coef) > prec) {
                coef = coef.divide(TEN);
                exp += 1;
            }
        }
        long adj = (long) exp + numDigits(coef) - 1;
        if (adj > EMAX) {
            return inf(neg);
        }
        if (adj < -EMAX) {
            return zero(neg, -EMAX);
        }
        return new Dec(FIN, neg, coef, exp);
    }

    static Dec literal(String raw) {
        int ePos = raw.indexOf('e');
        if (ePos < 0) {
            ePos = raw.indexOf('E');
        }
        String mant = ePos < 0 ? raw : raw.substring(0, ePos);
        int explicit = ePos < 0 ? 0 : Integer.parseInt(raw.substring(ePos + 1));
        int dot = mant.indexOf('.');
        String ip = dot < 0 ? mant : mant.substring(0, dot);
        String fp = dot < 0 ? "" : mant.substring(dot + 1);
        String all = ip + fp;
        BigInteger c = all.isEmpty() ? ZERO : new BigInteger(all);
        return finish(false, c, explicit - fp.length());
    }

    // ------------------------------------------------------------------
    // Unary operations
    // ------------------------------------------------------------------

    static Dec plus(Dec x) {
        if (x.kind == NAN) return NAN_V;
        if (x.kind == INF) return inf(x.neg);
        if (x.coef.signum() == 0) return zero(false, x.exp);
        return finish(x.neg, x.coef, x.exp);
    }

    static Dec minus(Dec x) {
        if (x.kind == NAN) return NAN_V;
        if (x.kind == INF) return inf(!x.neg);
        if (x.coef.signum() == 0) return zero(false, x.exp);
        return finish(!x.neg, x.coef, x.exp);
    }

    static Dec absV(Dec x) {
        if (x.kind == NAN) return NAN_V;
        if (x.kind == INF) return inf(false);
        return x.neg ? minus(x) : plus(x);
    }

    static Dec negRaw(Dec x) {
        if (x.kind == NAN) return NAN_V;
        if (x.kind == INF) return inf(!x.neg);
        return new Dec(FIN, !x.neg, x.coef, x.exp);
    }

    static Dec stripV(Dec x) {
        if (x.kind == NAN) return NAN_V;
        if (x.kind == INF) return inf(x.neg);
        if (x.coef.signum() == 0) return zero(x.neg, 0);
        BigInteger c = x.coef;
        int e = x.exp;
        while (true) {
            BigInteger[] qr = c.divideAndRemainder(TEN);
            if (qr[1].signum() != 0) break;
            c = qr[0];
            e++;
        }
        return new Dec(FIN, x.neg, c, e);
    }

    // ------------------------------------------------------------------
    // Binary arithmetic
    // ------------------------------------------------------------------

    static Dec add(Dec a, Dec b, boolean subtract) {
        if (a.kind == NAN || b.kind == NAN) return NAN_V;
        boolean bn = subtract ? !b.neg : b.neg;
        if (a.kind == INF || b.kind == INF) {
            if (a.kind == INF && b.kind == INF) {
                return a.neg == bn ? inf(a.neg) : NAN_V;
            }
            return a.kind == INF ? inf(a.neg) : inf(bn);
        }
        int emin = Math.min(a.exp, b.exp);
        BigInteger x = signed(a.neg, a.coef).multiply(TEN.pow(a.exp - emin));
        BigInteger y = signed(bn, b.coef).multiply(TEN.pow(b.exp - emin));
        BigInteger s = x.add(y);
        if (s.signum() == 0) {
            boolean rn = (a.neg && bn) || (a.neg != bn && mode == Mode.FLOOR);
            return zero(rn, emin);
        }
        return finish(s.signum() < 0, s.abs(), emin);
    }

    static Dec mul(Dec a, Dec b) {
        if (a.kind == NAN || b.kind == NAN) return NAN_V;
        boolean neg = a.neg != b.neg;
        if (a.kind == INF || b.kind == INF) {
            Dec o = (a.kind == INF) ? b : a;
            if (o.kind == FIN && o.coef.signum() == 0) return NAN_V;
            return inf(neg);
        }
        return finish(neg, a.coef.multiply(b.coef), a.exp + b.exp);
    }

    static Dec div(Dec a, Dec b) {
        if (a.kind == NAN || b.kind == NAN) return NAN_V;
        boolean neg = a.neg != b.neg;
        if (a.kind == INF && b.kind == INF) return NAN_V;
        if (a.kind == INF) return inf(neg);
        if (b.kind == INF) return zero(neg, -EMAX);
        boolean aZero = a.coef.signum() == 0;
        boolean bZero = b.coef.signum() == 0;
        if (bZero) return aZero ? NAN_V : inf(neg);
        if (aZero) return zero(neg, a.exp - b.exp);
        return divFinite(neg, a.coef, a.exp, b.coef, b.exp);
    }

    /**
     * Division of two non-zero finite values given as (sign, coefficient, exponent).
     * If the exact quotient has at most prec digits it is returned exactly, with the
     * exponent closest to ea-eb that can hold it; otherwise it is rounded.
     */
    static Dec divFinite(boolean neg, BigInteger ca, int ea, BigInteger cb, int eb) {
        int n = prec;
        int ad = numDigits(ca);
        int bd = numDigits(cb);
        int s = Math.max(0, n + 2 + bd - ad);
        BigInteger[] qr = ca.multiply(TEN.pow(s)).divideAndRemainder(cb);
        BigInteger q = qr[0];
        int ideal = ea - eb;
        if (qr[1].signum() == 0) {
            // quotient = q * 10^(ideal - s) exactly
            BigInteger qs = q;
            int t = 0;
            while (true) {
                BigInteger[] dr = qs.divideAndRemainder(TEN);
                if (dr[1].signum() != 0) break;
                qs = dr[0];
                t++;
            }
            int qd = numDigits(qs);
            if (qd <= n) {
                int eMax = ideal - s + t;
                int eLo = eMax - (n - qd);
                int e = Math.max(eLo, Math.min(eMax, ideal));
                return finish(neg, qs.multiply(TEN.pow(eMax - e)), e);
            }
            return finish(neg, q, ideal - s);
        }
        // inexact: append a sticky digit so that rounding sees the discarded remainder
        return finish(neg, q.multiply(TEN).add(ONE), ideal - s - 1);
    }

    /** Truncated magnitude of |a| / |b| for finite non-zero a, b. */
    static BigInteger intQuot(BigInteger ca, int ea, BigInteger cb, int eb) {
        int d = ea - eb;
        if (d >= 0) {
            return ca.multiply(TEN.pow(d)).divide(cb);
        }
        return ca.divide(cb.multiply(TEN.pow(-d)));
    }

    static Dec intDiv(Dec a, Dec b) {
        if (a.kind == NAN || b.kind == NAN) return NAN_V;
        boolean neg = a.neg != b.neg;
        if (a.kind == INF && b.kind == INF) return NAN_V;
        if (a.kind == INF) return inf(neg);
        if (b.kind == INF) return zero(neg, 0);
        boolean bZero = b.coef.signum() == 0;
        if (bZero) {
            return a.coef.signum() == 0 ? NAN_V : inf(neg);
        }
        BigInteger q = intQuot(a.coef, a.exp, b.coef, b.exp);
        if (numDigits(q) > prec) return NAN_V;
        return finish(neg, q, 0);
    }

    static Dec modV(Dec a, Dec b) {
        if (a.kind == NAN || b.kind == NAN) return NAN_V;
        if (a.kind == INF) return NAN_V;
        if (b.kind == FIN && b.coef.signum() == 0) return NAN_V;
        if (b.kind == INF) return finish(a.neg, a.coef, a.exp);
        boolean qneg = a.neg != b.neg;
        BigInteger q = intQuot(a.coef, a.exp, b.coef, b.exp);
        if (numDigits(q) > prec) return NAN_V;
        int e = Math.min(a.exp, b.exp);
        BigInteger x = signed(a.neg, a.coef).multiply(TEN.pow(a.exp - e));
        BigInteger y = signed(b.neg, b.coef).multiply(TEN.pow(b.exp - e)).multiply(signed(qneg, q));
        BigInteger r = x.subtract(y);
        if (r.signum() == 0) return zero(a.neg, e);
        return finish(r.signum() < 0, r.abs(), e);
    }

    static Integer wholeValue(Dec b, int limit) {
        if (b.kind != FIN) return null;
        if (b.coef.signum() == 0) return 0;
        BigInteger v;
        if (b.exp >= 0) {
            if (b.exp > 6) return null;
            v = b.coef.multiply(TEN.pow(b.exp));
        } else {
            int k = -b.exp;
            if (k > numDigits(b.coef)) return null;
            BigInteger[] qr = b.coef.divideAndRemainder(TEN.pow(k));
            if (qr[1].signum() != 0) return null;
            v = qr[0];
        }
        if (v.compareTo(BigInteger.valueOf(limit)) > 0) return null;
        int r = v.intValue();
        return b.neg ? -r : r;
    }

    static Dec pow(Dec a, Dec b) {
        if (a.kind == NAN || b.kind == NAN) return NAN_V;
        Integer kObj = wholeValue(b, 999);
        if (kObj == null) return NAN_V;
        int k = kObj;
        if (k == 0) {
            if (a.kind == FIN && a.coef.signum() == 0) return NAN_V;
            return one();
        }
        int ak = Math.abs(k);
        boolean odd = (ak & 1) == 1;
        boolean resNeg = a.neg && odd;
        if (a.kind == INF) {
            return k > 0 ? inf(resNeg) : zero(resNeg, 0);
        }
        if (a.coef.signum() == 0) {
            return k > 0 ? finish(resNeg, ZERO, a.exp * k) : inf(resNeg);
        }
        BigInteger p = a.coef.pow(ak);
        int pe = a.exp * ak;
        if (k > 0) {
            return finish(resNeg, p, pe);
        }
        return divFinite(resNeg, ONE, 0, p, pe);
    }

    // ------------------------------------------------------------------
    // Functions
    // ------------------------------------------------------------------

    static Dec roundTo(Dec x, Dec kd) {
        Integer kObj = wholeValue(kd, 99);
        if (kObj == null) return NAN_V;
        if (x.kind == NAN) return NAN_V;
        if (x.kind == INF) return inf(x.neg);
        int t = -kObj;
        if (x.coef.signum() == 0) return zero(x.neg, t);
        if (x.exp >= t) {
            int sh = x.exp - t;
            if (numDigits(x.coef) + sh > prec) return NAN_V;
            return new Dec(FIN, x.neg, x.coef.multiply(TEN.pow(sh)), t);
        }
        int d = t - x.exp;
        BigInteger q = dropDigits(x.coef, d, x.neg, mode);
        if (numDigits(q) > prec) return NAN_V;
        return new Dec(FIN, x.neg, q, t);
    }

    static int compareVals(Dec a, Dec b) {
        if (a.kind == INF || b.kind == INF) {
            if (a.kind == INF && b.kind == INF) {
                return a.neg == b.neg ? 0 : (a.neg ? -1 : 1);
            }
            if (a.kind == INF) return a.neg ? -1 : 1;
            return b.neg ? 1 : -1;
        }
        int e = Math.min(a.exp, b.exp);
        BigInteger x = signed(a.neg, a.coef).multiply(TEN.pow(a.exp - e));
        BigInteger y = signed(b.neg, b.coef).multiply(TEN.pow(b.exp - e));
        return Integer.signum(x.compareTo(y));
    }

    static Dec minMax(Dec a, Dec b, boolean isMin) {
        if (a.kind == NAN || b.kind == NAN) return NAN_V;
        int c = compareVals(a, b);
        Dec pick;
        if (isMin) {
            pick = c <= 0 ? a : b;
        } else {
            pick = c >= 0 ? a : b;
        }
        if (pick.kind == INF) return inf(pick.neg);
        return finish(pick.neg, pick.coef, pick.exp);
    }

    static Dec cmpV(Dec a, Dec b) {
        if (a.kind == NAN || b.kind == NAN) return NAN_V;
        int c = compareVals(a, b);
        if (c == 0) return new Dec(FIN, false, ZERO, 0);
        return new Dec(FIN, c < 0, ONE, 0);
    }

    static Dec sqrtV(Dec x) {
        if (x.kind == NAN) return NAN_V;
        if (x.kind == INF) return x.neg ? NAN_V : inf(false);
        int half = Math.floorDiv(x.exp, 2);
        if (x.coef.signum() == 0) return zero(x.neg, half);
        if (x.neg) return NAN_V;
        int n = prec;
        int dc = numDigits(x.coef);
        // scale by 10^(2s) so that the integer square root has at least n+2 digits
        int s0 = Math.max(0, Math.floorDiv(1 - x.exp, 2));
        int s1 = Math.floorDiv(2 * n + 5 - dc - x.exp, 2);
        int s = Math.max(s0, s1);
        BigInteger m = x.coef.multiply(TEN.pow(x.exp + 2 * s));
        BigInteger q = m.sqrt();
        if (q.multiply(q).equals(m)) {
            // exact root = q * 10^(-s)
            BigInteger qs = q;
            int t = 0;
            while (true) {
                BigInteger[] dr = qs.divideAndRemainder(TEN);
                if (dr[1].signum() != 0) break;
                qs = dr[0];
                t++;
            }
            int qd = numDigits(qs);
            if (qd <= n) {
                int eMax = t - s;
                int eLo = eMax - (n - qd);
                int e = Math.max(eLo, Math.min(eMax, half));
                return finish(false, qs.multiply(TEN.pow(eMax - e)), e, Mode.HALF_EVEN);
            }
            return finish(false, q, -s, Mode.HALF_EVEN);
        }
        return finish(false, q.multiply(TEN).add(ONE), -s - 1, Mode.HALF_EVEN);
    }

    static void need(List<Dec> a, int count) {
        if (a.size() != count) throw err();
    }

    static Dec callFunc(String name, List<Dec> a) {
        switch (name) {
            case "abs":
                need(a, 1);
                return absV(a.get(0));
            case "neg":
                need(a, 1);
                return negRaw(a.get(0));
            case "strip":
                need(a, 1);
                return stripV(a.get(0));
            case "sqrt":
                need(a, 1);
                return sqrtV(a.get(0));
            case "round":
                need(a, 2);
                return roundTo(a.get(0), a.get(1));
            case "min":
                need(a, 2);
                return minMax(a.get(0), a.get(1), true);
            case "max":
                need(a, 2);
                return minMax(a.get(0), a.get(1), false);
            case "cmp":
                need(a, 2);
                return cmpV(a.get(0), a.get(1));
            default:
                throw err();
        }
    }

    // ------------------------------------------------------------------
    // Parser (recursive descent, evaluates while parsing)
    // ------------------------------------------------------------------

    static final class Parser {
        final List<Tok> t;
        int p;

        Parser(List<Tok> t, int p) {
            this.t = t;
            this.p = p;
        }

        boolean atOp(String op) {
            return p < t.size() && t.get(p).type == T_OP && t.get(p).text.equals(op);
        }

        void expect(String op) {
            if (!atOp(op)) throw err();
            p++;
        }

        Dec parseExpr() {
            Dec v = parseTerm();
            while (true) {
                if (atOp("+")) {
                    p++;
                    v = add(v, parseTerm(), false);
                } else if (atOp("-")) {
                    p++;
                    v = add(v, parseTerm(), true);
                } else {
                    return v;
                }
            }
        }

        Dec parseTerm() {
            Dec v = parseUnary();
            while (true) {
                if (atOp("*")) {
                    p++;
                    v = mul(v, parseUnary());
                } else if (atOp("/")) {
                    p++;
                    v = div(v, parseUnary());
                } else if (atOp("//")) {
                    p++;
                    v = intDiv(v, parseUnary());
                } else if (atOp("%")) {
                    p++;
                    v = modV(v, parseUnary());
                } else {
                    return v;
                }
            }
        }

        Dec parseUnary() {
            if (atOp("+")) {
                p++;
                return plus(parseUnary());
            }
            if (atOp("-")) {
                p++;
                return minus(parseUnary());
            }
            return parsePower();
        }

        Dec parsePower() {
            Dec base = parsePrimary();
            if (atOp("^")) {
                p++;
                Dec ex = parseUnary();
                return pow(base, ex);
            }
            return base;
        }

        Dec parsePrimary() {
            if (p >= t.size()) throw err();
            Tok k = t.get(p);
            if (k.type == T_NUM) {
                p++;
                return literal(k.text);
            }
            if (k.type == T_OP && k.text.equals("(")) {
                p++;
                Dec v = parseExpr();
                expect(")");
                return v;
            }
            if (k.type == T_NAME) {
                p++;
                if (atOp("(")) {
                    p++;
                    List<Dec> args = new ArrayList<>();
                    if (!atOp(")")) {
                        args.add(parseExpr());
                        while (atOp(",")) {
                            p++;
                            args.add(parseExpr());
                        }
                    }
                    expect(")");
                    return callFunc(k.text, args);
                }
                if (k.text.equalsIgnoreCase("nan")) return NAN_V;
                if (k.text.equalsIgnoreCase("inf")) return inf(false);
                Dec v = vars.get(k.text);
                if (v == null) throw err();
                return v;
            }
            throw err();
        }
    }

    // ------------------------------------------------------------------
    // Tokenizer
    // ------------------------------------------------------------------

    static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    static boolean isLetter(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    static List<Tok> tokenize(String s) {
        List<Tok> out = new ArrayList<>();
        int i = 0;
        int len = s.length();
        while (i < len) {
            char c = s.charAt(i);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\f') {
                i++;
                continue;
            }
            if (isDigit(c) || (c == '.' && i + 1 < len && isDigit(s.charAt(i + 1)))) {
                int st = i;
                while (i < len && isDigit(s.charAt(i))) i++;
                if (i < len && s.charAt(i) == '.') {
                    i++;
                    while (i < len && isDigit(s.charAt(i))) i++;
                }
                if (i < len && (s.charAt(i) == 'e' || s.charAt(i) == 'E')) {
                    int j = i + 1;
                    if (j < len && (s.charAt(j) == '+' || s.charAt(j) == '-')) j++;
                    int ds = j;
                    while (j < len && j - ds < 4 && isDigit(s.charAt(j))) j++;
                    if (j > ds) i = j;
                }
                out.add(new Tok(T_NUM, s.substring(st, i)));
                continue;
            }
            if (isLetter(c) || c == '_') {
                int st = i;
                while (i < len && (isLetter(s.charAt(i)) || s.charAt(i) == '_')) i++;
                out.add(new Tok(T_NAME, s.substring(st, i)));
                continue;
            }
            if (c == '/') {
                if (i + 1 < len && s.charAt(i + 1) == '/') {
                    out.add(new Tok(T_OP, "//"));
                    i += 2;
                } else {
                    out.add(new Tok(T_OP, "/"));
                    i++;
                }
                continue;
            }
            if ("+-*%^(),".indexOf(c) >= 0) {
                out.add(new Tok(T_OP, String.valueOf(c)));
                i++;
                continue;
            }
            throw err();
        }
        return out;
    }

    // ------------------------------------------------------------------
    // Commands and output
    // ------------------------------------------------------------------

    static Mode modeByName(String s) {
        switch (s) {
            case "UP": return Mode.UP;
            case "DOWN": return Mode.DOWN;
            case "CEILING": return Mode.CEILING;
            case "FLOOR": return Mode.FLOOR;
            case "HALF_UP": return Mode.HALF_UP;
            case "HALF_DOWN": return Mode.HALF_DOWN;
            case "HALF_EVEN": return Mode.HALF_EVEN;
            default: return null;
        }
    }

    static boolean allDigits(String s) {
        if (s.isEmpty()) return false;
        for (int i = 0; i < s.length(); i++) {
            if (!isDigit(s.charAt(i))) return false;
        }
        return true;
    }

    static boolean allLetters(String s) {
        if (s.isEmpty()) return false;
        for (int i = 0; i < s.length(); i++) {
            if (!isLetter(s.charAt(i))) return false;
        }
        return true;
    }

    static String stripZeros(String s) {
        int i = 0;
        while (i < s.length() - 1 && s.charAt(i) == '0') i++;
        return s.substring(i);
    }

    static boolean isReserved(String name) {
        return name.equalsIgnoreCase("nan") || name.equalsIgnoreCase("inf") || FUNCS.contains(name);
    }

    static String format(Dec v) {
        if (v.kind == NAN) return "NaN";
        if (v.kind == INF) return v.neg ? "-Infinity" : "Infinity";
        String digits = v.coef.toString();
        int len = digits.length();
        long e = v.exp;
        long x = e + len - 1;
        StringBuilder sb = new StringBuilder();
        if (v.neg) sb.append('-');
        if (e <= 0 && x >= -6) {
            int k = (int) -e;
            if (k == 0) {
                sb.append(digits);
            } else {
                String p = digits;
                if (p.length() <= k) {
                    p = "0".repeat(k - p.length() + 1) + p;
                }
                int cut = p.length() - k;
                sb.append(p, 0, cut).append('.').append(p, cut, p.length());
            }
        } else {
            sb.append(digits.charAt(0));
            if (len > 1) {
                sb.append('.').append(digits, 1, len);
            }
            sb.append('E').append(x >= 0 ? '+' : '-').append(Math.abs(x));
        }
        return sb.toString();
    }

    /** Returns the output line, or null if the line prints nothing. */
    static String processLine(String line) {
        try {
            List<Tok> toks = tokenize(line);
            if (toks.isEmpty()) return "ERROR";
            Tok first = toks.get(0);

            if (first.type == T_NAME && first.text.equals("PREC")) {
                if (toks.size() == 2 && toks.get(1).type == T_NUM && allDigits(toks.get(1).text)) {
                    String d = stripZeros(toks.get(1).text);
                    if (d.length() <= 2) {
                        int n = Integer.parseInt(d);
                        if (n >= 1 && n <= 60) {
                            prec = n;
                            return null;
                        }
                    }
                }
                return "ERROR";
            }

            if (first.type == T_NAME && first.text.equals("ROUND")) {
                if (toks.size() == 2 && toks.get(1).type == T_NAME) {
                    Mode m = modeByName(toks.get(1).text);
                    if (m != null) {
                        mode = m;
                        return null;
                    }
                }
                return "ERROR";
            }

            if (first.type == T_NAME && first.text.equals("LET")) {
                if (toks.size() < 3 || toks.get(1).type != T_NAME) return "ERROR";
                String name = toks.get(1).text;
                if (!allLetters(name) || isReserved(name)) return "ERROR";
                Parser ps = new Parser(toks, 2);
                Dec v = ps.parseExpr();
                if (ps.p != toks.size()) return "ERROR";
                vars.put(name, v);
                return null;
            }

            Parser ps = new Parser(toks, 0);
            Dec v = ps.parseExpr();
            if (ps.p != toks.size()) return "ERROR";
            return format(v);
        } catch (RuntimeException ex) {
            return "ERROR";
        }
    }

    public static void main(String[] args) throws IOException {
        BufferedReader br = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        StringBuilder out = new StringBuilder();
        String line;
        while ((line = br.readLine()) != null) {
            String r = processLine(line);
            if (r != null) {
                out.append(r).append('\n');
            }
        }
        System.out.print(out);
        System.out.flush();
    }
}
