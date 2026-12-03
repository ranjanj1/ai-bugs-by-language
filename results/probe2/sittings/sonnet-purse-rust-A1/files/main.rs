use std::cmp::Ordering;
use std::collections::HashMap;
use std::io::{Read, Write};

const BASE: u64 = 1_000_000_000;

// ---------- Unsigned big integers, base 10^9, little-endian, no high zero limbs ----------

#[derive(Clone, Debug)]
struct Big(Vec<u32>);

impl Big {
    fn zero() -> Big {
        Big(Vec::new())
    }

    fn trimmed(mut v: Vec<u32>) -> Big {
        while v.last() == Some(&0) {
            v.pop();
        }
        Big(v)
    }

    fn from_u64(mut x: u64) -> Big {
        let mut v = Vec::new();
        while x > 0 {
            v.push((x % BASE) as u32);
            x /= BASE;
        }
        Big(v)
    }

    // The argument must consist of ASCII digits only.
    fn from_digits(s: &[u8]) -> Big {
        let mut v = Vec::with_capacity(s.len() / 9 + 1);
        let mut end = s.len();
        while end > 0 {
            let start = end.saturating_sub(9);
            let mut limb = 0u32;
            for &c in &s[start..end] {
                limb = limb * 10 + (c - b'0') as u32;
            }
            v.push(limb);
            end = start;
        }
        Big::trimmed(v)
    }

    fn pow10(k: usize) -> Big {
        let mut v = vec![0u32; k / 9];
        v.push(10u32.pow((k % 9) as u32));
        Big(v)
    }

    fn is_zero(&self) -> bool {
        self.0.is_empty()
    }

    fn is_odd(&self) -> bool {
        self.0.first().map_or(false, |&x| x % 2 == 1)
    }

    // Only for values known to fit.
    fn to_u64(&self) -> u64 {
        let mut r = 0u64;
        for &l in self.0.iter().rev() {
            r = r * BASE + l as u64;
        }
        r
    }

