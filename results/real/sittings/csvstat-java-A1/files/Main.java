import java.io.IOException;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

public class Main {

    // ---------------------------------------------------------------- errors

    static final class Fail extends RuntimeException {
        final String kind;

        Fail(String kind) {
            super(kind, null, false, false);
            this.kind = kind;
        }
    }

    // ---------------------------------------------------------------- constants

    static final BigInteger ONE = BigInteger.ONE;
    // Parsed numbers are stored as exact integers equal to value * 10^8.
    static final BigInteger SCALE = BigInteger.valueOf(100_000_000L);
    static final BigInteger FOUR_SCALE = BigInteger.valueOf(400_000_000L);
    static final BigInteger TEN4 = BigInteger.valueOf(10_000L);
    static final Set<String> FUNCS = Set.of("filled", "uniq", "sum", "mean", "min", "max",
            "median", "dev", "first", "last");

    static final int K_COUNT = 0, K_PLAIN = 1, K_FUNC = 2, K_PCT = 3;

    // ---------------------------------------------------------------- model

    static final class Item {
        int kind;
        String fn = "";
        int pn;
        String name = "";
        int col = -1;
    }

    static final class SortKey {
        final int item;
        final boolean desc;

        SortKey(int item, boolean desc) {
            this.item = item;
            this.desc = desc;
        }
    }

    static final class Request {
        final List<String> keys = new ArrayList<>();
        final List<Item> items = new ArrayList<>();
        final List<SortKey> sorts = new ArrayList<>();
        int top = Integer.MAX_VALUE;
    }

    // A computed item value: exact rational num/den, a DEV variance, a text, or missing.
    static final class Res {
        static final int MISSING = 0, NUM = 1, DEV = 2, TEXT = 3;
        final int type;
        final BigInteger num;
        final BigInteger den;
        final String text;

        private Res(int type, BigInteger num, BigInteger den, String text) {
            this.type = type;
            this.num = num;
            this.den = den;
            this.text = text;
        }

        static Res missing() {
            return new Res(MISSING, null, null, null);
        }

        static Res number(BigInteger n, BigInteger d) {
            return new Res(NUM, n, d, null);
        }

        static Res dev(BigInteger n, BigInteger d) {
            return new Res(DEV, n, d, null);
        }

        static Res text(String s) {
            return new Res(TEXT, null, null, s);
        }
    }

    static String[][] rows = new String[0][];
    static BigInteger[][] numCache = new BigInteger[0][];

    // ---------------------------------------------------------------- main

    public static void main(String[] args) throws IOException {
        byte[] data = System.in.readAllBytes();
        String input = new String(data, StandardCharsets.UTF_8);
        String out;
        try {
            out = run(input);
        } catch (Fail f) {
            out = "ERROR " + f.kind + "\n";
        }
        byte[] bytes = out.getBytes(StandardCharsets.UTF_8);
        System.out.write(bytes, 0, bytes.length);
        System.out.flush();
    }

