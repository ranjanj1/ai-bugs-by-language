use std::collections::HashMap;
use std::io::{self, Read, Write};

const MEM_SIZE: usize = 4096;
const STEP_LIMIT: u64 = 200_000;

type Syms = HashMap<String, i64>;

// ============================================================
// Lexing
// ============================================================

#[derive(Clone, Debug, PartialEq)]
enum Tok {
    Id(String),
    Num(i64),
    Sym(u8),
    Shl,
    Shr,
}

fn tokenize(b: &[u8]) -> Result<Vec<Tok>, String> {
    let n = b.len();
    let mut v = Vec::new();
    let mut i = 0;
    while i < n {
        let c = b[i];
        if matches!(c, b' ' | b'\t' | b'\r') {
            i += 1;
        } else if c.is_ascii_alphabetic()
            || c == b'_'
            || (c == b'.' && i + 1 < n && (b[i + 1].is_ascii_alphabetic() || b[i + 1] == b'_'))
        {
            let st = i;
            i += 1;
            while i < n && (b[i].is_ascii_alphanumeric() || b[i] == b'_') {
                i += 1;
            }
            v.push(Tok::Id(String::from_utf8_lossy(&b[st..i]).into_owned()));
        } else if c.is_ascii_digit() {
            let mut val: u64 = 0;
            if c == b'0' && i + 1 < n && (b[i + 1] == b'x' || b[i + 1] == b'X') {
                i += 2;
                let st = i;
                while i < n && b[i].is_ascii_hexdigit() {
                    let d = (b[i] as char).to_digit(16).unwrap() as u64;
                    val = val.wrapping_mul(16).wrapping_add(d);
                    i += 1;
                }
                if i == st {
                    return Err("bad hex number".into());
                }
            } else {
                while i < n && b[i].is_ascii_digit() {
                    val = val.wrapping_mul(10).wrapping_add((b[i] - b'0') as u64);
                    i += 1;
                }
            }
            v.push(Tok::Num(val as i64));
        } else if c == b'\'' {
            i += 1;
            if i >= n {
                return Err("bad character literal".into());
            }
            let ch = if b[i] == b'\\' {
                if i + 1 >= n {
                    return Err("bad character literal".into());
                }
                let e = b[i + 1];
                i += 2;
                match e {
                    b'n' => 10,
                    b't' => 9,
                    b'r' => 13,
                    b'0' => 0,
                    x => x,
                }
            } else {
                i += 1;
                b[i - 1]
            };
            if i >= n || b[i] != b'\'' {
                return Err("bad character literal".into());
            }
            i += 1;
            v.push(Tok::Num(ch as i64));
        } else if c == b'<' && i + 1 < n && b[i + 1] == b'<' {
            v.push(Tok::Shl);
            i += 2;
        } else if c == b'>' && i + 1 < n && b[i + 1] == b'>' {
            v.push(Tok::Shr);
            i += 2;
        } else if b"[],+-*/%&^|~()#".contains(&c) {
            v.push(Tok::Sym(c));
            i += 1;
        } else {
            return Err(format!("unexpected character '{}'", c as char));
        }
    }
    Ok(v)
}

// ============================================================
// Expressions
// ============================================================

#[derive(Debug)]
enum UnOp {
    Neg,
    Not,
}

#[derive(Clone, Copy, Debug)]
enum BinOp {
    Or,
    Xor,
    And,
    Shl,
    Shr,
    Add,
    Sub,
    Mul,
    Div,
    Rem,
}

#[derive(Debug)]
enum Expr {
    Num(i64),
    Name(String),
    Un(UnOp, Box<Expr>),
    Bin(BinOp, Box<Expr>, Box<Expr>),
}

struct Parser<'a> {
    t: &'a [Tok],
    p: usize,
}

impl<'a> Parser<'a> {
    fn peek_sym(&self) -> Option<u8> {
        match self.t.get(self.p) {
            Some(Tok::Sym(c)) => Some(*c),
            _ => None,
        }
    }

    fn expr(&mut self) -> Result<Expr, String> {
        self.level(0)
    }

    // Levels (loosest to tightest): | ^ & (<< >>) (+ -) (* / %) unary
    fn level(&mut self, lv: u8) -> Result<Expr, String> {
        if lv == 6 {
            return self.unary();
        }
        let mut lhs = self.level(lv + 1)?;
        loop {
            let op = match (lv, self.t.get(self.p)) {
                (0, Some(Tok::Sym(b'|'))) => BinOp::Or,
                (1, Some(Tok::Sym(b'^'))) => BinOp::Xor,
                (2, Some(Tok::Sym(b'&'))) => BinOp::And,
                (3, Some(Tok::Shl)) => BinOp::Shl,
                (3, Some(Tok::Shr)) => BinOp::Shr,
                (4, Some(Tok::Sym(b'+'))) => BinOp::Add,
                (4, Some(Tok::Sym(b'-'))) => BinOp::Sub,
                (5, Some(Tok::Sym(b'*'))) => BinOp::Mul,
                (5, Some(Tok::Sym(b'/'))) => BinOp::Div,
                (5, Some(Tok::Sym(b'%'))) => BinOp::Rem,
                _ => break,
            };
            self.p += 1;
            let rhs = self.level(lv + 1)?;
            lhs = Expr::Bin(op, Box::new(lhs), Box::new(rhs));
        }
        Ok(lhs)
    }

