//! CHIRP's generic CSV into ShackBox's memory channels.
//!
//! The format comes only from CHIRP's public documentation (the CSV HowTo
//! and the "Memory Editor Columns" and "Developers: Tone Modes" wiki pages
//! on chirpmyradio.com; docs/PROVENANCE.md). CHIRP's source is GPL and is
//! not read.
//!
//! - [`Reader`] takes the file a few bytes at a time (as it comes off the
//!   card) and gives one [`Row`] each time a row ends: imported, imported
//!   receive-only, or skipped, with its line number and the reason. It is
//!   about 1.3 kB and holds no file.
//! - [`convert`] runs a whole file held in memory and writes the two card
//!   files: `MEMORY.CSV` (CH,FREQUENCY,MODE,NAME, exactly the firmware's
//!   existing format, so every build reads it) and `MEMEXT.CSV`, a side
//!   table with what a memory channel does not hold yet (duplex, offset,
//!   tone and DCS squelch, scan skip, narrow FM, receive-only mark,
//!   comment). Every buffer is the caller's.
//! - [`write_memory_line`], [`write_ext_line`], [`parse_ext_line`]: one
//!   line of each file, for a firmware that keeps the channels itself.
//!
//! Transmit: a channel whose receive or transmit frequency is outside the
//! radio's amateur bands ([`bands::Bands`]), whose duplex is `off`, or
//! whose mode cannot transmit (WFM) is imported RECEIVE-ONLY, with the
//! reason. Nothing here changes Transmit, Max TX Power, PTT or band
//! limits, and nothing here keys anything; tx_guard still decides at every
//! key-up.
//!
//! `no_std`, no allocation, never panics on any input.
#![no_std]

pub mod bands;
pub mod dstar;

use bands::Bands;

/// Memory channels 1..=MEM_N (the firmware's MEM_N).
pub const MEM_N: u8 = 100;
/// Bytes of a name kept (the firmware's MEM_NAME).
pub const NAME_LEN: usize = 16;
/// Bytes of a comment kept in MEMEXT.CSV.
pub const COMMENT_LEN: usize = 32;
/// Bytes kept of one CSV field; a longer value is cut (name, comment) or
/// refused (any other column).
pub const FIELD: usize = 40;
/// Header columns looked at; more are ignored.
pub const MAX_COLS: usize = 48;
/// The longest MEMORY.CSV line written (CRLF included).
pub const MEM_LINE_MAX: usize = 48;
/// The longest MEMEXT.CSV line written (CRLF included).
pub const EXT_LINE_MAX: usize = 140;

/// MEMORY.CSV's header lines, as written.
pub const MEM_HEADER: &str =
    "# ShackBox memory channels, imported from CHIRP: CH,FREQUENCY (MHz),MODE,NAME\r\n\
CH,FREQUENCY,MODE,NAME\r\n";
/// MEMEXT.CSV's header lines, as written (docs/cloud/chirp-import.md).
pub const EXT_HEADER: &str =
    "# ShackBox memory channel extras: a line counts only if CH and FREQUENCY match MEMORY.CSV\r\n\
CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT\r\n";
/// Bytes enough for a whole MEMORY.CSV of MEM_N channels.
pub const MEM_TEXT_MAX: usize = MEM_HEADER.len() + MEM_N as usize * MEM_LINE_MAX;
/// Bytes enough for a whole MEMEXT.CSV of MEM_N channels.
pub const EXT_TEXT_MAX: usize = EXT_HEADER.len() + MEM_N as usize * EXT_LINE_MAX;

// ------------------------------------------------------------------ values

/// The radio's modes, numbered as the firmware's RADIO_*.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Mode {
    Lsb = 0,
    Usb = 1,
    Cw = 2,
    CwR = 3,
    Rtty = 4,
    Am = 5,
    Fm = 6,
    Wfm = 7,
    Dv = 8,
    Dmr = 9,
    Ysf = 10,
    P25 = 11,
    M17 = 12,
    NxdnN = 13,
    Nxdn = 14,
}

const MODES: [(Mode, &str); 15] = [
    (Mode::Lsb, "LSB"),
    (Mode::Usb, "USB"),
    (Mode::Cw, "CW"),
    (Mode::CwR, "CW-R"),
    (Mode::Rtty, "RTTY"),
    (Mode::Am, "AM"),
    (Mode::Fm, "FM"),
    (Mode::Wfm, "WFM"),
    (Mode::Dv, "DV"),
    (Mode::Dmr, "DMR"),
    (Mode::Ysf, "YSF"),
    (Mode::P25, "P25"),
    (Mode::M17, "M17"),
    (Mode::NxdnN, "NXDN-N"),
    (Mode::Nxdn, "NXDN"),
];

impl Mode {
    /// The name MEMORY.CSV uses ("FM", "NXDN-N").
    pub fn name(self) -> &'static str {
        MODES
            .iter()
            .find(|(m, _)| *m == self)
            .map_or("?", |(_, n)| n)
    }

    /// From a RADIO_* number.
    pub fn from_code(c: u8) -> Option<Mode> {
        MODES.iter().find(|(m, _)| *m as u8 == c).map(|(m, _)| *m)
    }

    /// MEMORY.CSV's name, any case.
    pub fn parse_memory(s: &[u8]) -> Option<Mode> {
        MODES
            .iter()
            .find(|(_, n)| s.eq_ignore_ascii_case(n.as_bytes()))
            .map(|(m, _)| *m)
    }

    /// CHIRP's Mode (and the radio's own names, which the firmware's
    /// export writes for modes CHIRP has none for). `Some((mode, narrow))`;
    /// `None` for one the radio cannot use (Auto, DIG, CW-R, ...). Empty
    /// is FM, as CHIRP's default.
    pub fn parse_chirp(s: &[u8]) -> Option<(Mode, bool)> {
        if s.is_empty() {
            return Some((Mode::Fm, false));
        }
        if s.eq_ignore_ascii_case(b"NFM") {
            return Some((Mode::Fm, true));
        }
        if s.eq_ignore_ascii_case(b"DN") {
            return Some((Mode::Ysf, false));
        }
        match Mode::parse_memory(s) {
            // The radio cannot work CW-R yet (the firmware's radio_mode_ok).
            Some(Mode::CwR) | None => None,
            Some(m) => Some((m, false)),
        }
    }

    /// Can a channel in this mode ever transmit? (WFM is broadcast.)
    pub fn can_transmit(self) -> bool {
        self != Mode::Wfm
    }
}

/// CHIRP's Duplex.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Duplex {
    /// Blank: transmit on the receive frequency.
    Simplex = 0,
    /// `+`: transmit Offset above.
    Plus = 1,
    /// `-`: transmit Offset below.
    Minus = 2,
    /// `split`: Offset is the transmit frequency itself.
    Split = 3,
    /// `off`: never transmit on this channel.
    Off = 4,
}

