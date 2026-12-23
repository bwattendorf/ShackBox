//! Frequencies in APRS packets, for "QSY from beacons": WB4APR's APRS
//! frequency spec (AFRS, www.aprs.org/info/freqspec.txt, 30 Sep 2019).
//!
//! - In a position or object comment: `FFF.FFFMHz` or `FFF.FF MHz` in the
//!   first 10 bytes (after any 7-byte data extension such as `CSE/SPD`,
//!   `PHGphgd`, `DFSshgd`, `RNGrrrr` and an optional `/` or space), then
//!   optional fields: tone `Tnnn`/`Cnnn` (CTCSS, tenths dropped), `Dnnn`
//!   (DCS), `1750`, `Toff` (lower case first letter: narrow), offset
//!   `+xxx`/`-xxx` in 10 kHz (`-000` forced simplex), range `Rnnm`/`Rnnk`,
//!   an alternate receive frequency `FFF.FFFrx`, and `D-STAR` with an
//!   optional `>CALLSN A` access repeater. Microwave forms: `A96.000MHz`
//!   (letters A-O, see [`MICROWAVE`]) and `__1.296GHz`.
//! - A frequency object: the object name is `FFF.FF` or `FFF.FFF` followed
//!   by ID characters (`146.94-ab`, `147.105xy`); then the comment starts
//!   straight away with the tone and offset; a frequency in the comment is
//!   the crossband / split receive frequency.
//! - A status text starting with the frequency (`>FFF.FFFMHz Tnnn ...`).
//! - A message `QSY FFF.FFFMHz` with `!` (now), `?` (unless refused) or
//!   `.` (when the user presses TUNE). The spec calls this format not yet
//!   fixed.
//!
//! This only reads: the receiving radio decides whether to tune, and a QSY
//! never changes anything about transmitting.

use crate::parse::Packet;

/// Microwave letter prefixes: `A96.000MHz` is 1296 MHz. Base MHz for each
/// letter, from the examples in the spec (A96 = 1296, B20 = 2320, ...).
pub const MICROWAVE: [(u8, u32); 15] = [
    (b'A', 1200),
    (b'B', 2300),
    (b'C', 2400),
    (b'D', 3400),
    (b'E', 5600),
    (b'F', 5700),
    (b'G', 5800),
    (b'H', 10_100),
    (b'I', 10_200),
    (b'J', 10_300),
    (b'K', 10_400),
    (b'L', 10_500),
    (b'M', 24_000),
    (b'N', 24_100),
    (b'O', 24_200),
];

/// The standard CTCSS tones in tenths of a Hz. The spec sends only the
/// whole hertz ("T107" for 107.2); each whole number belongs to one tone.
pub const CTCSS_DHZ: [u16; 50] = [
    670, 693, 719, 744, 770, 797, 825, 854, 885, 915, 948, 974, 1000, 1035, 1072, 1109, 1148, 1188,
    1230, 1273, 1318, 1365, 1413, 1462, 1514, 1567, 1598, 1622, 1655, 1679, 1713, 1738, 1773, 1799,
    1835, 1862, 1899, 1928, 1966, 1995, 2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541,
];

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Tone {
    None,
    /// CTCSS (`T` or `C`) in tenths of a Hz: the standard tone whose whole
    /// hertz were sent, or exactly the hertz sent if no standard tone fits.
    Ctcss(u16),
    /// DCS code as sent (3 digits).
    Dcs(u16),
    /// 1750 Hz tone burst.
    Burst1750,
    /// `Toff`: no tone.
    Off,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Range {
    pub value: u16,
    pub km: bool,
}

/// What a packet says about a frequency.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct FreqInfo {
    /// The station's operating (or the repeater's output) frequency, kHz.
    pub khz: u32,
    /// Alternate receive frequency (crossband or split), kHz.
    pub rx_khz: Option<u32>,
    pub tone: Tone,
    /// Narrow modulation (lower case tone letter).
    pub narrow: bool,
    /// Repeater offset in kHz; `None` = the region's standard offset,
    /// `Some(0)` = forced simplex.
    pub offset_khz: Option<i32>,
    pub range: Option<Range>,
    pub dstar: bool,
    /// D-STAR access repeater (8 characters, e.g. `W1ABC  B`).
    pub dstar_rpt: Option<[u8; 8]>,
}

impl FreqInfo {
    const fn at(khz: u32) -> Self {
        FreqInfo {
            khz,
            rx_khz: None,
            tone: Tone::None,
            narrow: false,
            offset_khz: None,
            range: None,
            dstar: false,
            dstar_rpt: None,
        }
    }
}

/// How a QSY message asks to change frequency.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Qsy {
    /// `!`: now.
    Now,
    /// `?`: unless the user says no.
    Ask,
    /// `.` (or nothing): when the user presses TUNE.
    Manual,
}

/// Where the frequency came from.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Source<'a> {
    /// A position report's comment.
    Comment,
    /// A frequency object, or an object with a frequency in its comment.
    Object {
        name: &'a [u8],
    },
    Status,
    /// A `QSY` message to `addressee`.
    QsyMessage {
        addressee: &'a [u8],
        mode: Qsy,
    },
}

