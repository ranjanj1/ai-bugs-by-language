use std::cmp::Ordering;
use std::collections::HashMap;
use std::io::{self, Read, Write};

const BASE: u64 = 1_000_000_000;

// ============================================================================
// Big unsigned integers: little-endian limbs in base 1e9.
// Normalized: no high zero limbs; zero is the empty vector.
// ============================================================================

#[derive(Clone, Debug)]
struct Big {
    d: Vec<u32>,
}

impl Big {
    fn zero() -> Big {
        Big { d: Vec::new() }
    }

    fn one() -> Big {
        Big { d: vec![1] }
    }

    fn is_zero(&self) -> bool {
        self.d.is_empty()
    }

    fn trim(mut self) -> Big {
        while let Some(&0) = self.d.last() {
            self.d.pop();
        }
        self
    }

    // `ds` holds decimal digits, most significant first.
    fn from_digits(ds: &[u8]) -> Big {
        let mut d = Vec::with_capacity(ds.len() / 9 + 1);
        let mut end = ds.len();
        while end > 0 {
            let start = end.saturating_sub(9);
            let mut v = 0u32;
            for &x in &ds[start..end] {
                v = v * 10 + x as u32;
            }
            d.push(v);
            end = start;
        }
        Big { d }.trim()
    }

    // Decimal digits, most significant first. Zero gives [0].
    fn to_digits(&self) -> Vec<u8> {
        if self.is_zero() {
            return vec![0];
        }
        let mut out = Vec::with_capacity(self.d.len() * 9);
        let mut tmp = Vec::new();
        let mut t = self.d[self.d.len() - 1];
        while t > 0 {
            tmp.push((t % 10) as u8);
            t /= 10;
        }
        out.extend(tmp.iter().rev());
        for &limb in self.d[..self.d.len() - 1].iter().rev() {
            let mut v = limb;
            let mut buf = [0u8; 9];
            for i in (0..9).rev() {
                buf[i] = (v % 10) as u8;
                v /= 10;
            }
            out.extend_from_slice(&buf);
        }
        out
    }

    fn digit_count(&self) -> usize {
        if self.is_zero() {
            return 1;
        }
        let mut t = self.d[self.d.len() - 1];
        let mut c = 0;
        while t > 0 {
            c += 1;
            t /= 10;
        }
        (self.d.len() - 1) * 9 + c
    }
}

fn cmp_big(a: &Big, b: &Big) -> Ordering {
    if a.d.len() != b.d.len() {
        return a.d.len().cmp(&b.d.len());
    }
    for i in (0..a.d.len()).rev() {
        if a.d[i] != b.d[i] {
            return a.d[i].cmp(&b.d[i]);
        }
    }
    Ordering::Equal
}

fn add_big(a: &Big, b: &Big) -> Big {
    let n = a.d.len().max(b.d.len());
    let mut r = Vec::with_capacity(n + 1);
    let mut carry = 0u32;
    for i in 0..n {
        let x = a.d.get(i).copied().unwrap_or(0) + b.d.get(i).copied().unwrap_or(0) + carry;
        if x >= BASE as u32 {
            r.push(x - BASE as u32);
            carry = 1;
        } else {
            r.push(x);
            carry = 0;
        }
    }
    if carry > 0 {
        r.push(carry);
    }
    Big { d: r }.trim()
}

// Requires a >= b.
fn sub_big(a: &Big, b: &Big) -> Big {
    let mut r = Vec::with_capacity(a.d.len());
    let mut borrow = 0i64;
    for i in 0..a.d.len() {
        let mut x = a.d[i] as i64 - b.d.get(i).copied().unwrap_or(0) as i64 - borrow;
        if x < 0 {
            x += BASE as i64;
            borrow = 1;
        } else {
            borrow = 0;
        }
        r.push(x as u32);
    }
    Big { d: r }.trim()
}

fn mul_small(a: &Big, m: u64) -> Big {
    if m == 0 || a.is_zero() {
        return Big::zero();
    }
    let mut r = Vec::with_capacity(a.d.len() + 2);
    let mut carry = 0u64;
    for &x in &a.d {
        let cur = x as u64 * m + carry;
        r.push((cur % BASE) as u32);
        carry = cur / BASE;
    }
    while carry > 0 {
        r.push((carry % BASE) as u32);
        carry /= BASE;
    }
    Big { d: r }.trim()
}

// Propagate carries so every entry is below BASE again.
fn normalize_acc(r: &mut [u64]) {
    let mut carry = 0u64;
    for v in r.iter_mut() {
        let cur = *v + carry;
        *v = cur % BASE;
        carry = cur / BASE;
    }
}

fn mul_big(a: &Big, b: &Big) -> Big {
    if a.is_zero() || b.is_zero() {
        return Big::zero();
    }
    let la = a.d.len();
    let lb = b.d.len();
    // Each column receives at most one product (< 1e18) per row. Normalizing
    // every 16 rows keeps every accumulator below 16e18 + 1e9 < u64::MAX.
    let mut r = vec![0u64; la + lb + 1];
    for i in 0..la {
        let x = a.d[i] as u64;
        if x != 0 {
            for (acc, &y) in r[i..i + lb].iter_mut().zip(b.d.iter()) {
                *acc += x * y as u64;
            }
        }
        if (i & 15) == 15 || i + 1 == la {
            normalize_acc(&mut r);
        }
    }
    Big {
        d: r.into_iter().map(|v| v as u32).collect(),
    }
    .trim()
}

