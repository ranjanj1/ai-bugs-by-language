use std::cmp::Ordering;
use std::collections::HashMap;
use std::io::{self, Read, Write};

const BASE: [&str; 7] = ["m", "kg", "s", "A", "K", "mol", "bit"];
type Res<T> = Result<T, &'static str>;
type Dim = [Rat; 7];

// ---------------- unsigned magnitudes: little-endian base 2^32, no zero top limbs ----------------

fn trim(v: &mut Vec<u32>) {
    while let Some(&0) = v.last() {
        v.pop();
    }
}

fn mag_cmp(a: &[u32], b: &[u32]) -> Ordering {
    if a.len() != b.len() {
        return a.len().cmp(&b.len());
    }
    for i in (0..a.len()).rev() {
        if a[i] != b[i] {
            return a[i].cmp(&b[i]);
        }
    }
    Ordering::Equal
}

fn mag_add(a: &[u32], b: &[u32]) -> Vec<u32> {
    let n = a.len().max(b.len());
    let mut r = Vec::with_capacity(n + 1);
    let mut carry = 0u64;
    for i in 0..n {
        let x = *a.get(i).unwrap_or(&0) as u64;
        let y = *b.get(i).unwrap_or(&0) as u64;
        let s = x + y + carry;
        r.push(s as u32);
        carry = s >> 32;
    }
    if carry > 0 {
        r.push(carry as u32);
    }
    trim(&mut r);
    r
}

// requires a >= b
fn mag_sub(a: &[u32], b: &[u32]) -> Vec<u32> {
    let mut r = Vec::with_capacity(a.len());
    let mut borrow = 0i64;
    for i in 0..a.len() {
        let x = a[i] as i64;
        let y = *b.get(i).unwrap_or(&0) as i64;
        let mut d = x - y - borrow;
        if d < 0 {
            d += 1i64 << 32;
            borrow = 1;
        } else {
            borrow = 0;
        }
        r.push(d as u32);
    }
    trim(&mut r);
    r
}

fn mag_mul(a: &[u32], b: &[u32]) -> Vec<u32> {
    if a.is_empty() || b.is_empty() {
        return Vec::new();
    }
    let mut r = vec![0u32; a.len() + b.len()];
    for i in 0..a.len() {
        let x = a[i] as u64;
        let mut carry = 0u64;
        for j in 0..b.len() {
            let t = x * (b[j] as u64) + (r[i + j] as u64) + carry;
            r[i + j] = t as u32;
            carry = t >> 32;
        }
        let mut k = i + b.len();
        while carry > 0 {
            let t = (r[k] as u64) + carry;
            r[k] = t as u32;
            carry = t >> 32;
            k += 1;
        }
    }
    trim(&mut r);
    r
}

fn mag_bits(a: &[u32]) -> usize {
    match a.last() {
        None => 0,
        Some(&t) => (a.len() - 1) * 32 + (32 - t.leading_zeros() as usize),
    }
}

fn mag_shl(a: &[u32], n: usize) -> Vec<u32> {
    if a.is_empty() {
        return Vec::new();
    }
    let limbs = n / 32;
    let bits = n % 32;
    let mut r = vec![0u32; limbs];
    if bits == 0 {
        r.extend_from_slice(a);
    } else {
        let mut carry = 0u32;
        for &x in a {
            r.push((x << bits) | carry);
            carry = x >> (32 - bits);
        }
        if carry != 0 {
            r.push(carry);
        }
    }
    r
}

fn mag_shr1(a: &[u32]) -> Vec<u32> {
    let mut r = vec![0u32; a.len()];
    for i in 0..a.len() {
        let hi = if i + 1 < a.len() { a[i + 1] << 31 } else { 0 };
        r[i] = (a[i] >> 1) | hi;
    }
    trim(&mut r);
    r
}

// b must be nonzero
fn mag_divmod(a: &[u32], b: &[u32]) -> (Vec<u32>, Vec<u32>) {
    if mag_cmp(a, b) == Ordering::Less {
        return (Vec::new(), a.to_vec());
    }
    if b.len() == 1 {
        let d = b[0] as u64;
        let mut q = vec![0u32; a.len()];
        let mut rem: u64 = 0;
        for i in (0..a.len()).rev() {
            let cur = (rem << 32) | a[i] as u64;
            q[i] = (cur / d) as u32;
            rem = cur % d;
        }
        trim(&mut q);
        let mut r = vec![rem as u32];
        trim(&mut r);
        return (q, r);
    }
    let bl = mag_bits(b);
    let al = mag_bits(a);
    let mut sh = al - bl;
    let mut d = mag_shl(b, sh);
    let mut rem = a.to_vec();
    let mut q = vec![0u32; sh / 32 + 1];
    loop {
        if mag_cmp(&rem, &d) != Ordering::Less {
            rem = mag_sub(&rem, &d);
            q[sh / 32] |= 1u32 << (sh % 32);
        }
        if sh == 0 {
            break;
        }
        sh -= 1;
        d = mag_shr1(&d);
    }
    trim(&mut q);
    (q, rem)
}

