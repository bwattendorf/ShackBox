//! The operator's net list: a small CSV file on the card.
//!
//! Nothing is preset: the operator writes the file (format in
//! `docs/EMERGENCY.md`). Example:
//!
//! ```text
//! # County ARES nets
//! name,freq_hz,mode,tone,offset_hz,schedule
//! ARES VHF,146940000,FM,100.0,-600000,Sun 2000 local
//! ARES SIMPLEX,146550000,FM,,,
//! HF STATE,3940000,LSB,,,Daily 1800 local
//! ```
//!
//! Rules (strict: the first problem is reported with its line number and
//! field, and nothing is loaded):
//!
//! - Lines are separated by LF or CR LF; a UTF-8 byte-order mark at the
//!   very start is skipped. Blank lines and lines starting with `#` are
//!   ignored. At most [`MAX_LINE`] bytes a line.
//! - The first other line is the header, exactly
//!   `name,freq_hz,mode,tone,offset_hz,schedule` (any letter case).
//! - Each net line has exactly six comma-separated fields. No quoting:
//!   a field may not contain a comma or a double quote. Spaces around a
//!   field are trimmed.
//! - `name`: 1 to 16 printable characters, unique (letter case ignored).
//! - `freq_hz`: whole hertz, 100000 to 1300000000. Whether the radio can
//!   tune it is the radio layer's business.
//! - `mode`: one of [`Mode`]'s names.
//! - `tone`: empty, or a CTCSS tone in hertz with one decimal, 60.0 to
//!   260.0 (only with FM or NFM).
//! - `offset_hz`: empty, or a repeater offset in whole hertz with a sign
//!   (`+600000`, `-5000000`), at most 100 MHz; not with AM, USB, LSB, CW
//!   or RTTY.
//! - `schedule`: empty or up to 32 printable characters, a note for the
//!   operator (not interpreted).
//! - At most `N` nets (the list's capacity).

use crate::text::{trim, Text, TextError};

/// Longest line accepted, in bytes (without the line end).
pub const MAX_LINE: usize = 160;

/// The header line, in this order.
pub const HEADER: [&str; 6] = ["name", "freq_hz", "mode", "tone", "offset_hz", "schedule"];

/// Modes a net can use.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Mode {
    Fm,
    Nfm,
    Am,
    Usb,
    Lsb,
    Cw,
    Rtty,
    /// D-STAR digital voice.
    Dv,
    Dmr,
    /// System Fusion (C4FM).
    Ysf,
    P25,
    Nxdn,
    M17,
    /// Packet (AX.25).
    Pkt,
}

impl Mode {
    pub const ALL: [Mode; 14] = [
        Mode::Fm,
        Mode::Nfm,
        Mode::Am,
        Mode::Usb,
        Mode::Lsb,
        Mode::Cw,
        Mode::Rtty,
        Mode::Dv,
        Mode::Dmr,
        Mode::Ysf,
        Mode::P25,
        Mode::Nxdn,
        Mode::M17,
        Mode::Pkt,
    ];

    /// The name used in the file (and in ADIF where it applies).
    pub fn name(self) -> &'static str {
        match self {
            Mode::Fm => "FM",
            Mode::Nfm => "NFM",
            Mode::Am => "AM",
            Mode::Usb => "USB",
            Mode::Lsb => "LSB",
            Mode::Cw => "CW",
            Mode::Rtty => "RTTY",
            Mode::Dv => "DV",
            Mode::Dmr => "DMR",
            Mode::Ysf => "YSF",
            Mode::P25 => "P25",
            Mode::Nxdn => "NXDN",
            Mode::M17 => "M17",
            Mode::Pkt => "PKT",
        }
    }

    pub fn parse(s: &[u8]) -> Option<Mode> {
        Mode::ALL
            .iter()
            .copied()
            .find(|m| m.name().as_bytes().eq_ignore_ascii_case(s))
    }

    /// Small code for the C interface (index in [`Mode::ALL`]).
    pub fn code(self) -> u8 {
        Mode::ALL.iter().position(|m| *m == self).unwrap_or(0) as u8
    }

    fn takes_tone(self) -> bool {
        matches!(self, Mode::Fm | Mode::Nfm)
    }

    fn takes_offset(self) -> bool {
        !matches!(
            self,
            Mode::Am | Mode::Usb | Mode::Lsb | Mode::Cw | Mode::Rtty
        )
    }
}

