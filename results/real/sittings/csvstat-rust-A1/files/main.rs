use std::cmp::Ordering;
use std::collections::{HashMap, HashSet};
use std::io::{Read, Write};

/// Exact numbers are stored as integers in units of 1e-8.
/// A number has at most 6 decimals, and '%' adds 2 more, so this is exact.
const SCALE: i128 = 100_000_000;

// ============================================================================
// Unsigned big integers, little-endian base 2^32. Needed only for `dev`.
// ============================================================================

struct Big {
    d: Vec<u32>,
}

impl Big {
    fn zero() -> Big {
        Big { d: Vec::new() }
    }

    fn from_u128(mut v: u128) -> Big {
        let mut d = Vec::new();
        while v != 0 {
            d.push(v as u32);
            v >>= 32;
        }
        Big { d }
    }

    fn norm(mut self) -> Big {
        while self.d.last() == Some(&0) {
            self.d.pop();
        }
        self
    }

    fn plus(&self, o: &Big) -> Big {
        let n = self.d.len().max(o.d.len());
        let mut r = Vec::with_capacity(n + 1);
        let mut carry: u64 = 0;
        for i in 0..n {
            let a = self.d.get(i).copied().unwrap_or(0) as u64;
            let b = o.d.get(i).copied().unwrap_or(0) as u64;
            let s = a + b + carry;
            r.push(s as u32);
            carry = s >> 32;
        }
        if carry != 0 {
            r.push(carry as u32);
        }
        Big { d: r }.norm()
    }

    /// Requires self >= o.
    fn minus(&self, o: &Big) -> Big {
        let mut r = Vec::with_capacity(self.d.len());
        let mut borrow: i64 = 0;
        for i in 0..self.d.len() {
            let a = self.d[i] as i64;
            let b = o.d.get(i).copied().unwrap_or(0) as i64;
            let mut x = a - b - borrow;
            if x < 0 {
                x += 1i64 << 32;
                borrow = 1;
            } else {
                borrow = 0;
            }
            r.push(x as u32);
        }
        Big { d: r }.norm()
    }

    fn times(&self, o: &Big) -> Big {
        if self.d.is_empty() || o.d.is_empty() {
            return Big::zero();
        }
        let la = self.d.len();
        let lb = o.d.len();
        let mut r = vec![0u32; la + lb];
        for i in 0..la {
            let ai = self.d[i] as u64;
            let mut carry: u64 = 0;
            for j in 0..lb {
                let cur = r[i + j] as u64 + ai * (o.d[j] as u64) + carry;
                r[i + j] = cur as u32;
                carry = cur >> 32;
            }
            r[i + lb] = carry as u32;
        }
        Big { d: r }.norm()
    }

    fn cmpb(&self, o: &Big) -> Ordering {
        if self.d.len() != o.d.len() {
            return self.d.len().cmp(&o.d.len());
        }
        for i in (0..self.d.len()).rev() {
            if self.d[i] != o.d[i] {
                return self.d[i].cmp(&o.d[i]);
            }
        }
        Ordering::Equal
    }

    /// Floor division by a non-zero u64.
    fn div_u64(&self, m: u64) -> Big {
        let m = m as u128;
        let mut q = vec![0u32; self.d.len()];
        let mut rem: u128 = 0;
        for i in (0..self.d.len()).rev() {
            let cur = (rem << 32) | (self.d[i] as u128);
            q[i] = (cur / m) as u32;
            rem = cur % m;
        }
        Big { d: q }.norm()
    }

    fn bits(&self) -> usize {
        match self.d.last() {
            None => 0,
            Some(&t) => (self.d.len() - 1) * 32 + (32 - t.leading_zeros() as usize),
        }
    }

    fn pow2(b: usize) -> Big {
        let mut d = vec![0u32; b / 32 + 1];
        d[b / 32] = 1u32 << (b % 32);
        Big { d }
    }