fn gcd_mag(a: &[u32], b: &[u32]) -> Vec<u32> {
    let mut x = a.to_vec();
    let mut y = b.to_vec();
    while !y.is_empty() {
        let (_, r) = mag_divmod(&x, &y);
        x = y;
        y = r;
    }
    x
}

fn mul_small_add(m: &mut Vec<u32>, k: u32, add: u32) {
    let mut carry = add as u64;
    for x in m.iter_mut() {
        let t = (*x as u64) * (k as u64) + carry;
        *x = t as u32;
        carry = t >> 32;
    }
    if carry > 0 {
        m.push(carry as u32);
    }
}

fn mag_to_dec(m: &[u32]) -> String {
    if m.is_empty() {
        return "0".to_string();
    }
    let mut cur = m.to_vec();
    let mut chunks: Vec<u32> = Vec::new();
    while !cur.is_empty() {
        let (q, r) = mag_divmod(&cur, &[1_000_000_000u32]);
        chunks.push(if r.is_empty() { 0 } else { r[0] });
        cur = q;
    }
    let mut s = chunks[chunks.len() - 1].to_string();
    for c in chunks.iter().rev().skip(1) {
        s.push_str(&format!("{:09}", c));
    }
    s
}

fn big_from_dec(s: &str) -> Big {
    let mut m: Vec<u32> = Vec::new();
    for b in s.bytes() {
        mul_small_add(&mut m, 10, (b - b'0') as u32);
    }
    Big::from_mag(false, m)
}

fn gcd_i64(mut a: i64, mut b: i64) -> i64 {
    while b != 0 {
        let t = a % b;
        a = b;
        b = t;
    }
    a
}

// ---------------- signed big integers ----------------

#[derive(Clone, Debug, PartialEq, Eq)]
struct Big {
    neg: bool,
    mag: Vec<u32>,
}

impl Big {
    fn from_mag(neg: bool, mut mag: Vec<u32>) -> Big {
        trim(&mut mag);
        let neg = neg && !mag.is_empty();
        Big { neg, mag }
    }
    fn zero() -> Big {
        Big::from_mag(false, Vec::new())
    }
    fn from_u64(v: u64) -> Big {
        Big::from_mag(false, vec![v as u32, (v >> 32) as u32])
    }
    fn from_i64(v: i64) -> Big {
        let u = v.unsigned_abs();
        Big::from_mag(v < 0, vec![u as u32, (u >> 32) as u32])
    }
    fn is_zero(&self) -> bool {
        self.mag.is_empty()
    }
    fn is_one(&self) -> bool {
        !self.neg && self.mag.len() == 1 && self.mag[0] == 1
    }
    fn bneg(&self) -> Big {
        Big::from_mag(!self.neg, self.mag.clone())
    }
    fn babs(&self) -> Big {
        Big::from_mag(false, self.mag.clone())
    }
    fn badd(&self, o: &Big) -> Big {
        if self.neg == o.neg {
            Big::from_mag(self.neg, mag_add(&self.mag, &o.mag))
        } else if mag_cmp(&self.mag, &o.mag) == Ordering::Less {
            Big::from_mag(o.neg, mag_sub(&o.mag, &self.mag))
        } else {
            Big::from_mag(self.neg, mag_sub(&self.mag, &o.mag))
        }
    }
    fn bsub(&self, o: &Big) -> Big {
        self.badd(&o.bneg())
    }
    fn bmul(&self, o: &Big) -> Big {
        Big::from_mag(self.neg != o.neg, mag_mul(&self.mag, &o.mag))
    }
    // truncating division; o nonzero
    fn bdivrem(&self, o: &Big) -> (Big, Big) {
        let (q, r) = mag_divmod(&self.mag, &o.mag);
        (Big::from_mag(self.neg != o.neg, q), Big::from_mag(self.neg, r))
    }
    fn bcmp(&self, o: &Big) -> Ordering {
        match (self.neg, o.neg) {
            (false, true) => Ordering::Greater,
            (true, false) => Ordering::Less,
            (false, false) => mag_cmp(&self.mag, &o.mag),
            (true, true) => mag_cmp(&o.mag, &self.mag),
        }
    }
}

fn big_dec(b: &Big) -> String {
    let s = mag_to_dec(&b.mag);
    if b.neg { format!("-{}", s) } else { s }
}

fn dec_len(b: &Big) -> usize {
    mag_to_dec(&b.mag).len()
}

