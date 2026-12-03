use std::cmp::Ordering;
use std::collections::HashMap;
use std::io::{self, Read, Write};

// Arbitrary-precision arithmetic, base 1e9.
const BASE: u64 = 1_000_000_000;

// Unsigned magnitude: little-endian limbs, no trailing zero limbs (zero = empty vec).
type Mag = Vec<u32>;

// Result of a command: Ok(None) prints OK, Ok(Some(text)) prints text, Err(reason) prints ERR reason.
type Res = Result<Option<String>, &'static str>;

fn norm(mut v: Mag) -> Mag {
    while let Some(&0) = v.last() {
        v.pop();
    }
    v
}

fn one() -> Mag {
    vec![1]
}

fn from_digits(s: &str) -> Mag {
    let b = s.as_bytes();
    let mut v: Mag = Vec::new();
    let mut end = b.len();
    while end > 0 {
        let start = end.saturating_sub(9);
        let mut limb: u32 = 0;
        for &c in &b[start..end] {
            limb = limb * 10 + (c - b'0') as u32;
        }
        v.push(limb);
        end = start;
    }
    norm(v)
}

fn to_dec(a: &Mag) -> String {
    match a.last() {
        None => "0".to_string(),
        Some(top) => {
            let mut s = top.to_string();
            for limb in a[..a.len() - 1].iter().rev() {
                s.push_str(&format!("{:09}", limb));
            }
            s
        }
    }
}

fn cmp_mag(a: &Mag, b: &Mag) -> Ordering {
    if a.len() != b.len() {
        return a.len().cmp(&b.len());
    }
    for i in (0..a.len()).rev() {
        if a[i] != b[i] {
            return a[i].cmp(&b[i]);
        }
    }
    Ordering::Equal
}

fn add_mag(a: &Mag, b: &Mag) -> Mag {
    let n = a.len().max(b.len());
    let mut r: Mag = Vec::with_capacity(n + 1);
    let mut carry = 0u64;
    for i in 0..n {
        let x = (a.get(i).copied().unwrap_or(0) as u64)
            + (b.get(i).copied().unwrap_or(0) as u64)
            + carry;
        r.push((x % BASE) as u32);
        carry = x / BASE;
    }
    if carry > 0 {
        r.push(carry as u32);
    }
    norm(r)
}

// Requires a >= b.
fn sub_mag(a: &Mag, b: &Mag) -> Mag {
    let mut r: Mag = Vec::with_capacity(a.len());
    let mut borrow = 0i64;
    for i in 0..a.len() {
        let mut x = (a[i] as i64) - (b.get(i).copied().unwrap_or(0) as i64) - borrow;
        if x < 0 {
            x += BASE as i64;
            borrow = 1;
        } else {
            borrow = 0;
        }
        r.push(x as u32);
    }
    norm(r)
}

fn mul_mag(a: &Mag, b: &Mag) -> Mag {
    if a.is_empty() || b.is_empty() {
        return Vec::new();
    }
    let mut r = vec![0u64; a.len() + b.len()];
    for (i, &x) in a.iter().enumerate() {
        let mut carry = 0u64;
        for (j, &y) in b.iter().enumerate() {
            let cur = r[i + j] + (x as u64) * (y as u64) + carry;
            r[i + j] = cur % BASE;
            carry = cur / BASE;
        }
        let mut k = i + b.len();
        while carry > 0 {
            let cur = r[k] + carry;
            r[k] = cur % BASE;
            carry = cur / BASE;
            k += 1;
        }
    }
    norm(r.into_iter().map(|v| v as u32).collect())
}

// Multiply by a machine integer (up to 1e12 or so).
fn mul_small(a: &Mag, m: u64) -> Mag {
    let mut r: Mag = Vec::with_capacity(a.len() + 2);
    let mut carry: u128 = 0;
    for &x in a {
        let cur = (x as u128) * (m as u128) + carry;
        r.push((cur % (BASE as u128)) as u32);
        carry = cur / (BASE as u128);
    }
    while carry > 0 {
        r.push((carry % (BASE as u128)) as u32);
        carry /= BASE as u128;
    }
    norm(r)
}

// Divide by a nonzero machine integer.
fn divmod_small(a: &Mag, d: u64) -> (Mag, u64) {
    let mut q: Mag = vec![0u32; a.len()];
    let mut rem: u128 = 0;
    let dd = d as u128;
    for i in (0..a.len()).rev() {
        let cur = rem * (BASE as u128) + (a[i] as u128);
        q[i] = (cur / dd) as u32;
        rem = cur % dd;
    }
    (norm(q), rem as u64)
}

