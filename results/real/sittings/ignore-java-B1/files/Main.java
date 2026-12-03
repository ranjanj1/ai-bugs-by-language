import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;

public class Main {
    static final int T_LIT = 0, T_ANY = 1, T_STAR = 2, T_CLS = 3;

    static final class Tok {
        final int type;
        final int val;
        final int[] ranges; // pairs lo, hi (inclusive) for classes
        final boolean neg;

        Tok(int type, int val, int[] ranges, boolean neg) {
            this.type = type;
            this.val = val;
            this.ranges = ranges;
            this.neg = neg;
        }

        boolean matches(int cp) {
            if (type == T_LIT) return cp == val;
            if (type == T_ANY) return true;
            boolean in = false;
            for (int i = 0; i < ranges.length; i += 2) {
                if (cp >= ranges[i] && cp <= ranges[i + 1]) {
                    in = true;
                    break;
                }
            }
            return in != neg;
        }
    }

    static final class Pat {
        boolean none = true; // matches nothing
        boolean negated;
        boolean folderOnly;
        boolean anchored;
        Tok[][] segs;
        boolean[] dstar; // segment is exactly "**" (anchored patterns only)
    }

    static final class Node {
        final HashMap<String, Node> ch = new HashMap<>();
        int res = -1;

        Node child(String s) {
            return ch.computeIfAbsent(s, k -> new Node());
        }
    }

    // Removes trailing spaces, except a space directly preceded by a backslash.
    static int[] trimTrailingSpaces(int[] c) {
        int end = c.length;
        while (end > 0 && c[end - 1] == ' ') {
            if (end >= 2 && c[end - 2] == '\\') break;
            end--;
        }
        return Arrays.copyOf(c, end);
    }

    // pos[0] is the index just after '['. Returns null if the class is not closed.
    static Tok parseClass(int[] s, int[] pos) {
        int n = s.length;
        int j = pos[0];
        boolean neg = false;
        if (j < n && (s[j] == '!' || s[j] == '^')) {
            neg = true;
            j++;
        }
        ArrayList<Integer> rs = new ArrayList<>();
        boolean first = true;
        while (true) {
            if (j >= n) return null;
            if (s[j] == ']' && !first) {
                j++;
                break;
            }
            int c;
            if (s[j] == '\\') {
                if (j + 1 >= n) return null;
                c = s[j + 1];
                j += 2;
            } else {
                c = s[j];
                j++;
            }
            first = false;
            if (j + 1 < n && s[j] == '-' && s[j + 1] != ']') {
                j++; // skip '-'
                int d;
                if (s[j] == '\\') {
                    if (j + 1 >= n) return null;
                    d = s[j + 1];
                    j += 2;
                } else {
                    d = s[j];
                    j++;
                }
                if (c <= d) {
                    rs.add(c);
                    rs.add(d);
                }
            } else {
                rs.add(c);
                rs.add(c);
            }
        }
        pos[0] = j;
        int[] r = new int[rs.size()];
        for (int i = 0; i < r.length; i++) r[i] = rs.get(i);
        return new Tok(T_CLS, 0, r, neg);
    }

    // Tokenizes one pattern part. Returns null if the part is invalid (pattern matches nothing).
    static ArrayList<Tok> tokenize(int[] s) {
        ArrayList<Tok> out = new ArrayList<>();
        int i = 0, n = s.length;
        while (i < n) {
            int ch = s[i];
            if (ch == '\\') {
                if (i + 1 >= n) return null;
                out.add(new Tok(T_LIT, s[i + 1], null, false));
                i += 2;
            } else if (ch == '*') {
                out.add(new Tok(T_STAR, 0, null, false));
                i++;
            } else if (ch == '?') {
                out.add(new Tok(T_ANY, 0, null, false));
                i++;
            } else if (ch == '[') {
                int[] pos = {i + 1};
                Tok t = parseClass(s, pos);
                if (t == null) return null;
                out.add(t);
                i = pos[0];
            } else {
                out.add(new Tok(T_LIT, ch, null, false));
                i++;
            }
        }
        return out;
    }

