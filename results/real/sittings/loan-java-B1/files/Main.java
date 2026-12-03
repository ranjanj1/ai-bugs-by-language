import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.math.BigDecimal;
import java.math.BigInteger;
import java.math.RoundingMode;
import java.nio.charset.StandardCharsets;
import java.time.LocalDate;
import java.time.Year;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

public class Main {
    static final BigInteger ZERO = BigInteger.ZERO;
    static final BigInteger ONE = BigInteger.ONE;
    static final BigInteger HUNDRED = BigInteger.valueOf(100);
    static final BigInteger ACT_ACT_DEN = BigInteger.valueOf(365L * 366L);

    /** Exact rational number with positive denominator. */
    static final class Q {
        final BigInteger n;
        final BigInteger d;

        Q(BigInteger num, BigInteger den) {
            if (den.signum() < 0) {
                num = num.negate();
                den = den.negate();
            }
            BigInteger g = num.gcd(den);
            if (g.signum() != 0 && !g.equals(ONE)) {
                num = num.divide(g);
                den = den.divide(g);
            }
            this.n = num;
            this.d = den;
        }

        Q add(Q o) {
            return new Q(n.multiply(o.d).add(o.n.multiply(d)), d.multiply(o.d));
        }
    }

    /** Annual rate in percent: value = num / 10^scale. */
    static final class Rate {
        final BigInteger num;
        final int scale;

        Rate(BigInteger num, int scale) {
            this.num = num;
            this.scale = scale;
        }
    }

    static final class Event {
        final LocalDate date;
        final boolean isRate;
        final Rate rate;
        final BigInteger amount;

        Event(LocalDate date, Rate rate) {
            this.date = date;
            this.isRate = true;
            this.rate = rate;
            this.amount = ZERO;
        }

        Event(LocalDate date, BigInteger amount) {
            this.date = date;
            this.isRate = false;
            this.rate = null;
            this.amount = amount;
        }
    }

    static final class Loan {
        String name;
        BigInteger amount;
        LocalDate start;
        Rate rate;
        String basis;
        int term;
        int every = 1;
        boolean eom = false;
        String method = "";
        BigInteger payment = ZERO;
        Set<Integer> skips = new HashSet<>();
        List<Event> events = new ArrayList<>();
        BigInteger fee = ZERO;
        BigInteger roundup = ZERO;
        int stop = -1;
    }

    public static void main(String[] args) throws IOException {
        BufferedReader br = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        StringBuilder out = new StringBuilder();
        Loan cur = null;
        String line;
        while ((line = br.readLine()) != null) {
            String t = line.trim();
            if (t.isEmpty()) {
                continue;
            }
            String[] tok = t.split("\\s+");
            if (cur == null) {
                if (tok[0].equals("LOAN")) {
                    cur = parseLoan(tok);
                }
                continue;
            }
            if (tok[0].equals("END")) {
                runLoan(cur, out);
                cur = null;
                continue;
            }
            parseOption(cur, tok);
        }
        if (cur != null) {
            runLoan(cur, out);
        }
        System.out.print(out);
        System.out.flush();
    }

    // ---------- parsing ----------

    static Loan parseLoan(String[] tok) {
        Loan L = new Loan();
        L.name = tok[1];
        L.amount = cents(tok[2]);
        L.start = LocalDate.parse(tok[3]);
        L.rate = parseRate(tok[4]);
        L.basis = tok[5].toUpperCase();
        return L;
    }

    static void parseOption(Loan L, String[] tok) {
        switch (tok[0]) {
            case "TERM":
                L.term = Integer.parseInt(tok[1]);
                break;
            case "EVERY":
                L.every = Integer.parseInt(tok[1]);
                break;
            case "EOM":
                L.eom = true;
                break;
            case "METHOD":
                L.method = tok[1].toLowerCase();
                if (L.method.equals("level")) {
                    L.payment = cents(tok[2]);
                }
                break;
            case "SKIP":
                for (int k = 1; k < tok.length; k++) {
                    L.skips.add(Integer.parseInt(tok[k]));
                }
                break;
            case "RATE":
                L.events.add(new Event(LocalDate.parse(tok[1]), parseRate(tok[2])));
                break;
            case "EXTRA":
                L.events.add(new Event(LocalDate.parse(tok[1]), cents(tok[2])));
                break;
            case "FEE":
                L.fee = cents(tok[1]);
                break;
            case "ROUNDUP":
                L.roundup = cents(tok[1]);
                break;
            case "STOP":
                L.stop = Integer.parseInt(tok[1]);
                break;
            default:
                break;
        }
    }