// a * 10^k
fn mul_pow10(a: &Big, k: usize) -> Big {
    if a.is_zero() || k == 0 {
        return a.clone();
    }
    let q = k / 9;
    let r = k % 9;
    let shifted = mul_small(a, 10u64.pow(r as u32));
    let mut d = vec![0u32; q];
    d.extend_from_slice(&shifted.d);
    Big { d }.trim()
}

// a / 2 (floor)
fn half_big(a: &Big) -> Big {
    let mut q = vec![0u32; a.d.len()];
    let mut rem = 0u64;
    for i in (0..a.d.len()).rev() {
        let cur = rem * BASE + a.d[i] as u64;
        q[i] = (cur / 2) as u32;
        rem = cur % 2;
    }
    Big { d: q }.trim()
}

// Floor division with remainder. b must be nonzero.
fn divmod_big(a: &Big, b: &Big) -> (Big, Big) {
    if cmp_big(a, b) == Ordering::Less {
        return (Big::zero(), a.clone());
    }
    let la = a.d.len();
    let lb = b.d.len();
    let mut rem = a.clone();
    let mut q = vec![0u32; la - lb + 1];
    for j in (0..=(la - lb)).rev() {
        let mut sh_d = vec![0u32; j];
        sh_d.extend_from_slice(&b.d);
        let sh = Big { d: sh_d };
        // largest x in [0, BASE) with sh * x <= rem
        let (mut lo, mut hi) = (0u64, BASE - 1);
        while lo < hi {
            let mid = (lo + hi + 1) / 2;
            let t = mul_small(&sh, mid);
            if cmp_big(&t, &rem) != Ordering::Greater {
                lo = mid;
            } else {
                hi = mid - 1;
            }
        }
        if lo > 0 {
            let t = mul_small(&sh, lo);
            rem = sub_big(&rem, &t);
        }
        q[j] = lo as u32;
    }
    (Big { d: q }.trim(), rem)
}

fn pow_big(base: &Big, mut j: u64) -> Big {
    let mut result = Big::one();
    let mut b = base.clone();
    while j > 0 {
        if j & 1 == 1 {
            result = mul_big(&result, &b);
        }
        j >>= 1;
        if j > 0 {
            b = mul_big(&b, &b);
        }
    }
    result
}

// floor(sqrt(n)) by Newton iteration from above.
fn isqrt_big(n: &Big) -> Big {
    let dc = n.digit_count();
    let mut x = mul_pow10(&Big::one(), (dc + 1) / 2);
    loop {
        let (q, _) = divmod_big(n, &x);
        let s = add_big(&x, &q);
        let y = half_big(&s);
        if cmp_big(&y, &x) != Ordering::Less {
            return x;
        }
        x = y;
    }
}

// ============================================================================
// Decimal values and rounding
// ============================================================================

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Mode {
    Up,
    Down,
    Ceiling,
    Floor,
    HalfUp,
    HalfDown,
    HalfEven,
}

#[derive(Clone, Copy, Debug)]
struct Ctx {
    prec: usize,
    mode: Mode,
}

#[derive(Clone, Debug)]
struct Dec {
    neg: bool,
    c: Big,
    e: i64,
}

#[derive(Clone, Debug)]
enum V {
    Nan,
    Inf(bool),
    Num(Dec),
}

fn zero_val(neg: bool, e: i64) -> V {
    V::Num(Dec {
        neg,
        c: Big::zero(),
        e: e.clamp(-9999, 9999),
    })
}

fn fin(cx: &Ctx, neg: bool, c: &Big, e: i64) -> V {
    finish(cx.prec, cx.mode, neg, c, e, false)
}

// Decide whether the magnitude is incremented, given the dropped digits
// (most significant first, non-empty), whether any further nonzero
// digits were discarded (`sticky`), and the parity of the kept last digit.
fn decide(mode: Mode, neg: bool, kept_odd: bool, dropped: &[u8], sticky: bool) -> bool {
    let any = sticky || dropped.iter().any(|&d| d != 0);
    if !any {
        return false;
    }
    let d0 = dropped.first().copied().unwrap_or(0);
    let rest = sticky || dropped.iter().skip(1).any(|&d| d != 0);
    // 0: below half, 1: exactly half, 2: above half
    let half = if d0 > 5 {
        2
    } else if d0 == 5 {
        if rest { 2 } else { 1 }
    } else {
        0
    };
    match mode {
        Mode::Up => true,
        Mode::Down => false,
        Mode::Ceiling => !neg,
        Mode::Floor => neg,
        Mode::HalfUp => half >= 1,
        Mode::HalfDown => half == 2,
        Mode::HalfEven => half == 2 || (half == 1 && kept_odd),
    }
}

// Add one to a digit string. Empty means 0, so the result is "1".
fn increment(mut ds: Vec<u8>) -> Vec<u8> {
    if ds.is_empty() {
        return vec![1];
    }
    let mut i = ds.len();
    loop {
        if i == 0 {
            ds.insert(0, 1);
            return ds;
        }
        i -= 1;
        if ds[i] < 9 {
            ds[i] += 1;
            return ds;
        }
        ds[i] = 0;
    }
}

