use std::cmp::Ordering;
use std::collections::HashMap;
use std::io::{self, Read, Write};

// ============================================================================
// Errors
// ============================================================================

#[derive(Clone, Copy, Debug, PartialEq)]
enum Kind {
    Syntax,
    Name,
    Dimension,
    DivZero,
    Domain,
    Irrational,
    Units,
}

impl Kind {
    fn text(self) -> &'static str {
        match self {
            Kind::Syntax => "SYNTAX",
            Kind::Name => "NAME",
            Kind::Dimension => "DIMENSION",
            Kind::DivZero => "DIVZERO",
            Kind::Domain => "DOMAIN",
            Kind::Irrational => "IRRATIONAL",
            Kind::Units => "UNITS",
        }
    }
}

// ============================================================================
// Big unsigned integers (base 2^32, little endian, no leading zero limbs)
// ============================================================================

#[derive(Clone, Debug, PartialEq, Eq)]
struct BU(Vec<u32>);

fn shl_limbs(x: &[u32], s: u32, extra: usize) -> Vec<u32> {
    let mut r = vec![0u32; x.len() + extra];
    if s == 0 {
        r[..x.len()].copy_from_slice(x);
        return r;
    }
    for i in 0..x.len() {
        r[i] |= x[i] << s;
        if i + 1 < r.len() {
            r[i + 1] |= x[i] >> (32 - s);
        }
    }
    r
}

impl BU {
    fn zero() -> BU {
        BU(Vec::new())
    }

    fn one() -> BU {
        BU::from_u64(1)
    }

    fn from_u64(mut x: u64) -> BU {
        let mut v = Vec::new();
        while x > 0 {
            v.push(x as u32);
            x >>= 32;
        }
        BU(v)
    }

    fn from_dec(s: &str) -> BU {
        let ten = BU::from_u64(10);
        let mut acc = BU::zero();
        for b in s.bytes() {
            acc = acc.mul(&ten).add(&BU::from_u64((b - b'0') as u64));
        }
        acc
    }

    fn is_zero(&self) -> bool {
        self.0.is_empty()
    }

    fn low_u64(&self) -> u64 {
        let lo = self.0.first().copied().unwrap_or(0) as u64;
        let hi = self.0.get(1).copied().unwrap_or(0) as u64;
        lo | (hi << 32)
    }

    fn bits(&self) -> u64 {
        match self.0.last() {
            None => 0,
            Some(&top) => (self.0.len() as u64 - 1) * 32 + (32 - top.leading_zeros()) as u64,
        }
    }

    fn trimmed(mut self) -> BU {
        while let Some(&0) = self.0.last() {
            self.0.pop();
        }
        self
    }

    fn cmp_bu(&self, o: &BU) -> Ordering {
        if self.0.len() != o.0.len() {
            return self.0.len().cmp(&o.0.len());
        }
        for i in (0..self.0.len()).rev() {
            if self.0[i] != o.0[i] {
                return self.0[i].cmp(&o.0[i]);
            }
        }
        Ordering::Equal
    }

    fn add(&self, o: &BU) -> BU {
        let n = self.0.len().max(o.0.len());
        let mut r = Vec::with_capacity(n + 1);
        let mut carry = 0u64;
        for i in 0..n {
            let a = self.0.get(i).copied().unwrap_or(0) as u64;
            let b = o.0.get(i).copied().unwrap_or(0) as u64;
            let s = a + b + carry;
            r.push(s as u32);
            carry = s >> 32;
        }
        if carry > 0 {
            r.push(carry as u32);
        }
        BU(r).trimmed()
    }

    // requires self >= o
    fn sub(&self, o: &BU) -> BU {
        let mut r = Vec::with_capacity(self.0.len());
        let mut borrow = 0i64;
        for i in 0..self.0.len() {
            let mut d = self.0[i] as i64 - borrow - o.0.get(i).copied().unwrap_or(0) as i64;
            if d < 0 {
                d += 1i64 << 32;
                borrow = 1;
            } else {
                borrow = 0;
            }
            r.push(d as u32);
        }
        BU(r).trimmed()
    }

    fn mul(&self, o: &BU) -> BU {
        if self.is_zero() || o.is_zero() {
            return BU::zero();
        }
        let mut r = vec![0u32; self.0.len() + o.0.len()];
        for i in 0..self.0.len() {
            let a = self.0[i] as u64;
            let mut carry = 0u64;
            for j in 0..o.0.len() {
                let t = a * (o.0[j] as u64) + (r[i + j] as u64) + carry;
                r[i + j] = t as u32;
                carry = t >> 32;
            }
            r[i + o.0.len()] = carry as u32;
        }
        BU(r).trimmed()
    }

