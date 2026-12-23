//! The 77-bit FT8 payload.
//!
//! Supported: standard messages (types 1 and 2: two calls, then a grid, a
//! signal report, R+report, RRR, RR73, 73 or nothing; "CQ", "CQ DX" and
//! "CQ 123" forms; /R and /P suffixes) and free text (13 characters).
//! Contest, DXpedition, non-standard-call and telemetry messages are not
//! packed, and unpack as [`Unpacked::Unsupported`] so a caller can say so
//! and not show wrong text. A hashed call (a call sent as 22 bits because
//! it did not fit) shows as `<...>`; there is no hash table here.
//!
//! Bit layout of a standard message: 29 bits first call (28 and a /R or /P
//! flag), 29 bits second call, 1 bit "R", 15 bits grid or report, 3 bits
//! type (1 or 2). Free text: 71 bits (13 characters in base 42), then
//! `n3` = 0 and type 0.

const NTOKENS: u32 = 2_063_592;
const MAX22: u32 = 4_194_304;
const MAXGRID4: u32 = 32_400;

/// Why a text could not be packed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// A call that is not a standard call (it would need a type 4 message).
    Callsign,
    /// The grid or report did not parse.
    Extra,
    /// Free text too long or with characters FT8 cannot carry.
    Text,
    /// Not in a form this module packs.
    Form,
}

/// Text of a message, fixed size.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Msg {
    buf: [u8; 40],
    len: usize,
}

impl Msg {
    fn new() -> Self {
        Msg {
            buf: [0; 40],
            len: 0,
        }
    }
    fn push(&mut self, s: &[u8]) {
        for &b in s {
            if self.len < self.buf.len() {
                self.buf[self.len] = b;
                self.len += 1;
            }
        }
    }
    pub fn as_str(&self) -> &str {
        core::str::from_utf8(&self.buf[..self.len]).unwrap_or("")
    }
}

/// What a payload holds.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Unpacked {
    Text(Msg),
    /// A message type this module does not read; `i3` and `n3` say which.
    Unsupported {
        i3: u8,
        n3: u8,
    },
}

// ---- character tables ----

const FULL: &[u8; 42] = b" 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ+-./?";
const ALNUM_SPACE: &[u8; 37] = b" 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
const ALNUM: &[u8; 36] = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
const LETTERS_SPACE: &[u8; 27] = b" ABCDEFGHIJKLMNOPQRSTUVWXYZ";

fn index(table: &[u8], c: u8) -> Option<u32> {
    table.iter().position(|&t| t == c).map(|i| i as u32)
}

// ---- callsigns ----

/// A standard call to its 28-bit number, or None if it does not fit the
/// 6-character form (letter or digit, letter or digit, digit, up to three
/// letters, with the digit in the second or third place).
fn pack_basecall(call: &[u8]) -> Option<u32> {
    let len = call.len();
    if len < 3 {
        return None;
    }
    let mut c6 = [b' '; 6];
    if call.starts_with(b"3DA0") && len > 4 && len <= 7 {
        c6[..3].copy_from_slice(b"3D0");
        c6[3..3 + len - 4].copy_from_slice(&call[4..]);
    } else if call.starts_with(b"3X") && len > 2 && call[2].is_ascii_uppercase() && len <= 7 {
        c6[0] = b'Q';
        c6[1..len - 1].copy_from_slice(&call[2..]);
    } else if call[2].is_ascii_digit() && len <= 6 {
        c6[..len].copy_from_slice(call);
    } else if call[1].is_ascii_digit() && len <= 5 {
        c6[1..1 + len].copy_from_slice(call);
    }
    let i0 = index(ALNUM_SPACE, c6[0])?;
    let i1 = index(ALNUM, c6[1])?;
    let i2 = index(b"0123456789", c6[2])?;
    let i3 = index(LETTERS_SPACE, c6[3])?;
    let i4 = index(LETTERS_SPACE, c6[4])?;
    let i5 = index(LETTERS_SPACE, c6[5])?;
    Some(((((i0 * 36 + i1) * 10 + i2) * 27 + i3) * 27 + i4) * 27 + i5)
}