fn digit(c: u8) -> Option<u32> {
    c.is_ascii_digit().then(|| u32::from(c - b'0'))
}

/// Digits, with leading spaces allowed (counted as 0).
fn num(s: &[u8]) -> Option<u32> {
    let mut v = 0u32;
    let mut seen = false;
    for &c in s {
        if c == b' ' && !seen {
            continue;
        }
        seen = true;
        v = v * 10 + digit(c)?;
    }
    seen.then_some(v)
}

/// The 10-byte frequency field: `FFF.FFFMHz`, `FFF.FF MHz`, `A96.000MHz`,
/// `__1.296GHz`. Returns kHz.
fn freq10(b: &[u8]) -> Option<u32> {
    let f = b.get(..10)?;
    let unit = f.get(7..10)?;
    let mhz = unit.eq_ignore_ascii_case(b"MHz");
    let ghz = unit.eq_ignore_ascii_case(b"GHz");
    if (!mhz && !ghz) || f.get(3) != Some(&b'.') {
        return None;
    }
    let int = f.get(..3)?;
    let frac = f.get(4..7)?;
    // Fraction: 3 digits, or 2 digits and a space.
    let frac_v = match frac {
        [a, b, b' '] => digit(*a)? * 100 + digit(*b)? * 10,
        [a, b, c] => digit(*a)? * 100 + digit(*b)? * 10 + digit(*c)?,
        _ => return None,
    };
    let int_v = match int.first() {
        Some(&l) if l.is_ascii_uppercase() && mhz => {
            let base = MICROWAVE.iter().find(|m| m.0 == l)?.1;
            base + num(int.get(1..)?)?
        }
        _ => num(int)?,
    };
    if ghz {
        // Wideband microwave, to the MHz.
        int_v.checked_mul(1_000_000)?.checked_add(frac_v * 1000)
    } else {
        int_v.checked_mul(1000)?.checked_add(frac_v)
    }
}

/// `FFF.FFFrx`: an alternate receive frequency.
fn rx_field(t: &[u8]) -> Option<u32> {
    if t.len() != 9 || !t.get(7..9)?.eq_ignore_ascii_case(b"rx") || t.get(3) != Some(&b'.') {
        return None;
    }
    let i = num(t.get(..3)?)?;
    let f = num(t.get(4..7)?)?;
    Some(i * 1000 + f)
}

fn tone_dhz(hz: u16) -> u16 {
    CTCSS_DHZ
        .iter()
        .copied()
        .find(|&t| t / 10 == hz)
        .unwrap_or(hz.saturating_mul(10))
}

/// One optional field; false if `t` is not one.
fn field(t: &[u8], fi: &mut FreqInfo) -> bool {
    match t {
        [l, rest @ ..] if rest.len() == 3 && matches!(l, b'T' | b't' | b'C' | b'c') => {
            if rest.eq_ignore_ascii_case(b"off") {
                fi.tone = Tone::Off;
            } else if let Some(v) = num(rest) {
                fi.tone = Tone::Ctcss(tone_dhz(v as u16));
            } else {
                return false;
            }
            fi.narrow = l.is_ascii_lowercase();
            true
        }
        [l, a, b, c]
            if matches!(l, b'D' | b'd') && [a, b, c].iter().all(|x| x.is_ascii_digit()) =>
        {
            fi.tone = Tone::Dcs(num(&[*a, *b, *c]).unwrap_or(0) as u16);
            fi.narrow = *l == b'd';
            true
        }
        [l, b'7', b'5', b'0'] if matches!(l, b'1' | b'l') => {
            fi.tone = Tone::Burst1750;
            fi.narrow = *l == b'l';
            true
        }
        [s, a, b, c] if matches!(s, b'+' | b'-') => match num(&[*a, *b, *c]) {
            Some(v) => {
                let khz = v as i32 * 10;
                fi.offset_khz = Some(if *s == b'-' { -khz } else { khz });
                true
            }
            None => false,
        },
        [b'R', d @ .., u] if !d.is_empty() && d.len() <= 4 && matches!(u, b'm' | b'k') => {
            match num(d) {
                Some(v) => {
                    fi.range = Some(Range {
                        value: v as u16,
                        km: *u == b'k',
                    });
                    true
                }
                None => false,
            }
        }
        _ => match rx_field(t) {
            Some(rx) => {
                fi.rx_khz = Some(rx);
                true
            }
            None => false,
        },
    }
}