    fn pow(&self, mut e: u32) -> BU {
        let mut result = BU::one();
        let mut base = self.clone();
        while e > 0 {
            if e & 1 == 1 {
                result = result.mul(&base);
            }
            e >>= 1;
            if e > 0 {
                base = base.mul(&base);
            }
        }
        result
    }

    fn divmod_small(&self, d: u32) -> (BU, u32) {
        let mut q = vec![0u32; self.0.len()];
        let mut rem = 0u64;
        for i in (0..self.0.len()).rev() {
            let cur = (rem << 32) | self.0[i] as u64;
            q[i] = (cur / d as u64) as u32;
            rem = cur % d as u64;
        }
        (BU(q).trimmed(), rem as u32)
    }

    // Knuth algorithm D. v must be nonzero.
    fn divmod(&self, v: &BU) -> (BU, BU) {
        if self.cmp_bu(v) == Ordering::Less {
            return (BU::zero(), self.clone());
        }
        let n = v.0.len();
        if n == 1 {
            let (q, r) = self.divmod_small(v.0[0]);
            return (q, BU::from_u64(r as u64));
        }
        let m = self.0.len() - n;
        let s = v.0[n - 1].leading_zeros();
        let vn = shl_limbs(&v.0, s, 0);
        let mut un = shl_limbs(&self.0, s, 1);
        let mut q = vec![0u32; m + 1];
        let b: u64 = 1 << 32;
        for j in (0..=m).rev() {
            let num = ((un[j + n] as u64) << 32) | un[j + n - 1] as u64;
            let mut qhat = num / vn[n - 1] as u64;
            let mut rhat = num % vn[n - 1] as u64;
            loop {
                if qhat >= b || qhat * (vn[n - 2] as u64) > ((rhat << 32) | un[j + n - 2] as u64) {
                    qhat -= 1;
                    rhat += vn[n - 1] as u64;
                    if rhat < b {
                        continue;
                    }
                }
                break;
            }
            // multiply and subtract
            let mut k: i64 = 0;
            for i in 0..n {
                let p = qhat * (vn[i] as u64);
                let t: i64 = (un[i + j] as i64) - k - ((p & 0xFFFF_FFFF) as i64);
                un[i + j] = t as u32;
                k = ((p >> 32) as i64) - (t >> 32);
            }
            let t: i64 = (un[j + n] as i64) - k;
            un[j + n] = t as u32;
            q[j] = qhat as u32;
            if t < 0 {
                q[j] = q[j].wrapping_sub(1);
                let mut c: u64 = 0;
                for i in 0..n {
                    let t2 = un[i + j] as u64 + vn[i] as u64 + c;
                    un[i + j] = t2 as u32;
                    c = t2 >> 32;
                }
                un[j + n] = un[j + n].wrapping_add(c as u32);
            }
        }
        let mut r = vec![0u32; n];
        for i in 0..n {
            r[i] = if s == 0 {
                un[i]
            } else {
                (un[i] >> s) | (un[i + 1] << (32 - s))
            };
        }
        (BU(q).trimmed(), BU(r).trimmed())
    }

    fn with_bit(&self, bit: u64) -> BU {
        let mut v = self.0.clone();
        let li = (bit / 32) as usize;
        if v.len() <= li {
            v.resize(li + 1, 0);
        }
        v[li] |= 1u32 << (bit % 32);
        BU(v)
    }

    fn to_dec(&self) -> String {
        if self.is_zero() {
            return "0".to_string();
        }
        let mut chunks = Vec::new();
        let mut cur = self.clone();
        while !cur.is_zero() {
            let (q, r) = cur.divmod_small(1_000_000_000);
            chunks.push(r);
            cur = q;
        }
        let mut s = chunks.last().unwrap().to_string();
        for c in chunks.iter().rev().skip(1) {
            s.push_str(&format!("{:09}", c));
        }
        s
    }
}

fn gcd(a: &BU, b: &BU) -> BU {
    let mut a = a.clone();
    let mut b = b.clone();
    while !b.is_zero() {
        let r = a.divmod(&b).1;
        a = b;
        b = r;
    }
    a
}

fn pow10(k: u32) -> BU {
    BU::from_u64(10).pow(k)
}

// Exact integer k-th root (k >= 2); None if not a perfect k-th power.
fn kth_root(a: &BU, k: u32) -> Option<BU> {
    if a.is_zero() {
        return Some(BU::zero());
    }
    let kk = k as u64;
    let shift = (a.bits() + kk - 1) / kk;
    let mut x = BU::zero().with_bit(shift); // 2^shift >= root
    loop {
        let xp = x.pow(k - 1);
        let (q, _) = a.divmod(&xp);
        let y = x.mul(&BU::from_u64((k - 1) as u64)).add(&q).divmod_small(k).0;
        if y.cmp_bu(&x) != Ordering::Less {
            break;
        }
        x = y;
    }
    if x.pow(k) == *a { Some(x) } else { None }
}

