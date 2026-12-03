use std::cmp::Ordering;
use std::collections::HashMap;
use std::io::{self, Read, Write};

// ---------------------------------------------------------------------------
// Versions
// ---------------------------------------------------------------------------

#[derive(Clone, Debug)]
struct Ver {
    maj: u128,
    min: u128,
    pat: u128,
    pre: Vec<String>, // empty = no pre-release
}

fn cmp_id(x: &str, y: &str) -> Ordering {
    let xn = x.bytes().all(|c| c.is_ascii_digit());
    let yn = y.bytes().all(|c| c.is_ascii_digit());
    match (xn, yn) {
        (true, true) => x.len().cmp(&y.len()).then_with(|| x.cmp(y)),
        (true, false) => Ordering::Less,
        (false, true) => Ordering::Greater,
        (false, false) => x.cmp(y),
    }
}

fn cmp_pre(a: &[String], b: &[String]) -> Ordering {
    match (a.is_empty(), b.is_empty()) {
        (true, true) => return Ordering::Equal,
        (true, false) => return Ordering::Greater,
        (false, true) => return Ordering::Less,
        _ => {}
    }
    for (x, y) in a.iter().zip(b.iter()) {
        let c = cmp_id(x, y);
        if c != Ordering::Equal {
            return c;
        }
    }
    a.len().cmp(&b.len())
}

fn cmp_ver(a: &Ver, b: &Ver) -> Ordering {
    a.maj
        .cmp(&b.maj)
        .then(a.min.cmp(&b.min))
        .then(a.pat.cmp(&b.pat))
        .then_with(|| cmp_pre(&a.pre, &b.pre))
}

fn plain(a: u128, b: u128, c: u128) -> Ver {
    Ver { maj: a, min: b, pat: c, pre: Vec::new() }
}

fn zero(mut v: Ver) -> Ver {
    v.pre = vec!["0".to_string()];
    v
}

fn parse_ids(s: &str, allow_leading_zero: bool) -> Option<Vec<String>> {
    let mut out = Vec::new();
    for part in s.split('.') {
        if part.is_empty() {
            return None;
        }
        if !part.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'-') {
            return None;
        }
        let digits = part.bytes().all(|c| c.is_ascii_digit());
        if digits && !allow_leading_zero && part.len() > 1 && part.starts_with('0') {
            return None;
        }
        out.push(part.to_string());
    }
    Some(out)
}

// A partial version. pre is only non-empty when all three numbers are present.
struct Partial {
    maj: Option<u128>,
    min: Option<u128>,
    pat: Option<u128>,
    pre: Vec<String>,
}

fn is_full(p: &Partial) -> bool {
    p.maj.is_some() && p.min.is_some() && p.pat.is_some()
}

// Parses [v]x[.y[.z]][-pre][+build]. Wildcards (x, X, *) make all later parts
// missing; later parts are still checked for syntax but ignored.
fn parse_partial(s: &str) -> Option<Partial> {
    let b = s.as_bytes();
    let n = b.len();
    let mut i = 0usize;
    if i < n && b[i] == b'v' {
        i += 1;
    }
    let mut vals: Vec<Option<u128>> = Vec::new();
    loop {
        if i >= n {
            return None;
        }
        let c = b[i];
        if c == b'x' || c == b'X' || c == b'*' {
            vals.push(None);
            i += 1;
        } else if c.is_ascii_digit() {
            let st = i;
            while i < n && b[i].is_ascii_digit() {
                i += 1;
            }
            let digits = &s[st..i];
            if digits.len() > 30 || (digits.len() > 1 && digits.starts_with('0')) {
                return None;
            }
            vals.push(Some(digits.parse::<u128>().ok()?));
        } else {
            return None;
        }
        if i < n && b[i] == b'.' {
            if vals.len() == 3 {
                return None;
            }
            i += 1;
        } else {
            break;
        }
    }
    let mut pre: Vec<String> = Vec::new();
    let mut has_build = false;
    if i < n && b[i] == b'-' {
        i += 1;
        let st = i;
        while i < n && b[i] != b'+' {
            i += 1;
        }
        pre = parse_ids(&s[st..i], false)?;
    }
    if i < n && b[i] == b'+' {
        i += 1;
        parse_ids(&s[i..], true)?;
        has_build = true;
        i = n;
    }
    if i != n {
        return None;
    }
    let maj = vals[0];
    let min = if maj.is_some() && vals.len() > 1 { vals[1] } else { None };
    let pat = if min.is_some() && vals.len() > 2 { vals[2] } else { None };
    if (!pre.is_empty() || has_build) && !(maj.is_some() && min.is_some() && pat.is_some()) {
        return None;
    }
    Some(Partial { maj, min, pat, pre })
}

