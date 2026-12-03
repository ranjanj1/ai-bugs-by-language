use std::collections::BTreeMap;
use std::io::{self, Read, Write};

type Res<T> = Result<T, ()>;

// Exact number: value = digits * 10^exp, where digits are most significant first,
// with no leading and no trailing zeros. Zero has empty digits (neg = false, exp = 0).
#[derive(Clone, PartialEq)]
struct Num {
    neg: bool,
    digits: Vec<u8>,
    exp: i64,
}

// Strings are stored as code points; lone surrogate halves are kept as 0xD800..=0xDFFF.
#[derive(Clone)]
enum Value {
    Null,
    Bool(bool),
    Num(Num),
    Str(Vec<u32>),
    Arr(Vec<Value>),
    Obj(BTreeMap<Vec<u32>, Value>),
}

fn make_num(neg: bool, mut digits: Vec<u8>, mut exp: i64) -> Num {
    let lead = digits.iter().take_while(|&&d| d == 0).count();
    digits.drain(..lead);
    while let Some(&0) = digits.last() {
        digits.pop();
        exp += 1;
    }
    if digits.is_empty() {
        Num {
            neg: false,
            digits,
            exp: 0,
        }
    } else {
        Num { neg, digits, exp }
    }
}

// ---------------------------------------------------------------- parser

struct Parser<'a> {
    s: &'a [char],
    i: usize,
    depth: usize,
}

impl<'a> Parser<'a> {
    fn peek(&self) -> Option<char> {
        self.s.get(self.i).copied()
    }

    fn ws(&mut self) {
        while self.peek() == Some(' ') {
            self.i += 1;
        }
    }

    fn lit(&mut self, w: &str) -> Res<()> {
        for c in w.chars() {
            if self.peek() != Some(c) {
                return Err(());
            }
            self.i += 1;
        }
        Ok(())
    }

    fn enter(&mut self) -> Res<()> {
        self.depth += 1;
        if self.depth > 2000 {
            Err(())
        } else {
            Ok(())
        }
    }

    fn value(&mut self) -> Res<Value> {
        self.ws();
        match self.peek() {
            Some('{') => self.object(),
            Some('[') => self.array(),
            Some('"') => {
                self.i += 1;
                Ok(Value::Str(self.string()?))
            }
            Some('t') => {
                self.lit("true")?;
                Ok(Value::Bool(true))
            }
            Some('f') => {
                self.lit("false")?;
                Ok(Value::Bool(false))
            }
            Some('n') => {
                self.lit("null")?;
                Ok(Value::Null)
            }
            Some(c) if c == '-' || c.is_ascii_digit() => self.number(),
            _ => Err(()),
        }
    }

