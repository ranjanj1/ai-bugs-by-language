use std::collections::{HashMap, HashSet};
use std::io::{self, Read, Write};

const DAY: i64 = 1440;

// Days since 1970-01-01 (proleptic Gregorian).
fn days_from_civil(y: i64, m: i64, d: i64) -> i64 {
    let y = if m <= 2 { y - 1 } else { y };
    let era = y.div_euclid(400);
    let yoe = y - era * 400;
    let mp = (m + 9) % 12;
    let doy = (153 * mp + 2) / 5 + d - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era * 146097 + doe - 719468
}

fn parse_date(s: &str) -> i64 {
    let mut it = s.split('-').map(|x| x.parse::<i64>().unwrap_or(0));
    let y = it.next().unwrap_or(1970);
    let m = it.next().unwrap_or(1);
    let d = it.next().unwrap_or(1);
    days_from_civil(y, m, d)
}

fn parse_hm(s: &str) -> i64 {
    match s.split_once(':') {
        Some((h, m)) => h.parse::<i64>().unwrap_or(0) * 60 + m.parse::<i64>().unwrap_or(0),
        None => 0,
    }
}

fn parse_range(s: &str) -> (i64, i64) {
    match s.split_once('-') {
        Some((a, b)) => (parse_hm(a), parse_hm(b)),
        None => (0, 0),
    }
}

// Amount with up to two decimals -> cents.
fn parse_cents(s: &str) -> i64 {
    let (ip, fp) = match s.split_once('.') {
        Some((a, b)) => (a, b),
        None => (s, ""),
    };
    let ip: i64 = ip.parse().unwrap_or(0);
    let mut f = String::from(fp);
    while f.len() < 2 {
        f.push('0');
    }
    let frac: i64 = f.get(..2).unwrap_or("00").parse().unwrap_or(0);
    ip * 100 + frac
}

struct Person {
    name: String,
    rates: Vec<(i64, usize, i64)>, // (from day or i64::MIN, input seq, cents)
    first: Option<usize>,          // seq of first SHIFT line
}

struct RawShift {
    person: usize,
    day: i64,
    st: i64,
    et: i64,
    bm: i64,
    ranges: Vec<(i64, i64)>,
}

struct Shift {
    s: i64,
    e: i64,
    bm: i64,
    ivs: Vec<(i64, i64)>, // absolute break intervals inside this shift
}

struct Group {
    js: i64,
    je: i64,
    bm: i64,
    ivs: Vec<(i64, i64)>,
}

#[derive(Default)]
struct Acc {
    minutes: i64,
    regular: i64,
    night: i64,
    sunday: i64,
    holiday: i64,
    overtime: i64,
    num: i128, // pay in units of cents/6000
}

struct MinInfo {
    day: i64,
    day_supp: i64,
    night: bool,
    night_supp: i64,
    sunday: bool,
    holiday: bool,
}

fn info(t: i64, js: i64, hol: &HashSet<i64>) -> MinInfo {
    let day = t.div_euclid(DAY);
    let tod = t.rem_euclid(DAY);
    let holiday = hol.contains(&day);
    let dow = (day + 3).rem_euclid(7); // Monday = 0 ... Sunday = 6
    let sunday = dow == 6 && !holiday;
    let day_supp = if holiday {
        125
    } else if sunday {
        50
    } else {
        0
    };
    let night = tod >= 23 * 60 || tod < 6 * 60;
    let night_supp = if night {
        if tod < 4 * 60 && js < day * DAY {
            40
        } else {
            25
        }
    } else {
        0
    };
    MinInfo {
        day,
        day_supp,
        night,
        night_supp,
        sunday,
        holiday,
    }
}

// Extra minutes taken away by rule 4, given worked w and already-removed b.
fn rule4(w: i64, b: i64) -> i64 {
    let mut extra = 0;
    if w > 540 && b < 45 {
        extra = (45 - b).min(w - 540);
        if extra < 30 - b {
            extra = 30 - b;
        }
    } else if w > 360 && w <= 540 && b < 30 {
        extra = (30 - b).min(w - 360);
    }
    extra.min(w - 360).max(0)
}

fn rate_at(rates: &[(i64, usize, i64)], day: i64) -> i64 {
    let p = rates.partition_point(|e| e.0 <= day);
    if p == 0 { 0 } else { rates[p - 1].2 }
}

