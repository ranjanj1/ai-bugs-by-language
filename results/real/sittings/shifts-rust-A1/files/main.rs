use std::collections::{BTreeMap, HashMap, HashSet};
use std::io::Read;

const DAY: i64 = 1440;

#[derive(Default)]
struct Rates {
    base: Option<i64>,
    from: BTreeMap<i64, i64>,
}

struct Shift {
    person: usize,
    start: i64,
    end: i64,
    brk: i64,
    ranges: Vec<(i64, i64)>,
}

#[derive(Default)]
struct Stats {
    minutes: i64,
    regular: i64,
    night: i64,
    sunday: i64,
    holiday: i64,
    overtime: i64,
    numer: i128,
}

fn days_from_civil(y: i64, m: i64, d: i64) -> i64 {
    let y = if m <= 2 { y - 1 } else { y };
    let era = y.div_euclid(400);
    let yoe = y - era * 400;
    let mp = if m > 2 { m - 3 } else { m + 9 };
    let doy = (153 * mp + 2) / 5 + d - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era * 146097 + doe - 719468
}

fn parse_date(s: &str) -> Option<i64> {
    let mut it = s.split('-');
    let y: i64 = it.next()?.parse().ok()?;
    let m: i64 = it.next()?.parse().ok()?;
    let d: i64 = it.next()?.parse().ok()?;
    if it.next().is_some() {
        return None;
    }
    Some(days_from_civil(y, m, d))
}

fn parse_hm(s: &str) -> Option<i64> {
    let mut it = s.split(':');
    let h: i64 = it.next()?.parse().ok()?;
    let m: i64 = it.next()?.parse().ok()?;
    Some(h * 60 + m)
}

fn parse_range(s: &str) -> Option<(i64, i64)> {
    let mut it = s.split('-');
    let a = parse_hm(it.next()?)?;
    let b = parse_hm(it.next()?)?;
    Some((a, b))
}

// Amount with optional decimals -> cents.
fn parse_cents(s: &str) -> Option<i64> {
    let (whole, frac) = match s.find('.') {
        Some(p) => (&s[..p], &s[p + 1..]),
        None => (s, ""),
    };
    let w: i64 = if whole.is_empty() {
        0
    } else {
        whole.parse().ok()?
    };
    let mut f: String = frac.chars().take(2).collect();
    while f.len() < 2 {
        f.push('0');
    }
    let fv: i64 = f.parse().ok()?;
    Some(w * 100 + fv)
}

// Rate in cents for the given day (day number since 1970-01-01).
fn rate_at(r: Option<&Rates>, day: i64) -> i64 {
    match r {
        None => 0,
        Some(r) => match r.from.range(..=day).next_back() {
            Some((_, v)) => *v,
            None => r.base.unwrap_or(0),
        },
    }
}

// Supplement from the day: holiday 125, Sunday 50 (holiday wins on a Sunday).
fn day_supp(day: i64, hol: &HashSet<i64>) -> i64 {
    if hol.contains(&day) {
        125
    } else if (day + 3).rem_euclid(7) == 6 {
        50
    } else {
        0
    }
}

// Night supplement of a minute (tod = minutes after midnight of its day).
fn night_pct(tod: i64, day: i64, gs: i64) -> i64 {
    if tod < 240 {
        if gs < day * DAY { 40 } else { 25 }
    } else if tod < 360 || tod >= 1380 {
        25
    } else {
        0
    }
}

