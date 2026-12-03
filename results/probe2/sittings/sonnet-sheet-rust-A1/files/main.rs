use std::cmp::Ordering;
use std::collections::HashMap;
use std::io::{self, Read, Write};
use std::rc::Rc;

const COLS: u32 = 702;
const ROWS: u32 = 999;

#[derive(Clone, Copy, Debug, PartialEq)]
enum E {
    Num,
    Val,
    Div,
    Syntax,
    Cycle,
}

#[derive(Clone, Debug)]
enum Value {
    Int(i64),
    Text(Rc<String>),
    Bool(bool),
    Empty,
    Err(E),
}

#[derive(Clone, Copy, Debug)]
enum BinOp {
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Pow,
    Concat,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
}

#[derive(Clone, Copy, Debug)]
enum Agg {
    Sum,
    Min,
    Max,
    Count,
}

#[derive(Debug)]
enum Op {
    Const(Value),
    Ref(u32),
    Neg,
    Plus,
    Bin(BinOp),
    Not,
    Abs,
    Len,
    Upper,
    Mid,
    AggStart,
    AggValue,
    NeedRange(u32, u32),
    AggRange(u32, u32),
    AggEnd(Agg),
    JoinStart,
    JoinValue,
    JoinRange(u32, u32),
    JoinEnd,
    // pop condition; on false jump to first target; on error push it and jump to second
    IfCond(usize, usize),
    Jump(usize),
    IfError(usize),
    AndArg(usize),
    OrArg(usize),
}

enum Content {
    Const(Value),
    Formula(Vec<Op>),
}

// ---------------------------------------------------------------- parsing

#[derive(Debug, PartialEq, Clone)]
enum Tok {
    Num(Option<i64>),
    Str(String),
    Cell(u32),
    Name(String),
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    Amp,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Caret,
    LParen,
    RParen,
    Comma,
    Colon,
}

fn parse_cell(s: &str) -> Option<u32> {
    let b = s.as_bytes();
    let mut i = 0;
    while i < b.len() && b[i].is_ascii_uppercase() {
        i += 1;
    }
    if i < 1 || i > 2 {
        return None;
    }
    let digits = &b[i..];
    if digits.is_empty() || digits.len() > 3 || digits[0] == b'0' {
        return None;
    }
    let mut row = 0u32;
    for &d in digits {
        if !d.is_ascii_digit() {
            return None;
        }
        row = row * 10 + (d - b'0') as u32;
    }
    if row < 1 || row > ROWS {
        return None;
    }
    let mut col = 0u32;
    for &c in &b[..i] {
        col = col * 26 + (c - b'A') as u32 + 1;
    }
    Some((row - 1) * COLS + (col - 1))
}

fn cell_name(idx: u32) -> String {
    let row = idx / COLS + 1;
    let col = idx % COLS + 1;
    let mut s = String::new();
    if col > 26 {
        s.push((b'A' + ((col - 1) / 26 - 1) as u8) as char);
    }
    s.push((b'A' + ((col - 1) % 26) as u8) as char);
    s.push_str(&row.to_string());
    s
}

fn tokenize(s: &str) -> Option<Vec<Tok>> {
    let b = s.as_bytes();
    let n = b.len();
    let mut i = 0;
    let mut out = Vec::new();
    while i < n {
        let c = b[i];
        let next = if i + 1 < n { b[i + 1] } else { 0 };
        let tok = match c {
            b' ' => {
                i += 1;
                continue;
            }
            b'0'..=b'9' => {
                let st = i;
                while i < n && b[i].is_ascii_digit() {
                    i += 1;
                }
                out.push(Tok::Num(s[st..i].parse::<i64>().ok()));
                continue;
            }
            b'A'..=b'Z' | b'a'..=b'z' => {
                let st = i;
                while i < n && b[i].is_ascii_alphabetic() {
                    i += 1;
                }
                let letters_end = i;
                while i < n && b[i].is_ascii_digit() {
                    i += 1;
                }
                if i > letters_end {
                    out.push(Tok::Cell(parse_cell(&s[st..i])?));
                } else {
                    out.push(Tok::Name(s[st..i].to_ascii_uppercase()));
                }
                continue;
            }
            b'"' => {
                i += 1;
                let mut text = String::new();
                let mut st = i;
                loop {
                    if i >= n {
                        return None;
                    }
                    if b[i] == b'"' {
                        text.push_str(&s[st..i]);
                        if i + 1 < n && b[i + 1] == b'"' {
                            text.push('"');
                            i += 2;
                            st = i;
                        } else {
                            i += 1;
                            break;
                        }
                    } else {
                        i += 1;
                    }
                }
                out.push(Tok::Str(text));
                continue;
            }
            b'=' => Tok::Eq,
            b'<' => {
                if next == b'>' {
                    i += 1;
                    Tok::Ne
                } else if next == b'=' {
                    i += 1;
                    Tok::Le
                } else {
                    Tok::Lt
                }
            }
            b'>' => {
                if next == b'=' {
                    i += 1;
                    Tok::Ge
                } else {
                    Tok::Gt
                }
            }
            b'&' => Tok::Amp,
            b'+' => Tok::Plus,
            b'-' => Tok::Minus,
            b'*' => Tok::Star,
            b'/' => Tok::Slash,
            b'%' => Tok::Percent,
            b'^' => Tok::Caret,
            b'(' => Tok::LParen,
            b')' => Tok::RParen,
            b',' => Tok::Comma,
            b':' => Tok::Colon,
            _ => return None,
        };
        out.push(tok);
        i += 1;
    }
    Some(out)
}

