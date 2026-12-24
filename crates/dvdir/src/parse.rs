//! Parsers for the published digital-voice host-file formats and for the
//! user CSV of D-STAR repeaters and talk-group names.
//!
//! Each parser reads one line (without its end of line) and returns
//! `Ok(None)` for a blank line or a comment, `Ok(Some(entry))` for a usable
//! line, or an [`LineError`]. None of them ever panics on bad input.
//!
//! The host-file field layouts are from the published description of the
//! amateur digital-voice host files (one entry per line; see
//! docs/DVDIR_FORMAT.md and docs/PROVENANCE.md for the source and the
//! column order of each). No gateway or reflector source code was read.
//!
//! A line containing `#` is treated as having a comment from the first `#`
//! to the end (the published rule is that such a line is ignored; stripping
//! from `#` is the forgiving form and never keeps a half line as data).
//!
//! **Passwords are never kept.** The DMR master format carries a password;
//! [`Parser::dmr_line`] reads past it and drops it, so no password is ever
//! written into an [`Entry`] or the card file.

use crate::{copy_text, Entry, Kind, HOST_LEN, LOC_LEN, NAME_LEN};

/// Most fields a single line may hold.
const MAX_COLS: usize = 12;

/// Why a line could not be used.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LineError {
    /// Too few fields for the format.
    Short,
    /// A number or port that is not a plain non-negative decimal, or out of
    /// range.
    BadValue,
    /// A host that is empty, has a space, or is longer than [`HOST_LEN`].
    BadHost,
    /// A header row that lacks a required column (CSV parsers).
    BadHeader,
    /// Too many fields, or a field longer than its cap.
    TooLong,
}

/// Counts lines read and lines that could not be used, shared across the
/// several parsers while one file is read.
#[derive(Clone, Copy, Debug, Default)]
pub struct Parser {
    pub lines: u32,
    pub errors: u32,
    /// For the CSV parsers, the header columns once seen.
    repeater_cols: Option<RptCols>,
    tg_cols: Option<TgCols>,
}

impl Parser {
    pub const fn new() -> Self {
        Parser {
            lines: 0,
            errors: 0,
            repeater_cols: None,
            tg_cols: None,
        }
    }

    fn track<T>(&mut self, r: Result<Option<T>, LineError>) -> Result<Option<T>, LineError> {
        self.lines = self.lines.wrapping_add(1);
        if r.is_err() {
            self.errors = self.errors.wrapping_add(1);
        }
        r
    }

    /// `DMR_Hosts.txt`: `name dmrid host password port` (whitespace). The
    /// password is read and dropped. `name`, `host` required.
    pub fn dmr_line(&mut self, raw: &[u8]) -> Result<Option<Entry>, LineError> {
        let r = dmr_line_inner(raw);
        self.track(r)
    }

    /// `XLXHosts.txt`: `name;host;default_room` (semicolon). `name` is the
    /// XLX number, `default_room` a module number (4001 = A).
    pub fn xlx_line(&mut self, raw: &[u8]) -> Result<Option<Entry>, LineError> {
        let r = xlx_line_inner(raw);
        self.track(r)
    }

    /// `YSFHosts.txt`: `id;name;description;host;port;default_room` (semicolon).
    pub fn ysf_line(&mut self, raw: &[u8]) -> Result<Option<Entry>, LineError> {
        let r = ysf_line_inner(raw);
        self.track(r)
    }

    /// `M17Hosts.txt`: `name host port` (whitespace), name like `M17-XXX`.
    pub fn m17_line(&mut self, raw: &[u8]) -> Result<Option<Entry>, LineError> {
        let r = numberless_host_port(raw, Kind::M17Reflector);
        self.track(r)
    }

    /// `P25Hosts.txt`: `number host port` (whitespace).
    pub fn p25_line(&mut self, raw: &[u8]) -> Result<Option<Entry>, LineError> {
        let r = number_host_port(raw, Kind::P25Reflector);
        self.track(r)
    }

