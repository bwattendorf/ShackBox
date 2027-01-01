//! Repeater directory by GPS: the user's own repeater list (a CSV file on
//! the card, format in docs/REPEATERS.md) read one line at a time, and the
//! nearest repeaters to the radio kept, optionally only those on chosen
//! bands and modes and only those ahead (within a cone around the course).
//! No list is shipped: directories such as RepeaterBook may not be
//! redistributed, so the user brings a file they may use.
//!
//! Integer coordinates (1e-7 degree) and frequencies (kHz); no allocation.
#![no_std]

/// Longest call kept (bytes).
pub const CALL_LEN: usize = 10;
/// Longest name kept (bytes).
pub const NAME_LEN: usize = 24;
/// Most columns in a line.
const MAX_COLS: usize = 24;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mode {
    Fm,
    /// Narrow FM.
    Nfm,
    /// D-STAR.
    Dv,
    Dmr,
    /// System Fusion / C4FM.
    Ysf,
    P25,
    Nxdn,
    M17,
    Other,
}

impl Mode {
    pub const fn bit(self) -> u32 {
        1 << (self as u32)
    }
    fn parse(s: &[u8]) -> Mode {
        let eq = |t: &[u8]| s.eq_ignore_ascii_case(t);
        if s.is_empty() || eq(b"FM") || eq(b"ANALOG") {
            Mode::Fm
        } else if eq(b"NFM") {
            Mode::Nfm
        } else if eq(b"DV") || eq(b"DSTAR") || eq(b"D-STAR") {
            Mode::Dv
        } else if eq(b"DMR") {
            Mode::Dmr
        } else if eq(b"YSF") || eq(b"C4FM") || eq(b"FUSION") {
            Mode::Ysf
        } else if eq(b"P25") {
            Mode::P25
        } else if eq(b"NXDN") {
            Mode::Nxdn
        } else if eq(b"M17") {
            Mode::M17
        } else {
            Mode::Other
        }
    }
}

/// Amateur bands the IC-705 covers, for filtering (bit = index).
pub const BANDS: [(u32, u32); 5] = [
    (28_000, 29_700),
    (50_000, 54_000),
    (144_000, 148_000),
    (222_000, 225_000),
    (420_000, 450_000),
];

/// Bit of the band `khz` is in, or 0 when in none of [`BANDS`].
pub fn band_bit(khz: u32) -> u32 {
    BANDS
        .iter()
        .position(|&(lo, hi)| (lo..=hi).contains(&khz))
        .map_or(0, |i| 1 << i)
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Repeater {
    /// Output (what the radio listens to), kHz.
    pub out_khz: u32,
    /// Input minus output, kHz (0 simplex).
    pub offset_khz: i32,
    /// CTCSS in tenths of a Hz, 0 none.
    pub tone_dhz: u16,
    /// DCS code, 0 none.
    pub dcs: u16,
    pub mode: Mode,
    pub call: [u8; CALL_LEN],
    pub name: [u8; NAME_LEN],
    /// [`NO_POS`] when the list gives no position ([`Repeater::has_pos`]).
    pub lat_e7: i32,
    pub lon_e7: i32,
}

/// `lat_e7` of a repeater whose position the list leaves empty.
pub const NO_POS: i32 = i32::MIN;
/// `dist_m` of a repeater without a position.
pub const NO_DIST: u32 = u32::MAX;

impl Repeater {
    pub const fn has_pos(&self) -> bool {
        self.lat_e7 != NO_POS
    }
}

/// Why a line was not used.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LineError {
    /// The header lacks FREQUENCY, LAT or LON.
    BadHeader,
    /// A required value missing or unreadable.
    BadValue,
    /// Too many columns, or a field too long.
    TooLong,
}

/// Parse a decimal like `-71.123456` or `146.94` into an integer with
/// `places` decimal places (rounded towards zero past them). At most 9
/// integer digits.
pub fn fixed(s: &[u8], places: u32) -> Option<i64> {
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
                        frac = frac * 10 + d;
                        fd += 1;
                    }
                } else {
                    idigits += 1;
                    if idigits > 9 {
                        return None;
                    }
                    int = int * 10 + d;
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
        v *= 10;
    }
    for _ in fd..places {
        frac *= 10;
    }
    v += frac;
    Some(if neg { -v } else { v })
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

