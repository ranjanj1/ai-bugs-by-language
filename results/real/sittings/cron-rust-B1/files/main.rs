use std::io::{self, Read, Write};

// Calendar range: 1900-01-01 00:00:00 ..= 2199-12-31 23:59:59 (naive, epoch-based seconds).
const DAY_SECS: i64 = 86_400;
const NDAYS: i64 = 109_573; // days from 1900-01-01 to 2199-12-31 inclusive
const NS: i64 = NDAYS * DAY_SECS; // seconds in the calendar range
const MIN_T: i64 = -2_208_988_800; // 1900-01-01 00:00:00
const MAX_T: i64 = MIN_T + NS - 1; // 2199-12-31 23:59:59

const ALL_DOM: u64 = ((1u64 << 32) - 1) & !1u64; // bits 1..=31
const MONTHS: [&str; 12] = [
    "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec",
];
const DAY_NAMES: [&str; 7] = ["sun", "mon", "tue", "wed", "thu", "fri", "sat"];

// ---------------------------------------------------------------- calendar

fn days_from_civil(y: i64, m: i64, d: i64) -> i64 {
    let y = if m <= 2 { y - 1 } else { y };
    let era = y.div_euclid(400);
    let yoe = y - era * 400;
    let mp = (m + 9) % 12;
    let doy = (153 * mp + 2) / 5 + d - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era * 146097 + doe - 719468
}

fn civil_from_days(z: i64) -> (i64, i64, i64) {
    let z = z + 719468;
    let era = z.div_euclid(146097);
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
        2 => {
            if is_leap(y) {
                29
            } else {
                28
            }
        }
        4 | 6 | 9 | 11 => 30,
        _ => 31,
    }
}

#[derive(Clone, Copy)]
struct Day {
    y: u16,
    m: u8,
    d: u8,
    wd: u8, // 0 = Sunday .. 6 = Saturday
    ld: u8, // last day of month
}

fn build_cal() -> Vec<Day> {
    let mut wd = (days_from_civil(1900, 1, 1) + 4).rem_euclid(7) as u8;
    let (mut y, mut m, mut d) = (1900i64, 1i64, 1i64);
    let mut v = Vec::with_capacity(NDAYS as usize);
    for _ in 0..NDAYS {
        let ld = days_in_month(y, m);
        v.push(Day {
            y: y as u16,
            m: m as u8,
            d: d as u8,
            wd,
            ld: ld as u8,
        });
        d += 1;
        wd = (wd + 1) % 7;
        if d > ld {
            d = 1;
            m += 1;
            if m > 12 {
                m = 1;
                y += 1;
            }
        }
    }
    v
}

fn fmt_t(t: i64) -> String {
    let days = t.div_euclid(DAY_SECS);
    let sod = t.rem_euclid(DAY_SECS);
    let (y, m, d) = civil_from_days(days);
    format!(
        "{:04}-{:02}-{:02} {:02}:{:02}:{:02}",
        y,
        m,
        d,
        sod / 3600,
        sod / 60 % 60,
        sod % 60
    )
}

fn parse_dt(d: &str, t: &str) -> Option<i64> {
    let dp: Vec<&str> = d.split('-').collect();
    let tp: Vec<&str> = t.split(':').collect();
    if dp.len() != 3 || tp.len() != 3 {
        return None;
    }
    let y = parse_uint(dp[0])? as i64;
    let m = parse_uint(dp[1])? as i64;
    let dd = parse_uint(dp[2])? as i64;
    let h = parse_uint(tp[0])? as i64;
    let mi = parse_uint(tp[1])? as i64;
    let s = parse_uint(tp[2])? as i64;
    if y > 9999 || !(1..=12).contains(&m) || dd < 1 || dd > days_in_month(y, m) {
        return None;
    }
    if h > 23 || mi > 59 || s > 59 {
        return None;
    }
    Some(days_from_civil(y, m, dd) * DAY_SECS + h * 3600 + mi * 60 + s)
}

// ---------------------------------------------------------------- parsing

fn parse_uint(s: &str) -> Option<u64> {
    if s.is_empty() || !s.bytes().all(|c| c.is_ascii_digit()) {
        return None;
    }
    let t = s.trim_start_matches('0');
    if t.is_empty() {
        return Some(0);
    }
    if t.len() > 18 {
        return None;
    }
    t.parse().ok()
}

#[derive(Clone, Copy, PartialEq)]
enum Kind {
    Sec,
    Min,
    Hour,
    Dom,
    Month,
    Dow,
    Year,
}