fn process_group(
    g: &Group,
    hol: &HashSet<i64>,
    rates: &[(i64, usize, i64)],
    cur_week: &mut i64,
    wk_count: &mut i64,
    acc: &mut Acc,
) {
    let js = g.js;
    let len = (g.je - g.js) as usize;

    // Minutes inside break ranges (union, overlaps count once).
    let mut diff = vec![0i32; len + 1];
    for &(a, b) in &g.ivs {
        diff[(a - js) as usize] += 1;
        diff[(b - js) as usize] -= 1;
    }
    let mut removed = vec![false; len];
    let mut cover = 0i32;
    let mut b0: i64 = 0;
    for i in 0..len {
        cover += diff[i];
        if cover > 0 {
            removed[i] = true;
            b0 += 1;
        }
    }

    // Rule-2 supplement per minute, used to choose which minutes BREAK takes.
    let mut supp = vec![0u16; len];
    for i in 0..len {
        let inf = info(js + i as i64, js, hol);
        supp[i] = (inf.day_supp + inf.night_supp) as u16;
    }

    let rem_cnt = len as i64 - b0;
    let bm_rem = g.bm.min(rem_cnt);
    let b = b0 + bm_rem;
    let w = len as i64 - b;
    let extra = rule4(w, b);
    let extra_rem = extra.min(rem_cnt - bm_rem);
    let k = (bm_rem + extra_rem) as usize;
    if k > 0 {
        // Lowest supplement first, among equals the latest minutes first.
        let mut cand: Vec<(u16, usize)> = (0..len)
            .filter(|&i| !removed[i])
            .map(|i| (supp[i], i))
            .collect();
        cand.sort_unstable_by(|x, y| x.0.cmp(&y.0).then(y.1.cmp(&x.1)));
        for j in 0..k {
            removed[cand[j].1] = true;
        }
    }

    let mut k_ot: i64 = 0;
    for i in 0..len {
        if removed[i] {
            continue;
        }
        k_ot += 1;
        let t = js + i as i64;
        let inf = info(t, js, hol);

        let wk = (inf.day + 3).div_euclid(7); // Monday-based week id
        if wk != *cur_week {
            *cur_week = wk;
            *wk_count = 0;
        }
        *wk_count += 1;

        let ov_shift = if k_ot > 600 {
            50
        } else if k_ot > 480 {
            25
        } else {
            0
        };
        let weekly = if *wk_count > 2400 && ov_shift == 0 { 25 } else { 0 };
        let ot = ov_shift + weekly;
        let pct = 100 + inf.day_supp + inf.night_supp + ot;
        let rate = rate_at(rates, inf.day);

        acc.minutes += 1;
        if pct == 100 {
            acc.regular += 1;
        }
        if inf.night {
            acc.night += 1;
        }
        if inf.sunday {
            acc.sunday += 1;
        }
        if inf.holiday {
            acc.holiday += 1;
        }
        if ot > 0 {
            acc.overtime += 1;
        }
        acc.num += rate as i128 * pct as i128;
    }
}

