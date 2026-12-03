use std::cmp::Ordering;
use std::collections::HashMap;
use std::io::{Read, Write};

// ---------- unsigned big integers: little-endian limbs, base 1e9, no high zeros ----------
const B: u64 = 1_000_000_000;
type Mag = Vec<u32>;

fn trim(a: &mut Mag) {
    while a.last() == Some(&0) {
        a.pop();
    }
}

fn parse_digits(s: &[u8]) -> Mag {
    let mut r = Vec::with_capacity(s.len() / 9 + 1);
    let mut end = s.len();
    while end > 0 {
        let st = end.saturating_sub(9);
        r.push(s[st..end].iter().fold(0u32, |v, &c| v * 10 + (c - b'0') as u32));
        end = st;
    }
    trim(&mut r);
    r
}

fn from_u64(mut v: u64) -> Mag {
    let mut r = Vec::new();
    while v > 0 {
        r.push((v % B) as u32);
        v /= B;
    }
    r
}

fn pow10(k: usize) -> Mag {
    let mut r = vec![0u32; k / 9];
    r.push(10u32.pow((k % 9) as u32));
    r
}

fn to_dec(a: &Mag) -> String {
    match a.last() {
        None => "0".to_string(),
        Some(t) => {
            let mut s = t.to_string();
            for l in a.iter().rev().skip(1) {
                s.push_str(&format!("{:09}", l));
            }
            s
        }
    }
}

fn cmp(a: &Mag, b: &Mag) -> Ordering {
    a.len()
        .cmp(&b.len())
        .then_with(|| a.iter().rev().cmp(b.iter().rev()))
}

fn add(a: &Mag, b: &Mag) -> Mag {
    let (a, b) = if a.len() >= b.len() { (a, b) } else { (b, a) };
    let mut r = Vec::with_capacity(a.len() + 1);
    let mut c = 0u32;
    for i in 0..a.len() {
        let mut v = a[i] + c + if i < b.len() { b[i] } else { 0 };
        c = 0;
        if v >= B as u32 {
            v -= B as u32;
            c = 1;
        }
        r.push(v);
    }
    if c > 0 {
        r.push(c);
    }
    r
}

// requires a >= b
fn sub(a: &Mag, b: &Mag) -> Mag {
    let mut r = Vec::with_capacity(a.len());
    let mut c = 0i64;
    for i in 0..a.len() {
        let mut v = a[i] as i64 - c - if i < b.len() { b[i] as i64 } else { 0 };
        c = 0;
        if v < 0 {
            v += B as i64;
            c = 1;
        }
        r.push(v as u32);
    }
    trim(&mut r);
    r
}

fn mul(a: &Mag, b: &Mag) -> Mag {
    if a.is_empty() || b.is_empty() {
        return Vec::new();
    }
    let mut r = vec![0u32; a.len() + b.len()];
    for i in 0..a.len() {
        let mut c = 0u64;
        for j in 0..b.len() {
            let v = r[i + j] as u64 + a[i] as u64 * b[j] as u64 + c;
            r[i + j] = (v % B) as u32;
            c = v / B;
        }
        r[i + b.len()] = c as u32;
    }
    trim(&mut r);
    r
}

fn divrem_small(a: &Mag, d: u32) -> (Mag, u32) {
    let mut q = vec![0u32; a.len()];
    let mut rem = 0u64;
    for i in (0..a.len()).rev() {
        let cur = rem * B + a[i] as u64;
        q[i] = (cur / d as u64) as u32;
        rem = cur % d as u64;
    }
    trim(&mut q);
    (q, rem as u32)
}