    fn unary(&mut self) -> Result<Expr, String> {
        match self.peek_sym() {
            Some(b'-') => {
                self.p += 1;
                Ok(Expr::Un(UnOp::Neg, Box::new(self.unary()?)))
            }
            Some(b'~') => {
                self.p += 1;
                Ok(Expr::Un(UnOp::Not, Box::new(self.unary()?)))
            }
            Some(b'+') => {
                self.p += 1;
                self.unary()
            }
            Some(b'(') => {
                self.p += 1;
                let e = self.expr()?;
                if self.peek_sym() != Some(b')') {
                    return Err("missing ')'".into());
                }
                self.p += 1;
                Ok(e)
            }
            _ => match self.t.get(self.p) {
                Some(Tok::Num(v)) => {
                    self.p += 1;
                    Ok(Expr::Num(*v))
                }
                Some(Tok::Id(s)) => {
                    self.p += 1;
                    Ok(Expr::Name(s.clone()))
                }
                _ => Err("expected operand".into()),
            },
        }
    }
}

fn parse_full(t: &[Tok]) -> Result<Expr, String> {
    if t.is_empty() {
        return Err("empty expression".into());
    }
    let mut p = Parser { t, p: 0 };
    let e = p.expr()?;
    if p.p != t.len() {
        return Err("unexpected token in expression".into());
    }
    Ok(e)
}

// Names are looked up in the given tables, in order; unknown names are 0.
fn eval(e: &Expr, syms: &[&Syms]) -> i64 {
    match e {
        Expr::Num(v) => *v,
        Expr::Name(n) => {
            for m in syms {
                if let Some(v) = m.get(n.as_str()) {
                    return *v;
                }
            }
            0
        }
        Expr::Un(UnOp::Neg, x) => eval(x, syms).wrapping_neg(),
        Expr::Un(UnOp::Not, x) => !eval(x, syms),
        Expr::Bin(op, a, b) => {
            let x = eval(a, syms);
            let y = eval(b, syms);
            match op {
                BinOp::Or => x | y,
                BinOp::Xor => x ^ y,
                BinOp::And => x & y,
                BinOp::Shl => x.wrapping_shl((y & 63) as u32),
                BinOp::Shr => x.wrapping_shr((y & 63) as u32),
                BinOp::Add => x.wrapping_add(y),
                BinOp::Sub => x.wrapping_sub(y),
                BinOp::Mul => x.wrapping_mul(y),
                BinOp::Div => {
                    if y == 0 {
                        0
                    } else {
                        x.wrapping_div(y)
                    }
                }
                BinOp::Rem => {
                    if y == 0 {
                        0
                    } else {
                        x.wrapping_rem(y)
                    }
                }
            }
        }
    }
}

// ============================================================
// Program representation (assembler side)
// ============================================================

#[derive(Clone, Copy, Debug, PartialEq)]
enum Op {
    Mov, Add, Sub, Adc, Sbc, Mul, Mulh, Div, Rem, Udiv, Urem,
    And, Or, Xor, Not, Neg, Shl, Shr, Sar, Ror, Cmp, Tst,
    Ld, Ldb, Ldbs, St, Stb, Lea, Push, Pop,
    Jmp, Jz, Jnz, Jc, Jnc, Jn, Jnn, Jv, Jnv,
    Jlt, Jge, Jgt, Jle, Jb, Jae, Ja, Jbe,
    Call, Ret, Callr, Jmpr, Trap, Out, Outu, Outx, Outc, In, Nop, Halt,
}

