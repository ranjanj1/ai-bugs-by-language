use std::cmp::{max, min, Ordering};
use std::collections::{BTreeSet, HashMap};
use std::io::{self, Read, Write};
use std::rc::Rc;

const NONE: usize = usize::MAX;
const IN_PROGRESS: u8 = 1;
const DONE: u8 = 2;
const TAINTED: u8 = 3;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum ErrKind {
    Num,
    Value,
    Div0,
    Syntax,
    Cycle,
}

impl ErrKind {
    fn text(self) -> &'static str {
        match self {
            ErrKind::Num => "#NUM!",
            ErrKind::Value => "#VALUE!",
            ErrKind::Div0 => "#DIV/0!",
            ErrKind::Syntax => "#SYNTAX!",
            ErrKind::Cycle => "#CYCLE!",
        }
    }
}

#[derive(Clone, Debug)]
enum Value {
    Num(i64),
    Text(String),
    Bool(bool),
    Empty,
    Error(ErrKind),
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum BinOp {
    Concat,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Pow,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Func {
    Sum,
    Min,
    Max,
    Count,
    If,
    IfError,
    And,
    Or,
    Not,
    Abs,
    Len,
    Upper,
    Mid,
    TextJoin,
}

enum Expr {
    Lit(Value),
    Cell(usize),
    // row1, col1, row2, col2 (normalized); only as a direct function argument
    Range(u16, u16, u16, u16),
    Neg(Box<Expr>),
    Plus(Box<Expr>),
    Bin(BinOp, Box<Expr>, Box<Expr>),
    Call(Func, Vec<Expr>),
}

enum Content {
    Const(Value),
    // None means the formula has a syntax error
    Formula(Option<Rc<Expr>>),
}

struct Slot {
    state: u8,
    depth: usize,
    root: usize,
    value: Value,
}

struct Sheet {
    content: HashMap<usize, Content>,
    // non-empty cells keyed by (row, col); iteration order is row-major
    nonempty: BTreeSet<(u16, u16)>,
    memo: HashMap<usize, Slot>,
    stack: Vec<usize>,
    frame_low: Vec<usize>,
}

// ---------------------------------------------------------------- cell names

fn cell_id(col: u16, row: u16) -> usize {
    col as usize * 1000 + row as usize
}

// Returns (col, row) with col 0 = A, 26 = AA, 701 = ZZ.
fn parse_cell_name(s: &str) -> Option<(u16, u16)> {
    let b = s.as_bytes();
    let mut letters = 0;
    while letters < b.len() && b[letters].is_ascii_uppercase() {
        letters += 1;
    }
    if letters == 0 || letters > 2 {
        return None;
    }
    let digits = &b[letters..];
    if digits.is_empty() || digits.len() > 3 || digits[0] == b'0' {
        return None;
    }
    let mut row: u16 = 0;
    for &d in digits {
        if !d.is_ascii_digit() {
            return None;
        }
        row = row * 10 + (d - b'0') as u16;
    }
    if row == 0 || row > 999 {
        return None;
    }
    let col = if letters == 1 {
        (b[0] - b'A') as u16
    } else {
        26 + 26 * (b[0] - b'A') as u16 + (b[1] - b'A') as u16
    };
    Some((col, row))
}

fn cell_name(col: usize, row: usize) -> String {
    let mut s = String::new();
    if col < 26 {
        s.push((b'A' + col as u8) as char);
    } else {
        let c = col - 26;
        s.push((b'A' + (c / 26) as u8) as char);
        s.push((b'A' + (c % 26) as u8) as char);
    }
    s.push_str(&row.to_string());
    s
}

// -------------------------------------------------------------- value helpers

// Optional minus sign followed by one or more digits.
fn is_whole(s: &str) -> bool {
    let d = s.strip_prefix('-').unwrap_or(s);
    !d.is_empty() && d.bytes().all(|c| c.is_ascii_digit())
}

fn to_number(v: &Value) -> Result<i64, ErrKind> {
    match v {
        Value::Num(n) => Ok(*n),
        Value::Bool(b) => Ok(if *b { 1 } else { 0 }),
        Value::Empty => Ok(0),
        Value::Text(s) => {
            if is_whole(s) {
                s.parse::<i64>().map_err(|_| ErrKind::Num)
            } else {
                Err(ErrKind::Value)
            }
        }
        Value::Error(k) => Err(*k),
    }
}

fn truth(v: &Value) -> Result<bool, ErrKind> {
    match v {
        Value::Num(n) => Ok(*n != 0),
        Value::Bool(b) => Ok(*b),
        Value::Empty => Ok(false),
        Value::Text(_) => Err(ErrKind::Value),
        Value::Error(k) => Err(*k),
    }
}

fn to_text(v: &Value) -> String {
    match v {
        Value::Num(n) => n.to_string(),
        Value::Text(s) => s.clone(),
        Value::Bool(b) => {
            if *b {
                "TRUE".to_string()
            } else {
                "FALSE".to_string()
            }
        }
        Value::Empty => String::new(),
        Value::Error(k) => k.text().to_string(),
    }
}

fn first_error(vals: &[&Value]) -> Option<ErrKind> {
    for v in vals.iter() {
        if let Value::Error(k) = v {
            return Some(*k);
        }
    }
    None
}

fn rank(v: &Value) -> u8 {
    match v {
        Value::Num(_) => 0,
        Value::Text(_) => 1,
        Value::Bool(_) => 2,
        _ => 3,
    }
}

fn default_for(v: &Value) -> Value {
    match v {
        Value::Num(_) => Value::Num(0),
        Value::Text(_) => Value::Text(String::new()),
        Value::Bool(_) => Value::Bool(false),
        _ => Value::Empty,
    }
}

// Both values must not be errors.
fn compare(a: &Value, b: &Value) -> Ordering {
    match (a, b) {
        (Value::Empty, Value::Empty) => Ordering::Equal,
        (Value::Empty, _) => compare(&default_for(b), b),
        (_, Value::Empty) => compare(a, &default_for(a)),
        (Value::Num(x), Value::Num(y)) => x.cmp(y),
        (Value::Text(x), Value::Text(y)) => x.cmp(y),
        (Value::Bool(x), Value::Bool(y)) => x.cmp(y),
        _ => rank(a).cmp(&rank(b)),
    }
}

fn floor_div(a: i128, b: i128) -> i128 {
    let q = a / b;
    if a % b != 0 && ((a < 0) != (b < 0)) {
        q - 1
    } else {
        q
    }
}

fn pow_i64(a: i64, b: i64) -> Option<i64> {
    if b < 0 {
        return None;
    }
    if a == 0 {
        return Some(if b == 0 { 1 } else { 0 });
    }
    if a == 1 {
        return Some(1);
    }
    if a == -1 {
        return Some(if b % 2 == 0 { 1 } else { -1 });
    }
    let mut r: i64 = 1;
    let mut k: i64 = 0;
    while k < b {
        r = r.checked_mul(a)?;
        k += 1;
    }
    Some(r)
}

fn arith(op: BinOp, x: i64, y: i64) -> Value {
    if op == BinOp::Pow {
        return match pow_i64(x, y) {
            Some(r) => Value::Num(r),
            None => Value::Error(ErrKind::Num),
        };
    }
    let (a, b) = (x as i128, y as i128);
    let r: i128 = match op {
        BinOp::Add => a + b,
        BinOp::Sub => a - b,
        BinOp::Mul => a * b,
        BinOp::Div => {
            if b == 0 {
                return Value::Error(ErrKind::Div0);
            }
            floor_div(a, b)
        }
        BinOp::Mod => {
            if b == 0 {
                return Value::Error(ErrKind::Div0);
            }
            a - b * floor_div(a, b)
        }
        _ => return Value::Error(ErrKind::Value),
    };
    if r < i64::MIN as i128 || r > i64::MAX as i128 {
        Value::Error(ErrKind::Num)
    } else {
        Value::Num(r as i64)
    }
}

fn binop(op: BinOp, a: &Value, b: &Value) -> Value {
    if let Some(k) = first_error(&[a, b]) {
        return Value::Error(k);
    }
    match op {
        BinOp::Concat => {
            let mut s = to_text(a);
            s.push_str(&to_text(b));
            Value::Text(s)
        }
        BinOp::Eq | BinOp::Ne | BinOp::Lt | BinOp::Le | BinOp::Gt | BinOp::Ge => {
            let ord = compare(a, b);
            let r = match op {
                BinOp::Eq => ord == Ordering::Equal,
                BinOp::Ne => ord != Ordering::Equal,
                BinOp::Lt => ord == Ordering::Less,
                BinOp::Le => ord != Ordering::Greater,
                BinOp::Gt => ord == Ordering::Greater,
                _ => ord != Ordering::Less,
            };
            Value::Bool(r)
        }
        _ => {
            let x = match to_number(a) {
                Ok(n) => n,
                Err(k) => return Value::Error(k),
            };
            let y = match to_number(b) {
                Ok(n) => n,
                Err(k) => return Value::Error(k),
            };
            arith(op, x, y)
        }
    }
}

// ---------------------------------------------------------------- tokenizer

#[derive(Clone, Debug)]
enum Tok {
    Num(Option<i64>), // None: outside the 64-bit range
    Str(String),
    Ident(String),
    Cell(u16, u16), // col, row
    Op(&'static str),
}

fn tokenize(src: &str) -> Option<Vec<Tok>> {
    let b = src.as_bytes();
    let n = b.len();
    let mut toks = Vec::new();
    let mut i = 0;
    while i < n {
        let c = b[i];
        if c == b' ' || c == b'\t' {
            i += 1;
            continue;
        }
        if c == b'"' {
            i += 1;
            let mut out: Vec<u8> = Vec::new();
            loop {
                if i >= n {
                    return None;
                }
                if b[i] == b'"' {
                    if i + 1 < n && b[i + 1] == b'"' {
                        out.push(b'"');
                        i += 2;
                    } else {
                        i += 1;
                        break;
                    }
                } else {
                    out.push(b[i]);
                    i += 1;
                }
            }
            toks.push(Tok::Str(String::from_utf8(out).ok()?));
            continue;
        }
        if c.is_ascii_alphabetic() {
            let start = i;
            while i < n && b[i].is_ascii_alphabetic() {
                i += 1;
            }
            let letters_end = i;
            while i < n && b[i].is_ascii_digit() {
                i += 1;
            }
            if i > letters_end {
                let (col, row) = parse_cell_name(&src[start..i])?;
                toks.push(Tok::Cell(col, row));
            } else {
                toks.push(Tok::Ident(src[start..letters_end].to_string()));
            }
            continue;
        }
        if c.is_ascii_digit() {
            let start = i;
            while i < n && b[i].is_ascii_digit() {
                i += 1;
            }
            toks.push(Tok::Num(src[start..i].parse::<i64>().ok()));
            continue;
        }
        let next = if i + 1 < n { b[i + 1] } else { 0 };
        let (op, len): (&'static str, usize) = match c {
            b'<' => {
                if next == b'=' {
                    ("<=", 2)
                } else if next == b'>' {
                    ("<>", 2)
                } else {
                    ("<", 1)
                }
            }
            b'>' => {
                if next == b'=' {
                    (">=", 2)
                } else {
                    (">", 1)
                }
            }
            b'=' => ("=", 1),
            b'+' => ("+", 1),
            b'-' => ("-", 1),
            b'*' => ("*", 1),
            b'/' => ("/", 1),
            b'%' => ("%", 1),
            b'^' => ("^", 1),
            b'&' => ("&", 1),
            b'(' => ("(", 1),
            b')' => (")", 1),
            b',' => (",", 1),
            b':' => (":", 1),
            _ => return None,
        };
        toks.push(Tok::Op(op));
        i += len;
    }
    Some(toks)
}

// ------------------------------------------------------------------- parser

fn func_by_name(name: &str) -> Option<Func> {
    let up = name.to_ascii_uppercase();
    Some(match up.as_str() {
        "SUM" => Func::Sum,
        "MIN" => Func::Min,
        "MAX" => Func::Max,
        "COUNT" => Func::Count,
        "IF" => Func::If,
        "IFERROR" => Func::IfError,
        "AND" => Func::And,
        "OR" => Func::Or,
        "NOT" => Func::Not,
        "ABS" => Func::Abs,
        "LEN" => Func::Len,
        "UPPER" => Func::Upper,
        "MID" => Func::Mid,
        "TEXTJOIN" => Func::TextJoin,
        _ => return None,
    })
}

fn arity_ok(func: Func, n: usize) -> bool {
    match func {
        Func::Sum | Func::Min | Func::Max | Func::Count | Func::And | Func::Or => n >= 1,
        Func::If => n == 2 || n == 3,
        Func::IfError => n == 2,
        Func::Not | Func::Abs | Func::Len | Func::Upper => n == 1,
        Func::Mid => n == 3,
        Func::TextJoin => n >= 2,
    }
}

fn range_allowed(func: Func, idx: usize) -> bool {
    match func {
        Func::Sum | Func::Min | Func::Max | Func::Count => true,
        Func::TextJoin => idx >= 1,
        _ => false,
    }
}

struct Parser {
    toks: Vec<Tok>,
    pos: usize,
}

impl Parser {
    fn peek_op(&self) -> Option<&'static str> {
        match self.toks.get(self.pos) {
            Some(Tok::Op(o)) => Some(*o),
            _ => None,
        }
    }

    fn eat_op(&mut self, op: &str) -> bool {
        if self.peek_op() == Some(op) {
            self.pos += 1;
            true
        } else {
            false
        }
    }

    fn parse_cmp(&mut self) -> Option<Expr> {
        let mut left = self.parse_concat()?;
        loop {
            let op = match self.peek_op() {
                Some("=") => BinOp::Eq,
                Some("<>") => BinOp::Ne,
                Some("<") => BinOp::Lt,
                Some("<=") => BinOp::Le,
                Some(">") => BinOp::Gt,
                Some(">=") => BinOp::Ge,
                _ => break,
            };
            self.pos += 1;
            let right = self.parse_concat()?;
            left = Expr::Bin(op, Box::new(left), Box::new(right));
        }
        Some(left)
    }

    fn parse_concat(&mut self) -> Option<Expr> {
        let mut left = self.parse_add()?;
        while self.eat_op("&") {
            let right = self.parse_add()?;
            left = Expr::Bin(BinOp::Concat, Box::new(left), Box::new(right));
        }
        Some(left)
    }

    fn parse_add(&mut self) -> Option<Expr> {
        let mut left = self.parse_mul()?;
        loop {
            let op = match self.peek_op() {
                Some("+") => BinOp::Add,
                Some("-") => BinOp::Sub,
                _ => break,
            };
            self.pos += 1;
            let right = self.parse_mul()?;
            left = Expr::Bin(op, Box::new(left), Box::new(right));
        }
        Some(left)
    }

    fn parse_mul(&mut self) -> Option<Expr> {
        let mut left = self.parse_unary()?;
        loop {
            let op = match self.peek_op() {
                Some("*") => BinOp::Mul,
                Some("/") => BinOp::Div,
                Some("%") => BinOp::Mod,
                _ => break,
            };
            self.pos += 1;
            let right = self.parse_unary()?;
            left = Expr::Bin(op, Box::new(left), Box::new(right));
        }
        Some(left)
    }

    fn parse_unary(&mut self) -> Option<Expr> {
        if self.eat_op("-") {
            let e = self.parse_unary()?;
            return Some(Expr::Neg(Box::new(e)));
        }
        if self.eat_op("+") {
            let e = self.parse_unary()?;
            return Some(Expr::Plus(Box::new(e)));
        }
        self.parse_pow()
    }

    fn parse_pow(&mut self) -> Option<Expr> {
        let base = self.parse_primary()?;
        if self.eat_op("^") {
            let exp = self.parse_unary()?;
            return Some(Expr::Bin(BinOp::Pow, Box::new(base), Box::new(exp)));
        }
        Some(base)
    }

    fn parse_primary(&mut self) -> Option<Expr> {
        let tok = self.toks.get(self.pos)?.clone();
        self.pos += 1;
        match tok {
            Tok::Num(Some(n)) => Some(Expr::Lit(Value::Num(n))),
            Tok::Num(None) => Some(Expr::Lit(Value::Error(ErrKind::Num))),
            Tok::Str(s) => Some(Expr::Lit(Value::Text(s))),
            Tok::Cell(col, row) => Some(Expr::Cell(cell_id(col, row))),
            Tok::Ident(name) => {
                if self.eat_op("(") {
                    let func = func_by_name(&name)?;
                    let args = self.parse_args(func)?;
                    if !arity_ok(func, args.len()) {
                        return None;
                    }
                    Some(Expr::Call(func, args))
                } else if name.eq_ignore_ascii_case("TRUE") {
                    Some(Expr::Lit(Value::Bool(true)))
                } else if name.eq_ignore_ascii_case("FALSE") {
                    Some(Expr::Lit(Value::Bool(false)))
                } else {
                    None
                }
            }
            Tok::Op("(") => {
                let e = self.parse_cmp()?;
                if self.eat_op(")") {
                    Some(e)
                } else {
                    None
                }
            }
            _ => None,
        }
    }

    // Called after '(' has been consumed; consumes the closing ')'.
    fn parse_args(&mut self, func: Func) -> Option<Vec<Expr>> {
        let mut args = Vec::new();
        if self.eat_op(")") {
            return Some(args);
        }
        loop {
            let range = if range_allowed(func, args.len()) {
                self.range_at()
            } else {
                None
            };
            let arg = match range {
                Some((r1, c1, r2, c2)) => {
                    self.pos += 3;
                    Expr::Range(r1, c1, r2, c2)
                }
                None => self.parse_cmp()?,
            };
            args.push(arg);
            if self.eat_op(",") {
                continue;
            }
            if self.eat_op(")") {
                break;
            }
            return None;
        }
        Some(args)
    }

    // Cell ':' Cell followed by ',' or ')'. Returns normalized (r1, c1, r2, c2).
    fn range_at(&self) -> Option<(u16, u16, u16, u16)> {
        let t = &self.toks;
        let p = self.pos;
        match (t.get(p), t.get(p + 1), t.get(p + 2), t.get(p + 3)) {
            (
                Some(Tok::Cell(c1, r1)),
                Some(Tok::Op(":")),
                Some(Tok::Cell(c2, r2)),
                Some(Tok::Op(",")) | Some(Tok::Op(")")),
            ) => Some((
                min(*r1, *r2),
                min(*c1, *c2),
                max(*r1, *r2),
                max(*c1, *c2),
            )),
            _ => None,
        }
    }
}

fn parse_formula(src: &str) -> Option<Expr> {
    let toks = tokenize(src)?;
    let mut p = Parser { toks, pos: 0 };
    let e = p.parse_cmp()?;
    if p.pos != p.toks.len() {
        return None;
    }
    Some(e)
}

// ------------------------------------------------------------- evaluation

// Collects numeric items for SUM/MIN/MAX/COUNT in argument order.
// Err items are errors that must be passed on (only when !ignore_errors).
fn push_cell_item(items: &mut Vec<Result<i64, ErrKind>>, v: &Value, ignore: bool) {
    match v {
        Value::Num(n) => items.push(Ok(*n)),
        Value::Error(k) => {
            if !ignore {
                items.push(Err(*k));
            }
        }
        _ => {}
    }
}

fn push_expr_item(items: &mut Vec<Result<i64, ErrKind>>, v: &Value, ignore: bool) {
    match v {
        Value::Error(k) => {
            if !ignore {
                items.push(Err(*k));
            }
        }
        _ => match to_number(v) {
            Ok(n) => items.push(Ok(n)),
            Err(k) => {
                if !ignore {
                    items.push(Err(k));
                }
            }
        },
    }
}

impl Sheet {
    fn new() -> Sheet {
        Sheet {
            content: HashMap::new(),
            nonempty: BTreeSet::new(),
            memo: HashMap::new(),
            stack: Vec::new(),
            frame_low: Vec::new(),
        }
    }

    fn set_cell(&mut self, col: u16, row: u16, content: &str) {
        let id = cell_id(col, row);
        self.memo.clear();
        if content.is_empty() {
            self.content.remove(&id);
            self.nonempty.remove(&(row, col));
            return;
        }
        let c = if let Some(rest) = content.strip_prefix('=') {
            Content::Formula(parse_formula(rest).map(Rc::new))
        } else if is_whole(content) {
            match content.parse::<i64>() {
                Ok(n) => Content::Const(Value::Num(n)),
                Err(_) => Content::Const(Value::Error(ErrKind::Num)),
            }
        } else {
            Content::Const(Value::Text(content.to_string()))
        };
        self.content.insert(id, c);
        self.nonempty.insert((row, col));
    }

    fn value_of(&mut self, id: usize) -> Value {
        self.eval_cell(id).0
    }

    // Non-empty cells inside the rectangle, in row-major order.
    fn range_ids(&self, r1: u16, c1: u16, r2: u16, c2: u16) -> Vec<usize> {
        self.nonempty
            .range((r1, 0)..=(r2, u16::MAX))
            .filter(|&&(_, c)| c >= c1 && c <= c2)
            .map(|&(r, c)| cell_id(c, r))
            .collect()
    }

    // Value of a referenced cell, reporting the cycle depth it depends on
    // to the cell currently being evaluated.
    fn reference(&mut self, id: usize) -> Value {
        let (v, low) = self.eval_cell(id);
        if low != NONE {
            if let Some(f) = self.frame_low.last_mut() {
                if low < *f {
                    *f = low;
                }
            }
        }
        v
    }

    // Returns (value, low). low is NONE when the value does not depend on any
    // cell still being evaluated; otherwise it is the stack depth of the
    // lowest such cell (the value then is #CYCLE!).
    fn eval_cell(&mut self, id: usize) -> (Value, usize) {
        let expr: Rc<Expr> = match self.content.get(&id) {
            None => return (Value::Empty, NONE),
            Some(Content::Const(v)) => return (v.clone(), NONE),
            Some(Content::Formula(None)) => return (Value::Error(ErrKind::Syntax), NONE),
            Some(Content::Formula(Some(e))) => Rc::clone(e),
        };
        if let Some(slot) = self.memo.get(&id) {
            if slot.state == IN_PROGRESS {
                return (Value::Error(ErrKind::Cycle), slot.depth);
            }
            if slot.state == DONE {
                return (slot.value.clone(), NONE);
            }
            let root = slot.root;
            return match self.memo.get(&root) {
                Some(r) if r.state == IN_PROGRESS => (Value::Error(ErrKind::Cycle), r.depth),
                _ => (Value::Error(ErrKind::Cycle), NONE),
            };
        }

        let depth = self.stack.len();
        self.stack.push(id);
        self.frame_low.push(NONE);
        self.memo.insert(
            id,
            Slot {
                state: IN_PROGRESS,
                depth,
                root: 0,
                value: Value::Empty,
            },
        );
        let v = self.eval(&expr);
        let low = self.frame_low.pop().unwrap_or(NONE);
        self.stack.pop();

        if low <= depth {
            // This cell lies on a cycle.
            let value = Value::Error(ErrKind::Cycle);
            if low == depth {
                self.memo.insert(
                    id,
                    Slot {
                        state: DONE,
                        depth: 0,
                        root: 0,
                        value: value.clone(),
                    },
                );
                (value, NONE)
            } else {
                let root = self.stack[low];
                self.memo.insert(
                    id,
                    Slot {
                        state: TAINTED,
                        depth: 0,
                        root,
                        value: value.clone(),
                    },
                );
                (value, low)
            }
        } else {
            let value = match v {
                Value::Empty => Value::Num(0),
                other => other,
            };
            self.memo.insert(
                id,
                Slot {
                    state: DONE,
                    depth: 0,
                    root: 0,
                    value: value.clone(),
                },
            );
            (value, NONE)
        }
    }

    fn eval(&mut self, e: &Expr) -> Value {
        match e {
            Expr::Lit(v) => v.clone(),
            Expr::Cell(id) => self.reference(*id),
            Expr::Range(..) => Value::Error(ErrKind::Syntax),
            Expr::Neg(x) => {
                let v = self.eval(x);
                if matches!(v, Value::Error(_)) {
                    return v;
                }
                match to_number(&v) {
                    Ok(n) => match n.checked_neg() {
                        Some(m) => Value::Num(m),
                        None => Value::Error(ErrKind::Num),
                    },
                    Err(k) => Value::Error(k),
                }
            }
            Expr::Plus(x) => {
                let v = self.eval(x);
                match to_number(&v) {
                    Ok(n) => Value::Num(n),
                    Err(k) => Value::Error(k),
                }
            }
            Expr::Bin(op, a, b) => {
                let va = self.eval(a);
                let vb = self.eval(b);
                binop(*op, &va, &vb)
            }
            Expr::Call(f, args) => self.call(*f, args),
        }
    }

    // All arguments are evaluated; returns items in argument order.
    fn gather(&mut self, args: &[Expr], ignore_errors: bool) -> Vec<Result<i64, ErrKind>> {
        let mut items = Vec::new();
        for a in args {
            match a {
                Expr::Range(r1, c1, r2, c2) => {
                    let ids = self.range_ids(*r1, *c1, *r2, *c2);
                    for id in ids {
                        let v = self.reference(id);
                        push_cell_item(&mut items, &v, ignore_errors);
                    }
                }
                Expr::Cell(id) => {
                    let v = self.reference(*id);
                    push_cell_item(&mut items, &v, ignore_errors);
                }
                _ => {
                    let v = self.eval(a);
                    push_expr_item(&mut items, &v, ignore_errors);
                }
            }
        }
        items
    }

    fn call(&mut self, f: Func, args: &[Expr]) -> Value {
        match f {
            Func::Sum | Func::Min | Func::Max => {
                let items = self.gather(args, false);
                let mut nums: Vec<i64> = Vec::with_capacity(items.len());
                for item in items {
                    match item {
                        Ok(n) => nums.push(n),
                        Err(k) => return Value::Error(k),
                    }
                }
                match f {
                    Func::Sum => {
                        let total: i128 = nums.iter().map(|&n| n as i128).sum();
                        if total < i64::MIN as i128 || total > i64::MAX as i128 {
                            Value::Error(ErrKind::Num)
                        } else {
                            Value::Num(total as i64)
                        }
                    }
                    Func::Min => Value::Num(nums.iter().copied().min().unwrap_or(0)),
                    _ => Value::Num(nums.iter().copied().max().unwrap_or(0)),
                }
            }
            Func::Count => {
                let items = self.gather(args, true);
                let n = items.iter().filter(|r| r.is_ok()).count();
                Value::Num(n as i64)
            }
            Func::If => {
                let c = self.eval(&args[0]);
                match truth(&c) {
                    Err(k) => Value::Error(k),
                    Ok(true) => self.eval(&args[1]),
                    Ok(false) => {
                        if args.len() == 3 {
                            self.eval(&args[2])
                        } else {
                            Value::Bool(false)
                        }
                    }
                }
            }
            Func::IfError => {
                let x = self.eval(&args[0]);
                if matches!(x, Value::Error(_)) {
                    self.eval(&args[1])
                } else {
                    x
                }
            }
            Func::And => {
                for a in args {
                    let v = self.eval(a);
                    match truth(&v) {
                        Err(k) => return Value::Error(k),
                        Ok(false) => return Value::Bool(false),
                        Ok(true) => {}
                    }
                }
                Value::Bool(true)
            }
            Func::Or => {
                for a in args {
                    let v = self.eval(a);
                    match truth(&v) {
                        Err(k) => return Value::Error(k),
                        Ok(true) => return Value::Bool(true),
                        Ok(false) => {}
                    }
                }
                Value::Bool(false)
            }
            Func::Not => {
                let v = self.eval(&args[0]);
                match truth(&v) {
                    Ok(b) => Value::Bool(!b),
                    Err(k) => Value::Error(k),
                }
            }
            Func::Abs => {
                let v = self.eval(&args[0]);
                match to_number(&v) {
                    Ok(n) => match n.checked_abs() {
                        Some(m) => Value::Num(m),
                        None => Value::Error(ErrKind::Num),
                    },
                    Err(k) => Value::Error(k),
                }
            }
            Func::Len => {
                let v = self.eval(&args[0]);
                if let Some(k) = first_error(&[&v]) {
                    return Value::Error(k);
                }
                Value::Num(to_text(&v).chars().count() as i64)
            }
            Func::Upper => {
                let v = self.eval(&args[0]);
                if let Some(k) = first_error(&[&v]) {
                    return Value::Error(k);
                }
                Value::Text(to_text(&v).to_ascii_uppercase())
            }
            Func::Mid => {
                let vt = self.eval(&args[0]);
                let vs = self.eval(&args[1]);
                let vc = self.eval(&args[2]);
                if let Some(k) = first_error(&[&vt, &vs, &vc]) {
                    return Value::Error(k);
                }
                let s = to_text(&vt);
                let st = match to_number(&vs) {
                    Ok(n) => n,
                    Err(k) => return Value::Error(k),
                };
                let ct = match to_number(&vc) {
                    Ok(n) => n,
                    Err(k) => return Value::Error(k),
                };
                if st < 1 || ct < 0 {
                    return Value::Error(ErrKind::Value);
                }
                let out: String = s
                    .chars()
                    .skip((st - 1) as usize)
                    .take(ct as usize)
                    .collect();
                Value::Text(out)
            }
            Func::TextJoin => {
                let vsep = self.eval(&args[0]);
                let mut err: Option<ErrKind> = match &vsep {
                    Value::Error(k) => Some(*k),
                    _ => None,
                };
                let sep = to_text(&vsep);
                let mut parts: Vec<String> = Vec::new();
                for a in &args[1..] {
                    let vals: Vec<Value> = match a {
                        Expr::Range(r1, c1, r2, c2) => {
                            let ids = self.range_ids(*r1, *c1, *r2, *c2);
                            ids.into_iter().map(|id| self.reference(id)).collect()
                        }
                        Expr::Cell(id) => vec![self.reference(*id)],
                        _ => vec![self.eval(a)],
                    };
                    for v in vals {
                        match &v {
                            Value::Error(k) => {
                                if err.is_none() {
                                    err = Some(*k);
                                }
                            }
                            Value::Empty => {}
                            _ => parts.push(to_text(&v)),
                        }
                    }
                }
                match err {
                    Some(k) => Value::Error(k),
                    None => Value::Text(parts.join(sep.as_str())),
                }
            }
        }
    }
}

// ------------------------------------------------------------------- driver

fn run(input: &str) -> String {
    let mut sh = Sheet::new();
    let mut out = String::new();
    for line in input.lines() {
        if let Some(rest) = line.strip_prefix("SET ") {
            let (name, content) = match rest.find(' ') {
                Some(i) => (&rest[..i], &rest[i + 1..]),
                None => (rest, ""),
            };
            if let Some((col, row)) = parse_cell_name(name) {
                sh.set_cell(col, row, content);
            }
        } else if let Some(rest) = line.strip_prefix("GET ") {
            if let Some((col, row)) = parse_cell_name(rest.trim()) {
                let v = sh.value_of(cell_id(col, row));
                out.push_str(&to_text(&v));
                out.push('\n');
            }
        } else if line.trim() == "DUMP" {
            let keys: Vec<(u16, u16)> = sh.nonempty.iter().copied().collect();
            for (row, col) in keys {
                let v = sh.value_of(cell_id(col, row));
                out.push_str(&cell_name(col as usize, row as usize));
                out.push_str(": ");
                out.push_str(&to_text(&v));
                out.push('\n');
            }
        }
    }
    out
}

fn main() {
    // Deeply chained references recurse; use a large stack for the worker.
    let worker = std::thread::Builder::new()
        .stack_size(512 * 1024 * 1024)
        .spawn(|| {
            let mut buf: Vec<u8> = Vec::new();
            let _ = io::stdin().read_to_end(&mut buf);
            let input = String::from_utf8_lossy(&buf).into_owned();
            run(&input)
        })
        .expect("failed to spawn worker thread");
    let output = worker.join().expect("worker thread panicked");
    let stdout = io::stdout();
    let mut lock = stdout.lock();
    let _ = lock.write_all(output.as_bytes());
    let _ = lock.flush();
}
