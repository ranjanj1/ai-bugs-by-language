use std::cmp::Ordering;
use std::collections::{HashMap, HashSet};
use std::io::{self, Read, Write};

// ---------------------------------------------------------------------------
// Values and errors
// ---------------------------------------------------------------------------

#[derive(Clone, Debug, PartialEq, Eq, Hash)]
enum Value {
    Null,
    Int(i64),
    Text(String),
}

use Value::{Int, Null, Text};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum ErrKind {
    Syntax,
    Name,
    Value,
}

type R<T> = Result<T, ErrKind>;

fn kind_name(k: ErrKind) -> &'static str {
    match k {
        ErrKind::Syntax => "SYNTAX",
        ErrKind::Name => "NAME",
        ErrKind::Value => "VALUE",
    }
}

// ---------------------------------------------------------------------------
// Tokens
// ---------------------------------------------------------------------------

#[derive(Clone, Debug, PartialEq)]
enum Tok {
    Kw(&'static str),
    Id(String),
    Num(String),
    Str(String),
    Sym(&'static str),
    Bad,
}

const KEYWORDS: &[&str] = &[
    "TABLE", "INSERT", "VALUES", "SELECT", "DISTINCT", "FROM", "WHERE", "GROUP", "BY",
    "HAVING", "ORDER", "LIMIT", "OFFSET", "AS", "JOIN", "LEFT", "ON", "AND", "OR", "NOT",
    "IS", "NULL", "IN", "BETWEEN", "LIKE", "CASE", "WHEN", "THEN", "ELSE", "END", "ASC",
    "DESC", "COALESCE", "LENGTH", "UPPER", "ABS", "COUNT", "SUM", "MIN", "MAX",
];

fn tokenize(line: &str) -> Vec<Tok> {
    let cs: Vec<char> = line.chars().collect();
    let n = cs.len();
    let mut out = Vec::new();
    let mut i = 0;
    while i < n {
        let c = cs[i];
        if c == ' ' || c == '\t' || c == '\r' {
            i += 1;
            continue;
        }
        if c.is_ascii_alphabetic() {
            let st = i;
            while i < n && (cs[i].is_ascii_alphanumeric() || cs[i] == '_') {
                i += 1;
            }
            let w: String = cs[st..i].iter().collect();
            let up = w.to_ascii_uppercase();
            match KEYWORDS.iter().position(|k| *k == up.as_str()) {
                Some(p) => out.push(Tok::Kw(KEYWORDS[p])),
                None => out.push(Tok::Id(w)),
            }
        } else if c.is_ascii_digit() {
            let st = i;
            while i < n && cs[i].is_ascii_digit() {
                i += 1;
            }
            out.push(Tok::Num(cs[st..i].iter().collect()));
        } else if c == '\'' {
            i += 1;
            let mut s = String::new();
            let mut closed = false;
            while i < n {
                if cs[i] == '\'' {
                    if i + 1 < n && cs[i + 1] == '\'' {
                        s.push('\'');
                        i += 2;
                    } else {
                        i += 1;
                        closed = true;
                        break;
                    }
                } else {
                    s.push(cs[i]);
                    i += 1;
                }
            }
            out.push(if closed { Tok::Str(s) } else { Tok::Bad });
        } else {
            let next = if i + 1 < n { Some(cs[i + 1]) } else { None };
            let (sym, len): (&'static str, usize) = match (c, next) {
                ('<', Some('=')) => ("<=", 2),
                ('<', Some('>')) => ("<>", 2),
                ('>', Some('=')) => (">=", 2),
                ('|', Some('|')) => ("||", 2),
                ('<', _) => ("<", 1),
                ('>', _) => (">", 1),
                ('=', _) => ("=", 1),
                ('(', _) => ("(", 1),
                (')', _) => (")", 1),
                (',', _) => (",", 1),
                ('*', _) => ("*", 1),
                ('+', _) => ("+", 1),
                ('-', _) => ("-", 1),
                ('/', _) => ("/", 1),
                ('%', _) => ("%", 1),
                ('.', _) => (".", 1),
                _ => ("", 0),
            };
            if len == 0 {
                out.push(Tok::Bad);
                i += 1;
            } else {
                out.push(Tok::Sym(sym));
                i += len;
            }
        }
    }
    out
}

fn digits_mag(d: &str) -> Option<u128> {
    let t = d.trim_start_matches('0');
    if t.is_empty() {
        return Some(0);
    }
    if t.len() > 30 {
        return None;
    }
    t.parse::<u128>().ok()
}

// Parses digits with an optional sign into a 64-bit value.
fn parse_num(d: &str, neg: bool) -> Option<i64> {
    let m = digits_mag(d)?;
    if neg {
        if m <= 1u128 << 63 {
            Some((-(m as i128)) as i64)
        } else {
            None
        }
    } else if m <= i64::MAX as u128 {
        Some(m as i64)
    } else {
        None
    }
}

// ---------------------------------------------------------------------------
// Expressions (AST, later resolved in place)
// ---------------------------------------------------------------------------

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum BinOp {
    Or,
    And,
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
    Concat,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Func {
    Coalesce,
    Length,
    Upper,
    Abs,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum AggF {
    Count,
    Sum,
    Min,
    Max,
}

#[derive(Clone, Debug)]
enum K {
    Lit(Value),
    Col { qual: Option<String>, name: String, idx: Option<usize> },
    Neg(Box<Expr>),
    Not(Box<Expr>),
    Bin(BinOp, Box<Expr>, Box<Expr>),
    IsNull(Box<Expr>, bool),
    In(Box<Expr>, Vec<Expr>, bool),
    Between(Box<Expr>, Box<Expr>, Box<Expr>, bool),
    Like(Box<Expr>, Box<Expr>, bool),
    Case(Vec<(Expr, Expr)>, Option<Box<Expr>>),
    Func(Func, Vec<Expr>),
    Agg { f: AggF, distinct: bool, arg: Option<Box<Expr>> },
    Unknown,
    // produced by resolution only
    GroupRef(usize),
    AggRef(usize),
}

#[derive(Clone, Debug)]
struct Expr {
    // token span [start, end) in the statement's token list
    span: (usize, usize),
    kind: K,
}

impl Expr {
    fn new(st: usize, end: usize, kind: K) -> Expr {
        Expr { span: (st, end), kind }
    }
}

// ---------------------------------------------------------------------------
// Parser
// ---------------------------------------------------------------------------

struct SelItem {
    expr: Expr,
    alias: Option<String>,
}

struct Source {
    table: String,
    alias: String,
    left: bool,
    on: Option<Expr>,
}

struct OrderKey {
    expr: Expr,
    desc: bool,
}

struct Select {
    distinct: bool,
    star: bool,
    items: Vec<SelItem>,
    sources: Vec<Source>,
    where_: Option<Expr>,
    group: Vec<Expr>,
    having: Option<Expr>,
    order: Vec<OrderKey>,
    limit: Option<(usize, usize)>,
    saw_agg: bool,
}

struct Parser<'a> {
    t: &'a [Tok],
    p: usize,
    agg_ok: bool,
    in_agg: bool,
    saw_agg: bool,
}

impl<'a> Parser<'a> {
    fn new(t: &'a [Tok], p: usize) -> Self {
        Parser { t, p, agg_ok: true, in_agg: false, saw_agg: false }
    }

    fn peek(&self) -> Option<&'a Tok> {
        self.t.get(self.p)
    }

    fn peek_at(&self, k: usize) -> Option<&'a Tok> {
        self.t.get(self.p + k)
    }

    fn is_kw(&self, k: &str) -> bool {
        matches!(self.peek(), Some(Tok::Kw(x)) if *x == k)
    }

    fn is_sym(&self, s: &str) -> bool {
        matches!(self.peek(), Some(Tok::Sym(x)) if *x == s)
    }

    fn eat_kw(&mut self, k: &str) -> bool {
        if self.is_kw(k) {
            self.p += 1;
            true
        } else {
            false
        }
    }

    fn eat_sym(&mut self, s: &str) -> bool {
        if self.is_sym(s) {
            self.p += 1;
            true
        } else {
            false
        }
    }

    fn expect_kw(&mut self, k: &str) -> R<()> {
        if self.eat_kw(k) {
            Ok(())
        } else {
            Err(ErrKind::Syntax)
        }
    }

    fn expect_sym(&mut self, s: &str) -> R<()> {
        if self.eat_sym(s) {
            Ok(())
        } else {
            Err(ErrKind::Syntax)
        }
    }

    fn ident(&mut self) -> R<String> {
        match self.peek() {
            Some(Tok::Id(s)) => {
                self.p += 1;
                Ok(s.clone())
            }
            _ => Err(ErrKind::Syntax),
        }
    }

    fn number(&mut self) -> R<usize> {
        match self.peek() {
            Some(Tok::Num(d)) => {
                let v = parse_num(d, false).ok_or(ErrKind::Syntax)?;
                self.p += 1;
                Ok(v as usize)
            }
            _ => Err(ErrKind::Syntax),
        }
    }

    fn expr(&mut self) -> R<Expr> {
        self.or_expr()
    }

    fn or_expr(&mut self) -> R<Expr> {
        let st = self.p;
        let mut l = self.and_expr()?;
        while self.eat_kw("OR") {
            let r = self.and_expr()?;
            l = Expr::new(st, self.p, K::Bin(BinOp::Or, Box::new(l), Box::new(r)));
        }
        Ok(l)
    }

    fn and_expr(&mut self) -> R<Expr> {
        let st = self.p;
        let mut l = self.not_expr()?;
        while self.eat_kw("AND") {
            let r = self.not_expr()?;
            l = Expr::new(st, self.p, K::Bin(BinOp::And, Box::new(l), Box::new(r)));
        }
        Ok(l)
    }

    fn not_expr(&mut self) -> R<Expr> {
        let st = self.p;
        if self.eat_kw("NOT") {
            let e = self.not_expr()?;
            return Ok(Expr::new(st, self.p, K::Not(Box::new(e))));
        }
        self.cmp_expr()
    }

    fn cmp_op(&self) -> Option<BinOp> {
        match self.peek() {
            Some(Tok::Sym(s)) => match *s {
                "=" => Some(BinOp::Eq),
                "<>" => Some(BinOp::Ne),
                "<" => Some(BinOp::Lt),
                "<=" => Some(BinOp::Le),
                ">" => Some(BinOp::Gt),
                ">=" => Some(BinOp::Ge),
                _ => None,
            },
            _ => None,
        }
    }

    fn cmp_expr(&mut self) -> R<Expr> {
        let st = self.p;
        let l = self.add_expr()?;
        if let Some(op) = self.cmp_op() {
            self.p += 1;
            let r = self.add_expr()?;
            return Ok(Expr::new(st, self.p, K::Bin(op, Box::new(l), Box::new(r))));
        }
        if self.eat_kw("IS") {
            let neg = self.eat_kw("NOT");
            self.expect_kw("NULL")?;
            return Ok(Expr::new(st, self.p, K::IsNull(Box::new(l), neg)));
        }
        let neg = self.eat_kw("NOT");
        if self.eat_kw("IN") {
            self.expect_sym("(")?;
            let mut list = Vec::new();
            loop {
                list.push(self.expr()?);
                if !self.eat_sym(",") {
                    break;
                }
            }
            self.expect_sym(")")?;
            return Ok(Expr::new(st, self.p, K::In(Box::new(l), list, neg)));
        }
        if self.eat_kw("BETWEEN") {
            let lo = self.add_expr()?;
            self.expect_kw("AND")?;
            let hi = self.add_expr()?;
            return Ok(Expr::new(
                st,
                self.p,
                K::Between(Box::new(l), Box::new(lo), Box::new(hi), neg),
            ));
        }
        if self.eat_kw("LIKE") {
            let pat = self.add_expr()?;
            return Ok(Expr::new(st, self.p, K::Like(Box::new(l), Box::new(pat), neg)));
        }
        if neg {
            return Err(ErrKind::Syntax);
        }
        Ok(l)
    }

    fn add_expr(&mut self) -> R<Expr> {
        let st = self.p;
        let mut l = self.mul_expr()?;
        loop {
            let op = match self.peek() {
                Some(Tok::Sym("+")) => BinOp::Add,
                Some(Tok::Sym("-")) => BinOp::Sub,
                Some(Tok::Sym("||")) => BinOp::Concat,
                _ => break,
            };
            self.p += 1;
            let r = self.mul_expr()?;
            l = Expr::new(st, self.p, K::Bin(op, Box::new(l), Box::new(r)));
        }
        Ok(l)
    }

    fn mul_expr(&mut self) -> R<Expr> {
        let st = self.p;
        let mut l = self.unary()?;
        loop {
            let op = match self.peek() {
                Some(Tok::Sym("*")) => BinOp::Mul,
                Some(Tok::Sym("/")) => BinOp::Div,
                Some(Tok::Sym("%")) => BinOp::Mod,
                _ => break,
            };
            self.p += 1;
            let r = self.unary()?;
            l = Expr::new(st, self.p, K::Bin(op, Box::new(l), Box::new(r)));
        }
        Ok(l)
    }

    fn unary(&mut self) -> R<Expr> {
        let st = self.p;
        if self.is_sym("-") {
            if let Some(Tok::Num(d)) = self.peek_at(1) {
                if digits_mag(d) == Some(1u128 << 63) {
                    self.p += 2;
                    return Ok(Expr::new(st, self.p, K::Lit(Int(i64::MIN))));
                }
            }
            self.p += 1;
            let e = self.unary()?;
            return Ok(Expr::new(st, self.p, K::Neg(Box::new(e))));
        }
        self.primary()
    }

    fn primary(&mut self) -> R<Expr> {
        let st = self.p;
        let tok = match self.peek() {
            Some(t) => t,
            None => return Err(ErrKind::Syntax),
        };
        match tok {
            Tok::Num(d) => {
                let v = parse_num(d, false).ok_or(ErrKind::Syntax)?;
                self.p += 1;
                Ok(Expr::new(st, self.p, K::Lit(Int(v))))
            }
            Tok::Str(s) => {
                self.p += 1;
                Ok(Expr::new(st, self.p, K::Lit(Text(s.clone()))))
            }
            Tok::Kw("NULL") => {
                self.p += 1;
                Ok(Expr::new(st, self.p, K::Lit(Null)))
            }
            Tok::Kw("CASE") => self.case_expr(),
            Tok::Kw("COUNT" | "SUM" | "MIN" | "MAX") => self.agg_call(),
            Tok::Kw("COALESCE" | "LENGTH" | "UPPER" | "ABS") => self.scalar_call(),
            Tok::Id(name) => {
                if matches!(self.peek_at(1), Some(Tok::Sym("("))) {
                    // unknown function: arguments are parsed, the name is a NAME error later
                    self.p += 2;
                    if !self.is_sym(")") {
                        loop {
                            self.expr()?;
                            if !self.eat_sym(",") {
                                break;
                            }
                        }
                    }
                    self.expect_sym(")")?;
                    return Ok(Expr::new(st, self.p, K::Unknown));
                }
                self.p += 1;
                if self.eat_sym(".") {
                    let c = self.ident()?;
                    return Ok(Expr::new(
                        st,
                        self.p,
                        K::Col { qual: Some(name.clone()), name: c, idx: None },
                    ));
                }
                Ok(Expr::new(st, self.p, K::Col { qual: None, name: name.clone(), idx: None }))
            }
            Tok::Sym("(") => {
                self.p += 1;
                let mut e = self.expr()?;
                self.expect_sym(")")?;
                e.span = (st, self.p);
                Ok(e)
            }
            _ => Err(ErrKind::Syntax),
        }
    }

    fn case_expr(&mut self) -> R<Expr> {
        let st = self.p;
        self.p += 1; // CASE
        let mut whens = Vec::new();
        while self.eat_kw("WHEN") {
            let c = self.expr()?;
            self.expect_kw("THEN")?;
            let r = self.expr()?;
            whens.push((c, r));
        }
        if whens.is_empty() {
            return Err(ErrKind::Syntax);
        }
        let els = if self.eat_kw("ELSE") {
            Some(Box::new(self.expr()?))
        } else {
            None
        };
        self.expect_kw("END")?;
        Ok(Expr::new(st, self.p, K::Case(whens, els)))
    }

    fn agg_call(&mut self) -> R<Expr> {
        let st = self.p;
        let name: &'static str = match self.peek() {
            Some(Tok::Kw(k)) => *k,
            _ => return Err(ErrKind::Syntax),
        };
        self.p += 1;
        if !self.agg_ok || self.in_agg {
            return Err(ErrKind::Syntax);
        }
        self.saw_agg = true;
        let f = match name {
            "COUNT" => AggF::Count,
            "SUM" => AggF::Sum,
            "MIN" => AggF::Min,
            _ => AggF::Max,
        };
        self.expect_sym("(")?;
        let mut distinct = false;
        let mut arg: Option<Box<Expr>> = None;
        if self.is_sym("*") {
            if f != AggF::Count {
                return Err(ErrKind::Syntax);
            }
            self.p += 1;
        } else {
            if self.eat_kw("DISTINCT") {
                if f != AggF::Count {
                    return Err(ErrKind::Syntax);
                }
                distinct = true;
            }
            self.in_agg = true;
            let e = self.expr();
            self.in_agg = false;
            arg = Some(Box::new(e?));
        }
        self.expect_sym(")")?;
        Ok(Expr::new(st, self.p, K::Agg { f, distinct, arg }))
    }

