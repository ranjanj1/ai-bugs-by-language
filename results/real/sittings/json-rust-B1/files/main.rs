use std::cmp::Ordering;
use std::collections::BTreeMap;
use std::io::{self, BufWriter, Read, Write};

const MAX_DEPTH: usize = 2000;
// Decimal digit positions are stored in arrays indexed by (exponent + OFF).
// Exponents of numbers lie roughly within [-10400, 10400]; carries can add a few digits more.
const OFF: i64 = 10_500;
const SIZE: usize = 21_200;

/// An exact decimal number: value = digits * 10^exp, where `digits` is most significant
/// first, has no leading or trailing zeros, and is empty for zero (then neg is false, exp 0).
#[derive(Clone, PartialEq)]
struct Num {
    neg: bool,
    digits: Vec<u8>,
    exp: i64,
}

/// A JSON value. Strings are sequences of code points (lone surrogates are allowed).
/// Objects are ordered by code point order of their names (Vec<u32> compares lexicographically).
#[derive(Clone, PartialEq)]
enum Json {
    Null,
    Bool(bool),
    Num(Num),
    Str(Vec<u32>),
    Arr(Vec<Json>),
    Obj(BTreeMap<Vec<u32>, Json>),
}

type R<T> = Result<T, ()>;

// ---------------------------------------------------------------- parsing

struct Parser {
    c: Vec<char>,
    i: usize,
    depth: usize,
}

impl Parser {
    fn peek(&self) -> Option<char> {
        self.c.get(self.i).copied()
    }

    fn digit_at(&self, k: usize) -> bool {
        self.c.get(k).is_some_and(|c| c.is_ascii_digit())
    }

    fn skip_ws(&mut self) {
        while self.peek() == Some(' ') {
            self.i += 1;
        }
    }

    fn value(&mut self) -> R<Json> {
        match self.peek() {
            Some('{') => self.object(),
            Some('[') => self.array(),
            Some('"') => Ok(Json::Str(self.string()?)),
            Some('t') => self.literal("true", Json::Bool(true)),
            Some('f') => self.literal("false", Json::Bool(false)),
            Some('n') => self.literal("null", Json::Null),
            Some(ch) if ch == '-' || ch.is_ascii_digit() => Ok(Json::Num(self.number()?)),
            _ => Err(()),
        }
    }

    fn literal(&mut self, word: &str, v: Json) -> R<Json> {
        for ch in word.chars() {
            if self.peek() != Some(ch) {
                return Err(());
            }
            self.i += 1;
        }
        Ok(v)
    }

    fn enter(&mut self) -> R<()> {
        self.depth += 1;
        if self.depth > MAX_DEPTH { Err(()) } else { Ok(()) }
    }

    fn object(&mut self) -> R<Json> {
        self.enter()?;
        self.i += 1; // '{'
        let mut map = BTreeMap::new();
        self.skip_ws();
        if self.peek() == Some('}') {
            self.i += 1;
        } else {
            loop {
                self.skip_ws();
                if self.peek() != Some('"') {
                    return Err(());
                }
                let name = self.string()?;
                self.skip_ws();
                if self.peek() != Some(':') {
                    return Err(());
                }
                self.i += 1;
                self.skip_ws();
                let v = self.value()?;
                map.insert(name, v); // later duplicates overwrite earlier ones
                self.skip_ws();
                match self.peek() {
                    Some(',') => self.i += 1,
                    Some('}') => {
                        self.i += 1;
                        break;
                    }
                    _ => return Err(()),
                }
            }
        }
        self.depth -= 1;
        Ok(Json::Obj(map))
    }

    fn array(&mut self) -> R<Json> {
        self.enter()?;
        self.i += 1; // '['
        let mut items = Vec::new();
        self.skip_ws();
        if self.peek() == Some(']') {
            self.i += 1;
        } else {
            loop {
                self.skip_ws();
                items.push(self.value()?);
                self.skip_ws();
                match self.peek() {
                    Some(',') => self.i += 1,
                    Some(']') => {
                        self.i += 1;
                        break;
                    }
                    _ => return Err(()),
                }
            }
        }
        self.depth -= 1;
        Ok(Json::Arr(items))
    }