impl Kind {
    fn bounds(self) -> (u32, u32) {
        match self {
            Kind::Sec | Kind::Min => (0, 59),
            Kind::Hour => (0, 23),
            Kind::Dom => (1, 31),
            Kind::Month => (1, 12),
            Kind::Dow => (0, 7),
            Kind::Year => (1900, 2199),
        }
    }
    fn wrap(self) -> bool {
        matches!(
            self,
            Kind::Sec | Kind::Min | Kind::Hour | Kind::Month | Kind::Dow
        )
    }
}

fn parse_val(s: &str, kind: Kind) -> Option<u32> {
    if kind == Kind::Month {
        if let Some(i) = MONTHS.iter().position(|&n| n == s) {
            return Some(i as u32 + 1);
        }
    }
    if kind == Kind::Dow {
        if let Some(i) = DAY_NAMES.iter().position(|&n| n == s) {
            return Some(i as u32);
        }
    }
    let v = parse_uint(s)?;
    let (lo, hi) = kind.bounds();
    if v >= lo as u64 && v <= hi as u64 {
        Some(v as u32)
    } else {
        None
    }
}

// The values of a range a-b in order (wrapping round the end where allowed).
fn range_seq(a: u32, b: u32, kind: Kind) -> Option<Vec<u32>> {
    if a <= b {
        Some((a..=b).collect())
    } else if kind.wrap() {
        let (lo, hi) = kind.bounds();
        Some((a..=hi).chain(lo..=b).collect())
    } else {
        None
    }
}

// One item of a list: `*`, `v`, `a-b`, each optionally with `/k`.
fn parse_item(item: &str, kind: Kind) -> Option<Vec<u32>> {
    let (base, step) = match item.split_once('/') {
        Some((b, s)) => {
            let k = parse_uint(s)?;
            if !(1..=9999).contains(&k) {
                return None;
            }
            (b, Some(k as usize))
        }
        None => (item, None),
    };
    let seq = if base == "*" {
        let lo = kind.bounds().0;
        let hi = if kind == Kind::Dow {
            6
        } else {
            kind.bounds().1
        };
        range_seq(lo, hi, kind)?
    } else if let Some((a, b)) = base.split_once('-') {
        let mut a = parse_val(a, kind)?;
        let b = parse_val(b, kind)?;
        if kind == Kind::Dow && a == 7 {
            a = 0;
        }
        range_seq(a, b, kind)?
    } else {
        let a = parse_val(base, kind)?;
        if step.is_none() {
            return Some(vec![a]);
        }
        if kind == Kind::Dow && a == 7 {
            vec![7]
        } else {
            range_seq(a, kind.bounds().1, kind)?
        }
    };
    Some(match step {
        Some(k) => seq.into_iter().step_by(k).collect(),
        None => seq,
    })
}

fn parse_list(text: &str, kind: Kind) -> Option<Vec<u32>> {
    let mut out = Vec::new();
    for item in text.split(',') {
        out.extend(parse_item(item, kind)?);
    }
    Some(out)
}

fn bits_of(vals: &[u32]) -> u64 {
    let mut b = 0u64;
    for &v in vals {
        b |= 1u64 << v;
    }
    b
}

#[derive(Clone, Copy)]
enum DomSpecial {
    Last,
    LastMinus(u8),
    NearestW(u8),
    LastW,
}

fn parse_dom(text: &str) -> Option<(u64, Vec<DomSpecial>)> {
    let mut bits = 0u64;
    let mut sp = Vec::new();
    for item in text.split(',') {
        if item == "l" {
            sp.push(DomSpecial::Last);
        } else if item == "lw" {
            sp.push(DomSpecial::LastW);
        } else if let Some(rest) = item.strip_prefix("l-") {
            let n = parse_uint(rest)?;
            if !(1..=30).contains(&n) {
                return None;
            }
            sp.push(DomSpecial::LastMinus(n as u8));
        } else if let Some(num) = item.strip_suffix('w') {
            let n = parse_uint(num)?;
            if !(1..=31).contains(&n) {
                return None;
            }
            sp.push(DomSpecial::NearestW(n as u8));
        } else {
            for v in parse_item(item, Kind::Dom)? {
                bits |= 1u64 << v;
            }
        }
    }
    Some((bits, sp))
}

