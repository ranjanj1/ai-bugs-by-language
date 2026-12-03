use std::io::{self, Read, Write};

enum Tok {
    Lit(char),
    Any,
    Star,
    Class { neg: bool, ranges: Vec<(char, char)> },
}

enum Seg {
    // An anchored path segment that is exactly "**".
    Star2,
    Glob(Vec<Tok>),
}

struct Pat {
    line_no: usize,
    negated: bool,
    dir_only: bool,
    anchored: bool,
    dead: bool,
    segs: Vec<Seg>,
}

fn tok_matches(t: &Tok, c: char) -> bool {
    match t {
        Tok::Lit(x) => *x == c,
        Tok::Any | Tok::Star => true,
        Tok::Class { neg, ranges } => {
            let inside = ranges.iter().any(|&(lo, hi)| lo <= c && c <= hi);
            inside != *neg
        }
    }
}

// Matches one pattern segment against one path part.
fn glob_match(toks: &[Tok], s: &[char]) -> bool {
    let mut p = 0usize;
    let mut i = 0usize;
    let mut star: Option<usize> = None;
    let mut mark = 0usize;
    while i < s.len() {
        if p < toks.len() {
            if let Tok::Star = toks[p] {
                star = Some(p);
                p += 1;
                mark = i;
                continue;
            }
            if tok_matches(&toks[p], s[i]) {
                p += 1;
                i += 1;
                continue;
            }
        }
        match star {
            Some(sp) => {
                p = sp + 1;
                mark += 1;
                i = mark;
            }
            None => return false,
        }
    }
    while p < toks.len() {
        if let Tok::Star = toks[p] {
            p += 1;
        } else {
            return false;
        }
    }
    true
}

// Reads one (possibly escaped) character inside a bracket expression.
fn read_item(seg: &[char], q: usize) -> Option<(char, usize)> {
    if seg[q] == '\\' {
        if q + 1 < seg.len() {
            Some((seg[q + 1], q + 2))
        } else {
            None
        }
    } else {
        Some((seg[q], q + 1))
    }
}

// Compiles one segment. None means the whole pattern matches nothing.
fn tokenize(seg: &[char]) -> Option<Vec<Tok>> {
    let n = seg.len();
    let mut toks: Vec<Tok> = Vec::new();
    let mut i = 0usize;
    while i < n {
        let c = seg[i];
        if c == '\\' {
            if i + 1 >= n {
                return None;
            }
            toks.push(Tok::Lit(seg[i + 1]));
            i += 2;
        } else if c == '*' {
            toks.push(Tok::Star);
            i += 1;
        } else if c == '?' {
            toks.push(Tok::Any);
            i += 1;
        } else if c == '[' {
            let mut q = i + 1;
            let mut neg = false;
            if q < n && (seg[q] == '!' || seg[q] == '^') {
                neg = true;
                q += 1;
            }
            let mut ranges: Vec<(char, char)> = Vec::new();
            let mut first = true;
            let mut closed = false;
            while q < n {
                if seg[q] == ']' && !first {
                    closed = true;
                    q += 1;
                    break;
                }
                first = false;
                let (lo, nq) = read_item(seg, q)?;
                q = nq;
                if q + 1 < n && seg[q] == '-' && seg[q + 1] != ']' {
                    let (hi, nq2) = read_item(seg, q + 1)?;
                    q = nq2;
                    ranges.push((lo, hi));
                } else {
                    ranges.push((lo, lo));
                }
            }
            if !closed {
                return None;
            }
            toks.push(Tok::Class { neg, ranges });
            i = q;
        } else {
            toks.push(Tok::Lit(c));
            i += 1;
        }
    }
    Some(toks)
}

// Adds the states reachable by an empty "**" (not the last segment).
fn closure(p: &Pat, mut s: u128) -> u128 {
    let m = p.segs.len();
    for i in 0..m {
        if i + 1 < m && (s >> i) & 1 == 1 {
            if let Seg::Star2 = p.segs[i] {
                s |= 1u128 << (i + 1);
            }
        }
    }
    s
}

// NFA step: state i means segments 0..i have consumed the parts so far.
// State m means the whole anchored pattern matched.
fn step(p: &Pat, s: u128, t: &[char]) -> u128 {
    let m = p.segs.len();
    let mut ns: u128 = 0;
    for i in 0..m {
        if (s >> i) & 1 == 0 {
            continue;
        }
        match &p.segs[i] {
            Seg::Star2 => {
                ns |= 1u128 << i;
                if i + 1 == m {
                    // A trailing "**" needs at least one part.
                    ns |= 1u128 << m;
                }
            }
            Seg::Glob(toks) => {
                if glob_match(toks, t) {
                    ns |= 1u128 << (i + 1);
                }
            }
        }
    }
    closure(p, ns)
}

