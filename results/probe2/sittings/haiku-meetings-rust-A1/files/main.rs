use std::collections::HashMap;
use std::io::{self, Read, Write};

const DAY: i64 = 1440; // minutes per day

// ---------------------------------------------------------------------------
// Data model
// ---------------------------------------------------------------------------

#[derive(Clone, Copy)]
struct Trans {
    month: i64,
    week: i64, // 1..4, or 5 = last
    day: i64,  // 0 = Sunday .. 6 = Saturday
    time: i64, // minutes after local midnight
}

enum Zone {
    Fixed(i64),
    Dst {
        std_off: i64,
        dst_off: i64,
        start: Trans,
        end: Trans,
    },
}

enum RuleKind {
    Daily { k: i64 },
    Weekly { k: i64, mon_idx: Vec<i64> }, // mon_idx: 0 = Monday .. 6 = Sunday
    Monthly { k: i64, n: i64 },
    Nth { k: i64, w: i64, wd: i64 },
}

// Produces candidate scheduled dates (days since epoch) in ascending order,
// all >= start. Resumable: `next` can be called again with a larger limit.
struct Gen {
    kind: RuleKind,
    start: i64,
    batch: i64,
    pending: Vec<i64>,
    pos: usize,
}

#[derive(Clone, Copy)]
struct Occ {
    start: i64, // UTC minutes
    end: i64,   // UTC minutes (exclusive)
}

struct Meeting {
    id: String,
    zone: usize,
    minutes: i64,
    tod: i64,
    count: Option<i64>,
    until: Option<i64>, // local date (days)
    except: Vec<i64>,   // sorted local dates (days)
    rule_gen: Gen,
    seq: i64,
    finished: bool,
    occs: Vec<Occ>, // kept occurrences, in generation order
}

// ---------------------------------------------------------------------------
// Calendar arithmetic
// ---------------------------------------------------------------------------

fn num(s: &str) -> i64 {
    s.parse::<i64>().unwrap()
}

// Days since 1970-01-01 for a proleptic Gregorian date.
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

// 0 = Sunday .. 6 = Saturday (1970-01-01 was a Thursday).
fn weekday(days: i64) -> i64 {
    (days + 4).rem_euclid(7)
}

fn days_in_month(y: i64, m: i64) -> i64 {
    match m {
        2 => {
            if (y % 4 == 0 && y % 100 != 0) || y % 400 == 0 {
                29
            } else {
                28
            }
        }
        4 | 6 | 9 | 11 => 30,
        _ => 31,
    }
}

// Day of month of the first occurrence of weekday `wd` in the month.
fn first_dom_wd(y: i64, m: i64, wd: i64) -> i64 {
    let fw = weekday(days_from_civil(y, m, 1));
    1 + (wd - fw + 7) % 7
}

// Day of month of the last occurrence of weekday `wd` in the month.
fn last_dom_wd(y: i64, m: i64, wd: i64) -> i64 {
    let d1 = first_dom_wd(y, m, wd);
    let l = d1 + 28;
    if l > days_in_month(y, m) {
        l - 7
    } else {
        l
    }
}

// w-th weekday `wd` of the month (w > 0 counts from start, w < 0 from end).
fn nth_dom(y: i64, m: i64, w: i64, wd: i64) -> Option<i64> {
    if w > 0 {
        let d = first_dom_wd(y, m, wd) + 7 * (w - 1);
        if d <= days_in_month(y, m) {
            Some(d)
        } else {
            None
        }
    } else {
        let d = last_dom_wd(y, m, wd) - 7 * (-w - 1);
        if d >= 1 {
            Some(d)
        } else {
            None
        }
    }
}

// UTC minute at which a DST transition happens in year `y`.
// `off` is the offset the transition's local time is expressed in.
fn transition_utc(y: i64, t: &Trans, off: i64) -> i64 {
    let dom = if t.week == 5 {
        last_dom_wd(y, t.month, t.day)
    } else {
        first_dom_wd(y, t.month, t.day) + 7 * (t.week - 1)
    };
    days_from_civil(y, t.month, dom) * DAY + t.time - off
}