// A full version for ADD / CMP / SORT / FIT lists: no v, no wildcards.
fn parse_full(s: &str) -> Option<Ver> {
    if s.starts_with('v') {
        return None;
    }
    let p = parse_partial(s)?;
    Some(Ver {
        maj: p.maj?,
        min: p.min?,
        pat: p.pat?,
        pre: p.pre,
    })
}

// ---------------------------------------------------------------------------
// Ranges
// ---------------------------------------------------------------------------

#[derive(Clone, Copy, PartialEq, Eq)]
enum Op {
    Plain,
    Eq,
    Gt,
    Ge,
    Lt,
    Le,
    Tilde,
    Caret,
}

enum Bound {
    Ge(Ver),
    Gt(Ver),
    Le(Ver),
    Lt(Ver),
    Never,
}

impl Bound {
    fn holds(&self, v: &Ver) -> bool {
        match self {
            Bound::Ge(x) => cmp_ver(v, x) != Ordering::Less,
            Bound::Gt(x) => cmp_ver(v, x) == Ordering::Greater,
            Bound::Le(x) => cmp_ver(v, x) != Ordering::Greater,
            Bound::Lt(x) => cmp_ver(v, x) == Ordering::Less,
            Bound::Never => false,
        }
    }
}

struct Alt {
    bounds: Vec<Bound>,
    anchors: Vec<(u128, u128, u128)>, // written versions with pre: (major, minor, patch)
}

impl Alt {
    fn matches(&self, v: &Ver) -> bool {
        if !self.bounds.iter().all(|b| b.holds(v)) {
            return false;
        }
        if v.pre.is_empty() {
            return true;
        }
        self.anchors
            .iter()
            .any(|&(a, b, c)| a == v.maj && b == v.min && c == v.pat)
    }
}

struct Range {
    alts: Vec<Alt>,
}

fn fits(r: &Range, v: &Ver) -> bool {
    r.alts.iter().any(|a| a.matches(v))
}

// Lower version of a partial: missing parts are 0 (pre kept if any).
fn lower_ver(p: &Partial) -> Ver {
    Ver {
        maj: p.maj.unwrap_or(0),
        min: p.min.unwrap_or(0),
        pat: p.pat.unwrap_or(0),
        pre: p.pre.clone(),
    }
}

// Plain version just past the range given by the partial (next minor, or next major
// when the minor is missing).
fn next_ver(p: &Partial) -> Ver {
    let mj = p.maj.unwrap_or(0);
    match p.min {
        None => plain(mj + 1, 0, 0),
        Some(mn) => plain(mj, mn + 1, 0),
    }
}

fn anchor_of(p: &Partial) -> Option<(u128, u128, u128)> {
    match (p.maj, p.min, p.pat) {
        (Some(a), Some(b), Some(c)) if !p.pre.is_empty() => Some((a, b, c)),
        _ => None,
    }
}

