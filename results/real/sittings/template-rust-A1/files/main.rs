// Template filler: reads sections (=== data / === part NAME / === main) from
// stdin and writes the rendered main template to stdout.
// Standard library only.

use std::collections::HashMap;
use std::io::{Read, Write};
use std::rc::Rc;

const MAX_PARTIAL_DEPTH: usize = 200;

// ============================================================ data

enum Node {
    Str(String),
    Num(String), // kept exactly as written
    Bool(bool),
    List(Vec<Node>),
    Obj(ObjMap),
}

// Object members in order of first appearance, with a key index.
struct ObjMap {
    entries: Vec<(String, Node)>,
    index: HashMap<String, usize>,
}

impl ObjMap {
    fn new() -> ObjMap {
        ObjMap {
            entries: Vec::new(),
            index: HashMap::new(),
        }
    }

    fn get(&self, key: &str) -> Option<&Node> {
        self.index.get(key).map(|&p| &self.entries[p].1)
    }

    fn entry_or(&mut self, key: &str, make: impl FnOnce() -> Node) -> &mut Node {
        let pos = match self.index.get(key).copied() {
            Some(p) => p,
            None => {
                let p = self.entries.len();
                self.entries.push((key.to_string(), make()));
                self.index.insert(key.to_string(), p);
                p
            }
        };
        &mut self.entries[pos].1
    }
}

fn is_index(s: &str) -> bool {
    !s.is_empty() && s.bytes().all(|b| b.is_ascii_digit())
}

fn parse_index(s: &str) -> Option<usize> {
    if is_index(s) { s.parse().ok() } else { None }
}

fn new_container(list: bool) -> Node {
    if list {
        Node::List(Vec::new())
    } else {
        Node::Obj(ObjMap::new())
    }
}

// A container on the path becomes a list when the next name is a whole number.
fn set_path(root: &mut Node, path: &[&str], val: Node) {
    let n = path.len();
    let mut cur: &mut Node = root;
    for i in 0..n {
        let name = path[i];
        let next_is_list = i + 1 < n && is_index(path[i + 1]);
        let next: &mut Node = match cur {
            Node::List(items) => {
                let Some(idx) = parse_index(name) else {
                    return;
                };
                if idx > items.len() {
                    return;
                }
                if idx == items.len() {
                    items.push(new_container(next_is_list));
                }
                &mut items[idx]
            }
            Node::Obj(map) => map.entry_or(name, || new_container(next_is_list)),
            _ => return,
        };
        cur = next;
    }
    // Assigning [] or {} to an existing container of the same kind keeps it.
    let same_kind = matches!(
        (&*cur, &val),
        (Node::List(_), Node::List(_)) | (Node::Obj(_), Node::Obj(_))
    );
    if !same_kind {
        *cur = val;
    }
}

fn parse_value(s: &str) -> Node {
    if let Some(body) = s.strip_prefix('"') {
        let mut out = String::new();
        let mut it = body.chars();
        while let Some(c) = it.next() {
            match c {
                '"' => break,
                '\\' => match it.next() {
                    Some('"') => out.push('"'),
                    Some('\\') => out.push('\\'),
                    Some('n') => out.push('\n'),
                    Some(other) => {
                        out.push('\\');
                        out.push(other);
                    }
                    None => out.push('\\'),
                },
                _ => out.push(c),
            }
        }
        return Node::Str(out);
    }
    match s {
        "[]" => Node::List(Vec::new()),
        "{}" => Node::Obj(ObjMap::new()),
        "true" => Node::Bool(true),
        "false" => Node::Bool(false),
        _ => Node::Num(s.to_string()),
    }
}

fn apply_data_line(root: &mut Node, line: &str) {
    let Some(p) = line.find(" = ") else {
        return;
    };
    let path_text = line[..p].trim();
    let value = parse_value(line[p + 3..].trim());
    let path: Vec<&str> = path_text.split('.').collect();
    set_path(root, &path, value);
}

// ============================================================ template parsing