/// One net.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Net {
    pub name: Text<16>,
    pub freq_hz: u32,
    pub mode: Mode,
    /// CTCSS tone in tenths of a hertz (1000 = 100.0 Hz); 0 = none.
    pub tone_dhz: u16,
    /// Repeater offset in hertz; 0 = simplex.
    pub offset_hz: i32,
    pub schedule: Text<32>,
}

impl Net {
    const EMPTY: Net = Net {
        name: Text::new(),
        freq_hz: 0,
        mode: Mode::Fm,
        tone_dhz: 0,
        offset_hz: 0,
        schedule: Text::new(),
    };
}

/// What was wrong.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ErrorKind {
    /// The file has no header line.
    NoHeader,
    /// The header is not `name,freq_hz,mode,tone,offset_hz,schedule`.
    BadHeader,
    /// A line is longer than [`MAX_LINE`].
    LineTooLong,
    /// Not exactly six fields.
    FieldCount,
    /// A double quote (quoting is not supported).
    Quote,
    /// A field has characters outside printable ASCII.
    NotPrintable,
    /// Name empty or longer than 16.
    BadName,
    /// The same name twice.
    DuplicateName,
    /// Frequency not whole hertz in range.
    BadFrequency,
    BadMode,
    /// Tone not `NNN.N` in range.
    BadTone,
    /// A tone on a mode that has none.
    ToneNotAllowed,
    /// Offset not a signed whole number in range.
    BadOffset,
    /// An offset on a mode that has none.
    OffsetNotAllowed,
    /// Schedule longer than 32.
    BadSchedule,
    /// More nets than the list holds.
    TooManyNets,
}

/// The first problem in the file: 1-based line, and the 1-based field
/// (0 when the whole line is wrong).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Error {
    pub line: u32,
    pub field: u8,
    pub kind: ErrorKind,
}

/// A loaded net list of at most `N` nets.
#[derive(Clone, Debug)]
pub struct NetList<const N: usize> {
    nets: [Net; N],
    len: usize,
}