struct Parser {
    toks: Vec<Tok>,
    pos: usize,
    code: Vec<Op>,
}

type PR = Option<()>;

impl Parser {
    fn peek(&self) -> Option<&Tok> {
        self.toks.get(self.pos)
    }

    fn eat(&mut self, t: Tok) -> bool {
        if self.peek() == Some(&t) {
            self.pos += 1;
            true
        } else {
            false
        }
    }

    fn expect(&mut self, t: Tok) -> PR {
        if self.eat(t) { Some(()) } else { None }
    }

    fn comparison(&mut self) -> PR {
        self.concat()?;
        loop {
            let op = match self.peek() {
                Some(Tok::Eq) => BinOp::Eq,
                Some(Tok::Ne) => BinOp::Ne,
                Some(Tok::Lt) => BinOp::Lt,
                Some(Tok::Le) => BinOp::Le,
                Some(Tok::Gt) => BinOp::Gt,
                Some(Tok::Ge) => BinOp::Ge,
                _ => break,
            };
            self.pos += 1;
            self.concat()?;
            self.code.push(Op::Bin(op));
        }
        Some(())
    }

    fn concat(&mut self) -> PR {
        self.sum()?;
        while self.eat(Tok::Amp) {
            self.sum()?;
            self.code.push(Op::Bin(BinOp::Concat));
        }
        Some(())
    }

    fn sum(&mut self) -> PR {
        self.product()?;
        loop {
            let op = match self.peek() {
                Some(Tok::Plus) => BinOp::Add,
                Some(Tok::Minus) => BinOp::Sub,
                _ => break,
            };
            self.pos += 1;
            self.product()?;
            self.code.push(Op::Bin(op));
        }
        Some(())
    }

    fn product(&mut self) -> PR {
        self.sign()?;
        loop {
            let op = match self.peek() {
                Some(Tok::Star) => BinOp::Mul,
                Some(Tok::Slash) => BinOp::Div,
                Some(Tok::Percent) => BinOp::Mod,
                _ => break,
            };
            self.pos += 1;
            self.sign()?;
            self.code.push(Op::Bin(op));
        }
        Some(())
    }

    fn sign(&mut self) -> PR {
        if self.eat(Tok::Minus) {
            self.sign()?;
            self.code.push(Op::Neg);
        } else if self.eat(Tok::Plus) {
            self.sign()?;
            self.code.push(Op::Plus);
        } else {
            self.power()?;
        }
        Some(())
    }

    fn power(&mut self) -> PR {
        self.primary()?;
        if self.eat(Tok::Caret) {
            self.sign()?;
            self.code.push(Op::Bin(BinOp::Pow));
        }
        Some(())
    }

    fn primary(&mut self) -> PR {
        let t = self.peek()?.clone();
        self.pos += 1;
        match t {
            Tok::Num(v) => {
                let v = match v {
                    Some(x) => Value::Int(x),
                    None => Value::Err(E::Num),
                };
                self.code.push(Op::Const(v));
            }
            Tok::Str(s) => self.code.push(Op::Const(Value::Text(Rc::new(s)))),
            Tok::Cell(c) => self.code.push(Op::Ref(c)),
            Tok::Name(name) => match name.as_str() {
                "TRUE" => self.code.push(Op::Const(Value::Bool(true))),
                "FALSE" => self.code.push(Op::Const(Value::Bool(false))),
                _ => {
                    self.expect(Tok::LParen)?;
                    self.function(&name)?;
                    self.expect(Tok::RParen)?;
                }
            },
            Tok::LParen => {
                self.comparison()?;
                self.expect(Tok::RParen)?;
            }
            _ => return None,
        }
        Some(())
    }

