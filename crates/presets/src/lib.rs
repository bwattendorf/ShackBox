//! One-tap activity presets: a preset such as "POTA 20 m CW" or "2 m APRS"
//! sets the frequency, mode, filter and a few of that mode's settings at
//! once and names the page to open. The format of the file on the card
//! (`\SHACKBOX\CONFIG\PRESETS.TXT`) is in docs/PRESETS.md.
//!
//! A preset only tunes and opens a page. [`Preset`] has no transmit,
//! PTT, power or transmit-enable field, and [`Target`], the only way a
//! preset reaches the radio, has no method for any of them.
//!
//! `no_std`, no allocation, no panics; every size is bounded.
#![no_std]

pub mod rpt;

/// Longest preset name (bytes).
pub const NAME_LEN: usize = 24;
/// Longest APRS path (bytes), e.g. `WIDE1-1,WIDE2-1`.
pub const PATH_LEN: usize = 40;
/// Longest line read or written (bytes, without the end of line).
pub const MAX_LINE: usize = 200;
/// Most hops in an APRS path (AX.25 allows eight digipeaters).
pub const MAX_HOPS: usize = 8;
/// Highest frequency a preset may name (Hz). Band limits come from the
/// caller ([`Preset::check`]); this only bounds the parser.
pub const MAX_HZ: u32 = 999_999_999;

/// Radio mode. The numbers are the firmware's `RADIO_*` codes
/// (firmware/src/drivers/radio.h), so the C side passes them straight on.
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
    /// D-STAR.
    Dv = 8,
    Dmr = 9,
    Ysf = 10,
    P25 = 11,
    M17 = 12,
    Nxdn48 = 13,
    Nxdn96 = 14,
}

/// Every mode, in code order.
pub const MODES: [Mode; 15] = [
    Mode::Lsb,
    Mode::Usb,
    Mode::Cw,
    Mode::CwR,
    Mode::Rtty,
    Mode::Am,
    Mode::Fm,
    Mode::Wfm,
    Mode::Dv,
    Mode::Dmr,
    Mode::Ysf,
    Mode::P25,
    Mode::M17,
    Mode::Nxdn48,
    Mode::Nxdn96,
];

impl Mode {
    /// The name written in the file.
    pub const fn name(self) -> &'static str {
        match self {
            Mode::Lsb => "LSB",
            Mode::Usb => "USB",
            Mode::Cw => "CW",
            Mode::CwR => "CW-R",
            Mode::Rtty => "RTTY",
            Mode::Am => "AM",
            Mode::Fm => "FM",
            Mode::Wfm => "WFM",
            Mode::Dv => "DV",
            Mode::Dmr => "DMR",
            Mode::Ysf => "YSF",
            Mode::P25 => "P25",
            Mode::M17 => "M17",
            Mode::Nxdn48 => "NXDN48",
            Mode::Nxdn96 => "NXDN96",
        }
    }

    /// From the file (any case; `CWR` too).
    pub fn parse(s: &[u8]) -> Option<Mode> {
        if s.eq_ignore_ascii_case(b"CWR") {
            return Some(Mode::CwR);
        }
        MODES
            .iter()
            .copied()
            .find(|m| s.eq_ignore_ascii_case(m.name().as_bytes()))
    }

    pub fn from_code(c: u8) -> Option<Mode> {
        MODES.get(usize::from(c)).copied()
    }
}

/// The page a preset opens.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Page {
    /// The main radio screen.
    Main = 0,
    Ft8 = 1,
    Ft4 = 2,
    Wspr = 3,
    Keyer = 4,
    Rtty = 5,
    Psk = 6,
    Aprs = 7,
    Winlink = 8,
    Pota = 9,
    Sstv = 10,
    RptDir = 11,
    Sat = 12,
    Scanner = 13,
    Clock = 14,
    /// The digital voice screen.
    Dv = 15,
}

/// Every page, in code order.
pub const PAGES: [Page; 16] = [
    Page::Main,
    Page::Ft8,
    Page::Ft4,
    Page::Wspr,
    Page::Keyer,
    Page::Rtty,
    Page::Psk,
    Page::Aprs,
    Page::Winlink,
    Page::Pota,
    Page::Sstv,
    Page::RptDir,
    Page::Sat,
    Page::Scanner,
    Page::Clock,
    Page::Dv,
];

