use std::cmp::Ordering;
use std::collections::HashMap;
use std::io::{self, Read, Write};

// ---------- Unsigned big integer, base 1e9, little endian, normalized ----------

const BASE: u64 = 1_000_000_000;

#[derive(Clone, Debug)]
struct Big {
    d: Vec<u64>,
}

impl Big {
    fn zero() -> Big {
        Big { d: Vec::new() }
    }

    fn norm(mut self) -> Big {
        while let Some(&0) = self.d.last() {
            self.d.pop();
        }
        self
    }

    fn is_zero(&self) -> bool {
        self.d.is_empty()
    }

    fn from_u64(mut v: u64) -> Big {
        let mut d = Vec::new();
        while v > 0 {
            d.push(v % BASE);
            v /= BASE;
        }
        Big { d }
    }

    // s must consist of ASCII digits only
    fn from_digits(s: &str) -> Big {
        let b = s.as_bytes();
        let mut d = Vec::new();
        let mut end = b.len();
        while end > 0 {
            let start = if end >= 9 { end - 9 } else { 0 };
            let mut v = 0u64;
            for &c in &b[start..end] {
                v = v * 10 + (c - b'0') as u64;
            }
            d.push(v);
            end = start;
        }
        Big { d }.norm()
    }

    fn dec(&self) -> String {
        if self.d.is_empty() {
            return "0".to_string();
        }
        let n = self.d.len();
        let mut s = self.d[n - 1].to_string();
        for i in (0..n - 1).rev() {
            s.push_str(&format!("{:09}", self.d[i]));
        }
        s
    }

    fn cmp_big(&self, o: &Big) -> Ordering {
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

    fn add(&self, o: &Big) -> Big {
        let n = self.d.len().max(o.d.len());
        let mut r = Vec::with_capacity(n + 1);
        let mut carry = 0u64;
        for i in 0..n {
            let x = self.d.get(i).copied().unwrap_or(0)
                + o.d.get(i).copied().unwrap_or(0)
                + carry;
            r.push(x % BASE);
            carry = x / BASE;
        }
        if carry > 0 {
            r.push(carry);
        }
        Big { d: r }.norm()
    }

    // requires self >= o
    fn sub(&self, o: &Big) -> Big {
        let mut r = Vec::with_capacity(self.d.len());
        let mut borrow = 0i64;
        for i in 0..self.d.len() {
            let mut x = self.d[i] as i64 - borrow - o.d.get(i).copied().unwrap_or(0) as i64;
            if x < 0 {
                x += BASE as i64;
                borrow = 1;
            } else {
                borrow = 0;
            }
            r.push(x as u64);
        }
        Big { d: r }.norm()
    }

    fn mul(&self, o: &Big) -> Big {
        if self.is_zero() || o.is_zero() {
            return Big::zero();
        }
        let mut r = vec![0u64; self.d.len() + o.d.len() + 1];
        for (i, &a) in self.d.iter().enumerate() {
            let mut carry = 0u64;
            for (j, &b) in o.d.iter().enumerate() {
                let cur = r[i + j] + a * b + carry;
                r[i + j] = cur % BASE;
                carry = cur / BASE;
            }
            let mut k = i + o.d.len();
            while carry > 0 {
                let cur = r[k] + carry;
                r[k] = cur % BASE;
                carry = cur / BASE;
                k += 1;
            }
        }
        Big { d: r }.norm()
    }

    // returns (quotient, remainder); b must be nonzero
    fn divmod(&self, b: &Big) -> (Big, Big) {
        let mut q = vec![0u64; self.d.len()];
        let mut r = Big::zero();
        for i in (0..self.d.len()).rev() {
            r.d.insert(0, self.d[i]);
            r = r.norm();
            let (mut lo, mut hi) = (0u64, BASE - 1);
            while lo < hi {
                let mid = (lo + hi + 1) / 2;
                if b.mul(&Big::from_u64(mid)).cmp_big(&r) != Ordering::Greater {
                    lo = mid;
                } else {
                    hi = mid - 1;
                }
            }
            if lo > 0 {
                r = r.sub(&b.mul(&Big::from_u64(lo)));
            }
            q[i] = lo;
        }
        (Big { d: q }.norm(), r)
    }

    fn pow10(k: usize) -> Big {
        let mut d = vec![0u64; k / 9];
        d.push(10u64.pow((k % 9) as u32));
        Big { d }
    }

    // only for small values
    fn to_u64(&self) -> u64 {
        let mut v = 0u64;
        for &x in self.d.iter().rev() {
            v = v * BASE + x;
        }
        v
    }
}

// round(n / d) with half-even rounding; d nonzero
fn round_div(n: &Big, d: &Big) -> Big {
    let (q, r) = n.divmod(d);
    let twice = r.add(&r);
    match twice.cmp_big(d) {
        Ordering::Greater => q.add(&Big::from_u64(1)),
        Ordering::Equal => {
            if q.d.first().map_or(false, |x| x % 2 == 1) {
                q.add(&Big::from_u64(1))
            } else {
                q
            }
        }
        Ordering::Less => q,
    }
}

// ---------- Signed amount ----------

#[derive(Clone, Debug)]
struct Int {
    neg: bool,
    mag: Big,
}

impl Int {
    fn zero() -> Int {
        Int { neg: false, mag: Big::zero() }
    }

