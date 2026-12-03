import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.math.BigDecimal;
import java.math.BigInteger;
import java.math.RoundingMode;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.Arrays;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

public class Main {

    static final class Account {
        final String cur;
        final int dec;
        final BigDecimal limit;
        BigDecimal balance;

        Account(String cur, int dec, BigDecimal limit, BigDecimal balance) {
            this.cur = cur;
            this.dec = dec;
            this.limit = limit;
            this.balance = balance;
        }

        Account copy() {
            return new Account(cur, dec, limit, balance);
        }
    }

    static final class State {
        final Map<String, Integer> currencies;
        final Map<String, Account> accounts;
        final Map<String, BigDecimal> rates;

        State(Map<String, Integer> currencies, Map<String, Account> accounts, Map<String, BigDecimal> rates) {
            this.currencies = currencies;
            this.accounts = accounts;
            this.rates = rates;
        }

        State copy() {
            Map<String, Account> acc = new HashMap<>();
            for (Map.Entry<String, Account> e : accounts.entrySet()) {
                acc.put(e.getKey(), e.getValue().copy());
            }
            return new State(new HashMap<>(currencies), acc, new HashMap<>(rates));
        }
    }

    static State st = new State(new HashMap<>(), new HashMap<>(), new HashMap<>());
    static final ArrayDeque<State> saved = new ArrayDeque<>();

    static final Pattern NAME_RE = Pattern.compile("[A-Za-z0-9]{1,12}");
    static final Pattern CODE_RE = Pattern.compile("[A-Z]{3}");
    static final Pattern DIGIT_RE = Pattern.compile("[0-8]");
    static final Pattern AMOUNT_RE = Pattern.compile("[0-9]+(\\.[0-9]+)?");
    static final Pattern PERCENT_RE = Pattern.compile("-?[0-9]+(\\.[0-9]+)?");
    static final Pattern PAIR_RE = Pattern.compile("([A-Za-z0-9]{1,12}):([0-9]{1,12})");

    static boolean is(Pattern p, String s) {
        return p.matcher(s).matches();
    }

    static int decimalsWritten(String s) {
        int i = s.indexOf('.');
        return i < 0 ? 0 : s.length() - i - 1;
    }

    static boolean isAmountForm(String s) {
        return is(AMOUNT_RE, s);
    }

    static boolean isRateForm(String s) {
        return is(AMOUNT_RE, s) && decimalsWritten(s) <= 20 && new BigDecimal(s).signum() > 0;
    }

    static boolean isPercentForm(String s) {
        return is(PERCENT_RE, s) && decimalsWritten(s) <= 10;
    }

    // True if the value has no more decimals than dec once trailing zeros are dropped.
    static boolean validFor(BigDecimal v, int dec) {
        return v.stripTrailingZeros().scale() <= dec;
    }

    static String rateKey(String from, String to) {
        return from + "/" + to;
    }

    static String process(String line) {
        String[] f = line.split(" ", -1);
        switch (f[0]) {
            case "CUR": return cmdCur(f);
            case "ACC": return cmdAcc(f);
            case "RATE": return cmdRate(f);
            case "DEP": return cmdDep(f, true);
            case "WD": return cmdDep(f, false);
            case "XFER": return cmdXfer(f);
            case "SPLIT": return cmdSplit(f);
            case "INT": return cmdInt(f);
            case "BAL": return cmdBal(f);
            case "TOTAL": return cmdTotal(f);
            case "BEGIN": return cmdBegin(f);
            case "ROLLBACK": return cmdRollback(f);
            case "COMMIT": return cmdCommit(f);
            default: return "ERR SYNTAX";
        }
    }

    static String cmdCur(String[] f) {
        if (f.length != 3 || !is(CODE_RE, f[1]) || !is(DIGIT_RE, f[2])) return "ERR SYNTAX";
        if (st.currencies.containsKey(f[1])) return "ERR EXISTS";
        st.currencies.put(f[1], Integer.parseInt(f[2]));
        return "OK";
    }