    static String run(String input) {
        int nl = input.indexOf('\n');
        String reqLine = nl >= 0 ? input.substring(0, nl) : input;
        String csvText = nl >= 0 ? input.substring(nl + 1) : "";
        if (reqLine.endsWith("\r")) {
            reqLine = reqLine.substring(0, reqLine.length() - 1);
        }

        Request req = parseRequest(reqLine);

        List<String[]> records = parseCsv(csvText);
        if (records.isEmpty()) {
            throw new Fail("CSV");
        }

        String[] header = records.get(0);
        int hc = header.length;
        Map<String, Integer> colIndex = new HashMap<>();
        for (int i = 0; i < hc; i++) {
            colIndex.putIfAbsent(trimSpaces(header[i]), i);
        }

        int[] keyCols = new int[req.keys.size()];
        Set<String> keyNames = new HashSet<>();
        for (int i = 0; i < keyCols.length; i++) {
            String k = req.keys.get(i);
            Integer c = colIndex.get(k);
            if (c == null) {
                throw new Fail("COLUMN");
            }
            keyCols[i] = c;
            keyNames.add(k);
        }
        for (Item it : req.items) {
            if (it.kind == K_COUNT) {
                continue;
            }
            if (it.kind == K_PLAIN && !keyNames.contains(it.name)) {
                throw new Fail("COLUMN");
            }
            Integer c = colIndex.get(it.name);
            if (c == null) {
                throw new Fail("COLUMN");
            }
            it.col = c;
        }

        for (int r = 1; r < records.size(); r++) {
            if (records.get(r).length > hc) {
                throw new Fail("FIELDS");
            }
        }

        int nRows = records.size() - 1;
        rows = new String[nRows][];
        for (int r = 0; r < nRows; r++) {
            String[] f = records.get(r + 1);
            String[] row = new String[hc];
            for (int c = 0; c < hc; c++) {
                row[c] = c < f.length ? f[c] : "";
            }
            rows[r] = row;
        }
        numCache = new BigInteger[hc][];

        List<List<Integer>> groups = new ArrayList<>();
        if (keyCols.length == 0) {
            List<Integer> all = new ArrayList<>(nRows);
            for (int r = 0; r < nRows; r++) {
                all.add(r);
            }
            groups.add(all);
        } else {
            Map<List<String>, List<Integer>> byKey = new HashMap<>();
            for (int r = 0; r < nRows; r++) {
                List<String> key = new ArrayList<>(keyCols.length);
                for (int c : keyCols) {
                    key.add(rows[r][c]);
                }
                List<Integer> g = byKey.get(key);
                if (g == null) {
                    g = new ArrayList<>();
                    byKey.put(key, g);
                    groups.add(g);
                }
                g.add(r);
            }
        }

        int groupCount = groups.size();
        int m = req.items.size();
        Res[][] res = new Res[groupCount][];
        for (int g = 0; g < groupCount; g++) {
            res[g] = new Res[m];
            for (int i = 0; i < m; i++) {
                res[g][i] = compute(req.items.get(i), groups.get(g));
            }
        }

        Integer[] order = new Integer[groupCount];
        for (int g = 0; g < groupCount; g++) {
            order[g] = g;
        }
        if (!req.sorts.isEmpty()) {
            Arrays.sort(order, (a, b) -> compareGroups(res[a], res[b], req.sorts));
        }

        StringBuilder out = new StringBuilder();
        int lim = Math.min(groupCount, req.top);
        for (int k = 0; k < lim; k++) {
            Res[] line = res[order[k]];
            for (int i = 0; i < m; i++) {
                if (i > 0) {
                    out.append('|');
                }
                appendRes(out, line[i]);
            }
            out.append('\n');
        }
        return out.toString();
    }

    // ---------------------------------------------------------------- request

    static Request parseRequest(String line) {
        String[] tok = line.split(" ", -1);
        Request req = new Request();
        int i = 0;
        if (i < tok.length && tok[i].equals("KEY")) {
            if (i + 1 >= tok.length) {
                throw new Fail("REQUEST");
            }
            for (String k : tok[i + 1].split(",", -1)) {
                if (!isName(k)) {
                    throw new Fail("REQUEST");
                }
                req.keys.add(k);
            }
            i += 2;
        }
        if (i >= tok.length || !tok[i].equals("SHOW") || i + 1 >= tok.length) {
            throw new Fail("REQUEST");
        }
        for (String part : tok[i + 1].split(",", -1)) {
            req.items.add(parseItem(part));
        }
        i += 2;
        if (i < tok.length && tok[i].equals("SORT")) {
            if (i + 1 >= tok.length) {
                throw new Fail("REQUEST");
            }
            for (String part : tok[i + 1].split(",", -1)) {
                req.sorts.add(parseSortKey(part, req.items.size()));
            }
            i += 2;
        }
        if (i < tok.length && tok[i].equals("TOP")) {
            if (i + 1 >= tok.length) {
                throw new Fail("REQUEST");
            }
            req.top = parseTop(tok[i + 1]);
            i += 2;
        }
        if (i != tok.length) {
            throw new Fail("REQUEST");
        }
        return req;
    }

