use std::collections::HashMap;
use std::io::{self, Read, Write};
use std::rc::Rc;

// ======================= data model =======================

enum Value {
    Str(String),
    Num(String),
    Bool(bool),
    List(Vec<Value>),
    Obj(Obj),
}

#[derive(Default)]
struct Obj {
    keys: Vec<String>,
    vals: Vec<Value>,
    idx: HashMap<String, usize>,
}

impl Obj {
    fn get(&self, k: &str) -> Option<&Value> {
        self.idx.get(k).map(|&i| &self.vals[i])
    }
    fn get_mut(&mut self, k: &str) -> Option<&mut Value> {
        let i = *self.idx.get(k)?;
        self.vals.get_mut(i)
    }
    fn contains(&self, k: &str) -> bool {
        self.idx.contains_key(k)
    }
    fn set(&mut self, k: &str, v: Value) {
        if let Some(&i) = self.idx.get(k) {
            self.vals[i] = v;
            return;
        }
        self.idx.insert(k.to_string(), self.vals.len());
        self.keys.push(k.to_string());
        self.vals.push(v);
    }
    fn len(&self) -> usize {
        self.vals.len()
    }
    fn iter<'a>(&'a self) -> impl Iterator<Item = (&'a String, &'a Value)> + 'a {
        self.keys.iter().zip(self.vals.iter())
    }
}

fn is_index(s: &str) -> bool {
    !s.is_empty() && s.bytes().all(|b| b.is_ascii_digit())
}

fn parse_value(s: &str) -> Option<Value> {
    if let Some(rest) = s.strip_prefix('"') {
        let mut out = String::new();
        let mut it = rest.chars();
        loop {
            match it.next()? {
                '"' => break,
                '\\' => match it.next()? {
                    '"' => out.push('"'),
                    '\\' => out.push('\\'),
                    'n' => out.push('\n'),
                    c => {
                        out.push('\\');
                        out.push(c);
                    }
                },
                c => out.push(c),
            }
        }
        return Some(Value::Str(out));
    }
    Some(match s {
        "true" => Value::Bool(true),
        "false" => Value::Bool(false),
        "[]" => Value::List(Vec::new()),
        "{}" => Value::Obj(Obj::default()),
        _ => {
            let digits = s.strip_prefix('-').unwrap_or(s);
            if is_index(digits) {
                Value::Num(s.to_string())
            } else {
                Value::Str(s.to_string())
            }
        }
    })
}

/// The child `seg` of `node`; created as `make` if missing (objects) or appended (lists).
fn child_or_create<'a>(node: &'a mut Value, seg: &str, make: Value) -> Option<&'a mut Value> {
    match node {
        Value::List(items) => {
            if !is_index(seg) {
                return None;
            }
            let i: usize = seg.parse().ok()?;
            if i == items.len() {
                items.push(make);
            }
            items.get_mut(i)
        }
        Value::Obj(o) => {
            if !o.contains(seg) {
                o.set(seg, make);
            }
            o.get_mut(seg)
        }
        _ => None,
    }
}

fn set_child(node: &mut Value, seg: &str, v: Value) {
    match node {
        Value::List(items) => {
            if is_index(seg) {
                let i: usize = match seg.parse() {
                    Ok(i) => i,
                    Err(_) => return,
                };
                if i < items.len() {
                    items[i] = v;
                } else if i == items.len() {
                    items.push(v);
                }
            }
        }
        Value::Obj(o) => o.set(seg, v),
        _ => {}
    }
}

fn insert(node: &mut Value, segs: &[&str], v: Value) {
    let first = segs[0];
    if segs.len() == 1 {
        set_child(node, first, v);
        return;
    }
    let make = if is_index(segs[1]) {
        Value::List(Vec::new())
    } else {
        Value::Obj(Obj::default())
    };
    if let Some(child) = child_or_create(node, first, make) {
        insert(child, &segs[1..], v);
    }
}

fn parse_data_line(line: &str, data: &mut Value) {
    let Some(idx) = line.find(" = ") else { return };
    let path = &line[..idx];
    if path.is_empty() {
        return;
    }
    let Some(v) = parse_value(&line[idx + 3..]) else { return };
    let segs: Vec<&str> = path.split('.').collect();
    insert(data, &segs, v);
}

