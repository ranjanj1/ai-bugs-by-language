use std::cmp::Ordering;
use std::io::{self, Read, Write};

// ===========================================================================
// Signed big integers (sign + base 2^32 magnitude). Money is kept in cents,
// rates in micro-percent (1e-6 %), so every calculation is exact.
// ===========================================================================

fn trim(v: &mut Vec<u32>) {
    while let Some(&0) = v.last() {
        v.pop();
    }
}

fn cmp_mag(a: &[u32], b: &[u32]) -> Ordering {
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

fn add_mag(a: &[u32], b: &[u32]) -> Vec<u32> {
    let n = a.len().max(b.len());
    let mut r: Vec<u32> = Vec::with_capacity(n + 1);
    let mut carry: u64 = 0;
    for i in 0..n {
        let x = a.get(i).copied().unwrap_or(0) as u64;
        let y = b.get(i).copied().unwrap_or(0) as u64;
        let t = x + y + carry;
        r.push(t as u32);
        carry = t >> 32;
    }
    if carry > 0 {
        r.push(carry as u32);
    }
    trim(&mut r);
    r
}

// Requires |a| >= |b|.
fn sub_mag(a: &[u32], b: &[u32]) -> Vec<u32> {
    let mut r: Vec<u32> = Vec::with_capacity(a.len());
    let mut borrow: i64 = 0;
    for i in 0..a.len() {
        let x = a[i] as i64;
        let y = b.get(i).copied().unwrap_or(0) as i64;
        let mut t = x - y - borrow;
        if t < 0 {
            t += 1i64 << 32;
            borrow = 1;
        } else {
            borrow = 0;
        }
        r.push(t as u32);
    }
    trim(&mut r);
    r
}

fn mul_mag(a: &[u32], b: &[u32]) -> Vec<u32> {
    if a.is_empty() || b.is_empty() {
        return Vec::new();
    }
    let mut r: Vec<u32> = vec![0u32; a.len() + b.len()];
    for i in 0..a.len() {
        let mut carry: u64 = 0;
        for j in 0..b.len() {
            let t = (a[i] as u64) * (b[j] as u64) + (r[i + j] as u64) + carry;
            r[i + j] = t as u32;
            carry = t >> 32;
        }
        let mut k = i + b.len();
        while carry > 0 {
            let t = (r[k] as u64) + carry;
            r[k] = t as u32;
            carry = t >> 32;
            k += 1;
        }
    }
    trim(&mut r);
    r
}

// Returns (quotient, remainder) of magnitude / d, d > 0.
fn divmod_small(mag: &[u32], d: u64) -> (Vec<u32>, u64) {
    let dd = d as u128;
    let mut q: Vec<u32> = vec![0u32; mag.len()];
    let mut rem: u128 = 0;
    for i in (0..mag.len()).rev() {
        let cur = (rem << 32) | (mag[i] as u128);
        q[i] = (cur / dd) as u32;
        rem = cur % dd;
    }
    trim(&mut q);
    (q, rem as u64)
}

fn mag_to_dec(mag: &[u32]) -> String {
    if mag.is_empty() {
        return "0".to_string();
    }
    let mut chunks: Vec<u64> = Vec::new();
    let mut cur: Vec<u32> = mag.to_vec();
    while !cur.is_empty() {
        let (q, r) = divmod_small(&cur, 1_000_000_000);
        chunks.push(r);
        cur = q;
    }
    let mut s = String::new();
    for (k, c) in chunks.iter().rev().enumerate() {
        if k == 0 {
            s.push_str(&c.to_string());
        } else {
            s.push_str(&format!("{:09}", c));
        }
    }
    s
}

#[derive(Clone)]
struct Big {
    neg: bool,
    mag: Vec<u32>,
}

impl Big {
    fn make(neg: bool, mut mag: Vec<u32>) -> Big {
        trim(&mut mag);
        let neg = neg && !mag.is_empty();
        Big { neg, mag }
    }

    fn zero() -> Big {
        Big { neg: false, mag: Vec::new() }
    }

    fn from_i128(v: i128) -> Big {
        let mut m = v.unsigned_abs();
        let mut mag: Vec<u32> = Vec::new();
        while m > 0 {
            mag.push((m & 0xffff_ffff) as u32);
            m >>= 32;
        }
        Big::make(v < 0, mag)
    }

    fn is_zero(&self) -> bool {
        self.mag.is_empty()
    }

    fn is_pos(&self) -> bool {
        !self.neg && !self.mag.is_empty()
    }

    fn negate(&self) -> Big {
        Big::make(!self.neg, self.mag.clone())
    }

    fn add(&self, o: &Big) -> Big {
        if self.neg == o.neg {
            return Big::make(self.neg, add_mag(&self.mag, &o.mag));
        }
        if cmp_mag(&self.mag, &o.mag) == Ordering::Less {
            Big::make(o.neg, sub_mag(&o.mag, &self.mag))
        } else {
            Big::make(self.neg, sub_mag(&self.mag, &o.mag))
        }
    }

    fn sub(&self, o: &Big) -> Big {
        self.add(&o.negate())
    }

    fn mul(&self, o: &Big) -> Big {
        Big::make(self.neg != o.neg, mul_mag(&self.mag, &o.mag))
    }

    fn cmp_big(&self, o: &Big) -> Ordering {
        match (self.neg, o.neg) {
            (false, true) => Ordering::Greater,
            (true, false) => Ordering::Less,
            (false, false) => cmp_mag(&self.mag, &o.mag),
            (true, true) => cmp_mag(&o.mag, &self.mag),
        }
    }

    // Divide by d (> 0), rounding half away from zero.
    fn round_div(&self, d: u64) -> Big {
        let (mut q, r) = divmod_small(&self.mag, d);
        if (r as u128) * 2 >= (d as u128) {
            q = add_mag(&q, &[1u32]);
        }
        Big::make(self.neg, q)
    }

    // Value interpreted as cents, printed with two decimals.
    fn cents_str(&self) -> String {
        let (q, c) = divmod_small(&self.mag, 100);
        let sign = if self.neg { "-" } else { "" };
        format!("{}{}.{:02}", sign, mag_to_dec(&q), c)
    }
}

// ===========================================================================
// Calendar
// ===========================================================================

// Days since 1970-01-01 (proleptic Gregorian).
fn days_from_civil(y: i64, m: i64, d: i64) -> i64 {
    let y = if m <= 2 { y - 1 } else { y };
    let era = (if y >= 0 { y } else { y - 399 }) / 400;
    let yoe = y - era * 400;
    let mp = (m + 9) % 12;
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
    let y = if m <= 2 { y + 1 } else { y };
    (y, m, d)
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

fn fmt_date(s: i64) -> String {
    let (y, m, d) = civil_from_days(s);
    format!("{:04}-{:02}-{:02}", y, m, d)
}

fn parse_date(s: &str) -> i64 {
    let mut it = s.split('-');
    let y: i64 = it.next().unwrap_or("1970").trim().parse().unwrap_or(1970);
    let m: i64 = it.next().unwrap_or("1").trim().parse().unwrap_or(1);
    let d: i64 = it.next().unwrap_or("1").trim().parse().unwrap_or(1);
    days_from_civil(y, m, d)
}

// Due date of payment i (1-based): start + i*every months, same day or the
// last day of the month if shorter (or the last day when EOM applies).
fn due_date(lp: &Loan, i: usize) -> i64 {
    let (sy, sm, sd) = civil_from_days(lp.start);
    let total = sy * 12 + (sm - 1) + (i as i64) * lp.every;
    let y = total.div_euclid(12);
    let m = total.rem_euclid(12) + 1;
    let dim = days_in_month(y, m);
    let d = if lp.eom && sd == days_in_month(sy, sm) {
        dim
    } else {
        sd.min(dim)
    };
    days_from_civil(y, m, d)
}

// ===========================================================================
// Day counts and year fractions. Each basis has a fixed denominator `den`,
// so a period's year fraction is num/den and interest is
//   balance_cents * rate_micro * num / (1e8 * den)  (in cents).
// ===========================================================================

fn days360(a: i64, b: i64) -> i64 {
    let (y1, m1, d1) = civil_from_days(a);
    let (y2, m2, d2) = civil_from_days(b);
    let d1 = if d1 == 31 { 30 } else { d1 };
    let d2 = if d2 == 31 && d1 == 30 { 30 } else { d2 };
    360 * (y2 - y1) + 30 * (m2 - m1) + (d2 - d1)
}

// Numerator for ACT/ACT over days [a, b): each day in a leap year counts
// 1/366, otherwise 1/365. Over the common denominator 365*366 = 133590:
// non-leap day -> 366, leap-year day -> 365.
fn act_act_num(a: i64, b: i64) -> i128 {
    let total = b - a;
    if total <= 0 {
        return 0;
    }
    let (y0, _, _) = civil_from_days(a);
    let (y1, _, _) = civil_from_days(b - 1);
    let mut leap: i64 = 0;
    for y in y0..=y1 {
        if is_leap(y) {
            let lo = days_from_civil(y, 1, 1).max(a);
            let hi = days_from_civil(y + 1, 1, 1).min(b);
            if hi > lo {
                leap += hi - lo;
            }
        }
    }
    let non = total - leap;
    (non as i128) * 366 + (leap as i128) * 365
}

fn seg_num(basis: Basis, a: i64, b: i64) -> i128 {
    if b <= a {
        return 0;
    }
    match basis {
        Basis::Thirty360 => days360(a, b) as i128,
        Basis::Act360 | Basis::Act365 => (b - a) as i128,
        Basis::ActAct => act_act_num(a, b),
    }
}

// ===========================================================================
// Loan description
// ===========================================================================

#[derive(Clone, Copy, PartialEq, Eq)]
enum Basis {
    Thirty360,
    Act360,
    Act365,
    ActAct,
}

#[derive(Clone, Copy)]
enum Method {
    Level(i128), // payment amount in cents
    Equal,
    Bullet,
}

struct Loan {
    name: String,
    amount: i128,            // cents
    start: i64,              // serial day
    rate: i128,              // micro-percent
    basis: Basis,
    term: usize,
    every: i64,
    eom: bool,
    method: Method,
    skips: Vec<usize>,
    rates: Vec<(i64, i128)>,   // (date, micro-percent)
    extras: Vec<(i64, i128)>,  // (date, cents)
    fee: i128,                 // cents
    roundup: Option<i128>,     // cents, > 0
    stop: Option<usize>,
}

// Parses a decimal string into an integer scaled by 10^digits.
fn parse_fixed(s: &str, digits: u32) -> i128 {
    let (neg, body) = if let Some(r) = s.strip_prefix('-') {
        (true, r)
    } else if let Some(r) = s.strip_prefix('+') {
        (false, r)
    } else {
        (false, s)
    };
    let (ip, fp) = match body.find('.') {
        Some(p) => (&body[..p], &body[p + 1..]),
        None => (body, ""),
    };
    let mut v: i128 = 0;
    for c in ip.chars() {
        if let Some(d) = c.to_digit(10) {
            v = v * 10 + (d as i128);
        }
    }
    let mut f: i128 = 0;
    let mut cnt: u32 = 0;
    for c in fp.chars() {
        if cnt >= digits {
            break;
        }
        f = f * 10 + (c.to_digit(10).unwrap_or(0) as i128);
        cnt += 1;
    }
    while cnt < digits {
        f *= 10;
        cnt += 1;
    }
    let r = v * 10i128.pow(digits) + f;
    if neg { -r } else { r }
}

// toks: LOAN name... amount start rate basis
fn parse_header(toks: &[&str]) -> Loan {
    let n = toks.len();
    let name = toks[1..n - 4].join(" ");
    let amount = parse_fixed(toks[n - 4], 2);
    let start = parse_date(toks[n - 3]);
    let rate = parse_fixed(toks[n - 2], 6);
    let basis = match toks[n - 1] {
        "30/360" => Basis::Thirty360,
        "ACT/360" => Basis::Act360,
        "ACT/365" => Basis::Act365,
        _ => Basis::ActAct,
    };
    Loan {
        name,
        amount,
        start,
        rate,
        basis,
        term: 1,
        every: 1,
        eom: false,
        method: Method::Bullet,
        skips: Vec::new(),
        rates: Vec::new(),
        extras: Vec::new(),
        fee: 0,
        roundup: None,
        stop: None,
    }
}

fn apply_option(lp: &mut Loan, t: &[&str]) {
    match t[0] {
        "TERM" => {
            lp.term = t[1].parse().unwrap_or(1);
        }
        "EVERY" => {
            lp.every = t[1].parse().unwrap_or(1);
        }
        "EOM" => {
            lp.eom = true;
        }
        "METHOD" => {
            lp.method = match t[1] {
                "level" => Method::Level(parse_fixed(t[2], 2)),
                "equal" => Method::Equal,
                _ => Method::Bullet,
            };
        }
        "SKIP" => {
            for s in &t[1..] {
                if let Ok(v) = s.parse::<usize>() {
                    lp.skips.push(v);
                }
            }
        }
        "RATE" => {
            lp.rates.push((parse_date(t[1]), parse_fixed(t[2], 6)));
        }
        "EXTRA" => {
            lp.extras.push((parse_date(t[1]), parse_fixed(t[2], 2)));
        }
        "FEE" => {
            lp.fee = parse_fixed(t[1], 2);
        }
        "ROUNDUP" => {
            let m = parse_fixed(t[1], 2);
            lp.roundup = if m > 0 { Some(m) } else { None };
        }
        "STOP" => {
            lp.stop = t[1].parse().ok();
        }
        _ => {}
    }
}

// ===========================================================================
// Schedule
// ===========================================================================

// Rate in effect on day t: last RATE line with the greatest date <= t.
// `rates` is sorted by date (stable), so the last matching entry wins ties.
fn rate_at(rates: &[(i64, i128)], base: i128, t: i64) -> i128 {
    let k = rates.partition_point(|x| x.0 <= t);
    if k == 0 {
        base
    } else {
        rates[k - 1].1
    }
}

// Applies an extra repayment: at most the current balance is taken.
fn take_extra(balance: &mut Big, extra_total: &mut Big, amt: i128) {
    let a = Big::from_i128(amt);
    let taken = if balance.is_pos() {
        if a.cmp_big(balance) == Ordering::Greater {
            balance.clone()
        } else {
            a
        }
    } else {
        Big::zero()
    };
    *balance = balance.sub(&taken);
    *extra_total = extra_total.add(&taken);
}

// Amount needed to round `total` up to a multiple of m (m > 0).
fn roundup_diff(total: &Big, m: u64) -> Big {
    let (_, r) = divmod_small(&total.mag, m);
    if r == 0 {
        Big::zero()
    } else if total.neg {
        Big::from_i128(r as i128)
    } else {
        Big::from_i128((m as i128) - (r as i128))
    }
}

fn run_block(lp: &Loan, out: &mut String) {
    out.push_str(&lp.name);
    out.push('\n');

    let den: u64 = match lp.basis {
        Basis::Thirty360 | Basis::Act360 => 360,
        Basis::Act365 => 365,
        Basis::ActAct => 133_590,
    };
    let divisor: u64 = 100_000_000 * den;

    let mut rates = lp.rates.clone();
    rates.sort_by_key(|x| x.0);
    let mut extras = lp.extras.clone();
    extras.sort_by_key(|x| x.0);

    let term = lp.term.max(1);
    let mut skip = vec![false; term + 2];
    for &s in &lp.skips {
        if s >= 1 && s <= term {
            skip[s] = true;
        }
    }
    let stop = lp.stop.filter(|&s| s >= 1 && s <= term);

    let start = lp.start;
    let fee = Big::from_i128(lp.fee);
    let eq_q = Big::from_i128(lp.amount).round_div(term as u64);

    let mut balance = Big::from_i128(lp.amount);
    let mut extra_total = Big::zero();
    let mut ex_idx: usize = 0;

    // Extras on the start date act before any interest is counted.
    while ex_idx < extras.len() && extras[ex_idx].0 <= start {
        take_extra(&mut balance, &mut extra_total, extras[ex_idx].1);
        ex_idx += 1;
    }

    let mut total_interest = Big::zero();
    let mut total_paid = Big::zero();
    let mut last_due: Option<i64> = None;
    let mut prev = start;
    let mut stopped = false;

    for i in 1..=term {
        let d2 = due_date(lp, i);

        // Breakpoints inside the period [prev, d2): rate changes and extras.
        // Extras dated d2 are taken after this period's payment.
        let mut bps: Vec<i64> = Vec::new();
        let lo = rates.partition_point(|x| x.0 <= prev);
        let hi = rates.partition_point(|x| x.0 < d2);
        for x in &rates[lo..hi] {
            bps.push(x.0);
        }
        let mut j = ex_idx;
        while j < extras.len() && extras[j].0 < d2 {
            bps.push(extras[j].0);
            j += 1;
        }
        bps.sort();
        bps.dedup();

        // Exact sum over segments, rounded once at the end.
        let mut numer = Big::zero();
        let mut cur = prev;
        for &t in &bps {
            let r = rate_at(&rates, lp.rate, cur);
            let piece = Big::from_i128(r * seg_num(lp.basis, cur, t));
            numer = numer.add(&balance.mul(&piece));
            cur = t;
            while ex_idx < extras.len() && extras[ex_idx].0 <= t {
                take_extra(&mut balance, &mut extra_total, extras[ex_idx].1);
                ex_idx += 1;
            }
        }
        let r = rate_at(&rates, lp.rate, cur);
        let piece = Big::from_i128(r * seg_num(lp.basis, cur, d2));
        numer = numer.add(&balance.mul(&piece));
        let interest = numer.round_div(divisor);

        // Plan ends when nothing is owed and no interest is due.
        if balance.is_zero() && interest.is_zero() {
            break;
        }
        total_interest = total_interest.add(&interest);
        let is_last = i == term;

        if !is_last && skip[i] {
            balance = balance.add(&interest);
            out.push_str(&format!(
                "{} {} {} SKIPPED {}\n",
                i,
                fmt_date(d2),
                interest.cents_str(),
                balance.cents_str()
            ));
        } else {
            let is_stop = stop == Some(i);
            let mut principal = if is_last || is_stop {
                balance.clone()
            } else {
                match lp.method {
                    Method::Level(p) => {
                        let pr = Big::from_i128(p).sub(&interest);
                        if pr.cmp_big(&balance) == Ordering::Greater {
                            balance.clone()
                        } else {
                            pr
                        }
                    }
                    Method::Equal => {
                        if eq_q.cmp_big(&balance) == Ordering::Greater {
                            balance.clone()
                        } else {
                            eq_q.clone()
                        }
                    }
                    Method::Bullet => Big::zero(),
                }
            };

            let mut total = interest.add(&principal).add(&fee);

            if let Some(m) = lp.roundup {
                if !is_last {
                    let d = roundup_diff(&total, m as u64);
                    let room_full = balance.sub(&principal);
                    let room = if room_full.is_pos() {
                        room_full
                    } else {
                        Big::zero()
                    };
                    let extra_p = if d.cmp_big(&room) == Ordering::Greater {
                        room
                    } else {
                        d
                    };
                    principal = principal.add(&extra_p);
                    total = total.add(&extra_p);
                }
            }

            balance = balance.sub(&principal);
            total_paid = total_paid.add(&total);
            out.push_str(&format!(
                "{} {} {} {} {} {} {}\n",
                i,
                fmt_date(d2),
                interest.cents_str(),
                principal.cents_str(),
                fee.cents_str(),
                total.cents_str(),
                balance.cents_str()
            ));
            if is_stop {
                stopped = true;
            }
        }

        last_due = Some(d2);

        // Extras dated on this due date are taken after its payment.
        while ex_idx < extras.len() && extras[ex_idx].0 <= d2 {
            take_extra(&mut balance, &mut extra_total, extras[ex_idx].1);
            ex_idx += 1;
        }

        prev = d2;
        if stopped {
            break;
        }
    }

    let days = match last_due {
        Some(d) => d - start,
        None => 0,
    };
    let total_out = total_paid.add(&extra_total);
    out.push_str(&format!(
        "TOTAL {} {} {}\n",
        total_interest.cents_str(),
        total_out.cents_str(),
        days
    ));
}

// ===========================================================================
// Input / main
// ===========================================================================

fn main() {
    let mut input = String::new();
    io::stdin()
        .read_to_string(&mut input)
        .expect("failed to read stdin");
    let lines: Vec<&str> = input.lines().collect();

    let mut out = String::new();
    let mut i = 0usize;
    while i < lines.len() {
        let toks: Vec<&str> = lines[i].split_whitespace().collect();
        i += 1;
        if toks.is_empty() || toks[0] != "LOAN" || toks.len() < 6 {
            continue;
        }
        let mut lp = parse_header(&toks);
        while i < lines.len() {
            let t: Vec<&str> = lines[i].split_whitespace().collect();
            i += 1;
            if t.is_empty() {
                continue;
            }
            if t[0] == "END" {
                break;
            }
            apply_option(&mut lp, &t);
        }
        run_block(&lp, &mut out);
    }

    io::stdout()
        .write_all(out.as_bytes())
        .expect("failed to write stdout");
}
