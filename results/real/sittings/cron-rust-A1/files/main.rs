use std::io::{self, Read, Write};

#[derive(Clone, Copy, PartialEq, Eq)]
enum Kind {
    Sec,
    Min,
    Hour,
    Dom,
    Mon,
    Dow,
    Year,
}

const MON_NAMES: [&str; 12] = [
    "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC",
];
const DOW_NAMES: [&str; 7] = ["SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"];

struct Spec {
    sec: u64,
    min: u64,
    hour: u32,
    month: u32,
    dom_num: u64,
    dom_l: bool,
    dom_lminus: u64,
    dom_nw: u64,
    dom_lw: bool,
    dow_num: u32,
    dow_nth: Vec<(u32, u32)>,
    dow_last: u32,
    year: Vec<bool>,
    use_and: bool,
}

enum Expr {
    Cron(Spec),
    Every(i64),
}

#[derive(Default)]
struct Parsed {
    vals: Vec<u32>,
    dom_l: bool,
    dom_lminus: Vec<u32>,
    dom_nw: Vec<u32>,
    dom_lw: bool,
    dow_nth: Vec<(u32, u32)>,
    dow_last: Vec<u32>,
}

// ---------- calendar helpers (days since 1970-01-01, proleptic Gregorian) ----------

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

// 0 = Sunday .. 6 = Saturday
fn weekday(day: i64) -> u32 {
    (day + 4).rem_euclid(7) as u32
}

// 1900-01-01 00:00:00
fn start_s() -> i64 {
    days_from_civil(1900, 1, 1) * 86400
}

// first second after 2199-12-31 23:59:59
fn end_excl() -> i64 {
    days_from_civil(2200, 1, 1) * 86400
}

// 2199-12-31 23:59:59
fn end_s() -> i64 {
    end_excl() - 1
}

// ---------- parsing ----------

fn parse_num(s: &str) -> Option<u64> {
    if s.is_empty() || !s.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    let mut v: u64 = 0;
    for b in s.bytes() {
        v = (v * 10 + (b - b'0') as u64).min(1_000_000_000_000);
    }
    Some(v)
}

fn bounds(k: Kind) -> (u32, u32) {
    match k {
        Kind::Sec | Kind::Min => (0, 59),
        Kind::Hour => (0, 23),
        Kind::Dom => (1, 31),
        Kind::Mon => (1, 12),
        Kind::Dow => (0, 7),
        Kind::Year => (1900, 2199),
    }
}

fn star_bounds(k: Kind) -> (u32, u32) {
    if k == Kind::Dow {
        (0, 6)
    } else {
        bounds(k)
    }
}

fn cyclic(k: Kind) -> bool {
    matches!(k, Kind::Sec | Kind::Min | Kind::Hour | Kind::Mon | Kind::Dow)
}

fn parse_value(s: &str, k: Kind) -> Option<u32> {
    if let Some(v) = parse_num(s) {
        let (lo, hi) = bounds(k);
        return if v >= lo as u64 && v <= hi as u64 {
            Some(v as u32)
        } else {
            None
        };
    }
    match k {
        Kind::Mon => MON_NAMES.iter().position(|&n| n == s).map(|i| i as u32 + 1),
        Kind::Dow => DOW_NAMES.iter().position(|&n| n == s).map(|i| i as u32),
        _ => None,
    }
}

