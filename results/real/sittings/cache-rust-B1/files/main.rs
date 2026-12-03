use std::cmp::Reverse;
use std::collections::{BTreeSet, BinaryHeap, HashMap};
use std::io::{self, Read, Write};

// One cache entry. `count`/`base` are the stored (un-faded) use count and the
// base time it refers to; the faded count at time t is count >> ((t-base)/W).
struct Entry {
    key: String,
    size: u64,
    expiry: Option<u64>,
    count: u64,
    base: u64,
    last: u64,
    pinned: bool,
    order: u64,
    alive: bool,
    // Whether (count, last, order, id) is currently stored in `set`.
    in_set: bool,
    // Time of the pending halving event for this entry (u64::MAX = none).
    next_event: u64,
}

struct Cache {
    w: u64,
    cap: u64,
    entries: Vec<Entry>,
    map: HashMap<String, usize>,
    // Eviction order of live, unpinned entries: (count, last, order, id).
    // The first element is the next entry to evict.
    set: BTreeSet<(u64, u64, u64, usize)>,
    // (expiry time, id) for entries that have an expiry.
    expiries: BTreeSet<(u64, usize)>,
    // Halving events: (time, id). Only events whose time matches the entry's
    // `next_event` are valid; the others are stale and skipped.
    events: BinaryHeap<Reverse<(u64, usize)>>,
    total: u64,
    pinned_count: u64,
    pinned_bytes: u64,
    next_order: u64,
    hits: u64,
    misses: u64,
    evicted: u64,
    expired: u64,
}

fn num(s: &str) -> u64 {
    s.parse().unwrap()
}

impl Cache {
    fn new(w: u64, cap: u64) -> Self {
        Cache {
            w,
            cap,
            entries: Vec::new(),
            map: HashMap::new(),
            set: BTreeSet::new(),
            expiries: BTreeSet::new(),
            events: BinaryHeap::new(),
            total: 0,
            pinned_count: 0,
            pinned_bytes: 0,
            next_order: 1,
            hits: 0,
            misses: 0,
            evicted: 0,
            expired: 0,
        }
    }

    // Remove entry from the eviction set (using the key it was stored with).
    fn detach(&mut self, id: usize) {
        let e = &mut self.entries[id];
        if e.in_set {
            e.in_set = false;
            let k = (e.count, e.last, e.order, id);
            self.set.remove(&k);
        }
    }

    // Insert entry into the eviction set if it is live and unpinned.
    fn attach(&mut self, id: usize) {
        let e = &mut self.entries[id];
        if e.alive && !e.pinned && !e.in_set {
            e.in_set = true;
            let k = (e.count, e.last, e.order, id);
            self.set.insert(k);
        }
    }

    // Schedule the next halving of this entry at base + W (if its count is non-zero).
    fn schedule(&mut self, id: usize) {
        let w = self.w;
        let e = &mut self.entries[id];
        if e.alive && e.count > 0 {
            let when = e.base + w;
            e.next_event = when;
            self.events.push(Reverse((when, id)));
        } else {
            e.next_event = u64::MAX;
        }
    }

    // Halve the count once per full W since base, and move base forward.
    fn fade(&mut self, id: usize, t: u64) {
        let w = self.w;
        let e = &mut self.entries[id];
        let k = (t - e.base) / w;
        if k > 0 {
            e.count = if k >= 64 { 0 } else { e.count >> k };
            e.base += k * w;
        }
    }

    // A use of the entry at time t (GET hit, or SET on an existing key).
    fn use_entry(&mut self, id: usize, t: u64) {
        self.detach(id);
        self.fade(id, t);
        {
            let e = &mut self.entries[id];
            e.count += 1;
            e.last = t;
        }
        self.schedule(id);
        self.attach(id);
    }