// ============================================================================
// Exact rationals (sign + magnitude, reduced, den > 0)
// ============================================================================

#[derive(Clone, Debug, PartialEq)]
struct Q {
    neg: bool,
    n: BU,
    d: BU,
}

impl Q {
    fn zero() -> Q {
        Q { neg: false, n: BU::zero(), d: BU::one() }
    }

    fn one() -> Q {
        Q::from_bu(BU::one())
    }

    fn from_bu(n: BU) -> Q {
        Q { neg: false, n, d: BU::one() }
    }

    fn make(neg: bool, n: BU, d: BU) -> Q {
        if n.is_zero() {
            return Q::zero();
        }
        let g = gcd(&n, &d);
        if g == BU::one() {
            Q { neg, n, d }
        } else {
            Q { neg, n: n.divmod(&g).0, d: d.divmod(&g).0 }
        }
    }

    fn is_zero(&self) -> bool {
        self.n.is_zero()
    }

    fn is_one(&self) -> bool {
        *self == Q::one()
    }

    fn is_integer(&self) -> bool {
        self.d == BU::one()
    }

    fn negate(&self) -> Q {
        if self.is_zero() {
            self.clone()
        } else {
            Q { neg: !self.neg, n: self.n.clone(), d: self.d.clone() }
        }
    }

    fn abs(&self) -> Q {
        Q { neg: false, n: self.n.clone(), d: self.d.clone() }
    }

    fn add(&self, o: &Q) -> Q {
        let x = self.n.mul(&o.d);
        let y = o.n.mul(&self.d);
        let (neg, mag) = if self.neg == o.neg {
            (self.neg, x.add(&y))
        } else if x.cmp_bu(&y) != Ordering::Less {
            (self.neg, x.sub(&y))
        } else {
            (o.neg, y.sub(&x))
        };
        Q::make(neg, mag, self.d.mul(&o.d))
    }

    fn sub(&self, o: &Q) -> Q {
        self.add(&o.negate())
    }

    fn mul(&self, o: &Q) -> Q {
        Q::make(self.neg != o.neg, self.n.mul(&o.n), self.d.mul(&o.d))
    }

    // o must be nonzero
    fn div(&self, o: &Q) -> Q {
        Q::make(self.neg != o.neg, self.n.mul(&o.d), self.d.mul(&o.n))
    }

    // value of an integer-valued quantity with |value| small
    fn signed_i64(&self) -> i64 {
        let m = self.n.low_u64() as i64;
        if self.neg { -m } else { m }
    }
}

// ============================================================================
// Dimensions and quantities
// ============================================================================

const BASE: [&str; 7] = ["m", "kg", "s", "A", "K", "mol", "bit"];

type Dims = [Q; 7];

fn zero_dims() -> Dims {
    std::array::from_fn(|_| Q::zero())
}

fn dims_add(a: &Dims, b: &Dims) -> Dims {
    std::array::from_fn(|i| a[i].add(&b[i]))
}

fn dims_sub(a: &Dims, b: &Dims) -> Dims {
    std::array::from_fn(|i| a[i].sub(&b[i]))
}

fn dims_scale(a: &Dims, e: &Q) -> Dims {
    std::array::from_fn(|i| a[i].mul(e))
}

#[derive(Clone, Debug, PartialEq)]
struct Quant {
    v: Q,
    d: Dims,
}

// ============================================================================
// Rounding and formatting
// ============================================================================

// x > 0. Rounds to 12 significant digits (half to even).
// Returns (N, e) with N in [10^11, 10^12) and value = N * 10^(e-11).
fn round12(x: &Q) -> (BU, i64) {
    let ten11 = pow10(11);
    let ten12 = pow10(12);
    let mut e = (((x.n.bits() as f64) - (x.d.bits() as f64)) * 0.301_029_995_663_981_2).floor() as i64;
    loop {
        let k = 11 - e;
        let (num, den) = if k >= 0 {
            (x.n.mul(&pow10(k as u32)), x.d.clone())
        } else {
            (x.n.clone(), x.d.mul(&pow10((-k) as u32)))
        };
        let (mut q, r) = num.divmod(&den);
        if q.cmp_bu(&ten12) != Ordering::Less {
            e += 1;
            continue;
        }
        if q.cmp_bu(&ten11) == Ordering::Less {
            e -= 1;
            continue;
        }
        match r.add(&r).cmp_bu(&den) {
            Ordering::Greater => q = q.add(&BU::one()),
            Ordering::Equal => {
                if q.0[0] & 1 == 1 {
                    q = q.add(&BU::one());
                }
            }
            Ordering::Less => {}
        }
        if q == ten12 {
            return (ten11, e + 1);
        }
        return (q, e);
    }
}