// Round an exact-or-sticky value c * 10^e to n significant digits, then apply
// the overflow / underflow rules.
fn finish(n: usize, mode: Mode, neg: bool, c: &Big, e: i64, sticky: bool) -> V {
    if c.is_zero() {
        return zero_val(neg, e);
    }
    let mut ds = c.to_digits();
    let mut e2 = e;
    if ds.len() > n {
        let dropped = ds.split_off(n);
        let kept_odd = ds[n - 1] % 2 == 1;
        e2 += dropped.len() as i64;
        if decide(mode, neg, kept_odd, &dropped, sticky) {
            ds = increment(ds);
            if ds.len() > n {
                ds.pop();
                e2 += 1;
            }
        }
    }
    let x = e2 + ds.len() as i64 - 1;
    if x > 9999 {
        return V::Inf(neg);
    }
    if x < -9999 {
        return zero_val(neg, -9999);
    }
    V::Num(Dec {
        neg,
        c: Big::from_digits(&ds),
        e: e2,
    })
}

// round(x, k): result has exponent `target` exactly; NaN if the coefficient
// would have more than n digits.
fn round_exp(n: usize, mode: Mode, neg: bool, c: &Big, e: i64, target: i64) -> V {
    if c.is_zero() {
        return zero_val(neg, target);
    }
    let mut ds = c.to_digits();
    if e >= target {
        let shift = (e - target) as usize;
        if ds.len() + shift > n {
            return V::Nan;
        }
        ds.extend(std::iter::repeat_n(0u8, shift));
        return V::Num(Dec {
            neg,
            c: Big::from_digits(&ds),
            e: target,
        });
    }
    let drop = (target - e) as usize;
    if ds.len() < drop {
        let mut padded = vec![0u8; drop - ds.len()];
        padded.extend_from_slice(&ds);
        ds = padded;
    }
    let at = ds.len() - drop;
    let dropped = ds.split_off(at);
    let kept_odd = ds.last().is_some_and(|&d| d % 2 == 1);
    if decide(mode, neg, kept_odd, &dropped, false) {
        ds = increment(ds);
    }
    if ds.is_empty() {
        return zero_val(neg, target);
    }
    if ds.len() > n {
        return V::Nan;
    }
    V::Num(Dec {
        neg,
        c: Big::from_digits(&ds),
        e: target,
    })
}

// a + (b with sign bneg), where `a.neg` is a's sign.
fn add_dec(cx: &Ctx, a: &Dec, bneg: bool, b: &Dec) -> V {
    let m = a.e.min(b.e);
    let ca = mul_pow10(&a.c, (a.e - m) as usize);
    let cb = mul_pow10(&b.c, (b.e - m) as usize);
    let (neg, mag) = if a.neg == bneg {
        (a.neg, add_big(&ca, &cb))
    } else {
        match cmp_big(&ca, &cb) {
            Ordering::Greater => (a.neg, sub_big(&ca, &cb)),
            Ordering::Less => (bneg, sub_big(&cb, &ca)),
            Ordering::Equal => (false, Big::zero()),
        }
    };
    if mag.is_zero() {
        let negr = if a.neg == bneg {
            a.neg
        } else {
            cx.mode == Mode::Floor
        };
        return finish(cx.prec, cx.mode, negr, &Big::zero(), m, false);
    }
    fin(cx, neg, &mag, m)
}

// Division of two finite nonzero values.
fn div_finite(cx: &Ctx, x: &Dec, y: &Dec) -> V {
    let sign = x.neg != y.neg;
    let n = cx.prec as i64;
    let la = x.c.digit_count() as i64;
    let lb = y.c.digit_count() as i64;
    let s = (n + 1 + lb - la).max(0);
    let a = mul_pow10(&x.c, s as usize);
    let (q, r) = divmod_big(&a, &y.c);
    let t_exp = x.e - y.e;
    if r.is_zero() {
        let ds = q.to_digits();
        let tz = ds.iter().rev().take_while(|&&d| d == 0).count();
        let m_digits = &ds[..ds.len() - tz];
        let lm = m_digits.len() as i64;
        if lm <= n {
            // exact with at most n digits: exponent closest to t_exp that holds it
            let m = Big::from_digits(m_digits);
            let f0 = t_exp - s + tz as i64;
            let xe = f0 + lm - 1;
            let lo = xe - n + 1;
            let ee = t_exp.clamp(lo, f0);
            let coef = mul_pow10(&m, (f0 - ee) as usize);
            return fin(cx, sign, &coef, ee);
        }
        return fin(cx, sign, &q, t_exp - s);
    }
    finish(cx.prec, cx.mode, sign, &q, t_exp - s, true)
}

// ============================================================================
// Operators
// ============================================================================

fn add_v(cx: &Ctx, a: &V, b: &V, sub: bool) -> V {
    match (a, b) {
        (V::Nan, _) | (_, V::Nan) => V::Nan,
        (V::Inf(sa), V::Inf(sb)) => {
            let sb2 = *sb ^ sub;
            if *sa == sb2 { V::Inf(*sa) } else { V::Nan }
        }
        (V::Inf(sa), V::Num(_)) => V::Inf(*sa),
        (V::Num(_), V::Inf(sb)) => V::Inf(*sb ^ sub),
        (V::Num(x), V::Num(y)) => add_dec(cx, x, y.neg ^ sub, y),
    }
}