fn divrem(a: &Mag, b: &Mag) -> (Mag, Mag) {
    if cmp(a, b) == Ordering::Less {
        return (Vec::new(), a.clone());
    }
    if b.len() == 1 {
        let (q, r) = divrem_small(a, b[0]);
        return (q, from_u64(r as u64));
    }
    let n = b.len();
    let f = (B / (b[n - 1] as u64 + 1)) as u32;
    let fm = vec![f];
    let v = mul(b, &fm);
    let mut u = mul(a, &fm);
    u.resize(a.len() + 1, 0);
    let m = a.len() - n;
    let mut q = vec![0u32; m + 1];
    for j in (0..=m).rev() {
        let num = u[j + n] as u64 * B + u[j + n - 1] as u64;
        let mut qh = num / v[n - 1] as u64;
        let mut rh = num % v[n - 1] as u64;
        while qh >= B || qh * v[n - 2] as u64 > rh * B + u[j + n - 2] as u64 {
            qh -= 1;
            rh += v[n - 1] as u64;
            if rh >= B {
                break;
            }
        }
        let mut carry = 0u64;
        let mut borrow = 0i64;
        for i in 0..n {
            let p = qh * v[i] as u64 + carry;
            carry = p / B;
            let mut t = u[i + j] as i64 - borrow - (p % B) as i64;
            borrow = 0;
            if t < 0 {
                t += B as i64;
                borrow = 1;
            }
            u[i + j] = t as u32;
        }
        let t = u[j + n] as i64 - borrow - carry as i64;
        if t < 0 {
            qh -= 1;
            let mut c = 0u64;
            for i in 0..n {
                let s = u[i + j] as u64 + v[i] as u64 + c;
                u[i + j] = (s % B) as u32;
                c = s / B;
            }
            u[j + n] = (t + c as i64) as u32;
        } else {
            u[j + n] = t as u32;
        }
        q[j] = qh as u32;
    }
    trim(&mut q);
    trim(&mut u);
    let (r, _) = divrem_small(&u, f);
    (q, r)
}

fn div_half_even(a: &Mag, b: &Mag) -> Mag {
    let (q, r) = divrem(a, b);
    let up = match cmp(&add(&r, &r), b) {
        Ordering::Less => false,
        Ordering::Greater => true,
        // the base is even, so the parity of the lowest limb is the parity of q
        Ordering::Equal => q.first().is_some_and(|l| l % 2 == 1),
    };
    if up { add(&q, &vec![1]) } else { q }
}

// ---------- signed ----------
#[derive(Clone, Default)]
struct Int {
    neg: bool,
    mag: Mag,
}

impl Int {
    fn new(neg: bool, mag: Mag) -> Int {
        Int { neg: neg && !mag.is_empty(), mag }
    }
    fn plus(&self, neg: bool, m: &Mag) -> Int {
        if self.neg == neg {
            return Int::new(neg, add(&self.mag, m));
        }
        match cmp(&self.mag, m) {
            Ordering::Less => Int::new(neg, sub(m, &self.mag)),
            _ => Int::new(self.neg, sub(&self.mag, m)),
        }
    }
    fn print(&self, d: usize) -> String {
        let mut s = to_dec(&self.mag);
        if d > 0 {
            if s.len() <= d {
                s = "0".repeat(d + 1 - s.len()) + &s;
            }
            s.insert(s.len() - d, '.');
        }
        if self.neg {
            s.insert(0, '-');
        }
        s
    }
}

// ---------- field parsing ----------
fn is_name(s: &str) -> bool {
    (1..=12).contains(&s.len()) && s.bytes().all(|c| c.is_ascii_alphanumeric())
}

fn is_code(s: &str) -> bool {
    s.len() == 3 && s.bytes().all(|c| c.is_ascii_uppercase())
}

fn is_digits(s: &str) -> bool {
    !s.is_empty() && s.bytes().all(|c| c.is_ascii_digit())
}

#[derive(Clone, Copy)]
struct Dec<'a> {
    ip: &'a str,
    fp: &'a str,
}

