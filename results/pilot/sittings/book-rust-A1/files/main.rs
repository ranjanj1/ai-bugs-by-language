use std::collections::{BTreeSet, HashMap};
use std::io::{self, BufWriter, Read, Write};

const NIL: u32 = u32::MAX;

#[derive(Clone, Copy, PartialEq, Eq)]
enum Typ {
    Lim,
    Mkt,
    Ioc,
    Fok,
    Post,
    Ice,
}

#[derive(Clone, Copy)]
enum Cmd {
    New {
        id: u64,
        trader: u32,
        side: usize,
        typ: Typ,
        price: u64,
        qty: u64,
        peak: u64,
    },
    Cxl {
        id: u64,
    },
    Mod {
        id: u64,
        price: u64,
        qty: u64,
    },
    Top {
        n: usize,
    },
}

#[derive(Clone, Copy)]
struct Order {
    id: u64,
    trader: u32,
    side: usize,
    typ: Typ,
    pi: usize,
    shown: u64,
    hidden: u64,
    peak: u64,
    prev: u32,
    next: u32,
}

#[derive(Clone, Copy)]
struct Level {
    head: u32,
    tail: u32,
    shown: u64,
    count: u64,
}

#[derive(Clone, Copy)]
struct Node {
    sum: u64,
    l: u32,
    r: u32,
}

// A set of sparse segment trees over the compressed price indices.
// Node 0 is the null node (sum 0, children 0).
struct Trees {
    m: usize,
    nodes: Vec<Node>,
}

impl Trees {
    fn new_node(&mut self) -> u32 {
        self.nodes.push(Node { sum: 0, l: 0, r: 0 });
        (self.nodes.len() - 1) as u32
    }

    // delta is applied with wrapping arithmetic (negative = wrapping_neg)
    fn add(&mut self, root: u32, idx: usize, delta: u64) {
        let mut node = root as usize;
        let mut lo = 0usize;
        let mut hi = self.m;
        loop {
            self.nodes[node].sum = self.nodes[node].sum.wrapping_add(delta);
            if hi - lo <= 1 {
                break;
            }
            let mid = (lo + hi) / 2;
            if idx < mid {
                let mut c = self.nodes[node].l;
                if c == 0 {
                    c = self.new_node();
                    self.nodes[node].l = c;
                }
                node = c as usize;
                hi = mid;
            } else {
                let mut c = self.nodes[node].r;
                if c == 0 {
                    c = self.new_node();
                    self.nodes[node].r = c;
                }
                node = c as usize;
                lo = mid;
            }
        }
    }

    // sum over indices < cnt
    fn prefix(&self, root: u32, cnt: usize) -> u64 {
        if cnt == 0 {
            return 0;
        }
        if cnt >= self.m {
            return self.nodes[root as usize].sum;
        }
        let mut node = root as usize;
        let mut lo = 0usize;
        let mut hi = self.m;
        let mut res = 0u64;
        while node != 0 && hi - lo > 1 {
            let mid = (lo + hi) / 2;
            let nd = self.nodes[node];
            if cnt <= mid {
                node = nd.l as usize;
                hi = mid;
            } else {
                res += self.nodes[nd.l as usize].sum;
                node = nd.r as usize;
                lo = mid;
            }
        }
        res + self.nodes[node].sum
    }

    fn total(&self, root: u32) -> u64 {
        self.nodes[root as usize].sum
    }
}

struct Book<W: Write> {
    out: W,
    prices: Vec<u64>,
    orders: Vec<Order>,
    free: Vec<u32>,
    ids: HashMap<u64, u32>,
    levels: [Vec<Level>; 2],
    active: [BTreeSet<u32>; 2],
    trees: Trees,
    global: [u32; 2],
    by_trader: Vec<[u32; 2]>,
}

