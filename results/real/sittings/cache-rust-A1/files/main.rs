use std::cmp::Reverse;
use std::collections::{BTreeSet, BinaryHeap, HashMap};
use std::io::{self, Read};

// One cache entry. `o` (the order number) doubles as the entry id everywhere.
struct Entry {
    key: String,
    size: u64,
    expiry: Option<u64>,
    count: u64, // stored use count, faded up to the last fade/halving event
    base: u64,  // base time of the use count (always on the halving grid)
    last: u64,  // time of last use
    pinned: bool,
    alive: bool,
    ver: u64, // bumped whenever the pending halving event is rescheduled
}

struct Cache {
    cap: u64,
    w: u64,
    // index = order number; index 0 is a dummy
    entries: Vec<Entry>,
    keymap: HashMap<String, usize>,
    // eviction order for unpinned entries: (count, last, order)
    // Invariant: stored counts are faded to the current time, because all
    // halving events <= current time are processed before each command.
    evict_set: BTreeSet<(u64, u64, usize)>,
    // (expiry, order) for entries that have an expiry
    expiry_set: BTreeSet<(u64, usize)>,
    // pending halvings: (time, order, version)
    events: BinaryHeap<Reverse<(u64, usize, u64)>>,
    total: u64,
    pinned_bytes: u64,
    pinned_count: u64,
    hits: u64,
    misses: u64,
    evicted: u64,
    expired: u64,
}

impl Cache {
    fn new(cap: u64, w: u64) -> Cache {
        let dummy = Entry {
            key: String::new(),
            size: 0,
            expiry: None,
            count: 0,
            base: 0,
            last: 0,
            pinned: false,
            alive: false,
            ver: 0,
        };
        Cache {
            cap,
            w,
            entries: vec![dummy],
            keymap: HashMap::new(),
            evict_set: BTreeSet::new(),
            expiry_set: BTreeSet::new(),
            events: BinaryHeap::new(),
            total: 0,
            pinned_bytes: 0,
            pinned_count: 0,
            hits: 0,
            misses: 0,
            evicted: 0,
            expired: 0,
        }
    }

    // Remove entry from the eviction order (if it is there).
    fn detach(&mut self, o: usize) {
        let (alive, pinned, count, last) = {
            let e = &self.entries[o];
            (e.alive, e.pinned, e.count, e.last)
        };
        if alive && !pinned {
            self.evict_set.remove(&(count, last, o));
        }
    }

    // Insert entry into the eviction order (if it belongs there).
    fn attach(&mut self, o: usize) {
        let (alive, pinned, count, last) = {
            let e = &self.entries[o];
            (e.alive, e.pinned, e.count, e.last)
        };
        if alive && !pinned {
            self.evict_set.insert((count, last, o));
        }
    }

    // Schedule the next halving: at base + W, if the count is nonzero.
    fn schedule(&mut self, o: usize) {
        let w = self.w;
        self.entries[o].ver += 1;
        let (count, base, ver) = {
            let e = &self.entries[o];
            (e.count, e.base, e.ver)
        };
        if count > 0 {
            self.events.push(Reverse((base + w, o, ver)));
        }
    }

    // Lazy fade of the use count to time t. Must be called with the entry detached.
    fn fade(&mut self, o: usize, t: u64) {
        let w = self.w;
        let e = &mut self.entries[o];
        if t > e.base {
            let k = (t - e.base) / w;
            if k > 0 {
                e.count = if k >= 64 { 0 } else { e.count >> k };
                e.base += k * w;
            }
        }
    }

    // Process all halving events due at or before t.
    fn process_events(&mut self, t: u64) {
        loop {
            let top = match self.events.peek() {
                Some(&Reverse(x)) => x,
                None => break,
            };
            let (e, o, ver) = top;
            if e > t {
                break;
            }
            self.events.pop();
            let (alive, cur_ver, pinned, old, last) = {
                let en = &self.entries[o];
                (en.alive, en.ver, en.pinned, en.count, en.last)
            };
            if !alive || cur_ver != ver {
                continue;
            }
            let newc = old >> 1;
            if !pinned {
                self.evict_set.remove(&(old, last, o));
            }
            {
                let en = &mut self.entries[o];
                en.count = newc;
                en.base = e;
            }
            if !pinned {
                self.evict_set.insert((newc, last, o));
            }
            if newc > 0 {
                let w = self.w;
                self.events.push(Reverse((e + w, o, ver)));
            }
        }
    }

