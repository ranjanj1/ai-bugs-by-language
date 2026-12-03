use std::cmp::Ordering;
use std::collections::{HashMap, HashSet};
use std::io::{self, Read, Write};

// Exact numbers are stored as integers scaled by 10^8 (value * 10^8).
const SCALE: i128 = 100_000_000;

// ---------------------------------------------------------------------------
// Minimal unsigned big integers (little-endian base 2^32). Only needed where
// products exceed 128 bits: sums of squares for `dev` and exact comparisons.
// ---------------------------------------------------------------------------

#[derive(Clone, Debug)]
struct Big(Vec<u32>);

impl Big {
    fn from_u128(mut v: u128) -> Big {
        let mut d = Vec::new();
        while v > 0 {
            d.push(v as u32);
            v >>= 32;
        }
        Big(d)
    }

    fn normalized(mut self) -> Big {
        while let Some(&0) = self.0.last() {
            self.0.pop();
        }
        self
    }

    fn is_zero(&self) -> bool {
        self.0.is_empty()
    }

    fn plus(&self, o: &Big) -> Big {
        let n = self.0.len().max(o.0.len());
        let mut r = Vec::with_capacity(n + 1);
        let mut carry = 0u64;
        for i in 0..n {
            let a = self.0.get(i).copied().unwrap_or(0) as u64;
            let b = o.0.get(i).copied().unwrap_or(0) as u64;
            let s = a + b + carry;
            r.push(s as u32);
            carry = s >> 32;
        }
        if carry > 0 {
            r.push(carry as u32);
        }
        Big(r).normalized()
    }

    // Requires self >= o.
    fn minus(&self, o: &Big) -> Big {
        let mut r = Vec::with_capacity(self.0.len());
        let mut borrow = 0i64;
        for i in 0..self.0.len() {
            let a = self.0[i] as i64;
            let b = o.0.get(i).copied().unwrap_or(0) as i64;
            let mut d = a - b - borrow;
            if d < 0 {
                d += 1i64 << 32;
                borrow = 1;
            } else {
                borrow = 0;
            }
            r.push(d as u32);
        }
        Big(r).normalized()
    }

    fn times(&self, o: &Big) -> Big {
        if self.0.is_empty() || o.0.is_empty() {
            return Big(Vec::new());
        }
        let mut r = vec![0u32; self.0.len() + o.0.len()];
        for (i, &a) in self.0.iter().enumerate() {
            let mut carry = 0u64;
            for (j, &b) in o.0.iter().enumerate() {
                let cur = r[i + j] as u64 + a as u64 * b as u64 + carry;
                r[i + j] = cur as u32;
                carry = cur >> 32;
            }
            let mut k = i + o.0.len();
            while carry > 0 {
                let cur = r[k] as u64 + carry;
                r[k] = cur as u32;
                carry = cur >> 32;
                k += 1;
            }
        }
        Big(r).normalized()
    }

    fn cmp_big(&self, o: &Big) -> Ordering {
        if self.0.len() != o.0.len() {
            return self.0.len().cmp(&o.0.len());
        }
        for i in (0..self.0.len()).rev() {
            if self.0[i] != o.0[i] {
                return self.0[i].cmp(&o.0[i]);
            }
        }
        Ordering::Equal
    }
}

// Sign and magnitude of a*b.
fn sprod(a: i128, b: i128) -> (bool, Big) {
    let m = Big::from_u128(a.unsigned_abs()).times(&Big::from_u128(b.unsigned_abs()));
    let neg = (a < 0) != (b < 0) && !m.is_zero();
    (neg, m)
}