fn add_cond(alt: &mut Alt, op: Op, p: &Partial) {
    if let Some(a) = anchor_of(p) {
        alt.anchors.push(a);
    }
    let mj = match p.maj {
        Some(x) => x,
        None => {
            // missing major: everything, except > and < which hold for nothing
            if op == Op::Gt || op == Op::Lt {
                alt.bounds.push(Bound::Never);
            }
            return;
        }
    };
    let full = is_full(p);
    let lo = lower_ver(p);
    let next = next_ver(p);
    match op {
        Op::Plain | Op::Eq => {
            if full {
                alt.bounds.push(Bound::Ge(lo.clone()));
                alt.bounds.push(Bound::Le(lo));
            } else {
                alt.bounds.push(Bound::Ge(lo));
                alt.bounds.push(Bound::Lt(zero(next)));
            }
        }
        Op::Gt => {
            if full {
                alt.bounds.push(Bound::Gt(lo));
            } else {
                alt.bounds.push(Bound::Ge(next));
            }
        }
        Op::Ge => {
            alt.bounds.push(Bound::Ge(lo));
        }
        Op::Lt => {
            if full {
                alt.bounds.push(Bound::Lt(lo));
            } else {
                alt.bounds.push(Bound::Lt(zero(lo)));
            }
        }
        Op::Le => {
            if full {
                alt.bounds.push(Bound::Le(lo));
            } else {
                alt.bounds.push(Bound::Lt(zero(next)));
            }
        }
        Op::Tilde => {
            alt.bounds.push(Bound::Ge(lo));
            alt.bounds.push(Bound::Lt(zero(next)));
        }
        Op::Caret => {
            let mn = p.min;
            let pt = p.pat;
            let upper = if mj > 0 || mn.is_none() {
                zero(plain(mj + 1, 0, 0))
            } else if full {
                let m = mn.unwrap_or(0);
                if m > 0 {
                    zero(plain(0, m + 1, 0))
                } else {
                    zero(plain(0, 0, pt.unwrap_or(0) + 1))
                }
            } else {
                zero(plain(0, mn.unwrap_or(0) + 1, 0))
            };
            alt.bounds.push(Bound::Ge(lo));
            alt.bounds.push(Bound::Lt(upper));
        }
    }
}

fn add_hyphen(alt: &mut Alt, a: &Partial, b: &Partial) {
    if a.maj.is_some() {
        alt.bounds.push(Bound::Ge(lower_ver(a)));
        if let Some(x) = anchor_of(a) {
            alt.anchors.push(x);
        }
    }
    if b.maj.is_some() {
        if is_full(b) {
            alt.bounds.push(Bound::Le(lower_ver(b)));
            if let Some(x) = anchor_of(b) {
                alt.anchors.push(x);
            }
        } else {
            alt.bounds.push(Bound::Lt(zero(next_ver(b))));
        }
    }
}

fn split_op(t: &str) -> (Op, &str) {
    if let Some(r) = t.strip_prefix("<=") {
        return (Op::Le, r);
    }
    if let Some(r) = t.strip_prefix(">=") {
        return (Op::Ge, r);
    }
    if let Some(r) = t.strip_prefix('<') {
        return (Op::Lt, r);
    }
    if let Some(r) = t.strip_prefix('>') {
        return (Op::Gt, r);
    }
    if let Some(r) = t.strip_prefix('=') {
        return (Op::Eq, r);
    }
    if let Some(r) = t.strip_prefix('~') {
        return (Op::Tilde, r);
    }
    if let Some(r) = t.strip_prefix('^') {
        return (Op::Caret, r);
    }
    (Op::Plain, t)
}

fn parse_alt(s: &str) -> Option<Alt> {
    let toks: Vec<&str> = s.split_whitespace().collect();
    let mut alt = Alt {
        bounds: Vec::new(),
        anchors: Vec::new(),
    };
    let mut i = 0usize;
    while i < toks.len() {
        if i + 1 < toks.len() && toks[i + 1] == "-" {
            // hyphen range: a - b
            if i + 2 >= toks.len() {
                return None;
            }
            let a = parse_partial(toks[i])?;
            let b = parse_partial(toks[i + 2])?;
            add_hyphen(&mut alt, &a, &b);
            i += 3;
        } else {
            let (op, rest) = split_op(toks[i]);
            if rest.is_empty() {
                // operator and version separated by spaces
                if i + 1 >= toks.len() {
                    return None;
                }
                let p = parse_partial(toks[i + 1])?;
                add_cond(&mut alt, op, &p);
                i += 2;
            } else {
                let p = parse_partial(rest)?;
                add_cond(&mut alt, op, &p);
                i += 1;
            }
        }
    }
    Some(alt)
}

