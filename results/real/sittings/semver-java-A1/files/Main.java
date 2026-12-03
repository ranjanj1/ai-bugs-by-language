import java.io.*;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.*;

public class Main {

    static final BigInteger ZERO = BigInteger.ZERO;
    static final BigInteger ONE = BigInteger.ONE;
    static final String[] ZERO_PRE = {"0"};
    static final int GT = 0, GE = 1, LT = 2, LE = 3, EQ = 4, NEVER = 5;
    static final String[] OPS = {"<=", ">=", "<", ">", "=", "~", "^"};

    // ---------------------------------------------------------------- data types

    static final class Ver {
        final BigInteger major, minor, patch;
        final String[] pre;   // null when there is no pre-release
        final String text;    // original text, printed on output
        Ver(BigInteger major, BigInteger minor, BigInteger patch, String[] pre, String text) {
            this.major = major;
            this.minor = minor;
            this.patch = patch;
            this.pre = pre;
            this.text = text;
        }
    }

    // A parsed partial version. level = number of leading numeric parts present (0..3).
    static final class Partial {
        int level;
        final BigInteger[] n = new BigInteger[3];
        String[] pre;
    }

    static final class Cmp {
        final int op;
        final Ver w;
        Cmp(int op, Ver w) {
            this.op = op;
            this.w = w;
        }
    }

    static final class Alt {
        final List<Cmp> cmps = new ArrayList<>();
        final List<Ver> pins = new ArrayList<>(); // written versions that have a pre-release
    }

    static final class Range {
        final List<Alt> alts = new ArrayList<>();
    }

    static final class Dep {
        final int id;
        final Range range;
        Dep(int id, Range range) {
            this.id = id;
            this.range = range;
        }
    }

    static final class Item {
        final Ver ver;
        final List<Dep> deps;
        Item(Ver ver, List<Dep> deps) {
            this.ver = ver;
            this.deps = deps;
        }
    }

    // ---------------------------------------------------------------- package store

    static final List<String> NAMES = new ArrayList<>();
    static final Map<String, Integer> ID_OF = new HashMap<>();
    static final List<List<Item>> ITEMS = new ArrayList<>();

    static int getId(String name) {
        Integer id = ID_OF.get(name);
        if (id != null) return id;
        int nid = NAMES.size();
        ID_OF.put(name, nid);
        NAMES.add(name);
        ITEMS.add(new ArrayList<>());
        return nid;
    }

    // ---------------------------------------------------------------- lexical helpers