fn parse_item(item: &str, k: Kind, out: &mut Parsed) -> Option<()> {
    if item.is_empty() {
        return None;
    }
    if k == Kind::Dom {
        if item == "L" {
            out.dom_l = true;
            return Some(());
        }
        if item == "LW" {
            out.dom_lw = true;
            return Some(());
        }
        if let Some(rest) = item.strip_prefix("L-") {
            let n = parse_num(rest)?;
            if !(1..=30).contains(&n) {
                return None;
            }
            out.dom_lminus.push(n as u32);
            return Some(());
        }
        if let Some(rest) = item.strip_suffix('W') {
            let n = parse_num(rest)?;
            if !(1..=31).contains(&n) {
                return None;
            }
            out.dom_nw.push(n as u32);
            return Some(());
        }
    }
    if k == Kind::Dow {
        if let Some(pos) = item.find('#') {
            let d = parse_value(&item[..pos], Kind::Dow)? % 7;
            let n = parse_num(&item[pos + 1..])?;
            if !(1..=5).contains(&n) {
                return None;
            }
            out.dow_nth.push((d, n as u32));
            return Some(());
        }
        if let Some(rest) = item.strip_suffix('L') {
            if !rest.is_empty() {
                let d = parse_value(rest, Kind::Dow)? % 7;
                out.dow_last.push(d);
                return Some(());
            }
        }
    }

    // generic: base[/step]
    let mut parts = item.split('/');
    let base = parts.next()?;
    let step_str = parts.next();
    if parts.next().is_some() {
        return None;
    }
    let step: usize = match step_str {
        None => 1,
        Some(s) => {
            let v = parse_num(s)?;
            if !(1..=9999).contains(&v) {
                return None;
            }
            v as usize
        }
    };
    let (lo, hi) = bounds(k);
    let mut seq: Vec<u32> = Vec::new();
    if base == "*" {
        let (a, b) = star_bounds(k);
        seq.extend(a..=b);
    } else if let Some(pos) = base.find('-') {
        let mut a = parse_value(&base[..pos], k)?;
        let b = parse_value(&base[pos + 1..], k)?;
        if k == Kind::Dow && a == 7 {
            a = 0;
        }
        if a <= b {
            seq.extend(a..=b);
        } else {
            if !cyclic(k) {
                return None;
            }
            let (clo, chi) = if k == Kind::Dow { (0, 7) } else { (lo, hi) };
            seq.extend(a..=chi);
            seq.extend(clo..=b);
        }
    } else {
        let a = parse_value(base, k)?;
        if step_str.is_some() {
            let chi = if k == Kind::Dow { 7 } else { hi };
            seq.extend(a..=chi);
        } else {
            seq.push(a);
        }
    }
    for v in seq.into_iter().step_by(step) {
        out.vals.push(v);
    }
    Some(())
}

fn parse_list(field: &str, k: Kind, out: &mut Parsed) -> Option<()> {
    for item in field.split(',') {
        parse_item(item, k, out)?;
    }
    Some(())
}

fn plain_vals(field: &str, k: Kind) -> Option<Vec<u32>> {
    let mut p = Parsed::default();
    parse_list(field, k, &mut p)?;
    Some(p.vals)
}

fn build_spec(f: &[&str]) -> Option<Spec> {
    if f.len() != 6 && f.len() != 7 {
        return None;
    }
    let mut sp = Spec {
        sec: 0,
        min: 0,
        hour: 0,
        month: 0,
        dom_num: 0,
        dom_l: false,
        dom_lminus: 0,
        dom_nw: 0,
        dom_lw: false,
        dow_num: 0,
        dow_nth: Vec::new(),
        dow_last: 0,
        year: vec![f.len() == 6; 300],
        use_and: false,
    };
    for v in plain_vals(f[0], Kind::Sec)? {
        sp.sec |= 1u64 << v;
    }
    for v in plain_vals(f[1], Kind::Min)? {
        sp.min |= 1u64 << v;
    }
    for v in plain_vals(f[2], Kind::Hour)? {
        sp.hour |= 1u32 << v;
    }
    let dom_s = f[3];
    let dow_s = f[5];
    let dom_q = dom_s == "?";
    let dow_q = dow_s == "?";
    if dom_q && dow_q {
        return None;
    }
    let dom_star = dom_q || dom_s.starts_with('*');
    let dow_star = dow_q || dow_s.starts_with('*');
    sp.use_and = dom_star || dow_star;

    if dom_q {
        sp.dom_num = 0xFFFF_FFFE;
    } else {
        let mut p = Parsed::default();
        parse_list(dom_s, Kind::Dom, &mut p)?;
        for v in p.vals {
            sp.dom_num |= 1u64 << v;
        }
        for n in p.dom_lminus {
            sp.dom_lminus |= 1u64 << n;
        }
        for n in p.dom_nw {
            sp.dom_nw |= 1u64 << n;
        }
        sp.dom_l = p.dom_l;
        sp.dom_lw = p.dom_lw;
    }

    for v in plain_vals(f[4], Kind::Mon)? {
        sp.month |= 1u32 << v;
    }

    if dow_q {
        sp.dow_num = 0x7F;
    } else {
        let mut p = Parsed::default();
        parse_list(dow_s, Kind::Dow, &mut p)?;
        for v in p.vals {
            sp.dow_num |= 1u32 << (v % 7);
        }
        sp.dow_nth = p.dow_nth;
        for w in p.dow_last {
            sp.dow_last |= 1u32 << w;
        }
    }

    if f.len() == 7 {
        for v in plain_vals(f[6], Kind::Year)? {
            sp.year[(v - 1900) as usize] = true;
        }
    }
    Some(sp)
}

