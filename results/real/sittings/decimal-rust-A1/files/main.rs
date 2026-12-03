use std::cmp::Ordering;
use std::collections::HashMap;
use std::io::{self, Read, Write};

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

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
struct Ctx {
    prec: usize,
    mode: Mode,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Kind {
    Fin,
    Inf,
    NaN,
}

// coef: decimal digits, most significant first, no leading zeros, [0] for zero.
#[derive(Clone, Debug)]
struct Dec {
    neg: bool,
    kind: Kind,
    coef: Vec<u8>,
    exp: i64,
}

#[derive(Clone, Debug, PartialEq)]
enum Tok {
    Num(String),
    Id(String),
    Op(&'static str),
}

impl Dec {
    fn nan() -> Dec {
        Dec { neg: false, kind: Kind::NaN, coef: vec![0], exp: 0 }
    }
    fn inf(neg: bool) -> Dec {
        Dec { neg, kind: Kind::Inf, coef: vec![0], exp: 0 }
    }
    fn is_zero(&self) -> bool {
        self.kind == Kind::Fin && self.coef.iter().all(|&d| d == 0)
    }
    // coefficient without leading zeros; empty means zero
    fn mag(&self) -> Vec<u8> {
        let mut v = self.coef.clone();
        norm(&mut v);
        v
    }
}

fn norm(v: &mut Vec<u8>) {
    let k = v.iter().take_while(|&&d| d == 0).count();
    v.drain(..k);
}

// multiply by 10^k (empty stays empty = zero)
fn shl(v: &[u8], k: usize) -> Vec<u8> {
    let mut r = v.to_vec();
    if !r.is_empty() {
        r.extend(std::iter::repeat(0u8).take(k));
    }
    r
}

fn zero_dec(neg: bool, exp: i64) -> Dec {
    Dec { neg, kind: Kind::Fin, coef: vec![0], exp: exp.clamp(-9999, 9999) }
}

// ---------- magnitude helpers (digit vectors, MSB first, normalized) ----------

fn add_mag(a: &[u8], b: &[u8]) -> Vec<u8> {
    let (la, lb) = (a.len(), b.len());
    let n = la.max(lb);
    let mut out: Vec<u8> = Vec::with_capacity(n + 1);
    let mut carry = 0u8;
    for i in 0..n {
        let x = if i < la { a[la - 1 - i] } else { 0 };
        let y = if i < lb { b[lb - 1 - i] } else { 0 };
        let s = x + y + carry;
        out.push(s % 10);
        carry = s / 10;
    }
    if carry > 0 {
        out.push(carry);
    }
    out.reverse();
    norm(&mut out);
    out
}

// requires a >= b
fn sub_mag(a: &[u8], b: &[u8]) -> Vec<u8> {
    let (la, lb) = (a.len(), b.len());
    let mut out: Vec<u8> = Vec::with_capacity(la);
    let mut borrow = 0i32;
    for i in 0..la {
        let x = a[la - 1 - i] as i32;
        let y = if i < lb { b[lb - 1 - i] as i32 } else { 0 };
        let mut d = x - y - borrow;
        if d < 0 {
            d += 10;
            borrow = 1;
        } else {
            borrow = 0;
        }
        out.push(d as u8);
    }
    out.reverse();
    norm(&mut out);
    out
}

fn cmp_mag(a: &[u8], b: &[u8]) -> Ordering {
    a.len().cmp(&b.len()).then_with(|| a.cmp(b))
}

// base 1e9 limbs, least significant first
fn to_limbs(d: &[u8]) -> Vec<u64> {
    let mut out = Vec::new();
    let mut end = d.len();
    while end > 0 {
        let start = end.saturating_sub(9);
        let mut v = 0u64;
        for &x in &d[start..end] {
            v = v * 10 + x as u64;
        }
        out.push(v);
        end = start;
    }
    out
}

fn from_limbs(l: &[u64]) -> Vec<u8> {
    let mut i = l.len();
    while i > 0 && l[i - 1] == 0 {
        i -= 1;
    }
    let mut out = Vec::new();
    if i == 0 {
        return out;
    }
    for ch in l[i - 1].to_string().bytes() {
        out.push(ch - b'0');
    }
    for k in (0..i - 1).rev() {
        for ch in format!("{:09}", l[k]).bytes() {
            out.push(ch - b'0');
        }
    }
    out
}

fn mul_limbs(a: &[u64], b: &[u64]) -> Vec<u64> {
    const BASE: u64 = 1_000_000_000;
    let mut res = vec![0u64; a.len() + b.len() + 1];
    for (i, &x) in a.iter().enumerate() {
        let mut carry = 0u64;
        for (j, &y) in b.iter().enumerate() {
            let cur = res[i + j] + x * y + carry;
            res[i + j] = cur % BASE;
            carry = cur / BASE;
        }
        let mut k = i + b.len();
        while carry > 0 {
            let cur = res[k] + carry;
            res[k] = cur % BASE;
            carry = cur / BASE;
            k += 1;
        }
    }
    while res.len() > 1 && *res.last().unwrap() == 0 {
        res.pop();
    }
    res
}

fn mul_mag(a: &[u8], b: &[u8]) -> Vec<u8> {
    from_limbs(&mul_limbs(&to_limbs(a), &to_limbs(b)))
}

fn pow_mag(c: &[u8], mut e: u64) -> Vec<u8> {
    let mut result: Vec<u64> = vec![1];
    let mut base = to_limbs(c);
    while e > 0 {
        if (e & 1) == 1 {
            result = mul_limbs(&result, &base);
        }
        e >>= 1;
        if e > 0 {
            base = mul_limbs(&base, &base);
        }
    }
    from_limbs(&result)
}

// long division; d must be nonzero and normalized
fn div_big(n: &[u8], d: &[u8]) -> (Vec<u8>, Vec<u8>) {
    let mut q: Vec<u8> = Vec::with_capacity(n.len());
    let mut r: Vec<u8> = Vec::new();
    for &digit in n {
        if !r.is_empty() || digit != 0 {
            r.push(digit);
        }
        let mut qd = 0u8;
        while cmp_mag(&r, d) != Ordering::Less {
            r = sub_mag(&r, d);
            qd += 1;
        }
        q.push(qd);
    }
    norm(&mut q);
    (q, r)
}

// floor(sqrt(m)); m nonzero and normalized
fn isqrt(m: &[u8]) -> Vec<u8> {
    let mut x: Vec<u8> = vec![1];
    x.extend(std::iter::repeat(0u8).take((m.len() + 1) / 2));
    loop {
        let (q, _) = div_big(m, &x);
        let s = add_mag(&x, &q);
        let (y, _) = div_big(&s, &[2]);
        if cmp_mag(&y, &x) != Ordering::Less {
            return x;
        }
        x = y;
    }
}

// ---------- rounding ----------

fn inc_decision(mode: Mode, neg: bool, first: u8, rest_nz: bool, last_odd: bool) -> bool {
    let any = first != 0 || rest_nz;
    match mode {
        Mode::Up => any,
        Mode::Down => false,
        Mode::Ceiling => any && !neg,
        Mode::Floor => any && neg,
        Mode::HalfUp => first >= 5,
        Mode::HalfDown => first > 5 || (first == 5 && rest_nz),
        Mode::HalfEven => first > 5 || (first == 5 && (rest_nz || last_odd)),
    }
}

// returns round(c / 10^drop) as a normalized digit vector (empty = zero)
fn round_int(neg: bool, c: &[u8], drop: usize, sticky: bool, mode: Mode) -> Vec<u8> {
    if drop == 0 {
        return c.to_vec();
    }
    let len = c.len();
    let (mut kept, first, rest_nz) = if drop <= len {
        let split = len - drop;
        let rest = c[split + 1..].iter().any(|&d| d != 0) || sticky;
        (c[..split].to_vec(), c[split], rest)
    } else {
        (Vec::new(), 0u8, c.iter().any(|&d| d != 0) || sticky)
    };
    let last_odd = kept.last().map_or(false, |&d| d % 2 == 1);
    if inc_decision(mode, neg, first, rest_nz, last_odd) {
        kept = add_mag(&kept, &[1]);
    }
    norm(&mut kept);
    kept
}

// Build a finite decimal from an exact-or-sticky coefficient, rounding to ctx.prec,
// then applying the overflow / underflow rules.
fn fin(ctx: Ctx, neg: bool, mut c: Vec<u8>, mut exp: i64, sticky: bool) -> Dec {
    norm(&mut c);
    if c.is_empty() {
        return zero_dec(neg, exp);
    }
    let n = ctx.prec;
    if c.len() > n {
        let drop = c.len() - n;
        let mut k = round_int(neg, &c, drop, sticky, ctx.mode);
        exp += drop as i64;
        if k.len() > n {
            k.truncate(n);
            exp += 1;
        }
        c = k;
    }
    let adj = exp + c.len() as i64 - 1;
    if adj > 9999 {
        return Dec::inf(neg);
    }
    if adj < -9999 {
        return zero_dec(neg, -9999);
    }
    Dec { neg, kind: Kind::Fin, coef: c, exp }
}

// ---------- arithmetic ----------

fn add_op(ctx: Ctx, a: &Dec, b: &Dec, subtract: bool) -> Dec {
    if a.kind == Kind::NaN || b.kind == Kind::NaN {
        return Dec::nan();
    }
    let bneg = b.neg != subtract;
    match (a.kind, b.kind) {
        (Kind::Inf, Kind::Inf) => {
            if a.neg == bneg {
                Dec::inf(a.neg)
            } else {
                Dec::nan()
            }
        }
        (Kind::Inf, _) => Dec::inf(a.neg),
        (_, Kind::Inf) => Dec::inf(bneg),
        _ => {
            let e = a.exp.min(b.exp);
            let am = shl(&a.mag(), (a.exp - e) as usize);
            let bm = shl(&b.mag(), (b.exp - e) as usize);
            let (mag, sign) = if a.neg == bneg {
                (add_mag(&am, &bm), a.neg)
            } else {
                match cmp_mag(&am, &bm) {
                    Ordering::Less => (sub_mag(&bm, &am), bneg),
                    _ => (sub_mag(&am, &bm), a.neg),
                }
            };
            if mag.is_empty() {
                let neg = (a.neg && bneg) || (a.neg != bneg && ctx.mode == Mode::Floor);
                return zero_dec(neg, e);
            }
            fin(ctx, sign, mag, e, false)
        }
    }
}

fn mul_op(ctx: Ctx, a: &Dec, b: &Dec) -> Dec {
    if a.kind == Kind::NaN || b.kind == Kind::NaN {
        return Dec::nan();
    }
    let neg = a.neg != b.neg;
    if a.kind == Kind::Inf || b.kind == Kind::Inf {
        if a.is_zero() || b.is_zero() {
            return Dec::nan();
        }
        return Dec::inf(neg);
    }
    fin(ctx, neg, mul_mag(&a.mag(), &b.mag()), a.exp + b.exp, false)
}

// both operands finite and nonzero
fn div_finite(ctx: Ctx, neg: bool, ca: &[u8], ea: i64, cb: &[u8], eb: i64) -> Dec {
    let n = ctx.prec;
    let d = ea - eb;
    let s_i = n as i64 + 2 + cb.len() as i64 - ca.len() as i64;
    let s = s_i.max(0) as usize;
    let num = shl(ca, s);
    let (q, r) = div_big(&num, cb);
    let sticky = !r.is_empty();
    if !sticky {
        let t = q.iter().rev().take_while(|&&z| z == 0).count();
        let qs = &q[..q.len() - t];
        if qs.len() <= n {
            let e_exact = d - s as i64 + t as i64;
            let adj = e_exact + qs.len() as i64 - 1;
            let lo = adj - n as i64 + 1;
            let x = d.max(lo).min(e_exact);
            let mut coef = qs.to_vec();
            coef.extend(std::iter::repeat(0u8).take((e_exact - x) as usize));
            return fin(ctx, neg, coef, x, false);
        }
    }
    fin(ctx, neg, q, d - s as i64, sticky)
}

fn div_op(ctx: Ctx, a: &Dec, b: &Dec) -> Dec {
    if a.kind == Kind::NaN || b.kind == Kind::NaN {
        return Dec::nan();
    }
    let neg = a.neg != b.neg;
    match (a.kind, b.kind) {
        (Kind::Inf, Kind::Inf) => Dec::nan(),
        (Kind::Inf, _) => Dec::inf(neg),
        (_, Kind::Inf) => zero_dec(neg, -9999),
        _ => {
            if b.is_zero() {
                if a.is_zero() {
                    Dec::nan()
                } else {
                    Dec::inf(neg)
                }
            } else if a.is_zero() {
                zero_dec(neg, a.exp - b.exp)
            } else {
                div_finite(ctx, neg, &a.mag(), a.exp, &b.mag(), b.exp)
            }
        }
    }
}

// |a| // |b| as a magnitude; None when it has more than n digits
fn trunc_quot(n: usize, ca: &[u8], ea: i64, cb: &[u8], eb: i64) -> Option<Vec<u8>> {
    if ca.is_empty() {
        return Some(Vec::new());
    }
    let nl = ca.len() as i64 + (ea - eb).max(0);
    let dl = cb.len() as i64 + (eb - ea).max(0);
    if nl - dl > n as i64 {
        return None;
    }
    if nl < dl {
        return Some(Vec::new());
    }
    let num = shl(ca, (ea - eb).max(0) as usize);
    let den = shl(cb, (eb - ea).max(0) as usize);
    let (q, _) = div_big(&num, &den);
    if q.len() > n {
        None
    } else {
        Some(q)
    }
}

fn intdiv_op(ctx: Ctx, a: &Dec, b: &Dec) -> Dec {
    if a.kind == Kind::NaN || b.kind == Kind::NaN {
        return Dec::nan();
    }
    let neg = a.neg != b.neg;
    match (a.kind, b.kind) {
        (Kind::Inf, Kind::Inf) => Dec::nan(),
        (Kind::Inf, _) => Dec::inf(neg),
        (_, Kind::Inf) => zero_dec(neg, 0),
        _ => {
            if b.is_zero() {
                if a.is_zero() {
                    Dec::nan()
                } else {
                    Dec::inf(neg)
                }
            } else if a.is_zero() {
                zero_dec(neg, 0)
            } else {
                match trunc_quot(ctx.prec, &a.mag(), a.exp, &b.mag(), b.exp) {
                    None => Dec::nan(),
                    Some(q) => fin(ctx, neg, q, 0, false),
                }
            }
        }
    }
}

fn rem_op(ctx: Ctx, a: &Dec, b: &Dec) -> Dec {
    if a.kind == Kind::NaN || b.kind == Kind::NaN {
        return Dec::nan();
    }
    if a.kind == Kind::Inf {
        return Dec::nan();
    }
    if b.kind == Kind::Inf {
        return fin(ctx, a.neg, a.mag(), a.exp, false);
    }
    if b.is_zero() {
        return Dec::nan();
    }
    match trunc_quot(ctx.prec, &a.mag(), a.exp, &b.mag(), b.exp) {
        None => Dec::nan(),
        Some(q) => {
            let m = a.exp.min(b.exp);
            let am = shl(&a.mag(), (a.exp - m) as usize);
            let bq = shl(&mul_mag(&b.mag(), &q), (b.exp - m) as usize);
            let r = sub_mag(&am, &bq);
            fin(ctx, a.neg, r, m, false)
        }
    }
}

// integer value in [-9999, 9999], or None (also for non-integers and specials)
fn small_int(d: &Dec) -> Option<i64> {
    if d.kind != Kind::Fin {
        return None;
    }
    if d.is_zero() {
        return Some(0);
    }
    let t = d.coef.iter().rev().take_while(|&&z| z == 0).count();
    let e2 = d.exp + t as i64;
    if e2 < 0 {
        return None;
    }
    let digits = &d.coef[..d.coef.len() - t];
    if digits.len() as i64 + e2 > 4 {
        return None;
    }
    let mut v: i64 = 0;
    for &x in digits {
        v = v * 10 + x as i64;
    }
    for _ in 0..e2 {
        v *= 10;
    }
    Some(if d.neg { -v } else { v })
}

fn pow_op(ctx: Ctx, a: &Dec, b: &Dec) -> Dec {
    if a.kind == Kind::NaN || b.kind == Kind::NaN {
        return Dec::nan();
    }
    let k = match small_int(b) {
        Some(k) if k.abs() <= 999 => k,
        _ => return Dec::nan(),
    };
    if k == 0 {
        if a.is_zero() {
            return Dec::nan();
        }
        return Dec { neg: false, kind: Kind::Fin, coef: vec![1], exp: 0 };
    }
    let odd = k % 2 != 0;
    let neg = a.neg && odd;
    if a.kind == Kind::Inf {
        return if k > 0 { Dec::inf(neg) } else { zero_dec(neg, 0) };
    }
    if a.is_zero() {
        return if k > 0 { zero_dec(neg, a.exp * k) } else { Dec::inf(neg) };
    }
    let ak = k.unsigned_abs();
    let p = pow_mag(&a.mag(), ak);
    let q = a.exp * (ak as i64);
    if k > 0 {
        fin(ctx, neg, p, q, false)
    } else {
        div_finite(ctx, neg, &[1], 0, &p, q)
    }
}

fn neg_op(ctx: Ctx, x: &Dec) -> Dec {
    match x.kind {
        Kind::NaN => Dec::nan(),
        Kind::Inf => Dec::inf(!x.neg),
        Kind::Fin => {
            if x.is_zero() {
                zero_dec(false, x.exp)
            } else {
                fin(ctx, !x.neg, x.mag(), x.exp, false)
            }
        }
    }
}

fn pos_op(ctx: Ctx, x: &Dec) -> Dec {
    match x.kind {
        Kind::NaN => Dec::nan(),
        Kind::Inf => Dec::inf(x.neg),
        Kind::Fin => {
            if x.is_zero() {
                zero_dec(false, x.exp)
            } else {
                fin(ctx, x.neg, x.mag(), x.exp, false)
            }
        }
    }
}

// ---------- functions ----------

fn f_abs(ctx: Ctx, x: &Dec) -> Dec {
    match x.kind {
        Kind::NaN => Dec::nan(),
        Kind::Inf => Dec::inf(false),
        Kind::Fin => fin(ctx, false, x.mag(), x.exp, false),
    }
}

fn f_neg(x: &Dec) -> Dec {
    match x.kind {
        Kind::NaN => Dec::nan(),
        Kind::Inf => Dec::inf(!x.neg),
        Kind::Fin => Dec { neg: !x.neg, kind: Kind::Fin, coef: x.coef.clone(), exp: x.exp },
    }
}

fn f_strip(x: &Dec) -> Dec {
    match x.kind {
        Kind::NaN => Dec::nan(),
        Kind::Inf => Dec::inf(x.neg),
        Kind::Fin => {
            if x.is_zero() {
                return zero_dec(x.neg, 0);
            }
            let t = x.coef.iter().rev().take_while(|&&z| z == 0).count();
            Dec {
                neg: x.neg,
                kind: Kind::Fin,
                coef: x.coef[..x.coef.len() - t].to_vec(),
                exp: x.exp + t as i64,
            }
        }
    }
}

fn f_round(ctx: Ctx, x: &Dec, kd: &Dec) -> Dec {
    if x.kind == Kind::NaN {
        return Dec::nan();
    }
    let k = match small_int(kd) {
        Some(k) if (-99..=99).contains(&k) => k,
        _ => return Dec::nan(),
    };
    if x.kind == Kind::Inf {
        return Dec::inf(x.neg);
    }
    let t = -k;
    if x.is_zero() {
        return zero_dec(x.neg, t);
    }
    let c = x.mag();
    if x.exp >= t {
        let coef = shl(&c, (x.exp - t) as usize);
        if coef.len() > ctx.prec {
            return Dec::nan();
        }
        return Dec { neg: x.neg, kind: Kind::Fin, coef, exp: t };
    }
    let drop = (t - x.exp) as usize;
    let kept = round_int(x.neg, &c, drop, false, ctx.mode);
    if kept.len() > ctx.prec {
        return Dec::nan();
    }
    if kept.is_empty() {
        return zero_dec(x.neg, t);
    }
    Dec { neg: x.neg, kind: Kind::Fin, coef: kept, exp: t }
}

fn cmp_dec(a: &Dec, b: &Dec) -> Ordering {
    if a.kind == Kind::Inf || b.kind == Kind::Inf {
        let rank = |x: &Dec| -> i32 {
            if x.kind == Kind::Inf {
                if x.neg { -2 } else { 2 }
            } else {
                0
            }
        };
        return rank(a).cmp(&rank(b));
    }
    let za = a.is_zero();
    let zb = b.is_zero();
    let sa: i32 = if za { 0 } else if a.neg { -1 } else { 1 };
    let sb: i32 = if zb { 0 } else if b.neg { -1 } else { 1 };
    if sa != sb {
        return sa.cmp(&sb);
    }
    if sa == 0 {
        return Ordering::Equal;
    }
    let e = a.exp.min(b.exp);
    let ma = shl(&a.mag(), (a.exp - e) as usize);
    let mb = shl(&b.mag(), (b.exp - e) as usize);
    let o = cmp_mag(&ma, &mb);
    if sa < 0 { o.reverse() } else { o }
}

fn f_minmax(ctx: Ctx, a: &Dec, b: &Dec, is_min: bool) -> Dec {
    if a.kind == Kind::NaN || b.kind == Kind::NaN {
        return Dec::nan();
    }
    let o = cmp_dec(a, b);
    let pick_b = if is_min { o == Ordering::Greater } else { o == Ordering::Less };
    let x = if pick_b { b } else { a };
    match x.kind {
        Kind::Inf => Dec::inf(x.neg),
        _ => fin(ctx, x.neg, x.mag(), x.exp, false),
    }
}

fn f_cmp(a: &Dec, b: &Dec) -> Dec {
    if a.kind == Kind::NaN || b.kind == Kind::NaN {
        return Dec::nan();
    }
    match cmp_dec(a, b) {
        Ordering::Less => Dec { neg: true, kind: Kind::Fin, coef: vec![1], exp: 0 },
        Ordering::Equal => zero_dec(false, 0),
        Ordering::Greater => Dec { neg: false, kind: Kind::Fin, coef: vec![1], exp: 0 },
    }
}

fn f_sqrt(ctx: Ctx, x: &Dec) -> Dec {
    match x.kind {
        Kind::NaN => return Dec::nan(),
        Kind::Inf => {
            return if x.neg { Dec::nan() } else { Dec::inf(false) };
        }
        Kind::Fin => {}
    }
    let d = x.exp.div_euclid(2);
    if x.is_zero() {
        return zero_dec(x.neg, d);
    }
    if x.neg {
        return Dec::nan();
    }
    let hctx = Ctx { prec: ctx.prec, mode: Mode::HalfEven };
    let n = ctx.prec;
    let mut c = x.mag();
    let mut e = x.exp;
    if e % 2 != 0 {
        c.push(0);
        e -= 1;
    }
    let s = n + 2;
    let m = shl(&c, 2 * s);
    let r = isqrt(&m);
    let exact = mul_mag(&r, &r) == m;
    let re = e / 2 - s as i64;
    if exact {
        let t = r.iter().rev().take_while(|&&z| z == 0).count();
        let rs = &r[..r.len() - t];
        if rs.len() <= n {
            let e_exact = re + t as i64;
            let adj = e_exact + rs.len() as i64 - 1;
            let lo = adj - n as i64 + 1;
            let xe = d.max(lo).min(e_exact);
            let mut coef = rs.to_vec();
            coef.extend(std::iter::repeat(0u8).take((e_exact - xe) as usize));
            return fin(ctx, false, coef, xe, false);
        }
    }
    fin(hctx, false, r, re, !exact)
}

// ---------- literals ----------

fn literal(ctx: Ctx, s: &str) -> Dec {
    let (mant, e_part) = match s.find(|c: char| c == 'e' || c == 'E') {
        Some(p) => (&s[..p], &s[p + 1..]),
        None => (s, ""),
    };
    let mut e: i64 = 0;
    if !e_part.is_empty() {
        let (sg, digits) = match e_part.as_bytes()[0] {
            b'+' => (1i64, &e_part[1..]),
            b'-' => (-1i64, &e_part[1..]),
            _ => (1i64, e_part),
        };
        let mut v: i64 = 0;
        for ch in digits.bytes() {
            v = v * 10 + (ch - b'0') as i64;
        }
        e = sg * v;
    }
    let (ip, fp) = match mant.find('.') {
        Some(p) => (&mant[..p], &mant[p + 1..]),
        None => (mant, ""),
    };
    let mut c: Vec<u8> = Vec::new();
    for ch in ip.bytes().chain(fp.bytes()) {
        c.push(ch - b'0');
    }
    e -= fp.len() as i64;
    fin(ctx, false, c, e, false)
}

// ---------- tokenizer and parser ----------

fn tokenize(s: &str) -> Option<Vec<Tok>> {
    let b = s.as_bytes();
    let n = b.len();
    let mut i = 0usize;
    let mut out: Vec<Tok> = Vec::new();
    while i < n {
        let c = b[i];
        if c == b' ' || c == b'\t' || c == b'\r' {
            i += 1;
        } else if c.is_ascii_digit() || c == b'.' {
            let st = i;
            let mut nd = 0usize;
            while i < n && b[i].is_ascii_digit() {
                i += 1;
                nd += 1;
            }
            if i < n && b[i] == b'.' {
                i += 1;
                while i < n && b[i].is_ascii_digit() {
                    i += 1;
                    nd += 1;
                }
            }
            if nd == 0 {
                return None;
            }
            if i < n && (b[i] == b'e' || b[i] == b'E') {
                i += 1;
                if i < n && (b[i] == b'+' || b[i] == b'-') {
                    i += 1;
                }
                let es = i;
                while i < n && b[i].is_ascii_digit() {
                    i += 1;
                }
                let ne = i - es;
                if ne == 0 || ne > 4 {
                    return None;
                }
            }
            out.push(Tok::Num(s[st..i].to_string()));
        } else if c.is_ascii_alphabetic() || c == b'_' {
            let st = i;
            while i < n && (b[i].is_ascii_alphabetic() || b[i] == b'_') {
                i += 1;
            }
            out.push(Tok::Id(s[st..i].to_string()));
        } else {
            let (op, len): (&'static str, usize) = match c {
                b'/' => {
                    if i + 1 < n && b[i + 1] == b'/' {
                        ("//", 2)
                    } else {
                        ("/", 1)
                    }
                }
                b'+' => ("+", 1),
                b'-' => ("-", 1),
                b'*' => ("*", 1),
                b'%' => ("%", 1),
                b'^' => ("^", 1),
                b'(' => ("(", 1),
                b')' => (")", 1),
                b',' => (",", 1),
                _ => return None,
            };
            i += len;
            out.push(Tok::Op(op));
        }
    }
    Some(out)
}

fn valid_name(s: &str) -> bool {
    !s.is_empty() && s.bytes().all(|b| b.is_ascii_alphabetic())
}

fn is_special(s: &str) -> bool {
    s.eq_ignore_ascii_case("nan")
        || s.eq_ignore_ascii_case("inf")
        || matches!(s, "abs" | "neg" | "round" | "strip" | "min" | "max" | "cmp" | "sqrt")
}

fn lookup(vars: &HashMap<String, Dec>, name: &str) -> Result<Dec, ()> {
    if name.eq_ignore_ascii_case("nan") {
        return Ok(Dec::nan());
    }
    if name.eq_ignore_ascii_case("inf") {
        return Ok(Dec::inf(false));
    }
    if !valid_name(name) {
        return Err(());
    }
    vars.get(name).cloned().ok_or(())
}

fn call_fn(ctx: Ctx, name: &str, args: &[Dec]) -> Result<Dec, ()> {
    match (name, args.len()) {
        ("abs", 1) => Ok(f_abs(ctx, &args[0])),
        ("neg", 1) => Ok(f_neg(&args[0])),
        ("strip", 1) => Ok(f_strip(&args[0])),
        ("sqrt", 1) => Ok(f_sqrt(ctx, &args[0])),
        ("round", 2) => Ok(f_round(ctx, &args[0], &args[1])),
        ("min", 2) => Ok(f_minmax(ctx, &args[0], &args[1], true)),
        ("max", 2) => Ok(f_minmax(ctx, &args[0], &args[1], false)),
        ("cmp", 2) => Ok(f_cmp(&args[0], &args[1])),
        _ => Err(()),
    }
}

struct Parser<'a> {
    toks: Vec<Tok>,
    pos: usize,
    ctx: Ctx,
    vars: &'a HashMap<String, Dec>,
}

impl<'a> Parser<'a> {
    fn eat(&mut self, op: &str) -> bool {
        let ok = matches!(self.toks.get(self.pos), Some(Tok::Op(o)) if *o == op);
        if ok {
            self.pos += 1;
        }
        ok
    }