    // A whole argument that is a range or just a cell name.
    fn try_range(&mut self) -> Option<(u32, u32)> {
        let a = match self.peek() {
            Some(Tok::Cell(a)) => *a,
            _ => return None,
        };
        let ends = |t: Option<&Tok>| matches!(t, Some(Tok::Comma) | Some(Tok::RParen));
        if ends(self.toks.get(self.pos + 1)) {
            self.pos += 1;
            return Some((a, a));
        }
        if self.toks.get(self.pos + 1) == Some(&Tok::Colon) {
            if let Some(&Tok::Cell(b)) = self.toks.get(self.pos + 2) {
                if ends(self.toks.get(self.pos + 3)) {
                    self.pos += 3;
                    let (r1, r2) = ((a / COLS).min(b / COLS), (a / COLS).max(b / COLS));
                    let (c1, c2) = ((a % COLS).min(b % COLS), (a % COLS).max(b % COLS));
                    return Some((r1 * COLS + c1, r2 * COLS + c2));
                }
            }
        }
        None
    }

    // Parses the arguments of a function; the parentheses are handled by the caller.
    fn function(&mut self, name: &str) -> PR {
        match name {
            "SUM" | "MIN" | "MAX" | "COUNT" => {
                let kind = match name {
                    "SUM" => Agg::Sum,
                    "MIN" => Agg::Min,
                    "MAX" => Agg::Max,
                    _ => Agg::Count,
                };
                self.code.push(Op::AggStart);
                loop {
                    if let Some((lo, hi)) = self.try_range() {
                        self.code.push(Op::NeedRange(lo, hi));
                        self.code.push(Op::AggRange(lo, hi));
                    } else {
                        self.comparison()?;
                        self.code.push(Op::AggValue);
                    }
                    if !self.eat(Tok::Comma) {
                        break;
                    }
                }
                self.code.push(Op::AggEnd(kind));
            }
            "TEXTJOIN" => {
                self.comparison()?;
                self.expect(Tok::Comma)?;
                self.code.push(Op::JoinStart);
                loop {
                    if let Some((lo, hi)) = self.try_range() {
                        self.code.push(Op::NeedRange(lo, hi));
                        self.code.push(Op::JoinRange(lo, hi));
                    } else {
                        self.comparison()?;
                        self.code.push(Op::JoinValue);
                    }
                    if !self.eat(Tok::Comma) {
                        break;
                    }
                }
                self.code.push(Op::JoinEnd);
            }
            "IF" => {
                self.comparison()?;
                self.expect(Tok::Comma)?;
                let cond_at = self.code.len();
                self.code.push(Op::IfCond(0, 0));
                self.comparison()?;
                let jump_at = self.code.len();
                self.code.push(Op::Jump(0));
                let else_start = self.code.len();
                if self.eat(Tok::Comma) {
                    self.comparison()?;
                } else {
                    self.code.push(Op::Const(Value::Bool(false)));
                }
                let end = self.code.len();
                self.code[cond_at] = Op::IfCond(else_start, end);
                self.code[jump_at] = Op::Jump(end);
            }
            "IFERROR" => {
                self.comparison()?;
                self.expect(Tok::Comma)?;
                let at = self.code.len();
                self.code.push(Op::IfError(0));
                self.comparison()?;
                let end = self.code.len();
                self.code[at] = Op::IfError(end);
            }
            "AND" | "OR" => {
                let is_and = name == "AND";
                let mut places = Vec::new();
                loop {
                    self.comparison()?;
                    places.push(self.code.len());
                    self.code.push(Op::Jump(0));
                    if !self.eat(Tok::Comma) {
                        break;
                    }
                }
                self.code.push(Op::Const(Value::Bool(is_and)));
                let end = self.code.len();
                for p in places {
                    self.code[p] = if is_and { Op::AndArg(end) } else { Op::OrArg(end) };
                }
            }
            "NOT" | "ABS" | "LEN" | "UPPER" => {
                self.comparison()?;
                self.code.push(match name {
                    "NOT" => Op::Not,
                    "ABS" => Op::Abs,
                    "LEN" => Op::Len,
                    _ => Op::Upper,
                });
            }
            "MID" => {
                self.comparison()?;
                self.expect(Tok::Comma)?;
                self.comparison()?;
                self.expect(Tok::Comma)?;
                self.comparison()?;
                self.code.push(Op::Mid);
            }
            _ => return None,
        }
        Some(())
    }
}

fn compile(s: &str) -> Option<Vec<Op>> {
    let toks = tokenize(s)?;
    let mut p = Parser {
        toks,
        pos: 0,
        code: Vec::new(),
    };
    p.comparison()?;
    if p.pos != p.toks.len() {
        return None;
    }
    Some(p.code)
}

fn is_int_form(s: &str) -> bool {
    let d = s.strip_prefix('-').unwrap_or(s);
    !d.is_empty() && d.bytes().all(|c| c.is_ascii_digit())
}