// Returns (weekday bitmask 0..6, (weekday, n) for d#n, bitmask of weekdays for dL).
fn parse_dow(text: &str) -> Option<(u64, Vec<(u8, u8)>, u8)> {
    let mut bits = 0u64;
    let mut nth = Vec::new();
    let mut last = 0u8;
    for item in text.split(',') {
        if let Some((l, r)) = item.split_once('#') {
            let d = (parse_val(l, Kind::Dow)? % 7) as u8;
            let n = parse_uint(r)?;
            if !(1..=5).contains(&n) {
                return None;
            }
            nth.push((d, n as u8));
        } else if let Some(l) = item.strip_suffix('l') {
            let d = (parse_val(l, Kind::Dow)? % 7) as u8;
            last |= 1u8 << d;
        } else {
            for v in parse_item(item, Kind::Dow)? {
                bits |= 1u64 << (v % 7);
            }
        }
    }
    Some((bits, nth, last))
}

struct Cron {
    sec: u64,
    min: u64,
    hour: u64,
    dom: u64,
    dom_sp: Vec<DomSpecial>,
    month: u64,
    dow: u64,
    dow_nth: Vec<(u8, u8)>,
    dow_last: u8,
    year: Vec<bool>,
    or_mode: bool,
}

enum Sched {
    Cron(Cron),
    Every(i64),
}

fn parse_cron(f: &[&str]) -> Option<Cron> {
    let dom_q = f[3] == "?";
    let dow_q = f[5] == "?";
    if dom_q && dow_q {
        return None;
    }
    let sec = bits_of(&parse_list(f[0], Kind::Sec)?);
    let min = bits_of(&parse_list(f[1], Kind::Min)?);
    let hour = bits_of(&parse_list(f[2], Kind::Hour)?);
    let (dom, dom_sp) = if dom_q {
        (ALL_DOM, Vec::new())
    } else {
        parse_dom(f[3])?
    };
    let month = bits_of(&parse_list(f[4], Kind::Month)?);
    let (dow, dow_nth, dow_last) = if dow_q {
        (0x7Fu64, Vec::new(), 0u8)
    } else {
        parse_dow(f[5])?
    };
    let mut year = vec![f.len() != 7; 300];
    if f.len() == 7 {
        for v in parse_list(f[6], Kind::Year)? {
            year[(v - 1900) as usize] = true;
        }
    }
    let dom_star = dom_q || f[3].starts_with('*');
    let dow_star = dow_q || f[5].starts_with('*');
    Some(Cron {
        sec,
        min,
        hour,
        dom,
        dom_sp,
        month,
        dow,
        dow_nth,
        dow_last,
        year,
        or_mode: !dom_star && !dow_star,
    })
}

fn parse_sched(expr: &str) -> Option<Sched> {
    let lower = expr.to_ascii_lowercase();
    let f: Vec<&str> = lower.split_whitespace().collect();
    if f.is_empty() {
        return None;
    }
    if f[0].starts_with('@') {
        if f.len() == 1 {
            let fields: [&str; 6] = match f[0] {
                "@yearly" => ["0", "0", "0", "1", "1", "*"],
                "@monthly" => ["0", "0", "0", "1", "*", "*"],
                "@weekly" => ["0", "0", "0", "*", "*", "0"],
                "@daily" => ["0", "0", "0", "*", "*", "*"],
                "@hourly" => ["0", "0", "*", "*", "*", "*"],
                _ => return None,
            };
            return parse_cron(&fields).map(Sched::Cron);
        }
        if f.len() == 2 && f[0] == "@every" {
            let t = f[1];
            let unit = t.chars().last()?;
            let mult: i64 = match unit {
                's' => 1,
                'm' => 60,
                'h' => 3600,
                _ => return None,
            };
            let n = parse_uint(&t[..t.len() - 1])?;
            if !(1..=1_000_000_000).contains(&n) {
                return None;
            }
            return Some(Sched::Every(n as i64 * mult));
        }
        return None;
    }
    if f.len() != 6 && f.len() != 7 {
        return None;
    }
    parse_cron(&f).map(Sched::Cron)
}

// ---------------------------------------------------------------- matching

fn nearest_weekday(n: i32, ld: i32, wd1: i32) -> Option<i32> {
    if n > ld {
        return None;
    }
    let w = (wd1 + n - 1) % 7; // weekday of day n (0 = Sunday)
    Some(match w {
        6 => {
            if n > 1 {
                n - 1
            } else {
                n + 2
            }
        }
        0 => {
            if n < ld {
                n + 1
            } else {
                n - 2
            }
        }
        _ => n,
    })
}

fn special_match(s: DomSpecial, dy: &Day) -> bool {
    let d = dy.d as i32;
    let ld = dy.ld as i32;
    let wd1 = (dy.wd as i32 - (d - 1)).rem_euclid(7); // weekday of the 1st
    match s {
        DomSpecial::Last => d == ld,
        DomSpecial::LastMinus(n) => ld > n as i32 && d == ld - n as i32,
        DomSpecial::LastW => {
            let wl = (wd1 + ld - 1) % 7;
            let t = match wl {
                6 => ld - 1,
                0 => ld - 2,
                _ => ld,
            };
            d == t
        }
        DomSpecial::NearestW(n) => nearest_weekday(n as i32, ld, wd1) == Some(d),
    }
}