    fn scalar_call(&mut self) -> R<Expr> {
        let st = self.p;
        let name: &'static str = match self.peek() {
            Some(Tok::Kw(k)) => *k,
            _ => return Err(ErrKind::Syntax),
        };
        self.p += 1;
        self.expect_sym("(")?;
        let mut args = Vec::new();
        loop {
            args.push(self.expr()?);
            if !self.eat_sym(",") {
                break;
            }
        }
        self.expect_sym(")")?;
        let (f, ok) = match name {
            "COALESCE" => (Func::Coalesce, !args.is_empty()),
            "LENGTH" => (Func::Length, args.len() == 1),
            "UPPER" => (Func::Upper, args.len() == 1),
            _ => (Func::Abs, args.len() == 1),
        };
        if !ok {
            return Err(ErrKind::Syntax);
        }
        Ok(Expr::new(st, self.p, K::Func(f, args)))
    }

    fn alias_opt(&mut self, table: &str) -> R<String> {
        if self.eat_kw("AS") {
            self.ident()
        } else {
            Ok(table.to_string())
        }
    }

    fn select(&mut self) -> R<Select> {
        let distinct = self.eat_kw("DISTINCT");
        self.agg_ok = true;
        let mut star = false;
        let mut items = Vec::new();
        if self.eat_sym("*") {
            star = true;
        } else {
            loop {
                let expr = self.expr()?;
                let alias = if self.eat_kw("AS") { Some(self.ident()?) } else { None };
                items.push(SelItem { expr, alias });
                if !self.eat_sym(",") {
                    break;
                }
            }
        }
        self.expect_kw("FROM")?;
        let mut sources = Vec::new();
        let table = self.ident()?;
        let alias = self.alias_opt(&table)?;
        sources.push(Source { table, alias, left: false, on: None });
        loop {
            let left = if self.eat_kw("LEFT") {
                self.expect_kw("JOIN")?;
                true
            } else if self.eat_kw("JOIN") {
                false
            } else {
                break;
            };
            let table = self.ident()?;
            let alias = self.alias_opt(&table)?;
            self.expect_kw("ON")?;
            self.agg_ok = false;
            let on = self.expr()?;
            sources.push(Source { table, alias, left, on: Some(on) });
        }
        let where_ = if self.eat_kw("WHERE") {
            self.agg_ok = false;
            Some(self.expr()?)
        } else {
            None
        };
        let mut group = Vec::new();
        if self.eat_kw("GROUP") {
            self.expect_kw("BY")?;
            self.agg_ok = false;
            loop {
                group.push(self.expr()?);
                if !self.eat_sym(",") {
                    break;
                }
            }
        }
        let having = if self.eat_kw("HAVING") {
            self.agg_ok = true;
            Some(self.expr()?)
        } else {
            None
        };
        let mut order = Vec::new();
        if self.eat_kw("ORDER") {
            self.expect_kw("BY")?;
            self.agg_ok = true;
            loop {
                let expr = self.expr()?;
                let desc = if self.eat_kw("DESC") {
                    true
                } else {
                    self.eat_kw("ASC");
                    false
                };
                order.push(OrderKey { expr, desc });
                if !self.eat_sym(",") {
                    break;
                }
            }
        }
        let mut limit = None;
        if self.eat_kw("LIMIT") {
            let n = self.number()?;
            let m = if self.eat_kw("OFFSET") { self.number()? } else { 0 };
            limit = Some((n, m));
        }
        if self.p != self.t.len() {
            return Err(ErrKind::Syntax);
        }
        Ok(Select {
            distinct,
            star,
            items,
            sources,
            where_,
            group,
            having,
            order,
            limit,
            saw_agg: self.saw_agg,
        })
    }
}