    static BigInteger cents(String s) {
        return new BigDecimal(s).movePointRight(2).setScale(0, RoundingMode.HALF_UP).toBigInteger();
    }

    static Rate parseRate(String s) {
        BigDecimal b = new BigDecimal(s);
        if (b.scale() < 0) {
            b = b.setScale(0);
        }
        return new Rate(b.unscaledValue(), b.scale());
    }

    // ---------- arithmetic helpers ----------

    /** Round p/q (q > 0) to nearest integer, halves away from zero. */
    static BigInteger rdiv(BigInteger p, BigInteger q) {
        if (p.signum() >= 0) {
            return p.shiftLeft(1).add(q).divide(q.shiftLeft(1));
        }
        return p.shiftLeft(1).subtract(q).divide(q.shiftLeft(1));
    }

    static BigInteger roundQ(Q q) {
        return rdiv(q.n, q.d);
    }

    /** floor(a / b) for b > 0. */
    static BigInteger floorDiv(BigInteger a, BigInteger b) {
        BigInteger[] qr = a.divideAndRemainder(b);
        BigInteger q = qr[0];
        if (qr[1].signum() < 0) {
            q = q.subtract(ONE);
        }
        return q;
    }

    /** ceil(a / b) for b > 0. */
    static BigInteger ceilDiv(BigInteger a, BigInteger b) {
        return floorDiv(a.negate(), b).negate();
    }

    static String fmt(BigInteger c) {
        boolean neg = c.signum() < 0;
        BigInteger[] qr = c.abs().divideAndRemainder(HUNDRED);
        String frac = qr[1].toString();
        if (frac.length() < 2) {
            frac = "0" + frac;
        }
        String s = qr[0].toString() + "." + frac;
        return neg ? "-" + s : s;
    }

    /** Exact interest (in cents, unrounded) for balance over [a, b). */
    static Q interest(BigInteger bal, Rate r, LocalDate a, LocalDate b, String basis) {
        if (!a.isBefore(b)) {
            return new Q(ZERO, ONE);
        }
        BigInteger fn;
        BigInteger fd;
        if (basis.equals("30/360")) {
            int d1 = a.getDayOfMonth();
            if (d1 == 31) {
                d1 = 30;
            }
            int d2 = b.getDayOfMonth();
            if (d2 == 31 && d1 == 30) {
                d2 = 30;
            }
            long days = 360L * (b.getYear() - a.getYear())
                    + 30L * (b.getMonthValue() - a.getMonthValue())
                    + (d2 - d1);
            fn = BigInteger.valueOf(days);
            fd = BigInteger.valueOf(360);
        } else if (basis.equals("ACT/360")) {
            fn = BigInteger.valueOf(b.toEpochDay() - a.toEpochDay());
            fd = BigInteger.valueOf(360);
        } else if (basis.equals("ACT/365")) {
            fn = BigInteger.valueOf(b.toEpochDay() - a.toEpochDay());
            fd = BigInteger.valueOf(365);
        } else {
            // ACT/ACT: each day counts 1/365, or 1/366 in a leap year.
            long leap = 0;
            long normal = 0;
            for (int y = a.getYear(); y <= b.getYear(); y++) {
                LocalDate ys = LocalDate.of(y, 1, 1);
                LocalDate ye = LocalDate.of(y + 1, 1, 1);
                LocalDate s = a.isAfter(ys) ? a : ys;
                LocalDate e = b.isBefore(ye) ? b : ye;
                if (s.isBefore(e)) {
                    long dd = e.toEpochDay() - s.toEpochDay();
                    if (Year.isLeap(y)) {
                        leap += dd;
                    } else {
                        normal += dd;
                    }
                }
            }
            // leap/366 + normal/365 = (365*leap + 366*normal) / (365*366)
            fn = BigInteger.valueOf(365L * leap + 366L * normal);
            fd = ACT_ACT_DEN;
        }
        // interest in cents = bal(cents) * R/10^s * (fn/fd) / 100
        BigInteger num = bal.multiply(r.num).multiply(fn);
        BigInteger den = BigInteger.TEN.pow(r.scale).multiply(HUNDRED).multiply(fd);
        return new Q(num, den);
    }

