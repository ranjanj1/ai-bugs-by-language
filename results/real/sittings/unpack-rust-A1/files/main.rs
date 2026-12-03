use std::io::{self, Read, Write};

type R<T> = Result<T, &'static str>;

const MAXL: usize = 12;

#[derive(Clone, Copy)]
enum Kind {
    Empty,
    Single,
    Full,
}

struct Huff {
    kind: Kind,
    count: [u32; MAXL + 1],
    first: [u32; MAXL + 1],
    offs: [usize; MAXL + 1],
    syms: Vec<u16>,
}

/// Builds a canonical code from per-symbol lengths (0 = unused).
/// Distance tables may be empty, or hold a single length-1 symbol.
fn build(lens: &[u8], is_dist: bool) -> R<Huff> {
    let mut count = [0u32; MAXL + 1];
    for &l in lens {
        if (l as usize) > MAXL {
            return Err("TABLE");
        }
        if l > 0 {
            count[l as usize] += 1;
        }
    }
    let used: u32 = count.iter().sum();
    let mut kraft: u64 = 0;
    for l in 1..=MAXL {
        kraft += count[l] as u64 * (1u64 << (MAXL - l));
    }
    let kind = if is_dist && used == 0 {
        Kind::Empty
    } else if is_dist && used == 1 && count[1] == 1 {
        Kind::Single
    } else if kraft == (1u64 << MAXL) {
        Kind::Full
    } else {
        return Err("TABLE");
    };

    // first[l] = first code of length l (RFC 1951 style canonical assignment)
    let mut first = [0u32; MAXL + 1];
    let mut code: u32 = 0;
    for l in 1..=MAXL {
        code = (code + count[l - 1]) << 1;
        first[l] = code;
    }

    // symbols sorted by (length, symbol)
    let mut offs = [0usize; MAXL + 1];
    let mut total = 0usize;
    for l in 1..=MAXL {
        offs[l] = total;
        total += count[l] as usize;
    }
    let mut syms = vec![0u16; total];
    let mut fill = offs;
    for (s, &l) in lens.iter().enumerate() {
        if l > 0 {
            let l = l as usize;
            syms[fill[l]] = s as u16;
            fill[l] += 1;
        }
    }

    Ok(Huff {
        kind,
        count,
        first,
        offs,
        syms,
    })
}

struct Bits<'a> {
    data: &'a [u8],
    pos: usize, // in bits
}

impl<'a> Bits<'a> {
    fn bit(&mut self) -> R<u32> {
        if self.pos >= self.data.len() * 8 {
            return Err("END");
        }
        let byte = self.data[self.pos >> 3];
        let v = (byte >> (7 - (self.pos & 7))) & 1;
        self.pos += 1;
        Ok(v as u32)
    }

    fn bits(&mut self, n: u32) -> R<u32> {
        let mut v: u32 = 0;
        for _ in 0..n {
            v = (v << 1) | self.bit()?;
        }
        Ok(v)
    }

    fn align(&mut self) {
        self.pos = (self.pos + 7) & !7;
    }
}

fn decode(h: &Huff, br: &mut Bits<'_>) -> R<u16> {
    match h.kind {
        Kind::Empty => Err("CODE"),
        Kind::Single => {
            if br.bit()? == 0 {
                Ok(h.syms[0])
            } else {
                Err("CODE")
            }
        }
        Kind::Full => {
            let mut code: u32 = 0;
            for l in 1..=MAXL {
                code = (code << 1) | br.bit()?;
                let c = h.count[l];
                let f = h.first[l];
                if code >= f && code - f < c {
                    return Ok(h.syms[h.offs[l] + (code - f) as usize]);
                }
            }
            Err("CODE")
        }
    }
}

fn inflate_block(
    br: &mut Bits<'_>,
    ll: &Huff,
    dd: &Huff,
    version: u32,
    out: &mut Vec<u8>,
    last_dist: &mut Option<usize>,
) -> R<()> {
    loop {
        let s = decode(ll, br)? as usize;
        if s < 256 {
            out.push(s as u8);
            continue;
        }
        if s == 256 {
            return Ok(());
        }
        let len = if s <= 264 {
            s - 254
        } else {
            let q = (s - 265) / 4;
            let r = (s - 265) % 4;
            if q > 15 {
                return Err("CODE");
            }
            let extra = br.bits(q as u32 + 1)? as usize;
            11 + 8 * ((1usize << q) - 1) + r * (1usize << (q + 1)) + extra
        };
        let d = decode(dd, br)? as usize;
        let dist = if d <= 3 {
            if version == 2 && d == 0 {
                last_dist.ok_or("DISTANCE")?
            } else {
                d + 1
            }
        } else {
            let q = (d - 4) / 2;
            let r = (d - 4) % 2;
            let extra = br.bits(q as u32 + 1)? as usize;
            5 + 4 * ((1usize << q) - 1) + r * (1usize << (q + 1)) + extra
        };
        if dist > out.len() {
            return Err("DISTANCE");
        }
        *last_dist = Some(dist);
        let start = out.len() - dist;
        for i in 0..len {
            let b = out[start + i];
            out.push(b);
        }
    }
}