fn parse_dec(s: &str) -> Result<Dec<'_>, &'static str> {
    let (ip, fp) = match s.split_once('.') {
        Some((i, f)) => {
            if !is_digits(f) {
                return Err("SYNTAX");
            }
            (i, f)
        }
        None => (s, ""),
    };
    if !is_digits(ip) {
        return Err("SYNTAX");
    }
    Ok(Dec { ip, fp })
}

impl Dec<'_> {
    // value times 10^k, where k >= number of decimals
    fn scaled(&self, k: usize) -> Mag {
        let mut s = String::with_capacity(self.ip.len() + k);
        s.push_str(self.ip);
        s.push_str(self.fp);
        s.extend(std::iter::repeat_n('0', k - self.fp.len()));
        parse_digits(s.as_bytes())
    }
    fn minor(&self, d: usize) -> Result<Mag, &'static str> {
        let fp = self.fp.trim_end_matches('0');
        if fp.len() > d {
            return Err("AMOUNT");
        }
        Ok(Dec { ip: self.ip, fp }.scaled(d))
    }
    fn amount(&self, d: usize) -> Result<Mag, &'static str> {
        let m = self.minor(d)?;
        if m.is_empty() { Err("AMOUNT") } else { Ok(m) }
    }
}

// ---------- books ----------
struct Acc {
    name: String,
    cur: String,
    limit: Mag,
    bal: Int,
}

enum Undo {
    Cur(String),
    Acc,
    Rate((String, String), Option<(Mag, usize)>),
    Bal(usize, Int),
}

#[derive(Default)]
struct Books {
    curs: HashMap<String, usize>,
    accs: Vec<Acc>,
    names: HashMap<String, usize>,
    // rate digits and number of decimals
    rates: HashMap<(String, String), (Mag, usize)>,
    log: Vec<Undo>,
    marks: Vec<usize>,
}

type Res = Result<Option<String>, &'static str>;

fn need(ok: bool) -> Result<(), &'static str> {
    if ok { Ok(()) } else { Err("SYNTAX") }
}

