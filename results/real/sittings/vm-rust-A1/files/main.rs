#![allow(dead_code)]

use std::collections::HashMap;
use std::io::{self, Read, Write};

const MEM_SIZE: usize = 4096;
const STEP_LIMIT: u64 = 200_000;

type Syms = HashMap<String, i64>;

// ============================================================
// Lexing and expressions
// ============================================================

#[derive(Clone, Debug, PartialEq)]
enum Tok {
    Num(i64),
    Id(String),
    P(char),
    Shl,
    Shr,
}

fn parse_num(w: &str) -> Option<i64> {
    let (radix, digits): (u32, &str) =
        if w.len() > 2 && (w.starts_with("0x") || w.starts_with("0X")) {
            (16, &w[2..])
        } else {
            (10, w)
        };
    let mut v: i64 = 0;
    for ch in digits.chars() {
        let d = ch.to_digit(radix)? as i64;
        v = v.wrapping_mul(radix as i64).wrapping_add(d);
    }
    Some(v)
}

fn tokenize(s: &str) -> Option<Vec<Tok>> {
    let c: Vec<char> = s.chars().collect();
    let mut out: Vec<Tok> = Vec::new();
    let mut i = 0;
    while i < c.len() {
        let ch = c[i];
        if ch == ' ' || ch == '\t' || ch == '\r' {
            i += 1;
        } else if ch.is_ascii_digit() {
            let st = i;
            while i < c.len() && c[i].is_ascii_alphanumeric() {
                i += 1;
            }
            let w: String = c[st..i].iter().collect();
            out.push(Tok::Num(parse_num(&w)?));
        } else if ch.is_ascii_alphabetic() || ch == '_' {
            let st = i;
            while i < c.len() && (c[i].is_ascii_alphanumeric() || c[i] == '_') {
                i += 1;
            }
            out.push(Tok::Id(c[st..i].iter().collect()));
        } else if ch == '\'' {
            if i + 2 < c.len() && c[i + 1] != '\\' && c[i + 2] == '\'' {
                out.push(Tok::Num(c[i + 1] as u32 as i64));
                i += 3;
            } else if i + 3 < c.len() && c[i + 1] == '\\' && c[i + 3] == '\'' {
                let v: i64 = match c[i + 2] {
                    'n' => 10,
                    't' => 9,
                    'r' => 13,
                    '0' => 0,
                    o => o as u32 as i64,
                };
                out.push(Tok::Num(v));
                i += 4;
            } else {
                return None;
            }
        } else if ch == '<' && i + 1 < c.len() && c[i + 1] == '<' {
            out.push(Tok::Shl);
            i += 2;
        } else if ch == '>' && i + 1 < c.len() && c[i + 1] == '>' {
            out.push(Tok::Shr);
            i += 2;
        } else if "+-*/%&^|~()[],".contains(ch) {
            out.push(Tok::P(ch));
            i += 1;
        } else {
            return None;
        }
    }
    Some(out)
}

#[derive(Clone, Debug)]
enum Expr {
    Num(i64),
    Name(String),
    Neg(Box<Expr>),
    Not(Box<Expr>),
    // operator char: '|' '^' '&' '<' (shl) '>' (shr) '+' '-' '*' '/' '%'
    Bin(char, Box<Expr>, Box<Expr>),
}

struct Ps<'a> {
    t: &'a [Tok],
    p: usize,
}

impl<'a> Ps<'a> {
    // Binary operator at the current position, if it belongs to `level`.
    // Levels from loosest (0) to tightest (5).
    fn cur_op(&self, level: usize) -> Option<char> {
        let op = match self.t.get(self.p)? {
            Tok::P(c) => *c,
            Tok::Shl => '<',
            Tok::Shr => '>',
            _ => return None,
        };
        let lv = match op {
            '|' => 0,
            '^' => 1,
            '&' => 2,
            '<' | '>' => 3,
            '+' | '-' => 4,
            '*' | '/' | '%' => 5,
            _ => return None,
        };
        if lv == level { Some(op) } else { None }
    }

    fn bin(&mut self, level: usize) -> Option<Expr> {
        if level == 6 {
            return self.unary();
        }
        let mut lhs = self.bin(level + 1)?;
        while let Some(op) = self.cur_op(level) {
            self.p += 1;
            let rhs = self.bin(level + 1)?;
            lhs = Expr::Bin(op, Box::new(lhs), Box::new(rhs));
        }
        Some(lhs)
    }

    fn unary(&mut self) -> Option<Expr> {
        let tok = self.t.get(self.p)?.clone();
        match tok {
            Tok::P('-') => {
                self.p += 1;
                Some(Expr::Neg(Box::new(self.unary()?)))
            }
            Tok::P('~') => {
                self.p += 1;
                Some(Expr::Not(Box::new(self.unary()?)))
            }
            Tok::P('+') => {
                self.p += 1;
                self.unary()
            }
            Tok::Num(v) => {
                self.p += 1;
                Some(Expr::Num(v))
            }
            Tok::Id(s) => {
                self.p += 1;
                Some(Expr::Name(s))
            }
            Tok::P('(') => {
                self.p += 1;
                let e = self.bin(0)?;
                if self.t.get(self.p) == Some(&Tok::P(')')) {
                    self.p += 1;
                    Some(e)
                } else {
                    None
                }
            }
            _ => None,
        }
    }
}

