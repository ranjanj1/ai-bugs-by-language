use std::cmp::Ordering;
use std::collections::{HashMap, HashSet};
use std::io::{self, Read, Write};

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
enum Kind {
    Syntax,
    Name,
    Value,
}

impl Kind {
    fn name(self) -> &'static str {
        match self {
            Kind::Syntax => "SYNTAX",
            Kind::Name => "NAME",
            Kind::Value => "VALUE",
        }
    }
}

type R<T> = Result<T, Kind>;

#[derive(Clone, Debug, PartialEq, Eq, Hash)]
enum Value {
    Null,
    Int(i64),
    Text(String),
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum BinOp {
    Add,
    Sub,
    Mul,
    Div,
    Rem,
    Cat,
    Equal,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    And,
    Or,
}

#[derive(Clone, Debug, PartialEq)]
enum Expr {
    Lit(Value),
    Col(Option<String>, String),
    Paren(Box<Expr>),
    Neg(Box<Expr>),
    Not(Box<Expr>),
    Bin(BinOp, Box<Expr>, Box<Expr>),
    IsNull(Box<Expr>, bool),
    In(Box<Expr>, Vec<Expr>, bool),
    Between(Box<Expr>, Box<Expr>, Box<Expr>, bool),
    Like(Box<Expr>, Box<Expr>, bool),
    Case(Vec<(Expr, Expr)>, Option<Box<Expr>>),
    Func(String, Vec<Expr>),
    Agg(String, bool, Option<Box<Expr>>),
}

#[derive(Clone, Debug, PartialEq)]
struct Item {
    e: Expr,
    alias: Option<String>,
}

#[derive(Clone, Debug)]
enum Tok {
    Id(String),
    Num(String),
    Str(String),
    P(String),
}

struct Table {
    cols: Vec<String>,
    rows: Vec<Vec<Value>>,
}

struct Src {
    alias: String,
    cols: Vec<String>,
    off: usize,
}

struct FromItem {
    table: String,
    alias: String,
    left: bool,
    on: Option<Expr>,
}

struct Select {
    distinct: bool,
    items: Option<Vec<Item>>,
    from: Vec<FromItem>,
    where_: Option<Expr>,
    group: Vec<Expr>,
    having: Option<Expr>,
    order: Vec<(Expr, bool)>,
    limit: Option<(usize, usize)>,
}

enum KeyK<'a> {
    Item(usize),
    Ex(&'a Expr),
}

const RESERVED: &[&str] = &[
    "SELECT", "DISTINCT", "FROM", "WHERE", "GROUP", "BY", "HAVING", "ORDER", "LIMIT", "OFFSET",
    "AS", "JOIN", "LEFT", "ON", "AND", "OR", "NOT", "IS", "NULL", "IN", "BETWEEN", "LIKE", "CASE",
    "WHEN", "THEN", "ELSE", "END", "ASC", "DESC", "VALUES", "TABLE", "INSERT",
];

fn is_reserved(s: &str) -> bool {
    RESERVED.iter().any(|k| s.eq_ignore_ascii_case(k))
}

fn lex(s: &str) -> R<Vec<Tok>> {
    let c: Vec<char> = s.chars().collect();
    let mut i = 0usize;
    let mut out = Vec::new();
    while i < c.len() {
        let ch = c[i];
        if ch.is_whitespace() {
            i += 1;
        } else if ch.is_ascii_alphabetic() {
            let st = i;
            while i < c.len() && (c[i].is_ascii_alphanumeric() || c[i] == '_') {
                i += 1;
            }
            out.push(Tok::Id(c[st..i].iter().collect()));
        } else if ch.is_ascii_digit() {
            let st = i;
            while i < c.len() && c[i].is_ascii_digit() {
                i += 1;
            }
            out.push(Tok::Num(c[st..i].iter().collect()));
        } else if ch == '\'' {
            i += 1;
            let mut t = String::new();
            loop {
                if i >= c.len() {
                    return Err(Kind::Syntax);
                }
                if c[i] == '\'' {
                    if i + 1 < c.len() && c[i + 1] == '\'' {
                        t.push('\'');
                        i += 2;
                    } else {
                        i += 1;
                        break;
                    }
                } else {
                    t.push(c[i]);
                    i += 1;
                }
            }
            out.push(Tok::Str(t));
        } else {
            let two: String = c[i..(i + 2).min(c.len())].iter().collect();
            if ["||", "<>", "<=", ">="].contains(&two.as_str()) {
                out.push(Tok::P(two));
                i += 2;
            } else if "(),.*+-/%=<>".contains(ch) {
                out.push(Tok::P(ch.to_string()));
                i += 1;
            } else {
                return Err(Kind::Syntax);
            }
        }
    }
    Ok(out)
}

struct Parser {
    t: Vec<Tok>,
    i: usize,
}

impl Parser {
    fn is_kw(&self, k: &str) -> bool {
        self.kw_at(0, k)
    }

    fn kw_at(&self, off: usize, k: &str) -> bool {
        matches!(self.t.get(self.i + off), Some(Tok::Id(s)) if s.eq_ignore_ascii_case(k))
    }