impl Duplex {
    fn parse(s: &[u8]) -> Option<Duplex> {
        Some(match s {
            b"" => Duplex::Simplex,
            b"+" => Duplex::Plus,
            b"-" => Duplex::Minus,
            _ if s.eq_ignore_ascii_case(b"split") => Duplex::Split,
            _ if s.eq_ignore_ascii_case(b"off") => Duplex::Off,
            _ => return None,
        })
    }

    fn text(self) -> &'static str {
        match self {
            Duplex::Simplex => "",
            Duplex::Plus => "+",
            Duplex::Minus => "-",
            Duplex::Split => "split",
            Duplex::Off => "off",
        }
    }

    pub fn from_code(c: u8) -> Option<Duplex> {
        [
            Duplex::Simplex,
            Duplex::Plus,
            Duplex::Minus,
            Duplex::Split,
            Duplex::Off,
        ]
        .into_iter()
        .find(|d| *d as u8 == c)
    }
}

/// One direction's squelch signalling.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Sq {
    None,
    /// A CTCSS tone, tenths of a hertz (885 is 88.5 Hz), one of the 50.
    Tone(u16),
    /// A DCS code (9 bits, 0o023 is "023"), one of the 104; inverted or not.
    Dcs {
        code: u16,
        inverted: bool,
    },
}

/// CHIRP's Skip.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Skip {
    None = 0,
    /// `S`: left out of a scan.
    Skip = 1,
    /// `P`: a priority channel.
    Priority = 2,
}

impl Skip {
    fn parse(s: &[u8]) -> Option<Skip> {
        Some(match s {
            b"" => Skip::None,
            b"S" | b"s" => Skip::Skip,
            b"P" | b"p" => Skip::Priority,
            _ => return None,
        })
    }

    fn text(self) -> &'static str {
        match self {
            Skip::None => "",
            Skip::Skip => "S",
            Skip::Priority => "P",
        }
    }

    pub fn from_code(c: u8) -> Option<Skip> {
        [Skip::None, Skip::Skip, Skip::Priority]
            .into_iter()
            .find(|s| *s as u8 == c)
    }
}

/// Why a row was imported receive-only, or skipped. The numbers are the C
/// interface's SBX_CHIRP_WHY_*.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Why {
    /// Imported as asked.
    None = 0,
    // receive-only
    /// Duplex `off`.
    DuplexOff = 1,
    /// A mode that never transmits (WFM).
    ModeRxOnly = 2,
    /// The receive frequency is outside the amateur bands.
    RxOutsideBand = 3,
    /// The transmit frequency (after duplex and offset) is outside them.
    TxOutsideBand = 4,
    // skipped
    /// Location not a number 1..=100.
    Location = 10,
    /// A Location imported before (the first row counts).
    LocationRepeat = 11,
    /// Frequency missing or not a frequency.
    Frequency = 12,
    /// A frequency the receiver does not cover.
    NotCovered = 13,
    /// A mode the radio cannot use.
    Mode = 14,
    /// Not one of CHIRP's Duplex values.
    Duplex = 15,
    /// Offset missing or bad for `+`, `-`, `split`, or the transmit
    /// frequency below 0 or past 4294 MHz.
    Offset = 16,
    /// Not one of CHIRP's Tone values.
    ToneMode = 17,
    /// A tone that is not a number or not one of the 50 CTCSS tones.
    Tone = 18,
    /// A DCS code that is not one of the 104.
    Dcs = 19,
    /// DtcsPolarity not NN, NR, RN or RR.
    Polarity = 20,
    /// CrossMode missing or not one of CHIRP's.
    CrossMode = 21,
    /// Not one of CHIRP's Skip values.
    Skip = 22,
    /// No room left in the caller's channel buffer.
    Full = 23,
}

const WHYS: [(Why, &str); 19] = [
    (Why::None, ""),
    (Why::DuplexOff, "duplex off"),
    (Why::ModeRxOnly, "mode receive-only"),
    (Why::RxOutsideBand, "RX outside amateur bands"),
    (Why::TxOutsideBand, "TX outside amateur bands"),
    (Why::Location, "location"),
    (Why::LocationRepeat, "location again"),
    (Why::Frequency, "frequency"),
    (Why::NotCovered, "not receivable"),
    (Why::Mode, "mode"),
    (Why::Duplex, "duplex"),
    (Why::Offset, "offset"),
    (Why::ToneMode, "tone mode"),
    (Why::Tone, "tone"),
    (Why::Dcs, "DCS code"),
    (Why::Polarity, "DCS polarity"),
    (Why::CrossMode, "cross mode"),
    (Why::Skip, "skip"),
    (Why::Full, "no room"),
];

impl Why {
    /// Short text for the screen and log ("tone mode").
    pub fn text(self) -> &'static str {
        WHYS.iter()
            .find(|(w, _)| *w == self)
            .map_or("?", |(_, t)| t)
    }

    pub fn from_code(c: u8) -> Option<Why> {
        WHYS.iter().find(|(w, _)| *w as u8 == c).map(|(w, _)| *w)
    }

    /// A receive-only reason (1..=4)?
    pub fn is_rx_only(self) -> bool {
        matches!(
            self,
            Why::DuplexOff | Why::ModeRxOnly | Why::RxOutsideBand | Why::TxOutsideBand
        )
    }

    fn ext_text(self) -> &'static str {
        match self {
            Why::DuplexOff => "RXONLY:off",
            Why::ModeRxOnly => "RXONLY:mode",
            Why::RxOutsideBand => "RXONLY:rx-band",
            Why::TxOutsideBand => "RXONLY:tx-band",
            _ => "",
        }
    }
}

/// What became of a row.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Outcome {
    Imported = 0,
    RxOnly = 1,
    Skipped = 2,
}

/// What a row asked for that was dropped or cut (bits).
pub const DROP_NAME: u8 = 1 << 0;
pub const DROP_COMMENT: u8 = 1 << 1;
/// A D-STAR route (URCALL, RPT1CALL, RPT2CALL) the radio would not take or
/// on a channel not in DV, or a DVCODE not 0: not kept.
pub const DROP_DSTAR: u8 = 1 << 2;
/// A Power value: never imported (nothing in an import touches power).
pub const DROP_POWER: u8 = 1 << 3;