fn pow_big(b: &Big, mut e: u64) -> Big {
    let mut result = Big::from_u64(1);
    let mut base = b.clone();
    while e > 0 {
        if e & 1 == 1 {
            result = result.bmul(&base);
        }
        e >>= 1;
        if e > 0 {
            base = base.bmul(&base);
        }
    }
    result
}

fn pow10(k: u64) -> Big {
    pow_big(&Big::from_u64(10), k)
}

// exact q-th root of nonnegative n, if it exists
fn int_root(n: &Big, q: u32) -> Option<Big> {
    if n.is_zero() {
        return Some(Big::zero());
    }
    let top = mag_bits(&n.mag) / (q as usize) + 1;
    let mut r: Vec<u32> = Vec::new();
    for b in (0..=top).rev() {
        let cand = mag_add(&r, &mag_shl(&[1u32], b));
        let pw = pow_big(&Big::from_mag(false, cand.clone()), q as u64);
        if pw.bcmp(n) != Ordering::Greater {
            r = cand;
        }
    }
    let rb = Big::from_mag(false, r);
    if pow_big(&rb, q as u64).bcmp(n) == Ordering::Equal {
        Some(rb)
    } else {
        None
    }
}

// ---------------- exact rationals (d > 0, reduced) ----------------

#[derive(Clone, Debug, PartialEq, Eq)]
struct Rat {
    n: Big,
    d: Big,
}

impl Rat {
    fn new(n: Big, d: Big) -> Rat {
        let (n, d) = if d.neg { (n.bneg(), d.bneg()) } else { (n, d) };
        let g = gcd_mag(&n.mag, &d.mag);
        let nn = Big::from_mag(n.neg, mag_divmod(&n.mag, &g).0);
        let dd = Big::from_mag(false, mag_divmod(&d.mag, &g).0);
        Rat { n: nn, d: dd }
    }
    fn int(b: Big) -> Rat {
        Rat { n: b, d: Big::from_u64(1) }
    }
    fn zero() -> Rat {
        Rat::int(Big::zero())
    }
    fn one() -> Rat {
        Rat::int(Big::from_u64(1))
    }
    fn is_zero(&self) -> bool {
        self.n.is_zero()
    }
    fn is_neg(&self) -> bool {
        self.n.neg
    }
    fn is_int(&self) -> bool {
        self.d.is_one()
    }
    fn radd(&self, o: &Rat) -> Rat {
        Rat::new(self.n.bmul(&o.d).badd(&o.n.bmul(&self.d)), self.d.bmul(&o.d))
    }
    fn rsub(&self, o: &Rat) -> Rat {
        Rat::new(self.n.bmul(&o.d).bsub(&o.n.bmul(&self.d)), self.d.bmul(&o.d))
    }
    fn rmul(&self, o: &Rat) -> Rat {
        Rat::new(self.n.bmul(&o.n), self.d.bmul(&o.d))
    }
    // o nonzero
    fn rdiv(&self, o: &Rat) -> Rat {
        Rat::new(self.n.bmul(&o.d), self.d.bmul(&o.n))
    }
    fn rneg(&self) -> Rat {
        Rat { n: self.n.bneg(), d: self.d.clone() }
    }
    fn rabs(&self) -> Rat {
        Rat { n: self.n.babs(), d: self.d.clone() }
    }
    fn pow_int(&self, k: i64) -> Rat {
        let e = k.unsigned_abs();
        let pn = pow_big(&self.n, e);
        let pd = pow_big(&self.d, e);
        if k < 0 { Rat::new(pd, pn) } else { Rat::new(pn, pd) }
    }
}

fn fmt_exp(r: &Rat) -> String {
    if r.is_int() {
        big_dec(&r.n)
    } else {
        format!("({}/{})", big_dec(&r.n), big_dec(&r.d))
    }
}

// x^(p/q), q reduced, 1 <= q; errors DIVZERO / DOMAIN / IRRATIONAL
fn rat_pow_frac(x: &Rat, p: i64, q: u32) -> Res<Rat> {
    if p == 0 {
        return Ok(Rat::one());
    }
    if x.is_zero() {
        return if p < 0 { Err("DIVZERO") } else { Ok(Rat::zero()) };
    }
    let y = x.pow_int(p);
    if q == 1 {
        return Ok(y);
    }
    if y.is_zero() {
        return Ok(Rat::zero());
    }
    let neg = y.is_neg();
    if neg && q % 2 == 0 {
        return Err("DOMAIN");
    }
    let a = int_root(&y.n.babs(), q);
    let b = int_root(&y.d, q);
    match (a, b) {
        (Some(a), Some(b)) => Ok(Rat::new(if neg { a.bneg() } else { a }, b)),
        _ => Err("IRRATIONAL"),
    }
}

// ---------------- rounding and number output ----------------