// Compares a.0 / a.1 with b.0 / b.1 (both denominators positive).
fn cmp_rat(a: (i128, i128), b: (i128, i128)) -> Ordering {
    if let (Some(x), Some(y)) = (a.0.checked_mul(b.1), b.0.checked_mul(a.1)) {
        return x.cmp(&y);
    }
    let (ln, lm) = sprod(a.0, b.1);
    let (rn, rm) = sprod(b.0, a.1);
    match (ln, rn) {
        (false, true) => Ordering::Greater,
        (true, false) => Ordering::Less,
        (false, false) => lm.cmp_big(&rm),
        (true, true) => rm.cmp_big(&lm),
    }
}

// ---------------------------------------------------------------------------
// Request
// ---------------------------------------------------------------------------

#[derive(Clone, Copy, Debug)]
enum Func {
    Filled,
    Uniq,
    Sum,
    Mean,
    Min,
    Max,
    Median,
    Dev,
    First,
    Last,
    Pct(u32),
}

#[derive(Debug)]
enum ItemSpec {
    Count,
    Plain(String),
    Func(Func, String),
}

struct Req {
    keys: Vec<String>,
    items: Vec<ItemSpec>,
    sort: Vec<(usize, bool)>, // (0-based item index, descending)
    top: Option<usize>,
}

fn is_ident(s: &str) -> bool {
    !s.is_empty() && s.chars().all(|c| c.is_alphanumeric() || c == '_')
}

// Digits only, no leading zero (except "0" itself).
fn is_plain_number(d: &str) -> bool {
    !d.is_empty() && d.bytes().all(|b| b.is_ascii_digit()) && !(d.len() > 1 && d.starts_with('0'))
}

fn parse_request(line: &str) -> Option<Req> {
    let toks: Vec<&str> = line.split(' ').collect();
    let mut p = 0;
    let mut keys = Vec::new();
    if toks.get(p) == Some(&"KEY") {
        keys = parse_names(toks.get(p + 1)?)?;
        p += 2;
    }
    if toks.get(p) != Some(&"SHOW") {
        return None;
    }
    let items = parse_items(toks.get(p + 1)?)?;
    p += 2;
    let mut sort = Vec::new();
    if toks.get(p) == Some(&"SORT") {
        sort = parse_sort(toks.get(p + 1)?, items.len())?;
        p += 2;
    }
    let mut top = None;
    if toks.get(p) == Some(&"TOP") {
        top = Some(parse_top(toks.get(p + 1)?)?);
        p += 2;
    }
    if p != toks.len() {
        return None;
    }
    Some(Req { keys, items, sort, top })
}

fn parse_names(s: &str) -> Option<Vec<String>> {
    s.split(',')
        .map(|n| if is_ident(n) { Some(n.to_string()) } else { None })
        .collect()
}

fn parse_items(s: &str) -> Option<Vec<ItemSpec>> {
    s.split(',').map(parse_item).collect()
}

fn parse_item(t: &str) -> Option<ItemSpec> {
    if let Some(open) = t.find('(') {
        if !t.ends_with(')') {
            return None;
        }
        let name = &t[..open];
        let arg = &t[open + 1..t.len() - 1];
        if !is_ident(arg) {
            return None;
        }
        return Some(ItemSpec::Func(parse_func(name)?, arg.to_string()));
    }
    if t == "count" {
        return Some(ItemSpec::Count);
    }
    if is_ident(t) {
        return Some(ItemSpec::Plain(t.to_string()));
    }
    None
}

fn parse_func(name: &str) -> Option<Func> {
    Some(match name {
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
        _ => {
            let digits = name.strip_prefix('p')?;
            if !is_plain_number(digits) {
                return None;
            }
            let n: u32 = digits.parse().ok()?;
            if n > 100 {
                return None;
            }
            Func::Pct(n)
        }
    })
}

fn parse_sort(s: &str, nitems: usize) -> Option<Vec<(usize, bool)>> {
    let mut v = Vec::new();
    for part in s.split(',') {
        let (desc, digits) = match part.strip_prefix('-') {
            Some(d) => (true, d),
            None => (false, part),
        };
        if !is_plain_number(digits) {
            return None;
        }
        let k: usize = digits.parse().ok()?;
        if k == 0 || k > nitems {
            return None;
        }
        v.push((k - 1, desc));
    }
    Some(v)
}