/// A call or token to its 28 bits and the suffix flag.
fn pack28(call: &[u8]) -> Result<(u32, u8), Error> {
    match call {
        b"DE" => return Ok((0, 0)),
        b"QRZ" => return Ok((1, 0)),
        b"CQ" => return Ok((2, 0)),
        _ => {}
    }
    if let Some(rest) = call.strip_prefix(b"CQ ") {
        // "CQ 123" or "CQ ABCD": a number of three digits, or up to four letters.
        if rest.len() == 3 && rest.iter().all(u8::is_ascii_digit) {
            let v = rest.iter().fold(0u32, |n, d| n * 10 + (d - b'0') as u32);
            return Ok((3 + v, 0));
        }
        if (1..=4).contains(&rest.len()) && rest.iter().all(u8::is_ascii_uppercase) {
            let m = rest
                .iter()
                .fold(0u32, |n, c| n * 27 + (c - b'A' + 1) as u32);
            return Ok((1003 + m, 0));
        }
        return Err(Error::Callsign);
    }
    let (base, ip) = match call {
        c if c.ends_with(b"/P") || c.ends_with(b"/R") => (&call[..call.len() - 2], 1),
        c => (c, 0),
    };
    let n = pack_basecall(base).ok_or(Error::Callsign)?;
    Ok((NTOKENS + MAX22 + n, ip))
}

fn unpack28(n28: u32, ip: u8, i3: u8, out: &mut Msg) -> bool {
    if n28 < NTOKENS {
        return match n28 {
            0 => {
                out.push(b"DE");
                true
            }
            1 => {
                out.push(b"QRZ");
                true
            }
            2 => {
                out.push(b"CQ");
                true
            }
            3..=1002 => {
                out.push(b"CQ ");
                let v = n28 - 3;
                out.push(&[
                    b'0' + (v / 100) as u8,
                    b'0' + (v / 10 % 10) as u8,
                    b'0' + (v % 10) as u8,
                ]);
                true
            }
            1003..=532_443 => {
                let mut n = n28 - 1003;
                let mut l = [b' '; 4];
                for c in l.iter_mut().rev() {
                    *c = LETTERS_SPACE[(n % 27) as usize];
                    n /= 27;
                }
                out.push(b"CQ ");
                let start = l.iter().position(|&c| c != b' ').unwrap_or(4);
                out.push(&l[start..]);
                true
            }
            _ => false,
        };
    }
    let n28 = n28 - NTOKENS;
    if n28 < MAX22 {
        out.push(b"<...>");
        return true;
    }
    let mut n = n28 - MAX22;
    let mut c = [b' '; 6];
    for (i, m, t) in [
        (5usize, 27u32, &LETTERS_SPACE[..]),
        (4, 27, &LETTERS_SPACE[..]),
        (3, 27, &LETTERS_SPACE[..]),
        (2, 10, &b"0123456789"[..]),
        (1, 36, &ALNUM[..]),
        (0, 37, &ALNUM_SPACE[..]),
    ] {
        c[i] = t[(n % m) as usize];
        n /= m;
    }
    // Undo the packing of two prefixes that did not fit the usual layout.
    let mut call = [b' '; 8];
    let trimmed: &[u8] = {
        let s = c.iter().position(|&x| x != b' ').unwrap_or(6);
        let e = c.iter().rposition(|&x| x != b' ').map_or(s, |p| p + 1);
        &c[s..e]
    };
    let len;
    if c.starts_with(b"3D0") && c[3] != b' ' {
        call[..4].copy_from_slice(b"3DA0");
        let t = &c[3..];
        let e = t.iter().rposition(|&x| x != b' ').map_or(0, |p| p + 1);
        call[4..4 + e].copy_from_slice(&t[..e]);
        len = 4 + e;
    } else if c[0] == b'Q' && c[1].is_ascii_uppercase() {
        call[..2].copy_from_slice(b"3X");
        let t = &c[1..];
        let e = t.iter().rposition(|&x| x != b' ').map_or(0, |p| p + 1);
        call[2..2 + e].copy_from_slice(&t[..e]);
        len = 2 + e;
    } else {
        call[..trimmed.len()].copy_from_slice(trimmed);
        len = trimmed.len();
    }
    if len < 3 {
        return false;
    }
    out.push(&call[..len]);
    if ip != 0 {
        match i3 {
            1 => out.push(b"/R"),
            2 => out.push(b"/P"),
            _ => return false,
        }
    }
    true
}

// ---- grid and report ----