fn cmp_rat_pow10(n: &Big, d: &Big, k: i64) -> Ordering {
    if k >= 0 {
        n.bcmp(&d.bmul(&pow10(k as u64)))
    } else {
        n.bmul(&pow10((-k) as u64)).bcmp(d)
    }
}

// |x| ~= q * 10^(e-11), q has 12 digits, round half to even
fn round12(x: &Rat) -> (Big, i64) {
    let n = x.n.babs();
    let d = x.d.clone();
    let mut e = dec_len(&n) as i64 - dec_len(&d) as i64 - 1;
    while cmp_rat_pow10(&n, &d, e + 1) != Ordering::Less {
        e += 1;
    }
    let scale = 11 - e;
    let (num, den) = if scale >= 0 {
        (n.bmul(&pow10(scale as u64)), d.clone())
    } else {
        (n.clone(), d.bmul(&pow10((-scale) as u64)))
    };
    let (q, r) = num.bdivrem(&den);
    let twice = r.bmul(&Big::from_u64(2));
    let odd = q.mag.first().map_or(false, |v| (v & 1) == 1);
    let q = match twice.bcmp(&den) {
        Ordering::Greater => q.badd(&Big::from_u64(1)),
        Ordering::Equal if odd => q.badd(&Big::from_u64(1)),
        _ => q,
    };
    if q.bcmp(&pow10(12)) != Ordering::Less {
        (pow10(11), e + 1)
    } else {
        (q, e)
    }
}

fn fmt_num(x: &Rat) -> String {
    if x.is_zero() {
        return "0".to_string();
    }
    let (q, e) = round12(x);
    let full = mag_to_dec(&q.mag);
    let ds = full.trim_end_matches('0').to_string();
    let sign = if x.is_neg() { "-" } else { "" };
    if e < -6 || e > 14 {
        let mut s = String::from(sign);
        s.push_str(&ds[..1]);
        if ds.len() > 1 {
            s.push('.');
            s.push_str(&ds[1..]);
        }
        s.push('e');
        s.push_str(&e.to_string());
        return s;
    }
    let (ip, fp) = if e >= 0 {
        let k = (e + 1) as usize;
        let ip = if ds.len() >= k {
            ds[..k].to_string()
        } else {
            format!("{}{}", ds, "0".repeat(k - ds.len()))
        };
        let fp = if ds.len() > k { ds[k..].to_string() } else { String::new() };
        (ip, fp)
    } else {
        let z = (-e - 1) as usize;
        ("0".to_string(), format!("{}{}", "0".repeat(z), ds))
    };
    let mut s = String::from(sign);
    s.push_str(&ip);
    if !fp.is_empty() {
        s.push('.');
        s.push_str(&fp);
    }
    s
}

// the last part of a unit list: cur / 10^t as a plain decimal
fn last_text(cur: &Big, t: i64) -> String {
    if t == 0 {
        return big_dec(cur);
    }
    let pt = pow10(t as u64);
    let (ip, fp) = cur.bdivrem(&pt);
    let mut fs = mag_to_dec(&fp.mag);
    while (fs.len() as i64) < t {
        fs.insert(0, '0');
    }
    let fs = fs.trim_end_matches('0').to_string();
    let mut s = big_dec(&ip);
    if !fs.is_empty() {
        s.push('.');
        s.push_str(&fs);
    }
    s
}

// ---------------- quantities ----------------

#[derive(Clone)]
struct Qty {
    v: Rat,
    dim: Dim,
}

fn dim_zero() -> Dim {
    std::array::from_fn(|_| Rat::zero())
}

fn dim_is_zero(d: &Dim) -> bool {
    d.iter().all(|r| r.is_zero())
}

fn qadd(a: &Qty, b: &Qty, sub: bool) -> Res<Qty> {
    if a.dim != b.dim {
        return Err("DIMENSION");
    }
    let v = if sub { a.v.rsub(&b.v) } else { a.v.radd(&b.v) };
    Ok(Qty { v, dim: a.dim.clone() })
}

fn qmul(a: &Qty, b: &Qty) -> Qty {
    Qty {
        v: a.v.rmul(&b.v),
        dim: std::array::from_fn(|i| a.dim[i].radd(&b.dim[i])),
    }
}

fn qdiv(a: &Qty, b: &Qty) -> Res<Qty> {
    if b.v.is_zero() {
        return Err("DIVZERO");
    }
    Ok(Qty {
        v: a.v.rdiv(&b.v),
        dim: std::array::from_fn(|i| a.dim[i].rsub(&b.dim[i])),
    })
}

fn qpow(a: &Qty, p: i64, q: u32) -> Res<Qty> {
    let v = rat_pow_frac(&a.v, p, q)?;
    let f = Rat::new(Big::from_i64(p), Big::from_u64(q as u64));
    Ok(Qty {
        v,
        dim: std::array::from_fn(|i| a.dim[i].rmul(&f)),
    })
}