// Parses one pattern line. None means the line has no effect.
fn parse_line(line_no: usize, raw: &[char]) -> Option<Pat> {
    // Drop trailing spaces, except a space that has a backslash right before it.
    let mut end = raw.len();
    while end > 0 && raw[end - 1] == ' ' && !(end >= 2 && raw[end - 2] == '\\') {
        end -= 1;
    }
    let s = &raw[..end];
    if s.is_empty() || s[0] == '#' {
        return None;
    }
    let (negated, mut p) = if s[0] == '!' { (true, &s[1..]) } else { (false, s) };
    if p.is_empty() {
        return None;
    }
    let mut dir_only = false;
    if p[p.len() - 1] == '/' {
        dir_only = true;
        p = &p[..p.len() - 1];
    }
    if p.is_empty() {
        return None;
    }
    let anchored = p.contains(&'/');
    let body: &[char] = if anchored && p[0] == '/' { &p[1..] } else { p };
    if body.is_empty() {
        return None;
    }
    let pieces: Vec<&[char]> = if anchored {
        body.split(|&c| c == '/').collect()
    } else {
        vec![body]
    };
    let mut dead = false;
    let mut segs: Vec<Seg> = Vec::new();
    for piece in pieces {
        if anchored && piece.len() == 2 && piece[0] == '*' && piece[1] == '*' {
            segs.push(Seg::Star2);
        } else {
            match tokenize(piece) {
                Some(t) => segs.push(Seg::Glob(t)),
                None => dead = true,
            }
        }
    }
    Some(Pat {
        line_no,
        negated,
        dir_only,
        anchored,
        dead,
        segs,
    })
}

// Decides one path. Returns (ignored, deciding line number; 0 if none).
// `parts` are the (start, end) ranges of the parts inside `path`.
fn decide(path: &[char], parts: &[(usize, usize)], folder: bool, pats: &[Pat]) -> (bool, usize) {
    let k = parts.len();
    let mut st: Vec<u128> = pats
        .iter()
        .map(|p| {
            if p.anchored && !p.dead {
                closure(p, 1u128)
            } else {
                0u128
            }
        })
        .collect();

    for j in 1..=k {
        let (a, b) = parts[j - 1];
        let t = &path[a..b];
        let is_last = j == k;
        // Prefixes are always folders; the path itself depends on its kind.
        let fflag = if is_last { folder } else { true };

        let mut best: Option<usize> = None;
        for (pi, p) in pats.iter().enumerate() {
            if p.dead {
                continue;
            }
            let hit = if p.anchored {
                st[pi] = step(p, st[pi], t);
                ((st[pi] >> p.segs.len()) & 1) == 1
            } else {
                match &p.segs[0] {
                    Seg::Glob(toks) => glob_match(toks, t),
                    Seg::Star2 => true,
                }
            };
            if hit && (!p.dir_only || fflag) {
                best = Some(pi);
            }
        }

        match best {
            Some(pi) => {
                let p = &pats[pi];
                if is_last {
                    return (!p.negated, p.line_no);
                } else if !p.negated {
                    // Outermost ignored folder decides for everything inside it.
                    return (true, p.line_no);
                }
            }
            None => {
                if is_last {
                    return (false, 0);
                }
            }
        }
    }
    (false, 0)
}

fn main() {
    let mut input = String::new();
    io::stdin()
        .read_to_string(&mut input)
        .expect("failed to read stdin");
    let lines: Vec<&str> = input.lines().collect();
    if lines.is_empty() {
        return;
    }

    let n: usize = lines[0].trim().parse().unwrap_or(0);

    let mut pats: Vec<Pat> = Vec::new();
    for i in 0..n {
        let line = lines.get(1 + i).copied().unwrap_or("");
        let chars: Vec<char> = line.chars().collect();
        if let Some(p) = parse_line(i + 1, &chars) {
            pats.push(p);
        }
    }

    let start = (1 + n).min(lines.len());
    let mut end = lines.len();
    while end > start && lines[end - 1].is_empty() {
        end -= 1;
    }

    let mut out = String::new();
    for line in &lines[start..end] {
        let chars: Vec<char> = line.chars().collect();
        let (folder, body): (bool, &[char]) = if chars.last() == Some(&'/') {
            (true, &chars[..chars.len() - 1])
        } else {
            (false, &chars[..])
        };

        let mut ranges: Vec<(usize, usize)> = Vec::new();
        let mut st = 0usize;
        for (idx, &c) in body.iter().enumerate() {
            if c == '/' {
                ranges.push((st, idx));
                st = idx + 1;
            }
        }
        ranges.push((st, body.len()));

        let (ignored, num) = decide(body, &ranges, folder, &pats);
        if ignored {
            out.push_str(&format!("I {}\n", num));
        } else {
            out.push_str(&format!("K {}\n", num));
        }
    }

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    lock.write_all(out.as_bytes()).expect("failed to write stdout");
    lock.flush().expect("failed to flush stdout");
}