    // Remove all entries whose expiry is at or before t.
    fn expire(&mut self, t: u64) {
        loop {
            let (ex, o) = match self.expiry_set.first() {
                Some(&x) => x,
                None => break,
            };
            if ex > t {
                break;
            }
            self.remove_entry(o);
            self.expired += 1;
        }
    }

    // Remove an entry from every structure (not counted as evicted or expired).
    fn remove_entry(&mut self, o: usize) {
        self.detach(o);
        let (size, pinned, expiry) = {
            let e = &self.entries[o];
            (e.size, e.pinned, e.expiry)
        };
        if let Some(ex) = expiry {
            self.expiry_set.remove(&(ex, o));
        }
        let key = std::mem::take(&mut self.entries[o].key);
        self.keymap.remove(&key);
        self.entries[o].alive = false;
        self.entries[o].expiry = None;
        self.total -= size;
        if pinned {
            self.pinned_bytes -= size;
            self.pinned_count -= 1;
        }
    }

    // A use (GET-like): fade, count + 1, last = t.
    fn use_entry(&mut self, o: usize, t: u64) {
        self.detach(o);
        self.fade(o, t);
        {
            let e = &mut self.entries[o];
            e.count += 1;
            e.last = t;
        }
        self.attach(o);
        self.schedule(o);
    }

    fn set(&mut self, t: u64, key: &str, size: u64, ttl: Option<u64>, out: &mut String) {
        let existing = self.keymap.get(key).copied();
        let (old_size, old_pinned) = match existing {
            Some(o) => (self.entries[o].size, self.entries[o].pinned),
            None => (0, false),
        };
        let self_ord = existing.unwrap_or(0);
        let old_pinned_bytes = if old_pinned { old_size } else { 0 };
        // Bytes that can never be evicted, not counting this key.
        let pinned_excl = self.pinned_bytes - old_pinned_bytes;
        if pinned_excl + size > self.cap {
            out.push_str("REJECT\n");
            return;
        }
        // Feasible, so evict in order until the new size fits.
        let mut evicted_keys: Vec<String> = Vec::new();
        loop {
            let cur = self.total - old_size;
            if cur + size <= self.cap {
                break;
            }
            let cand = self
                .evict_set
                .iter()
                .find(|&&(_, _, o)| o != self_ord)
                .map(|&(_, _, o)| o);
            let o = match cand {
                Some(o) => o,
                None => break, // unreachable after the feasibility check
            };
            evicted_keys.push(self.entries[o].key.clone());
            self.remove_entry(o);
            self.evicted += 1;
        }
        out.push_str("OK");
        for k in &evicted_keys {
            out.push(' ');
            out.push_str(k);
        }
        out.push('\n');

        match existing {
            Some(o) => {
                self.detach(o);
                self.total = self.total - old_size + size;
                if old_pinned {
                    self.pinned_bytes = self.pinned_bytes - old_size + size;
                }
                let old_exp = self.entries[o].expiry;
                if let Some(ex) = old_exp {
                    self.expiry_set.remove(&(ex, o));
                }
                let new_exp = ttl.map(|d| t + d);
                if let Some(ex) = new_exp {
                    self.expiry_set.insert((ex, o));
                }
                {
                    let e = &mut self.entries[o];
                    e.size = size;
                    e.expiry = new_exp;
                }
                self.fade(o, t);
                {
                    let e = &mut self.entries[o];
                    e.count += 1;
                    e.last = t;
                }
                self.attach(o);
                self.schedule(o);
            }
            None => {
                let o = self.entries.len();
                let new_exp = ttl.map(|d| t + d);
                self.entries.push(Entry {
                    key: key.to_string(),
                    size,
                    expiry: new_exp,
                    count: 1,
                    base: t,
                    last: t,
                    pinned: false,
                    alive: true,
                    ver: 0,
                });
                self.keymap.insert(key.to_string(), o);
                self.total += size;
                if let Some(ex) = new_exp {
                    self.expiry_set.insert((ex, o));
                }
                self.attach(o);
                self.schedule(o);
            }
        }
    }

    fn get(&mut self, t: u64, key: &str, out: &mut String) {
        let existing = self.keymap.get(key).copied();
        match existing {
            Some(o) => {
                self.use_entry(o, t);
                self.hits += 1;
                let size = self.entries[o].size;
                out.push_str(&format!("HIT {}\n", size));
            }
            None => {
                self.misses += 1;
                out.push_str("MISS\n");
            }
        }
    }

