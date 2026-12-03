use std::cmp::Ordering;
use std::io::{self, Read, Write};
use std::rc::Rc;

// ---------------------------------------------------------------- values

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Er {
    Num,
    Value,
    Div0,
    Syntax,
    Cycle,
}

impl Er {
    fn name(self) -> &'static str {
        match self {
            Er::Num => "#NUM!",
            Er::Value => "#VALUE!",
            Er::Div0 => "#DIV/0!",
            Er::Syntax => "#SYNTAX!",
            Er::Cycle => "#CYCLE!",
        }
    }
}

#[derive(Clone, Debug)]
enum Val {
    Empty,
    Num(i64),
    Text(String),
    Bool(bool),
    Err(Er),
}

fn show(v: &Val) -> String {
    match v {
        Val::Empty => String::new(),
        Val::Num(n) => n.to_string(),
        Val::Text(s) => s.clone(),
        Val::Bool(b) => {
            if *b {
                "TRUE".to_string()
            } else {
                "FALSE".to_string()
            }
        }
        Val::Err(e) => e.name().to_string(),
    }
}

/// Optional minus sign followed by one or more ASCII digits.
fn is_int_form(s: &str) -> bool {
    let t = s.strip_prefix('-').unwrap_or(s);
    !t.is_empty() && t.bytes().all(|b| b.is_ascii_digit())
}

fn to_num(v: &Val) -> Result<i64, Er> {
    match v {
        Val::Empty => Ok(0),
        Val::Num(n) => Ok(*n),
        Val::Bool(b) => Ok(if *b { 1 } else { 0 }),
        Val::Text(s) => {
            if is_int_form(s) {
                s.parse::<i64>().map_err(|_| Er::Num)
            } else {
                Err(Er::Value)
            }
        }
        Val::Err(e) => Err(*e),
    }
}

fn to_text(v: &Val) -> Result<String, Er> {
    match v {
        Val::Empty => Ok(String::new()),
        Val::Num(n) => Ok(n.to_string()),
        Val::Text(s) => Ok(s.clone()),
        Val::Bool(b) => Ok(if *b { "TRUE".to_string() } else { "FALSE".to_string() }),
        Val::Err(e) => Err(*e),
    }
}

fn to_truth(v: &Val) -> Result<bool, Er> {
    match v {
        Val::Empty => Ok(false),
        Val::Num(n) => Ok(*n != 0),
        Val::Bool(b) => Ok(*b),
        Val::Text(_) => Err(Er::Value),
        Val::Err(e) => Err(*e),
    }
}

fn fit(x: i128) -> Result<i64, Er> {
    if x < i64::MIN as i128 || x > i64::MAX as i128 {
        Err(Er::Num)
    } else {
        Ok(x as i64)
    }
}

fn rank(v: &Val) -> u8 {
    match v {
        Val::Num(_) => 0,
        Val::Text(_) => 1,
        Val::Bool(_) => 2,
        _ => 3,
    }
}

/// Ordering of two non-error values, following the empty-value rules.
fn cmp_vals(a: &Val, b: &Val) -> Ordering {
    match (a, b) {
        (Val::Empty, Val::Empty) => Ordering::Equal,
        (Val::Empty, Val::Num(y)) => 0i64.cmp(y),
        (Val::Num(x), Val::Empty) => x.cmp(&0),
        (Val::Empty, Val::Text(y)) => "".cmp(y.as_str()),
        (Val::Text(x), Val::Empty) => x.as_str().cmp(""),
        (Val::Empty, Val::Bool(y)) => false.cmp(y),
        (Val::Bool(x), Val::Empty) => x.cmp(&false),
        (Val::Num(x), Val::Num(y)) => x.cmp(y),
        (Val::Text(x), Val::Text(y)) => x.cmp(y),
        (Val::Bool(x), Val::Bool(y)) => x.cmp(y),
        _ => rank(a).cmp(&rank(b)),
    }
}