    static Pat compile(String line) {
        Pat p = new Pat();
        int[] c = trimTrailingSpaces(line.codePoints().toArray());
        if (c.length == 0 || c[0] == '#') return p;
        int start = 0;
        if (c[0] == '!') {
            p.negated = true;
            start = 1;
        }
        int end = c.length;
        if (end == start) return p;
        if (c[end - 1] == '/') {
            p.folderOnly = true;
            end--;
        }
        if (end == start) return p;
        for (int i = start; i < end; i++) {
            if (c[i] == '/') {
                p.anchored = true;
                break;
            }
        }
        if (p.anchored && c[start] == '/') start++;
        if (start >= end) return p;

        ArrayList<int[]> rawParts = new ArrayList<>();
        int ps = start;
        for (int i = start; i <= end; i++) {
            if (i == end || c[i] == '/') {
                rawParts.add(Arrays.copyOfRange(c, ps, i));
                ps = i + 1;
            }
        }
        int np = rawParts.size();
        Tok[][] segs = new Tok[np][];
        boolean[] dstar = new boolean[np];
        for (int i = 0; i < np; i++) {
            ArrayList<Tok> toks = tokenize(rawParts.get(i));
            if (toks == null) return new Pat(); // matches nothing
            if (p.anchored && toks.size() == 2
                    && toks.get(0).type == T_STAR && toks.get(1).type == T_STAR) {
                dstar[i] = true;
                segs[i] = new Tok[0];
                continue;
            }
            ArrayList<Tok> merged = new ArrayList<>();
            for (Tok t : toks) {
                if (t.type == T_STAR && !merged.isEmpty()
                        && merged.get(merged.size() - 1).type == T_STAR) {
                    continue;
                }
                merged.add(t);
            }
            segs[i] = merged.toArray(new Tok[0]);
        }
        p.segs = segs;
        p.dstar = dstar;
        p.none = false;
        return p;
    }

    // Matches one pattern segment (no slashes) against one whole path part.
    static boolean segMatch(Tok[] t, int[] part) {
        int m = t.length, n = part.length;
        int p = 0, s = 0, starP = -1, starS = 0;
        while (s < n) {
            if (p < m && t[p].type == T_STAR) {
                starP = p;
                starS = s;
                p++;
            } else if (p < m && t[p].matches(part[s])) {
                p++;
                s++;
            } else if (starP >= 0) {
                p = starP + 1;
                starS++;
                s = starS;
            } else {
                return false;
            }
        }
        while (p < m && t[p].type == T_STAR) p++;
        return p == m;
    }

    static boolean patMatch(Pat p, int[][] parts, int k, boolean isFolder) {
        if (p.none) return false;
        if (p.folderOnly && !isFolder) return false;
        if (!p.anchored) {
            return segMatch(p.segs[0], parts[k - 1]);
        }
        int m = p.segs.length;
        boolean[] cur = new boolean[k + 1];
        cur[0] = true;
        for (int i = 0; i < m; i++) {
            boolean[] nxt = new boolean[k + 1];
            if (p.dstar[i]) {
                int first = -1;
                for (int j = 0; j <= k; j++) {
                    if (cur[j]) {
                        first = j;
                        break;
                    }
                }
                if (first < 0) return false;
                int from = (i == m - 1) ? first + 1 : first;
                for (int j = from; j <= k; j++) nxt[j] = true;
            } else {
                for (int j = 0; j < k; j++) {
                    if (cur[j] && segMatch(p.segs[i], parts[j])) nxt[j + 1] = true;
                }
            }
            cur = nxt;
        }
        return cur[k];
    }

    // Returns the number of the last matching pattern line, or 0 if none.
    static int lastMatch(Pat[] pats, int n, int[][] parts, int k, boolean isFolder) {
        int res = 0;
        for (int i = 1; i <= n; i++) {
            if (patMatch(pats[i], parts, k, isFolder)) res = i;
        }
        return res;
    }

    public static void main(String[] args) throws IOException {
        BufferedReader br = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        String first = br.readLine();
        while (first != null && first.trim().isEmpty()) first = br.readLine();
        int n = (first == null) ? 0 : Integer.parseInt(first.trim());

        Pat[] pats = new Pat[n + 1];
        for (int i = 1; i <= n; i++) {
            String line = br.readLine();
            if (line == null) line = "";
            pats[i] = compile(line);
        }

        Node root = new Node();
        StringBuilder out = new StringBuilder();
        String line;
        while ((line = br.readLine()) != null) {
            if (line.isEmpty()) continue;
            boolean folder = line.endsWith("/");
            String body = folder ? line.substring(0, line.length() - 1) : line;
            ArrayList<String> ps = new ArrayList<>();
            for (String x : body.split("/", -1)) {
                if (!x.isEmpty()) ps.add(x);
            }
            int k = ps.size();
            int[][] parts = new int[k][];
            for (int i = 0; i < k; i++) parts[i] = ps.get(i).codePoints().toArray();

            int ans = 0;
            boolean ignored = false;
            // Outermost containing folders first; the first ignored one decides.
            Node node = root;
            for (int j = 1; j < k; j++) {
                node = node.child(ps.get(j - 1));
                if (node.res < 0) node.res = lastMatch(pats, n, parts, j, true);
                if (node.res > 0 && !pats[node.res].negated) {
                    ans = node.res;
                    ignored = true;
                    break;
                }
            }
            if (!ignored) {
                ans = (k == 0) ? 0 : lastMatch(pats, n, parts, k, folder);
                ignored = ans > 0 && !pats[ans].negated;
            }
            out.append(ignored ? "I " : "K ").append(ans).append('\n');
        }
        System.out.print(out);
        System.out.flush();
    }
}