    // level 1: + -
    fn expr(&mut self) -> Result<Dec, ()> {
        let mut v = self.term()?;
        loop {
            if self.eat("+") {
                let r = self.term()?;
                v = add_op(self.ctx, &v, &r, false);
            } else if self.eat("-") {
                let r = self.term()?;
                v = add_op(self.ctx, &v, &r, true);
            } else {
                break;
            }
        }
        Ok(v)
    }

    // level 2: * / // %
    fn term(&mut self) -> Result<Dec, ()> {
        let mut v = self.sign()?;
        loop {
            let op: &'static str = match self.toks.get(self.pos) {
                Some(Tok::Op(o)) if *o == "*" || *o == "/" || *o == "//" || *o == "%" => *o,
                _ => break,
            };
            self.pos += 1;
            let r = self.sign()?;
            v = match op {
                "*" => mul_op(self.ctx, &v, &r),
                "/" => div_op(self.ctx, &v, &r),
                "//" => intdiv_op(self.ctx, &v, &r),
                _ => rem_op(self.ctx, &v, &r),
            };
        }
        Ok(v)
    }

    // level 3: prefix sign
    fn sign(&mut self) -> Result<Dec, ()> {
        if self.eat("-") {
            let x = self.sign()?;
            return Ok(neg_op(self.ctx, &x));
        }
        if self.eat("+") {
            let x = self.sign()?;
            return Ok(pos_op(self.ctx, &x));
        }
        self.pow()
    }