    fn is_p_at(&self, off: usize, p: &str) -> bool {
        matches!(self.t.get(self.i + off), Some(Tok::P(s)) if s.as_str() == p)
    }

    fn eat_kw(&mut self, k: &str) -> bool {
        if self.is_kw(k) {
            self.i += 1;
            true
        } else {
            false
        }
    }

    fn eat_p(&mut self, p: &str) -> bool {
        if self.is_p_at(0, p) {
            self.i += 1;
            true
        } else {
            false
        }
    }

    fn expect_kw(&mut self, k: &str) -> R<()> {
        if self.eat_kw(k) { Ok(()) } else { Err(Kind::Syntax) }
    }

    fn expect_p(&mut self, p: &str) -> R<()> {
        if self.eat_p(p) { Ok(()) } else { Err(Kind::Syntax) }
    }

    fn ident(&mut self) -> R<String> {
        match self.t.get(self.i) {
            Some(Tok::Id(s)) if !is_reserved(s) => {
                let r = s.clone();
                self.i += 1;
                Ok(r)
            }
            _ => Err(Kind::Syntax),
        }
    }

    fn num(&mut self) -> R<usize> {
        match self.t.get(self.i).cloned() {
            Some(Tok::Num(s)) => {
                self.i += 1;
                let v = s.parse::<i64>().map_err(|_| Kind::Syntax)?;
                Ok(v as usize)
            }
            _ => Err(Kind::Syntax),
        }
    }

    fn lit(&mut self) -> R<Value> {
        let neg = self.eat_p("-");
        let tok = self.t.get(self.i).cloned().ok_or(Kind::Syntax)?;
        self.i += 1;
        match tok {
            Tok::Num(s) => {
                let txt = if neg { format!("-{}", s) } else { s };
                txt.parse::<i64>().map(Value::Int).map_err(|_| Kind::Syntax)
            }
            Tok::Str(s) if !neg => Ok(Value::Text(s)),
            Tok::Id(s) if !neg && s.eq_ignore_ascii_case("NULL") => Ok(Value::Null),
            _ => Err(Kind::Syntax),
        }
    }

    fn expr(&mut self) -> R<Expr> {
        self.or()
    }

    fn or(&mut self) -> R<Expr> {
        let mut l = self.and()?;
        while self.eat_kw("OR") {
            let r = self.and()?;
            l = Expr::Bin(BinOp::Or, Box::new(l), Box::new(r));
        }
        Ok(l)
    }

    fn and(&mut self) -> R<Expr> {
        let mut l = self.not()?;
        while self.eat_kw("AND") {
            let r = self.not()?;
            l = Expr::Bin(BinOp::And, Box::new(l), Box::new(r));
        }
        Ok(l)
    }

    fn not(&mut self) -> R<Expr> {
        if self.eat_kw("NOT") {
            Ok(Expr::Not(Box::new(self.not()?)))
        } else {
            self.cmp()
        }
    }

    fn cmp_op(&mut self) -> Option<BinOp> {
        let op = match self.t.get(self.i) {
            Some(Tok::P(p)) => match p.as_str() {
                "=" => BinOp::Equal,
                "<>" => BinOp::Ne,
                "<" => BinOp::Lt,
                "<=" => BinOp::Le,
                ">" => BinOp::Gt,
                ">=" => BinOp::Ge,
                _ => return None,
            },
            _ => return None,
        };
        self.i += 1;
        Some(op)
    }

    fn cmp(&mut self) -> R<Expr> {
        let l = self.add()?;
        if let Some(op) = self.cmp_op() {
            let r = self.add()?;
            return Ok(Expr::Bin(op, Box::new(l), Box::new(r)));
        }
        if self.eat_kw("IS") {
            let neg = self.eat_kw("NOT");
            self.expect_kw("NULL")?;
            return Ok(Expr::IsNull(Box::new(l), neg));
        }
        let neg = self.is_kw("NOT") && (self.kw_at(1, "IN") || self.kw_at(1, "BETWEEN") || self.kw_at(1, "LIKE"));
        if neg {
            self.i += 1;
        }
        if self.eat_kw("IN") {
            self.expect_p("(")?;
            let mut v = Vec::new();
            loop {
                v.push(self.expr()?);
                if self.eat_p(",") {
                    continue;
                }
                self.expect_p(")")?;
                break;
            }
            return Ok(Expr::In(Box::new(l), v, neg));
        }
        if self.eat_kw("BETWEEN") {
            let a = self.add()?;
            self.expect_kw("AND")?;
            let b = self.add()?;
            return Ok(Expr::Between(Box::new(l), Box::new(a), Box::new(b), neg));
        }
        if self.eat_kw("LIKE") {
            let p = self.add()?;
            return Ok(Expr::Like(Box::new(l), Box::new(p), neg));
        }
        Ok(l)
    }

    fn add(&mut self) -> R<Expr> {
        let mut l = self.mul()?;
        loop {
            let op = if self.eat_p("+") {
                BinOp::Add
            } else if self.eat_p("-") {
                BinOp::Sub
            } else if self.eat_p("||") {
                BinOp::Cat
            } else {
                break;
            };
            let r = self.mul()?;
            l = Expr::Bin(op, Box::new(l), Box::new(r));
        }
        Ok(l)
    }