    fn hex4(&self, at: usize) -> Option<u32> {
        if at + 4 > self.c.len() {
            return None;
        }
        let mut v = 0u32;
        for k in 0..4 {
            v = v * 16 + self.c[at + k].to_digit(16)?;
        }
        Some(v)
    }

    /// Parses a string starting at its opening quote.
    fn string(&mut self) -> R<Vec<u32>> {
        self.i += 1; // opening quote
        let mut out = Vec::new();
        loop {
            let ch = self.peek().ok_or(())?;
            self.i += 1;
            match ch {
                '"' => break,
                '\\' => {
                    let e = self.peek().ok_or(())?;
                    self.i += 1;
                    match e {
                        '"' => out.push(0x22),
                        '\\' => out.push(0x5C),
                        '/' => out.push(0x2F),
                        'b' => out.push(0x08),
                        'f' => out.push(0x0C),
                        'n' => out.push(0x0A),
                        'r' => out.push(0x0D),
                        't' => out.push(0x09),
                        'u' => {
                            let v = self.hex4(self.i).ok_or(())?;
                            self.i += 4;
                            if (0xD800..=0xDBFF).contains(&v)
                                && self.peek() == Some('\\')
                                && self.c.get(self.i + 1) == Some(&'u')
                            {
                                if let Some(lo) = self.hex4(self.i + 2) {
                                    if (0xDC00..=0xDFFF).contains(&lo) {
                                        self.i += 6;
                                        out.push(0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00));
                                        continue;
                                    }
                                }
                            }
                            out.push(v);
                        }
                        _ => return Err(()),
                    }
                }
                c if (c as u32) < 0x20 => return Err(()),
                c => out.push(c as u32),
            }
        }
        Ok(out)
    }

    fn number(&mut self) -> R<Num> {
        let start = self.i;
        let neg = self.peek() == Some('-');
        if neg {
            self.i += 1;
        }
        let int_start = self.i;
        if self.peek() == Some('0') {
            self.i += 1;
        } else if self.digit_at(self.i) {
            while self.digit_at(self.i) {
                self.i += 1;
            }
        } else {
            return Err(());
        }
        let int_end = self.i;

        let mut frac_start = int_end;
        let mut frac_end = int_end;
        if self.peek() == Some('.') {
            self.i += 1;
            frac_start = self.i;
            if !self.digit_at(self.i) {
                return Err(());
            }
            while self.digit_at(self.i) {
                self.i += 1;
            }
            frac_end = self.i;
        }

        let mut exp_val: i64 = 0;
        if matches!(self.peek(), Some('e') | Some('E')) {
            self.i += 1;
            let mut eneg = false;
            if self.peek() == Some('+') {
                self.i += 1;
            } else if self.peek() == Some('-') {
                eneg = true;
                self.i += 1;
            }
            let es = self.i;
            if !self.digit_at(es) {
                return Err(());
            }
            let mut ee = es;
            while self.digit_at(ee) {
                ee += 1;
            }
            if ee - es > 4 {
                return Err(());
            }
            for k in es..ee {
                exp_val = exp_val * 10 + self.c[k].to_digit(10).unwrap() as i64;
            }
            self.i = ee;
            if eneg {
                exp_val = -exp_val;
            }
        }

        if self.i - start > 400 {
            return Err(());
        }

        let mut digits: Vec<u8> = Vec::with_capacity(self.i - start);
        for &ch in &self.c[int_start..int_end] {
            digits.push(ch.to_digit(10).unwrap() as u8);
        }
        for &ch in &self.c[frac_start..frac_end] {
            digits.push(ch.to_digit(10).unwrap() as u8);
        }
        let exp = exp_val - (frac_end - frac_start) as i64;
        Ok(make_num(neg, digits, exp))
    }
}