/// One imported channel.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Channel {
    /// 1..=MEM_N.
    pub ch: u8,
    pub rx_hz: u32,
    /// The transmit frequency; 0 for Duplex `off`.
    pub tx_hz: u32,
    pub duplex: Duplex,
    /// As CHIRP gave it: the shift for `+`/`-`, the transmit frequency for
    /// `split`, 0 otherwise.
    pub offset_hz: u32,
    pub mode: Mode,
    pub narrow: bool,
    pub tx_sq: Sq,
    pub rx_sq: Sq,
    pub skip: Skip,
    /// `Why::None`, or why it is receive-only.
    pub rx_only: Why,
    /// DROP_* bits.
    pub drops: u8,
    pub name: [u8; NAME_LEN],
    pub name_len: u8,
    pub comment: [u8; COMMENT_LEN],
    pub comment_len: u8,
    /// UR, RPT1 and RPT2 of a DV channel ([`dstar::take`]), each `NO_CALL`
    /// when not set; UR `NO_CALL` is no route kept at all.
    pub route: [dstar::Call; 3],
}

impl Channel {
    pub const EMPTY: Channel = Channel {
        ch: 0,
        rx_hz: 0,
        tx_hz: 0,
        duplex: Duplex::Simplex,
        offset_hz: 0,
        mode: Mode::Fm,
        narrow: false,
        tx_sq: Sq::None,
        rx_sq: Sq::None,
        skip: Skip::None,
        rx_only: Why::None,
        drops: 0,
        name: [0; NAME_LEN],
        name_len: 0,
        comment: [0; COMMENT_LEN],
        comment_len: 0,
        route: [dstar::NO_CALL; 3],
    };

    pub fn name(&self) -> &[u8] {
        self.name.get(..self.name_len as usize).unwrap_or(&[])
    }

    pub fn comment(&self) -> &[u8] {
        self.comment.get(..self.comment_len as usize).unwrap_or(&[])
    }

    /// Does MEMEXT.CSV need a line for it (anything besides MEMORY.CSV's
    /// frequency, mode and name)?
    pub fn has_extras(&self) -> bool {
        self.duplex != Duplex::Simplex
            || self.tx_sq != Sq::None
            || self.rx_sq != Sq::None
            || self.skip != Skip::None
            || self.narrow
            || self.rx_only != Why::None
            || self.comment_len != 0
            || self.route[0] != dstar::NO_CALL
    }
}

/// One row's report.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Report {
    /// The file's line the row starts on, from 1.
    pub line: u32,
    /// 1..=MEM_N, or 0 when Location was bad.
    pub ch: u8,
    pub outcome: Outcome,
    pub why: Why,
}

/// A row the reader finished.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Row {
    pub report: Report,
    /// For Imported and RxOnly.
    pub chan: Option<Channel>,
}

/// CHIRP's Frequency or Offset in MHz ("146.52", "146.520000", "146") as
/// Hz. More than 6 decimals must be zeros. 0 is a value (an offset).
pub fn parse_mhz(s: &[u8]) -> Option<u32> {
    let (whole, frac) = match s.iter().position(|&c| c == b'.') {
        Some(i) => (s.get(..i)?, s.get(i + 1..)?),
        None => (s, &b""[..]),
    };
    if whole.is_empty() && frac.is_empty() {
        return None;
    }
    let mut mhz: u32 = 0;
    for &c in whole {
        if !c.is_ascii_digit() {
            return None;
        }
        mhz = mhz.checked_mul(10)?.checked_add(u32::from(c - b'0'))?;
    }
    let mut f: u32 = 0;
    for (i, &c) in frac.iter().enumerate() {
        if !c.is_ascii_digit() {
            return None;
        }
        if i < 6 {
            f = f * 10 + u32::from(c - b'0');
        } else if c != b'0' {
            return None;
        }
    }
    for _ in frac.len()..6 {
        f *= 10;
    }
    mhz.checked_mul(1_000_000)?.checked_add(f)
}

/// A CTCSS tone ("88.5", "88.50", "100") as tenths of a hertz, if it is
/// one of the 50.
pub fn parse_tone(s: &[u8]) -> Option<u16> {
    let (whole, frac) = match s.iter().position(|&c| c == b'.') {
        Some(i) => (s.get(..i)?, s.get(i + 1..)?),
        None => (s, &b""[..]),
    };
    if whole.is_empty() || whole.len() > 3 {
        return None;
    }
    let mut v: u16 = 0;
    for &c in whole {
        if !c.is_ascii_digit() {
            return None;
        }
        v = v * 10 + u16::from(c - b'0');
    }
    let mut tenth: u16 = 0;
    for (i, &c) in frac.iter().enumerate() {
        if !c.is_ascii_digit() {
            return None;
        }
        if i == 0 {
            tenth = u16::from(c - b'0');
        } else if c != b'0' {
            return None;
        }
    }
    let dhz = v * 10 + tenth;
    tonesq::tables::ctcss_index(dhz).map(|_| dhz)
}

/// A DCS code ("023", "23") as its 9-bit value, if it is one of the 104.
pub fn parse_dcs(s: &[u8]) -> Option<u16> {
    if s.is_empty() || s.len() > 3 {
        return None;
    }
    let mut v: u16 = 0;
    for &c in s {
        if !(b'0'..=b'7').contains(&c) {
            return None;
        }
        v = v * 8 + u16::from(c - b'0');
    }
    tonesq::tables::dcs_is_standard(v).then_some(v)
}

fn parse_location(s: &[u8]) -> Option<u8> {
    if s.is_empty() || s.len() > 6 {
        return None;
    }
    let mut v: u32 = 0;
    for &c in s {
        if !c.is_ascii_digit() {
            return None;
        }
        v = v * 10 + u32::from(c - b'0');
    }
    (1..=u32::from(MEM_N)).contains(&v).then_some(v as u8)
}

/// Text kept for MEMORY.CSV / MEMEXT.CSV: printable ASCII, a comma as a
/// space, blanks at the ends trimmed, cut to `out`'s length. (length, cut
/// or changed)
fn clean(s: &[u8], cut: bool, out: &mut [u8]) -> (u8, bool) {
    let mut n = 0usize;
    let mut changed = cut;
    for &c in s {
        let c = match c {
            b',' => {
                changed = true;
                b' '
            }
            b' '..=b'~' => c,
            _ => {
                changed = true;
                continue;
            }
        };
        match out.get_mut(n) {
            Some(slot) => {
                *slot = c;
                n += 1;
            }
            None => {
                changed = true;
                break;
            }
        }
    }
    let start = out
        .get(..n)
        .map_or(0, |o| o.iter().take_while(|&&c| c == b' ').count());
    let mut end = n;
    while end > start && out.get(end - 1) == Some(&b' ') {
        end -= 1;
    }
    if start > 0 {
        out.copy_within(start..end, 0);
    }
    for slot in out.iter_mut().skip(end - start) {
        *slot = 0;
    }
    ((end - start) as u8, changed)
}