/// Empty: missing (handled by caller), false, "", zero number, empty list.
fn value_empty(v: &Value) -> bool {
    match v {
        Value::Str(s) => s.is_empty(),
        Value::Num(s) => s.trim_start_matches('-').bytes().all(|b| b == b'0'),
        Value::Bool(b) => !*b,
        Value::List(l) => l.is_empty(),
        Value::Obj(_) => false,
    }
}

fn print_value(v: &Value, out: &mut String) {
    match v {
        Value::Str(s) | Value::Num(s) => out.push_str(s),
        Value::Bool(b) => out.push_str(if *b { "true" } else { "false" }),
        Value::List(l) => {
            for (i, x) in l.iter().enumerate() {
                if i > 0 {
                    out.push(',');
                }
                print_value(x, out);
            }
        }
        Value::Obj(_) => out.push_str("[object]"),
    }
}

// ======================= template parsing =======================

#[derive(Clone, Copy, PartialEq)]
enum SecKind {
    Hash,
    Inv,
    Each,
    If,
}

enum Target {
    Dot,
    Special(String),
    Names(Vec<String>),
}

struct Path {
    up: usize,
    target: Target,
}

fn parse_path(s: &str) -> Path {
    let mut up = 0;
    let mut rest = s;
    while let Some(r) = rest.strip_prefix("../") {
        up += 1;
        rest = r;
    }
    let target = if rest == "." {
        Target::Dot
    } else if let Some(n) = rest.strip_prefix('@') {
        Target::Special(n.to_string())
    } else {
        Target::Names(rest.split('.').map(|x| x.to_string()).collect())
    };
    Path { up, target }
}

enum TNode {
    Text(String),
    Var {
        path: Path,
        escape: bool,
    },
    Sec {
        kind: SecKind,
        path: Path,
        body: Vec<TNode>,
        els: Option<Vec<TNode>>,
    },
    Partial {
        name: String,
        indent: String,
    },
}

enum TagKind {
    Comment,
    Delim(String, String),
    Var {
        path: Path,
        escape: bool,
    },
    Open {
        kind: SecKind,
        path: Path,
        close_name: String,
    },
    Else,
    Close(String),
    Partial(String),
}

struct RawTag {
    start: usize,
    end: usize,
    kind: TagKind,
}

enum Piece {
    Text(String),
    Tag(TagKind, String), // kind, indentation if standalone (else empty)
}

fn strip_kw<'a>(s: &'a str, kw: &str) -> Option<&'a str> {
    let r = s.strip_prefix(kw)?;
    if r.chars().next()?.is_whitespace() {
        Some(r.trim())
    } else {
        None
    }
}

fn parse_tag(inner: &str, triple: bool) -> Option<TagKind> {
    if triple {
        let n = inner.trim();
        if n.is_empty() {
            return None;
        }
        return Some(TagKind::Var {
            path: parse_path(n),
            escape: false,
        });
    }
    let t = inner.trim();
    if t.is_empty() {
        return None;
    }
    if t == "else" {
        return Some(TagKind::Else);
    }
    let sign = t.chars().next()?;
    let rest = t[sign.len_utf8()..].trim();
    Some(match sign {
        '!' => TagKind::Comment,
        '=' => {
            let toks: Vec<&str> = rest.split_whitespace().collect();
            if toks.len() != 2 || toks.iter().any(|x| x.chars().count() > 3 || x.contains('=')) {
                return None;
            }
            TagKind::Delim(toks[0].to_string(), toks[1].to_string())
        }
        '#' => {
            if rest.is_empty() {
                return None;
            }
            if let Some(p) = strip_kw(rest, "each").filter(|p| !p.is_empty()) {
                TagKind::Open {
                    kind: SecKind::Each,
                    path: parse_path(p),
                    close_name: "each".to_string(),
                }
            } else if let Some(p) = strip_kw(rest, "if").filter(|p| !p.is_empty()) {
                TagKind::Open {
                    kind: SecKind::If,
                    path: parse_path(p),
                    close_name: "if".to_string(),
                }
            } else {
                TagKind::Open {
                    kind: SecKind::Hash,
                    path: parse_path(rest),
                    close_name: rest.to_string(),
                }
            }
        }
        '^' => {
            if rest.is_empty() {
                return None;
            }
            TagKind::Open {
                kind: SecKind::Inv,
                path: parse_path(rest),
                close_name: rest.to_string(),
            }
        }
        '/' => {
            if rest.is_empty() {
                return None;
            }
            TagKind::Close(rest.to_string())
        }
        '>' => {
            if rest.is_empty() {
                return None;
            }
            TagKind::Partial(rest.to_string())
        }
        '&' => {
            if rest.is_empty() {
                return None;
            }
            TagKind::Var {
                path: parse_path(rest),
                escape: false,
            }
        }
        _ => TagKind::Var {
            path: parse_path(t),
            escape: true,
        },
    })
}