fn parse_expr(toks: &[&str]) -> Option<Expr> {
    if toks.is_empty() {
        return None;
    }
    let first = toks[0].to_ascii_uppercase();
    if first.starts_with('@') {
        if first == "@EVERY" {
            if toks.len() != 2 {
                return None;
            }
            let s = toks[1].to_ascii_uppercase();
            let (num, mult): (&str, i64) = if let Some(x) = s.strip_suffix('S') {
                (x, 1)
            } else if let Some(x) = s.strip_suffix('M') {
                (x, 60)
            } else if let Some(x) = s.strip_suffix('H') {
                (x, 3600)
            } else {
                return None;
            };
            let n = parse_num(num)?;
            if !(1..=1_000_000_000).contains(&n) {
                return None;
            }
            return Some(Expr::Every(n as i64 * mult));
        }
        if toks.len() != 1 {
            return None;
        }
        let fields: [&str; 6] = match first.as_str() {
            "@YEARLY" => ["0", "0", "0", "1", "1", "*"],
            "@MONTHLY" => ["0", "0", "0", "1", "*", "*"],
            "@WEEKLY" => ["0", "0", "0", "*", "*", "0"],
            "@DAILY" => ["0", "0", "0", "*", "*", "*"],
            "@HOURLY" => ["0", "0", "*", "*", "*", "*"],
            _ => return None,
        };
        return build_spec(&fields).map(Expr::Cron);
    }
    let up: Vec<String> = toks.iter().map(|t| t.to_ascii_uppercase()).collect();
    let refs: Vec<&str> = up.iter().map(|s| s.as_str()).collect();
    build_spec(&refs).map(Expr::Cron)
}

// date "YYYY-MM-DD", time "HH:MM:SS" -> seconds since 1970-01-01 (naive)
fn parse_dt(d: &str, t: &str) -> Option<i64> {
    let dp: Vec<&str> = d.split('-').collect();
    let tp: Vec<&str> = t.split(':').collect();
    if dp.len() != 3 || tp.len() != 3 {
        return None;
    }
    let y = parse_num(dp[0])? as i64;
    let m = parse_num(dp[1])? as i64;
    let dd = parse_num(dp[2])? as i64;
    let h = parse_num(tp[0])? as i64;
    let mi = parse_num(tp[1])? as i64;
    let s = parse_num(tp[2])? as i64;
    if !(1..=9999).contains(&y) || !(1..=12).contains(&m) {
        return None;
    }
    if dd < 1 || dd > days_in_month(y, m) {
        return None;
    }
    if h > 23 || mi > 59 || s > 59 {
        return None;
    }
    Some(days_from_civil(y, m, dd) * 86400 + h * 3600 + mi * 60 + s)
}

fn fmt_t(t: i64) -> String {
    let day = t.div_euclid(86400);
    let tod = t.rem_euclid(86400);
    let (y, m, d) = civil_from_days(day);
    format!(
        "{:04}-{:02}-{:02} {:02}:{:02}:{:02}",
        y,
        m,
        d,
        tod / 3600,
        (tod % 3600) / 60,
        tod % 60
    )
}

// ---------- matching ----------

