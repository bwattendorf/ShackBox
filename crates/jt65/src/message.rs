//! JT65 messages: 72 bits as two 28-bit callsign fields and a 16-bit grid
//! or report field, or 13 characters of free text.
//!
//! From memory of the published protocol description (K1JT, QEX 2005),
//! unchecked against another program:
//!
//! - A callsign is six characters with the digit third (a space in front
//!   of a call like "W1BAW"): 37 x 36 x 10 x 27 x 27 x 27 values, the same
//!   scheme as WSPR's. Above that ([`NBASE`]) come "CQ" (`NBASE + 1`),
//!   "QRZ" (`NBASE + 2`), "CQ nnn" (`NBASE + 3 + nnn`) and "DE"
//!   (267796945).
//! - A grid AA00..RR99 is a number below 32400 ([`NGBASE`]): the centre's
//!   longitude (west positive, halved) times 180 plus latitude + 90. Above
//!   it: blank (`NGBASE + 1`), "-01".."-30" (`NGBASE + 1 + n`),
//!   "R-01".."R-30" (`NGBASE + 31 + n`), "RO" (+62), "RRR" (+63), "73" (+64).
//! - Free text: 13 characters of "0-9A-Z +-./?" in base 42, the first five
//!   in the first call field, the next five in the second, the last three in
//!   the grid field with its top bit set; the two spare bits of the 17-bit
//!   third part ride in the low bits of the call fields.
//!
//! Not built: compound calls with a prefix or suffix (`PJ4/K1ABC`) and the
//! other message types those field ranges carry; they unpack as
//! [`Error::Unsupported`].

/// Callsign values below this are ordinary six-character calls.
pub const NBASE: u32 = 37 * 36 * 10 * 27 * 27 * 27;
/// Grid values below this are locators.
pub const NGBASE: u32 = 180 * 180;
const DE: u32 = 267_796_945;
const ALPHABET: &[u8; 42] = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ +-./?";
/// Longest free text.
pub const TEXT_CHARS: usize = 13;

/// Why a message could not be packed or unpacked.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// Not a standard message and not free text: too long, or a character
    /// outside "0-9A-Z +-./?".
    BadText,
    /// A field value this crate does not read (compound calls and the
    /// like).
    Unsupported,
}

/// The three fields of a message.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Packed {
    pub nc1: u32,
    pub nc2: u32,
    pub ng: u32,
}

impl Packed {
    /// The 72 bits as twelve 6-bit symbols, the first sent first: 28 of
    /// `nc1`, 28 of `nc2`, 16 of `ng`.
    pub fn symbols(self) -> [u8; 12] {
        let hi: u64 = ((self.nc1 as u64 & 0x0FFF_FFFF) << 28) | (self.nc2 as u64 & 0x0FFF_FFFF);
        let lo = self.ng & 0xFFFF;
        // 56 + 16 = 72 bits: hi then lo.
        let mut out = [0u8; 12];
        for (i, o) in out.iter_mut().enumerate() {
            let start = 6 * i; // bit index from the first
            let mut v = 0u8;
            for b in 0..6 {
                let k = start + b;
                let bit = if k < 56 {
                    (hi >> (55 - k)) & 1
                } else {
                    ((lo >> (71 - k)) & 1) as u64
                };
                v = (v << 1) | bit as u8;
            }
            *o = v;
        }
        out
    }

    /// The other way.
    pub fn from_symbols(s: &[u8; 12]) -> Packed {
        let mut bits: u128 = 0;
        for &v in s {
            bits = (bits << 6) | (v & 63) as u128;
        }
        Packed {
            nc1: ((bits >> 44) & 0x0FFF_FFFF) as u32,
            nc2: ((bits >> 16) & 0x0FFF_FFFF) as u32,
            ng: (bits & 0xFFFF) as u32,
        }
    }

    /// Free text (the grid field's top bit).
    pub const fn is_text(self) -> bool {
        self.ng & 0x8000 != 0
    }
}

fn call_char(c: u8) -> Option<u32> {
    match c {
        b'0'..=b'9' => Some((c - b'0') as u32),
        b'A'..=b'Z' => Some((c - b'A') as u32 + 10),
        b' ' => Some(36),
        _ => None,
    }
}