    /// `NXDNHosts.txt`: `number host port` (whitespace).
    pub fn nxdn_line(&mut self, raw: &[u8]) -> Result<Option<Entry>, LineError> {
        let r = number_host_port(raw, Kind::NxdnReflector);
        self.track(r)
    }

    /// `FCSHosts.txt`: `designator;name[;description]` (semicolon). The
    /// designator is `FCS` followed by digits (the server and room, e.g.
    /// `FCS00199` = FCS001 room 99); `name` and any description are the room
    /// text. There is **no host or port in the file**: the reflector address
    /// and port are derived from the room ID at link time, so the entry's
    /// host stays empty. FCS is carried but not linkable yet
    /// ([`Kind::FcsReflector`] is unsupported).
    pub fn fcs_line(&mut self, raw: &[u8]) -> Result<Option<Entry>, LineError> {
        let r = fcs_line_inner(raw);
        self.track(r)
    }

    /// A D-STAR reflector host line: `name host` (whitespace). `kind` must
    /// be one of [`Kind::DstarXrf`], [`Kind::DstarRef`], [`Kind::DstarDcs`].
    pub fn dstar_reflector_line(
        &mut self,
        raw: &[u8],
        kind: Kind,
    ) -> Result<Option<Entry>, LineError> {
        let r = dstar_reflector_inner(raw, kind);
        self.track(r)
    }

    /// A D-STAR reflector line whose kind is taken from the name's prefix
    /// (`XRF`/`REF`/`DCS`); an unknown prefix is [`LineError::BadValue`].
    pub fn dstar_reflector_auto(&mut self, raw: &[u8]) -> Result<Option<Entry>, LineError> {
        let line = strip_comment(raw);
        if line.is_empty() {
            self.lines = self.lines.wrapping_add(1);
            return Ok(None);
        }
        let kind = {
            let up = |p: &[u8]| {
                line.len() >= 3 && line.get(..3).is_some_and(|s| s.eq_ignore_ascii_case(p))
            };
            if up(b"XRF") {
                Kind::DstarXrf
            } else if up(b"REF") {
                Kind::DstarRef
            } else if up(b"DCS") {
                Kind::DstarDcs
            } else {
                self.track::<Entry>(Err(LineError::BadValue))?;
                return Err(LineError::BadValue);
            }
        };
        self.dstar_reflector_line(raw, kind)
    }

    /// A line of the user D-STAR-repeater CSV. The first non-blank,
    /// non-comment line is the header; required columns are CALL, LAT, LON.
    /// Known columns: CALL, GATEWAY, MODULE, FREQUENCY/FREQ, LAT, LON,
    /// NAME/LOCATION.
    pub fn repeater_line(&mut self, raw: &[u8]) -> Result<Option<Entry>, LineError> {
        self.lines = self.lines.wrapping_add(1);
        let r = self.repeater_inner(raw);
        if r.is_err() {
            self.errors = self.errors.wrapping_add(1);
        }
        r
    }

    /// A line of the talk-group CSV. Header required columns: NUMBER, NAME.
    /// Known columns: NETWORK, NUMBER/TG, NAME.
    pub fn tg_line(&mut self, raw: &[u8]) -> Result<Option<Entry>, LineError> {
        self.lines = self.lines.wrapping_add(1);
        let r = self.tg_inner(raw);
        if r.is_err() {
            self.errors = self.errors.wrapping_add(1);
        }
        r
    }

