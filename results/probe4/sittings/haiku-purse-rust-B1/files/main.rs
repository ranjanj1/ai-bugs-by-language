use std::cmp::Ordering;
use std::collections::HashMap;
use std::io::{self, Read, Write};

// ===================== Unsigned big integers =====================
// Base 2^32, little-endian limbs, normalized (no high zero limbs; zero is empty).

#[derive(Clone, Debug, PartialEq, Eq)]
struct Big(Vec<u32>);

impl Ord for Big {
    fn cmp(&self, o: &Big) -> Ordering {
        match self.0.len().cmp(&o.0.len()) {
            Ordering::Equal => {
                for i in (0..self.0.len()).rev() {
                    if self.0[i] != o.0[i] {
                        return self.0[i].cmp(&o.0[i]);
                    }
                }
                Ordering::Equal
            }
            ord => ord,
        }
    }
}

impl PartialOrd for Big {
    fn partial_cmp(&self, o: &Big) -> Option<Ordering> {
        Some(self.cmp(o))
    }
}

// Shift left by s bits (0 <= s < 32), returning src.len() + 1 limbs.
fn shl_vec(src: &[u32], s: u32) -> Vec<u32> {
    let mut out = Vec::with_capacity(src.len() + 1);
    if s == 0 {
        out.extend_from_slice(src);
        out.push(0);
    } else {
        let mut carry = 0u32;
        for &x in src {
            out.push((x << s) | carry);
            carry = x >> (32 - s);
        }
        out.push(carry);
    }
    out
}

impl Big {
    fn zero() -> Big {
        Big(Vec::new())
    }

    fn one() -> Big {
        Big(vec![1])
    }

    fn is_zero(&self) -> bool {
        self.0.is_empty()
    }

    fn is_odd(&self) -> bool {
        self.0.first().is_some_and(|x| (x & 1) == 1)
    }

    fn norm(mut self) -> Big {
        while let Some(&0) = self.0.last() {
            self.0.pop();
        }
        self
    }

    fn from_u128(mut v: u128) -> Big {
        let mut l = Vec::new();
        while v > 0 {
            l.push(v as u32);
            v >>= 32;
        }
        Big(l)
    }

    // `s` must consist of ASCII digits only (empty gives zero).
    fn from_digits(s: &str) -> Big {
        let mut chunks: Vec<&str> = Vec::new();
        let mut end = s.len();
        while end > 0 {
            let start = end.saturating_sub(9);
            chunks.push(&s[start..end]);
            end = start;
        }
        let mut r = Big::zero();
        for c in chunks.iter().rev() {
            let v: u32 = c.parse().unwrap();
            r = r.mul_small_add(10u32.pow(c.len() as u32), v);
        }
        r
    }

    fn pow10(k: u32) -> Big {
        let mut r = Big::one();
        for _ in 0..k {
            r = r.mul_small_add(10, 0);
        }
        r
    }

    fn mul_small_add(&self, m: u32, a: u32) -> Big {
        let mut out = Vec::with_capacity(self.0.len() + 1);
        let mut carry = a as u64;
        for &x in &self.0 {
            let t = x as u64 * m as u64 + carry;
            out.push(t as u32);
            carry = t >> 32;
        }
        while carry > 0 {
            out.push(carry as u32);
            carry >>= 32;
        }
        Big(out).norm()
    }

    fn add(&self, o: &Big) -> Big {
        let n = self.0.len().max(o.0.len());
        let mut out = Vec::with_capacity(n + 1);
        let mut carry = 0u64;
        for i in 0..n {
            let a = *self.0.get(i).unwrap_or(&0) as u64;
            let b = *o.0.get(i).unwrap_or(&0) as u64;
            let t = a + b + carry;
            out.push(t as u32);
            carry = t >> 32;
        }
        if carry > 0 {
            out.push(carry as u32);
        }
        Big(out).norm()
    }

    // Requires self >= o.
    fn sub(&self, o: &Big) -> Big {
        let mut out = Vec::with_capacity(self.0.len());
        let mut borrow = 0i64;
        for i in 0..self.0.len() {
            let a = self.0[i] as i64;
            let b = *o.0.get(i).unwrap_or(&0) as i64;
            let mut t = a - b - borrow;
            if t < 0 {
                t += 1i64 << 32;
                borrow = 1;
            } else {
                borrow = 0;
            }
            out.push(t as u32);
        }
        Big(out).norm()
    }