fn mul_v(cx: &Ctx, a: &V, b: &V) -> V {
    match (a, b) {
        (V::Nan, _) | (_, V::Nan) => V::Nan,
        (V::Inf(sa), V::Inf(sb)) => V::Inf(*sa ^ *sb),
        (V::Inf(sa), V::Num(y)) | (V::Num(y), V::Inf(sa)) => {
            if y.c.is_zero() {
                V::Nan
            } else {
                V::Inf(*sa ^ y.neg)
            }
        }
        (V::Num(x), V::Num(y)) => fin(cx, x.neg ^ y.neg, &mul_big(&x.c, &y.c), x.e + y.e),
    }
}

fn div_v(cx: &Ctx, a: &V, b: &V) -> V {
    match (a, b) {
        (V::Nan, _) | (_, V::Nan) => V::Nan,
        (V::Inf(_), V::Inf(_)) => V::Nan,
        (V::Inf(sa), V::Num(y)) => V::Inf(*sa ^ y.neg),
        (V::Num(x), V::Inf(sb)) => zero_val(x.neg ^ *sb, -9999),
        (V::Num(x), V::Num(y)) => {
            let sign = x.neg ^ y.neg;
            if y.c.is_zero() {
                if x.c.is_zero() {
                    V::Nan
                } else {
                    V::Inf(sign)
                }
            } else if x.c.is_zero() {
                zero_val(sign, x.e - y.e)
            } else {
                div_finite(cx, x, y)
            }
        }
    }
}

fn idiv_v(cx: &Ctx, a: &V, b: &V) -> V {
    match (a, b) {
        (V::Nan, _) | (_, V::Nan) => V::Nan,
        (V::Inf(_), V::Inf(_)) => V::Nan,
        (V::Inf(sa), V::Num(y)) => V::Inf(*sa ^ y.neg),
        (V::Num(x), V::Inf(sb)) => zero_val(x.neg ^ *sb, 0),
        (V::Num(x), V::Num(y)) => {
            let sign = x.neg ^ y.neg;
            if y.c.is_zero() {
                return if x.c.is_zero() {
                    V::Nan
                } else {
                    V::Inf(sign)
                };
            }
            if x.c.is_zero() {
                return zero_val(sign, 0);
            }
            let n = cx.prec as i64;
            let m = x.e.min(y.e);
            let aa = mul_pow10(&x.c, (x.e - m) as usize);
            let bb = mul_pow10(&y.c, (y.e - m) as usize);
            if aa.digit_count() as i64 - bb.digit_count() as i64 > n {
                return V::Nan;
            }
            let (q, _) = divmod_big(&aa, &bb);
            if q.digit_count() as i64 > n {
                return V::Nan;
            }
            fin(cx, sign, &q, 0)
        }
    }
}

fn rem_v(cx: &Ctx, a: &V, b: &V) -> V {
    match (a, b) {
        (V::Nan, _) | (_, V::Nan) => V::Nan,
        (V::Inf(_), _) => V::Nan,
        (V::Num(x), V::Inf(_)) => fin(cx, x.neg, &x.c, x.e),
        (V::Num(x), V::Num(y)) => {
            if y.c.is_zero() {
                return V::Nan;
            }
            let n = cx.prec as i64;
            let m = x.e.min(y.e);
            let aa = mul_pow10(&x.c, (x.e - m) as usize);
            let bb = mul_pow10(&y.c, (y.e - m) as usize);
            if aa.digit_count() as i64 - bb.digit_count() as i64 > n {
                return V::Nan;
            }
            let (q, r) = divmod_big(&aa, &bb);
            if q.digit_count() as i64 > n {
                return V::Nan;
            }
            if r.is_zero() {
                zero_val(x.neg, m)
            } else {
                fin(cx, x.neg, &r, m)
            }
        }
    }
}

// Whole number in [lo, hi] if the value is an integer; None otherwise.
fn int_of(v: &V, lo: i64, hi: i64) -> Option<i64> {
    let x = match v {
        V::Num(x) => x,
        _ => return None,
    };
    if x.c.is_zero() {
        return Some(0);
    }
    let ds = x.c.to_digits();
    let tz = ds.iter().rev().take_while(|&&d| d == 0).count();
    let f0 = x.e + tz as i64;
    if f0 < 0 {
        return None;
    }
    let ml = (ds.len() - tz) as i64;
    if ml + f0 > 4 {
        return None;
    }
    let mut val: i64 = 0;
    for &d in &ds[..ds.len() - tz] {
        val = val * 10 + d as i64;
    }
    val *= 10i64.pow(f0 as u32);
    if x.neg {
        val = -val;
    }
    if val < lo || val > hi {
        None
    } else {
        Some(val)
    }
}

fn pow_v(cx: &Ctx, a: &V, b: &V) -> V {
    if matches!(a, V::Nan) {
        return V::Nan;
    }
    let k = match int_of(b, -999, 999) {
        Some(k) => k,
        None => return V::Nan,
    };
    if k == 0 {
        if let V::Num(x) = a {
            if x.c.is_zero() {
                return V::Nan;
            }
        }
        return fin(cx, false, &Big::one(), 0);
    }
    let odd = k % 2 != 0;
    let j = k.unsigned_abs();
    let ji = j as i64;
    match a {
        V::Nan => V::Nan,
        V::Inf(s) => {
            if k > 0 {
                V::Inf(*s && odd)
            } else {
                zero_val(*s && odd, 0)
            }
        }
        V::Num(x) if x.c.is_zero() => {
            if k > 0 {
                zero_val(x.neg && odd, x.e * ji)
            } else {
                V::Inf(x.neg && odd)
            }
        }
        V::Num(x) => {
            let p = pow_big(&x.c, j);
            let neg = x.neg && odd;
            let pe = x.e * ji;
            if k > 0 {
                fin(cx, neg, &p, pe)
            } else {
                let one = Dec {
                    neg: false,
                    c: Big::one(),
                    e: 0,
                };
                let pd = Dec { neg, c: p, e: pe };
                div_finite(cx, &one, &pd)
            }
        }
    }
}