    // Apply all halving events due at or before t. Afterwards the stored counts
    // equal the counts faded at time t, so `set` is in correct eviction order.
    fn process_events(&mut self, t: u64) {
        loop {
            let when = match self.events.peek() {
                Some(r) => r.0 .0,
                None => break,
            };
            if when > t {
                break;
            }
            let (_, id) = self.events.pop().unwrap().0;
            if !(self.entries[id].alive && self.entries[id].next_event == when) {
                continue;
            }
            self.detach(id);
            {
                let e = &mut self.entries[id];
                e.count >>= 1;
                e.base = when;
            }
            self.schedule(id);
            self.attach(id);
        }
    }

    // Remove entries whose expiry time is at or before t.
    fn expire(&mut self, t: u64) {
        loop {
            let first = self.expiries.first().copied();
            match first {
                Some((ex, id)) if ex <= t => {
                    self.kill(id);
                    self.expired += 1;
                }
                _ => break,
            }
        }
    }

    // Remove a live entry from every structure. Returns its key.
    fn kill(&mut self, id: usize) -> String {
        self.detach(id);
        let (size, pinned, expiry) = {
            let e = &self.entries[id];
            (e.size, e.pinned, e.expiry)
        };
        if let Some(ex) = expiry {
            self.expiries.remove(&(ex, id));
        }
        let key = std::mem::take(&mut self.entries[id].key);
        self.map.remove(&key);
        self.total -= size;
        if pinned {
            self.pinned_count -= 1;
            self.pinned_bytes -= size;
        }
        let e = &mut self.entries[id];
        e.alive = false;
        e.expiry = None;
        e.next_event = u64::MAX;
        key
    }

    fn set_expiry(&mut self, id: usize, new: Option<u64>) {
        if let Some(old) = self.entries[id].expiry {
            self.expiries.remove(&(old, id));
        }
        self.entries[id].expiry = new;
        if let Some(ex) = new {
            self.expiries.insert((ex, id));
        }
    }

    fn set_pinned(&mut self, id: usize, p: bool) {
        self.detach(id);
        let (size, was) = {
            let e = &self.entries[id];
            (e.size, e.pinned)
        };
        if was != p {
            if p {
                self.pinned_count += 1;
                self.pinned_bytes += size;
            } else {
                self.pinned_count -= 1;
                self.pinned_bytes -= size;
            }
            self.entries[id].pinned = p;
        }
        self.attach(id);
    }

    fn op_set(&mut self, t: u64, key: &str, size: u64, ttl: Option<u64>, out: &mut String) {
        let existing = self.map.get(key).copied();
        let old_size = existing.map_or(0, |id| self.entries[id].size);
        let ex_pinned = existing.map_or(false, |id| self.entries[id].pinned);

        // Bytes that can never be evicted (pinned entries, excluding the key itself).
        let nonevict = self.pinned_bytes - if ex_pinned { old_size } else { 0 };
        if nonevict + size > self.cap {
            out.push_str("REJECT\n");
            return;
        }

        let mut evicted_keys: Vec<String> = Vec::new();
        if self.total - old_size + size > self.cap {
            if let Some(id) = existing {
                self.detach(id);
            }
            while self.total - old_size + size > self.cap {
                let (_, _, _, vid) = *self.set.first().expect("feasibility checked");
                let k = self.kill(vid);
                evicted_keys.push(k);
                self.evicted += 1;
            }
            if let Some(id) = existing {
                self.attach(id);
            }
        }

        match existing {
            Some(id) => {
                self.detach(id);
                self.total = self.total - old_size + size;
                if ex_pinned {
                    self.pinned_bytes = self.pinned_bytes - old_size + size;
                }
                self.entries[id].size = size;
                self.set_expiry(id, ttl.map(|x| t + x));
                self.use_entry(id, t);
            }
            None => {
                let id = self.entries.len();
                self.entries.push(Entry {
                    key: key.to_string(),
                    size,
                    expiry: None,
                    count: 1,
                    base: t,
                    last: t,
                    pinned: false,
                    order: self.next_order,
                    alive: true,
                    in_set: false,
                    next_event: u64::MAX,
                });
                self.next_order += 1;
                self.map.insert(key.to_string(), id);
                self.total += size;
                self.set_expiry(id, ttl.map(|x| t + x));
                self.schedule(id);
                self.attach(id);
            }
        }

        out.push_str("OK");
        for k in evicted_keys {
            out.push(' ');
            out.push_str(&k);
        }
        out.push('\n');
    }