/// Finds all tags, tracking delimiter changes in order.
fn scan(src: &str) -> Option<Vec<RawTag>> {
    let mut tags = Vec::new();
    let mut open = String::from("{{");
    let mut close = String::from("}}");
    let mut pos = 0usize;
    while let Some(rel) = src[pos..].find(open.as_str()) {
        let start = pos + rel;
        let after_open = start + open.len();
        let triple = open == "{{" && close == "}}" && src[after_open..].starts_with('{');
        let (cstart, cpat) = if triple {
            (after_open + 1, String::from("}}}"))
        } else if src[after_open..].trim_start().starts_with('=') {
            (after_open, format!("={}", close))
        } else {
            (after_open, close.clone())
        };
        let cidx = cstart + src[cstart..].find(cpat.as_str())?;
        let end = cidx + cpat.len();
        let kind = parse_tag(&src[cstart..cidx], triple)?;
        if let TagKind::Delim(o, c) = &kind {
            open = o.clone();
            close = c.clone();
        }
        tags.push(RawTag { start, end, kind });
        pos = end;
    }
    Some(tags)
}

/// Splits the text into literal pieces and tags, removing the lines of standalone tags.
fn build_pieces(src: &str, tags: Vec<RawTag>) -> Vec<Piece> {
    let bytes = src.as_bytes();
    let n = bytes.len();
    let mut pieces = Vec::new();
    let mut cursor = 0usize;
    for tag in tags {
        let mut ls = tag.start;
        while ls > 0 && (bytes[ls - 1] == b' ' || bytes[ls - 1] == b'\t') {
            ls -= 1;
        }
        let before_ok = ls == 0 || bytes[ls - 1] == b'\n';
        let mut re = tag.end;
        while re < n && (bytes[re] == b' ' || bytes[re] == b'\t') {
            re += 1;
        }
        let (after_ok, nl_end) = if re == n {
            (true, n)
        } else if bytes[re] == b'\n' {
            (true, re + 1)
        } else {
            (false, 0)
        };
        let qualifies = !matches!(tag.kind, TagKind::Var { .. });
        let standalone = qualifies && before_ok && after_ok;
        let seg_end = if standalone { ls } else { tag.start };
        if seg_end > cursor {
            pieces.push(Piece::Text(src[cursor..seg_end].to_string()));
        }
        let indent = if standalone {
            src[ls..tag.start].to_string()
        } else {
            String::new()
        };
        pieces.push(Piece::Tag(tag.kind, indent));
        cursor = if standalone { nl_end } else { tag.end };
    }
    if cursor < n {
        pieces.push(Piece::Text(src[cursor..].to_string()));
    }
    pieces
}

struct OpenFrame {
    kind: SecKind,
    path: Path,
    close_name: String,
    items: Vec<TNode>,
    els: Vec<TNode>,
    has_else: bool,
    in_else: bool,
}

fn cur_items<'a>(root: &'a mut Vec<TNode>, stack: &'a mut Vec<OpenFrame>) -> &'a mut Vec<TNode> {
    match stack.last_mut() {
        Some(top) => {
            if top.in_else {
                &mut top.els
            } else {
                &mut top.items
            }
        }
        None => root,
    }
}