// Processes one joined shift (members sorted by start, span [gs, ge)).
#[allow(clippy::too_many_arguments)]
fn process_group(
    members: &[&Shift],
    gs: i64,
    ge: i64,
    hol: &HashSet<i64>,
    pr: Option<&Rates>,
    st: &mut Stats,
    week_id: &mut i64,
    week_count: &mut i64,
) {
    let l = (ge - gs) as usize;
    let mut diff = vec![0i32; l + 1];
    let mut brk_total: i64 = 0;
    for m in members {
        brk_total += m.brk;
        let sd = m.start.div_euclid(DAY);
        for k in 0..2i64 {
            let b0 = (sd + k) * DAY;
            for &(a, bp) in &m.ranges {
                let lo = (b0 + a).max(m.start);
                let hi = (b0 + bp).min(m.end);
                if lo < hi {
                    diff[(lo - gs) as usize] += 1;
                    diff[(hi - gs) as usize] -= 1;
                }
            }
        }
    }

    // Minutes removed by breaks ranges (union, counted once).
    let mut keep = vec![true; l];
    let mut rcount: i64 = 0;
    let mut acc: i32 = 0;
    for i in 0..l {
        acc += diff[i];
        if acc > 0 {
            keep[i] = false;
            rcount += 1;
        }
    }

    let avail = l as i64 - rcount;
    // BREAK minutes taken from the worked minutes.
    let b1 = brk_total.min(avail);
    let w = avail - b1;
    let b = rcount + b1;

    // Rule 4.
    let mut extra: i64 = 0;
    if w > 540 && b < 45 {
        let x = (45 - b).min(w - 540);
        extra = if x < 30 - b { 30 - b } else { x };
    } else if w > 360 && w <= 540 && b < 30 {
        extra = (30 - b).min(w - 360);
    }
    // Never take the worked time below 360.
    extra = extra.min((w - 360).max(0));

    // Remove minutes with lowest supplement, latest first among equals.
    let k_remove = (b1 + extra).min(avail).max(0);
    if k_remove > 0 {
        let mut order: Vec<(i64, i64)> = Vec::with_capacity(avail as usize);
        for i in 0..l {
            if keep[i] {
                let abs = gs + i as i64;
                let day = abs.div_euclid(DAY);
                let tod = abs - day * DAY;
                let s = day_supp(day, hol) + night_pct(tod, day, gs);
                order.push((s, -(i as i64)));
            }
        }
        order.sort_unstable();
        for &(_, neg) in order.iter().take(k_remove as usize) {
            keep[(-neg) as usize] = false;
        }
    }

    // Pay and statistics for the remaining worked minutes, in time order.
    let mut gi: i64 = 0;
    for i in 0..l {
        if !keep[i] {
            continue;
        }
        let abs = gs + i as i64;
        let day = abs.div_euclid(DAY);
        let tod = abs - day * DAY;

        let shift_ot: i64 = if gi >= 600 {
            50
        } else if gi >= 480 {
            25
        } else {
            0
        };
        gi += 1;

        let wk = (day + 3).div_euclid(7);
        if wk != *week_id {
            *week_id = wk;
            *week_count = 0;
        }
        let widx = *week_count;
        *week_count += 1;
        let weekly_ot: i64 = if shift_ot == 0 && widx >= 2400 { 25 } else { 0 };
        let ot = shift_ot + weekly_ot;

        let is_hol = hol.contains(&day);
        let is_sun = (day + 3).rem_euclid(7) == 6;
        let base = if is_hol {
            125
        } else if is_sun {
            50
        } else {
            0
        };
        let np = night_pct(tod, day, gs);
        let pct = base + np + ot;
        let rate = rate_at(pr, day);

        st.minutes += 1;
        st.numer += (rate as i128) * ((100 + pct) as i128);
        if pct == 0 {
            st.regular += 1;
        }
        if tod < 360 || tod >= 1380 {
            st.night += 1;
        }
        if is_hol {
            st.holiday += 1;
        } else if is_sun {
            st.sunday += 1;
        }
        if ot > 0 {
            st.overtime += 1;
        }
    }
}

