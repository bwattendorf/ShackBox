//! CW keyer memories for ShackBox's contest mode: message templates
//! such as `{CALL} TU {MYCALL}` or `{CALL} 5NN {NR}` filled in from the
//! contact on the entry screen, then queued to the CW keyer
//! (`cw::keyer`). The text only: the keyer, and so the transmit switch,
//! power cap and watchdog, decide whether anything is sent.
//!
//! Fields: `{MYCALL}`, `{CALL}`, `{RST}`, `{NR}` (serial number, at least
//! three digits), `{EXCH}`, `{NAME}`, `{CLASS}`, `{SECT}`, `{GRID}`;
//! `{{` and `}}` for braces. Field names may be in any case. Cut numbers (0 as T, 9 as N, or the full set
//! A U V 4 E 6 B D N T for 1..9, 0) apply to `{RST}` and `{NR}`. A field
//! that is empty, an unknown field, or a character the keyer cannot send
//! is an error, never a half-filled message.
//!
//! `no_std`, no allocation.
#![cfg_attr(not(test), no_std)]

/// Memories kept.
pub const MEMS: usize = 8;
/// Longest template.
pub const MEM_LEN: usize = 64;

/// How digits in `{RST}` and `{NR}` are sent.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Cut {
    /// As digits.
    None,
    /// 0 as T and 9 as N (5NN, 1T).
    ZeroNine,
    /// 1..9, 0 as A U V 4 E 6 B D N T.
    All,
}

/// The contact and station the fields come from.
#[derive(Clone, Copy, Debug, Default)]
pub struct Context<'a> {
    pub mycall: &'a str,
    pub call: &'a str,
    pub rst: &'a str,
    pub serial: u32,
    pub exch: &'a str,
    pub name: &'a str,
    pub class: &'a str,
    pub section: &'a str,
    pub grid: &'a str,
}

/// Why a template could not be used.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// `{...}` names no field; the byte offset of the brace.
    UnknownField(usize),
    /// A `{` without its `}`, or a lone `}`.
    Brace(usize),
    /// The field at this offset is empty in the context.
    Empty(usize),
    /// A character the keyer cannot send, at this offset of the output.
    NotSendable(usize),
    /// The result does not fit.
    TooLong,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Field {
    MyCall,
    Call,
    Rst,
    Nr,
    Exch,
    Name,
    Class,
    Sect,
    Grid,
}

fn field(name: &[u8]) -> Option<Field> {
    // Field names in any case.
    let mut up = [0u8; 8];
    if name.len() > up.len() {
        return None;
    }
    for (d, c) in up.iter_mut().zip(name) {
        *d = c.to_ascii_uppercase();
    }
    Some(match up.get(..name.len())? {
        b"MYCALL" => Field::MyCall,
        b"CALL" => Field::Call,
        b"RST" => Field::Rst,
        b"NR" => Field::Nr,
        b"EXCH" => Field::Exch,
        b"NAME" => Field::Name,
        b"CLASS" => Field::Class,
        b"SECT" => Field::Sect,
        b"GRID" => Field::Grid,
        _ => return None,
    })
}

const FULL_CUT: &[u8; 10] = b"TAUV4E6BDN";

fn cut(d: u8, how: Cut) -> u8 {
    match (how, d) {
        (Cut::None, _) => d,
        (Cut::ZeroNine, b'0') => b'T',
        (Cut::ZeroNine, b'9') => b'N',
        (Cut::ZeroNine, _) => d,
        (Cut::All, b'0'..=b'9') => FULL_CUT.get((d - b'0') as usize).copied().unwrap_or(d),
        (Cut::All, _) => d,
    }
}

struct Out<'a> {
    b: &'a mut [u8],
    n: usize,
}

impl Out<'_> {
    fn put(&mut self, c: u8) -> Result<(), Error> {
        *self.b.get_mut(self.n).ok_or(Error::TooLong)? = c;
        self.n += 1;
        Ok(())
    }
}

/// Check a template's braces and field names (not the fields' values).
pub fn check(template: &str) -> Result<(), Error> {
    let t = template.as_bytes();
    let mut i = 0;
    while let Some(&c) = t.get(i) {
        match c {
            b'{' if t.get(i + 1) == Some(&b'{') => i += 2,
            b'}' if t.get(i + 1) == Some(&b'}') => i += 2,
            b'{' => {
                let end = t
                    .get(i + 1..)
                    .and_then(|r| r.iter().position(|&c| c == b'}'))
                    .ok_or(Error::Brace(i))?;
                let name = t.get(i + 1..i + 1 + end).ok_or(Error::Brace(i))?;
                field(name).ok_or(Error::UnknownField(i))?;
                i += end + 2;
            }
            b'}' => return Err(Error::Brace(i)),
            _ => i += 1,
        }
    }
    Ok(())
}