fn parse_tokens(t: &[Tok]) -> Option<Expr> {
    let mut ps = Ps { t, p: 0 };
    let e = ps.bin(0)?;
    if ps.p == t.len() { Some(e) } else { None }
}

fn expr_of(s: &str) -> Option<Expr> {
    let t = tokenize(s)?;
    parse_tokens(&t)
}

fn eval(e: &Expr, tab: &Syms) -> i64 {
    match e {
        Expr::Num(v) => *v,
        Expr::Name(n) => tab.get(n).copied().unwrap_or(0),
        Expr::Neg(a) => eval(a, tab).wrapping_neg(),
        Expr::Not(a) => !eval(a, tab),
        Expr::Bin(op, a, b) => {
            let x = eval(a, tab);
            let y = eval(b, tab);
            match *op {
                '*' => x.wrapping_mul(y),
                '/' => {
                    if y == 0 {
                        0
                    } else {
                        x.wrapping_div(y)
                    }
                }
                '%' => {
                    if y == 0 {
                        0
                    } else {
                        x.wrapping_rem(y)
                    }
                }
                '+' => x.wrapping_add(y),
                '-' => x.wrapping_sub(y),
                '<' => x.wrapping_shl((y & 63) as u32),
                '>' => x >> ((y & 63) as u32),
                '&' => x & y,
                '^' => x ^ y,
                _ => x | y,
            }
        }
    }
}

// ============================================================
// Source line handling
// ============================================================

// If a string or char literal starts at c[i], return the index just after it.
fn skip_literal(c: &[char], i: usize) -> Option<usize> {
    if c[i] == '"' {
        let mut j = i + 1;
        while j < c.len() {
            if c[j] == '\\' {
                j += 2;
                continue;
            }
            if c[j] == '"' {
                return Some(j + 1);
            }
            j += 1;
        }
        Some(c.len())
    } else if i + 2 < c.len() && c[i + 1] != '\\' && c[i + 2] == '\'' {
        Some(i + 3)
    } else if i + 3 < c.len() && c[i + 1] == '\\' && c[i + 3] == '\'' {
        Some(i + 4)
    } else {
        None
    }
}

fn strip_comment(line: &str) -> String {
    let c: Vec<char> = line.chars().collect();
    let mut i = 0;
    while i < c.len() {
        if c[i] == ';' {
            break;
        }
        if c[i] == '"' || c[i] == '\'' {
            if let Some(j) = skip_literal(&c, i) {
                i = j;
                continue;
            }
        }
        i += 1;
    }
    c[..i].iter().collect()
}

// Split on commas that are not inside a string or char literal.
fn split_args(s: &str) -> Vec<String> {
    let c: Vec<char> = s.chars().collect();
    let mut out: Vec<String> = Vec::new();
    let mut cur = String::new();
    let mut i = 0;
    while i < c.len() {
        if c[i] == '"' || c[i] == '\'' {
            if let Some(j) = skip_literal(&c, i) {
                cur.extend(c[i..j].iter());
                i = j;
                continue;
            }
        }
        if c[i] == ',' {
            out.push(cur.trim().to_string());
            cur.clear();
        } else {
            cur.push(c[i]);
        }
        i += 1;
    }
    if !cur.trim().is_empty() || !out.is_empty() {
        out.push(cur.trim().to_string());
    }
    out
}

// Leading labels `name:` of a line; returns them and the rest (trimmed).
fn split_labels(s: &str) -> (Vec<String>, String) {
    let c: Vec<char> = s.chars().collect();
    let mut labels: Vec<String> = Vec::new();
    let mut i = 0;
    loop {
        let mut j = i;
        while j < c.len() && (c[j] == ' ' || c[j] == '\t') {
            j += 1;
        }
        if j < c.len() && (c[j].is_ascii_alphabetic() || c[j] == '_') {
            let st = j;
            while j < c.len() && (c[j].is_ascii_alphanumeric() || c[j] == '_') {
                j += 1;
            }
            let mut k = j;
            while k < c.len() && (c[k] == ' ' || c[k] == '\t') {
                k += 1;
            }
            if k < c.len() && c[k] == ':' {
                labels.push(c[st..j].iter().collect());
                i = k + 1;
                continue;
            }
        }
        break;
    }
    let rest: String = c[i..].iter().collect();
    (labels, rest.trim().to_string())
}

fn ident_len(s: &str) -> usize {
    s.bytes()
        .take_while(|b| b.is_ascii_alphanumeric() || *b == b'_')
        .count()
}

