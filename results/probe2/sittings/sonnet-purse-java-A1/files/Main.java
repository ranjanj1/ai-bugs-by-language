import java.io.BufferedOutputStream;
import java.io.IOException;
import java.io.PrintStream;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

public class Main {
    static final int RATE_DECIMALS = 20;
    static final int PERCENT_DECIMALS = 10;

    static final class Account {
        final String code;
        final int digits;
        final BigInteger limit;
        BigInteger balance = BigInteger.ZERO;

        Account(String code, int digits, BigInteger limit) {
            this.code = code;
            this.digits = digits;
            this.limit = limit;
        }
    }

    /** A command failure with its reason. */
    static final class Fail extends RuntimeException {
        Fail(String reason) {
            super(reason, null, false, false);
        }
    }

    static final Map<String, Integer> currencies = new HashMap<>();
    static final Map<String, Account> accounts = new HashMap<>();
    static final Map<String, BigInteger> rates = new HashMap<>();
    static final List<Runnable> journal = new ArrayList<>();
    static final List<Integer> marks = new ArrayList<>();
    static final Map<BigInteger, String> bigStrings = new HashMap<>();

    public static void main(String[] args) throws IOException {
        String input = new String(System.in.readAllBytes(), StandardCharsets.ISO_8859_1);
        PrintStream out = new PrintStream(new BufferedOutputStream(System.out, 1 << 16), false);
        String[] lines = input.split("\n", -1);
        int count = lines.length;
        if (count > 0 && lines[count - 1].isEmpty()) {
            count--;
        }
        for (int i = 0; i < count; i++) {
            String line = lines[i];
            if (line.endsWith("\r")) {
                line = line.substring(0, line.length() - 1);
            }
            String result;
            try {
                result = execute(line.split(" ", -1));
            } catch (Fail f) {
                result = "ERR " + f.getMessage();
            }
            out.print(result);
            out.print('\n');
        }
        out.flush();
    }

    static String execute(String[] f) {
        switch (f[0]) {
            case "CUR":
                return cur(f);
            case "ACC":
                return acc(f);
            case "RATE":
                return rate(f);
            case "DEP":
                return dep(f);
            case "WD":
                return wd(f);
            case "XFER":
                return xfer(f);
            case "SPLIT":
                return split(f);
            case "INT":
                return interest(f);
            case "BAL":
                return bal(f);
            case "TOTAL":
                return total(f);
            case "BEGIN":
                syntax(f.length == 1);
                marks.add(journal.size());
                return "OK";
            case "ROLLBACK": {
                syntax(f.length == 1);
                if (marks.isEmpty()) {
                    throw new Fail("UNKNOWN");
                }
                int mark = marks.remove(marks.size() - 1);
                while (journal.size() > mark) {
                    journal.remove(journal.size() - 1).run();
                }
                return "OK";
            }
            case "COMMIT":
                syntax(f.length == 1);
                if (marks.isEmpty()) {
                    throw new Fail("UNKNOWN");
                }
                marks.remove(marks.size() - 1);
                if (marks.isEmpty()) {
                    journal.clear();
                }
                return "OK";
            default:
                throw new Fail("SYNTAX");
        }
    }

    // ---------- commands ----------

    static String cur(String[] f) {
        syntax(f.length == 3);
        String code = f[1];
        syntax(isCode(code));
        syntax(f[2].length() == 1 && f[2].charAt(0) >= '0' && f[2].charAt(0) <= '8');
        if (currencies.containsKey(code)) {
            throw new Fail("EXISTS");
        }
        currencies.put(code, f[2].charAt(0) - '0');
        if (!marks.isEmpty()) {
            journal.add(() -> currencies.remove(code));
        }
        return "OK";
    }

    static String acc(String[] f) {
        syntax(f.length == 3 || f.length == 4);
        String name = f[1];
        String code = f[2];
        syntax(isName(name));
        syntax(isCode(code));
        if (f.length == 4) {
            syntax(isDecimal(f[3]));
        }
        if (accounts.containsKey(name)) {
            throw new Fail("EXISTS");
        }
        int digits = currency(code);
        BigInteger limit = BigInteger.ZERO;
        if (f.length == 4) {
            limit = units(f[3], digits);
            if (limit == null) {
                throw new Fail("AMOUNT");
            }
        }
        accounts.put(name, new Account(code, digits, limit));
        if (!marks.isEmpty()) {
            journal.add(() -> accounts.remove(name));
        }
        return "OK";
    }

    static String rate(String[] f) {
        syntax(f.length == 4);
        syntax(isCode(f[1]));
        syntax(isCode(f[2]));
        syntax(isDecimal(f[3]) && decimals(f[3]) <= RATE_DECIMALS);
        BigInteger value = scaled(f[3], RATE_DECIMALS);
        syntax(value.signum() > 0);
        currency(f[1]);
        currency(f[2]);
        String key = f[1] + f[2];
        BigInteger old = rates.put(key, value);
        if (!marks.isEmpty()) {
            journal.add(() -> {
                if (old == null) {
                    rates.remove(key);
                } else {
                    rates.put(key, old);
                }
            });
        }
        return "OK";
    }

