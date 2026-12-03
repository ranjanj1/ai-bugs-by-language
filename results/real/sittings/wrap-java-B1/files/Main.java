import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

public class Main {
    static final int LEFT = 0, RIGHT = 1, CENTER = 2, JUSTIFY = 3;
    static int width = 40;
    static int indA = 0, indB = 0;
    static int align = LEFT;
    static final StringBuilder out = new StringBuilder();
    static final List<int[]> para = new ArrayList<>();

    static int cw(int c) {
        if ((c >= 0x0300 && c <= 0x036F) || c == 0x200B || c == 0x200D
                || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x00AD) {
            return 0;
        }
        if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0x303E)
                || (c >= 0x3041 && c <= 0x33FF) || (c >= 0x3400 && c <= 0x4DBF)
                || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7A3)
                || (c >= 0xFF00 && c <= 0xFF60) || (c >= 0x1F300 && c <= 0x1F64F)) {
            return 2;
        }
        return 1;
    }

    static final class Ln {
        final List<String> ws = new ArrayList<>();
        int tw = 0; // sum of word widths (without gaps)
    }

    static void spaces(int n) {
        for (int i = 0; i < n; i++) out.append(' ');
    }

    /** Printable text of code points [from, to): soft hyphens removed. */
    static String strOf(int[] w, int from, int to) {
        StringBuilder sb = new StringBuilder();
        for (int i = from; i < to; i++) {
            if (w[i] != 0xAD) sb.appendCodePoint(w[i]);
        }
        return sb.toString();
    }

    static List<int[]> tokenize(String s) {
        List<int[]> res = new ArrayList<>();
        int[] cps = s.codePoints().toArray();
        int i = 0;
        while (i < cps.length) {
            while (i < cps.length && (cps[i] == ' ' || cps[i] == '\t')) i++;
            if (i >= cps.length) break;
            int j = i;
            while (j < cps.length && cps[j] != ' ' && cps[j] != '\t') j++;
            res.add(Arrays.copyOfRange(cps, i, j));
            i = j;
        }
        return res;
    }

    static void layout(List<int[]> words) {
        List<Ln> lines = new ArrayList<>();
        lines.add(new Ln());
        for (int[] w : words) {
            int len = w.length;
            int[] P = new int[len + 1]; // P[i] = width of w[0..i)
            for (int i = 0; i < len; i++) P[i + 1] = P[i] + cw(w[i]);
            int from = 0; // pending word is w[from..len)
            while (true) {
                int idx = lines.size() - 1;
                Ln cur = lines.get(idx);
                int room = width - (idx == 0 ? indA : indB);
                int n = cur.ws.size();
                int curW = n == 0 ? 0 : cur.tw + n - 1;
                int pwid = P[len] - P[from];
                int need = n == 0 ? pwid : curW + 1 + pwid;
                if (need <= room) {
                    cur.ws.add(strOf(w, from, len));
                    cur.tw += pwid;
                    break;
                }
                // Rule 1: split at the last usable soft hyphen.
                int sp = n == 0 ? 0 : curW + 1;
                int best = -1;
                for (int i = len - 1; i >= from; i--) {
                    if (w[i] == 0xAD) {
                        int pre = P[i] - P[from];
                        int suf = P[len] - P[i + 1];
                        if (pre > 0 && suf > 0 && sp + pre + 1 <= room) {
                            best = i;
                            break;
                        }
                    }
                }
                if (best >= 0) {
                    int pre = P[best] - P[from];
                    cur.ws.add(strOf(w, from, best) + "-");
                    cur.tw += pre + 1;
                    from = best + 1;
                    lines.add(new Ln());
                    continue;
                }
                // Rule 2: move the word to a new line.
                if (n > 0) {
                    lines.add(new Ln());
                    continue;
                }
                // Rule 3: take as many characters as fit (at least one).
                int take = from;
                while (take < len && P[take + 1] - P[from] <= room) take++;
                if (take == from) take = from + 1;
                while (take < len && P[take + 1] == P[take]) take++;
                cur.ws.add(strOf(w, from, take));
                cur.tw += P[take] - P[from];
                from = take;
                lines.add(new Ln());
                if (from >= len) break;
            }
        }
        while (!lines.isEmpty() && lines.get(lines.size() - 1).ws.isEmpty()) {
            lines.remove(lines.size() - 1);
        }

        int m = lines.size();
        for (int i = 0; i < m; i++) {
            Ln ln = lines.get(i);
            int indent = i == 0 ? indA : indB;
            int room = width - indent;
            int n = ln.ws.size();
            int gaps = n - 1;
            int free = room - (ln.tw + gaps);
            spaces(indent);
            boolean spread = align == JUSTIFY && i != m - 1 && n >= 2 && free >= 0;
            if (spread) {
                int totalGap = room - ln.tw;
                int base = totalGap / gaps;
                int extra = totalGap % gaps;
                boolean oddLine = ((i + 1) % 2) == 1;
                for (int g = 0; g < n; g++) {
                    out.append(ln.ws.get(g));
                    if (g < gaps) {
                        int add;
                        if (oddLine) {
                            add = g < extra ? 1 : 0;
                        } else {
                            add = g >= gaps - extra ? 1 : 0;
                        }
                        spaces(base + add);
                    }
                }
            } else {
                int pad = 0;
                if (align == RIGHT) {
                    pad = Math.max(0, free);
                } else if (align == CENTER) {
                    pad = Math.max(0, free) / 2;
                }
                spaces(pad);
                for (int g = 0; g < n; g++) {
                    if (g > 0) out.append(' ');
                    out.append(ln.ws.get(g));
                }
            }
            out.append('\n');
        }
    }

    static void preLine(String s) {
        int[] cps = s.codePoints().toArray();
        int[] ex = new int[cps.length * 8 + 1];
        int cnt = 0;
        int col = 0;
        for (int c : cps) {
            if (c == '\t') {
                int k = 8 - (col % 8);
                for (int j = 0; j < k; j++) ex[cnt++] = ' ';
                col += k;
            } else {
                ex[cnt++] = c;
                col += cw(c);
            }
        }
        int acc = 0;
        for (int i = 0; i < cnt; i++) {
            int c = ex[i];
            int w = cw(c);
            if (acc + w > width) break;
            acc += w;
            out.appendCodePoint(c);
        }
        out.append('\n');
    }

    static boolean isBlank(String s) {
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c != ' ' && c != '\t') return false;
        }
        return true;
    }

    static int parseNum(String s) {
        try {
            return Integer.parseInt(s);
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    static void flushPara() {
        if (!para.isEmpty()) {
            layout(para);
            para.clear();
        }
    }

    public static void main(String[] args) throws Exception {
        String all = new String(System.in.readAllBytes(), StandardCharsets.UTF_8);
        List<String> lines = new ArrayList<>();
        int start = 0;
        for (int i = 0; i < all.length(); i++) {
            if (all.charAt(i) == '\n') {
                lines.add(all.substring(start, i));
                start = i + 1;
            }
        }
        if (start < all.length()) lines.add(all.substring(start));

        boolean inPre = false;
        boolean lastBlank = false;
        for (String s : lines) {
            if (inPre) {
                if (s.equals(".end")) {
                    inPre = false;
                } else {
                    preLine(s);
                }
                continue;
            }
            if (isBlank(s)) {
                flushPara();
                if (!lastBlank) out.append('\n');
                lastBlank = true;
                continue;
            }
            lastBlank = false;
            if (s.charAt(0) == '.') {
                flushPara();
                String[] t = s.split("[ \\t]+");
                String cmd = t[0];
                boolean ok = true;
                if (cmd.equals(".width") && t.length == 2) {
                    int n = parseNum(t[1]);
                    if (n >= 5 && n <= 200) width = n;
                    else ok = false;
                } else if (cmd.equals(".indent") && t.length == 3) {
                    int a = parseNum(t[1]);
                    int b = parseNum(t[2]);
                    if (a >= 0 && b >= 0) {
                        indA = a;
                        indB = b;
                    } else {
                        ok = false;
                    }
                } else if (cmd.equals(".align") && t.length == 2) {
                    switch (t[1]) {
                        case "left": align = LEFT; break;
                        case "right": align = RIGHT; break;
                        case "center": align = CENTER; break;
                        case "justify": align = JUSTIFY; break;
                        default: ok = false;
                    }
                } else if (cmd.equals(".pre") && t.length == 1) {
                    inPre = true;
                } else if (cmd.equals(".break") && t.length == 1) {
                    // ends the paragraph only
                } else {
                    ok = false;
                }
                if (!ok) out.append("? ").append(s).append('\n');
                continue;
            }
            para.addAll(tokenize(s));
        }
        flushPara();

        byte[] bytes = out.toString().getBytes(StandardCharsets.UTF_8);
        System.out.write(bytes, 0, bytes.length);
        System.out.flush();
    }
}