    static Item parseItem(String part) {
        Item it = new Item();
        if (part.equals("count")) {
            it.kind = K_COUNT;
            return it;
        }
        int lp = part.indexOf('(');
        if (lp < 0) {
            if (part.indexOf(')') >= 0 || !isName(part)) {
                throw new Fail("REQUEST");
            }
            it.kind = K_PLAIN;
            it.name = part;
            return it;
        }
        if (lp == 0 || !part.endsWith(")")) {
            throw new Fail("REQUEST");
        }
        String fn = part.substring(0, lp);
        String arg = part.substring(lp + 1, part.length() - 1);
        if (!isName(arg)) {
            throw new Fail("REQUEST");
        }
        it.name = arg;
        if (FUNCS.contains(fn)) {
            it.kind = K_FUNC;
            it.fn = fn;
            return it;
        }
        if (fn.length() >= 2 && fn.charAt(0) == 'p' && isAsciiDigits(fn.substring(1))) {
            String d = fn.substring(1);
            if (d.length() > 1 && d.charAt(0) == '0') {
                throw new Fail("REQUEST");
            }
            if (d.length() > 3) {
                throw new Fail("REQUEST");
            }
            int n = Integer.parseInt(d);
            if (n > 100) {
                throw new Fail("REQUEST");
            }
            it.kind = K_PCT;
            it.pn = n;
            return it;
        }
        throw new Fail("REQUEST");
    }

    static SortKey parseSortKey(String part, int nItems) {
        boolean desc = part.startsWith("-");
        String d = desc ? part.substring(1) : part;
        if (!isAsciiDigits(d) || d.charAt(0) == '0' || d.length() > 9) {
            throw new Fail("REQUEST");
        }
        int k = Integer.parseInt(d);
        if (k < 1 || k > nItems) {
            throw new Fail("REQUEST");
        }
        return new SortKey(k - 1, desc);
    }

    static int parseTop(String s) {
        if (!isAsciiDigits(s) || s.charAt(0) == '0' || s.length() > 7) {
            throw new Fail("REQUEST");
        }
        int n = Integer.parseInt(s);
        if (n < 1 || n > 1_000_000) {
            throw new Fail("REQUEST");
        }
        return n;
    }

    // ---------------------------------------------------------------- CSV

    static List<String[]> parseCsv(String t) {
        List<String[]> recs = new ArrayList<>();
        int n = t.length();
        int pos = 0;
        List<String> fields = new ArrayList<>();
        while (pos < n) {
            char c0 = t.charAt(pos);
            if (c0 == '\n') {
                pos++;
                continue;
            }
            if (c0 == '\r' && pos + 1 < n && t.charAt(pos + 1) == '\n') {
                pos += 2;
                continue;
            }
            fields.clear();
            while (true) {
                StringBuilder sb = new StringBuilder();
                if (pos < n && t.charAt(pos) == '"') {
                    pos++;
                    while (true) {
                        if (pos >= n) {
                            throw new Fail("CSV");
                        }
                        char c = t.charAt(pos);
                        if (c == '"') {
                            if (pos + 1 < n && t.charAt(pos + 1) == '"') {
                                sb.append('"');
                                pos += 2;
                            } else {
                                pos++;
                                break;
                            }
                        } else {
                            sb.append(c);
                            pos++;
                        }
                    }
                    if (pos < n) {
                        char c = t.charAt(pos);
                        boolean ok = c == ',' || c == '\n'
                                || (c == '\r' && pos + 1 < n && t.charAt(pos + 1) == '\n');
                        if (!ok) {
                            throw new Fail("CSV");
                        }
                    }
                } else {
                    while (pos < n) {
                        char c = t.charAt(pos);
                        if (c == ',' || c == '\n') {
                            break;
                        }
                        if (c == '\r' && pos + 1 < n && t.charAt(pos + 1) == '\n') {
                            break;
                        }
                        sb.append(c);
                        pos++;
                    }
                }
                fields.add(sb.toString());
                if (pos >= n) {
                    break;
                }
                char c = t.charAt(pos);
                if (c == ',') {
                    pos++;
                } else if (c == '\n') {
                    pos++;
                    break;
                } else {
                    // "\r\n"
                    pos += 2;
                    break;
                }
            }
            recs.add(fields.toArray(new String[0]));
        }
        return recs;
    }