/// The fields after the frequency (or, in a frequency object, the whole
/// comment). Stops at the first word that is not a field.
fn fields(mut b: &[u8], fi: &mut FreqInfo) {
    loop {
        while let Some((&b' ', rest)) = b.split_first() {
            b = rest;
        }
        if b.is_empty() {
            return;
        }
        if b.len() >= 6
            && b.get(..6)
                .is_some_and(|s| s.eq_ignore_ascii_case(b"D-STAR"))
        {
            fi.dstar = true;
            b = b.get(6..).unwrap_or(&[]);
            if let (Some(b'>'), Some(call)) = (b.first(), b.get(1..9)) {
                let mut r = [b' '; 8];
                r.copy_from_slice(call);
                fi.dstar_rpt = Some(r);
                b = b.get(9..).unwrap_or(&[]);
            }
            continue;
        }
        let end = b.iter().position(|&c| c == b' ').unwrap_or(b.len());
        let (word, rest) = b.split_at(end);
        if !field(word, fi) {
            return;
        }
        b = rest;
    }
}

/// Skip a 7-byte data extension and a following `/` or space.
fn skip_extension(c: &[u8]) -> &[u8] {
    let ext = match c.get(..7) {
        Some(e) => e,
        None => return c,
    };
    let is_cse = ext.get(3) == Some(&b'/')
        && ext
            .iter()
            .enumerate()
            .all(|(i, x)| i == 3 || x.is_ascii_digit() || *x == b'.' || *x == b' ');
    let is_tag = [b"PHG", b"DFS", b"RNG"].iter().any(|t| ext.starts_with(*t))
        && ext
            .get(3..)
            .is_some_and(|d| d.iter().all(|x| x.is_ascii_alphanumeric()));
    if !(is_cse || is_tag) {
        return c;
    }
    let rest = c.get(7..).unwrap_or(&[]);
    match rest.first() {
        Some(b'/') | Some(b' ') if freq10(rest.get(1..).unwrap_or(&[])).is_some() => {
            rest.get(1..).unwrap_or(&[])
        }
        _ => rest,
    }
}

/// A frequency in a position or object comment.
pub fn from_comment(c: &[u8]) -> Option<FreqInfo> {
    let mut c = skip_extension(c);
    // A Mic-E radio type byte (Kenwood ']' '>', Yaesu '`' '\'') or a
    // leading delimiter may come first.
    if freq10(c).is_none() && matches!(c.first(), Some(b']' | b'>' | b'`' | b'\'' | b' ' | b'/')) {
        c = c.get(1..).unwrap_or(&[]);
    }
    let khz = freq10(c)?;
    let mut fi = FreqInfo::at(khz);
    fields(c.get(10..).unwrap_or(&[]), &mut fi);
    Some(fi)
}

/// A frequency object name: `FFF.FF` or `FFF.FFF` then ID characters.
pub fn from_object_name(name: &[u8]) -> Option<u32> {
    if name.len() < 6 || name.get(3) != Some(&b'.') {
        return None;
    }
    let i = num(name.get(..3)?)?;
    let f2 = num(name.get(4..6)?)?;
    let third = name.get(6).and_then(|&c| digit(c));
    let khz = i * 1000 + f2 * 10 + third.unwrap_or(0);
    (khz > 0).then_some(khz)
}

/// What a parsed packet says about a frequency, if anything.
pub fn from_packet<'a>(p: &Packet<'a>) -> Option<(FreqInfo, Source<'a>)> {
    match *p {
        Packet::Position { comment, .. } => from_comment(comment).map(|f| (f, Source::Comment)),
        Packet::Object { name, comment, .. } => match from_object_name(name) {
            Some(khz) => {
                let mut fi = FreqInfo::at(khz);
                match from_comment(comment) {
                    // A frequency in the comment too: the receive side.
                    Some(c) => {
                        fi = c;
                        fi.rx_khz = Some(c.khz);
                        fi.khz = khz;
                    }
                    None => fields(skip_extension(comment), &mut fi),
                }
                Some((fi, Source::Object { name }))
            }
            None => from_comment(comment).map(|f| (f, Source::Object { name })),
        },
        Packet::Status { text } => {
            // An optional DDHHMMz timestamp first.
            let t = match text.get(..7) {
                Some(ts)
                    if ts.get(6) == Some(&b'z') && ts.iter().take(6).all(u8::is_ascii_digit) =>
                {
                    text.get(7..).unwrap_or(&[])
                }
                _ => text,
            };
            from_comment(t).map(|f| (f, Source::Status))
        }
        Packet::Message {
            addressee, text, ..
        } => qsy_message(text).map(|(fi, mode)| (fi, Source::QsyMessage { addressee, mode })),
        Packet::Other { .. } => None,
    }
}

/// `QSY FFF.FFFMHz[!?.] ...`
pub fn qsy_message(text: &[u8]) -> Option<(FreqInfo, Qsy)> {
    if !text.get(..4)?.eq_ignore_ascii_case(b"QSY ") {
        return None;
    }
    let rest = text.get(4..)?;
    let khz = freq10(rest)?;
    let (mode, after) = match rest.get(10) {
        Some(b'!') => (Qsy::Now, 11),
        Some(b'?') => (Qsy::Ask, 11),
        Some(b'.') => (Qsy::Manual, 11),
        _ => (Qsy::Manual, 10),
    };
    let mut fi = FreqInfo::at(khz);
    fields(rest.get(after..).unwrap_or(&[]), &mut fi);
    Some((fi, mode))
}