fn make_content(s: &str) -> Option<Content> {
    if s.is_empty() {
        return None;
    }
    if let Some(f) = s.strip_prefix('=') {
        return Some(match compile(f) {
            Some(code) => Content::Formula(code),
            None => Content::Const(Value::Err(E::Syntax)),
        });
    }
    if is_int_form(s) {
        return Some(Content::Const(match s.parse::<i64>() {
            Ok(x) => Value::Int(x),
            Err(_) => Value::Err(E::Num),
        }));
    }
    Some(Content::Const(Value::Text(Rc::new(s.to_string()))))
}

// ---------------------------------------------------------------- value operations

fn to_num(v: &Value) -> Result<i64, E> {
    match v {
        Value::Int(x) => Ok(*x),
        Value::Empty => Ok(0),
        Value::Bool(b) => Ok(*b as i64),
        Value::Text(s) => {
            if is_int_form(s) {
                s.parse::<i64>().map_err(|_| E::Num)
            } else {
                Err(E::Val)
            }
        }
        Value::Err(e) => Err(*e),
    }
}

fn truth(v: &Value) -> Result<bool, E> {
    match v {
        Value::Int(x) => Ok(*x != 0),
        Value::Empty => Ok(false),
        Value::Bool(b) => Ok(*b),
        Value::Text(_) => Err(E::Val),
        Value::Err(e) => Err(*e),
    }
}

// Appends the textual form of a non-error value.
fn push_text(buf: &mut String, v: &Value) {
    match v {
        Value::Int(x) => buf.push_str(&x.to_string()),
        Value::Text(s) => buf.push_str(s),
        Value::Bool(b) => buf.push_str(if *b { "TRUE" } else { "FALSE" }),
        Value::Empty => {}
        Value::Err(e) => buf.push_str(err_text(*e)),
    }
}

fn err_text(e: E) -> &'static str {
    match e {
        E::Num => "#NUM!",
        E::Val => "#VALUE!",
        E::Div => "#DIV/0!",
        E::Syntax => "#SYNTAX!",
        E::Cycle => "#CYCLE!",
    }
}

fn compare(a: &Value, b: &Value) -> Ordering {
    use Value::*;
    match (a, b) {
        (Empty, Empty) => Ordering::Equal,
        (Empty, Int(y)) => 0i64.cmp(y),
        (Int(x), Empty) => x.cmp(&0),
        (Empty, Text(t)) => "".cmp(t.as_str()),
        (Text(t), Empty) => t.as_str().cmp(""),
        (Empty, Bool(y)) => false.cmp(y),
        (Bool(x), Empty) => x.cmp(&false),
        (Int(x), Int(y)) => x.cmp(y),
        (Text(x), Text(y)) => x.as_str().cmp(y.as_str()),
        (Bool(x), Bool(y)) => x.cmp(y),
        _ => {
            let rank = |v: &Value| match v {
                Int(_) => 0,
                Text(_) => 1,
                _ => 2,
            };
            rank(a).cmp(&rank(b))
        }
    }
}

fn arith(op: BinOp, x: i64, y: i64) -> Result<i64, E> {
    match op {
        BinOp::Add => x.checked_add(y).ok_or(E::Num),
        BinOp::Sub => x.checked_sub(y).ok_or(E::Num),
        BinOp::Mul => x.checked_mul(y).ok_or(E::Num),
        BinOp::Div | BinOp::Mod => {
            if y == 0 {
                return Err(E::Div);
            }
            let (a, b) = (x as i128, y as i128);
            let mut q = a / b;
            if a % b != 0 && ((a < 0) != (b < 0)) {
                q -= 1;
            }
            let r = if let BinOp::Div = op { q } else { a - b * q };
            i64::try_from(r).map_err(|_| E::Num)
        }
        BinOp::Pow => {
            if y < 0 {
                Err(E::Num)
            } else if y == 0 {
                Ok(1)
            } else if x == 0 || x == 1 {
                Ok(x)
            } else if x == -1 {
                Ok(if y % 2 == 0 { 1 } else { -1 })
            } else if y > 64 {
                Err(E::Num)
            } else {
                x.checked_pow(y as u32).ok_or(E::Num)
            }
        }
        _ => Err(E::Val),
    }
}