    static String dep(String[] f) {
        syntax(f.length == 3);
        syntax(isName(f[1]));
        syntax(isDecimal(f[2]));
        Account a = account(f[1]);
        BigInteger amount = positive(f[2], a.digits);
        setBalance(a, a.balance.add(amount));
        return "OK";
    }

    static String wd(String[] f) {
        syntax(f.length == 3);
        syntax(isName(f[1]));
        syntax(isDecimal(f[2]));
        Account a = account(f[1]);
        BigInteger amount = positive(f[2], a.digits);
        BigInteger after = a.balance.subtract(amount);
        funds(a, after);
        setBalance(a, after);
        return "OK";
    }

    static String xfer(String[] f) {
        syntax(f.length == 4);
        syntax(isName(f[1]));
        syntax(isName(f[2]));
        syntax(isDecimal(f[3]));
        Account a = account(f[1]);
        Account b = account(f[2]);
        boolean same = a.code.equals(b.code);
        BigInteger forward = null;
        BigInteger backward = null;
        if (!same) {
            forward = rates.get(a.code + b.code);
            if (forward == null) {
                backward = rates.get(b.code + a.code);
                if (backward == null) {
                    throw new Fail("NORATE");
                }
            }
        }
        BigInteger amount = positive(f[3], a.digits);
        BigInteger after = a.balance.subtract(amount);
        funds(a, after);
        BigInteger received;
        if (same) {
            received = amount;
        } else if (forward != null) {
            BigInteger num = amount.multiply(forward).multiply(pow10(b.digits));
            BigInteger den = pow10(a.digits + RATE_DECIMALS);
            received = divideHalfEven(num, den);
        } else {
            BigInteger num = amount.multiply(pow10(RATE_DECIMALS + b.digits));
            BigInteger den = backward.multiply(pow10(a.digits));
            received = divideHalfEven(num, den);
        }
        setBalance(a, after);
        setBalance(b, b.balance.add(received));
        return "OK";
    }

    static String split(String[] f) {
        syntax(f.length >= 4);
        syntax(isName(f[1]));
        syntax(isDecimal(f[2]));
        int n = f.length - 3;
        String[] names = new String[n];
        long[] weights = new long[n];
        for (int i = 0; i < n; i++) {
            String part = f[i + 3];
            int colon = part.indexOf(':');
            syntax(colon >= 0);
            names[i] = part.substring(0, colon);
            String w = part.substring(colon + 1);
            syntax(isName(names[i]));
            syntax(w.length() <= 12 && isDigits(w));
            weights[i] = Long.parseLong(w);
        }
        Account a = account(f[1]);
        Account[] targets = new Account[n];
        for (int i = 0; i < n; i++) {
            targets[i] = account(names[i]);
        }
        for (Account t : targets) {
            if (!t.code.equals(a.code)) {
                throw new Fail("CURRENCY");
            }
        }
        BigInteger amount = positive(f[2], a.digits);
        BigInteger sum = BigInteger.ZERO;
        for (long w : weights) {
            sum = sum.add(BigInteger.valueOf(w));
        }
        if (sum.signum() == 0) {
            throw new Fail("WEIGHT");
        }
        BigInteger after = a.balance.subtract(amount);
        funds(a, after);

        BigInteger[] shares = new BigInteger[n];
        BigInteger[] remainders = new BigInteger[n];
        BigInteger left = amount;
        List<Integer> order = new ArrayList<>(n);
        for (int i = 0; i < n; i++) {
            BigInteger[] qr = amount.multiply(BigInteger.valueOf(weights[i])).divideAndRemainder(sum);
            shares[i] = qr[0];
            remainders[i] = qr[1];
            left = left.subtract(qr[0]);
            order.add(i);
        }
        // Stable sort: equal remainders keep the listed order.
        order.sort((x, y) -> remainders[y].compareTo(remainders[x]));
        int extra = left.intValueExact();
        for (int k = 0; k < extra; k++) {
            int i = order.get(k);
            shares[i] = shares[i].add(BigInteger.ONE);
        }
        setBalance(a, after);
        for (int i = 0; i < n; i++) {
            if (shares[i].signum() != 0) {
                setBalance(targets[i], targets[i].balance.add(shares[i]));
            }
        }
        return "OK";
    }

    static String interest(String[] f) {
        syntax(f.length == 3);
        syntax(isName(f[1]));
        String p = f[2];
        boolean negative = p.startsWith("-");
        if (negative) {
            p = p.substring(1);
        }
        syntax(isDecimal(p) && decimals(p) <= PERCENT_DECIMALS);
        Account a = account(f[1]);
        BigInteger percent = scaled(p, PERCENT_DECIMALS);
        if (negative) {
            percent = percent.negate();
        }
        BigInteger add = divideHalfEven(a.balance.multiply(percent), pow10(PERCENT_DECIMALS + 2));
        if (add.signum() != 0) {
            setBalance(a, a.balance.add(add));
        }
        return "OK";
    }