fn parse_text(args: &str) -> Option<Vec<u8>> {
    let s = args.trim_start().strip_prefix('"')?;
    let mut out = String::new();
    let mut it = s.chars();
    while let Some(ch) = it.next() {
        match ch {
            '"' => break,
            '\\' => match it.next() {
                Some('n') => out.push('\n'),
                Some('"') => out.push('"'),
                Some('\\') => out.push('\\'),
                Some(o) => {
                    out.push('\\');
                    out.push(o);
                }
                None => break,
            },
            _ => out.push(ch),
        }
    }
    Some(out.into_bytes())
}

// ============================================================
// Syntax tree
// ============================================================

#[derive(Clone, Debug)]
enum Src {
    R(usize),
    I(Expr),
}

#[derive(Clone, Debug)]
struct Mem {
    base: Option<usize>,
    e: Expr, // address = base + e (wrapping 32-bit); no base: address = e
}

#[derive(Clone, Copy, Debug, PartialEq)]
enum Alu {
    Mov,
    Add,
    Sub,
    Adc,
    Sbc,
    Mul,
    Mulh,
    Div,
    Rem,
    Udiv,
    Urem,
    And,
    Or,
    Xor,
    Shl,
    Shr,
    Sar,
    Ror,
    Cmp,
    Tst,
}

#[derive(Clone, Copy, Debug, PartialEq)]
enum Cond {
    Always,
    Z,
    Nz,
    C,
    Nc,
    N,
    Nn,
    V,
    Nv,
    Lt,
    Ge,
    Gt,
    Le,
    B,
    Ae,
    A,
    Be,
}

#[derive(Clone, Copy, Debug, PartialEq)]
enum Lk {
    Word,
    Byte,
    ByteS,
}

#[derive(Clone, Copy, Debug, PartialEq)]
enum NumK {
    Signed,
    Unsigned,
    Hex,
}

#[derive(Clone, Debug)]
enum Ins {
    Alu(Alu, usize, Src),
    Not(usize),
    Neg(usize),
    Ld(Lk, usize, Mem),
    St(bool, usize, Mem), // bool: byte store
    Lea(usize, Mem),
    Push(Src),
    Pop(usize),
    Jcc(Cond, Expr),
    Call(Expr),
    Ret,
    Callr(usize),
    Jmpr(usize),
    Trap(Expr),
    Out(NumK, usize),
    Outc(usize),
    In(usize),
    Nop,
    Halt,
}

#[derive(Debug)]
enum Dir {
    Word(Vec<Expr>),
    Byte(Vec<Expr>),
    Text(Vec<u8>),
    Space(Expr),
    Org(Expr),
    Const(String, Expr),
    Nothing,
}

#[derive(Debug)]
enum Kind {
    Empty,
    Dir(Dir),
    Ins(Ins),
}

struct Line {
    labels: Vec<String>,
    kind: Kind,
}

// ============================================================
// Operand and instruction parsing
// ============================================================

fn reg_of(s: &str) -> Option<usize> {
    let l = s.trim().to_ascii_lowercase();
    if l == "sp" {
        return Some(7);
    }
    let b = l.as_bytes();
    if b.len() == 2 && b[0] == b'r' && (b'0'..=b'7').contains(&b[1]) {
        Some((b[1] - b'0') as usize)
    } else {
        None
    }
}

fn src_of(s: &str) -> Option<Src> {
    let s = s.trim();
    if let Some(rest) = s.strip_prefix('#') {
        return Some(Src::I(expr_of(rest)?));
    }
    if let Some(r) = reg_of(s) {
        return Some(Src::R(r));
    }
    Some(Src::I(expr_of(s)?))
}

fn mem_of(s: &str) -> Option<Mem> {
    let s = s.trim();
    let inner = s.strip_prefix('[')?.strip_suffix(']')?.trim();
    let t = tokenize(inner)?;
    if let Some(Tok::Id(name)) = t.first() {
        if let Some(r) = reg_of(name) {
            if t.len() == 1 {
                return Some(Mem { base: Some(r), e: Expr::Num(0) });
            }
            match &t[1] {
                Tok::P('+') | Tok::P('-') => {}
                _ => return None,
            }
            // The sign stays part of the displacement expression.
            return Some(Mem { base: Some(r), e: parse_tokens(&t[1..])? });
        }
    }
    Some(Mem { base: None, e: parse_tokens(&t)? })
}

fn nth(args: &[String], i: usize) -> Option<&str> {
    args.get(i).map(|s| s.as_str())
}

fn jcc(c: Cond, args: &[String]) -> Option<Ins> {
    Some(Ins::Jcc(c, expr_of(nth(args, 0)?)?))
}