// Bitmask of matching days of the month (bit d = day d), for year y and month m.
fn month_mask(sp: &Spec, y: i64, m: i64) -> u64 {
    if !(1900..=2199).contains(&y) {
        return 0;
    }
    if !sp.year[(y - 1900) as usize] {
        return 0;
    }
    if (sp.month >> (m as u32)) & 1 == 0 {
        return 0;
    }
    let dim = days_in_month(y, m);
    let first = days_from_civil(y, m, 1);

    // day-of-month part
    let full: u64 = ((1u64 << ((dim + 1) as u32)) - 1) & !1u64;
    let mut dom = sp.dom_num & full;
    if sp.dom_l {
        dom |= 1u64 << (dim as u32);
    }
    let mut bits = sp.dom_lminus;
    while bits != 0 {
        let n = bits.trailing_zeros() as i64;
        bits &= bits - 1;
        if dim > n {
            dom |= 1u64 << ((dim - n) as u32);
        }
    }
    let mut bits = sp.dom_nw;
    while bits != 0 {
        let n = bits.trailing_zeros() as i64;
        bits &= bits - 1;
        if n <= dim {
            let t = match weekday(first + n - 1) {
                6 => {
                    if n > 1 {
                        n - 1
                    } else {
                        3
                    }
                }
                0 => {
                    if n < dim {
                        n + 1
                    } else {
                        n - 2
                    }
                }
                _ => n,
            };
            dom |= 1u64 << (t as u32);
        }
    }
    if sp.dom_lw {
        let t = match weekday(first + dim - 1) {
            6 => dim - 1,
            0 => dim - 2,
            _ => dim,
        };
        dom |= 1u64 << (t as u32);
    }

    // day-of-week part
    let mut dow: u64 = 0;
    let mut w = weekday(first);
    for dd in 1..=dim {
        if (sp.dow_num >> w) & 1 == 1 {
            dow |= 1u64 << (dd as u32);
        }
        for &(dw, n) in &sp.dow_nth {
            if dw == w && (dd - 1) / 7 + 1 == n as i64 {
                dow |= 1u64 << (dd as u32);
            }
        }
        if (sp.dow_last >> w) & 1 == 1 && dd + 7 > dim {
            dow |= 1u64 << (dd as u32);
        }
        w = if w == 6 { 0 } else { w + 1 };
    }

    if sp.use_and {
        dom & dow
    } else {
        dom | dow
    }
}

// smallest time-of-day >= x that matches (x in 0..86400)
fn next_tod(sp: &Spec, x: i64) -> Option<i64> {
    let h0 = x / 3600;
    let m0 = (x % 3600) / 60;
    let s0 = x % 60;
    for h in h0..24 {
        if (sp.hour >> (h as u32)) & 1 == 0 {
            continue;
        }
        let ms = if h == h0 { m0 } else { 0 };
        for mi in ms..60 {
            if (sp.min >> (mi as u32)) & 1 == 0 {
                continue;
            }
            let ss = if h == h0 && mi == m0 { s0 } else { 0 };
            let cand = sp.sec & (u64::MAX << (ss as u32));
            if cand != 0 {
                return Some(h * 3600 + mi * 60 + cand.trailing_zeros() as i64);
            }
        }
    }
    None
}

// largest time-of-day <= x that matches (x in 0..86400)
fn prev_tod(sp: &Spec, x: i64) -> Option<i64> {
    let h0 = x / 3600;
    let m0 = (x % 3600) / 60;
    let s0 = x % 60;
    for h in (0..=h0).rev() {
        if (sp.hour >> (h as u32)) & 1 == 0 {
            continue;
        }
        let mx = if h == h0 { m0 } else { 59 };
        for mi in (0..=mx).rev() {
            if (sp.min >> (mi as u32)) & 1 == 0 {
                continue;
            }
            let sx = if h == h0 && mi == m0 { s0 } else { 59 };
            let cand = sp.sec & ((1u64 << ((sx as u32) + 1)) - 1);
            if cand != 0 {
                return Some(h * 3600 + mi * 60 + (63 - cand.leading_zeros()) as i64);
            }
        }
    }
    None
}