fn parse_range(s: &str) -> Option<Range> {
    let mut alts = Vec::new();
    for part in s.split("||") {
        alts.push(parse_alt(part)?);
    }
    Some(Range { alts })
}

// ---------------------------------------------------------------------------
// Package database
// ---------------------------------------------------------------------------

struct Rel {
    ver: Ver,
    text: String,
    deps: Vec<(usize, Range)>,
}

struct Db {
    ids: HashMap<String, usize>,
    names: Vec<String>,
    rels: Vec<Vec<Rel>>,
}

impl Db {
    fn new() -> Db {
        Db {
            ids: HashMap::new(),
            names: Vec::new(),
            rels: Vec::new(),
        }
    }

    fn intern(&mut self, name: &str) -> usize {
        if let Some(&i) = self.ids.get(name) {
            return i;
        }
        let i = self.names.len();
        self.names.push(name.to_string());
        self.rels.push(Vec::new());
        self.ids.insert(name.to_string(), i);
        i
    }
}

// ---------------------------------------------------------------------------
// Solver
// ---------------------------------------------------------------------------

// Releases of a package in preference order: highest version first,
// among equal versions the one added last first.
fn pref_order(rels: &[Rel]) -> Vec<usize> {
    let mut idx: Vec<usize> = (0..rels.len()).collect();
    idx.sort_by(|&a, &b| cmp_ver(&rels[b].ver, &rels[a].ver).then(b.cmp(&a)));
    idx
}

fn needed_set(db: &Db, qreq: &[(usize, Range)], assign: &[Option<usize>]) -> Vec<bool> {
    let mut need = vec![false; db.names.len()];
    for (q, _) in qreq {
        need[*q] = true;
    }
    for (d, a) in assign.iter().enumerate() {
        if let Some(k) = *a {
            for (y, _) in &db.rels[d][k].deps {
                need[*y] = true;
            }
        }
    }
    need
}

// Releases of `id` that are consistent with everything decided so far.
fn candidates(
    db: &Db,
    qreq: &[(usize, Range)],
    assign: &[Option<usize>],
    id: usize,
) -> Vec<usize> {
    let mut reqs: Vec<&Range> = Vec::new();
    for (q, r) in qreq {
        if *q == id {
            reqs.push(r);
        }
    }
    for (d, a) in assign.iter().enumerate() {
        if let Some(k) = *a {
            for (y, r) in &db.rels[d][k].deps {
                if *y == id {
                    reqs.push(r);
                }
            }
        }
    }
    let mut out = Vec::new();
    'next: for (j, rel) in db.rels[id].iter().enumerate() {
        for &r in &reqs {
            if !fits(r, &rel.ver) {
                continue 'next;
            }
        }
        for (y, r) in &rel.deps {
            let y = *y;
            if y == id {
                // self dependency: this release must satisfy its own range
                if !fits(r, &rel.ver) {
                    continue 'next;
                }
            } else if let Some(w) = assign[y] {
                if !fits(r, &db.rels[y][w].ver) {
                    continue 'next;
                }
            } else if !db.rels[y].iter().any(|x| fits(r, &x.ver)) {
                continue 'next;
            }
        }
        out.push(j);
    }
    out
}

// Feasibility: can the current partial assignment be completed?
fn dfs(db: &Db, qreq: &[(usize, Range)], assign: &mut [Option<usize>]) -> bool {
    let need = needed_set(db, qreq, assign);
    let mut best: Option<(usize, Vec<usize>)> = None;
    for id in 0..need.len() {
        if !need[id] || assign[id].is_some() {
            continue;
        }
        let c = candidates(db, qreq, assign, id);
        if c.is_empty() {
            return false;
        }
        let better = match &best {
            None => true,
            Some((_, b)) => c.len() < b.len(),
        };
        if better {
            best = Some((id, c));
        }
    }
    let (id, cands) = match best {
        None => return true,
        Some(b) => b,
    };
    for j in cands {
        assign[id] = Some(j);
        if dfs(db, qreq, assign) {
            return true;
        }
    }
    assign[id] = None;
    false
}

