use std::cmp::Reverse;
use std::collections::BinaryHeap;
use std::io::{self, Read, Write};
use std::iter::Peekable;
use std::str::SplitAsciiWhitespace;

const DAY: i64 = 1440;

#[derive(Clone, Copy)]
struct Edge {
    to: usize,
    m: i64,    // normal travel minutes
    toll: i64, // toll per use
    of: i64,   // OPEN window [of, ot); of == ot means always open
    ot: i64,
    sf: i64,   // SLOW window [sf, st); sf == st means always slow
    st: i64,
    pct: i64,  // slow percent
}

fn in_window(tod: i64, from: i64, to: i64) -> bool {
    if from == to {
        true
    } else if from < to {
        tod >= from && tod < to
    } else {
        tod >= from || tod < to
    }
}

/// Earliest arrival at the far end when the road is entered at the earliest
/// moment >= t (waiting in the town is free). None if it can never be entered.
fn arrive(e: &Edge, t: i64) -> Option<i64> {
    let r = t % DAY;
    // Candidate departure moments: t itself and the next occurrence of every
    // window boundary. The best departure is always one of these.
    let cands = [
        t,
        t + (e.of - r + DAY) % DAY,
        t + (e.ot - r + DAY) % DAY,
        t + (e.sf - r + DAY) % DAY,
        t + (e.st - r + DAY) % DAY,
    ];
    let mut best: Option<i64> = None;
    for &c in cands.iter() {
        let tod = c % DAY;
        if !in_window(tod, e.of, e.ot) {
            continue;
        }
        let d = if in_window(tod, e.sf, e.st) {
            (e.m * (100 + e.pct) + 99) / 100
        } else {
            e.m
        };
        let a = c + d;
        best = Some(match best {
            None => a,
            Some(b) => b.min(a),
        });
    }
    best
}

fn ni(it: &mut Peekable<SplitAsciiWhitespace<'_>>) -> i64 {
    it.next().unwrap().parse::<i64>().unwrap()
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).unwrap();
    let mut it = input.split_ascii_whitespace().peekable();

    let n = ni(&mut it) as usize;
    let m = ni(&mut it) as usize;
    let q = ni(&mut it) as usize;

    let mut adj: Vec<Vec<Edge>> = vec![Vec::new(); n + 1];
    for _ in 0..m {
        it.next(); // "R"
        let a = ni(&mut it) as usize;
        let b = ni(&mut it) as usize;
        let mins = ni(&mut it);
        let toll = ni(&mut it);
        let (mut of, mut ot, mut sf, mut st, mut pct) = (0i64, 0i64, 0i64, 0i64, 0i64);
        let mut oneway = false;
        loop {
            match it.peek().copied() {
                Some("OPEN") => {
                    it.next();
                    of = ni(&mut it);
                    ot = ni(&mut it);
                }
                Some("SLOW") => {
                    it.next();
                    sf = ni(&mut it);
                    st = ni(&mut it);
                    pct = ni(&mut it);
                }
                Some("ONEWAY") => {
                    it.next();
                    oneway = true;
                }
                _ => break,
            }
        }
        // A road from a town to itself never helps: it only adds time, toll and roads.
        if a == b {
            continue;
        }
        adj[a].push(Edge {
            to: b,
            m: mins,
            toll,
            of,
            ot,
            sf,
            st,
            pct,
        });
        if !oneway {
            adj[b].push(Edge {
                to: a,
                m: mins,
                toll,
                of,
                ot,
                sf,
                st,
                pct,
            });
        }
    }

    let mut out = String::new();
    for _ in 0..q {
        it.next(); // "Q"
        let s = ni(&mut it) as usize;
        let d = ni(&mut it) as usize;
        let start = ni(&mut it);
        let budget = ni(&mut it);
        let maxr = ni(&mut it);

        let mut blocked = vec![false; n + 1];
        if it.peek().copied() == Some("AVOID") {
            it.next();
            while let Some(tok) = it.peek().copied() {
                match tok.parse::<usize>() {
                    Ok(v) => {
                        if v <= n {
                            blocked[v] = true;
                        }
                        it.next();
                    }
                    Err(_) => break,
                }
            }
        }

        let ans: String = if blocked[s] || blocked[d] {
            "NO".to_string()
        } else if s == d {
            if budget == -1 && maxr == -1 {
                start.to_string()
            } else {
                format!("{} 0 0", start)
            }
        } else if maxr == -1 && budget == -1 {
            // Plain earliest-arrival search (FIFO thanks to free waiting).
            let mut dist = vec![i64::MAX; n + 1];
            let mut heap = BinaryHeap::new();
            dist[s] = start;
            heap.push(Reverse((start, s)));
            while let Some(Reverse((t, v))) = heap.pop() {
                if t > dist[v] {
                    continue;
                }
                if v == d {
                    break;
                }
                for e in &adj[v] {
                    if blocked[e.to] {
                        continue;
                    }
                    if let Some(a) = arrive(e, t) {
                        if a < dist[e.to] {
                            dist[e.to] = a;
                            heap.push(Reverse((a, e.to)));
                        }
                    }
                }
            }
            if dist[d] == i64::MAX {
                "NO".to_string()
            } else {
                dist[d].to_string()
            }
        } else {
            // Label-setting search over (time, toll, roads), ordered by time.
            // A label is dropped if a settled label at the same town has
            // time <= , toll <= and roads <= ; waiting makes that dominance valid.
            let k: usize = if maxr == -1 { 10 } else { maxr as usize };
            let w = k + 1;
            let eff_budget = if budget == -1 { i64::MAX / 4 } else { budget };
            // best[v * w + h] = min toll among settled labels at v with <= h roads
            let mut best = vec![i64::MAX; (n + 1) * w];
            let mut heap = BinaryHeap::new();
            heap.push(Reverse((start, 0i64, 0usize, s)));
            let mut ans: Option<(i64, i64, usize)> = None;
            while let Some(Reverse((t, c, h, v))) = heap.pop() {
                if let Some((at, _, _)) = ans {
                    if t > at {
                        break;
                    }
                }
                if best[v * w + h] <= c {
                    continue;
                }
                for hh in h..w {
                    let idx = v * w + hh;
                    if best[idx] > c {
                        best[idx] = c;
                    }
                }
                if v == d {
                    let cand = (t, c, h);
                    ans = match ans {
                        None => Some(cand),
                        Some(a) => Some(if cand < a { cand } else { a }),
                    };
                    continue;
                }
                if h >= k {
                    continue;
                }
                for e in &adj[v] {
                    if blocked[e.to] {
                        continue;
                    }
                    let nc = c + e.toll;
                    if nc > eff_budget {
                        continue;
                    }
                    let nh = h + 1;
                    if best[e.to * w + nh] <= nc {
                        continue;
                    }
                    if let Some(nt) = arrive(e, t) {
                        heap.push(Reverse((nt, nc, nh, e.to)));
                    }
                }
            }
            match ans {
                None => "NO".to_string(),
                Some((t, c, h)) => format!("{} {} {}", t, c, h),
            }
        };

        out.push_str(&ans);
        out.push('\n');
    }

    io::stdout().write_all(out.as_bytes()).unwrap();
}