fn compare(op: Op, ord: Ordering) -> bool {
    match op {
        Op::Eq => ord == Ordering::Equal,
        Op::Ne => ord != Ordering::Equal,
        Op::Lt => ord == Ordering::Less,
        Op::Le => ord != Ordering::Greater,
        Op::Gt => ord == Ordering::Greater,
        Op::Ge => ord != Ordering::Less,
        _ => false,
    }
}

/// Floor division on exact integers (b != 0).
fn floor_div(a: i128, b: i128) -> i128 {
    let q = a / b;
    let r = a % b;
    if r != 0 && ((r < 0) != (b < 0)) {
        q - 1
    } else {
        q
    }
}

fn arith(op: Op, x: i64, y: i64) -> Val {
    let (a, b) = (x as i128, y as i128);
    let r = match op {
        Op::Add => fit(a + b),
        Op::Sub => fit(a - b),
        Op::Mul => fit(a * b),
        Op::Div => {
            if y == 0 {
                Err(Er::Div0)
            } else {
                fit(floor_div(a, b))
            }
        }
        Op::Mod => {
            if y == 0 {
                Err(Er::Div0)
            } else {
                fit(a - b * floor_div(a, b))
            }
        }
        _ => Err(Er::Value),
    };
    match r {
        Ok(n) => Val::Num(n),
        Err(e) => Val::Err(e),
    }
}

fn ipow(b: i64, e: i64) -> Result<i64, Er> {
    if e < 0 {
        return Err(Er::Num);
    }
    if b == 0 {
        return Ok(if e == 0 { 1 } else { 0 });
    }
    if b == 1 {
        return Ok(1);
    }
    if b == -1 {
        return Ok(if e % 2 == 0 { 1 } else { -1 });
    }
    if e >= 64 {
        return Err(Er::Num);
    }
    let mut r: i128 = 1;
    for _ in 0..e {
        r *= b as i128;
        if r > i64::MAX as i128 || r < i64::MIN as i128 {
            return Err(Er::Num);
        }
    }
    Ok(r as i64)
}

/// Both operands: leftmost error wins, then conversion to numbers.
fn two_nums(x: &Val, y: &Val) -> Result<(i64, i64), Er> {
    if let Val::Err(e) = x {
        return Err(*e);
    }
    if let Val::Err(e) = y {
        return Err(*e);
    }
    Ok((to_num(x)?, to_num(y)?))
}

fn binop(op: Op, x: &Val, y: &Val) -> Val {
    if let Val::Err(e) = x {
        return Val::Err(*e);
    }
    if let Val::Err(e) = y {
        return Val::Err(*e);
    }
    match op {
        Op::Cat => {
            let mut s = to_text(x).unwrap_or_default();
            s.push_str(&to_text(y).unwrap_or_default());
            Val::Text(s)
        }
        Op::Eq | Op::Ne | Op::Lt | Op::Le | Op::Gt | Op::Ge => {
            Val::Bool(compare(op, cmp_vals(x, y)))
        }
        _ => match two_nums(x, y) {
            Ok((p, q)) => arith(op, p, q),
            Err(e) => Val::Err(e),
        },
    }
}

// ---------------------------------------------------------------- cells

/// Cell key: row * 1000 + column (both 1-based). Ordering is row-major.
fn cell_key(name: &str) -> Option<u32> {
    let b = name.as_bytes();
    let mut l = 0;
    while l < b.len() && b[l].is_ascii_uppercase() {
        l += 1;
    }
    if l == 0 || l > 2 {
        return None;
    }
    let digits = &b[l..];
    if digits.is_empty()
        || digits.len() > 3
        || digits[0] == b'0'
        || !digits.iter().all(|c| c.is_ascii_digit())
    {
        return None;
    }
    let mut row: u32 = 0;
    for &c in digits {
        row = row * 10 + (c - b'0') as u32;
    }
    let col = if l == 1 {
        (b[0] - b'A' + 1) as u32
    } else {
        (b[0] - b'A' + 1) as u32 * 26 + (b[1] - b'A' + 1) as u32
    };
    Some(row * 1000 + col)
}

fn col_name(c: u32) -> String {
    if c <= 26 {
        ((b'A' + (c - 1) as u8) as char).to_string()
    } else {
        let f = (c - 1) / 26;
        let s = c - f * 26;
        format!(
            "{}{}",
            (b'A' + (f - 1) as u8) as char,
            (b'A' + (s - 1) as u8) as char
        )
    }
}

