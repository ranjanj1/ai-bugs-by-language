import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

public class Main {

    enum Mode { UP, DOWN, CEILING, FLOOR, HALF_UP, HALF_DOWN, HALF_EVEN }

    static final int FIN = 0, INF = 1, NAN = 2;
    static final int T_NUM = 0, T_ID = 1, T_OP = 2;
    static final BigInteger ZERO = BigInteger.ZERO;
    static final BigInteger ONE = BigInteger.ONE;
    static final BigInteger TEN = BigInteger.TEN;

    static int prec = 28;
    static Mode mode = Mode.HALF_EVEN;
    static final Map<String, Num> vars = new HashMap<>();

    /** A decimal value: finite (coefficient c >= 0, exponent e), infinity, or NaN. */
    static final class Num {
        final int kind;
        final boolean neg;
        final BigInteger c;
        final long e;

        Num(int kind, boolean neg, BigInteger c, long e) {
            this.kind = kind;
            this.neg = neg;
            this.c = c;
            this.e = e;
        }
    }

    static final class Tok {
        final int type;
        final String text;

        Tok(int type, String text) {
            this.type = type;
            this.text = text;
        }
    }

    static List<Tok> toks;
    static int pos;

    // ------------------------------------------------------------------
    // Constructors and basic helpers
    // ------------------------------------------------------------------

    static Num nan() { return new Num(NAN, false, ZERO, 0); }

    static Num inf(boolean neg) { return new Num(INF, neg, ZERO, 0); }

    static Num fin(boolean neg, BigInteger c, long e) { return new Num(FIN, neg, c, e); }

    static Num zero(boolean neg, long e) {
        return new Num(FIN, neg, ZERO, Math.max(-9999, Math.min(9999, e)));
    }

    static final Map<Integer, BigInteger> POW10_CACHE = new HashMap<>();

    static BigInteger pow10(long k) {
        int key = (int) k;
        BigInteger r = POW10_CACHE.get(key);
        if (r == null) {
            r = TEN.pow(key);
            POW10_CACHE.put(key, r);
        }
        return r;
    }

    /** Number of decimal digits of a non-negative integer (0 counts as one digit). */
    static int digits(BigInteger q) {
        if (q.signum() == 0) return 1;
        int bl = q.bitLength();
        if (bl <= 512) return q.toString().length();
        long f = (long) Math.floor((bl - 1) * 0.30102999566398119521);
        // invariant target: 10^f <= q < 10^(f+1), so digits = f + 1
        while (q.compareTo(pow10(f)) < 0) f--;
        while (q.compareTo(pow10(f + 1)) >= 0) f++;
        return (int) (f + 1);
    }

    static boolean isZero(Num x) { return x.kind == FIN && x.c.signum() == 0; }

    // ------------------------------------------------------------------
    // Rounding
    // ------------------------------------------------------------------

    /**
     * Drops k (>= 1) low digits of the non-negative integer q, rounding the result.
     * sticky means the true value is slightly larger than q (a nonzero fraction below q's last unit).
     */
    static BigInteger roundDrop(BigInteger q, int k, boolean sticky, boolean neg, Mode md) {
        BigInteger p = pow10(k);
        BigInteger[] qr = q.divideAndRemainder(p);
        BigInteger res = qr[0];
        BigInteger rem = qr[1];
        boolean inexact = sticky || rem.signum() != 0;
        if (!inexact) return res;
        int c2 = rem.shiftLeft(1).compareTo(p); // compare discarded part with one half
        boolean above = c2 > 0 || (c2 == 0 && sticky);
        boolean half = c2 == 0 && !sticky;
        boolean inc;
        switch (md) {
            case UP: inc = true; break;
            case DOWN: inc = false; break;
            case CEILING: inc = !neg; break;
            case FLOOR: inc = neg; break;
            case HALF_UP: inc = above || half; break;
            case HALF_DOWN: inc = above; break;
            default: inc = above || (half && res.testBit(0)); break;
        }
        return inc ? res.add(ONE) : res;
    }