    static String bal(String[] f) {
        syntax(f.length == 2);
        syntax(isName(f[1]));
        Account a = account(f[1]);
        return format(a.balance, a.digits);
    }

    static String total(String[] f) {
        syntax(f.length == 2);
        syntax(isCode(f[1]));
        int digits = currency(f[1]);
        BigInteger sum = BigInteger.ZERO;
        for (Account a : accounts.values()) {
            if (a.code.equals(f[1])) {
                sum = sum.add(a.balance);
            }
        }
        return format(sum, digits);
    }

    // ---------- helpers ----------

    static void syntax(boolean ok) {
        if (!ok) {
            throw new Fail("SYNTAX");
        }
    }

    static int currency(String code) {
        Integer d = currencies.get(code);
        if (d == null) {
            throw new Fail("UNKNOWN");
        }
        return d;
    }

    static Account account(String name) {
        Account a = accounts.get(name);
        if (a == null) {
            throw new Fail("UNKNOWN");
        }
        return a;
    }

    static BigInteger positive(String text, int digits) {
        BigInteger v = units(text, digits);
        if (v == null || v.signum() == 0) {
            throw new Fail("AMOUNT");
        }
        return v;
    }

    static void funds(Account a, BigInteger after) {
        if (after.compareTo(a.limit.negate()) < 0) {
            throw new Fail("FUNDS");
        }
    }

    static void setBalance(Account a, BigInteger value) {
        if (!marks.isEmpty()) {
            BigInteger old = a.balance;
            journal.add(() -> a.balance = old);
        }
        a.balance = value;
    }

    static boolean isName(String s) {
        if (s.length() < 1 || s.length() > 12) {
            return false;
        }
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
                return false;
            }
        }
        return true;
    }

    static boolean isCode(String s) {
        if (s.length() != 3) {
            return false;
        }
        for (int i = 0; i < 3; i++) {
            char c = s.charAt(i);
            if (c < 'A' || c > 'Z') {
                return false;
            }
        }
        return true;
    }

    static boolean isDigits(String s) {
        if (s.isEmpty()) {
            return false;
        }
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') {
                return false;
            }
        }
        return true;
    }

    /** digits, optionally followed by a dot and digits */
    static boolean isDecimal(String s) {
        int dot = s.indexOf('.');
        if (dot < 0) {
            return isDigits(s);
        }
        return isDigits(s.substring(0, dot)) && isDigits(s.substring(dot + 1));
    }

    /** number of written decimals */
    static int decimals(String s) {
        int dot = s.indexOf('.');
        return dot < 0 ? 0 : s.length() - dot - 1;
    }

    /** value * 10^scale; the text must have at most scale written decimals */
    static BigInteger scaled(String s, int scale) {
        int dot = s.indexOf('.');
        String whole = dot < 0 ? s : s.substring(0, dot);
        String frac = dot < 0 ? "" : s.substring(dot + 1);
        return new BigInteger(whole + frac + "0".repeat(scale - frac.length()));
    }

    /** amount in smallest units, or null if it has too many decimals */
    static BigInteger units(String s, int digits) {
        int dot = s.indexOf('.');
        String whole = dot < 0 ? s : s.substring(0, dot);
        String frac = dot < 0 ? "" : s.substring(dot + 1);
        int end = frac.length();
        while (end > 0 && frac.charAt(end - 1) == '0') {
            end--;
        }
        if (end > digits) {
            return null;
        }
        return new BigInteger(whole + frac.substring(0, end) + "0".repeat(digits - end));
    }

    static BigInteger pow10(int e) {
        return BigInteger.TEN.pow(e);
    }

    /** num / den rounded half-even; den must be positive */
    static BigInteger divideHalfEven(BigInteger num, BigInteger den) {
        BigInteger[] qr = num.abs().divideAndRemainder(den);
        BigInteger q = qr[0];
        int c = qr[1].shiftLeft(1).compareTo(den);
        if (c > 0 || (c == 0 && q.testBit(0))) {
            q = q.add(BigInteger.ONE);
        }
        return num.signum() < 0 ? q.negate() : q;
    }

    static String format(BigInteger v, int digits) {
        BigInteger abs = v.abs();
        String s;
        if (abs.bitLength() > 2000) {
            s = bigStrings.computeIfAbsent(abs, BigInteger::toString);
        } else {
            s = abs.toString();
        }
        if (s.length() < digits + 1) {
            s = "0".repeat(digits + 1 - s.length()) + s;
        }
        if (digits > 0) {
            int cut = s.length() - digits;
            s = s.substring(0, cut) + "." + s.substring(cut);
        }
        return v.signum() < 0 ? "-" + s : s;
    }
}