fn parse_top(s: &str) -> Option<usize> {
    if !is_plain_number(s) {
        return None;
    }
    let n: usize = s.parse().ok()?;
    if n == 0 || n > 1_000_000 {
        return None;
    }
    Some(n)
}

// ---------------------------------------------------------------------------
// CSV
// ---------------------------------------------------------------------------

// Returns None on a CSV error. Empty records (empty lines) are skipped.
fn parse_csv(b: &[u8]) -> Option<Vec<Vec<String>>> {
    let n = b.len();
    let mut i = 0;
    let mut recs = Vec::new();
    while i < n {
        if b[i] == b'\n' {
            i += 1;
            continue;
        }
        if b[i] == b'\r' && i + 1 < n && b[i + 1] == b'\n' {
            i += 2;
            continue;
        }
        let mut rec: Vec<String> = Vec::new();
        loop {
            let text: String;
            if i < n && b[i] == b'"' {
                i += 1;
                let mut buf: Vec<u8> = Vec::new();
                loop {
                    if i >= n {
                        return None; // missing closing quote
                    }
                    if b[i] == b'"' {
                        if i + 1 < n && b[i + 1] == b'"' {
                            buf.push(b'"');
                            i += 2;
                        } else {
                            i += 1;
                            break;
                        }
                    } else {
                        buf.push(b[i]);
                        i += 1;
                    }
                }
                text = String::from_utf8(buf).ok()?;
            } else {
                let start = i;
                while i < n
                    && b[i] != b','
                    && b[i] != b'\n'
                    && !(b[i] == b'\r' && i + 1 < n && b[i + 1] == b'\n')
                {
                    i += 1;
                }
                text = String::from_utf8(b[start..i].to_vec()).ok()?;
            }
            rec.push(text);
            if i >= n {
                break;
            }
            if b[i] == b',' {
                i += 1;
                continue;
            }
            if b[i] == b'\n' {
                i += 1;
                break;
            }
            if b[i] == b'\r' && i + 1 < n && b[i + 1] == b'\n' {
                i += 2;
                break;
            }
            return None; // text after a closing quote
        }
        recs.push(rec);
    }
    Some(recs)
}

// ---------------------------------------------------------------------------
// Numbers
// ---------------------------------------------------------------------------

fn parse_number(s: &str) -> Option<i128> {
    let t = s.trim_matches(' ');
    if t.starts_with('(') {
        if t.len() < 3 || !t.ends_with(')') {
            return None;
        }
        return parse_unsigned(&t[1..t.len() - 1]).map(|v| -v);
    }
    if let Some(r) = t.strip_prefix('-') {
        return parse_unsigned(r).map(|v| -v);
    }
    if let Some(r) = t.strip_prefix('+') {
        return parse_unsigned(r);
    }
    parse_unsigned(t)
}

// Unsigned number with optional thousands separators, optional fraction
// (1..6 digits) and optional trailing '%'. Returns value * 10^8.
fn parse_unsigned(s: &str) -> Option<i128> {
    let (body, pct) = match s.strip_suffix('%') {
        Some(b) => (b, true),
        None => (s, false),
    };
    let (ip, fp) = match body.find('.') {
        Some(p) => (&body[..p], Some(&body[p + 1..])),
        None => (body, None),
    };
    if ip.is_empty() {
        return None;
    }
    if ip.contains(',') {
        for (i, g) in ip.split(',').enumerate() {
            let len_ok = if i == 0 { (1..=3).contains(&g.len()) } else { g.len() == 3 };
            if !len_ok || !g.bytes().all(|b| b.is_ascii_digit()) {
                return None;
            }
        }
    } else if !ip.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    let ndig = ip.bytes().filter(|b| b.is_ascii_digit()).count();
    if ndig > 15 {
        return None;
    }
    let mut mant: i128 = 0;
    for b in ip.bytes().filter(|b| b.is_ascii_digit()) {
        mant = mant * 10 + (b - b'0') as i128;
    }
    let mut f: i32 = 0;
    if let Some(fs) = fp {
        if fs.is_empty() || fs.len() > 6 || !fs.bytes().all(|b| b.is_ascii_digit()) {
            return None;
        }
        for b in fs.bytes() {
            mant = mant * 10 + (b - b'0') as i128;
        }
        f = fs.len() as i32;
    }
    // value = mant / 10^f (/ 100 if percent); scaled by 10^8 this is an integer.
    let exp = 8 - f - if pct { 2 } else { 0 };
    Some(mant * 10i128.pow(exp as u32))
}

