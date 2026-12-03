use std::cmp::Ordering;
use std::collections::BTreeMap;
use std::io::{self, Read, Write};

// ---------------------------------------------------------------------------
// Versions
// ---------------------------------------------------------------------------

#[derive(Clone, Debug)]
struct Version {
    nums: [u128; 3],
    pre: Option<Vec<String>>,
    text: String,
}

// A partial version as written in a range. Missing or wildcard parts are None.
struct PV {
    nums: [Option<u128>; 3],
    pre: Option<Vec<String>>,
}

fn mkv(nums: [u128; 3], pre: Option<Vec<String>>) -> Version {
    Version {
        nums,
        pre,
        text: String::new(),
    }
}

fn zero_pre() -> Option<Vec<String>> {
    Some(vec!["0".to_string()])
}

fn cmp_ident(x: &str, y: &str) -> Ordering {
    let xd = x.bytes().all(|b| b.is_ascii_digit());
    let yd = y.bytes().all(|b| b.is_ascii_digit());
    match (xd, yd) {
        (true, true) => x.len().cmp(&y.len()).then_with(|| x.cmp(y)),
        (true, false) => Ordering::Less,
        (false, true) => Ordering::Greater,
        (false, false) => x.cmp(y),
    }
}

fn cmp_pre(a: &[String], b: &[String]) -> Ordering {
    for (x, y) in a.iter().zip(b.iter()) {
        let c = cmp_ident(x, y);
        if c != Ordering::Equal {
            return c;
        }
    }
    a.len().cmp(&b.len())
}

fn cmp_version(a: &Version, b: &Version) -> Ordering {
    for i in 0..3 {
        let c = a.nums[i].cmp(&b.nums[i]);
        if c != Ordering::Equal {
            return c;
        }
    }
    match (&a.pre, &b.pre) {
        (None, None) => Ordering::Equal,
        (None, Some(_)) => Ordering::Greater,
        (Some(_), None) => Ordering::Less,
        (Some(x), Some(y)) => cmp_pre(x, y),
    }
}

fn parse_num(s: &str) -> Option<u128> {
    if s.is_empty() || s.len() > 30 || !s.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    if s.len() > 1 && s.starts_with('0') {
        return None;
    }
    s.parse::<u128>().ok()
}

fn valid_ident(s: &str, build: bool) -> bool {
    if s.is_empty() || !s.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-') {
        return false;
    }
    if !build && s.len() > 1 && s.starts_with('0') && s.bytes().all(|b| b.is_ascii_digit()) {
        return false;
    }
    true
}

// Parses a version body (no leading 'v'): numbers, optional -pre, optional +build.
fn parse_pv(s: &str) -> Option<PV> {
    let (core_pre, build) = match s.find('+') {
        Some(i) => (&s[..i], Some(&s[i + 1..])),
        None => (s, None),
    };
    if let Some(b) = build {
        if !b.split('.').all(|id| valid_ident(id, true)) {
            return None;
        }
    }
    let (core, pre_str) = match core_pre.find('-') {
        Some(i) => (&core_pre[..i], Some(&core_pre[i + 1..])),
        None => (core_pre, None),
    };
    let pre: Option<Vec<String>> = match pre_str {
        Some(p) => {
            if !p.split('.').all(|id| valid_ident(id, false)) {
                return None;
            }
            Some(p.split('.').map(|x| x.to_string()).collect())
        }
        None => None,
    };
    let parts: Vec<&str> = core.split('.').collect();
    if parts.len() > 3 {
        return None;
    }
    let mut nums: [Option<u128>; 3] = [None; 3];
    for (i, part) in parts.iter().enumerate() {
        if *part == "x" || *part == "X" || *part == "*" {
            break;
        }
        nums[i] = Some(parse_num(part)?);
    }
    if (pre.is_some() || build.is_some()) && nums.iter().any(|n| n.is_none()) {
        return None;
    }
    Some(PV { nums, pre })
}