fn binary(op: BinOp, a: Value, b: Value) -> Value {
    if let Value::Err(e) = a {
        return Value::Err(e);
    }
    if let Value::Err(e) = b {
        return Value::Err(e);
    }
    match op {
        BinOp::Concat => {
            let mut s = String::new();
            push_text(&mut s, &a);
            push_text(&mut s, &b);
            Value::Text(Rc::new(s))
        }
        BinOp::Eq => Value::Bool(compare(&a, &b) == Ordering::Equal),
        BinOp::Ne => Value::Bool(compare(&a, &b) != Ordering::Equal),
        BinOp::Lt => Value::Bool(compare(&a, &b) == Ordering::Less),
        BinOp::Le => Value::Bool(compare(&a, &b) != Ordering::Greater),
        BinOp::Gt => Value::Bool(compare(&a, &b) == Ordering::Greater),
        BinOp::Ge => Value::Bool(compare(&a, &b) != Ordering::Less),
        _ => {
            let x = match to_num(&a) {
                Ok(x) => x,
                Err(e) => return Value::Err(e),
            };
            let y = match to_num(&b) {
                Ok(y) => y,
                Err(e) => return Value::Err(e),
            };
            match arith(op, x, y) {
                Ok(r) => Value::Int(r),
                Err(e) => Value::Err(e),
            }
        }
    }
}

fn mid(t: Value, s: Value, c: Value) -> Result<Value, E> {
    for v in [&t, &s, &c] {
        if let Value::Err(e) = v {
            return Err(*e);
        }
    }
    let start = to_num(&s)?;
    let count = to_num(&c)?;
    if start < 1 || count < 0 {
        return Err(E::Val);
    }
    let mut text = String::new();
    push_text(&mut text, &t);
    let out: String = text
        .chars()
        .skip((start - 1) as usize)
        .take(count as usize)
        .collect();
    Ok(Value::Text(Rc::new(out)))
}

// ---------------------------------------------------------------- aggregation

#[derive(Clone, Copy)]
struct Summary {
    sum: i128,
    min: i64,
    max: i64,
    count: u64,
    err: Option<E>,
    // error from turning a direct argument into a number
    conv: Option<E>,
}

impl Summary {
    fn new() -> Summary {
        Summary {
            sum: 0,
            min: i64::MAX,
            max: i64::MIN,
            count: 0,
            err: None,
            conv: None,
        }
    }
    fn add(&mut self, x: i64) {
        self.sum += x as i128;
        self.min = self.min.min(x);
        self.max = self.max.max(x);
        self.count += 1;
    }
    fn add_cell(&mut self, v: &Value) {
        match v {
            Value::Int(x) => self.add(*x),
            Value::Err(e) => {
                self.err.get_or_insert(*e);
            }
            _ => {}
        }
    }
    fn merge(&mut self, o: &Summary) {
        self.sum += o.sum;
        self.min = self.min.min(o.min);
        self.max = self.max.max(o.max);
        self.count += o.count;
        if self.err.is_none() {
            self.err = o.err;
        }
    }
    fn finish(&self, kind: Agg) -> Value {
        if let Agg::Count = kind {
            return Value::Int(self.count as i64);
        }
        if let Some(e) = self.err {
            return Value::Err(e);
        }
        if let Some(e) = self.conv {
            return Value::Err(e);
        }
        match kind {
            Agg::Sum => match i64::try_from(self.sum) {
                Ok(x) => Value::Int(x),
                Err(_) => Value::Err(E::Num),
            },
            Agg::Min => Value::Int(if self.count == 0 { 0 } else { self.min }),
            Agg::Max => Value::Int(if self.count == 0 { 0 } else { self.max }),
            Agg::Count => Value::Int(self.count as i64),
        }
    }
}

struct Join {
    sep: String,
    buf: String,
    any: bool,
    err: Option<E>,
}

impl Join {
    fn add(&mut self, v: &Value) {
        match v {
            Value::Err(e) => {
                self.err.get_or_insert(*e);
            }
            Value::Empty => {}
            _ => {
                if self.err.is_none() {
                    if self.any {
                        self.buf.push_str(&self.sep);
                    }
                    push_text(&mut self.buf, v);
                    self.any = true;
                }
            }
        }
    }
}

// Calls f for each non-empty cell of the rectangle lo..hi that is >= start, in order,
// until f returns false.
fn for_range(order: &[u32], start: u32, lo: u32, hi: u32, mut f: impl FnMut(u32) -> bool) {
    let c1 = lo % COLS;
    let c2 = hi % COLS;
    let mut pos = order.partition_point(|&x| x < start);
    while pos < order.len() {
        let x = order[pos];
        if x > hi {
            break;
        }
        let c = x % COLS;
        if c < c1 {
            let target = x - c + c1;
            pos += order[pos..].partition_point(|&y| y < target);
            continue;
        }
        if c > c2 {
            let target = x - c + COLS + c1;
            pos += order[pos..].partition_point(|&y| y < target);
            continue;
        }
        if !f(x) {
            return;
        }
        pos += 1;
    }
}

// ---------------------------------------------------------------- evaluation

#[derive(Clone)]
struct Node {
    stamp: u32,
    on_stack: bool,
    self_loop: bool,
    index: u32,
    low: u32,
    val: Value,
}

struct Frame {
    cell: u32,
    pc: usize,
    cursor: u32,
}