// ------------------------------------------------------------------ the reader

/// CHIRP's columns.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
enum Col {
    Location,
    Name,
    Frequency,
    Duplex,
    Offset,
    Tone,
    RTone,
    CTone,
    Dtcs,
    DtcsPol,
    RxDtcs,
    Cross,
    Mode,
    TStep,
    Skip,
    Power,
    Comment,
    UrCall,
    Rpt1,
    Rpt2,
    DvCode,
}

const COL_N: usize = 21;
const UNKNOWN: u8 = 0xFF;

const HEADS: [(Col, &str); COL_N] = [
    (Col::Location, "Location"),
    (Col::Name, "Name"),
    (Col::Frequency, "Frequency"),
    (Col::Duplex, "Duplex"),
    (Col::Offset, "Offset"),
    (Col::Tone, "Tone"),
    (Col::RTone, "rToneFreq"),
    (Col::CTone, "cToneFreq"),
    (Col::Dtcs, "DtcsCode"),
    (Col::DtcsPol, "DtcsPolarity"),
    (Col::RxDtcs, "RxDtcsCode"),
    (Col::Cross, "CrossMode"),
    (Col::Mode, "Mode"),
    (Col::TStep, "TStep"),
    (Col::Skip, "Skip"),
    (Col::Power, "Power"),
    (Col::Comment, "Comment"),
    (Col::UrCall, "URCALL"),
    (Col::Rpt1, "RPT1CALL"),
    (Col::Rpt2, "RPT2CALL"),
    (Col::DvCode, "DVCODE"),
];

/// Where the header stands.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Header {
    /// No row yet.
    Pending,
    /// A header with Location first and a Frequency column.
    Ok,
    /// The first row was not CHIRP's header: the file is refused whole.
    NotChirp,
    /// The file had nothing in it (only at the end).
    Empty,
}

/// What an import uses besides the file.
#[derive(Clone, Copy, Debug)]
pub struct Options {
    pub bands: Bands,
}

/// The streaming reader (about 1.3 kB; see the crate docs).
pub struct Reader {
    opts: Options,
    header: Header,
    bom: u8,
    line: u32,
    row_line: u32,
    row_start: bool,
    cr: bool,
    quoted: bool,
    quote_seen: bool,
    after_quote: bool,
    fquoted: bool,
    any: bool,
    col: usize,
    n_cols: usize,
    cols: [u8; MAX_COLS],
    have: [bool; COL_N],
    field: [u8; FIELD],
    flen: usize,
    fcut: bool,
    vals: [[u8; FIELD]; COL_N],
    lens: [u8; COL_N],
    cut: [bool; COL_N],
    set: [bool; COL_N],
    seen: [u8; 13],
}

const BOM: [u8; 3] = [0xEF, 0xBB, 0xBF];

fn blank(c: u8) -> bool {
    c == b' ' || c == b'\t'
}

impl Reader {
    pub const fn new(opts: Options) -> Self {
        Reader {
            opts,
            header: Header::Pending,
            bom: 0,
            line: 1,
            row_line: 1,
            row_start: true,
            cr: false,
            quoted: false,
            quote_seen: false,
            after_quote: false,
            fquoted: false,
            any: false,
            col: 0,
            n_cols: 0,
            cols: [UNKNOWN; MAX_COLS],
            have: [false; COL_N],
            field: [0; FIELD],
            flen: 0,
            fcut: false,
            vals: [[0; FIELD]; COL_N],
            lens: [0; COL_N],
            cut: [false; COL_N],
            set: [false; COL_N],
            seen: [0; 13],
        }
    }

    /// Ready for another file with the same options.
    pub fn reset(&mut self) {
        *self = Reader::new(self.opts);
    }

    pub fn header(&self) -> Header {
        self.header
    }

    /// Feed `bytes`; stops after the first row that ends in them. The
    /// bytes used and that row (if one ended). `cover` says whether the
    /// receiver covers a frequency ([`bands::stock_coverage`] if unsure).
    pub fn feed(&mut self, bytes: &[u8], cover: &dyn Fn(u32) -> bool) -> (usize, Option<Row>) {
        for (i, &c) in bytes.iter().enumerate() {
            if self.byte(c) {
                if let Some(row) = self.end_row(cover) {
                    return (i + 1, Some(row));
                }
            }
        }
        (bytes.len(), None)
    }

    /// The file has ended: the last row, if it had no line end. Call until
    /// `None`; then [`Reader::header`] is final.
    pub fn end(&mut self, cover: &dyn Fn(u32) -> bool) -> Option<Row> {
        let mid = self.any || self.col > 0 || self.flen > 0 || self.quoted || self.quote_seen;
        let row = if mid {
            self.quoted = false;
            self.quote_seen = false;
            self.end_field();
            self.end_row(cover)
        } else {
            None
        };
        if row.is_none() && self.header == Header::Pending {
            self.header = Header::Empty;
        }
        row
    }

    fn push(&mut self, c: u8) {
        match self.field.get_mut(self.flen) {
            Some(slot) => {
                *slot = c;
                self.flen += 1;
            }
            None => self.fcut = true,
        }
    }

    /// One byte; true when it ended a row.
    fn byte(&mut self, c: u8) -> bool {
        if self.bom < 3 {
            if BOM.get(self.bom as usize) == Some(&c) {
                self.bom += 1;
                return false;
            }
            self.bom = 3;
        }
        if self.cr && c == b'\n' {
            self.cr = false;
            return false;
        }
        self.cr = false;
        if self.row_start {
            self.row_start = false;
            self.row_line = self.line;
        }
        if self.header == Header::NotChirp {
            if c == b'\n' || c == b'\r' {
                self.line = self.line.saturating_add(1);
                self.cr = c == b'\r';
            }
            return false;
        }
        if self.quoted {
            if self.quote_seen {
                self.quote_seen = false;
                if c == b'"' {
                    self.push(b'"');
                    return false;
                }
                self.quoted = false;
                self.after_quote = true;
            } else if c == b'"' {
                self.quote_seen = true;
                return false;
            } else {
                if c == b'\n' || c == b'\r' {
                    self.line = self.line.saturating_add(1);
                    self.cr = c == b'\r';
                }
                self.push(c);
                return false;
            }
        }
        match c {
            b',' => {
                self.end_field();
                false
            }
            b'\n' | b'\r' => {
                self.end_field();
                self.line = self.line.saturating_add(1);
                self.cr = c == b'\r';
                self.row_start = true;
                true
            }
            b'"' if !self.after_quote
                && self
                    .field
                    .get(..self.flen)
                    .is_some_and(|f| f.iter().all(|&b| blank(b))) =>
            {
                self.quoted = true;
                self.fquoted = true;
                self.any = true;
                self.flen = 0;
                false
            }
            _ => {
                if self.after_quote && blank(c) {
                    return false;
                }
                if !blank(c) {
                    self.any = true;
                }
                self.push(c);
                false
            }
        }
    }