/// Builds a normalized number from a digit string (most significant first) and exponent.
fn make_num(neg: bool, mut digits: Vec<u8>, exp: i64) -> Num {
    let first = match digits.iter().position(|&d| d != 0) {
        None => {
            return Num {
                neg: false,
                digits: Vec::new(),
                exp: 0,
            };
        }
        Some(f) => f,
    };
    let last = digits.iter().rposition(|&d| d != 0).unwrap();
    let trailing = digits.len() - 1 - last;
    digits.truncate(last + 1);
    digits.drain(..first);
    Num {
        neg,
        digits,
        exp: exp + trailing as i64,
    }
}

/// Parses one complete JSON text; None if invalid.
fn parse(s: &str) -> Option<Json> {
    let mut p = Parser {
        c: s.chars().collect(),
        i: 0,
        depth: 0,
    };
    p.skip_ws();
    let v = p.value().ok()?;
    p.skip_ws();
    if p.i != p.c.len() {
        return None;
    }
    Some(v)
}

// ---------------------------------------------------------------- output

/// Writes code points with the string escapes (no surrounding quotes).
fn push_escaped(out: &mut String, cps: &[u32]) {
    for &cp in cps {
        match cp {
            0x22 => out.push_str("\\\""),
            0x5C => out.push_str("\\\\"),
            0x08 => out.push_str("\\b"),
            0x0C => out.push_str("\\f"),
            0x0A => out.push_str("\\n"),
            0x0D => out.push_str("\\r"),
            0x09 => out.push_str("\\t"),
            0..=0x1F | 0xD800..=0xDFFF => out.push_str(&format!("\\u{:04x}", cp)),
            _ => out.push(char::from_u32(cp).unwrap()),
        }
    }
}

/// Canonical number text.
fn push_num(out: &mut String, n: &Num) {
    if n.digits.is_empty() {
        out.push('0');
        return;
    }
    let d = |x: u8| (b'0' + x) as char;
    if n.neg {
        out.push('-');
    }
    let len = n.digits.len() as i64;
    // value = 0.DDD * 10^e
    let e = n.exp + len;
    if (-5..=21).contains(&e) {
        if e <= 0 {
            out.push_str("0.");
            for _ in 0..(-e) {
                out.push('0');
            }
            for &x in &n.digits {
                out.push(d(x));
            }
        } else if len <= e {
            for &x in &n.digits {
                out.push(d(x));
            }
            for _ in 0..(e - len) {
                out.push('0');
            }
        } else {
            let cut = e as usize;
            for &x in &n.digits[..cut] {
                out.push(d(x));
            }
            out.push('.');
            for &x in &n.digits[cut..] {
                out.push(d(x));
            }
        }
    } else {
        out.push(d(n.digits[0]));
        if n.digits.len() > 1 {
            out.push('.');
            for &x in &n.digits[1..] {
                out.push(d(x));
            }
        }
        out.push('e');
        let x = e - 1;
        out.push(if x < 0 { '-' } else { '+' });
        out.push_str(&x.abs().to_string());
    }
}

/// Canonical JSON text.
fn write_json(out: &mut String, v: &Json) {
    match v {
        Json::Null => out.push_str("null"),
        Json::Bool(true) => out.push_str("true"),
        Json::Bool(false) => out.push_str("false"),
        Json::Num(n) => push_num(out, n),
        Json::Str(s) => {
            out.push('"');
            push_escaped(out, s);
            out.push('"');
        }
        Json::Arr(a) => {
            out.push('[');
            for (i, x) in a.iter().enumerate() {
                if i > 0 {
                    out.push(',');
                }
                write_json(out, x);
            }
            out.push(']');
        }
        Json::Obj(m) => {
            out.push('{');
            for (i, (k, x)) in m.iter().enumerate() {
                if i > 0 {
                    out.push(',');
                }
                out.push('"');
                push_escaped(out, k);
                out.push_str("\":");
                write_json(out, x);
            }
            out.push('}');
        }
    }
}

// ---------------------------------------------------------------- commands

