import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.math.BigDecimal;
import java.math.BigInteger;
import java.math.RoundingMode;
import java.nio.charset.StandardCharsets;
import java.time.LocalDate;
import java.time.Year;
import java.time.YearMonth;
import java.time.temporal.ChronoUnit;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

public class Main {
    static final BigInteger ZERO = BigInteger.ZERO;
    static final BigInteger HUNDRED = BigInteger.valueOf(100);
    static final BigInteger E8 = BigInteger.TEN.pow(8);

    enum Basis { D30360, ACT360, ACT365, ACTACT }

    enum Method { LEVEL, EQUAL, BULLET }

    static final class Event {
        final LocalDate date;
        final boolean isRate;
        final BigInteger value; // rate scaled by 10^6, or amount in cents

        Event(LocalDate date, boolean isRate, BigInteger value) {
            this.date = date;
            this.isRate = isRate;
            this.value = value;
        }
    }

    static final class Loan {
        String name;
        BigInteger amount;   // cents
        LocalDate start;
        BigInteger rate;     // percent scaled by 10^6
        Basis basis;
        int term;
        int every = 1;
        boolean eom = false;
        Method method = Method.BULLET;
        BigInteger methodAmount = ZERO; // cents, for LEVEL
        final Set<Integer> skips = new HashSet<>();
        final List<Event> events = new ArrayList<>();
        BigInteger fee = ZERO;  // cents
        BigInteger roundup = null; // cents, null if absent
        int stop = 0;          // 0 if absent
    }

    /** Running state of a loan while walking through the events. */
    static final class Sim {
        final Basis basis;
        LocalDate cur;
        BigInteger bal;
        BigInteger rate;
        BigInteger acc = ZERO;          // sum of bal * rate * numerator over the current period
        BigInteger extrasTaken = ZERO;

        Sim(Basis basis, LocalDate start, BigInteger bal, BigInteger rate) {
            this.basis = basis;
            this.cur = start;
            this.bal = bal;
            this.rate = rate;
        }

        void advanceTo(LocalDate t) {
            if (t.isAfter(cur)) {
                BigInteger f = BigInteger.valueOf(numF(basis, cur, t));
                acc = acc.add(bal.multiply(rate).multiply(f));
                cur = t;
            }
        }

        void apply(Event e) {
            advanceTo(e.date);
            if (e.isRate) {
                rate = e.value;
            } else {
                BigInteger take = e.value.max(ZERO).min(bal);
                bal = bal.subtract(take);
                extrasTaken = extrasTaken.add(take);
            }
        }
    }

    public static void main(String[] args) throws IOException {
        BufferedReader br = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        List<String> lines = new ArrayList<>();
        String line;
        while ((line = br.readLine()) != null) {
            lines.add(line);
        }
        StringBuilder out = new StringBuilder();
        int idx = 0;
        int sz = lines.size();
        while (idx < sz) {
            String t = lines.get(idx).trim();
            idx++;
            if (t.isEmpty()) {
                continue;
            }
            String[] tok = t.split("\\s+");
            if (!tok[0].equalsIgnoreCase("LOAN")) {
                continue;
            }
            Loan loan = parseLoanHeader(tok);
            while (idx < sz) {
                String s = lines.get(idx).trim();
                idx++;
                if (s.isEmpty()) {
                    continue;
                }
                String[] p = s.split("\\s+");
                String kw = p[0].toUpperCase();
                if (kw.equals("END")) {
                    break;
                }
                parseOption(loan, kw, p);
            }
            out.append(simulate(loan));
        }
        System.out.print(out);
        System.out.flush();
    }

    // ---------- parsing ----------

    static BigInteger cents(String s) {
        return new BigDecimal(s).movePointRight(2).setScale(0, RoundingMode.HALF_UP).toBigInteger();
    }

    static BigInteger rateScaled(String s) {
        return new BigDecimal(s).movePointRight(6).setScale(0, RoundingMode.HALF_UP).toBigInteger();
    }