fn parse_partial(s: &str) -> Option<PV> {
    let s = s.strip_prefix('v').unwrap_or(s);
    parse_pv(s)
}

fn parse_version(s: &str) -> Option<Version> {
    if s.starts_with('v') {
        return None;
    }
    let pv = parse_pv(s)?;
    if pv.nums.iter().any(|n| n.is_none()) {
        return None;
    }
    Some(Version {
        nums: [pv.nums[0]?, pv.nums[1]?, pv.nums[2]?],
        pre: pv.pre,
        text: s.to_string(),
    })
}

// ---------------------------------------------------------------------------
// Ranges
// ---------------------------------------------------------------------------

enum Pred {
    Ge(Version),
    Gt(Version),
    Le(Version),
    Lt(Version),
    Eq(Version),
    Never,
}

struct Alt {
    preds: Vec<Pred>,
    // major/minor/patch of each condition written with a pre-release
    flags: Vec<[u128; 3]>,
}

struct Range {
    alts: Vec<Alt>,
}

fn pred_holds(p: &Pred, v: &Version) -> bool {
    match p {
        Pred::Ge(b) => cmp_version(v, b) != Ordering::Less,
        Pred::Gt(b) => cmp_version(v, b) == Ordering::Greater,
        Pred::Le(b) => cmp_version(v, b) != Ordering::Greater,
        Pred::Lt(b) => cmp_version(v, b) == Ordering::Less,
        Pred::Eq(b) => cmp_version(v, b) == Ordering::Equal,
        Pred::Never => false,
    }
}

fn alt_fits(v: &Version, alt: &Alt) -> bool {
    if !alt.preds.iter().all(|p| pred_holds(p, v)) {
        return false;
    }
    if v.pre.is_some() {
        return alt.flags.contains(&v.nums);
    }
    true
}

fn fits(v: &Version, r: &Range) -> bool {
    r.alts.iter().any(|alt| alt_fits(v, alt))
}

fn valid_op(op: &str) -> bool {
    matches!(op, "" | "=" | "<" | "<=" | ">" | ">=" | "~" | "^")
}

// Next version bound for a partial: 1.2 -> 1.3.0, 1 -> 2.0.0 (without pre).
fn incr_nums(maj: u128, min: Option<u128>) -> [u128; 3] {
    match min {
        None => [maj + 1, 0, 0],
        Some(m) => [maj, m + 1, 0],
    }
}

// Upper bound (exclusive) of a caret range with a known major.
fn caret_nums(maj: u128, min: Option<u128>, pat: Option<u128>) -> [u128; 3] {
    if maj > 0 {
        return [maj + 1, 0, 0];
    }
    match min {
        None => [1, 0, 0],
        Some(m) if m > 0 => [0, m + 1, 0],
        Some(_) => match pat {
            None => [0, 1, 0],
            Some(p) => [0, 0, p + 1],
        },
    }
}

fn add_cond(alt: &mut Alt, op: &str, pv: &PV) {
    let [maj, min, pat] = pv.nums;
    let full = pv.nums.iter().all(|x| x.is_some());
    let m0 = match maj {
        Some(m) => m,
        None => {
            // Missing major: everything, except > and < which hold for nothing.
            if op == ">" || op == "<" {
                alt.preds.push(Pred::Never);
            }
            return;
        }
    };
    let lower_nums = [m0, min.unwrap_or(0), pat.unwrap_or(0)];
    let lower = mkv(lower_nums, pv.pre.clone());
    if pv.pre.is_some() {
        alt.flags.push(lower_nums);
    }
    let incr = incr_nums(m0, min);
    match op {
        "" | "=" => {
            if full {
                alt.preds.push(Pred::Eq(lower));
            } else {
                alt.preds.push(Pred::Ge(lower));
                alt.preds.push(Pred::Lt(mkv(incr, zero_pre())));
            }
        }
        ">=" => alt.preds.push(Pred::Ge(lower)),
        "<=" => {
            if full {
                alt.preds.push(Pred::Le(lower));
            } else {
                alt.preds.push(Pred::Lt(mkv(incr, zero_pre())));
            }
        }
        ">" => {
            if full {
                alt.preds.push(Pred::Gt(lower));
            } else {
                alt.preds.push(Pred::Ge(mkv(incr, None)));
            }
        }
        "<" => {
            if full {
                alt.preds.push(Pred::Lt(lower));
            } else {
                alt.preds.push(Pred::Lt(mkv(lower_nums, zero_pre())));
            }
        }
        "~" => {
            alt.preds.push(Pred::Ge(lower));
            alt.preds.push(Pred::Lt(mkv(incr, zero_pre())));
        }
        "^" => {
            alt.preds.push(Pred::Ge(lower));
            let up = caret_nums(m0, min, pat);
            alt.preds.push(Pred::Lt(mkv(up, zero_pre())));
        }
        _ => {}
    }
}