fn round_fn(cx: &Ctx, x: &V, k: &V) -> V {
    let kk = match int_of(k, -99, 99) {
        Some(v) => v,
        None => return V::Nan,
    };
    match x {
        V::Nan => V::Nan,
        V::Inf(s) => V::Inf(*s),
        V::Num(d) => round_exp(cx.prec, cx.mode, d.neg, &d.c, d.e, -kk),
    }
}

fn sqrt_v(cx: &Ctx, x: &V) -> V {
    match x {
        V::Nan => V::Nan,
        V::Inf(s) => {
            if *s {
                V::Nan
            } else {
                V::Inf(false)
            }
        }
        V::Num(d) => {
            if d.c.is_zero() {
                return zero_val(d.neg, d.e.div_euclid(2));
            }
            if d.neg {
                return V::Nan;
            }
            let p = d.e.rem_euclid(2);
            let cp = mul_pow10(&d.c, p as usize);
            let e0 = (d.e - p) / 2;
            let s0 = isqrt_big(&cp);
            if cmp_big(&mul_big(&s0, &s0), &cp) == Ordering::Equal {
                return finish(cx.prec, Mode::HalfEven, false, &s0, e0, false);
            }
            // Inexact: scale so the root has at least n+2 digits, then round.
            let n = cx.prec as i64;
            let dc = cp.digit_count() as i64;
            let z = 2 * n + 4 - dc;
            let k = if z <= 0 { 0 } else { (z + 1) / 2 };
            let nn = mul_pow10(&cp, (2 * k) as usize);
            let s = isqrt_big(&nn);
            finish(cx.prec, Mode::HalfEven, false, &s, e0 - k, true)
        }
    }
}

fn cmp_dec(x: &Dec, y: &Dec) -> Ordering {
    let xz = x.c.is_zero();
    let yz = y.c.is_zero();
    if xz && yz {
        return Ordering::Equal;
    }
    let sx: i32 = if xz {
        0
    } else if x.neg {
        -1
    } else {
        1
    };
    let sy: i32 = if yz {
        0
    } else if y.neg {
        -1
    } else {
        1
    };
    if sx != sy {
        return sx.cmp(&sy);
    }
    let m = x.e.min(y.e);
    let ax = mul_pow10(&x.c, (x.e - m) as usize);
    let ay = mul_pow10(&y.c, (y.e - m) as usize);
    let mag = cmp_big(&ax, &ay);
    if sx > 0 { mag } else { mag.reverse() }
}

// Ordering of two values that are not NaN.
fn cmp_v(a: &V, b: &V) -> Ordering {
    match (a, b) {
        (V::Inf(sa), V::Inf(sb)) => {
            if sa == sb {
                Ordering::Equal
            } else if *sa {
                Ordering::Less
            } else {
                Ordering::Greater
            }
        }
        (V::Inf(sa), V::Num(_)) => {
            if *sa {
                Ordering::Less
            } else {
                Ordering::Greater
            }
        }
        (V::Num(_), V::Inf(sb)) => {
            if *sb {
                Ordering::Greater
            } else {
                Ordering::Less
            }
        }
        (V::Num(x), V::Num(y)) => cmp_dec(x, y),
        _ => Ordering::Equal,
    }
}

fn minmax(cx: &Ctx, a: &V, b: &V, is_min: bool) -> V {
    if matches!(a, V::Nan) || matches!(b, V::Nan) {
        return V::Nan;
    }
    let ord = cmp_v(a, b);
    let pick = if is_min {
        if ord != Ordering::Greater { a } else { b }
    } else if ord != Ordering::Less {
        a
    } else {
        b
    };
    match pick {
        V::Nan => V::Nan,
        V::Inf(s) => V::Inf(*s),
        V::Num(d) => fin(cx, d.neg, &d.c, d.e),
    }
}

fn cmp_fn(a: &V, b: &V) -> V {
    if matches!(a, V::Nan) || matches!(b, V::Nan) {
        return V::Nan;
    }
    let (neg, c) = match cmp_v(a, b) {
        Ordering::Less => (true, Big::one()),
        Ordering::Equal => (false, Big::zero()),
        Ordering::Greater => (false, Big::one()),
    };
    V::Num(Dec { neg, c, e: 0 })
}

fn neg_op(cx: &Ctx, v: &V) -> V {
    match v {
        V::Nan => V::Nan,
        V::Inf(s) => V::Inf(!*s),
        V::Num(d) => {
            if d.c.is_zero() {
                zero_val(false, d.e)
            } else {
                fin(cx, !d.neg, &d.c, d.e)
            }
        }
    }
}

fn pos_op(cx: &Ctx, v: &V) -> V {
    match v {
        V::Nan => V::Nan,
        V::Inf(s) => V::Inf(*s),
        V::Num(d) => {
            if d.c.is_zero() {
                zero_val(false, d.e)
            } else {
                fin(cx, d.neg, &d.c, d.e)
            }
        }
    }
}