fn parse_ins(mn: &str, args: &[String]) -> Option<Ins> {
    let alu = match mn {
        "mov" => Alu::Mov,
        "add" => Alu::Add,
        "sub" => Alu::Sub,
        "adc" => Alu::Adc,
        "sbc" => Alu::Sbc,
        "mul" => Alu::Mul,
        "mulh" => Alu::Mulh,
        "div" => Alu::Div,
        "rem" => Alu::Rem,
        "udiv" => Alu::Udiv,
        "urem" => Alu::Urem,
        "and" => Alu::And,
        "or" => Alu::Or,
        "xor" => Alu::Xor,
        "shl" => Alu::Shl,
        "shr" => Alu::Shr,
        "sar" => Alu::Sar,
        "ror" => Alu::Ror,
        "cmp" => Alu::Cmp,
        "tst" => Alu::Tst,
        _ => return parse_other(mn, args),
    };
    let d = reg_of(nth(args, 0)?)?;
    let s = src_of(nth(args, 1)?)?;
    Some(Ins::Alu(alu, d, s))
}

fn parse_other(mn: &str, args: &[String]) -> Option<Ins> {
    match mn {
        "not" => Some(Ins::Not(reg_of(nth(args, 0)?)?)),
        "neg" => Some(Ins::Neg(reg_of(nth(args, 0)?)?)),
        "ld" => Some(Ins::Ld(Lk::Word, reg_of(nth(args, 0)?)?, mem_of(nth(args, 1)?)?)),
        "ldb" => Some(Ins::Ld(Lk::Byte, reg_of(nth(args, 0)?)?, mem_of(nth(args, 1)?)?)),
        "ldbs" => Some(Ins::Ld(Lk::ByteS, reg_of(nth(args, 0)?)?, mem_of(nth(args, 1)?)?)),
        "st" => Some(Ins::St(false, reg_of(nth(args, 0)?)?, mem_of(nth(args, 1)?)?)),
        "stb" => Some(Ins::St(true, reg_of(nth(args, 0)?)?, mem_of(nth(args, 1)?)?)),
        "lea" => Some(Ins::Lea(reg_of(nth(args, 0)?)?, mem_of(nth(args, 1)?)?)),
        "push" => Some(Ins::Push(src_of(nth(args, 0)?)?)),
        "pop" => Some(Ins::Pop(reg_of(nth(args, 0)?)?)),
        "jmp" => jcc(Cond::Always, args),
        "jz" => jcc(Cond::Z, args),
        "jnz" => jcc(Cond::Nz, args),
        "jc" => jcc(Cond::C, args),
        "jnc" => jcc(Cond::Nc, args),
        "jn" => jcc(Cond::N, args),
        "jnn" => jcc(Cond::Nn, args),
        "jv" => jcc(Cond::V, args),
        "jnv" => jcc(Cond::Nv, args),
        "jlt" => jcc(Cond::Lt, args),
        "jge" => jcc(Cond::Ge, args),
        "jgt" => jcc(Cond::Gt, args),
        "jle" => jcc(Cond::Le, args),
        "jb" => jcc(Cond::B, args),
        "jae" => jcc(Cond::Ae, args),
        "ja" => jcc(Cond::A, args),
        "jbe" => jcc(Cond::Be, args),
        "call" => Some(Ins::Call(expr_of(nth(args, 0)?)?)),
        "ret" => Some(Ins::Ret),
        "callr" => Some(Ins::Callr(reg_of(nth(args, 0)?)?)),
        "jmpr" => Some(Ins::Jmpr(reg_of(nth(args, 0)?)?)),
        "trap" => Some(Ins::Trap(expr_of(nth(args, 0)?)?)),
        "out" => Some(Ins::Out(NumK::Signed, reg_of(nth(args, 0)?)?)),
        "outu" => Some(Ins::Out(NumK::Unsigned, reg_of(nth(args, 0)?)?)),
        "outx" => Some(Ins::Out(NumK::Hex, reg_of(nth(args, 0)?)?)),
        "outc" => Some(Ins::Outc(reg_of(nth(args, 0)?)?)),
        "in" => Some(Ins::In(reg_of(nth(args, 0)?)?)),
        "nop" => Some(Ins::Nop),
        "halt" => Some(Ins::Halt),
        _ => None,
    }
}

fn parse_dir(body: &str, inputs: &mut Vec<i64>) -> Option<Kind> {
    let nl = ident_len(body);
    let name = body[..nl].to_ascii_lowercase();
    let args = body[nl..].trim();
    let d = match name.as_str() {
        "word" => Dir::Word(
            split_args(args)
                .iter()
                .map(|a| expr_of(a))
                .collect::<Option<Vec<Expr>>>()?,
        ),
        "byte" => Dir::Byte(
            split_args(args)
                .iter()
                .map(|a| expr_of(a))
                .collect::<Option<Vec<Expr>>>()?,
        ),
        "text" => Dir::Text(parse_text(args)?),
        "space" => Dir::Space(expr_of(args)?),
        "org" => Dir::Org(expr_of(args)?),
        "const" => {
            let n = ident_len(args);
            if n == 0 {
                return None;
            }
            let cname = args[..n].to_string();
            let rest = args[n..].trim_start();
            let rest = rest.strip_prefix(',').unwrap_or(rest).trim();
            Dir::Const(cname, expr_of(rest)?)
        }
        "input" => {
            for a in split_args(args) {
                if let Ok(v) = a.parse::<i64>() {
                    inputs.push(v);
                }
            }
            Dir::Nothing
        }
        _ => return None,
    };
    Some(Kind::Dir(d))
}