fn cell_name(key: u32) -> String {
    format!("{}{}", col_name(key % 1000), key / 1000)
}

/// Dense index of a cell: rows 1..=999, columns 1..=702.
fn slot(key: u32) -> usize {
    (key / 1000 - 1) as usize * 702 + (key % 1000 - 1) as usize
}

const SLOTS: usize = 999 * 702;

enum Content {
    Val(Val),
    Formula(Expr),
    Bad,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Op {
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Cat,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
}

#[derive(Clone, Copy, PartialEq, Eq)]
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
    Lit(Val),
    Cell(u32),
    Neg(Box<Expr>),
    Pos(Box<Expr>),
    Pow(Box<Expr>, Box<Expr>),
    Bin(Op, Box<Expr>, Box<Expr>),
    Call(Func, Vec<Arg>),
}

enum Arg {
    E(Expr),
    /// A bare cell name as an argument (only numbers are used by aggregates).
    Cell(u32),
    /// A range: first row, last row, first column, last column (normalised).
    Range(u32, u32, u32, u32),
}

/// Running state for SUM, MIN, MAX and COUNT.
struct Acc {
    /// First error value met (cell or expression argument), in argument order.
    err: Option<Er>,
    /// First conversion error of an expression argument.
    conv: Option<Er>,
    total: i128,
    count: i64,
    min: Option<i64>,
    max: Option<i64>,
}

impl Acc {
    fn new() -> Acc {
        Acc {
            err: None,
            conv: None,
            total: 0,
            count: 0,
            min: None,
            max: None,
        }
    }

    fn num(&mut self, n: i64) {
        self.total += n as i128;
        self.count += 1;
        self.min = Some(self.min.map_or(n, |m| m.min(n)));
        self.max = Some(self.max.map_or(n, |m| m.max(n)));
    }

    /// A value found in a range or given as a bare cell name: only numbers are used.
    fn push_c(&mut self, v: &Val) {
        match v {
            Val::Num(n) => self.num(*n),
            Val::Err(e) => {
                if self.err.is_none() {
                    self.err = Some(*e);
                }
            }
            _ => {}
        }
    }

    /// An expression argument: turned into a number like arithmetic does.
    fn push_s(&mut self, v: &Val) {
        match to_num(v) {
            Ok(n) => self.num(n),
            Err(e) => {
                let slot = if let Val::Err(_) = v {
                    &mut self.err
                } else {
                    &mut self.conv
                };
                if slot.is_none() {
                    *slot = Some(e);
                }
            }
        }
    }

    fn finish(&self, f: Func) -> Val {
        if f == Func::Count {
            return Val::Num(self.count);
        }
        if let Some(e) = self.err {
            return Val::Err(e);
        }
        if let Some(e) = self.conv {
            return Val::Err(e);
        }
        match f {
            Func::Sum => match fit(self.total) {
                Ok(n) => Val::Num(n),
                Err(e) => Val::Err(e),
            },
            Func::Min => Val::Num(self.min.unwrap_or(0)),
            _ => Val::Num(self.max.unwrap_or(0)),
        }
    }
}

struct Sheet {
    /// Keys of non-empty cells, sorted (row-major).
    keys: Vec<u32>,
    content: Vec<Option<Rc<Content>>>,
    /// Bumped on every SET; cached values with an older stamp are stale.
    generation: u32,
    cache_gen: Vec<u32>,
    cache_val: Vec<Val>,
    /// For cells being evaluated: stack position + 1, or 0.
    inprog: Vec<u32>,
    /// One flag per cell being evaluated (parallel to the evaluation stack).
    cyc: Vec<bool>,
}

impl Sheet {
    fn new() -> Sheet {
        Sheet {
            keys: Vec::new(),
            content: vec![None; SLOTS],
            generation: 1,
            cache_gen: vec![0; SLOTS],
            cache_val: vec![Val::Empty; SLOTS],
            inprog: vec![0; SLOTS],
            cyc: Vec::new(),
        }
    }