// smallest matching time t with t0 <= t <= END
fn next_from(sp: &Spec, t0: i64) -> Option<i64> {
    let t0 = t0.max(start_s());
    if t0 > end_s() {
        return None;
    }
    let day0 = t0.div_euclid(86400);
    let tod0 = t0.rem_euclid(86400);
    let (y0, m0, _) = civil_from_days(day0);
    let mut k = y0 * 12 + m0 - 1;
    let kmax = 2199 * 12 + 11;
    while k <= kmax {
        let y = k.div_euclid(12);
        let m = k.rem_euclid(12) + 1;
        let mut bits = month_mask(sp, y, m);
        if bits != 0 {
            let first = days_from_civil(y, m, 1);
            while bits != 0 {
                let dd = bits.trailing_zeros() as i64;
                bits &= bits - 1;
                let di = first + dd - 1;
                if di < day0 {
                    continue;
                }
                let st = if di == day0 { tod0 } else { 0 };
                if let Some(tod) = next_tod(sp, st) {
                    return Some(di * 86400 + tod);
                }
            }
        }
        k += 1;
    }
    None
}

// largest matching time t with START <= t <= x
fn prev_from(sp: &Spec, x: i64) -> Option<i64> {
    let x = x.min(end_s());
    if x < start_s() {
        return None;
    }
    let day0 = x.div_euclid(86400);
    let tod0 = x.rem_euclid(86400);
    let (y0, m0, _) = civil_from_days(day0);
    let mut k = y0 * 12 + m0 - 1;
    let kmin = 1900 * 12;
    while k >= kmin {
        let y = k.div_euclid(12);
        let m = k.rem_euclid(12) + 1;
        let mut bits = month_mask(sp, y, m);
        if bits != 0 {
            let first = days_from_civil(y, m, 1);
            while bits != 0 {
                let dd = 63 - bits.leading_zeros() as i64;
                bits &= !(1u64 << (dd as u32));
                let di = first + dd - 1;
                if di > day0 {
                    continue;
                }
                let lim = if di == day0 { tod0 } else { 86399 };
                if let Some(tod) = prev_tod(sp, lim) {
                    return Some(di * 86400 + tod);
                }
            }
        }
        k -= 1;
    }
    None
}

// number of matching seconds in the time-of-day window [lo, hi)
fn range_bits(l: u32, h: u32) -> u64 {
    if l >= h {
        0
    } else {
        ((1u64 << h) - 1) & !((1u64 << l) - 1)
    }
}

fn count_tod(sp: &Spec, lo: i64, hi: i64) -> u64 {
    let mut total = 0u64;
    for h in 0..24i64 {
        if (sp.hour >> (h as u32)) & 1 == 0 {
            continue;
        }
        for mi in 0..60i64 {
            if (sp.min >> (mi as u32)) & 1 == 0 {
                continue;
            }
            let base = h * 3600 + mi * 60;
            let sl = (lo - base).max(0);
            let sh = (hi - base).min(60);
            if sl < sh {
                let mask = range_bits(sl as u32, sh as u32);
                total += (sp.sec & mask).count_ones() as u64;
            }
        }
    }
    total
}

// matches with a <= t < b (a, b already clamped, a < b)
fn count_spec(sp: &Spec, a: i64, b: i64) -> u64 {
    let c = (sp.sec.count_ones() as u64) * (sp.min.count_ones() as u64) * (sp.hour.count_ones() as u64);
    let (ya, ma, _) = civil_from_days(a.div_euclid(86400));
    let (yb, mb, _) = civil_from_days((b - 1).div_euclid(86400));
    let k0 = ya * 12 + ma - 1;
    let k1 = yb * 12 + mb - 1;
    let mut total = 0u64;
    for k in k0..=k1 {
        let y = k.div_euclid(12);
        let m = k.rem_euclid(12) + 1;
        let mut bits = month_mask(sp, y, m);
        if bits == 0 {
            continue;
        }
        let dim = days_in_month(y, m);
        let first = days_from_civil(y, m, 1);
        let ms = first * 86400;
        let me = (first + dim) * 86400;
        if ms >= a && me <= b {
            total += bits.count_ones() as u64 * c;
        } else {
            while bits != 0 {
                let dd = bits.trailing_zeros() as i64;
                bits &= bits - 1;
                let s = (first + dd - 1) * 86400;
                let e = s + 86400;
                let lo = a.max(s) - s;
                let hi = b.min(e) - s;
                if lo < hi {
                    if lo == 0 && hi == 86400 {
                        total += c;
                    } else {
                        total += count_tod(sp, lo, hi);
                    }
                }
            }
        }
    }
    total
}