    fn end_field(&mut self) {
        let raw = self.field.get(..self.flen).unwrap_or(&[]);
        let (a, z) = if self.fquoted {
            (0, raw.len())
        } else {
            let a = raw.iter().take_while(|&&c| blank(c)).count();
            let z = raw.len() - raw.iter().rev().take_while(|&&c| blank(c)).count();
            (a, z.max(a))
        };
        if self.header == Header::Pending {
            if let Some(slot) = self.cols.get_mut(self.col) {
                let name = raw.get(a..z).unwrap_or(&[]);
                let kind = HEADS
                    .iter()
                    .find(|(_, h)| name.eq_ignore_ascii_case(h.as_bytes()))
                    .map(|(k, _)| *k as usize);
                *slot = match kind {
                    Some(k) if !self.have.get(k).copied().unwrap_or(true) => {
                        if let Some(h) = self.have.get_mut(k) {
                            *h = true;
                        }
                        k as u8
                    }
                    _ => UNKNOWN,
                };
                self.n_cols = self.col + 1;
            }
        } else if let Some(&k) = self.cols.get(self.col) {
            let k = k as usize;
            if let (Some(dst), Some(len), Some(cut), Some(set)) = (
                self.vals.get_mut(k),
                self.lens.get_mut(k),
                self.cut.get_mut(k),
                self.set.get_mut(k),
            ) {
                let v = raw.get(a..z).unwrap_or(&[]);
                let n = v.len().min(FIELD);
                if let (Some(d), Some(s)) = (dst.get_mut(..n), v.get(..n)) {
                    d.copy_from_slice(s);
                }
                *len = n as u8;
                *cut = self.fcut;
                *set = true;
            }
        }
        self.col += 1;
        self.flen = 0;
        self.fcut = false;
        self.fquoted = false;
        self.after_quote = false;
    }

    fn clear_row(&mut self) {
        self.col = 0;
        self.any = false;
        self.lens = [0; COL_N];
        self.cut = [false; COL_N];
        self.set = [false; COL_N];
    }

    fn end_row(&mut self, cover: &dyn Fn(u32) -> bool) -> Option<Row> {
        let any = self.any;
        let out = if !any {
            None
        } else if self.header == Header::Pending {
            let first_loc = self.cols.first() == Some(&(Col::Location as u8));
            let freq = self
                .have
                .get(Col::Frequency as usize)
                .copied()
                .unwrap_or(false);
            self.header = if first_loc && freq && self.n_cols > 0 {
                Header::Ok
            } else {
                Header::NotChirp
            };
            None
        } else if self.header == Header::Ok {
            Some(self.data_row(cover))
        } else {
            None
        };
        self.clear_row();
        out
    }

    /// The value of a column in this row: `None` if the header has no such
    /// column; empty if the row is short.
    fn v(&self, k: Col) -> Option<&[u8]> {
        let i = k as usize;
        if !self.have.get(i).copied().unwrap_or(false) {
            return None;
        }
        let n = self.lens.get(i).copied().unwrap_or(0) as usize;
        Some(self.vals.get(i).and_then(|v| v.get(..n)).unwrap_or(&[]))
    }

    /// The value, or empty when the column is missing.
    fn ve(&self, k: Col) -> &[u8] {
        self.v(k).unwrap_or(&[])
    }

    fn was_cut(&self, k: Col) -> bool {
        self.cut.get(k as usize).copied().unwrap_or(false)
    }

    fn seen(&self, ch: u8) -> bool {
        let i = ch as usize;
        self.seen
            .get(i / 8)
            .is_some_and(|b| b & (1 << (i % 8)) != 0)
    }

    fn mark(&mut self, ch: u8) {
        let i = ch as usize;
        if let Some(b) = self.seen.get_mut(i / 8) {
            *b |= 1 << (i % 8);
        }
    }

    fn data_row(&mut self, cover: &dyn Fn(u32) -> bool) -> Row {
        let line = self.row_line;
        let skipped = |ch: u8, why: Why| Row {
            report: Report {
                line,
                ch,
                outcome: Outcome::Skipped,
                why,
            },
            chan: None,
        };
        let r = self.channel(cover);
        match r {
            Err((ch, why)) => skipped(ch, why),
            Ok(c) => {
                if self.seen(c.ch) {
                    return skipped(c.ch, Why::LocationRepeat);
                }
                self.mark(c.ch);
                let outcome = if c.rx_only == Why::None {
                    Outcome::Imported
                } else {
                    Outcome::RxOnly
                };
                Row {
                    report: Report {
                        line,
                        ch: c.ch,
                        outcome,
                        why: c.rx_only,
                    },
                    chan: Some(c),
                }
            }
        }
    }

    /// A value that must fit in FIELD: `Err(why)` if it was cut.
    fn whole(&self, k: Col, why: Why) -> Result<&[u8], Why> {
        if self.was_cut(k) {
            Err(why)
        } else {
            Ok(self.ve(k))
        }
    }

    fn tone_of(&self, k: Col, fallback: Col) -> Result<Sq, Why> {
        let mut s = self.whole(k, Why::Tone)?;
        if s.is_empty() {
            s = self.whole(fallback, Why::Tone)?;
        }
        parse_tone(s).map(Sq::Tone).ok_or(Why::Tone)
    }

    fn dcs_of(&self, k: Col, fallback: Col, inverted: bool) -> Result<Sq, Why> {
        let mut s = self.whole(k, Why::Dcs)?;
        if s.is_empty() {
            s = self.whole(fallback, Why::Dcs)?;
        }
        parse_dcs(s)
            .map(|code| Sq::Dcs { code, inverted })
            .ok_or(Why::Dcs)
    }

    fn polarity(&self) -> Result<(bool, bool), Why> {
        let s = self.whole(Col::DtcsPol, Why::Polarity)?;
        let inv = |c: u8| match c {
            b'N' | b'n' => Ok(false),
            b'R' | b'r' => Ok(true),
            _ => Err(Why::Polarity),
        };
        match s {
            [] => Ok((false, false)),
            [t, r] => Ok((inv(*t)?, inv(*r)?)),
            _ => Err(Why::Polarity),
        }
    }