#[derive(Clone, Copy)]
enum SecKind {
    Sec,
    Inv,
    Each,
    If,
}

enum RefKind {
    Dot,
    Special(String),
    Path(Vec<String>),
}

struct Ref {
    ups: usize,
    kind: RefKind,
}

enum TNode {
    Text(String),
    Var {
        r: Ref,
        esc: bool,
    },
    Sec {
        kind: SecKind,
        r: Ref,
        body: Vec<TNode>,
        els: Option<Vec<TNode>>,
    },
    Partial {
        name: String,
        indent: String,
    },
}

enum Tag {
    Var(Ref, bool),
    Open(SecKind, String, Ref),
    Close(String),
    Else,
    Comment,
    Partial(String),
    Delim(String, String),
}

struct OpenFrame {
    key: String, // name the closing tag must have
    kind: Option<SecKind>,
    r: Ref,
    body: Vec<TNode>,
    els: Option<Vec<TNode>>,
}

fn dummy_ref() -> Ref {
    Ref {
        ups: 0,
        kind: RefKind::Dot,
    }
}

fn parse_ref(s: &str) -> Ref {
    let mut t = s;
    let mut ups = 0;
    while let Some(rest) = t.strip_prefix("../") {
        ups += 1;
        t = rest;
    }
    let kind = if t == "." {
        RefKind::Dot
    } else if let Some(name) = t.strip_prefix('@') {
        RefKind::Special(name.to_string())
    } else {
        RefKind::Path(t.split('.').map(|p| p.to_string()).collect())
    };
    Ref { ups, kind }
}

fn split_word(s: &str) -> (&str, &str) {
    match s.find(|c: char| c.is_whitespace()) {
        Some(i) => (&s[..i], s[i..].trim()),
        None => (s, ""),
    }
}

// `inner` is the trimmed content between the delimiters.
fn classify(inner: &str, triple: bool) -> Result<Tag, ()> {
    if triple {
        if inner.is_empty() {
            return Err(());
        }
        return Ok(Tag::Var(parse_ref(inner), false));
    }
    let first = inner.chars().next().ok_or(())?;
    match first {
        '#' | '^' => {
            let rest = inner[1..].trim();
            if rest.is_empty() {
                return Err(());
            }
            if first == '^' {
                return Ok(Tag::Open(SecKind::Inv, rest.to_string(), parse_ref(rest)));
            }
            let (word, tail) = split_word(rest);
            if (word == "each" || word == "if") && !tail.is_empty() {
                let kind = if word == "each" {
                    SecKind::Each
                } else {
                    SecKind::If
                };
                return Ok(Tag::Open(kind, word.to_string(), parse_ref(tail)));
            }
            Ok(Tag::Open(SecKind::Sec, rest.to_string(), parse_ref(rest)))
        }
        '/' => {
            let key = inner[1..].trim();
            if key.is_empty() {
                return Err(());
            }
            Ok(Tag::Close(key.to_string()))
        }
        '!' => Ok(Tag::Comment),
        '>' => {
            let name = inner[1..].trim();
            if name.is_empty() {
                return Err(());
            }
            Ok(Tag::Partial(name.to_string()))
        }
        '=' => {
            if inner.len() < 2 || !inner.ends_with('=') {
                return Err(());
            }
            let body = inner[1..inner.len() - 1].trim();
            let parts: Vec<&str> = body.split_whitespace().collect();
            if parts.len() != 2 {
                return Err(());
            }
            if parts
                .iter()
                .any(|p| p.chars().count() > 3 || p.contains('='))
            {
                return Err(());
            }
            Ok(Tag::Delim(parts[0].to_string(), parts[1].to_string()))
        }
        '&' => {
            let name = inner[1..].trim();
            if name.is_empty() {
                return Err(());
            }
            Ok(Tag::Var(parse_ref(name), false))
        }
        _ => {
            if inner == "else" {
                Ok(Tag::Else)
            } else {
                Ok(Tag::Var(parse_ref(inner), true))
            }
        }
    }
}