fn add_hyphen(alt: &mut Alt, a: &PV, b: &PV) {
    if let Some(m0) = a.nums[0] {
        let nums = [m0, a.nums[1].unwrap_or(0), a.nums[2].unwrap_or(0)];
        alt.preds.push(Pred::Ge(mkv(nums, a.pre.clone())));
        if a.pre.is_some() {
            alt.flags.push(nums);
        }
    }
    if b.nums.iter().all(|x| x.is_some()) {
        let nums = [
            b.nums[0].unwrap_or(0),
            b.nums[1].unwrap_or(0),
            b.nums[2].unwrap_or(0),
        ];
        alt.preds.push(Pred::Le(mkv(nums, b.pre.clone())));
        if b.pre.is_some() {
            alt.flags.push(nums);
        }
    } else if let Some(m0) = b.nums[0] {
        let up = incr_nums(m0, b.nums[1]);
        alt.preds.push(Pred::Lt(mkv(up, zero_pre())));
    }
}

fn parse_alt(s: &str) -> Option<Alt> {
    let mut alt = Alt {
        preds: Vec::new(),
        flags: Vec::new(),
    };
    let toks: Vec<&str> = s.split_whitespace().collect();
    let mut i = 0;
    while i < toks.len() {
        let t = toks[i];
        let op_len = t.bytes().take_while(|b| b"<>=~^".contains(b)).count();
        let op = &t[..op_len];
        let rest = &t[op_len..];
        if !valid_op(op) {
            return None;
        }
        if rest.is_empty() {
            // Operator alone; the version follows as the next token.
            if i + 1 >= toks.len() {
                return None;
            }
            let pv = parse_partial(toks[i + 1])?;
            i += 2;
            if i < toks.len() && toks[i] == "-" {
                return None;
            }
            add_cond(&mut alt, op, &pv);
        } else {
            let pv = parse_partial(rest)?;
            if i + 1 < toks.len() && toks[i + 1] == "-" {
                if !op.is_empty() || i + 2 >= toks.len() {
                    return None;
                }
                let b = parse_partial(toks[i + 2])?;
                add_hyphen(&mut alt, &pv, &b);
                i += 3;
            } else {
                add_cond(&mut alt, op, &pv);
                i += 1;
            }
        }
    }
    Some(alt)
}

fn parse_range(s: &str) -> Option<Range> {
    let mut alts = Vec::new();
    for part in s.split("||") {
        alts.push(parse_alt(part.trim())?);
    }
    Some(Range { alts })
}

// ---------------------------------------------------------------------------
// Database
// ---------------------------------------------------------------------------

struct Entry {
    version: Version,
    deps: Vec<(usize, Range)>,
}

struct Db {
    ids: BTreeMap<String, usize>,
    names: Vec<String>,
    entries: Vec<Vec<Entry>>,
}

impl Db {
    fn new() -> Db {
        Db {
            ids: BTreeMap::new(),
            names: Vec::new(),
            entries: Vec::new(),
        }
    }