    /** Builds a result from exact magnitude q, exponent e: rounds to precision, applies limits. */
    static Num finalizeM(boolean neg, BigInteger q, long e, boolean sticky, Mode md) {
        if (q.signum() == 0) return zero(neg, e);
        int d = digits(q);
        if (d > prec) {
            int k = d - prec;
            q = roundDrop(q, k, sticky, neg, md);
            e += k;
            if (digits(q) > prec) {
                q = q.divide(TEN);
                e += 1;
            }
        }
        long adj = e + digits(q) - 1;
        if (adj > 9999) return inf(neg);
        if (adj < -9999) return zero(neg, -9999);
        return fin(neg, q, e);
    }

    static Num finalize(boolean neg, BigInteger q, long e, boolean sticky) {
        return finalizeM(neg, q, e, sticky, mode);
    }

    static Num roundNum(Num x) {
        if (x.kind != FIN) return x;
        if (x.c.signum() == 0) return zero(x.neg, x.e);
        return finalize(x.neg, x.c, x.e, false);
    }

    // ------------------------------------------------------------------
    // Arithmetic
    // ------------------------------------------------------------------

    static Num add(Num a, Num b, boolean sub) {
        if (a.kind == NAN || b.kind == NAN) return nan();
        boolean bneg = b.neg ^ sub;
        if (a.kind == INF || b.kind == INF) {
            if (a.kind == INF && b.kind == INF) return a.neg == bneg ? inf(a.neg) : nan();
            return a.kind == INF ? inf(a.neg) : inf(bneg);
        }
        long m = Math.min(a.e, b.e);
        BigInteger A = a.c.multiply(pow10(a.e - m));
        if (a.neg) A = A.negate();
        BigInteger B = b.c.multiply(pow10(b.e - m));
        if (bneg) B = B.negate();
        BigInteger S = A.add(B);
        if (S.signum() == 0) {
            boolean zn = (a.neg && bneg) || (a.neg != bneg && mode == Mode.FLOOR);
            return zero(zn, m);
        }
        return finalize(S.signum() < 0, S.abs(), m, false);
    }

    static Num mul(Num a, Num b) {
        if (a.kind == NAN || b.kind == NAN) return nan();
        boolean s = a.neg ^ b.neg;
        if (a.kind == INF || b.kind == INF) {
            Num o = a.kind == INF ? b : a;
            if (isZero(o)) return nan();
            return inf(s);
        }
        return finalize(s, a.c.multiply(b.c), a.e + b.e, false);
    }

    /** Lowest terms helper: strips factors of 5 from z; returns the count and the cofactor in rem[0]. */
    static int strip5(BigInteger z, BigInteger[] rem) {
        BigInteger five = BigInteger.valueOf(5);
        ArrayList<BigInteger> pw = new ArrayList<>();
        ArrayList<Integer> ex = new ArrayList<>();
        BigInteger cur = five;
        int ce = 1;
        while (z.mod(cur).signum() == 0) {
            pw.add(cur);
            ex.add(ce);
            cur = cur.multiply(cur);
            ce <<= 1;
        }
        int v = 0;
        BigInteger r = z;
        for (int i = pw.size() - 1; i >= 0; i--) {
            BigInteger[] qr = r.divideAndRemainder(pw.get(i));
            if (qr[1].signum() == 0) {
                r = qr[0];
                v += ex.get(i);
            }
        }
        rem[0] = r;
        return v;
    }