// Offset (minutes) in force at UTC instant `t` (minutes).
fn offset_at(z: &Zone, t: i64) -> i64 {
    match z {
        Zone::Fixed(o) => *o,
        Zone::Dst {
            std_off,
            dst_off,
            start,
            end,
        } => {
            let (y, _, _) = civil_from_days(t.div_euclid(DAY));
            // Most recent transition at or before t (as (instant, is_start)).
            let mut latest: Option<(i64, bool)> = None;
            let mut earliest: Option<(i64, bool)> = None;
            for yy in (y - 1)..=(y + 1) {
                let cands = [
                    (transition_utc(yy, start, *std_off), true),
                    (transition_utc(yy, end, *dst_off), false),
                ];
                for (tt, is_start) in cands {
                    if tt <= t {
                        match latest {
                            Some((bt, _)) if bt >= tt => {}
                            _ => latest = Some((tt, is_start)),
                        }
                    }
                    match earliest {
                        Some((et, _)) if et <= tt => {}
                        _ => earliest = Some((tt, is_start)),
                    }
                }
            }
            match latest {
                Some((_, true)) => *dst_off,
                Some((_, false)) => *std_off,
                None => match earliest {
                    // Before every known transition: the opposite of the first one.
                    Some((_, true)) => *std_off,
                    _ => *dst_off,
                },
            }
        }
    }
}

// Local wall-clock minute (days*1440 + tod) to UTC minute.
// Gap: use the standard offset, which moves the time later by the gap length.
// Overlap: use the earliest instant.
fn local_to_utc(z: &Zone, l: i64) -> i64 {
    match z {
        Zone::Fixed(o) => l - *o,
        Zone::Dst {
            std_off, dst_off, ..
        } => {
            let mut best: Option<i64> = None;
            for o in [*std_off, *dst_off] {
                let t = l - o;
                if offset_at(z, t) == o {
                    best = Some(match best {
                        Some(b) => b.min(t),
                        None => t,
                    });
                }
            }
            match best {
                Some(t) => t,
                None => l - *std_off,
            }
        }
    }
}

// (year, month) of the month `j * k` months after the month of `s`.
fn month_index(s: i64, k: i64, j: i64) -> (i64, i64) {
    let (y, m, _) = civil_from_days(s);
    let total = y * 12 + (m - 1) + k * j;
    (total.div_euclid(12), total.rem_euclid(12) + 1)
}

// ---------------------------------------------------------------------------
// Candidate generator
// ---------------------------------------------------------------------------

impl Gen {
    // Candidates of batch `j` (ascending). None if the batch's anchor date is
    // beyond `limit`, meaning no later batch can matter.
    fn items(&self, j: i64, limit: i64) -> Option<Vec<i64>> {
        let s = self.start;
        match &self.kind {
            RuleKind::Daily { k } => {
                let a = s + j * *k;
                if a > limit {
                    None
                } else {
                    Some(vec![a])
                }
            }
            RuleKind::Weekly { k, mon_idx } => {
                let monday = s - (weekday(s) + 6) % 7;
                let a = monday + 7 * *k * j;
                if a > limit {
                    return None;
                }
                Some(
                    mon_idx
                        .iter()
                        .map(|&mi| a + mi)
                        .filter(|&c| c >= s)
                        .collect(),
                )
            }
            RuleKind::Monthly { k, n } => {
                let (yy, mm) = month_index(s, *k, j);
                let a = days_from_civil(yy, mm, 1);
                if a > limit {
                    return None;
                }
                let mut v = Vec::new();
                if *n <= days_in_month(yy, mm) {
                    let c = a + *n - 1;
                    if c >= s {
                        v.push(c);
                    }
                }
                Some(v)
            }
            RuleKind::Nth { k, w, wd } => {
                let (yy, mm) = month_index(s, *k, j);
                let a = days_from_civil(yy, mm, 1);
                if a > limit {
                    return None;
                }
                let mut v = Vec::new();
                if let Some(d) = nth_dom(yy, mm, *w, *wd) {
                    let c = days_from_civil(yy, mm, d);
                    if c >= s {
                        v.push(c);
                    }
                }
                Some(v)
            }
        }
    }

    fn next(&mut self, limit: i64) -> Option<i64> {
        loop {
            if self.pos < self.pending.len() {
                let c = self.pending[self.pos];
                self.pos += 1;
                return Some(c);
            }
            let v = self.items(self.batch, limit)?;
            self.pending = v;
            self.pos = 0;
            self.batch += 1;
        }
    }
}