    // level 4: ^ (right to left; right operand may carry a sign)
    fn pow(&mut self) -> Result<Dec, ()> {
        let base = self.atom()?;
        if self.eat("^") {
            let ex = self.sign()?;
            return Ok(pow_op(self.ctx, &base, &ex));
        }
        Ok(base)
    }

    fn atom(&mut self) -> Result<Dec, ()> {
        let tok = match self.toks.get(self.pos) {
            Some(t) => t.clone(),
            None => return Err(()),
        };
        self.pos += 1;
        match tok {
            Tok::Num(s) => Ok(literal(self.ctx, &s)),
            Tok::Op("(") => {
                let v = self.expr()?;
                if !self.eat(")") {
                    return Err(());
                }
                Ok(v)
            }
            Tok::Id(name) => {
                if self.eat("(") {
                    let mut args = vec![self.expr()?];
                    while self.eat(",") {
                        args.push(self.expr()?);
                    }
                    if !self.eat(")") {
                        return Err(());
                    }
                    call_fn(self.ctx, &name, &args)
                } else {
                    lookup(self.vars, &name)
                }
            }
            _ => Err(()),
        }
    }
}

// ---------- commands ----------

struct Calc {
    ctx: Ctx,
    vars: HashMap<String, Dec>,
}

fn parse_prec(s: &str) -> Option<usize> {
    if s.is_empty() || !s.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    let t = s.trim_start_matches('0');
    if t.len() > 2 {
        return None;
    }
    let v: usize = if t.is_empty() { 0 } else { t.parse().ok()? };
    if (1..=60).contains(&v) { Some(v) } else { None }
}