impl<W: Write> Book<W> {
    fn best(&self, side: usize) -> Option<usize> {
        let r = if side == 0 {
            self.active[0].last()
        } else {
            self.active[1].first()
        };
        r.map(|&x| x as usize)
    }

    fn change_total(&mut self, trader: u32, side: usize, pi: usize, delta: u64) {
        let g = self.global[side];
        self.trees.add(g, pi, delta);
        let t = self.by_trader[trader as usize][side];
        self.trees.add(t, pi, delta);
    }

    // Append slot to the back of its level's queue (links only).
    fn link_back(&mut self, slot: u32) {
        let (side, pi) = {
            let o = &self.orders[slot as usize];
            (o.side, o.pi)
        };
        let tail = self.levels[side][pi].tail;
        {
            let o = &mut self.orders[slot as usize];
            o.prev = tail;
            o.next = NIL;
        }
        if tail == NIL {
            self.levels[side][pi].head = slot;
        } else {
            self.orders[tail as usize].next = slot;
        }
        self.levels[side][pi].tail = slot;
    }

    fn unlink(&mut self, slot: u32) {
        let o = self.orders[slot as usize];
        if o.prev == NIL {
            self.levels[o.side][o.pi].head = o.next;
        } else {
            self.orders[o.prev as usize].next = o.next;
        }
        if o.next == NIL {
            self.levels[o.side][o.pi].tail = o.prev;
        } else {
            self.orders[o.next as usize].prev = o.prev;
        }
    }

    // Remove a resting order entirely; returns its record.
    fn remove(&mut self, slot: u32) -> Order {
        let o = self.orders[slot as usize];
        self.unlink(slot);
        let lv = &mut self.levels[o.side][o.pi];
        lv.shown -= o.shown;
        lv.count -= 1;
        if lv.count == 0 {
            self.active[o.side].remove(&(o.pi as u32));
        }
        let rem = o.shown + o.hidden;
        if rem > 0 {
            self.change_total(o.trader, o.side, o.pi, rem.wrapping_neg());
        }
        self.ids.remove(&o.id);
        self.free.push(slot);
        o
    }

    fn rest(&mut self, id: u64, trader: u32, side: usize, typ: Typ, pi: usize, qty: u64, peak: u64) {
        let shown = qty.min(peak);
        let o = Order {
            id,
            trader,
            side,
            typ,
            pi,
            shown,
            hidden: qty - shown,
            peak,
            prev: NIL,
            next: NIL,
        };
        let slot = match self.free.pop() {
            Some(s) => {
                self.orders[s as usize] = o;
                s
            }
            None => {
                self.orders.push(o);
                (self.orders.len() - 1) as u32
            }
        };
        self.link_back(slot);
        let lv = &mut self.levels[side][pi];
        lv.shown += shown;
        lv.count += 1;
        if lv.count == 1 {
            self.active[side].insert(pi as u32);
        }
        self.change_total(trader, side, pi, qty);
        self.ids.insert(id, slot);
    }

