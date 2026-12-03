use std::cmp::Ordering;
use std::collections::{BinaryHeap, HashMap, HashSet};
use std::hash::{BuildHasherDefault, Hasher};
use std::io::{self, Read, Write};
use std::rc::Rc;

// ---------- fast hashing ----------

#[derive(Default)]
struct FastHasher {
    hash: u64,
}

impl FastHasher {
    #[inline]
    fn add(&mut self, x: u64) {
        self.hash = (self.hash.rotate_left(5) ^ x).wrapping_mul(0x517c_c1b7_2722_0a95);
    }
}

impl Hasher for FastHasher {
    fn write(&mut self, bytes: &[u8]) {
        for &b in bytes {
            self.add(b as u64);
        }
    }
    fn write_u8(&mut self, i: u8) {
        self.add(i as u64);
    }
    fn write_u32(&mut self, i: u32) {
        self.add(i as u64);
    }
    fn write_u64(&mut self, i: u64) {
        self.add(i);
    }
    fn write_usize(&mut self, i: usize) {
        self.add(i as u64);
    }
    fn finish(&self) -> u64 {
        let mut z = self.hash;
        z ^= z >> 33;
        z = z.wrapping_mul(0xff51_afd7_ed55_8ccd);
        z ^= z >> 33;
        z
    }
}

type FastMap<K, V> = HashMap<K, V, BuildHasherDefault<FastHasher>>;
type FastSet<K> = HashSet<K, BuildHasherDefault<FastHasher>>;

// ---------- training structures ----------

struct PairInfo {
    count: i64,
    /// Indices of unique words that may contain this pair (may contain stale entries).
    words: Vec<u32>,
}

/// Heap candidate. Max-heap order: higher count first; then the pair whose
/// first token is smaller (by (bytes, id)); then the second token likewise.
struct Cand {
    count: i64,
    a: u32,
    b: u32,
    ab: Rc<[u8]>,
    bb: Rc<[u8]>,
}

impl PartialEq for Cand {
    fn eq(&self, other: &Self) -> bool {
        self.cmp(other) == Ordering::Equal
    }
}

impl Eq for Cand {}

impl PartialOrd for Cand {
    fn partial_cmp(&self, other: &Self) -> Option<Ordering> {
        Some(self.cmp(other))
    }
}

impl Ord for Cand {
    fn cmp(&self, other: &Self) -> Ordering {
        self.count
            .cmp(&other.count)
            .then_with(|| other.ab.cmp(&self.ab))
            .then_with(|| other.a.cmp(&self.a))
            .then_with(|| other.bb.cmp(&self.bb))
            .then_with(|| other.b.cmp(&self.b))
    }
}

#[inline]
fn key(a: u32, b: u32) -> u64 {
    ((a as u64) << 32) | (b as u64)
}

fn make_cand(k: u64, count: i64, tb: &[Rc<[u8]>]) -> Cand {
    let a = (k >> 32) as u32;
    let b = (k & 0xffff_ffff) as u32;
    Cand {
        count,
        a,
        b,
        ab: tb[a as usize].clone(),
        bb: tb[b as usize].clone(),
    }
}

/// Pops heap entries until one that is still valid (current count equals the
/// count stored in the entry, and count >= 2) is found.
fn pop_valid(heap: &mut BinaryHeap<Cand>, pairs: &FastMap<u64, PairInfo>) -> Option<Cand> {
    while let Some(c) = heap.pop() {
        if let Some(info) = pairs.get(&key(c.a, c.b)) {
            if info.count == c.count && c.count >= 2 {
                return Some(c);
            }
        }
    }
    None
}

// ---------- text helpers ----------

fn trim_cr(l: &[u8]) -> &[u8] {
    if let Some((&last, rest)) = l.split_last() {
        if last == b'\r' {
            return rest;
        }
    }
    l
}

/// Splits a line into words: a word starts at byte 0 and at every space.
fn split_words(line: &[u8]) -> Vec<&[u8]> {
    let mut res: Vec<&[u8]> = Vec::new();
    let n = line.len();
    if n == 0 {
        return res;
    }
    let mut start = 0usize;
    for i in 1..n {
        if line[i] == b' ' {
            res.push(&line[start..i]);
            start = i;
        }
    }
    res.push(&line[start..n]);
    res
}

/// Encodes one word using the learned merges, earliest-learned pair first.
fn encode_word(word: &[u8], table: &[u32], t: usize, merges: &[(u32, u32)], ids: &mut Vec<u32>) {
    let mut seq: Vec<u32> = word.iter().map(|&c| c as u32).collect();
    loop {
        let mut best = u32::MAX;
        for p in seq.windows(2) {
            let id = table[p[0] as usize * t + p[1] as usize];
            if id < best {
                best = id;
            }
        }
        if best == u32::MAX {
            break;
        }
        let (a, b) = merges[(best - 256) as usize];
        let mut ns: Vec<u32> = Vec::with_capacity(seq.len());
        let mut i = 0usize;
        while i < seq.len() {
            if i + 1 < seq.len() && seq[i] == a && seq[i + 1] == b {
                ns.push(best);
                i += 2;
            } else {
                ns.push(seq[i]);
                i += 1;
            }
        }
        seq = ns;
    }
    ids.extend_from_slice(&seq);
}