    fn mul(&self, o: &Big) -> Big {
        if self.is_zero() || o.is_zero() {
            return Big::zero();
        }
        let mut out = vec![0u32; self.0.len() + o.0.len()];
        for (i, &x) in self.0.iter().enumerate() {
            let mut carry: u64 = 0;
            for (j, &y) in o.0.iter().enumerate() {
                let t = x as u64 * y as u64 + out[i + j] as u64 + carry;
                out[i + j] = t as u32;
                carry = t >> 32;
            }
            let mut k = i + o.0.len();
            while carry > 0 {
                let t = out[k] as u64 + carry;
                out[k] = t as u32;
                carry = t >> 32;
                k += 1;
            }
        }
        Big(out).norm()
    }

    fn divmod_small(&self, d: u32) -> (Big, u32) {
        let mut out = vec![0u32; self.0.len()];
        let mut rem: u64 = 0;
        for i in (0..self.0.len()).rev() {
            let cur = (rem << 32) | self.0[i] as u64;
            out[i] = (cur / d as u64) as u32;
            rem = cur % d as u64;
        }
        (Big(out).norm(), rem as u32)
    }

    // Knuth algorithm D. Returns (quotient, remainder). `b` must be nonzero.
    fn divmod(&self, b: &Big) -> (Big, Big) {
        if self < b {
            return (Big::zero(), self.clone());
        }
        if b.0.len() == 1 {
            let (q, r) = self.divmod_small(b.0[0]);
            return (q, Big::from_u128(r as u128));
        }
        let n = b.0.len();
        let m = self.0.len() - n;
        let s = b.0[n - 1].leading_zeros();
        let mut vn = shl_vec(&b.0, s);
        vn.pop();
        let mut un = shl_vec(&self.0, s);
        let mut q = vec![0u32; m + 1];
        let base: u64 = 1u64 << 32;
        let vtop = vn[n - 1] as u64;
        let vsec = vn[n - 2] as u64;
        for j in (0..=m).rev() {
            let num = ((un[j + n] as u64) << 32) | un[j + n - 1] as u64;
            let mut qhat = num / vtop;
            let mut rhat = num % vtop;
            while qhat >= base || qhat * vsec > ((rhat << 32) | un[j + n - 2] as u64) {
                qhat -= 1;
                rhat += vtop;
                if rhat >= base {
                    break;
                }
            }
            // Multiply and subtract.
            let mut k: i64 = 0;
            for i in 0..n {
                let p = qhat * vn[i] as u64;
                let t = un[i + j] as i64 - k - (p & 0xffff_ffff) as i64;
                un[i + j] = t as u32;
                k = (p >> 32) as i64 - (t >> 32);
            }
            let t = un[j + n] as i64 - k;
            un[j + n] = t as u32;
            let mut qd = qhat as u32;
            if t < 0 {
                // Overshot by one: add back.
                qd -= 1;
                let mut c: u64 = 0;
                for i in 0..n {
                    let t2 = un[i + j] as u64 + vn[i] as u64 + c;
                    un[i + j] = t2 as u32;
                    c = t2 >> 32;
                }
                un[j + n] = (un[j + n] as u64 + c) as u32;
            }
            q[j] = qd;
        }
        let mut r = vec![0u32; n];
        for i in 0..n {
            r[i] = if s == 0 {
                un[i]
            } else {
                (un[i] >> s) | (un[i + 1] << (32 - s))
            };
        }
        (Big(q).norm(), Big(r).norm())
    }

    fn to_dec(&self) -> String {
        if self.is_zero() {
            return "0".to_string();
        }
        let mut parts = Vec::new();
        let mut cur = self.clone();
        while !cur.is_zero() {
            let (q, r) = cur.divmod_small(1_000_000_000);
            parts.push(r);
            cur = q;
        }
        let mut s = parts.last().unwrap().to_string();
        for p in parts.iter().rev().skip(1) {
            s.push_str(&format!("{:09}", p));
        }
        s
    }
}

// Round num/den to an integer, ties to even.
fn round_div(num: &Big, den: &Big) -> Big {
    let (q, r) = num.divmod(den);
    let r2 = r.add(&r);
    match r2.cmp(den) {
        Ordering::Greater => q.add(&Big::one()),
        Ordering::Equal => {
            if q.is_odd() {
                q.add(&Big::one())
            } else {
                q
            }
        }
        Ordering::Less => q,
    }
}