    fn cmp(&self, o: &Big) -> Ordering {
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

    fn add(&self, o: &Big) -> Big {
        let n = self.0.len().max(o.0.len());
        let mut v = Vec::with_capacity(n + 1);
        let mut carry = 0u64;
        for i in 0..n {
            let s = carry
                + *self.0.get(i).unwrap_or(&0) as u64
                + *o.0.get(i).unwrap_or(&0) as u64;
            v.push((s % BASE) as u32);
            carry = s / BASE;
        }
        if carry > 0 {
            v.push(carry as u32);
        }
        Big::trimmed(v)
    }

    // Requires self >= o.
    fn sub(&self, o: &Big) -> Big {
        let mut v = Vec::with_capacity(self.0.len());
        let mut borrow = 0i64;
        for i in 0..self.0.len() {
            let mut t = self.0[i] as i64 - *o.0.get(i).unwrap_or(&0) as i64 - borrow;
            if t < 0 {
                t += BASE as i64;
                borrow = 1;
            } else {
                borrow = 0;
            }
            v.push(t as u32);
        }
        Big::trimmed(v)
    }

    fn mul(&self, o: &Big) -> Big {
        if self.is_zero() || o.is_zero() {
            return Big::zero();
        }
        let mut r = vec![0u32; self.0.len() + o.0.len()];
        for (i, &a) in self.0.iter().enumerate() {
            let mut carry = 0u64;
            for (j, &b) in o.0.iter().enumerate() {
                let cur = r[i + j] as u64 + a as u64 * b as u64 + carry;
                r[i + j] = (cur % BASE) as u32;
                carry = cur / BASE;
            }
            let mut k = i + o.0.len();
            while carry > 0 {
                let cur = r[k] as u64 + carry;
                r[k] = (cur % BASE) as u32;
                carry = cur / BASE;
                k += 1;
            }
        }
        Big::trimmed(r)
    }

    fn div_small(&self, d: u64) -> (Big, u64) {
        let mut q = vec![0u32; self.0.len()];
        let mut r = 0u64;
        for i in (0..self.0.len()).rev() {
            let cur = r * BASE + self.0[i] as u64;
            q[i] = (cur / d) as u32;
            r = cur % d;
        }
        (Big::trimmed(q), r)
    }

    // Divisor must be non-zero.
    fn divrem(&self, o: &Big) -> (Big, Big) {
        if self.cmp(o) == Ordering::Less {
            return (Big::zero(), self.clone());
        }
        let n = o.0.len();
        if n == 1 {
            let (q, r) = self.div_small(o.0[0] as u64);
            return (q, Big::from_u64(r));
        }
        let d = BASE / (o.0[n - 1] as u64 + 1);
        let factor = Big::from_u64(d);
        let v = o.mul(&factor).0;
        let mut u = self.mul(&factor).0;
        u.resize(self.0.len() + 1, 0);
        let m = self.0.len() - n;
        let mut q = vec![0u32; m + 1];
        let top = v[n - 1] as u64;
        let second = v[n - 2] as u64;
        for j in (0..=m).rev() {
            let num = u[j + n] as u64 * BASE + u[j + n - 1] as u64;
            let mut qhat = num / top;
            let mut rhat = num % top;
            while qhat >= BASE || qhat * second > rhat * BASE + u[j + n - 2] as u64 {
                qhat -= 1;
                rhat += top;
                if rhat >= BASE {
                    break;
                }
            }
            let mut carry = 0u64;
            let mut borrow = 0i64;
            for i in 0..n {
                let p = qhat * v[i] as u64 + carry;
                carry = p / BASE;
                let mut t = u[j + i] as i64 - (p % BASE) as i64 - borrow;
                if t < 0 {
                    t += BASE as i64;
                    borrow = 1;
                } else {
                    borrow = 0;
                }
                u[j + i] = t as u32;
            }
            let t = u[j + n] as i64 - carry as i64 - borrow;
            if t < 0 {
                // qhat was one too large: add the divisor back.
                qhat -= 1;
                let mut c = 0u64;
                for i in 0..n {
                    let s = u[j + i] as u64 + v[i] as u64 + c;
                    u[j + i] = (s % BASE) as u32;
                    c = s / BASE;
                }
                u[j + n] = (t + c as i64).rem_euclid(BASE as i64) as u32;
            } else {
                u[j + n] = t as u32;
            }
            q[j] = qhat as u32;
        }
        u.truncate(n);
        let (r, _) = Big::trimmed(u).div_small(d);
        (Big::trimmed(q), r)
    }

    // Quotient rounded half-even.
    fn div_round(&self, d: &Big) -> Big {
        let (q, r) = self.divrem(d);
        let twice = r.add(&r);
        match twice.cmp(d) {
            Ordering::Greater => q.add(&Big::from_u64(1)),
            Ordering::Equal if q.is_odd() => q.add(&Big::from_u64(1)),
            _ => q,
        }
    }

    fn to_digits(&self) -> String {
        match self.0.last() {
            None => "0".to_string(),
            Some(&last) => {
                let mut s = last.to_string();
                for &l in self.0.iter().rev().skip(1) {
                    s.push_str(&format!("{:09}", l));
                }
                s
            }
        }
    }
}

// ---------- Signed integers ----------

#[derive(Clone, Debug)]
struct Int {
    neg: bool,
    mag: Big,
}

impl Int {
    fn new(neg: bool, mag: Big) -> Int {
        let neg = neg && !mag.is_zero();
        Int { neg, mag }
    }

    fn zero() -> Int {
        Int::new(false, Big::zero())
    }

    fn add_signed(&self, neg: bool, mag: &Big) -> Int {
        if self.neg == neg {
            Int::new(neg, self.mag.add(mag))
        } else if self.mag.cmp(mag) != Ordering::Less {
            Int::new(self.neg, self.mag.sub(mag))
        } else {
            Int::new(neg, mag.sub(&self.mag))
        }
    }

    fn format(&self, decimals: usize) -> String {
        let mut digits = self.mag.to_digits();
        if digits.len() < decimals + 1 {
            let pad = "0".repeat(decimals + 1 - digits.len());
            digits = pad + &digits;
        }
        if decimals > 0 {
            digits.insert(digits.len() - decimals, '.');
        }
        if self.neg {
            digits.insert(0, '-');
        }
        digits
    }
}

// ---------- Field parsing ----------

#[derive(Clone, Copy)]
struct Dec<'a> {
    int: &'a str,
    frac: &'a str,
}

fn all_digits(s: &str) -> bool {
    !s.is_empty() && s.bytes().all(|c| c.is_ascii_digit())
}