    /// Integer square root (floor).
    fn isqrt(&self) -> Big {
        let mut res = Big::zero();
        let top = self.bits() / 2 + 1;
        for bit in (0..=top).rev() {
            let cand = res.plus(&Big::pow2(bit));
            if cand.times(&cand).cmpb(self) != Ordering::Greater {
                res = cand;
            }
        }
        res
    }

    /// Only used for values that are known to fit.
    fn to_u128(&self) -> u128 {
        let mut v: u128 = 0;
        for &x in self.d.iter().rev() {
            v = (v << 32) | (x as u128);
        }
        v
    }
}

// ============================================================================
// Types
// ============================================================================

#[derive(Clone, Copy)]
enum Func {
    Filled,
    Uniq,
    Sum,
    Mean,
    Min,
    Max,
    Median,
    Dev,
    Pct(u32),
    First,
    Last,
}

enum ItemSpec {
    Count,
    Plain(String),
    Call(Func, String),
}

struct Request {
    keys: Vec<String>,
    items: Vec<ItemSpec>,
    sort: Vec<(usize, bool)>, // (0-based item index, descending)
    top: Option<usize>,
}

enum Item {
    Key(usize),
    Count,
    Call(Func, usize),
}

enum Cell {
    Missing,
    Text(String),
    /// value = num / den * 1e-8
    Num(i128, i128),
    /// sample variance = w / (1e16 * d)
    Var(Big, u64),
}

// ============================================================================
// Request parsing
// ============================================================================

fn error(kind: &str) -> String {
    format!("ERROR {}\n", kind)
}

fn is_ident(s: &str) -> bool {
    !s.is_empty() && s.chars().all(|c| c.is_alphanumeric() || c == '_')
}

fn all_digits(s: &str) -> bool {
    !s.is_empty() && s.bytes().all(|c| c.is_ascii_digit())
}

fn tok<'a>(toks: &[&'a str], i: usize) -> Result<&'a str, ()> {
    toks.get(i).copied().ok_or(())
}

fn parse_names(s: &str) -> Result<Vec<String>, ()> {
    s.split(',')
        .map(|n| if is_ident(n) { Ok(n.to_string()) } else { Err(()) })
        .collect()
}

fn parse_pct(s: &str) -> Result<u32, ()> {
    if !all_digits(s) || s.len() > 3 || (s.len() > 1 && s.starts_with('0')) {
        return Err(());
    }
    let v = s.parse::<u32>().map_err(|_| ())?;
    if v > 100 { Err(()) } else { Ok(v) }
}

fn parse_item(t: &str) -> Result<ItemSpec, ()> {
    if let Some(p) = t.find('(') {
        if !t.ends_with(')') {
            return Err(());
        }
        let fname = &t[..p];
        let arg = &t[p + 1..t.len() - 1];
        if !is_ident(arg) {
            return Err(());
        }
        let f = match fname {
            "filled" => Func::Filled,
            "uniq" => Func::Uniq,
            "sum" => Func::Sum,
            "mean" => Func::Mean,
            "min" => Func::Min,
            "max" => Func::Max,
            "median" => Func::Median,
            "dev" => Func::Dev,
            "first" => Func::First,
            "last" => Func::Last,
            _ => match fname.strip_prefix('p') {
                Some(num) => Func::Pct(parse_pct(num)?),
                None => return Err(()),
            },
        };
        Ok(ItemSpec::Call(f, arg.to_string()))
    } else {
        if !is_ident(t) {
            return Err(());
        }
        if t == "count" {
            Ok(ItemSpec::Count)
        } else {
            Ok(ItemSpec::Plain(t.to_string()))
        }
    }
}

fn parse_items(s: &str) -> Result<Vec<ItemSpec>, ()> {
    s.split(',').map(parse_item).collect()
}

fn parse_top(t: &str) -> Result<usize, ()> {
    if !all_digits(t) || t.starts_with('0') {
        return Err(());
    }
    let v = t.parse::<usize>().map_err(|_| ())?;
    if v == 0 || v > 1_000_000 { Err(()) } else { Ok(v) }
}