struct Eval {
    nodes: Vec<Node>,
    epoch: u32,
    counter: u32,
    tstack: Vec<u32>,
    frames: Vec<Frame>,
    vals: Vec<Value>,
    aggs: Vec<Summary>,
    joins: Vec<Join>,
    cache: HashMap<(u32, u32), Summary>,
}

impl Eval {
    fn pop(&mut self) -> Value {
        self.vals.pop().unwrap_or(Value::Empty)
    }

    fn push_frame(&mut self, c: u32) {
        self.counter += 1;
        self.nodes[c as usize] = Node {
            stamp: self.epoch,
            on_stack: true,
            self_loop: false,
            index: self.counter,
            low: self.counter,
            val: Value::Empty,
        };
        self.tstack.push(c);
        self.frames.push(Frame {
            cell: c,
            pc: 0,
            cursor: 0,
        });
    }

    // Records that cell v needs the non-empty cell c.
    // Returns false if c is a formula that still has to be evaluated.
    fn touch(&mut self, contents: &[Option<Content>], v: u32, c: u32) -> bool {
        let cu = c as usize;
        if self.nodes[cu].stamp != self.epoch {
            return match &contents[cu] {
                Some(Content::Const(val)) => {
                    let n = &mut self.nodes[cu];
                    n.stamp = self.epoch;
                    n.on_stack = false;
                    n.val = val.clone();
                    true
                }
                _ => false,
            };
        }
        if self.nodes[cu].on_stack {
            let idx = self.nodes[cu].index;
            let n = &mut self.nodes[v as usize];
            n.low = n.low.min(idx);
            if c == v {
                n.self_loop = true;
            }
        }
        true
    }

    // Value of a non-empty cell that has been visited.
    fn value_of(&self, c: u32) -> Value {
        let n = &self.nodes[c as usize];
        if n.on_stack {
            Value::Err(E::Cycle)
        } else {
            n.val.clone()
        }
    }

    fn get(&mut self, contents: &[Option<Content>], order: &[u32], root: u32) -> Value {
        match &contents[root as usize] {
            None => Value::Empty,
            Some(Content::Const(v)) => v.clone(),
            Some(Content::Formula(_)) => {
                if self.nodes[root as usize].stamp != self.epoch {
                    self.push_frame(root);
                    self.run(contents, order);
                }
                self.nodes[root as usize].val.clone()
            }
        }
    }