fn person_id(ids: &mut HashMap<String, usize>, people: &mut Vec<Person>, name: &str) -> usize {
    if let Some(&p) = ids.get(name) {
        return p;
    }
    let p = people.len();
    people.push(Person {
        name: name.to_string(),
        rates: Vec::new(),
        first: None,
    });
    ids.insert(name.to_string(), p);
    p
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).unwrap();

    let mut ids: HashMap<String, usize> = HashMap::new();
    let mut people: Vec<Person> = Vec::new();
    let mut hol: HashSet<i64> = HashSet::new();
    let mut round_n: i64 = 1;
    let mut raws: Vec<RawShift> = Vec::new();
    let mut seq: usize = 0;

    for line in input.lines() {
        let toks: Vec<&str> = line.split_whitespace().collect();
        if toks.is_empty() {
            continue;
        }
        seq += 1;
        match toks[0] {
            "RATE" if toks.len() >= 3 => {
                let p = person_id(&mut ids, &mut people, toks[1]);
                let cents = parse_cents(toks[2]);
                let from = if toks.len() >= 5 && toks[3] == "FROM" {
                    parse_date(toks[4])
                } else {
                    i64::MIN
                };
                people[p].rates.push((from, seq, cents));
            }
            "HOLIDAY" if toks.len() >= 2 => {
                hol.insert(parse_date(toks[1]));
            }
            "ROUND" if toks.len() >= 2 => {
                round_n = toks[1].parse().unwrap_or(1);
            }
            "SHIFT" if toks.len() >= 5 => {
                let p = person_id(&mut ids, &mut people, toks[1]);
                if people[p].first.is_none() {
                    people[p].first = Some(seq);
                }
                let day = parse_date(toks[2]);
                let st = parse_hm(toks[3]);
                let et = parse_hm(toks[4]);
                let mut bm: i64 = 0;
                let mut ranges = Vec::new();
                let mut i = 5;
                while i < toks.len() {
                    match toks[i] {
                        "BREAK" if i + 1 < toks.len() => {
                            bm += toks[i + 1].parse::<i64>().unwrap_or(0);
                            i += 2;
                        }
                        "BREAKS" if i + 1 < toks.len() => {
                            ranges.push(parse_range(toks[i + 1]));
                            i += 2;
                        }
                        _ => i += 1,
                    }
                }
                raws.push(RawShift {
                    person: p,
                    day,
                    st,
                    et,
                    bm,
                    ranges,
                });
            }
            "BREAKS" if toks.len() >= 2 => {
                if let Some(last) = raws.last_mut() {
                    last.ranges.push(parse_range(toks[1]));
                }
            }
            _ => {}
        }
    }

    // Build absolute shifts (rounding first).
    let n = round_n.max(1);
    let mut shifts_by: Vec<Vec<Shift>> = (0..people.len()).map(|_| Vec::new()).collect();
    for r in &raws {
        let mut s = r.day * DAY + r.st;
        let mut e = if r.et <= r.st {
            r.day * DAY + r.et + DAY
        } else {
            r.day * DAY + r.et
        };
        if n > 1 {
            s = (s + n - 1) / n * n; // start up
            e = e / n * n; // end down
        }
        if e <= s {
            continue; // no time
        }
        let ds = s.div_euclid(DAY);
        let mut ivs = Vec::new();
        for &(rs, re) in &r.ranges {
            let re2 = if re <= rs { re + DAY } else { re };
            for k in 0..2 {
                let base = (ds + k) * DAY;
                let a = (base + rs).max(s);
                let b = (base + re2).min(e);
                if a < b {
                    ivs.push((a, b));
                }
            }
        }
        shifts_by[r.person].push(Shift {
            s,
            e,
            bm: r.bm,
            ivs,
        });
    }

    let mut order: Vec<usize> = (0..people.len())
        .filter(|&p| people[p].first.is_some())
        .collect();
    order.sort_by_key(|&p| people[p].first.unwrap_or(0));

    let mut out = String::new();
    let mut total_min: i64 = 0;
    let mut total_cents: i64 = 0;

    for &p in &order {
        let mut shs = std::mem::take(&mut shifts_by[p]);
        shs.sort_by_key(|x| x.s);

        // Join overlapping or touching shifts.
        let mut groups: Vec<Group> = Vec::new();
        for sh in shs {
            if !groups.is_empty() {
                let last = groups.len() - 1;
                if sh.s <= groups[last].je {
                    let g = &mut groups[last];
                    g.je = g.je.max(sh.e);
                    g.bm += sh.bm;
                    g.ivs.extend(sh.ivs);
                    continue;
                }
            }
            groups.push(Group {
                js: sh.s,
                je: sh.e,
                bm: sh.bm,
                ivs: sh.ivs,
            });
        }

        let mut rates = people[p].rates.clone();
        rates.sort();

        let mut acc = Acc::default();
        let mut cur_week = i64::MIN;
        let mut wk_count: i64 = 0;
        for g in &groups {
            process_group(g, &hol, &rates, &mut cur_week, &mut wk_count, &mut acc);
        }

        // Round half up to cents.
        let cents = (acc.num + 3000) / 6000;
        out.push_str(&format!(
            "{} {} {} {} {} {} {} {}.{:02}\n",
            people[p].name,
            acc.minutes,
            acc.regular,
            acc.night,
            acc.sunday,
            acc.holiday,
            acc.overtime,
            cents / 100,
            cents % 100
        ));
        total_min += acc.minutes;
        total_cents += cents as i64;
    }

    out.push_str(&format!(
        "TOTAL {} {}.{:02}\n",
        total_min,
        total_cents / 100,
        total_cents % 100
    ));
    io::stdout().write_all(out.as_bytes()).unwrap();
}
