import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.math.BigDecimal;
import java.math.BigInteger;
import java.math.RoundingMode;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

public class Main {

    static final class Fail extends RuntimeException {
        private static final long serialVersionUID = 1L;
        final String code;

        Fail(String code) {
            super(null, null, false, false);
            this.code = code;
        }
    }

    /** Immutable account: balance and limit are in smallest units of the currency. */
    static final class Account {
        final String currency;
        final BigInteger limit;
        final BigInteger balance;

        Account(String currency, BigInteger limit, BigInteger balance) {
            this.currency = currency;
            this.limit = limit;
            this.balance = balance;
        }
    }

    /** Whole ledger state; copied on BEGIN so ROLLBACK can restore it. */
    static final class State {
        Map<String, Integer> currencies = new HashMap<>();   // code -> decimals
        Map<String, Account> accounts = new HashMap<>();     // name -> account
        Map<String, BigDecimal> rates = new HashMap<>();     // "from to" -> rate

        State copy() {
            State s = new State();
            s.currencies = new HashMap<>(currencies);
            s.accounts = new HashMap<>(accounts);
            s.rates = new HashMap<>(rates);
            return s;
        }
    }

    static State st = new State();
    static final ArrayDeque<State> snapshots = new ArrayDeque<>();

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        StringBuilder out = new StringBuilder();
        String line;
        while ((line = in.readLine()) != null) {
            String res;
            try {
                res = execute(line);
            } catch (Fail e) {
                res = "ERR " + e.code;
            }
            out.append(res).append('\n');
        }
        System.out.print(out);
        System.out.flush();
    }

    // ---------- syntax helpers ----------

    static boolean isName(String s) {
        return s.matches("[A-Za-z0-9]{1,12}");
    }

    static boolean isCode(String s) {
        return s.matches("[A-Z]{3}");
    }

    static boolean isAmount(String s) {
        return s.matches("[0-9]+(\\.[0-9]+)?");
    }

    static boolean isSignedPercent(String s) {
        return s.matches("-?[0-9]+(\\.[0-9]+)?");
    }

    static int decimalsOf(String s) {
        int i = s.indexOf('.');
        return i < 0 ? 0 : s.length() - i - 1;
    }

    static boolean isRate(String s) {
        return isAmount(s) && decimalsOf(s) <= 20 && new BigDecimal(s).signum() > 0;
    }

    // ---------- value helpers ----------

    /** Parses a syntactically valid amount into smallest units of a currency with d decimals. AMOUNT if not valid. */
    static BigInteger units(String s, int d) {
        BigDecimal v = new BigDecimal(s);
        if (v.stripTrailingZeros().scale() > d) {
            throw new Fail("AMOUNT");
        }
        return v.setScale(d).unscaledValue();
    }

    /** Like units, but zero is also AMOUNT. */
    static BigInteger positiveUnits(String s, int d) {
        BigInteger u = units(s, d);
        if (u.signum() == 0) {
            throw new Fail("AMOUNT");
        }
        return u;
    }

    /** Formats smallest units with exactly d decimals. */
    static String fmt(BigInteger v, int d) {
        String sign = v.signum() < 0 ? "-" : "";
        String digits = v.abs().toString();
        if (d == 0) {
            return sign + digits;
        }
        if (digits.length() < d + 1) {
            digits = "0".repeat(d + 1 - digits.length()) + digits;
        }
        int cut = digits.length() - d;
        return sign + digits.substring(0, cut) + "." + digits.substring(cut);
    }

    static Account acct(String name) {
        Account a = st.accounts.get(name);
        if (a == null) {
            throw new Fail("UNKNOWN");
        }
        return a;
    }

    static int dec(String code) {
        return st.currencies.get(code);
    }

    // ---------- dispatch ----------

    static String execute(String line) {
        String[] f = line.split(" ", -1);
        switch (f[0]) {
            case "CUR": return cmdCur(f);
            case "ACC": return cmdAcc(f);
            case "RATE": return cmdRate(f);
            case "DEP": return cmdDep(f);
            case "WD": return cmdWd(f);
            case "XFER": return cmdXfer(f);
            case "SPLIT": return cmdSplit(f);
            case "INT": return cmdInt(f);
            case "BAL": return cmdBal(f);
            case "TOTAL": return cmdTotal(f);
            case "BEGIN": return cmdBegin(f);
            case "ROLLBACK": return cmdRollback(f);
            case "COMMIT": return cmdCommit(f);
            default: throw new Fail("SYNTAX");
        }
    }

    static String cmdCur(String[] f) {
        if (f.length != 3 || !isCode(f[1]) || !f[2].matches("[0-8]")) {
            throw new Fail("SYNTAX");
        }
        if (st.currencies.containsKey(f[1])) {
            throw new Fail("EXISTS");
        }
        st.currencies.put(f[1], Integer.parseInt(f[2]));
        return "OK";
    }

    static String cmdAcc(String[] f) {
        if ((f.length != 3 && f.length != 4) || !isName(f[1]) || !isCode(f[2])) {
            throw new Fail("SYNTAX");
        }
        if (f.length == 4 && !isAmount(f[3])) {
            throw new Fail("SYNTAX");
        }
        if (st.accounts.containsKey(f[1])) {
            throw new Fail("EXISTS");
        }
        Integer d = st.currencies.get(f[2]);
        if (d == null) {
            throw new Fail("UNKNOWN");
        }
        BigInteger limit = f.length == 4 ? units(f[3], d) : BigInteger.ZERO;
        st.accounts.put(f[1], new Account(f[2], limit, BigInteger.ZERO));
        return "OK";
    }

    static String cmdRate(String[] f) {
        if (f.length != 4 || !isCode(f[1]) || !isCode(f[2]) || !isRate(f[3])) {
            throw new Fail("SYNTAX");
        }
        if (!st.currencies.containsKey(f[1]) || !st.currencies.containsKey(f[2])) {
            throw new Fail("UNKNOWN");
        }
        st.rates.put(f[1] + " " + f[2], new BigDecimal(f[3]));
        return "OK";
    }

    static String cmdDep(String[] f) {
        if (f.length != 3 || !isName(f[1]) || !isAmount(f[2])) {
            throw new Fail("SYNTAX");
        }
        Account a = acct(f[1]);
        BigInteger amt = positiveUnits(f[2], dec(a.currency));
        st.accounts.put(f[1], new Account(a.currency, a.limit, a.balance.add(amt)));
        return "OK";
    }

    static String cmdWd(String[] f) {
        if (f.length != 3 || !isName(f[1]) || !isAmount(f[2])) {
            throw new Fail("SYNTAX");
        }
        Account a = acct(f[1]);
        BigInteger amt = positiveUnits(f[2], dec(a.currency));
        BigInteger nb = a.balance.subtract(amt);
        if (nb.add(a.limit).signum() < 0) {
            throw new Fail("FUNDS");
        }
        st.accounts.put(f[1], new Account(a.currency, a.limit, nb));
        return "OK";
    }

    static String cmdXfer(String[] f) {
        if (f.length != 4 || !isName(f[1]) || !isName(f[2]) || !isAmount(f[3])) {
            throw new Fail("SYNTAX");
        }
        Account a = acct(f[1]);
        Account b = acct(f[2]);
        int da = dec(a.currency);
        boolean sameCur = a.currency.equals(b.currency);
        BigDecimal rateAB = null;
        BigDecimal rateBA = null;
        if (!sameCur) {
            rateAB = st.rates.get(a.currency + " " + b.currency);
            if (rateAB == null) {
                rateBA = st.rates.get(b.currency + " " + a.currency);
                if (rateBA == null) {
                    throw new Fail("NORATE");
                }
            }
        }
        BigInteger amt = positiveUnits(f[3], da);
        if (a.balance.subtract(amt).add(a.limit).signum() < 0) {
            throw new Fail("FUNDS");
        }
        BigInteger conv;
        if (sameCur) {
            conv = amt;
        } else {
            BigDecimal x = new BigDecimal(amt, da);
            int db = dec(b.currency);
            if (rateAB != null) {
                conv = x.multiply(rateAB).setScale(db, RoundingMode.HALF_EVEN).unscaledValue();
            } else {
                conv = x.divide(rateBA, db, RoundingMode.HALF_EVEN).unscaledValue();
            }
        }
        st.accounts.put(f[1], new Account(a.currency, a.limit, a.balance.subtract(amt)));
        Account b2 = st.accounts.get(f[2]);
        st.accounts.put(f[2], new Account(b2.currency, b2.limit, b2.balance.add(conv)));
        return "OK";
    }

    static String cmdSplit(String[] f) {
        if (f.length < 4 || !isName(f[1]) || !isAmount(f[2])) {
            throw new Fail("SYNTAX");
        }
        int n = f.length - 3;
        String[] names = new String[n];
        BigInteger[] ws = new BigInteger[n];
        for (int i = 0; i < n; i++) {
            String t = f[i + 3];
            int c = t.indexOf(':');
            if (c < 0) {
                throw new Fail("SYNTAX");
            }
            String nm = t.substring(0, c);
            String w = t.substring(c + 1);
            if (!isName(nm) || !w.matches("[0-9]{1,12}")) {
                throw new Fail("SYNTAX");
            }
            names[i] = nm;
            ws[i] = new BigInteger(w);
        }
        Account a = acct(f[1]);
        Account[] targets = new Account[n];
        for (int i = 0; i < n; i++) {
            targets[i] = acct(names[i]);
        }
        for (int i = 0; i < n; i++) {
            if (!targets[i].currency.equals(a.currency)) {
                throw new Fail("CURRENCY");
            }
        }
        BigInteger amt = positiveUnits(f[2], dec(a.currency));

        // Aggregate weights per account, in order of first appearance.
        LinkedHashMap<String, BigInteger> wts = new LinkedHashMap<>();
        BigInteger total = BigInteger.ZERO;
        for (int i = 0; i < n; i++) {
            wts.merge(names[i], ws[i], BigInteger::add);
            total = total.add(ws[i]);
        }
        if (total.signum() == 0) {
            throw new Fail("WEIGHT");
        }
        if (a.balance.subtract(amt).add(a.limit).signum() < 0) {
            throw new Fail("FUNDS");
        }

        List<String> keys = new ArrayList<>(wts.keySet());
        int m = keys.size();
        BigInteger[] share = new BigInteger[m];
        BigInteger[] rem = new BigInteger[m];
        BigInteger sumQ = BigInteger.ZERO;
        for (int i = 0; i < m; i++) {
            BigInteger num = amt.multiply(wts.get(keys.get(i)));
            BigInteger[] qr = num.divideAndRemainder(total);
            share[i] = qr[0];
            rem[i] = qr[1];
            sumQ = sumQ.add(qr[0]);
        }
        int left = amt.subtract(sumQ).intValueExact();
        Integer[] order = new Integer[m];
        for (int i = 0; i < m; i++) {
            order[i] = i;
        }
        Arrays.sort(order, (x, y) -> {
            int c = rem[y].compareTo(rem[x]);
            return c != 0 ? c : Integer.compare(x, y);
        });
        for (int k = 0; k < left; k++) {
            share[order[k]] = share[order[k]].add(BigInteger.ONE);
        }

        st.accounts.put(f[1], new Account(a.currency, a.limit, a.balance.subtract(amt)));
        for (int i = 0; i < m; i++) {
            Account t = st.accounts.get(keys.get(i));
            st.accounts.put(keys.get(i), new Account(t.currency, t.limit, t.balance.add(share[i])));
        }
        return "OK";
    }

    static String cmdInt(String[] f) {
        if (f.length != 3 || !isName(f[1]) || !isSignedPercent(f[2]) || decimalsOf(f[2]) > 10) {
            throw new Fail("SYNTAX");
        }
        Account a = acct(f[1]);
        int d = dec(a.currency);
        BigDecimal pct = new BigDecimal(f[2]);
        BigInteger interest = new BigDecimal(a.balance, d)
                .multiply(pct)
                .movePointLeft(2)
                .setScale(d, RoundingMode.HALF_EVEN)
                .unscaledValue();
        st.accounts.put(f[1], new Account(a.currency, a.limit, a.balance.add(interest)));
        return "OK";
    }

    static String cmdBal(String[] f) {
        if (f.length != 2 || !isName(f[1])) {
            throw new Fail("SYNTAX");
        }
        Account a = acct(f[1]);
        return fmt(a.balance, dec(a.currency));
    }

    static String cmdTotal(String[] f) {
        if (f.length != 2 || !isCode(f[1])) {
            throw new Fail("SYNTAX");
        }
        if (!st.currencies.containsKey(f[1])) {
            throw new Fail("UNKNOWN");
        }
        BigInteger sum = BigInteger.ZERO;
        for (Account a : st.accounts.values()) {
            if (a.currency.equals(f[1])) {
                sum = sum.add(a.balance);
            }
        }
        return fmt(sum, dec(f[1]));
    }

    static String cmdBegin(String[] f) {
        if (f.length != 1) {
            throw new Fail("SYNTAX");
        }
        snapshots.push(st.copy());
        return "OK";
    }

    static String cmdRollback(String[] f) {
        if (f.length != 1) {
            throw new Fail("SYNTAX");
        }
        if (snapshots.isEmpty()) {
            throw new Fail("UNKNOWN");
        }
        st = snapshots.pop();
        return "OK";
    }

    static String cmdCommit(String[] f) {
        if (f.length != 1) {
            throw new Fail("SYNTAX");
        }
        if (snapshots.isEmpty()) {
            throw new Fail("UNKNOWN");
        }
        snapshots.pop();
        return "OK";
    }
}