fn run(data: &[u8]) -> R<Vec<u8>> {
    let mut br = Bits { data, pos: 0 };
    if br.bits(16)? != 0x5A4B {
        return Err("MAGIC");
    }
    let version = br.bits(8)?;
    if version != 1 && version != 2 {
        return Err("VERSION");
    }
    let mut out: Vec<u8> = Vec::new();
    let mut last_dist: Option<usize> = None;

    loop {
        let last = br.bits(1)?;
        let typ = br.bits(2)?;
        match typ {
            0 => {
                br.align();
                let n = br.bits(16)?;
                let nl = br.bits(16)?;
                if nl != n ^ 0xFFFF {
                    return Err("LENGTH");
                }
                let start = br.pos / 8;
                let n = n as usize;
                if start + n > data.len() {
                    return Err("END");
                }
                out.extend_from_slice(&data[start..start + n]);
                br.pos += 8 * n;
            }
            1 => {
                let mut lens = vec![8u8; 384];
                for l in lens.iter_mut().take(256) {
                    *l = 9;
                }
                let ll = build(&lens, false)?;
                let dl = vec![5u8; 32];
                let dd = build(&dl, true)?;
                inflate_block(&mut br, &ll, &dd, version, &mut out, &mut last_dist)?;
            }
            2 => {
                let hlit = br.bits(9)? as usize + 257;
                if hlit > 512 {
                    return Err("TABLE");
                }
                let hdist = br.bits(5)? as usize + 1;
                let total = hlit + hdist;
                let mut lens: Vec<u8> = Vec::with_capacity(total);
                while lens.len() < total {
                    let c = br.bits(4)?;
                    match c {
                        0..=12 => lens.push(c as u8),
                        13 => {
                            let k = 3 + br.bits(2)? as usize;
                            let p = *lens.last().ok_or("TABLE")?;
                            if lens.len() + k > total {
                                return Err("TABLE");
                            }
                            for _ in 0..k {
                                lens.push(p);
                            }
                        }
                        14 => {
                            let k = 3 + br.bits(4)? as usize;
                            if lens.len() + k > total {
                                return Err("TABLE");
                            }
                            for _ in 0..k {
                                lens.push(0);
                            }
                        }
                        _ => {
                            let k = 19 + br.bits(7)? as usize;
                            if lens.len() + k > total {
                                return Err("TABLE");
                            }
                            for _ in 0..k {
                                lens.push(0);
                            }
                        }
                    }
                }
                // literal/length part first
                if lens[256] == 0 {
                    return Err("TABLE");
                }
                let ll = build(&lens[..hlit], false)?;
                let dd = build(&lens[hlit..], true)?;
                inflate_block(&mut br, &ll, &dd, version, &mut out, &mut last_dist)?;
            }
            _ => return Err("TYPE"),
        }
        if last == 1 {
            break;
        }
    }

    br.align();
    let sum_field = br.bits(32)?;
    let mut a: u64 = 1;
    let mut b: u64 = 0;
    for &x in &out {
        a = (a + x as u64) % 65521;
        b = (b + a * 3) % 65521;
    }
    let mut sum = ((b << 16) | a) as u32;
    if version == 2 {
        sum = !sum;
    }
    if sum_field != sum {
        return Err("SUM");
    }
    let size_field = br.bits(32)?;
    if size_field as usize != out.len() {
        return Err("SIZE");
    }
    if br.pos < data.len() * 8 {
        return Err("EXTRA");
    }
    Ok(out)
}

/// Whitespace allowed: space, newline (LF), carriage return.
fn parse_hex(input: &[u8]) -> R<Vec<u8>> {
    let mut out = Vec::with_capacity(input.len() / 2);
    let mut pending: Option<u8> = None;
    for &c in input {
        let v = match c {
            b'0'..=b'9' => c - b'0',
            b'a'..=b'f' => c - b'a' + 10,
            b'A'..=b'F' => c - b'A' + 10,
            b' ' | b'\n' | b'\r' => continue,
            _ => return Err("HEX"),
        };
        match pending {
            None => pending = Some(v),
            Some(h) => {
                out.push(h * 16 + v);
                pending = None;
            }
        }
    }
    if pending.is_some() {
        return Err("HEX");
    }
    Ok(out)
}

fn main() {
    let mut input = Vec::new();
    let _ = io::stdin().read_to_end(&mut input);

    let result = parse_hex(&input).and_then(|bytes| run(&bytes));

    let mut s = String::new();
    match result {
        Err(e) => {
            s.push_str("ERROR ");
            s.push_str(e);
            s.push('\n');
        }
        Ok(out) => {
            let mut h: u32 = 2166136261;
            for &b in &out {
                h ^= b as u32;
                h = h.wrapping_mul(16777619);
            }
            s.push_str(&format!("OK {} {:08x}\n", out.len(), h));

            let shown = &out[..out.len().min(200)];
            let mut line = String::new();
            for &b in shown {
                let tok = match b {
                    b'\\' => String::from("\\\\"),
                    b'\n' => String::from("\\n"),
                    32..=126 => (b as char).to_string(),
                    _ => format!("\\x{:02x}", b),
                };
                if line.len() + tok.len() > 64 {
                    s.push_str(&line);
                    s.push('\n');
                    line.clear();
                }
                line.push_str(&tok);
            }
            if !line.is_empty() {
                s.push_str(&line);
                s.push('\n');
            }
        }
    }

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    let _ = lock.write_all(s.as_bytes());
    let _ = lock.flush();
}
