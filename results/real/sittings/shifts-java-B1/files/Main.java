import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.math.BigDecimal;
import java.math.RoundingMode;
import java.nio.charset.StandardCharsets;
import java.time.LocalDate;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

public class Main {

    static final long DAY = 1440L;
    static int roundN = 0;
    static final Set<Long> HOLIDAYS = new HashSet<>();

    static final class Rate {
        final long eff;   // epoch day, Long.MIN_VALUE when no FROM
        final long cents;
        final int idx;
        Rate(long eff, long cents, int idx) { this.eff = eff; this.cents = cents; this.idx = idx; }
    }

    static final class RawShift {
        long sd;          // start date as epoch day
        int s, e;         // start and end time of day (e already moved past s)
        long bm;          // sum of BREAK minutes
        List<int[]> ranges = new ArrayList<>();  // {bs, be} with be already > bs (or +1440)
    }

    static final class Person {
        final String name;
        boolean ordered;
        final List<Rate> rates = new ArrayList<>();
        final List<RawShift> shifts = new ArrayList<>();
        Person(String name) { this.name = name; }
    }

    static final class Iv {
        long a, b, sd, bm;
        List<int[]> ranges;
    }

    static final class Acc {
        final Person p;
        long cachedDay = Long.MIN_VALUE;
        boolean hol, sun;
        long rate, weekStart;
        long curWeek = Long.MIN_VALUE;
        long wcnt;
        long minutes, regular, night, sunday, holiday, overtime, S;

        Acc(Person p) { this.p = p; }

        void loadDay(long day) {
            if (day == cachedDay) return;
            cachedDay = day;
            hol = HOLIDAYS.contains(day);
            int mi = (int) Math.floorMod(day + 3, 7L);   // Monday = 0, 1970-01-01 was Thursday
            sun = (mi == 6);
            weekStart = day - mi;
            long best = 0;
            long bestEff = Long.MIN_VALUE;
            boolean found = false;
            for (Rate r : p.rates) {
                if (r.eff <= day && (!found || r.eff >= bestEff)) {
                    found = true;
                    bestEff = r.eff;
                    best = r.cents;
                }
            }
            rate = best;
        }
    }

    static long epochDay(String s) {
        return LocalDate.parse(s).toEpochDay();
    }

    static int parseTime(String s) {
        int c = s.indexOf(':');
        return Integer.parseInt(s.substring(0, c)) * 60 + Integer.parseInt(s.substring(c + 1));
    }

    static long parseCents(String s) {
        return new BigDecimal(s).multiply(BigDecimal.valueOf(100))
                .setScale(0, RoundingMode.HALF_UP).longValueExact();
    }

    /** Supplement from the night rule (percent) for a minute with the given minute-of-day. */
    static int nightPct(int mod, long groupStart, long day) {
        if (mod >= 1380) return 25;                                   // 23:00 - 24:00
        if (mod < 240) return groupStart < day * DAY ? 40 : 25;       // 00:00 - 04:00
        if (mod < 360) return 25;                                     // 04:00 - 06:00
        return 0;
    }

    static void processGroup(Acc acc, long ga, long gb, List<Iv> shifts) {
        int len = (int) (gb - ga);
        boolean[] worked = new boolean[len];
        Arrays.fill(worked, true);

        // Break ranges (unpaid), clipped to each own shift; overlapping ranges count once.
        int[] diff = new int[len + 1];
        long kBreak = 0;
        for (Iv v : shifts) {
            kBreak += v.bm;
            for (int[] r : v.ranges) {
                for (int off = 0; off <= 1; off++) {
                    long base = v.sd * DAY + off * DAY;
                    long lo = Math.max(base + r[0], v.a);
                    long hi = Math.min(base + r[1], v.b);
                    if (lo < hi) {
                        diff[(int) (lo - ga)]++;
                        diff[(int) (hi - ga)]--;
                    }
                }
            }
        }
        int run = 0;
        for (int i = 0; i < len; i++) {
            run += diff[i];
            if (run > 0) worked[i] = false;
        }

        // Rule 2 supplement per worked minute (used for choosing minutes taken away).
        int[] sp = new int[len];
        long L = 0;
        for (int i = 0; i < len; i++) {
            if (!worked[i]) continue;
            L++;
            long t = ga + i;
            long day = Math.floorDiv(t, DAY);
            int mod = (int) Math.floorMod(t, DAY);
            acc.loadDay(day);
            int base = acc.hol ? 125 : (acc.sun ? 50 : 0);
            sp[i] = base + nightPct(mod, ga, day);
        }

        // BREAK minutes and rule 4.
        long removeBreak = Math.min(kBreak, L);
        long w = L - removeBreak;
        long b = len - w;
        long extra = 0;
        if (w > 540 && b < 45) {
            long x = Math.min(45 - b, w - 540);
            if (x < 30 - b) x = 30 - b;
            extra = x;
        } else if (w > 360 && w <= 540 && b < 30) {
            extra = Math.min(30 - b, w - 360);
        }
        extra = Math.max(0, Math.min(extra, w - 360));

        // Take away removeBreak + extra minutes: lowest supplement first, among equals the latest.
        long rem = removeBreak + extra;
        long[] cnt = new long[256];
        for (int i = 0; i < len; i++) if (worked[i]) cnt[sp[i]]++;
        int fullBelow = 0;
        int partial = -1;
        long pc = 0;
        int s = 0;
        while (rem > 0) {
            if (cnt[s] <= rem) {
                rem -= cnt[s];
                s++;
                fullBelow = s;
            } else {
                partial = s;
                pc = rem;
                rem = 0;
            }
        }
        for (int i = 0; i < len; i++) {
            if (worked[i] && sp[i] < fullBelow) worked[i] = false;
        }
        if (partial >= 0) {
            for (int i = len - 1; i >= 0 && pc > 0; i--) {
                if (worked[i] && sp[i] == partial) {
                    worked[i] = false;
                    pc--;
                }
            }
        }

        // Final pass in time order: overtime, weekly overtime, statistics, pay.
        int kk = 0;
        for (int i = 0; i < len; i++) {
            if (!worked[i]) continue;
            kk++;
            long t = ga + i;
            long day = Math.floorDiv(t, DAY);
            int mod = (int) Math.floorMod(t, DAY);
            acc.loadDay(day);

            int otShift = kk > 600 ? 50 : (kk > 480 ? 25 : 0);
            if (acc.weekStart != acc.curWeek) {
                acc.curWeek = acc.weekStart;
                acc.wcnt = 0;
            }
            acc.wcnt++;
            int ot = otShift > 0 ? otShift : (acc.wcnt > 2400 ? 25 : 0);

            int base = acc.hol ? 125 : (acc.sun ? 50 : 0);
            int np = nightPct(mod, ga, day);
            int pct = base + np + ot;

            acc.minutes++;
            if (mod >= 1380 || mod < 360) acc.night++;
            if (acc.sun && !acc.hol) acc.sunday++;
            if (acc.hol) acc.holiday++;
            if (ot > 0) acc.overtime++;
            if (base == 0 && np == 0 && ot == 0) acc.regular++;
            // pay: rate(cents) * (100 + pct) / 6000 cents, accumulated exactly
            acc.S += acc.rate * (100 + pct);
        }
    }