/// Decodes one pointer segment (text after a '/'); None if it uses '~' badly.
fn decode_seg(seg: &str) -> Option<Vec<u32>> {
    let mut out = Vec::new();
    let mut it = seg.chars();
    while let Some(c) = it.next() {
        if c == '~' {
            match it.next()? {
                '0' => out.push('~' as u32),
                '1' => out.push('/' as u32),
                _ => return None,
            }
        } else {
            out.push(c as u32);
        }
    }
    Some(out)
}

fn array_index(name: &[u32]) -> Option<usize> {
    if name.is_empty() || name.len() > 18 {
        return None;
    }
    if name.len() > 1 && name[0] == '0' as u32 {
        return None;
    }
    let mut v: usize = 0;
    for &c in name {
        if !(0x30..=0x39).contains(&c) {
            return None;
        }
        v = v * 10 + (c - 0x30) as usize;
    }
    Some(v)
}

fn get_ptr<'a>(root: &'a Json, p: &str) -> Option<&'a Json> {
    if p.is_empty() {
        return Some(root);
    }
    if !p.starts_with('/') {
        return None;
    }
    let mut cur = root;
    for seg in p[1..].split('/') {
        let name = decode_seg(seg)?;
        cur = match cur {
            Json::Obj(m) => m.get(&name)?,
            Json::Arr(a) => a.get(array_index(&name)?)?,
            _ => return None,
        };
    }
    Some(cur)
}

/// Merge patch (RFC 7396). `target` of Null stands for "nothing".
fn merge(target: Json, patch: &Json) -> Json {
    match patch {
        Json::Obj(pm) => {
            let mut base = match target {
                Json::Obj(m) => m,
                _ => BTreeMap::new(),
            };
            for (name, pv) in pm {
                if let Json::Null = pv {
                    base.remove(name);
                } else {
                    let old = base.remove(name).unwrap_or(Json::Null);
                    base.insert(name.clone(), merge(old, pv));
                }
            }
            Json::Obj(base)
        }
        other => other.clone(),
    }
}

fn push_seg(ptr: &mut String, key: &[u32]) {
    ptr.push('/');
    push_escaped(ptr, key);
}

fn diff(j: &Json, k: &Json, ptr: &mut String, out: &mut Vec<String>) {
    match (j, k) {
        (Json::Obj(a), Json::Obj(b)) => {
            let mut keys: Vec<&Vec<u32>> = a.keys().chain(b.keys()).collect();
            keys.sort();
            keys.dedup();
            for key in keys {
                let mark = ptr.len();
                push_seg(ptr, key);
                match (a.get(key), b.get(key)) {
                    (Some(x), Some(y)) => diff(x, y, ptr, out),
                    (Some(_), None) => out.push(format!("-{}", ptr)),
                    (None, Some(_)) => out.push(format!("+{}", ptr)),
                    (None, None) => {}
                }
                ptr.truncate(mark);
            }
        }
        (Json::Arr(a), Json::Arr(b)) => {
            let n = a.len().max(b.len());
            for i in 0..n {
                let mark = ptr.len();
                ptr.push('/');
                ptr.push_str(&i.to_string());
                match (a.get(i), b.get(i)) {
                    (Some(x), Some(y)) => diff(x, y, ptr, out),
                    (Some(_), None) => out.push(format!("-{}", ptr)),
                    (None, Some(_)) => out.push(format!("+{}", ptr)),
                    (None, None) => {}
                }
                ptr.truncate(mark);
            }
        }
        _ => {
            if j != k {
                out.push(format!("*{}", ptr));
            }
        }
    }
}

/// Adds every number of `v` into the positive or negative digit accumulators.
/// Each digit is added at its decimal position (no carries yet).
fn collect_sum(v: &Json, p: &mut [i64], n: &mut [i64]) {
    match v {
        Json::Num(x) => {
            let len = x.digits.len();
            let arr: &mut [i64] = if x.neg { &mut *n } else { &mut *p };
            for (i, &dg) in x.digits.iter().enumerate() {
                let pos = (x.exp + (len - 1 - i) as i64 + OFF) as usize;
                arr[pos] += dg as i64;
            }
        }
        Json::Arr(a) => {
            for x in a {
                collect_sum(x, p, n);
            }
        }
        Json::Obj(m) => {
            for x in m.values() {
                collect_sum(x, p, n);
            }
        }
        _ => {}
    }
}