    // ---------------------------------------------------------------- computing

    static BigInteger[] numsOf(int c) {
        if (numCache[c] == null) {
            BigInteger[] a = new BigInteger[rows.length];
            for (int r = 0; r < rows.length; r++) {
                a[r] = parseNumber(rows[r][c]);
            }
            numCache[c] = a;
        }
        return numCache[c];
    }

    static Res compute(Item it, List<Integer> group) {
        if (it.kind == K_COUNT) {
            return Res.number(BigInteger.valueOf(group.size()), ONE);
        }
        if (it.kind == K_PLAIN) {
            return Res.text(rows[group.get(0)][it.col]);
        }
        if (it.kind == K_FUNC) {
            switch (it.fn) {
                case "filled": {
                    long c = 0;
                    for (int r : group) {
                        if (!rows[r][it.col].isEmpty()) {
                            c++;
                        }
                    }
                    return Res.number(BigInteger.valueOf(c), ONE);
                }
                case "uniq": {
                    Set<String> seen = new HashSet<>();
                    for (int r : group) {
                        String s = rows[r][it.col];
                        if (!s.isEmpty()) {
                            seen.add(s);
                        }
                    }
                    return Res.number(BigInteger.valueOf(seen.size()), ONE);
                }
                case "first": {
                    for (int r : group) {
                        String s = rows[r][it.col];
                        if (!s.isEmpty()) {
                            return Res.text(s);
                        }
                    }
                    return Res.missing();
                }
                case "last": {
                    for (int j = group.size() - 1; j >= 0; j--) {
                        String s = rows[group.get(j)][it.col];
                        if (!s.isEmpty()) {
                            return Res.text(s);
                        }
                    }
                    return Res.missing();
                }
                default:
                    break;
            }
        }

        // numeric items
        BigInteger[] nums = numsOf(it.col);
        List<BigInteger> vals = new ArrayList<>();
        for (int r : group) {
            BigInteger v = nums[r];
            if (v != null) {
                vals.add(v);
            }
        }
        if (it.kind == K_PCT) {
            return percentile(vals, it.pn);
        }
        int n = vals.size();
        switch (it.fn) {
            case "sum":
                return n == 0 ? Res.missing() : Res.number(sumOf(vals), SCALE);
            case "mean":
                return n == 0 ? Res.missing()
                        : Res.number(sumOf(vals), SCALE.multiply(BigInteger.valueOf(n)));
            case "min": {
                if (n == 0) {
                    return Res.missing();
                }
                BigInteger best = vals.get(0);
                for (BigInteger v : vals) {
                    if (v.compareTo(best) < 0) {
                        best = v;
                    }
                }
                return Res.number(best, SCALE);
            }
            case "max": {
                if (n == 0) {
                    return Res.missing();
                }
                BigInteger best = vals.get(0);
                for (BigInteger v : vals) {
                    if (v.compareTo(best) > 0) {
                        best = v;
                    }
                }
                return Res.number(best, SCALE);
            }
            case "median": {
                if (n == 0) {
                    return Res.missing();
                }
                Collections.sort(vals);
                if (n % 2 == 1) {
                    return Res.number(vals.get(n / 2), SCALE);
                }
                return Res.number(vals.get(n / 2 - 1).add(vals.get(n / 2)), SCALE.shiftLeft(1));
            }
            case "dev": {
                if (n < 2) {
                    return Res.missing();
                }
                BigInteger sum = BigInteger.ZERO;
                BigInteger sq = BigInteger.ZERO;
                for (BigInteger v : vals) {
                    sum = sum.add(v);
                    sq = sq.add(v.multiply(v));
                }
                // variance = (n*sum(x^2) - (sum x)^2) / (n*(n-1)*SCALE^2), exact
                BigInteger nn = BigInteger.valueOf(n);
                BigInteger numer = nn.multiply(sq).subtract(sum.multiply(sum));
                BigInteger denom = nn.multiply(BigInteger.valueOf(n - 1)).multiply(SCALE).multiply(SCALE);
                return Res.dev(numer, denom);
            }
            default:
                return Res.missing();
        }
    }