    fn run(&mut self, contents: &[Option<Content>], order: &[u32]) {
        'outer: while let Some(top) = self.frames.last() {
            let v = top.cell;
            let mut pc = top.pc;
            let mut cursor = top.cursor;
            let code: &[Op] = match &contents[v as usize] {
                Some(Content::Formula(code)) => code,
                _ => unreachable!(),
            };
            while pc < code.len() {
                match &code[pc] {
                    Op::Const(c) => self.vals.push(c.clone()),
                    Op::Ref(c) => {
                        let c = *c;
                        if contents[c as usize].is_none() {
                            self.vals.push(Value::Empty);
                        } else if self.touch(contents, v, c) {
                            let val = self.value_of(c);
                            self.vals.push(val);
                        } else {
                            if let Some(f) = self.frames.last_mut() {
                                f.pc = pc;
                                f.cursor = 0;
                            }
                            self.push_frame(c);
                            continue 'outer;
                        }
                    }
                    Op::Neg => {
                        let a = self.pop();
                        let r = match to_num(&a) {
                            Ok(x) => match x.checked_neg() {
                                Some(y) => Value::Int(y),
                                None => Value::Err(E::Num),
                            },
                            Err(e) => Value::Err(e),
                        };
                        self.vals.push(r);
                    }
                    Op::Plus => {
                        let a = self.pop();
                        let r = match to_num(&a) {
                            Ok(x) => Value::Int(x),
                            Err(e) => Value::Err(e),
                        };
                        self.vals.push(r);
                    }
                    Op::Bin(op) => {
                        let b = self.pop();
                        let a = self.pop();
                        self.vals.push(binary(*op, a, b));
                    }
                    Op::Not => {
                        let a = self.pop();
                        let r = match truth(&a) {
                            Ok(x) => Value::Bool(!x),
                            Err(e) => Value::Err(e),
                        };
                        self.vals.push(r);
                    }
                    Op::Abs => {
                        let a = self.pop();
                        let r = match to_num(&a) {
                            Ok(x) => match x.checked_abs() {
                                Some(y) => Value::Int(y),
                                None => Value::Err(E::Num),
                            },
                            Err(e) => Value::Err(e),
                        };
                        self.vals.push(r);
                    }
                    Op::Len => {
                        let a = self.pop();
                        let r = match &a {
                            Value::Err(e) => Value::Err(*e),
                            Value::Text(s) => Value::Int(s.chars().count() as i64),
                            _ => {
                                let mut s = String::new();
                                push_text(&mut s, &a);
                                Value::Int(s.len() as i64)
                            }
                        };
                        self.vals.push(r);
                    }
                    Op::Upper => {
                        let a = self.pop();
                        let r = match &a {
                            Value::Err(e) => Value::Err(*e),
                            _ => {
                                let mut s = String::new();
                                push_text(&mut s, &a);
                                s.make_ascii_uppercase();
                                Value::Text(Rc::new(s))
                            }
                        };
                        self.vals.push(r);
                    }
                    Op::Mid => {
                        let c = self.pop();
                        let s = self.pop();
                        let t = self.pop();
                        let r = match mid(t, s, c) {
                            Ok(x) => x,
                            Err(e) => Value::Err(e),
                        };
                        self.vals.push(r);
                    }
                    Op::AggStart => self.aggs.push(Summary::new()),
                    Op::AggValue => {
                        let a = self.pop();
                        if let Some(acc) = self.aggs.last_mut() {
                            if let Value::Err(e) = a {
                                acc.err.get_or_insert(e);
                            } else {
                                match to_num(&a) {
                                    Ok(x) => acc.add(x),
                                    Err(e) => {
                                        acc.conv.get_or_insert(e);
                                    }
                                }
                            }
                        }
                    }
                    Op::NeedRange(lo, hi) => {
                        let (lo, hi) = (*lo, *hi);
                        // A cached range has all of its cells finished already.
                        if lo == hi || !self.cache.contains_key(&(lo, hi)) {
                            let mut need = None;
                            for_range(order, lo.max(cursor), lo, hi, |c| {
                                if self.touch(contents, v, c) {
                                    true
                                } else {
                                    need = Some(c);
                                    false
                                }
                            });
                            if let Some(c) = need {
                                if let Some(f) = self.frames.last_mut() {
                                    f.pc = pc;
                                    f.cursor = c;
                                }
                                self.push_frame(c);
                                continue 'outer;
                            }
                        }
                        cursor = 0;
                    }
                    Op::AggRange(lo, hi) => {
                        let (lo, hi) = (*lo, *hi);
                        let summary = if lo == hi {
                            let mut s = Summary::new();
                            if contents[lo as usize].is_some() {
                                s.add_cell(&self.value_of(lo));
                            }
                            s
                        } else if let Some(s) = self.cache.get(&(lo, hi)) {
                            *s
                        } else {
                            let mut s = Summary::new();
                            let mut all_done = true;
                            for_range(order, lo, lo, hi, |c| {
                                let n = &self.nodes[c as usize];
                                if n.on_stack {
                                    all_done = false;
                                    s.err.get_or_insert(E::Cycle);
                                } else {
                                    s.add_cell(&n.val);
                                }
                                true
                            });
                            if all_done {
                                self.cache.insert((lo, hi), s);
                            }
                            s
                        };
                        if let Some(acc) = self.aggs.last_mut() {
                            acc.merge(&summary);
                        }
                    }
                    Op::AggEnd(kind) => {
                        let acc = self.aggs.pop().unwrap_or_else(Summary::new);
                        self.vals.push(acc.finish(*kind));
                    }
                    Op::JoinStart => {
                        let a = self.pop();
                        let mut j = Join {
                            sep: String::new(),
                            buf: String::new(),
                            any: false,
                            err: None,
                        };
                        if let Value::Err(e) = a {
                            j.err = Some(e);
                        } else {
                            push_text(&mut j.sep, &a);
                        }
                        self.joins.push(j);
                    }
                    Op::JoinValue => {
                        let a = self.pop();
                        if let Some(j) = self.joins.last_mut() {
                            j.add(&a);
                        }
                    }
                    Op::JoinRange(lo, hi) => {
                        let (lo, hi) = (*lo, *hi);
                        if let Some(mut j) = self.joins.pop() {
                            for_range(order, lo, lo, hi, |c| {
                                let val = self.value_of(c);
                                j.add(&val);
                                true
                            });
                            self.joins.push(j);
                        }
                    }
                    Op::JoinEnd => {
                        if let Some(j) = self.joins.pop() {
                            let r = match j.err {
                                Some(e) => Value::Err(e),
                                None => Value::Text(Rc::new(j.buf)),
                            };
                            self.vals.push(r);
                        }
                    }
                    Op::IfCond(else_at, end) => {
                        let a = self.pop();
                        match truth(&a) {
                            Ok(true) => {}
                            Ok(false) => {
                                pc = *else_at;
                                continue;
                            }
                            Err(e) => {
                                self.vals.push(Value::Err(e));
                                pc = *end;
                                continue;
                            }
                        }
                    }
                    Op::Jump(t) => {
                        pc = *t;
                        continue;
                    }
                    Op::IfError(end) => {
                        if let Some(Value::Err(_)) = self.vals.last() {
                            self.vals.pop();
                        } else {
                            pc = *end;
                            continue;
                        }
                    }
                    Op::AndArg(end) => {
                        let a = self.pop();
                        match truth(&a) {
                            Ok(true) => {}
                            Ok(false) => {
                                self.vals.push(Value::Bool(false));
                                pc = *end;
                                continue;
                            }
                            Err(e) => {
                                self.vals.push(Value::Err(e));
                                pc = *end;
                                continue;
                            }
                        }
                    }
                    Op::OrArg(end) => {
                        let a = self.pop();
                        match truth(&a) {
                            Ok(false) => {}
                            Ok(true) => {
                                self.vals.push(Value::Bool(true));
                                pc = *end;
                                continue;
                            }
                            Err(e) => {
                                self.vals.push(Value::Err(e));
                                pc = *end;
                                continue;
                            }
                        }
                    }
                }
                pc += 1;
            }

            // The formula of v is finished.
            let mut result = self.pop();
            if let Value::Empty = result {
                result = Value::Int(0);
            }
            self.frames.pop();
            let vu = v as usize;
            self.nodes[vu].val = result;
            let low = self.nodes[vu].low;
            if low == self.nodes[vu].index {
                let start = self.tstack.iter().rposition(|&x| x == v).unwrap_or(0);
                let cyclic = self.tstack.len() - start > 1 || self.nodes[vu].self_loop;
                for x in self.tstack.drain(start..) {
                    let n = &mut self.nodes[x as usize];
                    n.on_stack = false;
                    if cyclic {
                        n.val = Value::Err(E::Cycle);
                    }
                }
            }
            if let Some(p) = self.frames.last() {
                let n = &mut self.nodes[p.cell as usize];
                n.low = n.low.min(low);
            }
        }
    }
}