// ---------------------------------------------------------------------------
// Name resolution
// ---------------------------------------------------------------------------

#[derive(Clone, Debug)]
struct SrcInfo {
    alias: String,
    cols: Vec<String>,
    offset: usize,
}

#[derive(Clone, Debug)]
struct AggSpec {
    f: AggF,
    distinct: bool,
    arg: Option<Expr>,
}

struct RCx {
    grouped: bool,
    in_agg: bool,
    gspans: Vec<(usize, usize)>,
    gcols: Vec<Option<usize>>,
    aggs: Vec<AggSpec>,
}

impl RCx {
    fn new(grouped: bool) -> RCx {
        RCx { grouped, in_agg: false, gspans: Vec::new(), gcols: Vec::new(), aggs: Vec::new() }
    }
}

fn span_eq(toks: &[Tok], a: (usize, usize), b: (usize, usize)) -> bool {
    a.0 < a.1 && b.0 < b.1 && toks[a.0..a.1] == toks[b.0..b.1]
}

fn lookup(scope: &[SrcInfo], qual: Option<&str>, name: &str) -> R<usize> {
    match qual {
        None => {
            let mut found = None;
            let mut count = 0;
            for s in scope {
                for (i, c) in s.cols.iter().enumerate() {
                    if c.as_str() == name {
                        count += 1;
                        found = Some(s.offset + i);
                    }
                }
            }
            if count == 1 {
                Ok(found.unwrap())
            } else {
                Err(ErrKind::Name)
            }
        }
        Some(q) => {
            let s = scope.iter().find(|s| s.alias.as_str() == q).ok_or(ErrKind::Name)?;
            let i = s.cols.iter().position(|c| c.as_str() == name).ok_or(ErrKind::Name)?;
            Ok(s.offset + i)
        }
    }
}