fn build(pieces: Vec<Piece>) -> Option<Vec<TNode>> {
    let mut root: Vec<TNode> = Vec::new();
    let mut stack: Vec<OpenFrame> = Vec::new();
    for piece in pieces {
        match piece {
            Piece::Text(s) => cur_items(&mut root, &mut stack).push(TNode::Text(s)),
            Piece::Tag(kind, indent) => match kind {
                TagKind::Comment | TagKind::Delim(_, _) => {}
                TagKind::Var { path, escape } => {
                    cur_items(&mut root, &mut stack).push(TNode::Var { path, escape })
                }
                TagKind::Open {
                    kind,
                    path,
                    close_name,
                } => stack.push(OpenFrame {
                    kind,
                    path,
                    close_name,
                    items: Vec::new(),
                    els: Vec::new(),
                    has_else: false,
                    in_else: false,
                }),
                TagKind::Else => {
                    let top = stack.last_mut()?;
                    if !matches!(top.kind, SecKind::Each | SecKind::If) || top.in_else {
                        return None;
                    }
                    top.in_else = true;
                    top.has_else = true;
                }
                TagKind::Close(name) => {
                    let top = stack.pop()?;
                    if top.close_name != name {
                        return None;
                    }
                    let els = if top.has_else { Some(top.els) } else { None };
                    let node = TNode::Sec {
                        kind: top.kind,
                        path: top.path,
                        body: top.items,
                        els,
                    };
                    cur_items(&mut root, &mut stack).push(node);
                }
                TagKind::Partial(name) => {
                    cur_items(&mut root, &mut stack).push(TNode::Partial { name, indent })
                }
            },
        }
    }
    if !stack.is_empty() {
        return None;
    }
    Some(root)
}

fn parse_template(src: &str) -> Option<Vec<TNode>> {
    let tags = scan(src)?;
    let pieces = build_pieces(src, tags);
    build(pieces)
}

/// Puts `indent` before every line of `text` that has any characters in it.
fn indent_text(text: &str, indent: &str) -> String {
    if indent.is_empty() {
        return text.to_string();
    }
    let mut s = String::with_capacity(text.len() + indent.len());
    for line in text.split_inclusive('\n') {
        if line.chars().any(|c| c != '\n') {
            s.push_str(indent);
        }
        s.push_str(line);
    }
    s
}

// ======================= rendering =======================

#[derive(Clone, Copy)]
enum Res<'d> {
    Ref(&'d Value),
    Num(usize),
    Bool(bool),
    Str(&'d str),
}

#[derive(Clone, Copy)]
enum Key<'d> {
    Idx(usize),
    Name(&'d str),
}

#[derive(Clone, Copy)]
struct Frame<'d> {
    val: Res<'d>,
    list: Option<(usize, usize)>, // (index, length) for list turns
    key: Option<Key<'d>>,         // for each turns
}

fn follow<'d>(v: &'d Value, rest: &[String]) -> Option<Res<'d>> {
    let mut cur = v;
    for seg in rest {
        cur = match cur {
            Value::Obj(o) => o.get(seg)?,
            Value::List(items) => {
                if !is_index(seg) {
                    return None;
                }
                items.get(seg.parse::<usize>().ok()?)?
            }
            _ => return None,
        };
    }
    Some(Res::Ref(cur))
}

