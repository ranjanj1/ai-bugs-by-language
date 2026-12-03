use std::io::{self, Read, Write};

const RANK_CHARS: &[u8; 13] = b"23456789TJQKA";

// Kind priorities: larger is better.
const FIVE: u8 = 10;
const SFLUSH: u8 = 9;
const FOUR: u8 = 8;
const FULL: u8 = 7;
const FLUSH: u8 = 6;
const STRAIGHT: u8 = 5;
const THREE: u8 = 4;
const TWOPAIR: u8 = 3;
const PAIR: u8 = 2;
const HIGH: u8 = 1;

/// A hand value: kind priority, then a key compared lexicographically.
/// Within one kind the key layout is fixed, so comparing (pri, key) is correct.
#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Debug)]
struct Val {
    pri: u8,
    key: [u8; 5],
}

/// A card: None is a joker, Some((rank, suit)) is a real card.
/// rank: 0 = '2' .. 12 = 'A'; suit: 0=c 1=d 2=h 3=s.
type Card = Option<(usize, usize)>;

fn kind_name(pri: u8) -> &'static str {
    match pri {
        FIVE => "FIVE",
        SFLUSH => "STRAIGHTFLUSH",
        FOUR => "FOUR",
        FULL => "FULL",
        FLUSH => "FLUSH",
        STRAIGHT => "STRAIGHT",
        THREE => "THREE",
        TWOPAIR => "TWOPAIR",
        PAIR => "PAIR",
        _ => "HIGH",
    }
}

/// Value of a 5-card rank multiset given by counts `c`.
/// If `flush` is true, all five cards are assumed to share one suit.
fn eval(c: &[u8; 13], flush: bool) -> Val {
    let mut g = [(0u8, 0u8); 5];
    let mut n = 0usize;
    for r in (0..13).rev() {
        if c[r] > 0 {
            g[n] = (c[r], r as u8);
            n += 1;
        }
    }
    // Stable sort by count descending keeps rank descending within equal counts.
    let groups = &mut g[..n];
    groups.sort_by(|a, b| b.0.cmp(&a.0));
    let maxc = groups[0].0;

    // All five ranks, high to low, with multiplicity.
    let mut all = [0u8; 5];
    let mut idx = 0;
    for r in (0..13).rev() {
        for _ in 0..c[r] {
            all[idx] = r as u8;
            idx += 1;
        }
    }

    let mut straight: Option<u8> = None;
    if n == 5 {
        let hi = groups[0].1;
        let lo = groups[4].1;
        if hi - lo == 4 {
            straight = Some(hi);
        } else if hi == 12 && lo == 0 && groups[1].1 == 3 {
            // A-2-3-4-5, the low straight, top card 5.
            straight = Some(3);
        }
    }

    let mut key = [0u8; 5];
    let pri;
    if maxc == 5 {
        pri = FIVE;
        key[0] = groups[0].1;
    } else if flush && straight.is_some() {
        pri = SFLUSH;
        key[0] = straight.unwrap();
    } else if maxc == 4 {
        pri = FOUR;
        key[0] = groups[0].1;
        key[1] = groups[1].1;
    } else if maxc == 3 && n == 2 {
        pri = FULL;
        key[0] = groups[0].1;
        key[1] = groups[1].1;
    } else if flush {
        pri = FLUSH;
        key = all;
    } else if let Some(t) = straight {
        pri = STRAIGHT;
        key[0] = t;
    } else if maxc == 3 {
        pri = THREE;
        for i in 0..3 {
            key[i] = groups[i].1;
        }
    } else if n == 3 {
        pri = TWOPAIR;
        for i in 0..3 {
            key[i] = groups[i].1;
        }
    } else if n == 4 {
        pri = PAIR;
        for i in 0..4 {
            key[i] = groups[i].1;
        }
    } else {
        pri = HIGH;
        key = all;
    }
    Val { pri, key }
}

