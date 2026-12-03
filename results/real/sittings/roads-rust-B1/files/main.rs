use std::cmp::Reverse;
use std::collections::BinaryHeap;
use std::io::{self, Read, Write};

const DAY: i64 = 1440;
const INF: i64 = i64::MAX / 4;

struct Road {
    toll: i64,
    dur_fast: i64,
    dur_slow: i64,
    /// Time-of-day pieces (linear, within [0, DAY)) where a departure is open and not slow.
    fast: Vec<(i64, i64)>,
    /// Time-of-day pieces where a departure is open and slow.
    slow: Vec<(i64, i64)>,
}

/// Linear pieces of [0, DAY) covered by the circular window [from, to).
/// Equal endpoints mean the whole day.
fn window(from: i64, to: i64) -> Vec<(i64, i64)> {
    if from == to {
        vec![(0, DAY)]
    } else if from < to {
        vec![(from, to)]
    } else {
        let mut v = Vec::new();
        if to > 0 {
            v.push((0, to));
        }
        if from < DAY {
            v.push((from, DAY));
        }
        v
    }
}

fn intersect(a: &[(i64, i64)], b: &[(i64, i64)]) -> Vec<(i64, i64)> {
    let mut out = Vec::new();
    for &(a1, a2) in a {
        for &(b1, b2) in b {
            let lo = a1.max(b1);
            let hi = a2.min(b2);
            if lo < hi {
                out.push((lo, hi));
            }
        }
    }
    out
}

fn complement(a: &[(i64, i64)]) -> Vec<(i64, i64)> {
    let mut v = a.to_vec();
    v.sort();
    let mut out = Vec::new();
    let mut cur = 0;
    for (x, y) in v {
        if x > cur {
            out.push((cur, x));
        }
        cur = cur.max(y);
    }
    if cur < DAY {
        out.push((cur, DAY));
    }
    out
}

/// Earliest time T >= t whose time of day lies in `set`; INF if the set is empty.
fn earliest(set: &[(i64, i64)], t: i64) -> i64 {
    let base = t - t.rem_euclid(DAY);
    let r = t - base;
    let mut best = INF;
    for &(a, b) in set {
        // Same day as t.
        if r < b {
            best = best.min(base + a.max(r));
        }
        // Next day (always after t).
        best = best.min(base + DAY + a);
    }
    best
}

/// Earliest arrival at the other end when starting the road at time t or later
/// (waiting in the town is free). INF if the road can never be used.
#[inline]
fn arrive(road: &Road, t: i64) -> i64 {
    let mut best = INF;
    let f = earliest(&road.fast, t);
    if f < INF {
        best = best.min(f + road.dur_fast);
    }
    let s = earliest(&road.slow, t);
    if s < INF {
        best = best.min(s + road.dur_slow);
    }
    best
}

/// Unconstrained earliest arrival (Dijkstra; arrival functions are FIFO thanks to waiting).
fn earliest_arrival(
    adj: &[Vec<(u32, u32)>],
    roads: &[Road],
    s: usize,
    d: usize,
    start: i64,
    avoid: &[bool],
) -> Option<i64> {
    let n = adj.len();
    let mut dist = vec![INF; n];
    dist[s] = start;
    let mut heap = BinaryHeap::new();
    heap.push(Reverse((start, s as u32)));
    while let Some(Reverse((t, v))) = heap.pop() {
        let v = v as usize;
        if t > dist[v] {
            continue;
        }
        if v == d {
            return Some(t);
        }
        for &(w, rid) in &adj[v] {
            let w = w as usize;
            if avoid[w] {
                continue;
            }
            let nt = arrive(&roads[rid as usize], t);
            if nt < INF && nt < dist[w] {
                dist[w] = nt;
                heap.push(Reverse((nt, w as u32)));
            }
        }
    }
    None
}

/// Label-setting search over (time, toll, roads), processed in time order.
/// A label is dominated if a settled label at the same town has roads <= and toll <=.
/// Returns the lexicographically smallest (arrival, toll, roads) at d.
fn constrained(
    adj: &[Vec<(u32, u32)>],
    roads: &[Road],
    s: usize,
    d: usize,
    start: i64,
    budget: Option<i64>,
    k: usize,
    avoid: &[bool],
) -> Option<(i64, i64, usize)> {
    let w = k + 1;
    let n = adj.len();
    // arr[v*w + r]: min toll among settled labels at v using at most r roads.
    let mut arr = vec![INF; n * w];
    let mut heap = BinaryHeap::new();
    heap.push(Reverse((start, 0i64, 0usize, s as u32)));
    let mut best: Option<(i64, i64, usize)> = None;
    while let Some(Reverse((t, c, r, v))) = heap.pop() {
        if let Some((bt, _, _)) = best {
            if t > bt {
                break;
            }
        }
        let v = v as usize;
        let base = v * w;
        if arr[base + r] <= c {
            continue; // dominated by a settled label
        }
        for rr in r..w {
            if arr[base + rr] > c {
                arr[base + rr] = c;
            }
        }
        if v == d {
            let cand = (t, c, r);
            match best {
                None => best = Some(cand),
                Some(b) => {
                    if cand < b {
                        best = Some(cand);
                    }
                }
            }
            // Continuing from d can only give worse labels at d.
            continue;
        }
        if r == k {
            continue;
        }
        for &(wn, rid) in &adj[v] {
            let wn = wn as usize;
            if avoid[wn] {
                continue;
            }
            let road = &roads[rid as usize];
            let nt = arrive(road, t);
            if nt >= INF {
                continue;
            }
            let nc = c + road.toll;
            if let Some(b) = budget {
                if nc > b {
                    continue;
                }
            }
            let nr = r + 1;
            if arr[wn * w + nr] <= nc {
                continue;
            }
            heap.push(Reverse((nt, nc, nr, wn as u32)));
        }
    }
    best
}