/// Propagates carries so every slot holds a single decimal digit.
fn carry(a: &[i64]) -> Vec<i64> {
    let mut r = vec![0i64; SIZE];
    let mut c = 0i64;
    for i in 0..SIZE {
        let v = a[i] + c;
        r[i] = v % 10;
        c = v / 10;
    }
    r
}

/// Computes (sum of positives) - (sum of negatives) exactly.
fn total(p: &[i64], n: &[i64]) -> Num {
    let pd = carry(p);
    let nd = carry(n);
    let ord = (0..SIZE)
        .rev()
        .find(|&i| pd[i] != nd[i])
        .map(|i| pd[i].cmp(&nd[i]));
    let (big, small, neg) = match ord {
        None => {
            return Num {
                neg: false,
                digits: Vec::new(),
                exp: 0,
            };
        }
        Some(Ordering::Greater) => (&pd, &nd, false),
        Some(_) => (&nd, &pd, true),
    };
    let mut res = vec![0i64; SIZE];
    let mut borrow = 0i64;
    for i in 0..SIZE {
        let mut v = big[i] - small[i] - borrow;
        if v < 0 {
            v += 10;
            borrow = 1;
        } else {
            borrow = 0;
        }
        res[i] = v;
    }
    let hi = (0..SIZE).rev().find(|&i| res[i] != 0).unwrap();
    let lo = (0..SIZE).find(|&i| res[i] != 0).unwrap();
    let digits: Vec<u8> = (lo..=hi).rev().map(|i| res[i] as u8).collect();
    Num {
        neg,
        digits,
        exp: lo as i64 - OFF,
    }
}

/// Runs one command (fields split on tabs). None means ERROR.
fn run(f: &[&str]) -> Option<String> {
    let mut out = String::new();
    match (f[0], f.len()) {
        ("CANON", 2) => {
            let j = parse(f[1])?;
            write_json(&mut out, &j);
        }
        ("GET", 3) => {
            let j = parse(f[2])?;
            match get_ptr(&j, f[1]) {
                Some(v) => write_json(&mut out, v),
                None => out.push_str("NONE"),
            }
        }
        ("MERGE", 3) => {
            let j = parse(f[1])?;
            let k = parse(f[2])?;
            let r = merge(j, &k);
            write_json(&mut out, &r);
        }
        ("DIFF", 3) => {
            let j = parse(f[1])?;
            let k = parse(f[2])?;
            let mut lines = Vec::new();
            let mut ptr = String::new();
            diff(&j, &k, &mut ptr, &mut lines);
            if lines.is_empty() {
                out.push_str("SAME");
            } else {
                out = lines.join("\n");
            }
        }
        ("SUM", 2) => {
            let j = parse(f[1])?;
            let mut p = vec![0i64; SIZE];
            let mut n = vec![0i64; SIZE];
            collect_sum(&j, &mut p, &mut n);
            push_num(&mut out, &total(&p, &n));
        }
        _ => return None,
    }
    Some(out)
}

fn real_main() {
    let mut buf = Vec::new();
    io::stdin().read_to_end(&mut buf).unwrap();
    let text = String::from_utf8_lossy(&buf);
    let stdout = io::stdout();
    let mut w = BufWriter::new(stdout.lock());
    for line in text.lines() {
        if line.is_empty() {
            continue;
        }
        let f: Vec<&str> = line.split('\t').collect();
        let res = run(&f).unwrap_or_else(|| "ERROR".to_string());
        w.write_all(res.as_bytes()).unwrap();
        w.write_all(b"\n").unwrap();
    }
    w.flush().unwrap();
}

fn main() {
    // Run on a thread with a large stack so 2000-deep recursion is always safe.
    let child = std::thread::Builder::new()
        .stack_size(256 << 20)
        .spawn(real_main)
        .unwrap();
    child.join().unwrap();
}