fn abs_fn(cx: &Ctx, v: &V) -> V {
    match v {
        V::Nan => V::Nan,
        V::Inf(_) => V::Inf(false),
        V::Num(d) => {
            if d.c.is_zero() {
                zero_val(false, d.e)
            } else {
                fin(cx, false, &d.c, d.e)
            }
        }
    }
}

// neg(x): flips the sign without rounding.
fn neg_fn(v: &V) -> V {
    match v {
        V::Nan => V::Nan,
        V::Inf(s) => V::Inf(!*s),
        V::Num(d) => V::Num(Dec {
            neg: !d.neg,
            c: d.c.clone(),
            e: d.e,
        }),
    }
}

// strip(x): removes trailing zeros of the coefficient, without rounding.
fn strip_fn(v: &V) -> V {
    match v {
        V::Nan => V::Nan,
        V::Inf(s) => V::Inf(*s),
        V::Num(d) => {
            if d.c.is_zero() {
                return V::Num(Dec {
                    neg: d.neg,
                    c: Big::zero(),
                    e: 0,
                });
            }
            let ds = d.c.to_digits();
            let tz = ds.iter().rev().take_while(|&&x| x == 0).count();
            V::Num(Dec {
                neg: d.neg,
                c: Big::from_digits(&ds[..ds.len() - tz]),
                e: d.e + tz as i64,
            })
        }
    }
}

// ============================================================================
// Printing
// ============================================================================

fn format_v(v: &V) -> String {
    match v {
        V::Nan => "NaN".to_string(),
        V::Inf(true) => "-Infinity".to_string(),
        V::Inf(false) => "Infinity".to_string(),
        V::Num(d) => {
            let ds = d.c.to_digits();
            let digs: String = ds.iter().map(|&c| (b'0' + c) as char).collect();
            let l = ds.len() as i64;
            let e = d.e;
            let x = e + l - 1;
            let mut s = String::new();
            if d.neg {
                s.push('-');
            }
            if e <= 0 && x >= -6 {
                let frac = -e;
                if frac == 0 {
                    s += &digs;
                } else if l > frac {
                    let cut = (l - frac) as usize;
                    s += &digs[..cut];
                    s.push('.');
                    s += &digs[cut..];
                } else {
                    s += "0.";
                    for _ in 0..(frac - l) {
                        s.push('0');
                    }
                    s += &digs;
                }
            } else {
                s.push(digs.as_bytes()[0] as char);
                if l > 1 {
                    s.push('.');
                    s += &digs[1..];
                }
                s.push('E');
                s.push(if x < 0 { '-' } else { '+' });
                s += &x.abs().to_string();
            }
            s
        }
    }
}

// ============================================================================
// Tokenizer, parser, evaluator
// ============================================================================

#[derive(Clone, Debug, PartialEq)]
enum Tok {
    Num {
        digits: Vec<u8>,
        exp: i64,
        plain: bool,
    },
    Id(String),
    Plus,
    Minus,
    Star,
    Slash,
    SlashSlash,
    Percent,
    Caret,
    LParen,
    RParen,
    Comma,
}

fn tokenize(line: &str) -> Result<Vec<Tok>, ()> {
    let b = line.as_bytes();
    let mut out = Vec::new();
    let mut i = 0;
    while i < b.len() {
        let ch = b[i];
        match ch {
            b' ' | b'\t' | b'\r' => i += 1,
            b'0'..=b'9' | b'.' => {
                let mut digits = Vec::new();
                let mut frac: i64 = 0;
                let mut dot = false;
                let mut plain = true;
                while i < b.len() && (b[i].is_ascii_digit() || b[i] == b'.') {
                    if b[i] == b'.' {
                        if dot {
                            return Err(());
                        }
                        dot = true;
                        plain = false;
                    } else {
                        digits.push(b[i] - b'0');
                        if dot {
                            frac += 1;
                        }
                    }
                    i += 1;
                }
                if digits.is_empty() {
                    return Err(());
                }
                let mut exp = -frac;
                if i < b.len() && (b[i] == b'e' || b[i] == b'E') {
                    let mut j = i + 1;
                    let mut neg = false;
                    if j < b.len() && (b[j] == b'+' || b[j] == b'-') {
                        neg = b[j] == b'-';
                        j += 1;
                    }
                    let st = j;
                    while j < b.len() && b[j].is_ascii_digit() {
                        j += 1;
                    }
                    if j > st {
                        if j - st > 4 {
                            return Err(());
                        }
                        let mut v: i64 = 0;
                        for &c in &b[st..j] {
                            v = v * 10 + (c - b'0') as i64;
                        }
                        exp += if neg { -v } else { v };
                        plain = false;
                        i = j;
                    }
                }
                out.push(Tok::Num { digits, exp, plain });
            }
            b'a'..=b'z' | b'A'..=b'Z' | b'_' => {
                let st = i;
                while i < b.len() && (b[i].is_ascii_alphabetic() || b[i] == b'_') {
                    i += 1;
                }
                out.push(Tok::Id(line[st..i].to_string()));
            }
            b'+' => {
                out.push(Tok::Plus);
                i += 1;
            }
            b'-' => {
                out.push(Tok::Minus);
                i += 1;
            }
            b'*' => {
                out.push(Tok::Star);
                i += 1;
            }
            b'/' => {
                if i + 1 < b.len() && b[i + 1] == b'/' {
                    out.push(Tok::SlashSlash);
                    i += 2;
                } else {
                    out.push(Tok::Slash);
                    i += 1;
                }
            }
            b'%' => {
                out.push(Tok::Percent);
                i += 1;
            }
            b'^' => {
                out.push(Tok::Caret);
                i += 1;
            }
            b'(' => {
                out.push(Tok::LParen);
                i += 1;
            }
            b')' => {
                out.push(Tok::RParen);
                i += 1;
            }
            b',' => {
                out.push(Tok::Comma);
                i += 1;
            }
            _ => return Err(()),
        }
    }
    Ok(out)
}