impl Page {
    pub const fn name(self) -> &'static str {
        match self {
            Page::Main => "MAIN",
            Page::Ft8 => "FT8",
            Page::Ft4 => "FT4",
            Page::Wspr => "WSPR",
            Page::Keyer => "KEYER",
            Page::Rtty => "RTTY",
            Page::Psk => "PSK",
            Page::Aprs => "APRS",
            Page::Winlink => "WINLINK",
            Page::Pota => "POTA",
            Page::Sstv => "SSTV",
            Page::RptDir => "RPTDIR",
            Page::Sat => "SAT",
            Page::Scanner => "SCANNER",
            Page::Clock => "CLOCK",
            Page::Dv => "DV",
        }
    }

    pub fn parse(s: &[u8]) -> Option<Page> {
        PAGES
            .iter()
            .copied()
            .find(|p| s.eq_ignore_ascii_case(p.name().as_bytes()))
    }

    pub fn from_code(c: u8) -> Option<Page> {
        PAGES.get(usize::from(c)).copied()
    }
}

/// An APRS digipeater path, upper case, hops separated by commas.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Path {
    len: u8,
    buf: [u8; PATH_LEN],
}

impl Path {
    /// `WIDE1-1,WIDE2-1` style: 1..=8 hops, each a call of 1..=6 letters
    /// and digits with an optional `-SSID` (0..=15). Lower case is made
    /// upper case.
    pub fn parse(s: &[u8]) -> Option<Path> {
        if s.is_empty() || s.len() > PATH_LEN {
            return None;
        }
        let mut hops = 0;
        for hop in s.split(|c| *c == b',') {
            hops += 1;
            if hops > MAX_HOPS || !hop_ok(hop) {
                return None;
            }
        }
        let mut buf = [0u8; PATH_LEN];
        for (d, c) in buf.iter_mut().zip(s.iter()) {
            *d = c.to_ascii_uppercase();
        }
        Some(Path {
            len: s.len() as u8,
            buf,
        })
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.buf.get(..usize::from(self.len)).unwrap_or(&[])
    }
}

fn hop_ok(hop: &[u8]) -> bool {
    let mut parts = hop.splitn(2, |c| *c == b'-');
    let call = parts.next().unwrap_or(&[]);
    if call.is_empty() || call.len() > 6 || !call.iter().all(u8::is_ascii_alphanumeric) {
        return false;
    }
    match parts.next() {
        None => true,
        Some(ssid) => parse_u32(ssid).is_some_and(|v| v <= 15) && ssid.len() <= 2,
    }
}

/// The per-mode settings a preset may carry; `None` leaves the radio's
/// own value. No transmit, PTT or power setting exists here.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Settings {
    /// FT8/FT4 audio offset, Hz (100..=3000).
    pub ft8_offset_hz: Option<u16>,
    /// CW keyer speed, WPM (5..=60).
    pub cw_wpm: Option<u8>,
    /// CW pitch, Hz (300..=1000).
    pub cw_pitch_hz: Option<u16>,
    /// APRS path.
    pub aprs_path: Option<Path>,
    /// Repeater duplex offset, Hz (non-zero, at most 20 MHz either way).
    pub duplex_hz: Option<i32>,
    /// CTCSS tone, tenths of a Hz (600..=2600).
    pub tone_dhz: Option<u16>,
    /// DCS code as its three octal digits read as a decimal (23 = 023).
    pub dcs: Option<u16>,
}

/// One setting, as handed to a [`Target`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Setting {
    Ft8OffsetHz(u16),
    CwWpm(u8),
    CwPitchHz(u16),
    AprsPath(Path),
    DuplexHz(i32),
    ToneDhz(u16),
    Dcs(u16),
}

/// A preset. Tuning and a page only: see the crate documentation.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Preset {
    name_len: u8,
    name: [u8; NAME_LEN],
    pub freq_hz: u32,
    pub mode: Mode,
    /// Filter slot 1..=3 (FIL1..FIL3).
    pub filter: u8,
    pub page: Page,
    pub settings: Settings,
}

/// Why a line was not read.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum LineError {
    /// Longer than [`MAX_LINE`].
    TooLong = 1,
    /// Fewer than the five required fields, or too many settings.
    Fields = 2,
    /// Name empty, too long, starting with `#`, or not printable ASCII.
    BadName = 3,
    BadFreq = 4,
    BadMode = 5,
    BadFilter = 6,
    BadPage = 7,
    /// A setting that is not `key=value`.
    BadSetting = 8,
    /// A key this version does not know (`tx=`, `power=` and the like
    /// are never known: a preset cannot carry them).
    UnknownSetting = 9,
    /// A known key with a value out of its range.
    BadValue = 10,
    /// The same key twice in a line.
    RepeatedSetting = 11,
    /// A preset with this name is already in the list.
    DuplicateName = 12,
    /// The list is full.
    Full = 13,
}