    static BigInteger sumOf(List<BigInteger> vals) {
        BigInteger s = BigInteger.ZERO;
        for (BigInteger v : vals) {
            s = s.add(v);
        }
        return s;
    }

    static Res percentile(List<BigInteger> vals, int pn) {
        int n = vals.size();
        if (n == 0) {
            return Res.missing();
        }
        Collections.sort(vals);
        long r = ((long) pn * n + 99) / 100;
        if (r < 1) {
            r = 1;
        }
        return Res.number(vals.get((int) r - 1), SCALE);
    }

    // ---------------------------------------------------------------- numbers

    // Returns value * 10^8 as an exact integer, or null if the text is not a number.
    static BigInteger parseNumber(String s) {
        String t = trimSpaces(s);
        int len = t.length();
        if (len == 0) {
            return null;
        }
        boolean neg = false;
        char c0 = t.charAt(0);
        if (c0 == '(') {
            if (len < 2 || t.charAt(len - 1) != ')') {
                return null;
            }
            t = t.substring(1, len - 1);
            neg = true;
        } else if (c0 == '+' || c0 == '-') {
            neg = c0 == '-';
            t = t.substring(1);
        }
        boolean pct = false;
        if (t.endsWith("%")) {
            pct = true;
            t = t.substring(0, t.length() - 1);
        }
        int dot = t.indexOf('.');
        String ip = dot >= 0 ? t.substring(0, dot) : t;
        String fp = dot >= 0 ? t.substring(dot + 1) : "";
        if (dot >= 0 && (fp.length() < 1 || fp.length() > 6 || !isAsciiDigits(fp))) {
            return null;
        }
        if (ip.isEmpty()) {
            return null;
        }
        String digits;
        if (ip.indexOf(',') >= 0) {
            String[] groups = ip.split(",", -1);
            if (groups[0].length() < 1 || groups[0].length() > 3) {
                return null;
            }
            StringBuilder sb = new StringBuilder();
            for (int i = 0; i < groups.length; i++) {
                String g = groups[i];
                if (i > 0 && g.length() != 3) {
                    return null;
                }
                if (!isAsciiDigits(g)) {
                    return null;
                }
                sb.append(g);
            }
            digits = sb.toString();
        } else {
            if (!isAsciiDigits(ip)) {
                return null;
            }
            digits = ip;
        }
        if (digits.length() > 15) {
            return null;
        }
        StringBuilder fpad = new StringBuilder(fp);
        while (fpad.length() < 6) {
            fpad.append('0');
        }
        // value = raw6 / 10^6 ; a percent sign divides by 100 -> raw6 / 10^8 (scale 8 exact)
        BigInteger raw6 = new BigInteger(digits)
                .multiply(BigInteger.valueOf(1_000_000L))
                .add(new BigInteger(fpad.toString()));
        BigInteger scaled = pct ? raw6 : raw6.multiply(BigInteger.valueOf(100L));
        return neg ? scaled.negate() : scaled;
    }

    // round(num/den * 10^4), half away from zero; returns the signed integer.
    static BigInteger roundHalfAway(BigInteger num, BigInteger den) {
        BigInteger a = num.abs();
        BigInteger k = a.multiply(TEN4).shiftLeft(1).add(den).divide(den.shiftLeft(1));
        return num.signum() < 0 ? k.negate() : k;
    }