    static boolean isDigits(String s) {
        if (s.isEmpty()) return false;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') return false;
        }
        return true;
    }

    static boolean validNumber(String s) {
        return isDigits(s) && s.length() <= 30 && (s.length() == 1 || s.charAt(0) != '0');
    }

    static boolean validIdent(String s) {
        if (s.isEmpty()) return false;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            boolean ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-';
            if (!ok) return false;
        }
        return true;
    }

    static boolean validPre(String s) {
        for (String p : s.split("\\.", -1)) {
            if (!validIdent(p)) return false;
            if (isDigits(p) && p.length() > 1 && p.charAt(0) == '0') return false;
        }
        return true;
    }

    static boolean validBuild(String s) {
        for (String p : s.split("\\.", -1)) {
            if (!validIdent(p)) return false;
        }
        return true;
    }

    static String[] tokens(String s) {
        String t = s.trim();
        return t.isEmpty() ? new String[0] : t.split("\\s+");
    }

    // ---------------------------------------------------------------- version parsing

    static Partial parsePartial(String input, boolean allowV) {
        String s = input;
        if (allowV && s.startsWith("v")) s = s.substring(1);
        boolean hasBuild = false;
        int plus = s.indexOf('+');
        if (plus >= 0) {
            if (!validBuild(s.substring(plus + 1))) return null;
            hasBuild = true;
            s = s.substring(0, plus);
        }
        String preStr = null;
        int dash = s.indexOf('-');
        if (dash >= 0) {
            preStr = s.substring(dash + 1);
            if (!validPre(preStr)) return null;
            s = s.substring(0, dash);
        }
        String[] parts = s.split("\\.", -1);
        if (parts.length > 3) return null;
        Partial p = new Partial();
        boolean dead = false;
        for (int i = 0; i < 3; i++) {
            if (i >= parts.length) {
                dead = true;
                continue;
            }
            String x = parts[i];
            if (x.equals("x") || x.equals("X") || x.equals("*")) {
                dead = true;
                continue;
            }
            if (!validNumber(x)) return null;
            if (!dead) {
                p.n[i] = new BigInteger(x);
                p.level = i + 1;
            }
        }
        if ((preStr != null || hasBuild) && p.level != 3) return null;
        if (preStr != null) p.pre = preStr.split("\\.", -1);
        return p;
    }

    static Ver parseVersion(String s) {
        Partial p = parsePartial(s, false);
        if (p == null || p.level != 3) return null;
        return new Ver(p.n[0], p.n[1], p.n[2], p.pre, s);
    }

    static Ver mk(BigInteger a, BigInteger b, BigInteger c, String[] pre) {
        return new Ver(a, b, c, pre, "");
    }

    // ---------------------------------------------------------------- comparison

    static int cmpPre(String[] a, String[] b) {
        int n = Math.min(a.length, b.length);
        for (int i = 0; i < n; i++) {
            String x = a[i];
            String y = b[i];
            boolean dx = isDigits(x);
            boolean dy = isDigits(y);
            int c;
            if (dx && dy) {
                c = x.length() != y.length() ? Integer.compare(x.length(), y.length()) : x.compareTo(y);
            } else if (dx) {
                c = -1;
            } else if (dy) {
                c = 1;
            } else {
                c = x.compareTo(y);
            }
            if (c != 0) return c;
        }
        return Integer.compare(a.length, b.length);
    }

    static int cmpVer(Ver a, Ver b) {
        int c = a.major.compareTo(b.major);
        if (c != 0) return c;
        c = a.minor.compareTo(b.minor);
        if (c != 0) return c;
        c = a.patch.compareTo(b.patch);
        if (c != 0) return c;
        if (a.pre == null && b.pre == null) return 0;
        if (a.pre == null) return 1;
        if (b.pre == null) return -1;
        return cmpPre(a.pre, b.pre);
    }

    // ---------------------------------------------------------------- range building

    static void addC(Alt alt, int op, Ver w) {
        alt.cmps.add(new Cmp(op, w));
    }

    static void addPin(Alt alt, Partial p) {
        if (p.level == 3 && p.pre != null) alt.pins.add(mk(p.n[0], p.n[1], p.n[2], p.pre));
    }

    // Adds the comparators for "op partial" (op "" means no operator).
    static void addOp(Alt alt, String op, Partial P) {
        int L = P.level;
        BigInteger M = P.n[0];
        BigInteger m = P.n[1];
        BigInteger p = P.n[2];
        Ver full = L == 3 ? mk(M, m, p, P.pre) : null;
        switch (op) {
            case "":
            case "=": {
                if (L == 3) {
                    addC(alt, EQ, full);
                } else if (L == 2) {
                    addC(alt, GE, mk(M, m, ZERO, null));
                    addC(alt, LT, mk(M, m.add(ONE), ZERO, ZERO_PRE));
                } else if (L == 1) {
                    addC(alt, GE, mk(M, ZERO, ZERO, null));
                    addC(alt, LT, mk(M.add(ONE), ZERO, ZERO, ZERO_PRE));
                }
                break;
            }
            case ">": {
                if (L == 3) {
                    addC(alt, GT, full);
                } else if (L == 2) {
                    addC(alt, GE, mk(M, m.add(ONE), ZERO, null));
                } else if (L == 1) {
                    addC(alt, GE, mk(M.add(ONE), ZERO, ZERO, null));
                } else {
                    addC(alt, NEVER, null);
                }
                break;
            }
            case ">=": {
                if (L == 3) {
                    addC(alt, GE, full);
                } else if (L == 2) {
                    addC(alt, GE, mk(M, m, ZERO, null));
                } else if (L == 1) {
                    addC(alt, GE, mk(M, ZERO, ZERO, null));
                }
                break;
            }
            case "<": {
                if (L == 3) {
                    addC(alt, LT, full);
                } else if (L == 2) {
                    addC(alt, LT, mk(M, m, ZERO, ZERO_PRE));
                } else if (L == 1) {
                    addC(alt, LT, mk(M, ZERO, ZERO, ZERO_PRE));
                } else {
                    addC(alt, NEVER, null);
                }
                break;
            }
            case "<=": {
                if (L == 3) {
                    addC(alt, LE, full);
                } else if (L == 2) {
                    addC(alt, LT, mk(M, m.add(ONE), ZERO, ZERO_PRE));
                } else if (L == 1) {
                    addC(alt, LT, mk(M.add(ONE), ZERO, ZERO, ZERO_PRE));
                }
                break;
            }
            case "~": {
                if (L == 0) break;
                if (L == 3) {
                    addC(alt, GE, full);
                } else if (L == 2) {
                    addC(alt, GE, mk(M, m, ZERO, null));
                } else {
                    addC(alt, GE, mk(M, ZERO, ZERO, null));
                }
                if (L >= 2) {
                    addC(alt, LT, mk(M, m.add(ONE), ZERO, ZERO_PRE));
                } else {
                    addC(alt, LT, mk(M.add(ONE), ZERO, ZERO, ZERO_PRE));
                }
                break;
            }
            case "^": {
                if (L == 0) break;
                if (L == 3) {
                    addC(alt, GE, full);
                } else if (L == 2) {
                    addC(alt, GE, mk(M, m, ZERO, null));
                } else {
                    addC(alt, GE, mk(M, ZERO, ZERO, null));
                }
                BigInteger uM;
                BigInteger uN;
                BigInteger uP;
                if (L == 1 || M.signum() > 0) {
                    uM = M.add(ONE);
                    uN = ZERO;
                    uP = ZERO;
                } else if (L == 2 || m.signum() > 0) {
                    uM = ZERO;
                    uN = m.add(ONE);
                    uP = ZERO;
                } else {
                    uM = ZERO;
                    uN = ZERO;
                    uP = p.add(ONE);
                }
                addC(alt, LT, mk(uM, uN, uP, ZERO_PRE));
                break;
            }
            default:
                break;
        }
    }

    // Parses one alternative (conditions separated by spaces). Returns null if invalid.
    static Alt parseAlt(String s) {
        String[] toks = tokens(s);
        Alt alt = new Alt();
        int i = 0;
        while (i < toks.length) {
            String t = toks[i];
            String op = null;
            for (String o : OPS) {
                if (t.startsWith(o)) {
                    op = o;
                    break;
                }
            }
            if (op != null) {
                String vs = t.substring(op.length());
                if (vs.isEmpty()) {
                    if (i + 1 >= toks.length) return null;
                    vs = toks[i + 1];
                    i += 2;
                } else {
                    i += 1;
                }
                Partial p = parsePartial(vs, true);
                if (p == null) return null;
                addOp(alt, op, p);
                addPin(alt, p);
            } else {
                Partial a = parsePartial(t, true);
                if (a == null) return null;
                if (i + 1 < toks.length && toks[i + 1].equals("-")) {
                    if (i + 2 >= toks.length) return null;
                    Partial b = parsePartial(toks[i + 2], true);
                    if (b == null) return null;
                    addOp(alt, ">=", a);
                    addOp(alt, "<=", b);
                    addPin(alt, a);
                    addPin(alt, b);
                    i += 3;
                } else {
                    addOp(alt, "", a);
                    addPin(alt, a);
                    i += 1;
                }
            }
        }
        return alt;
    }

    // Parses a whole range (alternatives separated by ||). Returns null if invalid.
    static Range parseRange(String s) {
        Range r = new Range();
        for (String part : s.split("\\|\\|", -1)) {
            Alt a = parseAlt(part.trim());
            if (a == null) return null;
            r.alts.add(a);
        }
        return r;
    }

    // ---------------------------------------------------------------- fitting

    static boolean altFits(Ver v, Alt a) {
        for (Cmp c : a.cmps) {
            if (c.op == NEVER) return false;
            int k = cmpVer(v, c.w);
            boolean ok;
            switch (c.op) {
                case GT: ok = k > 0; break;
                case GE: ok = k >= 0; break;
                case LT: ok = k < 0; break;
                case LE: ok = k <= 0; break;
                default: ok = k == 0; break;
            }
            if (!ok) return false;
        }
        if (v.pre != null) {
            boolean pinned = false;
            for (Ver pin : a.pins) {
                if (pin.major.equals(v.major) && pin.minor.equals(v.minor) && pin.patch.equals(v.patch)) {
                    pinned = true;
                    break;
                }
            }
            if (!pinned) return false;
        }
        return true;
    }

    static boolean fits(Ver v, Range r) {
        for (Alt a : r.alts) {
            if (altFits(v, a)) return true;
        }
        return false;
    }

    // ---------------------------------------------------------------- commands

    static String doAdd(String rest) {
        if (rest.isEmpty()) return "BAD";
        String[] parts = rest.split("\\s+", 3);
        if (parts.length < 2) return "BAD";
        Ver ver = parseVersion(parts[1]);
        if (ver == null) return "BAD";
        List<String> depNames = new ArrayList<>();
        List<Range> depRanges = new ArrayList<>();
        if (parts.length == 3) {
            for (String piece : parts[2].split(";", -1)) {
                String pc = piece.trim();
                if (pc.isEmpty()) return "BAD";
                String[] nr = pc.split("\\s+", 2);
                Range r = parseRange(nr.length > 1 ? nr[1] : "");
                if (r == null) return "BAD";
                depNames.add(nr[0]);
                depRanges.add(r);
            }
        }
        List<Dep> deps = new ArrayList<>();
        for (int i = 0; i < depNames.size(); i++) {
            deps.add(new Dep(getId(depNames.get(i)), depRanges.get(i)));
        }
        int id = getId(parts[0]);
        ITEMS.get(id).add(new Item(ver, deps));
        return null;
    }

    static String doCmp(String rest) {
        String[] t = tokens(rest);
        if (t.length != 2) return "BAD";
        Ver a = parseVersion(t[0]);
        Ver b = parseVersion(t[1]);
        if (a == null || b == null) return "BAD";
        return String.valueOf(Integer.signum(cmpVer(a, b)));
    }

    static String doSort(String rest) {
        List<Ver> vs = new ArrayList<>();
        for (String t : tokens(rest)) {
            Ver v = parseVersion(t);
            if (v == null) return "BAD";
            vs.add(v);
        }
        vs.sort((x, y) -> cmpVer(x, y));
        StringBuilder sb = new StringBuilder();
        for (Ver v : vs) {
            if (sb.length() > 0) sb.append(' ');
            sb.append(v.text);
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
                sb.append(v.text);
            }
        }
        return sb.length() == 0 ? "-" : sb.toString();
    }

    static String doBest(String rest) {
        if (rest.isEmpty()) return "BAD";
        String[] pr = rest.split("\\s+", 2);
        Range r = parseRange(pr.length > 1 ? pr[1] : "");
        if (r == null) return "BAD";
        Integer id = ID_OF.get(pr[0]);
        if (id == null) return "-";
        Item best = null;
        for (Item it : ITEMS.get(id)) {
            if (fits(it.ver, r) && (best == null || cmpVer(it.ver, best.ver) >= 0)) {
                best = it;
            }
        }
        return best == null ? "-" : best.ver.text;
    }

    // ---------------------------------------------------------------- SOLVE

    static int N;
    static List<Dep> ROOTS;
    static int[][] PREF;
    static final Set<String> FAILED = new HashSet<>();

    // Packages needed by the roots and by the dependencies of decided packages.
    static boolean[] needed(int[] ch) {
        boolean[] nd = new boolean[N];
        ArrayDeque<Integer> q = new ArrayDeque<>();
        for (Dep r : ROOTS) {
            if (!nd[r.id]) {
                nd[r.id] = true;
                q.add(r.id);
            }
        }
        while (!q.isEmpty()) {
            int x = q.poll();
            if (ch[x] >= 0) {
                for (Dep d : ITEMS.get(x).get(ch[x]).deps) {
                    if (!nd[d.id]) {
                        nd[d.id] = true;
                        q.add(d.id);
                    }
                }
            }
        }
        return nd;
    }

    // Every decided package fits every range that applies to it.
    static boolean consistent(int[] ch) {
        for (Dep r : ROOTS) {
            if (ch[r.id] >= 0 && !fits(ITEMS.get(r.id).get(ch[r.id]).ver, r.range)) return false;
        }
        for (int d = 0; d < N; d++) {
            if (ch[d] < 0) continue;
            for (Dep dep : ITEMS.get(d).get(ch[d]).deps) {
                if (ch[dep.id] >= 0 && !fits(ITEMS.get(dep.id).get(ch[dep.id]).ver, dep.range)) return false;
            }
        }
        return true;
    }

    // Whether version v of package p fits all ranges currently imposed on p.
    static boolean fitsConstraints(int p, Ver v, int[] ch) {
        for (Dep r : ROOTS) {
            if (r.id == p && !fits(v, r.range)) return false;
        }
        for (int d = 0; d < N; d++) {
            if (ch[d] < 0) continue;
            for (Dep dep : ITEMS.get(d).get(ch[d]).deps) {
                if (dep.id == p && !fits(v, dep.range)) return false;
            }
        }
        return true;
    }

    // Does a complete solution extend the decisions in ch?
    static boolean dfs(int[] ch) {
        String key = Arrays.toString(ch);
        if (FAILED.contains(key)) return false;
        boolean ok = dfsInner(ch);
        if (!ok) FAILED.add(key);
        return ok;
    }

    static boolean dfsInner(int[] ch) {
        boolean[] nd = needed(ch);
        int best = -1;
        List<Integer> bestCands = null;
        for (int p = 0; p < N; p++) {
            if (!nd[p] || ch[p] >= 0) continue;
            List<Integer> cands = new ArrayList<>();
            for (int k : PREF[p]) {
                if (fitsConstraints(p, ITEMS.get(p).get(k).ver, ch)) cands.add(k);
            }
            if (cands.isEmpty()) return false;
            if (best < 0 || cands.size() < bestCands.size()) {
                best = p;
                bestCands = cands;
            }
        }
        if (best < 0) return true;
        for (int k : bestCands) {
            int[] nc = ch.clone();
            nc[best] = k;
            if (consistent(nc) && dfs(nc)) return true;
        }
        return false;
    }

    static String doSolve(String rest) {
        if (rest.isEmpty()) return "BAD";
        List<String> qNames = new ArrayList<>();
        List<Range> qRanges = new ArrayList<>();
        for (String piece : rest.split(";", -1)) {
            String pc = piece.trim();
            if (pc.isEmpty()) return "BAD";
            String[] nr = pc.split("\\s+", 2);
            Range r = parseRange(nr.length > 1 ? nr[1] : "");
            if (r == null) return "BAD";
            qNames.add(nr[0]);
            qRanges.add(r);
        }
        List<Dep> roots = new ArrayList<>();
        for (int i = 0; i < qNames.size(); i++) {
            roots.add(new Dep(getId(qNames.get(i)), qRanges.get(i)));
        }

        N = NAMES.size();
        ROOTS = roots;
        PREF = new int[N][];
        for (int p = 0; p < N; p++) {
            final int pp = p;
            int sz = ITEMS.get(pp).size();
            Integer[] idx = new Integer[sz];
            for (int k = 0; k < sz; k++) idx[k] = k;
            // highest version first; among equal versions the one added last first
            Arrays.sort(idx, (x, y) -> {
                int c = cmpVer(ITEMS.get(pp).get(y).ver, ITEMS.get(pp).get(x).ver);
                if (c != 0) return c;
                return Integer.compare(y, x);
            });
            PREF[p] = new int[sz];
            for (int k = 0; k < sz; k++) PREF[p][k] = idx[k];
        }

        FAILED.clear();
        int[] ch = new int[N];
        Arrays.fill(ch, -1);
        if (!dfs(ch)) return "NONE";

        while (true) {
            boolean[] nd = needed(ch);
            int pick = -1;
            for (int i = 0; i < N; i++) {
                if (nd[i] && ch[i] < 0 && (pick < 0 || NAMES.get(i).compareTo(NAMES.get(pick)) < 0)) {
                    pick = i;
                }
            }
            if (pick < 0) break;
            boolean found = false;
            for (int k : PREF[pick]) {
                int[] nc = ch.clone();
                nc[pick] = k;
                if (consistent(nc) && dfs(nc)) {
                    ch = nc;
                    found = true;
                    break;
                }
            }
            if (!found) return "NONE";
        }

        boolean[] nd = needed(ch);
        List<Integer> chosen = new ArrayList<>();
        for (int i = 0; i < N; i++) {
            if (nd[i] && ch[i] >= 0) chosen.add(i);
        }
        chosen.sort((x, y) -> NAMES.get(x).compareTo(NAMES.get(y)));
        StringBuilder sb = new StringBuilder();
        for (int i : chosen) {
            if (sb.length() > 0) sb.append(", ");
            sb.append(NAMES.get(i)).append(' ').append(ITEMS.get(i).get(ch[i]).ver.text);
        }
        return sb.toString();
    }

    // ---------------------------------------------------------------- main

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        StringBuilder out = new StringBuilder();
        String line;
        while ((line = in.readLine()) != null) {
            String t = line.trim();
            if (t.isEmpty()) continue;
            String[] cw = t.split("\\s+", 2);
            String rest = cw.length > 1 ? cw[1].trim() : "";
            String res;
            switch (cw[0]) {
                case "ADD": res = doAdd(rest); break;
                case "CMP": res = doCmp(rest); break;
                case "SORT": res = doSort(rest); break;
                case "FIT": res = doFit(rest); break;
                case "BEST": res = doBest(rest); break;
                case "SOLVE": res = doSolve(rest); break;
                default: res = "BAD"; break;
            }
            if (res != null) out.append(res).append('\n');
        }
        System.out.print(out);
        System.out.flush();
    }
}