    fn make(neg: bool, mag: Big) -> Int {
        let neg = neg && !mag.is_zero();
        Int { neg, mag }
    }

    fn add(&self, o: &Int) -> Int {
        if self.neg == o.neg {
            return Int::make(self.neg, self.mag.add(&o.mag));
        }
        match self.mag.cmp_big(&o.mag) {
            Ordering::Less => Int::make(o.neg, o.mag.sub(&self.mag)),
            _ => Int::make(self.neg, self.mag.sub(&o.mag)),
        }
    }

    fn sub_big(&self, b: &Big) -> Int {
        self.add(&Int::make(true, b.clone()))
    }
}

// ---------- Parsing helpers ----------

fn all_digits(s: &str) -> bool {
    !s.is_empty() && s.bytes().all(|c| c.is_ascii_digit())
}

fn valid_name(s: &str) -> bool {
    (1..=12).contains(&s.len()) && s.bytes().all(|c| c.is_ascii_alphanumeric())
}

fn valid_code(s: &str) -> bool {
    s.len() == 3 && s.bytes().all(|c| c.is_ascii_uppercase())
}

// Returns (negative, integer digits, fraction digits). Fraction is "" when there is no dot.
fn parse_dec(s: &str, allow_minus: bool) -> Option<(bool, &str, &str)> {
    let (neg, body) = if allow_minus && s.starts_with('-') {
        (true, &s[1..])
    } else {
        (false, s)
    };
    let (ip, fp) = match body.find('.') {
        Some(p) => {
            let (i, f) = (&body[..p], &body[p + 1..]);
            if !all_digits(f) {
                return None;
            }
            (i, f)
        }
        None => (body, ""),
    };
    if !all_digits(ip) {
        return None;
    }
    Some((neg, ip, fp))
}

fn pad_frac(fp: &str, n: usize) -> String {
    let mut s = fp.to_string();
    while s.len() < n {
        s.push('0');
    }
    s
}

// Amount in smallest units of a currency with d decimals; None if not valid for it.
fn to_units(ip: &str, fp: &str, d: u32) -> Option<Big> {
    let d = d as usize;
    let f = fp.trim_end_matches('0');
    if f.len() > d {
        return None;
    }
    let mut s = String::with_capacity(ip.len() + d);
    s.push_str(ip);
    s.push_str(f);
    for _ in 0..(d - f.len()) {
        s.push('0');
    }
    Some(Big::from_digits(&s))
}

fn fmt_amt(v: &Int, d: u32) -> String {
    let d = d as usize;
    let s = v.mag.dec();
    let s = if s.len() < d + 1 {
        format!("{}{}", "0".repeat(d + 1 - s.len()), s)
    } else {
        s
    };
    let (ip, fp) = s.split_at(s.len() - d);
    let ip = ip.trim_start_matches('0');
    let ip = if ip.is_empty() { "0" } else { ip };
    let mut out = String::new();
    if v.neg {
        out.push('-');
    }
    out.push_str(ip);
    if d > 0 {
        out.push('.');
        out.push_str(fp);
    }
    out
}

// ---------- Bank state ----------

#[derive(Clone, Debug)]
struct Account {
    cur: String,
    limit: Big,
    bal: Int,
}

#[derive(Clone, Default)]
struct State {
    curs: HashMap<String, u32>,
    accs: HashMap<String, usize>,
    accounts: Vec<Account>,
    rates: HashMap<(String, String), Big>,
}

enum Conv {
    Same,
    Mul(Big),
    Div(Big),
}

struct Bank {
    st: State,
    stack: Vec<State>,
}

type Res = Result<Option<String>, &'static str>;

impl Bank {
    fn exec(&mut self, f: &[&str]) -> Res {
        match f[0] {
            "CUR" => {
                if f.len() != 3 {
                    return Err("SYNTAX");
                }
                let code = f[1];
                let dg = f[2].as_bytes();
                if !valid_code(code) || dg.len() != 1 || !(b'0'..=b'8').contains(&dg[0]) {
                    return Err("SYNTAX");
                }
                if self.st.curs.contains_key(code) {
                    return Err("EXISTS");
                }
                self.st.curs.insert(code.to_string(), (dg[0] - b'0') as u32);
                Ok(None)
            }
            "ACC" => {
                if f.len() != 3 && f.len() != 4 {
                    return Err("SYNTAX");
                }
                let (name, code) = (f[1], f[2]);
                if !valid_name(name) || !valid_code(code) {
                    return Err("SYNTAX");
                }
                let lim = if f.len() == 4 {
                    Some(parse_dec(f[3], false).ok_or("SYNTAX")?)
                } else {
                    None
                };
                if self.st.accs.contains_key(name) {
                    return Err("EXISTS");
                }
                let d = *self.st.curs.get(code).ok_or("UNKNOWN")?;
                let limit = match lim {
                    None => Big::zero(),
                    Some((_, ip, fp)) => to_units(ip, fp, d).ok_or("AMOUNT")?,
                };
                let idx = self.st.accounts.len();
                self.st.accs.insert(name.to_string(), idx);
                self.st.accounts.push(Account {
                    cur: code.to_string(),
                    limit,
                    bal: Int::zero(),
                });
                Ok(None)
            }
            "RATE" => {
                if f.len() != 4 {
                    return Err("SYNTAX");
                }
                let (from, to) = (f[1], f[2]);
                if !valid_code(from) || !valid_code(to) {
                    return Err("SYNTAX");
                }
                let (_, ip, fp) = parse_dec(f[3], false).ok_or("SYNTAX")?;
                if fp.len() > 20 {
                    return Err("SYNTAX");
                }
                let r = Big::from_digits(&format!("{}{}", ip, pad_frac(fp, 20)));
                if r.is_zero() {
                    return Err("SYNTAX");
                }
                if !self.st.curs.contains_key(from) || !self.st.curs.contains_key(to) {
                    return Err("UNKNOWN");
                }
                self.st
                    .rates
                    .insert((from.to_string(), to.to_string()), r);
                Ok(None)
            }
            "DEP" | "WD" => {
                if f.len() != 3 {
                    return Err("SYNTAX");
                }
                let name = f[1];
                if !valid_name(name) {
                    return Err("SYNTAX");
                }
                let (_, ip, fp) = parse_dec(f[2], false).ok_or("SYNTAX")?;
                let i = *self.st.accs.get(name).ok_or("UNKNOWN")?;
                let d = self.st.curs[&self.st.accounts[i].cur];
                let u = to_units(ip, fp, d).ok_or("AMOUNT")?;
                if u.is_zero() {
                    return Err("AMOUNT");
                }
                let acc = &mut self.st.accounts[i];
                if f[0] == "DEP" {
                    acc.bal = acc.bal.add(&Int::make(false, u));
                } else {
                    let nb = acc.bal.sub_big(&u);
                    if nb.neg && nb.mag.cmp_big(&acc.limit) == Ordering::Greater {
                        return Err("FUNDS");
                    }
                    acc.bal = nb;
                }
                Ok(None)
            }
            "XFER" => {
                if f.len() != 4 {
                    return Err("SYNTAX");
                }
                let (a, b) = (f[1], f[2]);
                if !valid_name(a) || !valid_name(b) {
                    return Err("SYNTAX");
                }
                let (_, ip, fp) = parse_dec(f[3], false).ok_or("SYNTAX")?;
                let ia = *self.st.accs.get(a).ok_or("UNKNOWN")?;
                let ib = *self.st.accs.get(b).ok_or("UNKNOWN")?;
                let ca = self.st.accounts[ia].cur.clone();
                let cb = self.st.accounts[ib].cur.clone();
                let da = self.st.curs[&ca] as usize;
                let db = self.st.curs[&cb] as usize;
                let conv = if ca == cb {
                    Conv::Same
                } else if let Some(r) = self.st.rates.get(&(ca.clone(), cb.clone())) {
                    Conv::Mul(r.clone())
                } else if let Some(r) = self.st.rates.get(&(cb.clone(), ca.clone())) {
                    Conv::Div(r.clone())
                } else {
                    return Err("NORATE");
                };
                let u = to_units(ip, fp, da as u32).ok_or("AMOUNT")?;
                if u.is_zero() {
                    return Err("AMOUNT");
                }
                let nb = self.st.accounts[ia].bal.sub_big(&u);
                if nb.neg && nb.mag.cmp_big(&self.st.accounts[ia].limit) == Ordering::Greater {
                    return Err("FUNDS");
                }
                let credit = match conv {
                    Conv::Same => u.clone(),
                    Conv::Mul(r) => round_div(&u.mul(&r), &Big::pow10(20 + da - db)),
                    Conv::Div(r) => round_div(&u.mul(&Big::pow10(20 + db - da)), &r),
                };
                self.st.accounts[ia].bal = nb;
                let cur_b = self.st.accounts[ib].bal.clone();
                self.st.accounts[ib].bal = cur_b.add(&Int::make(false, credit));
                Ok(None)
            }
            "SPLIT" => {
                if f.len() < 4 {
                    return Err("SYNTAX");
                }
                let a = f[1];
                if !valid_name(a) {
                    return Err("SYNTAX");
                }
                let (_, ip, fp) = parse_dec(f[2], false).ok_or("SYNTAX")?;
                let mut ents: Vec<(&str, &str)> = Vec::new();
                for tok in &f[3..] {
                    let parts: Vec<&str> = tok.split(':').collect();
                    if parts.len() != 2 {
                        return Err("SYNTAX");
                    }
                    let (n, w) = (parts[0], parts[1]);
                    if !valid_name(n) || !all_digits(w) || w.len() > 12 {
                        return Err("SYNTAX");
                    }
                    ents.push((n, w));
                }
                let ia = *self.st.accs.get(a).ok_or("UNKNOWN")?;
                let mut idxs = Vec::with_capacity(ents.len());
                for (n, _) in &ents {
                    idxs.push(*self.st.accs.get(*n).ok_or("UNKNOWN")?);
                }
                let ca = self.st.accounts[ia].cur.clone();
                for &i in &idxs {
                    if self.st.accounts[i].cur != ca {
                        return Err("CURRENCY");
                    }
                }
                let d = self.st.curs[&ca];
                let s = to_units(ip, fp, d).ok_or("AMOUNT")?;
                if s.is_zero() {
                    return Err("AMOUNT");
                }
                let weights: Vec<Big> = ents.iter().map(|(_, w)| Big::from_digits(*w)).collect();
                let mut wsum = Big::zero();
                for w in &weights {
                    wsum = wsum.add(w);
                }
                if wsum.is_zero() {
                    return Err("WEIGHT");
                }
                let nb = self.st.accounts[ia].bal.sub_big(&s);
                if nb.neg && nb.mag.cmp_big(&self.st.accounts[ia].limit) == Ordering::Greater {
                    return Err("FUNDS");
                }
                let mut shares = Vec::with_capacity(weights.len());
                let mut rems = Vec::with_capacity(weights.len());
                let mut total = Big::zero();
                for w in &weights {
                    let (q, r) = s.mul(w).divmod(&wsum);
                    total = total.add(&q);
                    shares.push(q);
                    rems.push(r);
                }
                let left = s.sub(&total).to_u64() as usize;
                let n = weights.len();
                let mut order: Vec<usize> = (0..n).collect();
                order.sort_by(|&x, &y| rems[y].cmp_big(&rems[x]).then(x.cmp(&y)));
                let mut add_one = vec![false; n];
                for &k in order.iter().take(left) {
                    add_one[k] = true;
                }
                self.st.accounts[ia].bal = nb;
                for i in 0..n {
                    let mut amt = shares[i].clone();
                    if add_one[i] {
                        amt = amt.add(&Big::from_u64(1));
                    }
                    let tgt = idxs[i];
                    let cur = self.st.accounts[tgt].bal.clone();
                    self.st.accounts[tgt].bal = cur.add(&Int::make(false, amt));
                }
                Ok(None)
            }
            "INT" => {
                if f.len() != 3 {
                    return Err("SYNTAX");
                }
                let name = f[1];
                if !valid_name(name) {
                    return Err("SYNTAX");
                }
                let (pneg, ip, fp) = parse_dec(f[2], true).ok_or("SYNTAX")?;
                if fp.len() > 10 {
                    return Err("SYNTAX");
                }
                let p = Big::from_digits(&format!("{}{}", ip, pad_frac(fp, 10)));
                let i = *self.st.accs.get(name).ok_or("UNKNOWN")?;
                let acc = &mut self.st.accounts[i];
                let n = acc.bal.mag.mul(&p);
                let q = round_div(&n, &Big::pow10(12));
                let neg = acc.bal.neg != pneg;
                acc.bal = acc.bal.add(&Int::make(neg, q));
                Ok(None)
            }
            "BAL" => {
                if f.len() != 2 || !valid_name(f[1]) {
                    return Err("SYNTAX");
                }
                let i = *self.st.accs.get(f[1]).ok_or("UNKNOWN")?;
                let acc = &self.st.accounts[i];
                let d = self.st.curs[&acc.cur];
                Ok(Some(fmt_amt(&acc.bal, d)))
            }
            "TOTAL" => {
                if f.len() != 2 || !valid_code(f[1]) {
                    return Err("SYNTAX");
                }
                let code = f[1];
                let d = *self.st.curs.get(code).ok_or("UNKNOWN")?;
                let mut sum = Int::zero();
                for acc in &self.st.accounts {
                    if acc.cur == code {
                        sum = sum.add(&acc.bal);
                    }
                }
                Ok(Some(fmt_amt(&sum, d)))
            }
            "BEGIN" => {
                if f.len() != 1 {
                    return Err("SYNTAX");
                }
                let snap = self.st.clone();
                self.stack.push(snap);
                Ok(None)
            }
            "COMMIT" => {
                if f.len() != 1 {
                    return Err("SYNTAX");
                }
                match self.stack.pop() {
                    Some(_) => Ok(None),
                    None => Err("UNKNOWN"),
                }
            }
            "ROLLBACK" => {
                if f.len() != 1 {
                    return Err("SYNTAX");
                }
                match self.stack.pop() {
                    Some(s) => {
                        self.st = s;
                        Ok(None)
                    }
                    None => Err("UNKNOWN"),
                }
            }
            _ => Err("SYNTAX"),
        }
    }
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).unwrap();
    let mut bank = Bank {
        st: State::default(),
        stack: Vec::new(),
    };
    let mut out = String::new();
    for line in input.lines() {
        let line = line.strip_suffix('\r').unwrap_or(line);
        let f: Vec<&str> = line.split(' ').collect();
        let text = match bank.exec(&f) {
            Ok(Some(s)) => s,
            Ok(None) => "OK".to_string(),
            Err(e) => format!("ERR {}", e),
        };
        out.push_str(&text);
        out.push('\n');
    }
    io::stdout().write_all(out.as_bytes()).unwrap();
}