    static String cmdAcc(String[] f) {
        if (f.length != 3 && f.length != 4) return "ERR SYNTAX";
        if (!is(NAME_RE, f[1]) || !is(CODE_RE, f[2])) return "ERR SYNTAX";
        if (f.length == 4 && !isAmountForm(f[3])) return "ERR SYNTAX";
        if (st.accounts.containsKey(f[1])) return "ERR EXISTS";
        Integer decObj = st.currencies.get(f[2]);
        if (decObj == null) return "ERR UNKNOWN";
        int dec = decObj;
        BigDecimal limit = BigDecimal.ZERO.setScale(dec);
        if (f.length == 4) {
            BigDecimal v = new BigDecimal(f[3]);
            if (!validFor(v, dec)) return "ERR AMOUNT";
            limit = v.setScale(dec, RoundingMode.HALF_EVEN);
        }
        st.accounts.put(f[1], new Account(f[2], dec, limit, BigDecimal.ZERO.setScale(dec)));
        return "OK";
    }

    static String cmdRate(String[] f) {
        if (f.length != 4 || !is(CODE_RE, f[1]) || !is(CODE_RE, f[2]) || !isRateForm(f[3])) return "ERR SYNTAX";
        if (!st.currencies.containsKey(f[1]) || !st.currencies.containsKey(f[2])) return "ERR UNKNOWN";
        st.rates.put(rateKey(f[1], f[2]), new BigDecimal(f[3]));
        return "OK";
    }

    static String cmdDep(String[] f, boolean deposit) {
        if (f.length != 3 || !is(NAME_RE, f[1]) || !isAmountForm(f[2])) return "ERR SYNTAX";
        Account a = st.accounts.get(f[1]);
        if (a == null) return "ERR UNKNOWN";
        BigDecimal v = new BigDecimal(f[2]);
        if (!validFor(v, a.dec) || v.signum() == 0) return "ERR AMOUNT";
        BigDecimal amt = v.setScale(a.dec, RoundingMode.HALF_EVEN);
        if (deposit) {
            a.balance = a.balance.add(amt);
        } else {
            BigDecimal nb = a.balance.subtract(amt);
            if (nb.compareTo(a.limit.negate()) < 0) return "ERR FUNDS";
            a.balance = nb;
        }
        return "OK";
    }

    static String cmdXfer(String[] f) {
        if (f.length != 4 || !is(NAME_RE, f[1]) || !is(NAME_RE, f[2]) || !isAmountForm(f[3])) return "ERR SYNTAX";
        Account a = st.accounts.get(f[1]);
        Account b = st.accounts.get(f[2]);
        if (a == null || b == null) return "ERR UNKNOWN";
        boolean same = a.cur.equals(b.cur);
        BigDecimal rateAB = null;
        BigDecimal rateBA = null;
        if (!same) {
            rateAB = st.rates.get(rateKey(a.cur, b.cur));
            if (rateAB == null) {
                rateBA = st.rates.get(rateKey(b.cur, a.cur));
                if (rateBA == null) return "ERR NORATE";
            }
        }
        BigDecimal v = new BigDecimal(f[3]);
        if (!validFor(v, a.dec) || v.signum() == 0) return "ERR AMOUNT";
        BigDecimal amt = v.setScale(a.dec, RoundingMode.HALF_EVEN);
        BigDecimal nb = a.balance.subtract(amt);
        if (nb.compareTo(a.limit.negate()) < 0) return "ERR FUNDS";
        BigDecimal credit;
        if (same) {
            credit = amt;
        } else if (rateAB != null) {
            credit = amt.multiply(rateAB).setScale(b.dec, RoundingMode.HALF_EVEN);
        } else {
            credit = amt.divide(rateBA, b.dec, RoundingMode.HALF_EVEN);
        }
        a.balance = nb;
        b.balance = b.balance.add(credit);
        return "OK";
    }