/// The five ranks of a hand, in the order they are compared.
fn five_ranks(v: &Val) -> [u8; 5] {
    let k = v.key;
    match v.pri {
        FIVE => [k[0]; 5],
        SFLUSH | STRAIGHT => {
            if k[0] == 3 {
                [3, 2, 1, 0, 12]
            } else {
                [k[0], k[0] - 1, k[0] - 2, k[0] - 3, k[0] - 4]
            }
        }
        FOUR => [k[0], k[0], k[0], k[0], k[1]],
        FULL => [k[0], k[0], k[0], k[1], k[1]],
        FLUSH | HIGH => k,
        THREE => [k[0], k[0], k[0], k[1], k[2]],
        TWOPAIR => [k[0], k[0], k[1], k[1], k[2]],
        _ => [k[0], k[0], k[1], k[2], k[3]],
    }
}

/// Enumerate all count vectors (13 entries) summing to `left` over ranks rank..13.
fn gen_counts(rank: usize, left: u8, cur: &mut [u8; 13], out: &mut Vec<[u8; 13]>) {
    if rank == 12 {
        cur[12] = left;
        out.push(*cur);
        cur[12] = 0;
        return;
    }
    for k in 0..=left {
        cur[rank] = k;
        gen_counts(rank + 1, left - k, cur, out);
    }
    cur[rank] = 0;
}

/// Can the rank multiset `c` (5 cards) be formed using at least `need` real cards from `r`?
/// The remaining cards are jokers.
fn feas(c: &[u8; 13], r: &[u8; 13], need: i32) -> bool {
    if need <= 0 {
        return true;
    }
    let mut s = 0i32;
    for i in 0..13 {
        s += c[i].min(r[i]) as i32;
    }
    s >= need
}

/// Best hand of a player given their 7 cards (jokers are None).
/// `list_n` holds all rank multisets sorted by non-flush value (descending),
/// `list_f` holds them sorted by flush value (descending).
fn best_hand(cards: &[Card], list_n: &[([u8; 13], Val)], list_f: &[([u8; 13], Val)]) -> Val {
    let j = cards.iter().filter(|c| c.is_none()).count() as i32;
    let need = 5 - j;
    let mut rall = [0u8; 13];
    let mut rs = [[0u8; 13]; 4];
    for c in cards.iter().flatten() {
        rall[c.0] += 1;
        rs[c.1][c.0] += 1;
    }

    // Non-flush hands.
    let mut best: Option<Val> = None;
    for (c, v) in list_n {
        if let Some(b) = best {
            if *v <= b {
                break;
            }
        }
        if feas(c, &rall, need) {
            best = Some(*v);
        }
    }

    // Flush hands: all five cards in one suit s, needing `need` real cards of suit s.
    let mut suit_ok = [false; 4];
    for s in 0..4 {
        let total: i32 = rs[s].iter().map(|&x| x as i32).sum();
        suit_ok[s] = total >= need;
    }
    if suit_ok.iter().any(|&x| x) {
        for (c, v) in list_f {
            if let Some(b) = best {
                if *v <= b {
                    break;
                }
            }
            let ok = (0..4).any(|s| suit_ok[s] && feas(c, &rs[s], need));
            if ok {
                best = Some(*v);
            }
        }
    }

    best.unwrap_or(Val { pri: 0, key: [0; 5] })
}

fn parse_card(tok: &str) -> Card {
    if tok == "*" {
        return None;
    }
    let b = tok.as_bytes();
    let r = RANK_CHARS
        .iter()
        .position(|&x| x == b[0])
        .expect("bad rank");
    let s = match b[1] {
        b'c' => 0,
        b'd' => 1,
        b'h' => 2,
        _ => 3,
    };
    Some((r, s))
}

