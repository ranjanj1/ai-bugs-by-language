use std::collections::{BTreeMap, HashMap, VecDeque};
use std::fmt::Write;
use std::io::{self, Read};

#[derive(Clone, Copy, PartialEq, Eq)]
enum Side {
    Buy,
    Sell,
}

impl Side {
    fn opp(self) -> Side {
        match self {
            Side::Buy => Side::Sell,
            Side::Sell => Side::Buy,
        }
    }
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Kind {
    Lim,
    Mkt,
    Ioc,
    Fok,
    Post,
    Ice,
}

struct Order {
    id: u64,
    trader: u32,
    side: Side,
    kind: Kind,
    price: u64,
    total: u64,
    shown: u64,
    peak: u64,
    seq: u64,
    alive: bool,
}

#[derive(Default)]
struct Level {
    // (slot, seq) entries; an entry is valid only if the order is alive and its seq matches.
    queue: VecDeque<(usize, u64)>,
    count: u64,
    shown: u64,
    total: u64,
    by_trader: HashMap<u32, u64>,
}

#[derive(Default)]
struct Book {
    orders: Vec<Order>,
    index: HashMap<u64, usize>,
    bids: BTreeMap<u64, Level>,
    asks: BTreeMap<u64, Level>,
    seq: u64,
    traders: HashMap<String, u32>,
    out: String,
}

fn crosses(side: Side, limit: Option<u64>, p: u64) -> bool {
    match limit {
        None => true,
        Some(l) => match side {
            Side::Buy => p <= l,
            Side::Sell => p >= l,
        },
    }
}

impl Book {
    fn intern(&mut self, name: &str) -> u32 {
        if let Some(&t) = self.traders.get(name) {
            return t;
        }
        let t = self.traders.len() as u32;
        self.traders.insert(name.to_string(), t);
        t
    }

    fn map_mut(&mut self, side: Side) -> &mut BTreeMap<u64, Level> {
        match side {
            Side::Buy => &mut self.bids,
            Side::Sell => &mut self.asks,
        }
    }

    // Best resting price on the given side (highest bid / lowest ask).
    fn best(&self, side: Side) -> Option<u64> {
        match side {
            Side::Buy => self.bids.last_key_value().map(|(p, _)| *p),
            Side::Sell => self.asks.first_key_value().map(|(p, _)| *p),
        }
    }

    fn add_level(&mut self, side: Side, price: u64, trader: u32, count: u64, shown: u64, total: u64) {
        let l = self.map_mut(side).entry(price).or_default();
        l.count += count;
        l.shown += shown;
        l.total += total;
        if total > 0 {
            *l.by_trader.entry(trader).or_insert(0) += total;
        }
    }

    fn sub_level(&mut self, side: Side, price: u64, trader: u32, count: u64, shown: u64, total: u64) {
        let map = self.map_mut(side);
        let l = map.get_mut(&price).expect("level must exist");
        l.count -= count;
        l.shown -= shown;
        l.total -= total;
        if total > 0 {
            let gone = match l.by_trader.get_mut(&trader) {
                Some(v) => {
                    *v -= total;
                    *v == 0
                }
                None => false,
            };
            if gone {
                l.by_trader.remove(&trader);
            }
        }
        if l.count == 0 {
            map.remove(&price);
        }
    }

    // Puts the order at the back of its price level queue with a fresh sequence number.
    fn enqueue(&mut self, slot: usize) {
        self.seq += 1;
        let seq = self.seq;
        self.orders[slot].seq = seq;
        let side = self.orders[slot].side;
        let price = self.orders[slot].price;
        self.map_mut(side)
            .get_mut(&price)
            .expect("level must exist")
            .queue
            .push_back((slot, seq));
    }

    fn insert_resting(&mut self, slot: usize) {
        let (id, side, price, trader, shown, total) = {
            let o = &self.orders[slot];
            (o.id, o.side, o.price, o.trader, o.shown, o.total)
        };
        self.orders[slot].alive = true;
        self.index.insert(id, slot);
        self.add_level(side, price, trader, 1, shown, total);
        self.enqueue(slot);
    }

    fn remove_resting(&mut self, slot: usize) {
        let (id, side, price, trader, shown, total) = {
            let o = &self.orders[slot];
            (o.id, o.side, o.price, o.trader, o.shown, o.total)
        };
        self.sub_level(side, price, trader, 1, shown, total);
        self.orders[slot].alive = false;
        self.index.remove(&id);
    }

