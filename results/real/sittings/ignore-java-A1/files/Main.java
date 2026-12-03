import java.io.BufferedReader;
import java.io.BufferedWriter;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.io.PrintWriter;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;

public class Main {

    static final int LIT = 0, ANY = 1, STAR = 2, CLASS = 3;

    // One matcher token inside a single pattern segment (one part of a pattern).
    static final class Tok {
        final int kind;
        final int cp;        // LIT: the character
        final int[] ranges;  // CLASS: pairs (lo, hi), both inclusive
        final boolean neg;   // CLASS: negated

        Tok(int kind, int cp, int[] ranges, boolean neg) {
            this.kind = kind;
            this.cp = cp;
            this.ranges = ranges;
            this.neg = neg;
        }
    }

    static final class Pat {
        int lineNo;
        boolean negated;
        boolean folderOnly;
        boolean anchored;
        boolean hasDouble;
        Tok[][] segs;
        boolean[] dbl;      // segs[i] is exactly "**" (only meaningful when anchored)
    }

    static final class Dec {
        final boolean ign;
        final int line;     // 0 when no pattern matched

        Dec(boolean ign, int line) {
            this.ign = ign;
            this.line = line;
        }
    }

    // Trie node: one node per folder prefix of paths. Caches decisions.
    static final class Node {
        HashMap<String, Node> kids;
        Dec folderDec;
        Dec fileDec;
    }

    static final List<Pat> pats = new ArrayList<>();