    static LocalDate dueDate(Loan L, int i) {
        long months = (long) i * L.every;
        if (L.eom && L.start.getDayOfMonth() == L.start.lengthOfMonth()) {
            LocalDate m = L.start.withDayOfMonth(1).plusMonths(months);
            return m.withDayOfMonth(m.lengthOfMonth());
        }
        return L.start.plusMonths(months);
    }

    // ---------- plan computation ----------

    static void runLoan(Loan L, StringBuilder out) {
        out.append(L.name).append('\n');
        L.events.sort((x, y) -> x.date.compareTo(y.date)); // stable: keeps line order on equal dates

        BigInteger bal = L.amount;
        Rate rate = L.rate;
        LocalDate c = L.start; // start of the current interest accumulation
        int ep = 0;
        BigInteger totInterest = ZERO;
        BigInteger totPaid = ZERO;
        BigInteger totExtra = ZERO;
        LocalDate lastDue = null;

        for (int i = 1; i <= L.term; i++) {
            LocalDate due = dueDate(L, i);

            // Interest over [c, due), split at extras and rate changes inside the period.
            Q acc = new Q(ZERO, ONE);
            while (ep < L.events.size() && L.events.get(ep).date.isBefore(due)) {
                Event e = L.events.get(ep);
                if (e.date.isAfter(c)) {
                    acc = acc.add(interest(bal, rate, c, e.date, L.basis));
                    c = e.date;
                }
                if (e.isRate) {
                    rate = e.rate;
                } else {
                    BigInteger taken = e.amount.min(bal);
                    if (taken.signum() > 0) {
                        bal = bal.subtract(taken);
                        totExtra = totExtra.add(taken);
                    }
                }
                ep++;
            }
            acc = acc.add(interest(bal, rate, c, due, L.basis));
            c = due;
            BigInteger I = roundQ(acc);

            // Plan ends: balance is 0 and no interest is due.
            if (bal.signum() == 0 && I.signum() == 0) {
                break;
            }
            lastDue = due;

            boolean skipped = L.skips.contains(i) && i != L.term;
            if (skipped) {
                bal = bal.add(I);
                totInterest = totInterest.add(I);
                out.append(i).append(' ').append(due).append(' ').append(fmt(I))
                        .append(" SKIPPED ").append(fmt(bal)).append('\n');
                continue;
            }

            BigInteger principal;
            if (i == L.term || i == L.stop) {
                principal = bal;
            } else if (L.method.equals("level")) {
                principal = L.payment.subtract(I);
            } else if (L.method.equals("equal")) {
                principal = rdiv(L.amount, BigInteger.valueOf(L.term));
            } else {
                principal = ZERO; // bullet
            }
            if (principal.compareTo(bal) > 0) {
                principal = bal;
            }

            BigInteger fee = L.fee;
            BigInteger total = I.add(principal).add(fee);
            if (L.roundup.signum() > 0 && i != L.term) {
                BigInteger up = ceilDiv(total, L.roundup).multiply(L.roundup);
                BigInteger diff = up.subtract(total);
                BigInteger room = bal.subtract(principal);
                if (diff.compareTo(room) > 0) {
                    diff = room;
                }
                if (diff.signum() > 0) {
                    principal = principal.add(diff);
                    total = total.add(diff);
                }
            }

            bal = bal.subtract(principal);
            totInterest = totInterest.add(I);
            totPaid = totPaid.add(total);
            out.append(i).append(' ').append(due).append(' ').append(fmt(I)).append(' ')
                    .append(fmt(principal)).append(' ').append(fmt(fee)).append(' ')
                    .append(fmt(total)).append(' ').append(fmt(bal)).append('\n');
        }

        long days = lastDue == null ? 0 : lastDue.toEpochDay() - L.start.toEpochDay();
        out.append("TOTAL ").append(fmt(totInterest)).append(' ')
                .append(fmt(totPaid.add(totExtra))).append(' ').append(days).append('\n');
    }
}