// Exact square-root rounding for dev. `p / (d * 10^16)` is the variance.
// Returns round-half-away(sqrt(variance) * 10^4).
fn dev_k(p: &Big, d: u128) -> u128 {
    // m = floor(sqrt(4 * 10^8 * variance)) = floor(sqrt(4p / (d * 10^8)))
    let t = p.times(&Big::from_u128(4));
    let dd = Big::from_u128(d * 100_000_000);
    let mut m: u128 = 0;
    for bit in (0..70u32).rev() {
        let c = m | (1u128 << bit);
        let cb = Big::from_u128(c);
        if cb.times(&cb).times(&dd).cmp_big(&t) != Ordering::Greater {
            m = c;
        }
    }
    // round-half-away(y) = floor((floor(2y) + 1) / 2)
    (m + 1) / 2
}

// ---------------------------------------------------------------------------
// Values and rendering
// ---------------------------------------------------------------------------

enum Val {
    Missing,
    Rat(i128, i128),  // num / den, den > 0
    Dev(Big, u128),   // variance = p / (d * 10^16), d = n(n-1)
    Text(String),
}

fn fmt_scaled(neg: bool, k: u128) -> String {
    let ip = k / 10_000;
    let fp = k % 10_000;
    let mut s = String::new();
    if neg && k > 0 {
        s.push('-');
    }
    s.push_str(&ip.to_string());
    if fp > 0 {
        s.push('.');
        s.push_str(format!("{:04}", fp).trim_end_matches('0'));
    }
    s
}

fn escape(s: &str) -> String {
    let mut o = String::with_capacity(s.len());
    for ch in s.chars() {
        match ch {
            '\n' => o.push_str("\\n"),
            '\r' => o.push_str("\\r"),
            '\\' => o.push_str("\\\\"),
            '|' => o.push_str("\\|"),
            c => o.push(c),
        }
    }
    o
}

fn render(v: &Val) -> String {
    match v {
        Val::Missing => "-".to_string(),
        Val::Rat(n, d) => {
            // round-half-away(n / d * 10^4)
            let a = n.unsigned_abs() * 10_000;
            let q = *d as u128;
            let k = (2 * a + q) / (2 * q);
            fmt_scaled(*n < 0, k)
        }
        Val::Dev(p, d) => fmt_scaled(false, dev_k(p, *d)),
        Val::Text(s) => escape(s),
    }
}

// Orders two values of the same kind; missing values come last in both directions.
fn cmp_key(a: &Val, b: &Val, desc: bool) -> Ordering {
    match (matches!(a, Val::Missing), matches!(b, Val::Missing)) {
        (true, true) => Ordering::Equal,
        (true, false) => Ordering::Greater,
        (false, true) => Ordering::Less,
        _ => {
            let o = match (a, b) {
                (Val::Rat(n1, d1), Val::Rat(n2, d2)) => cmp_rat((*n1, *d1), (*n2, *d2)),
                (Val::Dev(p1, d1), Val::Dev(p2, d2)) => p1
                    .times(&Big::from_u128(*d2))
                    .cmp_big(&p2.times(&Big::from_u128(*d1))),
                (Val::Text(x), Val::Text(y)) => x.cmp(y),
                _ => Ordering::Equal,
            };
            if desc { o.reverse() } else { o }
        }
    }
}