    static Loan parseLoanHeader(String[] tok) {
        Loan loan = new Loan();
        int len = tok.length;
        switch (tok[len - 1].toUpperCase()) {
            case "30/360" -> loan.basis = Basis.D30360;
            case "ACT/360" -> loan.basis = Basis.ACT360;
            case "ACT/365" -> loan.basis = Basis.ACT365;
            default -> loan.basis = Basis.ACTACT;
        }
        loan.rate = rateScaled(tok[len - 2]);
        loan.start = LocalDate.parse(tok[len - 3]);
        loan.amount = cents(tok[len - 4]);
        StringBuilder name = new StringBuilder();
        for (int j = 1; j <= len - 5; j++) {
            if (j > 1) {
                name.append(' ');
            }
            name.append(tok[j]);
        }
        loan.name = name.toString();
        return loan;
    }

    static void parseOption(Loan loan, String kw, String[] p) {
        switch (kw) {
            case "TERM" -> loan.term = Integer.parseInt(p[1]);
            case "EVERY" -> loan.every = Integer.parseInt(p[1]);
            case "EOM" -> loan.eom = true;
            case "METHOD" -> {
                String m = p[1].toUpperCase();
                if (m.equals("LEVEL")) {
                    loan.method = Method.LEVEL;
                    loan.methodAmount = cents(p[2]);
                } else if (m.equals("EQUAL")) {
                    loan.method = Method.EQUAL;
                } else {
                    loan.method = Method.BULLET;
                }
            }
            case "SKIP" -> {
                for (int j = 1; j < p.length; j++) {
                    loan.skips.add(Integer.parseInt(p[j]));
                }
            }
            case "RATE" -> loan.events.add(new Event(LocalDate.parse(p[1]), true, rateScaled(p[2])));
            case "EXTRA" -> loan.events.add(new Event(LocalDate.parse(p[1]), false, cents(p[2])));
            case "FEE" -> loan.fee = cents(p[1]);
            case "ROUNDUP" -> loan.roundup = cents(p[1]);
            case "STOP" -> loan.stop = Integer.parseInt(p[1]);
            default -> {
            }
        }
    }

    // ---------- calendar and day counting ----------

    static LocalDate dueDate(Loan loan, int i) {
        YearMonth ym = YearMonth.from(loan.start).plusMonths((long) i * loan.every);
        int len = ym.lengthOfMonth();
        boolean startIsEom = loan.start.getDayOfMonth() == loan.start.lengthOfMonth();
        int day = (loan.eom && startIsEom) ? len : Math.min(loan.start.getDayOfMonth(), len);
        return ym.atDay(day);
    }

    static long days360(LocalDate a, LocalDate b) {
        int d1 = a.getDayOfMonth();
        if (d1 == 31) {
            d1 = 30;
        }
        int d2 = b.getDayOfMonth();
        if (d2 == 31 && d1 == 30) {
            d2 = 30;
        }
        return 360L * (b.getYear() - a.getYear())
                + 30L * (b.getMonthValue() - a.getMonthValue())
                + (d2 - d1);
    }

    /** Returns 366*(days in non-leap years) + 365*(days in leap years); denominator 365*366. */
    static long actActNum(LocalDate a, LocalDate b) {
        long nonLeap = 0;
        long leap = 0;
        for (int y = a.getYear(); y <= b.getYear(); y++) {
            LocalDate ys = LocalDate.of(y, 1, 1);
            LocalDate ye = LocalDate.of(y + 1, 1, 1);
            LocalDate s = a.isAfter(ys) ? a : ys;
            LocalDate e = b.isBefore(ye) ? b : ye;
            if (s.isBefore(e)) {
                long d = e.toEpochDay() - s.toEpochDay();
                if (Year.isLeap(y)) {
                    leap += d;
                } else {
                    nonLeap += d;
                }
            }
        }
        return 366L * nonLeap + 365L * leap;
    }

    static long numF(Basis b, LocalDate a, LocalDate c) {
        return switch (b) {
            case D30360 -> days360(a, c);
            case ACT360, ACT365 -> c.toEpochDay() - a.toEpochDay();
            case ACTACT -> actActNum(a, c);
        };
    }

    static long denom(Basis b) {
        return switch (b) {
            case D30360, ACT360 -> 360L;
            case ACT365 -> 365L;
            case ACTACT -> 365L * 366L;
        };
    }

    // ---------- arithmetic helpers ----------

    /** Rounds n/d (d > 0) to an integer, halves away from zero. */
    static BigInteger roundDiv(BigInteger n, BigInteger d) {
        int s = n.signum();
        BigInteger q = n.abs().shiftLeft(1).add(d).divide(d.shiftLeft(1));
        return s < 0 ? q.negate() : q;
    }