fn fmt_qty(q: &Qty) -> String {
    let mut s = fmt_num(&q.v);
    let mut parts: Vec<String> = Vec::new();
    for i in 0..7 {
        let e = &q.dim[i];
        if e.is_zero() {
            continue;
        }
        if *e == Rat::one() {
            parts.push(BASE[i].to_string());
        } else {
            parts.push(format!("{}^{}", BASE[i], fmt_exp(e)));
        }
    }
    for p in parts {
        s.push(' ');
        s.push_str(&p);
    }
    s
}

// units: validated list (name as written, quantity), at least 2 entries
fn fmt_list(v: &Qty, units: &[(String, Qty)]) -> String {
    let n = units.len();
    let lab = units[n - 1].1.v.rabs();
    let a = v.v.rabs().rdiv(&lab);
    let total_nonzero = !a.is_zero();
    let (yint, t) = if a.is_zero() {
        (Big::zero(), 0i64)
    } else {
        let (q, e) = round12(&a);
        let t = if e < 11 { 11 - e } else { 0 };
        let k = e - 11 + t;
        (q.bmul(&pow10(k as u64)), t)
    };
    let pt = pow10(t as u64);
    let mut cur = yint;
    let mut parts: Vec<String> = Vec::new();
    for i in 0..n - 1 {
        let m = units[i].1.v.rabs().rdiv(&lab);
        let div = pt.bmul(&m.n);
        let (c, r) = cur.bdivrem(&div);
        cur = r;
        if !c.is_zero() {
            parts.push(format!("{} {}", mag_to_dec(&c.mag), units[i].0));
        }
    }
    parts.push(format!("{} {}", last_text(&cur, t), units[n - 1].0));
    if v.v.is_neg() && total_nonzero {
        parts[0].insert(0, '-');
    }
    parts.join(" ")
}

// ---------------- tokens and parsing ----------------

#[derive(Clone, Debug, PartialEq)]
enum Tok {
    Num(String),
    Ident(String),
    Var(String),
    Op(char),
}

fn tokenize(s: &str) -> Option<Vec<Tok>> {
    let c: Vec<char> = s.chars().collect();
    let n = c.len();
    let mut i = 0;
    let mut out = Vec::new();
    while i < n {
        let ch = c[i];
        if ch.is_whitespace() {
            i += 1;
        } else if ch.is_ascii_digit() {
            let st = i;
            while i < n && c[i].is_ascii_digit() {
                i += 1;
            }
            if i + 1 < n && c[i] == '.' && c[i + 1].is_ascii_digit() {
                i += 1;
                while i < n && c[i].is_ascii_digit() {
                    i += 1;
                }
            }
            if i < n && c[i] == 'e' {
                let j = i + 1;
                let digit_at = |k: usize| k < n && c[k].is_ascii_digit();
                let signed = j < n && (c[j] == '+' || c[j] == '-') && digit_at(j + 1);
                if digit_at(j) || signed {
                    i = j;
                    if c[i] == '+' || c[i] == '-' {
                        i += 1;
                    }
                    while i < n && c[i].is_ascii_digit() {
                        i += 1;
                    }
                }
            }
            out.push(Tok::Num(c[st..i].iter().collect()));
        } else if ch.is_ascii_alphabetic() {
            let st = i;
            while i < n && c[i].is_ascii_alphabetic() {
                i += 1;
            }
            out.push(Tok::Ident(c[st..i].iter().collect()));
        } else if ch == '$' {
            let st = i;
            i += 1;
            let s0 = i;
            while i < n && c[i].is_ascii_alphabetic() {
                i += 1;
            }
            if i == s0 {
                return None;
            }
            out.push(Tok::Var(c[st..i].iter().collect()));
        } else if "+-*/^(),=".contains(ch) {
            out.push(Tok::Op(ch));
            i += 1;
        } else {
            return None;
        }
    }
    Some(out)
}

#[derive(Debug)]
enum Expr {
    Num(Rat),
    Unit(String),
    Var(String),
    Neg(Box<Expr>),
    Abs(Box<Expr>),
    Pow(Box<Expr>, i64, u32),
    Bin(char, Box<Expr>, Box<Expr>),
}

struct Parser<'a> {
    t: &'a [Tok],
    pos: usize,
}

