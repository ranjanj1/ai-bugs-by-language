use std::collections::VecDeque;
use std::io::{self, Read, Write};

#[derive(Clone, Copy, PartialEq)]
enum Align {
    Left,
    Right,
    Center,
    Justify,
}

#[derive(Clone, Copy)]
struct State {
    width: usize,
    ia: usize,
    ib: usize,
    align: Align,
}

const SHY: char = '\u{00AD}';

fn cw(c: char) -> usize {
    let u = c as u32;
    match u {
        0x0300..=0x036F | 0x200B | 0x200D | 0xFE00..=0xFE0F | 0x00AD => 0,
        0x1100..=0x115F
        | 0x2E80..=0x303E
        | 0x3041..=0x33FF
        | 0x3400..=0x4DBF
        | 0x4E00..=0x9FFF
        | 0xAC00..=0xD7A3
        | 0xFF00..=0xFF60
        | 0x1F300..=0x1F64F => 2,
        _ => 1,
    }
}

fn wwidth(w: &[char]) -> usize {
    w.iter().map(|&c| cw(c)).sum()
}

fn sw(s: &str) -> usize {
    s.chars().map(cw).sum()
}

/// Text of a word with soft hyphens removed.
fn text_of(w: &[char]) -> String {
    w.iter().filter(|&&c| c != SHY).collect()
}

fn split_words(s: &str) -> Vec<&str> {
    s.split(|c| c == ' ' || c == '\t')
        .filter(|t| !t.is_empty())
        .collect()
}

fn indent_of(st: &State, k: usize) -> usize {
    if k == 0 { st.ia } else { st.ib }
}

fn room_of(st: &State, k: usize) -> usize {
    st.width.saturating_sub(indent_of(st, k)).max(1)
}

/// Lays out one paragraph (given as words) and appends the printed lines to `out`.
fn layout(words: Vec<Vec<char>>, st: &State, out: &mut String) {
    let mut lines: Vec<Vec<String>> = Vec::new();
    let mut cur: Vec<String> = Vec::new();
    let mut cur_w: usize = 0;
    let mut queue: VecDeque<Vec<char>> = words.into();

    while let Some(word) = queue.pop_front() {
        let k = lines.len();
        let room = room_of(st, k);
        let sp = if cur.is_empty() { 0 } else { 1 };
        let ww = wwidth(&word);

        // Word fits on the current line.
        if cur_w + sp + ww <= room {
            cur_w += sp + ww;
            cur.push(text_of(&word));
            continue;
        }

        // Rule 1: split at the last soft hyphen that works.
        let mut split = None;
        for (i, &c) in word.iter().enumerate().rev() {
            if c != SHY {
                continue;
            }
            let pre = &word[..i];
            let post = &word[i + 1..];
            let pw = wwidth(pre);
            if pw > 0 && wwidth(post) > 0 && cur_w + sp + pw + 1 <= room {
                split = Some(i);
                break;
            }
        }
        if let Some(i) = split {
            let mut p = text_of(&word[..i]);
            p.push('-');
            cur.push(p);
            lines.push(std::mem::take(&mut cur));
            cur_w = 0;
            queue.push_front(word[i + 1..].to_vec());
            continue;
        }

        // Rule 2: end the line and retry the word on the next line.
        if !cur.is_empty() {
            lines.push(std::mem::take(&mut cur));
            cur_w = 0;
            queue.push_front(word);
            continue;
        }

        // Rule 3: the word alone is too wide; take as many characters as fit
        // (at least one), plus zero-width characters right after them.
        let mut idx = 0;
        let mut total = 0;
        while idx < word.len() {
            let w = cw(word[idx]);
            if idx == 0 || total + w <= room {
                total += w;
                idx += 1;
            } else {
                break;
            }
        }
        while idx < word.len() && cw(word[idx]) == 0 {
            idx += 1;
        }
        cur.push(text_of(&word[..idx]));
        lines.push(std::mem::take(&mut cur));
        cur_w = 0;
        if idx < word.len() {
            queue.push_front(word[idx..].to_vec());
        }
    }
    if !cur.is_empty() {
        lines.push(cur);
    }

    // Output the lines with indent and alignment.
    let n = lines.len();
    for (k, line) in lines.iter().enumerate() {
        let ind = indent_of(st, k);
        let room = room_of(st, k);
        let m = line.len();
        let tw: usize = line.iter().map(|s| sw(s)).sum::<usize>() + (m - 1);
        let free = room.saturating_sub(tw);

        out.push_str(&" ".repeat(ind));
        let spread = st.align == Align::Justify && k + 1 != n && m >= 2;
        if spread {
            let gaps = m - 1;
            let base = free / gaps;
            let extra = free % gaps;
            for (g, s) in line.iter().enumerate() {
                out.push_str(s);
                if g < gaps {
                    let mut sp = 1 + base;
                    let has_extra = if k % 2 == 0 {
                        g < extra
                    } else {
                        g >= gaps - extra
                    };
                    if has_extra {
                        sp += 1;
                    }
                    out.push_str(&" ".repeat(sp));
                }
            }
        } else {
            let pad = match st.align {
                Align::Right => free,
                Align::Center => free / 2,
                _ => 0,
            };
            out.push_str(&" ".repeat(pad));
            out.push_str(&line.join(" "));
        }
        out.push('\n');
    }
}