    /// (tx, rx) squelch from Tone, CrossMode and the tone columns.
    fn squelch(&self) -> Result<(Sq, Sq), Why> {
        let mode = self.whole(Col::Tone, Why::ToneMode)?;
        if mode.is_empty() {
            return Ok((Sq::None, Sq::None));
        }
        if mode.eq_ignore_ascii_case(b"Tone") {
            return Ok((self.tone_of(Col::RTone, Col::RTone)?, Sq::None));
        }
        if mode.eq_ignore_ascii_case(b"TSQL") {
            let t = self.tone_of(Col::CTone, Col::RTone)?;
            return Ok((t, t));
        }
        if mode.eq_ignore_ascii_case(b"DTCS") {
            let (ti, ri) = self.polarity()?;
            let tx = self.dcs_of(Col::Dtcs, Col::Dtcs, ti)?;
            let rx = self.dcs_of(Col::Dtcs, Col::Dtcs, ri)?;
            return Ok((tx, rx));
        }
        if !mode.eq_ignore_ascii_case(b"Cross") {
            return Err(Why::ToneMode);
        }
        let cross = self.whole(Col::Cross, Why::CrossMode)?;
        let arrow = cross
            .windows(2)
            .position(|w| w == b"->")
            .ok_or(Why::CrossMode)?;
        let txk = cross.get(..arrow).ok_or(Why::CrossMode)?;
        let rxk = cross.get(arrow + 2..).ok_or(Why::CrossMode)?;
        #[derive(PartialEq)]
        enum K {
            None,
            Tone,
            Dtcs,
        }
        let kind = |s: &[u8]| {
            if s.is_empty() {
                Some(K::None)
            } else if s.eq_ignore_ascii_case(b"Tone") {
                Some(K::Tone)
            } else if s.eq_ignore_ascii_case(b"DTCS") {
                Some(K::Dtcs)
            } else {
                None
            }
        };
        let (tk, rk) = (
            kind(txk).ok_or(Why::CrossMode)?,
            kind(rxk).ok_or(Why::CrossMode)?,
        );
        // "->" alone and "Tone->" are not among CHIRP's documented cross modes.
        if tk == K::None && rk == K::None || tk == K::Tone && rk == K::None {
            return Err(Why::CrossMode);
        }
        let pol = if tk == K::Dtcs || rk == K::Dtcs {
            self.polarity()?
        } else {
            (false, false)
        };
        let tx = match tk {
            K::None => Sq::None,
            K::Tone => self.tone_of(Col::RTone, Col::RTone)?,
            K::Dtcs => self.dcs_of(Col::Dtcs, Col::Dtcs, pol.0)?,
        };
        let rx = match rk {
            K::None => Sq::None,
            K::Tone => self.tone_of(Col::CTone, Col::RTone)?,
            K::Dtcs => self.dcs_of(Col::RxDtcs, Col::Dtcs, pol.1)?,
        };
        Ok((tx, rx))
    }

    fn channel(&self, cover: &dyn Fn(u32) -> bool) -> Result<Channel, (u8, Why)> {
        let ch = self
            .whole(Col::Location, Why::Location)
            .ok()
            .and_then(parse_location)
            .ok_or((0, Why::Location))?;
        let e = |why| (ch, why);
        let rx_hz = self
            .whole(Col::Frequency, Why::Frequency)
            .ok()
            .and_then(parse_mhz)
            .filter(|&hz| hz != 0)
            .ok_or(e(Why::Frequency))?;
        if !cover(rx_hz) {
            return Err(e(Why::NotCovered));
        }
        let (mode, narrow) =
            Mode::parse_chirp(self.whole(Col::Mode, Why::Mode).map_err(e)?).ok_or(e(Why::Mode))?;
        let duplex = Duplex::parse(self.whole(Col::Duplex, Why::Duplex).map_err(e)?)
            .ok_or(e(Why::Duplex))?;
        let offset = || {
            self.whole(Col::Offset, Why::Offset)
                .ok()
                .and_then(parse_mhz)
                .ok_or(e(Why::Offset))
        };
        let (offset_hz, tx_hz) = match duplex {
            Duplex::Simplex => (0, rx_hz),
            Duplex::Off => (0, 0),
            Duplex::Plus => {
                let o = offset()?;
                (o, rx_hz.checked_add(o).ok_or(e(Why::Offset))?)
            }
            Duplex::Minus => {
                let o = offset()?;
                (
                    o,
                    rx_hz
                        .checked_sub(o)
                        .filter(|&t| t != 0)
                        .ok_or(e(Why::Offset))?,
                )
            }
            Duplex::Split => {
                let o = offset()?;
                if o == 0 {
                    return Err(e(Why::Offset));
                }
                (o, o)
            }
        };
        let (tx_sq, rx_sq) = self.squelch().map_err(e)?;
        let skip = Skip::parse(self.whole(Col::Skip, Why::Skip).map_err(e)?).ok_or(e(Why::Skip))?;

        let mut c = Channel {
            ch,
            rx_hz,
            tx_hz,
            duplex,
            offset_hz,
            mode,
            narrow,
            tx_sq,
            rx_sq,
            skip,
            ..Channel::EMPTY
        };
        let (n, changed) = clean(self.ve(Col::Name), self.was_cut(Col::Name), &mut c.name);
        c.name_len = n;
        if changed {
            c.drops |= DROP_NAME;
        }
        let (n, changed) = clean(
            self.ve(Col::Comment),
            self.was_cut(Col::Comment),
            &mut c.comment,
        );
        c.comment_len = n;
        if changed {
            c.drops |= DROP_COMMENT;
        }
        let dv = self.ve(Col::DvCode);
        if !dv.iter().all(|&c| c == b'0') {
            c.drops |= DROP_DSTAR;
        }
        let calls = [self.ve(Col::UrCall), self.ve(Col::Rpt1), self.ve(Col::Rpt2)];
        if calls.iter().any(|v| !v.is_empty()) {
            match dstar::route(calls).filter(|_| mode == Mode::Dv) {
                Some(r) => c.route = r,
                None => c.drops |= DROP_DSTAR,
            }
        }
        if !self.ve(Col::Power).is_empty() {
            c.drops |= DROP_POWER;
        }
        let bands = &self.opts.bands;
        c.rx_only = if duplex == Duplex::Off {
            Why::DuplexOff
        } else if !mode.can_transmit() {
            Why::ModeRxOnly
        } else if !bands.allows(rx_hz) {
            Why::RxOutsideBand
        } else if !bands.allows(tx_hz) {
            Why::TxOutsideBand
        } else {
            Why::None
        };
        Ok(c)
    }
}

// ------------------------------------------------------------------ writing

/// A text being written into a caller's buffer.
struct Out<'a> {
    buf: &'a mut [u8],
    n: usize,
    ok: bool,
}

impl<'a> Out<'a> {
    fn new(buf: &'a mut [u8]) -> Self {
        Out {
            buf,
            n: 0,
            ok: true,
        }
    }