fn resolve(e: &mut Expr, scope: &[SrcInfo], toks: &[Tok], cx: &mut RCx) -> R<()> {
    if cx.grouped && !cx.in_agg {
        if let Some(i) = cx.gspans.iter().position(|g| span_eq(toks, e.span, *g)) {
            e.kind = K::GroupRef(i);
            return Ok(());
        }
        // pre-resolved star columns match a GROUP BY column by index
        let pre = match &e.kind {
            K::Col { idx: Some(ix), .. } => Some(*ix),
            _ => None,
        };
        if let Some(ix) = pre {
            if let Some(i) = cx.gcols.iter().position(|g| *g == Some(ix)) {
                e.kind = K::GroupRef(i);
                return Ok(());
            }
        }
    }
    if matches!(e.kind, K::Agg { .. }) {
        let old = std::mem::replace(&mut e.kind, K::Lit(Null));
        if let K::Agg { f, distinct, arg } = old {
            let mut arg: Option<Expr> = arg.map(|b| *b);
            if let Some(a) = arg.as_mut() {
                let saved = cx.in_agg;
                cx.in_agg = true;
                let r = resolve(a, scope, toks, cx);
                cx.in_agg = saved;
                r?;
            }
            let j = cx.aggs.len();
            cx.aggs.push(AggSpec { f, distinct, arg });
            e.kind = K::AggRef(j);
        }
        return Ok(());
    }
    match &mut e.kind {
        K::Lit(_) | K::GroupRef(_) | K::AggRef(_) | K::Agg { .. } => Ok(()),
        K::Col { qual, name, idx } => {
            if cx.grouped && !cx.in_agg {
                return Err(ErrKind::Name);
            }
            if idx.is_none() {
                *idx = Some(lookup(scope, qual.as_deref(), name.as_str())?);
            }
            Ok(())
        }
        K::Neg(a) | K::Not(a) | K::IsNull(a, _) => resolve(a, scope, toks, cx),
        K::Bin(_, a, b) | K::Like(a, b, _) => {
            resolve(a, scope, toks, cx)?;
            resolve(b, scope, toks, cx)
        }
        K::In(a, list, _) => {
            resolve(a, scope, toks, cx)?;
            for x in list.iter_mut() {
                resolve(x, scope, toks, cx)?;
            }
            Ok(())
        }
        K::Between(a, b, c, _) => {
            resolve(a, scope, toks, cx)?;
            resolve(b, scope, toks, cx)?;
            resolve(c, scope, toks, cx)
        }
        K::Case(ws, els) => {
            for (c, r) in ws.iter_mut() {
                resolve(c, scope, toks, cx)?;
                resolve(r, scope, toks, cx)?;
            }
            if let Some(x) = els {
                resolve(x, scope, toks, cx)?;
            }
            Ok(())
        }
        K::Func(_, args) => {
            for x in args.iter_mut() {
                resolve(x, scope, toks, cx)?;
            }
            Ok(())
        }
        K::Unknown => Err(ErrKind::Name),
    }
}