    /** Quotient of two finite nonzero values, ca, cb > 0. */
    static Num divFinite(boolean neg, BigInteger ca, long ea, BigInteger cb, long eb) {
        long pe = ea - eb;
        BigInteger g = ca.gcd(cb);
        BigInteger y = cb.divide(g);
        int v2 = y.getLowestSetBit();
        BigInteger z = y.shiftRight(v2);
        BigInteger[] rem = new BigInteger[1];
        int v5 = strip5(z, rem);
        if (rem[0].equals(ONE)) {
            // terminating decimal: exact quotient is N * 10^-p
            int p = Math.max(v2, v5);
            BigInteger N = ca.multiply(pow10(p)).divide(cb);
            BigInteger M = N;
            int tz = 0;
            while (M.mod(TEN).signum() == 0) {
                M = M.divide(TEN);
                tz++;
            }
            long L = pe - p + tz; // exponent of the last nonzero digit
            int dm = digits(M);
            if (dm <= prec) {
                long A = L + dm - 1; // exponent of the first digit
                long E = Math.min(Math.max(pe, A - prec + 1), L);
                return finalize(neg, M.multiply(pow10(L - E)), E, false);
            }
            return finalize(neg, M, L, false);
        }
        // non-terminating: take prec+2 or more digits of the quotient, remember the rest is nonzero
        int s = prec + 2 + digits(cb) - digits(ca);
        BigInteger num = ca;
        BigInteger den = cb;
        if (s >= 0) num = ca.multiply(pow10(s));
        else den = cb.multiply(pow10(-s));
        BigInteger Q = num.divide(den);
        return finalize(neg, Q, pe - s, true);
    }

    static Num div(Num a, Num b) {
        if (a.kind == NAN || b.kind == NAN) return nan();
        boolean s = a.neg ^ b.neg;
        if (a.kind == INF) return b.kind == INF ? nan() : inf(s);
        if (b.kind == INF) return zero(s, -9999);
        if (b.c.signum() == 0) return a.c.signum() == 0 ? nan() : inf(s);
        if (a.c.signum() == 0) return zero(s, a.e - b.e);
        return divFinite(s, a.c, a.e, b.c, b.e);
    }

    /** Truncated |a| / |b| for finite values, b nonzero. */
    static BigInteger truncQuot(Num a, Num b) {
        long pe = a.e - b.e;
        BigInteger num = a.c;
        BigInteger den = b.c;
        if (pe >= 0) num = num.multiply(pow10(pe));
        else den = den.multiply(pow10(-pe));
        return num.divide(den);
    }

    static Num intDiv(Num a, Num b) {
        if (a.kind == NAN || b.kind == NAN) return nan();
        boolean s = a.neg ^ b.neg;
        if (a.kind == INF) return b.kind == INF ? nan() : inf(s);
        if (b.kind == INF) return zero(s, 0);
        if (b.c.signum() == 0) return a.c.signum() == 0 ? nan() : inf(s);
        if (a.c.signum() == 0) return zero(s, 0);
        BigInteger q = truncQuot(a, b);
        if (digits(q) > prec) return nan();
        return finalize(s, q, 0, false);
    }

    static Num mod(Num a, Num b) {
        if (a.kind == NAN || b.kind == NAN) return nan();
        if (a.kind == INF) return nan();
        if (b.kind == INF) return finalize(a.neg, a.c, a.e, false);
        if (b.c.signum() == 0) return nan();
        BigInteger q = truncQuot(a, b);
        if (digits(q) > prec) return nan();
        long m = Math.min(a.e, b.e);
        BigInteger A = a.c.multiply(pow10(a.e - m));
        if (a.neg) A = A.negate();
        // b * q has the sign of a
        BigInteger B = b.c.multiply(q).multiply(pow10(b.e - m));
        if (a.neg) B = B.negate();
        BigInteger R = A.subtract(B);
        if (R.signum() == 0) return zero(a.neg, m);
        return finalize(R.signum() < 0, R.abs(), m, false);
    }

    /** Whole number value of v if |value| <= limit, else null. */
    static Long smallWhole(Num v, int limit) {
        if (v.kind != FIN) return null;
        if (v.c.signum() == 0) return 0L;
        long e = v.e;
        int d = digits(v.c);
        BigInteger val;
        if (e >= 0) {
            if (e + d - 1 > 5) return null;
            val = v.c.multiply(pow10(e));
        } else {
            long s = -e;
            if (s >= d) return null; // not enough trailing zeros
            BigInteger[] qr = v.c.divideAndRemainder(pow10(s));
            if (qr[1].signum() != 0) return null;
            val = qr[0];
        }
        if (val.compareTo(BigInteger.valueOf(limit)) > 0) return null;
        long r = val.longValue();
        return v.neg ? -r : r;
    }