impl Meeting {
    // Generate occurrences whose scheduled date is <= limit (resumes where it stopped).
    fn extend(&mut self, zones: &[Zone], limit: i64) {
        if self.finished {
            return;
        }
        let zone = &zones[self.zone];
        while let Some(c) = self.rule_gen.next(limit) {
            if let Some(n) = self.count {
                if self.seq >= n {
                    self.finished = true;
                    return;
                }
            }
            if let Some(u) = self.until {
                if c > u + 2 {
                    self.finished = true;
                    return;
                }
            }
            self.seq += 1;
            let local = c * DAY + self.tod;
            let s = local_to_utc(zone, local);
            let e = s + self.minutes;
            let wall = s + offset_at(zone, s);
            let ld = wall.div_euclid(DAY);
            let excluded = self.except.binary_search(&ld).is_ok()
                || self.until.map_or(false, |u| ld > u);
            if !excluded {
                self.occs.push(Occ { start: s, end: e });
            }
        }
    }
}

// Occurrences (start, end, meeting index) that cover at least one minute of [from, to).
fn in_range(meetings: &mut [Meeting], zones: &[Zone], from: i64, to: i64) -> Vec<(i64, i64, usize)> {
    // Any occurrence with start < to has scheduled date <= to's day + 1; use +2 for margin.
    let limit = to.div_euclid(DAY) + 2;
    let mut res = Vec::new();
    for (idx, m) in meetings.iter_mut().enumerate() {
        m.extend(zones, limit);
        for o in &m.occs {
            if o.start < to && o.end > from {
                res.push((o.start, o.end, idx));
            }
        }
    }
    res
}

// ---------------------------------------------------------------------------
// Parsing
// ---------------------------------------------------------------------------

// "HH:MM" -> minutes
fn parse_hm(s: &str) -> i64 {
    let (h, m) = s.split_once(':').unwrap();
    num(h) * 60 + num(m)
}

// "+05:30" / "-03:00" -> minutes
fn parse_offset(s: &str) -> i64 {
    if let Some(r) = s.strip_prefix('-') {
        -parse_hm(r)
    } else if let Some(r) = s.strip_prefix('+') {
        parse_hm(r)
    } else {
        parse_hm(s)
    }
}

// "YYYY-MM-DD" -> days since epoch
fn parse_date(s: &str) -> i64 {
    let p: Vec<i64> = s.split('-').map(num).collect();
    days_from_civil(p[0], p[1], p[2])
}

// "YYYY-MM-DDTHH:MM" -> UTC/wall minutes since epoch
fn parse_stamp(s: &str) -> i64 {
    let (d, t) = s.split_once('T').unwrap();
    parse_date(d) * DAY + parse_hm(t)
}

// "m.w.d/HH:MM"
fn parse_trans(s: &str) -> Trans {
    let (md, tm) = s.split_once('/').unwrap();
    let p: Vec<i64> = md.split('.').map(num).collect();
    Trans {
        month: p[0],
        week: p[1],
        day: p[2],
        time: parse_hm(tm),
    }
}

fn wd_of(s: &str) -> i64 {
    match s {
        "SU" => 0,
        "MO" => 1,
        "TU" => 2,
        "WE" => 3,
        "TH" => 4,
        "FR" => 5,
        "SA" => 6,
        _ => 0,
    }
}