/// Split a CSV line into fields (double quotes around a field allowed,
/// `""` inside them is a quote). Returns how many, or `None` if more than
/// `out.len()`.
fn split<'a>(line: &'a [u8], out: &mut [&'a [u8]; MAX_COLS]) -> Option<usize> {
    let mut n = 0;
    let mut i = 0;
    loop {
        while line.get(i) == Some(&b' ') {
            i += 1;
        }
        let field;
        if line.get(i) == Some(&b'"') {
            let start = i + 1;
            let mut j = start;
            loop {
                match line.get(j) {
                    Some(b'"') if line.get(j + 1) == Some(&b'"') => j += 2,
                    Some(b'"') => break,
                    Some(_) => j += 1,
                    None => return None,
                }
            }
            field = line.get(start..j)?;
            i = j + 1;
            while line.get(i).is_some_and(|c| *c != b',') {
                i += 1;
            }
        } else {
            let start = i;
            while line.get(i).is_some_and(|c| *c != b',') {
                i += 1;
            }
            field = line.get(start..i)?;
        }
        *out.get_mut(n)? = field;
        n += 1;
        if line.get(i) == Some(&b',') {
            i += 1;
        } else {
            return Some(n);
        }
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
struct Cols {
    freq: Option<u8>,
    offset: Option<u8>,
    input: Option<u8>,
    tone: Option<u8>,
    dcs: Option<u8>,
    mode: Option<u8>,
    call: Option<u8>,
    name: Option<u8>,
    lat: Option<u8>,
    lon: Option<u8>,
}

/// Reads the CSV one line at a time.
#[derive(Clone, Copy, Debug, Default)]
pub struct Reader {
    cols: Option<Cols>,
    pub lines: u32,
    pub errors: u32,
}

impl Reader {
    pub const fn new() -> Self {
        Reader {
            cols: None,
            lines: 0,
            errors: 0,
        }
    }

    /// One line (without its end of line). `Ok(None)` for the header, a
    /// blank line or a `#` comment.
    pub fn line(&mut self, raw: &[u8]) -> Result<Option<Repeater>, LineError> {
        self.lines = self.lines.wrapping_add(1);
        let r = self.line_inner(raw);
        if r.is_err() {
            self.errors = self.errors.wrapping_add(1);
        }
        r
    }

    fn line_inner(&mut self, raw: &[u8]) -> Result<Option<Repeater>, LineError> {
        let line = trim(raw);
        if line.is_empty() || line.first() == Some(&b'#') {
            return Ok(None);
        }
        let mut f: [&[u8]; MAX_COLS] = [&[]; MAX_COLS];
        let n = split(line, &mut f).ok_or(LineError::TooLong)?;
        let fields = f.get(..n).unwrap_or(&[]);
        let Some(c) = self.cols else {
            // The first line that is not blank or a comment is the header.
            let mut c = Cols::default();
            for (i, name) in fields.iter().enumerate() {
                let nm = trim(name);
                let is = |t: &[u8]| nm.eq_ignore_ascii_case(t);
                let i = Some(i as u8);
                if is(b"FREQUENCY") || is(b"OUTPUT") || is(b"FREQ") {
                    c.freq = i;
                } else if is(b"OFFSET") {
                    c.offset = i;
                } else if is(b"INPUT") {
                    c.input = i;
                } else if is(b"TONE") || is(b"CTCSS") || is(b"PL") {
                    c.tone = i;
                } else if is(b"DCS") {
                    c.dcs = i;
                } else if is(b"MODE") {
                    c.mode = i;
                } else if is(b"CALL") || is(b"CALLSIGN") {
                    c.call = i;
                } else if is(b"NAME") || is(b"LOCATION") {
                    c.name = i;
                } else if is(b"LAT") || is(b"LATITUDE") {
                    c.lat = i;
                } else if is(b"LON") || is(b"LONG") || is(b"LONGITUDE") {
                    c.lon = i;
                }
            }
            if c.freq.is_none() || c.lat.is_none() || c.lon.is_none() {
                return Err(LineError::BadHeader);
            }
            self.cols = Some(c);
            return Ok(None);
        };
        let get = |col: Option<u8>| {
            col.and_then(|i| fields.get(usize::from(i)))
                .map(|s| trim(s))
                .unwrap_or(&[])
        };
        let khz = |s: &[u8]| fixed(s, 3).and_then(|v| i32::try_from(v).ok());
        let out = khz(get(c.freq))
            .filter(|v| *v > 0)
            .ok_or(LineError::BadValue)?;
        let offset = if !get(c.offset).is_empty() {
            khz(get(c.offset)).ok_or(LineError::BadValue)?
        } else if !get(c.input).is_empty() {
            khz(get(c.input)).ok_or(LineError::BadValue)? - out
        } else {
            0
        };
        let tone = get(c.tone);
        let tone_dhz = if tone.is_empty() || tone.eq_ignore_ascii_case(b"none") {
            0
        } else {
            fixed(tone, 1)
                .and_then(|v| u16::try_from(v).ok())
                .filter(|v| (600..=2600).contains(v))
                .ok_or(LineError::BadValue)?
        };
        let dcs_s = get(c.dcs);
        let dcs = if dcs_s.is_empty() {
            0
        } else {
            fixed(dcs_s, 0)
                .and_then(|v| u16::try_from(v).ok())
                .filter(|v| *v <= 777)
                .ok_or(LineError::BadValue)?
        };
        // Both empty: no position, as a repeater saved on the radio may
        // have none. One without the other, or unreadable: a bad line.
        let none = get(c.lat).is_empty() && get(c.lon).is_empty();
        let lat = fixed(get(c.lat), 7)
            .and_then(|v| i32::try_from(v).ok())
            .filter(|v| v.abs() <= 900_000_000);
        let lon = fixed(get(c.lon), 7)
            .and_then(|v| i32::try_from(v).ok())
            .filter(|v| v.abs() <= 1_800_000_000);
        let (lat_e7, lon_e7) = match (lat, lon) {
            (Some(a), Some(b)) => (a, b),
            _ if none => (NO_POS, 0),
            _ => return Err(LineError::BadValue),
        };
        let mut call = [0u8; CALL_LEN];
        copy_text(&mut call, get(c.call));
        let mut name = [0u8; NAME_LEN];
        copy_text(&mut name, get(c.name));
        Ok(Some(Repeater {
            out_khz: out as u32,
            offset_khz: offset,
            tone_dhz,
            dcs,
            mode: Mode::parse(get(c.mode)),
            call,
            name,
            lat_e7,
            lon_e7,
        }))
    }
}

/// Printable ASCII only (others become '?'), cut to fit, rest zero.
fn copy_text(dst: &mut [u8], s: &[u8]) {
    for (d, &c) in dst.iter_mut().zip(s.iter()) {
        *d = if (0x20..0x7F).contains(&c) { c } else { b'?' };
    }
}

/// A repeater with its distance and bearing from the radio.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Found {
    pub rpt: Repeater,
    pub dist_m: u32,
    /// Degrees true, 0..359.
    pub bearing: u16,
}

/// What to keep.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Filter {
    pub lat_e7: i32,
    pub lon_e7: i32,
    /// Farthest kept, km (0: no limit).
    pub max_km: u32,
    /// Bits of [`BANDS`]; 0 = any frequency.
    pub bands: u32,
    /// [`Mode::bit`]s; 0 = any mode.
    pub modes: u32,
    /// Course over ground (degrees) to keep only repeaters ahead, with the
    /// half-width of the cone; `None` keeps all directions. Repeaters
    /// within 5 km are always kept.
    pub ahead: Option<(u16, u16)>,
}