struct Tok<'a> {
    t: Vec<&'a str>,
    p: usize,
}

impl<'a> Tok<'a> {
    fn word(&mut self) -> &'a str {
        let s = self.t[self.p];
        self.p += 1;
        s
    }
    fn num(&mut self) -> i64 {
        self.word().parse().expect("number expected")
    }
    fn peek(&self) -> Option<&'a str> {
        self.t.get(self.p).copied()
    }
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).unwrap();
    let mut tk = Tok {
        t: input.split_ascii_whitespace().collect(),
        p: 0,
    };

    let n = tk.num() as usize;
    let m = tk.num() as usize;
    let q = tk.num() as usize;

    let mut roads: Vec<Road> = Vec::with_capacity(m);
    let mut adj: Vec<Vec<(u32, u32)>> = vec![Vec::new(); n];
    for _ in 0..m {
        tk.word(); // "R"
        let a = tk.num() as usize - 1;
        let b = tk.num() as usize - 1;
        let minutes = tk.num();
        let toll = tk.num();
        let mut oneway = false;
        let mut open: Option<(i64, i64)> = None;
        let mut slow: Option<(i64, i64, i64)> = None;
        loop {
            match tk.peek() {
                Some("OPEN") => {
                    tk.word();
                    let f = tk.num();
                    let t = tk.num();
                    open = Some((f, t));
                }
                Some("SLOW") => {
                    tk.word();
                    let f = tk.num();
                    let t = tk.num();
                    let pc = tk.num();
                    slow = Some((f, t, pc));
                }
                Some("ONEWAY") => {
                    tk.word();
                    oneway = true;
                }
                _ => break,
            }
        }
        let open_set = match open {
            None => vec![(0, DAY)],
            Some((f, t)) => window(f, t),
        };
        let (slow_set, dur_slow) = match slow {
            None => (Vec::new(), minutes),
            Some((f, t, pc)) => (window(f, t), (minutes * (100 + pc) + 99) / 100),
        };
        let fast = intersect(&open_set, &complement(&slow_set));
        let slow_open = intersect(&open_set, &slow_set);
        let id = roads.len() as u32;
        roads.push(Road {
            toll,
            dur_fast: minutes,
            dur_slow,
            fast,
            slow: slow_open,
        });
        // Self-loops never help a trip, so they are not added.
        if a != b {
            adj[a].push((b as u32, id));
            if !oneway {
                adj[b].push((a as u32, id));
            }
        }
    }

    let mut out = String::with_capacity(q * 16);
    for _ in 0..q {
        tk.word(); // "Q"
        let s = tk.num() as usize - 1;
        let d = tk.num() as usize - 1;
        let start = tk.num();
        let budget = tk.num();
        let maxr = tk.num();
        let mut avoid = vec![false; n];
        if tk.peek() == Some("AVOID") {
            tk.word();
            while let Some(tok) = tk.peek() {
                match tok.parse::<usize>() {
                    Ok(x) => {
                        avoid[x - 1] = true;
                        tk.word();
                    }
                    Err(_) => break,
                }
            }
        }
        let line = if avoid[s] || avoid[d] {
            "NO".to_string()
        } else if budget == -1 && maxr == -1 {
            match earliest_arrival(&adj, &roads, s, d, start, &avoid) {
                Some(t) => t.to_string(),
                None => "NO".to_string(),
            }
        } else {
            // The statement guarantees maxroads != -1 whenever budget != -1.
            let k = if maxr < 0 { 10 } else { maxr as usize };
            let bud = if budget < 0 { None } else { Some(budget) };
            match constrained(&adj, &roads, s, d, start, bud, k, &avoid) {
                Some((t, c, r)) => format!("{} {} {}", t, c, r),
                None => "NO".to_string(),
            }
        };
        out.push_str(&line);
        out.push('\n');
    }
    io::stdout().write_all(out.as_bytes()).unwrap();
}