fn parse_request(req: &str) -> Result<Request, ()> {
    let toks: Vec<&str> = req.split(' ').collect();
    let mut i = 0usize;

    let mut keys: Vec<String> = Vec::new();
    if toks.get(i) == Some(&"KEY") {
        keys = parse_names(tok(&toks, i + 1)?)?;
        i += 2;
    }

    if toks.get(i) != Some(&"SHOW") {
        return Err(());
    }
    let items = parse_items(tok(&toks, i + 1)?)?;
    i += 2;

    let mut sort: Vec<(usize, bool)> = Vec::new();
    if toks.get(i) == Some(&"SORT") {
        for part in tok(&toks, i + 1)?.split(',') {
            let (desc, digits) = match part.strip_prefix('-') {
                Some(rest) => (true, rest),
                None => (false, part),
            };
            if !all_digits(digits) || digits.starts_with('0') {
                return Err(());
            }
            let k = digits.parse::<usize>().map_err(|_| ())?;
            if k < 1 || k > items.len() {
                return Err(());
            }
            sort.push((k - 1, desc));
        }
        i += 2;
    }

    let mut top: Option<usize> = None;
    if toks.get(i) == Some(&"TOP") {
        top = Some(parse_top(tok(&toks, i + 1)?)?);
        i += 2;
    }

    if i != toks.len() {
        return Err(());
    }
    Ok(Request { keys, items, sort, top })
}

// ============================================================================
// CSV parsing
// ============================================================================

fn is_crlf(d: &[u8], p: usize) -> bool {
    d[p] == b'\r' && p + 1 < d.len() && d[p + 1] == b'\n'
}

/// Returns None on a CSV error. Empty records are skipped.
fn parse_csv(d: &[u8]) -> Option<Vec<Vec<String>>> {
    let n = d.len();
    let mut pos = 0usize;
    let mut records: Vec<Vec<String>> = Vec::new();
    while pos < n {
        if d[pos] == b'\n' {
            pos += 1;
            continue;
        }
        if is_crlf(d, pos) {
            pos += 2;
            continue;
        }
        let mut fields: Vec<String> = Vec::new();
        loop {
            let mut buf: Vec<u8> = Vec::new();
            if pos < n && d[pos] == b'"' {
                pos += 1;
                loop {
                    if pos >= n {
                        return None; // missing closing quote
                    }
                    if d[pos] == b'"' {
                        if pos + 1 < n && d[pos + 1] == b'"' {
                            buf.push(b'"');
                            pos += 2;
                        } else {
                            pos += 1;
                            break;
                        }
                    } else {
                        buf.push(d[pos]);
                        pos += 1;
                    }
                }
            } else {
                while pos < n && d[pos] != b',' && d[pos] != b'\n' && !is_crlf(d, pos) {
                    buf.push(d[pos]);
                    pos += 1;
                }
            }
            fields.push(String::from_utf8_lossy(&buf).into_owned());
            if pos >= n {
                break;
            }
            if d[pos] == b',' {
                pos += 1;
            } else if d[pos] == b'\n' {
                pos += 1;
                break;
            } else if is_crlf(d, pos) {
                pos += 2;
                break;
            } else {
                return None; // text after a closing quote
            }
        }
        records.push(fields);
    }
    Some(records)
}

// ============================================================================
// Numbers
// ============================================================================