impl<const N: usize> Default for NetList<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> NetList<N> {
    pub const fn new() -> Self {
        NetList {
            nets: [Net::EMPTY; N],
            len: 0,
        }
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn get(&self, i: usize) -> Option<&Net> {
        self.nets[..self.len].get(i)
    }

    pub fn iter(&self) -> impl Iterator<Item = &Net> {
        self.nets[..self.len].iter()
    }

    /// Parse a whole file. On any error nothing is kept (the list is
    /// empty), so a half-read file is never used.
    pub fn load(&mut self, data: &[u8]) -> Result<usize, Error> {
        self.len = 0;
        let r = self.parse(data);
        if r.is_err() {
            self.len = 0;
        }
        r
    }

    fn parse(&mut self, data: &[u8]) -> Result<usize, Error> {
        let data = data.strip_prefix(&[0xEF, 0xBB, 0xBF]).unwrap_or(data);
        let mut header_seen = false;
        let mut line_no = 0u32;
        for raw in data.split(|&b| b == b'\n') {
            line_no += 1;
            let line = raw.strip_suffix(b"\r").unwrap_or(raw);
            let err = |field: u8, kind| Error {
                line: line_no,
                field,
                kind,
            };
            if line.len() > MAX_LINE {
                return Err(err(0, ErrorKind::LineTooLong));
            }
            let t = trim(line);
            if t.is_empty() || t.starts_with(b"#") {
                continue;
            }
            if line.contains(&b'"') {
                return Err(err(0, ErrorKind::Quote));
            }
            let mut fields: [&[u8]; 6] = [&[]; 6];
            let mut n = 0usize;
            for f in line.split(|&b| b == b',') {
                if let Some(slot) = fields.get_mut(n) {
                    *slot = trim(f);
                }
                n += 1;
            }
            if n != 6 {
                return Err(err(0, ErrorKind::FieldCount));
            }
            if let Some(i) = fields
                .iter()
                .position(|f| !f.iter().all(|b| (0x20..=0x7E).contains(b)))
            {
                return Err(err(i as u8 + 1, ErrorKind::NotPrintable));
            }
            if !header_seen {
                let ok = fields
                    .iter()
                    .zip(HEADER.iter())
                    .all(|(f, h)| f.eq_ignore_ascii_case(h.as_bytes()));
                if !ok {
                    return Err(err(0, ErrorKind::BadHeader));
                }
                header_seen = true;
                continue;
            }
            let net = parse_net(&fields).map_err(|(f, k)| err(f, k))?;
            if self
                .iter()
                .any(|x| x.name.as_bytes().eq_ignore_ascii_case(net.name.as_bytes()))
            {
                return Err(err(1, ErrorKind::DuplicateName));
            }
            match self.nets.get_mut(self.len) {
                Some(slot) => {
                    *slot = net;
                    self.len += 1;
                }
                None => return Err(err(0, ErrorKind::TooManyNets)),
            }
        }
        if !header_seen {
            return Err(Error {
                line: line_no.max(1),
                field: 0,
                kind: ErrorKind::NoHeader,
            });
        }
        Ok(self.len)
    }
}

fn parse_net(f: &[&[u8]; 6]) -> Result<Net, (u8, ErrorKind)> {
    let mut net = Net::EMPTY;
    if f[0].is_empty() || net.name.try_set(f[0]).is_err() {
        return Err((1, ErrorKind::BadName));
    }
    net.freq_hz = match digits(f[1]) {
        Some(hz) if (100_000..=1_300_000_000).contains(&hz) => hz as u32,
        _ => return Err((2, ErrorKind::BadFrequency)),
    };
    net.mode = Mode::parse(f[2]).ok_or((3, ErrorKind::BadMode))?;
    if !f[3].is_empty() {
        if !net.mode.takes_tone() {
            return Err((4, ErrorKind::ToneNotAllowed));
        }
        net.tone_dhz = parse_tone(f[3]).ok_or((4, ErrorKind::BadTone))?;
    }
    if !f[4].is_empty() {
        if !net.mode.takes_offset() {
            return Err((5, ErrorKind::OffsetNotAllowed));
        }
        net.offset_hz = parse_offset(f[4]).ok_or((5, ErrorKind::BadOffset))?;
    }
    match net.schedule.try_set(f[5]) {
        Ok(()) => {}
        Err(TextError::TooLong | TextError::NotPrintable) => {
            return Err((6, ErrorKind::BadSchedule))
        }
    }
    Ok(net)
}

/// A run of 1 to 10 digits as a number.
fn digits(s: &[u8]) -> Option<u64> {
    if s.is_empty() || s.len() > 10 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(s.iter().fold(0u64, |n, b| n * 10 + u64::from(b - b'0')))
}

/// `NNN.N` (one decimal, required) in 60.0..=260.0, as tenths.
fn parse_tone(s: &[u8]) -> Option<u16> {
    let dot = s.iter().position(|&b| b == b'.')?;
    let (whole, frac) = (s.get(..dot)?, s.get(dot + 1..)?);
    if whole.len() > 3 || frac.len() != 1 {
        return None;
    }
    let v = digits(whole)? * 10 + digits(frac)?;
    (600..=2600).contains(&v).then_some(v as u16)
}

/// `+N` or `-N` (or `0`), whole hertz, |N| <= 100 MHz.
fn parse_offset(s: &[u8]) -> Option<i32> {
    let (neg, body) = match s {
        [b'+', rest @ ..] => (false, rest),
        [b'-', rest @ ..] => (true, rest),
        _ if s == b"0" => (false, s),
        _ => return None,
    };
    let v = digits(body)?;
    if v > 100_000_000 {
        return None;
    }
    let v = v as i32;
    Some(if neg { -v } else { v })
}

#[cfg(test)]
mod tests {
    use super::*;