    static Num pow(Num a, Num b) {
        if (a.kind == NAN || b.kind == NAN) return nan();
        if (b.kind == INF) return nan();
        if (isZero(b)) {
            if (isZero(a)) return nan();
            return fin(false, ONE, 0);
        }
        Long bv = smallWhole(b, 999);
        if (bv == null) return nan();
        long k = bv;
        int ak = (int) Math.abs(k);
        boolean odd = (ak & 1) == 1;
        boolean negr = a.neg && odd;
        if (a.kind == INF) return k > 0 ? inf(negr) : zero(negr, 0);
        if (isZero(a)) return k > 0 ? zero(negr, a.e * k) : inf(negr);
        BigInteger P = a.c.pow(ak);
        long pe = a.e * ak;
        if (k > 0) return finalize(negr, P, pe, false);
        return divFinite(negr, ONE, 0, P, pe);
    }

    static Num plus(Num x) {
        if (x.kind == NAN) return nan();
        if (x.kind == INF) return inf(x.neg);
        if (isZero(x)) return zero(false, x.e);
        return finalize(x.neg, x.c, x.e, false);
    }

    static Num minus(Num x) {
        if (x.kind == NAN) return nan();
        if (x.kind == INF) return inf(!x.neg);
        if (isZero(x)) return zero(false, x.e);
        return finalize(!x.neg, x.c, x.e, false);
    }

    static Num absF(Num x) {
        if (x.kind == NAN) return nan();
        if (x.kind == INF) return inf(false);
        if (isZero(x)) return zero(false, x.e);
        return finalize(false, x.c, x.e, false);
    }

    static Num negF(Num x) {
        if (x.kind == NAN) return nan();
        if (x.kind == INF) return inf(!x.neg);
        return fin(!x.neg, x.c, x.e);
    }

    static Num stripF(Num x) {
        if (x.kind == NAN) return nan();
        if (x.kind == INF) return x;
        if (isZero(x)) return zero(x.neg, 0);
        BigInteger c = x.c;
        long e = x.e;
        while (c.mod(TEN).signum() == 0) {
            c = c.divide(TEN);
            e++;
        }
        return fin(x.neg, c, e);
    }

    static Num roundF(Num x, Num k) {
        Long kv = smallWhole(k, 99);
        if (kv == null) return nan();
        if (x.kind == NAN) return nan();
        if (x.kind == INF) return x;
        long E = -kv;
        if (isZero(x)) return zero(x.neg, E);
        BigInteger C;
        if (x.e >= E) C = x.c.multiply(pow10(x.e - E));
        else C = roundDrop(x.c, (int) (E - x.e), false, x.neg, mode);
        if (digits(C) > prec) return nan();
        if (C.signum() == 0) return zero(x.neg, E);
        return fin(x.neg, C, E);
    }

    static Num sqrtF(Num x) {
        if (x.kind == NAN) return nan();
        if (x.kind == INF) return x.neg ? nan() : inf(false);
        long half = Math.floorDiv(x.e, 2L);
        if (isZero(x)) return zero(x.neg, half);
        if (x.neg) return nan();
        BigInteger c = x.c;
        long e = x.e;
        if ((e & 1L) != 0) {
            c = c.multiply(TEN);
            e -= 1;
        }
        long k = e / 2; // e is even here
        BigInteger s = c.sqrt();
        if (s.multiply(s).equals(c)) {
            // exact root s * 10^k
            BigInteger M = s;
            int z = 0;
            while (M.mod(TEN).signum() == 0) {
                M = M.divide(TEN);
                z++;
            }
            long L = k + z;
            int dm = digits(M);
            if (dm <= prec) {
                long A = L + dm - 1;
                long E = Math.min(Math.max(half, A - prec + 1), L);
                return finalizeM(false, M.multiply(pow10(L - E)), E, false, Mode.HALF_EVEN);
            }
            return finalizeM(false, M, L, false, Mode.HALF_EVEN);
        }
        int t = prec + 2;
        BigInteger Q = c.multiply(pow10(2L * t)).sqrt();
        return finalizeM(false, Q, k - t, true, Mode.HALF_EVEN);
    }