/// Parses a number and returns it in units of 1e-8, or None if it is not a number.
fn parse_number(s: &str) -> Option<i128> {
    let b = s.trim_matches(' ').as_bytes();
    if b.is_empty() {
        return None;
    }
    let (neg, body0): (bool, &[u8]) = if b[0] == b'(' {
        if b.len() < 2 || b[b.len() - 1] != b')' {
            return None;
        }
        (true, &b[1..b.len() - 1])
    } else if b[0] == b'-' {
        (true, &b[1..])
    } else if b[0] == b'+' {
        (false, &b[1..])
    } else {
        (false, b)
    };
    let (pct, body): (bool, &[u8]) = if body0.last() == Some(&b'%') {
        (true, &body0[..body0.len() - 1])
    } else {
        (false, body0)
    };

    let (int_part, frac_part): (&[u8], Option<&[u8]>) = match body.iter().position(|&c| c == b'.') {
        Some(p) => (&body[..p], Some(&body[p + 1..])),
        None => (body, None),
    };
    if int_part.is_empty() {
        return None;
    }
    if int_part.contains(&b',') {
        for (i, g) in int_part.split(|&c| c == b',').enumerate() {
            if !g.iter().all(|c| c.is_ascii_digit()) {
                return None;
            }
            if i == 0 {
                if g.is_empty() || g.len() > 3 {
                    return None;
                }
            } else if g.len() != 3 {
                return None;
            }
        }
    } else if !int_part.iter().all(|c| c.is_ascii_digit()) {
        return None;
    }

    let mut int_val: i128 = 0;
    let mut ndig = 0usize;
    for &c in int_part {
        if c.is_ascii_digit() {
            ndig += 1;
            int_val = int_val * 10 + (c - b'0') as i128;
        }
    }
    if ndig > 15 {
        return None;
    }

    let mut frac_val: i128 = 0;
    let mut fd: u32 = 0;
    if let Some(f) = frac_part {
        if f.is_empty() || f.len() > 6 || !f.iter().all(|c| c.is_ascii_digit()) {
            return None;
        }
        for &c in f {
            frac_val = frac_val * 10 + (c - b'0') as i128;
        }
        fd = f.len() as u32;
    }

    // value * 1e6 (exact), then to 1e-8 units
    let v6 = int_val * 1_000_000 + frac_val * 10i128.pow(6 - fd);
    let m = if pct { v6 } else { v6 * 100 };
    Some(if neg { -m } else { m })
}

/// round(num / den) half away from zero, den > 0.
fn round_div(num: i128, den: i128) -> i128 {
    let q = num / den;
    let r = num % den;
    if 2 * r.abs() >= den {
        if num < 0 { q - 1 } else { q + 1 }
    } else {
        q
    }
}

/// Formats r / 10000 with at most 4 decimals, no trailing zeros.
fn fmt4(r: i128) -> String {
    let a = r.unsigned_abs();
    let mut s = String::new();
    if r < 0 {
        s.push('-');
    }
    s.push_str(&(a / 10000).to_string());
    let f = a % 10000;
    if f != 0 {
        let t = format!("{:04}", f);
        s.push('.');
        s.push_str(t.trim_end_matches('0'));
    }
    s
}

/// round(sqrt(W / (1e16 * d)) * 1e4), i.e. the sample deviation in units of 1e-4.
fn var_r4(w: &Big, d: u64) -> i128 {
    // X = W / (1e8 * d) is the value whose root we need (times 1e4).
    // R = round(sqrt(X)) = (isqrt(floor(4W / Q)) + 1) / 2 with Q = 1e8 * d.
    let q = d * 100_000_000;
    let x = w.times(&Big::from_u128(4)).div_u64(q);
    let s = x.isqrt().to_u128();
    ((s + 1) / 2) as i128
}

// ============================================================================
// Cells and comparison
// ============================================================================

fn dev_cell(vals: &[i128]) -> Cell {
    let n = vals.len();
    if n < 2 {
        return Cell::Missing;
    }
    let mut s: i128 = 0;
    let mut sq = Big::zero();
    for &v in vals {
        s += v;
        let a = Big::from_u128(v.unsigned_abs());
        sq = sq.plus(&a.times(&a));
    }
    let sb = Big::from_u128(s.unsigned_abs());
    let s2 = sb.times(&sb);
    // W = n * sum(m^2) - (sum m)^2 >= 0
    let w = sq.times(&Big::from_u128(n as u128)).minus(&s2);
    let d = (n as u64) * ((n - 1) as u64);
    Cell::Var(w, d)
}

fn cmp_cells(a: &Cell, b: &Cell) -> Ordering {
    match (a, b) {
        (Cell::Text(x), Cell::Text(y)) => x.cmp(y),
        (Cell::Num(n1, d1), Cell::Num(n2, d2)) => (*n1 * *d2).cmp(&(*n2 * *d1)),
        (Cell::Var(w1, d1), Cell::Var(w2, d2)) => {
            let l = w1.times(&Big::from_u128(*d2 as u128));
            let r = w2.times(&Big::from_u128(*d1 as u128));
            l.cmpb(&r)
        }
        _ => Ordering::Equal,
    }
}