    // Iceberg whose shown part is used up: show the next part and move to the back of the queue.
    fn refresh(&mut self, slot: usize) {
        let (side, price, trader, total, peak) = {
            let o = &self.orders[slot];
            (o.side, o.price, o.trader, o.total, o.peak)
        };
        let shown = total.min(peak);
        self.orders[slot].shown = shown;
        self.add_level(side, price, trader, 0, shown, 0);
        self.enqueue(slot);
    }

    // First valid order in the queue at (side, price), dropping stale entries.
    fn front(&mut self, side: Side, price: u64) -> Option<usize> {
        let map = match side {
            Side::Buy => &mut self.bids,
            Side::Sell => &mut self.asks,
        };
        let orders = &self.orders;
        let l = map.get_mut(&price)?;
        while let Some(&(slot, seq)) = l.queue.front() {
            let o = &orders[slot];
            if o.alive && o.seq == seq {
                return Some(slot);
            }
            l.queue.pop_front();
        }
        None
    }

    // Matches an incoming order against the opposite side. Decrements `rem` by traded quantity.
    fn sweep(&mut self, id: u64, trader: u32, side: Side, limit: Option<u64>, rem: &mut u64) {
        let opp = side.opp();
        while *rem > 0 {
            let price = match self.best(opp) {
                Some(p) => p,
                None => break,
            };
            if !crosses(side, limit, price) {
                break;
            }
            let slot = match self.front(opp, price) {
                Some(s) => s,
                None => break,
            };
            let (oid, otrader, ototal, oshown) = {
                let o = &self.orders[slot];
                (o.id, o.trader, o.total, o.shown)
            };
            if otrader == trader {
                self.remove_resting(slot);
                writeln!(self.out, "X {} {}", oid, ototal).unwrap();
                continue;
            }
            let q = (*rem).min(oshown);
            *rem -= q;
            writeln!(self.out, "T {} {} {} {}", id, oid, price, q).unwrap();
            self.sub_level(opp, price, otrader, 0, q, q);
            self.orders[slot].shown -= q;
            self.orders[slot].total -= q;
            if self.orders[slot].total == 0 {
                self.remove_resting(slot);
            } else if self.orders[slot].shown == 0 {
                self.refresh(slot);
            }
        }
    }

    // FOK feasibility: total hidden+shown quantity at crossing prices, excluding the same trader.
    fn fok_ok(&self, side: Side, trader: u32, limit: u64, qty: u64) -> bool {
        let mut sum: u64 = 0;
        match side {
            Side::Buy => {
                for (_, l) in self.asks.range(..=limit) {
                    sum += l.total - l.by_trader.get(&trader).copied().unwrap_or(0);
                    if sum >= qty {
                        return true;
                    }
                }
            }
            Side::Sell => {
                for (_, l) in self.bids.range(limit..).rev() {
                    sum += l.total - l.by_trader.get(&trader).copied().unwrap_or(0);
                    if sum >= qty {
                        return true;
                    }
                }
            }
        }
        sum >= qty
    }

    // Handles an incoming order (NEW, or a MOD that loses its place). The id must not be resting.
    #[allow(clippy::too_many_arguments)]
    fn submit(&mut self, id: u64, trader: u32, side: Side, kind: Kind, price: u64, qty: u64, peak: u64) {
        let limit = if kind == Kind::Mkt { None } else { Some(price) };
        match kind {
            Kind::Post => {
                if let Some(bp) = self.best(side.opp()) {
                    if crosses(side, limit, bp) {
                        writeln!(self.out, "K {}", id).unwrap();
                        return;
                    }
                }
            }
            Kind::Fok => {
                if !self.fok_ok(side, trader, price, qty) {
                    writeln!(self.out, "K {}", id).unwrap();
                    return;
                }
            }
            _ => {}
        }

        let mut rem = qty;
        self.sweep(id, trader, side, limit, &mut rem);

        match kind {
            Kind::Lim | Kind::Post | Kind::Ice => {
                if rem > 0 {
                    let shown = if kind == Kind::Ice { rem.min(peak) } else { rem };
                    let slot = self.orders.len();
                    self.orders.push(Order {
                        id,
                        trader,
                        side,
                        kind,
                        price,
                        total: rem,
                        shown,
                        peak,
                        seq: 0,
                        alive: false,
                    });
                    self.insert_resting(slot);
                    writeln!(self.out, "R {} {}", id, rem).unwrap();
                }
            }
            Kind::Mkt | Kind::Ioc => {
                if rem > 0 {
                    writeln!(self.out, "D {} {}", id, rem).unwrap();
                }
            }
            Kind::Fok => {}
        }
    }