fn pack_extra(extra: &[u8]) -> Result<u32, Error> {
    if extra.is_empty() {
        return Ok(MAXGRID4 + 1);
    }
    match extra {
        b"RRR" => return Ok(MAXGRID4 + 2),
        b"RR73" => return Ok(MAXGRID4 + 3),
        b"73" => return Ok(MAXGRID4 + 4),
        _ => {}
    }
    if extra.len() == 4
        && (b'A'..=b'R').contains(&extra[0])
        && (b'A'..=b'R').contains(&extra[1])
        && extra[2].is_ascii_digit()
        && extra[3].is_ascii_digit()
    {
        let g = (extra[0] - b'A') as u32 * 18 + (extra[1] - b'A') as u32;
        return Ok(g * 100 + (extra[2] - b'0') as u32 * 10 + (extra[3] - b'0') as u32);
    }
    // +dd, -dd, R+dd, R-dd
    let (r, rest) = match extra.strip_prefix(b"R") {
        Some(rest) => (1u32, rest),
        None => (0, extra),
    };
    if rest.len() != 3
        || !(rest[0] == b'+' || rest[0] == b'-')
        || !rest[1..].iter().all(u8::is_ascii_digit)
    {
        return Err(Error::Extra);
    }
    let mag = ((rest[1] - b'0') * 10 + (rest[2] - b'0')) as i32;
    let dd = if rest[0] == b'-' { -mag } else { mag };
    // Reports run from -30 to +99; 1..=4 of the range are the special words.
    if !(-30..=99).contains(&dd) {
        return Err(Error::Extra);
    }
    Ok((MAXGRID4 + (35 + dd) as u32) | (r << 15))
}

fn unpack_extra(g: u32, ir: u8, out: &mut Msg) -> bool {
    if g <= MAXGRID4 {
        if ir != 0 {
            out.push(b"R ");
        }
        let (a, rest) = (g / 1800, g % 1800);
        let (b, rest) = (rest / 100, rest % 100);
        out.push(&[
            b'A' + a as u8,
            b'A' + b as u8,
            b'0' + (rest / 10) as u8,
            b'0' + (rest % 10) as u8,
        ]);
        return a < 18;
    }
    let irpt = g - MAXGRID4;
    match irpt {
        1 => {}
        2 => out.push(b"RRR"),
        3 => out.push(b"RR73"),
        4 => out.push(b"73"),
        _ => {
            if ir != 0 {
                out.push(b"R");
            }
            let dd = irpt as i32 - 35;
            let mag = dd.unsigned_abs();
            out.push(&[
                if dd < 0 { b'-' } else { b'+' },
                b'0' + (mag / 10 % 10) as u8,
                b'0' + (mag % 10) as u8,
            ]);
        }
    }
    true
}

// ---- payload bits ----

fn put_standard(a: u32, b: u32, ir: u32, g: u32, i3: u8) -> [u8; 10] {
    // 29 + 29 + 1 + 15 + 3 = 77 bits, MSB first.
    let v: u128 = ((a as u128) << 48)
        | ((b as u128) << 19)
        | ((ir as u128) << 18)
        | (((g & 0x7FFF) as u128) << 3)
        | i3 as u128;
    let v = v << 3; // 77 bits to the top of 80
    let mut p = [0u8; 10];
    for (i, o) in p.iter_mut().enumerate() {
        *o = (v >> (72 - 8 * i)) as u8;
    }
    p
}

/// Pack a standard message from its parts: `to`, `de` and `extra` (a grid
/// such as "FN42", a report such as "-07" or "R-07", "RRR", "RR73", "73", or
/// empty). `to` may be "CQ", "CQ DX", "CQ 123", "DE", "QRZ" or a call.
pub fn pack_standard(to: &str, de: &str, extra: &str) -> Result<[u8; 10], Error> {
    let (to, de, extra) = (to.as_bytes(), de.as_bytes(), extra.as_bytes());
    let (n_to, ip_to) = pack28(to)?;
    let (n_de, ip_de) = pack28(de)?;
    // A /P on either call makes it a type 2 message; /R and /P cannot mix.
    let has = |c: &[u8], s: &[u8]| c.ends_with(s);
    let i3 = if has(to, b"/P") || has(de, b"/P") {
        if has(to, b"/R") || has(de, b"/R") {
            return Err(Error::Callsign);
        }
        2
    } else {
        1
    };
    let g = pack_extra(extra)?;
    Ok(put_standard(
        (n_to << 1) | ip_to as u32,
        (n_de << 1) | ip_de as u32,
        g >> 15,
        g & 0x7FFF,
        i3,
    ))
}