    fn mul(&mut self) -> R<Expr> {
        let mut l = self.unary()?;
        loop {
            let op = if self.eat_p("*") {
                BinOp::Mul
            } else if self.eat_p("/") {
                BinOp::Div
            } else if self.eat_p("%") {
                BinOp::Rem
            } else {
                break;
            };
            let r = self.unary()?;
            l = Expr::Bin(op, Box::new(l), Box::new(r));
        }
        Ok(l)
    }

    fn unary(&mut self) -> R<Expr> {
        if self.eat_p("-") {
            Ok(Expr::Neg(Box::new(self.unary()?)))
        } else {
            self.primary()
        }
    }

    fn primary(&mut self) -> R<Expr> {
        let tok = self.t.get(self.i).cloned().ok_or(Kind::Syntax)?;
        match tok {
            Tok::Num(s) => {
                self.i += 1;
                let v = s.parse::<i64>().map_err(|_| Kind::Syntax)?;
                Ok(Expr::Lit(Value::Int(v)))
            }
            Tok::Str(s) => {
                self.i += 1;
                Ok(Expr::Lit(Value::Text(s)))
            }
            Tok::P(p) => {
                if p.as_str() == "(" {
                    self.i += 1;
                    let e = self.expr()?;
                    self.expect_p(")")?;
                    Ok(Expr::Paren(Box::new(e)))
                } else {
                    Err(Kind::Syntax)
                }
            }
            Tok::Id(s) => {
                let up = s.to_ascii_uppercase();
                if up == "NULL" {
                    self.i += 1;
                    return Ok(Expr::Lit(Value::Null));
                }
                if up == "CASE" {
                    self.i += 1;
                    return self.case();
                }
                if self.is_p_at(1, "(") {
                    self.i += 2;
                    if matches!(up.as_str(), "COUNT" | "SUM" | "MIN" | "MAX") {
                        return self.agg(up);
                    }
                    if is_reserved(&s) {
                        return Err(Kind::Syntax);
                    }
                    let mut args = Vec::new();
                    if !self.eat_p(")") {
                        loop {
                            args.push(self.expr()?);
                            if self.eat_p(",") {
                                continue;
                            }
                            self.expect_p(")")?;
                            break;
                        }
                    }
                    return Ok(Expr::Func(up, args));
                }
                if is_reserved(&s) {
                    return Err(Kind::Syntax);
                }
                self.i += 1;
                if self.eat_p(".") {
                    let c = self.ident()?;
                    Ok(Expr::Col(Some(s), c))
                } else {
                    Ok(Expr::Col(None, s))
                }
            }
        }
    }

    fn agg(&mut self, up: String) -> R<Expr> {
        if self.eat_p("*") {
            if up != "COUNT" {
                return Err(Kind::Syntax);
            }
            self.expect_p(")")?;
            return Ok(Expr::Agg(up, false, None));
        }
        let distinct = self.eat_kw("DISTINCT");
        if distinct && up != "COUNT" {
            return Err(Kind::Syntax);
        }
        let a = self.expr()?;
        self.expect_p(")")?;
        Ok(Expr::Agg(up, distinct, Some(Box::new(a))))
    }

    fn case(&mut self) -> R<Expr> {
        let mut ws = Vec::new();
        while self.eat_kw("WHEN") {
            let c = self.expr()?;
            self.expect_kw("THEN")?;
            let r = self.expr()?;
            ws.push((c, r));
        }
        if ws.is_empty() {
            return Err(Kind::Syntax);
        }
        let el = if self.eat_kw("ELSE") {
            Some(Box::new(self.expr()?))
        } else {
            None
        };
        self.expect_kw("END")?;
        Ok(Expr::Case(ws, el))
    }