/// Why a preset may not be applied.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Refused {
    /// No band limits were given.
    NoLimits = 1,
    /// The frequency is outside every limit.
    OutOfBand = 2,
    /// The repeater input (frequency plus duplex offset) is outside every
    /// limit.
    InputOutOfBand = 3,
}

/// A frequency range the caller allows, inclusive, Hz.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Limit {
    pub lo_hz: u32,
    pub hi_hz: u32,
}

/// What a preset may do to the radio. There is deliberately no method to
/// key, change power or change the transmit switch.
pub trait Target {
    fn tune(&mut self, hz: u32);
    fn set_mode(&mut self, mode: Mode);
    fn set_filter(&mut self, filter: u8);
    fn set(&mut self, setting: Setting);
    fn open_page(&mut self, page: Page);
}

fn trim(s: &[u8]) -> &[u8] {
    let a = s
        .iter()
        .position(|c| !c.is_ascii_whitespace())
        .unwrap_or(s.len());
    let b = s
        .iter()
        .rposition(|c| !c.is_ascii_whitespace())
        .map_or(a, |i| i + 1);
    s.get(a..b).unwrap_or(&[])
}

/// Decimal digits only, at most 9.
fn parse_u32(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 9 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(s.iter().fold(0u32, |v, c| v * 10 + u32::from(c - b'0')))
}

fn parse_i32(s: &[u8]) -> Option<i32> {
    match s.split_first() {
        Some((b'-', r)) => parse_u32(r).and_then(|v| i32::try_from(v).ok()).map(|v| -v),
        Some((b'+', r)) => parse_u32(r).and_then(|v| i32::try_from(v).ok()),
        _ => parse_u32(s).and_then(|v| i32::try_from(v).ok()),
    }
}

/// `14074000` (Hz) or `14.074` (MHz, at most six decimals).
fn parse_freq(s: &[u8]) -> Option<u32> {
    let hz = match s.iter().position(|c| *c == b'.') {
        None => parse_u32(s)?,
        Some(dot) => {
            let int = parse_u32(s.get(..dot)?)?;
            let frac = s.get(dot + 1..)?;
            if frac.is_empty() || frac.len() > 6 || int > 999 {
                return None;
            }
            let mut f = parse_u32(frac)?;
            for _ in frac.len()..6 {
                f *= 10;
            }
            int.checked_mul(1_000_000)?.checked_add(f)?
        }
    };
    (1..=MAX_HZ).contains(&hz).then_some(hz)
}

/// `100.0`, `88.5` or `100` Hz to tenths.
fn parse_tone(s: &[u8]) -> Option<u16> {
    let (int, frac) = match s.iter().position(|c| *c == b'.') {
        None => (parse_u32(s)?, 0),
        Some(dot) => {
            let f = s.get(dot + 1..)?;
            if f.len() != 1 {
                return None;
            }
            (parse_u32(s.get(..dot)?)?, parse_u32(f)?)
        }
    };
    let d = int.checked_mul(10)?.checked_add(frac)?;
    u16::try_from(d).ok().filter(|v| (600..=2600).contains(v))
}

fn parse_name(s: &[u8]) -> Option<([u8; NAME_LEN], u8)> {
    if s.is_empty() || s.len() > NAME_LEN || s.first() == Some(&b'#') {
        return None;
    }
    if !s.iter().all(|c| (0x20..0x7F).contains(c) && *c != b';') {
        return None;
    }
    let mut name = [0u8; NAME_LEN];
    for (d, c) in name.iter_mut().zip(s.iter()) {
        *d = *c;
    }
    Some((name, s.len() as u8))
}

impl Preset {
    /// A preset with no settings. `None` when the name, frequency or
    /// filter is not allowed in the file.
    pub fn new(name: &[u8], freq_hz: u32, mode: Mode, filter: u8, page: Page) -> Option<Preset> {
        let (n, len) = parse_name(trim(name))?;
        if !(1..=MAX_HZ).contains(&freq_hz) || !(1..=3).contains(&filter) {
            return None;
        }
        Some(Preset {
            name_len: len,
            name: n,
            freq_hz,
            mode,
            filter,
            page,
            settings: Settings::default(),
        })
    }