    static String cmdSplit(String[] f) {
        if (f.length < 4 || !is(NAME_RE, f[1]) || !isAmountForm(f[2])) return "ERR SYNTAX";
        int k = f.length - 3;
        String[] names = new String[k];
        BigInteger[] weights = new BigInteger[k];
        for (int i = 0; i < k; i++) {
            Matcher mt = PAIR_RE.matcher(f[i + 3]);
            if (!mt.matches()) return "ERR SYNTAX";
            names[i] = mt.group(1);
            weights[i] = new BigInteger(mt.group(2));
        }
        Account a = st.accounts.get(f[1]);
        if (a == null) return "ERR UNKNOWN";
        for (String n : names) {
            if (!st.accounts.containsKey(n)) return "ERR UNKNOWN";
        }
        for (String n : names) {
            if (!st.accounts.get(n).cur.equals(a.cur)) return "ERR CURRENCY";
        }
        BigDecimal v = new BigDecimal(f[2]);
        if (!validFor(v, a.dec) || v.signum() == 0) return "ERR AMOUNT";
        BigInteger total = BigInteger.ZERO;
        for (BigInteger w : weights) total = total.add(w);
        if (total.signum() == 0) return "ERR WEIGHT";
        BigDecimal amt = v.setScale(a.dec, RoundingMode.HALF_EVEN);
        BigDecimal nb = a.balance.subtract(amt);
        if (nb.compareTo(a.limit.negate()) < 0) return "ERR FUNDS";

        // Combine weights per distinct account, in order of first listing.
        LinkedHashMap<String, BigInteger> agg = new LinkedHashMap<>();
        for (int i = 0; i < k; i++) {
            agg.merge(names[i], weights[i], BigInteger::add);
        }
        int m = agg.size();
        String[] keys = new String[m];
        BigInteger[] ws = new BigInteger[m];
        int idx = 0;
        for (Map.Entry<String, BigInteger> e : agg.entrySet()) {
            keys[idx] = e.getKey();
            ws[idx] = e.getValue();
            idx++;
        }

        BigInteger units = amt.unscaledValue();
        BigInteger[] q = new BigInteger[m];
        BigInteger[] r = new BigInteger[m];
        BigInteger sumQ = BigInteger.ZERO;
        for (int j = 0; j < m; j++) {
            BigInteger[] qr = units.multiply(ws[j]).divideAndRemainder(total);
            q[j] = qr[0];
            r[j] = qr[1];
            sumQ = sumQ.add(qr[0]);
        }
        int left = units.subtract(sumQ).intValueExact();
        Integer[] order = new Integer[m];
        for (int j = 0; j < m; j++) order[j] = j;
        Arrays.sort(order, (x, y) -> {
            int c = r[y].compareTo(r[x]);
            return c != 0 ? c : Integer.compare(x, y);
        });
        for (int t = 0; t < left; t++) {
            int target = order[t];
            q[target] = q[target].add(BigInteger.ONE);
        }

        a.balance = nb;
        for (int j = 0; j < m; j++) {
            Account acc = st.accounts.get(keys[j]);
            acc.balance = acc.balance.add(new BigDecimal(q[j], a.dec));
        }
        return "OK";
    }

    static String cmdInt(String[] f) {
        if (f.length != 3 || !is(NAME_RE, f[1]) || !isPercentForm(f[2])) return "ERR SYNTAX";
        Account a = st.accounts.get(f[1]);
        if (a == null) return "ERR UNKNOWN";
        BigDecimal p = new BigDecimal(f[2]);
        BigDecimal interest = a.balance.multiply(p).movePointLeft(2).setScale(a.dec, RoundingMode.HALF_EVEN);
        a.balance = a.balance.add(interest);
        return "OK";
    }

    static String cmdBal(String[] f) {
        if (f.length != 2 || !is(NAME_RE, f[1])) return "ERR SYNTAX";
        Account a = st.accounts.get(f[1]);
        if (a == null) return "ERR UNKNOWN";
        return a.balance.setScale(a.dec, RoundingMode.HALF_EVEN).toPlainString();
    }

    static String cmdTotal(String[] f) {
        if (f.length != 2 || !is(CODE_RE, f[1])) return "ERR SYNTAX";
        Integer decObj = st.currencies.get(f[1]);
        if (decObj == null) return "ERR UNKNOWN";
        int dec = decObj;
        BigDecimal sum = BigDecimal.ZERO.setScale(dec);
        for (Account a : st.accounts.values()) {
            if (a.cur.equals(f[1])) sum = sum.add(a.balance);
        }
        return sum.setScale(dec, RoundingMode.HALF_EVEN).toPlainString();
    }

    static String cmdBegin(String[] f) {
        if (f.length != 1) return "ERR SYNTAX";
        saved.push(st.copy());
        return "OK";
    }

    static String cmdRollback(String[] f) {
        if (f.length != 1) return "ERR SYNTAX";
        if (saved.isEmpty()) return "ERR UNKNOWN";
        st = saved.pop();
        return "OK";
    }

    static String cmdCommit(String[] f) {
        if (f.length != 1) return "ERR SYNTAX";
        if (saved.isEmpty()) return "ERR UNKNOWN";
        saved.pop();
        return "OK";
    }

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        StringBuilder out = new StringBuilder();
        String line;
        while ((line = in.readLine()) != null) {
            if (line.endsWith("\r")) line = line.substring(0, line.length() - 1);
            if (line.isEmpty()) continue;
            out.append(process(line)).append('\n');
        }
        System.out.print(out);
        System.out.flush();
    }
}