fn day_match(c: &Cron, dy: &Day) -> bool {
    if !c.year[dy.y as usize - 1900] {
        return false;
    }
    if (c.month >> dy.m as u32) & 1 == 0 {
        return false;
    }
    let dom_ok = (c.dom >> dy.d as u32) & 1 == 1 || c.dom_sp.iter().any(|&s| special_match(s, dy));
    let dow_ok = (c.dow >> dy.wd as u32) & 1 == 1
        || c.dow_nth
            .iter()
            .any(|&(w, n)| w == dy.wd && (dy.d - 1) / 7 + 1 == n)
        || ((c.dow_last >> dy.wd) & 1 == 1 && dy.d + 7 > dy.ld);
    if c.or_mode {
        dom_ok || dow_ok
    } else {
        dom_ok && dow_ok
    }
}

// Smallest time-of-day >= lo (seconds of day) that matches.
fn next_tod(c: &Cron, lo: i64) -> Option<i64> {
    let (lh, lm, ls) = (lo / 3600, lo / 60 % 60, lo % 60);
    for h in lh..24 {
        if (c.hour >> h as u32) & 1 == 0 {
            continue;
        }
        let m0 = if h == lh { lm } else { 0 };
        for m in m0..60 {
            if (c.min >> m as u32) & 1 == 0 {
                continue;
            }
            let s0 = if h == lh && m == lm { ls } else { 0 };
            let rest = c.sec >> s0 as u32;
            if rest != 0 {
                return Some(h * 3600 + m * 60 + s0 + rest.trailing_zeros() as i64);
            }
        }
    }
    None
}

// Largest time-of-day <= lim (seconds of day) that matches.
fn prev_tod(c: &Cron, lim: i64) -> Option<i64> {
    let (lh, lm, ls) = (lim / 3600, lim / 60 % 60, lim % 60);
    for h in (0..=lh).rev() {
        if (c.hour >> h as u32) & 1 == 0 {
            continue;
        }
        let mmax = if h == lh { lm } else { 59 };
        for m in (0..=mmax).rev() {
            if (c.min >> m as u32) & 1 == 0 {
                continue;
            }
            let smax = if h == lh && m == lm { ls } else { 59 };
            let mask = (1u64 << (smax as u32 + 1)) - 1;
            let rest = c.sec & mask;
            if rest != 0 {
                return Some(h * 3600 + m * 60 + (63 - rest.leading_zeros() as i64));
            }
        }
    }
    None
}

fn next_cron(c: &Cron, cal: &[Day], t: i64) -> Option<i64> {
    let off = (t - MIN_T).max(0);
    if off >= NS {
        return None;
    }
    let start = off / DAY_SECS;
    let first_lo = off % DAY_SECS;
    for i in start..NDAYS {
        let dy = &cal[i as usize];
        if day_match(c, dy) {
            let lo = if i == start { first_lo } else { 0 };
            if let Some(tod) = next_tod(c, lo) {
                return Some(MIN_T + i * DAY_SECS + tod);
            }
        }
    }
    None
}

fn last_cron(c: &Cron, cal: &[Day], before: i64) -> Option<i64> {
    let mut b = before - MIN_T;
    if b <= 0 {
        return None;
    }
    if b > NS {
        b = NS;
    }
    let last = b - 1;
    let i0 = last / DAY_SECS;
    let lim0 = last % DAY_SECS;
    for i in (0..=i0).rev() {
        let dy = &cal[i as usize];
        if day_match(c, dy) {
            let lim = if i == i0 { lim0 } else { DAY_SECS - 1 };
            if let Some(tod) = prev_tod(c, lim) {
                return Some(MIN_T + i * DAY_SECS + tod);
            }
        }
    }
    None
}

// Number of matching time-of-day values in [a, b) (0 <= a < b <= 86400).
fn count_tod(c: &Cron, a: i64, b: i64) -> u64 {
    let mut n = 0u64;
    for h in 0..24i64 {
        if (c.hour >> h as u32) & 1 == 0 {
            continue;
        }
        for m in 0..60i64 {
            if (c.min >> m as u32) & 1 == 0 {
                continue;
            }
            let base = h * 3600 + m * 60;
            if base + 60 <= a || base >= b {
                continue;
            }
            let lo = (a - base).max(0) as u32;
            let hi = (b - base).min(60) as u32;
            let mask = ((1u64 << hi) - 1) & !((1u64 << lo) - 1);
            n += (c.sec & mask).count_ones() as u64;
        }
    }
    n
}