fn lookup<'d>(root: &'d Value, stack: &[Frame<'d>], p: &Path) -> Option<Res<'d>> {
    let l = stack.len();
    if p.up > l {
        return None;
    }
    // level 0 is the whole data, level i >= 1 is stack[i - 1]
    let c = l - p.up;
    let level = |i: usize| -> Res<'d> {
        if i == 0 {
            Res::Ref(root)
        } else {
            stack[i - 1].val
        }
    };
    match &p.target {
        Target::Dot => Some(level(c)),
        Target::Special(name) => match name.as_str() {
            "index" | "first" | "last" => {
                for i in (1..=c).rev() {
                    if let Some((idx, n)) = stack[i - 1].list {
                        return Some(match name.as_str() {
                            "index" => Res::Num(idx),
                            "first" => Res::Bool(idx == 0),
                            _ => Res::Bool(idx + 1 == n),
                        });
                    }
                }
                None
            }
            "key" => {
                for i in (1..=c).rev() {
                    if let Some(k) = stack[i - 1].key {
                        return Some(match k {
                            Key::Idx(x) => Res::Num(x),
                            Key::Name(s) => Res::Str(s),
                        });
                    }
                }
                None
            }
            _ => None,
        },
        Target::Names(names) => {
            for i in (0..=c).rev() {
                if let Res::Ref(Value::Obj(o)) = level(i) {
                    if let Some(child) = o.get(&names[0]) {
                        return follow(child, &names[1..]);
                    }
                }
            }
            None
        }
    }
}

fn res_empty(r: Res) -> bool {
    match r {
        Res::Ref(v) => value_empty(v),
        Res::Num(n) => n == 0,
        Res::Bool(b) => !b,
        Res::Str(s) => s.is_empty(),
    }
}

fn print_res(r: Res, out: &mut String) {
    match r {
        Res::Ref(v) => print_value(v, out),
        Res::Num(n) => out.push_str(&n.to_string()),
        Res::Bool(b) => out.push_str(if b { "true" } else { "false" }),
        Res::Str(s) => out.push_str(s),
    }
}

fn escape_into(s: &str, out: &mut String) {
    for c in s.chars() {
        match c {
            '&' => out.push_str("&amp;"),
            '<' => out.push_str("&lt;"),
            '>' => out.push_str("&gt;"),
            '"' => out.push_str("&quot;"),
            '\'' => out.push_str("&#39;"),
            c => out.push(c),
        }
    }
}

struct Renderer<'d> {
    root: &'d Value,
    parts: &'d HashMap<String, String>,
    cache: HashMap<(String, String), Rc<Vec<TNode>>>,
}

impl<'d> Renderer<'d> {
    fn render(
        &mut self,
        nodes: &[TNode],
        stack: &mut Vec<Frame<'d>>,
        out: &mut String,
        depth: usize,
    ) -> Option<()> {
        for node in nodes {
            match node {
                TNode::Text(s) => out.push_str(s),
                TNode::Var { path, escape } => {
                    if let Some(r) = lookup(self.root, stack.as_slice(), path) {
                        let mut s = String::new();
                        print_res(r, &mut s);
                        if *escape {
                            escape_into(&s, out);
                        } else {
                            out.push_str(&s);
                        }
                    }
                }
                TNode::Sec {
                    kind,
                    path,
                    body,
                    els,
                } => self.section(*kind, path, body, els.as_deref(), stack, out, depth)?,
                TNode::Partial { name, indent } => self.partial(name, indent, stack, out, depth)?,
            }
        }
        Some(())
    }

    #[allow(clippy::too_many_arguments)]
    fn section(
        &mut self,
        kind: SecKind,
        path: &Path,
        body: &[TNode],
        els: Option<&[TNode]>,
        stack: &mut Vec<Frame<'d>>,
        out: &mut String,
        depth: usize,
    ) -> Option<()> {
        let r = lookup(self.root, stack.as_slice(), path);
        match kind {
            SecKind::Hash => {
                let r = match r {
                    Some(r) if !res_empty(r) => r,
                    _ => return Some(()),
                };
                if let Res::Ref(Value::List(items)) = r {
                    let n = items.len();
                    for (i, it) in items.iter().enumerate() {
                        stack.push(Frame {
                            val: Res::Ref(it),
                            list: Some((i, n)),
                            key: None,
                        });
                        self.render(body, stack, out, depth)?;
                        stack.pop();
                    }
                } else {
                    stack.push(Frame {
                        val: r,
                        list: None,
                        key: None,
                    });
                    self.render(body, stack, out, depth)?;
                    stack.pop();
                }
            }
            SecKind::Inv => {
                if r.map_or(true, res_empty) {
                    self.render(body, stack, out, depth)?;
                }
            }
            SecKind::Each => {
                let mut ran = false;
                match r {
                    Some(Res::Ref(Value::List(items))) if !items.is_empty() => {
                        ran = true;
                        let n = items.len();
                        for (i, it) in items.iter().enumerate() {
                            stack.push(Frame {
                                val: Res::Ref(it),
                                list: Some((i, n)),
                                key: Some(Key::Idx(i)),
                            });
                            self.render(body, stack, out, depth)?;
                            stack.pop();
                        }
                    }
                    Some(Res::Ref(Value::Obj(o))) if o.len() > 0 => {
                        ran = true;
                        for (k, v) in o.iter() {
                            stack.push(Frame {
                                val: Res::Ref(v),
                                list: None,
                                key: Some(Key::Name(k.as_str())),
                            });
                            self.render(body, stack, out, depth)?;
                            stack.pop();
                        }
                    }
                    _ => {}
                }
                if !ran {
                    if let Some(e) = els {
                        self.render(e, stack, out, depth)?;
                    }
                }
            }
            SecKind::If => {
                let truthy = matches!(r, Some(x) if !res_empty(x));
                if truthy {
                    self.render(body, stack, out, depth)?;
                } else if let Some(e) = els {
                    self.render(e, stack, out, depth)?;
                }
            }
        }
        Some(())
    }