impl<'a> Parser<'a> {
    fn peek_op(&self, c: char) -> bool {
        matches!(self.t.get(self.pos), Some(Tok::Op(x)) if *x == c)
    }
    fn peek_word(&self, w: &str) -> bool {
        matches!(self.t.get(self.pos), Some(Tok::Ident(x)) if x.as_str() == w)
    }
    fn starts_power(&self) -> bool {
        match self.t.get(self.pos) {
            Some(Tok::Ident(s)) => s.as_str() != "per" && s.as_str() != "IN",
            Some(Tok::Var(_)) => true,
            Some(Tok::Op('(')) => true,
            _ => false,
        }
    }
    fn sum(&mut self) -> Result<Expr, ()> {
        let mut e = self.product()?;
        loop {
            let op = if self.peek_op('+') {
                '+'
            } else if self.peek_op('-') {
                '-'
            } else {
                break;
            };
            self.pos += 1;
            let r = self.product()?;
            e = Expr::Bin(op, Box::new(e), Box::new(r));
        }
        Ok(e)
    }
    fn product(&mut self) -> Result<Expr, ()> {
        let mut e = self.factor()?;
        loop {
            let op = if self.peek_op('*') {
                '*'
            } else if self.peek_op('/') || self.peek_word("per") {
                '/'
            } else {
                break;
            };
            self.pos += 1;
            let r = self.factor()?;
            e = Expr::Bin(op, Box::new(e), Box::new(r));
        }
        Ok(e)
    }
    fn factor(&mut self) -> Result<Expr, ()> {
        if self.peek_op('-') {
            self.pos += 1;
            let f = self.factor()?;
            return Ok(Expr::Neg(Box::new(f)));
        }
        if self.peek_op('+') {
            self.pos += 1;
            return self.factor();
        }
        self.juxta()
    }
    fn juxta(&mut self) -> Result<Expr, ()> {
        let mut e = self.power()?;
        while self.starts_power() {
            let r = self.power()?;
            e = Expr::Bin('*', Box::new(e), Box::new(r));
        }
        Ok(e)
    }
    fn power(&mut self) -> Result<Expr, ()> {
        let base = self.atom()?;
        if self.peek_op('^') {
            self.pos += 1;
            let (p, q) = self.exponent()?;
            return Ok(Expr::Pow(Box::new(base), p, q));
        }
        Ok(base)
    }
    fn int_tok(&mut self) -> Result<i64, ()> {
        let t = self.t;
        match t.get(self.pos) {
            Some(Tok::Num(s)) if !s.is_empty() && s.bytes().all(|b| b.is_ascii_digit()) => {
                let mut v: i64 = 0;
                for b in s.bytes() {
                    v = v.saturating_mul(10).saturating_add((b - b'0') as i64);
                }
                self.pos += 1;
                Ok(v)
            }
            _ => Err(()),
        }
    }
    fn exponent(&mut self) -> Result<(i64, u32), ()> {
        if self.peek_op('(') {
            self.pos += 1;
            let neg = self.peek_op('-');
            if neg {
                self.pos += 1;
            }
            let p0 = self.int_tok()?;
            let p = if neg { -p0 } else { p0 };
            if !self.peek_op('/') {
                return Err(());
            }
            self.pos += 1;
            let q0 = self.int_tok()?;
            if !self.peek_op(')') {
                return Err(());
            }
            self.pos += 1;
            if q0 == 0 {
                return Err(());
            }
            let g = gcd_i64(p.abs(), q0);
            let (p, q) = (p / g, q0 / g);
            if q > 9 || p < -60 * q || p > 60 * q {
                return Err(());
            }
            Ok((p, q as u32))
        } else {
            let neg = self.peek_op('-');
            if neg {
                self.pos += 1;
            }
            let v0 = self.int_tok()?;
            let v = if neg { -v0 } else { v0 };
            if v.abs() > 60 {
                return Err(());
            }
            Ok((v, 1))
        }
    }
    fn atom(&mut self) -> Result<Expr, ()> {
        let t = self.t;
        let tok = t.get(self.pos).ok_or(())?;
        self.pos += 1;
        match tok {
            Tok::Num(s) => Ok(Expr::Num(parse_num(s))),
            Tok::Var(s) => Ok(Expr::Var(s.clone())),
            Tok::Ident(s) => {
                if (s.as_str() == "sqrt" || s.as_str() == "abs") && self.peek_op('(') {
                    self.pos += 1;
                    let inner = self.sum()?;
                    if !self.peek_op(')') {
                        return Err(());
                    }
                    self.pos += 1;
                    if s.as_str() == "sqrt" {
                        Ok(Expr::Pow(Box::new(inner), 1, 2))
                    } else {
                        Ok(Expr::Abs(Box::new(inner)))
                    }
                } else if s.as_str() == "per" || s.as_str() == "IN" {
                    Err(())
                } else {
                    Ok(Expr::Unit(s.clone()))
                }
            }
            Tok::Op('(') => {
                let e = self.sum()?;
                if !self.peek_op(')') {
                    return Err(());
                }
                self.pos += 1;
                Ok(e)
            }
            _ => Err(()),
        }
    }
}