    fn put(&mut self, s: &[u8]) {
        match self.buf.get_mut(self.n..self.n + s.len()) {
            Some(d) if self.ok => {
                d.copy_from_slice(s);
                self.n += s.len();
            }
            _ => self.ok = false,
        }
    }

    fn num(&mut self, v: u32, width: usize) {
        let mut d = [b'0'; 10];
        let mut v = v;
        let mut i = d.len();
        while v > 0 && i > 0 {
            i -= 1;
            if let Some(s) = d.get_mut(i) {
                *s = b'0' + (v % 10) as u8;
            }
            v /= 10;
        }
        let start = i.min(d.len().saturating_sub(width.max(1)));
        self.put(d.get(start..).unwrap_or(&[]));
    }

    fn mhz(&mut self, hz: u32) {
        self.num(hz / 1_000_000, 1);
        self.put(b".");
        self.num(hz % 1_000_000, 6);
    }

    fn sq(&mut self, s: Sq) {
        match s {
            Sq::None => {}
            Sq::Tone(dhz) => {
                self.put(b"T");
                self.num(u32::from(dhz / 10), 1);
                self.put(b".");
                self.num(u32::from(dhz % 10), 1);
            }
            Sq::Dcs { code, inverted } => {
                self.put(b"D");
                self.put(&[
                    b'0' + ((code >> 6) & 7) as u8,
                    b'0' + ((code >> 3) & 7) as u8,
                    b'0' + (code & 7) as u8,
                ]);
                self.put(if inverted { b"R" } else { b"N" });
            }
        }
    }

    fn done(self) -> Option<usize> {
        self.ok.then_some(self.n)
    }
}

/// Channel `c` as a MEMORY.CSV line (`CH,FREQUENCY,MODE,NAME` CRLF): its
/// length, or `None` if `out` is too small (MEM_LINE_MAX is always enough).
pub fn write_memory_line(c: &Channel, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    o.num(u32::from(c.ch), 1);
    o.put(b",");
    o.mhz(c.rx_hz);
    o.put(b",");
    o.put(c.mode.name().as_bytes());
    o.put(b",");
    o.put(c.name());
    o.put(b"\r\n");
    o.done()
}

/// Channel `c` as a MEMEXT.CSV line (EXT_HEADER's columns, CRLF): its
/// length, or `None` if `out` is too small (EXT_LINE_MAX is enough).
pub fn write_ext_line(c: &Channel, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    o.num(u32::from(c.ch), 1);
    o.put(b",");
    o.mhz(c.rx_hz);
    o.put(b",");
    o.put(c.duplex.text().as_bytes());
    o.put(b",");
    if matches!(c.duplex, Duplex::Plus | Duplex::Minus | Duplex::Split) {
        o.mhz(c.offset_hz);
    }
    o.put(b",");
    o.sq(c.tx_sq);
    o.put(b",");
    o.sq(c.rx_sq);
    o.put(b",");
    o.put(c.skip.text().as_bytes());
    o.put(b",");
    if c.narrow {
        o.put(b"N");
    }
    o.put(b",");
    o.put(c.rx_only.ext_text().as_bytes());
    o.put(b",");
    o.put(c.comment());
    if c.route[0] != dstar::NO_CALL {
        for v in &c.route {
            o.put(b",");
            o.put(dstar::text(v));
        }
    }
    o.put(b"\r\n");
    o.done()
}

fn trim(s: &[u8]) -> &[u8] {
    let a = s.iter().take_while(|&&c| blank(c)).count();
    let z = s.len() - s.iter().rev().take_while(|&&c| blank(c)).count();
    s.get(a..z.max(a)).unwrap_or(&[])
}

fn parse_sq(s: &[u8]) -> Option<Sq> {
    match s {
        [] => Some(Sq::None),
        [b'T', rest @ ..] => parse_tone(rest).map(Sq::Tone),
        [b'D', a, b, c, p] => {
            let inverted = match p {
                b'N' => false,
                b'R' => true,
                _ => return None,
            };
            parse_dcs(&[*a, *b, *c]).map(|code| Sq::Dcs { code, inverted })
        }
        _ => None,
    }
}

/// One MEMEXT.CSV line (without its line end) back into a channel's
/// extras: `Ok(None)` for a comment, blank or the header line, `Err`
/// ([`BadExtLine`]) for a bad line. Mode and name are not in MEMEXT.CSV: they come from
/// MEMORY.CSV (`mode` is FM and `name` empty here). The firmware uses a
/// line only if its CH and FREQUENCY match the channel in MEMORY.CSV.
/// A MEMEXT.CSV line that is not right.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct BadExtLine;

pub fn parse_ext_line(line: &[u8]) -> Result<Option<Channel>, BadExtLine> {
    let line = trim(line);
    if line.is_empty() || line.first() == Some(&b'#') {
        return Ok(None);
    }
    let mut f: [&[u8]; 13] = [&[]; 13];
    let mut k = 0usize;
    for part in line.split(|&c| c == b',') {
        *f.get_mut(k).ok_or(BadExtLine)? = trim(part);
        k += 1;
    }
    if k != 10 && k != 13 {
        return Err(BadExtLine);
    }
    if f[0].eq_ignore_ascii_case(b"CH") {
        return Ok(None);
    }
    let ch = parse_location(f[0]).ok_or(BadExtLine)?;
    let rx_hz = parse_mhz(f[1]).filter(|&h| h != 0).ok_or(BadExtLine)?;
    let duplex = Duplex::parse(f[2]).ok_or(BadExtLine)?;
    let (offset_hz, tx_hz) = match duplex {
        Duplex::Simplex => (0, rx_hz),
        Duplex::Off => (0, 0),
        Duplex::Plus => {
            let o = parse_mhz(f[3]).ok_or(BadExtLine)?;
            (o, rx_hz.checked_add(o).ok_or(BadExtLine)?)
        }
        Duplex::Minus => {
            let o = parse_mhz(f[3]).ok_or(BadExtLine)?;
            (
                o,
                rx_hz.checked_sub(o).filter(|&t| t != 0).ok_or(BadExtLine)?,
            )
        }
        Duplex::Split => {
            let o = parse_mhz(f[3]).filter(|&o| o != 0).ok_or(BadExtLine)?;
            (o, o)
        }
    };
    let tx_sq = parse_sq(f[4]).ok_or(BadExtLine)?;
    let rx_sq = parse_sq(f[5]).ok_or(BadExtLine)?;
    let skip = Skip::parse(f[6]).ok_or(BadExtLine)?;
    let narrow = match f[7] {
        b"" => false,
        b"N" => true,
        _ => return Err(BadExtLine),
    };
    let rx_only = match f[8] {
        b"" => Why::None,
        s => [
            Why::DuplexOff,
            Why::ModeRxOnly,
            Why::RxOutsideBand,
            Why::TxOutsideBand,
        ]
        .into_iter()
        .find(|w| w.ext_text().as_bytes() == s)
        .ok_or(BadExtLine)?,
    };
    if (duplex == Duplex::Off) != (rx_only == Why::DuplexOff) {
        return Err(BadExtLine);
    }
    let mut c = Channel {
        ch,
        rx_hz,
        tx_hz,
        duplex,
        offset_hz,
        narrow,
        tx_sq,
        rx_sq,
        skip,
        rx_only,
        ..Channel::EMPTY
    };
    let (n, _) = clean(f[9], false, &mut c.comment);
    c.comment_len = n;
    let calls = [f[10], f[11], f[12]];
    if calls.iter().any(|v| !v.is_empty()) {
        c.route = dstar::route(calls).ok_or(BadExtLine)?;
    }
    Ok(Some(c))
}