    fn op_rename(&mut self, old: &str, new: &str) -> bool {
        let id = match self.map.get(old).copied() {
            Some(id) => id,
            None => return false,
        };
        if old == new {
            return true;
        }
        let other = self.map.get(new).copied();
        if let Some(o) = other {
            self.kill(o);
        }
        self.map.remove(old);
        self.entries[id].key = new.to_string();
        self.map.insert(new.to_string(), id);
        true
    }

    fn op_dump(&self, n: usize, out: &mut String) {
        out.push_str("DUMP");
        for &(c, _, _, id) in self.set.iter().take(n) {
            out.push(' ');
            out.push_str(&self.entries[id].key);
            out.push(':');
            out.push_str(&c.to_string());
        }
        out.push('\n');
    }
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).unwrap();
    let mut lines = input.lines().filter(|l| !l.trim().is_empty());

    let header = match lines.next() {
        Some(h) => h,
        None => return,
    };
    let hv: Vec<u64> = header.split_whitespace().map(num).collect();
    let n = hv[0] as usize;
    let cap = hv[1];
    let w = hv[2];

    let mut cache = Cache::new(w, cap);
    let mut out = String::new();
    let mut done = 0usize;

    for line in lines {
        if done >= n {
            break;
        }
        let toks: Vec<&str> = line.split_whitespace().collect();
        if toks.len() < 2 {
            continue;
        }
        done += 1;
        let t = num(toks[0]);
        cache.expire(t);
        cache.process_events(t);

        match toks[1] {
            "SET" => {
                let key = toks[2];
                let size = num(toks[3]);
                let ttl = toks.get(4).map(|s| num(s));
                cache.op_set(t, key, size, ttl, &mut out);
            }
            "GET" => {
                let key = toks[2];
                match cache.map.get(key).copied() {
                    Some(id) => {
                        cache.use_entry(id, t);
                        cache.hits += 1;
                        let size = cache.entries[id].size;
                        out.push_str(&format!("HIT {}\n", size));
                    }
                    None => {
                        cache.misses += 1;
                        out.push_str("MISS\n");
                    }
                }
            }
            "TOUCH" => {
                let key = toks[2];
                let ttl = num(toks[3]);
                match cache.map.get(key).copied() {
                    Some(id) => {
                        let new = if ttl == 0 { None } else { Some(t + ttl) };
                        cache.set_expiry(id, new);
                        out.push_str("OK\n");
                    }
                    None => out.push_str("MISS\n"),
                }
            }
            "DEL" => {
                let key = toks[2];
                match cache.map.get(key).copied() {
                    Some(id) => {
                        cache.kill(id);
                        out.push_str("OK\n");
                    }
                    None => out.push_str("MISS\n"),
                }
            }
            "PIN" | "UNPIN" => {
                let key = toks[2];
                match cache.map.get(key).copied() {
                    Some(id) => {
                        cache.set_pinned(id, toks[1] == "PIN");
                        out.push_str("OK\n");
                    }
                    None => out.push_str("MISS\n"),
                }
            }
            "RENAME" => {
                if cache.op_rename(toks[2], toks[3]) {
                    out.push_str("OK\n");
                } else {
                    out.push_str("MISS\n");
                }
            }
            "STAT" => {
                out.push_str(&format!(
                    "{} {} {} {} {} {} {}\n",
                    cache.map.len(),
                    cache.total,
                    cache.pinned_count,
                    cache.hits,
                    cache.misses,
                    cache.evicted,
                    cache.expired
                ));
            }
            "DUMP" => {
                let k = num(toks[2]) as usize;
                cache.op_dump(k, &mut out);
            }
            _ => {}
        }
    }

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    lock.write_all(out.as_bytes()).unwrap();
    lock.flush().unwrap();
}