// Rounded (to 12 significant digits) exact value of a nonnegative rational.
fn round_q(x: &Q) -> Q {
    if x.is_zero() {
        return Q::zero();
    }
    let (nn, e) = round12(x);
    if e >= 11 {
        Q::from_bu(nn.mul(&pow10((e - 11) as u32)))
    } else {
        Q::make(false, nn, pow10((11 - e) as u32))
    }
}

fn number_str(x: &Q) -> String {
    if x.is_zero() {
        return "0".to_string();
    }
    let (nn, e) = round12(&x.abs());
    let mut s = nn.to_dec();
    while s.ends_with('0') {
        s.pop();
    }
    let body = if e < -6 || e > 14 {
        let mut m = String::new();
        m.push_str(&s[..1]);
        if s.len() > 1 {
            m.push('.');
            m.push_str(&s[1..]);
        }
        format!("{}e{}", m, e)
    } else if e >= 0 {
        let il = (e + 1) as usize;
        if s.len() <= il {
            format!("{}{}", s, "0".repeat(il - s.len()))
        } else {
            format!("{}.{}", &s[..il], &s[il..])
        }
    } else {
        format!("0.{}{}", "0".repeat((-e - 1) as usize), s)
    };
    if x.neg {
        format!("-{}", body)
    } else {
        body
    }
}

// Exact plain decimal notation of a nonnegative rational whose denominator divides a power of 10.
fn plain_dec(x: &Q) -> String {
    let (ip, mut r) = x.n.divmod(&x.d);
    let mut s = ip.to_dec();
    if !r.is_zero() {
        s.push('.');
        let ten = BU::from_u64(10);
        while !r.is_zero() {
            let t = r.mul(&ten);
            let (dig, rr) = t.divmod(&x.d);
            s.push((b'0' + dig.low_u64() as u8) as char);
            r = rr;
        }
    }
    s
}

fn exp_str(q: &Q) -> String {
    let sign = if q.neg { "-" } else { "" };
    if q.is_integer() {
        format!("{}{}", sign, q.n.to_dec())
    } else {
        format!("({}{}/{})", sign, q.n.to_dec(), q.d.to_dec())
    }
}

fn dims_str(d: &Dims) -> String {
    let mut s = String::new();
    for i in 0..7 {
        if d[i].is_zero() {
            continue;
        }
        s.push(' ');
        s.push_str(BASE[i]);
        if !d[i].is_one() {
            s.push('^');
            s.push_str(&exp_str(&d[i]));
        }
    }
    s
}

// ============================================================================
// Powers
// ============================================================================

fn pow_int(v: &Q, n: i64) -> Result<Q, Kind> {
    if n == 0 {
        return Ok(Q::one());
    }
    if v.is_zero() {
        return if n < 0 { Err(Kind::DivZero) } else { Ok(Q::zero()) };
    }
    let m = n.unsigned_abs() as u32;
    let num = v.n.pow(m);
    let den = v.d.pow(m);
    let neg = v.neg && m % 2 == 1;
    Ok(if n > 0 {
        Q::make(neg, num, den)
    } else {
        Q::make(neg, den, num)
    })
}

// e = p/q reduced, q in 2..=9
fn pow_frac(v: &Q, e: &Q) -> Result<Q, Kind> {
    let p = e.signed_i64();
    let q = e.d.low_u64() as u32;
    let w = pow_int(v, p)?;
    if w.neg && q % 2 == 0 {
        return Err(Kind::Domain);
    }
    let a = kth_root(&w.n, q).ok_or(Kind::Irrational)?;
    let b = kth_root(&w.d, q).ok_or(Kind::Irrational)?;
    Ok(Q::make(w.neg, a, b))
}

// ============================================================================
// Tokens and parsing
// ============================================================================

#[derive(Clone, Debug, PartialEq)]
enum Tok {
    Num(String),
    Word(String),
    Var(String),
    Sym(char),
}