    fn set(&mut self, key: u32, text: &str) {
        self.generation += 1;
        let s = slot(key);
        if text.is_empty() {
            if self.content[s].take().is_some() {
                if let Ok(p) = self.keys.binary_search(&key) {
                    self.keys.remove(p);
                }
            }
            return;
        }
        let c = if let Some(body) = text.strip_prefix('=') {
            match parse_formula(body) {
                Some(e) => Content::Formula(e),
                None => Content::Bad,
            }
        } else if is_int_form(text) {
            match text.parse::<i64>() {
                Ok(n) => Content::Val(Val::Num(n)),
                Err(_) => Content::Val(Val::Err(Er::Num)),
            }
        } else {
            Content::Val(Val::Text(text.to_string()))
        };
        if self.content[s].is_none() {
            let p = self.keys.partition_point(|&k| k < key);
            self.keys.insert(p, key);
        }
        self.content[s] = Some(Rc::new(c));
    }

    /// Value of a cell, evaluating (and caching) it if needed.
    fn cell(&mut self, key: u32) -> Val {
        let s = slot(key);
        if self.cache_gen[s] == self.generation {
            return self.cache_val[s].clone();
        }
        if self.inprog[s] != 0 {
            // Every cell from the reused one up to the top of the stack is on a cycle.
            let pos = (self.inprog[s] - 1) as usize;
            for f in &mut self.cyc[pos..] {
                *f = true;
            }
            return Val::Err(Er::Cycle);
        }
        let content = match &self.content[s] {
            Some(c) => Rc::clone(c),
            None => return Val::Empty,
        };
        let v = match &*content {
            Content::Val(v) => v.clone(),
            Content::Bad => Val::Err(Er::Syntax),
            Content::Formula(e) => {
                let pos = self.cyc.len();
                self.cyc.push(false);
                self.inprog[s] = pos as u32 + 1;
                let mut v = self.eval(e);
                self.inprog[s] = 0;
                let flagged = self.cyc.pop().unwrap_or(false);
                if flagged {
                    v = Val::Err(Er::Cycle);
                } else if let Val::Empty = v {
                    v = Val::Num(0);
                }
                v
            }
        };
        self.cache_gen[s] = self.generation;
        self.cache_val[s] = v.clone();
        v
    }

    fn eval(&mut self, e: &Expr) -> Val {
        match e {
            Expr::Lit(v) => v.clone(),
            Expr::Cell(k) => self.cell(*k),
            Expr::Neg(x) => {
                let v = self.eval(x);
                match to_num(&v) {
                    Ok(n) => match fit(-(n as i128)) {
                        Ok(r) => Val::Num(r),
                        Err(e) => Val::Err(e),
                    },
                    Err(e) => Val::Err(e),
                }
            }
            Expr::Pos(x) => {
                let v = self.eval(x);
                match to_num(&v) {
                    Ok(n) => Val::Num(n),
                    Err(e) => Val::Err(e),
                }
            }
            Expr::Pow(a, b) => {
                let x = self.eval(a);
                let y = self.eval(b);
                match two_nums(&x, &y) {
                    Ok((p, q)) => match ipow(p, q) {
                        Ok(r) => Val::Num(r),
                        Err(e) => Val::Err(e),
                    },
                    Err(e) => Val::Err(e),
                }
            }
            Expr::Bin(op, a, b) => {
                let x = self.eval(a);
                let y = self.eval(b);
                binop(*op, &x, &y)
            }
            Expr::Call(f, args) => self.call(*f, args),
        }
    }

    fn arg_val(&mut self, a: &Arg) -> Val {
        match a {
            Arg::E(e) => self.eval(e),
            Arg::Cell(k) => self.cell(*k),
            Arg::Range(..) => Val::Err(Er::Syntax),
        }
    }