// ===================== Signed integers =====================

#[derive(Clone, Debug)]
struct Int {
    neg: bool, // never true for zero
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

    fn negated(&self) -> Int {
        Int::new(!self.neg, self.mag.clone())
    }

    fn add(&self, o: &Int) -> Int {
        if self.neg == o.neg {
            return Int::new(self.neg, self.mag.add(&o.mag));
        }
        match self.mag.cmp(&o.mag) {
            Ordering::Less => Int::new(o.neg, o.mag.sub(&self.mag)),
            _ => Int::new(self.neg, self.mag.sub(&o.mag)),
        }
    }

    fn sub(&self, o: &Int) -> Int {
        self.add(&o.negated())
    }

    fn cmpi(&self, o: &Int) -> Ordering {
        match (self.neg, o.neg) {
            (false, true) => Ordering::Greater,
            (true, false) => Ordering::Less,
            (false, false) => self.mag.cmp(&o.mag),
            (true, true) => o.mag.cmp(&self.mag),
        }
    }
}

// ===================== Parsing helpers =====================

fn is_digits(s: &str) -> bool {
    !s.is_empty() && s.bytes().all(|c| c.is_ascii_digit())
}

fn is_name(s: &str) -> bool {
    (1..=12).contains(&s.len()) && s.bytes().all(|c| c.is_ascii_alphanumeric())
}

fn is_code(s: &str) -> bool {
    s.len() == 3 && s.bytes().all(|c| c.is_ascii_uppercase())
}

// digits[.digits] -> (integer part, fraction part); fraction is "" without a dot.
fn parse_dec(s: &str) -> Option<(&str, &str)> {
    match s.find('.') {
        None => {
            if is_digits(s) {
                Some((s, ""))
            } else {
                None
            }
        }
        Some(p) => {
            let (i, f) = (&s[..p], &s[p + 1..]);
            if is_digits(i) && is_digits(f) {
                Some((i, f))
            } else {
                None
            }
        }
    }
}

// Units of the currency (smallest unit), or None if not valid for `dec` decimals.
fn amount_units(int: &str, frac: &str, dec: u32) -> Option<Big> {
    let f = frac.trim_end_matches('0');
    if f.len() > dec as usize {
        return None;
    }
    let mut s = String::from(int);
    s.push_str(f);
    for _ in f.len()..dec as usize {
        s.push('0');
    }
    Some(Big::from_digits(&s))
}

// Optional minus, then a decimal with at most 10 decimals, scaled by 10^10.
fn parse_percent(s: &str) -> Option<(bool, Big)> {
    let (neg, body) = match s.strip_prefix('-') {
        Some(r) => (true, r),
        None => (false, s),
    };
    let (i, f) = parse_dec(body)?;
    if f.len() > 10 {
        return None;
    }
    let mut digits = String::from(i);
    digits.push_str(f);
    for _ in f.len()..10 {
        digits.push('0');
    }
    Some((neg, Big::from_digits(&digits)))
}

// Decimal with at most 20 decimals, scaled by 10^20; must be > 0.
fn parse_rate(s: &str) -> Option<Big> {
    let (i, f) = parse_dec(s)?;
    if f.len() > 20 {
        return None;
    }
    let mut digits = String::from(i);
    digits.push_str(f);
    for _ in f.len()..20 {
        digits.push('0');
    }
    let r = Big::from_digits(&digits);
    if r.is_zero() { None } else { Some(r) }
}

fn parse_weight(s: &str) -> Option<u128> {
    if is_digits(s) && s.len() <= 12 {
        s.parse().ok()
    } else {
        None
    }
}

// Format a balance with `dec` decimals.
fn fmt_amount(v: &Int, dec: u32) -> String {
    let digits = v.mag.to_dec();
    let body = if dec == 0 {
        digits
    } else {
        let d = dec as usize;
        let s = if digits.len() <= d {
            format!("{}{}", "0".repeat(d + 1 - digits.len()), digits)
        } else {
            digits
        };
        let (ip, fp) = s.split_at(s.len() - d);
        format!("{}.{}", ip, fp)
    };
    if v.neg { format!("-{}", body) } else { body }
}