// ---------------------------------------------------------------------------
// Evaluation
// ---------------------------------------------------------------------------

enum Item {
    Count,
    Key(usize),
    Col(Func, usize),
}

fn cell(r: &[String], c: usize) -> &str {
    match r.get(c) {
        Some(s) => s.as_str(),
        None => "",
    }
}

fn col_texts<'a>(g: &'a [usize], rows: &'a [Vec<String>], c: usize) -> impl Iterator<Item = &'a str> + 'a {
    g.iter().map(move |&r| cell(&rows[r], c))
}

fn eval_num(f: Func, xs: Vec<i128>) -> Val {
    let n = xs.len();
    match f {
        Func::Sum => {
            if n == 0 {
                Val::Missing
            } else {
                Val::Rat(xs.iter().sum(), SCALE)
            }
        }
        Func::Mean => {
            if n == 0 {
                Val::Missing
            } else {
                Val::Rat(xs.iter().sum(), n as i128 * SCALE)
            }
        }
        Func::Min => match xs.iter().min() {
            Some(&m) => Val::Rat(m, SCALE),
            None => Val::Missing,
        },
        Func::Max => match xs.iter().max() {
            Some(&m) => Val::Rat(m, SCALE),
            None => Val::Missing,
        },
        Func::Median => {
            if n == 0 {
                return Val::Missing;
            }
            let mut s = xs;
            s.sort_unstable();
            if n % 2 == 1 {
                Val::Rat(s[n / 2], SCALE)
            } else {
                Val::Rat(s[n / 2 - 1] + s[n / 2], 2 * SCALE)
            }
        }
        Func::Pct(p) => {
            if n == 0 {
                return Val::Missing;
            }
            let mut s = xs;
            s.sort_unstable();
            let r = ((p as usize * n + 99) / 100).max(1);
            Val::Rat(s[r - 1], SCALE)
        }
        Func::Dev => {
            if n < 2 {
                return Val::Missing;
            }
            let sum: i128 = xs.iter().sum();
            let mut sq = Big::from_u128(0);
            for &x in &xs {
                let b = Big::from_u128(x.unsigned_abs());
                sq = sq.plus(&b.times(&b));
            }
            // n * sum(X^2) - (sum X)^2 = n^2 * sum of squared deviations (scale 10^16)
            let s_abs = Big::from_u128(sum.unsigned_abs());
            let pnum = Big::from_u128(n as u128).times(&sq).minus(&s_abs.times(&s_abs));
            Val::Dev(pnum, n as u128 * (n as u128 - 1))
        }
        _ => Val::Missing,
    }
}

fn eval_col(f: Func, c: usize, g: &[usize], rows: &[Vec<String>]) -> Val {
    match f {
        Func::Filled => Val::Rat(col_texts(g, rows, c).filter(|s| !s.is_empty()).count() as i128, 1),
        Func::Uniq => {
            let set: HashSet<&str> = col_texts(g, rows, c).filter(|s| !s.is_empty()).collect();
            Val::Rat(set.len() as i128, 1)
        }
        Func::First => match col_texts(g, rows, c).find(|s| !s.is_empty()) {
            Some(s) => Val::Text(s.to_string()),
            None => Val::Missing,
        },
        Func::Last => match col_texts(g, rows, c).filter(|s| !s.is_empty()).last() {
            Some(s) => Val::Text(s.to_string()),
            None => Val::Missing,
        },
        _ => {
            let xs: Vec<i128> = col_texts(g, rows, c).filter_map(parse_number).collect();
            eval_num(f, xs)
        }
    }
}