    fn id(&mut self, name: &str) -> usize {
        if let Some(&i) = self.ids.get(name) {
            return i;
        }
        let i = self.names.len();
        self.ids.insert(name.to_string(), i);
        self.names.push(name.to_string());
        self.entries.push(Vec::new());
        i
    }
}

// ---------------------------------------------------------------------------
// Solver
// ---------------------------------------------------------------------------

// Checks the decisions so far. Returns the set of needed packages if they are
// consistent and every needed undecided package still has a candidate.
fn analyze(db: &Db, question: &[(usize, Range)], decided: &[Option<usize>]) -> Option<Vec<bool>> {
    let n = db.names.len();
    let mut needed = vec![false; n];
    let mut reqs: Vec<Vec<&Range>> = (0..n).map(|_| Vec::new()).collect();
    for (id, r) in question {
        needed[*id] = true;
        reqs[*id].push(r);
    }
    for p in 0..n {
        if let Some(e) = decided[p] {
            for (t, r) in &db.entries[p][e].deps {
                needed[*t] = true;
                reqs[*t].push(r);
            }
        }
    }
    for p in 0..n {
        if let Some(e) = decided[p] {
            let v = &db.entries[p][e].version;
            if reqs[p].iter().any(|r| !fits(v, r)) {
                return None;
            }
        }
    }
    for p in 0..n {
        if needed[p] && decided[p].is_none() {
            let ok = db.entries[p]
                .iter()
                .any(|en| reqs[p].iter().all(|r| fits(&en.version, r)));
            if !ok {
                return None;
            }
        }
    }
    Some(needed)
}