fn parse_mode(s: &str) -> Option<Mode> {
    Some(match s {
        "UP" => Mode::Up,
        "DOWN" => Mode::Down,
        "CEILING" => Mode::Ceiling,
        "FLOOR" => Mode::Floor,
        "HALF_UP" => Mode::HalfUp,
        "HALF_DOWN" => Mode::HalfDown,
        "HALF_EVEN" => Mode::HalfEven,
        _ => return None,
    })
}

fn fmt_dec(d: &Dec) -> String {
    match d.kind {
        Kind::NaN => "NaN".to_string(),
        Kind::Inf => {
            if d.neg {
                "-Infinity".to_string()
            } else {
                "Infinity".to_string()
            }
        }
        Kind::Fin => {
            let digits: String = d.coef.iter().map(|&x| (b'0' + x) as char).collect();
            let nd = digits.len();
            let x = d.exp + nd as i64 - 1;
            let mut s = String::new();
            if d.neg {
                s.push('-');
            }
            if d.exp <= 0 && x >= -6 {
                let frac = (-d.exp) as usize;
                if frac == 0 {
                    s.push_str(&digits);
                } else if nd > frac {
                    s.push_str(&digits[..nd - frac]);
                    s.push('.');
                    s.push_str(&digits[nd - frac..]);
                } else {
                    s.push_str("0.");
                    for _ in 0..(frac - nd) {
                        s.push('0');
                    }
                    s.push_str(&digits);
                }
            } else {
                s.push_str(&digits[..1]);
                if nd > 1 {
                    s.push('.');
                    s.push_str(&digits[1..]);
                }
                s.push('E');
                s.push(if x < 0 { '-' } else { '+' });
                s.push_str(&x.abs().to_string());
            }
            s
        }
    }
}

