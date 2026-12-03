use std::io::{self, Read, Write};

// Kind codes, higher is better.
const K_HIGH: u32 = 1;
const K_PAIR: u32 = 2;
const K_TWOPAIR: u32 = 3;
const K_THREE: u32 = 4;
const K_STRAIGHT: u32 = 5;
const K_FLUSH: u32 = 6;
const K_FULL: u32 = 7;
const K_FOUR: u32 = 8;
const K_SF: u32 = 9;
const K_FIVE: u32 = 10;

const KIND_NAMES: [&str; 11] = [
    "",
    "HIGH",
    "PAIR",
    "TWOPAIR",
    "THREE",
    "STRAIGHT",
    "FLUSH",
    "FULL",
    "FOUR",
    "STRAIGHTFLUSH",
    "FIVE",
];

/// Packs kind (high bits) and the five comparison ranks (values 1..=14, A=14, wheel uses 1)
/// into one integer so that plain integer comparison equals poker comparison.
fn pack(kind: u32, s: &[u8; 5]) -> u32 {
    (kind << 20)
        | ((s[0] as u32) << 16)
        | ((s[1] as u32) << 12)
        | ((s[2] as u32) << 8)
        | ((s[3] as u32) << 4)
        | (s[4] as u32)
}

/// Evaluates a 5-card rank multiset. `vals` are ranks 2..=14 sorted descending.
/// `flush` says whether all five cards share one suit.
fn eval(vals: &[u8; 5], flush: bool) -> u32 {
    let mut cnt = [0u8; 15];
    for &v in vals.iter() {
        cnt[v as usize] += 1;
    }
    // groups: (count, value), sorted by count desc then value desc
    let mut groups = [(0u8, 0u8); 5];
    let mut ng = 0usize;
    for v in (2..=14usize).rev() {
        if cnt[v] > 0 {
            groups[ng] = (cnt[v], v as u8);
            ng += 1;
        }
    }
    groups[..ng].sort_unstable_by(|a, b| b.cmp(a));
    let mut gseq = [0u8; 5];
    let mut p = 0usize;
    for g in 0..ng {
        for _ in 0..groups[g].0 {
            gseq[p] = groups[g].1;
            p += 1;
        }
    }
    let maxc = groups[0].0;

    let mut sseq: Option<[u8; 5]> = None;
    if ng == 5 {
        if vals[0] - vals[4] == 4 {
            let h = vals[0];
            sseq = Some([h, h - 1, h - 2, h - 3, h - 4]);
        } else if *vals == [14u8, 5, 4, 3, 2] {
            sseq = Some([5, 4, 3, 2, 1]);
        }
    }

    if maxc == 5 {
        return pack(K_FIVE, &gseq);
    }
    if flush {
        if let Some(ss) = sseq {
            return pack(K_SF, &ss);
        }
    }
    if maxc == 4 {
        return pack(K_FOUR, &gseq);
    }
    if ng == 2 {
        // counts must be 3 and 2 here
        return pack(K_FULL, &gseq);
    }
    if flush {
        return pack(K_FLUSH, vals);
    }
    if let Some(ss) = sseq {
        return pack(K_STRAIGHT, &ss);
    }
    if maxc == 3 {
        return pack(K_THREE, &gseq);
    }
    if ng == 3 {
        return pack(K_TWOPAIR, &gseq);
    }
    if ng == 4 {
        return pack(K_PAIR, &gseq);
    }
    pack(K_HIGH, vals)
}

/// One rank multiset (5 ranks, as counts per rank index 0..13 meaning values 2..14)
/// together with its key.
struct Entry {
    rc: [u8; 16],
    key: u32,
}