fn parse_rule(s: &str) -> RuleKind {
    let p: Vec<&str> = s.split('/').collect();
    let k = num(p[1]).max(1);
    match p[0] {
        "D" => RuleKind::Daily { k },
        "W" => {
            let mut v: Vec<i64> = p[2].split(',').map(|n| (wd_of(n) + 6) % 7).collect();
            v.sort();
            v.dedup();
            RuleKind::Weekly { k, mon_idx: v }
        }
        "M" => RuleKind::Monthly { k, n: num(p[2]) },
        _ => {
            // "N"
            let spec = p[2];
            let (w, name) = spec.split_at(spec.len() - 2);
            RuleKind::Nth {
                k,
                w: num(w),
                wd: wd_of(name),
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Formatting
// ---------------------------------------------------------------------------

// wall/UTC minutes -> "YYYY-MM-DDTHH:MM"
fn fmt_dt(t: i64) -> String {
    let days = t.div_euclid(DAY);
    let rem = t.rem_euclid(DAY);
    let (y, m, d) = civil_from_days(days);
    format!(
        "{:04}-{:02}-{:02}T{:02}:{:02}",
        y,
        m,
        d,
        rem / 60,
        rem % 60
    )
}

// offset minutes -> "+HH:MM" / "-HH:MM"
fn off_str(o: i64) -> String {
    let sign = if o < 0 { '-' } else { '+' };
    let a = o.abs();
    format!("{}{:02}:{:02}", sign, a / 60, a % 60)
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).unwrap();

    let mut zones: Vec<Zone> = Vec::new();
    let mut zone_idx: HashMap<String, usize> = HashMap::new();
    let mut meetings: Vec<Meeting> = Vec::new();
    let mut out = String::new();

    for line in input.lines() {
        let t: Vec<&str> = line.split_whitespace().collect();
        if t.is_empty() {
            continue;
        }
        match t[0] {
            "FIXED" => {
                zone_idx.insert(t[1].to_string(), zones.len());
                zones.push(Zone::Fixed(parse_offset(t[2])));
            }
            "ZONE" => {
                zone_idx.insert(t[1].to_string(), zones.len());
                zones.push(Zone::Dst {
                    std_off: parse_offset(t[2]),
                    dst_off: parse_offset(t[3]),
                    start: parse_trans(t[4]),
                    end: parse_trans(t[5]),
                });
            }
            "MEET" => {
                let zone = zone_idx[t[2]];
                let mut m = Meeting {
                    id: t[1].to_string(),
                    zone,
                    minutes: num(t[5]),
                    tod: parse_hm(t[4]),
                    count: None,
                    until: None,
                    except: Vec::new(),
                    rule_gen: Gen {
                        kind: parse_rule(t[6]),
                        start: parse_date(t[3]),
                        batch: 0,
                        pending: Vec::new(),
                        pos: 0,
                    },
                    seq: 0,
                    finished: false,
                    occs: Vec::new(),
                };
                let mut i = 7;
                while i < t.len() {
                    match t[i] {
                        "COUNT" => {
                            m.count = Some(num(t[i + 1]));
                            i += 2;
                        }
                        "UNTIL" => {
                            m.until = Some(parse_date(t[i + 1]));
                            i += 2;
                        }
                        "EXCEPT" => {
                            m.except = t[i + 1].split(',').map(parse_date).collect();
                            m.except.sort();
                            m.except.dedup();
                            i += 2;
                        }
                        _ => i += 1,
                    }
                }
                meetings.push(m);
            }
            "RANGE" => {
                let from = parse_stamp(t[1]);
                let to = parse_stamp(t[2]);
                let mut res = in_range(&mut meetings, &zones, from, to);
                if res.is_empty() {
                    out.push_str("NONE\n");
                } else {
                    res.sort_by(|a, b| {
                        a.0.cmp(&b.0)
                            .then_with(|| meetings[a.2].id.cmp(&meetings[b.2].id))
                    });
                    for &(s, e, idx) in &res {
                        let m = &meetings[idx];
                        let z = &zones[m.zone];
                        let so = offset_at(z, s);
                        let eo = offset_at(z, e);
                        out.push_str(&format!(
                            "{} {}Z {}Z {}{} {}{}\n",
                            m.id,
                            fmt_dt(s),
                            fmt_dt(e),
                            fmt_dt(s + so),
                            off_str(so),
                            fmt_dt(e + eo),
                            off_str(eo)
                        ));
                    }
                }
            }
            "CLASH" => {
                let from = parse_stamp(t[1]);
                let to = parse_stamp(t[2]);
                let res = in_range(&mut meetings, &zones, from, to);
                let n = res.len() as i64;
                // Two occurrences [s1,e1), [s2,e2) share a minute unless e1 <= s2 or e2 <= s1.
                // Exactly one of those can hold for a pair, so disjoint pairs =
                // #{ordered (i,j): e_i <= s_j }.
                let mut ends: Vec<i64> = res.iter().map(|x| x.1).collect();
                ends.sort_unstable();
                let mut disjoint = 0i64;
                for x in &res {
                    disjoint += ends.partition_point(|&e| e <= x.0) as i64;
                }
                let ans = n * (n - 1) / 2 - disjoint;
                out.push_str(&format!("{}\n", ans));
            }
            _ => {}
        }
    }

    io::stdout().write_all(out.as_bytes()).unwrap();
}