    static String fmtCents(long c) {
        long a = c % 100;
        return (c / 100) + "." + (a < 10 ? "0" : "") + a;
    }

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        Map<String, Person> byName = new HashMap<>();
        List<Person> order = new ArrayList<>();
        int rateIdx = 0;

        String line;
        while ((line = in.readLine()) != null) {
            line = line.trim();
            if (line.isEmpty()) continue;
            String[] f = line.split("\\s+");
            switch (f[0]) {
                case "RATE": {
                    Person p = byName.computeIfAbsent(f[1], Person::new);
                    long eff = Long.MIN_VALUE;
                    if (f.length >= 5 && f[3].equals("FROM")) eff = epochDay(f[4]);
                    p.rates.add(new Rate(eff, parseCents(f[2]), rateIdx++));
                    break;
                }
                case "HOLIDAY":
                    HOLIDAYS.add(epochDay(f[1]));
                    break;
                case "ROUND":
                    roundN = Integer.parseInt(f[1]);
                    break;
                case "SHIFT": {
                    Person p = byName.computeIfAbsent(f[1], Person::new);
                    if (!p.ordered) {
                        p.ordered = true;
                        order.add(p);
                    }
                    RawShift rs = new RawShift();
                    rs.sd = epochDay(f[2]);
                    rs.s = parseTime(f[3]);
                    rs.e = parseTime(f[4]);
                    if (rs.e <= rs.s) rs.e += 1440;
                    int i = 5;
                    while (i < f.length) {
                        if (f[i].equals("BREAK") && i + 1 < f.length) {
                            rs.bm += Long.parseLong(f[i + 1]);
                            i += 2;
                        } else if (f[i].equals("BREAKS") && i + 1 < f.length) {
                            String r = f[i + 1];
                            int dash = r.indexOf('-');
                            int bs = parseTime(r.substring(0, dash));
                            int be = parseTime(r.substring(dash + 1));
                            if (be <= bs) be += 1440;
                            rs.ranges.add(new int[] {bs, be});
                            i += 2;
                        } else {
                            i++;
                        }
                    }
                    p.shifts.add(rs);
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
            // Build intervals after rounding; shifts with no time are dropped.
            List<Iv> ivs = new ArrayList<>();
            for (RawShift rs : p.shifts) {
                long base = rs.sd * DAY;
                long a = base + rs.s;
                long b = base + rs.e;
                if (roundN > 0) {
                    long n = roundN;
                    a = ((a + n - 1) / n) * n;   // start up
                    b = (b / n) * n;             // end down
                }
                if (b <= a) continue;
                Iv iv = new Iv();
                iv.a = a;
                iv.b = b;
                iv.sd = rs.sd;
                iv.bm = rs.bm;
                iv.ranges = rs.ranges;
                ivs.add(iv);
            }
            ivs.sort(Comparator.comparingLong(v -> v.a));

            Acc acc = new Acc(p);
            int i = 0;
            while (i < ivs.size()) {
                long ga = ivs.get(i).a;
                long gb = ivs.get(i).b;
                List<Iv> g = new ArrayList<>();
                g.add(ivs.get(i));
                int j = i + 1;
                while (j < ivs.size() && ivs.get(j).a <= gb) {
                    gb = Math.max(gb, ivs.get(j).b);
                    g.add(ivs.get(j));
                    j++;
                }
                processGroup(acc, ga, gb, g);
                i = j;
            }

            long cents = (acc.S + 3000) / 6000;   // half up
            out.append(p.name).append(' ')
                    .append(acc.minutes).append(' ')
                    .append(acc.regular).append(' ')
                    .append(acc.night).append(' ')
                    .append(acc.sunday).append(' ')
                    .append(acc.holiday).append(' ')
                    .append(acc.overtime).append(' ')
                    .append(fmtCents(cents)).append('\n');
            totMin += acc.minutes;
            totCents += cents;
        }
        out.append("TOTAL ").append(totMin).append(' ').append(fmtCents(totCents)).append('\n');
        System.out.print(out);
        System.out.flush();
    }
}