fn dfs(
    db: &Db,
    orders: &[Vec<usize>],
    question: &[(usize, Range)],
    decided: &mut Vec<Option<usize>>,
) -> bool {
    let needed = match analyze(db, question, decided.as_slice()) {
        Some(x) => x,
        None => return false,
    };
    let n = db.names.len();
    let mut pick: Option<usize> = None;
    for p in 0..n {
        if needed[p] && decided[p].is_none() {
            match pick {
                None => pick = Some(p),
                Some(q) => {
                    if db.names[p] < db.names[q] {
                        pick = Some(p);
                    }
                }
            }
        }
    }
    let p = match pick {
        Some(p) => p,
        None => return true,
    };
    for &e in &orders[p] {
        decided[p] = Some(e);
        if dfs(db, orders, question, decided) {
            return true;
        }
    }
    decided[p] = None;
    false
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

fn cmd_add(db: &mut Db, rest: &str) -> Option<()> {
    let (name, r1) = split_first(rest);
    let (ver, r2) = split_first(r1);
    if name.is_empty() || ver.is_empty() {
        return None;
    }
    let version = parse_version(ver)?;
    let mut deps: Vec<(String, Range)> = Vec::new();
    if !r2.is_empty() {
        for piece in r2.split(';') {
            let (dn, dr) = split_first(piece);
            if dn.is_empty() {
                return None;
            }
            let range = parse_range(dr)?;
            deps.push((dn.to_string(), range));
        }
    }
    let deps: Vec<(usize, Range)> = deps.into_iter().map(|(n, r)| (db.id(&n), r)).collect();
    let id = db.id(name);
    db.entries[id].push(Entry { version, deps });
    Some(())
}

fn cmd_cmp(rest: &str) -> Option<String> {
    let toks: Vec<&str> = rest.split_whitespace().collect();
    if toks.len() != 2 {
        return None;
    }
    let a = parse_version(toks[0])?;
    let b = parse_version(toks[1])?;
    let s = match cmp_version(&a, &b) {
        Ordering::Less => "-1",
        Ordering::Equal => "0",
        Ordering::Greater => "1",
    };
    Some(s.to_string())
}

fn cmd_sort(rest: &str) -> Option<String> {
    let mut vs: Vec<Version> = Vec::new();
    for t in rest.split_whitespace() {
        vs.push(parse_version(t)?);
    }
    vs.sort_by(cmp_version);
    let texts: Vec<&str> = vs.iter().map(|v| v.text.as_str()).collect();
    Some(texts.join(" "))
}

fn cmd_fit(rest: &str) -> Option<String> {
    let colon = rest.find(':')?;
    let range = parse_range(rest[..colon].trim())?;
    let mut res: Vec<String> = Vec::new();
    for t in rest[colon + 1..].split_whitespace() {
        let v = parse_version(t)?;
        if fits(&v, &range) {
            res.push(v.text.clone());
        }
    }
    if res.is_empty() {
        Some("-".to_string())
    } else {
        Some(res.join(" "))
    }
}

fn cmd_best(db: &mut Db, rest: &str) -> Option<String> {
    let (name, rs) = split_first(rest);
    if name.is_empty() {
        return None;
    }
    let range = parse_range(rs)?;
    let id = db.id(name);
    let mut best: Option<&Version> = None;
    for e in &db.entries[id] {
        if fits(&e.version, &range) {
            let replace = match best {
                None => true,
                Some(b) => cmp_version(&e.version, b) != Ordering::Less,
            };
            if replace {
                best = Some(&e.version);
            }
        }
    }
    Some(match best {
        Some(v) => v.text.clone(),
        None => "-".to_string(),
    })
}

fn cmd_solve(db: &mut Db, rest: &str) -> Option<String> {
    let mut question: Vec<(usize, Range)> = Vec::new();
    let rest = rest.trim();
    if !rest.is_empty() {
        for piece in rest.split(';') {
            let (name, rs) = split_first(piece);
            if name.is_empty() {
                return None;
            }
            let range = parse_range(rs)?;
            let id = db.id(name);
            question.push((id, range));
        }
    }
    let db: &Db = db;
    let n = db.names.len();
    // Candidate order per package: highest version first; among equal
    // versions the one added last first.
    let orders: Vec<Vec<usize>> = (0..n)
        .map(|p| {
            let ents = &db.entries[p];
            let mut idx: Vec<usize> = (0..ents.len()).collect();
            idx.sort_by(|&a, &b| {
                cmp_version(&ents[b].version, &ents[a].version).then(b.cmp(&a))
            });
            idx
        })
        .collect();
    let mut decided: Vec<Option<usize>> = vec![None; n];
    if !dfs(db, &orders, &question, &mut decided) {
        return Some("NONE".to_string());
    }
    let mut items: Vec<(&str, &str)> = Vec::new();
    for p in 0..n {
        if let Some(e) = decided[p] {
            items.push((
                db.names[p].as_str(),
                db.entries[p][e].version.text.as_str(),
            ));
        }
    }
    items.sort();
    let parts: Vec<String> = items
        .iter()
        .map(|(name, ver)| format!("{} {}", name, ver))
        .collect();
    Some(parts.join(", "))
}

fn run_command(db: &mut Db, cmd: &str, rest: &str) -> Option<Option<String>> {
    match cmd {
        "ADD" => cmd_add(db, rest).map(|_| None),
        "CMP" => cmd_cmp(rest).map(Some),
        "SORT" => cmd_sort(rest).map(Some),
        "FIT" => cmd_fit(rest).map(Some),
        "BEST" => cmd_best(db, rest).map(Some),
        "SOLVE" => cmd_solve(db, rest).map(Some),
        _ => None,
    }
}

fn split_first(s: &str) -> (&str, &str) {
    let s = s.trim_start();
    match s.find(char::is_whitespace) {
        Some(i) => (&s[..i], s[i..].trim()),
        None => (s, ""),
    }
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).expect("read stdin");
    let mut db = Db::new();
    let mut out = String::new();
    for raw in input.lines() {
        let line = raw.trim();
        if line.is_empty() {
            continue;
        }
        let (cmd, rest) = split_first(line);
        match run_command(&mut db, cmd, rest) {
            None => out.push_str("BAD\n"),
            Some(None) => {}
            Some(Some(s)) => {
                out.push_str(&s);
                out.push('\n');
            }
        }
    }
    io::stdout().write_all(out.as_bytes()).expect("write stdout");
}