/// An ordinary callsign (up to six characters, upper case, digit second or
/// third, then up to three letters) to its number.
pub fn pack_call(call: &[u8]) -> Option<u32> {
    if call.is_empty() || call.len() > 6 {
        return None;
    }
    let shift = if call.len() >= 3 && call[2].is_ascii_digit() {
        0
    } else if call.len() >= 2 && call[1].is_ascii_digit() {
        1
    } else {
        return None;
    };
    if call.len() + shift > 6 {
        return None;
    }
    let mut c = [b' '; 6];
    c[shift..shift + call.len()].copy_from_slice(call);
    let c1 = call_char(c[0])?;
    let c2 = call_char(c[1])?;
    if c2 > 35 || !c[2].is_ascii_digit() {
        return None;
    }
    let c3 = (c[2] - b'0') as u32;
    let mut n = ((c1 * 36 + c2) * 10) + c3;
    for &b in &c[3..] {
        let v = match b {
            b'A'..=b'Z' => (b - b'A') as u32,
            b' ' => 26,
            _ => return None,
        };
        n = n * 27 + v;
    }
    // A letter after a space ("K1 A") is not a call.
    let tail = &c[3..];
    if tail.windows(2).any(|w| w[0] == b' ' && w[1] != b' ') {
        return None;
    }
    Some(n)
}

fn pack_field1(tok: &[u8], next: Option<&[u8]>) -> Option<(u32, bool)> {
    // Returns the value and whether `next` was used (CQ nnn).
    match tok {
        b"CQ" => {
            if let Some(n) = next {
                if n.len() == 3 && n.iter().all(u8::is_ascii_digit) {
                    let v = n.iter().fold(0u32, |a, &d| a * 10 + (d - b'0') as u32);
                    return Some((NBASE + 3 + v, true));
                }
            }
            Some((NBASE + 1, false))
        }
        b"QRZ" => Some((NBASE + 2, false)),
        b"DE" => Some((DE, false)),
        _ => pack_call(tok).map(|v| (v, false)),
    }
}

fn pack_grid(tok: Option<&[u8]>) -> Option<u32> {
    let Some(g) = tok else {
        return Some(NGBASE + 1);
    };
    let report = |d: &[u8]| -> Option<u32> {
        if d.len() == 2 && d.iter().all(u8::is_ascii_digit) {
            let n = ((d[0] - b'0') * 10 + (d[1] - b'0')) as u32;
            (1..=30).contains(&n).then_some(n)
        } else {
            None
        }
    };
    match g {
        b"RO" => return Some(NGBASE + 62),
        b"RRR" => return Some(NGBASE + 63),
        b"73" => return Some(NGBASE + 64),
        _ => {}
    }
    if let Some(d) = g.strip_prefix(b"R-") {
        return report(d).map(|n| NGBASE + 31 + n);
    }
    if let Some(d) = g.strip_prefix(b"-") {
        return report(d).map(|n| NGBASE + 1 + n);
    }
    if g.len() == 4
        && (b'A'..=b'R').contains(&g[0])
        && (b'A'..=b'R').contains(&g[1])
        && g[2].is_ascii_digit()
        && g[3].is_ascii_digit()
    {
        let (a, b) = ((g[0] - b'A') as u32, (g[1] - b'A') as u32);
        let (d1, d2) = ((g[2] - b'0') as u32, (g[3] - b'0') as u32);
        return Some((179 - 10 * a - d1) * 180 + 10 * b + d2);
    }
    None
}

/// Upper-cased words of `text` (at most 6), or None for more.
fn words(text: &str, buf: &mut [u8; 64]) -> Option<([(usize, usize); 6], usize)> {
    let t = text.as_bytes();
    if t.len() > buf.len() {
        return None;
    }
    for (o, &c) in buf.iter_mut().zip(t) {
        *o = c.to_ascii_uppercase();
    }
    let mut w = [(0usize, 0usize); 6];
    let mut n = 0;
    let mut i = 0;
    while i < t.len() {
        while i < t.len() && buf[i] == b' ' {
            i += 1;
        }
        if i >= t.len() {
            break;
        }
        let s = i;
        while i < t.len() && buf[i] != b' ' {
            i += 1;
        }
        if n == w.len() {
            return None;
        }
        w[n] = (s, i);
        n += 1;
    }
    Some((w, n))
}