    fn repeater_inner(&mut self, raw: &[u8]) -> Result<Option<Entry>, LineError> {
        let line = strip_comment(raw);
        if line.is_empty() {
            return Ok(None);
        }
        let mut f: [&[u8]; MAX_COLS] = [&[]; MAX_COLS];
        let n = split(line, b',', &mut f).ok_or(LineError::TooLong)?;
        let fields = f.get(..n).unwrap_or(&[]);
        let Some(c) = self.repeater_cols else {
            let mut c = RptCols::default();
            for (i, name) in fields.iter().enumerate() {
                let nm = trim(name);
                let is = |t: &[u8]| nm.eq_ignore_ascii_case(t);
                let i = Some(i as u8);
                if is(b"CALL") || is(b"CALLSIGN") {
                    c.call = i;
                } else if is(b"GATEWAY") || is(b"GW") {
                    c.gateway = i;
                } else if is(b"MODULE") || is(b"MOD") {
                    c.module = i;
                } else if is(b"FREQUENCY") || is(b"FREQ") || is(b"OUTPUT") {
                    c.freq = i;
                } else if is(b"LAT") || is(b"LATITUDE") {
                    c.lat = i;
                } else if is(b"LON") || is(b"LONG") || is(b"LONGITUDE") {
                    c.lon = i;
                } else if is(b"NAME") || is(b"LOCATION") || is(b"QTH") {
                    c.name = i;
                }
            }
            if c.call.is_none() || c.lat.is_none() || c.lon.is_none() {
                return Err(LineError::BadHeader);
            }
            self.repeater_cols = Some(c);
            return Ok(None);
        };
        let get = |col: Option<u8>| {
            col.and_then(|i| fields.get(usize::from(i)))
                .map(|s| trim(s))
                .unwrap_or(&[])
        };
        let mut e = Entry::new(Kind::DstarRepeater);
        let call = get(c.call);
        if call.is_empty() {
            return Err(LineError::BadValue);
        }
        copy_text(&mut e.name, call);
        set_host_opt(&mut e.host, get(c.gateway))?;
        copy_text(&mut e.loc, get(c.name));
        if let Some(m) = get(c.module).first() {
            if m.is_ascii_alphabetic() {
                e.flags = u16::from(m.to_ascii_uppercase());
            }
        }
        let freq = get(c.freq);
        if !freq.is_empty() {
            e.number = fixed3(freq)
                .and_then(|v| u32::try_from(v).ok())
                .ok_or(LineError::BadValue)?;
        }
        let lat = fixed7(get(c.lat)).filter(|v| v.abs() <= 900_000_000);
        let lon = fixed7(get(c.lon)).filter(|v| v.abs() <= 1_800_000_000);
        let (Some(lat), Some(lon)) = (lat, lon) else {
            return Err(LineError::BadValue);
        };
        e.lat_e7 = lat;
        e.lon_e7 = lon;
        Ok(Some(e))
    }

    fn tg_inner(&mut self, raw: &[u8]) -> Result<Option<Entry>, LineError> {
        let line = strip_comment(raw);
        if line.is_empty() {
            return Ok(None);
        }
        let mut f: [&[u8]; MAX_COLS] = [&[]; MAX_COLS];
        let n = split(line, b',', &mut f).ok_or(LineError::TooLong)?;
        let fields = f.get(..n).unwrap_or(&[]);
        let Some(c) = self.tg_cols else {
            let mut c = TgCols::default();
            for (i, name) in fields.iter().enumerate() {
                let nm = trim(name);
                let is = |t: &[u8]| nm.eq_ignore_ascii_case(t);
                let i = Some(i as u8);
                if is(b"NUMBER") || is(b"TG") || is(b"TALKGROUP") {
                    c.number = i;
                } else if is(b"NAME") {
                    c.name = i;
                } else if is(b"NETWORK") || is(b"NET") {
                    c.network = i;
                }
            }
            if c.number.is_none() || c.name.is_none() {
                return Err(LineError::BadHeader);
            }
            self.tg_cols = Some(c);
            return Ok(None);
        };
        let get = |col: Option<u8>| {
            col.and_then(|i| fields.get(usize::from(i)))
                .map(|s| trim(s))
                .unwrap_or(&[])
        };
        let mut e = Entry::new(Kind::TalkGroup);
        e.number = u32_dec(get(c.number)).ok_or(LineError::BadValue)?;
        let name = get(c.name);
        if name.is_empty() {
            return Err(LineError::BadValue);
        }
        copy_text(&mut e.name, name);
        copy_text(&mut e.loc, get(c.network));
        Ok(Some(e))
    }
}