fn run_line(line: &str, calc: &mut Calc) -> Option<String> {
    let err = || Some("ERROR".to_string());
    let toks = match tokenize(line) {
        Some(t) => t,
        None => return err(),
    };
    if let Some(Tok::Id(w)) = toks.first() {
        match w.as_str() {
            "PREC" => {
                let p = match toks.as_slice() {
                    [_, Tok::Num(s)] => parse_prec(s),
                    _ => None,
                };
                return match p {
                    Some(v) => {
                        calc.ctx.prec = v;
                        None
                    }
                    None => err(),
                };
            }
            "ROUND" => {
                let m = match toks.as_slice() {
                    [_, Tok::Id(s)] => parse_mode(s),
                    _ => None,
                };
                return match m {
                    Some(md) => {
                        calc.ctx.mode = md;
                        None
                    }
                    None => err(),
                };
            }
            "LET" => {
                let name = match toks.get(1) {
                    Some(Tok::Id(s)) if valid_name(s) && !is_special(s) => s.clone(),
                    _ => return err(),
                };
                let mut p = Parser {
                    toks: toks[2..].to_vec(),
                    pos: 0,
                    ctx: calc.ctx,
                    vars: &calc.vars,
                };
                let v = match p.expr() {
                    Ok(v) if p.pos == p.toks.len() => v,
                    _ => return err(),
                };
                calc.vars.insert(name, v);
                return None;
            }
            _ => {}
        }
    }
    let mut p = Parser {
        toks,
        pos: 0,
        ctx: calc.ctx,
        vars: &calc.vars,
    };
    match p.expr() {
        Ok(v) if p.pos == p.toks.len() => Some(fmt_dec(&v)),
        _ => err(),
    }
}

fn main() {
    let mut buf: Vec<u8> = Vec::new();
    let _ = io::stdin().read_to_end(&mut buf);
    let input = String::from_utf8_lossy(&buf).into_owned();
    let mut calc = Calc {
        ctx: Ctx { prec: 28, mode: Mode::HalfEven },
        vars: HashMap::new(),
    };
    let mut out = String::new();
    for line in input.lines() {
        if let Some(s) = run_line(line, &mut calc) {
            out.push_str(&s);
            out.push('\n');
        }
    }
    let stdout = io::stdout();
    let mut lock = stdout.lock();
    let _ = lock.write_all(out.as_bytes());
    let _ = lock.flush();
}