    /** Compares two non-NaN values by value: -1, 0, 1. */
    static int compareVal(Num x, Num y) {
        if (x.kind == INF || y.kind == INF) {
            if (x.kind == INF && y.kind == INF) return x.neg == y.neg ? 0 : (x.neg ? -1 : 1);
            if (x.kind == INF) return x.neg ? -1 : 1;
            return y.neg ? 1 : -1;
        }
        int sx = x.c.signum() == 0 ? 0 : (x.neg ? -1 : 1);
        int sy = y.c.signum() == 0 ? 0 : (y.neg ? -1 : 1);
        if (sx != sy) return sx < sy ? -1 : 1;
        if (sx == 0) return 0;
        int mag;
        long ax = x.e + digits(x.c) - 1;
        long ay = y.e + digits(y.c) - 1;
        if (ax != ay) {
            mag = ax < ay ? -1 : 1;
        } else {
            long m = Math.min(x.e, y.e);
            BigInteger X = x.c.multiply(pow10(x.e - m));
            BigInteger Y = y.c.multiply(pow10(y.e - m));
            mag = X.compareTo(Y);
        }
        return sx > 0 ? mag : -mag;
    }

    static Num minMax(Num a, Num b, boolean isMax) {
        if (a.kind == NAN || b.kind == NAN) return nan();
        int c = compareVal(a, b);
        Num chosen;
        if (isMax) chosen = c >= 0 ? a : b;
        else chosen = c <= 0 ? a : b;
        return roundNum(chosen);
    }

    static Num cmpF(Num a, Num b) {
        if (a.kind == NAN || b.kind == NAN) return nan();
        int c = compareVal(a, b);
        if (c == 0) return zero(false, 0);
        return fin(c < 0, ONE, 0);
    }

    // ------------------------------------------------------------------
    // Literals and printing
    // ------------------------------------------------------------------

    static Num parseLiteral(String t) {
        int ePos = -1;
        for (int i = 0; i < t.length(); i++) {
            char ch = t.charAt(i);
            if (ch == 'e' || ch == 'E') {
                ePos = i;
                break;
            }
        }
        String mant = ePos >= 0 ? t.substring(0, ePos) : t;
        long ex = ePos >= 0 ? Long.parseLong(t.substring(ePos + 1)) : 0;
        int dot = mant.indexOf('.');
        String digs;
        long frac;
        if (dot >= 0) {
            digs = mant.substring(0, dot) + mant.substring(dot + 1);
            frac = mant.length() - dot - 1;
        } else {
            digs = mant;
            frac = 0;
        }
        BigInteger c = digs.isEmpty() ? ZERO : new BigInteger(digs);
        return finalize(false, c, ex - frac, false);
    }

    static String str(Num x) {
        if (x.kind == NAN) return "NaN";
        if (x.kind == INF) return x.neg ? "-Infinity" : "Infinity";
        String d = x.c.toString();
        long e = x.e;
        long adj = e + d.length() - 1;
        StringBuilder sb = new StringBuilder();
        if (x.neg) sb.append('-');
        if (e <= 0 && adj >= -6) {
            int after = (int) (-e);
            if (after == 0) {
                sb.append(d);
            } else if (d.length() > after) {
                int cut = d.length() - after;
                sb.append(d, 0, cut).append('.').append(d, cut, d.length());
            } else {
                sb.append("0.");
                for (int i = d.length(); i < after; i++) sb.append('0');
                sb.append(d);
            }
        } else {
            sb.append(d.charAt(0));
            if (d.length() > 1) sb.append('.').append(d, 1, d.length());
            sb.append('E').append(adj >= 0 ? '+' : '-').append(Math.abs(adj));
        }
        return sb.toString();
    }

