use std::collections::VecDeque;
use std::io::{self, Read, Write};

const SHY: char = '\u{00AD}';

#[derive(Clone, Copy)]
enum Align {
    Left,
    Right,
    Center,
    Justify,
}

/// Display width of one character (0, 1 or 2 columns).
fn cwidth(c: char) -> usize {
    match c as u32 {
        0x0300..=0x036F
        | 0x200B
        | 0x200D
        | 0xFE00..=0xFE0F
        | 0x00AD => 0,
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

fn swidth(s: &[char]) -> usize {
    s.iter().map(|&c| cwidth(c)).sum()
}

/// The characters of `s` without soft hyphens, as a String.
fn strip(s: &[char]) -> String {
    s.iter().filter(|&&c| c != SHY).collect()
}

/// One laid-out line of a paragraph.
struct Line {
    words: Vec<String>,
    width: usize,
    indent: usize,
    last: bool,
    idx: usize,
}

/// Fill the words of one paragraph into lines.
fn layout(words: Vec<Vec<char>>, w: usize, a: usize, b: usize) -> Vec<Line> {
    let mut lines: Vec<Line> = Vec::new();
    let mut q: VecDeque<Vec<char>> = words.into_iter().collect();
    let mut cur: Vec<String> = Vec::new();
    let mut cur_w: usize = 0;

    while let Some(word) = q.pop_front() {
        let idx = lines.len();
        let indent = if idx == 0 { a } else { b };
        let room = w.saturating_sub(indent);
        let ww = swidth(&word);
        let needed = if cur.is_empty() { ww } else { cur_w + 1 + ww };

        if needed <= room {
            cur.push(strip(&word));
            cur_w = needed;
            continue;
        }

        // Rule 1: split at the last usable soft hyphen.
        let before = if cur.is_empty() { 0 } else { cur_w + 1 };
        let mut best: Option<(usize, usize)> = None; // (index of soft hyphen, width of part before)
        let mut pw_run = 0usize;
        for k in 0..word.len() {
            if word[k] == SHY {
                let sw = ww - pw_run;
                if pw_run > 0 && sw > 0 && before + pw_run + 1 <= room {
                    best = Some((k, pw_run));
                }
            }
            pw_run += cwidth(word[k]);
        }
        if let Some((k, pw)) = best {
            let mut piece = strip(&word[..k]);
            piece.push('-');
            cur.push(piece);
            let line_w = before + pw + 1;
            lines.push(Line {
                words: std::mem::take(&mut cur),
                width: line_w,
                indent,
                last: false,
                idx,
            });
            cur_w = 0;
            q.push_front(word[k + 1..].to_vec());
            continue;
        }

        // Rule 2: end the current line and retry the word on the next one.
        if !cur.is_empty() {
            lines.push(Line {
                words: std::mem::take(&mut cur),
                width: cur_w,
                indent,
                last: false,
                idx,
            });
            cur_w = 0;
            q.push_front(word);
            continue;
        }

        // Rule 3: the word is alone on the line and too wide; cut it.
        let mut i = 0usize;
        let mut cum = 0usize;
        while i < word.len() {
            let c = cwidth(word[i]);
            if cum + c <= room {
                cum += c;
                i += 1;
            } else {
                break;
            }
        }
        if i == 0 {
            cum = cwidth(word[0]);
            i = 1;
        }
        while i < word.len() && cwidth(word[i]) == 0 {
            i += 1;
        }
        lines.push(Line {
            words: vec![strip(&word[..i])],
            width: cum,
            indent,
            last: false,
            idx,
        });
        if i < word.len() {
            q.push_front(word[i..].to_vec());
        }
    }

    if !cur.is_empty() {
        let idx = lines.len();
        let indent = if idx == 0 { a } else { b };
        lines.push(Line {
            words: cur,
            width: cur_w,
            indent,
            last: false,
            idx,
        });
    }
    if let Some(l) = lines.last_mut() {
        l.last = true;
    }
    lines
}

/// Print laid-out lines with alignment and justification.
fn render(lines: &[Line], align: Align, w: usize, out: &mut String) {
    for l in lines {
        let room = w.saturating_sub(l.indent);
        let free = room.saturating_sub(l.width);
        let n = l.words.len();
        let mut gaps: Vec<usize> = vec![1; n.saturating_sub(1)];
        let mut lead: usize = 0;
        match align {
            Align::Left => {}
            Align::Right => lead = free,
            Align::Center => lead = free / 2,
            Align::Justify => {
                if !l.last && n >= 2 && free > 0 {
                    let g = n - 1;
                    let base = free / g;
                    let extra = free % g;
                    for x in gaps.iter_mut() {
                        *x += base;
                    }
                    if l.idx % 2 == 0 {
                        for x in 0..extra {
                            gaps[x] += 1;
                        }
                    } else {
                        for x in (g - extra)..g {
                            gaps[x] += 1;
                        }
                    }
                }
            }
        }
        for _ in 0..l.indent {
            out.push(' ');
        }
        for _ in 0..lead {
            out.push(' ');
        }
        for (j, word) in l.words.iter().enumerate() {
            out.push_str(word);
            if j + 1 < n {
                for _ in 0..gaps[j] {
                    out.push(' ');
                }
            }
        }
        out.push('\n');
    }
}

/// Print one line of a `.pre` block: expand tabs, then cut to the width.
fn pre_line(s: &str, w: usize, out: &mut String) {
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
            col += cwidth(c);
        }
    }
    let mut total = 0usize;
    let mut i = 0usize;
    while i < chars.len() {
        let c = cwidth(chars[i]);
        if total + c <= w {
            total += c;
            i += 1;
        } else {
            break;
        }
    }
    for &c in &chars[..i] {
        out.push(c);
    }
    out.push('\n');
}