fn op_of(name: &str) -> Option<Op> {
    Some(match name {
        "mov" => Op::Mov,
        "add" => Op::Add,
        "sub" => Op::Sub,
        "adc" => Op::Adc,
        "sbc" => Op::Sbc,
        "mul" => Op::Mul,
        "mulh" => Op::Mulh,
        "div" => Op::Div,
        "rem" => Op::Rem,
        "udiv" => Op::Udiv,
        "urem" => Op::Urem,
        "and" => Op::And,
        "or" => Op::Or,
        "xor" => Op::Xor,
        "not" => Op::Not,
        "neg" => Op::Neg,
        "shl" => Op::Shl,
        "shr" => Op::Shr,
        "sar" => Op::Sar,
        "ror" => Op::Ror,
        "cmp" => Op::Cmp,
        "tst" => Op::Tst,
        "ld" => Op::Ld,
        "ldb" => Op::Ldb,
        "ldbs" => Op::Ldbs,
        "st" => Op::St,
        "stb" => Op::Stb,
        "lea" => Op::Lea,
        "push" => Op::Push,
        "pop" => Op::Pop,
        "jmp" => Op::Jmp,
        "jz" => Op::Jz,
        "jnz" => Op::Jnz,
        "jc" => Op::Jc,
        "jnc" => Op::Jnc,
        "jn" => Op::Jn,
        "jnn" => Op::Jnn,
        "jv" => Op::Jv,
        "jnv" => Op::Jnv,
        "jlt" => Op::Jlt,
        "jge" => Op::Jge,
        "jgt" => Op::Jgt,
        "jle" => Op::Jle,
        "jb" => Op::Jb,
        "jae" => Op::Jae,
        "ja" => Op::Ja,
        "jbe" => Op::Jbe,
        "call" => Op::Call,
        "ret" => Op::Ret,
        "callr" => Op::Callr,
        "jmpr" => Op::Jmpr,
        "trap" => Op::Trap,
        "out" => Op::Out,
        "outu" => Op::Outu,
        "outx" => Op::Outx,
        "outc" => Op::Outc,
        "in" => Op::In,
        "nop" => Op::Nop,
        "halt" => Op::Halt,
        _ => return None,
    })
}

#[derive(Debug)]
enum Opnd {
    Reg(usize),
    Imm(Expr),
    Mem(Option<usize>, Expr),
    Ex(Expr),
}

enum Item {
    Empty,
    Word(Vec<Expr>),
    Byte(Vec<Expr>),
    Text(Vec<u8>),
    Space(Expr),
    Org(Expr),
    Const(String, Expr),
    Input(Vec<i64>),
    Instr(Op, Vec<Opnd>),
}

struct Line {
    labels: Vec<String>,
    item: Item,
}