fn parse_dec(s: &str) -> Result<Dec<'_>, &'static str> {
    match s.split_once('.') {
        Some((a, b)) => {
            if all_digits(a) && all_digits(b) {
                Ok(Dec { int: a, frac: b })
            } else {
                Err("SYNTAX")
            }
        }
        None => {
            if all_digits(s) {
                Ok(Dec { int: s, frac: "" })
            } else {
                Err("SYNTAX")
            }
        }
    }
}

// Value times 10^scale; the fraction must have at most `scale` digits.
fn scaled(int: &str, frac: &str, scale: usize) -> Big {
    let mut s = String::with_capacity(int.len() + scale);
    s.push_str(int);
    s.push_str(frac);
    for _ in frac.len()..scale {
        s.push('0');
    }
    Big::from_digits(s.as_bytes())
}

// Amount in smallest units, if valid for the number of decimals.
fn units(d: Dec, decimals: usize) -> Option<Big> {
    let frac = d.frac.trim_end_matches('0');
    if frac.len() > decimals {
        None
    } else {
        Some(scaled(d.int, frac, decimals))
    }
}

fn positive_units(d: Dec, decimals: usize) -> Result<Big, &'static str> {
    match units(d, decimals) {
        Some(x) if !x.is_zero() => Ok(x),
        _ => Err("AMOUNT"),
    }
}

fn name(s: &str) -> Result<&str, &'static str> {
    if !s.is_empty() && s.len() <= 12 && s.bytes().all(|c| c.is_ascii_alphanumeric()) {
        Ok(s)
    } else {
        Err("SYNTAX")
    }
}

fn code(s: &str) -> Result<&str, &'static str> {
    if s.len() == 3 && s.bytes().all(|c| c.is_ascii_uppercase()) {
        Ok(s)
    } else {
        Err("SYNTAX")
    }
}

// ---------- Bookkeeping ----------

struct Account {
    name: String,
    cur: String,
    decimals: usize,
    bal: Int,
    limit: Big,
}

enum Undo {
    Cur(String),
    Acc,
    Rate((String, String), Option<Big>),
    Bal(usize, Int),
}

#[derive(Default)]
struct Books {
    currencies: HashMap<String, usize>,
    accounts: Vec<Account>,
    names: HashMap<String, usize>,
    rates: HashMap<(String, String), Big>,
    log: Vec<Undo>,
    marks: Vec<usize>,
}

impl Books {
    fn record(&mut self, u: Undo) {
        if !self.marks.is_empty() {
            self.log.push(u);
        }
    }

    fn set_balance(&mut self, i: usize, bal: Int) {
        let old = std::mem::replace(&mut self.accounts[i].bal, bal);
        self.record(Undo::Bal(i, old));
    }

