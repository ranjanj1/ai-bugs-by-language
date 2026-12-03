import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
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
import java.util.TreeMap;

public class Main {

    // comparator operations
    static final int GE = 0, GT = 1, LE = 2, LT = 3, EQ = 4;
    static final String[] ZERO_PRE = {"0"};
    static final String[] OPS = {">=", "<=", ">", "<", "=", "~", "^"};

    // ---------- data types ----------

    static final class Ver {
        BigInteger[] n = new BigInteger[3];
        String[] pre;   // null when there is no pre-release
        String orig;    // text as written (used for output)
    }

    static final class Comp {
        final int op;
        final Ver v;
        Comp(int op, Ver v) { this.op = op; this.v = v; }
    }

    static final class Alt {
        final List<Comp> comps = new ArrayList<>();
        final Set<String> markers = new HashSet<>(); // "M.m.p" of written conditions with pre
        boolean never;
    }

    static final class Range {
        final List<Alt> alts = new ArrayList<>();
    }

    static final class Partial {
        boolean hasV;
        final BigInteger[] n = new BigInteger[3]; // null = missing or wildcard
        String[] pre;
        boolean full() { return n[0] != null && n[1] != null && n[2] != null; }
    }

    static final class Dep {
        final String name;
        final Range range;
        Dep(String name, Range range) { this.name = name; this.range = range; }
    }

    static final class Item {
        final Ver v;
        final List<Dep> deps;
        Item(Ver v, List<Dep> deps) { this.v = v; this.deps = deps; }
    }

    static final Map<String, List<Item>> pkgs = new HashMap<>();
    static final Map<String, Item> assign = new HashMap<>();

    // ---------- lexical helpers ----------

