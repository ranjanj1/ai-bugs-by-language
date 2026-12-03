"use strict";
Object.defineProperty(exports, "__esModule", { value: true });
const SHY = "­";
// Width of a character given its code point.
function charWidth(cp) {
    if ((cp >= 0x0300 && cp <= 0x036f) ||
        cp === 0x200b ||
        cp === 0x200d ||
        (cp >= 0xfe00 && cp <= 0xfe0f) ||
        cp === 0x00ad) {
        return 0;
    }
    if ((cp >= 0x1100 && cp <= 0x115f) ||
        (cp >= 0x2e80 && cp <= 0x303e) ||
        (cp >= 0x3041 && cp <= 0x33ff) ||
        (cp >= 0x3400 && cp <= 0x4dbf) ||
        (cp >= 0x4e00 && cp <= 0x9fff) ||
        (cp >= 0xac00 && cp <= 0xd7a3) ||
        (cp >= 0xff00 && cp <= 0xff60) ||
        (cp >= 0x1f300 && cp <= 0x1f64f)) {
        return 2;
    }
    return 1;
}
function widthOfChar(ch) {
    return charWidth(ch.codePointAt(0));
}
// First index whose value is >= x in a sorted array.
function lowerBound(arr, x) {
    let lo = 0;
    let hi = arr.length;
    while (lo < hi) {
        const mid = (lo + hi) >> 1;
        if (arr[mid] < x)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}
const out = [];
let width = 40;
let indentFirst = 0;
let indentRest = 0;
let align = "left";
function indentOf(lineIdx) {
    return lineIdx === 0 ? indentFirst : indentRest;
}
// Lays out one paragraph (its lines already joined with spaces) and appends
// the resulting output lines to `out`.
function layoutParagraph(text) {
    const cs = Array.from(text);
    const n = cs.length;
    const cw = new Array(n);
    const P = new Array(n + 1);
    P[0] = 0;
    const shyPos = [];
    for (let i = 0; i < n; i++) {
        cw[i] = widthOfChar(cs[i]);
        P[i + 1] = P[i] + cw[i];
        if (cs[i] === SHY)
            shyPos.push(i);
    }
    // Words as [start, end) slices of cs.
    const words = [];
    let i = 0;
    while (i < n) {
        while (i < n && (cs[i] === " " || cs[i] === "\t"))
            i++;
        if (i >= n)
            break;
        const s = i;
        while (i < n && cs[i] !== " " && cs[i] !== "\t")
            i++;
        words.push([s, i]);
    }
    if (words.length === 0)
        return;
    // Printed text of cs[s, e): soft hyphens removed.
    const strip = (s, e) => {
        let r = "";
        for (let k = s; k < e; k++)
            if (cs[k] !== SHY)
                r += cs[k];
        return r;
    };
    const lines = [];
    let parts = [];
    let curW = 0;
    let lineIdx = 0;
    const finish = () => {
        lines.push({ parts, textWidth: curW, indent: indentOf(lineIdx) });
        parts = [];
        curW = 0;
        lineIdx++;
    };
    let qi = 0;
    while (qi < words.length) {
        const room = width - indentOf(lineIdx);
        const space = parts.length > 0 ? 1 : 0;
        const [s, e] = words[qi];
        const ww = P[e] - P[s];
        // The word fits on the current line.
        if (curW + space + ww <= room) {
            parts.push(strip(s, e));
            curW += space + ww;
            qi++;
            continue;
        }
        // Rule 1: split at the last soft hyphen whose front part fits with "-".
        // "Front fits" and "rest has width" both hold for a prefix of the soft
        // hyphens inside the word, so the last such one is found by binary search.
        let cut = -1;
        {
            const lo = lowerBound(shyPos, s);
            const hi = lowerBound(shyPos, e);
            const okAt = (k) => curW + space + (P[k] - P[s]) + 1 <= room && P[e] - P[k + 1] > 0;
            let l = lo;
            let h = hi - 1;
            let best = -1;
            while (l <= h) {
                const mid = (l + h) >> 1;
                if (okAt(shyPos[mid])) {
                    best = mid;
                    l = mid + 1;
                }
                else {
                    h = mid - 1;
                }
            }
            if (best >= 0 && P[shyPos[best]] - P[s] > 0)
                cut = shyPos[best];
        }
        if (cut >= 0) {
            const before = P[cut] - P[s];
            parts.push(strip(s, cut) + "-");
            curW += space + before + 1;
            finish();
            words[qi] = [cut + 1, e];
            continue;
        }
        // Rule 2: end the line if it already has words, then retry.
        if (parts.length > 0) {
            finish();
            continue;
        }
        // Rule 3: the word alone is too wide; take as many characters as fit
        // (at least one), plus zero-width characters right after them.
        let t = s;
        let tw = 0;
        while (t < e) {
            const w = cw[t];
            if (t > s && w !== 0 && tw + w > room)
                break;
            tw += w;
            t++;
        }
        parts.push(strip(s, t));
        curW = tw;
        finish();
        if (t < e) {
            words[qi] = [t, e];
        }
        else {
            qi++;
        }
    }
    if (parts.length > 0)
        finish();
    // Place each line in its room and emit it.
    for (let j = 0; j < lines.length; j++) {
        const ln = lines[j];
        const room = width - ln.indent;
        const free = Math.max(0, room - ln.textWidth);
        const isLast = j === lines.length - 1;
        const cnt = ln.parts.length;
        let lead = 0;
        if (align === "right")
            lead = free;
        else if (align === "center")
            lead = Math.floor(free / 2);
        let body;
        if (align === "justify" && !isLast && cnt > 1 && free > 0) {
            const gaps = cnt - 1;
            const base = Math.floor(free / gaps);
            const extra = free % gaps;
            body = ln.parts[0];
            for (let g = 0; g < gaps; g++) {
                let size = 1 + base;
                // Odd-numbered lines (1st, 3rd, ...) give the extra columns from the
                // left; even-numbered lines from the right.
                const plusHere = j % 2 === 0 ? g < extra : g >= gaps - extra;
                if (plusHere)
                    size++;
                body += " ".repeat(size) + ln.parts[g + 1];
            }
        }
        else {
            body = ln.parts.join(" ");
        }
        out.push(" ".repeat(ln.indent + lead) + body);
    }
}
// Prints one line of a .pre block: tabs expanded, then cut to the width.
function preLine(L) {
    const items = [];
    let col = 0;
    for (const ch of Array.from(L)) {
        if (ch === "\t") {
            const k = 8 - (col % 8);
            for (let m = 0; m < k; m++)
                items.push([" ", 1]);
            col += k;
        }
        else {
            const w = widthOfChar(ch);
            items.push([ch, w]);
            col += w;
        }
    }
    let total = 0;
    let res = "";
    for (const [ch, w] of items) {
        if (total + w > width)
            break;
        total += w;
        res += ch;
    }
    return res.split(SHY).join("");
}
function isInt(s) {
    return s !== undefined && /^[0-9]+$/.test(s);
}
function run(input) {
    const lines = input.split("\n");
    if (lines.length > 0 && lines[lines.length - 1] === "")
        lines.pop();
    let para = [];
    let prevBlank = false;
    let inPre = false;
    const flush = () => {
        if (para.length > 0) {
            layoutParagraph(para.join(" "));
            para = [];
        }
    };
    for (const L of lines) {
        if (inPre) {
            if (L === ".end") {
                inPre = false;
            }
            else {
                out.push(preLine(L));
            }
            continue;
        }
        if (/^[ \t]*$/.test(L)) {
            flush();
            if (!prevBlank)
                out.push("");
            prevBlank = true;
            continue;
        }
        prevBlank = false;
        if (L[0] === ".") {
            flush();
            const tok = L.split(/[ \t]+/).filter((t) => t !== "");
            const cmd = tok[0];
            let ok = false;
            if (cmd === ".width" && tok.length === 2 && isInt(tok[1])) {
                const v = Number(tok[1]);
                if (v >= 5 && v <= 200) {
                    width = v;
                    ok = true;
                }
            }
            else if (cmd === ".indent" && tok.length === 3 && isInt(tok[1]) && isInt(tok[2])) {
                indentFirst = Number(tok[1]);
                indentRest = Number(tok[2]);
                ok = true;
            }
            else if (cmd === ".align" &&
                tok.length === 2 &&
                (tok[1] === "left" || tok[1] === "right" || tok[1] === "center" || tok[1] === "justify")) {
                align = tok[1];
                ok = true;
            }
            else if (cmd === ".pre" && tok.length === 1) {
                inPre = true;
                ok = true;
            }
            else if (cmd === ".break" && tok.length === 1) {
                ok = true;
            }
            if (!ok)
                out.push("? " + L);
            continue;
        }
        para.push(L);
    }
    flush();
}
let data = "";
process.stdin.setEncoding("utf8");
process.stdin.on("data", (chunk) => {
    data += chunk;
});
process.stdin.on("end", () => {
    run(data);
    process.stdout.write(out.map((l) => l + "\n").join(""));
});
