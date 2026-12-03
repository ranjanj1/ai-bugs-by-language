import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.PrintStream;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

public class Main {

    static final class Err extends Exception {
        Err(String reason) {
            super(reason, null, false, false);
        }
    }

    static final class Account {
        final String cur;
        final int digits;
        final BigInteger limit;
        BigInteger bal = BigInteger.ZERO;

        Account(String cur, int digits, BigInteger limit) {
            this.cur = cur;
            this.digits = digits;
            this.limit = limit;
        }
    }

    /** A decimal number: value / 10^scale. */
    record Dec(BigInteger value, int scale) {}

    static final Map<String, Integer> currencies = new HashMap<>();
    static final Map<String, Account> accounts = new HashMap<>();
    static final Map<String, Dec> rates = new HashMap<>();
    static final List<Runnable> undo = new ArrayList<>();
    static final List<Integer> marks = new ArrayList<>();

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.ISO_8859_1));
        List<String> lines = new ArrayList<>();
        String line;
        while ((line = in.readLine()) != null) {
            lines.add(line);
        }
        // Blank lines at the very end of the input are not commands.
        while (!lines.isEmpty() && lines.get(lines.size() - 1).isEmpty()) {
            lines.remove(lines.size() - 1);
        }
        StringBuilder out = new StringBuilder();
        PrintStream ps = new PrintStream(System.out, false, StandardCharsets.ISO_8859_1);
        for (String l : lines) {
            String res;
            try {
                res = run(l.split(" ", -1));
            } catch (Err e) {
                res = "ERR " + e.getMessage();
            }
            out.append(res).append('\n');
            if (out.length() > (1 << 16)) {
                ps.print(out);
                out.setLength(0);
            }
        }
        ps.print(out);
        ps.flush();
    }

    static String run(String[] f) throws Err {
        int n = f.length;
        switch (f[0]) {
            case "CUR": {
                syntax(n == 3 && isCode(f[1]) && f[2].length() == 1 && f[2].charAt(0) >= '0' && f[2].charAt(0) <= '8');
                if (currencies.containsKey(f[1])) throw new Err("EXISTS");
                put(currencies, f[1], f[2].charAt(0) - '0');
                return "OK";
            }
            case "ACC": {
                syntax((n == 3 || n == 4) && isName(f[1]) && isCode(f[2]) && (n == 3 || isDecimal(f[3])));
                if (accounts.containsKey(f[1])) throw new Err("EXISTS");
                int d = currency(f[2]);
                BigInteger limit = n == 4 ? units(f[3], d, true) : BigInteger.ZERO;
                put(accounts, f[1], new Account(f[2], d, limit));
                return "OK";
            }
            case "RATE": {
                syntax(n == 4 && isCode(f[1]) && isCode(f[2]) && isDecimal(f[3]) && decimals(f[3]) <= 20);
                Dec r = parse(f[3]);
                syntax(r.value().signum() > 0);
                currency(f[1]);
                currency(f[2]);
                put(rates, f[1] + " " + f[2], r);
                return "OK";
            }
            case "DEP": {
                syntax(n == 3 && isName(f[1]) && isDecimal(f[2]));
                Account a = account(f[1]);
                BigInteger amt = units(f[2], a.digits, false);
                setBal(a, a.bal.add(amt));
                return "OK";
            }
            case "WD": {
                syntax(n == 3 && isName(f[1]) && isDecimal(f[2]));
                Account a = account(f[1]);
                BigInteger amt = units(f[2], a.digits, false);
                take(a, amt);
                return "OK";
            }
            case "XFER": {
                syntax(n == 4 && isName(f[1]) && isName(f[2]) && isDecimal(f[3]));
                Account a = account(f[1]);
                Account b = account(f[2]);
                boolean same = a.cur.equals(b.cur);
                Dec fwd = null;
                Dec back = null;
                if (!same) {
                    fwd = rates.get(a.cur + " " + b.cur);
                    back = rates.get(b.cur + " " + a.cur);
                    if (fwd == null && back == null) throw new Err("NORATE");
                }
                BigInteger amt = units(f[3], a.digits, false);
                BigInteger got;
                if (same) {
                    got = amt;
                } else if (fwd != null) {
                    got = divHalfEven(amt.multiply(fwd.value()).multiply(pow10(b.digits)),
                            pow10(a.digits + fwd.scale()));
                } else {
                    got = divHalfEven(amt.multiply(pow10(back.scale() + b.digits)),
                            back.value().multiply(pow10(a.digits)));
                }
                take(a, amt);
                setBal(b, b.bal.add(got));
                return "OK";
            }
            case "SPLIT":
                return split(f);
            case "INT": {
                syntax(n == 3 && isName(f[1]));
                boolean neg = f[2].startsWith("-");
                String p = neg ? f[2].substring(1) : f[2];
                syntax(isDecimal(p) && decimals(p) <= 10);
                Account a = account(f[1]);
                Dec d = parse(p);
                BigInteger v = neg ? d.value().negate() : d.value();
                BigInteger interest = divHalfEven(a.bal.multiply(v), pow10(d.scale() + 2));
                setBal(a, a.bal.add(interest));
                return "OK";
            }
            case "BAL": {
                syntax(n == 2 && isName(f[1]));
                Account a = account(f[1]);
                return format(a.bal, a.digits);
            }
            case "TOTAL": {
                syntax(n == 2 && isCode(f[1]));
                int d = currency(f[1]);
                BigInteger sum = BigInteger.ZERO;
                for (Account a : accounts.values()) {
                    if (a.cur.equals(f[1])) sum = sum.add(a.bal);
                }
                return format(sum, d);
            }
            case "BEGIN": {
                syntax(n == 1);
                marks.add(undo.size());
                return "OK";
            }
            case "COMMIT": {
                syntax(n == 1);
                if (marks.isEmpty()) throw new Err("UNKNOWN");
                marks.remove(marks.size() - 1);
                if (marks.isEmpty()) undo.clear();
                return "OK";
            }
            case "ROLLBACK": {
                syntax(n == 1);
                if (marks.isEmpty()) throw new Err("UNKNOWN");
                int mark = marks.remove(marks.size() - 1);
                while (undo.size() > mark) {
                    undo.remove(undo.size() - 1).run();
                }
                return "OK";
            }
            default:
                throw new Err("SYNTAX");
        }
    }

    static String split(String[] f) throws Err {
        int n = f.length;
        syntax(n >= 4 && isName(f[1]) && isDecimal(f[2]));
        int k = n - 3;
        String[] names = new String[k];
        BigInteger[] weights = new BigInteger[k];
        for (int i = 0; i < k; i++) {
            String s = f[i + 3];
            int c = s.indexOf(':');
            syntax(c >= 0);
            names[i] = s.substring(0, c);
            String w = s.substring(c + 1);
            syntax(isName(names[i]) && isDigits(w) && w.length() <= 12);
            weights[i] = new BigInteger(w);
        }
        Account a = account(f[1]);
        Account[] to = new Account[k];
        for (int i = 0; i < k; i++) {
            to[i] = account(names[i]);
        }
        for (int i = 0; i < k; i++) {
            if (!to[i].cur.equals(a.cur)) throw new Err("CURRENCY");
        }
        BigInteger amt = units(f[2], a.digits, false);
        BigInteger total = BigInteger.ZERO;
        for (BigInteger w : weights) {
            total = total.add(w);
        }
        if (total.signum() == 0) throw new Err("WEIGHT");
        take(a, amt);

        BigInteger[] share = new BigInteger[k];
        BigInteger[] rem = new BigInteger[k];
        Integer[] order = new Integer[k];
        BigInteger left = amt;
        for (int i = 0; i < k; i++) {
            BigInteger[] qr = amt.multiply(weights[i]).divideAndRemainder(total);
            share[i] = qr[0];
            rem[i] = qr[1];
            left = left.subtract(qr[0]);
            order[i] = i;
        }
        // The sort is stable, so ties keep the listed order.
        Arrays.sort(order, (x, y) -> rem[y].compareTo(rem[x]));
        int extra = left.intValueExact();
        for (int i = 0; i < extra; i++) {
            int j = order[i];
            share[j] = share[j].add(BigInteger.ONE);
        }
        for (int i = 0; i < k; i++) {
            setBal(to[i], to[i].bal.add(share[i]));
        }
        return "OK";
    }

    // ---- state changes ----

    static void take(Account a, BigInteger amt) throws Err {
        BigInteger nb = a.bal.subtract(amt);
        if (nb.compareTo(a.limit.negate()) < 0) throw new Err("FUNDS");
        setBal(a, nb);
    }

    static void setBal(Account a, BigInteger v) {
        if (!marks.isEmpty()) {
            BigInteger old = a.bal;
            undo.add(() -> a.bal = old);
        }
        a.bal = v;
    }

    static <V> void put(Map<String, V> map, String key, V value) {
        V old = map.put(key, value);
        if (!marks.isEmpty()) {
            undo.add(() -> {
                if (old == null) map.remove(key);
                else map.put(key, old);
            });
        }
    }

    // ---- lookups ----

    static int currency(String code) throws Err {
        Integer d = currencies.get(code);
        if (d == null) throw new Err("UNKNOWN");
        return d;
    }

    static Account account(String name) throws Err {
        Account a = accounts.get(name);
        if (a == null) throw new Err("UNKNOWN");
        return a;
    }

    // ---- parsing ----

    static void syntax(boolean ok) throws Err {
        if (!ok) throw new Err("SYNTAX");
    }

    static boolean isName(String s) {
        if (s.isEmpty() || s.length() > 12) return false;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (!(c >= '0' && c <= '9' || c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z')) return false;
        }
        return true;
    }

    static boolean isCode(String s) {
        if (s.length() != 3) return false;
        for (int i = 0; i < 3; i++) {
            char c = s.charAt(i);
            if (c < 'A' || c > 'Z') return false;
        }
        return true;
    }

    static boolean isDigits(String s) {
        if (s.isEmpty()) return false;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') return false;
        }
        return true;
    }

    static boolean isDecimal(String s) {
        int dot = s.indexOf('.');
        if (dot < 0) return isDigits(s);
        return isDigits(s.substring(0, dot)) && isDigits(s.substring(dot + 1));
    }

    static int decimals(String s) {
        int dot = s.indexOf('.');
        return dot < 0 ? 0 : s.length() - dot - 1;
    }

    static Dec parse(String s) {
        int dot = s.indexOf('.');
        if (dot < 0) return new Dec(new BigInteger(s), 0);
        return new Dec(new BigInteger(s.substring(0, dot) + s.substring(dot + 1)), s.length() - dot - 1);
    }

    /** Converts an amount in correct form to smallest units, or fails with AMOUNT. */
    static BigInteger units(String s, int digits, boolean zeroOk) throws Err {
        int dot = s.indexOf('.');
        String whole = dot < 0 ? s : s.substring(0, dot);
        String frac = dot < 0 ? "" : s.substring(dot + 1);
        int len = frac.length();
        while (len > 0 && frac.charAt(len - 1) == '0') len--;
        if (len > digits) throw new Err("AMOUNT");
        BigInteger v = new BigInteger(whole + frac.substring(0, len) + "0".repeat(digits - len));
        if (!zeroOk && v.signum() == 0) throw new Err("AMOUNT");
        return v;
    }

    // ---- arithmetic and printing ----

    static BigInteger pow10(int e) {
        return BigInteger.TEN.pow(e);
    }

    /** num / den rounded half-even; den must be positive. */
    static BigInteger divHalfEven(BigInteger num, BigInteger den) {
        BigInteger[] qr = num.abs().divideAndRemainder(den);
        BigInteger q = qr[0];
        int c = qr[1].shiftLeft(1).compareTo(den);
        if (c > 0 || (c == 0 && q.testBit(0))) q = q.add(BigInteger.ONE);
        return num.signum() < 0 ? q.negate() : q;
    }

    static String format(BigInteger v, int digits) {
        String s = v.abs().toString();
        if (digits > 0) {
            if (s.length() <= digits) s = "0".repeat(digits + 1 - s.length()) + s;
            int p = s.length() - digits;
            s = s.substring(0, p) + "." + s.substring(p);
        }
        return v.signum() < 0 ? "-" + s : s;
    }
}