    fn object(&mut self) -> Res<Value> {
        self.enter()?;
        self.i += 1; // '{'
        let mut map: BTreeMap<Vec<u32>, Value> = BTreeMap::new();
        self.ws();
        if self.peek() == Some('}') {
            self.i += 1;
        } else {
            loop {
                self.ws();
                if self.peek() != Some('"') {
                    return Err(());
                }
                self.i += 1;
                let key = self.string()?;
                self.ws();
                if self.peek() != Some(':') {
                    return Err(());
                }
                self.i += 1;
                let v = self.value()?;
                map.insert(key, v); // last value wins
                self.ws();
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
        Ok(Value::Obj(map))
    }

    fn array(&mut self) -> Res<Value> {
        self.enter()?;
        self.i += 1; // '['
        let mut items: Vec<Value> = Vec::new();
        self.ws();
        if self.peek() == Some(']') {
            self.i += 1;
        } else {
            loop {
                let x = self.value()?;
                items.push(x);
                self.ws();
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
        Ok(Value::Arr(items))
    }

    fn hex4(&mut self) -> Res<u32> {
        let mut v: u32 = 0;
        for _ in 0..4 {
            let c = self.peek().ok_or(())?;
            let d = c.to_digit(16).ok_or(())?;
            v = v * 16 + d;
            self.i += 1;
        }
        Ok(v)
    }

    // Called after the opening quote has been consumed.
    fn string(&mut self) -> Res<Vec<u32>> {
        let mut out: Vec<u32> = Vec::new();
        loop {
            let c = self.peek().ok_or(())?;
            self.i += 1;
            match c {
                '"' => return Ok(out),
                '\\' => {
                    let e = self.peek().ok_or(())?;
                    self.i += 1;
                    match e {
                        '"' => out.push(0x22),
                        '\\' => out.push(0x5c),
                        '/' => out.push(0x2f),
                        'b' => out.push(0x08),
                        'f' => out.push(0x0c),
                        'n' => out.push(0x0a),
                        'r' => out.push(0x0d),
                        't' => out.push(0x09),
                        'u' => {
                            let hi = self.hex4()?;
                            let mut cp = hi;
                            if (0xD800..=0xDBFF).contains(&hi)
                                && self.s.get(self.i) == Some(&'\\')
                                && self.s.get(self.i + 1) == Some(&'u')
                            {
                                let save = self.i;
                                self.i += 2;
                                match self.hex4() {
                                    Ok(lo) if (0xDC00..=0xDFFF).contains(&lo) => {
                                        cp = 0x10000 + ((hi - 0xD800) << 10) + (lo - 0xDC00);
                                    }
                                    _ => self.i = save,
                                }
                            }
                            out.push(cp);
                        }
                        _ => return Err(()),
                    }
                }
                c if (c as u32) < 0x20 => return Err(()),
                c => out.push(c as u32),
            }
        }
    }

    fn number(&mut self) -> Res<Value> {
        let start = self.i;
        let mut neg = false;
        if self.peek() == Some('-') {
            neg = true;
            self.i += 1;
        }
        let mut digits: Vec<u8> = Vec::new();
        match self.peek() {
            Some('0') => {
                self.i += 1;
                digits.push(0);
            }
            Some(c) if c.is_ascii_digit() => {
                while let Some(c) = self.peek() {
                    if !c.is_ascii_digit() {
                        break;
                    }
                    digits.push(c as u8 - b'0');
                    self.i += 1;
                }
            }
            _ => return Err(()),
        }
        let mut frac_len: i64 = 0;
        if self.peek() == Some('.') {
            self.i += 1;
            let mut any = false;
            while let Some(c) = self.peek() {
                if !c.is_ascii_digit() {
                    break;
                }
                digits.push(c as u8 - b'0');
                frac_len += 1;
                any = true;
                self.i += 1;
            }
            if !any {
                return Err(());
            }
        }
        let mut exp: i64 = 0;
        if matches!(self.peek(), Some('e') | Some('E')) {
            self.i += 1;
            let mut eneg = false;
            match self.peek() {
                Some('+') => self.i += 1,
                Some('-') => {
                    eneg = true;
                    self.i += 1;
                }
                _ => {}
            }
            let mut cnt = 0usize;
            while let Some(c) = self.peek() {
                if !c.is_ascii_digit() {
                    break;
                }
                exp = exp * 10 + (c as i64 - '0' as i64);
                cnt += 1;
                self.i += 1;
            }
            if cnt == 0 || cnt > 4 {
                return Err(());
            }
            if eneg {
                exp = -exp;
            }
        }
        if self.i - start > 400 {
            return Err(());
        }
        Ok(Value::Num(make_num(neg, digits, exp - frac_len)))
    }
}

fn parse_text(s: &str) -> Option<Value> {
    let chars: Vec<char> = s.chars().collect();
    let mut p = Parser {
        s: &chars,
        i: 0,
        depth: 0,
    };
    let v = p.value().ok()?;
    p.ws();
    if p.i != chars.len() {
        None
    } else {
        Some(v)
    }
}

// ---------------------------------------------------------------- output

fn push_u_escape(out: &mut String, c: u32) {
    out.push_str(&format!("\\u{:04x}", c));
}

fn write_str(out: &mut String, s: &[u32]) {
    out.push('"');
    for &c in s {
        match c {
            0x22 => out.push_str("\\\""),
            0x5c => out.push_str("\\\\"),
            0x08 => out.push_str("\\b"),
            0x0c => out.push_str("\\f"),
            0x0a => out.push_str("\\n"),
            0x0d => out.push_str("\\r"),
            0x09 => out.push_str("\\t"),
            0x00..=0x1f => push_u_escape(out, c),
            0xd800..=0xdfff => push_u_escape(out, c),
            _ => match char::from_u32(c) {
                Some(ch) => out.push(ch),
                None => push_u_escape(out, c),
            },
        }
    }
    out.push('"');
}

fn write_num(out: &mut String, n: &Num) {
    if n.digits.is_empty() {
        out.push('0');
        return;
    }
    if n.neg {
        out.push('-');
    }
    let nd = n.digits.len() as i64;
    let e = nd + n.exp; // value = 0.DDD * 10^e
    let dch = |i: usize| (b'0' + n.digits[i]) as char;
    if (-5..=21).contains(&e) {
        if e <= 0 {
            out.push_str("0.");
            for _ in 0..(-e) {
                out.push('0');
            }
            for i in 0..n.digits.len() {
                out.push(dch(i));
            }
        } else if e >= nd {
            for i in 0..n.digits.len() {
                out.push(dch(i));
            }
            for _ in 0..(e - nd) {
                out.push('0');
            }
        } else {
            let cut = e as usize;
            for i in 0..cut {
                out.push(dch(i));
            }
            out.push('.');
            for i in cut..n.digits.len() {
                out.push(dch(i));
            }
        }
    } else {
        out.push(dch(0));
        if nd > 1 {
            out.push('.');
            for i in 1..n.digits.len() {
                out.push(dch(i));
            }
        }
        out.push('e');
        let x = e - 1;
        if x < 0 {
            out.push('-');
        } else {
            out.push('+');
        }
        out.push_str(&x.abs().to_string());
    }
}

fn write_value(out: &mut String, v: &Value) {
    match v {
        Value::Null => out.push_str("null"),
        Value::Bool(true) => out.push_str("true"),
        Value::Bool(false) => out.push_str("false"),
        Value::Num(n) => write_num(out, n),
        Value::Str(s) => write_str(out, s),
        Value::Arr(items) => {
            out.push('[');
            for (idx, x) in items.iter().enumerate() {
                if idx > 0 {
                    out.push(',');
                }
                write_value(out, x);
            }
            out.push(']');
        }
        Value::Obj(m) => {
            out.push('{');
            for (idx, (k, x)) in m.iter().enumerate() {
                if idx > 0 {
                    out.push(',');
                }
                write_str(out, k);
                out.push(':');
                write_value(out, x);
            }
            out.push('}');
        }
    }
}

fn canon(v: &Value) -> String {
    let mut s = String::new();
    write_value(&mut s, v);
    s
}

// ---------------------------------------------------------------- pointers

fn pointer_decode(p: &str) -> Option<Vec<Vec<u32>>> {
    if p.is_empty() {
        return Some(Vec::new());
    }
    let rest = p.strip_prefix('/')?;
    let mut toks: Vec<Vec<u32>> = Vec::new();
    for tok in rest.split('/') {
        let mut t: Vec<u32> = Vec::new();
        let mut it = tok.chars();
        while let Some(c) = it.next() {
            if c == '~' {
                match it.next() {
                    Some('0') => t.push(0x7e),
                    Some('1') => t.push(0x2f),
                    _ => return None,
                }
            } else {
                t.push(c as u32);
            }
        }
        toks.push(t);
    }
    Some(toks)
}

fn parse_index(t: &[u32]) -> Option<usize> {
    if t.is_empty() {
        return None;
    }
    if t.len() > 1 && t[0] == 0x30 {
        return None;
    }
    let mut n: usize = 0;
    for &c in t {
        if !(0x30..=0x39).contains(&c) {
            return None;
        }
        n = n.checked_mul(10)?.checked_add((c - 0x30) as usize)?;
    }
    Some(n)
}

fn get<'a>(v: &'a Value, toks: &[Vec<u32>]) -> Option<&'a Value> {
    let mut cur: &'a Value = v;
    for t in toks {
        cur = match cur {
            Value::Obj(m) => m.get(t)?,
            Value::Arr(a) => a.get(parse_index(t)?)?,
            _ => return None,
        };
    }
    Some(cur)
}

// ---------------------------------------------------------------- merge

fn merge(j: Option<Value>, k: &Value) -> Value {
    match k {
        Value::Obj(km) => {
            let mut t: BTreeMap<Vec<u32>, Value> = match j {
                Some(Value::Obj(m)) => m,
                _ => BTreeMap::new(),
            };
            for (name, v) in km {
                if matches!(v, Value::Null) {
                    t.remove(name);
                } else {
                    let old = t.remove(name);
                    let nv = merge(old, v);
                    t.insert(name.clone(), nv);
                }
            }
            Value::Obj(t)
        }
        _ => k.clone(),
    }
}

// ---------------------------------------------------------------- diff

fn scalar_eq(a: &Value, b: &Value) -> bool {
    match (a, b) {
        (Value::Null, Value::Null) => true,
        (Value::Bool(x), Value::Bool(y)) => x == y,
        (Value::Num(x), Value::Num(y)) => x == y,
        (Value::Str(x), Value::Str(y)) => x == y,
        _ => false,
    }
}

fn push_name(path: &mut String, name: &[u32]) {
    path.push('/');
    for &c in name {
        match c {
            0x2f => path.push_str("~1"),
            0x7e => path.push_str("~0"),
            0xd800..=0xdfff => push_u_escape(path, c),
            _ => match char::from_u32(c) {
                Some(ch) => path.push(ch),
                None => push_u_escape(path, c),
            },
        }
    }
}

fn emit(out: &mut String, sign: char, path: &str) {
    out.push(sign);
    out.push_str(path);
    out.push('\n');
}

fn diff(path: &mut String, a: &Value, b: &Value, out: &mut String) {
    match (a, b) {
        (Value::Obj(am), Value::Obj(bm)) => {
            let av: Vec<(&Vec<u32>, &Value)> = am.iter().collect();
            let bv: Vec<(&Vec<u32>, &Value)> = bm.iter().collect();
            let (na, nb) = (av.len(), bv.len());
            let (mut i, mut k) = (0usize, 0usize);
            while i < na || k < nb {
                if i < na && (k >= nb || av[i].0 < bv[k].0) {
                    let len = path.len();
                    push_name(path, av[i].0);
                    emit(out, '-', path);
                    path.truncate(len);
                    i += 1;
                } else if k < nb && (i >= na || bv[k].0 < av[i].0) {
                    let len = path.len();
                    push_name(path, bv[k].0);
                    emit(out, '+', path);
                    path.truncate(len);
                    k += 1;
                } else {
                    let len = path.len();
                    push_name(path, av[i].0);
                    diff(path, av[i].1, bv[k].1, out);
                    path.truncate(len);
                    i += 1;
                    k += 1;
                }
            }
        }
        (Value::Arr(aa), Value::Arr(ba)) => {
            let n = aa.len().max(ba.len());
            for idx in 0..n {
                let len = path.len();
                path.push('/');
                path.push_str(&idx.to_string());
                if idx < aa.len() && idx < ba.len() {
                    diff(path, &aa[idx], &ba[idx], out);
                } else if idx < aa.len() {
                    emit(out, '-', path);
                } else {
                    emit(out, '+', path);
                }
                path.truncate(len);
            }
        }
        _ => {
            if !scalar_eq(a, b) {
                emit(out, '*', path);
            }
        }
    }
}

// ---------------------------------------------------------------- sum

fn collect_nums<'a>(v: &'a Value, out: &mut Vec<&'a Num>) {
    match v {
        Value::Num(n) => {
            if !n.digits.is_empty() {
                out.push(n);
            }
        }
        Value::Arr(items) => {
            for x in items {
                collect_nums(x, out);
            }
        }
        Value::Obj(m) => {
            for x in m.values() {
                collect_nums(x, out);
            }
        }
        _ => {}
    }
}

// Returns (digits least significant first, final carry); carry is signed.
fn normalize(acc: &[i64]) -> (Vec<u8>, i64) {
    let mut digits: Vec<u8> = Vec::with_capacity(acc.len());
    let mut carry: i64 = 0;
    for &p in acc {
        let t = p + carry;
        digits.push(t.rem_euclid(10) as u8);
        carry = t.div_euclid(10);
    }
    (digits, carry)
}

fn sum_value(v: &Value) -> String {
    let mut terms: Vec<&Num> = Vec::new();
    collect_nums(v, &mut terms);
    if terms.is_empty() {
        return "0".to_string();
    }
    let emin = terms.iter().map(|n| n.exp).min().unwrap();
    let mut total_len = 0usize;
    for n in &terms {
        let off = (n.exp - emin) as usize;
        total_len = total_len.max(off + n.digits.len());
    }
    // acc[p] = signed sum of the digit values at position p (units of 10^emin)
    let mut acc = vec![0i64; total_len];
    for n in &terms {
        let off = (n.exp - emin) as usize;
        let nd = n.digits.len();
        let s: i64 = if n.neg { -1 } else { 1 };
        for (i, &d) in n.digits.iter().enumerate() {
            acc[off + (nd - 1 - i)] += s * d as i64;
        }
    }
    let (d1, c1) = normalize(&acc);
    let (neg, low, carry) = if c1 < 0 {
        // total is negative: normalize the negated accumulator instead
        let neg_acc: Vec<i64> = acc.iter().map(|&x| -x).collect();
        let (d2, c2) = normalize(&neg_acc);
        (true, d2, c2)
    } else {
        (false, d1, c1)
    };
    let mut ms: Vec<u8> = carry.to_string().bytes().map(|b| b - b'0').collect();
    ms.extend(low.iter().rev());
    let num = make_num(neg, ms, emin);
    let mut out = String::new();
    write_num(&mut out, &num);
    out
}

// ---------------------------------------------------------------- commands

fn process(f: &[&str]) -> String {
    match f[0] {
        "CANON" if f.len() == 2 => match parse_text(f[1]) {
            Some(v) => canon(&v),
            None => "ERROR".to_string(),
        },
        "GET" if f.len() == 3 => {
            let v = match parse_text(f[2]) {
                Some(v) => v,
                None => return "ERROR".to_string(),
            };
            let toks = match pointer_decode(f[1]) {
                Some(t) => t,
                None => return "NONE".to_string(),
            };
            match get(&v, &toks) {
                Some(x) => canon(x),
                None => "NONE".to_string(),
            }
        }
        "MERGE" if f.len() == 3 => {
            let j = match parse_text(f[1]) {
                Some(v) => v,
                None => return "ERROR".to_string(),
            };
            let k = match parse_text(f[2]) {
                Some(v) => v,
                None => return "ERROR".to_string(),
            };
            canon(&merge(Some(j), &k))
        }
        "DIFF" if f.len() == 3 => {
            let (j, k) = match (parse_text(f[1]), parse_text(f[2])) {
                (Some(a), Some(b)) => (a, b),
                _ => return "ERROR".to_string(),
            };
            let mut path = String::new();
            let mut out = String::new();
            diff(&mut path, &j, &k, &mut out);
            if out.is_empty() {
                "SAME".to_string()
            } else {
                // drop the final newline; the caller adds one
                out.pop();
                out
            }
        }
        "SUM" if f.len() == 2 => match parse_text(f[1]) {
            Some(v) => sum_value(&v),
            None => "ERROR".to_string(),
        },
        _ => "ERROR".to_string(),
    }
}

fn run() {
    let mut input: Vec<u8> = Vec::new();
    io::stdin().read_to_end(&mut input).unwrap();
    let text = String::from_utf8_lossy(&input);
    let mut out = String::new();
    for line in text.lines() {
        if line.is_empty() {
            continue;
        }
        let fields: Vec<&str> = line.split('\t').collect();
        out.push_str(&process(&fields));
        out.push('\n');
    }
    let stdout = io::stdout();
    let mut lock = stdout.lock();
    lock.write_all(out.as_bytes()).unwrap();
    lock.flush().unwrap();
}

fn main() {
    // Run on a thread with a larger stack so deep (up to 2000 levels) recursion is safe.
    let h = std::thread::Builder::new()
        .stack_size(64 << 20)
        .spawn(run)
        .expect("failed to spawn worker thread");
    h.join().expect("worker thread panicked");
}