/// Decodes bytes as UTF-8 (maximal-subpart replacement with U+FFFD) and
/// escapes newline, carriage return and tab.
fn decode_to(bytes: &[u8], out: &mut String) {
    let n = bytes.len();
    let mut i = 0usize;
    while i < n {
        let b = bytes[i];
        if b < 0x80 {
            match b {
                b'\n' => out.push_str("\\n"),
                b'\r' => out.push_str("\\r"),
                b'\t' => out.push_str("\\t"),
                _ => out.push(b as char),
            }
            i += 1;
            continue;
        }
        let (need, lo, hi): (usize, u8, u8) = match b {
            0xC2..=0xDF => (1, 0x80, 0xBF),
            0xE0 => (2, 0xA0, 0xBF),
            0xE1..=0xEC => (2, 0x80, 0xBF),
            0xED => (2, 0x80, 0x9F),
            0xEE..=0xEF => (2, 0x80, 0xBF),
            0xF0 => (3, 0x90, 0xBF),
            0xF1..=0xF3 => (3, 0x80, 0xBF),
            0xF4 => (3, 0x80, 0x8F),
            _ => {
                out.push('\u{FFFD}');
                i += 1;
                continue;
            }
        };
        let mut cp: u32 = match need {
            1 => (b & 0x1F) as u32,
            2 => (b & 0x0F) as u32,
            _ => (b & 0x07) as u32,
        };
        let mut matched = 0usize;
        let mut ok = true;
        while matched < need {
            let idx = i + 1 + matched;
            if idx >= n {
                ok = false;
                break;
            }
            let c = bytes[idx];
            let (l, h) = if matched == 0 { (lo, hi) } else { (0x80u8, 0xBFu8) };
            if c < l || c > h {
                ok = false;
                break;
            }
            cp = (cp << 6) | (c & 0x3F) as u32;
            matched += 1;
        }
        if ok {
            out.push(char::from_u32(cp).unwrap_or('\u{FFFD}'));
            i += 1 + need;
        } else {
            out.push('\u{FFFD}');
            i += 1 + matched;
        }
    }
}

// ---------- main ----------