fn eval(it: &Item, g: &[usize], rows: &[Vec<String>]) -> Val {
    match it {
        Item::Count => Val::Rat(g.len() as i128, 1),
        Item::Key(c) => Val::Text(match g.first() {
            Some(&r) => cell(&rows[r], *c).to_string(),
            None => String::new(),
        }),
        Item::Col(f, c) => eval_col(*f, *c, g, rows),
    }
}

// ---------------------------------------------------------------------------
// Main logic
// ---------------------------------------------------------------------------

fn run(input: &[u8]) -> String {
    let (line, csv) = match input.iter().position(|&c| c == b'\n') {
        Some(p) => (&input[..p], &input[p + 1..]),
        None => (input, &input[input.len()..]),
    };
    let line = if line.last() == Some(&b'\r') { &line[..line.len() - 1] } else { line };
    let line_text = String::from_utf8_lossy(line);
    let req = match parse_request(&line_text) {
        Some(r) => r,
        None => return "ERROR REQUEST\n".to_string(),
    };
    let recs = match parse_csv(csv) {
        Some(r) if !r.is_empty() => r,
        _ => return "ERROR CSV\n".to_string(),
    };

    let header: Vec<String> = recs[0].iter().map(|h| h.trim_matches(' ').to_string()).collect();
    let rows = &recs[1..];
    let find = |name: &str| header.iter().position(|h| h.as_str() == name);

    let mut keys = Vec::new();
    for name in &req.keys {
        match find(name) {
            Some(c) => keys.push(c),
            None => return "ERROR COLUMN\n".to_string(),
        }
    }
    let mut items = Vec::new();
    for spec in &req.items {
        let item = match spec {
            ItemSpec::Count => Item::Count,
            ItemSpec::Plain(name) => {
                let c = match find(name) {
                    Some(c) => c,
                    None => return "ERROR COLUMN\n".to_string(),
                };
                if !keys.contains(&c) {
                    return "ERROR COLUMN\n".to_string();
                }
                Item::Key(c)
            }
            ItemSpec::Func(f, name) => {
                let c = match find(name) {
                    Some(c) => c,
                    None => return "ERROR COLUMN\n".to_string(),
                };
                Item::Col(*f, c)
            }
        };
        items.push(item);
    }

    if rows.iter().any(|r| r.len() > header.len()) {
        return "ERROR FIELDS\n".to_string();
    }

    // Grouping, in order of first appearance.
    let mut groups: Vec<Vec<usize>> = Vec::new();
    if req.keys.is_empty() {
        groups.push((0..rows.len()).collect());
    } else {
        let mut index: HashMap<Vec<&str>, usize> = HashMap::new();
        for (ri, r) in rows.iter().enumerate() {
            let k: Vec<&str> = keys.iter().map(|&c| cell(r, c)).collect();
            let next = groups.len();
            let gi = *index.entry(k).or_insert(next);
            if gi == next {
                groups.push(vec![ri]);
            } else {
                groups[gi].push(ri);
            }
        }
    }

    let vals: Vec<Vec<Val>> = groups
        .iter()
        .map(|g| items.iter().map(|it| eval(it, g, rows)).collect())
        .collect();

    let mut order: Vec<usize> = (0..groups.len()).collect();
    order.sort_by(|&a, &b| {
        for &(ii, desc) in &req.sort {
            let o = cmp_key(&vals[a][ii], &vals[b][ii], desc);
            if o != Ordering::Equal {
                return o;
            }
        }
        Ordering::Equal
    });

    let limit = req.top.unwrap_or(usize::MAX);
    let mut out = String::new();
    for &g in order.iter().take(limit) {
        let parts: Vec<String> = vals[g].iter().map(render).collect();
        out.push_str(&parts.join("|"));
        out.push('\n');
    }
    out
}

fn main() {
    let mut input = Vec::new();
    io::stdin().read_to_end(&mut input).expect("read stdin");
    let out = run(&input);
    let stdout = io::stdout();
    let mut lock = stdout.lock();
    lock.write_all(out.as_bytes()).expect("write stdout");
    lock.flush().expect("flush stdout");
}