    static BigInteger ceilMultiple(BigInteger a, BigInteger m) {
        BigInteger[] qr = a.divideAndRemainder(m);
        BigInteger q = qr[0];
        if (qr[1].signum() > 0) {
            q = q.add(BigInteger.ONE);
        }
        return q.multiply(m);
    }

    static String fmt(BigInteger c) {
        boolean neg = c.signum() < 0;
        BigInteger[] qr = c.abs().divideAndRemainder(HUNDRED);
        String frac = qr[1].toString();
        if (frac.length() < 2) {
            frac = "0" + frac;
        }
        return (neg ? "-" : "") + qr[0] + "." + frac;
    }

    // ---------- simulation ----------

    static String simulate(Loan loan) {
        StringBuilder sb = new StringBuilder();
        sb.append(loan.name).append('\n');

        BigInteger scaleDen = E8.multiply(BigInteger.valueOf(denom(loan.basis)));
        List<Event> evs = new ArrayList<>(loan.events);
        evs.sort(Comparator.comparing((Event e) -> e.date)); // stable: line order kept within a date
        int ne = evs.size();

        Sim sim = new Sim(loan.basis, loan.start, loan.amount, loan.rate);
        int ptr = 0;
        while (ptr < ne && !evs.get(ptr).date.isAfter(loan.start)) {
            sim.apply(evs.get(ptr++));
        }

        BigInteger sched = (loan.method == Method.EQUAL && loan.term > 0)
                ? roundDiv(loan.amount, BigInteger.valueOf(loan.term))
                : ZERO;
        BigInteger sumInterest = ZERO;
        BigInteger sumTotal = ZERO;
        LocalDate lastHappened = null;

        for (int i = 1; i <= loan.term; i++) {
            LocalDate d = dueDate(loan, i);
            // events strictly before the due date take effect in the middle of the period
            while (ptr < ne && evs.get(ptr).date.isBefore(d)) {
                sim.apply(evs.get(ptr++));
            }
            sim.advanceTo(d);
            BigInteger interest = roundDiv(sim.acc, scaleDen);
            sim.acc = ZERO;

            if (sim.bal.signum() == 0 && interest.signum() == 0) {
                break; // plan ended
            }
            sumInterest = sumInterest.add(interest);
            boolean isLast = (i == loan.term);

            if (!isLast && loan.skips.contains(i)) {
                sim.bal = sim.bal.add(interest);
                sb.append(i).append(' ').append(d).append(' ').append(fmt(interest))
                        .append(" SKIPPED ").append(fmt(sim.bal)).append('\n');
            } else {
                boolean stopNow = loan.stop > 0 && i >= loan.stop;
                boolean full = isLast || stopNow;
                BigInteger bal = sim.bal;

                BigInteger principal;
                if (full) {
                    principal = bal;
                } else if (loan.method == Method.LEVEL) {
                    principal = loan.methodAmount.subtract(interest).min(bal);
                } else if (loan.method == Method.EQUAL) {
                    principal = sched.min(bal);
                } else {
                    principal = ZERO;
                }

                BigInteger extra = ZERO;
                if (!full && loan.roundup != null && loan.roundup.signum() > 0) {
                    BigInteger pre = interest.add(principal).add(loan.fee);
                    BigInteger diff = ceilMultiple(pre, loan.roundup).subtract(pre);
                    extra = diff.min(bal.subtract(principal)).max(ZERO);
                }

                BigInteger princ = principal.add(extra);
                BigInteger total = interest.add(princ).add(loan.fee);
                sim.bal = bal.subtract(princ);
                sumTotal = sumTotal.add(total);

                sb.append(i).append(' ').append(d).append(' ').append(fmt(interest)).append(' ')
                        .append(fmt(princ)).append(' ').append(fmt(loan.fee)).append(' ')
                        .append(fmt(total)).append(' ').append(fmt(sim.bal)).append('\n');
            }

            lastHappened = d;
            // extras on the due date are taken after the payment of that day
            while (ptr < ne && !evs.get(ptr).date.isAfter(d)) {
                sim.apply(evs.get(ptr++));
            }
        }

        long days = (lastHappened == null) ? 0L : ChronoUnit.DAYS.between(loan.start, lastHappened);
        sb.append("TOTAL ").append(fmt(sumInterest)).append(' ')
                .append(fmt(sumTotal.add(sim.extrasTaken))).append(' ')
                .append(days).append('\n');
        return sb.toString();
    }
}
