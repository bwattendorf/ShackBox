//! MarsChat's 6-bit characters to text.
//!
//! What the codes mean, as far as the document gives a rule for it:
//!
//! - 0 ends the fragment's text; what follows is padding.
//! - 1 to 26 are the letters A to Z in order, 27 to 36 the digits 0 to 9,
//!   37 a space. Upper case only.
//! - 62 is an escape: the next code picks a phrase from a fixed table
//!   (indices 0 to 15; others are to be ignored).
//! - 60, 61 and 63 are reserved (63 as the first code of a frame in clear
//!   means a later protocol version: [`crate::frame::Class::Later`]).
//! - With the frame's Cyrillic flag set, the letters are shown as the
//!   Cyrillic letters on the same keys of the traditional Bulgarian
//!   phonetic keyboard (Q is Я, W is В, and so on); digits and space are
//!   unchanged.
//!
//! Not given by any rule, only listed, so not here (see docs/MARSCHAT.md):
//! which punctuation mark each of codes 38 to 59 is, the sixteen phrases,
//! and which four Cyrillic letters codes 52 to 55 become. They are shown
//! as `{38}` and `{P2}` (braces are not in MarsChat's character set, so
//! these cannot be mistaken for sent text).

/// What one code is.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Sym {
    /// End of this fragment's text.
    End,
    /// The next code is a phrase number.
    Escape,
    /// A letter, digit or space (ASCII).
    Char(u8),
    /// A punctuation code whose character we do not have (38..=59).
    Unknown(u8),
    /// 60, 61, 63: nothing to show.
    Reserved,
}

pub fn sym(code: u8) -> Sym {
    match code & 0x3F {
        0 => Sym::End,
        c @ 1..=26 => Sym::Char(b'A' + c - 1),
        c @ 27..=36 => Sym::Char(b'0' + c - 27),
        37 => Sym::Char(b' '),
        62 => Sym::Escape,
        c @ 38..=59 => Sym::Unknown(c),
        _ => Sym::Reserved,
    }
}

/// The letter on the same key of the traditional Bulgarian phonetic
/// layout as Latin `c` (A..=Z), or `None`.
pub fn cyrillic(c: u8) -> Option<char> {
    const KEYS: [char; 26] = [
        'А', 'Б', 'Ц', 'Д', 'Е', 'Ф', 'Г', 'Х', 'И', 'Й', 'К', 'Л', 'М', 'Н', 'О', 'П', 'Я', 'Р',
        'С', 'Т', 'У', 'Ж', 'В', 'Ь', 'Ъ', 'З',
    ];
    c.checked_sub(b'A')
        .and_then(|i| KEYS.get(i as usize))
        .copied()
}

/// Text in a fixed buffer, UTF-8, cut short (never mid-character) when
/// full.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Text<const N: usize> {
    buf: [u8; N],
    len: usize,
    /// Something did not fit.
    pub cut: bool,
}

impl<const N: usize> Text<N> {
    pub const fn new() -> Self {
        Text {
            buf: [0; N],
            len: 0,
            cut: false,
        }
    }

    pub fn as_str(&self) -> &str {
        core::str::from_utf8(&self.buf[..self.len]).unwrap_or("")
    }

    pub fn as_bytes(&self) -> &[u8] {
        &self.buf[..self.len]
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn push(&mut self, c: char) {
        let mut b = [0u8; 4];
        self.push_str(c.encode_utf8(&mut b));
    }

    pub fn push_str(&mut self, s: &str) {
        if self.cut {
            return;
        }
        if self.len + s.len() > N {
            self.cut = true;
            return;
        }
        self.buf[self.len..self.len + s.len()].copy_from_slice(s.as_bytes());
        self.len += s.len();
    }

    /// `n` in decimal.
    pub fn push_num(&mut self, n: u32) {
        let mut d = [0u8; 10];
        let mut k = d.len();
        let mut v = n;
        loop {
            k -= 1;
            d[k] = b'0' + (v % 10) as u8;
            v /= 10;
            if v == 0 {
                break;
            }
        }
        self.push_str(core::str::from_utf8(&d[k..]).unwrap_or(""));
    }
}

impl<const N: usize> Default for Text<N> {
    fn default() -> Self {
        Self::new()
    }
}

/// One fragment's five codes to text, added to `out`. `cyrillic_flag` is
/// the frame's flag; with `show_cyrillic` false the letters stay Latin
/// whatever the flag (for a screen without Cyrillic glyphs).
pub fn render<const N: usize>(
    codes: &[u8; 5],
    cyrillic_flag: bool,
    show_cyrillic: bool,
    out: &mut Text<N>,
) {
    let mut i = 0;
    while i < codes.len() {
        match sym(codes[i]) {
            Sym::End => break,
            Sym::Escape => {
                // The phrase number is the next code. An escape as the last
                // code has no number in this frame: the document does not
                // say it carries over, so it is dropped.
                if let Some(&p) = codes.get(i + 1) {
                    if p < 16 {
                        out.push_str("{P");
                        out.push_num(p as u32);
                        out.push('}');
                    }
                }
                i += 2;
                continue;
            }
            Sym::Char(c) => match cyrillic(c) {
                Some(k) if cyrillic_flag && show_cyrillic => out.push(k),
                _ => out.push(c as char),
            },
            Sym::Unknown(c) => {
                out.push('{');
                out.push_num(c as u32);
                out.push('}');
            }
            Sym::Reserved => {}
        }
        i += 1;
    }
}
