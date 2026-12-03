use std::cmp::Reverse;
use std::collections::{BinaryHeap, HashMap};
use std::io::{self, Read, Write};

/// Strip one trailing '\r' (used only for header and marker detection).
fn trim_cr(l: &[u8]) -> &[u8] {
    if let Some((&b'\r', rest)) = l.split_last() {
        rest
    } else {
        l
    }
}

/// Split a line into words: a word starts at every space (and at the start of
/// the line). A space followed by a space is therefore a word of its own.
fn split_words(line: &[u8]) -> Vec<&[u8]> {
    let mut res = Vec::new();
    let mut start = 0;
    for i in 1..line.len() {
        if line[i] == b' ' {
            res.push(&line[start..i]);
            start = i;
        }
    }
    if !line.is_empty() {
        res.push(&line[start..]);
    }
    res
}

/// Encode one word with the learned merges (pair -> new token id).
/// Merges are applied in increasing id order, which is exactly the
/// "learned first" order of the specification. A heap of (id, position)
/// gives left-to-right processing for each id, and a linked list keeps the
/// sequence up to date.
fn encode_word(word: &[u8], merges: &HashMap<(u32, u32), u32>) -> Vec<u32> {
    let n = word.len();
    let mut tok: Vec<u32> = word.iter().map(|&b| b as u32).collect();
    if n < 2 {
        return tok;
    }
    const NONE: usize = usize::MAX;
    let mut nxt: Vec<usize> = (0..n).map(|i| if i + 1 < n { i + 1 } else { NONE }).collect();
    let mut prv: Vec<usize> = (0..n).map(|i| if i > 0 { i - 1 } else { NONE }).collect();
    let mut alive = vec![true; n];
    let mut heap: BinaryHeap<Reverse<(u32, usize)>> = BinaryHeap::new();
    for i in 0..n - 1 {
        if let Some(&r) = merges.get(&(tok[i], tok[i + 1])) {
            heap.push(Reverse((r, i)));
        }
    }
    while let Some(Reverse((r, i))) = heap.pop() {
        if !alive[i] {
            continue;
        }
        let j = nxt[i];
        if j == NONE {
            continue;
        }
        if merges.get(&(tok[i], tok[j])) != Some(&r) {
            continue;
        }
        // Merge positions i and j into token r.
        tok[i] = r;
        alive[j] = false;
        let k = nxt[j];
        nxt[i] = k;
        if k != NONE {
            prv[k] = i;
        }
        let p = prv[i];
        if p != NONE {
            if let Some(&rr) = merges.get(&(tok[p], tok[i])) {
                heap.push(Reverse((rr, p)));
            }
        }
        if k != NONE {
            if let Some(&rr) = merges.get(&(tok[i], tok[k])) {
                heap.push(Reverse((rr, i)));
            }
        }
    }
    // Position 0 is never removed, so walk the list from it.
    let mut out = Vec::new();
    let mut i = 0;
    loop {
        out.push(tok[i]);
        if nxt[i] == NONE {
            break;
        }
        i = nxt[i];
    }
    out
}