fn parse_num(s: &str) -> Rat {
    let (mant, exp) = match s.find('e') {
        Some(i) => (&s[..i], s[i + 1..].parse::<i64>().unwrap_or(0)),
        None => (s, 0),
    };
    let (ip, fp) = match mant.find('.') {
        Some(i) => (&mant[..i], &mant[i + 1..]),
        None => (mant, ""),
    };
    let digits = format!("{}{}", ip, fp);
    let m = big_from_dec(&digits);
    let e10 = exp - fp.len() as i64;
    if e10 >= 0 {
        Rat::int(m.bmul(&pow10(e10 as u64)))
    } else {
        Rat::new(m, pow10((-e10) as u64))
    }
}

fn parse_all(t: &[Tok]) -> Option<Expr> {
    let mut p = Parser { t, pos: 0 };
    let e = p.sum().ok()?;
    if p.pos == t.len() { Some(e) } else { None }
}

// ---------------- state and evaluation ----------------

struct State {
    units: HashMap<String, Qty>,
    prefixes: HashMap<String, Rat>,
    vars: HashMap<String, Qty>,
}

impl State {
    fn new() -> State {
        let mut units: HashMap<String, Qty> = HashMap::new();
        for i in 0..7 {
            let mut dim = dim_zero();
            dim[i] = Rat::one();
            units.insert(BASE[i].to_string(), Qty { v: Rat::one(), dim });
        }
        State {
            units,
            prefixes: HashMap::new(),
            vars: HashMap::new(),
        }
    }

    fn exact(&self, name: &str) -> Option<Qty> {
        self.units.get(name).cloned()
    }

    fn prefixed(&self, name: &str) -> Option<Qty> {
        for i in (1..name.len()).rev() {
            let (p, rest) = name.split_at(i);
            if let Some(pv) = self.prefixes.get(p) {
                if let Some(u) = self.units.get(rest) {
                    return Some(Qty {
                        v: pv.rmul(&u.v),
                        dim: u.dim.clone(),
                    });
                }
            }
        }
        None
    }

    fn lookup_unit(&self, name: &str) -> Option<Qty> {
        if let Some(q) = self.exact(name) {
            return Some(q);
        }
        if let Some(q) = self.prefixed(name) {
            return Some(q);
        }
        let n = name.len();
        if n > 1 && name.ends_with('s') {
            let stripped = &name[..n - 1];
            if let Some(q) = self.exact(stripped) {
                return Some(q);
            }
            if let Some(q) = self.prefixed(stripped) {
                return Some(q);
            }
        }
        None
    }

    fn names_ok(&self, e: &Expr) -> bool {
        match e {
            Expr::Num(_) => true,
            Expr::Unit(n) => self.lookup_unit(n).is_some(),
            Expr::Var(n) => self.vars.contains_key(n),
            Expr::Neg(x) | Expr::Abs(x) | Expr::Pow(x, _, _) => self.names_ok(x),
            Expr::Bin(_, l, r) => self.names_ok(l) && self.names_ok(r),
        }
    }

    fn eval(&self, e: &Expr) -> Res<Qty> {
        match e {
            Expr::Num(r) => Ok(Qty {
                v: r.clone(),
                dim: dim_zero(),
            }),
            Expr::Unit(n) => self.lookup_unit(n).ok_or("NAME"),
            Expr::Var(n) => self.vars.get(n).cloned().ok_or("NAME"),
            Expr::Neg(x) => {
                let a = self.eval(x)?;
                Ok(Qty {
                    v: a.v.rneg(),
                    dim: a.dim,
                })
            }
            Expr::Abs(x) => {
                let a = self.eval(x)?;
                Ok(Qty {
                    v: a.v.rabs(),
                    dim: a.dim,
                })
            }
            Expr::Pow(x, p, q) => {
                let a = self.eval(x)?;
                qpow(&a, *p, *q)
            }
            Expr::Bin(op, l, r) => {
                let a = self.eval(l)?;
                let b = self.eval(r)?;
                match *op {
                    '+' => qadd(&a, &b, false),
                    '-' => qadd(&a, &b, true),
                    '*' => Ok(qmul(&a, &b)),
                    _ => qdiv(&a, &b),
                }
            }
        }
    }
}

// ---------------- commands ----------------

fn err(k: &str) -> Option<String> {
    Some(format!("ERROR {}", k))
}

fn cmd_unit(st: &mut State, toks: &[Tok]) -> Option<String> {
    let name = match (toks.get(1), toks.get(2)) {
        (Some(Tok::Ident(n)), Some(Tok::Op('='))) => n.clone(),
        _ => return err("SYNTAX"),
    };
    let ex = match parse_all(&toks[3..]) {
        Some(e) => e,
        None => return err("SYNTAX"),
    };
    if name.len() > 12 || name == "per" || name == "IN" {
        return err("SYNTAX");
    }
    if st.units.contains_key(&name) || !st.names_ok(&ex) {
        return err("NAME");
    }
    match st.eval(&ex) {
        Ok(q) => {
            st.units.insert(name, q);
            None
        }
        Err(k) => err(k),
    }
}