fn write_value(out: &mut impl Write, v: &Value) -> io::Result<()> {
    match v {
        Value::Int(x) => write!(out, "{}", x),
        Value::Text(s) => out.write_all(s.as_bytes()),
        Value::Bool(b) => out.write_all(if *b { b"TRUE" } else { b"FALSE" }),
        Value::Empty => Ok(()),
        Value::Err(e) => out.write_all(err_text(*e).as_bytes()),
    }
}

fn main() -> io::Result<()> {
    let mut raw = Vec::new();
    io::stdin().read_to_end(&mut raw)?;
    let input = String::from_utf8_lossy(&raw);
    let stdout = io::stdout();
    let mut out = io::BufWriter::new(stdout.lock());

    let total = (COLS * ROWS) as usize;
    let mut contents: Vec<Option<Content>> = Vec::with_capacity(total);
    contents.resize_with(total, || None);
    // non-empty cells, sorted by row then column
    let mut order: Vec<u32> = Vec::new();
    let blank = Node {
        stamp: 0,
        on_stack: false,
        self_loop: false,
        index: 0,
        low: 0,
        val: Value::Empty,
    };
    let mut ev = Eval {
        nodes: vec![blank; total],
        epoch: 1,
        counter: 0,
        tstack: Vec::new(),
        frames: Vec::new(),
        vals: Vec::new(),
        aggs: Vec::new(),
        joins: Vec::new(),
        cache: HashMap::new(),
    };

    for line in input.split('\n') {
        let line = line.strip_suffix('\r').unwrap_or(line);
        if let Some(rest) = line.strip_prefix("SET ") {
            let (name, content) = match rest.split_once(' ') {
                Some((a, b)) => (a, b),
                None => (rest, ""),
            };
            let Some(idx) = parse_cell(name) else {
                continue;
            };
            let new = make_content(content);
            match order.binary_search(&idx) {
                Ok(p) => {
                    if new.is_none() {
                        order.remove(p);
                    }
                }
                Err(p) => {
                    if new.is_some() {
                        order.insert(p, idx);
                    }
                }
            }
            contents[idx as usize] = new;
            // forget all computed values
            ev.epoch += 1;
            ev.counter = 0;
            ev.cache.clear();
        } else if let Some(rest) = line.strip_prefix("GET ") {
            let Some(idx) = parse_cell(rest.trim()) else {
                continue;
            };
            let v = ev.get(&contents, &order, idx);
            write_value(&mut out, &v)?;
            out.write_all(b"\n")?;
        } else if line.trim() == "DUMP" {
            for &idx in &order {
                let v = ev.get(&contents, &order, idx);
                out.write_all(cell_name(idx).as_bytes())?;
                out.write_all(b": ")?;
                write_value(&mut out, &v)?;
                out.write_all(b"\n")?;
            }
        }
    }
    out.flush()
}