fn tokenize(s: &str) -> Result<Vec<Tok>, Kind> {
    let c: Vec<char> = s.chars().collect();
    let n = c.len();
    let mut i = 0;
    let mut out = Vec::new();
    while i < n {
        let ch = c[i];
        if ch == ' ' || ch == '\t' || ch == '\r' {
            i += 1;
        } else if ch.is_ascii_digit() {
            let start = i;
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
                if i + 1 < n && c[i + 1].is_ascii_digit() {
                    i += 1;
                    while i < n && c[i].is_ascii_digit() {
                        i += 1;
                    }
                } else if i + 2 < n && (c[i + 1] == '+' || c[i + 1] == '-') && c[i + 2].is_ascii_digit() {
                    i += 2;
                    while i < n && c[i].is_ascii_digit() {
                        i += 1;
                    }
                }
            }
            out.push(Tok::Num(c[start..i].iter().collect()));
        } else if ch.is_ascii_alphabetic() {
            let start = i;
            while i < n && c[i].is_ascii_alphabetic() {
                i += 1;
            }
            out.push(Tok::Word(c[start..i].iter().collect()));
        } else if ch == '$' {
            i += 1;
            let start = i;
            while i < n && c[i].is_ascii_alphabetic() {
                i += 1;
            }
            if i == start {
                return Err(Kind::Syntax);
            }
            out.push(Tok::Var(c[start..i].iter().collect()));
        } else if "+-*/^()=,".contains(ch) {
            out.push(Tok::Sym(ch));
            i += 1;
        } else {
            return Err(Kind::Syntax);
        }
    }
    Ok(out)
}

fn parse_num_text(t: &str) -> Option<Q> {
    let (mant, exp) = match t.find('e') {
        Some(p) => (&t[..p], Some(&t[p + 1..])),
        None => (t, None),
    };
    let (ip, fp) = match mant.find('.') {
        Some(p) => (&mant[..p], &mant[p + 1..]),
        None => (mant, ""),
    };
    let mut digits = String::from(ip);
    digits.push_str(fp);
    let mut e10: i64 = -(fp.len() as i64);
    if let Some(es) = exp {
        e10 += es.parse::<i64>().ok()?;
    }
    // Guard against absurd literal exponents that would take forever to expand.
    if e10.unsigned_abs() > 100_000 {
        return None;
    }
    let m = BU::from_dec(&digits);
    if e10 >= 0 {
        Some(Q::from_bu(m.mul(&pow10(e10 as u32))))
    } else {
        Some(Q::make(false, m, pow10((-e10) as u32)))
    }
}

enum Ex {
    Num(Q),
    Unit(String),
    Var(String),
    Neg(Box<Ex>),
    Abs(Box<Ex>),
    Pow(Box<Ex>, Q),
    Bin(char, Box<Ex>, Box<Ex>),
}

struct Parser<'a> {
    t: &'a [Tok],
    i: usize,
}

fn finish_exponent(r: Q) -> Result<Q, Kind> {
    if r.d.cmp_bu(&BU::from_u64(9)) == Ordering::Greater {
        return Err(Kind::Syntax);
    }
    let den = r.d.low_u64();
    if r.n.cmp_bu(&BU::from_u64(60 * den)) == Ordering::Greater {
        return Err(Kind::Syntax);
    }
    Ok(r)
}