fn main() {
    let mut input = String::new();
    let _ = std::io::stdin().read_to_string(&mut input);

    let mut names: Vec<String> = Vec::new();
    let mut name_idx: HashMap<String, usize> = HashMap::new();
    let mut rate_map: HashMap<String, Rates> = HashMap::new();
    let mut holidays: HashSet<i64> = HashSet::new();
    let mut round_n: i64 = 1;
    let mut shifts: Vec<Shift> = Vec::new();

    for line in input.lines() {
        let t: Vec<&str> = line.split_whitespace().collect();
        if t.is_empty() {
            continue;
        }
        match t[0] {
            "RATE" => {
                if t.len() < 3 {
                    continue;
                }
                let cents = match parse_cents(t[2]) {
                    Some(c) => c,
                    None => continue,
                };
                let entry = rate_map.entry(t[1].to_string()).or_default();
                if t.len() >= 5 && t[3] == "FROM" {
                    if let Some(d) = parse_date(t[4]) {
                        entry.from.insert(d, cents);
                    }
                } else {
                    entry.base = Some(cents);
                }
            }
            "HOLIDAY" => {
                if t.len() >= 2 {
                    if let Some(d) = parse_date(t[1]) {
                        holidays.insert(d);
                    }
                }
            }
            "ROUND" => {
                if t.len() >= 2 {
                    if let Ok(n) = t[1].parse::<i64>() {
                        if n >= 1 {
                            round_n = n;
                        }
                    }
                }
            }
            "SHIFT" => {
                if t.len() < 5 {
                    continue;
                }
                let date = match parse_date(t[2]) {
                    Some(d) => d,
                    None => continue,
                };
                let (tst, ten) = match (parse_hm(t[3]), parse_hm(t[4])) {
                    (Some(a), Some(b)) => (a, b),
                    _ => continue,
                };
                let base = date * DAY;
                let start = base + tst;
                let mut end = base + ten;
                if ten <= tst {
                    end += DAY;
                }
                let mut brk: i64 = 0;
                let mut ranges: Vec<(i64, i64)> = Vec::new();
                let mut i = 5usize;
                while i < t.len() {
                    if t[i] == "BREAK" && i + 1 < t.len() {
                        if let Ok(m) = t[i + 1].parse::<i64>() {
                            brk += m;
                        }
                        i += 2;
                    } else if t[i] == "BREAKS" && i + 1 < t.len() {
                        if let Some((a, b)) = parse_range(t[i + 1]) {
                            let bp = if b > a { b } else { b + DAY };
                            ranges.push((a, bp));
                        }
                        i += 2;
                    } else {
                        i += 1;
                    }
                }
                let n = round_n;
                let rs = (start + n - 1).div_euclid(n) * n;
                let re = end.div_euclid(n) * n;
                let pi = match name_idx.get(t[1]) {
                    Some(&p) => p,
                    None => {
                        let p = names.len();
                        names.push(t[1].to_string());
                        name_idx.insert(t[1].to_string(), p);
                        p
                    }
                };
                if re > rs {
                    shifts.push(Shift {
                        person: pi,
                        start: rs,
                        end: re,
                        brk,
                        ranges,
                    });
                }
            }
            _ => {}
        }
    }

    let mut out = String::new();
    let mut total_min: i64 = 0;
    let mut total_pay: i64 = 0;
    for (pi, name) in names.iter().enumerate() {
        let pr = rate_map.get(name.as_str());
        let mut mine: Vec<&Shift> = shifts.iter().filter(|s| s.person == pi).collect();
        mine.sort_by_key(|s| s.start);

        let mut st = Stats::default();
        let mut week_id: i64 = i64::MIN;
        let mut week_count: i64 = 0;

        let mut idx = 0usize;
        while idx < mine.len() {
            let gs = mine[idx].start;
            let mut ge = mine[idx].end;
            let mut j = idx + 1;
            while j < mine.len() && mine[j].start <= ge {
                if mine[j].end > ge {
                    ge = mine[j].end;
                }
                j += 1;
            }
            process_group(
                &mine[idx..j],
                gs,
                ge,
                &holidays,
                pr,
                &mut st,
                &mut week_id,
                &mut week_count,
            );
            idx = j;
        }

        let pay: i64 = ((st.numer + 3000) / 6000) as i64;
        total_min += st.minutes;
        total_pay += pay;
        out.push_str(&format!(
            "{} {} {} {} {} {} {} {}.{:02}\n",
            name,
            st.minutes,
            st.regular,
            st.night,
            st.sunday,
            st.holiday,
            st.overtime,
            pay / 100,
            pay % 100
        ));
    }
    out.push_str(&format!(
        "TOTAL {} {}.{:02}\n",
        total_min,
        total_pay / 100,
        total_pay % 100
    ));
    print!("{}", out);
}