    static boolean allDigits(String s) {
        if (s.isEmpty()) return false;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') return false;
        }
        return true;
    }

    static boolean validNum(String t) {
        return allDigits(t) && t.length() <= 30 && (t.length() == 1 || t.charAt(0) != '0');
    }

    static boolean idChar(char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-';
    }

    // identifiers of pre (noLeadingZeros=true) or build (false); null if invalid
    static String[] parseIds(String s, boolean noLeadingZeros) {
        String[] parts = s.split("\\.", -1);
        for (String p : parts) {
            if (p.isEmpty()) return null;
            for (int i = 0; i < p.length(); i++) {
                if (!idChar(p.charAt(i))) return null;
            }
            if (noLeadingZeros && allDigits(p) && p.length() > 1 && p.charAt(0) == '0') return null;
        }
        return parts;
    }

    // partial version (optionally with 'v'); null if syntactically invalid
    static Partial parsePartial(String s) {
        Partial p = new Partial();
        int len = s.length();
        int pos = 0;
        if (pos < len && s.charAt(pos) == 'v') {
            p.hasV = true;
            pos++;
        }
        List<String> toks = new ArrayList<>();
        while (true) {
            int st = pos;
            while (pos < len && s.charAt(pos) != '.' && s.charAt(pos) != '-' && s.charAt(pos) != '+') pos++;
            String t = s.substring(st, pos);
            if (t.isEmpty()) return null;
            toks.add(t);
            if (pos < len && s.charAt(pos) == '.') {
                pos++;
                if (toks.size() == 3) return null;
                continue;
            }
            break;
        }
        boolean wild = false;
        for (int i = 0; i < toks.size(); i++) {
            String t = toks.get(i);
            if (t.equals("x") || t.equals("X") || t.equals("*")) {
                wild = true;
            } else if (!validNum(t)) {
                return null;
            } else if (!wild) {
                p.n[i] = new BigInteger(t);
            }
        }
        String preStr = null, buildStr = null;
        if (pos < len && s.charAt(pos) == '-') {
            pos++;
            int st = pos;
            while (pos < len && s.charAt(pos) != '+') pos++;
            preStr = s.substring(st, pos);
        }
        if (pos < len && s.charAt(pos) == '+') {
            buildStr = s.substring(pos + 1);
            pos = len;
        }
        if (pos < len) return null;
        if (preStr != null) {
            p.pre = parseIds(preStr, true);
            if (p.pre == null) return null;
        }
        if (buildStr != null && parseIds(buildStr, false) == null) return null;
        if ((preStr != null || buildStr != null) && !p.full()) return null;
        return p;
    }

    // full version: major.minor.patch with optional -pre and +build, no v
    static Ver parseVersion(String s) {
        Partial p = parsePartial(s);
        if (p == null || p.hasV || !p.full()) return null;
        Ver v = new Ver();
        for (int i = 0; i < 3; i++) v.n[i] = p.n[i];
        v.pre = p.pre;
        v.orig = s;
        return v;
    }

    // ---------- ordering ----------

    static int cmpNum(String x, String y) {
        if (x.length() != y.length()) return Integer.compare(x.length(), y.length());
        return x.compareTo(y);
    }

    static int cmpVer(Ver a, Ver b) {
        for (int i = 0; i < 3; i++) {
            int c = a.n[i].compareTo(b.n[i]);
            if (c != 0) return c;
        }
        if (a.pre == null || b.pre == null) {
            if (a.pre == null && b.pre == null) return 0;
            return a.pre == null ? 1 : -1;
        }
        int m = Math.min(a.pre.length, b.pre.length);
        for (int i = 0; i < m; i++) {
            String x = a.pre[i], y = b.pre[i];
            boolean dx = allDigits(x), dy = allDigits(y);
            int c;
            if (dx && dy) c = cmpNum(x, y);
            else if (dx) c = -1;
            else if (dy) c = 1;
            else c = x.compareTo(y);
            if (c != 0) return c;
        }
        return Integer.compare(a.pre.length, b.pre.length);
    }

    // ---------- range construction ----------

    static Ver mk(BigInteger a, BigInteger b, BigInteger c, String[] pre) {
        Ver v = new Ver();
        v.n[0] = a;
        v.n[1] = b;
        v.n[2] = c;
        v.pre = pre;
        return v;
    }

    static BigInteger z(BigInteger x) {
        return x == null ? BigInteger.ZERO : x;
    }

    static BigInteger inc(BigInteger x) {
        return x.add(BigInteger.ONE);
    }

    static String keyOf(BigInteger a, BigInteger b, BigInteger c) {
        return a + "." + b + "." + c;
    }

    // smallest version above all "M.m.*" versions (missing parts = next), with -0
    static Ver nextUpper(BigInteger major, BigInteger minor) {
        if (minor == null) return mk(inc(major), BigInteger.ZERO, BigInteger.ZERO, ZERO_PRE);
        return mk(major, inc(minor), BigInteger.ZERO, ZERO_PRE);
    }

    static Ver caretUpper(BigInteger M, BigInteger m, BigInteger pa) {
        if (M.signum() > 0) return mk(inc(M), BigInteger.ZERO, BigInteger.ZERO, ZERO_PRE);
        if (m == null) return mk(BigInteger.ONE, BigInteger.ZERO, BigInteger.ZERO, ZERO_PRE);
        if (m.signum() > 0) return mk(BigInteger.ZERO, inc(m), BigInteger.ZERO, ZERO_PRE);
        if (pa == null) return mk(BigInteger.ZERO, BigInteger.ONE, BigInteger.ZERO, ZERO_PRE);
        return mk(BigInteger.ZERO, BigInteger.ZERO, inc(pa), ZERO_PRE);
    }

    static void addCond(Alt alt, String op, Partial p) {
        BigInteger M = p.n[0], m = p.n[1], pa = p.n[2];
        if (p.full()) {
            Ver v = mk(M, m, pa, p.pre);
            if (p.pre != null) alt.markers.add(keyOf(M, m, pa));
            switch (op) {
                case "", "=" -> alt.comps.add(new Comp(EQ, v));
                case ">=" -> alt.comps.add(new Comp(GE, v));
                case ">" -> alt.comps.add(new Comp(GT, v));
                case "<=" -> alt.comps.add(new Comp(LE, v));
                case "<" -> alt.comps.add(new Comp(LT, v));
                case "~" -> {
                    alt.comps.add(new Comp(GE, v));
                    alt.comps.add(new Comp(LT, mk(M, inc(m), BigInteger.ZERO, ZERO_PRE)));
                }
                case "^" -> {
                    alt.comps.add(new Comp(GE, v));
                    alt.comps.add(new Comp(LT, caretUpper(M, m, pa)));
                }
                default -> throw new IllegalStateException();
            }
            return;
        }
        if (M == null) {
            // missing major: everything, except > and < which hold for nothing
            if (op.equals(">") || op.equals("<")) alt.never = true;
            return;
        }
        Ver lower = mk(M, z(m), z(pa), null);
        switch (op) {
            case "", "=", "~" -> {
                alt.comps.add(new Comp(GE, lower));
                alt.comps.add(new Comp(LT, nextUpper(M, m)));
            }
            case ">=" -> alt.comps.add(new Comp(GE, lower));
            case "<" -> alt.comps.add(new Comp(LT, mk(M, z(m), z(pa), ZERO_PRE)));
            case ">" -> {
                Ver up = nextUpper(M, m);
                alt.comps.add(new Comp(GE, mk(up.n[0], up.n[1], up.n[2], null)));
            }
            case "<=" -> alt.comps.add(new Comp(LT, nextUpper(M, m)));
            case "^" -> {
                alt.comps.add(new Comp(GE, lower));
                alt.comps.add(new Comp(LT, caretUpper(M, m, pa)));
            }
            default -> throw new IllegalStateException();
        }
    }

    static void addHyphen(Alt alt, Partial a, Partial b) {
        if (a.n[0] != null) {
            boolean fa = a.full();
            alt.comps.add(new Comp(GE, mk(a.n[0], z(a.n[1]), z(a.n[2]), fa ? a.pre : null)));
            if (fa && a.pre != null) alt.markers.add(keyOf(a.n[0], a.n[1], a.n[2]));
        }
        if (b.n[0] != null) {
            if (b.full()) {
                alt.comps.add(new Comp(LE, mk(b.n[0], b.n[1], b.n[2], b.pre)));
                if (b.pre != null) alt.markers.add(keyOf(b.n[0], b.n[1], b.n[2]));
            } else {
                alt.comps.add(new Comp(LT, nextUpper(b.n[0], b.n[1])));
            }
        }
    }

    static String opPrefix(String t) {
        for (String o : OPS) if (t.startsWith(o)) return o;
        return "";
    }

    static boolean isOp(String t) {
        for (String o : OPS) if (o.equals(t)) return true;
        return false;
    }

    static Alt parseAlt(String s) {
        Alt alt = new Alt();
        String t = s.trim();
        if (t.isEmpty()) return alt; // empty alternative means *
        String[] toks = t.split("\\s+");
        int i = 0, n = toks.length;
        while (i < n) {
            String tok = toks[i];
            if (i + 1 < n && toks[i + 1].equals("-")) {
                if (i + 2 >= n) return null;
                Partial a = parsePartial(tok);
                Partial b = parsePartial(toks[i + 2]);
                if (a == null || b == null) return null;
                addHyphen(alt, a, b);
                i += 3;
                continue;
            }
            String op, body;
            if (isOp(tok)) {
                if (i + 1 >= n) return null;
                op = tok;
                body = toks[i + 1];
                i += 2;
            } else {
                op = opPrefix(tok);
                body = tok.substring(op.length());
                i += 1;
            }
            Partial p = parsePartial(body);
            if (p == null) return null;
            addCond(alt, op, p);
        }
        return alt;
    }

    // range; null if invalid
    static Range parseRange(String s) {
        Range r = new Range();
        for (String part : s.split("\\|\\|", -1)) {
            Alt alt = parseAlt(part);
            if (alt == null) return null;
            r.alts.add(alt);
        }
        return r;
    }

    // ---------- matching ----------

    static boolean altFits(Ver v, Alt a) {
        if (a.never) return false;
        for (Comp c : a.comps) {
            int k = cmpVer(v, c.v);
            boolean ok;
            switch (c.op) {
                case GE -> ok = k >= 0;
                case GT -> ok = k > 0;
                case LE -> ok = k <= 0;
                case LT -> ok = k < 0;
                default -> ok = k == 0;
            }
            if (!ok) return false;
        }
        if (v.pre != null && !a.markers.contains(keyOf(v.n[0], v.n[1], v.n[2]))) return false;
        return true;
    }

    static boolean fits(Ver v, Range r) {
        for (Alt a : r.alts) if (altFits(v, a)) return true;
        return false;
    }

    static boolean fitsAll(Ver v, List<Range> rs) {
        if (rs == null) return true;
        for (Range r : rs) if (!fits(v, r)) return false;
        return true;
    }

    // ---------- line helpers ----------

    // first whitespace-separated token and the trimmed remainder
    static String[] splitFirst(String s) {
        String t = s.trim();
        int i = 0;
        while (i < t.length() && !Character.isWhitespace(t.charAt(i))) i++;
        return new String[]{t.substring(0, i), t.substring(i).trim()};
    }

    static List<String> tokens(String s) {
        List<String> out = new ArrayList<>();
        String t = s.trim();
        if (!t.isEmpty()) out.addAll(Arrays.asList(t.split("\\s+")));
        return out;
    }

    // ---------- commands ----------

    // returns null when nothing is printed
    static String doAdd(String rest) {
        String[] nv = splitFirst(rest);
        if (nv[0].isEmpty()) return "BAD";
        String name = nv[0];
        String[] vr = splitFirst(nv[1]);
        if (vr[0].isEmpty()) return "BAD";
        Ver v = parseVersion(vr[0]);
        if (v == null) return "BAD";
        List<Dep> deps = new ArrayList<>();
        if (!vr[1].isEmpty()) {
            for (String chunk : vr[1].split(";", -1)) {
                String[] nr = splitFirst(chunk);
                if (nr[0].isEmpty()) return "BAD";
                Range r = parseRange(nr[1]);
                if (r == null) return "BAD";
                deps.add(new Dep(nr[0], r));
            }
        }
        pkgs.computeIfAbsent(name, k -> new ArrayList<>()).add(new Item(v, deps));
        return null;
    }

    static String doCmp(String rest) {
        List<String> t = tokens(rest);
        if (t.size() != 2) return "BAD";
        Ver a = parseVersion(t.get(0));
        Ver b = parseVersion(t.get(1));
        if (a == null || b == null) return "BAD";
        return Integer.toString(Integer.signum(cmpVer(a, b)));
    }

    static String doSort(String rest) {
        List<Ver> vs = new ArrayList<>();
        for (String t : tokens(rest)) {
            Ver v = parseVersion(t);
            if (v == null) return "BAD";
            vs.add(v);
        }
        vs.sort(Main::cmpVer); // stable
        StringBuilder sb = new StringBuilder();
        for (Ver v : vs) {
            if (sb.length() > 0) sb.append(' ');
            sb.append(v.orig);
        }
        return sb.toString();
    }

    static String doFit(String rest) {
        int c = rest.indexOf(':');
        if (c < 0) return "BAD";
        Range r = parseRange(rest.substring(0, c).trim());
        if (r == null) return "BAD";
        List<Ver> vs = new ArrayList<>();
        for (String t : tokens(rest.substring(c + 1))) {
            Ver v = parseVersion(t);
            if (v == null) return "BAD";
            vs.add(v);
        }
        StringBuilder sb = new StringBuilder();
        for (Ver v : vs) {
            if (fits(v, r)) {
                if (sb.length() > 0) sb.append(' ');
                sb.append(v.orig);
            }
        }
        return sb.length() == 0 ? "-" : sb.toString();
    }

    static String doBest(String rest) {
        String[] nr = splitFirst(rest);
        if (nr[0].isEmpty()) return "BAD";
        Range r = parseRange(nr[1]);
        if (r == null) return "BAD";
        Item best = null;
        for (Item it : pkgs.getOrDefault(nr[0], Collections.emptyList())) {
            if (fits(it.v, r) && (best == null || cmpVer(it.v, best.v) >= 0)) best = it;
        }
        return best == null ? "-" : best.v.orig;
    }

    // candidates of a package: highest version first, ties: added last first
    static List<Item> sortedCands(String name) {
        List<Item> list = pkgs.get(name);
        if (list == null) return Collections.emptyList();
        Integer[] idx = new Integer[list.size()];
        for (int i = 0; i < idx.length; i++) idx[i] = i;
        Arrays.sort(idx, (i, j) -> {
            int c = cmpVer(list.get(j).v, list.get(i).v);
            if (c != 0) return c;
            return Integer.compare(j, i);
        });
        List<Item> res = new ArrayList<>();
        for (Integer k : idx) res.add(list.get(k));
        return res;
    }

    // candidate for 'name' that fits its constraints and the already chosen packages it depends on
    static boolean candOk(Item e, String name, Map<String, List<Range>> cons) {
        if (!fitsAll(e.v, cons.get(name))) return false;
        for (Dep d : e.deps) {
            Item a = assign.get(d.name);
            if (a != null && !fits(a.v, d.range)) return false;
        }
        return true;
    }

    // Depth-first search. Packages are decided smallest name first, highest version first;
    // the first complete assignment found is the one the greedy rule describes.
    static boolean dfs(List<String> qNames, List<Range> qRanges) {
        Map<String, List<Range>> cons = new HashMap<>();
        for (int i = 0; i < qNames.size(); i++) {
            cons.computeIfAbsent(qNames.get(i), k -> new ArrayList<>()).add(qRanges.get(i));
        }
        for (Item it : assign.values()) {
            for (Dep d : it.deps) {
                cons.computeIfAbsent(d.name, k -> new ArrayList<>()).add(d.range);
            }
        }
        String next = null;
        for (String name : cons.keySet()) {
            Item a = assign.get(name);
            if (a != null) {
                if (!fitsAll(a.v, cons.get(name))) return false;
                continue;
            }
            if (next == null || name.compareTo(next) < 0) next = name;
            boolean any = false;
            for (Item e : sortedCands(name)) {
                if (candOk(e, name, cons)) {
                    any = true;
                    break;
                }
            }
            if (!any) return false; // forward check
        }
        if (next == null) return true;
        for (Item e : sortedCands(next)) {
            if (!candOk(e, next, cons)) continue;
            assign.put(next, e);
            if (dfs(qNames, qRanges)) return true;
            assign.remove(next);
        }
        return false;
    }

    static String doSolve(String rest) {
        List<String> names = new ArrayList<>();
        List<Range> ranges = new ArrayList<>();
        if (!rest.isEmpty()) {
            for (String chunk : rest.split(";", -1)) {
                String[] nr = splitFirst(chunk);
                if (nr[0].isEmpty()) return "BAD";
                Range r = parseRange(nr[1]);
                if (r == null) return "BAD";
                names.add(nr[0]);
                ranges.add(r);
            }
        }
        assign.clear();
        if (!dfs(names, ranges)) return "NONE";
        TreeMap<String, String> res = new TreeMap<>();
        for (Map.Entry<String, Item> e : assign.entrySet()) {
            res.put(e.getKey(), e.getValue().v.orig);
        }
        StringBuilder sb = new StringBuilder();
        for (Map.Entry<String, String> e : res.entrySet()) {
            if (sb.length() > 0) sb.append(", ");
            sb.append(e.getKey()).append(' ').append(e.getValue());
        }
        return sb.toString();
    }

    static String process(String line) {
        String[] cr = splitFirst(line);
        String rest = cr[1];
        switch (cr[0]) {
            case "ADD": return doAdd(rest);
            case "CMP": return doCmp(rest);
            case "SORT": return doSort(rest);
            case "FIT": return doFit(rest);
            case "BEST": return doBest(rest);
            case "SOLVE": return doSolve(rest);
            default: return "BAD";
        }
    }

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        StringBuilder out = new StringBuilder();
        String line;
        while ((line = in.readLine()) != null) {
            String t = line.trim();
            if (t.isEmpty()) continue;
            String res = process(t);
            if (res != null) out.append(res).append('\n');
        }
        System.out.print(out);
        System.out.flush();
    }
}