    fn select(&mut self) -> R<Select> {
        self.expect_kw("SELECT")?;
        let distinct = self.eat_kw("DISTINCT");
        let items = if self.eat_p("*") {
            None
        } else {
            let mut v = Vec::new();
            loop {
                let e = self.expr()?;
                let alias = if self.eat_kw("AS") { Some(self.ident()?) } else { None };
                v.push(Item { e, alias });
                if !self.eat_p(",") {
                    break;
                }
            }
            Some(v)
        };
        self.expect_kw("FROM")?;
        let t = self.ident()?;
        let a = if self.eat_kw("AS") { self.ident()? } else { t.clone() };
        let mut from = vec![FromItem { table: t, alias: a, left: false, on: None }];
        loop {
            let left = if self.eat_kw("LEFT") {
                self.expect_kw("JOIN")?;
                true
            } else if self.eat_kw("JOIN") {
                false
            } else {
                break;
            };
            let t = self.ident()?;
            let a = if self.eat_kw("AS") { self.ident()? } else { t.clone() };
            self.expect_kw("ON")?;
            let on = self.expr()?;
            from.push(FromItem { table: t, alias: a, left, on: Some(on) });
        }
        let where_ = if self.eat_kw("WHERE") { Some(self.expr()?) } else { None };
        let mut group = Vec::new();
        if self.eat_kw("GROUP") {
            self.expect_kw("BY")?;
            loop {
                group.push(self.expr()?);
                if !self.eat_p(",") {
                    break;
                }
            }
        }
        let having = if self.eat_kw("HAVING") { Some(self.expr()?) } else { None };
        let mut order = Vec::new();
        if self.eat_kw("ORDER") {
            self.expect_kw("BY")?;
            loop {
                let e = self.expr()?;
                let desc = if self.eat_kw("DESC") {
                    true
                } else {
                    self.eat_kw("ASC");
                    false
                };
                order.push((e, desc));
                if !self.eat_p(",") {
                    break;
                }
            }
        }
        let limit = if self.eat_kw("LIMIT") {
            let n = self.num()?;
            let m = if self.eat_kw("OFFSET") { self.num()? } else { 0 };
            Some((n, m))
        } else {
            None
        };
        if self.i != self.t.len() {
            return Err(Kind::Syntax);
        }
        Ok(Select { distinct, items, from, where_, group, having, order, limit })
    }
}

fn do_table(db: &mut HashMap<String, Table>, toks: Vec<Tok>) -> R<()> {
    let mut p = Parser { t: toks, i: 1 };
    let name = p.ident()?;
    p.expect_p("(")?;
    let mut cols = Vec::new();
    loop {
        cols.push(p.ident()?);
        if p.eat_p(",") {
            continue;
        }
        p.expect_p(")")?;
        break;
    }
    db.insert(name, Table { cols, rows: Vec::new() });
    Ok(())
}

fn do_insert(db: &mut HashMap<String, Table>, toks: Vec<Tok>) -> R<()> {
    let mut p = Parser { t: toks, i: 1 };
    let name = p.ident()?;
    p.expect_kw("VALUES")?;
    let mut rows: Vec<Vec<Value>> = Vec::new();
    loop {
        p.expect_p("(")?;
        let mut r = Vec::new();
        loop {
            r.push(p.lit()?);
            if p.eat_p(",") {
                continue;
            }
            p.expect_p(")")?;
            break;
        }
        rows.push(r);
        if !p.eat_p(",") {
            break;
        }
    }
    if p.i != p.t.len() {
        return Err(Kind::Syntax);
    }
    if let Some(t) = db.get_mut(&name) {
        for mut r in rows {
            r.resize(t.cols.len(), Value::Null);
            t.rows.push(r);
        }
    }
    Ok(())
}

// ---------- semantics ----------

fn to_text(v: &Value) -> String {
    match v {
        Value::Null => String::new(),
        Value::Int(n) => n.to_string(),
        Value::Text(s) => s.clone(),
    }
}

fn isnull(v: &Value) -> bool {
    matches!(v, Value::Null)
}

fn cmp_val(a: &Value, b: &Value) -> Ordering {
    match (a, b) {
        (Value::Null, Value::Null) => Ordering::Equal,
        (Value::Null, _) => Ordering::Less,
        (_, Value::Null) => Ordering::Greater,
        (Value::Int(x), Value::Int(y)) => x.cmp(y),
        (Value::Int(_), Value::Text(_)) => Ordering::Less,
        (Value::Text(_), Value::Int(_)) => Ordering::Greater,
        (Value::Text(x), Value::Text(y)) => x.cmp(y),
    }
}

fn truth(v: &Value) -> R<Option<bool>> {
    match v {
        Value::Null => Ok(None),
        Value::Int(n) => Ok(Some(*n != 0)),
        Value::Text(_) => Err(Kind::Value),
    }
}

fn tri(r: Option<bool>, neg: bool) -> Value {
    match r {
        None => Value::Null,
        Some(b) => Value::Int((b != neg) as i64),
    }
}

fn binop(op: BinOp, x: Value, y: Value) -> R<Value> {
    if isnull(&x) || isnull(&y) {
        return Ok(Value::Null);
    }
    match op {
        BinOp::Cat => Ok(Value::Text(to_text(&x) + &to_text(&y))),
        BinOp::Equal | BinOp::Ne | BinOp::Lt | BinOp::Le | BinOp::Gt | BinOp::Ge => {
            let o = cmp_val(&x, &y);
            let b = match op {
                BinOp::Equal => o == Ordering::Equal,
                BinOp::Ne => o != Ordering::Equal,
                BinOp::Lt => o == Ordering::Less,
                BinOp::Le => o != Ordering::Greater,
                BinOp::Gt => o == Ordering::Greater,
                _ => o != Ordering::Less,
            };
            Ok(Value::Int(b as i64))
        }
        _ => {
            if matches!(x, Value::Text(_)) || matches!(y, Value::Text(_)) {
                return Err(Kind::Value);
            }
            let (a, b) = match (&x, &y) {
                (Value::Int(a), Value::Int(b)) => (*a, *b),
                _ => return Err(Kind::Value),
            };
            let r = match op {
                BinOp::Add => a.checked_add(b),
                BinOp::Sub => a.checked_sub(b),
                BinOp::Mul => a.checked_mul(b),
                BinOp::Div => {
                    if b == 0 {
                        return Ok(Value::Null);
                    }
                    a.checked_div(b)
                }
                BinOp::Rem => {
                    if b == 0 {
                        return Ok(Value::Null);
                    }
                    Some(a.wrapping_rem(b))
                }
                _ => None,
            };
            r.map(Value::Int).ok_or(Kind::Value)
        }
    }
}

fn like(s: &[char], p: &[char]) -> bool {
    let (mut i, mut j) = (0usize, 0usize);
    let mut star: Option<usize> = None;
    let mut mark = 0usize;
    while i < s.len() {
        if j < p.len() && p[j] != '%' && (p[j] == '_' || p[j] == s[i]) {
            i += 1;
            j += 1;
        } else if j < p.len() && p[j] == '%' {
            star = Some(j);
            mark = i;
            j += 1;
        } else if let Some(sj) = star {
            j = sj + 1;
            mark += 1;
            i = mark;
        } else {
            return false;
        }
    }
    while j < p.len() && p[j] == '%' {
        j += 1;
    }
    j == p.len()
}

fn resolve(sc: &[Src], q: Option<&str>, n: &str) -> R<usize> {
    match q {
        Some(a) => {
            let s = sc.iter().find(|s| s.alias.as_str() == a).ok_or(Kind::Name)?;
            let i = s.cols.iter().position(|c| c.as_str() == n).ok_or(Kind::Name)?;
            Ok(s.off + i)
        }
        None => {
            let mut found: Option<usize> = None;
            let mut cnt = 0;
            for s in sc {
                if let Some(i) = s.cols.iter().position(|c| c.as_str() == n) {
                    cnt += 1;
                    if found.is_none() {
                        found = Some(s.off + i);
                    }
                }
            }
            if cnt == 1 { found.ok_or(Kind::Name) } else { Err(Kind::Name) }
        }
    }
}

fn eval(e: &Expr, sc: &[Src], row: &[Value], grp: &[&[Value]]) -> R<Value> {
    Ok(match e {
        Expr::Lit(v) => v.clone(),
        Expr::Col(q, n) => {
            let i = resolve(sc, q.as_deref(), n)?;
            row[i].clone()
        }
        Expr::Paren(x) => return eval(x, sc, row, grp),
        Expr::Neg(x) => match eval(x, sc, row, grp)? {
            Value::Null => Value::Null,
            Value::Int(n) => Value::Int(n.checked_neg().ok_or(Kind::Value)?),
            Value::Text(_) => return Err(Kind::Value),
        },
        Expr::Not(x) => {
            let t = truth(&eval(x, sc, row, grp)?)?;
            tri(t.map(|b| !b), false)
        }
        Expr::Bin(op, a, b) => {
            let x = eval(a, sc, row, grp)?;
            let y = eval(b, sc, row, grp)?;
            if matches!(op, BinOp::And | BinOp::Or) {
                let p = truth(&x)?;
                let q = truth(&y)?;
                if *op == BinOp::And {
                    match (p, q) {
                        (Some(false), _) | (_, Some(false)) => Value::Int(0),
                        (Some(true), Some(true)) => Value::Int(1),
                        _ => Value::Null,
                    }
                } else {
                    match (p, q) {
                        (Some(true), _) | (_, Some(true)) => Value::Int(1),
                        (Some(false), Some(false)) => Value::Int(0),
                        _ => Value::Null,
                    }
                }
            } else {
                binop(*op, x, y)?
            }
        }
        Expr::IsNull(x, neg) => {
            let v = eval(x, sc, row, grp)?;
            Value::Int((isnull(&v) != *neg) as i64)
        }
        Expr::In(x, list, neg) => {
            let v = eval(x, sc, row, grp)?;
            let mut found = false;
            let mut hasnull = isnull(&v);
            for el in list {
                let w = eval(el, sc, row, grp)?;
                if isnull(&w) {
                    hasnull = true;
                } else if w == v {
                    found = true;
                }
            }
            let r = if found {
                Some(true)
            } else if hasnull {
                None
            } else {
                Some(false)
            };
            tri(r, *neg)
        }
        Expr::Between(x, y, z, neg) => {
            let v = eval(x, sc, row, grp)?;
            let lo = eval(y, sc, row, grp)?;
            let hi = eval(z, sc, row, grp)?;
            let ge = if isnull(&v) || isnull(&lo) { None } else { Some(cmp_val(&v, &lo) != Ordering::Less) };
            let le = if isnull(&v) || isnull(&hi) { None } else { Some(cmp_val(&v, &hi) != Ordering::Greater) };
            let r = match (ge, le) {
                (Some(false), _) | (_, Some(false)) => Some(false),
                (Some(true), Some(true)) => Some(true),
                _ => None,
            };
            tri(r, *neg)
        }
        Expr::Like(x, p, neg) => {
            let v = eval(x, sc, row, grp)?;
            let pv = eval(p, sc, row, grp)?;
            if isnull(&v) || isnull(&pv) {
                Value::Null
            } else {
                let s: Vec<char> = to_text(&v).chars().collect();
                let pat: Vec<char> = to_text(&pv).chars().collect();
                tri(Some(like(&s, &pat)), *neg)
            }
        }
        Expr::Case(ws, el) => {
            for (c, r) in ws {
                let t = eval(c, sc, row, grp)?;
                if truth(&t)? == Some(true) {
                    return eval(r, sc, row, grp);
                }
            }
            match el {
                Some(x) => eval(x, sc, row, grp)?,
                None => Value::Null,
            }
        }
        Expr::Func(name, args) => match name.as_str() {
            "COALESCE" => {
                for a in args {
                    let v = eval(a, sc, row, grp)?;
                    if !isnull(&v) {
                        return Ok(v);
                    }
                }
                Value::Null
            }
            "LENGTH" => match eval(&args[0], sc, row, grp)? {
                Value::Null => Value::Null,
                v => Value::Int(to_text(&v).chars().count() as i64),
            },
            "UPPER" => match eval(&args[0], sc, row, grp)? {
                Value::Null => Value::Null,
                v => Value::Text(to_text(&v).to_ascii_uppercase()),
            },
            "ABS" => match eval(&args[0], sc, row, grp)? {
                Value::Null => Value::Null,
                Value::Int(n) => Value::Int(n.checked_abs().ok_or(Kind::Value)?),
                Value::Text(_) => return Err(Kind::Value),
            },
            _ => Value::Null,
        },
        Expr::Agg(name, distinct, arg) => {
            let a = match arg {
                None => return Ok(Value::Int(grp.len() as i64)),
                Some(a) => a,
            };
            let mut vals: Vec<Value> = Vec::new();
            for r in grp {
                let v = eval(a, sc, r, &[])?;
                if !isnull(&v) {
                    vals.push(v);
                }
            }
            match name.as_str() {
                "COUNT" => {
                    if *distinct {
                        let set: HashSet<Value> = vals.into_iter().collect();
                        Value::Int(set.len() as i64)
                    } else {
                        Value::Int(vals.len() as i64)
                    }
                }
                "SUM" => {
                    if vals.is_empty() {
                        Value::Null
                    } else {
                        let mut s: i128 = 0;
                        for v in &vals {
                            match v {
                                Value::Int(n) => s += *n as i128,
                                _ => return Err(Kind::Value),
                            }
                        }
                        if s < i64::MIN as i128 || s > i64::MAX as i128 {
                            return Err(Kind::Value);
                        }
                        Value::Int(s as i64)
                    }
                }
                "MIN" => vals.into_iter().min_by(|x, y| cmp_val(x, y)).unwrap_or(Value::Null),
                "MAX" => vals.into_iter().max_by(|x, y| cmp_val(x, y)).unwrap_or(Value::Null),
                _ => Value::Null,
            }
        }
    })
}

fn has_agg(e: &Expr) -> bool {
    match e {
        Expr::Agg(..) => true,
        Expr::Lit(_) | Expr::Col(..) => false,
        Expr::Paren(x) | Expr::Neg(x) | Expr::Not(x) | Expr::IsNull(x, _) => has_agg(x),
        Expr::Bin(_, a, b) | Expr::Like(a, b, _) => has_agg(a) || has_agg(b),
        Expr::In(x, l, _) => has_agg(x) || l.iter().any(has_agg),
        Expr::Between(x, y, z, _) => has_agg(x) || has_agg(y) || has_agg(z),
        Expr::Case(ws, el) => {
            ws.iter().any(|(c, r)| has_agg(c) || has_agg(r)) || el.as_ref().map_or(false, |x| has_agg(x))
        }
        Expr::Func(_, args) => args.iter().any(has_agg),
    }
}

struct Chk {
    err: Option<Kind>,
}

impl Chk {
    fn note(&mut self, k: Kind) {
        self.err = Some(match self.err {
            Some(e) if e < k => e,
            _ => k,
        });
    }