#[derive(Clone, Copy, Debug)]
enum Func {
    Abs,
    Neg,
    Round,
    Strip,
    Min,
    Max,
    Cmp,
    Sqrt,
}

fn func_of(name: &str) -> Option<Func> {
    Some(match name {
        "abs" => Func::Abs,
        "neg" => Func::Neg,
        "round" => Func::Round,
        "strip" => Func::Strip,
        "min" => Func::Min,
        "max" => Func::Max,
        "cmp" => Func::Cmp,
        "sqrt" => Func::Sqrt,
        _ => return None,
    })
}

fn arity(f: Func) -> usize {
    match f {
        Func::Round | Func::Min | Func::Max | Func::Cmp => 2,
        _ => 1,
    }
}

#[derive(Clone, Copy, Debug)]
enum BinOp {
    Add,
    Sub,
    Mul,
    Div,
    IDiv,
    Rem,
    Pow,
}

enum Ast {
    Lit(Big, i64),
    NanLit,
    InfLit,
    Var(String),
    Neg(Box<Ast>),
    Pos(Box<Ast>),
    Bin(BinOp, Box<Ast>, Box<Ast>),
    Call(Func, Vec<Ast>),
}

struct Parser<'a> {
    t: &'a [Tok],
    i: usize,
}

impl<'a> Parser<'a> {
    fn peek(&self) -> Option<&'a Tok> {
        let t: &'a [Tok] = self.t;
        t.get(self.i)
    }

    fn eat(&mut self, tk: &Tok) -> bool {
        if self.peek() == Some(tk) {
            self.i += 1;
            true
        } else {
            false
        }
    }

    // '+' '-' level
    fn expr(&mut self) -> Result<Ast, ()> {
        let mut l = self.term()?;
        loop {
            let op = match self.peek() {
                Some(Tok::Plus) => BinOp::Add,
                Some(Tok::Minus) => BinOp::Sub,
                _ => break,
            };
            self.i += 1;
            let r = self.term()?;
            l = Ast::Bin(op, Box::new(l), Box::new(r));
        }
        Ok(l)
    }

    // '*' '/' '//' '%' level
    fn term(&mut self) -> Result<Ast, ()> {
        let mut l = self.signed()?;
        loop {
            let op = match self.peek() {
                Some(Tok::Star) => BinOp::Mul,
                Some(Tok::Slash) => BinOp::Div,
                Some(Tok::SlashSlash) => BinOp::IDiv,
                Some(Tok::Percent) => BinOp::Rem,
                _ => break,
            };
            self.i += 1;
            let r = self.signed()?;
            l = Ast::Bin(op, Box::new(l), Box::new(r));
        }
        Ok(l)
    }

    // prefix sign
    fn signed(&mut self) -> Result<Ast, ()> {
        match self.peek() {
            Some(Tok::Plus) => {
                self.i += 1;
                Ok(Ast::Pos(Box::new(self.signed()?)))
            }
            Some(Tok::Minus) => {
                self.i += 1;
                Ok(Ast::Neg(Box::new(self.signed()?)))
            }
            _ => self.power(),
        }
    }

    // '^' is right-associative; its right operand may carry a sign.
    fn power(&mut self) -> Result<Ast, ()> {
        let base = self.atom()?;
        if self.eat(&Tok::Caret) {
            let ex = self.signed()?;
            Ok(Ast::Bin(BinOp::Pow, Box::new(base), Box::new(ex)))
        } else {
            Ok(base)
        }
    }

    fn atom(&mut self) -> Result<Ast, ()> {
        let tk = match self.peek() {
            Some(t) => t,
            None => return Err(()),
        };
        self.i += 1;
        match tk {
            Tok::Num { digits, exp, .. } => Ok(Ast::Lit(Big::from_digits(digits), *exp)),
            Tok::LParen => {
                let e = self.expr()?;
                if self.eat(&Tok::RParen) {
                    Ok(e)
                } else {
                    Err(())
                }
            }
            Tok::Id(name) => {
                if let Some(f) = func_of(name) {
                    if !self.eat(&Tok::LParen) {
                        return Err(());
                    }
                    let mut args = vec![self.expr()?];
                    if self.eat(&Tok::Comma) {
                        args.push(self.expr()?);
                    }
                    if !self.eat(&Tok::RParen) {
                        return Err(());
                    }
                    if args.len() != arity(f) {
                        return Err(());
                    }
                    Ok(Ast::Call(f, args))
                } else {
                    Ok(match name.to_ascii_lowercase().as_str() {
                        "nan" => Ast::NanLit,
                        "inf" => Ast::InfLit,
                        _ => Ast::Var(name.clone()),
                    })
                }
            }
            _ => Err(()),
        }
    }
}