fn parse_stmt(rest: &str, inputs: &mut Vec<i64>) -> Kind {
    if rest.is_empty() {
        return Kind::Empty;
    }
    if let Some(body) = rest.strip_prefix('.') {
        return match parse_dir(body, inputs) {
            Some(k) => k,
            None => Kind::Empty,
        };
    }
    let nl = ident_len(rest);
    let mn = rest[..nl].to_ascii_lowercase();
    let args = split_args(rest[nl..].trim());
    Kind::Ins(parse_ins(&mn, &args).unwrap_or(Ins::Nop))
}

fn parse_program(text: &str, inputs: &mut Vec<i64>) -> Vec<Line> {
    let mut lines: Vec<Line> = Vec::new();
    for raw in text.lines() {
        let s = strip_comment(raw);
        let (labels, rest) = split_labels(&s);
        let kind = parse_stmt(&rest, inputs);
        lines.push(Line { labels, kind });
    }
    lines
}

// ============================================================
// Layout: symbol values and memory image
// ============================================================

fn put(mem: &mut [u8], at: i64, bytes: &[u8]) {
    for (k, b) in bytes.iter().enumerate() {
        let a = at.wrapping_add(k as i64);
        if a >= 0 && (a as u64) < mem.len() as u64 {
            mem[a as usize] = *b;
        }
    }
}

fn fill(mem: &mut [u8], at: i64, n: i64) {
    let start = at.max(0);
    let end = at.saturating_add(n).min(mem.len() as i64);
    let mut a = start;
    while a < end {
        mem[a as usize] = 0;
        a += 1;
    }
}

// One pass over the program: defines labels and constants into `tab`
// (forward references read the values in `tab` from the previous pass)
// and writes the data bytes into `mem`.
fn walk(lines: &[Line], tab: &mut Syms, mem: &mut [u8]) {
    let mut pos: i64 = 0;
    let mut icount: i64 = 0;
    let mut pending: Vec<&str> = Vec::new();
    for line in lines {
        for l in &line.labels {
            pending.push(l.as_str());
        }
        match &line.kind {
            Kind::Empty => {}
            Kind::Ins(_) => {
                for l in pending.drain(..) {
                    tab.insert(l.to_string(), icount);
                }
                icount += 1;
            }
            Kind::Dir(d) => {
                for l in pending.drain(..) {
                    tab.insert(l.to_string(), pos);
                }
                match d {
                    Dir::Word(es) => {
                        for e in es {
                            let v = eval(e, tab) as u32;
                            put(mem, pos, &v.to_le_bytes());
                            pos = pos.wrapping_add(4);
                        }
                    }
                    Dir::Byte(es) => {
                        for e in es {
                            let v = eval(e, tab) as u8;
                            put(mem, pos, &[v]);
                            pos = pos.wrapping_add(1);
                        }
                    }
                    Dir::Text(bytes) => {
                        put(mem, pos, bytes);
                        pos = pos.wrapping_add(bytes.len() as i64);
                    }
                    Dir::Space(e) => {
                        let k = eval(e, tab).max(0);
                        fill(mem, pos, k);
                        pos = pos.wrapping_add(k);
                    }
                    Dir::Org(e) => {
                        pos = eval(e, tab);
                    }
                    Dir::Const(name, e) => {
                        let v = eval(e, tab);
                        tab.insert(name.clone(), v);
                    }
                    Dir::Nothing => {}
                }
            }
        }
    }
    for l in pending.drain(..) {
        tab.insert(l.to_string(), icount);
    }
}

// ============================================================
// The machine
// ============================================================

enum Flow {
    Next,
    Jump(usize),
    Halt,
}

enum End {
    Halt,
    Fault(u32, usize),
    Limit,
}

struct Vm {
    r: [u32; 8],
    z: bool,
    n: bool,
    c: bool,
    v: bool,
    mem: Vec<u8>,
    handler: Option<u32>,
    inputs: Vec<i64>,
    inpos: usize,
    out: Vec<u8>,
    need_nl: bool,
    syms: Syms,
}

impl Vm {
    fn ev(&self, e: &Expr) -> u32 {
        eval(e, &self.syms) as u32
    }

    fn src(&self, s: &Src) -> u32 {
        match s {
            Src::R(i) => self.r[*i],
            Src::I(e) => self.ev(e),
        }
    }

    fn addr(&self, m: &Mem) -> u32 {
        let base = match m.base {
            Some(b) => self.r[b],
            None => 0,
        };
        base.wrapping_add(self.ev(&m.e))
    }