    pub fn name(&self) -> &[u8] {
        self.name.get(..usize::from(self.name_len)).unwrap_or(&[])
    }

    /// One line of the file. `Ok(None)` for a blank line or a `#`
    /// comment.
    pub fn parse(raw: &[u8]) -> Result<Option<Preset>, LineError> {
        let raw = raw.strip_suffix(b"\r").unwrap_or(raw);
        if raw.len() > MAX_LINE {
            return Err(LineError::TooLong);
        }
        let line = trim(raw);
        if line.is_empty() || line.first() == Some(&b'#') {
            return Ok(None);
        }
        let mut f = line.split(|c| *c == b';').map(trim);
        let (Some(name), Some(freq), Some(mode), Some(filter), Some(page)) =
            (f.next(), f.next(), f.next(), f.next(), f.next())
        else {
            return Err(LineError::Fields);
        };
        let (name, name_len) = parse_name(name).ok_or(LineError::BadName)?;
        let freq_hz = parse_freq(freq).ok_or(LineError::BadFreq)?;
        let mode = Mode::parse(mode).ok_or(LineError::BadMode)?;
        let filter = filter
            .strip_prefix(b"FIL")
            .or_else(|| filter.strip_prefix(b"fil"))
            .unwrap_or(filter);
        let filter = parse_u32(filter)
            .filter(|v| (1..=3).contains(v))
            .ok_or(LineError::BadFilter)? as u8;
        let page = Page::parse(page).ok_or(LineError::BadPage)?;
        let mut s = Settings::default();
        let mut count = 0;
        for kv in f {
            if kv.is_empty() {
                continue;
            }
            count += 1;
            if count > 7 {
                return Err(LineError::Fields);
            }
            let eq = kv
                .iter()
                .position(|c| *c == b'=')
                .ok_or(LineError::BadSetting)?;
            let key = trim(kv.get(..eq).unwrap_or(&[]));
            let val = trim(kv.get(eq + 1..).unwrap_or(&[]));
            if key.is_empty() || val.is_empty() {
                return Err(LineError::BadSetting);
            }
            set_key(&mut s, key, val)?;
        }
        Ok(Some(Preset {
            name_len,
            name,
            freq_hz,
            mode,
            filter,
            page,
            settings: s,
        }))
    }

    /// Write this preset as one line (no end of line) into `out`; the
    /// number of bytes, or `None` if `out` is too small. [`Preset::parse`]
    /// reads it back to an equal preset.
    pub fn write(&self, out: &mut [u8]) -> Option<usize> {
        let mut w = Writer { out, n: 0 };
        w.put(self.name())?;
        w.put(b";")?;
        w.num(i64::from(self.freq_hz))?;
        w.put(b";")?;
        w.put(self.mode.name().as_bytes())?;
        w.put(b";")?;
        w.num(i64::from(self.filter))?;
        w.put(b";")?;
        w.put(self.page.name().as_bytes())?;
        let s = &self.settings;
        if let Some(v) = s.ft8_offset_hz {
            w.put(b";ft8off=")?;
            w.num(i64::from(v))?;
        }
        if let Some(v) = s.cw_wpm {
            w.put(b";wpm=")?;
            w.num(i64::from(v))?;
        }
        if let Some(v) = s.cw_pitch_hz {
            w.put(b";pitch=")?;
            w.num(i64::from(v))?;
        }
        if let Some(p) = s.aprs_path {
            w.put(b";path=")?;
            w.put(p.as_bytes())?;
        }
        if let Some(v) = s.duplex_hz {
            w.put(b";duplex=")?;
            if v > 0 {
                w.put(b"+")?;
            }
            w.num(i64::from(v))?;
        }
        if let Some(v) = s.tone_dhz {
            w.put(b";tone=")?;
            w.num(i64::from(v / 10))?;
            w.put(b".")?;
            w.num(i64::from(v % 10))?;
        }
        if let Some(v) = s.dcs {
            w.put(b";dcs=")?;
            w.put(&[
                b'0' + (v / 100 % 10) as u8,
                b'0' + (v / 10 % 10) as u8,
                b'0' + (v % 10) as u8,
            ])?;
        }
        Some(w.n)
    }

