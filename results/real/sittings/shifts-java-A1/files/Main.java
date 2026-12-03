import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.math.BigDecimal;
import java.math.RoundingMode;
import java.nio.charset.StandardCharsets;
import java.time.LocalDate;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

public class Main {
    static final long DAY = 1440L;
    static final Set<Long> HOLIDAYS = new HashSet<>();

    static final class Rate {
        final long from;   // Long.MIN_VALUE when there is no FROM
        final long cents;
        final int idx;

        Rate(long from, long cents, int idx) {
            this.from = from;
            this.cents = cents;
            this.idx = idx;
        }
    }

    static final class RawShift {
        final long day;
        final int t1;
        final int t2;
        long brk;
        final List<int[]> ranges = new ArrayList<>();

        RawShift(long day, int t1, int t2) {
            this.day = day;
            this.t1 = t1;
            this.t2 = t2;
        }
    }

    static final class Person {
        final String name;
        boolean ordered;
        final List<RawShift> raw = new ArrayList<>();
        final List<Rate> rates = new ArrayList<>();

        Person(String name) {
            this.name = name;
        }
    }

    static final class Shift {
        long s;
        long e;
        long brk;
        final List<long[]> ranges = new ArrayList<>(); // absolute [lo, hi) in minutes
    }

    static final class Acc {
        long minutes;
        long regular;
        long night;
        long sunday;
        long holiday;
        long overtime;
        long n; // sum of rate_cents * (100 + pct) over all minutes
    }

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        Map<String, Person> persons = new HashMap<>();
        List<Person> order = new ArrayList<>();
        long round = 1;
        int rateIdx = 0;
        String line;
        while ((line = in.readLine()) != null) {
            String t = line.trim();
            if (t.isEmpty()) {
                continue;
            }
            String[] tok = t.split("\\s+");
            switch (tok[0]) {
                case "RATE": {
                    Person p = persons.computeIfAbsent(tok[1], Person::new);
                    long cents = parseCents(tok[2]);
                    long from = Long.MIN_VALUE;
                    if (tok.length >= 5 && tok[3].equalsIgnoreCase("FROM")) {
                        from = LocalDate.parse(tok[4]).toEpochDay();
                    }
                    p.rates.add(new Rate(from, cents, rateIdx++));
                    break;
                }
                case "HOLIDAY": {
                    HOLIDAYS.add(LocalDate.parse(tok[1]).toEpochDay());
                    break;
                }
                case "ROUND": {
                    round = Long.parseLong(tok[1]);
                    if (round <= 0) {
                        round = 1;
                    }
                    break;
                }
                case "SHIFT": {
                    Person p = persons.computeIfAbsent(tok[1], Person::new);
                    if (!p.ordered) {
                        p.ordered = true;
                        order.add(p);
                    }
                    RawShift r = new RawShift(LocalDate.parse(tok[2]).toEpochDay(), hm(tok[3]), hm(tok[4]));
                    int i = 5;
                    while (i < tok.length) {
                        if (tok[i].equals("BREAK") && i + 1 < tok.length) {
                            r.brk += Long.parseLong(tok[i + 1]);
                            i += 2;
                        } else if (tok[i].equals("BREAKS") && i + 1 < tok.length) {
                            String[] ab = tok[i + 1].split("-");
                            r.ranges.add(new int[] {hm(ab[0]), hm(ab[1])});
                            i += 2;
                        } else {
                            i++;
                        }
                    }
                    p.raw.add(r);
                    break;
                }
                default:
                    break;
            }
        }