// General long division (b nonzero). Binary search per base-1e9 digit.
fn divmod_mag(a: &Mag, b: &Mag) -> (Mag, Mag) {
    if cmp_mag(a, b) == Ordering::Less {
        return (Vec::new(), a.clone());
    }
    let mut q: Mag = vec![0u32; a.len()];
    let mut rem: Mag = Vec::new();
    for i in (0..a.len()).rev() {
        rem.insert(0, a[i]);
        rem = norm(rem);
        let (mut lo, mut hi) = (0u64, BASE - 1);
        while lo < hi {
            let mid = (lo + hi + 1) / 2;
            if cmp_mag(&mul_small(b, mid), &rem) != Ordering::Greater {
                lo = mid;
            } else {
                hi = mid - 1;
            }
        }
        if lo > 0 {
            rem = sub_mag(&rem, &mul_small(b, lo));
        }
        q[i] = lo as u32;
    }
    (norm(q), rem)
}

fn pow10(k: usize) -> Mag {
    let mut v: Mag = vec![0u32; k / 9];
    v.push(10u32.pow((k % 9) as u32));
    norm(v)
}

// Value of a magnitude with at most two limbs (< 1e18).
fn mag_u64(d: &Mag) -> u64 {
    d.iter().rev().fold(0u64, |acc, &x| acc * BASE + x as u64)
}

// Round n/d to an integer, ties to even. d must be nonzero.
fn round_div(n: &Mag, d: &Mag) -> Mag {
    if d.len() <= 2 {
        let dv = mag_u64(d);
        let (mut q, r) = divmod_small(n, dv);
        let r2 = 2u128 * (r as u128);
        let dv128 = dv as u128;
        let up = if r2 > dv128 {
            true
        } else if r2 == dv128 {
            q.first().map_or(false, |&x| x % 2 == 1)
        } else {
            false
        };
        if up {
            q = add_mag(&q, &one());
        }
        return q;
    }
    let (mut q, r) = divmod_mag(n, d);
    let r2 = add_mag(&r, &r);
    let up = match cmp_mag(&r2, d) {
        Ordering::Greater => true,
        Ordering::Equal => q.first().map_or(false, |&x| x % 2 == 1),
        Ordering::Less => false,
    };
    if up {
        q = add_mag(&q, &one());
    }
    q
}

// ---------- signed integers ----------

#[derive(Clone)]
struct Int {
    neg: bool,
    mag: Mag,
}

impl Int {
    fn new(neg: bool, mag: Mag) -> Int {
        let neg = neg && !mag.is_empty();
        Int { neg, mag }
    }
    fn zero() -> Int {
        Int { neg: false, mag: Vec::new() }
    }
}

fn int_add(a: &Int, b: &Int) -> Int {
    if a.neg == b.neg {
        return Int::new(a.neg, add_mag(&a.mag, &b.mag));
    }
    match cmp_mag(&a.mag, &b.mag) {
        Ordering::Less => Int::new(b.neg, sub_mag(&b.mag, &a.mag)),
        _ => Int::new(a.neg, sub_mag(&a.mag, &b.mag)),
    }
}

fn int_sub(a: &Int, b: &Int) -> Int {
    int_add(a, &Int::new(!b.neg, b.mag.clone()))
}

fn int_cmp(a: &Int, b: &Int) -> Ordering {
    match (a.neg, b.neg) {
        (false, true) => Ordering::Greater,
        (true, false) => Ordering::Less,
        (false, false) => cmp_mag(&a.mag, &b.mag),
        (true, true) => cmp_mag(&b.mag, &a.mag),
    }
}

fn int_mul(a: &Int, b: &Int) -> Int {
    Int::new(a.neg != b.neg, mul_mag(&a.mag, &b.mag))
}

// Signed value divided by a positive magnitude, rounded half-even (symmetric in sign).
fn int_round_div(n: &Int, d: &Mag) -> Int {
    Int::new(n.neg, round_div(&n.mag, d))
}

// ---------- parsing ----------

fn is_digits(s: &str) -> bool {
    !s.is_empty() && s.bytes().all(|c| c.is_ascii_digit())
}

fn is_name(s: &str) -> bool {
    (1..=12).contains(&s.len()) && s.bytes().all(|c| c.is_ascii_alphanumeric())
}