#[derive(Clone, Copy, Debug, Default)]
struct RptCols {
    call: Option<u8>,
    gateway: Option<u8>,
    module: Option<u8>,
    freq: Option<u8>,
    lat: Option<u8>,
    lon: Option<u8>,
    name: Option<u8>,
}

#[derive(Clone, Copy, Debug, Default)]
struct TgCols {
    number: Option<u8>,
    name: Option<u8>,
    network: Option<u8>,
}

// --- shared format helpers ----------------------------------------------

fn dmr_line_inner(raw: &[u8]) -> Result<Option<Entry>, LineError> {
    let line = strip_comment(raw);
    if line.is_empty() {
        return Ok(None);
    }
    let mut f: [&[u8]; MAX_COLS] = [&[]; MAX_COLS];
    let n = split_ws(line, &mut f).ok_or(LineError::TooLong)?;
    let fields = f.get(..n).unwrap_or(&[]);
    // name dmrid host [password] [port]; dmrid is usually 0000.
    if n < 3 {
        return Err(LineError::Short);
    }
    let mut e = Entry::new(Kind::DmrMaster);
    copy_text(&mut e.name, trim(fields.first().copied().unwrap_or(&[])));
    e.number = u32_dec(trim(fields.get(1).copied().unwrap_or(&[]))).unwrap_or(0);
    set_host(&mut e.host, trim(fields.get(2).copied().unwrap_or(&[])))?;
    // fields[3] is the password: read and DROP it. The port, if present, is
    // the last field after it.
    if let Some(p) = fields.get(4) {
        e.port = port(trim(p))?;
    }
    Ok(Some(e))
}

fn xlx_line_inner(raw: &[u8]) -> Result<Option<Entry>, LineError> {
    let line = strip_comment(raw);
    if line.is_empty() {
        return Ok(None);
    }
    let mut f: [&[u8]; MAX_COLS] = [&[]; MAX_COLS];
    let n = split(line, b';', &mut f).ok_or(LineError::TooLong)?;
    let fields = f.get(..n).unwrap_or(&[]);
    if n < 2 {
        return Err(LineError::Short);
    }
    let mut e = Entry::new(Kind::Xlx);
    let name = trim(fields.first().copied().unwrap_or(&[]));
    copy_text(&mut e.name, name);
    e.number = u32_dec(name).unwrap_or(0);
    set_host(&mut e.host, trim(fields.get(1).copied().unwrap_or(&[])))?;
    // field 2 is a default room (module number), kept in the location text.
    if let Some(room) = fields.get(2) {
        copy_text(&mut e.loc, trim(room));
    }
    Ok(Some(e))
}

fn ysf_line_inner(raw: &[u8]) -> Result<Option<Entry>, LineError> {
    let line = strip_comment(raw);
    if line.is_empty() {
        return Ok(None);
    }
    let mut f: [&[u8]; MAX_COLS] = [&[]; MAX_COLS];
    let n = split(line, b';', &mut f).ok_or(LineError::TooLong)?;
    let fields = f.get(..n).unwrap_or(&[]);
    // id;name;description;host;port;[default_room]
    if n < 5 {
        return Err(LineError::Short);
    }
    let mut e = Entry::new(Kind::YsfReflector);
    e.number = u32_dec(trim(fields.first().copied().unwrap_or(&[]))).unwrap_or(0);
    copy_text(&mut e.name, trim(fields.get(1).copied().unwrap_or(&[])));
    copy_text(&mut e.loc, trim(fields.get(2).copied().unwrap_or(&[])));
    set_host(&mut e.host, trim(fields.get(3).copied().unwrap_or(&[])))?;
    e.port = port(trim(fields.get(4).copied().unwrap_or(&[])))?;
    Ok(Some(e))
}