    fn chk(&mut self, e: &Expr, sc: &[Src], aggok: bool, inagg: bool, groups: Option<&[Expr]>) {
        if !inagg {
            if let Some(g) = groups {
                if g.contains(e) {
                    return;
                }
            }
        }
        match e {
            Expr::Lit(_) => {}
            Expr::Col(q, n) => {
                if resolve(sc, q.as_deref(), n).is_err() {
                    self.note(Kind::Name);
                } else if groups.is_some() && !inagg {
                    self.note(Kind::Name);
                }
            }
            Expr::Paren(x) | Expr::Neg(x) | Expr::Not(x) | Expr::IsNull(x, _) => {
                self.chk(x, sc, aggok, inagg, groups)
            }
            Expr::Bin(_, a, b) | Expr::Like(a, b, _) => {
                self.chk(a, sc, aggok, inagg, groups);
                self.chk(b, sc, aggok, inagg, groups);
            }
            Expr::In(x, l, _) => {
                self.chk(x, sc, aggok, inagg, groups);
                for el in l {
                    self.chk(el, sc, aggok, inagg, groups);
                }
            }
            Expr::Between(x, y, z, _) => {
                self.chk(x, sc, aggok, inagg, groups);
                self.chk(y, sc, aggok, inagg, groups);
                self.chk(z, sc, aggok, inagg, groups);
            }
            Expr::Case(ws, el) => {
                for (c, r) in ws {
                    self.chk(c, sc, aggok, inagg, groups);
                    self.chk(r, sc, aggok, inagg, groups);
                }
                if let Some(x) = el {
                    self.chk(x, sc, aggok, inagg, groups);
                }
            }
            Expr::Func(name, args) => {
                match name.as_str() {
                    "COALESCE" => {
                        if args.is_empty() {
                            self.note(Kind::Syntax);
                        }
                    }
                    "LENGTH" | "UPPER" | "ABS" => {
                        if args.len() != 1 {
                            self.note(Kind::Syntax);
                        }
                    }
                    _ => self.note(Kind::Name),
                }
                for a in args {
                    self.chk(a, sc, aggok, inagg, groups);
                }
            }
            Expr::Agg(_, _, arg) => {
                if !aggok || inagg {
                    self.note(Kind::Syntax);
                }
                if let Some(a) = arg {
                    self.chk(a, sc, false, true, None);
                }
            }
        }
    }
}

fn item_name(it: &Item) -> Option<&str> {
    if let Some(a) = &it.alias {
        return Some(a.as_str());
    }
    if let Expr::Col(_, n) = &it.e {
        Some(n.as_str())
    } else {
        None
    }
}

fn name_pos(items: &[Item], e: &Expr) -> Option<usize> {
    if let Expr::Col(None, nm) = e {
        items.iter().position(|it| item_name(it) == Some(nm.as_str()))
    } else {
        None
    }
}

fn process(
    srcs: &[Src],
    items: &[Item],
    having: Option<&Expr>,
    keys: &[(KeyK<'_>, bool)],
    rep: &[Value],
    grp: &[&[Value]],
) -> R<Option<(Vec<Value>, Vec<Value>)>> {
    if let Some(h) = having {
        let t = truth(&eval(h, srcs, rep, grp)?)?;
        if t != Some(true) {
            return Ok(None);
        }
    }
    let mut its = Vec::with_capacity(items.len());
    for it in items {
        its.push(eval(&it.e, srcs, rep, grp)?);
    }
    let mut ks = Vec::with_capacity(keys.len());
    for (k, _) in keys {
        let v = match k {
            KeyK::Item(j) => its[*j].clone(),
            KeyK::Ex(e) => eval(e, srcs, rep, grp)?,
        };
        ks.push(v);
    }
    Ok(Some((ks, its)))
}

fn exec(db: &HashMap<String, Table>, s: &Select) -> R<Vec<Vec<Value>>> {
    let mut chk = Chk { err: None };
    let mut srcs: Vec<Src> = Vec::new();
    let mut off = 0usize;
    for f in &s.from {
        let cols = match db.get(&f.table) {
            Some(t) => t.cols.clone(),
            None => {
                chk.note(Kind::Name);
                Vec::new()
            }
        };
        if srcs.iter().any(|x| x.alias == f.alias) {
            chk.note(Kind::Name);
        }
        let w = cols.len();
        srcs.push(Src { alias: f.alias.clone(), cols, off });
        off += w;
    }
    for k in 1..s.from.len() {
        if let Some(on) = &s.from[k].on {
            chk.chk(on, &srcs[..=k], false, false, None);
        }
    }
    if let Some(w) = &s.where_ {
        chk.chk(w, &srcs, false, false, None);
    }
    for g in &s.group {
        chk.chk(g, &srcs, false, false, None);
    }
    let items: Vec<Item> = match &s.items {
        Some(v) => v.clone(),
        None => srcs
            .iter()
            .flat_map(|sr| {
                sr.cols.iter().map(move |c| Item {
                    e: Expr::Col(Some(sr.alias.clone()), c.clone()),
                    alias: Some(c.clone()),
                })
            })
            .collect(),
    };
    let grouped = !s.group.is_empty()
        || items.iter().any(|it| has_agg(&it.e))
        || s.having.as_ref().map_or(false, has_agg)
        || s.order.iter().any(|(e, _)| has_agg(e));
    let groups: Option<&[Expr]> = if grouped { Some(s.group.as_slice()) } else { None };
    for it in &items {
        chk.chk(&it.e, &srcs, true, false, groups);
    }
    if let Some(h) = &s.having {
        chk.chk(h, &srcs, true, false, groups);
    }
    let mut keys: Vec<(KeyK, bool)> = Vec::new();
    for (e, desc) in &s.order {
        let kk = if let Expr::Lit(Value::Int(n)) = e {
            if *n >= 1 && (*n as usize) <= items.len() {
                KeyK::Item(*n as usize - 1)
            } else {
                chk.note(Kind::Name);
                KeyK::Item(0)
            }
        } else if let Some(p) = name_pos(&items, e) {
            KeyK::Item(p)
        } else if let Some(p) = items.iter().position(|it| it.e == *e) {
            KeyK::Item(p)
        } else {
            if s.distinct {
                chk.note(Kind::Name);
            }
            chk.chk(e, &srcs, true, false, groups);
            KeyK::Ex(e)
        };
        keys.push((kk, *desc));
    }
    if let Some(k) = chk.err {
        return Err(k);
    }

    // joins
    let mut rows: Vec<Vec<Value>> = db[&s.from[0].table].rows.clone();
    for k in 1..s.from.len() {
        let t = &db[&s.from[k].table];
        let left = s.from[k].left;
        let on = s.from[k].on.as_ref().ok_or(Kind::Syntax)?;
        let sc = &srcs[..=k];
        let mut nr: Vec<Vec<Value>> = Vec::new();
        for l in &rows {
            let mut matched = false;
            for r in &t.rows {
                let mut c = l.clone();
                c.extend(r.iter().cloned());
                let v = eval(on, sc, &c, &[])?;
                if truth(&v)? == Some(true) {
                    nr.push(c);
                    matched = true;
                }
            }
            if left && !matched {
                let mut c = l.clone();
                c.extend(std::iter::repeat(Value::Null).take(srcs[k].cols.len()));
                nr.push(c);
            }
        }
        rows = nr;
    }

    // where
    if let Some(w) = &s.where_ {
        let mut kept: Vec<Vec<Value>> = Vec::new();
        for r in rows {
            let v = eval(w, &srcs, &r, &[])?;
            if truth(&v)? == Some(true) {
                kept.push(r);
            }
        }
        rows = kept;
    }

    let width: usize = srcs.iter().map(|x| x.cols.len()).sum();
    let nulls = vec![Value::Null; width];
    let having = s.having.as_ref();
    let mut res: Vec<(Vec<Value>, Vec<Value>)> = Vec::new();
    if !grouped {
        for r in &rows {
            if let Some(u) = process(&srcs, &items, having, &keys, r, &[])? {
                res.push(u);
            }
        }
    } else {
        let mut glist: Vec<Vec<usize>> = Vec::new();
        if s.group.is_empty() {
            glist.push((0..rows.len()).collect());
        } else {
            let mut map: HashMap<Vec<Value>, usize> = HashMap::new();
            for (i, r) in rows.iter().enumerate() {
                let mut key: Vec<Value> = Vec::with_capacity(s.group.len());
                for g in &s.group {
                    key.push(eval(g, &srcs, r, &[])?);
                }
                match map.get(&key).copied() {
                    Some(gi) => glist[gi].push(i),
                    None => {
                        map.insert(key, glist.len());
                        glist.push(vec![i]);
                    }
                }
            }
        }
        for idx in &glist {
            let rep: &[Value] = if idx.is_empty() {
                nulls.as_slice()
            } else {
                rows[idx[0]].as_slice()
            };
            let grp: Vec<&[Value]> = idx.iter().map(|&i| rows[i].as_slice()).collect();
            if let Some(u) = process(&srcs, &items, having, &keys, rep, &grp)? {
                res.push(u);
            }
        }
    }

    if s.distinct {
        let mut seen: HashSet<Vec<Value>> = HashSet::new();
        res.retain(|(_, it)| seen.insert(it.clone()));
    }
    if !keys.is_empty() {
        res.sort_by(|a, b| {
            for (k, (_, desc)) in keys.iter().enumerate() {
                let o = cmp_val(&a.0[k], &b.0[k]);
                let o = if *desc { o.reverse() } else { o };
                if o != Ordering::Equal {
                    return o;
                }
            }
            Ordering::Equal
        });
    }
    let mut out: Vec<Vec<Value>> = res.into_iter().map(|(_, it)| it).collect();
    if let Some((lim, skip_n)) = s.limit {
        out = out.into_iter().skip(skip_n).take(lim).collect();
    }
    Ok(out)
}

fn main() {
    let mut input = String::new();
    let _ = io::stdin().read_to_string(&mut input);
    let mut db: HashMap<String, Table> = HashMap::new();
    let mut buf = String::new();
    for line in input.lines() {
        let toks = match lex(line) {
            Ok(t) => t,
            Err(_) => {
                buf.push_str("ERROR SYNTAX\n");
                continue;
            }
        };
        let first = match toks.first() {
            None => continue,
            Some(Tok::Id(s)) => s.to_ascii_uppercase(),
            Some(_) => String::new(),
        };
        match first.as_str() {
            "TABLE" => {
                let _ = do_table(&mut db, toks);
            }
            "INSERT" => {
                let _ = do_insert(&mut db, toks);
            }
            "SELECT" => {
                let mut p = Parser { t: toks, i: 0 };
                match p.select() {
                    Ok(sel) => match exec(&db, &sel) {
                        Ok(rows) => {
                            for row in &rows {
                                let cells: Vec<String> = row
                                    .iter()
                                    .map(|v| match v {
                                        Value::Null => "NULL".to_string(),
                                        Value::Int(n) => n.to_string(),
                                        Value::Text(s) => s.clone(),
                                    })
                                    .collect();
                                buf.push_str(&cells.join("|"));
                                buf.push('\n');
                            }
                            buf.push_str(&format!("({} rows)\n", rows.len()));
                        }
                        Err(k) => {
                            buf.push_str("ERROR ");
                            buf.push_str(k.name());
                            buf.push('\n');
                        }
                    },
                    Err(_) => buf.push_str("ERROR SYNTAX\n"),
                }
            }
            _ => buf.push_str("ERROR SYNTAX\n"),
        }
    }
    let stdout = io::stdout();
    let mut lock = stdout.lock();
    let _ = lock.write_all(buf.as_bytes());
    let _ = lock.flush();
}