impl Books {
    fn record(&mut self, u: Undo) {
        if !self.marks.is_empty() {
            self.log.push(u);
        }
    }
    fn set_bal(&mut self, i: usize, v: Int) {
        let old = std::mem::replace(&mut self.accs[i].bal, v);
        self.record(Undo::Bal(i, old));
    }
    fn acc(&self, name: &str) -> Result<usize, &'static str> {
        self.names.get(name).copied().ok_or("UNKNOWN")
    }
    fn cur(&self, code: &str) -> Result<usize, &'static str> {
        self.curs.get(code).copied().ok_or("UNKNOWN")
    }
    fn digits(&self, i: usize) -> usize {
        self.curs[&self.accs[i].cur]
    }
    fn after_take(&self, i: usize, amt: &Mag) -> Result<Int, &'static str> {
        let a = &self.accs[i];
        let nb = a.bal.plus(true, amt);
        if nb.neg && cmp(&nb.mag, &a.limit) == Ordering::Greater {
            return Err("FUNDS");
        }
        Ok(nb)
    }

    fn exec(&mut self, line: &str) -> Res {
        let f: Vec<&str> = line.split(' ').collect();
        let n = f.len();
        match f[0] {
            "CUR" => {
                need(n == 3 && is_code(f[1]))?;
                need(f[2].len() == 1 && (b'0'..=b'8').contains(&f[2].as_bytes()[0]))?;
                if self.curs.contains_key(f[1]) {
                    return Err("EXISTS");
                }
                let d = (f[2].as_bytes()[0] - b'0') as usize;
                self.curs.insert(f[1].to_string(), d);
                self.record(Undo::Cur(f[1].to_string()));
            }
            "ACC" => {
                need((n == 3 || n == 4) && is_name(f[1]) && is_code(f[2]))?;
                let lim = parse_dec(if n == 4 { f[3] } else { "0" })?;
                if self.names.contains_key(f[1]) {
                    return Err("EXISTS");
                }
                let d = self.cur(f[2])?;
                let limit = lim.minor(d)?;
                self.names.insert(f[1].to_string(), self.accs.len());
                self.accs.push(Acc {
                    name: f[1].to_string(),
                    cur: f[2].to_string(),
                    limit,
                    bal: Int::default(),
                });
                self.record(Undo::Acc);
            }
            "RATE" => {
                need(n == 4 && is_code(f[1]) && is_code(f[2]))?;
                let r = parse_dec(f[3])?;
                need(r.fp.len() <= 20)?;
                let m = r.scaled(r.fp.len());
                need(!m.is_empty())?;
                self.cur(f[1])?;
                self.cur(f[2])?;
                let key = (f[1].to_string(), f[2].to_string());
                let old = self.rates.insert(key.clone(), (m, r.fp.len()));
                self.record(Undo::Rate(key, old));
            }
            "DEP" | "WD" => {
                need(n == 3 && is_name(f[1]))?;
                let amt = parse_dec(f[2])?;
                let i = self.acc(f[1])?;
                let amt = amt.amount(self.digits(i))?;
                let nb = if f[0] == "DEP" {
                    self.accs[i].bal.plus(false, &amt)
                } else {
                    self.after_take(i, &amt)?
                };
                self.set_bal(i, nb);
            }
            "XFER" => {
                need(n == 4 && is_name(f[1]) && is_name(f[2]))?;
                let amt = parse_dec(f[3])?;
                let a = self.acc(f[1])?;
                let b = self.acc(f[2])?;
                let (da, db) = (self.digits(a), self.digits(b));
                let (ca, cb) = (&self.accs[a].cur, &self.accs[b].cur);
                let (amt, got) = if ca == cb {
                    let amt = amt.amount(da)?;
                    (amt.clone(), amt)
                } else if let Some((r, dr)) = self.rates.get(&(ca.clone(), cb.clone())) {
                    let amt = amt.amount(da)?;
                    let num = mul(&mul(&amt, r), &pow10(db));
                    let got = div_half_even(&num, &pow10(da + dr));
                    (amt, got)
                } else if let Some((r, dr)) = self.rates.get(&(cb.clone(), ca.clone())) {
                    let amt = amt.amount(da)?;
                    let num = mul(&amt, &pow10(dr + db));
                    let got = div_half_even(&num, &mul(r, &pow10(da)));
                    (amt, got)
                } else {
                    return Err("NORATE");
                };
                let nb = self.after_take(a, &amt)?;
                self.set_bal(a, nb);
                let nb = self.accs[b].bal.plus(false, &got);
                self.set_bal(b, nb);
            }
            "SPLIT" => {
                need(n >= 4 && is_name(f[1]))?;
                let amt = parse_dec(f[2])?;
                let mut parts: Vec<(&str, u64)> = Vec::with_capacity(n - 3);
                for p in &f[3..] {
                    let (b, w) = p.split_once(':').ok_or("SYNTAX")?;
                    need(is_name(b) && is_digits(w) && w.len() <= 12)?;
                    parts.push((b, w.parse().unwrap()));
                }
                let a = self.acc(f[1])?;
                let mut idx = Vec::with_capacity(parts.len());
                for (b, _) in &parts {
                    idx.push(self.acc(b)?);
                }
                if idx.iter().any(|&i| self.accs[i].cur != self.accs[a].cur) {
                    return Err("CURRENCY");
                }
                let amt = amt.amount(self.digits(a))?;
                let total: u64 = parts.iter().map(|p| p.1).sum();
                if total == 0 {
                    return Err("WEIGHT");
                }
                let nb = self.after_take(a, &amt)?;
                let w = from_u64(total);
                let mut shares = Vec::with_capacity(parts.len());
                let mut rems = Vec::with_capacity(parts.len());
                let mut left = amt.clone();
                for p in &parts {
                    let (q, r) = divrem(&mul(&amt, &from_u64(p.1)), &w);
                    shares.push(q);
                    rems.push(r);
                }
                for s in &shares {
                    left = sub(&left, s);
                }
                let extra = left
                    .iter()
                    .rev()
                    .fold(0usize, |v, &l| v * B as usize + l as usize);
                let mut order: Vec<usize> = (0..parts.len()).collect();
                order.sort_by(|&x, &y| cmp(&rems[y], &rems[x]));
                for &i in &order[..extra] {
                    shares[i] = add(&shares[i], &vec![1]);
                }
                // accumulate per account so each is written once
                let mut sums: HashMap<usize, Mag> = HashMap::new();
                for (i, s) in idx.iter().zip(&shares) {
                    let e = sums.entry(*i).or_default();
                    *e = add(e, s);
                }
                self.set_bal(a, nb);
                for (i, s) in sums {
                    let nb = self.accs[i].bal.plus(false, &s);
                    self.set_bal(i, nb);
                }
            }
            "INT" => {
                need(n == 3 && is_name(f[1]))?;
                let (neg, body) = match f[2].strip_prefix('-') {
                    Some(b) => (true, b),
                    None => (false, f[2]),
                };
                let p = parse_dec(body)?;
                need(p.fp.len() <= 10)?;
                let i = self.acc(f[1])?;
                let bal = &self.accs[i].bal;
                let num = mul(&bal.mag, &p.scaled(p.fp.len()));
                let int = div_half_even(&num, &pow10(p.fp.len() + 2));
                let nb = bal.plus(bal.neg != neg, &int);
                self.set_bal(i, nb);
            }
            "BAL" => {
                need(n == 2 && is_name(f[1]))?;
                let i = self.acc(f[1])?;
                return Ok(Some(self.accs[i].bal.print(self.digits(i))));
            }
            "TOTAL" => {
                need(n == 2 && is_code(f[1]))?;
                let d = self.cur(f[1])?;
                let mut t = Int::default();
                for a in self.accs.iter().filter(|a| a.cur == f[1]) {
                    t = t.plus(a.bal.neg, &a.bal.mag);
                }
                return Ok(Some(t.print(d)));
            }
            "BEGIN" => {
                need(n == 1)?;
                self.marks.push(self.log.len());
            }
            "COMMIT" => {
                need(n == 1)?;
                self.marks.pop().ok_or("UNKNOWN")?;
                if self.marks.is_empty() {
                    self.log.clear();
                }
            }
            "ROLLBACK" => {
                need(n == 1)?;
                let m = self.marks.pop().ok_or("UNKNOWN")?;
                while self.log.len() > m {
                    match self.log.pop().unwrap() {
                        Undo::Cur(c) => {
                            self.curs.remove(&c);
                        }
                        Undo::Acc => {
                            let a = self.accs.pop().unwrap();
                            self.names.remove(&a.name);
                        }
                        Undo::Rate(k, Some(v)) => {
                            self.rates.insert(k, v);
                        }
                        Undo::Rate(k, None) => {
                            self.rates.remove(&k);
                        }
                        Undo::Bal(i, v) => self.accs[i].bal = v,
                    }
                }
            }
            _ => return Err("SYNTAX"),
        }
        Ok(None)
    }
}

fn main() {
    let mut raw = Vec::new();
    std::io::stdin().read_to_end(&mut raw).unwrap();
    let text = String::from_utf8_lossy(&raw);
    let mut out = String::new();
    let mut books = Books::default();
    let text = text.trim_end_matches(['\n', '\r']);
    for line in text.split('\n').filter(|_| !text.is_empty()) {
        let line = line.strip_suffix('\r').unwrap_or(line);
        match books.exec(line) {
            Ok(None) => out.push_str("OK"),
            Ok(Some(s)) => out.push_str(&s),
            Err(e) => {
                out.push_str("ERR ");
                out.push_str(e);
            }
        }
        out.push('\n');
    }
    std::io::stdout().write_all(out.as_bytes()).unwrap();
}