    fn touch(&mut self, t: u64, key: &str, ttl: u64, out: &mut String) {
        let existing = self.keymap.get(key).copied();
        let o = match existing {
            Some(o) => o,
            None => {
                out.push_str("MISS\n");
                return;
            }
        };
        let old_exp = self.entries[o].expiry;
        if let Some(ex) = old_exp {
            self.expiry_set.remove(&(ex, o));
        }
        let new_exp = if ttl == 0 { None } else { Some(t + ttl) };
        if let Some(ex) = new_exp {
            self.expiry_set.insert((ex, o));
        }
        self.entries[o].expiry = new_exp;
        out.push_str("OK\n");
    }

    fn del(&mut self, key: &str, out: &mut String) {
        let existing = self.keymap.get(key).copied();
        match existing {
            Some(o) => {
                self.remove_entry(o);
                out.push_str("OK\n");
            }
            None => out.push_str("MISS\n"),
        }
    }

    fn pin(&mut self, key: &str, want: bool, out: &mut String) {
        let existing = self.keymap.get(key).copied();
        let o = match existing {
            Some(o) => o,
            None => {
                out.push_str("MISS\n");
                return;
            }
        };
        let (size, pinned) = (self.entries[o].size, self.entries[o].pinned);
        if want && !pinned {
            self.detach(o);
            self.entries[o].pinned = true;
            self.pinned_bytes += size;
            self.pinned_count += 1;
        } else if !want && pinned {
            self.entries[o].pinned = false;
            self.pinned_bytes -= size;
            self.pinned_count -= 1;
            self.attach(o);
        }
        out.push_str("OK\n");
    }

    fn rename(&mut self, old: &str, new: &str, out: &mut String) {
        let existing = self.keymap.get(old).copied();
        let o = match existing {
            Some(o) => o,
            None => {
                out.push_str("MISS\n");
                return;
            }
        };
        if old == new {
            out.push_str("OK\n");
            return;
        }
        let target = self.keymap.get(new).copied();
        if let Some(p) = target {
            self.remove_entry(p);
        }
        self.keymap.remove(old);
        self.keymap.insert(new.to_string(), o);
        self.entries[o].key = new.to_string();
        out.push_str("OK\n");
    }

    fn stat(&self, out: &mut String) {
        out.push_str(&format!(
            "{} {} {} {} {} {} {}\n",
            self.keymap.len(),
            self.total,
            self.pinned_count,
            self.hits,
            self.misses,
            self.evicted,
            self.expired
        ));
    }

    fn dump(&self, n: usize, out: &mut String) {
        out.push_str("DUMP");
        for &(c, _, o) in self.evict_set.iter().take(n) {
            out.push(' ');
            out.push_str(&self.entries[o].key);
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
    let h: Vec<u64> = header
        .split_ascii_whitespace()
        .map(|x| x.parse::<u64>().unwrap())
        .collect();
    let n = h[0] as usize;
    let mut cache = Cache::new(h[1], h[2]);
    let mut out = String::new();

    for line in lines.take(n) {
        let tok: Vec<&str> = line.split_ascii_whitespace().collect();
        if tok.len() < 2 {
            continue;
        }
        let t: u64 = tok[0].parse::<u64>().unwrap();
        cache.process_events(t);
        cache.expire(t);
        match tok[1] {
            "SET" => {
                let size: u64 = tok[3].parse::<u64>().unwrap();
                let ttl: Option<u64> = tok.get(4).map(|s| s.parse::<u64>().unwrap());
                cache.set(t, tok[2], size, ttl, &mut out);
            }
            "GET" => cache.get(t, tok[2], &mut out),
            "TOUCH" => {
                let ttl: u64 = tok[3].parse::<u64>().unwrap();
                cache.touch(t, tok[2], ttl, &mut out);
            }
            "DEL" => cache.del(tok[2], &mut out),
            "PIN" => cache.pin(tok[2], true, &mut out),
            "UNPIN" => cache.pin(tok[2], false, &mut out),
            "RENAME" => cache.rename(tok[2], tok[3], &mut out),
            "STAT" => cache.stat(&mut out),
            "DUMP" => {
                let k: usize = tok[2].parse::<usize>().unwrap();
                cache.dump(k, &mut out);
            }
            _ => {}
        }
    }
    print!("{}", out);
}