/// Builds all 6188 rank multisets, sorted by key descending.
/// flush=false gives keys without suit effects, flush=true gives keys as if all five
/// cards shared one suit.
fn build(flush: bool) -> Vec<Entry> {
    let mut v = Vec::with_capacity(6188);
    for a in 0..13usize {
        for b in a..13usize {
            for c in b..13usize {
                for d in c..13usize {
                    for e in d..13usize {
                        let vals = [
                            (e + 2) as u8,
                            (d + 2) as u8,
                            (c + 2) as u8,
                            (b + 2) as u8,
                            (a + 2) as u8,
                        ];
                        let mut rc = [0u8; 16];
                        rc[a] += 1;
                        rc[b] += 1;
                        rc[c] += 1;
                        rc[d] += 1;
                        rc[e] += 1;
                        v.push(Entry {
                            rc,
                            key: eval(&vals, flush),
                        });
                    }
                }
            }
        }
    }
    v.sort_unstable_by(|x, y| y.key.cmp(&x.key));
    v
}

/// Number of cards of the multiset `a` that can be matched by the cards in `b`.
#[inline(always)]
fn matched(a: &[u8; 16], b: &[u8; 16]) -> i32 {
    let mut s = 0i32;
    for i in 0..16 {
        s += a[i].min(b[i]) as i32;
    }
    s
}

/// Best hand key for one player.
/// ca / cs / tot: counts of the player's non-joker cards (all, and per suit).
/// jok: number of jokers among the player's 7 cards.
///
/// A 5-card rank multiset R is realizable with all suits free iff the non-joker cards
/// cover at least 5 - jok of its ranks. For a flush (all five cards in suit s) only the
/// suit-s cards may be used. The best key is the max over both families; the first
/// feasible entry of each sorted list is the best of that list.
fn best_key(
    la: &[Entry],
    lf: &[Entry],
    ca: &[u8; 16],
    cs: &[[u8; 16]; 4],
    tot: &[i32; 4],
    jok: i32,
) -> u32 {
    let need = 5 - jok;
    let mut best = 0u32;
    for e in la {
        if need <= 0 || matched(&e.rc, ca) >= need {
            best = best.max(e.key);
            break;
        }
    }
    for s in 0..4 {
        if tot[s] < need {
            continue;
        }
        for e in lf {
            if need <= 0 || matched(&e.rc, &cs[s]) >= need {
                best = best.max(e.key);
                break;
            }
        }
    }
    best
}

fn rank_idx(c: u8) -> usize {
    match c.to_ascii_uppercase() {
        b'2'..=b'9' => (c - b'2') as usize,
        b'T' => 8,
        b'J' => 9,
        b'Q' => 10,
        b'K' => 11,
        b'A' => 12,
        _ => 0,
    }
}

fn suit_idx(c: u8) -> usize {
    match c.to_ascii_lowercase() {
        b'c' => 0,
        b'd' => 1,
        b'h' => 2,
        b's' => 3,
        _ => 0,
    }
}

fn rank_char(v: u8) -> char {
    match v {
        1 | 14 => 'A',
        13 => 'K',
        12 => 'Q',
        11 => 'J',
        10 => 'T',
        _ => (b'0' + v) as char,
    }
}

struct Player {
    name: String,
    chips: u64,
    active: bool,
    cards: Vec<String>,
}