fn flush(para: &mut Vec<Vec<char>>, st: &State, out: &mut String) {
    if para.is_empty() {
        return;
    }
    let words = std::mem::take(para);
    layout(words, st, out);
}

/// Prepares a line of a `.pre` block: tabs expanded, then cut to the width.
fn pre_line(s: &str, width: usize) -> String {
    let mut chars: Vec<char> = Vec::new();
    let mut col = 0usize;
    for c in s.chars() {
        if c == '\t' {
            let n = 8 - col % 8;
            for _ in 0..n {
                chars.push(' ');
            }
            col += n;
        } else {
            chars.push(c);
            col += cw(c);
        }
    }

    let mut total = 0usize;
    let mut idx = 0usize;
    while idx < chars.len() {
        let w = cw(chars[idx]);
        if total + w <= width {
            total += w;
            idx += 1;
        } else {
            break;
        }
    }
    while idx < chars.len() && cw(chars[idx]) == 0 {
        idx += 1;
    }
    chars[..idx].iter().collect()
}

fn err(out: &mut String, line: &str) {
    out.push_str("? ");
    out.push_str(line);
    out.push('\n');
}

fn main() {
    let mut input = Vec::new();
    io::stdin().read_to_end(&mut input).expect("failed to read stdin");
    let text = String::from_utf8_lossy(&input).into_owned();

    let mut lines: Vec<&str> = text.split('\n').collect();
    if lines.last().is_some_and(|l| l.is_empty()) {
        lines.pop();
    }

    let mut st = State {
        width: 40,
        ia: 0,
        ib: 0,
        align: Align::Left,
    };
    let mut para: Vec<Vec<char>> = Vec::new();
    let mut out = String::new();
    let mut prev_blank = false;

    let mut i = 0;
    while i < lines.len() {
        let line = lines[i];
        i += 1;

        if line.starts_with('.') {
            flush(&mut para, &st, &mut out);
            prev_blank = false;
            let toks = split_words(line);
            match toks.as_slice() {
                [".width", n] => match n.parse::<usize>() {
                    Ok(v) if (5..=200).contains(&v) => st.width = v,
                    _ => err(&mut out, line),
                },
                [".indent", a, b] => match (a.parse::<usize>(), b.parse::<usize>()) {
                    (Ok(x), Ok(y)) => {
                        st.ia = x;
                        st.ib = y;
                    }
                    _ => err(&mut out, line),
                },
                [".align", v] => match *v {
                    "left" => st.align = Align::Left,
                    "right" => st.align = Align::Right,
                    "center" => st.align = Align::Center,
                    "justify" => st.align = Align::Justify,
                    _ => err(&mut out, line),
                },
                [".pre"] => {
                    while i < lines.len() {
                        let l = lines[i];
                        i += 1;
                        if l == ".end" {
                            break;
                        }
                        out.push_str(&pre_line(l, st.width));
                        out.push('\n');
                    }
                }
                [".break"] => {}
                _ => err(&mut out, line),
            }
        } else if line.chars().all(|c| c == ' ' || c == '\t') {
            flush(&mut para, &st, &mut out);
            if !prev_blank {
                out.push('\n');
            }
            prev_blank = true;
        } else {
            prev_blank = false;
            for w in split_words(line) {
                para.push(w.chars().collect());
            }
        }
    }
    flush(&mut para, &st, &mut out);

    let stdout = io::stdout();
    let mut handle = stdout.lock();
    handle.write_all(out.as_bytes()).expect("failed to write stdout");
    handle.flush().expect("failed to flush stdout");
}
