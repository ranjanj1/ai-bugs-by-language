use std::collections::HashMap;
use std::io::{self, Read, Write};

// One matchable unit of a pattern part.
#[derive(Clone, Debug)]
enum Tok {
    Lit(char),
    Quest,
    Star,
    Class { neg: bool, ranges: Vec<(char, char)> },
}

enum PPart {
    GlobStar,
    Glob(Vec<Tok>),
}

struct Anch {
    parts: Vec<PPart>,
    has_gs: bool,
    // Number of non-** parts; a path needs at least this many parts.
    min_len: usize,
}

enum Kind {
    // Compared with the last part of the path only.
    Plain(Vec<Tok>),
    // Compared with the whole path, part by part.
    Anchored(Anch),
}

struct Pat {
    line: usize,
    negated: bool,
    folder_only: bool,
    kind: Kind,
}

fn single_matches(t: &Tok, c: char) -> bool {
    match t {
        Tok::Lit(x) => *x == c,
        Tok::Quest => true,
        Tok::Class { neg, ranges } => ranges.iter().any(|&(lo, hi)| lo <= c && c <= hi) != *neg,
        Tok::Star => false,
    }
}

// Glob match of one part (no slashes inside).
fn glob(toks: &[Tok], s: &[char]) -> bool {
    let m = toks.len();
    let n = s.len();
    let mut p = 0usize;
    let mut i = 0usize;
    let mut star: Option<(usize, usize)> = None;
    while i < n {
        if p < m && matches!(toks[p], Tok::Star) {
            star = Some((p, i));
            p += 1;
        } else if p < m && single_matches(&toks[p], s[i]) {
            p += 1;
            i += 1;
        } else if let Some((sp, si)) = star {
            p = sp + 1;
            i = si + 1;
            star = Some((sp, si + 1));
        } else {
            return false;
        }
    }
    while p < m && matches!(toks[p], Tok::Star) {
        p += 1;
    }
    p == m
}

// Reads the character at pos, honouring a backslash escape.
fn class_char(c: &[char], pos: usize) -> Option<(char, usize)> {
    if c[pos] == '\\' {
        if pos + 1 < c.len() {
            Some((c[pos + 1], pos + 2))
        } else {
            None
        }
    } else {
        Some((c[pos], pos + 1))
    }
}

// `pos` is the index just after '['. Returns the class and the index after ']'.
fn parse_class(c: &[char], mut pos: usize) -> Option<(Tok, usize)> {
    let mut neg = false;
    if pos < c.len() && (c[pos] == '!' || c[pos] == '^') {
        neg = true;
        pos += 1;
    }
    let mut ranges = Vec::new();
    let mut first = true;
    loop {
        if pos >= c.len() {
            return None;
        }
        if c[pos] == ']' && !first {
            pos += 1;
            break;
        }
        first = false;
        let (lo, np) = class_char(c, pos)?;
        pos = np;
        if pos + 1 < c.len() && c[pos] == '-' && c[pos + 1] != ']' {
            let (hi, np2) = class_char(c, pos + 1)?;
            pos = np2;
            if lo <= hi {
                ranges.push((lo, hi));
            }
        } else {
            ranges.push((lo, lo));
        }
    }
    Some((Tok::Class { neg, ranges }, pos))
}

fn tokenize(c: &[char]) -> Option<Vec<Tok>> {
    let mut out = Vec::new();
    let mut i = 0usize;
    while i < c.len() {
        match c[i] {
            '\\' => {
                if i + 1 < c.len() {
                    out.push(Tok::Lit(c[i + 1]));
                    i += 2;
                } else {
                    return None; // unused trailing backslash: matches nothing
                }
            }
            '*' => {
                if !matches!(out.last(), Some(Tok::Star)) {
                    out.push(Tok::Star);
                }
                i += 1;
            }
            '?' => {
                out.push(Tok::Quest);
                i += 1;
            }
            '[' => {
                let (t, np) = parse_class(c, i + 1)?; // unclosed: matches nothing
                out.push(t);
                i = np;
            }
            ch => {
                out.push(Tok::Lit(ch));
                i += 1;
            }
        }
    }
    Some(out)
}

// Returns None for lines that have no effect or never match.
fn compile(line_no: usize, raw: &str) -> Option<Pat> {
    let mut c: Vec<char> = raw.chars().collect();
    // Drop trailing spaces, except a space directly preceded by a backslash.
    while c.last() == Some(&' ') && !(c.len() >= 2 && c[c.len() - 2] == '\\') {
        c.pop();
    }
    if c.is_empty() || c[0] == '#' {
        return None;
    }
    let mut negated = false;
    if c[0] == '!' {
        negated = true;
        c.remove(0);
    }
    let mut folder_only = false;
    if c.last() == Some(&'/') {
        folder_only = true;
        c.pop();
    }
    if c.is_empty() {
        return None;
    }
    let anchored = c.contains(&'/');
    if anchored && c[0] == '/' {
        c.remove(0);
    }
    if c.is_empty() {
        return None;
    }
    if !anchored {
        let toks = tokenize(&c)?;
        return Some(Pat {
            line: line_no,
            negated,
            folder_only,
            kind: Kind::Plain(toks),
        });
    }
    let mut pp = Vec::new();
    for part in c.split(|ch| *ch == '/') {
        if part.len() == 2 && part[0] == '*' && part[1] == '*' {
            pp.push(PPart::GlobStar);
        } else {
            pp.push(PPart::Glob(tokenize(part)?));
        }
    }
    let has_gs = pp.iter().any(|p| matches!(p, PPart::GlobStar));
    let min_len = pp.iter().filter(|p| matches!(p, PPart::Glob(_))).count();
    Some(Pat {
        line: line_no,
        negated,
        folder_only,
        kind: Kind::Anchored(Anch {
            parts: pp,
            has_gs,
            min_len,
        }),
    })
}

