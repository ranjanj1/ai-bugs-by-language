use std::cmp::Ordering;
use std::collections::{BTreeMap, BTreeSet};
use std::io::{self, Read, Write};
use std::ops::Bound::Excluded;

// ---------------------------------------------------------------------------
// Signed big integers (base 1e9). Balances can grow beyond i128 when a level
// payment is smaller than the interest, so arithmetic on money uses these.
// ---------------------------------------------------------------------------

const BASE: u64 = 1_000_000_000;

#[derive(Clone, Debug)]
struct Big {
    neg: bool,
    mag: Vec<u64>, // little-endian limbs, base 1e9, no leading zero limbs
}

fn mag_trim(v: &mut Vec<u64>) {
    while let Some(&0) = v.last() {
        v.pop();
    }
}

fn mag_cmp(a: &[u64], b: &[u64]) -> Ordering {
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

fn mag_add(a: &[u64], b: &[u64]) -> Vec<u64> {
    let n = a.len().max(b.len());
    let mut r = Vec::with_capacity(n + 1);
    let mut carry = 0u64;
    for i in 0..n {
        let s = carry + a.get(i).copied().unwrap_or(0) + b.get(i).copied().unwrap_or(0);
        r.push(s % BASE);
        carry = s / BASE;
    }
    if carry > 0 {
        r.push(carry);
    }
    r
}

// requires |a| >= |b|
fn mag_sub(a: &[u64], b: &[u64]) -> Vec<u64> {
    let mut r = Vec::with_capacity(a.len());
    let mut borrow = 0u64;
    for i in 0..a.len() {
        let bi = b.get(i).copied().unwrap_or(0) + borrow;
        if a[i] >= bi {
            r.push(a[i] - bi);
            borrow = 0;
        } else {
            r.push(a[i] + BASE - bi);
            borrow = 1;
        }
    }
    mag_trim(&mut r);
    r
}

fn mag_mul(a: &[u64], b: &[u64]) -> Vec<u64> {
    if a.is_empty() || b.is_empty() {
        return Vec::new();
    }
    let mut acc = vec![0u128; a.len() + b.len()];
    for (i, &x) in a.iter().enumerate() {
        for (j, &y) in b.iter().enumerate() {
            acc[i + j] += x as u128 * y as u128;
        }
    }
    let base = BASE as u128;
    let mut r = Vec::with_capacity(acc.len() + 2);
    let mut carry = 0u128;
    for v in acc {
        let s = v + carry;
        r.push((s % base) as u64);
        carry = s / base;
    }
    while carry > 0 {
        r.push((carry % base) as u64);
        carry /= base;
    }
    mag_trim(&mut r);
    r
}

// magnitude divided by d (d >= 1, d small enough that rem*BASE fits u128)
fn mag_divmod(a: &[u64], d: u128) -> (Vec<u64>, u128) {
    let mut q = vec![0u64; a.len()];
    let mut rem = 0u128;
    for i in (0..a.len()).rev() {
        let cur = rem * BASE as u128 + a[i] as u128;
        q[i] = (cur / d) as u64;
        rem = cur % d;
    }
    mag_trim(&mut q);
    (q, rem)
}

impl Big {
    fn zero() -> Big {
        Big { neg: false, mag: Vec::new() }
    }

    fn from_i128(x: i128) -> Big {
        let mut u = x.unsigned_abs();
        let mut mag = Vec::new();
        while u > 0 {
            mag.push((u % BASE as u128) as u64);
            u /= BASE as u128;
        }
        Big { neg: x < 0, mag }.norm()
    }

    fn norm(mut self) -> Big {
        mag_trim(&mut self.mag);
        if self.mag.is_empty() {
            self.neg = false;
        }
        self
    }

    fn is_zero(&self) -> bool {
        self.mag.is_empty()
    }

    fn negated(&self) -> Big {
        Big { neg: !self.neg, mag: self.mag.clone() }.norm()
    }

    fn add(&self, o: &Big) -> Big {
        if self.neg == o.neg {
            Big { neg: self.neg, mag: mag_add(&self.mag, &o.mag) }.norm()
        } else {
            match mag_cmp(&self.mag, &o.mag) {
                Ordering::Less => Big { neg: o.neg, mag: mag_sub(&o.mag, &self.mag) }.norm(),
                _ => Big { neg: self.neg, mag: mag_sub(&self.mag, &o.mag) }.norm(),
            }
        }
    }

    fn sub(&self, o: &Big) -> Big {
        self.add(&o.negated())
    }

    fn mul(&self, o: &Big) -> Big {
        Big { neg: self.neg != o.neg, mag: mag_mul(&self.mag, &o.mag) }.norm()
    }

    fn cmp_val(&self, o: &Big) -> Ordering {
        match (self.neg, o.neg) {
            (false, false) => mag_cmp(&self.mag, &o.mag),
            (true, true) => mag_cmp(&o.mag, &self.mag),
            (false, true) => Ordering::Greater,
            (true, false) => Ordering::Less,
        }
    }
}

// Rounds a / d to an integer, half up (away from zero).
fn round_div(a: &Big, d: u128) -> Big {
    let (mut q, r) = mag_divmod(&a.mag, d);
    if r * 2 >= d {
        q = mag_add(&q, &[1u64]);
    }
    Big { neg: a.neg, mag: q }.norm()
}

// Rounds t up (towards +infinity) to a multiple of m, returns that multiple.
fn ceil_mul(t: &Big, m: u128) -> Big {
    let (q, r) = mag_divmod(&t.mag, m);
    let mm = Big::from_i128(m as i128).mag;
    if t.neg {
        Big { neg: true, mag: mag_mul(&q, &mm) }.norm()
    } else {
        let q2 = if r > 0 { mag_add(&q, &[1u64]) } else { q };
        Big { neg: false, mag: mag_mul(&q2, &mm) }.norm()
    }
}

// Amount in cents -> "[-]d.dd"
fn money(v: &Big) -> String {
    let mut s = String::new();
    if v.mag.is_empty() {
        s.push('0');
    } else {
        s.push_str(&v.mag[v.mag.len() - 1].to_string());
        for l in v.mag.iter().rev().skip(1) {
            s.push_str(&format!("{:09}", l));
        }
    }
    if s.len() < 3 {
        s = format!("{:0>3}", s);
    }
    let (ip, fp) = s.split_at(s.len() - 2);
    format!("{}{}.{}", if v.neg { "-" } else { "" }, ip, fp)
}

// ---------------------------------------------------------------------------
// Dates. A date is a serial day number (days since 1970-01-01).
// ---------------------------------------------------------------------------

fn days_from_civil(y: i64, m: i64, d: i64) -> i64 {
    let y = if m <= 2 { y - 1 } else { y };
    let era = (if y >= 0 { y } else { y - 399 }) / 400;
    let yoe = y - era * 400;
    let mp = if m > 2 { m - 3 } else { m + 9 };
    let doy = (153 * mp + 2) / 5 + d - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era * 146097 + doe - 719468
}

fn civil_from_days(z: i64) -> (i64, i64, i64) {
    let z = z + 719468;
    let era = (if z >= 0 { z } else { z - 146096 }) / 146097;
    let doe = z - era * 146097;
    let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    let y = yoe + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    (if m <= 2 { y + 1 } else { y }, m, d)
}

fn is_leap(y: i64) -> bool {
    (y % 4 == 0 && y % 100 != 0) || y % 400 == 0
}

fn days_in_month(y: i64, m: i64) -> i64 {
    match m {
        1 | 3 | 5 | 7 | 8 | 10 | 12 => 31,
        4 | 6 | 9 | 11 => 30,
        _ => {
            if is_leap(y) {
                29
            } else {
                28
            }
        }
    }
}

fn parse_date(s: &str) -> i64 {
    let mut it = s.split('-').map(|x| x.parse::<i64>().unwrap());
    let y = it.next().unwrap();
    let m = it.next().unwrap();
    let d = it.next().unwrap();
    days_from_civil(y, m, d)
}

fn fmt_date(s: i64) -> String {
    let (y, m, d) = civil_from_days(s);
    format!("{:04}-{:02}-{:02}", y, m, d)
}

// 30/360 day count (US rule as described in the task).
fn days360(s1: i64, s2: i64) -> i64 {
    let (y1, m1, d1) = civil_from_days(s1);
    let (y2, m2, d2) = civil_from_days(s2);
    let dd1 = if d1 == 31 { 30 } else { d1 };
    let dd2 = if d2 == 31 && dd1 == 30 { 30 } else { d2 };
    360 * (y2 - y1) + 30 * (m2 - m1) + (dd2 - dd1)
}

// Number of leap years in 1..=n.
fn leap_years_upto(n: i64) -> i64 {
    if n <= 0 {
        0
    } else {
        n / 4 - n / 100 + n / 400
    }
}

// Count of days before s that lie in leap years (from year 1), as a
// cumulative function: the difference of two values gives the leap days
// in a half-open range.
fn act_act_cum(s: i64) -> i64 {
    let (y, _, _) = civil_from_days(s);
    let jan1 = days_from_civil(y, 1, 1);
    366 * leap_years_upto(y - 1) + if is_leap(y) { s - jan1 } else { 0 }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Basis {
    Thirty360,
    Act360,
    Act365,
    ActAct,
}

// Year-fraction numerator over basis_den(): fraction = num / den.
fn frac_num(basis: Basis, s1: i64, s2: i64) -> i128 {
    match basis {
        Basis::Thirty360 => days360(s1, s2) as i128,
        Basis::Act360 | Basis::Act365 => (s2 - s1) as i128,
        Basis::ActAct => {
            // each non-leap-year day is 1/365, each leap-year day is 1/366;
            // over the common denominator 365*366 that is 366 and 365.
            let total = s2 - s1;
            let leap = act_act_cum(s2) - act_act_cum(s1);
            let non = total - leap;
            (non * 366 + leap * 365) as i128
        }
    }
}

fn basis_den(basis: Basis) -> u128 {
    match basis {
        Basis::Thirty360 | Basis::Act360 => 360,
        Basis::Act365 => 365,
        Basis::ActAct => 365 * 366,
    }
}

// ---------------------------------------------------------------------------
// Parsing helpers
// ---------------------------------------------------------------------------

// Parses a decimal number into an integer scaled by 10^digits.
fn parse_fixed(s: &str, digits: u32) -> i128 {
    let (neg, body) = match s.as_bytes().first() {
        Some(b'-') => (true, &s[1..]),
        Some(b'+') => (false, &s[1..]),
        _ => (false, s),
    };
    let (ip, fp) = match body.find('.') {
        Some(p) => (&body[..p], &body[p + 1..]),
        None => (body, ""),
    };
    let scale = 10i128.pow(digits);
    let int_part: i128 = if ip.is_empty() { 0 } else { ip.parse().unwrap_or(0) };
    let fb = fp.as_bytes();
    let mut frac: i128 = 0;
    for k in 0..digits as usize {
        let dgt = if k < fb.len() { (fb[k].wrapping_sub(b'0')) as i128 } else { 0 };
        frac = frac * 10 + dgt;
    }
    if fb.len() > digits as usize && fb[digits as usize] >= b'5' {
        frac += 1;
    }
    let v = int_part * scale + frac;
    if neg { -v } else { v }
}

// ---------------------------------------------------------------------------
// Loan model and schedule
// ---------------------------------------------------------------------------

#[derive(Clone, Copy, Debug)]
enum Method {
    Level(i128),
    Equal,
    Bullet,
}

struct Loan {
    name: String,
    amount: i128, // cents
    start: i64,
    start_civil: (i64, i64, i64),
    rate0: i128, // percent scaled by 1e6
    basis: Basis,
    term: u32,
    every: u32,
    eom: bool,
    method: Method,
    skips: BTreeSet<u32>,
    rates: BTreeMap<i64, i128>, // date -> rate (last line for a date wins)
    extras: Vec<(i64, i128)>,   // (date, cents), sorted by date, stable
    fee: i128,
    roundup: Option<i128>,
    stop: Option<u32>,
}

impl Loan {
    fn new(t: &[&str]) -> Loan {
        let start_civil = {
            let mut it = t[3].split('-').map(|x| x.parse::<i64>().unwrap());
            (it.next().unwrap(), it.next().unwrap(), it.next().unwrap())
        };
        let basis = match t[5].to_ascii_uppercase().as_str() {
            "30/360" => Basis::Thirty360,
            "ACT/360" => Basis::Act360,
            "ACT/365" => Basis::Act365,
            _ => Basis::ActAct,
        };
        Loan {
            name: t[1].to_string(),
            amount: parse_fixed(t[2], 2),
            start: days_from_civil(start_civil.0, start_civil.1, start_civil.2),
            start_civil,
            rate0: parse_fixed(t[4], 6),
            basis,
            term: 0,
            every: 1,
            eom: false,
            method: Method::Bullet,
            skips: BTreeSet::new(),
            rates: BTreeMap::new(),
            extras: Vec::new(),
            fee: 0,
            roundup: None,
            stop: None,
        }
    }

    fn option(&mut self, t: &[&str]) {
        match t[0].to_ascii_uppercase().as_str() {
            "TERM" => self.term = t[1].parse().unwrap_or(0),
            "EVERY" => self.every = t[1].parse().unwrap_or(1),
            "EOM" => self.eom = true,
            "METHOD" => {
                self.method = match t[1].to_ascii_lowercase().as_str() {
                    "level" => Method::Level(parse_fixed(t[2], 2)),
                    "equal" => Method::Equal,
                    _ => Method::Bullet,
                }
            }
            "SKIP" => {
                for x in &t[1..] {
                    if let Ok(v) = x.parse::<u32>() {
                        self.skips.insert(v);
                    }
                }
            }
            "RATE" => {
                let d = parse_date(t[1]);
                self.rates.insert(d, parse_fixed(t[2], 6));
            }
            "EXTRA" => self.extras.push((parse_date(t[1]), parse_fixed(t[2], 2))),
            "FEE" => self.fee = parse_fixed(t[1], 2),
            "ROUNDUP" => self.roundup = Some(parse_fixed(t[1], 2)),
            "STOP" => self.stop = t[1].parse().ok(),
            _ => {}
        }
    }

    fn finish(&mut self) {
        self.extras.sort_by_key(|x| x.0);
    }

    // Due date of payment i (1-based).
    fn due(&self, i: u32) -> i64 {
        let months = i as i64 * self.every as i64;
        let (y, m, d) = self.start_civil;
        let total = y * 12 + (m - 1) + months;
        let ny = total.div_euclid(12);
        let nm = total.rem_euclid(12) + 1;
        let dm = days_in_month(ny, nm);
        let day = if self.eom && d == days_in_month(y, m) { dm } else { d.min(dm) };
        days_from_civil(ny, nm, day)
    }

    // Rate in effect on date s.
    fn rate_at(&self, s: i64) -> i128 {
        match self.rates.range(..=s).next_back() {
            Some((_, &r)) => r,
            None => self.rate0,
        }
    }

    // Interest numerator (over 1e8 * basis_den) for [s1, s2) at the balance bal.
    fn segment(&self, bal: &Big, s1: i64, s2: i64) -> Big {
        let rate = self.rate_at(s1);
        let f = frac_num(self.basis, s1, s2);
        bal.mul(&Big::from_i128(rate)).mul(&Big::from_i128(f))
    }

    // Applies all extras with date <= d (in order), each capped at the balance.
    fn take_upto(&self, bal: &mut Big, xi: &mut usize, d: i64, taken: &mut Big) {
        while *xi < self.extras.len() && self.extras[*xi].0 <= d {
            let amt = Big::from_i128(self.extras[*xi].1);
            let t = if amt.cmp_val(bal) == Ordering::Greater { bal.clone() } else { amt };
            *bal = bal.sub(&t);
            *taken = taken.add(&t);
            *xi += 1;
        }
    }

    // Interest of the period (a, b], splitting at extras and rate changes.
    // Extras inside the period reduce the balance as they are reached.
    fn period_interest(
        &self,
        bal: &mut Big,
        xi: &mut usize,
        taken: &mut Big,
        a: i64,
        b: i64,
    ) -> Big {
        let mut evs: Vec<i64> = Vec::new();
        let mut j = *xi;
        while j < self.extras.len() && self.extras[j].0 < b {
            if self.extras[j].0 > a {
                evs.push(self.extras[j].0);
            }
            j += 1;
        }
        if a < b {
            for (&d, _) in self.rates.range((Excluded(a), Excluded(b))) {
                evs.push(d);
            }
        }
        evs.sort_unstable();
        evs.dedup();

        let mut acc = Big::zero();
        let mut cur = a;
        for e in evs {
            acc = acc.add(&self.segment(bal, cur, e));
            cur = e;
            self.take_upto(bal, xi, e, taken);
        }
        acc = acc.add(&self.segment(bal, cur, b));
        round_div(&acc, 100_000_000u128 * basis_den(self.basis))
    }

    fn run(&self, out: &mut String) {
        out.push_str(&self.name);
        out.push('\n');

        let mut bal = Big::from_i128(self.amount);
        let mut xi = 0usize;
        let mut taken = Big::zero();
        self.take_upto(&mut bal, &mut xi, self.start, &mut taken);

        let n = self.term as i128;
        let a = self.amount;
        let eq_base = if a >= 0 {
            (2 * a + n) / (2 * n)
        } else {
            -((-2 * a + n) / (2 * n))
        };
        let fee = Big::from_i128(self.fee);

        let mut prev = self.start;
        let mut tot_int = Big::zero();
        let mut tot_pay = Big::zero();
        let mut last: Option<i64> = None;

        for i in 1..=self.term {
            let b = self.due(i);
            let interest = self.period_interest(&mut bal, &mut xi, &mut taken, prev, b);

            if bal.is_zero() && interest.is_zero() {
                break;
            }

            if self.skips.contains(&i) && i != self.term {
                bal = bal.add(&interest);
                tot_int = tot_int.add(&interest);
                out.push_str(&format!(
                    "{} {} {} SKIPPED {}\n",
                    i,
                    fmt_date(b),
                    money(&interest),
                    money(&bal)
                ));
            } else {
                let mut p = match self.method {
                    Method::Level(pv) => {
                        let x = Big::from_i128(pv).sub(&interest);
                        if x.cmp_val(&bal) == Ordering::Greater {
                            bal.clone()
                        } else {
                            x
                        }
                    }
                    Method::Equal => {
                        let base = Big::from_i128(eq_base);
                        if base.cmp_val(&bal) == Ordering::Greater {
                            bal.clone()
                        } else {
                            base
                        }
                    }
                    Method::Bullet => Big::zero(),
                };
                if i == self.term || self.stop == Some(i) {
                    p = bal.clone();
                }

                let mut principal = p.clone();
                if let Some(m) = self.roundup {
                    if m > 0 {
                        let total0 = interest.add(&p).add(&fee);
                        let t2 = ceil_mul(&total0, m as u128);
                        let diff = t2.sub(&total0);
                        let room = bal.sub(&p);
                        let extra = if diff.cmp_val(&room) == Ordering::Greater {
                            room
                        } else {
                            diff
                        };
                        principal = principal.add(&extra);
                    }
                }

                let total = interest.add(&principal).add(&fee);
                bal = bal.sub(&principal);
                out.push_str(&format!(
                    "{} {} {} {} {} {} {}\n",
                    i,
                    fmt_date(b),
                    money(&interest),
                    money(&principal),
                    money(&fee),
                    money(&total),
                    money(&bal)
                ));
                tot_int = tot_int.add(&interest);
                tot_pay = tot_pay.add(&total);
            }

            // extras on the due date are taken after the payment of that day
            self.take_upto(&mut bal, &mut xi, b, &mut taken);
            last = Some(b);
            prev = b;
        }

        let days = last.map(|d| d - self.start).unwrap_or(0);
        let tot_all = tot_pay.add(&taken);
        out.push_str(&format!(
            "TOTAL {} {} {}\n",
            money(&tot_int),
            money(&tot_all),
            days
        ));
    }
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).unwrap();

    let mut out = String::new();
    let mut cur: Option<Loan> = None;

    for line in input.lines() {
        let t: Vec<&str> = line.split_whitespace().collect();
        if t.is_empty() {
            continue;
        }
        match t[0].to_ascii_uppercase().as_str() {
            "LOAN" => {
                cur = Some(Loan::new(&t));
            }
            "END" => {
                if let Some(mut l) = cur.take() {
                    l.finish();
                    l.run(&mut out);
                }
            }
            _ => {
                if let Some(l) = cur.as_mut() {
                    l.option(&t);
                }
            }
        }
    }
    if let Some(mut l) = cur.take() {
        l.finish();
        l.run(&mut out);
    }

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    lock.write_all(out.as_bytes()).unwrap();
    lock.flush().unwrap();
}