    /// Every value of the arguments, in order (ranges expand to their non-empty cells).
    fn collect_vals(&mut self, args: &[Arg]) -> Vec<Val> {
        let mut out = Vec::new();
        for a in args {
            match a {
                Arg::E(e) => {
                    let v = self.eval(e);
                    out.push(v);
                }
                Arg::Cell(k) => {
                    let v = self.cell(*k);
                    out.push(v);
                }
                Arg::Range(r1, r2, c1, c2) => {
                    let (r1, r2, c1, c2) = (*r1, *r2, *c1, *c2);
                    let lo = r1 * 1000 + c1;
                    let hi = r2 * 1000 + c2;
                    let mut i = self.keys.partition_point(|&k| k < lo);
                    while i < self.keys.len() {
                        let k = self.keys[i];
                        if k > hi {
                            break;
                        }
                        i += 1;
                        let col = k % 1000;
                        if col < c1 || col > c2 {
                            continue;
                        }
                        let v = self.cell(k);
                        out.push(v);
                    }
                }
            }
        }
        out
    }

    fn aggregate(&mut self, f: Func, args: &[Arg]) -> Val {
        let mut acc = Acc::new();
        for a in args {
            match a {
                Arg::E(e) => {
                    let v = self.eval(e);
                    acc.push_s(&v);
                }
                Arg::Cell(k) => {
                    let v = self.cell(*k);
                    acc.push_c(&v);
                }
                Arg::Range(r1, r2, c1, c2) => {
                    let (r1, r2, c1, c2) = (*r1, *r2, *c1, *c2);
                    let lo = r1 * 1000 + c1;
                    let hi = r2 * 1000 + c2;
                    let mut i = self.keys.partition_point(|&k| k < lo);
                    while i < self.keys.len() {
                        let k = self.keys[i];
                        if k > hi {
                            break;
                        }
                        i += 1;
                        let col = k % 1000;
                        if col < c1 || col > c2 {
                            continue;
                        }
                        let s = slot(k);
                        if self.cache_gen[s] == self.generation {
                            acc.push_c(&self.cache_val[s]);
                        } else {
                            let v = self.cell(k);
                            acc.push_c(&v);
                        }
                    }
                }
            }
        }
        acc.finish(f)
    }

    fn call(&mut self, f: Func, args: &[Arg]) -> Val {
        match f {
            Func::If => {
                let c = self.arg_val(&args[0]);
                match to_truth(&c) {
                    Err(e) => Val::Err(e),
                    Ok(true) => self.arg_val(&args[1]),
                    Ok(false) => {
                        if args.len() == 3 {
                            self.arg_val(&args[2])
                        } else {
                            Val::Bool(false)
                        }
                    }
                }
            }
            Func::IfError => {
                let x = self.arg_val(&args[0]);
                if let Val::Err(_) = x {
                    self.arg_val(&args[1])
                } else {
                    x
                }
            }
            Func::And | Func::Or => {
                let is_and = f == Func::And;
                for a in args {
                    let v = self.arg_val(a);
                    match to_truth(&v) {
                        Err(e) => return Val::Err(e),
                        Ok(t) => {
                            if is_and && !t {
                                return Val::Bool(false);
                            }
                            if !is_and && t {
                                return Val::Bool(true);
                            }
                        }
                    }
                }
                Val::Bool(is_and)
            }
            Func::Not => {
                let v = self.arg_val(&args[0]);
                match to_truth(&v) {
                    Ok(t) => Val::Bool(!t),
                    Err(e) => Val::Err(e),
                }
            }
            Func::Abs => {
                let v = self.arg_val(&args[0]);
                match to_num(&v) {
                    Ok(n) => match fit((n as i128).abs()) {
                        Ok(r) => Val::Num(r),
                        Err(e) => Val::Err(e),
                    },
                    Err(e) => Val::Err(e),
                }
            }
            Func::Len => {
                let v = self.arg_val(&args[0]);
                match to_text(&v) {
                    Ok(s) => Val::Num(s.chars().count() as i64),
                    Err(e) => Val::Err(e),
                }
            }
            Func::Upper => {
                let v = self.arg_val(&args[0]);
                match to_text(&v) {
                    Ok(s) => Val::Text(s.to_ascii_uppercase()),
                    Err(e) => Val::Err(e),
                }
            }
            Func::Mid => {
                let t = self.arg_val(&args[0]);
                let s = self.arg_val(&args[1]);
                let c = self.arg_val(&args[2]);
                for v in [&t, &s, &c] {
                    if let Val::Err(e) = v {
                        return Val::Err(*e);
                    }
                }
                let text = match to_text(&t) {
                    Ok(x) => x,
                    Err(e) => return Val::Err(e),
                };
                let start = match to_num(&s) {
                    Ok(x) => x,
                    Err(e) => return Val::Err(e),
                };
                let count = match to_num(&c) {
                    Ok(x) => x,
                    Err(e) => return Val::Err(e),
                };
                if start < 1 || count < 0 {
                    return Val::Err(Er::Value);
                }
                let res: String = text
                    .chars()
                    .skip((start - 1) as usize)
                    .take(count as usize)
                    .collect();
                Val::Text(res)
            }
            Func::Sum | Func::Min | Func::Max | Func::Count => self.aggregate(f, args),
            Func::TextJoin => {
                let sep = self.arg_val(&args[0]);
                let vals = self.collect_vals(&args[1..]);
                if let Val::Err(e) = sep {
                    return Val::Err(e);
                }
                for v in &vals {
                    if let Val::Err(e) = v {
                        return Val::Err(*e);
                    }
                }
                let sep_s = to_text(&sep).unwrap_or_default();
                let mut parts: Vec<String> = Vec::new();
                for v in &vals {
                    if let Val::Empty = v {
                        continue;
                    }
                    parts.push(to_text(v).unwrap_or_default());
                }
                Val::Text(parts.join(sep_s.as_str()))
            }
        }
    }
}