// ------------------------------------------------------------------ a whole file

/// The counts of a [`convert`].
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Summary {
    /// Data rows read (blank lines not counted).
    pub rows: u32,
    pub imported: u32,
    pub rx_only: u32,
    pub skipped: u32,
    /// Rows whose report did not fit the caller's report buffer (they are
    /// still counted above).
    pub reports_lost: u32,
    /// Bytes written to the MEMORY.CSV and MEMEXT.CSV buffers.
    pub mem_len: u32,
    pub ext_len: u32,
}

/// Why a whole [`convert`] failed (nothing usable written).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ConvertError {
    Empty,
    NotChirp,
    /// The MEMORY.CSV buffer is too small (MEM_TEXT_MAX always does).
    MemSmall,
    /// The MEMEXT.CSV buffer is too small (EXT_TEXT_MAX always does).
    ExtSmall,
}

/// Where [`convert`] keeps the channels: a `[Channel]`, or the caller's
/// own records (the C interface's `sbx_chirp_chan`).
pub trait ChanStore {
    /// Put `c` at `i`: false if there is no room.
    fn put(&mut self, i: usize, c: &Channel) -> bool;
    /// The channel at `i`.
    fn get(&self, i: usize) -> Option<Channel>;
    /// Order the first `n` by channel number.
    fn sort(&mut self, n: usize);
}

impl ChanStore for [Channel] {
    fn put(&mut self, i: usize, c: &Channel) -> bool {
        self.get_mut(i).map(|s| *s = *c).is_some()
    }
    fn get(&self, i: usize) -> Option<Channel> {
        <[Channel]>::get(self, i).copied()
    }
    fn sort(&mut self, n: usize) {
        if let Some(s) = self.get_mut(..n) {
            sort_small(s, |c| c.ch);
        }
    }
}

/// Order `s` by `key`: an insertion sort, small in code (at most MEM_N
/// records here; core's sort is several kB of ARM code per type).
pub fn sort_small<T>(s: &mut [T], key: impl Fn(&T) -> u8) {
    for i in 1..s.len() {
        let mut j = i;
        while j > 0 {
            let (a, b) = (s.get(j - 1).map(&key), s.get(j).map(&key));
            if a <= b {
                break;
            }
            s.swap(j - 1, j);
            j -= 1;
        }
    }
}

/// Where [`convert`] puts the row reports.
pub trait ReportSink {
    /// Put `r` at `i`: false if there is no room.
    fn put(&mut self, i: usize, r: &Report) -> bool;
}

impl ReportSink for [Report] {
    fn put(&mut self, i: usize, r: &Report) -> bool {
        self.get_mut(i).map(|s| *s = *r).is_some()
    }
}

/// Convert a whole CHIRP CSV (`csv`) with `rd` (reset first): each
/// imported channel into `chans` (rows past its length are skipped with
/// [`Why::Full`]), each data row's report into `reports` in file order,
/// then MEMORY.CSV into `mem_out` and MEMEXT.CSV into `ext_out`, channels
/// in channel order. `chans` is left sorted by channel.
pub fn convert(
    rd: &mut Reader,
    csv: &[u8],
    cover: &dyn Fn(u32) -> bool,
    chans: &mut (impl ChanStore + ?Sized),
    reports: &mut (impl ReportSink + ?Sized),
    mem_out: &mut [u8],
    ext_out: &mut [u8],
) -> Result<(Summary, usize), ConvertError> {
    rd.reset();
    let mut s = Summary::default();
    let mut n_ch = 0usize;
    let mut n_rep = 0usize;
    let mut rest = csv;
    let mut at_end = false;
    loop {
        let row = if at_end {
            match rd.end(cover) {
                Some(r) => r,
                None => break,
            }
        } else {
            let (used, row) = rd.feed(rest, cover);
            rest = rest.get(used..).unwrap_or(&[]);
            match row {
                Some(r) => r,
                None => {
                    at_end = true;
                    continue;
                }
            }
        };
        let mut rep = row.report;
        if let Some(c) = row.chan {
            if chans.put(n_ch, &c) {
                n_ch += 1;
            } else {
                rep.outcome = Outcome::Skipped;
                rep.why = Why::Full;
            }
        }
        s.rows += 1;
        match rep.outcome {
            Outcome::Imported => s.imported += 1,
            Outcome::RxOnly => s.rx_only += 1,
            Outcome::Skipped => s.skipped += 1,
        }
        if reports.put(n_rep, &rep) {
            n_rep += 1;
        } else {
            s.reports_lost += 1;
        }
    }
    match rd.header() {
        Header::Ok => {}
        Header::NotChirp => return Err(ConvertError::NotChirp),
        Header::Empty | Header::Pending => return Err(ConvertError::Empty),
    }
    chans.sort(n_ch);

    let mut line = [0u8; EXT_LINE_MAX];
    let mut o = Out::new(mem_out);
    o.put(MEM_HEADER.as_bytes());
    for c in (0..n_ch).filter_map(|i| chans.get(i)) {
        let n = write_memory_line(&c, &mut line).unwrap_or(0);
        o.put(line.get(..n).unwrap_or(&[]));
    }
    s.mem_len = o.done().ok_or(ConvertError::MemSmall)? as u32;
    let mut o = Out::new(ext_out);
    o.put(EXT_HEADER.as_bytes());
    for c in (0..n_ch)
        .filter_map(|i| chans.get(i))
        .filter(|c| c.has_extras())
    {
        let n = write_ext_line(&c, &mut line).unwrap_or(0);
        o.put(line.get(..n).unwrap_or(&[]));
    }
    s.ext_len = o.done().ok_or(ConvertError::ExtSmall)? as u32;
    Ok((s, n_rep))
}