    /// Is the preset inside the caller's limits? The frequency must lie
    /// within one limit, and with a duplex offset the repeater input too.
    /// Refused, never clamped.
    pub fn check(&self, limits: &[Limit]) -> Result<(), Refused> {
        if limits.is_empty() {
            return Err(Refused::NoLimits);
        }
        let inside = |hz: i64| {
            limits
                .iter()
                .any(|l| (i64::from(l.lo_hz)..=i64::from(l.hi_hz)).contains(&hz))
        };
        if !inside(i64::from(self.freq_hz)) {
            return Err(Refused::OutOfBand);
        }
        if let Some(d) = self.settings.duplex_hz {
            if !inside(i64::from(self.freq_hz) + i64::from(d)) {
                return Err(Refused::InputOutOfBand);
            }
        }
        Ok(())
    }

    /// Check, then tune, set the mode, filter and settings, and open the
    /// page. Nothing reaches `t` when the check fails.
    pub fn apply<T: Target>(&self, limits: &[Limit], t: &mut T) -> Result<(), Refused> {
        self.check(limits)?;
        t.set_mode(self.mode);
        t.tune(self.freq_hz);
        t.set_filter(self.filter);
        for s in self.settings.iter() {
            t.set(s);
        }
        t.open_page(self.page);
        Ok(())
    }
}

impl Settings {
    /// The settings that are set, in file order.
    pub fn iter(&self) -> impl Iterator<Item = Setting> {
        [
            self.ft8_offset_hz.map(Setting::Ft8OffsetHz),
            self.cw_wpm.map(Setting::CwWpm),
            self.cw_pitch_hz.map(Setting::CwPitchHz),
            self.aprs_path.map(Setting::AprsPath),
            self.duplex_hz.map(Setting::DuplexHz),
            self.tone_dhz.map(Setting::ToneDhz),
            self.dcs.map(Setting::Dcs),
        ]
        .into_iter()
        .flatten()
    }
}

fn set_key(s: &mut Settings, key: &[u8], val: &[u8]) -> Result<(), LineError> {
    fn put<T>(slot: &mut Option<T>, v: Option<T>) -> Result<(), LineError> {
        if slot.is_some() {
            return Err(LineError::RepeatedSetting);
        }
        *slot = Some(v.ok_or(LineError::BadValue)?);
        Ok(())
    }
    let is = |k: &[u8]| key.eq_ignore_ascii_case(k);
    if is(b"ft8off") {
        put(
            &mut s.ft8_offset_hz,
            parse_u32(val)
                .filter(|v| (100..=3000).contains(v))
                .map(|v| v as u16),
        )
    } else if is(b"wpm") {
        put(
            &mut s.cw_wpm,
            parse_u32(val)
                .filter(|v| (5..=60).contains(v))
                .map(|v| v as u8),
        )
    } else if is(b"pitch") {
        put(
            &mut s.cw_pitch_hz,
            parse_u32(val)
                .filter(|v| (300..=1000).contains(v))
                .map(|v| v as u16),
        )
    } else if is(b"path") {
        put(&mut s.aprs_path, Path::parse(val))
    } else if is(b"duplex") {
        put(
            &mut s.duplex_hz,
            parse_i32(val).filter(|v| *v != 0 && v.unsigned_abs() <= 20_000_000),
        )
    } else if is(b"tone") {
        put(&mut s.tone_dhz, parse_tone(val))
    } else if is(b"dcs") {
        let octal = val.len() == 3 && val.iter().all(|c| (b'0'..=b'7').contains(c));
        put(
            &mut s.dcs,
            parse_u32(val).filter(|v| octal && *v > 0).map(|v| v as u16),
        )
    } else {
        Err(LineError::UnknownSetting)
    }
}

struct Writer<'a> {
    out: &'a mut [u8],
    n: usize,
}

impl Writer<'_> {
    fn put(&mut self, b: &[u8]) -> Option<()> {
        let end = self.n.checked_add(b.len())?;
        self.out.get_mut(self.n..end)?.copy_from_slice(b);
        self.n = end;
        Some(())
    }
    fn num(&mut self, v: i64) -> Option<()> {
        let mut d = [0u8; 20];
        let mut i = d.len();
        let neg = v < 0;
        let mut u = v.unsigned_abs();
        loop {
            i -= 1;
            *d.get_mut(i)? = b'0' + (u % 10) as u8;
            u /= 10;
            if u == 0 || i == 1 {
                break;
            }
        }
        if neg {
            self.put(b"-")?;
        }
        self.put(d.get(i..)?)
    }
}

/// Where a line error happened.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct LineReport {
    /// 1-based line number in the file.
    pub line: u32,
    pub error: LineError,
}

/// How many line errors are kept for the screen (the count goes on).
pub const KEPT_ERRORS: usize = 8;