fn anchored_match(a: &Anch, s: &[Vec<char>], dp: &mut Vec<bool>) -> bool {
    let pp = &a.parts;
    let m = pp.len();
    let k = s.len();
    if k < a.min_len {
        return false;
    }
    if !a.has_gs {
        if m != k {
            return false;
        }
        return pp.iter().zip(s.iter()).all(|(p, c)| match p {
            PPart::Glob(t) => glob(t, c),
            PPart::GlobStar => true,
        });
    }
    // Quick rejects: a plain first or last part must match the path's first or last part.
    if let PPart::Glob(t) = &pp[0] {
        if !glob(t, &s[0]) {
            return false;
        }
    }
    if let PPart::Glob(t) = &pp[m - 1] {
        if !glob(t, &s[k - 1]) {
            return false;
        }
    }
    // dp[i][j] (flat, row width k+1): pattern parts i.. match path parts j..
    let w = k + 1;
    dp.clear();
    dp.resize((m + 1) * w, false);
    dp[m * w + k] = true;
    for i in (0..m).rev() {
        for j in (0..=k).rev() {
            let val = match &pp[i] {
                PPart::GlobStar => {
                    if i == m - 1 {
                        // A trailing ** matches one or more parts.
                        j < k
                    } else {
                        // A ** followed by another part matches zero or more parts.
                        dp[(i + 1) * w + j] || (j < k && dp[i * w + j + 1])
                    }
                }
                PPart::Glob(t) => j < k && glob(t, &s[j]) && dp[(i + 1) * w + j + 1],
            };
            dp[i * w + j] = val;
        }
    }
    dp[0]
}

fn matches_pat(p: &Pat, parts: &[Vec<char>], is_folder: bool, dp: &mut Vec<bool>) -> bool {
    if p.folder_only && !is_folder {
        return false;
    }
    match &p.kind {
        Kind::Plain(t) => match parts.last() {
            Some(last) => glob(t, last),
            None => false,
        },
        Kind::Anchored(a) => anchored_match(a, parts, dp),
    }
}

// (ignored, deciding line number or 0). The last matching pattern decides.
fn decide(pats: &[Pat], parts: &[Vec<char>], is_folder: bool, dp: &mut Vec<bool>) -> (bool, usize) {
    let mut best: Option<&Pat> = None;
    for p in pats {
        if matches_pat(p, parts, is_folder, dp) {
            best = Some(p);
        }
    }
    match best {
        None => (false, 0),
        Some(p) => (!p.negated, p.line),
    }
}

fn main() {
    let mut buf = Vec::new();
    io::stdin().read_to_end(&mut buf).unwrap();
    let input = String::from_utf8_lossy(&buf);
    let mut lines: Vec<&str> = input
        .split('\n')
        .map(|l| l.strip_suffix('\r').unwrap_or(l))
        .collect();
    while lines.last().is_some_and(|l| l.is_empty()) {
        lines.pop();
    }
    if lines.is_empty() {
        return;
    }
    let n: usize = lines[0].trim().parse().unwrap_or(0);

    let mut pats = Vec::new();
    for i in 0..n {
        let raw = lines.get(1 + i).copied().unwrap_or("");
        if let Some(p) = compile(i + 1, raw) {
            pats.push(p);
        }
    }

    // Folder decisions depend only on the folder path, so cache them.
    let mut cache: HashMap<String, (bool, usize)> = HashMap::new();
    let mut dp: Vec<bool> = Vec::new();
    let mut out = String::new();

    for &line in lines.iter().skip(1 + n) {
        let (folder, body) = match line.strip_suffix('/') {
            Some(b) => (true, b),
            None => (false, line),
        };
        let parts: Vec<&str> = body.split('/').collect();
        let chars: Vec<Vec<char>> = parts.iter().map(|p| p.chars().collect()).collect();
        let k = parts.len();

        // Check containing folders from the outermost inwards.
        let mut ignored_by: Option<(bool, usize)> = None;
        let mut key = String::new();
        for j in 0..k - 1 {
            if j > 0 {
                key.push('/');
            }
            key.push_str(parts[j]);
            let dec = if let Some(d) = cache.get(&key).copied() {
                d
            } else {
                let d = decide(&pats, &chars[..=j], true, &mut dp);
                cache.insert(key.clone(), d);
                d
            };
            if dec.0 {
                ignored_by = Some(dec);
                break;
            }
        }

        let (ign, num) = match ignored_by {
            Some(d) => d,
            None => decide(&pats, &chars, folder, &mut dp),
        };
        out.push_str(if ign { "I " } else { "K " });
        out.push_str(&num.to_string());
        out.push('\n');
    }

    io::stdout().write_all(out.as_bytes()).unwrap();
}