fn main() {
    let mut data: Vec<u8> = Vec::new();
    io::stdin().read_to_end(&mut data).unwrap();

    let mut lines: Vec<&[u8]> = data.split(|&c| c == b'\n').collect();
    let last_empty = lines.last().map_or(false, |l| l.is_empty());
    if last_empty {
        lines.pop();
    }
    let n = lines.len();
    if n == 0 {
        return;
    }

    let k: usize = String::from_utf8_lossy(trim_cr(lines[0]))
        .split_whitespace()
        .nth(1)
        .and_then(|s| s.parse().ok())
        .unwrap_or(0);

    let dash = (1..n)
        .find(|&i| trim_cr(lines[i]) == &b"---"[..])
        .unwrap_or(n);
    let enc_start = std::cmp::min(dash + 1, n);
    let eq = (enc_start..n)
        .find(|&i| trim_cr(lines[i]) == &b"==="[..])
        .unwrap_or(n);
    let train_lines: &[&[u8]] = &lines[1..dash];
    let enc_lines: &[&[u8]] = &lines[enc_start..eq];
    let dec_lines: &[&[u8]] = &lines[std::cmp::min(eq + 1, n)..n];

    // ----- unique words with frequencies -----
    let mut word_index: FastMap<Vec<u8>, usize> = FastMap::default();
    let mut words: Vec<Vec<u32>> = Vec::new();
    let mut freq: Vec<i64> = Vec::new();
    for &line in train_lines {
        for w in split_words(line) {
            match word_index.get(w).copied() {
                Some(i) => freq[i] += 1,
                None => {
                    word_index.insert(w.to_vec(), words.len());
                    words.push(w.iter().map(|&c| c as u32).collect());
                    freq.push(1);
                }
            }
        }
    }
    drop(word_index);

    // ----- initial pair counts -----
    let mut pairs: FastMap<u64, PairInfo> = FastMap::default();
    for (wi, seq) in words.iter().enumerate() {
        let f = freq[wi];
        for p in seq.windows(2) {
            let kk = key(p[0], p[1]);
            let info = pairs
                .entry(kk)
                .or_insert_with(|| PairInfo { count: 0, words: Vec::new() });
            info.count += f;
            if info.words.last() != Some(&(wi as u32)) {
                info.words.push(wi as u32);
            }
        }
    }

    let mut tok_bytes: Vec<Rc<[u8]>> = (0..256u32)
        .map(|b| Rc::<[u8]>::from(vec![b as u8]))
        .collect();

    let mut heap: BinaryHeap<Cand> = BinaryHeap::new();
    for (&kk, info) in pairs.iter() {
        if info.count >= 2 {
            heap.push(make_cand(kk, info.count, &tok_bytes));
        }
    }

    // ----- training -----
    let mut merges: Vec<(u32, u32)> = Vec::new();
    let mut out = String::new();
    let mut stamp: Vec<u32> = vec![u32::MAX; words.len()];

    for step in 0..k {
        // Keep the heap from accumulating too many stale entries.
        if heap.len() > 3 * pairs.len() + 200_000 {
            let mut v: Vec<Cand> = Vec::with_capacity(pairs.len());
            for (&kk, info) in pairs.iter() {
                if info.count >= 2 {
                    v.push(make_cand(kk, info.count, &tok_bytes));
                }
            }
            heap = BinaryHeap::from(v);
        }

        let best = match pop_valid(&mut heap, &pairs) {
            Some(c) => c,
            None => break,
        };
        let a = best.a;
        let b = best.b;
        let new_id = tok_bytes.len() as u32;

        let mut nb: Vec<u8> = Vec::with_capacity(best.ab.len() + best.bb.len());
        nb.extend_from_slice(&best.ab);
        nb.extend_from_slice(&best.bb);
        out.push_str(&format!("{} {} {} {}\n", new_id, a, b, best.count));
        tok_bytes.push(Rc::from(nb));
        merges.push((a, b));

        let pk = key(a, b);
        let affected: Vec<u32> = match pairs.get_mut(&pk) {
            Some(info) => std::mem::take(&mut info.words),
            None => Vec::new(),
        };

        let sv = step as u32;
        let mut dirty: FastSet<u64> = FastSet::default();

        for &wu in &affected {
            let wi = wu as usize;
            if stamp[wi] == sv {
                continue;
            }
            stamp[wi] = sv;
            let f = freq[wi];

            let newseq: Vec<u32> = {
                let old = &words[wi];
                if !old.windows(2).any(|p| p[0] == a && p[1] == b) {
                    continue;
                }
                for p in old.windows(2) {
                    let kk = key(p[0], p[1]);
                    if let Some(info) = pairs.get_mut(&kk) {
                        info.count -= f;
                    }
                    dirty.insert(kk);
                }
                let mut ns: Vec<u32> = Vec::with_capacity(old.len());
                let mut i = 0usize;
                while i < old.len() {
                    if i + 1 < old.len() && old[i] == a && old[i + 1] == b {
                        ns.push(new_id);
                        i += 2;
                    } else {
                        ns.push(old[i]);
                        i += 1;
                    }
                }
                ns
            };

            for p in newseq.windows(2) {
                let kk = key(p[0], p[1]);
                let info = pairs
                    .entry(kk)
                    .or_insert_with(|| PairInfo { count: 0, words: Vec::new() });
                info.count += f;
                if info.words.last() != Some(&wu) {
                    info.words.push(wu);
                }
                dirty.insert(kk);
            }
            words[wi] = newseq;
        }

        pairs.remove(&pk);

        for kk in dirty {
            let cnt = pairs.get(&kk).map_or(0, |info| info.count);
            if cnt <= 0 {
                pairs.remove(&kk);
            } else if cnt >= 2 {
                heap.push(make_cand(kk, cnt, &tok_bytes));
            }
        }
    }

    // ----- encoding table -----
    let t = tok_bytes.len();
    let mut table = vec![u32::MAX; t * t];
    for (i, &(a, b)) in merges.iter().enumerate() {
        let idx = a as usize * t + b as usize;
        if table[idx] == u32::MAX {
            table[idx] = 256 + i as u32;
        }
    }

    // ----- encode lines -----
    for &line in enc_lines {
        let mut ids: Vec<u32> = Vec::new();
        for w in split_words(line) {
            encode_word(w, &table, t, &merges, &mut ids);
        }
        for (i, id) in ids.iter().enumerate() {
            if i > 0 {
                out.push(' ');
            }
            out.push_str(&id.to_string());
        }
        out.push('\n');
    }

    // ----- decode lines -----
    for &line in dec_lines {
        let s = String::from_utf8_lossy(line);
        let mut bytes: Vec<u8> = Vec::new();
        let mut bad = false;
        for tok in s.split_whitespace() {
            match tok.parse::<usize>() {
                Ok(id) if id < t => bytes.extend_from_slice(&tok_bytes[id]),
                _ => {
                    bad = true;
                    break;
                }
            }
        }
        if bad {
            out.push_str("BAD\n");
        } else {
            decode_to(&bytes, &mut out);
            out.push('\n');
        }
    }

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    lock.write_all(out.as_bytes()).unwrap();
    lock.flush().unwrap();
}