    // round(sqrt(num/den) * 10^4), half away from zero (argument is never negative).
    static BigInteger devRounded(BigInteger num, BigInteger den) {
        // F = floor(4 * V * 10^8); R = floor(sqrt(4 V 10^8)) = floor(2 sqrt(V) 10^4)
        // k = max integer with 2k-1 <= R, i.e. floor((R+1)/2) = round(sqrt(V) 10^4)
        BigInteger f = num.multiply(FOUR_SCALE).divide(den);
        BigInteger r = f.sqrt();
        return r.add(ONE).shiftRight(1);
    }

    // k is value * 10^4; prints with 4 decimals, trailing zeros and dot removed.
    static String formatScaled(BigInteger k) {
        boolean neg = k.signum() < 0;
        BigInteger a = k.abs();
        BigInteger[] qr = a.divideAndRemainder(TEN4);
        String ip = qr[0].toString();
        String fp = qr[1].toString();
        while (fp.length() < 4) {
            fp = "0" + fp;
        }
        int end = fp.length();
        while (end > 0 && fp.charAt(end - 1) == '0') {
            end--;
        }
        fp = fp.substring(0, end);
        StringBuilder sb = new StringBuilder();
        if (neg && a.signum() != 0) {
            sb.append('-');
        }
        sb.append(ip);
        if (!fp.isEmpty()) {
            sb.append('.').append(fp);
        }
        return sb.toString();
    }

    // ---------------------------------------------------------------- sorting

    static int compareGroups(Res[] a, Res[] b, List<SortKey> sorts) {
        for (SortKey s : sorts) {
            Res x = a[s.item];
            Res y = b[s.item];
            boolean xm = x.type == Res.MISSING;
            boolean ym = y.type == Res.MISSING;
            if (xm && ym) {
                continue;
            }
            if (xm) {
                return 1; // missing values come last in both directions
            }
            if (ym) {
                return -1;
            }
            int c = compareRes(x, y);
            if (s.desc) {
                c = -c;
            }
            if (c != 0) {
                return c;
            }
        }
        return 0;
    }

    static int compareRes(Res x, Res y) {
        if (x.type == Res.TEXT) {
            return compareCodePoints(x.text, y.text);
        }
        return x.num.multiply(y.den).compareTo(y.num.multiply(x.den));
    }

    static int compareCodePoints(String a, String b) {
        int i = 0;
        int j = 0;
        while (i < a.length() && j < b.length()) {
            int ca = a.codePointAt(i);
            int cb = b.codePointAt(j);
            if (ca != cb) {
                return Integer.compare(ca, cb);
            }
            i += Character.charCount(ca);
            j += Character.charCount(cb);
        }
        if (i < a.length()) {
            return 1;
        }
        if (j < b.length()) {
            return -1;
        }
        return 0;
    }

    // ---------------------------------------------------------------- output

    static void appendRes(StringBuilder sb, Res r) {
        if (r.type == Res.MISSING) {
            sb.append('-');
        } else if (r.type == Res.NUM) {
            sb.append(formatScaled(roundHalfAway(r.num, r.den)));
        } else if (r.type == Res.DEV) {
            sb.append(formatScaled(devRounded(r.num, r.den)));
        } else {
            escapeText(sb, r.text);
        }
    }

    static void escapeText(StringBuilder sb, String s) {
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            switch (c) {
                case '\\':
                    sb.append("\\\\");
                    break;
                case '\n':
                    sb.append("\\n");
                    break;
                case '\r':
                    sb.append("\\r");
                    break;
                case '|':
                    sb.append("\\|");
                    break;
                default:
                    sb.append(c);
            }
        }
    }

    // ---------------------------------------------------------------- helpers

    static String trimSpaces(String s) {
        int a = 0;
        int b = s.length();
        while (a < b && s.charAt(a) == ' ') {
            a++;
        }
        while (b > a && s.charAt(b - 1) == ' ') {
            b--;
        }
        return s.substring(a, b);
    }

    static boolean isName(String s) {
        if (s.isEmpty()) {
            return false;
        }
        return s.codePoints().allMatch(cp -> cp == '_' || Character.isLetterOrDigit(cp));
    }

    static boolean isAsciiDigits(String s) {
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
}
