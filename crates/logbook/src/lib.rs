//! A QSO log for ShackBox.
//!
//! - [`Qso`]: one contact (call, UTC date and time, frequency, mode,
//!   reports, name, grid, and the POTA park fields).
//! - [`Log`]: a fixed-size list in RAM, with the dupe check and the POTA
//!   count. The SD card sits behind the C interface: the ARM side appends
//!   each ADIF record to a file as it is made, and loads the file back at
//!   start with [`adif::Reader`].
//! - [`adif`]: ADIF 3 text, written one record at a time into a caller's
//!   buffer and read back from a byte slice.
//!
//! Time is whole numbers: date as YYYYMMDD, time as HHMMSS, frequency in
//! Hz. No floating point. `no_std`, no allocation.
#![cfg_attr(not(test), no_std)]

pub mod adif;
pub mod band;
pub mod export;
pub mod index;
pub mod journal;
pub mod merge;
pub mod mode;
pub mod record;
pub mod status;
pub mod worked;

/// A fixed-capacity, upper-case, printable-ASCII text field.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Field<const N: usize> {
    buf: [u8; N],
    len: usize,
}

impl<const N: usize> Field<N> {
    pub const fn new() -> Self {
        Field {
            buf: [0; N],
            len: 0,
        }
    }

    /// Replace the contents with the printable ASCII of `s`, cut to fit.
    pub fn set(&mut self, s: &[u8]) {
        self.len = 0;
        for &b in s {
            if self.len == N {
                break;
            }
            if (0x20..=0x7E).contains(&b) {
                self.buf[self.len] = b;
                self.len += 1;
            }
        }
    }

    /// Like `set`, but letters are made upper case (calls, modes, grids).
    pub fn set_upper(&mut self, s: &[u8]) {
        self.set(s);
        self.buf[..self.len].make_ascii_uppercase();
    }

    pub fn as_bytes(&self) -> &[u8] {
        &self.buf[..self.len]
    }

    pub fn as_str(&self) -> &str {
        // Only printable ASCII is ever stored.
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }
}

impl<const N: usize> Default for Field<N> {
    fn default() -> Self {
        Self::new()
    }
}

/// One contact.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Qso {
    /// The other station's call.
    pub call: Field<13>,
    /// UTC date, YYYYMMDD.
    pub date: u32,
    /// UTC time, HHMMSS.
    pub time: u32,
    /// Frequency in Hz (0 = not known).
    pub freq_hz: u32,
    /// Band name ("2M"); set from the frequency by [`Qso::set_freq`].
    pub band: Field<5>,
    /// Mode: an ADIF mode or submode name ("CW", "FT8", "FT4", "USB",
    /// "PSK31", "DMR" ...) or a ShackBox digital voice name; [`mode`] maps
    /// it to the ADIF MODE and SUBMODE.
    pub mode: Field<8>,
    pub rst_sent: Field<4>,
    pub rst_rcvd: Field<4>,
    pub name: Field<16>,
    /// Their grid square.
    pub grid: Field<8>,
    /// Our park reference when we are the activator ("K-1234").
    pub my_park: Field<10>,
    /// Their park reference when they are activating (park to park).
    pub their_park: Field<10>,
}

/// Why a record was refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Reject {
    BadCall,
    BadDate,
    BadTime,
    NoMode,
    Full,
}

impl Qso {
    pub const fn new() -> Self {
        Qso {
            call: Field::new(),
            date: 0,
            time: 0,
            freq_hz: 0,
            band: Field::new(),
            mode: Field::new(),
            rst_sent: Field::new(),
            rst_rcvd: Field::new(),
            name: Field::new(),
            grid: Field::new(),
            my_park: Field::new(),
            their_park: Field::new(),
        }
    }

    /// Set the frequency and the band that goes with it.
    pub fn set_freq(&mut self, hz: u32) {
        self.freq_hz = hz;
        self.band.set(band::name(hz).as_bytes());
    }