    fn account(&self, n: &str) -> Result<usize, &'static str> {
        self.names.get(n).copied().ok_or("UNKNOWN")
    }

    fn currency(&self, c: &str) -> Result<usize, &'static str> {
        self.currencies.get(c).copied().ok_or("UNKNOWN")
    }

    // Balance after taking `amount` out, checked against the limit.
    fn taken(&self, i: usize, amount: &Big) -> Result<Int, &'static str> {
        let a = &self.accounts[i];
        let new = a.bal.add_signed(true, amount);
        if new.neg && new.mag.cmp(&a.limit) == Ordering::Greater {
            Err("FUNDS")
        } else {
            Ok(new)
        }
    }

    fn exec(&mut self, f: &[&str]) -> Result<Option<String>, &'static str> {
        let ok = Ok(Some("OK".to_string()));
        match (f[0], f.len()) {
            ("CUR", 3) => {
                let c = code(f[1])?;
                let d = f[2].as_bytes();
                if d.len() != 1 || !(b'0'..=b'8').contains(&d[0]) {
                    return Err("SYNTAX");
                }
                if self.currencies.contains_key(c) {
                    return Err("EXISTS");
                }
                self.currencies.insert(c.to_string(), (d[0] - b'0') as usize);
                self.record(Undo::Cur(c.to_string()));
                ok
            }
            ("ACC", 3) | ("ACC", 4) => {
                let n = name(f[1])?;
                let c = code(f[2])?;
                let limit = if f.len() == 4 {
                    Some(parse_dec(f[3])?)
                } else {
                    None
                };
                if self.names.contains_key(n) {
                    return Err("EXISTS");
                }
                let decimals = self.currency(c)?;
                let limit = match limit {
                    Some(l) => units(l, decimals).ok_or("AMOUNT")?,
                    None => Big::zero(),
                };
                self.names.insert(n.to_string(), self.accounts.len());
                self.accounts.push(Account {
                    name: n.to_string(),
                    cur: c.to_string(),
                    decimals,
                    bal: Int::zero(),
                    limit,
                });
                self.record(Undo::Acc);
                ok
            }
            ("RATE", 4) => {
                let from = code(f[1])?;
                let to = code(f[2])?;
                let r = parse_dec(f[3])?;
                if r.frac.len() > 20 {
                    return Err("SYNTAX");
                }
                let value = scaled(r.int, r.frac, 20);
                if value.is_zero() {
                    return Err("SYNTAX");
                }
                self.currency(from)?;
                self.currency(to)?;
                let key = (from.to_string(), to.to_string());
                let old = self.rates.insert(key.clone(), value);
                self.record(Undo::Rate(key, old));
                ok
            }
            ("DEP", 3) | ("WD", 3) => {
                let n = name(f[1])?;
                let amt = parse_dec(f[2])?;
                let i = self.account(n)?;
                let x = positive_units(amt, self.accounts[i].decimals)?;
                let new = if f[0] == "DEP" {
                    self.accounts[i].bal.add_signed(false, &x)
                } else {
                    self.taken(i, &x)?
                };
                self.set_balance(i, new);
                ok
            }
            ("XFER", 4) => {
                let a = name(f[1])?;
                let b = name(f[2])?;
                let amt = parse_dec(f[3])?;
                let i = self.account(a)?;
                let j = self.account(b)?;
                let da = self.accounts[i].decimals;
                let db = self.accounts[j].decimals;
                // None: same currency. Some((rate, multiply)) otherwise.
                let conv: Option<(Big, bool)> = {
                    let ca = &self.accounts[i].cur;
                    let cb = &self.accounts[j].cur;
                    if ca == cb {
                        None
                    } else if let Some(r) = self.rates.get(&(ca.clone(), cb.clone())) {
                        Some((r.clone(), true))
                    } else if let Some(r) = self.rates.get(&(cb.clone(), ca.clone())) {
                        Some((r.clone(), false))
                    } else {
                        return Err("NORATE");
                    }
                };
                let x = positive_units(amt, da)?;
                let new_a = self.taken(i, &x)?;
                let y = match conv {
                    None => x,
                    Some((r, true)) => x.mul(&r).mul(&Big::pow10(db)).div_round(&Big::pow10(da + 20)),
                    Some((r, false)) => x.mul(&Big::pow10(20 + db)).div_round(&r.mul(&Big::pow10(da))),
                };
                self.set_balance(i, new_a);
                let new_b = self.accounts[j].bal.add_signed(false, &y);
                self.set_balance(j, new_b);
                ok
            }
            ("SPLIT", len) if len >= 4 => {
                let a = name(f[1])?;
                let amt = parse_dec(f[2])?;
                let mut parts: Vec<(&str, u64)> = Vec::with_capacity(len - 3);
                for p in &f[3..] {
                    let (b, w) = p.split_once(':').ok_or("SYNTAX")?;
                    let b = name(b)?;
                    if !all_digits(w) || w.len() > 12 {
                        return Err("SYNTAX");
                    }
                    parts.push((b, w.parse::<u64>().map_err(|_| "SYNTAX")?));
                }
                let i = self.account(a)?;
                let mut targets = Vec::with_capacity(parts.len());
                for &(b, _) in &parts {
                    targets.push(self.account(b)?);
                }
                for &t in &targets {
                    if self.accounts[t].cur != self.accounts[i].cur {
                        return Err("CURRENCY");
                    }
                }
                let x = positive_units(amt, self.accounts[i].decimals)?;
                let mut total = Big::zero();
                for &(_, w) in &parts {
                    total = total.add(&Big::from_u64(w));
                }
                if total.is_zero() {
                    return Err("WEIGHT");
                }
                let new_a = self.taken(i, &x)?;

                let mut shares = Vec::with_capacity(parts.len());
                let mut rems = Vec::with_capacity(parts.len());
                let mut given = Big::zero();
                for &(_, w) in &parts {
                    let (q, r) = x.mul(&Big::from_u64(w)).divrem(&total);
                    given = given.add(&q);
                    shares.push(q);
                    rems.push(r);
                }
                let left = x.sub(&given).to_u64() as usize;
                let mut order: Vec<usize> = (0..parts.len()).collect();
                // Stable sort: ties keep the listed order.
                order.sort_by(|&p, &q| rems[q].cmp(&rems[p]));
                let one = Big::from_u64(1);
                for &k in order.iter().take(left) {
                    shares[k] = shares[k].add(&one);
                }

                // Combine the shares of each account before applying them.
                let mut sums: HashMap<usize, Big> = HashMap::new();
                for (k, s) in shares.iter().enumerate() {
                    let e = sums.entry(targets[k]).or_insert_with(Big::zero);
                    *e = e.add(s);
                }
                self.set_balance(i, new_a);
                for (t, s) in sums {
                    if !s.is_zero() {
                        let new = self.accounts[t].bal.add_signed(false, &s);
                        self.set_balance(t, new);
                    }
                }
                ok
            }
            ("INT", 3) => {
                let n = name(f[1])?;
                let (neg, body) = match f[2].strip_prefix('-') {
                    Some(rest) => (true, rest),
                    None => (false, f[2]),
                };
                let p = parse_dec(body)?;
                if p.frac.len() > 10 {
                    return Err("SYNTAX");
                }
                let i = self.account(n)?;
                let pct = scaled(p.int, p.frac, 10);
                let bal = &self.accounts[i].bal;
                let interest = bal.mag.mul(&pct).div_round(&Big::pow10(12));
                let new = bal.add_signed(bal.neg != neg, &interest);
                self.set_balance(i, new);
                ok
            }
            ("BAL", 2) => {
                let n = name(f[1])?;
                let i = self.account(n)?;
                let a = &self.accounts[i];
                Ok(Some(a.bal.format(a.decimals)))
            }
            ("TOTAL", 2) => {
                let c = code(f[1])?;
                let decimals = self.currency(c)?;
                let mut pos = Big::zero();
                let mut neg = Big::zero();
                for a in self.accounts.iter().filter(|a| a.cur == c) {
                    if a.bal.neg {
                        neg = neg.add(&a.bal.mag);
                    } else if !a.bal.mag.is_zero() {
                        pos = pos.add(&a.bal.mag);
                    }
                }
                let sum = Int::new(false, pos).add_signed(true, &neg);
                Ok(Some(sum.format(decimals)))
            }
            ("BEGIN", 1) => {
                self.marks.push(self.log.len());
                ok
            }
            ("COMMIT", 1) => {
                self.marks.pop().ok_or("UNKNOWN")?;
                if self.marks.is_empty() {
                    self.log.clear();
                }
                ok
            }
            ("ROLLBACK", 1) => {
                let mark = self.marks.pop().ok_or("UNKNOWN")?;
                while self.log.len() > mark {
                    match self.log.pop() {
                        Some(Undo::Cur(c)) => {
                            self.currencies.remove(&c);
                        }
                        Some(Undo::Acc) => {
                            if let Some(a) = self.accounts.pop() {
                                self.names.remove(&a.name);
                            }
                        }
                        Some(Undo::Rate(key, old)) => match old {
                            Some(v) => {
                                self.rates.insert(key, v);
                            }
                            None => {
                                self.rates.remove(&key);
                            }
                        },
                        Some(Undo::Bal(i, old)) => {
                            self.accounts[i].bal = old;
                        }
                        None => break,
                    }
                }
                ok
            }
            _ => Err("SYNTAX"),
        }
    }
}

fn main() {
    let mut raw = Vec::new();
    std::io::stdin()
        .read_to_end(&mut raw)
        .expect("failed to read input");
    let text = String::from_utf8_lossy(&raw);
    let mut lines: Vec<&str> = text.split('\n').collect();
    if lines.last() == Some(&"") {
        lines.pop();
    }
    let mut books = Books::default();
    let stdout = std::io::stdout();
    let mut out = std::io::BufWriter::new(stdout.lock());
    for line in lines {
        let line = line.strip_suffix('\r').unwrap_or(line);
        let fields: Vec<&str> = line.split(' ').collect();
        let result = match books.exec(&fields) {
            Ok(Some(s)) => writeln!(out, "{}", s),
            Ok(None) => Ok(()),
            Err(e) => writeln!(out, "ERR {}", e),
        };
        result.expect("failed to write output");
    }
    out.flush().expect("failed to write output");
}