fn ok() -> String {
    "OK".to_string()
}

// ===================== Ledger state =====================

struct Currency {
    dec: u32,
}

struct Account {
    cur: usize,
    limit: Big,
    bal: Int,
}

enum Undo {
    PopCurrency(String),
    PopAccount(String),
    SetBal(usize, Int),
    SetRate((usize, usize), Option<Big>),
}

enum Conv {
    Mul(Big),
    Div(Big),
}

struct State {
    curs: Vec<Currency>,
    cur_idx: HashMap<String, usize>,
    accs: Vec<Account>,
    acc_idx: HashMap<String, usize>,
    rates: HashMap<(usize, usize), Big>, // scaled by 10^20
    log: Vec<Undo>,
    marks: Vec<usize>,
}

impl State {
    fn new() -> State {
        State {
            curs: Vec::new(),
            cur_idx: HashMap::new(),
            accs: Vec::new(),
            acc_idx: HashMap::new(),
            rates: HashMap::new(),
            log: Vec::new(),
            marks: Vec::new(),
        }
    }

    fn record(&mut self, u: Undo) {
        if !self.marks.is_empty() {
            self.log.push(u);
        }
    }

    fn set_bal(&mut self, i: usize, v: Int) {
        let old = std::mem::replace(&mut self.accs[i].bal, v);
        self.record(Undo::SetBal(i, old));
    }

    fn undo(&mut self, u: Undo) {
        match u {
            Undo::PopCurrency(code) => {
                self.curs.pop();
                self.cur_idx.remove(&code);
            }
            Undo::PopAccount(name) => {
                self.accs.pop();
                self.acc_idx.remove(&name);
            }
            Undo::SetBal(i, v) => self.accs[i].bal = v,
            Undo::SetRate(key, old) => match old {
                Some(r) => {
                    self.rates.insert(key, r);
                }
                None => {
                    self.rates.remove(&key);
                }
            },
        }
    }

