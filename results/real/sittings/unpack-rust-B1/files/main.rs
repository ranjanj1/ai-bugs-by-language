use std::io::{self, Read, Write};

type Res<T> = Result<T, &'static str>;

const MAXLEN: usize = 12;
const FULL: u64 = 1 << MAXLEN;

// ---------------------------------------------------------------------------
// Bit reader (MSB first within each byte)
// ---------------------------------------------------------------------------

struct Bits<'a> {
    data: &'a [u8],
    pos: usize,
    total: usize,
}

impl<'a> Bits<'a> {
    fn new(data: &'a [u8]) -> Self {
        Bits {
            data,
            pos: 0,
            total: data.len() * 8,
        }
    }

    fn bit(&mut self) -> Res<u32> {
        if self.pos >= self.total {
            return Err("END");
        }
        let byte = self.data[self.pos >> 3];
        let b = (byte >> (7 - (self.pos & 7))) & 1;
        self.pos += 1;
        Ok(b as u32)
    }

    fn bits(&mut self, k: u32) -> Res<u64> {
        if self.pos + (k as usize) > self.total {
            return Err("END");
        }
        let mut v: u64 = 0;
        for _ in 0..k {
            let b = self.bit()?;
            v = (v << 1) | (b as u64);
        }
        Ok(v)
    }

    fn align(&mut self) {
        self.pos = (self.pos + 7) & !7;
    }
}

// ---------------------------------------------------------------------------
// Canonical Huffman codes
// ---------------------------------------------------------------------------

struct Huff {
    count: [usize; MAXLEN + 1],
    symbols: Vec<u16>, // sorted by (length, symbol)
}

fn kraft(lengths: &[u8]) -> u64 {
    lengths
        .iter()
        .filter(|&&l| l > 0)
        .map(|&l| 1u64 << (MAXLEN - (l as usize)))
        .sum()
}

fn build(lengths: &[u8]) -> Huff {
    let mut count = [0usize; MAXLEN + 1];
    for &l in lengths {
        if l > 0 {
            count[l as usize] += 1;
        }
    }
    let mut symbols = Vec::new();
    for len in 1..=MAXLEN {
        for (s, &l) in lengths.iter().enumerate() {
            if (l as usize) == len {
                symbols.push(s as u16);
            }
        }
    }
    Huff { count, symbols }
}