fn target(frame: &mut OpenFrame) -> &mut Vec<TNode> {
    if frame.els.is_some() {
        frame.els.as_mut().unwrap()
    } else {
        &mut frame.body
    }
}

fn push_node(stack: &mut [OpenFrame], node: TNode) {
    let top = stack.last_mut().expect("stack is never empty");
    target(top).push(node);
}

fn flush(buf: &mut String, stack: &mut [OpenFrame]) {
    if !buf.is_empty() {
        let text = std::mem::take(buf);
        push_node(stack, TNode::Text(text));
    }
}

fn parse_template(text: &str) -> Result<Vec<TNode>, ()> {
    let mut stack = vec![OpenFrame {
        key: String::new(),
        kind: None,
        r: dummy_ref(),
        body: Vec::new(),
        els: None,
    }];
    let mut open = String::from("{{");
    let mut close = String::from("}}");
    let mut buf = String::new(); // literal text not yet stored as a node
    let mut pos = 0usize;

    loop {
        let rest = &text[pos..];
        let off = match rest.find(open.as_str()) {
            Some(off) => off,
            None => {
                buf.push_str(rest);
                break;
            }
        };
        let tag_start = pos + off;
        buf.push_str(&text[pos..tag_start]);
        let after = tag_start + open.len();
        let triple = open == "{{" && close == "}}" && text[after..].starts_with('{');
        let (inner_start, inner_end, tag_end) = if triple {
            let s = after + 1;
            let idx = text[s..].find("}}}").ok_or(())?;
            (s, s + idx, s + idx + 3)
        } else {
            let idx = text[after..].find(close.as_str()).ok_or(())?;
            (after, after + idx, after + idx + close.len())
        };
        let inner = text[inner_start..inner_end].trim();
        let tag = classify(inner, triple)?;

        // Standalone check: only whitespace around the tag on its line(s).
        let eligible = !matches!(tag, Tag::Var(..));
        let line_start = text[..tag_start].rfind('\n').map_or(0, |i| i + 1);
        let before_ok = text[line_start..tag_start]
            .bytes()
            .all(|b| b == b' ' || b == b'\t');
        let newline_at = text[tag_end..].find('\n').map(|j| tag_end + j);
        let after_end = newline_at.unwrap_or(text.len());
        let after_ok = text[tag_end..after_end]
            .bytes()
            .all(|b| b == b' ' || b == b'\t');
        let standalone = eligible && before_ok && after_ok;

        let indent = if standalone {
            let ind = text[line_start..tag_start].to_string();
            // The indentation is the tail of buf (buf holds text[pos..tag_start]).
            buf.truncate(buf.len() - ind.len());
            pos = newline_at.map_or(text.len(), |nl| nl + 1);
            ind
        } else {
            pos = tag_end;
            String::new()
        };

        match tag {
            Tag::Var(r, esc) => {
                flush(&mut buf, &mut stack);
                push_node(&mut stack, TNode::Var { r, esc });
            }
            Tag::Comment => {}
            Tag::Delim(new_open, new_close) => {
                open = new_open;
                close = new_close;
            }
            Tag::Partial(name) => {
                flush(&mut buf, &mut stack);
                push_node(&mut stack, TNode::Partial { name, indent });
            }
            Tag::Else => {
                let allowed = stack.len() >= 2 && {
                    let top = &stack[stack.len() - 1];
                    matches!(top.kind, Some(SecKind::Each) | Some(SecKind::If))
                        && top.els.is_none()
                };
                if !allowed {
                    return Err(());
                }
                flush(&mut buf, &mut stack);
                let last = stack.len() - 1;
                stack[last].els = Some(Vec::new());
            }
            Tag::Open(kind, key, r) => {
                flush(&mut buf, &mut stack);
                stack.push(OpenFrame {
                    key,
                    kind: Some(kind),
                    r,
                    body: Vec::new(),
                    els: None,
                });
            }
            Tag::Close(key) => {
                if stack.len() < 2 || stack[stack.len() - 1].key != key {
                    return Err(());
                }
                flush(&mut buf, &mut stack);
                let frame = stack.pop().expect("checked above");
                let node = TNode::Sec {
                    kind: frame.kind.unwrap_or(SecKind::Sec),
                    r: frame.r,
                    body: frame.body,
                    els: frame.els,
                };
                push_node(&mut stack, node);
            }
        }
    }

    if stack.len() != 1 {
        return Err(()); // a section was not closed
    }
    flush(&mut buf, &mut stack);
    Ok(stack.pop().expect("root frame").body)
}