/// Pack free text: up to 13 characters of 0-9, A-Z, space and `+-./?`.
pub fn pack_free(text: &str) -> Result<[u8; 10], Error> {
    let t = text.as_bytes();
    if t.len() > 13 {
        return Err(Error::Text);
    }
    let mut v: u128 = 0;
    for i in 0..13 {
        let c = t.get(i).copied().unwrap_or(b' ');
        let id = index(FULL, c).ok_or(Error::Text)?;
        v = v * 42 + id as u128;
    }
    // 71 bits, then n3 = 0 and i3 = 0.
    let v = v << 9;
    let mut p = [0u8; 10];
    for (i, o) in p.iter_mut().enumerate() {
        *o = (v >> (72 - 8 * i)) as u8;
    }
    Ok(p)
}

/// Pack text as a person would write it: "CQ W1BAW FN42", "W1BAW K1ABC -07",
/// "K1ABC W1BAW R FN42" is not written that way (use "R-07" or "RRR"), or
/// free text.
pub fn pack(text: &str) -> Result<[u8; 10], Error> {
    let mut toks = [""; 4];
    let mut n = 0;
    for t in text.split(' ').filter(|t| !t.is_empty()) {
        if n == 4 {
            n = 5;
            break;
        }
        toks[n] = t;
        n += 1;
    }
    let mut to_buf = [0u8; 12];
    let r = match (n, toks[0] == "CQ") {
        (2, true) => pack_standard("CQ", toks[1], ""),
        (3, true) => pack_standard("CQ", toks[1], toks[2]),
        (4, true) => {
            let m = toks[1].len();
            if m > 4 {
                return pack_free(text);
            }
            to_buf[..3].copy_from_slice(b"CQ ");
            to_buf[3..3 + m].copy_from_slice(toks[1].as_bytes());
            let to = core::str::from_utf8(&to_buf[..3 + m]).map_err(|_| Error::Form)?;
            pack_standard(to, toks[2], toks[3])
        }
        (2, false) => pack_standard(toks[0], toks[1], ""),
        (3, false) => pack_standard(toks[0], toks[1], toks[2]),
        _ => return pack_free(text),
    };
    // Something that looks like a standard message but does not pack is
    // still sent as free text if it fits and is made of the right characters.
    match r {
        Ok(p) => Ok(p),
        Err(_) => pack_free(text).map_err(|_| r.unwrap_err()),
    }
}

/// Read a payload.
pub fn unpack(p: &[u8; 10]) -> Unpacked {
    let mut v: u128 = 0;
    for &b in p {
        v = (v << 8) | b as u128;
    }
    v >>= 3; // 77 bits
    let i3 = (v & 7) as u8;
    match i3 {
        1 | 2 => {
            let g = ((v >> 3) & 0x7FFF) as u32;
            let ir = ((v >> 18) & 1) as u8;
            let n29b = ((v >> 19) & 0x1FFF_FFFF) as u32;
            let n29a = ((v >> 48) & 0x1FFF_FFFF) as u32;
            let mut m = Msg::new();
            let mut tail = Msg::new();
            if !unpack28(n29a >> 1, (n29a & 1) as u8, i3, &mut m) {
                return Unpacked::Unsupported { i3, n3: 0 };
            }
            m.push(b" ");
            if !unpack28(n29b >> 1, (n29b & 1) as u8, i3, &mut m) {
                return Unpacked::Unsupported { i3, n3: 0 };
            }
            if !unpack_extra(g, ir, &mut tail) {
                return Unpacked::Unsupported { i3, n3: 0 };
            }
            if tail.len > 0 {
                m.push(b" ");
                m.push(&tail.buf[..tail.len]);
            }
            Unpacked::Text(m)
        }
        0 => {
            let n3 = ((v >> 3) & 7) as u8;
            if n3 != 0 {
                return Unpacked::Unsupported { i3, n3 };
            }
            let mut n = v >> 6; // 71 bits
            let mut c = [b' '; 13];
            for ch in c.iter_mut().rev() {
                *ch = FULL[(n % 42) as usize];
                n /= 42;
            }
            let s = c.iter().position(|&x| x != b' ').unwrap_or(13);
            let e = c.iter().rposition(|&x| x != b' ').map_or(s, |p| p + 1);
            let mut m = Msg::new();
            m.push(&c[s..e]);
            Unpacked::Text(m)
        }
        _ => Unpacked::Unsupported { i3, n3: 0 },
    }
}