    fn partial(
        &mut self,
        name: &str,
        indent: &str,
        stack: &mut Vec<Frame<'d>>,
        out: &mut String,
        depth: usize,
    ) -> Option<()> {
        let parts = self.parts;
        let text = match parts.get(name) {
            Some(t) => t,
            None => return Some(()),
        };
        if depth + 1 > 200 {
            return None;
        }
        let key = (name.to_string(), indent.to_string());
        let cached = self.cache.get(&key).cloned();
        let nodes = match cached {
            Some(n) => n,
            None => {
                let parsed = Rc::new(parse_template(&indent_text(text, indent))?);
                self.cache.insert(key, parsed.clone());
                parsed
            }
        };
        self.render(&nodes, stack, out, depth + 1)
    }
}

// ======================= driver =======================

fn run() {
    let mut raw = Vec::new();
    let _ = io::stdin().read_to_end(&mut raw);
    let input = String::from_utf8_lossy(&raw);

    let mut data = Value::Obj(Obj::default());
    let mut main_text = String::new();
    let mut parts: HashMap<String, String> = HashMap::new();

    enum Mode {
        Skip,
        Data,
        Main,
        Part(String),
    }
    let mut mode = Mode::Skip;
    for line in input.lines() {
        if let Some(rest) = line.strip_prefix("=== ") {
            let rest = rest.trim();
            mode = if rest == "data" {
                Mode::Data
            } else if rest == "main" {
                main_text.clear();
                Mode::Main
            } else if let Some(name) = rest.strip_prefix("part ") {
                let name = name.trim().to_string();
                parts.insert(name.clone(), String::new());
                Mode::Part(name)
            } else {
                Mode::Skip
            };
            continue;
        }
        match &mode {
            Mode::Skip => {}
            Mode::Data => parse_data_line(line, &mut data),
            Mode::Main => {
                main_text.push_str(line);
                main_text.push('\n');
            }
            Mode::Part(name) => {
                if let Some(text) = parts.get_mut(name) {
                    text.push_str(line);
                    text.push('\n');
                }
            }
        }
    }

    let output = match parse_template(&main_text) {
        None => None,
        Some(nodes) => {
            let mut r = Renderer {
                root: &data,
                parts: &parts,
                cache: HashMap::new(),
            };
            let mut stack: Vec<Frame> = Vec::new();
            let mut out = String::new();
            r.render(&nodes, &mut stack, &mut out, 0).map(|()| out)
        }
    };

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    let bytes: &[u8] = match &output {
        Some(s) => s.as_bytes(),
        None => b"ERROR\n",
    };
    let _ = lock.write_all(bytes);
    let _ = lock.flush();
}

fn main() {
    // Deep partial recursion (up to 200) and nested data need more stack than the default.
    let h = std::thread::Builder::new()
        .stack_size(256 << 20)
        .spawn(run)
        .expect("spawn");
    h.join().expect("join");
}