/// `designator;name[;description]` (semicolon), an FCS reflector room. The
/// designator is `FCS` + digits; there is no host or port in the file (both
/// are derived from the room ID), so the host stays empty.
fn fcs_line_inner(raw: &[u8]) -> Result<Option<Entry>, LineError> {
    let line = strip_comment(raw);
    if line.is_empty() {
        return Ok(None);
    }
    let mut f: [&[u8]; MAX_COLS] = [&[]; MAX_COLS];
    let n = split(line, b';', &mut f).ok_or(LineError::TooLong)?;
    let fields = f.get(..n).unwrap_or(&[]);
    if n < 1 {
        return Err(LineError::Short);
    }
    let des = trim(fields.first().copied().unwrap_or(&[]));
    // The designator must be "FCS" (any case) followed by at least one digit.
    if des.len() < 4 || !des.get(..3).is_some_and(|s| s.eq_ignore_ascii_case(b"FCS")) {
        return Err(LineError::BadValue);
    }
    let digits = des.get(3..).unwrap_or(&[]);
    if digits.is_empty() || !digits.iter().all(|c| c.is_ascii_digit()) {
        return Err(LineError::BadValue);
    }
    let mut e = Entry::new(Kind::FcsReflector);
    copy_text(&mut e.name, des);
    // The room id's digits (server + room); saturates past u32 rather than
    // refusing a very long designator.
    e.number = u32_dec(digits).unwrap_or(0);
    // The room name/description, if the file carries it, goes in `loc`.
    copy_text(&mut e.loc, trim(fields.get(1).copied().unwrap_or(&[])));
    // No host or port: they are derived from the room id at link time.
    Ok(Some(e))
}

/// `number host port` (whitespace), e.g. P25/NXDN.
fn number_host_port(raw: &[u8], kind: Kind) -> Result<Option<Entry>, LineError> {
    let line = strip_comment(raw);
    if line.is_empty() {
        return Ok(None);
    }
    let mut f: [&[u8]; MAX_COLS] = [&[]; MAX_COLS];
    let n = split_ws(line, &mut f).ok_or(LineError::TooLong)?;
    let fields = f.get(..n).unwrap_or(&[]);
    if n < 2 {
        return Err(LineError::Short);
    }
    let mut e = Entry::new(kind);
    let num = trim(fields.first().copied().unwrap_or(&[]));
    e.number = u32_dec(num).ok_or(LineError::BadValue)?;
    copy_text(&mut e.name, num);
    set_host(&mut e.host, trim(fields.get(1).copied().unwrap_or(&[])))?;
    if let Some(p) = fields.get(2) {
        e.port = port(trim(p))?;
    }
    Ok(Some(e))
}

/// `name host port` (whitespace), e.g. M17.
fn numberless_host_port(raw: &[u8], kind: Kind) -> Result<Option<Entry>, LineError> {
    let line = strip_comment(raw);
    if line.is_empty() {
        return Ok(None);
    }
    let mut f: [&[u8]; MAX_COLS] = [&[]; MAX_COLS];
    let n = split_ws(line, &mut f).ok_or(LineError::TooLong)?;
    let fields = f.get(..n).unwrap_or(&[]);
    if n < 2 {
        return Err(LineError::Short);
    }
    let mut e = Entry::new(kind);
    copy_text(&mut e.name, trim(fields.first().copied().unwrap_or(&[])));
    set_host(&mut e.host, trim(fields.get(1).copied().unwrap_or(&[])))?;
    if let Some(p) = fields.get(2) {
        e.port = port(trim(p))?;
    }
    Ok(Some(e))
}