// ---------------------------------------------------------------- parsing

#[derive(Clone, PartialEq, Debug)]
enum Tok {
    Num(String),
    Str(String),
    Id(String),
    Op(&'static str),
}

fn tokenize(s: &str) -> Option<Vec<Tok>> {
    let cs: Vec<char> = s.chars().collect();
    let n = cs.len();
    let mut i = 0;
    let mut out = Vec::new();
    while i < n {
        let c = cs[i];
        if c == ' ' {
            i += 1;
        } else if c.is_ascii_digit() {
            let st = i;
            while i < n && cs[i].is_ascii_digit() {
                i += 1;
            }
            out.push(Tok::Num(cs[st..i].iter().collect()));
        } else if c.is_ascii_alphabetic() {
            let st = i;
            while i < n && cs[i].is_ascii_alphanumeric() {
                i += 1;
            }
            out.push(Tok::Id(cs[st..i].iter().collect()));
        } else if c == '"' {
            i += 1;
            let mut t = String::new();
            loop {
                if i >= n {
                    return None;
                }
                if cs[i] == '"' {
                    if i + 1 < n && cs[i + 1] == '"' {
                        t.push('"');
                        i += 2;
                    } else {
                        i += 1;
                        break;
                    }
                } else {
                    t.push(cs[i]);
                    i += 1;
                }
            }
            out.push(Tok::Str(t));
        } else {
            let two = if i + 1 < n { Some(cs[i + 1]) } else { None };
            let (op, len): (&'static str, usize) = match c {
                '<' => match two {
                    Some('=') => ("<=", 2),
                    Some('>') => ("<>", 2),
                    _ => ("<", 1),
                },
                '>' => {
                    if two == Some('=') {
                        (">=", 2)
                    } else {
                        (">", 1)
                    }
                }
                '=' => ("=", 1),
                '+' => ("+", 1),
                '-' => ("-", 1),
                '*' => ("*", 1),
                '/' => ("/", 1),
                '%' => ("%", 1),
                '^' => ("^", 1),
                '&' => ("&", 1),
                '(' => ("(", 1),
                ')' => (")", 1),
                ',' => (",", 1),
                ':' => (":", 1),
                _ => return None,
            };
            out.push(Tok::Op(op));
            i += len;
        }
    }
    Some(out)
}

type R<T> = Result<T, ()>;

struct Parser {
    t: Vec<Tok>,
    i: usize,
}

impl Parser {
    fn cur_op(&self) -> Option<&'static str> {
        self.op_at(self.i)
    }