/// A standard message, if `text` is one: "CALL1 CALL2", "CALL1 CALL2
/// GRID-OR-REPORT", with CALL1 also "CQ", "CQ nnn", "QRZ" or "DE".
pub fn pack_standard(text: &str) -> Option<Packed> {
    let mut buf = [0u8; 64];
    let (w, n) = words(text, &mut buf)?;
    let tok = |k: usize| -> Option<&[u8]> { (k < n).then(|| &buf[w[k].0..w[k].1]) };
    let (nc1, used) = pack_field1(tok(0)?, tok(1))?;
    let k = if used { 2 } else { 1 };
    let nc2 = pack_call(tok(k)?)?;
    let ng = pack_grid(tok(k + 1))?;
    if n > k + 2 {
        return None;
    }
    Some(Packed { nc1, nc2, ng })
}

/// Free text: up to 13 characters of "0-9A-Z +-./?" (lower case taken as
/// upper), padded with spaces.
pub fn pack_text(text: &str) -> Result<Packed, Error> {
    let t = text.as_bytes();
    if t.len() > TEXT_CHARS {
        return Err(Error::BadText);
    }
    let mut v = [36u32; TEXT_CHARS]; // spaces
    for (o, &c) in v.iter_mut().zip(t) {
        let c = c.to_ascii_uppercase();
        *o = ALPHABET
            .iter()
            .position(|&a| a == c)
            .ok_or(Error::BadText)? as u32;
    }
    let base = |s: &[u32]| s.iter().fold(0u32, |a, &d| a * 42 + d);
    let (mut nc1, mut nc2, mut nc3) = (base(&v[..5]), base(&v[5..10]), base(&v[10..]));
    nc1 = nc1 * 2 + ((nc3 >> 15) & 1);
    nc2 = nc2 * 2 + ((nc3 >> 16) & 1);
    nc3 = (nc3 & 0x7FFF) | 0x8000;
    Ok(Packed { nc1, nc2, ng: nc3 })
}

/// A standard message if the text is one, else free text.
pub fn pack(text: &str) -> Result<Packed, Error> {
    match pack_standard(text) {
        Some(p) => Ok(p),
        None => pack_text(text.trim_end()),
    }
}

/// A message as text, up to 22 characters.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Text {
    buf: [u8; 24],
    len: usize,
}

impl Text {
    /// No text.
    pub const EMPTY: Text = Text {
        buf: [0; 24],
        len: 0,
    };

    const fn new() -> Self {
        Self::EMPTY
    }
    fn push(&mut self, c: u8) {
        if self.len < self.buf.len() {
            self.buf[self.len] = c;
            self.len += 1;
        }
    }
    fn push_str(&mut self, s: &[u8]) {
        for &c in s {
            self.push(c);
        }
    }
    pub fn as_str(&self) -> &str {
        core::str::from_utf8(&self.buf[..self.len]).unwrap_or("")
    }
    pub fn as_bytes(&self) -> &[u8] {
        &self.buf[..self.len]
    }
}

impl Default for Text {
    fn default() -> Self {
        Self::new()
    }
}

fn unpack_call(n: u32, out: &mut Text) -> Result<(), Error> {
    if n >= NBASE {
        return Err(Error::Unsupported);
    }
    let mut n = n;
    let mut c = [b' '; 6];
    for i in (3..6).rev() {
        let v = (n % 27) as u8;
        n /= 27;
        c[i] = if v == 26 { b' ' } else { b'A' + v };
    }
    c[2] = b'0' + (n % 10) as u8;
    n /= 10;
    let sym = |v: u32| -> u8 {
        match v {
            0..=9 => b'0' + v as u8,
            10..=35 => b'A' + (v - 10) as u8,
            _ => b' ',
        }
    };
    c[1] = sym(n % 36);
    c[0] = sym(n / 36);
    for &ch in c.iter().filter(|&&ch| ch != b' ') {
        out.push(ch);
    }
    Ok(())
}