fn solve(db: &Db, qreq: &[(usize, Range)]) -> Option<String> {
    let n = db.names.len();
    let mut probe: Vec<Option<usize>> = vec![None; n];
    if !dfs(db, qreq, &mut probe) {
        return None;
    }
    let mut assign: Vec<Option<usize>> = vec![None; n];
    loop {
        // smallest name (ASCII) that is needed and not decided yet
        let need = needed_set(db, qreq, &assign);
        let mut target: Option<usize> = None;
        for id in 0..n {
            if !need[id] || assign[id].is_some() {
                continue;
            }
            target = match target {
                None => Some(id),
                Some(t) => {
                    if db.names[id] < db.names[t] {
                        Some(id)
                    } else {
                        Some(t)
                    }
                }
            };
        }
        let id = match target {
            None => break,
            Some(t) => t,
        };
        let cset = candidates(db, qreq, &assign, id);
        let mut chosen: Option<usize> = None;
        for j in pref_order(&db.rels[id]) {
            if !cset.contains(&j) {
                continue;
            }
            let mut trial = assign.clone();
            trial[id] = Some(j);
            if dfs(db, qreq, &mut trial) {
                chosen = Some(j);
                break;
            }
        }
        match chosen {
            Some(j) => assign[id] = Some(j),
            None => return None,
        }
    }
    let mut items: Vec<(String, String)> = Vec::new();
    for id in 0..n {
        if let Some(j) = assign[id] {
            items.push((db.names[id].clone(), db.rels[id][j].text.clone()));
        }
    }
    items.sort_by(|a, b| a.0.cmp(&b.0));
    let parts: Vec<String> = items
        .iter()
        .map(|(nm, v)| format!("{} {}", nm, v))
        .collect();
    Some(parts.join(", "))
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

// Returns the first whitespace-delimited word and the remainder of the string.
fn take_word(s: &str) -> (&str, &str) {
    let s = s.trim_start();
    match s.find(char::is_whitespace) {
        Some(i) => (&s[..i], &s[i..]),
        None => (s, ""),
    }
}

fn add_cmd(db: &mut Db, rest: &str) -> bool {
    let (name, r1) = take_word(rest);
    let (vtext, r2) = take_word(r1);
    if name.is_empty() || vtext.is_empty() {
        return false;
    }
    let ver = match parse_full(vtext) {
        Some(v) => v,
        None => return false,
    };
    let mut deps: Vec<(String, Range)> = Vec::new();
    let ds = r2.trim();
    if !ds.is_empty() {
        for item in ds.split(';') {
            let (dn, dr) = take_word(item);
            let dr = dr.trim();
            if dn.is_empty() || dr.is_empty() {
                return false;
            }
            match parse_range(dr) {
                Some(rg) => deps.push((dn.to_string(), rg)),
                None => return false,
            }
        }
    }
    let id = db.intern(name);
    let mut dep_ids: Vec<(usize, Range)> = Vec::new();
    for (dn, rg) in deps {
        let did = db.intern(&dn);
        dep_ids.push((did, rg));
    }
    db.rels[id].push(Rel {
        ver,
        text: vtext.to_string(),
        deps: dep_ids,
    });
    true
}

fn cmp_cmd(rest: &str) -> String {
    let w: Vec<&str> = rest.split_whitespace().collect();
    if w.len() != 2 {
        return "BAD".to_string();
    }
    let (a, b) = match (parse_full(w[0]), parse_full(w[1])) {
        (Some(a), Some(b)) => (a, b),
        _ => return "BAD".to_string(),
    };
    let s = match cmp_ver(&a, &b) {
        Ordering::Less => "-1",
        Ordering::Equal => "0",
        Ordering::Greater => "1",
    };
    s.to_string()
}

fn sort_cmd(rest: &str) -> String {
    let mut items: Vec<(Ver, &str)> = Vec::new();
    for w in rest.split_whitespace() {
        match parse_full(w) {
            Some(v) => items.push((v, w)),
            None => return "BAD".to_string(),
        }
    }
    items.sort_by(|a, b| cmp_ver(&a.0, &b.0));
    let texts: Vec<&str> = items.iter().map(|x| x.1).collect();
    texts.join(" ")
}

fn fit_cmd(rest: &str) -> String {
    let ci = match rest.find(':') {
        Some(i) => i,
        None => return "BAD".to_string(),
    };
    let range = match parse_range(rest[..ci].trim()) {
        Some(r) => r,
        None => return "BAD".to_string(),
    };
    let mut out: Vec<&str> = Vec::new();
    for w in rest[ci + 1..].split_whitespace() {
        let v = match parse_full(w) {
            Some(v) => v,
            None => return "BAD".to_string(),
        };
        if fits(&range, &v) {
            out.push(w);
        }
    }
    if out.is_empty() {
        "-".to_string()
    } else {
        out.join(" ")
    }
}

fn best_cmd(db: &Db, rest: &str) -> String {
    let (name, r) = take_word(rest);
    let rs = r.trim();
    if name.is_empty() || rs.is_empty() {
        return "BAD".to_string();
    }
    let range = match parse_range(rs) {
        Some(x) => x,
        None => return "BAD".to_string(),
    };
    let id = match db.ids.get(name) {
        Some(&i) => i,
        None => return "-".to_string(),
    };
    let mut best: Option<usize> = None;
    for (j, rel) in db.rels[id].iter().enumerate() {
        if !fits(&range, &rel.ver) {
            continue;
        }
        best = match best {
            None => Some(j),
            Some(b) => {
                // equal versions: the later one wins
                if cmp_ver(&rel.ver, &db.rels[id][b].ver) != Ordering::Less {
                    Some(j)
                } else {
                    Some(b)
                }
            }
        };
    }
    match best {
        Some(j) => db.rels[id][j].text.clone(),
        None => "-".to_string(),
    }
}

fn solve_cmd(db: &mut Db, rest: &str) -> String {
    let mut parsed: Vec<(String, Range)> = Vec::new();
    for item in rest.split(';') {
        let (name, r) = take_word(item);
        let rs = r.trim();
        if name.is_empty() || rs.is_empty() {
            return "BAD".to_string();
        }
        match parse_range(rs) {
            Some(x) => parsed.push((name.to_string(), x)),
            None => return "BAD".to_string(),
        }
    }
    let mut q: Vec<(usize, Range)> = Vec::new();
    for (name, rg) in parsed {
        let id = db.intern(&name);
        q.push((id, rg));
    }
    match solve(db, &q) {
        Some(s) => s,
        None => "NONE".to_string(),
    }
}

// Returns None when the line prints nothing (successful ADD).
fn handle(db: &mut Db, line: &str) -> Option<String> {
    let (cmd, rest) = take_word(line);
    match cmd {
        "ADD" => {
            if add_cmd(db, rest) {
                None
            } else {
                Some("BAD".to_string())
            }
        }
        "CMP" => Some(cmp_cmd(rest)),
        "SORT" => Some(sort_cmd(rest)),
        "FIT" => Some(fit_cmd(rest)),
        "BEST" => Some(best_cmd(db, rest)),
        "SOLVE" => Some(solve_cmd(db, rest)),
        _ => Some("BAD".to_string()),
    }
}

fn main() {
    let mut buf: Vec<u8> = Vec::new();
    io::stdin().read_to_end(&mut buf).ok();
    let input = String::from_utf8_lossy(&buf);
    let mut db = Db::new();
    let mut out = String::new();
    for line in input.lines() {
        let line = line.trim();
        if line.is_empty() {
            continue;
        }
        if let Some(s) = handle(&mut db, line) {
            out.push_str(&s);
            out.push('\n');
        }
    }
    let stdout = io::stdout();
    let mut lock = stdout.lock();
    lock.write_all(out.as_bytes()).ok();
    lock.flush().ok();
}