/// Up to `N` presets, read from the file a line at a time.
#[derive(Clone, Copy, Debug)]
pub struct List<const N: usize> {
    items: [Option<Preset>; N],
    len: usize,
    /// Lines read since [`List::clear`].
    pub lines: u32,
    /// Lines refused.
    pub errors: u32,
    reports: [Option<LineReport>; KEPT_ERRORS],
}

impl<const N: usize> Default for List<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> List<N> {
    pub const fn new() -> Self {
        List {
            items: [None; N],
            len: 0,
            lines: 0,
            errors: 0,
            reports: [None; KEPT_ERRORS],
        }
    }

    pub fn clear(&mut self) {
        *self = Self::new();
    }

    /// Read one line of the file. `Ok(true)` added a preset, `Ok(false)`
    /// was blank or a comment; an error is counted and kept with its line
    /// number, and the rest of the file still loads.
    pub fn load_line(&mut self, raw: &[u8]) -> Result<bool, LineError> {
        self.lines = self.lines.wrapping_add(1);
        let r = match Preset::parse(raw) {
            Ok(Some(p)) => self.add(p).map(|()| true),
            Ok(None) => Ok(false),
            Err(e) => Err(e),
        };
        if let Err(e) = r {
            self.errors = self.errors.wrapping_add(1);
            if let Some(slot) = self.reports.iter_mut().find(|s| s.is_none()) {
                *slot = Some(LineReport {
                    line: self.lines,
                    error: e,
                });
            }
        }
        r
    }

    /// Add a preset (names are unique, any case).
    pub fn add(&mut self, p: Preset) -> Result<(), LineError> {
        if self.find(p.name()).is_some() {
            return Err(LineError::DuplicateName);
        }
        let slot = self.items.get_mut(self.len).ok_or(LineError::Full)?;
        *slot = Some(p);
        self.len += 1;
        Ok(())
    }

    /// Replace preset `i` (the editor). Refused if another preset has the
    /// new name.
    pub fn replace(&mut self, i: usize, p: Preset) -> Result<(), LineError> {
        if self.find(p.name()).is_some_and(|j| j != i) {
            return Err(LineError::DuplicateName);
        }
        if i >= self.len {
            return Err(LineError::Fields);
        }
        let slot = self.items.get_mut(i).ok_or(LineError::Fields)?;
        *slot = Some(p);
        Ok(())
    }

    /// Remove preset `i`, keeping the order of the rest.
    pub fn remove(&mut self, i: usize) -> bool {
        if i >= self.len {
            return false;
        }
        let Some(tail) = self.items.get_mut(i..self.len) else {
            return false;
        };
        tail.rotate_left(1);
        if let Some(last) = tail.last_mut() {
            *last = None;
        }
        self.len -= 1;
        true
    }

    pub fn find(&self, name: &[u8]) -> Option<usize> {
        self.iter()
            .position(|p| p.name().eq_ignore_ascii_case(name))
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn get(&self, i: usize) -> Option<&Preset> {
        self.items.get(i).and_then(|s| s.as_ref())
    }

    pub fn iter(&self) -> impl Iterator<Item = &Preset> {
        self.items.iter().map_while(|s| s.as_ref())
    }

    /// The first [`KEPT_ERRORS`] line errors.
    pub fn reports(&self) -> impl Iterator<Item = &LineReport> {
        self.reports.iter().map_while(|s| s.as_ref())
    }

    /// Load the shipped defaults (after clearing).
    pub fn load_defaults(&mut self) {
        self.clear();
        for line in DEFAULTS {
            let _ = self.load_line(line.as_bytes()); // the defaults are tested to load
        }
    }
}

/// First line of a written file.
pub const HEADER: &str =
    "# ShackBox presets v1: name;frequency;mode;filter;page[;key=value]... (docs/PRESETS.md)";

/// The presets shipped on the card. Common calling frequencies (North
/// America / IARU Region 2 for APRS and the Winlink packet channel; check
/// your region: APRS is 144.800 in Europe, 145.175 in Australia). Edit or
/// delete them freely.
pub const DEFAULTS: [&str; 5] = [
    "POTA 20m CW;14062000;CW;2;POTA;wpm=20;pitch=600",
    "FT8 40m;7074000;USB;1;FT8;ft8off=1500",
    "FT8 20m;14074000;USB;1;FT8;ft8off=1500",
    "2m APRS;144390000;FM;1;APRS;path=WIDE1-1,WIDE2-1",
    "Winlink 2m packet;145010000;FM;1;WINLINK",
];