// Puts `indent` before every line of `raw` that has characters in it.
fn apply_indent(raw: &str, indent: &str) -> String {
    if indent.is_empty() {
        return raw.to_string();
    }
    let mut out = String::with_capacity(raw.len() + indent.len());
    for piece in raw.split_inclusive('\n') {
        let body = piece.strip_suffix('\n').unwrap_or(piece);
        if !body.is_empty() {
            out.push_str(indent);
        }
        out.push_str(piece);
    }
    out
}

// ============================================================ rendering

type Res = Result<(), ()>;

// A value during rendering: a node of the data, or a computed value.
#[derive(Clone, Copy)]
enum V<'d> {
    Node(&'d Node),
    Index(usize),
    Bool(bool),
    Text(&'d str),
}

// A context. `list` is set for list turns (index, length); `key` for each turns.
#[derive(Clone, Copy)]
struct Frame<'d> {
    val: V<'d>,
    list: Option<(usize, usize)>,
    key: Option<V<'d>>,
}

struct Renderer<'d> {
    stack: Vec<Frame<'d>>, // stack[0] is the whole data
    partials: HashMap<String, String>,
    cache: HashMap<(String, String), Rc<Vec<TNode>>>,
    depth: usize,
    out: String,
}

fn follow<'d>(start: &'d Node, rest: &[String]) -> Option<V<'d>> {
    let mut node: &'d Node = start;
    for name in rest {
        node = match node {
            Node::Obj(map) => map.get(name)?,
            Node::List(items) => items.get(parse_index(name)?)?,
            _ => return None,
        };
    }
    Some(V::Node(node))
}

fn is_zero(s: &str) -> bool {
    let digits = s
        .strip_prefix('-')
        .or_else(|| s.strip_prefix('+'))
        .unwrap_or(s);
    !digits.is_empty() && digits.bytes().all(|b| b == b'0')
}

fn node_empty(n: &Node) -> bool {
    match n {
        Node::Str(s) => s.is_empty(),
        Node::Num(s) => is_zero(s),
        Node::Bool(b) => !*b,
        Node::List(items) => items.is_empty(),
        Node::Obj(_) => false,
    }
}

// Missing values are None.
fn is_empty(v: Option<V<'_>>) -> bool {
    match v {
        None => true,
        Some(V::Node(n)) => node_empty(n),
        Some(V::Index(i)) => i == 0,
        Some(V::Bool(b)) => !b,
        Some(V::Text(s)) => s.is_empty(),
    }
}

fn push_text(s: &str, esc: bool, out: &mut String) {
    if !esc {
        out.push_str(s);
        return;
    }
    for c in s.chars() {
        match c {
            '&' => out.push_str("&amp;"),
            '<' => out.push_str("&lt;"),
            '>' => out.push_str("&gt;"),
            '"' => out.push_str("&quot;"),
            '\'' => out.push_str("&#39;"),
            _ => out.push(c),
        }
    }
}

fn emit_node(n: &Node, esc: bool, out: &mut String) {
    match n {
        Node::Str(s) | Node::Num(s) => push_text(s, esc, out),
        Node::Bool(b) => out.push_str(if *b { "true" } else { "false" }),
        Node::List(items) => {
            for (i, item) in items.iter().enumerate() {
                if i > 0 {
                    out.push(',');
                }
                emit_node(item, esc, out);
            }
        }
        Node::Obj(_) => out.push_str("[object]"),
    }
}