fn compare_groups(x: &[Cell], y: &[Cell], keys: &[(usize, bool)]) -> Ordering {
    for &(k, desc) in keys {
        let o = match (&x[k], &y[k]) {
            (Cell::Missing, Cell::Missing) => Ordering::Equal,
            (Cell::Missing, _) => Ordering::Greater,
            (_, Cell::Missing) => Ordering::Less,
            (a, b) => {
                let o = cmp_cells(a, b);
                if desc { o.reverse() } else { o }
            }
        };
        if o != Ordering::Equal {
            return o;
        }
    }
    Ordering::Equal
}

fn render(c: &Cell, out: &mut String) {
    match c {
        Cell::Missing => out.push('-'),
        Cell::Text(s) => {
            for ch in s.chars() {
                match ch {
                    '\n' => out.push_str("\\n"),
                    '\r' => out.push_str("\\r"),
                    '\\' => out.push_str("\\\\"),
                    '|' => out.push_str("\\|"),
                    _ => out.push(ch),
                }
            }
        }
        Cell::Num(n, d) => out.push_str(&fmt4(round_div(*n, *d * 10000))),
        Cell::Var(w, d) => out.push_str(&fmt4(var_r4(w, *d))),
    }
}

// ============================================================================
// Aggregates
// ============================================================================

fn numeric_call(f: Func, c: usize, rows: &[Vec<String>], g: &[usize]) -> Cell {
    let mut vals: Vec<i128> = g.iter().filter_map(|&r| parse_number(&rows[r][c])).collect();
    let n = vals.len();
    if n == 0 {
        return Cell::Missing;
    }
    match f {
        Func::Sum => Cell::Num(vals.iter().sum(), 1),
        Func::Mean => Cell::Num(vals.iter().sum(), n as i128),
        Func::Min => Cell::Num(*vals.iter().min().unwrap(), 1),
        Func::Max => Cell::Num(*vals.iter().max().unwrap(), 1),
        Func::Median => {
            vals.sort_unstable();
            if n % 2 == 1 {
                Cell::Num(vals[n / 2], 1)
            } else {
                Cell::Num(vals[n / 2 - 1] + vals[n / 2], 2)
            }
        }
        Func::Pct(p) => {
            vals.sort_unstable();
            let r = ((p as usize) * n + 99) / 100;
            Cell::Num(vals[r.max(1) - 1], 1)
        }
        Func::Dev => dev_cell(&vals),
        _ => Cell::Missing,
    }
}

fn call_cell(f: Func, c: usize, rows: &[Vec<String>], g: &[usize]) -> Cell {
    match f {
        Func::Filled => {
            let k = g.iter().filter(|&&r| !rows[r][c].is_empty()).count();
            Cell::Num(k as i128 * SCALE, 1)
        }
        Func::Uniq => {
            let set: HashSet<&str> = g
                .iter()
                .map(|&r| rows[r][c].as_str())
                .filter(|s| !s.is_empty())
                .collect();
            Cell::Num(set.len() as i128 * SCALE, 1)
        }
        Func::First => match g.iter().map(|&r| rows[r][c].as_str()).find(|s| !s.is_empty()) {
            Some(s) => Cell::Text(s.to_string()),
            None => Cell::Missing,
        },
        Func::Last => match g.iter().rev().map(|&r| rows[r][c].as_str()).find(|s| !s.is_empty()) {
            Some(s) => Cell::Text(s.to_string()),
            None => Cell::Missing,
        },
        _ => numeric_call(f, c, rows, g),
    }
}

fn compute(item: &Item, rows: &[Vec<String>], g: &[usize]) -> Cell {
    match item {
        Item::Key(c) => match g.first() {
            Some(&r) => Cell::Text(rows[r][*c].clone()),
            None => Cell::Missing,
        },
        Item::Count => Cell::Num(g.len() as i128 * SCALE, 1),
        Item::Call(f, c) => call_cell(*f, *c, rows, g),
    }
}