fn is_code(s: &str) -> bool {
    s.len() == 3 && s.bytes().all(|c| c.is_ascii_uppercase())
}

// digits, optionally a dot followed by digits (at least one digit on both sides when a dot is present)
fn is_amount_form(s: &str) -> bool {
    match s.split_once('.') {
        None => is_digits(s),
        Some((ip, fp)) => is_digits(ip) && is_digits(fp),
    }
}

fn is_weight(s: &str) -> bool {
    (1..=12).contains(&s.len()) && is_digits(s)
}

// Parses an amount in units of the smallest currency unit. None if it has more significant decimals than `dec`.
fn parse_amount_units(s: &str, dec: u32) -> Option<Mag> {
    let (ip, fp) = s.split_once('.').unwrap_or((s, ""));
    let d = dec as usize;
    if fp.trim_end_matches('0').len() > d {
        return None;
    }
    let keep = fp.len().min(d);
    let mut digits = String::with_capacity(ip.len() + d);
    digits.push_str(ip);
    digits.push_str(&fp[..keep]);
    for _ in keep..d {
        digits.push('0');
    }
    Some(from_digits(&digits))
}

// Amount for a currency with `dec` decimals: must be valid and nonzero.
fn amount_for(s: &str, dec: u32) -> Result<Mag, &'static str> {
    let m = parse_amount_units(s, dec).ok_or("AMOUNT")?;
    if m.is_empty() {
        Err("AMOUNT")
    } else {
        Ok(m)
    }
}

// Percent: optional minus, amount form, at most 10 decimals (as written). Stored scaled by 1e10.
fn parse_percent(s: &str) -> Option<Int> {
    let (neg, body) = match s.strip_prefix('-') {
        Some(b) => (true, b),
        None => (false, s),
    };
    if !is_amount_form(body) {
        return None;
    }
    let fp = body.split_once('.').map_or("", |(_, f)| f);
    if fp.len() > 10 {
        return None;
    }
    let mag = parse_amount_units(body, 10)?;
    Some(Int::new(neg, mag))
}

// Rate: amount form, at most 20 decimals (as written), greater than 0. Stored scaled by 1e20.
fn parse_rate(s: &str) -> Option<Mag> {
    if !is_amount_form(s) {
        return None;
    }
    let fp = s.split_once('.').map_or("", |(_, f)| f);
    if fp.len() > 20 {
        return None;
    }
    let m = parse_amount_units(s, 20)?;
    if m.is_empty() {
        None
    } else {
        Some(m)
    }
}

fn fmt_amount(v: &Int, dec: u32) -> String {
    let digits = to_dec(&v.mag);
    let body = if dec == 0 {
        digits
    } else {
        let d = dec as usize;
        let padded = if digits.len() <= d {
            format!("{}{}", "0".repeat(d + 1 - digits.len()), digits)
        } else {
            digits
        };
        let (ip, fp) = padded.split_at(padded.len() - d);
        format!("{}.{}", ip, fp)
    };
    if v.neg {
        format!("-{}", body)
    } else {
        body
    }
}

// ---------- state ----------

struct Currency {
    code: String,
    dec: u32,
}

struct Account {
    name: String,
    cur: usize,
    bal: Int,
    limit: Mag,
}

// Undo log entries. Creations are undone by popping (they are always the latest of their kind).
enum Undo {
    Currency,
    Account,
    Rate { key: (usize, usize), old: Option<Mag> },
    Balance { acc: usize, old: Int },
}

struct State {
    currencies: Vec<Currency>,
    cur_index: HashMap<String, usize>,
    accounts: Vec<Account>,
    acc_index: HashMap<String, usize>,
    rates: HashMap<(usize, usize), Mag>, // rate scaled by 1e20
    journal: Vec<Undo>,
    marks: Vec<usize>, // journal length at each open BEGIN
}

fn below_limit(bal: &Int, limit: &Mag) -> bool {
    int_cmp(bal, &Int::new(true, limit.clone())) == Ordering::Less
}

impl State {
    fn new() -> State {
        State {
            currencies: Vec::new(),
            cur_index: HashMap::new(),
            accounts: Vec::new(),
            acc_index: HashMap::new(),
            rates: HashMap::new(),
            journal: Vec::new(),
            marks: Vec::new(),
        }
    }

    fn log(&mut self, u: Undo) {
        if !self.marks.is_empty() {
            self.journal.push(u);
        }
    }