/// Fill in a template; returns the length written to `out` (upper case,
/// spaces collapsed, ends trimmed).
pub fn expand(template: &str, ctx: &Context, how: Cut, out: &mut [u8]) -> Result<usize, Error> {
    check(template)?;
    let t = template.as_bytes();
    let mut o = Out { b: out, n: 0 };
    let mut i = 0;
    let mut serial = [0u8; 10];
    while let Some(&c) = t.get(i) {
        if (c == b'{' || c == b'}') && t.get(i + 1) == Some(&c) {
            o.put(c)?;
            i += 2;
            continue;
        }
        if c != b'{' {
            o.put(c.to_ascii_uppercase())?;
            i += 1;
            continue;
        }
        let end = t
            .get(i + 1..)
            .and_then(|r| r.iter().position(|&c| c == b'}'))
            .ok_or(Error::Brace(i))?;
        let f = t
            .get(i + 1..i + 1 + end)
            .and_then(field)
            .ok_or(Error::UnknownField(i))?;
        let at = i;
        i += end + 2;
        let (text, cut_it): (&[u8], bool) = match f {
            Field::MyCall => (ctx.mycall.as_bytes(), false),
            Field::Call => (ctx.call.as_bytes(), false),
            Field::Rst => (ctx.rst.as_bytes(), true),
            Field::Exch => (ctx.exch.as_bytes(), false),
            Field::Name => (ctx.name.as_bytes(), false),
            Field::Class => (ctx.class.as_bytes(), false),
            Field::Sect => (ctx.section.as_bytes(), false),
            Field::Grid => (ctx.grid.as_bytes(), false),
            Field::Nr => {
                // At least three digits: 001.
                let mut v = ctx.serial;
                let mut k = serial.len();
                while k > 0 && (v > 0 || serial.len() - k < 3) {
                    k -= 1;
                    if let Some(s) = serial.get_mut(k) {
                        *s = b'0' + (v % 10) as u8;
                    }
                    v /= 10;
                }
                (serial.get(k..).unwrap_or(&[]), true)
            }
        };
        let text = trim(text);
        if text.is_empty() {
            return Err(Error::Empty(at));
        }
        for &b in text {
            let b = b.to_ascii_uppercase();
            o.put(if cut_it { cut(b, how) } else { b })?;
        }
    }
    let n = tidy(o.b.get_mut(..o.n).ok_or(Error::TooLong)?);
    // Every character must be one the keyer knows (prosigns as <AR>).
    let s = o.b.get(..n).ok_or(Error::TooLong)?;
    let mut k = 0;
    while let Some(&c) = s.get(k) {
        if c == b'<' {
            let close = s
                .get(k..)
                .and_then(|r| r.iter().position(|&c| c == b'>'))
                .ok_or(Error::NotSendable(k))?;
            let name = s
                .get(k + 1..k + close)
                .and_then(|n| core::str::from_utf8(n).ok())
                .ok_or(Error::NotSendable(k))?;
            cw::morse::prosign(name).ok_or(Error::NotSendable(k))?;
            k += close + 1;
            continue;
        }
        if c != b' ' && cw::morse::code_of(c as char).is_none() {
            return Err(Error::NotSendable(k));
        }
        k += 1;
    }
    Ok(n)
}

fn trim(s: &[u8]) -> &[u8] {
    let a = s.iter().position(|&c| c != b' ').unwrap_or(s.len());
    let b = s.iter().rposition(|&c| c != b' ').map_or(a, |p| p + 1);
    s.get(a..b).unwrap_or(&[])
}

/// Collapse runs of spaces and trim the ends in place; the new length.
fn tidy(s: &mut [u8]) -> usize {
    let mut w = 0;
    let mut space = true;
    for r in 0..s.len() {
        let c = s.get(r).copied().unwrap_or(b' ');
        if c == b' ' {
            if space {
                continue;
            }
            space = true;
        } else {
            space = false;
        }
        if let Some(d) = s.get_mut(w) {
            *d = c;
        }
        w += 1;
    }
    if w > 0 && s.get(w - 1) == Some(&b' ') {
        w -= 1;
    }
    w
}

/// The memories (F1..F8).
pub struct Memories {
    text: [[u8; MEM_LEN]; MEMS],
    len: [u8; MEMS],
}

impl Default for Memories {
    fn default() -> Self {
        Self::new()
    }
}

impl Memories {
    pub const fn new() -> Self {
        Memories {
            text: [[0; MEM_LEN]; MEMS],
            len: [0; MEMS],
        }
    }

    /// The usual contest set: CQ, exchange, TU, my call, repeat, his call,
    /// QRZ, AGN.
    pub fn contest_defaults() -> Self {
        let mut m = Memories::new();
        let set = [
            "CQ TEST {MYCALL} {MYCALL} TEST",
            "{CALL} 5NN {NR}",
            "TU {MYCALL} TEST",
            "{MYCALL}",
            "{NR} {NR}",
            "{CALL}",
            "QRZ?",
            "AGN?",
        ];
        for (i, t) in set.iter().enumerate() {
            // The defaults are checked by the tests.
            let _ = m.set(i, t);
        }
        m
    }

    /// Store a template (checked first).
    pub fn set(&mut self, i: usize, template: &str) -> Result<(), Error> {
        if template.len() > MEM_LEN {
            return Err(Error::TooLong);
        }
        check(template)?;
        let (Some(dst), Some(l)) = (self.text.get_mut(i), self.len.get_mut(i)) else {
            return Err(Error::TooLong);
        };
        dst.get_mut(..template.len())
            .ok_or(Error::TooLong)?
            .copy_from_slice(template.as_bytes());
        *l = template.len() as u8;
        Ok(())
    }

    /// A stored template ("" if empty or out of range).
    pub fn get(&self, i: usize) -> &str {
        let (Some(t), Some(&l)) = (self.text.get(i), self.len.get(i)) else {
            return "";
        };
        t.get(..l as usize)
            .and_then(|b| core::str::from_utf8(b).ok())
            .unwrap_or("")
    }

    /// Fill in memory `i`.
    pub fn expand(
        &self,
        i: usize,
        ctx: &Context,
        how: Cut,
        out: &mut [u8],
    ) -> Result<usize, Error> {
        expand(self.get(i), ctx, how, out)
    }
}