    fn fits(&self, a: u32, len: usize) -> bool {
        (a as u64) + (len as u64) <= self.mem.len() as u64
    }

    fn read_byte(&self, a: u32) -> Option<u8> {
        if !self.fits(a, 1) {
            return None;
        }
        Some(self.mem[a as usize])
    }

    fn read_word(&self, a: u32) -> Option<u32> {
        if !self.fits(a, 4) {
            return None;
        }
        let i = a as usize;
        let m = &self.mem;
        Some(u32::from_le_bytes([m[i], m[i + 1], m[i + 2], m[i + 3]]))
    }

    fn write_word(&mut self, a: u32, v: u32) -> Result<(), u32> {
        if !self.fits(a, 4) {
            return Err(3);
        }
        let i = a as usize;
        self.mem[i..i + 4].copy_from_slice(&v.to_le_bytes());
        Ok(())
    }

    fn push_word(&mut self, v: u32) -> Result<(), u32> {
        let sp = self.r[7].wrapping_sub(4);
        self.write_word(sp, v)?;
        self.r[7] = sp;
        Ok(())
    }

    fn set_zn(&mut self, v: u32) {
        self.z = v == 0;
        self.n = (v & 0x8000_0000) != 0;
    }

    // Add (sub = false) or subtract (sub = true) with carry/borrow in `cin`.
    // Sets Z N C V and returns the result.
    fn arith(&mut self, a: u32, b: u32, cin: u32, sub: bool) -> u32 {
        let res: u32;
        if sub {
            let borrow = (a as u64) < (b as u64) + (cin as u64);
            res = a.wrapping_sub(b).wrapping_sub(cin);
            let sv = (a as i32 as i64) - (b as i32 as i64) - (cin as i64);
            self.c = borrow;
            self.v = sv != (res as i32 as i64);
        } else {
            let wide = (a as u64) + (b as u64) + (cin as u64);
            res = wide as u32;
            let sv = (a as i32 as i64) + (b as i32 as i64) + (cin as i64);
            self.c = wide > 0xFFFF_FFFF;
            self.v = sv != (res as i32 as i64);
        }
        self.set_zn(res);
        res
    }

    // Shifts and rotates by amt mod 32. Sets Z N; C is the last bit out
    // (unchanged when the amount is 0).
    fn shift(&mut self, op: Alu, a: u32, amt: u32) -> u32 {
        let k = amt & 31;
        if k == 0 {
            self.set_zn(a);
            return a;
        }
        let (res, last) = match op {
            Alu::Shl => (a << k, (a >> (32 - k)) & 1),
            Alu::Shr => (a >> k, (a >> (k - 1)) & 1),
            Alu::Sar => (((a as i32) >> k) as u32, (a >> (k - 1)) & 1),
            _ => (a.rotate_right(k), (a >> (k - 1)) & 1),
        };
        self.set_zn(res);
        self.c = last != 0;
        res
    }

    fn alu(&mut self, op: Alu, d: usize, s: &Src) -> Result<(), u32> {
        let a = self.r[d];
        let b = self.src(s);
        match op {
            Alu::Mov => {
                self.set_zn(b);
                self.r[d] = b;
            }
            Alu::Add => {
                let r = self.arith(a, b, 0, false);
                self.r[d] = r;
            }
            Alu::Adc => {
                let cin = self.c as u32;
                let r = self.arith(a, b, cin, false);
                self.r[d] = r;
            }
            Alu::Sub => {
                let r = self.arith(a, b, 0, true);
                self.r[d] = r;
            }
            Alu::Sbc => {
                let cin = self.c as u32;
                let r = self.arith(a, b, cin, true);
                self.r[d] = r;
            }
            Alu::Cmp => {
                self.arith(a, b, 0, true);
            }
            Alu::Tst => {
                self.set_zn(a & b);
            }
            Alu::Mul => {
                let r = a.wrapping_mul(b);
                self.set_zn(r);
                self.r[d] = r;
            }
            Alu::Mulh => {
                let p = (a as i32 as i64) * (b as i32 as i64);
                let r = (p >> 32) as u32;
                self.set_zn(r);
                self.r[d] = r;
            }
            Alu::Div | Alu::Rem => {
                if b == 0 {
                    return Err(1);
                }
                if a == 0x8000_0000 && b == 0xFFFF_FFFF {
                    return Err(2);
                }
                let x = a as i32 as i64;
                let y = b as i32 as i64;
                let q: i64 = if op == Alu::Div { x / y } else { x % y };
                let r = q as u32;
                self.set_zn(r);
                self.r[d] = r;
            }
            Alu::Udiv | Alu::Urem => {
                if b == 0 {
                    return Err(1);
                }
                let r = if op == Alu::Udiv { a / b } else { a % b };
                self.set_zn(r);
                self.r[d] = r;
            }
            Alu::And => {
                let r = a & b;
                self.set_zn(r);
                self.r[d] = r;
            }
            Alu::Or => {
                let r = a | b;
                self.set_zn(r);
                self.r[d] = r;
            }
            Alu::Xor => {
                let r = a ^ b;
                self.set_zn(r);
                self.r[d] = r;
            }
            Alu::Shl | Alu::Shr | Alu::Sar | Alu::Ror => {
                let r = self.shift(op, a, b);
                self.r[d] = r;
            }
        }
        Ok(())
    }

