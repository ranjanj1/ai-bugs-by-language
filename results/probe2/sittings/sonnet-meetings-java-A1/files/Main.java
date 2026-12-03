import java.io.*;
import java.time.LocalDate;
import java.util.*;

public class Main {
    static final int FIRST_YEAR = 1900;
    static final int LAST_YEAR = 2150;
    static final long LIMIT_DAY = LocalDate.of(2062, 12, 31).toEpochDay();

    static final class Zone {
        int std, dst;
        long[] times;
        boolean[] toDst;

        int offsetAt(long utc) {
            if (times == null) return std;
            int lo = 0, hi = times.length;
            while (lo < hi) {
                int mid = (lo + hi) >>> 1;
                if (times[mid] <= utc) lo = mid + 1;
                else hi = mid;
            }
            if (lo == 0) return std;
            return toDst[lo - 1] ? dst : std;
        }

        long toUtc(long local) {
            if (times == null) return local - std;
            long early = local - dst;
            if (offsetAt(early) == dst) return early;
            // either valid in standard time, or inside the gap (shift by the gap length)
            return local - std;
        }
    }

    static final class Meeting {
        String id;
        byte[] idBytes;
        Zone zone;
        int time;
        int minutes;
        long[] days;
    }

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, "UTF-8"));
        Map<String, Zone> zones = new HashMap<>();
        TreeMap<String, Meeting> meetings = new TreeMap<>();
        String line;
        while ((line = in.readLine()) != null) {
            line = line.trim();
            if (line.isEmpty()) continue;
            String[] t = line.split("\\s+");
            switch (t[0]) {
                case "FIXED": {
                    Zone z = new Zone();
                    z.std = z.dst = parseOffset(t[2]);
                    zones.put(t[1], z);
                    break;
                }
                case "ZONE": {
                    zones.put(t[1], makeZone(t));
                    break;
                }
                case "MEET": {
                    Meeting m = makeMeeting(t, zones);
                    meetings.put(m.id, m);
                    break;
                }
                case "RANGE":
                    query(meetings, parseInstant(t[1]), parseInstant(t[2]), false);
                    break;
                case "CLASH":
                    query(meetings, parseInstant(t[1]), parseInstant(t[2]), true);
                    break;
                default:
                    break;
            }
        }
        flush();
        System.out.flush();
    }

    static void query(TreeMap<String, Meeting> meetings, long from, long to, boolean clash) throws IOException {
        Meeting[] ms = meetings.values().toArray(new Meeting[0]);
        long[] keys = new long[1024];
        int n = 0;
        long loDay = Math.floorDiv(from, 1440L) - 40;
        long hiDay = Math.floorDiv(to, 1440L) + 15;
        long mult = ms.length + 1;
        for (int r = 0; r < ms.length; r++) {
            Meeting m = ms[r];
            int idx = Arrays.binarySearch(m.days, loDay);
            if (idx < 0) idx = -idx - 1;
            for (; idx < m.days.length && m.days[idx] <= hiDay; idx++) {
                long s = m.zone.toUtc(m.days[idx] * 1440L + m.time);
                if (s < to && s + m.minutes > from) {
                    if (n == keys.length) keys = Arrays.copyOf(keys, n * 2);
                    keys[n++] = s * mult + r;
                }
            }
        }
        Arrays.sort(keys, 0, n);
        if (clash) {
            long total = 0;
            for (int i = 0; i < n; i++) {
                long s = Math.floorDiv(keys[i], mult);
                int r = (int) Math.floorMod(keys[i], mult);
                long target = (s + ms[r].minutes) * mult;
                int lo = i + 1, hi = n;
                while (lo < hi) {
                    int mid = (lo + hi) >>> 1;
                    if (keys[mid] < target) lo = mid + 1;
                    else hi = mid;
                }
                total += lo - i - 1;
            }
            putString(Long.toString(total));
            put('\n');
            return;
        }
        if (n == 0) {
            putString("NONE");
            put('\n');
            return;
        }
        for (int i = 0; i < n; i++) {
            long s = Math.floorDiv(keys[i], mult);
            int r = (int) Math.floorMod(keys[i], mult);
            Meeting m = ms[r];
            long e = s + m.minutes;
            if (pos > buf.length - 256) flush();
            for (byte b : m.idBytes) buf[pos++] = b;
            put(' ');
            putDateTime(s);
            put('Z');
            put(' ');
            putDateTime(e);
            put('Z');
            put(' ');
            int os = m.zone.offsetAt(s);
            putDateTime(s + os);
            putOffset(os);
            put(' ');
            int oe = m.zone.offsetAt(e);
            putDateTime(e + oe);
            putOffset(oe);
            put('\n');
        }
    }

    static final byte[] buf = new byte[1 << 16];
    static int pos = 0;

    static void flush() throws IOException {
        System.out.write(buf, 0, pos);
        pos = 0;
    }

    static void put(char c) throws IOException {
        if (pos == buf.length) flush();
        buf[pos++] = (byte) c;
    }

    static void putString(String s) throws IOException {
        for (int i = 0; i < s.length(); i++) put(s.charAt(i));
    }

    static void put2(int v) throws IOException {
        put((char) ('0' + v / 10));
        put((char) ('0' + v % 10));
    }

    static void putDateTime(long minutes) throws IOException {
        long day = Math.floorDiv(minutes, 1440L);
        int tod = (int) Math.floorMod(minutes, 1440L);
        long z = day + 719468;
        long era = Math.floorDiv(z, 146097L);
        long doe = z - era * 146097;
        long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        long y = yoe + era * 400;
        long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
        long mp = (5 * doy + 2) / 153;
        int d = (int) (doy - (153 * mp + 2) / 5 + 1);
        int mo = (int) (mp < 10 ? mp + 3 : mp - 9);
        if (mo <= 2) y++;
        put2((int) (y / 100));
        put2((int) (y % 100));
        put('-');
        put2(mo);
        put('-');
        put2(d);
        put('T');
        put2(tod / 60);
        put(':');
        put2(tod % 60);
    }

    static void putOffset(int off) throws IOException {
        put(off < 0 ? '-' : '+');
        int a = Math.abs(off);
        put2(a / 60);
        put(':');
        put2(a % 60);
    }

    static int parseOffset(String s) {
        int sign = s.charAt(0) == '-' ? -1 : 1;
        return sign * parseTime(s.substring(1));
    }

    static int parseTime(String s) {
        int c = s.indexOf(':');
        return Integer.parseInt(s.substring(0, c)) * 60 + Integer.parseInt(s.substring(c + 1));
    }

    static long parseDate(String s) {
        String[] p = s.split("-");
        return LocalDate.of(Integer.parseInt(p[0]), Integer.parseInt(p[1]), Integer.parseInt(p[2])).toEpochDay();
    }

    static long parseInstant(String s) {
        int i = s.indexOf('T');
        return parseDate(s.substring(0, i)) * 1440L + parseTime(s.substring(i + 1));
    }

    // 0 = Monday
    static int weekday(long day) {
        return (int) Math.floorMod(day + 3, 7L);
    }

    static Zone makeZone(String[] t) {
        Zone z = new Zone();
        z.std = parseOffset(t[2]);
        z.dst = parseOffset(t[3]);
        int count = (LAST_YEAR - FIRST_YEAR + 1) * 2;
        long[][] list = new long[count][];
        int[] a = parseTransition(t[4]);
        int[] b = parseTransition(t[5]);
        int n = 0;
        for (int y = FIRST_YEAR; y <= LAST_YEAR; y++) {
            long s = transitionDay(y, a) * 1440L + a[3] - z.std;
            long e = transitionDay(y, b) * 1440L + b[3] - z.dst;
            list[n++] = new long[]{s, 1};
            list[n++] = new long[]{e, 0};
        }
        Arrays.sort(list, (p, q) -> p[0] != q[0] ? Long.compare(p[0], q[0]) : Long.compare(p[1], q[1]));
        z.times = new long[n];
        z.toDst = new boolean[n];
        for (int i = 0; i < n; i++) {
            z.times[i] = list[i][0];
            z.toDst[i] = list[i][1] == 1;
        }
        return z;
    }

    static int[] parseTransition(String s) {
        int slash = s.indexOf('/');
        String[] p = s.substring(0, slash).split("\\.");
        return new int[]{Integer.parseInt(p[0]), Integer.parseInt(p[1]), Integer.parseInt(p[2]),
                parseTime(s.substring(slash + 1))};
    }

    static long transitionDay(int year, int[] r) {
        LocalDate f = LocalDate.of(year, r[0], 1);
        long first = f.toEpochDay();
        int len = f.lengthOfMonth();
        int sundayDow = (int) Math.floorMod(first + 4, 7L);
        long x = first + Math.floorMod(r[2] - sundayDow, 7);
        if (r[1] <= 4) return x + 7L * (r[1] - 1);
        long y = x + 28;
        if (y >= first + len) y -= 7;
        return y;
    }

    static long parseBig(String s) {
        int i = 0;
        while (i < s.length() - 1 && s.charAt(i) == '0') i++;
        s = s.substring(i);
        if (s.length() > 8) return 100_000_000L;
        return Long.parseLong(s);
    }

    static int dayCode(String s) {
        switch (s) {
            case "MO": return 0;
            case "TU": return 1;
            case "WE": return 2;
            case "TH": return 3;
            case "FR": return 4;
            case "SA": return 5;
            case "SU": return 6;
            default: throw new IllegalArgumentException(s);
        }
    }

    static final class DayList {
        long[] a = new long[16];
        int n = 0;
        long max;
        long until;

        // returns false once nothing more can be added
        boolean add(long d) {
            if (n >= max || d > until) return false;
            if (n == a.length) a = Arrays.copyOf(a, n * 2);
            a[n++] = d;
            return true;
        }
    }

    static Meeting makeMeeting(String[] t, Map<String, Zone> zones) {
        Meeting m = new Meeting();
        m.id = t[1];
        m.idBytes = m.id.getBytes();
        m.zone = zones.get(t[2]);
        long start = parseDate(t[3]);
        m.time = parseTime(t[4]);
        m.minutes = Integer.parseInt(t[5]);
        String[] rule = t[6].split("/");

        DayList list = new DayList();
        list.max = Long.MAX_VALUE;
        list.until = LIMIT_DAY;
        Set<Long> except = new HashSet<>();
        for (int i = 7; i + 1 < t.length; i += 2) {
            if (t[i].equals("COUNT")) {
                // counts beyond the generation horizon behave like no limit
                list.max = parseBig(t[i + 1]);
            } else if (t[i].equals("UNTIL")) {
                list.until = Math.min(LIMIT_DAY, parseDate(t[i + 1]));
            } else if (t[i].equals("EXCEPT")) {
                for (String s : t[i + 1].split(",")) {
                    if (!s.isEmpty()) except.add(parseDate(s));
                }
            }
        }

        long k = parseBig(rule[1]);
        if (rule[0].equals("D")) {
            for (long d = start; d <= list.until; d += k) {
                if (!list.add(d)) break;
            }
        } else if (rule[0].equals("W")) {
            boolean[] set = new boolean[7];
            for (String s : rule[2].split(",")) set[dayCode(s)] = true;
            long ws = start - weekday(start);
            outer:
            for (long w = ws; w <= list.until; w += 7 * k) {
                for (int i = 0; i < 7; i++) {
                    long d = w + i;
                    if (set[i] && d >= start) {
                        if (!list.add(d)) break outer;
                    }
                }
            }
        } else {
            boolean monthly = rule[0].equals("M");
            int n = 0, w = 0, dd = 0;
            if (monthly) {
                n = Integer.parseInt(rule[2]);
            } else {
                String s = rule[2];
                String num = s.substring(0, s.length() - 2);
                if (num.startsWith("+")) num = num.substring(1);
                w = Integer.parseInt(num);
                dd = dayCode(s.substring(s.length() - 2));
            }
            LocalDate sd = LocalDate.ofEpochDay(start);
            long month = sd.getYear() * 12L + sd.getMonthValue() - 1;
            for (long mi = month; mi / 12 <= 2063; mi += k) {
                LocalDate f = LocalDate.of((int) (mi / 12), (int) (mi % 12) + 1, 1);
                long first = f.toEpochDay();
                if (first > list.until) break;
                int len = f.lengthOfMonth();
                long d;
                if (monthly) {
                    if (n > len) continue;
                    d = first + n - 1;
                } else if (w > 0) {
                    d = first + Math.floorMod(dd - weekday(first), 7) + 7L * (w - 1);
                    if (d >= first + len) continue;
                } else {
                    long last = first + len - 1;
                    d = last - Math.floorMod(weekday(last) - dd, 7) - 7L * (-w - 1);
                    if (d < first) continue;
                }
                if (d >= start) {
                    if (!list.add(d)) break;
                }
            }
        }

        long[] out = new long[list.n];
        int c = 0;
        for (int i = 0; i < list.n; i++) {
            if (!except.contains(list.a[i])) out[c++] = list.a[i];
        }
        m.days = Arrays.copyOf(out, c);
        return m;
    }
}