struct Hand {
    board: Vec<String>,
    players: Vec<Player>,
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).unwrap();

    let la = build(false);
    let lf = build(true);

    let mut hands: Vec<Hand> = Vec::new();
    for line in input.lines() {
        let toks: Vec<&str> = line.split_whitespace().collect();
        if toks.is_empty() {
            continue;
        }
        // A board line has a non-numeric token after BOARD (a card or '*').
        // A player may be named BOARD, but then the second token is a number.
        let is_board = toks[0] == "BOARD" && toks.len() >= 2 && toks[1].parse::<u64>().is_err();
        if is_board {
            hands.push(Hand {
                board: toks[1..].iter().map(|s| s.to_string()).collect(),
                players: Vec::new(),
            });
        } else if let Some(h) = hands.last_mut() {
            if toks.len() < 3 {
                continue;
            }
            let chips: u64 = toks[1].parse().unwrap_or(0);
            let active = toks[2] == "IN";
            let cards: Vec<String> = if active {
                toks[3..].iter().map(|s| s.to_string()).collect()
            } else {
                Vec::new()
            };
            h.players.push(Player {
                name: toks[0].to_string(),
                chips,
                active,
                cards,
            });
        }
    }

    let mut out = String::new();
    for (hi, h) in hands.iter().enumerate() {
        if hi > 0 {
            out.push('\n');
        }
        let n = h.players.len();
        let in_count = h.players.iter().filter(|p| p.active).count();

        // Best hand key per IN player (only needed when at least two are IN).
        let mut keys = vec![0u32; n];
        if in_count >= 2 {
            for (i, p) in h.players.iter().enumerate() {
                if !p.active {
                    continue;
                }
                let mut ca = [0u8; 16];
                let mut cs = [[0u8; 16]; 4];
                let mut tot = [0i32; 4];
                let mut jok = 0i32;
                for tok in h.board.iter().chain(p.cards.iter()) {
                    let b = tok.as_bytes();
                    if b.is_empty() {
                        continue;
                    }
                    if b[0] == b'*' {
                        jok += 1;
                        continue;
                    }
                    if b.len() < 2 {
                        continue;
                    }
                    let r = rank_idx(b[0]);
                    let s = suit_idx(b[1]);
                    ca[r] += 1;
                    cs[s][r] += 1;
                    tot[s] += 1;
                }
                keys[i] = best_key(&la, &lf, &ca, &cs, &tot, jok);
            }
        }

        // Pots: one per distinct amount of IN players, last one takes everything above.
        let mut won = vec![0u64; n];
        let mut pots: Vec<(u64, Vec<usize>)> = Vec::new();
        let mut levels: Vec<u64> = h
            .players
            .iter()
            .filter(|p| p.active)
            .map(|p| p.chips)
            .collect();
        levels.sort_unstable();
        levels.dedup();
        let k = levels.len();
        let mut prev = 0u64;
        for (li, &lv) in levels.iter().enumerate() {
            let upper = if li + 1 == k { u64::MAX } else { lv };
            let lower = prev;
            let mut amount = 0u64;
            for p in h.players.iter() {
                amount += p.chips.min(upper) - p.chips.min(lower);
            }
            // Eligible: IN players whose amount is at least this level.
            let mut win: Vec<usize> = Vec::new();
            let mut best: Option<u32> = None;
            for (i, p) in h.players.iter().enumerate() {
                if !p.active || p.chips < lv {
                    continue;
                }
                let kk = keys[i];
                let take = match best {
                    None => true,
                    Some(bk) => kk > bk,
                };
                if take {
                    best = Some(kk);
                    win.clear();
                    win.push(i);
                } else if best == Some(kk) {
                    win.push(i);
                }
            }
            let w = win.len() as u64;
            if w > 0 {
                let share = amount / w;
                let rem = amount % w;
                for (pos, &wi) in win.iter().enumerate() {
                    won[wi] += share + (if (pos as u64) < rem { 1 } else { 0 });
                }
            }
            if amount > 0 {
                pots.push((amount, win));
            }
            prev = lv;
        }

        // Player lines.
        for (i, p) in h.players.iter().enumerate() {
            if !p.active {
                continue;
            }
            if in_count == 1 {
                out.push_str(&format!("{} - - {}\n", p.name, won[i]));
            } else {
                let key = keys[i];
                let kind = (key >> 20) as usize;
                let s = [
                    (key >> 16) & 15,
                    (key >> 12) & 15,
                    (key >> 8) & 15,
                    (key >> 4) & 15,
                    key & 15,
                ];
                let ranks: String = s.iter().map(|&v| rank_char(v as u8)).collect();
                out.push_str(&format!(
                    "{} {} {} {}\n",
                    p.name, KIND_NAMES[kind], ranks, won[i]
                ));
            }
        }

        // POTS line.
        out.push_str("POTS");
        for (amt, win) in pots.iter() {
            let names: Vec<&str> = win.iter().map(|&i| h.players[i].name.as_str()).collect();
            out.push_str(&format!(" {}:{}", amt, names.join("+")));
        }
        out.push('\n');
    }

    io::stdout().write_all(out.as_bytes()).unwrap();
}