    fn cond(&self, c: Cond) -> bool {
        match c {
            Cond::Always => true,
            Cond::Z => self.z,
            Cond::Nz => !self.z,
            Cond::C => self.c,
            Cond::Nc => !self.c,
            Cond::N => self.n,
            Cond::Nn => !self.n,
            Cond::V => self.v,
            Cond::Nv => !self.v,
            Cond::Lt => self.n != self.v,
            Cond::Ge => self.n == self.v,
            Cond::Gt => !self.z && self.n == self.v,
            Cond::Le => self.z || self.n != self.v,
            Cond::B => self.c,
            Cond::Ae => !self.c,
            Cond::A => !self.c && !self.z,
            Cond::Be => self.c || self.z,
        }
    }

    // Executes one instruction at index pc. Ok gives the control flow;
    // Err gives the fault number. Faulting instructions change nothing.
    fn exec(&mut self, ins: &Ins, pc: usize, n: usize) -> Result<Flow, u32> {
        match ins {
            Ins::Alu(op, d, s) => {
                self.alu(*op, *d, s)?;
                Ok(Flow::Next)
            }
            Ins::Not(d) => {
                let r = !self.r[*d];
                self.set_zn(r);
                self.r[*d] = r;
                Ok(Flow::Next)
            }
            Ins::Neg(d) => {
                let a = self.r[*d];
                let r = 0u32.wrapping_sub(a);
                self.c = a != 0;
                self.v = a == 0x8000_0000;
                self.set_zn(r);
                self.r[*d] = r;
                Ok(Flow::Next)
            }
            Ins::Ld(k, d, m) => {
                let a = self.addr(m);
                let v = match k {
                    Lk::Word => self.read_word(a),
                    Lk::Byte => self.read_byte(a).map(|x| x as u32),
                    Lk::ByteS => self.read_byte(a).map(|x| x as i8 as i32 as u32),
                };
                let v = v.ok_or(3u32)?;
                self.r[*d] = v;
                Ok(Flow::Next)
            }
            Ins::St(byte, s, m) => {
                let a = self.addr(m);
                let v = self.r[*s];
                if *byte {
                    if !self.fits(a, 1) {
                        return Err(3);
                    }
                    self.mem[a as usize] = v as u8;
                } else {
                    self.write_word(a, v)?;
                }
                Ok(Flow::Next)
            }
            Ins::Lea(d, m) => {
                let a = self.addr(m);
                self.r[*d] = a;
                Ok(Flow::Next)
            }
            Ins::Push(s) => {
                let v = self.src(s);
                self.push_word(v)?;
                Ok(Flow::Next)
            }
            Ins::Pop(d) => {
                let sp = self.r[7];
                let v = self.read_word(sp).ok_or(3u32)?;
                self.r[7] = sp.wrapping_add(4);
                self.r[*d] = v;
                Ok(Flow::Next)
            }
            Ins::Jcc(c, e) => {
                if self.cond(*c) {
                    let t = self.ev(e) as usize;
                    if t < n {
                        Ok(Flow::Jump(t))
                    } else {
                        Err(4)
                    }
                } else {
                    Ok(Flow::Next)
                }
            }
            Ins::Call(e) => {
                let t = self.ev(e) as usize;
                if t >= n {
                    return Err(4);
                }
                self.push_word((pc + 1) as u32)?;
                Ok(Flow::Jump(t))
            }
            Ins::Callr(d) => {
                let t = self.r[*d] as usize;
                if t >= n {
                    return Err(4);
                }
                self.push_word((pc + 1) as u32)?;
                Ok(Flow::Jump(t))
            }
            Ins::Jmpr(d) => {
                let t = self.r[*d] as usize;
                if t < n {
                    Ok(Flow::Jump(t))
                } else {
                    Err(4)
                }
            }
            Ins::Ret => {
                let sp = self.r[7];
                let v = self.read_word(sp).ok_or(3u32)?;
                let t = v as usize;
                if t >= n {
                    return Err(4);
                }
                self.r[7] = sp.wrapping_add(4);
                Ok(Flow::Jump(t))
            }
            Ins::Trap(e) => {
                let v = self.ev(e);
                self.handler = if v == 0xFFFF_FFFF { None } else { Some(v) };
                Ok(Flow::Next)
            }
            Ins::Out(k, d) => {
                let v = self.r[*d];
                let text = match k {
                    NumK::Signed => format!("{}\n", v as i32),
                    NumK::Unsigned => format!("{}\n", v),
                    NumK::Hex => format!("{:08x}\n", v),
                };
                self.out.extend_from_slice(text.as_bytes());
                self.need_nl = false;
                Ok(Flow::Next)
            }
            Ins::Outc(d) => {
                let cp = self.r[*d];
                if cp > 0x10FFFF || (0xD800..=0xDFFF).contains(&cp) {
                    return Err(5);
                }
                let ch = char::from_u32(cp).ok_or(5u32)?;
                let mut buf = [0u8; 4];
                self.out.extend_from_slice(ch.encode_utf8(&mut buf).as_bytes());
                self.need_nl = ch != '\n';
                Ok(Flow::Next)
            }
            Ins::In(d) => {
                if self.inpos < self.inputs.len() {
                    self.r[*d] = self.inputs[self.inpos] as u32;
                    self.inpos += 1;
                    self.c = false;
                } else {
                    self.r[*d] = 0;
                    self.c = true;
                }
                Ok(Flow::Next)
            }
            Ins::Nop => Ok(Flow::Next),
            Ins::Halt => Ok(Flow::Halt),
        }
    }