    const GOOD: &[u8] = b"\xEF\xBB\xBF# made-up nets for the test\r\n\
name,freq_hz,mode,tone,offset_hz,schedule\r\n\
\r\n\
TEST VHF,146940000,FM,100.0,-600000,Sun 2000 local\r\n\
  TEST SIMPLEX , 146550000 , fm ,,,\r\n\
# a comment in the middle\n\
TEST HF,3940000,LSB,,,Daily 1800 local\n\
TEST DSTAR,145670000,DV,,0,\n";

    fn load<const N: usize>(d: &[u8]) -> Result<NetList<N>, Error> {
        let mut l = NetList::<N>::new();
        l.load(d).map(|_| l)
    }

    #[test]
    fn good_file_loads_every_field() {
        let l = match load::<8>(GOOD) {
            Ok(l) => l,
            Err(e) => panic!("{e:?}"),
        };
        assert_eq!(l.len(), 4);
        let n0 = l.get(0).copied();
        assert_eq!(n0.map(|n| n.freq_hz), Some(146_940_000));
        assert_eq!(n0.map(|n| n.tone_dhz), Some(1000));
        assert_eq!(n0.map(|n| n.offset_hz), Some(-600_000));
        assert_eq!(n0.map(|n| n.schedule), {
            let mut t = Text::new();
            assert!(t.try_set(b"Sun 2000 local").is_ok());
            Some(t)
        });
        let n1 = l.get(1).copied();
        assert_eq!(n1.map(|n| n.name.as_str() == "TEST SIMPLEX"), Some(true));
        assert_eq!(n1.map(|n| n.mode), Some(Mode::Fm));
        assert_eq!(n1.map(|n| (n.tone_dhz, n.offset_hz)), Some((0, 0)));
        assert_eq!(l.get(2).map(|n| n.mode), Some(Mode::Lsb));
        assert_eq!(l.get(3).map(|n| n.mode), Some(Mode::Dv));
    }

    /// Each broken line is reported with its own line number and field.
    #[test]
    fn errors_name_line_and_field() {
        let hdr = "name,freq_hz,mode,tone,offset_hz,schedule\n";
        let ok = "A,146520000,FM,,,\n";
        let cases: &[(&str, ErrorKind, u8)] = &[
            ("B,146520000,FM,,\n", ErrorKind::FieldCount, 0),
            ("B,146520000,FM,,,,\n", ErrorKind::FieldCount, 0),
            (",146520000,FM,,,\n", ErrorKind::BadName, 1),
            ("ABCDEFGHIJKLMNOPQ,146520000,FM,,,\n", ErrorKind::BadName, 1),
            ("a,146520000,FM,,,\n", ErrorKind::DuplicateName, 1),
            ("B,146.52,FM,,,\n", ErrorKind::BadFrequency, 2),
            ("B,99999,FM,,,\n", ErrorKind::BadFrequency, 2),
            ("B,1300000001,FM,,,\n", ErrorKind::BadFrequency, 2),
            ("B,,FM,,,\n", ErrorKind::BadFrequency, 2),
            ("B,146520000,WFM,,,\n", ErrorKind::BadMode, 3),
            ("B,146520000,FM,100,,\n", ErrorKind::BadTone, 4),
            ("B,146520000,FM,100.00,,\n", ErrorKind::BadTone, 4),
            ("B,146520000,FM,59.9,,\n", ErrorKind::BadTone, 4),
            ("B,146520000,FM,260.1,,\n", ErrorKind::BadTone, 4),
            ("B,146520000,DMR,100.0,,\n", ErrorKind::ToneNotAllowed, 4),
            ("B,146520000,FM,,600000,\n", ErrorKind::BadOffset, 5),
            ("B,146520000,FM,,+100000001,\n", ErrorKind::BadOffset, 5),
            ("B,146520000,FM,,-6e5,\n", ErrorKind::BadOffset, 5),
            ("B,7200000,LSB,,-600000,\n", ErrorKind::OffsetNotAllowed, 5),
            (
                "B,146520000,FM,,,this note is far too long for the field\n",
                ErrorKind::BadSchedule,
                6,
            ),
            ("B,146520000,FM,,,\"quoted\"\n", ErrorKind::Quote, 0),
            ("B,146520000,FM,,,café\n", ErrorKind::NotPrintable, 6),
        ];
        for (bad, kind, field) in cases {
            // Line 1 comment, 2 header, 3 good, 4 blank, 5 the bad line.
            let file = format!("# x\n{hdr}{ok}\n{bad}{ok}");
            let mut l = NetList::<8>::new();
            let r = l.load(file.as_bytes());
            assert_eq!(
                r,
                Err(Error {
                    line: 5,
                    field: *field,
                    kind: *kind
                }),
                "line {bad:?}"
            );
            assert!(l.is_empty(), "nothing kept after an error");
        }
    }