struct Player {
    name: String,
    chips: u64,
    is_in: bool,
    cards: Vec<Card>,
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).unwrap();

    // Precompute all 5-card rank multisets with their values.
    let mut ms: Vec<[u8; 13]> = Vec::new();
    let mut cur = [0u8; 13];
    gen_counts(0, 5, &mut cur, &mut ms);
    let mut list_n: Vec<([u8; 13], Val)> = ms.iter().map(|c| (*c, eval(c, false))).collect();
    list_n.sort_by(|a, b| b.1.cmp(&a.1));
    let mut list_f: Vec<([u8; 13], Val)> = ms.iter().map(|c| (*c, eval(c, true))).collect();
    list_f.sort_by(|a, b| b.1.cmp(&a.1));

    // Split into hands at empty lines.
    let mut blocks: Vec<Vec<&str>> = Vec::new();
    let mut curb: Vec<&str> = Vec::new();
    for line in input.lines() {
        let t = line.trim();
        if t.is_empty() {
            if !curb.is_empty() {
                blocks.push(std::mem::take(&mut curb));
            }
        } else {
            curb.push(t);
        }
    }
    if !curb.is_empty() {
        blocks.push(curb);
    }

    let mut out = String::new();
    for (bi, block) in blocks.iter().enumerate() {
        if bi > 0 {
            out.push('\n');
        }
        let bt: Vec<&str> = block[0].split_whitespace().collect();
        let board: Vec<Card> = bt[1..6].iter().map(|t| parse_card(t)).collect();

        let mut players: Vec<Player> = Vec::new();
        for line in &block[1..] {
            let t: Vec<&str> = line.split_whitespace().collect();
            let name = t[0].to_string();
            let chips: u64 = t[1].parse().unwrap();
            let is_in = t[2] == "IN";
            let mut cards: Vec<Card> = Vec::new();
            if is_in {
                for tok in &t[3..] {
                    cards.push(parse_card(tok));
                }
                cards.extend(board.iter().copied());
            }
            players.push(Player {
                name,
                chips,
                is_in,
                cards,
            });
        }

        let n = players.len();
        let in_count = players.iter().filter(|p| p.is_in).count();
        let mut vals: Vec<Option<Val>> = vec![None; n];
        if in_count >= 2 {
            for i in 0..n {
                if players[i].is_in {
                    vals[i] = Some(best_hand(&players[i].cards, &list_n, &list_f));
                }
            }
        }

        // Pots, from the distinct amounts of IN players.
        let mut levels: Vec<u64> = players
            .iter()
            .filter(|p| p.is_in)
            .map(|p| p.chips)
            .collect();
        levels.sort_unstable();
        levels.dedup();

        let mut pots: Vec<(u64, Vec<usize>)> = Vec::new();
        let mut prev = 0u64;
        for (li, &l) in levels.iter().enumerate() {
            let mut amt = 0u64;
            for p in &players {
                let top = p.chips.min(l);
                if top > prev {
                    amt += top - prev;
                }
            }
            if li + 1 == levels.len() {
                // Chips of folded players above the largest IN amount.
                for p in &players {
                    if !p.is_in && p.chips > l {
                        amt += p.chips - l;
                    }
                }
            }
            let elig: Vec<usize> = (0..n)
                .filter(|&i| players[i].is_in && players[i].chips >= l)
                .collect();
            let winners: Vec<usize> = if elig.len() <= 1 {
                elig.clone()
            } else {
                let best = elig.iter().map(|&i| vals[i].unwrap()).max().unwrap();
                elig.iter()
                    .copied()
                    .filter(|&i| vals[i].unwrap() == best)
                    .collect()
            };
            pots.push((amt, winners));
            prev = l;
        }

        // Distribute: equal shares, odd chips to the first winners in seat order.
        let mut won = vec![0u64; n];
        for (amt, w) in &pots {
            let k = w.len() as u64;
            let share = amt / k;
            let rem = amt % k;
            for (idx, &i) in w.iter().enumerate() {
                won[i] += share + if (idx as u64) < rem { 1 } else { 0 };
            }
        }

        let mut lines: Vec<String> = Vec::new();
        if in_count == 1 {
            for i in 0..n {
                if players[i].is_in {
                    lines.push(format!("{} - - {}", players[i].name, won[i]));
                }
            }
        } else {
            for i in 0..n {
                if players[i].is_in {
                    let v = vals[i].unwrap();
                    let ranks: String = five_ranks(&v)
                        .iter()
                        .map(|&r| RANK_CHARS[r as usize] as char)
                        .collect();
                    lines.push(format!(
                        "{} {} {} {}",
                        players[i].name,
                        kind_name(v.pri),
                        ranks,
                        won[i]
                    ));
                }
            }
        }

        let mut pl = String::from("POTS");
        for (amt, w) in &pots {
            if *amt > 0 {
                let names: Vec<&str> = w.iter().map(|&i| players[i].name.as_str()).collect();
                pl.push_str(&format!(" {}:{}", amt, names.join("+")));
            }
        }
        lines.push(pl);

        for l in lines {
            out.push_str(&l);
            out.push('\n');
        }
    }

    io::stdout().write_all(out.as_bytes()).unwrap();
}