fn unpack_field1(n: u32, out: &mut Text) -> Result<(), Error> {
    match n {
        _ if n < NBASE => unpack_call(n, out),
        _ if n == NBASE + 1 => {
            out.push_str(b"CQ");
            Ok(())
        }
        _ if n == NBASE + 2 => {
            out.push_str(b"QRZ");
            Ok(())
        }
        _ if (NBASE + 3..NBASE + 1003).contains(&n) => {
            let v = n - NBASE - 3;
            out.push_str(b"CQ ");
            out.push(b'0' + (v / 100) as u8);
            out.push(b'0' + (v / 10 % 10) as u8);
            out.push(b'0' + (v % 10) as u8);
            Ok(())
        }
        DE => {
            out.push_str(b"DE");
            Ok(())
        }
        _ => Err(Error::Unsupported),
    }
}

fn push_report(n: u32, out: &mut Text) {
    out.push(b'-');
    out.push(b'0' + (n / 10) as u8);
    out.push(b'0' + (n % 10) as u8);
}

/// The text of a packed message.
pub fn unpack(p: Packed) -> Result<Text, Error> {
    let mut out = Text::new();
    if p.is_text() {
        let mut nc3 = p.ng & 0x7FFF;
        let (mut nc1, mut nc2) = (p.nc1, p.nc2);
        if nc1 & 1 != 0 {
            nc3 += 0x8000;
        }
        nc1 >>= 1;
        if nc2 & 1 != 0 {
            nc3 += 0x10000;
        }
        nc2 >>= 1;
        let mut chars = [b' '; TEXT_CHARS];
        let mut put = |mut v: u32, at: usize, k: usize| -> Result<(), Error> {
            for i in (0..k).rev() {
                chars[at + i] = ALPHABET[(v % 42) as usize];
                v /= 42;
            }
            if v != 0 {
                Err(Error::Unsupported)
            } else {
                Ok(())
            }
        };
        put(nc1, 0, 5)?;
        put(nc2, 5, 5)?;
        put(nc3, 10, 3)?;
        let end = chars.iter().rposition(|&c| c != b' ').map_or(0, |i| i + 1);
        out.push_str(&chars[..end]);
        return Ok(out);
    }
    unpack_field1(p.nc1, &mut out)?;
    out.push(b' ');
    unpack_call(p.nc2, &mut out)?;
    let ng = p.ng;
    match ng {
        _ if ng < NGBASE => {
            let (hi, lo) = (ng / 180, ng % 180);
            if hi > 179 {
                return Err(Error::Unsupported);
            }
            let (a, d1) = ((179 - hi) / 10, (179 - hi) % 10);
            let (b, d2) = (lo / 10, lo % 10);
            out.push(b' ');
            out.push_str(&[
                b'A' + a as u8,
                b'A' + b as u8,
                b'0' + d1 as u8,
                b'0' + d2 as u8,
            ]);
        }
        _ if ng == NGBASE + 1 => {}
        _ if (NGBASE + 2..=NGBASE + 31).contains(&ng) => {
            out.push(b' ');
            push_report(ng - NGBASE - 1, &mut out);
        }
        _ if (NGBASE + 32..=NGBASE + 61).contains(&ng) => {
            out.push_str(b" R");
            push_report(ng - NGBASE - 31, &mut out);
        }
        _ if ng == NGBASE + 62 => out.push_str(b" RO"),
        _ if ng == NGBASE + 63 => out.push_str(b" RRR"),
        _ if ng == NGBASE + 64 => out.push_str(b" 73"),
        _ => return Err(Error::Unsupported),
    }
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn round(s: &str) -> String {
        let p = pack(s).unwrap();
        let back = Packed::from_symbols(&p.symbols());
        assert_eq!(back, p);
        unpack(back).unwrap().as_str().to_string()
    }

    #[test]
    fn standard_messages_round_trip() {
        for s in [
            "CQ K1ABC FN42",
            "CQ W1BAW",
            "K1ABC W9XYZ EN37",
            "W9XYZ K1ABC -15",
            "K1ABC W9XYZ R-01",
            "W9XYZ K1ABC R-30",
            "K1ABC W9XYZ RO",
            "W9XYZ K1ABC RRR",
            "K1ABC W9XYZ 73",
            "QRZ G4ABC IO91",
            "DE VK2XYZ QF56",
            "CQ 010 JA1ABC PM95",
            "AA0AAA ZZ9ZZZ AA00",
            "W1A K2B RR99",
        ] {
            let p = pack(s).unwrap();
            assert!(!p.is_text(), "{s}");
            assert_eq!(round(s), s);
        }
        assert_eq!(round("cq  k1abc   fn42"), "CQ K1ABC FN42");
    }

    #[test]
    fn grids_pack_as_the_centre_position() {
        // AA00's centre is 179 W, 89.5 S: ((179 + 180) / 2) * 180 + 0.
        assert_eq!(pack("K1ABC W9XYZ AA00").unwrap().ng, 179 * 180);
        // Moving one square east lowers the longitude part by one.
        let a = pack("K1ABC W9XYZ FN42").unwrap().ng;
        let b = pack("K1ABC W9XYZ FN52").unwrap().ng;
        assert_eq!(a - b, 180);
        let c = pack("K1ABC W9XYZ FN43").unwrap().ng;
        assert_eq!(c - a, 1);
    }

    #[test]
    fn reports_and_grids_do_not_overlap() {
        let mut seen = std::collections::HashSet::new();
        let mut add = |s: &str| assert!(seen.insert(pack(s).unwrap().ng), "{s}");
        add("K1ABC W9XYZ");
        for n in 1..=30 {
            add(&format!("K1ABC W9XYZ -{n:02}"));
            add(&format!("K1ABC W9XYZ R-{n:02}"));
        }
        add("K1ABC W9XYZ RO");
        add("K1ABC W9XYZ RRR");
        add("K1ABC W9XYZ 73");
        add("K1ABC W9XYZ RR99");
        add("K1ABC W9XYZ AA00");
    }

    #[test]
    fn free_text_round_trips() {
        for s in [
            "TNX BOB 73 GL",
            "HELLO",
            "A",
            "0123456789ABC",
            "+-./? XYZ",
            "TU 5W",
        ] {
            let p = pack(s).unwrap();
            assert!(p.is_text(), "{s}");
            assert_eq!(round(s), s);
        }
        assert_eq!(round("tnx 73"), "TNX 73");
    }

    #[test]
    fn bad_text_is_refused() {
        assert_eq!(pack("THIS IS TOO LONG"), Err(Error::BadText));
        assert_eq!(pack("HI@THERE"), Err(Error::BadText));
        assert_eq!(pack("K1ABC W9XYZ -31"), pack_text("K1ABC W9XYZ -31"));
        // -31 is no report: as text it is 15 characters, too long.
        assert_eq!(pack("K1ABC W9XYZ -31"), Err(Error::BadText));
    }

    #[test]
    fn the_72_bits_fill_the_symbols_in_order() {
        let p = Packed {
            nc1: 0x0FFF_FFFF,
            nc2: 0,
            ng: 0,
        };
        let s = p.symbols();
        assert_eq!(&s[..4], &[63, 63, 63, 63]);
        assert_eq!(s[4], 0b111100);
        assert!(s[5..].iter().all(|&v| v == 0));
        let p = Packed {
            nc1: 0,
            nc2: 0,
            ng: 0xFFFF,
        };
        assert_eq!(&p.symbols()[9..], &[0b001111, 63, 63]);
    }

    #[test]
    fn unknown_field_values_are_unsupported_not_misread() {
        let p = Packed {
            nc1: NBASE + 2000,
            nc2: 5,
            ng: NGBASE + 1,
        };
        assert_eq!(unpack(p), Err(Error::Unsupported));
        let p = Packed {
            nc1: 5,
            nc2: NBASE + 1,
            ng: NGBASE + 1,
        };
        assert_eq!(unpack(p), Err(Error::Unsupported));
        let p = Packed {
            nc1: 5,
            nc2: 5,
            ng: NGBASE + 65,
        };
        assert_eq!(unpack(p), Err(Error::Unsupported));
    }

    #[test]
    fn every_value_unpacks_without_panic() {
        let mut x: u64 = 7;
        for _ in 0..20000 {
            x = x.wrapping_mul(6364136223846793005).wrapping_add(1);
            let mut s = [0u8; 12];
            for (i, v) in s.iter_mut().enumerate() {
                *v = ((x >> (i * 5)) & 63) as u8;
            }
            if let Ok(t) = unpack(Packed::from_symbols(&s)) {
                // Whatever reads back packs to the same fields (spaces aside).
                let again = pack(t.as_str());
                if let Ok(q) = again {
                    assert_eq!(unpack(q).unwrap().as_str(), t.as_str());
                }
            }
        }
    }
}