impl<'a> Parser<'a> {
    fn peek(&self) -> Option<&'a Tok> {
        self.t.get(self.i)
    }

    fn peek_at(&self, k: usize) -> Option<&'a Tok> {
        self.t.get(self.i + k)
    }

    fn is_sym(&self, c: char) -> bool {
        matches!(self.peek(), Some(Tok::Sym(x)) if *x == c)
    }

    fn is_word(&self, w: &str) -> bool {
        matches!(self.peek(), Some(Tok::Word(x)) if x.as_str() == w)
    }

    fn expect_sym(&mut self, c: char) -> Result<(), Kind> {
        if self.is_sym(c) {
            self.i += 1;
            Ok(())
        } else {
            Err(Kind::Syntax)
        }
    }

    // sum: product { (+|-) product }
    fn sum(&mut self) -> Result<Ex, Kind> {
        let mut left = self.product()?;
        loop {
            let op = if self.is_sym('+') {
                '+'
            } else if self.is_sym('-') {
                '-'
            } else {
                break;
            };
            self.i += 1;
            let right = self.product()?;
            left = Ex::Bin(op, Box::new(left), Box::new(right));
        }
        Ok(left)
    }

    // product: factor { (* | / | per) factor }
    fn product(&mut self) -> Result<Ex, Kind> {
        let mut left = self.factor()?;
        loop {
            let op = if self.is_sym('*') {
                '*'
            } else if self.is_sym('/') || self.is_word("per") {
                '/'
            } else {
                break;
            };
            self.i += 1;
            let right = self.factor()?;
            left = Ex::Bin(op, Box::new(left), Box::new(right));
        }
        Ok(left)
    }

    // factor: sign factor | juxta
    fn factor(&mut self) -> Result<Ex, Kind> {
        if self.is_sym('-') {
            self.i += 1;
            let inner = self.factor()?;
            return Ok(Ex::Neg(Box::new(inner)));
        }
        if self.is_sym('+') {
            self.i += 1;
            return self.factor();
        }
        self.juxta()
    }

    // juxta: power { power }   (a number may only stand first)
    fn juxta(&mut self) -> Result<Ex, Kind> {
        let mut left = self.power()?;
        loop {
            let continues = match self.peek() {
                Some(Tok::Num(_)) => return Err(Kind::Syntax),
                Some(Tok::Var(_)) => true,
                Some(Tok::Sym('(')) => true,
                Some(Tok::Word(w)) => w.as_str() != "per" && w.as_str() != "IN",
                _ => false,
            };
            if !continues {
                break;
            }
            let r = self.power()?;
            left = Ex::Bin('*', Box::new(left), Box::new(r));
        }
        Ok(left)
    }

    // power: atom [ ^ exponent ]
    fn power(&mut self) -> Result<Ex, Kind> {
        let base = self.atom()?;
        if self.is_sym('^') {
            self.i += 1;
            let e = self.exponent()?;
            return Ok(Ex::Pow(Box::new(base), e));
        }
        Ok(base)
    }

    fn atom(&mut self) -> Result<Ex, Kind> {
        let tok = self.peek().ok_or(Kind::Syntax)?;
        match tok {
            Tok::Num(s) => {
                self.i += 1;
                let q = parse_num_text(s).ok_or(Kind::Syntax)?;
                Ok(Ex::Num(q))
            }
            Tok::Var(name) => {
                self.i += 1;
                Ok(Ex::Var(name.clone()))
            }
            Tok::Sym('(') => {
                self.i += 1;
                let inner = self.sum()?;
                self.expect_sym(')')?;
                Ok(inner)
            }
            Tok::Word(w) => {
                let is_fn = (w.as_str() == "sqrt" || w.as_str() == "abs")
                    && matches!(self.peek_at(1), Some(Tok::Sym('(')));
                if is_fn {
                    self.i += 2;
                    let inner = self.sum()?;
                    self.expect_sym(')')?;
                    if w.as_str() == "sqrt" {
                        Ok(Ex::Pow(Box::new(inner), Q::make(false, BU::one(), BU::from_u64(2))))
                    } else {
                        Ok(Ex::Abs(Box::new(inner)))
                    }
                } else if w.as_str() == "per" || w.as_str() == "IN" {
                    Err(Kind::Syntax)
                } else {
                    self.i += 1;
                    Ok(Ex::Unit(w.clone()))
                }
            }
            _ => Err(Kind::Syntax),
        }
    }

    fn int_tok(&mut self) -> Result<BU, Kind> {
        match self.peek() {
            Some(Tok::Num(s)) if s.bytes().all(|b| b.is_ascii_digit()) => {
                self.i += 1;
                Ok(BU::from_dec(s))
            }
            _ => Err(Kind::Syntax),
        }
    }

    // exponent: whole number with optional -, or (p/q) with optional - in p
    fn exponent(&mut self) -> Result<Q, Kind> {
        if self.is_sym('(') {
            self.i += 1;
            let neg = self.is_sym('-');
            if neg {
                self.i += 1;
            }
            let p = self.int_tok()?;
            self.expect_sym('/')?;
            let q = self.int_tok()?;
            self.expect_sym(')')?;
            if q.is_zero() {
                return Err(Kind::Syntax);
            }
            finish_exponent(Q::make(neg, p, q))
        } else {
            let neg = self.is_sym('-');
            if neg {
                self.i += 1;
            }
            let p = self.int_tok()?;
            finish_exponent(Q::make(neg, p, BU::one()))
        }
    }
}

// Parses a complete expression (the whole slice must be consumed).
fn parse_all(toks: &[Tok]) -> Result<Ex, Kind> {
    let mut p = Parser { t: toks, i: 0 };
    let e = p.sum()?;
    if p.i != toks.len() {
        return Err(Kind::Syntax);
    }
    Ok(e)
}

fn word_at(toks: &[Tok], i: usize) -> Result<String, Kind> {
    match toks.get(i) {
        Some(Tok::Word(w)) => Ok(w.clone()),
        _ => Err(Kind::Syntax),
    }
}

fn sym_at(toks: &[Tok], i: usize, c: char) -> Result<(), Kind> {
    match toks.get(i) {
        Some(Tok::Sym(x)) if *x == c => Ok(()),
        _ => Err(Kind::Syntax),
    }
}

// ============================================================================
// Interpreter state
// ============================================================================

struct State {
    units: HashMap<String, Quant>,
    prefixes: HashMap<String, Q>,
    vars: HashMap<String, Quant>,
}

impl State {
    fn new() -> State {
        let mut units = HashMap::new();
        for i in 0..7 {
            let mut d = zero_dims();
            d[i] = Q::one();
            units.insert(BASE[i].to_string(), Quant { v: Q::one(), d });
        }
        State { units, prefixes: HashMap::new(), vars: HashMap::new() }
    }