fn parse_full(toks: &[Tok]) -> Result<Ast, ()> {
    let mut p = Parser { t: toks, i: 0 };
    let a = p.expr()?;
    if p.i != toks.len() {
        return Err(());
    }
    Ok(a)
}

fn eval(a: &Ast, cx: &Ctx, env: &HashMap<String, V>) -> Result<V, ()> {
    Ok(match a {
        Ast::Lit(c, e) => fin(cx, false, c, *e),
        Ast::NanLit => V::Nan,
        Ast::InfLit => V::Inf(false),
        Ast::Var(name) => env.get(name).cloned().ok_or(())?,
        Ast::Neg(x) => {
            let v = eval(x, cx, env)?;
            neg_op(cx, &v)
        }
        Ast::Pos(x) => {
            let v = eval(x, cx, env)?;
            pos_op(cx, &v)
        }
        Ast::Bin(op, l, r) => {
            let x = eval(l, cx, env)?;
            let y = eval(r, cx, env)?;
            match op {
                BinOp::Add => add_v(cx, &x, &y, false),
                BinOp::Sub => add_v(cx, &x, &y, true),
                BinOp::Mul => mul_v(cx, &x, &y),
                BinOp::Div => div_v(cx, &x, &y),
                BinOp::IDiv => idiv_v(cx, &x, &y),
                BinOp::Rem => rem_v(cx, &x, &y),
                BinOp::Pow => pow_v(cx, &x, &y),
            }
        }
        Ast::Call(f, args) => {
            let mut vals = Vec::with_capacity(args.len());
            for arg in args {
                vals.push(eval(arg, cx, env)?);
            }
            match f {
                Func::Abs => abs_fn(cx, &vals[0]),
                Func::Neg => neg_fn(&vals[0]),
                Func::Round => round_fn(cx, &vals[0], &vals[1]),
                Func::Strip => strip_fn(&vals[0]),
                Func::Min => minmax(cx, &vals[0], &vals[1], true),
                Func::Max => minmax(cx, &vals[0], &vals[1], false),
                Func::Cmp => cmp_fn(&vals[0], &vals[1]),
                Func::Sqrt => sqrt_v(cx, &vals[0]),
            }
        }
    })
}

// Returns Ok(Some(value)) to print, Ok(None) for silent commands, Err for ERROR.
fn run_line(line: &str, cx: &mut Ctx, env: &mut HashMap<String, V>) -> Result<Option<V>, ()> {
    let toks = tokenize(line)?;
    if toks.is_empty() {
        return Err(());
    }
    if let Tok::Id(first) = &toks[0] {
        match first.as_str() {
            "PREC" => {
                if toks.len() == 2 {
                    if let Tok::Num {
                        digits,
                        plain: true,
                        ..
                    } = &toks[1]
                    {
                        let mut v: u64 = 0;
                        for &d in digits {
                            v = (v * 10 + d as u64).min(1_000_000);
                        }
                        if (1..=60).contains(&v) {
                            cx.prec = v as usize;
                            return Ok(None);
                        }
                    }
                }
                return Err(());
            }
            "ROUND" => {
                if toks.len() == 2 {
                    if let Tok::Id(m) = &toks[1] {
                        let mode = match m.as_str() {
                            "UP" => Some(Mode::Up),
                            "DOWN" => Some(Mode::Down),
                            "CEILING" => Some(Mode::Ceiling),
                            "FLOOR" => Some(Mode::Floor),
                            "HALF_UP" => Some(Mode::HalfUp),
                            "HALF_DOWN" => Some(Mode::HalfDown),
                            "HALF_EVEN" => Some(Mode::HalfEven),
                            _ => None,
                        };
                        if let Some(md) = mode {
                            cx.mode = md;
                            return Ok(None);
                        }
                    }
                }
                return Err(());
            }
            "LET" => {
                if toks.len() >= 3 {
                    if let Tok::Id(name) = &toks[1] {
                        let letters_only = name.bytes().all(|c| c.is_ascii_alphabetic());
                        let lower = name.to_ascii_lowercase();
                        if letters_only
                            && func_of(name).is_none()
                            && lower != "nan"
                            && lower != "inf"
                        {
                            let ast = parse_full(&toks[2..])?;
                            let v = eval(&ast, cx, env)?;
                            env.insert(name.clone(), v);
                            return Ok(None);
                        }
                    }
                }
                return Err(());
            }
            _ => {}
        }
    }
    let ast = parse_full(&toks)?;
    let v = eval(&ast, cx, env)?;
    Ok(Some(v))
}

fn main() {
    let mut buf = Vec::new();
    io::stdin().read_to_end(&mut buf).expect("failed to read stdin");
    let text = String::from_utf8_lossy(&buf);
    let stdout = io::stdout();
    let mut out = io::BufWriter::new(stdout.lock());
    let mut cx = Ctx {
        prec: 28,
        mode: Mode::HalfEven,
    };
    let mut env: HashMap<String, V> = HashMap::new();
    for line in text.lines() {
        let s = match run_line(line, &mut cx, &mut env) {
            Ok(Some(v)) => format_v(&v),
            Ok(None) => continue,
            Err(()) => "ERROR".to_string(),
        };
        let _ = writeln!(out, "{}", s);
    }
    let _ = out.flush();
}