    // ------------------------------------------------------------------
    // Tokenizer and parser
    // ------------------------------------------------------------------

    static boolean isDig(char ch) { return ch >= '0' && ch <= '9'; }

    static boolean isLetter(char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'); }

    static List<Tok> tokenize(String s) {
        List<Tok> out = new ArrayList<>();
        int i = 0;
        int n = s.length();
        while (i < n) {
            char ch = s.charAt(i);
            if (Character.isWhitespace(ch)) {
                i++;
            } else if (isDig(ch) || ch == '.') {
                int st = i;
                int nd = 0;
                while (i < n && isDig(s.charAt(i))) { i++; nd++; }
                if (i < n && s.charAt(i) == '.') {
                    i++;
                    while (i < n && isDig(s.charAt(i))) { i++; nd++; }
                }
                if (nd == 0) throw new IllegalArgumentException("bad number");
                if (i < n && (s.charAt(i) == 'e' || s.charAt(i) == 'E')) {
                    i++;
                    if (i < n && (s.charAt(i) == '+' || s.charAt(i) == '-')) i++;
                    int ed = 0;
                    while (i < n && isDig(s.charAt(i))) { i++; ed++; }
                    if (ed < 1 || ed > 4) throw new IllegalArgumentException("bad exponent");
                }
                out.add(new Tok(T_NUM, s.substring(st, i)));
            } else if (isLetter(ch) || ch == '_') {
                int st = i;
                while (i < n && (isLetter(s.charAt(i)) || s.charAt(i) == '_')) i++;
                out.add(new Tok(T_ID, s.substring(st, i)));
            } else if (ch == '/' && i + 1 < n && s.charAt(i + 1) == '/') {
                out.add(new Tok(T_OP, "//"));
                i += 2;
            } else if ("+-*/%^(),".indexOf(ch) >= 0) {
                out.add(new Tok(T_OP, String.valueOf(ch)));
                i++;
            } else {
                throw new IllegalArgumentException("bad character");
            }
        }
        return out;
    }

    static boolean isOp(String op) {
        return pos < toks.size() && toks.get(pos).type == T_OP && toks.get(pos).text.equals(op);
    }

    static void expectOp(String op) {
        if (!isOp(op)) throw new IllegalArgumentException("expected " + op);
        pos++;
    }

    static Num parseExpr() {
        Num v = parseTerm();
        while (true) {
            if (isOp("+")) {
                pos++;
                v = add(v, parseTerm(), false);
            } else if (isOp("-")) {
                pos++;
                v = add(v, parseTerm(), true);
            } else {
                return v;
            }
        }
    }

    static Num parseTerm() {
        Num v = parseUnary();
        while (true) {
            if (isOp("*")) {
                pos++;
                v = mul(v, parseUnary());
            } else if (isOp("/")) {
                pos++;
                v = div(v, parseUnary());
            } else if (isOp("//")) {
                pos++;
                v = intDiv(v, parseUnary());
            } else if (isOp("%")) {
                pos++;
                v = mod(v, parseUnary());
            } else {
                return v;
            }
        }
    }

    static Num parseUnary() {
        if (isOp("+")) {
            pos++;
            return plus(parseUnary());
        }
        if (isOp("-")) {
            pos++;
            return minus(parseUnary());
        }
        return parsePower();
    }

    static Num parsePower() {
        Num base = parsePrimary();
        if (isOp("^")) {
            pos++;
            Num ex = parseUnary();
            return pow(base, ex);
        }
        return base;
    }

    static Num parsePrimary() {
        if (pos >= toks.size()) throw new IllegalArgumentException("unexpected end");
        Tok t = toks.get(pos++);
        if (t.type == T_NUM) return parseLiteral(t.text);
        if (t.type == T_ID) {
            if (isOp("(")) {
                pos++;
                List<Num> args = new ArrayList<>();
                args.add(parseExpr());
                while (isOp(",")) {
                    pos++;
                    args.add(parseExpr());
                }
                expectOp(")");
                return callFn(t.text, args);
            }
            String lower = t.text.toLowerCase(Locale.ROOT);
            if (lower.equals("nan")) return nan();
            if (lower.equals("inf")) return inf(false);
            Num v = vars.get(t.text);
            if (v == null) throw new IllegalArgumentException("unknown name");
            return v;
        }
        if (t.text.equals("(")) {
            Num v = parseExpr();
            expectOp(")");
            return v;
        }
        throw new IllegalArgumentException("unexpected token");
    }

    static void arity(List<Num> a, int n) {
        if (a.size() != n) throw new IllegalArgumentException("wrong arity");
    }

    static Num callFn(String name, List<Num> a) {
        switch (name) {
            case "abs": arity(a, 1); return absF(a.get(0));
            case "neg": arity(a, 1); return negF(a.get(0));
            case "strip": arity(a, 1); return stripF(a.get(0));
            case "sqrt": arity(a, 1); return sqrtF(a.get(0));
            case "round": arity(a, 2); return roundF(a.get(0), a.get(1));
            case "min": arity(a, 2); return minMax(a.get(0), a.get(1), false);
            case "max": arity(a, 2); return minMax(a.get(0), a.get(1), true);
            case "cmp": arity(a, 2); return cmpF(a.get(0), a.get(1));
            default: throw new IllegalArgumentException("unknown function");
        }
    }

    static boolean isFunctionName(String s) {
        switch (s) {
            case "abs": case "neg": case "round": case "strip":
            case "min": case "max": case "cmp": case "sqrt":
                return true;
            default:
                return false;
        }
    }

    static boolean validLetName(String s) {
        if (s.isEmpty()) return false;
        for (int i = 0; i < s.length(); i++) {
            if (!isLetter(s.charAt(i))) return false;
        }
        if (isFunctionName(s)) return false;
        String lower = s.toLowerCase(Locale.ROOT);
        return !lower.equals("nan") && !lower.equals("inf");
    }

    static Mode modeOf(String s) {
        for (Mode m : Mode.values()) {
            if (m.name().equals(s)) return m;
        }
        return null;
    }

    static boolean isWord(Tok t, String w) {
        return t.type == T_ID && t.text.equals(w);
    }

    /** Processes one input line; returns the text to print, or null for no output. */
    static String process(String line) {
        toks = tokenize(line);
        pos = 0;
        int n = toks.size();
        if (n == 0) return "ERROR";
        Tok t0 = toks.get(0);

        if (n == 2 && isWord(t0, "PREC") && toks.get(1).type == T_NUM) {
            String tx = toks.get(1).text;
            if (!tx.matches("[0-9]+")) return "ERROR";
            BigInteger v = new BigInteger(tx);
            if (v.compareTo(ONE) < 0 || v.compareTo(BigInteger.valueOf(60)) > 0) return "ERROR";
            prec = v.intValue();
            return null;
        }
        if (n == 2 && isWord(t0, "ROUND") && toks.get(1).type == T_ID) {
            Mode m = modeOf(toks.get(1).text);
            if (m == null) return "ERROR";
            mode = m;
            return null;
        }
        if (n >= 3 && isWord(t0, "LET") && toks.get(1).type == T_ID) {
            String name = toks.get(1).text;
            if (!validLetName(name)) return "ERROR";
            pos = 2;
            Num v = parseExpr();
            if (pos != n) return "ERROR";
            vars.put(name, v);
            return null;
        }
        Num v = parseExpr();
        if (pos != n) return "ERROR";
        return str(v);
    }

    public static void main(String[] args) throws Exception {
        BufferedReader br = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        StringBuilder out = new StringBuilder();
        String line;
        while ((line = br.readLine()) != null) {
            String r;
            try {
                r = process(line);
            } catch (RuntimeException | StackOverflowError ex) {
                r = "ERROR";
            }
            if (r != null) out.append(r).append('\n');
        }
        System.out.print(out);
        System.out.flush();
    }
}