fn reg_num(name: &str) -> Option<usize> {
    let l = name.to_ascii_lowercase();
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

fn split_commas(t: &[Tok]) -> Vec<&[Tok]> {
    let mut out = Vec::new();
    let mut st = 0;
    for (i, tok) in t.iter().enumerate() {
        if *tok == Tok::Sym(b',') {
            out.push(&t[st..i]);
            st = i + 1;
        }
    }
    out.push(&t[st..]);
    out
}

fn parse_operand(t: &[Tok]) -> Result<Opnd, String> {
    match t.first() {
        None => Err("missing operand".into()),
        Some(Tok::Sym(b'#')) => Ok(Opnd::Imm(parse_full(&t[1..])?)),
        Some(Tok::Sym(b'[')) => {
            if t.len() < 2 || t.last() != Some(&Tok::Sym(b']')) {
                return Err("bad memory operand".into());
            }
            let inner = &t[1..t.len() - 1];
            if let Some(Tok::Id(name)) = inner.first() {
                if let Some(r) = reg_num(name) {
                    let rest = &inner[1..];
                    if rest.is_empty() {
                        return Ok(Opnd::Mem(Some(r), Expr::Num(0)));
                    }
                    return match rest[0] {
                        // [r + e]: address = r + e
                        Tok::Sym(b'+') => Ok(Opnd::Mem(Some(r), parse_full(&rest[1..])?)),
                        // [r - e]: address = r + (signed expression starting at '-')
                        Tok::Sym(b'-') => Ok(Opnd::Mem(Some(r), parse_full(rest)?)),
                        _ => Err("bad memory operand".into()),
                    };
                }
            }
            Ok(Opnd::Mem(None, parse_full(inner)?))
        }
        Some(Tok::Id(name)) if t.len() == 1 && reg_num(name).is_some() => {
            Ok(Opnd::Reg(reg_num(name).unwrap()))
        }
        Some(_) => Ok(Opnd::Ex(parse_full(t)?)),
    }
}

fn directive(name: &str, a: &[Tok]) -> Result<Item, String> {
    Ok(match name {
        ".word" => Item::Word(
            split_commas(a)
                .into_iter()
                .map(parse_full)
                .collect::<Result<Vec<Expr>, String>>()?,
        ),
        ".byte" => Item::Byte(
            split_commas(a)
                .into_iter()
                .map(parse_full)
                .collect::<Result<Vec<Expr>, String>>()?,
        ),
        ".space" => Item::Space(parse_full(a)?),
        ".org" => Item::Org(parse_full(a)?),
        ".const" => {
            let cname = match a.first() {
                Some(Tok::Id(n)) => n.clone(),
                _ => return Err("bad .const".into()),
            };
            let mut rest = &a[1..];
            if rest.first() == Some(&Tok::Sym(b',')) {
                rest = &rest[1..];
            }
            Item::Const(cname, parse_full(rest)?)
        }
        ".input" => {
            let mut vals = Vec::new();
            for g in split_commas(a) {
                vals.push(eval(&parse_full(g)?, &[]));
            }
            Item::Input(vals)
        }
        _ => return Err(format!("unknown directive {}", name)),
    })
}

fn instruction(name: &str, a: &[Tok]) -> Result<Item, String> {
    let op = op_of(name).ok_or_else(|| format!("unknown instruction {}", name))?;
    let mut ops = Vec::new();
    if !a.is_empty() {
        for g in split_commas(a) {
            ops.push(parse_operand(g)?);
        }
    }
    Ok(Item::Instr(op, ops))
}

fn trim(s: &[u8]) -> &[u8] {
    let mut a = 0;
    let mut b = s.len();
    while a < b && matches!(s[a], b' ' | b'\t' | b'\r') {
        a += 1;
    }
    while b > a && matches!(s[b - 1], b' ' | b'\t' | b'\r') {
        b -= 1;
    }
    &s[a..b]
}

fn starts_word_ci(s: &[u8], w: &[u8]) -> bool {
    s.len() >= w.len()
        && s[..w.len()].eq_ignore_ascii_case(w)
        && (s.len() == w.len() || !(s[w.len()].is_ascii_alphanumeric() || s[w.len()] == b'_'))
}

// Parses the string literals of a `.text` directive; `s` starts after ".text".
fn parse_text(s: &[u8]) -> Result<Item, String> {
    let mut out = Vec::new();
    let mut p = 0;
    loop {
        while p < s.len() && matches!(s[p], b' ' | b'\t' | b'\r') {
            p += 1;
        }
        if p >= s.len() || s[p] != b'"' {
            return Err("expected string literal".into());
        }
        p += 1;
        loop {
            if p >= s.len() {
                return Err("unterminated string".into());
            }
            match s[p] {
                b'"' => {
                    p += 1;
                    break;
                }
                b'\\' if p + 1 < s.len() => {
                    match s[p + 1] {
                        b'n' => out.push(b'\n'),
                        b'"' => out.push(b'"'),
                        b'\\' => out.push(b'\\'),
                        o => {
                            out.push(b'\\');
                            out.push(o);
                        }
                    }
                    p += 2;
                }
                c => {
                    out.push(c);
                    p += 1;
                }
            }
        }
        while p < s.len() && matches!(s[p], b' ' | b'\t' | b'\r') {
            p += 1;
        }
        if p < s.len() && s[p] == b',' {
            p += 1;
            continue;
        }
        break;
    }
    Ok(Item::Text(out))
}

fn parse_line(raw: &[u8]) -> Result<Line, String> {
    let mut s = trim(raw);
    let mut labels = Vec::new();
    // labels: name ':' (several allowed)
    loop {
        if s.is_empty() || !(s[0].is_ascii_alphabetic() || s[0] == b'_') {
            break;
        }
        let mut j = 1;
        while j < s.len() && (s[j].is_ascii_alphanumeric() || s[j] == b'_') {
            j += 1;
        }
        let mut k = j;
        while k < s.len() && (s[k] == b' ' || s[k] == b'\t') {
            k += 1;
        }
        if k < s.len() && s[k] == b':' {
            labels.push(String::from_utf8_lossy(&s[..j]).into_owned());
            s = trim(&s[k + 1..]);
        } else {
            break;
        }
    }
    if s.is_empty() || s[0] == b';' {
        return Ok(Line { labels, item: Item::Empty });
    }
    if starts_word_ci(s, b".text") {
        let item = parse_text(&s[5..])?;
        return Ok(Line { labels, item });
    }
    let body = match s.iter().position(|&c| c == b';') {
        Some(p) => &s[..p],
        None => s,
    };
    let toks = tokenize(body)?;
    let item = match toks.first() {
        None => Item::Empty,
        Some(Tok::Id(name)) => {
            let lname = name.to_ascii_lowercase();
            if lname.starts_with('.') {
                directive(&lname, &toks[1..])?
            } else {
                instruction(&lname, &toks[1..])?
            }
        }
        Some(_) => return Err("expected a name".into()),
    };
    Ok(Line { labels, item })
}

// ============================================================
// Layout: labels, constants, memory image
// ============================================================

// One sequential pass. Names defined on earlier lines of this pass are used
// directly; anything else comes from `old` (the previous pass).
fn layout(lines: &[Line], old: &Syms) -> Syms {
    let mut new = Syms::new();
    let mut addr: i64 = 0;
    let mut icount: i64 = 0;
    let mut pend: Vec<&str> = Vec::new();
    for line in lines {
        pend.extend(line.labels.iter().map(|s| s.as_str()));
        match &line.item {
            Item::Empty => {}
            Item::Instr(..) => {
                for l in pend.drain(..) {
                    new.insert(l.to_string(), icount);
                }
                icount += 1;
            }
            other => {
                for l in pend.drain(..) {
                    new.insert(l.to_string(), addr);
                }
                match other {
                    Item::Const(name, e) => {
                        let v = eval(e, &[&new, old]);
                        new.insert(name.clone(), v);
                    }
                    Item::Org(e) => addr = eval(e, &[&new, old]),
                    Item::Space(e) => addr = addr.saturating_add(eval(e, &[&new, old]).max(0)),
                    Item::Word(v) => addr = addr.saturating_add(4 * v.len() as i64),
                    Item::Byte(v) => addr = addr.saturating_add(v.len() as i64),
                    Item::Text(b) => addr = addr.saturating_add(b.len() as i64),
                    _ => {}
                }
            }
        }
    }
    for l in pend.drain(..) {
        new.insert(l.to_string(), icount);
    }
    new
}

fn solve(lines: &[Line]) -> Syms {
    let mut syms = Syms::new();
    for _ in 0..(lines.len() + 5) {
        let nw = layout(lines, &syms);
        if nw == syms {
            break;
        }
        syms = nw;
    }
    syms
}

fn build_mem(lines: &[Line], syms: &Syms) -> Vec<u8> {
    fn put(mem: &mut [u8], a: i64, v: u8) {
        if a >= 0 && (a as usize) < mem.len() {
            mem[a as usize] = v;
        }
    }
    let mut mem = vec![0u8; MEM_SIZE];
    let mut addr: i64 = 0;
    for line in lines {
        match &line.item {
            Item::Word(vs) => {
                for v in vs {
                    let w = eval(v, &[syms]) as u32;
                    for k in 0..4u32 {
                        put(&mut mem, addr + k as i64, (w >> (8 * k)) as u8);
                    }
                    addr += 4;
                }
            }
            Item::Byte(vs) => {
                for v in vs {
                    put(&mut mem, addr, eval(v, &[syms]) as u8);
                    addr += 1;
                }
            }
            Item::Text(b) => {
                for &x in b {
                    put(&mut mem, addr, x);
                    addr += 1;
                }
            }
            Item::Space(e) => {
                let n = eval(e, &[syms]).max(0);
                let lo = addr.max(0);
                let hi = addr.saturating_add(n).min(MEM_SIZE as i64);
                for a in lo..hi {
                    mem[a as usize] = 0;
                }
                addr = addr.saturating_add(n);
            }
            Item::Org(e) => addr = eval(e, &[syms]),
            _ => {}
        }
    }
    mem
}

#[derive(Clone, Copy)]
enum Src {
    R(usize),
    I(u32),
}

#[derive(Clone, Copy)]
struct Ins {
    op: Op,
    d: usize,
    s: Src,
    base: Option<usize>,
    disp: u32,
    t: u32,
}

fn build(op: Op, ops: &[Opnd], syms: &Syms) -> Ins {
    let low = |e: &Expr| eval(e, &[syms]) as u32;
    let reg = |o: Option<&Opnd>| match o {
        Some(Opnd::Reg(r)) => *r,
        _ => 0,
    };
    let src = |o: Option<&Opnd>| match o {
        Some(Opnd::Reg(r)) => Src::R(*r),
        Some(Opnd::Imm(e)) | Some(Opnd::Ex(e)) => Src::I(low(e)),
        _ => Src::I(0),
    };
    let tgt = |o: Option<&Opnd>| match o {
        Some(Opnd::Imm(e)) | Some(Opnd::Ex(e)) => low(e),
        _ => 0,
    };
    let op0 = ops.first();
    let op1 = ops.get(1);
    let mut ins = Ins { op, d: 0, s: Src::I(0), base: None, disp: 0, t: 0 };
    match op {
        Op::Push | Op::Out | Op::Outu | Op::Outx | Op::Outc => ins.s = src(op0),
        Op::Jmp | Op::Jz | Op::Jnz | Op::Jc | Op::Jnc | Op::Jn | Op::Jnn | Op::Jv | Op::Jnv
        | Op::Jlt | Op::Jge | Op::Jgt | Op::Jle | Op::Jb | Op::Jae | Op::Ja | Op::Jbe
        | Op::Call | Op::Trap => ins.t = tgt(op0),
        Op::Pop | Op::Not | Op::Neg | Op::In | Op::Callr | Op::Jmpr => ins.d = reg(op0),
        Op::Ret | Op::Nop | Op::Halt => {}
        _ => {
            ins.d = reg(op0);
            match op1 {
                Some(Opnd::Mem(b, e)) => {
                    ins.base = *b;
                    ins.disp = low(e);
                }
                _ => ins.s = src(op1),
            }
        }
    }
    ins
}

// ============================================================
// Virtual machine
// ============================================================

enum Flow {
    Next,
    Jump(u32),
    Halt,
}

enum Stop {
    Halt,
    Limit,
    Fault(u32, u32),
}

struct Vm {
    r: [u32; 8],
    z: bool,
    n: bool,
    c: bool,
    v: bool,
    mem: Vec<u8>,
    input: Vec<u32>,
    ipos: usize,
    out: Vec<u8>,
    handler: Option<u32>,
}

// Target must be an instruction number.
fn check(t: u32, n: u32) -> Result<(), u32> {
    if (t as u64) < (n as u64) { Ok(()) } else { Err(4) }
}

impl Vm {
    fn new(mem: Vec<u8>, input: Vec<u32>) -> Vm {
        let mut r = [0u32; 8];
        r[7] = MEM_SIZE as u32;
        Vm {
            r,
            z: false,
            n: false,
            c: false,
            v: false,
            mem,
            input,
            ipos: 0,
            out: Vec::new(),
            handler: None,
        }
    }

    fn zn(&mut self, v: u32) {
        self.z = v == 0;
        self.n = v & 0x8000_0000 != 0;
    }

    fn add(&mut self, a: u32, b: u32, cin: u32) -> u32 {
        let wide = a as u64 + b as u64 + cin as u64;
        let r = wide as u32;
        self.c = wide > 0xFFFF_FFFF;
        let exact = (a as i32) as i64 + (b as i32) as i64 + cin as i64;
        self.v = exact < i32::MIN as i64 || exact > i32::MAX as i64;
        self.zn(r);
        r
    }

    fn sub(&mut self, a: u32, b: u32, bin: u32) -> u32 {
        let r = a.wrapping_sub(b).wrapping_sub(bin);
        self.c = (a as u64) < ((b as u64) + (bin as u64));
        let exact = (a as i32) as i64 - (b as i32) as i64 - bin as i64;
        self.v = exact < i32::MIN as i64 || exact > i32::MAX as i64;
        self.zn(r);
        r
    }

    fn sv(&self, s: Src) -> u32 {
        match s {
            Src::R(r) => self.r[r],
            Src::I(v) => v,
        }
    }

    fn ea(&self, ins: &Ins) -> u32 {
        let base = match ins.base {
            Some(r) => self.r[r],
            None => 0,
        };
        base.wrapping_add(ins.disp)
    }

    fn ld_w(&self, a: u32) -> Result<u32, u32> {
        let a = a as usize;
        if a + 4 > MEM_SIZE {
            return Err(3);
        }
        let m = &self.mem;
        Ok(u32::from_le_bytes([m[a], m[a + 1], m[a + 2], m[a + 3]]))
    }

    fn ld_b(&self, a: u32) -> Result<u8, u32> {
        let a = a as usize;
        if a >= MEM_SIZE {
            return Err(3);
        }
        Ok(self.mem[a])
    }

    fn st_w(&mut self, a: u32, v: u32) -> Result<(), u32> {
        let a = a as usize;
        if a + 4 > MEM_SIZE {
            return Err(3);
        }
        self.mem[a..a + 4].copy_from_slice(&v.to_le_bytes());
        Ok(())
    }

    fn st_b(&mut self, a: u32, v: u8) -> Result<(), u32> {
        let a = a as usize;
        if a >= MEM_SIZE {
            return Err(3);
        }
        self.mem[a] = v;
        Ok(())
    }

    fn push_ret(&mut self, ret: u32) -> Result<(), u32> {
        let nsp = self.r[7].wrapping_sub(4);
        self.st_w(nsp, ret)?;
        self.r[7] = nsp;
        Ok(())
    }

    fn cond(&self, op: Op) -> bool {
        let (z, n, c, v) = (self.z, self.n, self.c, self.v);
        match op {
            Op::Jmp => true,
            Op::Jz => z,
            Op::Jnz => !z,
            Op::Jc => c,
            Op::Jnc => !c,
            Op::Jn => n,
            Op::Jnn => !n,
            Op::Jv => v,
            Op::Jnv => !v,
            Op::Jlt => n != v,
            Op::Jge => n == v,
            Op::Jgt => !z && n == v,
            Op::Jle => z || n != v,
            Op::Jb => c,
            Op::Jae => !c,
            Op::Ja => !c && !z,
            Op::Jbe => c || z,
            _ => false,
        }
    }

    fn exec(&mut self, ins: &Ins, i: u32, n: u32) -> Result<Flow, u32> {
        let d = ins.d;
        let s = ins.s;
        match ins.op {
            Op::Nop => {}
            Op::Halt => return Ok(Flow::Halt),
            Op::Mov => {
                let v = self.sv(s);
                self.r[d] = v;
                self.zn(v);
            }
            Op::Add | Op::Adc => {
                let a = self.r[d];
                let b = self.sv(s);
                let cin = if ins.op == Op::Adc { self.c as u32 } else { 0 };
                let v = self.add(a, b, cin);
                self.r[d] = v;
            }
            Op::Sub | Op::Sbc | Op::Cmp => {
                let a = self.r[d];
                let b = self.sv(s);
                let bin = if ins.op == Op::Sbc { self.c as u32 } else { 0 };
                let v = self.sub(a, b, bin);
                if ins.op != Op::Cmp {
                    self.r[d] = v;
                }
            }
            Op::Neg => {
                let a = self.r[d];
                let v = self.sub(0, a, 0);
                self.r[d] = v;
            }
            Op::Tst => {
                let v = self.r[d] & self.sv(s);
                self.zn(v);
            }
            Op::And | Op::Or | Op::Xor => {
                let a = self.r[d];
                let b = self.sv(s);
                let v = match ins.op {
                    Op::And => a & b,
                    Op::Or => a | b,
                    _ => a ^ b,
                };
                self.r[d] = v;
                self.zn(v);
            }
            Op::Not => {
                let v = !self.r[d];
                self.r[d] = v;
                self.zn(v);
            }
            Op::Mul => {
                let a = self.r[d];
                let b = self.sv(s);
                let v = a.wrapping_mul(b);
                self.r[d] = v;
                self.zn(v);
            }
            Op::Mulh => {
                let a = self.r[d] as i32 as i64;
                let b = self.sv(s) as i32 as i64;
                let v = ((a * b) >> 32) as u32;
                self.r[d] = v;
                self.zn(v);
            }
            Op::Div | Op::Rem => {
                let a = self.r[d] as i32;
                let b = self.sv(s) as i32;
                if b == 0 {
                    return Err(1);
                }
                if a == i32::MIN && b == -1 {
                    return Err(2);
                }
                let q = match ins.op {
                    Op::Div => a / b,
                    _ => a % b,
                };
                let v = q as u32;
                self.r[d] = v;
                self.zn(v);
            }
            Op::Udiv | Op::Urem => {
                let a = self.r[d];
                let b = self.sv(s);
                if b == 0 {
                    return Err(1);
                }
                let q = match ins.op {
                    Op::Udiv => a / b,
                    _ => a % b,
                };
                self.r[d] = q;
                self.zn(q);
            }
            Op::Shl | Op::Shr | Op::Sar | Op::Ror => {
                let a = self.r[d];
                let k = self.sv(s) & 31;
                let (v, cf) = if k == 0 {
                    (a, None)
                } else {
                    match ins.op {
                        Op::Shl => (a << k, Some(((a >> (32 - k)) & 1) == 1)),
                        Op::Shr => (a >> k, Some(((a >> (k - 1)) & 1) == 1)),
                        Op::Sar => (((a as i32) >> k) as u32, Some(((a >> (k - 1)) & 1) == 1)),
                        _ => {
                            let v = a.rotate_right(k);
                            (v, Some((v >> 31) == 1))
                        }
                    }
                };
                self.r[d] = v;
                self.zn(v);
                if let Some(c) = cf {
                    self.c = c;
                }
            }
            Op::Ld => {
                let addr = self.ea(ins);
                let v = self.ld_w(addr)?;
                self.r[d] = v;
            }
            Op::Ldb => {
                let addr = self.ea(ins);
                let v = self.ld_b(addr)? as u32;
                self.r[d] = v;
            }
            Op::Ldbs => {
                let addr = self.ea(ins);
                let v = self.ld_b(addr)? as i8 as i32 as u32;
                self.r[d] = v;
            }
            Op::St => {
                let addr = self.ea(ins);
                let v = self.r[d];
                self.st_w(addr, v)?;
            }
            Op::Stb => {
                let addr = self.ea(ins);
                let v = self.r[d] as u8;
                self.st_b(addr, v)?;
            }
            Op::Lea => {
                let addr = self.ea(ins);
                self.r[d] = addr;
            }
            Op::Push => {
                let v = self.sv(s);
                self.push_ret(v)?;
            }
            Op::Pop => {
                let sp = self.r[7];
                let v = self.ld_w(sp)?;
                self.r[7] = sp.wrapping_add(4);
                self.r[d] = v;
            }
            Op::Jmp | Op::Jz | Op::Jnz | Op::Jc | Op::Jnc | Op::Jn | Op::Jnn | Op::Jv | Op::Jnv
            | Op::Jlt | Op::Jge | Op::Jgt | Op::Jle | Op::Jb | Op::Jae | Op::Ja | Op::Jbe => {
                if self.cond(ins.op) {
                    check(ins.t, n)?;
                    return Ok(Flow::Jump(ins.t));
                }
            }
            Op::Call => {
                check(ins.t, n)?;
                self.push_ret(i + 1)?;
                return Ok(Flow::Jump(ins.t));
            }
            Op::Callr => {
                let t = self.r[d];
                check(t, n)?;
                self.push_ret(i + 1)?;
                return Ok(Flow::Jump(t));
            }
            Op::Jmpr => {
                let t = self.r[d];
                check(t, n)?;
                return Ok(Flow::Jump(t));
            }
            Op::Ret => {
                let sp = self.r[7];
                let t = self.ld_w(sp)?;
                check(t, n)?;
                self.r[7] = sp.wrapping_add(4);
                return Ok(Flow::Jump(t));
            }
            Op::Trap => {
                self.handler = if ins.t == u32::MAX { None } else { Some(ins.t) };
            }
            Op::Out => {
                let v = self.sv(s) as i32;
                self.out.extend_from_slice(format!("{}\n", v).as_bytes());
            }
            Op::Outu => {
                let v = self.sv(s);
                self.out.extend_from_slice(format!("{}\n", v).as_bytes());
            }
            Op::Outx => {
                let v = self.sv(s);
                self.out.extend_from_slice(format!("{:08x}\n", v).as_bytes());
            }
            Op::Outc => {
                let v = self.sv(s);
                let ch = match char::from_u32(v) {
                    Some(c) => c,
                    None => return Err(5),
                };
                let mut buf = [0u8; 4];
                self.out.extend_from_slice(ch.encode_utf8(&mut buf).as_bytes());
            }
            Op::In => {
                if self.ipos < self.input.len() {
                    self.r[d] = self.input[self.ipos];
                    self.ipos += 1;
                    self.c = false;
                } else {
                    self.r[d] = 0;
                    self.c = true;
                }
            }
        }
        Ok(Flow::Next)
    }
}

fn run(vm: &mut Vm, prog: &[Ins]) -> Stop {
    let n = prog.len() as u32;
    if n == 0 {
        // Running past the (nonexistent) last instruction.
        return Stop::Fault(4, 0);
    }
    let mut pc: u32 = 0;
    let mut steps: u64 = 0;
    loop {
        if steps >= STEP_LIMIT {
            return Stop::Limit;
        }
        steps += 1;
        let i = pc;
        let res = match vm.exec(&prog[i as usize], i, n) {
            // Falling off the end is a fault 4 raised by the last instruction executed.
            Ok(Flow::Next) => {
                if i + 1 >= n {
                    Err(4)
                } else {
                    Ok(Flow::Jump(i + 1))
                }
            }
            other => other,
        };
        match res {
            Ok(Flow::Jump(t)) => pc = t,
            Ok(Flow::Next) => pc = i + 1,
            Ok(Flow::Halt) => return Stop::Halt,
            Err(code) => match vm.handler.take() {
                None => return Stop::Fault(code, i),
                Some(h) => {
                    if (h as u64) >= (n as u64) {
                        return Stop::Fault(4, i);
                    }
                    vm.r[0] = code;
                    vm.r[1] = i;
                    pc = h;
                }
            },
        }
    }
}

fn finish(vm: &mut Vm, stop: Stop) -> Vec<u8> {
    let mut out = std::mem::take(&mut vm.out);
    if matches!(out.last(), Some(&b) if b != b'\n') {
        out.push(b'\n');
    }
    let last = match stop {
        Stop::Halt => "HALT".to_string(),
        Stop::Limit => "LIMIT".to_string(),
        Stop::Fault(code, at) => format!("FAULT {} at {}", code, at),
    };
    out.extend_from_slice(format!("{}\n", last).as_bytes());
    let regs: Vec<String> = (0..8usize)
        .map(|k| format!("r{}={}", k, vm.r[k] as i32))
        .collect();
    out.extend_from_slice(format!("{}\n", regs.join(" ")).as_bytes());
    let flag = |b: bool, c: char| if b { c } else { '-' };
    let fl: String = [
        flag(vm.z, 'Z'),
        flag(vm.n, 'N'),
        flag(vm.c, 'C'),
        flag(vm.v, 'V'),
    ]
    .iter()
    .collect();
    out.extend_from_slice(format!("flags={}\n", fl).as_bytes());
    out
}

// ============================================================
// main
// ============================================================

fn main() {
    let mut raw = Vec::new();
    io::stdin().read_to_end(&mut raw).expect("failed to read stdin");
    let text = String::from_utf8_lossy(&raw);

    let mut lines = Vec::new();
    for (no, l) in text.lines().enumerate() {
        match parse_line(l.as_bytes()) {
            Ok(x) => lines.push(x),
            Err(e) => {
                eprintln!("line {}: {}", no + 1, e);
                std::process::exit(1);
            }
        }
    }

    let mut inputs: Vec<u32> = Vec::new();
    for l in &lines {
        if let Item::Input(vals) = &l.item {
            for &x in vals {
                inputs.push(x as u32);
            }
        }
    }

    let syms = solve(&lines);
    let mem = build_mem(&lines, &syms);
    let mut prog = Vec::new();
    for l in &lines {
        if let Item::Instr(op, ops) = &l.item {
            prog.push(build(*op, ops, &syms));
        }
    }

    let mut vm = Vm::new(mem, inputs);
    let stop = run(&mut vm, &prog);
    let out = finish(&mut vm, stop);

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    lock.write_all(&out).expect("failed to write stdout");
    lock.flush().ok();
}