    fn op_at(&self, j: usize) -> Option<&'static str> {
        match self.t.get(j) {
            Some(Tok::Op(o)) => Some(*o),
            _ => None,
        }
    }

    fn cell_at(&self, j: usize) -> Option<u32> {
        match self.t.get(j) {
            Some(Tok::Id(s)) => cell_key(s),
            _ => None,
        }
    }

    fn expr(&mut self) -> R<Expr> {
        let mut l = self.concat()?;
        loop {
            let op = match self.cur_op() {
                Some("=") => Op::Eq,
                Some("<>") => Op::Ne,
                Some("<") => Op::Lt,
                Some("<=") => Op::Le,
                Some(">") => Op::Gt,
                Some(">=") => Op::Ge,
                _ => break,
            };
            self.i += 1;
            let r = self.concat()?;
            l = Expr::Bin(op, Box::new(l), Box::new(r));
        }
        Ok(l)
    }

    fn concat(&mut self) -> R<Expr> {
        let mut l = self.add()?;
        while self.cur_op() == Some("&") {
            self.i += 1;
            let r = self.add()?;
            l = Expr::Bin(Op::Cat, Box::new(l), Box::new(r));
        }
        Ok(l)
    }

    fn add(&mut self) -> R<Expr> {
        let mut l = self.mul()?;
        loop {
            let op = match self.cur_op() {
                Some("+") => Op::Add,
                Some("-") => Op::Sub,
                _ => break,
            };
            self.i += 1;
            let r = self.mul()?;
            l = Expr::Bin(op, Box::new(l), Box::new(r));
        }
        Ok(l)
    }

    fn mul(&mut self) -> R<Expr> {
        let mut l = self.sign()?;
        loop {
            let op = match self.cur_op() {
                Some("*") => Op::Mul,
                Some("/") => Op::Div,
                Some("%") => Op::Mod,
                _ => break,
            };
            self.i += 1;
            let r = self.sign()?;
            l = Expr::Bin(op, Box::new(l), Box::new(r));
        }
        Ok(l)
    }

    fn sign(&mut self) -> R<Expr> {
        match self.cur_op() {
            Some("-") => {
                self.i += 1;
                Ok(Expr::Neg(Box::new(self.sign()?)))
            }
            Some("+") => {
                self.i += 1;
                Ok(Expr::Pos(Box::new(self.sign()?)))
            }
            _ => self.pow(),
        }
    }

    fn pow(&mut self) -> R<Expr> {
        let b = self.primary()?;
        if self.cur_op() == Some("^") {
            self.i += 1;
            let e = self.sign()?;
            Ok(Expr::Pow(Box::new(b), Box::new(e)))
        } else {
            Ok(b)
        }
    }

    fn primary(&mut self) -> R<Expr> {
        let tok = match self.t.get(self.i) {
            Some(t) => t.clone(),
            None => return Err(()),
        };
        self.i += 1;
        match tok {
            Tok::Num(s) => Ok(Expr::Lit(match s.parse::<i64>() {
                Ok(n) => Val::Num(n),
                Err(_) => Val::Err(Er::Num),
            })),
            Tok::Str(s) => Ok(Expr::Lit(Val::Text(s))),
            Tok::Op("(") => {
                let e = self.expr()?;
                if self.cur_op() == Some(")") {
                    self.i += 1;
                    Ok(e)
                } else {
                    Err(())
                }
            }
            Tok::Op(_) => Err(()),
            Tok::Id(name) => {
                if self.cur_op() == Some("(") {
                    self.i += 1;
                    return self.call(&name);
                }
                let up = name.to_ascii_uppercase();
                if up == "TRUE" {
                    return Ok(Expr::Lit(Val::Bool(true)));
                }
                if up == "FALSE" {
                    return Ok(Expr::Lit(Val::Bool(false)));
                }
                match cell_key(&name) {
                    Some(k) => {
                        // A range is only allowed as a whole function argument.
                        if self.cur_op() == Some(":") {
                            return Err(());
                        }
                        Ok(Expr::Cell(k))
                    }
                    None => Err(()),
                }
            }
        }
    }

    /// One argument. `range_ok` says whether a range may stand here.
    fn arg(&mut self, range_ok: bool) -> R<Arg> {
        if range_ok {
            if let (Some(a), Some(":"), Some(b)) = (
                self.cell_at(self.i),
                self.op_at(self.i + 1),
                self.cell_at(self.i + 2),
            ) {
                if matches!(self.op_at(self.i + 3), Some(",") | Some(")")) {
                    self.i += 3;
                    let (ra, ca) = (a / 1000, a % 1000);
                    let (rb, cb) = (b / 1000, b % 1000);
                    return Ok(Arg::Range(ra.min(rb), ra.max(rb), ca.min(cb), ca.max(cb)));
                }
            }
        }
        if let Some(k) = self.cell_at(self.i) {
            if matches!(self.op_at(self.i + 1), Some(",") | Some(")")) {
                self.i += 1;
                return Ok(Arg::Cell(k));
            }
        }
        Ok(Arg::E(self.expr()?))
    }

    /// Function call; the opening parenthesis has been consumed.
    fn call(&mut self, name: &str) -> R<Expr> {
        let f = match name.to_ascii_uppercase().as_str() {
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
            _ => return Err(()),
        };
        let mut args: Vec<Arg> = Vec::new();
        if self.cur_op() == Some(")") {
            self.i += 1;
        } else {
            loop {
                let range_ok = match f {
                    Func::Sum | Func::Min | Func::Max | Func::Count => true,
                    Func::TextJoin => !args.is_empty(),
                    _ => false,
                };
                let a = self.arg(range_ok)?;
                args.push(a);
                match self.cur_op() {
                    Some(",") => self.i += 1,
                    Some(")") => {
                        self.i += 1;
                        break;
                    }
                    _ => return Err(()),
                }
            }
        }
        let n = args.len();
        let ok = match f {
            Func::Sum | Func::Min | Func::Max | Func::Count => n >= 1,
            Func::If => n == 2 || n == 3,
            Func::IfError => n == 2,
            Func::And | Func::Or => n >= 1,
            Func::Not | Func::Abs | Func::Len | Func::Upper => n == 1,
            Func::Mid => n == 3,
            Func::TextJoin => n >= 2,
        };
        if !ok {
            return Err(());
        }
        Ok(Expr::Call(f, args))
    }
}