fn emit(v: V<'_>, esc: bool, out: &mut String) {
    match v {
        V::Node(n) => emit_node(n, esc, out),
        V::Index(i) => out.push_str(&i.to_string()),
        V::Bool(b) => out.push_str(if b { "true" } else { "false" }),
        V::Text(s) => push_text(s, esc, out),
    }
}

impl<'d> Renderer<'d> {
    // Finds a value. Missing gives None.
    fn lookup(&self, r: &Ref) -> Option<V<'d>> {
        let top = self.stack.len() - 1;
        if r.ups > top {
            return None;
        }
        let start = top - r.ups;
        match &r.kind {
            RefKind::Dot => Some(self.stack[start].val),
            RefKind::Special(name) => match name.as_str() {
                "index" | "first" | "last" => {
                    for j in (0..=start).rev() {
                        if let Some((i, len)) = self.stack[j].list {
                            return Some(match name.as_str() {
                                "index" => V::Index(i),
                                "first" => V::Bool(i == 0),
                                _ => V::Bool(i + 1 == len),
                            });
                        }
                    }
                    None
                }
                "key" => {
                    for j in (0..=start).rev() {
                        if let Some(k) = self.stack[j].key {
                            return Some(k);
                        }
                    }
                    None
                }
                _ => None,
            },
            RefKind::Path(names) => {
                for j in (0..=start).rev() {
                    let v: V<'d> = self.stack[j].val;
                    if let V::Node(Node::Obj(o)) = v {
                        if let Some(found) = o.get(&names[0]) {
                            return follow(found, &names[1..]);
                        }
                    }
                }
                None
            }
        }
    }

    fn render(&mut self, nodes: &[TNode]) -> Res {
        for node in nodes {
            match node {
                TNode::Text(t) => self.out.push_str(t),
                TNode::Var { r, esc } => {
                    if let Some(v) = self.lookup(r) {
                        emit(v, *esc, &mut self.out);
                    }
                }
                TNode::Sec { kind, r, body, els } => {
                    self.section(*kind, r, body, els.as_deref())?;
                }
                TNode::Partial { name, indent } => {
                    self.partial(name, indent)?;
                }
            }
        }
        Ok(())
    }

    fn run_in(&mut self, frame: Frame<'d>, body: &[TNode]) -> Res {
        self.stack.push(frame);
        let res = self.render(body);
        self.stack.pop();
        res
    }

    fn section(&mut self, kind: SecKind, r: &Ref, body: &[TNode], els: Option<&[TNode]>) -> Res {
        let v = self.lookup(r);
        match kind {
            SecKind::Inv => {
                if is_empty(v) {
                    self.render(body)?;
                }
            }
            SecKind::Sec => match v {
                Some(V::Node(Node::List(items))) => {
                    let len = items.len();
                    for (i, item) in items.iter().enumerate() {
                        let frame = Frame {
                            val: V::Node(item),
                            list: Some((i, len)),
                            key: None,
                        };
                        self.run_in(frame, body)?;
                    }
                }
                Some(x) => {
                    if !is_empty(Some(x)) {
                        let frame = Frame {
                            val: x,
                            list: None,
                            key: None,
                        };
                        self.run_in(frame, body)?;
                    }
                }
                None => {}
            },
            SecKind::If => {
                if !is_empty(v) {
                    self.render(body)?;
                } else if let Some(e) = els {
                    self.render(e)?;
                }
            }
            SecKind::Each => match v {
                Some(V::Node(Node::List(items))) if !items.is_empty() => {
                    let len = items.len();
                    for (i, item) in items.iter().enumerate() {
                        let frame = Frame {
                            val: V::Node(item),
                            list: Some((i, len)),
                            key: Some(V::Index(i)),
                        };
                        self.run_in(frame, body)?;
                    }
                }
                Some(V::Node(Node::Obj(o))) if !o.entries.is_empty() => {
                    for (name, item) in o.entries.iter() {
                        let frame = Frame {
                            val: V::Node(item),
                            list: None,
                            key: Some(V::Text(name.as_str())),
                        };
                        self.run_in(frame, body)?;
                    }
                }
                _ => {
                    if let Some(e) = els {
                        self.render(e)?;
                    }
                }
            },
        }
        Ok(())
    }

    fn partial(&mut self, name: &str, indent: &str) -> Res {
        if self.depth >= MAX_PARTIAL_DEPTH {
            return Err(());
        }
        let nodes = self.load_partial(name, indent)?;
        self.depth += 1;
        let res = self.render(nodes.as_slice());
        self.depth -= 1;
        res
    }

    // Partials are parsed when first used, with the indentation applied.
    fn load_partial(&mut self, name: &str, indent: &str) -> Result<Rc<Vec<TNode>>, ()> {
        let key = (name.to_string(), indent.to_string());
        if let Some(found) = self.cache.get(&key) {
            return Ok(Rc::clone(found));
        }
        // A partial that does not exist is empty.
        let raw = self.partials.get(name).cloned().unwrap_or_default();
        let text = apply_indent(&raw, indent);
        let nodes = Rc::new(parse_template(&text)?);
        self.cache.insert(key, Rc::clone(&nodes));
        Ok(nodes)
    }
}