    fn split_prefix(&self, name: &str) -> Option<Quant> {
        for i in (1..name.len()).rev() {
            let (p, rest) = name.split_at(i);
            if let (Some(pv), Some(u)) = (self.prefixes.get(p), self.units.get(rest)) {
                return Some(Quant { v: pv.mul(&u.v), d: u.d.clone() });
            }
        }
        None
    }

    fn resolve_unit(&self, name: &str) -> Option<Quant> {
        if let Some(q) = self.units.get(name) {
            return Some(q.clone());
        }
        if let Some(q) = self.split_prefix(name) {
            return Some(q);
        }
        if name.len() > 1 && name.ends_with('s') {
            let stem = &name[..name.len() - 1];
            if let Some(q) = self.units.get(stem) {
                return Some(q.clone());
            }
            if let Some(q) = self.split_prefix(stem) {
                return Some(q);
            }
        }
        None
    }

    fn check_names(&self, ex: &Ex) -> Result<(), Kind> {
        match ex {
            Ex::Num(_) => Ok(()),
            Ex::Unit(n) => {
                if self.resolve_unit(n).is_some() {
                    Ok(())
                } else {
                    Err(Kind::Name)
                }
            }
            Ex::Var(n) => {
                if self.vars.contains_key(n) {
                    Ok(())
                } else {
                    Err(Kind::Name)
                }
            }
            Ex::Neg(a) | Ex::Abs(a) | Ex::Pow(a, _) => self.check_names(a),
            Ex::Bin(_, a, b) => {
                self.check_names(a)?;
                self.check_names(b)
            }
        }
    }

    fn eval(&self, ex: &Ex) -> Result<Quant, Kind> {
        match ex {
            Ex::Num(q) => Ok(Quant { v: q.clone(), d: zero_dims() }),
            Ex::Unit(n) => self.resolve_unit(n).ok_or(Kind::Name),
            Ex::Var(n) => self.vars.get(n).cloned().ok_or(Kind::Name),
            Ex::Neg(a) => {
                let x = self.eval(a)?;
                Ok(Quant { v: x.v.negate(), d: x.d })
            }
            Ex::Abs(a) => {
                let x = self.eval(a)?;
                Ok(Quant { v: x.v.abs(), d: x.d })
            }
            Ex::Pow(a, e) => {
                let x = self.eval(a)?;
                let v = if e.is_integer() {
                    pow_int(&x.v, e.signed_i64())?
                } else {
                    pow_frac(&x.v, e)?
                };
                Ok(Quant { v, d: dims_scale(&x.d, e) })
            }
            Ex::Bin(op, a, b) => {
                let x = self.eval(a)?;
                let y = self.eval(b)?;
                match *op {
                    '+' | '-' => {
                        if x.d != y.d {
                            return Err(Kind::Dimension);
                        }
                        let v = if *op == '+' { x.v.add(&y.v) } else { x.v.sub(&y.v) };
                        Ok(Quant { v, d: x.d })
                    }
                    '*' => Ok(Quant { v: x.v.mul(&y.v), d: dims_add(&x.d, &y.d) }),
                    _ => {
                        if y.v.is_zero() {
                            return Err(Kind::DivZero);
                        }
                        Ok(Quant { v: x.v.div(&y.v), d: dims_sub(&x.d, &y.d) })
                    }
                }
            }
        }
    }

    fn format_show(&self, q: &Quant, list: &[String]) -> Result<String, Kind> {
        if list.is_empty() {
            return Ok(format!("{}{}", number_str(&q.v), dims_str(&q.d)));
        }
        let units: Vec<Quant> = list
            .iter()
            .map(|n| self.resolve_unit(n).ok_or(Kind::Name))
            .collect::<Result<_, _>>()?;
        for u in &units {
            if u.d != q.d {
                return Err(Kind::Dimension);
            }
        }
        if units.len() == 1 {
            let u = &units[0];
            if u.v.is_zero() {
                return Err(Kind::DivZero);
            }
            let r = q.v.div(&u.v);
            return Ok(format!("{} {}", number_str(&r), list[0]));
        }
        // several units: all positive, each a whole-number multiple of the next
        let n = units.len();
        for u in &units {
            if u.v.neg || u.v.is_zero() {
                return Err(Kind::Units);
            }
        }
        for i in 0..n - 1 {
            let ratio = units[i].v.div(&units[i + 1].v);
            if !ratio.is_integer() {
                return Err(Kind::Units);
            }
        }
        let sn = units[n - 1].v.clone();
        let total = round_q(&q.v.abs().div(&sn));
        let mut rem = total;
        let mut parts: Vec<String> = Vec::new();
        for i in 0..n - 1 {
            let t = units[i].v.div(&sn);
            let c = rem.div(&t);
            let cnt = c.n.divmod(&c.d).0;
            let cq = Q::from_bu(cnt.clone());
            rem = rem.sub(&t.mul(&cq));
            if !cnt.is_zero() {
                parts.push(format!("{} {}", cnt.to_dec(), list[i]));
            }
        }
        parts.push(format!("{} {}", plain_dec(&rem), list[n - 1]));
        let body = parts.join(" ");
        Ok(if q.v.neg { format!("-{}", body) } else { body })
    }