    fn acc(&self, name: &str) -> Result<usize, &'static str> {
        self.acc_idx.get(name).copied().ok_or("UNKNOWN")
    }

    fn cur(&self, code: &str) -> Result<usize, &'static str> {
        self.cur_idx.get(code).copied().ok_or("UNKNOWN")
    }

    // True if `bal` is not below minus the account's limit.
    fn covers(&self, ai: usize, bal: &Int) -> bool {
        let lim = Int::new(true, self.accs[ai].limit.clone());
        bal.cmpi(&lim) != Ordering::Less
    }

    fn exec(&mut self, line: &str) -> Result<String, &'static str> {
        let f: Vec<&str> = line.split(' ').collect();
        let n = f.len();
        match f[0] {
            "CUR" => {
                if n != 3 {
                    return Err("SYNTAX");
                }
                let code = f[1];
                let ds = f[2].as_bytes();
                if !is_code(code) || ds.len() != 1 || !(b'0'..=b'8').contains(&ds[0]) {
                    return Err("SYNTAX");
                }
                if self.cur_idx.contains_key(code) {
                    return Err("EXISTS");
                }
                let dec = (ds[0] - b'0') as u32;
                self.curs.push(Currency { dec });
                self.cur_idx.insert(code.to_string(), self.curs.len() - 1);
                self.record(Undo::PopCurrency(code.to_string()));
                Ok(ok())
            }
            "ACC" => {
                if n != 3 && n != 4 {
                    return Err("SYNTAX");
                }
                let (name, code) = (f[1], f[2]);
                if !is_name(name) || !is_code(code) {
                    return Err("SYNTAX");
                }
                let lim_raw = if n == 4 {
                    Some(parse_dec(f[3]).ok_or("SYNTAX")?)
                } else {
                    None
                };
                if self.acc_idx.contains_key(name) {
                    return Err("EXISTS");
                }
                let ci = self.cur(code)?;
                let limit = match lim_raw {
                    None => Big::zero(),
                    Some((i, fr)) => amount_units(i, fr, self.curs[ci].dec).ok_or("AMOUNT")?,
                };
                self.accs.push(Account {
                    cur: ci,
                    limit,
                    bal: Int::zero(),
                });
                self.acc_idx.insert(name.to_string(), self.accs.len() - 1);
                self.record(Undo::PopAccount(name.to_string()));
                Ok(ok())
            }
            "DEP" | "WD" => {
                if n != 3 || !is_name(f[1]) {
                    return Err("SYNTAX");
                }
                let (i, fr) = parse_dec(f[2]).ok_or("SYNTAX")?;
                let ai = self.acc(f[1])?;
                let dec = self.curs[self.accs[ai].cur].dec;
                let units = amount_units(i, fr, dec).ok_or("AMOUNT")?;
                if units.is_zero() {
                    return Err("AMOUNT");
                }
                let amt = Int::new(false, units);
                if f[0] == "DEP" {
                    let nb = self.accs[ai].bal.add(&amt);
                    self.set_bal(ai, nb);
                } else {
                    let nb = self.accs[ai].bal.sub(&amt);
                    if !self.covers(ai, &nb) {
                        return Err("FUNDS");
                    }
                    self.set_bal(ai, nb);
                }
                Ok(ok())
            }
            "XFER" => {
                if n != 4 || !is_name(f[1]) || !is_name(f[2]) {
                    return Err("SYNTAX");
                }
                let (i, fr) = parse_dec(f[3]).ok_or("SYNTAX")?;
                let a = self.acc(f[1])?;
                let b = self.acc(f[2])?;
                let ca = self.accs[a].cur;
                let cb = self.accs[b].cur;
                let da = self.curs[ca].dec;
                let db = self.curs[cb].dec;
                let conv = if ca == cb {
                    None
                } else if let Some(r) = self.rates.get(&(ca, cb)) {
                    Some(Conv::Mul(r.clone()))
                } else if let Some(r) = self.rates.get(&(cb, ca)) {
                    Some(Conv::Div(r.clone()))
                } else {
                    return Err("NORATE");
                };
                let units = amount_units(i, fr, da).ok_or("AMOUNT")?;
                if units.is_zero() {
                    return Err("AMOUNT");
                }
                let converted = match conv {
                    None => units.clone(),
                    // value_b = value_a * R / 10^20, in units of b
                    Some(Conv::Mul(r)) => round_div(
                        &units.mul(&r).mul(&Big::pow10(db)),
                        &Big::pow10(da + 20),
                    ),
                    // value_b = value_a / (R / 10^20), in units of b
                    Some(Conv::Div(r)) => round_div(
                        &units.mul(&Big::pow10(20 + db)),
                        &r.mul(&Big::pow10(da)),
                    ),
                };
                let nb_a = self.accs[a].bal.sub(&Int::new(false, units));
                if !self.covers(a, &nb_a) {
                    return Err("FUNDS");
                }
                self.set_bal(a, nb_a);
                let nb_b = self.accs[b].bal.add(&Int::new(false, converted));
                self.set_bal(b, nb_b);
                Ok(ok())
            }
            "SPLIT" => {
                if n < 4 || !is_name(f[1]) {
                    return Err("SYNTAX");
                }
                let (i, fr) = parse_dec(f[2]).ok_or("SYNTAX")?;
                let mut entries: Vec<(&str, u128)> = Vec::new();
                for e in &f[3..] {
                    let (nm, wt) = e.split_once(':').ok_or("SYNTAX")?;
                    if !is_name(nm) {
                        return Err("SYNTAX");
                    }
                    let w = parse_weight(wt).ok_or("SYNTAX")?;
                    entries.push((nm, w));
                }
                let a = self.acc(f[1])?;
                let mut idxs = Vec::with_capacity(entries.len());
                for (nm, _) in &entries {
                    idxs.push(self.acc(nm)?);
                }
                let ca = self.accs[a].cur;
                if idxs.iter().any(|&k| self.accs[k].cur != ca) {
                    return Err("CURRENCY");
                }
                let units = amount_units(i, fr, self.curs[ca].dec).ok_or("AMOUNT")?;
                if units.is_zero() {
                    return Err("AMOUNT");
                }
                let total_w: u128 = entries.iter().map(|e| e.1).sum();
                if total_w == 0 {
                    return Err("WEIGHT");
                }
                let nb_a = self.accs[a].bal.sub(&Int::new(false, units.clone()));
                if !self.covers(a, &nb_a) {
                    return Err("FUNDS");
                }
                // Exact shares, rounded down; leftover units by largest remainder.
                let w_big = Big::from_u128(total_w);
                let mut shares: Vec<Big> = Vec::with_capacity(entries.len());
                let mut rems: Vec<Big> = Vec::with_capacity(entries.len());
                let mut sum = Big::zero();
                for (_, w) in &entries {
                    let prod = units.mul(&Big::from_u128(*w));
                    let (q, r) = prod.divmod(&w_big);
                    sum = sum.add(&q);
                    shares.push(q);
                    rems.push(r);
                }
                let left = units.sub(&sum);
                // left < number of entries, so it fits in a small integer.
                let lk: usize = left.0.iter().rev().fold(0usize, |acc, &x| (acc << 32) | x as usize);
                let mut order: Vec<usize> = (0..entries.len()).collect();
                order.sort_by(|&x, &y| rems[y].cmp(&rems[x]).then(x.cmp(&y)));
                for &oi in order.iter().take(lk) {
                    shares[oi] = shares[oi].add(&Big::one());
                }
                self.set_bal(a, nb_a);
                for (t, &ai) in idxs.iter().enumerate() {
                    let nb = self.accs[ai].bal.add(&Int::new(false, shares[t].clone()));
                    self.set_bal(ai, nb);
                }
                Ok(ok())
            }
            "INT" => {
                if n != 3 || !is_name(f[1]) {
                    return Err("SYNTAX");
                }
                let (pneg, pmag) = parse_percent(f[2]).ok_or("SYNTAX")?;
                let ai = self.acc(f[1])?;
                let bal = self.accs[ai].bal.clone();
                // interest units = balance_units * percent / 100, scaled 10^10 in percent
                let q = round_div(&bal.mag.mul(&pmag), &Big::pow10(12));
                let interest = Int::new(bal.neg != pneg, q);
                let nb = bal.add(&interest);
                self.set_bal(ai, nb);
                Ok(ok())
            }
            "BAL" => {
                if n != 2 || !is_name(f[1]) {
                    return Err("SYNTAX");
                }
                let ai = self.acc(f[1])?;
                let acc = &self.accs[ai];
                Ok(fmt_amount(&acc.bal, self.curs[acc.cur].dec))
            }
            "TOTAL" => {
                if n != 2 || !is_code(f[1]) {
                    return Err("SYNTAX");
                }
                let ci = self.cur(f[1])?;
                let mut sum = Int::zero();
                for acc in &self.accs {
                    if acc.cur == ci {
                        sum = sum.add(&acc.bal);
                    }
                }
                Ok(fmt_amount(&sum, self.curs[ci].dec))
            }
            "RATE" => {
                if n != 4 || !is_code(f[1]) || !is_code(f[2]) {
                    return Err("SYNTAX");
                }
                let rate = parse_rate(f[3]).ok_or("SYNTAX")?;
                let ci = self.cur(f[1])?;
                let cj = self.cur(f[2])?;
                let old = self.rates.insert((ci, cj), rate);
                self.record(Undo::SetRate((ci, cj), old));
                Ok(ok())
            }
            "BEGIN" => {
                if n != 1 {
                    return Err("SYNTAX");
                }
                self.marks.push(self.log.len());
                Ok(ok())
            }
            "ROLLBACK" => {
                if n != 1 {
                    return Err("SYNTAX");
                }
                let m = self.marks.pop().ok_or("UNKNOWN")?;
                while self.log.len() > m {
                    let u = self.log.pop().unwrap();
                    self.undo(u);
                }
                Ok(ok())
            }
            "COMMIT" => {
                if n != 1 {
                    return Err("SYNTAX");
                }
                self.marks.pop().ok_or("UNKNOWN")?;
                if self.marks.is_empty() {
                    self.log.clear();
                }
                Ok(ok())
            }
            _ => Err("SYNTAX"),
        }
    }
}

fn main() {
    let mut raw = Vec::new();
    io::stdin().read_to_end(&mut raw).unwrap();
    let input = String::from_utf8_lossy(&raw);
    let mut st = State::new();
    let mut out = String::new();
    for line in input.lines() {
        let line = line.strip_suffix('\r').unwrap_or(line);
        match st.exec(line) {
            Ok(s) => out.push_str(&s),
            Err(e) => {
                out.push_str("ERR ");
                out.push_str(e);
            }
        }
        out.push('\n');
    }
    io::stdout().write_all(out.as_bytes()).unwrap();
}