    fn submit(
        &mut self,
        id: u64,
        trader: u32,
        side: usize,
        typ: Typ,
        pi: usize,
        qty: u64,
        peak: u64,
    ) -> io::Result<()> {
        let opp = 1 - side;
        let crosses = |b: usize| -> bool {
            if typ == Typ::Mkt {
                true
            } else if side == 0 {
                b <= pi
            } else {
                b >= pi
            }
        };
        if typ == Typ::Post {
            if let Some(b) = self.best(opp) {
                if crosses(b) {
                    return writeln!(self.out, "K {}", id);
                }
            }
        }
        if typ == Typ::Fok {
            let g = self.global[opp];
            let t = self.by_trader[trader as usize][opp];
            let avail = if side == 0 {
                self.trees.prefix(g, pi + 1) - self.trees.prefix(t, pi + 1)
            } else {
                let all = self.trees.total(g) - self.trees.prefix(g, pi);
                let own = self.trees.total(t) - self.trees.prefix(t, pi);
                all - own
            };
            if avail < qty {
                return writeln!(self.out, "K {}", id);
            }
        }
        let mut left = qty;
        while left > 0 {
            let b = match self.best(opp) {
                Some(b) => b,
                None => break,
            };
            if !crosses(b) {
                break;
            }
            let price = self.prices[b];
            while left > 0 {
                let slot = self.levels[opp][b].head;
                if slot == NIL {
                    break;
                }
                let o = self.orders[slot as usize];
                if o.trader == trader {
                    writeln!(self.out, "X {} {}", o.id, o.shown + o.hidden)?;
                    self.remove(slot);
                    continue;
                }
                let t = left.min(o.shown);
                writeln!(self.out, "T {} {} {} {}", id, o.id, price, t)?;
                left -= t;
                self.levels[opp][b].shown -= t;
                self.orders[slot as usize].shown -= t;
                self.change_total(o.trader, opp, b, t.wrapping_neg());
                if t == o.shown {
                    if o.hidden > 0 {
                        let s = o.peak.min(o.hidden);
                        {
                            let r = &mut self.orders[slot as usize];
                            r.shown = s;
                            r.hidden -= s;
                        }
                        self.levels[opp][b].shown += s;
                        if o.next != NIL {
                            self.unlink(slot);
                            self.link_back(slot);
                        }
                    } else {
                        self.remove(slot);
                    }
                }
            }
        }
        if left > 0 {
            match typ {
                Typ::Lim | Typ::Post | Typ::Ice => {
                    self.rest(id, trader, side, typ, pi, left, peak);
                    writeln!(self.out, "R {} {}", id, left)?;
                }
                Typ::Mkt | Typ::Ioc | Typ::Fok => {
                    writeln!(self.out, "D {} {}", id, left)?;
                }
            }
        }
        Ok(())
    }

    fn price_index(&self, price: u64) -> usize {
        self.prices.binary_search(&price).unwrap_or(0)
    }