    fn undo_to(&mut self, mark: usize) {
        while self.journal.len() > mark {
            let Some(u) = self.journal.pop() else { break };
            match u {
                Undo::Currency => {
                    if let Some(c) = self.currencies.pop() {
                        self.cur_index.remove(&c.code);
                    }
                }
                Undo::Account => {
                    if let Some(a) = self.accounts.pop() {
                        self.acc_index.remove(&a.name);
                    }
                }
                Undo::Rate { key, old } => match old {
                    Some(v) => {
                        self.rates.insert(key, v);
                    }
                    None => {
                        self.rates.remove(&key);
                    }
                },
                Undo::Balance { acc, old } => {
                    self.accounts[acc].bal = old;
                }
            }
        }
    }

    fn cur_of(&self, code: &str) -> Result<usize, &'static str> {
        self.cur_index.get(code).copied().ok_or("UNKNOWN")
    }

    fn acc_of(&self, name: &str) -> Result<usize, &'static str> {
        self.acc_index.get(name).copied().ok_or("UNKNOWN")
    }

    fn dec_of(&self, ai: usize) -> u32 {
        self.currencies[self.accounts[ai].cur].dec
    }

    fn set_bal(&mut self, ai: usize, nb: Int) {
        let old = std::mem::replace(&mut self.accounts[ai].bal, nb);
        self.log(Undo::Balance { acc: ai, old });
    }

    fn add_currency(&mut self, code: &str, dec: u32) {
        let idx = self.currencies.len();
        self.currencies.push(Currency { code: code.to_string(), dec });
        self.cur_index.insert(code.to_string(), idx);
        self.log(Undo::Currency);
    }

    fn add_account(&mut self, name: &str, cur: usize, limit: Mag) {
        let idx = self.accounts.len();
        self.accounts.push(Account { name: name.to_string(), cur, bal: Int::zero(), limit });
        self.acc_index.insert(name.to_string(), idx);
        self.log(Undo::Account);
    }

    fn exec(&mut self, f: &[&str]) -> Res {
        match f[0] {
            "CUR" => self.cmd_cur(f),
            "ACC" => self.cmd_acc(f),
            "RATE" => self.cmd_rate(f),
            "DEP" => self.cmd_dep(f),
            "WD" => self.cmd_wd(f),
            "XFER" => self.cmd_xfer(f),
            "SPLIT" => self.cmd_split(f),
            "INT" => self.cmd_int(f),
            "BAL" => self.cmd_bal(f),
            "TOTAL" => self.cmd_total(f),
            "BEGIN" => self.cmd_begin(f),
            "ROLLBACK" => self.cmd_rollback(f),
            "COMMIT" => self.cmd_commit(f),
            _ => Err("SYNTAX"),
        }
    }

    fn cmd_cur(&mut self, f: &[&str]) -> Res {
        if f.len() != 3 || !is_code(f[1]) || f[2].len() != 1 {
            return Err("SYNTAX");
        }
        let c = f[2].as_bytes()[0];
        if !(b'0'..=b'8').contains(&c) {
            return Err("SYNTAX");
        }
        if self.cur_index.contains_key(f[1]) {
            return Err("EXISTS");
        }
        self.add_currency(f[1], (c - b'0') as u32);
        Ok(None)
    }

    fn cmd_acc(&mut self, f: &[&str]) -> Res {
        if !(f.len() == 3 || f.len() == 4) || !is_name(f[1]) || !is_code(f[2]) {
            return Err("SYNTAX");
        }
        if f.len() == 4 && !is_amount_form(f[3]) {
            return Err("SYNTAX");
        }
        if self.acc_index.contains_key(f[1]) {
            return Err("EXISTS");
        }
        let ci = self.cur_of(f[2])?;
        let dec = self.currencies[ci].dec;
        let limit = if f.len() == 4 {
            parse_amount_units(f[3], dec).ok_or("AMOUNT")?
        } else {
            Vec::new()
        };
        self.add_account(f[1], ci, limit);
        Ok(None)
    }

    fn cmd_rate(&mut self, f: &[&str]) -> Res {
        if f.len() != 4 || !is_code(f[1]) || !is_code(f[2]) {
            return Err("SYNTAX");
        }
        let rm = parse_rate(f[3]).ok_or("SYNTAX")?;
        let a = self.cur_of(f[1])?;
        let b = self.cur_of(f[2])?;
        let old = self.rates.insert((a, b), rm);
        self.log(Undo::Rate { key: (a, b), old });
        Ok(None)
    }

    fn cmd_dep(&mut self, f: &[&str]) -> Res {
        if f.len() != 3 || !is_name(f[1]) || !is_amount_form(f[2]) {
            return Err("SYNTAX");
        }
        let ai = self.acc_of(f[1])?;
        let amt = amount_for(f[2], self.dec_of(ai))?;
        let nb = int_add(&self.accounts[ai].bal, &Int::new(false, amt));
        self.set_bal(ai, nb);
        Ok(None)
    }

    fn cmd_wd(&mut self, f: &[&str]) -> Res {
        if f.len() != 3 || !is_name(f[1]) || !is_amount_form(f[2]) {
            return Err("SYNTAX");
        }
        let ai = self.acc_of(f[1])?;
        let amt = amount_for(f[2], self.dec_of(ai))?;
        let nb = int_sub(&self.accounts[ai].bal, &Int::new(false, amt));
        if below_limit(&nb, &self.accounts[ai].limit) {
            return Err("FUNDS");
        }
        self.set_bal(ai, nb);
        Ok(None)
    }

    fn cmd_xfer(&mut self, f: &[&str]) -> Res {
        if f.len() != 4 || !is_name(f[1]) || !is_name(f[2]) || !is_amount_form(f[3]) {
            return Err("SYNTAX");
        }
        let a = self.acc_of(f[1])?;
        let b = self.acc_of(f[2])?;
        let ca = self.accounts[a].cur;
        let cb = self.accounts[b].cur;
        // None: same currency. Some((true, rm)): multiply by rate a->b. Some((false, rm)): divide by rate b->a.
        let conv: Option<(bool, Mag)> = if ca == cb {
            None
        } else if let Some(r) = self.rates.get(&(ca, cb)) {
            Some((true, r.clone()))
        } else if let Some(r) = self.rates.get(&(cb, ca)) {
            Some((false, r.clone()))
        } else {
            return Err("NORATE");
        };
        let da = self.currencies[ca].dec;
        let db = self.currencies[cb].dec;
        let amt = amount_for(f[3], da)?;
        let na = int_sub(&self.accounts[a].bal, &Int::new(false, amt.clone()));
        if below_limit(&na, &self.accounts[a].limit) {
            return Err("FUNDS");
        }
        let credit = match conv {
            None => amt.clone(),
            Some((true, rm)) => {
                // amt/10^da * rm/1e20 * 10^db
                let n = mul_mag(&mul_mag(&amt, &rm), &pow10(db as usize));
                let d = pow10(da as usize + 20);
                round_div(&n, &d)
            }
            Some((false, rm)) => {
                // amt/10^da / (rm/1e20) * 10^db
                let n = mul_mag(&amt, &pow10(20 + db as usize));
                let d = mul_mag(&pow10(da as usize), &rm);
                round_div(&n, &d)
            }
        };
        self.set_bal(a, na);
        let nb = int_add(&self.accounts[b].bal, &Int::new(false, credit));
        self.set_bal(b, nb);
        Ok(None)
    }

    fn cmd_split(&mut self, f: &[&str]) -> Res {
        if f.len() < 4 || !is_name(f[1]) || !is_amount_form(f[2]) {
            return Err("SYNTAX");
        }
        let mut entries: Vec<(&str, u64)> = Vec::with_capacity(f.len() - 3);
        for &e in &f[3..] {
            let (n, w) = e.split_once(':').ok_or("SYNTAX")?;
            if !is_name(n) || !is_weight(w) {
                return Err("SYNTAX");
            }
            let wv = w.parse::<u64>().map_err(|_| "SYNTAX")?;
            entries.push((n, wv));
        }
        let a = self.acc_of(f[1])?;
        let mut targets: Vec<(usize, u64)> = Vec::with_capacity(entries.len());
        for &(n, w) in &entries {
            targets.push((self.acc_of(n)?, w));
        }
        let ca = self.accounts[a].cur;
        if targets.iter().any(|&(i, _)| self.accounts[i].cur != ca) {
            return Err("CURRENCY");
        }
        let da = self.currencies[ca].dec;
        let amt = amount_for(f[2], da)?;
        let wsum: u64 = targets.iter().map(|&(_, w)| w).sum();
        if wsum == 0 {
            return Err("WEIGHT");
        }
        let na = int_sub(&self.accounts[a].bal, &Int::new(false, amt.clone()));
        if below_limit(&na, &self.accounts[a].limit) {
            return Err("FUNDS");
        }
        // Exact share = amt*w/wsum; floor, then distribute leftover units.
        let mut shares: Vec<Mag> = Vec::with_capacity(targets.len());
        let mut rems: Vec<u64> = Vec::with_capacity(targets.len());
        for &(_, w) in &targets {
            let p = mul_small(&amt, w);
            let (q, r) = divmod_small(&p, wsum);
            shares.push(q);
            rems.push(r);
        }
        // Sum of remainders = wsum * leftover.
        let total_rem: u128 = rems.iter().map(|&r| r as u128).sum();
        let left = (total_rem / (wsum as u128)) as usize;
        let mut order: Vec<usize> = (0..targets.len()).collect();
        order.sort_by(|&x, &y| rems[y].cmp(&rems[x]).then(x.cmp(&y)));
        for &k in order.iter().take(left) {
            shares[k] = add_mag(&shares[k], &one());
        }
        self.set_bal(a, na);
        for (k, &(i, _)) in targets.iter().enumerate() {
            if shares[k].is_empty() {
                continue;
            }
            let nb = int_add(&self.accounts[i].bal, &Int::new(false, shares[k].clone()));
            self.set_bal(i, nb);
        }
        Ok(None)
    }

    fn cmd_int(&mut self, f: &[&str]) -> Res {
        if f.len() != 3 || !is_name(f[1]) {
            return Err("SYNTAX");
        }
        let pct = parse_percent(f[2]).ok_or("SYNTAX")?;
        let ai = self.acc_of(f[1])?;
        let bal = self.accounts[ai].bal.clone();
        // balance * (pct/1e10) / 100 = balance * pct / 1e12
        let interest = int_round_div(&int_mul(&bal, &pct), &pow10(12));
        let nb = int_add(&bal, &interest);
        self.set_bal(ai, nb);
        Ok(None)
    }

    fn cmd_bal(&mut self, f: &[&str]) -> Res {
        if f.len() != 2 || !is_name(f[1]) {
            return Err("SYNTAX");
        }
        let ai = self.acc_of(f[1])?;
        Ok(Some(fmt_amount(&self.accounts[ai].bal, self.dec_of(ai))))
    }

    fn cmd_total(&mut self, f: &[&str]) -> Res {
        if f.len() != 2 || !is_code(f[1]) {
            return Err("SYNTAX");
        }
        let ci = self.cur_of(f[1])?;
        let mut sum = Int::zero();
        for acc in &self.accounts {
            if acc.cur == ci {
                sum = int_add(&sum, &acc.bal);
            }
        }
        Ok(Some(fmt_amount(&sum, self.currencies[ci].dec)))
    }

    fn cmd_begin(&mut self, f: &[&str]) -> Res {
        if f.len() != 1 {
            return Err("SYNTAX");
        }
        let mark = self.journal.len();
        self.marks.push(mark);
        Ok(None)
    }

    fn cmd_rollback(&mut self, f: &[&str]) -> Res {
        if f.len() != 1 {
            return Err("SYNTAX");
        }
        let mark = self.marks.pop().ok_or("UNKNOWN")?;
        self.undo_to(mark);
        Ok(None)
    }

    fn cmd_commit(&mut self, f: &[&str]) -> Res {
        if f.len() != 1 {
            return Err("SYNTAX");
        }
        let _ = self.marks.pop().ok_or("UNKNOWN")?;
        if self.marks.is_empty() {
            self.journal.clear();
        }
        Ok(None)
    }
}

fn main() {
    let mut buf: Vec<u8> = Vec::new();
    io::stdin().read_to_end(&mut buf).unwrap();
    let input = String::from_utf8_lossy(&buf);
    let mut st = State::new();
    let mut out = String::new();
    for line in input.split('\n') {
        let line = line.strip_suffix('\r').unwrap_or(line);
        if line.is_empty() {
            continue;
        }
        let fields: Vec<&str> = line.split(' ').collect();
        match st.exec(&fields) {
            Ok(None) => out.push_str("OK\n"),
            Ok(Some(text)) => {
                out.push_str(&text);
                out.push('\n');
            }
            Err(reason) => {
                out.push_str("ERR ");
                out.push_str(reason);
                out.push('\n');
            }
        }
    }
    io::stdout().write_all(out.as_bytes()).unwrap();
}