fn plain_col_name(toks: &[Tok], sp: (usize, usize)) -> Option<String> {
    if sp.0 >= sp.1 {
        return None;
    }
    match &toks[sp.0..sp.1] {
        [Tok::Id(n)] => Some(n.clone()),
        [Tok::Id(_), Tok::Sym("."), Tok::Id(n)] => Some(n.clone()),
        _ => None,
    }
}

fn number_literal(toks: &[Tok], sp: (usize, usize)) -> Option<usize> {
    if sp.1 == sp.0 + 1 {
        if let Tok::Num(d) = &toks[sp.0] {
            return parse_num(d, false).map(|v| v as usize);
        }
    }
    None
}

fn ident_only(toks: &[Tok], sp: (usize, usize)) -> Option<String> {
    if sp.1 == sp.0 + 1 {
        if let Tok::Id(n) = &toks[sp.0] {
            return Some(n.clone());
        }
    }
    None
}

// ---------------------------------------------------------------------------
// Evaluation helpers
// ---------------------------------------------------------------------------

struct Ctx<'a> {
    row: &'a [Value],
    keys: &'a [Value],
    aggs: &'a [Value],
}

fn truth(v: &Value) -> R<Option<bool>> {
    match v {
        Null => Ok(None),
        Int(n) => Ok(Some(*n != 0)),
        Text(_) => Err(ErrKind::Value),
    }
}

fn to_val(b: Option<bool>) -> Value {
    match b {
        Some(true) => Int(1),
        Some(false) => Int(0),
        None => Null,
    }
}

fn and3(a: Option<bool>, b: Option<bool>) -> Option<bool> {
    match (a, b) {
        (Some(false), _) | (_, Some(false)) => Some(false),
        (Some(true), Some(true)) => Some(true),
        _ => None,
    }
}

fn or3(a: Option<bool>, b: Option<bool>) -> Option<bool> {
    match (a, b) {
        (Some(true), _) | (_, Some(true)) => Some(true),
        (Some(false), Some(false)) => Some(false),
        _ => None,
    }
}

fn not3(a: Option<bool>) -> Option<bool> {
    a.map(|x| !x)
}

fn text_of(v: &Value) -> String {
    match v {
        Null => String::new(),
        Int(n) => n.to_string(),
        Text(s) => s.clone(),
    }
}

// Comparison order for non-NULL values: numbers < texts; texts by code point.
fn cmp_vals(a: &Value, b: &Value) -> Ordering {
    match (a, b) {
        (Int(x), Int(y)) => x.cmp(y),
        (Text(x), Text(y)) => x.cmp(y),
        (Int(_), Text(_)) => Ordering::Less,
        (Text(_), Int(_)) => Ordering::Greater,
        _ => Ordering::Equal,
    }
}

// Sort order: NULL first, then as cmp_vals.
fn order_cmp(a: &Value, b: &Value) -> Ordering {
    match (a, b) {
        (Null, Null) => Ordering::Equal,
        (Null, _) => Ordering::Less,
        (_, Null) => Ordering::Greater,
        _ => cmp_vals(a, b),
    }
}

fn cmp3(x: &Value, y: &Value, f: impl Fn(Ordering) -> bool) -> Option<bool> {
    if matches!(x, Null) || matches!(y, Null) {
        None
    } else {
        Some(f(cmp_vals(x, y)))
    }
}

fn arith(op: BinOp, x: &Value, y: &Value) -> R<Value> {
    if matches!(x, Null) || matches!(y, Null) {
        return Ok(Null);
    }
    let (a, b) = match (x, y) {
        (Int(a), Int(b)) => (*a, *b),
        _ => return Err(ErrKind::Value),
    };
    let r = match op {
        BinOp::Add => a.checked_add(b),
        BinOp::Sub => a.checked_sub(b),
        BinOp::Mul => a.checked_mul(b),
        BinOp::Div => {
            if b == 0 {
                return Ok(Null);
            }
            a.checked_div(b)
        }
        _ => {
            if b == 0 {
                return Ok(Null);
            }
            Some(a.wrapping_rem(b))
        }
    };
    r.map(Int).ok_or(ErrKind::Value)
}