fn main() {
    let mut input = Vec::new();
    io::stdin().read_to_end(&mut input).unwrap();
    let mut lines: Vec<&[u8]> = input.split(|&c| c == b'\n').collect();
    if input.is_empty() || input.last() == Some(&b'\n') {
        lines.pop();
    }

    // Header: "TRAIN k"
    let mut idx = 0;
    let mut k: usize = 0;
    if !lines.is_empty() {
        let header = String::from_utf8_lossy(trim_cr(lines[0])).into_owned();
        if let Some(s) = header.split_whitespace().nth(1) {
            k = s.parse().unwrap_or(0);
        }
        idx = 1;
    }
    let mut train_lines: Vec<&[u8]> = Vec::new();
    while idx < lines.len() && trim_cr(lines[idx]) != &b"---"[..] {
        train_lines.push(lines[idx]);
        idx += 1;
    }
    idx += 1; // skip "---"
    let mut enc_lines: Vec<&[u8]> = Vec::new();
    while idx < lines.len() && trim_cr(lines[idx]) != &b"==="[..] {
        enc_lines.push(lines[idx]);
        idx += 1;
    }
    idx += 1; // skip "==="
    let dec_lines: &[&[u8]] = if idx < lines.len() { &lines[idx..] } else { &[] };

    // Distinct training words with their frequencies.
    let mut word_id: HashMap<&[u8], usize> = HashMap::new();
    let mut words: Vec<Vec<u32>> = Vec::new();
    let mut freq: Vec<u64> = Vec::new();
    for &line in &train_lines {
        for w in split_words(line) {
            let id = match word_id.get(w) {
                Some(&i) => i,
                None => {
                    let i = words.len();
                    word_id.insert(w, i);
                    words.push(w.iter().map(|&b| b as u32).collect());
                    freq.push(0);
                    i
                }
            };
            freq[id] += 1;
        }
    }

    // Token table: byte strings, sorted order by (bytes, id), and ranks.
    let mut bytes_of: Vec<Vec<u8>> = (0..256).map(|b| vec![b as u8]).collect();
    let mut sorted: Vec<u32> = (0..256).collect();
    let mut rank: Vec<u32> = (0..256).collect();

    // Overlapping pair counts (weighted by word frequency) and the words
    // that may contain each pair.
    let mut cnt: HashMap<(u32, u32), u64> = HashMap::new();
    let mut pw: HashMap<(u32, u32), Vec<u32>> = HashMap::new();
    for (w, word) in words.iter().enumerate() {
        let f = freq[w];
        for p in word.windows(2) {
            let key = (p[0], p[1]);
            *cnt.entry(key).or_insert(0) += f;
            let v = pw.entry(key).or_default();
            if v.last() != Some(&(w as u32)) {
                v.push(w as u32);
            }
        }
    }

    // Learned merges: (new id, first, second, count when chosen).
    let mut merges: Vec<(u32, u32, u32, u64)> = Vec::new();
    for _ in 0..k {
        let mut best: Option<((u32, u32), u64)> = None;
        for (&key, &c) in cnt.iter() {
            if c < 2 {
                continue;
            }
            let better = match best {
                None => true,
                Some((bk, bc)) => {
                    c > bc
                        || (c == bc
                            && (rank[key.0 as usize], rank[key.1 as usize])
                                < (rank[bk.0 as usize], rank[bk.1 as usize]))
                }
            };
            if better {
                best = Some((key, c));
            }
        }
        let Some(((a, b), c)) = best else {
            break;
        };

        let z = bytes_of.len() as u32;
        let mut nb = bytes_of[a as usize].clone();
        nb.extend_from_slice(&bytes_of[b as usize]);
        bytes_of.push(nb);
        let pos = sorted
            .binary_search_by(|&t| {
                (bytes_of[t as usize].as_slice(), t).cmp(&(bytes_of[z as usize].as_slice(), z))
            })
            .unwrap_err();
        sorted.insert(pos, z);
        rank.push(0);
        for (i, &t) in sorted.iter().enumerate() {
            rank[t as usize] = i as u32;
        }
        merges.push((z, a, b, c));

        // Replace the pair in every word that may contain it.
        let mut list = pw.remove(&(a, b)).unwrap_or_default();
        list.sort_unstable();
        list.dedup();
        for &w in &list {
            let w = w as usize;
            let f = freq[w];
            let old = std::mem::take(&mut words[w]);
            if !old.windows(2).any(|p| p[0] == a && p[1] == b) {
                words[w] = old;
                continue;
            }
            for p in old.windows(2) {
                let key = (p[0], p[1]);
                let e = cnt.get_mut(&key).unwrap();
                *e -= f;
                if *e == 0 {
                    cnt.remove(&key);
                }
            }
            let mut new = Vec::with_capacity(old.len());
            let mut i = 0;
            while i < old.len() {
                if i + 1 < old.len() && old[i] == a && old[i + 1] == b {
                    new.push(z);
                    i += 2;
                } else {
                    new.push(old[i]);
                    i += 1;
                }
            }
            for p in new.windows(2) {
                let key = (p[0], p[1]);
                *cnt.entry(key).or_insert(0) += f;
                let v = pw.entry(key).or_default();
                if v.last() != Some(&(w as u32)) {
                    v.push(w as u32);
                }
            }
            words[w] = new;
        }
    }

    let mut out: Vec<u8> = Vec::new();
    let mut merge_map: HashMap<(u32, u32), u32> = HashMap::new();
    for &(z, a, b, c) in &merges {
        writeln!(out, "{} {} {} {}", z, a, b, c).unwrap();
        merge_map.insert((a, b), z);
    }

    // Encode lines.
    for &line in &enc_lines {
        let mut first = true;
        for w in split_words(line) {
            for t in encode_word(w, &merge_map) {
                if !first {
                    out.push(b' ');
                }
                first = false;
                write!(out, "{}", t).unwrap();
            }
        }
        out.push(b'\n');
    }

    // Decode lines.
    let vocab = bytes_of.len() as u64;
    for &line in dec_lines {
        let mut bytes: Vec<u8> = Vec::new();
        let mut bad = false;
        for piece in line.split(|&c| c == b' ') {
            if piece.is_empty() {
                continue;
            }
            let parsed = std::str::from_utf8(piece).ok().and_then(|s| s.parse::<u64>().ok());
            match parsed {
                Some(id) if id < vocab => bytes.extend_from_slice(&bytes_of[id as usize]),
                _ => {
                    bad = true;
                    break;
                }
            }
        }
        if bad {
            out.extend_from_slice(b"BAD\n");
            continue;
        }
        // Invalid UTF-8 becomes U+FFFD (maximal-subpart rule, as in
        // from_utf8_lossy). Newline, CR and tab are escaped; they are ASCII,
        // so splitting the stream at them does not change the decoding.
        let mut seg: Vec<u8> = Vec::new();
        for &b in &bytes {
            match b {
                b'\n' | b'\r' | b'\t' => {
                    out.extend_from_slice(String::from_utf8_lossy(&seg).as_bytes());
                    seg.clear();
                    let esc: &[u8] = match b {
                        b'\n' => b"\\n",
                        b'\r' => b"\\r",
                        _ => b"\\t",
                    };
                    out.extend_from_slice(esc);
                }
                _ => seg.push(b),
            }
        }
        out.extend_from_slice(String::from_utf8_lossy(&seg).as_bytes());
        out.push(b'\n');
    }

    io::stdout().write_all(&out).unwrap();
}