    /// Is this a record worth keeping?
    pub fn validate(&self) -> Result<(), Reject> {
        let c = self.call.as_bytes();
        let ok = (3..=13).contains(&c.len())
            && c.iter().all(|b| b.is_ascii_alphanumeric() || *b == b'/')
            && c.iter().any(|b| b.is_ascii_digit())
            && c.iter().any(|b| b.is_ascii_alphabetic());
        if !ok {
            return Err(Reject::BadCall);
        }
        if !valid_date(self.date) {
            return Err(Reject::BadDate);
        }
        if self.time >= 240_000 || self.time / 100 % 100 >= 60 || self.time % 100 >= 60 {
            return Err(Reject::BadTime);
        }
        if self.mode.is_empty() {
            return Err(Reject::NoMode);
        }
        Ok(())
    }

    /// Do two records count as the same contact for dupe purposes: same
    /// call, same band, same kind of mode, same UTC day?
    pub fn same_contact(&self, other: &Qso) -> bool {
        self.call == other.call
            && self.band == other.band
            && self.date == other.date
            && mode_group(self.mode.as_bytes()) == mode_group(other.mode.as_bytes())
    }
}

fn valid_date(d: u32) -> bool {
    let (y, m, day) = (d / 10_000, d / 100 % 100, d % 100);
    if !(1900..=2999).contains(&y) || !(1..=12).contains(&m) || day == 0 {
        return false;
    }
    let leap = y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
    let days = match m {
        2 if leap => 29,
        2 => 28,
        4 | 6 | 9 | 11 => 30,
        _ => 31,
    };
    day <= days
}

/// Contest and POTA dupe rules treat these as one mode each.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ModeGroup {
    Cw,
    Phone,
    Data,
}

pub fn mode_group(mode: &[u8]) -> ModeGroup {
    let eq = |s: &str| mode.eq_ignore_ascii_case(s.as_bytes());
    if eq("CW") {
        ModeGroup::Cw
    } else if [
        "SSB", "USB", "LSB", "FM", "AM",
        // ADIF's DIGITALVOICE (III.B.10) and its submodes, and ShackBox's
        // own digital voice names (see `mode`).
        "DV", "DMR", "DSTAR", "C4FM", "M17", "FREEDV", "YSF", "P25", "NXDN",
    ]
    .iter()
    .any(|m| eq(m))
    {
        ModeGroup::Phone
    } else {
        ModeGroup::Data
    }
}

/// A fixed-size log in RAM.
pub struct Log<const N: usize> {
    items: [Qso; N],
    len: usize,
}

impl<const N: usize> Log<N> {
    pub const fn new() -> Self {
        Log {
            items: [Qso::new(); N],
            len: 0,
        }
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn get(&self, i: usize) -> Option<&Qso> {
        self.items[..self.len].get(i)
    }

    pub fn iter(&self) -> impl Iterator<Item = &Qso> {
        self.items[..self.len].iter()
    }

    /// Add a record. A dupe is kept (it happened; the log is a record), it
    /// just does not count: see [`Log::is_dupe`] and [`Log::count_unique`].
    pub fn add(&mut self, q: Qso) -> Result<(), Reject> {
        q.validate()?;
        if self.len == N {
            return Err(Reject::Full);
        }
        self.items[self.len] = q;
        self.len += 1;
        Ok(())
    }

    /// Has this contact already been logged (call, band, kind of mode, day)?
    pub fn is_dupe(&self, q: &Qso) -> bool {
        self.iter().any(|x| x.same_contact(q))
    }

    /// Contacts on `date` from `park` that count: each (call, band, mode
    /// group) once. POTA wants 10 for a valid activation.
    pub fn count_unique(&self, date: u32, park: &[u8]) -> usize {
        let mut n = 0;
        for (i, q) in self.iter().enumerate() {
            if q.date != date || q.my_park.as_bytes() != park {
                continue;
            }
            let first = !self.items[..i]
                .iter()
                .any(|p| p.my_park.as_bytes() == park && p.same_contact(q));
            if first {
                n += 1;
            }
        }
        n
    }
}

impl<const N: usize> Default for Log<N> {
    fn default() -> Self {
        Self::new()
    }
}