        StringBuilder out = new StringBuilder();
        long totMin = 0;
        long totCents = 0;
        for (Person p : order) {
            Acc acc = computePerson(p, round);
            long cents = (2 * acc.n + 6000) / 12000; // round half up: N / 6000 cents
            totMin += acc.minutes;
            totCents += cents;
            out.append(p.name).append(' ')
               .append(acc.minutes).append(' ')
               .append(acc.regular).append(' ')
               .append(acc.night).append(' ')
               .append(acc.sunday).append(' ')
               .append(acc.holiday).append(' ')
               .append(acc.overtime).append(' ')
               .append(money(cents)).append('\n');
        }
        out.append("TOTAL ").append(totMin).append(' ').append(money(totCents)).append('\n');
        System.out.print(out);
        System.out.flush();
    }

    static int hm(String t) {
        int c = t.indexOf(':');
        return Integer.parseInt(t.substring(0, c)) * 60 + Integer.parseInt(t.substring(c + 1));
    }

    static long parseCents(String s) {
        return new BigDecimal(s).movePointRight(2).setScale(0, RoundingMode.HALF_UP).longValue();
    }

    // Monday = 0 ... Sunday = 6. 1970-01-01 (day 0) was a Thursday (3).
    static boolean isSunday(long day) {
        return Math.floorMod(day + 3, 7L) == 6L;
    }

    // Night supplement in percent for a minute with time of day tod on day 'day'
    // of a joined shift starting at shiftStart (absolute minutes).
    static int nightPct(int tod, long shiftStart, long day) {
        if (tod >= 1380 || tod < 360) {
            return (tod < 240 && shiftStart < day * DAY) ? 40 : 25;
        }
        return 0;
    }

    static long rateFor(Person p, long day) {
        Rate best = null;
        for (Rate r : p.rates) {
            if (r.from > day) {
                continue;
            }
            if (best == null || r.from > best.from || (r.from == best.from && r.idx > best.idx)) {
                best = r;
            }
        }
        return best == null ? 0L : best.cents;
    }

    static String money(long c) {
        long whole = c / 100;
        long frac = c % 100;
        return whole + "." + (frac < 10 ? "0" : "") + frac;
    }

    static Acc computePerson(Person p, long round) {
        // Build shifts with rounded absolute start/end and break ranges.
        List<Shift> valid = new ArrayList<>();
        for (RawShift r : p.raw) {
            long base = r.day * DAY;
            long s = base + r.t1;
            long e = base + r.t2;
            if (r.t2 <= r.t1) {
                e += DAY;
            }
            s = -Math.floorDiv(-s, round) * round; // start rounded up
            e = Math.floorDiv(e, round) * round;   // end rounded down
            if (e <= s) {
                continue; // no time
            }
            Shift sh = new Shift();
            sh.s = s;
            sh.e = e;
            sh.brk = r.brk;
            long d0 = Math.floorDiv(s, DAY);
            for (int[] rg : r.ranges) {
                long a = rg[0];
                long b = rg[1];
                if (b <= a) {
                    b += DAY;
                }
                for (long k = 0; k < 2; k++) {
                    long off = (d0 + k) * DAY;
                    sh.ranges.add(new long[] {off + a, off + b});
                }
            }
            valid.add(sh);
        }
        valid.sort((x, y) -> Long.compare(x.s, y.s));

        // Join overlapping or touching shifts.
        List<List<Shift>> groups = new ArrayList<>();
        List<Shift> cur = null;
        long curEnd = 0;
        for (Shift sh : valid) {
            if (cur == null || sh.s > curEnd) {
                cur = new ArrayList<>();
                groups.add(cur);
                curEnd = sh.e;
            } else if (sh.e > curEnd) {
                curEnd = sh.e;
            }
            cur.add(sh);
        }

        Acc acc = new Acc();
        long weekKey = Long.MIN_VALUE;
        long weekCount = 0;

        for (List<Shift> g : groups) {
            long S = g.get(0).s;
            long E = Long.MIN_VALUE;
            long B = 0;
            for (Shift sh : g) {
                if (sh.e > E) {
                    E = sh.e;
                }
                B += sh.brk;
            }
            int len = (int) (E - S);

            // Break ranges (union) as coverage counts over the joined shift.
            int[] diff = new int[len + 1];
            for (Shift sh : g) {
                for (long[] rg : sh.ranges) {
                    long lo = Math.max(rg[0], S);
                    long hi = Math.min(rg[1], E);
                    if (lo < hi) {
                        diff[(int) (lo - S)]++;
                        diff[(int) (hi - S)]--;
                    }
                }
            }

            boolean[] worked = new boolean[len];
            int[] supp = new int[len];
            int[] cnt = new int[256];
            long n0 = 0;
            int cover = 0;
            long cd = Long.MIN_VALUE;
            boolean hol = false;
            boolean sun = false;
            for (int i = 0; i < len; i++) {
                cover += diff[i];
                if (cover != 0) {
                    continue;
                }
                worked[i] = true;
                n0++;
                long m = S + i;
                long d = Math.floorDiv(m, DAY);
                if (d != cd) {
                    cd = d;
                    hol = HOLIDAYS.contains(d);
                    sun = isSunday(d);
                }
                int tod = (int) Math.floorMod(m, DAY);
                int base = hol ? 125 : (sun ? 50 : 0);
                supp[i] = base + nightPct(tod, S, d);
                cnt[supp[i]]++;
            }

            // Rule 1 and rule 4: number of minutes removed by BREAK minutes and rule 4.
            long k1 = Math.min(B, n0);
            long w1 = n0 - k1;
            long b1 = len - w1;
            long k2 = 0;
            if (w1 > 540 && b1 < 45) {
                long x = Math.min(45 - b1, w1 - 540);
                if (x < 30 - b1) {
                    x = 30 - b1;
                }
                x = Math.min(x, w1 - 360);
                k2 = Math.max(0, x);
            } else if (w1 > 360 && w1 <= 540 && b1 < 30) {
                k2 = Math.max(0, Math.min(30 - b1, w1 - 360));
            }

            // Remove the lowest-supplement minutes, among equals the latest ones.
            long rem = k1 + k2;
            for (int v = 0; v < 256 && rem > 0; v++) {
                if (cnt[v] == 0) {
                    continue;
                }
                if (cnt[v] <= rem) {
                    for (int i = 0; i < len; i++) {
                        if (worked[i] && supp[i] == v) {
                            worked[i] = false;
                        }
                    }
                    rem -= cnt[v];
                } else {
                    for (int i = len - 1; i >= 0 && rem > 0; i--) {
                        if (worked[i] && supp[i] == v) {
                            worked[i] = false;
                            rem--;
                        }
                    }
                }
            }

            // Pay, supplements, overtime, per worked minute in time order.
            int shiftIdx = 0;
            cd = Long.MIN_VALUE;
            long rateC = 0;
            for (int i = 0; i < len; i++) {
                if (!worked[i]) {
                    continue;
                }
                long m = S + i;
                long d = Math.floorDiv(m, DAY);
                if (d != cd) {
                    cd = d;
                    rateC = rateFor(p, d);
                    hol = HOLIDAYS.contains(d);
                    sun = isSunday(d);
                }
                int tod = (int) Math.floorMod(m, DAY);

                long wk = Math.floorDiv(d + 3, 7L);
                if (wk != weekKey) {
                    weekKey = wk;
                    weekCount = 0;
                }

                int sot = shiftIdx >= 600 ? 50 : (shiftIdx >= 480 ? 25 : 0);
                int wot = (sot == 0 && weekCount >= 2400) ? 25 : 0;
                shiftIdx++;
                weekCount++;
                int ot = sot > 0 ? sot : wot;

                int base = hol ? 125 : (sun ? 50 : 0);
                boolean night = tod >= 1380 || tod < 360;
                int np = nightPct(tod, S, d);
                int pct = base + np + ot;

                acc.n += rateC * (100 + pct);
                acc.minutes++;
                if (base == 0 && np == 0 && ot == 0) {
                    acc.regular++;
                }
                if (night) {
                    acc.night++;
                }
                if (base == 50) {
                    acc.sunday++;
                }
                if (hol) {
                    acc.holiday++;
                }
                if (ot > 0) {
                    acc.overtime++;
                }
            }
        }
        return acc;
    }
}