/// Keeps the `N` nearest repeaters that pass the filter.
#[derive(Clone, Copy, Debug)]
pub struct Nearest<const N: usize> {
    pub filter: Filter,
    best: [Option<Found>; N],
    pub reader: Reader,
    /// Lines with a repeater that passed the filter.
    pub matched: u32,
}

impl<const N: usize> Nearest<N> {
    pub const fn new(filter: Filter) -> Self {
        Nearest {
            filter,
            best: [None; N],
            reader: Reader::new(),
            matched: 0,
        }
    }

    /// Feed one CSV line.
    pub fn line(&mut self, raw: &[u8]) {
        if let Ok(Some(r)) = self.reader.line(raw) {
            self.offer(r);
        }
    }

    /// Consider one repeater.
    pub fn offer(&mut self, r: Repeater) {
        let f = &self.filter;
        if f.bands != 0 && band_bit(r.out_khz) & f.bands == 0 {
            return;
        }
        if f.modes != 0 && r.mode.bit() & f.modes == 0 {
            return;
        }
        if !r.has_pos() {
            // Nobody knows how far: after all the others, whatever the
            // distance asked, and never "ahead".
            if f.ahead.is_none() {
                self.matched = self.matched.wrapping_add(1);
                self.insert(Found {
                    rpt: r,
                    dist_m: NO_DIST,
                    bearing: 0,
                });
            }
            return;
        }
        let (d_km, b) = aprs::stations::distance_bearing(
            f64::from(f.lat_e7) / 1e7,
            f64::from(f.lon_e7) / 1e7,
            f64::from(r.lat_e7) / 1e7,
            f64::from(r.lon_e7) / 1e7,
        );
        if !d_km.is_finite() || !b.is_finite() {
            return;
        }
        if f.max_km != 0 && d_km > f64::from(f.max_km) {
            return;
        }
        let bearing = (libm::round(b) as u32 % 360) as u16;
        if let Some((course, half)) = f.ahead {
            let diff = (i32::from(bearing) - i32::from(course)).rem_euclid(360);
            let off = diff.min(360 - diff);
            if d_km > 5.0 && off > i32::from(half) {
                return;
            }
        }
        self.matched = self.matched.wrapping_add(1);
        self.insert(Found {
            rpt: r,
            dist_m: libm::round(d_km * 1000.0) as u32,
            bearing,
        });
    }

    /// In distance order, dropping the farthest when full.
    fn insert(&mut self, item: Found) {
        let pos = self
            .best
            .iter()
            .position(|s| s.is_none_or(|x| item.dist_m < x.dist_m));
        let Some(pos) = pos else { return };
        let mut carry = Some(item);
        for slot in self.best.iter_mut().skip(pos) {
            carry = core::mem::replace(slot, carry);
            if carry.is_none() {
                break;
            }
        }
    }

    /// The nearest, closest first.
    pub fn found(&self) -> impl Iterator<Item = &Found> {
        self.best.iter().map_while(|s| s.as_ref())
    }

    pub fn count(&self) -> usize {
        self.found().count()
    }

    pub fn get(&self, i: usize) -> Option<&Found> {
        self.best.get(i).and_then(|s| s.as_ref())
    }
}