fn count_cron(c: &Cron, cal: &[Day], from: i64, to: i64) -> u64 {
    let lo = (from - MIN_T).clamp(0, NS);
    let hi = (to - MIN_T).clamp(0, NS);
    if lo >= hi {
        return 0;
    }
    let full = c.hour.count_ones() as u64
        * c.min.count_ones() as u64
        * c.sec.count_ones() as u64;
    let i_lo = lo / DAY_SECS;
    let i_hi = (hi - 1) / DAY_SECS;
    let mut total = 0u64;
    for i in i_lo..=i_hi {
        let dy = &cal[i as usize];
        if !day_match(c, dy) {
            continue;
        }
        let ds = i * DAY_SECS;
        let a = lo.max(ds) - ds;
        let b = hi.min(ds + DAY_SECS) - ds;
        total += if a == 0 && b == DAY_SECS {
            full
        } else {
            count_tod(c, a, b)
        };
    }
    total
}

// ---------------------------------------------------------------- @every

fn next_every(step: i64, t: i64) -> Option<i64> {
    let start = t.max(MIN_T);
    let mut first = start.div_euclid(step) * step;
    if first < start {
        first += step;
    }
    if first > MAX_T {
        None
    } else {
        Some(first)
    }
}

fn last_every(step: i64, before: i64) -> Option<i64> {
    let b = before.min(MAX_T + 1);
    if b - 1 < MIN_T {
        return None;
    }
    let c = (b - 1).div_euclid(step) * step;
    if c < MIN_T {
        None
    } else {
        Some(c)
    }
}

fn count_every(step: i64, from: i64, to: i64) -> u64 {
    let lo = from.max(MIN_T);
    let hi = to.min(MAX_T + 1);
    if lo >= hi {
        return 0;
    }
    ((hi - 1).div_euclid(step) - (lo - 1).div_euclid(step)) as u64
}

// ---------------------------------------------------------------- commands

fn cmd_next(tk: &[&str], cal: &[Day]) -> Option<String> {
    if tk.len() < 5 {
        return None;
    }
    let n = parse_uint(tk[1])?;
    if !(1..=50).contains(&n) {
        return None;
    }
    let from = parse_dt(tk[2], tk[3])?;
    let sched = parse_sched(&tk[4..].join(" "))?;
    let mut out = String::new();
    let mut cnt = 0u64;
    let mut cur = from;
    while cnt < n {
        let r = match &sched {
            Sched::Cron(c) => next_cron(c, cal, cur),
            Sched::Every(st) => next_every(*st, cur),
        };
        match r {
            Some(t) => {
                out.push_str(&fmt_t(t));
                out.push('\n');
                cnt += 1;
                cur = t + 1;
            }
            None => break,
        }
    }
    if cnt < n {
        out.push_str("END\n");
    }
    Some(out)
}

fn cmd_count(tk: &[&str], cal: &[Day]) -> Option<String> {
    if tk.len() < 6 {
        return None;
    }
    let from = parse_dt(tk[1], tk[2])?;
    let to = parse_dt(tk[3], tk[4])?;
    let sched = parse_sched(&tk[5..].join(" "))?;
    let n = match &sched {
        Sched::Cron(c) => count_cron(c, cal, from, to),
        Sched::Every(st) => count_every(*st, from, to),
    };
    Some(format!("{}\n", n))
}

fn cmd_last(tk: &[&str], cal: &[Day]) -> Option<String> {
    if tk.len() < 4 {
        return None;
    }
    let before = parse_dt(tk[1], tk[2])?;
    let sched = parse_sched(&tk[3..].join(" "))?;
    let r = match &sched {
        Sched::Cron(c) => last_cron(c, cal, before),
        Sched::Every(st) => last_every(*st, before),
    };
    Some(match r {
        Some(t) => format!("{}\n", fmt_t(t)),
        None => "NONE\n".to_string(),
    })
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).unwrap();
    let cal = build_cal();
    let mut out = String::new();
    for line in input.lines() {
        let tk: Vec<&str> = line.split_whitespace().collect();
        if tk.is_empty() {
            continue;
        }
        let res = match tk[0].to_ascii_lowercase().as_str() {
            "next" => cmd_next(&tk, &cal),
            "count" => cmd_count(&tk, &cal),
            "last" => cmd_last(&tk, &cal),
            _ => None,
        };
        match res {
            Some(s) => out.push_str(&s),
            None => out.push_str("BAD\n"),
        }
    }
    io::stdout().write_all(out.as_bytes()).unwrap();
}