/// `name host` (whitespace), a D-STAR reflector; no port in the file.
fn dstar_reflector_inner(raw: &[u8], kind: Kind) -> Result<Option<Entry>, LineError> {
    let line = strip_comment(raw);
    if line.is_empty() {
        return Ok(None);
    }
    let mut f: [&[u8]; MAX_COLS] = [&[]; MAX_COLS];
    let n = split_ws(line, &mut f).ok_or(LineError::TooLong)?;
    let fields = f.get(..n).unwrap_or(&[]);
    if n < 2 {
        return Err(LineError::Short);
    }
    let mut e = Entry::new(kind);
    copy_text(&mut e.name, trim(fields.first().copied().unwrap_or(&[])));
    set_host(&mut e.host, trim(fields.get(1).copied().unwrap_or(&[])))?;
    Ok(Some(e))
}

// --- small field helpers -------------------------------------------------

/// Everything before the first `#`, trimmed of surrounding whitespace.
fn strip_comment(raw: &[u8]) -> &[u8] {
    let end = raw.iter().position(|&c| c == b'#').unwrap_or(raw.len());
    trim(raw.get(..end).unwrap_or(&[]))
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

/// Split on runs of whitespace. `None` if more than `out.len()` fields.
fn split_ws<'a>(line: &'a [u8], out: &mut [&'a [u8]; MAX_COLS]) -> Option<usize> {
    let mut n = 0;
    let mut i = 0;
    loop {
        while line.get(i).is_some_and(|c| c.is_ascii_whitespace()) {
            i += 1;
        }
        if i >= line.len() {
            return Some(n);
        }
        let start = i;
        while line.get(i).is_some_and(|c| !c.is_ascii_whitespace()) {
            i += 1;
        }
        *out.get_mut(n)? = line.get(start..i)?;
        n += 1;
    }
}

/// Split on a single-byte separator (no quoting). `None` if too many.
fn split<'a>(line: &'a [u8], sep: u8, out: &mut [&'a [u8]; MAX_COLS]) -> Option<usize> {
    let mut n = 0;
    let mut start = 0;
    for i in 0..=line.len() {
        if i == line.len() || line.get(i) == Some(&sep) {
            *out.get_mut(n)? = line.get(start..i)?;
            n += 1;
            start = i + 1;
        }
    }
    Some(n)
}

fn set_host(dst: &mut [u8; HOST_LEN], h: &[u8]) -> Result<(), LineError> {
    if h.is_empty() || h.iter().any(|&c| c.is_ascii_whitespace()) {
        return Err(LineError::BadHost);
    }
    if h.len() > HOST_LEN {
        return Err(LineError::BadHost);
    }
    copy_text(dst, h);
    Ok(())
}

fn set_host_opt(dst: &mut [u8; HOST_LEN], h: &[u8]) -> Result<(), LineError> {
    if h.is_empty() {
        return Ok(());
    }
    set_host(dst, h)
}

/// A plain non-negative decimal into u32, or `None`.
fn u32_dec(s: &[u8]) -> Option<u32> {
    if s.is_empty() {
        return None;
    }
    let mut v: u32 = 0;
    for &c in s {
        let d = c.checked_sub(b'0').filter(|d| *d <= 9)?;
        v = v.checked_mul(10)?.checked_add(u32::from(d))?;
    }
    Some(v)
}

/// A port 1..=65535, or [`LineError::BadValue`]. An empty string → port 0
/// (use the protocol default).
fn port(s: &[u8]) -> Result<u16, LineError> {
    if s.is_empty() {
        return Ok(0);
    }
    let v = u32_dec(s).ok_or(LineError::BadValue)?;
    u16::try_from(v).map_err(|_| LineError::BadValue)
}

/// A decimal with up to 3 fractional digits into thousandths (kHz from
/// MHz-less, i.e. a frequency already in kHz with optional fraction), or a
/// plain integer. At most 9 integer digits. `None` on anything else.
fn fixed3(s: &[u8]) -> Option<i64> {
    fixed(s, 3)
}

/// A decimal into 1e-7 units (degrees), or `None`.
fn fixed7(s: &[u8]) -> Option<i32> {
    fixed(s, 7).and_then(|v| i32::try_from(v).ok())
}

/// Parse a decimal with `places` fractional digits into a scaled integer.
fn fixed(s: &[u8], places: u32) -> Option<i64> {
    let s = trim(s);
    let (neg, s) = match s.split_first() {
        Some((b'-', r)) => (true, r),
        Some((b'+', r)) => (false, r),
        _ => (false, s),
    };
    let mut int: i64 = 0;
    let mut frac: i64 = 0;
    let mut fd = 0u32;
    let mut in_frac = false;
    let mut any = false;
    let mut idigits = 0;
    for &c in s {
        match c {
            b'0'..=b'9' => {
                any = true;
                let d = i64::from(c - b'0');
                if in_frac {
                    if fd < places {
                        frac = frac.checked_mul(10)?.checked_add(d)?;
                        fd += 1;
                    }
                } else {
                    idigits += 1;
                    if idigits > 9 {
                        return None;
                    }
                    int = int.checked_mul(10)?.checked_add(d)?;
                }
            }
            b'.' if !in_frac => in_frac = true,
            _ => return None,
        }
    }
    if !any {
        return None;
    }
    let mut v = int;
    for _ in 0..places {
        v = v.checked_mul(10)?;
    }
    for _ in fd..places {
        frac = frac.checked_mul(10)?;
    }
    v = v.checked_add(frac)?;
    Some(if neg { -v } else { v })
}

/// Public helper: a 4- or 6-character Maidenhead grid to 1e-7 degrees
/// (centre of the square), for a repeater CSV that gives a grid instead of
/// latitude and longitude. `None` on a bad grid.
pub fn grid_to_pos(grid: &[u8]) -> Option<(i32, i32)> {
    let g = trim(grid);
    if g.len() != 4 && g.len() != 6 {
        return None;
    }
    let a = (g.first()?.to_ascii_uppercase())
        .checked_sub(b'A')
        .filter(|v| *v < 18)?;
    let b = (g.get(1)?.to_ascii_uppercase())
        .checked_sub(b'A')
        .filter(|v| *v < 18)?;
    let c = g.get(2)?.checked_sub(b'0').filter(|v| *v <= 9)?;
    let d = g.get(3)?.checked_sub(b'0').filter(|v| *v <= 9)?;
    // Longitude: 20 deg per field, 2 deg per square; latitude half that.
    let mut lon_deg = f64::from(a) * 20.0 + f64::from(c) * 2.0 - 180.0;
    let mut lat_deg = f64::from(b) * 10.0 + f64::from(d) * 1.0 - 90.0;
    let (mut lon_sq, mut lat_sq) = (2.0, 1.0);
    if g.len() == 6 {
        let e = (g.get(4)?.to_ascii_uppercase())
            .checked_sub(b'A')
            .filter(|v| *v < 24)?;
        let f = (g.get(5)?.to_ascii_uppercase())
            .checked_sub(b'A')
            .filter(|v| *v < 24)?;
        lon_deg += f64::from(e) * (2.0 / 24.0);
        lat_deg += f64::from(f) * (1.0 / 24.0);
        lon_sq = 2.0 / 24.0;
        lat_sq = 1.0 / 24.0;
    }
    lon_deg += lon_sq / 2.0;
    lat_deg += lat_sq / 2.0;
    let lon = libm::round(lon_deg * 1e7);
    let lat = libm::round(lat_deg * 1e7);
    Some((lat as i32, lon as i32))
}

// Silence unused warnings for the name-length and loc-length caps that the
// copy helpers enforce; they are part of the public contract.
const _: () = {
    assert!(NAME_LEN >= 8);
    assert!(LOC_LEN >= 8);
};