// ============================================================================
// Driver
// ============================================================================

fn run(req: &str, csv: &[u8]) -> String {
    let request = match parse_request(req) {
        Ok(r) => r,
        Err(()) => return error("REQUEST"),
    };

    let mut records = match parse_csv(csv) {
        Some(r) if !r.is_empty() => r,
        _ => return error("CSV"),
    };
    let first = records.remove(0);
    let header: Vec<String> = first.iter().map(|h| h.trim_matches(' ').to_string()).collect();
    let width = header.len();

    let mut names: HashMap<&str, usize> = HashMap::new();
    for (i, h) in header.iter().enumerate() {
        names.entry(h.as_str()).or_insert(i);
    }

    let mut key_cols: Vec<usize> = Vec::new();
    for k in &request.keys {
        match names.get(k.as_str()) {
            Some(&c) => key_cols.push(c),
            None => return error("COLUMN"),
        }
    }

    let mut items: Vec<Item> = Vec::new();
    for spec in &request.items {
        match spec {
            ItemSpec::Count => items.push(Item::Count),
            ItemSpec::Plain(name) => {
                let c = match names.get(name.as_str()) {
                    Some(&c) => c,
                    None => return error("COLUMN"),
                };
                if !key_cols.contains(&c) {
                    return error("COLUMN");
                }
                items.push(Item::Key(c));
            }
            ItemSpec::Call(f, name) => {
                let c = match names.get(name.as_str()) {
                    Some(&c) => c,
                    None => return error("COLUMN"),
                };
                items.push(Item::Call(*f, c));
            }
        }
    }

    if records.iter().any(|r| r.len() > width) {
        return error("FIELDS");
    }
    let mut rows = records;
    for r in rows.iter_mut() {
        r.resize(width, String::new());
    }

    // Groups, in order of first appearance.
    let mut groups: Vec<Vec<usize>> = Vec::new();
    if key_cols.is_empty() {
        groups.push((0..rows.len()).collect());
    } else {
        let mut index: HashMap<Vec<&str>, usize> = HashMap::new();
        for (ri, row) in rows.iter().enumerate() {
            let key: Vec<&str> = key_cols.iter().map(|&c| row[c].as_str()).collect();
            let len = groups.len();
            let gi = *index.entry(key).or_insert(len);
            if gi == len {
                groups.push(Vec::new());
            }
            groups[gi].push(ri);
        }
    }

    let cells: Vec<Vec<Cell>> = groups
        .iter()
        .map(|g| items.iter().map(|it| compute(it, &rows, g)).collect::<Vec<Cell>>())
        .collect();

    let mut order: Vec<usize> = (0..groups.len()).collect();
    if !request.sort.is_empty() {
        let keys: &[(usize, bool)] = &request.sort;
        order.sort_by(|&a, &b| compare_groups(&cells[a], &cells[b], keys));
    }

    let limit = request.top.unwrap_or(usize::MAX);
    let mut out = String::new();
    for &g in order.iter().take(limit) {
        for (i, c) in cells[g].iter().enumerate() {
            if i > 0 {
                out.push('|');
            }
            render(c, &mut out);
        }
        out.push('\n');
    }
    out
}

fn main() {
    let mut input: Vec<u8> = Vec::new();
    std::io::stdin().read_to_end(&mut input).unwrap();

    let (mut req, csv): (&[u8], &[u8]) = match input.iter().position(|&c| c == b'\n') {
        Some(p) => (&input[..p], &input[p + 1..]),
        None => (&input[..], &input[input.len()..]),
    };
    if let Some((&b'\r', rest)) = req.split_last() {
        req = rest;
    }
    let req_text = String::from_utf8_lossy(req).into_owned();

    let out = run(&req_text, csv);
    let mut so = std::io::stdout().lock();
    so.write_all(out.as_bytes()).unwrap();
    so.flush().unwrap();
}