    public static void main(String[] args) throws IOException {
        BufferedReader br = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));

        String first = br.readLine();
        while (first != null && first.replace("﻿", "").trim().isEmpty()) {
            first = br.readLine();
        }
        if (first == null) {
            return;
        }
        int n = Integer.parseInt(first.replace("﻿", "").trim());

        for (int i = 1; i <= n; i++) {
            String line = br.readLine();
            if (line == null) {
                line = "";
            }
            Pat p = parsePattern(i, line);
            if (p != null) {
                pats.add(p);
            }
        }

        Node root = new Node();
        StringBuilder sb = new StringBuilder();
        String line;
        while ((line = br.readLine()) != null) {
            if (line.isEmpty()) {
                continue;
            }
            sb.append(processPath(line, root)).append('\n');
        }

        PrintWriter out = new PrintWriter(new BufferedWriter(new OutputStreamWriter(System.out, StandardCharsets.UTF_8)));
        out.print(sb);
        out.flush();
    }

    // Returns null when the line has no effect or its pattern matches nothing.
    static Pat parsePattern(int lineNo, String line) {
        int[] s = line.codePoints().toArray();
        int len = s.length;
        // Drop trailing spaces, except a space that has a backslash right before it.
        while (len > 0 && s[len - 1] == ' ' && !(len >= 2 && s[len - 2] == '\\')) {
            len--;
        }
        if (len == 0 || s[0] == '#') {
            return null;
        }
        int st = 0;
        boolean negated = false;
        if (s[0] == '!') {
            negated = true;
            st = 1;
        }
        int end = len;
        if (end <= st) {
            return null;
        }
        boolean folderOnly = false;
        if (s[end - 1] == '/') {
            folderOnly = true;
            end--;
        }
        if (end <= st) {
            return null;
        }
        boolean anchored = false;
        for (int i = st; i < end; i++) {
            if (s[i] == '/') {
                anchored = true;
                break;
            }
        }
        if (anchored && s[st] == '/') {
            st++;
        }
        if (end <= st) {
            return null;
        }

        List<Tok[]> list = new ArrayList<>();
        int segStart = st;
        for (int i = st; i <= end; i++) {
            if (i == end || s[i] == '/') {
                Tok[] t = tokenize(s, segStart, i);
                if (t == null) {
                    return null; // invalid pattern: matches nothing
                }
                list.add(t);
                segStart = i + 1;
            }
        }

        Pat p = new Pat();
        p.lineNo = lineNo;
        p.negated = negated;
        p.folderOnly = folderOnly;
        p.anchored = anchored;
        p.segs = list.toArray(new Tok[0][]);
        p.dbl = new boolean[p.segs.length];
        for (int i = 0; i < p.segs.length; i++) {
            Tok[] t = p.segs[i];
            if (t.length == 2 && t[0].kind == STAR && t[1].kind == STAR) {
                p.dbl[i] = true;
                p.hasDouble = true;
            }
        }
        return p;
    }

    // Tokenizes s[from..to). Returns null if the segment is invalid
    // (unused trailing backslash, or a '[' without a closing ']').
    static Tok[] tokenize(int[] s, int from, int to) {
        ArrayList<Tok> out = new ArrayList<>();
        int i = from;
        while (i < to) {
            int c = s[i];
            if (c == '\\') {
                if (i + 1 >= to) {
                    return null;
                }
                out.add(new Tok(LIT, s[i + 1], null, false));
                i += 2;
            } else if (c == '*') {
                out.add(new Tok(STAR, 0, null, false));
                i++;
            } else if (c == '?') {
                out.add(new Tok(ANY, 0, null, false));
                i++;
            } else if (c == '[') {
                int j = i + 1;
                boolean neg = false;
                if (j < to && (s[j] == '!' || s[j] == '^')) {
                    neg = true;
                    j++;
                }
                int cap = to - j;
                int[] ecp = new int[cap];
                boolean[] eesc = new boolean[cap];
                int ne = 0;
                boolean closed = false;
                boolean first = true;
                while (j < to) {
                    if (s[j] == ']' && !first) {
                        closed = true;
                        j++;
                        break;
                    }
                    if (s[j] == '\\') {
                        if (j + 1 >= to) {
                            return null;
                        }
                        ecp[ne] = s[j + 1];
                        eesc[ne] = true;
                        ne++;
                        j += 2;
                    } else {
                        ecp[ne] = s[j];
                        eesc[ne] = false;
                        ne++;
                        j++;
                    }
                    first = false;
                }
                if (!closed) {
                    return null;
                }
                int[] r = new int[2 * ne];
                int nr = 0;
                int k = 0;
                while (k < ne) {
                    // An unescaped '-' between two elements (not first, not last) is a range operator.
                    if (k + 2 < ne && !eesc[k + 1] && ecp[k + 1] == '-') {
                        if (ecp[k] <= ecp[k + 2]) {
                            r[nr++] = ecp[k];
                            r[nr++] = ecp[k + 2];
                        }
                        k += 3;
                    } else {
                        r[nr++] = ecp[k];
                        r[nr++] = ecp[k];
                        k++;
                    }
                }
                out.add(new Tok(CLASS, 0, Arrays.copyOf(r, nr), neg));
                i = j;
            } else {
                out.add(new Tok(LIT, c, null, false));
                i++;
            }
        }
        return out.toArray(new Tok[0]);
    }

    static boolean one(Tok t, int c) {
        if (t.kind == LIT) {
            return c == t.cp;
        }
        if (t.kind == ANY) {
            return true;
        }
        boolean in = false;
        for (int r = 0; r < t.ranges.length; r += 2) {
            if (c >= t.ranges[r] && c <= t.ranges[r + 1]) {
                in = true;
                break;
            }
        }
        return in != t.neg;
    }

    // Glob match of one pattern segment against one whole part.
    static boolean segMatch(Tok[] t, int[] s) {
        int ti = 0, si = 0, starT = -1, starS = 0;
        while (si < s.length) {
            if (ti < t.length && t[ti].kind == STAR) {
                starT = ti;
                starS = si;
                ti++;
            } else if (ti < t.length && one(t[ti], s[si])) {
                ti++;
                si++;
            } else if (starT >= 0) {
                ti = starT + 1;
                starS++;
                si = starS;
            } else {
                return false;
            }
        }
        while (ti < t.length && t[ti].kind == STAR) {
            ti++;
        }
        return ti == t.length;
    }

    // Anchored pattern against the first L parts of a path.
    static boolean anchoredMatch(Pat p, int[][] cp, int L) {
        int m = p.segs.length;
        if (!p.hasDouble) {
            if (m != L) {
                return false;
            }
            for (int i = 0; i < m; i++) {
                if (!segMatch(p.segs[i], cp[i])) {
                    return false;
                }
            }
            return true;
        }
        // next[pos] = segments s+1.. match parts pos..L-1
        boolean[] next = new boolean[L + 2];
        next[L] = true;
        for (int s = m - 1; s >= 0; s--) {
            boolean[] cur = new boolean[L + 2];
            if (p.dbl[s]) {
                if (s == m - 1) {
                    // last "**": one or more parts
                    for (int pos = 0; pos < L; pos++) {
                        cur[pos] = true;
                    }
                } else {
                    // zero or more parts
                    for (int pos = L; pos >= 0; pos--) {
                        cur[pos] = next[pos] || cur[pos + 1];
                    }
                }
            } else {
                for (int pos = 0; pos < L; pos++) {
                    cur[pos] = next[pos + 1] && segMatch(p.segs[s], cp[pos]);
                }
            }
            next = cur;
        }
        return next[0];
    }

    // Last matching pattern decides. Returns ign=false,line=0 if none matches.
    static Dec decide(int[][] cp, int L, boolean isFolder) {
        boolean ign = false;
        int line = 0;
        for (Pat p : pats) {
            if (p.folderOnly && !isFolder) {
                continue;
            }
            boolean m;
            if (p.anchored) {
                m = anchoredMatch(p, cp, L);
            } else {
                m = segMatch(p.segs[0], cp[L - 1]);
            }
            if (m) {
                ign = !p.negated;
                line = p.lineNo;
            }
        }
        return new Dec(ign, line);
    }

    static Node child(Node n, String part) {
        if (n.kids == null) {
            n.kids = new HashMap<>();
        }
        Node c = n.kids.get(part);
        if (c == null) {
            c = new Node();
            n.kids.put(part, c);
        }
        return c;
    }

    static Dec folderDec(Node n, int[][] cp, int depth) {
        if (n.folderDec == null) {
            n.folderDec = decide(cp, depth, true);
        }
        return n.folderDec;
    }

    static Dec fileDec(Node n, int[][] cp, int depth) {
        if (n.fileDec == null) {
            n.fileDec = decide(cp, depth, false);
        }
        return n.fileDec;
    }

    static String processPath(String raw, Node root) {
        boolean isFolder = raw.endsWith("/");
        String path = isFolder ? raw.substring(0, raw.length() - 1) : raw;
        if (path.isEmpty()) {
            return "K 0";
        }
        String[] parts = path.split("/", -1);
        int k = parts.length;
        int[][] cp = new int[k][];
        for (int i = 0; i < k; i++) {
            cp[i] = parts[i].codePoints().toArray();
        }
        // Outermost containing folder first; if it is ignored, the path is ignored by its decider.
        Node cur = root;
        for (int i = 0; i < k - 1; i++) {
            cur = child(cur, parts[i]);
            Dec d = folderDec(cur, cp, i + 1);
            if (d.ign) {
                return "I " + d.line;
            }
        }
        cur = child(cur, parts[k - 1]);
        Dec d = isFolder ? folderDec(cur, cp, k) : fileDec(cur, cp, k);
        return (d.ign ? "I " : "K ") + d.line;
    }
}