// Reads one bit at a time, first bit = most significant bit of the code.
fn decode(h: &Huff, br: &mut Bits) -> Res<u16> {
    let mut code: i64 = 0;
    let mut first: i64 = 0;
    let mut index: i64 = 0;
    for len in 1..=MAXLEN {
        code |= br.bit()? as i64;
        let count = h.count[len] as i64;
        if code < first + count {
            return Ok(h.symbols[(index + code - first) as usize]);
        }
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    Err("CODE") // unreachable for complete codes
}

fn lit_table(lengths: &[u8]) -> Res<Huff> {
    // symbol 256 must have a length (lengths has at least 257 entries)
    if lengths[256] == 0 || kraft(lengths) != FULL {
        return Err("TABLE");
    }
    Ok(build(lengths))
}

enum Dist {
    Empty,
    Single(u16),
    Code(Huff),
}

fn dist_table(lengths: &[u8]) -> Res<Dist> {
    let used: Vec<usize> = (0..lengths.len()).filter(|&i| lengths[i] > 0).collect();
    if used.is_empty() {
        return Ok(Dist::Empty);
    }
    if used.len() == 1 && lengths[used[0]] == 1 {
        return Ok(Dist::Single(used[0] as u16));
    }
    if kraft(lengths) != FULL {
        return Err("TABLE");
    }
    Ok(Dist::Code(build(lengths)))
}

// ---------------------------------------------------------------------------
// Dynamic table header (type 2)
// ---------------------------------------------------------------------------

fn dynamic_tables(br: &mut Bits) -> Res<(Huff, Dist)> {
    let a = (br.bits(9)? as usize) + 257;
    if a > 512 {
        return Err("TABLE");
    }
    let b = (br.bits(5)? as usize) + 1;
    let total = a + b;

    let mut lengths: Vec<u8> = Vec::with_capacity(total);
    let mut prev: Option<u8> = None;
    while lengths.len() < total {
        let sym = br.bits(4)?;
        match sym {
            0..=12 => {
                lengths.push(sym as u8);
                prev = Some(sym as u8);
            }
            13 => {
                let n = (br.bits(2)? as usize) + 3;
                let p = prev.ok_or("TABLE")?;
                if lengths.len() + n > total {
                    return Err("TABLE");
                }
                let new_len = lengths.len() + n;
                lengths.resize(new_len, p);
            }
            14 => {
                let n = (br.bits(4)? as usize) + 3;
                if lengths.len() + n > total {
                    return Err("TABLE");
                }
                let new_len = lengths.len() + n;
                lengths.resize(new_len, 0);
                prev = Some(0);
            }
            _ => {
                // 15
                let n = (br.bits(7)? as usize) + 19;
                if lengths.len() + n > total {
                    return Err("TABLE");
                }
                let new_len = lengths.len() + n;
                lengths.resize(new_len, 0);
                prev = Some(0);
            }
        }
    }

    let lit = lit_table(&lengths[..a])?;
    let dist = dist_table(&lengths[a..])?;
    Ok((lit, dist))
}

// ---------------------------------------------------------------------------
// Data of types 1 and 2
// ---------------------------------------------------------------------------

fn decode_data(
    br: &mut Bits,
    lit: &Huff,
    dist: &Dist,
    ver: u64,
    out: &mut Vec<u8>,
    last: &mut Option<usize>,
) -> Res<()> {
    loop {
        let s = decode(lit, br)? as usize;
        if s < 256 {
            out.push(s as u8);
            continue;
        }
        if s == 256 {
            return Ok(());
        }

        // copy: length
        let len = if s <= 264 {
            s - 254
        } else {
            let t = s - 265;
            let q = t / 4;
            let r = t % 4;
            if q > 15 {
                return Err("CODE");
            }
            let extra = br.bits(q as u32 + 1)? as usize;
            11 + 8 * ((1usize << q) - 1) + r * (1usize << (q + 1)) + extra
        };

        // copy: distance symbol
        let ds = match dist {
            Dist::Empty => return Err("CODE"),
            Dist::Single(sym) => {
                if br.bit()? == 1 {
                    return Err("CODE");
                }
                *sym as usize
            }
            Dist::Code(h) => decode(h, br)? as usize,
        };

        // copy: distance
        let distance = if ver == 2 && ds == 0 {
            match *last {
                Some(d) => d,
                None => return Err("DISTANCE"),
            }
        } else if ds <= 3 {
            ds + 1
        } else {
            let q = (ds - 4) / 2;
            let r = (ds - 4) % 2;
            let extra = br.bits(q as u32 + 1)? as usize;
            5 + 4 * ((1usize << q) - 1) + r * (1usize << (q + 1)) + extra
        };
        if distance > out.len() {
            return Err("DISTANCE");
        }
        *last = Some(distance);

        let start = out.len() - distance;
        for i in 0..len {
            let b = out[start + i];
            out.push(b);
        }
    }
}

// ---------------------------------------------------------------------------
// Input: hex text to bytes
// ---------------------------------------------------------------------------

fn parse_hex(input: &[u8]) -> Res<Vec<u8>> {
    let mut bytes = Vec::with_capacity(input.len() / 2);
    let mut half: Option<u8> = None;
    for &c in input {
        let v = match c {
            b' ' | b'\n' => continue,
            b'0'..=b'9' => c - b'0',
            b'a'..=b'f' => c - b'a' + 10,
            b'A'..=b'F' => c - b'A' + 10,
            _ => return Err("HEX"),
        };
        match half.take() {
            None => half = Some(v),
            Some(h) => bytes.push((h << 4) | v),
        }
    }
    if half.is_some() {
        return Err("HEX");
    }
    Ok(bytes)
}

// ---------------------------------------------------------------------------
// Whole stream
// ---------------------------------------------------------------------------

fn run(input: &[u8]) -> Res<Vec<u8>> {
    let data = parse_hex(input)?;
    let mut br = Bits::new(&data);

    if br.bits(16)? != 0x5A4B {
        return Err("MAGIC");
    }
    let ver = br.bits(8)?;
    if ver != 1 && ver != 2 {
        return Err("VERSION");
    }

    let mut out: Vec<u8> = Vec::new();
    let mut last: Option<usize> = None;

    loop {
        let is_last = br.bit()? == 1;
        let typ = br.bits(2)?;
        match typ {
            0 => {
                br.align();
                let n = br.bits(16)?;
                let nc = br.bits(16)?;
                if nc != (!n & 0xFFFF) {
                    return Err("LENGTH");
                }
                let n = n as usize;
                if br.pos + 8 * n > br.total {
                    return Err("END");
                }
                let start = br.pos / 8;
                out.extend_from_slice(&data[start..start + n]);
                br.pos += 8 * n;
            }
            1 => {
                let mut ll = vec![0u8; 384];
                for x in ll.iter_mut().take(256) {
                    *x = 9;
                }
                for x in ll.iter_mut().skip(256) {
                    *x = 8;
                }
                let lit = lit_table(&ll)?;
                let dist = dist_table(&[5u8; 32])?;
                decode_data(&mut br, &lit, &dist, ver, &mut out, &mut last)?;
            }
            2 => {
                let (lit, dist) = dynamic_tables(&mut br)?;
                decode_data(&mut br, &lit, &dist, ver, &mut out, &mut last)?;
            }
            _ => return Err("TYPE"),
        }
        if is_last {
            break;
        }
    }

    br.align();
    let sum = br.bits(32)?;
    let (mut a, mut b) = (1u64, 0u64);
    for &x in &out {
        a = (a + x as u64) % 65521;
        b = (b + a * 3) % 65521;
    }
    let mut expect = (b << 16) | a;
    if ver == 2 {
        expect = !expect & 0xFFFF_FFFF;
    }
    if sum != expect {
        return Err("SUM");
    }

    let size = br.bits(32)?;
    if size != out.len() as u64 {
        return Err("SIZE");
    }
    if br.pos < br.total {
        return Err("EXTRA");
    }
    Ok(out)
}

fn main() {
    let mut input = Vec::new();
    io::stdin().read_to_end(&mut input).unwrap();

    let mut s = String::new();
    match run(&input) {
        Err(name) => {
            s.push_str("ERROR ");
            s.push_str(name);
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
            let mut llen = 0usize;
            for &b in shown {
                let tok: String = match b {
                    b'\\' => "\\\\".to_string(),
                    b'\n' => "\\n".to_string(),
                    32..=126 => (b as char).to_string(),
                    _ => format!("\\x{:02x}", b),
                };
                if llen + tok.len() > 64 {
                    s.push_str(&line);
                    s.push('\n');
                    line.clear();
                    llen = 0;
                }
                line.push_str(&tok);
                llen += tok.len();
            }
            if llen > 0 {
                s.push_str(&line);
                s.push('\n');
            }
        }
    }

    let stdout = io::stdout();
    let mut lock = stdout.lock();
    lock.write_all(s.as_bytes()).unwrap();
    lock.flush().unwrap();
}