    #[allow(clippy::too_many_arguments)]
    fn new_order(&mut self, id: u64, trader_name: &str, side: Side, kind: Kind, price: u64, qty: u64, peak: u64) {
        if self.index.contains_key(&id) {
            writeln!(self.out, "E {}", id).unwrap();
            return;
        }
        let trader = self.intern(trader_name);
        self.submit(id, trader, side, kind, price, qty, peak);
    }

    fn cancel(&mut self, id: u64) {
        match self.index.get(&id).copied() {
            Some(slot) => {
                let rem = self.orders[slot].total;
                self.remove_resting(slot);
                writeln!(self.out, "C {} {}", id, rem).unwrap();
            }
            None => {
                writeln!(self.out, "E {}", id).unwrap();
            }
        }
    }

    fn modify(&mut self, id: u64, price: u64, qty: u64) {
        let slot = match self.index.get(&id).copied() {
            Some(s) => s,
            None => {
                writeln!(self.out, "E {}", id).unwrap();
                return;
            }
        };
        let (side, trader, kind, oprice, ototal, oshown, opeak) = {
            let o = &self.orders[slot];
            (o.side, o.trader, o.kind, o.price, o.total, o.shown, o.peak)
        };
        if price == oprice && qty <= ototal {
            // Keeps its place. Hidden part is reduced first, then the shown part: shown' = min(shown, qty).
            let nshown = oshown.min(qty);
            self.sub_level(side, oprice, trader, 0, oshown, ototal);
            self.add_level(side, oprice, trader, 0, nshown, qty);
            self.orders[slot].shown = nshown;
            self.orders[slot].total = qty;
            writeln!(self.out, "M {} {}", id, qty).unwrap();
        } else {
            self.remove_resting(slot);
            let peak = if kind == Kind::Ice { opeak.min(qty) } else { 0 };
            self.submit(id, trader, side, kind, price, qty, peak);
        }
    }

    fn top(&mut self, n: usize) {
        self.out.push_str("TOP");
        for (p, l) in self.bids.iter().rev().take(n) {
            write!(self.out, " {}:{}:{}", p, l.shown, l.count).unwrap();
        }
        self.out.push_str(" |");
        for (p, l) in self.asks.iter().take(n) {
            write!(self.out, " {}:{}:{}", p, l.shown, l.count).unwrap();
        }
        self.out.push('\n');
    }
}

fn num(s: Option<&str>) -> u64 {
    s.and_then(|x| x.parse().ok()).unwrap_or(0)
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).expect("read stdin");
    let mut lines = input
        .lines()
        .map(|l| l.trim())
        .filter(|l| !l.is_empty());

    let n: usize = match lines.next() {
        Some(t) => t.parse().unwrap_or(0),
        None => return,
    };

    let mut book = Book::default();
    for line in lines.take(n) {
        let mut it = line.split_ascii_whitespace();
        match it.next() {
            Some("NEW") => {
                let id = num(it.next());
                let trader = it.next().unwrap_or("");
                let side = match it.next() {
                    Some("B") => Side::Buy,
                    _ => Side::Sell,
                };
                let kind = match it.next() {
                    Some("MKT") => Kind::Mkt,
                    Some("IOC") => Kind::Ioc,
                    Some("FOK") => Kind::Fok,
                    Some("POST") => Kind::Post,
                    Some("ICE") => Kind::Ice,
                    _ => Kind::Lim,
                };
                let price = num(it.next());
                let qty = num(it.next());
                let peak = match it.next() {
                    Some(x) => x.parse().unwrap_or(qty),
                    None => qty,
                };
                book.new_order(id, trader, side, kind, price, qty, peak);
            }
            Some("CXL") => {
                let id = num(it.next());
                book.cancel(id);
            }
            Some("MOD") => {
                let id = num(it.next());
                let price = num(it.next());
                let qty = num(it.next());
                book.modify(id, price, qty);
            }
            Some("TOP") => {
                let k = num(it.next()) as usize;
                book.top(k);
            }
            _ => {}
        }
    }

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    io::Write::write_all(&mut lock, book.out.as_bytes()).expect("write stdout");
    io::Write::flush(&mut lock).ok();
}