fn parse_formula(body: &str) -> Option<Expr> {
    let t = tokenize(body)?;
    if t.is_empty() {
        return None;
    }
    let mut p = Parser { t, i: 0 };
    let e = p.expr().ok()?;
    if p.i != p.t.len() {
        return None;
    }
    Some(e)
}

// ---------------------------------------------------------------- driver

fn run() {
    let mut buf = Vec::new();
    io::stdin().read_to_end(&mut buf).unwrap();
    let input = String::from_utf8_lossy(&buf);

    let mut sh = Sheet::new();
    let mut out = String::new();

    for line in input.lines() {
        let (cmd, rest) = match line.find(' ') {
            Some(p) => (&line[..p], &line[p + 1..]),
            None => (line, ""),
        };
        match cmd {
            "SET" => {
                let (name, body) = match rest.find(' ') {
                    Some(p) => (&rest[..p], &rest[p + 1..]),
                    None => (rest, ""),
                };
                if let Some(k) = cell_key(name) {
                    sh.set(k, body);
                }
            }
            "GET" => {
                if let Some(k) = cell_key(rest.trim()) {
                    let v = sh.cell(k);
                    out.push_str(&show(&v));
                    out.push('\n');
                }
            }
            "DUMP" => {
                let keys = sh.keys.clone();
                for k in keys {
                    let v = sh.cell(k);
                    out.push_str(&cell_name(k));
                    out.push_str(": ");
                    out.push_str(&show(&v));
                    out.push('\n');
                }
            }
            _ => {}
        }
    }

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    let _ = lock.write_all(out.as_bytes());
    let _ = lock.flush();
}

fn main() {
    // Deeply chained references recurse once per cell; use a large stack.
    let h = std::thread::Builder::new()
        .stack_size(256 << 20)
        .spawn(run)
        .unwrap();
    h.join().unwrap();
}