    fn run(&mut self, c: Cmd) -> io::Result<()> {
        match c {
            Cmd::New {
                id,
                trader,
                side,
                typ,
                price,
                qty,
                peak,
            } => {
                if self.ids.contains_key(&id) {
                    return writeln!(self.out, "E {}", id);
                }
                let pi = self.price_index(price);
                self.submit(id, trader, side, typ, pi, qty, peak)
            }
            Cmd::Cxl { id } => match self.ids.get(&id).copied() {
                None => writeln!(self.out, "E {}", id),
                Some(slot) => {
                    let o = self.remove(slot);
                    writeln!(self.out, "C {} {}", id, o.shown + o.hidden)
                }
            },
            Cmd::Mod { id, price, qty } => {
                let slot = match self.ids.get(&id).copied() {
                    None => return writeln!(self.out, "E {}", id),
                    Some(s) => s,
                };
                let pi = self.price_index(price);
                let o = self.orders[slot as usize];
                let rem = o.shown + o.hidden;
                if pi == o.pi && qty <= rem {
                    let cut = rem - qty;
                    let from_hidden = cut.min(o.hidden);
                    let from_shown = cut - from_hidden;
                    {
                        let r = &mut self.orders[slot as usize];
                        r.hidden -= from_hidden;
                        r.shown -= from_shown;
                    }
                    self.levels[o.side][o.pi].shown -= from_shown;
                    if cut > 0 {
                        self.change_total(o.trader, o.side, o.pi, cut.wrapping_neg());
                    }
                    writeln!(self.out, "M {} {}", id, qty)
                } else {
                    self.remove(slot);
                    let peak = if o.typ == Typ::Ice {
                        o.peak.min(qty)
                    } else {
                        u64::MAX
                    };
                    self.submit(id, o.trader, o.side, o.typ, pi, qty, peak)
                }
            }
            Cmd::Top { n } => {
                self.out.write_all(b"TOP")?;
                for &pi in self.active[0].iter().rev().take(n) {
                    let lv = self.levels[0][pi as usize];
                    write!(
                        self.out,
                        " {}:{}:{}",
                        self.prices[pi as usize], lv.shown, lv.count
                    )?;
                }
                self.out.write_all(b" |")?;
                for &pi in self.active[1].iter().take(n) {
                    let lv = self.levels[1][pi as usize];
                    write!(
                        self.out,
                        " {}:{}:{}",
                        self.prices[pi as usize], lv.shown, lv.count
                    )?;
                }
                self.out.write_all(b"\n")
            }
        }
    }
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).unwrap();
    let mut it = input.split_ascii_whitespace();
    let n: usize = it.next().unwrap().parse().unwrap();

    let mut cmds: Vec<Cmd> = Vec::with_capacity(n);
    let mut prices: Vec<u64> = Vec::with_capacity(n + 1);
    prices.push(0);
    let mut traders: HashMap<&str, u32> = HashMap::new();

    for _ in 0..n {
        let kind = match it.next() {
            Some(k) => k,
            None => break,
        };
        match kind {
            "NEW" => {
                let id: u64 = it.next().unwrap().parse().unwrap();
                let name = it.next().unwrap();
                let next_id = traders.len() as u32;
                let trader = *traders.entry(name).or_insert(next_id);
                let side = if it.next().unwrap() == "B" { 0 } else { 1 };
                let typ = match it.next().unwrap() {
                    "LIM" => Typ::Lim,
                    "MKT" => Typ::Mkt,
                    "IOC" => Typ::Ioc,
                    "FOK" => Typ::Fok,
                    "POST" => Typ::Post,
                    _ => Typ::Ice,
                };
                let price: u64 = it.next().unwrap().parse().unwrap();
                let qty: u64 = it.next().unwrap().parse().unwrap();
                let peak: u64 = if typ == Typ::Ice {
                    it.next().unwrap().parse().unwrap()
                } else {
                    u64::MAX
                };
                prices.push(price);
                cmds.push(Cmd::New {
                    id,
                    trader,
                    side,
                    typ,
                    price,
                    qty,
                    peak,
                });
            }
            "CXL" => {
                let id: u64 = it.next().unwrap().parse().unwrap();
                cmds.push(Cmd::Cxl { id });
            }
            "MOD" => {
                let id: u64 = it.next().unwrap().parse().unwrap();
                let price: u64 = it.next().unwrap().parse().unwrap();
                let qty: u64 = it.next().unwrap().parse().unwrap();
                prices.push(price);
                cmds.push(Cmd::Mod { id, price, qty });
            }
            _ => {
                let k: usize = it.next().unwrap().parse().unwrap();
                cmds.push(Cmd::Top { n: k });
            }
        }
    }

    prices.sort_unstable();
    prices.dedup();
    let m = prices.len();

    let mut trees = Trees {
        m,
        nodes: vec![Node { sum: 0, l: 0, r: 0 }],
    };
    let global = [trees.new_node(), trees.new_node()];
    let mut by_trader: Vec<[u32; 2]> = Vec::with_capacity(traders.len());
    for _ in 0..traders.len() {
        let a = trees.new_node();
        let b = trees.new_node();
        by_trader.push([a, b]);
    }

    let empty = Level {
        head: NIL,
        tail: NIL,
        shown: 0,
        count: 0,
    };
    let stdout = io::stdout();
    let mut book = Book {
        out: BufWriter::with_capacity(1 << 18, stdout.lock()),
        prices,
        orders: Vec::new(),
        free: Vec::new(),
        ids: HashMap::new(),
        levels: [vec![empty; m], vec![empty; m]],
        active: [BTreeSet::new(), BTreeSet::new()],
        trees,
        global,
        by_trader,
    };
    for c in cmds {
        book.run(c).unwrap();
    }
    book.out.flush().unwrap();
}