fn cmd_prefix(st: &mut State, toks: &[Tok]) -> Option<String> {
    let name = match (toks.get(1), toks.get(2)) {
        (Some(Tok::Ident(n)), Some(Tok::Op('='))) => n.clone(),
        _ => return err("SYNTAX"),
    };
    let ex = match parse_all(&toks[3..]) {
        Some(e) => e,
        None => return err("SYNTAX"),
    };
    if st.prefixes.contains_key(&name) || !st.names_ok(&ex) {
        return err("NAME");
    }
    let q = match st.eval(&ex) {
        Ok(q) => q,
        Err(k) => return err(k),
    };
    if !dim_is_zero(&q.dim) {
        return err("DIMENSION");
    }
    if q.v.is_zero() {
        return err("DIVZERO");
    }
    st.prefixes.insert(name, q.v);
    None
}

fn cmd_let(st: &mut State, toks: &[Tok]) -> Option<String> {
    let name = match (toks.get(1), toks.get(2)) {
        (Some(Tok::Var(n)), Some(Tok::Op('='))) => n.clone(),
        _ => return err("SYNTAX"),
    };
    let ex = match parse_all(&toks[3..]) {
        Some(e) => e,
        None => return err("SYNTAX"),
    };
    if !st.names_ok(&ex) {
        return err("NAME");
    }
    match st.eval(&ex) {
        Ok(q) => {
            st.vars.insert(name, q);
            None
        }
        Err(k) => err(k),
    }
}

fn cmd_show(st: &State, toks: &[Tok]) -> Option<String> {
    let mut p = Parser { t: toks, pos: 1 };
    let ex = match p.sum() {
        Ok(e) => e,
        Err(_) => return err("SYNTAX"),
    };
    let mut names: Vec<String> = Vec::new();
    if p.pos < toks.len() {
        if !p.peek_word("IN") {
            return err("SYNTAX");
        }
        p.pos += 1;
        loop {
            match toks.get(p.pos) {
                Some(Tok::Ident(n)) => names.push(n.clone()),
                _ => return err("SYNTAX"),
            }
            p.pos += 1;
            if p.peek_op(',') {
                p.pos += 1;
            } else {
                break;
            }
        }
        if p.pos != toks.len() {
            return err("SYNTAX");
        }
    }
    if !st.names_ok(&ex) || names.iter().any(|n| st.lookup_unit(n).is_none()) {
        return err("NAME");
    }
    let val = match st.eval(&ex) {
        Ok(v) => v,
        Err(k) => return err(k),
    };
    if names.is_empty() {
        return Some(fmt_qty(&val));
    }
    let units: Vec<(String, Qty)> = names
        .iter()
        .map(|n| (n.clone(), st.lookup_unit(n).unwrap()))
        .collect();
    if units.iter().any(|(_, u)| u.dim != val.dim) {
        return err("DIMENSION");
    }
    if units.len() == 1 {
        let u = &units[0].1;
        if u.v.is_zero() {
            return err("DIVZERO");
        }
        return Some(format!("{} {}", fmt_num(&val.v.rdiv(&u.v)), units[0].0));
    }
    for i in 0..units.len() - 1 {
        let next = &units[i + 1].1;
        if next.v.is_zero() {
            return err("UNITS");
        }
        let r = units[i].1.v.rdiv(&next.v);
        if r.is_zero() || r.is_neg() || !r.is_int() {
            return err("UNITS");
        }
    }
    Some(fmt_list(&val, &units))
}

fn process(st: &mut State, line: &str) -> Option<String> {
    let toks = match tokenize(line) {
        Some(t) => t,
        None => return err("SYNTAX"),
    };
    let cmd = match toks.first() {
        None => return None,
        Some(Tok::Ident(s)) => s.clone(),
        Some(_) => return err("SYNTAX"),
    };
    match cmd.as_str() {
        "UNIT" => cmd_unit(st, &toks),
        "PREFIX" => cmd_prefix(st, &toks),
        "LET" => cmd_let(st, &toks),
        "SHOW" => cmd_show(st, &toks),
        _ => err("SYNTAX"),
    }
}

fn main() {
    let mut input = String::new();
    let _ = io::stdin().read_to_string(&mut input);
    let mut st = State::new();
    let stdout = io::stdout();
    let mut out = io::BufWriter::new(stdout.lock());
    for line in input.lines() {
        if let Some(s) = process(&mut st, line) {
            let _ = writeln!(out, "{}", s);
        }
    }
    let _ = out.flush();
}