/// Lay out and print the pending paragraph, then clear it.
fn flush(para: &mut Vec<Vec<char>>, w: usize, a: usize, b: usize, align: Align, out: &mut String) {
    if para.is_empty() {
        return;
    }
    let words = std::mem::take(para);
    let lines = layout(words, w, a, b);
    render(&lines, align, w, out);
}

fn main() {
    let mut buf: Vec<u8> = Vec::new();
    let _ = io::stdin().read_to_end(&mut buf);
    let text = String::from_utf8_lossy(&buf);
    let mut input: Vec<&str> = text.split('\n').collect();
    if input.last() == Some(&"") {
        input.pop();
    }

    let mut out = String::new();
    let mut width: usize = 40;
    let mut ia: usize = 0;
    let mut ib: usize = 0;
    let mut align = Align::Left;
    let mut para: Vec<Vec<char>> = Vec::new();
    let mut prev_blank = false;
    let mut in_pre = false;

    for line in input {
        if in_pre {
            if line == ".end" {
                in_pre = false;
            } else {
                pre_line(line, width, &mut out);
            }
            prev_blank = false;
            continue;
        }

        if line.starts_with('.') {
            flush(&mut para, width, ia, ib, align, &mut out);
            prev_blank = false;
            let mut parts = line.split_whitespace();
            let cmd = parts.next().unwrap_or("");
            let args: Vec<&str> = parts.collect();
            let mut ok = true;
            match cmd {
                ".pre" => in_pre = true,
                ".break" => {}
                ".width" => {
                    let n = if args.len() == 1 {
                        args[0].parse::<usize>().ok()
                    } else {
                        None
                    };
                    match n {
                        Some(v) => width = v,
                        None => ok = false,
                    }
                }
                ".indent" => {
                    if args.len() == 2 {
                        match (args[0].parse::<usize>(), args[1].parse::<usize>()) {
                            (Ok(x), Ok(y)) => {
                                ia = x;
                                ib = y;
                            }
                            _ => ok = false,
                        }
                    } else {
                        ok = false;
                    }
                }
                ".align" => {
                    let v = if args.len() == 1 {
                        match args[0] {
                            "left" => Some(Align::Left),
                            "right" => Some(Align::Right),
                            "center" => Some(Align::Center),
                            "justify" => Some(Align::Justify),
                            _ => None,
                        }
                    } else {
                        None
                    };
                    match v {
                        Some(x) => align = x,
                        None => ok = false,
                    }
                }
                _ => ok = false,
            }
            if !ok {
                out.push_str("? ");
                out.push_str(line);
                out.push('\n');
            }
            continue;
        }

        if line.chars().all(|c| c == ' ' || c == '\t') {
            flush(&mut para, width, ia, ib, align, &mut out);
            if !prev_blank {
                out.push('\n');
            }
            prev_blank = true;
            continue;
        }

        prev_blank = false;
        for tok in line.split(|c: char| c == ' ' || c == '\t') {
            if !tok.is_empty() {
                para.push(tok.chars().collect());
            }
        }
    }

    flush(&mut para, width, ia, ib, align, &mut out);

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    let _ = lock.write_all(out.as_bytes());
    let _ = lock.flush();
}