    fn run_cmd(&mut self, line: &str) -> Result<Option<String>, Kind> {
        let toks = tokenize(line)?;
        if toks.is_empty() {
            return Ok(None);
        }
        let kw = match &toks[0] {
            Tok::Word(w) => w.as_str(),
            _ => return Err(Kind::Syntax),
        };
        match kw {
            "UNIT" => {
                let name = word_at(&toks, 1)?;
                if name.len() > 12 || name == "per" || name == "IN" {
                    return Err(Kind::Syntax);
                }
                sym_at(&toks, 2, '=')?;
                let ex = parse_all(&toks[3..])?;
                self.check_names(&ex)?;
                if self.units.contains_key(&name) {
                    return Err(Kind::Name);
                }
                let q = self.eval(&ex)?;
                self.units.insert(name, q);
                Ok(None)
            }
            "PREFIX" => {
                let name = word_at(&toks, 1)?;
                if name == "per" || name == "IN" {
                    return Err(Kind::Syntax);
                }
                sym_at(&toks, 2, '=')?;
                let ex = parse_all(&toks[3..])?;
                self.check_names(&ex)?;
                if self.prefixes.contains_key(&name) {
                    return Err(Kind::Name);
                }
                let q = self.eval(&ex)?;
                if q.d != zero_dims() {
                    return Err(Kind::Dimension);
                }
                if q.v.is_zero() {
                    return Err(Kind::DivZero);
                }
                self.prefixes.insert(name, q.v);
                Ok(None)
            }
            "LET" => {
                let name = match toks.get(1) {
                    Some(Tok::Var(v)) => v.clone(),
                    _ => return Err(Kind::Syntax),
                };
                sym_at(&toks, 2, '=')?;
                let ex = parse_all(&toks[3..])?;
                self.check_names(&ex)?;
                let q = self.eval(&ex)?;
                self.vars.insert(name, q);
                Ok(None)
            }
            "SHOW" => {
                let mut p = Parser { t: &toks[1..], i: 0 };
                let ex = p.sum()?;
                let mut list: Vec<String> = Vec::new();
                if !p.at_end() {
                    if !p.is_word("IN") {
                        return Err(Kind::Syntax);
                    }
                    p.i += 1;
                    loop {
                        let w = match p.peek() {
                            Some(Tok::Word(w)) if w.as_str() != "per" && w.as_str() != "IN" => w.clone(),
                            _ => return Err(Kind::Syntax),
                        };
                        p.i += 1;
                        list.push(w);
                        if p.is_sym(',') {
                            p.i += 1;
                        } else {
                            break;
                        }
                    }
                    if !p.at_end() {
                        return Err(Kind::Syntax);
                    }
                }
                self.check_names(&ex)?;
                for u in &list {
                    if self.resolve_unit(u).is_none() {
                        return Err(Kind::Name);
                    }
                }
                let q = self.eval(&ex)?;
                Ok(Some(self.format_show(&q, &list)?))
            }
            _ => Err(Kind::Syntax),
        }
    }
}

impl<'a> Parser<'a> {
    fn at_end(&self) -> bool {
        self.i >= self.t.len()
    }
}

fn run_all(input: &str) -> String {
    let mut st = State::new();
    let mut out = String::new();
    for line in input.lines() {
        if line.trim().is_empty() {
            continue;
        }
        match st.run_cmd(line) {
            Ok(Some(s)) => {
                out.push_str(&s);
                out.push('\n');
            }
            Ok(None) => {}
            Err(k) => {
                out.push_str("ERROR ");
                out.push_str(k.text());
                out.push('\n');
            }
        }
    }
    out
}

fn main() {
    let mut bytes = Vec::new();
    io::stdin().read_to_end(&mut bytes).expect("failed to read stdin");
    let input = String::from_utf8_lossy(&bytes).into_owned();
    // Run on a thread with a large stack so deeply nested input cannot overflow it.
    let worker = std::thread::Builder::new()
        .stack_size(256 * 1024 * 1024)
        .spawn(move || run_all(&input))
        .expect("failed to spawn worker");
    let out = worker.join().expect("worker failed");
    io::stdout().write_all(out.as_bytes()).expect("failed to write stdout");
}