fn like_match(s: &str, p: &str) -> bool {
    let s: Vec<char> = s.chars().collect();
    let p: Vec<char> = p.chars().collect();
    let (mut i, mut j) = (0usize, 0usize);
    let mut star: Option<usize> = None;
    let mut mark = 0usize;
    while i < s.len() {
        if j < p.len() && p[j] == '%' {
            star = Some(j);
            mark = i;
            j += 1;
        } else if j < p.len() && (p[j] == '_' || p[j] == s[i]) {
            i += 1;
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

fn eval(e: &Expr, cx: &Ctx) -> R<Value> {
    match &e.kind {
        K::Lit(v) => Ok(v.clone()),
        K::Col { idx, .. } => Ok(cx.row[idx.unwrap()].clone()),
        K::GroupRef(i) => Ok(cx.keys[*i].clone()),
        K::AggRef(i) => Ok(cx.aggs[*i].clone()),
        K::Neg(a) => match eval(a, cx)? {
            Null => Ok(Null),
            Int(n) => n.checked_neg().map(Int).ok_or(ErrKind::Value),
            Text(_) => Err(ErrKind::Value),
        },
        K::Not(a) => {
            let v = eval(a, cx)?;
            Ok(to_val(not3(truth(&v)?)))
        }
        K::Bin(op, a, b) => {
            let x = eval(a, cx)?;
            let y = eval(b, cx)?;
            match op {
                BinOp::And => Ok(to_val(and3(truth(&x)?, truth(&y)?))),
                BinOp::Or => Ok(to_val(or3(truth(&x)?, truth(&y)?))),
                BinOp::Concat => {
                    if matches!(x, Null) || matches!(y, Null) {
                        Ok(Null)
                    } else {
                        Ok(Text(text_of(&x) + &text_of(&y)))
                    }
                }
                BinOp::Add | BinOp::Sub | BinOp::Mul | BinOp::Div | BinOp::Mod => {
                    arith(*op, &x, &y)
                }
                _ => {
                    if matches!(x, Null) || matches!(y, Null) {
                        return Ok(Null);
                    }
                    let o = cmp_vals(&x, &y);
                    let r = match op {
                        BinOp::Eq => o == Ordering::Equal,
                        BinOp::Ne => o != Ordering::Equal,
                        BinOp::Lt => o == Ordering::Less,
                        BinOp::Le => o != Ordering::Greater,
                        BinOp::Gt => o == Ordering::Greater,
                        _ => o != Ordering::Less,
                    };
                    Ok(Int(r as i64))
                }
            }
        }
        K::IsNull(a, neg) => {
            let v = eval(a, cx)?;
            Ok(Int(((matches!(v, Null)) != *neg) as i64))
        }
        K::In(a, list, neg) => {
            let x = eval(a, cx)?;
            let mut vals = Vec::with_capacity(list.len());
            for l in list {
                vals.push(eval(l, cx)?);
            }
            let r = if matches!(x, Null) {
                None
            } else {
                let mut found = false;
                let mut any_null = false;
                for v in &vals {
                    if matches!(v, Null) {
                        any_null = true;
                    } else if *v == x {
                        found = true;
                    }
                }
                if found {
                    Some(true)
                } else if any_null {
                    None
                } else {
                    Some(false)
                }
            };
            Ok(to_val(if *neg { not3(r) } else { r }))
        }
        K::Between(a, lo, hi, neg) => {
            let x = eval(a, cx)?;
            let l = eval(lo, cx)?;
            let h = eval(hi, cx)?;
            let c1 = cmp3(&x, &l, |o| o != Ordering::Less);
            let c2 = cmp3(&x, &h, |o| o != Ordering::Greater);
            let r = and3(c1, c2);
            Ok(to_val(if *neg { not3(r) } else { r }))
        }
        K::Like(a, p, neg) => {
            let x = eval(a, cx)?;
            let y = eval(p, cx)?;
            if matches!(x, Null) || matches!(y, Null) {
                return Ok(Null);
            }
            let m = like_match(&text_of(&x), &text_of(&y));
            Ok(Int((m != *neg) as i64))
        }
        K::Case(ws, els) => {
            for (c, r) in ws {
                if truth(&eval(c, cx)?)? == Some(true) {
                    return eval(r, cx);
                }
            }
            match els {
                Some(x) => eval(x, cx),
                None => Ok(Null),
            }
        }
        K::Func(f, args) => match f {
            Func::Coalesce => {
                for a in args {
                    let v = eval(a, cx)?;
                    if !matches!(v, Null) {
                        return Ok(v);
                    }
                }
                Ok(Null)
            }
            Func::Length => {
                let v = eval(&args[0], cx)?;
                Ok(match v {
                    Null => Null,
                    Int(n) => Int(n.to_string().chars().count() as i64),
                    Text(s) => Int(s.chars().count() as i64),
                })
            }
            Func::Upper => {
                let v = eval(&args[0], cx)?;
                Ok(match v {
                    Null => Null,
                    Int(n) => Text(n.to_string()),
                    Text(s) => Text(s.to_ascii_uppercase()),
                })
            }
            Func::Abs => {
                let v = eval(&args[0], cx)?;
                match v {
                    Null => Ok(Null),
                    Int(n) => n.checked_abs().map(Int).ok_or(ErrKind::Value),
                    Text(_) => Err(ErrKind::Value),
                }
            }
        },
        K::Agg { .. } | K::Unknown => Err(ErrKind::Name),
    }
}

fn agg_value(spec: &AggSpec, vals: &[Value], nrows: usize) -> R<Value> {
    match spec.f {
        AggF::Count => {
            if spec.arg.is_none() {
                return Ok(Int(nrows as i64));
            }
            if spec.distinct {
                let set: HashSet<&Value> = vals.iter().filter(|v| !matches!(v, Null)).collect();
                Ok(Int(set.len() as i64))
            } else {
                Ok(Int(vals.iter().filter(|v| !matches!(v, Null)).count() as i64))
            }
        }
        AggF::Sum => {
            let mut total: i128 = 0;
            let mut any = false;
            for v in vals {
                match v {
                    Null => {}
                    Int(n) => {
                        total += *n as i128;
                        any = true;
                    }
                    Text(_) => return Err(ErrKind::Value),
                }
            }
            if !any {
                return Ok(Null);
            }
            if total < i64::MIN as i128 || total > i64::MAX as i128 {
                return Err(ErrKind::Value);
            }
            Ok(Int(total as i64))
        }
        AggF::Min | AggF::Max => {
            let mut best: Option<&Value> = None;
            for v in vals {
                if matches!(v, Null) {
                    continue;
                }
                best = match best {
                    None => Some(v),
                    Some(b) => {
                        let o = cmp_vals(v, b);
                        let take = if spec.f == AggF::Min {
                            o == Ordering::Less
                        } else {
                            o == Ordering::Greater
                        };
                        Some(if take { v } else { b })
                    }
                };
            }
            Ok(best.cloned().unwrap_or(Null))
        }
    }
}

// ---------------------------------------------------------------------------
// Query execution
// ---------------------------------------------------------------------------

struct Table {
    cols: Vec<String>,
    rows: Vec<Vec<Value>>,
}

struct Group {
    keys: Vec<Value>,
    nrows: usize,
    args: Vec<Vec<Value>>,
}

impl Group {
    fn new(keys: Vec<Value>, nagg: usize) -> Group {
        Group { keys, nrows: 0, args: vec![Vec::new(); nagg] }
    }
}

enum OKey {
    Item(usize),
    Expr(Expr),
}

struct Plan {
    gexprs: Vec<Expr>,
    aggs: Vec<AggSpec>,
    having: Option<Expr>,
    items: Vec<Expr>,
    order: Vec<(OKey, bool)>,
    distinct: bool,
    limit: Option<(usize, usize)>,
}

fn emit(plan: &Plan, ctx: &Ctx) -> R<Option<(Vec<Value>, Vec<Value>)>> {
    if let Some(h) = &plan.having {
        if truth(&eval(h, ctx)?)? != Some(true) {
            return Ok(None);
        }
    }
    let mut out = Vec::with_capacity(plan.items.len());
    for it in &plan.items {
        out.push(eval(it, ctx)?);
    }
    let mut keys = Vec::with_capacity(plan.order.len());
    for (k, _) in &plan.order {
        let v = match k {
            OKey::Item(i) => out[*i].clone(),
            OKey::Expr(e) => eval(e, ctx)?,
        };
        keys.push(v);
    }
    Ok(Some((keys, out)))
}

fn run_select(db: &HashMap<String, Table>, toks: &[Tok], mut sel: Select) -> R<Vec<Vec<Value>>> {
    // sources and their column offsets
    let mut srcs: Vec<SrcInfo> = Vec::new();
    let mut offset = 0usize;
    for s in &sel.sources {
        let t = db.get(&s.table).ok_or(ErrKind::Name)?;
        if srcs.iter().any(|x| x.alias == s.alias) {
            return Err(ErrKind::Name);
        }
        srcs.push(SrcInfo { alias: s.alias.clone(), cols: t.cols.clone(), offset });
        offset += t.cols.len();
    }

    // static resolution
    for k in 0..sel.sources.len() {
        if let Some(on) = sel.sources[k].on.as_mut() {
            resolve(on, &srcs[..=k], toks, &mut RCx::new(false))?;
        }
    }
    if let Some(w) = sel.where_.as_mut() {
        resolve(w, &srcs, toks, &mut RCx::new(false))?;
    }

    let grouped = !sel.group.is_empty() || sel.saw_agg;
    let mut gexprs = std::mem::take(&mut sel.group);
    let mut cx = RCx::new(false);
    for g in gexprs.iter_mut() {
        resolve(g, &srcs, toks, &mut cx)?;
    }
    cx.gspans = gexprs.iter().map(|g| g.span).collect();
    cx.gcols = gexprs
        .iter()
        .map(|g| match &g.kind {
            K::Col { idx, .. } => *idx,
            _ => None,
        })
        .collect();
    cx.grouped = grouped;

    // items
    let mut items: Vec<Expr> = Vec::new();
    let mut names: Vec<Option<String>> = Vec::new();
    if sel.star {
        for s in &srcs {
            for (ci, c) in s.cols.iter().enumerate() {
                items.push(Expr::new(
                    0,
                    0,
                    K::Col { qual: None, name: c.clone(), idx: Some(s.offset + ci) },
                ));
                names.push(Some(c.clone()));
            }
        }
    } else {
        for it in std::mem::take(&mut sel.items) {
            names.push(it.alias.clone().or_else(|| plain_col_name(toks, it.expr.span)));
            items.push(it.expr);
        }
    }
    for it in items.iter_mut() {
        resolve(it, &srcs, toks, &mut cx)?;
    }

    let having = match sel.having.take() {
        Some(mut h) => {
            resolve(&mut h, &srcs, toks, &mut cx)?;
            Some(h)
        }
        None => None,
    };

    // ORDER BY keys
    let mut okeys: Vec<(OKey, bool)> = Vec::new();
    for ok in std::mem::take(&mut sel.order) {
        let sp = ok.expr.span;
        if let Some(n) = number_literal(toks, sp) {
            if n == 0 || n > items.len() {
                return Err(ErrKind::Name);
            }
            okeys.push((OKey::Item(n - 1), ok.desc));
            continue;
        }
        if let Some(name) = ident_only(toks, sp) {
            if let Some(i) = names.iter().position(|n| n.as_deref() == Some(name.as_str())) {
                okeys.push((OKey::Item(i), ok.desc));
                continue;
            }
        }
        if sel.distinct {
            if let Some(i) = items.iter().position(|it| span_eq(toks, it.span, sp)) {
                okeys.push((OKey::Item(i), ok.desc));
                continue;
            }
            // a plain column that is the same column as an item
            let mut tmp = ok.expr.clone();
            resolve(&mut tmp, &srcs, toks, &mut RCx::new(false))?;
            let target = match &tmp.kind {
                K::Col { idx: Some(ix), .. } => Some(*ix),
                _ => None,
            };
            if let Some(ix) = target {
                let pos = items.iter().position(|it| match &it.kind {
                    K::Col { idx: Some(j), .. } => *j == ix,
                    _ => false,
                });
                if let Some(i) = pos {
                    okeys.push((OKey::Item(i), ok.desc));
                    continue;
                }
            }
            return Err(ErrKind::Name);
        }
        let mut e = ok.expr;
        resolve(&mut e, &srcs, toks, &mut cx)?;
        okeys.push((OKey::Expr(e), ok.desc));
    }

    let plan = Plan {
        gexprs,
        aggs: cx.aggs,
        having,
        items,
        order: okeys,
        distinct: sel.distinct,
        limit: sel.limit,
    };

    // FROM and JOIN
    let t0 = &db[&sel.sources[0].table];
    let mut rows: Vec<Vec<Value>> = t0.rows.clone();
    for k in 1..sel.sources.len() {
        let s = &sel.sources[k];
        let t = &db[&s.table];
        let on = s.on.as_ref().ok_or(ErrKind::Syntax)?;
        let mut next: Vec<Vec<Value>> = Vec::new();
        for l in &rows {
            let mut matched = false;
            for r in &t.rows {
                let mut comb: Vec<Value> = Vec::with_capacity(l.len() + r.len());
                comb.extend(l.iter().cloned());
                comb.extend(r.iter().cloned());
                let ctx = Ctx { row: &comb, keys: &[], aggs: &[] };
                if truth(&eval(on, &ctx)?)? == Some(true) {
                    matched = true;
                    next.push(comb);
                }
            }
            if !matched && s.left {
                let mut comb = l.clone();
                comb.extend(std::iter::repeat_n(Null, t.cols.len()));
                next.push(comb);
            }
        }
        rows = next;
    }

    // WHERE
    if let Some(w) = &sel.where_ {
        let mut kept: Vec<Vec<Value>> = Vec::with_capacity(rows.len());
        for r in rows {
            let keep = {
                let ctx = Ctx { row: &r, keys: &[], aggs: &[] };
                truth(&eval(w, &ctx)?)? == Some(true)
            };
            if keep {
                kept.push(r);
            }
        }
        rows = kept;
    }

    // projection (grouped or not)
    let mut outs: Vec<(Vec<Value>, Vec<Value>)> = Vec::new();
    if !grouped {
        for r in &rows {
            let ctx = Ctx { row: r, keys: &[], aggs: &[] };
            if let Some(x) = emit(&plan, &ctx)? {
                outs.push(x);
            }
        }
    } else {
        let nagg = plan.aggs.len();
        let mut groups: Vec<Group> = Vec::new();
        let mut index: HashMap<Vec<Value>, usize> = HashMap::new();
        if plan.gexprs.is_empty() {
            groups.push(Group::new(Vec::new(), nagg));
            index.insert(Vec::new(), 0);
        }
        for r in &rows {
            let ctx = Ctx { row: r, keys: &[], aggs: &[] };
            let mut key = Vec::with_capacity(plan.gexprs.len());
            for g in &plan.gexprs {
                key.push(eval(g, &ctx)?);
            }
            let found = index.get(&key).copied();
            let gi = match found {
                Some(i) => i,
                None => {
                    let i = groups.len();
                    groups.push(Group::new(key.clone(), nagg));
                    index.insert(key, i);
                    i
                }
            };
            let grp = &mut groups[gi];
            grp.nrows += 1;
            for (j, spec) in plan.aggs.iter().enumerate() {
                if let Some(a) = &spec.arg {
                    grp.args[j].push(eval(a, &ctx)?);
                }
            }
        }
        for grp in &groups {
            let mut aggv = Vec::with_capacity(nagg);
            for (j, spec) in plan.aggs.iter().enumerate() {
                aggv.push(agg_value(spec, &grp.args[j], grp.nrows)?);
            }
            let ctx = Ctx { row: &[], keys: &grp.keys, aggs: &aggv };
            if let Some(x) = emit(&plan, &ctx)? {
                outs.push(x);
            }
        }
    }

    // DISTINCT
    if plan.distinct {
        let mut seen: HashSet<Vec<Value>> = HashSet::new();
        outs.retain(|(_, o)| seen.insert(o.clone()));
    }

    // ORDER BY (stable)
    if !plan.order.is_empty() {
        let dirs: Vec<bool> = plan.order.iter().map(|(_, d)| *d).collect();
        outs.sort_by(|a, b| {
            for (i, &d) in dirs.iter().enumerate() {
                let mut o = order_cmp(&a.0[i], &b.0[i]);
                if d {
                    o = o.reverse();
                }
                if o != Ordering::Equal {
                    return o;
                }
            }
            Ordering::Equal
        });
    }

    // LIMIT
    let mut result: Vec<Vec<Value>> = outs.into_iter().map(|(_, o)| o).collect();
    if let Some((n, m)) = plan.limit {
        result = result.into_iter().skip(m).take(n).collect();
    }
    Ok(result)
}

fn run_select_stmt(db: &HashMap<String, Table>, toks: &[Tok]) -> R<Vec<Vec<Value>>> {
    let mut p = Parser::new(toks, 1);
    let sel = p.select()?;
    run_select(db, toks, sel)
}

// TABLE name ( col, col ... )
fn create_table(toks: &[Tok], db: &mut HashMap<String, Table>) {
    let name = match toks.get(1) {
        Some(Tok::Id(n)) => n.clone(),
        _ => return,
    };
    if toks.get(2) != Some(&Tok::Sym("(")) {
        return;
    }
    let mut cols = Vec::new();
    let mut i = 3;
    loop {
        match toks.get(i) {
            Some(Tok::Id(c)) => cols.push(c.clone()),
            _ => return,
        }
        i += 1;
        match toks.get(i) {
            Some(Tok::Sym(",")) => i += 1,
            Some(Tok::Sym(")")) => break,
            _ => return,
        }
    }
    db.insert(name, Table { cols, rows: Vec::new() });
}

// INSERT name VALUES (lit, ...), (lit, ...)
fn insert_rows(toks: &[Tok], db: &mut HashMap<String, Table>) {
    let name = match toks.get(1) {
        Some(Tok::Id(n)) => n.clone(),
        _ => return,
    };
    if toks.get(2) != Some(&Tok::Kw("VALUES")) {
        return;
    }
    let mut new_rows: Vec<Vec<Value>> = Vec::new();
    let mut i = 3;
    loop {
        if toks.get(i) != Some(&Tok::Sym("(")) {
            return;
        }
        i += 1;
        let mut row = Vec::new();
        loop {
            let neg = if toks.get(i) == Some(&Tok::Sym("-")) {
                i += 1;
                true
            } else {
                false
            };
            let v = match toks.get(i) {
                Some(Tok::Num(d)) => Int(parse_num(d, neg).unwrap_or(0)),
                Some(Tok::Str(s)) if !neg => Text(s.clone()),
                Some(Tok::Kw("NULL")) if !neg => Null,
                _ => return,
            };
            i += 1;
            row.push(v);
            match toks.get(i) {
                Some(Tok::Sym(",")) => i += 1,
                Some(Tok::Sym(")")) => {
                    i += 1;
                    break;
                }
                _ => return,
            }
        }
        new_rows.push(row);
        match toks.get(i) {
            Some(Tok::Sym(",")) => i += 1,
            None => break,
            _ => return,
        }
    }
    if let Some(t) = db.get_mut(&name) {
        t.rows.extend(new_rows);
    }
}

fn main() {
    let mut raw = Vec::new();
    let _ = io::stdin().read_to_end(&mut raw);
    let text = String::from_utf8_lossy(&raw);

    let mut db: HashMap<String, Table> = HashMap::new();
    let mut out = String::new();

    for line in text.lines() {
        let toks = tokenize(line);
        match toks.first() {
            None => continue,
            Some(Tok::Kw("TABLE")) => create_table(&toks, &mut db),
            Some(Tok::Kw("INSERT")) => insert_rows(&toks, &mut db),
            Some(Tok::Kw("SELECT")) => match run_select_stmt(&db, &toks) {
                Ok(rows) => {
                    let n = rows.len();
                    for row in rows {
                        let cells: Vec<String> = row
                            .iter()
                            .map(|v| match v {
                                Null => "NULL".to_string(),
                                Int(x) => x.to_string(),
                                Text(s) => s.clone(),
                            })
                            .collect();
                        out.push_str(&cells.join("|"));
                        out.push('\n');
                    }
                    out.push_str(&format!("({} rows)\n", n));
                }
                Err(k) => {
                    out.push_str("ERROR ");
                    out.push_str(kind_name(k));
                    out.push('\n');
                }
            },
            _ => out.push_str("ERROR SYNTAX\n"),
        }
    }

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    let _ = lock.write_all(out.as_bytes());
    let _ = lock.flush();
}