    #[test]
    fn header_problems() {
        assert_eq!(
            load::<4>(b"").err(),
            Some(Error {
                line: 1,
                field: 0,
                kind: ErrorKind::NoHeader
            })
        );
        assert_eq!(
            load::<4>(b"# only comments\n\n").err().map(|e| e.kind),
            Some(ErrorKind::NoHeader)
        );
        assert_eq!(
            load::<4>(b"\nname,freq,mode,tone,offset_hz,schedule\n").err(),
            Some(Error {
                line: 2,
                field: 0,
                kind: ErrorKind::BadHeader
            })
        );
        // A net line where the header should be is a header error.
        assert_eq!(
            load::<4>(b"A,146520000,FM,,,\n").err().map(|e| e.kind),
            Some(ErrorKind::BadHeader)
        );
        // Header only: an empty list, not an error (nothing preset).
        assert_eq!(
            load::<4>(b"NAME,FREQ_HZ,MODE,TONE,OFFSET_HZ,SCHEDULE").map(|l| l.len()),
            Ok(0)
        );
    }

    #[test]
    fn too_many_and_too_long() {
        let mut f = String::from("name,freq_hz,mode,tone,offset_hz,schedule\n");
        for i in 0..3 {
            f.push_str(&format!("N{i},14{i}000000,FM,,,\n"));
        }
        assert_eq!(load::<3>(f.as_bytes()).map(|l| l.len()), Ok(3));
        f.push_str("N9,147000000,FM,,,\n");
        assert_eq!(
            load::<3>(f.as_bytes()).err(),
            Some(Error {
                line: 5,
                field: 0,
                kind: ErrorKind::TooManyNets
            })
        );
        let long = format!(
            "name,freq_hz,mode,tone,offset_hz,schedule\nA,146520000,FM,,,{}\n",
            "x".repeat(MAX_LINE)
        );
        assert_eq!(
            load::<3>(long.as_bytes()).err().map(|e| (e.line, e.kind)),
            Some((2, ErrorKind::LineTooLong))
        );
    }

    #[test]
    fn every_mode_name_round_trips() {
        for m in Mode::ALL {
            assert_eq!(Mode::parse(m.name().as_bytes()), Some(m));
            assert_eq!(Mode::ALL[m.code() as usize], m);
        }
    }

    /// Any single byte changed in a good file either still loads or gives
    /// an error on a real line; never a panic, never a partial list.
    #[test]
    fn single_byte_changes_never_panic() {
        let mut buf = GOOD.to_vec();
        let lines = GOOD.iter().filter(|&&b| b == b'\n').count() as u32 + 1;
        for i in 0..buf.len() {
            let keep = buf[i];
            for v in [0u8, b',', b'"', b'\n', b'9', b'-', 0xFF] {
                buf[i] = v;
                let mut l = NetList::<8>::new();
                match l.load(&buf) {
                    Ok(n) => assert_eq!(n, l.len()),
                    Err(e) => {
                        assert!(e.line >= 1 && e.line <= lines + 1, "{e:?}");
                        assert!(l.is_empty());
                    }
                }
            }
            buf[i] = keep;
        }
    }
}