// ============================================================ input and driver

enum Sect {
    Data,
    Main,
    Part(String),
    Other,
}

fn read_input(input: &str) -> (Node, String, HashMap<String, String>) {
    let mut lines: Vec<&str> = input.split('\n').collect();
    if lines.last() == Some(&"") {
        lines.pop();
    }
    let mut sections: Vec<(Sect, String)> = Vec::new();
    for line in lines {
        if let Some(header) = line.strip_prefix("=== ") {
            let t = header.trim();
            let sect = if t == "data" {
                Sect::Data
            } else if t == "main" {
                Sect::Main
            } else if let Some(name) = t.strip_prefix("part ") {
                Sect::Part(name.trim().to_string())
            } else {
                Sect::Other
            };
            sections.push((sect, String::new()));
        } else if let Some((_, content)) = sections.last_mut() {
            content.push_str(line);
            content.push('\n');
        }
    }

    let mut data = Node::Obj(ObjMap::new());
    let mut main = String::new();
    let mut partials = HashMap::new();
    for (sect, content) in sections {
        match sect {
            Sect::Data => {
                for line in content.lines() {
                    apply_data_line(&mut data, line);
                }
            }
            Sect::Main => main = content,
            Sect::Part(name) => {
                partials.insert(name, content);
            }
            Sect::Other => {}
        }
    }
    (data, main, partials)
}

fn process(input: &str) -> String {
    let (data, main_src, partials) = read_input(input);
    let main_nodes = match parse_template(&main_src) {
        Ok(nodes) => nodes,
        Err(()) => return "ERROR\n".to_string(),
    };
    let mut renderer = Renderer {
        stack: vec![Frame {
            val: V::Node(&data),
            list: None,
            key: None,
        }],
        partials,
        cache: HashMap::new(),
        depth: 0,
        out: String::new(),
    };
    match renderer.render(&main_nodes) {
        Ok(()) => renderer.out,
        Err(()) => "ERROR\n".to_string(),
    }
}

fn main() {
    let mut bytes = Vec::new();
    std::io::stdin()
        .read_to_end(&mut bytes)
        .expect("cannot read stdin");
    let input = String::from_utf8_lossy(&bytes).into_owned();
    // Run on a thread with a large stack in case of deep nesting.
    let worker = std::thread::Builder::new()
        .stack_size(256 * 1024 * 1024)
        .spawn(move || process(&input))
        .expect("cannot start worker thread");
    let output = worker
        .join()
        .unwrap_or_else(|_| "ERROR\n".to_string());
    let stdout = std::io::stdout();
    let mut lock = stdout.lock();
    lock.write_all(output.as_bytes())
        .expect("cannot write stdout");
    lock.flush().expect("cannot flush stdout");
}