    // Fault delivery. Ok(new pc) if a handler takes it, Err((number, instruction))
    // if the program stops.
    fn deliver(&mut self, f: u32, at: usize, n: usize) -> Result<usize, (u32, usize)> {
        match self.handler.take() {
            None => Err((f, at)),
            Some(h) => {
                if (h as usize) < n {
                    self.r[0] = f;
                    self.r[1] = at as u32;
                    Ok(h as usize)
                } else {
                    Err((4, at))
                }
            }
        }
    }

    fn run(&mut self, code: &[Ins]) -> End {
        let n = code.len();
        let mut pc: usize = 0;
        let mut steps: u64 = 0;
        let mut last: usize = 0;
        loop {
            if steps >= STEP_LIMIT {
                return End::Limit;
            }
            if pc >= n {
                // Running past the last instruction is fault 4 at the last executed one.
                match self.deliver(4, last, n) {
                    Ok(np) => pc = np,
                    Err((f, a)) => return End::Fault(f, a),
                }
                continue;
            }
            steps += 1;
            last = pc;
            match self.exec(&code[pc], pc, n) {
                Ok(Flow::Next) => pc += 1,
                Ok(Flow::Jump(t)) => pc = t,
                Ok(Flow::Halt) => return End::Halt,
                Err(f) => match self.deliver(f, pc, n) {
                    Ok(np) => pc = np,
                    Err((f2, a2)) => return End::Fault(f2, a2),
                },
            }
        }
    }

    fn finish(&self, end: &End) -> Vec<u8> {
        let mut o: Vec<u8> = self.out.clone();
        if self.need_nl {
            o.push(b'\n');
        }
        let status = match end {
            End::Halt => "HALT".to_string(),
            End::Fault(f, at) => format!("FAULT {} at {}", f, at),
            End::Limit => "LIMIT".to_string(),
        };
        let regs: Vec<String> = (0..8)
            .map(|i| format!("r{}={}", i, self.r[i] as i32))
            .collect();
        let flag = |b: bool, ch: char| -> char {
            if b { ch } else { '-' }
        };
        let flags = format!(
            "flags={}{}{}{}",
            flag(self.z, 'Z'),
            flag(self.n, 'N'),
            flag(self.c, 'C'),
            flag(self.v, 'V')
        );
        let text = format!("{}\n{}\n{}\n", status, regs.join(" "), flags);
        o.extend_from_slice(text.as_bytes());
        o
    }
}

// ============================================================
// main
// ============================================================

fn main() {
    let mut raw: Vec<u8> = Vec::new();
    let _ = io::stdin().read_to_end(&mut raw);
    let text = String::from_utf8_lossy(&raw).into_owned();

    let mut inputs: Vec<i64> = Vec::new();
    let lines = parse_program(&text, &mut inputs);

    // Symbol values: repeat the layout pass until the table is stable, so that
    // names used before their definition (constants depending on later labels)
    // get their final values.
    let mut syms: Syms = HashMap::new();
    let mut mem: Vec<u8> = Vec::new();
    for _ in 0..100 {
        let mut tab = syms.clone();
        let mut m = vec![0u8; MEM_SIZE];
        walk(&lines, &mut tab, &mut m);
        let stable = tab == syms;
        syms = tab;
        mem = m;
        if stable {
            break;
        }
    }

    let code: Vec<Ins> = lines
        .iter()
        .filter_map(|l| match &l.kind {
            Kind::Ins(i) => Some(i.clone()),
            _ => None,
        })
        .collect();

    let mut r = [0u32; 8];
    r[7] = MEM_SIZE as u32;
    let mut vm = Vm {
        r,
        z: false,
        n: false,
        c: false,
        v: false,
        mem,
        handler: None,
        inputs,
        inpos: 0,
        out: Vec::new(),
        need_nl: false,
        syms,
    };
    let end = vm.run(&code);
    let bytes = vm.finish(&end);

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    let _ = lock.write_all(&bytes);
    let _ = lock.flush();
}