fn count_every(p: i64, a: i64, b: i64) -> u64 {
    let a = a.max(start_s());
    let b = b.min(end_excl());
    if a >= b {
        return 0;
    }
    ((b - 1).div_euclid(p) - (a - 1).div_euclid(p)) as u64
}

// ---------- commands ----------

fn run_next(toks: &[&str], out: &mut String) -> Option<()> {
    if toks.len() < 5 {
        return None;
    }
    let n = parse_num(toks[1])?;
    if !(1..=50).contains(&n) {
        return None;
    }
    let from = parse_dt(toks[2], toks[3])?;
    let expr = parse_expr(&toks[4..])?;
    let mut lines: Vec<String> = Vec::new();
    match expr {
        Expr::Cron(spec) => {
            let mut cur = from;
            while (lines.len() as u64) < n {
                match next_from(&spec, cur) {
                    Some(t) => {
                        lines.push(fmt_t(t));
                        cur = t + 1;
                    }
                    None => break,
                }
            }
        }
        Expr::Every(p) => {
            let cur = from.max(start_s());
            let mut t = -((-cur).div_euclid(p)) * p;
            while (lines.len() as u64) < n && t <= end_s() {
                lines.push(fmt_t(t));
                t += p;
            }
        }
    }
    let found = lines.len() as u64;
    for l in &lines {
        out.push_str(l);
        out.push('\n');
    }
    if found < n {
        out.push_str("END\n");
    }
    Some(())
}

fn run_count(toks: &[&str], out: &mut String) -> Option<()> {
    if toks.len() < 6 {
        return None;
    }
    let from = parse_dt(toks[1], toks[2])?;
    let to = parse_dt(toks[3], toks[4])?;
    let expr = parse_expr(&toks[5..])?;
    let a = from.max(start_s());
    let b = to.min(end_excl());
    let cnt: u64 = if a >= b {
        0
    } else {
        match expr {
            Expr::Cron(spec) => count_spec(&spec, a, b),
            Expr::Every(p) => count_every(p, a, b),
        }
    };
    out.push_str(&cnt.to_string());
    out.push('\n');
    Some(())
}

fn run_last(toks: &[&str], out: &mut String) -> Option<()> {
    if toks.len() < 4 {
        return None;
    }
    let before = parse_dt(toks[1], toks[2])?;
    let expr = parse_expr(&toks[3..])?;
    let res: Option<i64> = match expr {
        Expr::Cron(spec) => prev_from(&spec, before - 1),
        Expr::Every(p) => {
            let x = (before - 1).min(end_s());
            if x < start_s() {
                None
            } else {
                let t = x.div_euclid(p) * p;
                if t < start_s() {
                    None
                } else {
                    Some(t)
                }
            }
        }
    };
    match res {
        Some(t) => out.push_str(&fmt_t(t)),
        None => out.push_str("NONE"),
    }
    out.push('\n');
    Some(())
}

fn main() {
    let mut input = String::new();
    let _ = io::stdin().read_to_string(&mut input);
    let mut out = String::new();
    for line in input.lines() {
        let toks: Vec<&str> = line.split_whitespace().collect();
        if toks.is_empty() {
            continue;
        }
        let res = match toks[0].to_ascii_uppercase().as_str() {
            "NEXT" => run_next(&toks, &mut out),
            "COUNT" => run_count(&toks, &mut out),
            "LAST" => run_last(&toks, &mut out),
            _ => None,
        };
        if res.is_none() {
            out.push_str("BAD\n");
        }
    }
    let stdout = io::stdout();
    let mut lock = stdout.lock();
    let _ = lock.write_all(out.as_bytes());
    let _ = lock.flush();
}
