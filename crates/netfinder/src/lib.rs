//! Net finder and net calendar for ShackBox.
//!
//! A [`Book`] holds a list of amateur radio nets ([`Net`]): name, frequency,
//! mode, repeater offset and tone, a schedule ([`Repeat`]: weekly on given
//! days, daily, or the nth weekday of the month) at a time of day written in
//! UTC, a fixed offset, a named time zone ([`zones`]) or the radio's own
//! local time, a length, net control and notes, and whether the operator
//! follows it (with a reminder some minutes before).
//!
//! - [`csv`]: import from and export to CSV (the columns are in
//!   docs/NETS.md); a Google Sheet's "publish to web as CSV" file reads
//!   as it is. Bad rows are skipped and reported by line number.
//! - [`sched`]: when a net next starts, which nets are on now, the next N
//!   nets, and the reminder and "starts now" events of followed nets,
//!   daylight-saving time included.
//!
//! Joining a net only tunes the radio: nothing here transmits, and there is
//! no network code. `no_std`, no allocation, no floating point.
#![cfg_attr(not(test), no_std)]

pub mod csv;
pub mod sched;
pub mod zones;

pub use tz::{Rule, Zone};

/// Longest name kept, bytes.
pub const NAME_LEN: usize = 32;
/// Longest net control call kept.
pub const CALL_LEN: usize = 12;
/// Longest notes kept.
pub const NOTES_LEN: usize = 64;

/// A net's mode.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Mode {
    Lsb = 0,
    Usb = 1,
    Cw = 2,
    Am = 3,
    Fm = 4,
    Dstar = 5,
    Dmr = 6,
    Ysf = 7,
    P25 = 8,
    Nxdn = 9,
    M17 = 10,
    Rtty = 11,
    Psk = 12,
    Ft8 = 13,
    /// Another data mode (Winlink, packet, Olivia ...); the notes say which.
    Data = 14,
}

impl Mode {
    pub const ALL: [Mode; 15] = [
        Mode::Lsb,
        Mode::Usb,
        Mode::Cw,
        Mode::Am,
        Mode::Fm,
        Mode::Dstar,
        Mode::Dmr,
        Mode::Ysf,
        Mode::P25,
        Mode::Nxdn,
        Mode::M17,
        Mode::Rtty,
        Mode::Psk,
        Mode::Ft8,
        Mode::Data,
    ];

    /// The name written on export.
    pub fn name(self) -> &'static str {
        match self {
            Mode::Lsb => "LSB",
            Mode::Usb => "USB",
            Mode::Cw => "CW",
            Mode::Am => "AM",
            Mode::Fm => "FM",
            Mode::Dstar => "DSTAR",
            Mode::Dmr => "DMR",
            Mode::Ysf => "YSF",
            Mode::P25 => "P25",
            Mode::Nxdn => "NXDN",
            Mode::M17 => "M17",
            Mode::Rtty => "RTTY",
            Mode::Psk => "PSK",
            Mode::Ft8 => "FT8",
            Mode::Data => "DATA",
        }
    }

    pub fn from_code(c: u8) -> Option<Mode> {
        Mode::ALL.get(usize::from(c)).copied()
    }
}

/// Weekday bit in a [`Repeat::Weekly`] mask: Sunday is bit 0 .. Saturday 6.
pub const fn day_bit(weekday: u32) -> u8 {
    1 << (weekday % 7)
}

/// How a net repeats, in the days of its own time zone.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Repeat {
    /// Every day.
    Daily,
    /// On the days in the mask ([`day_bit`]); never 0.
    Weekly(u8),
    /// On one weekday (0 Sunday .. 6 Saturday) in the given weeks of the
    /// month: bit 0 the first, .. bit 4 the fifth, bit 5 the last; never 0.
    Monthly { weeks: u8, weekday: u8 },
}

/// Bit for "the last" in [`Repeat::Monthly`]'s `weeks`.
pub const LAST_WEEK: u8 = 1 << 5;

/// What a net's time of day is measured in.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TzSel {
    Utc,
    /// A fixed offset, minutes east of UTC (no daylight-saving time).
    Fixed(i16),
    /// A named zone, id from [`zones::find`].
    Named(u8),
    /// The radio's own local time, whatever zone it is in when asked (the
    /// RV moves): given to every query.
    Radio,
}

/// A short text kept in a fixed array: printable ASCII only.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Text<const N: usize> {
    buf: [u8; N],
    len: u8,
}

impl<const N: usize> Text<N> {
    pub const EMPTY: Self = Text {
        buf: [0; N],
        len: 0,
    };

    /// From bytes: spaces at both ends trimmed, control characters made
    /// spaces, each non-ASCII character (a UTF-8 sequence) made one `?`,
    /// cut at N bytes.
    pub fn new(s: &[u8]) -> Self {
        let mut t = Self::EMPTY;
        let mut n = 0usize;
        for &b in s {
            if n >= N || n >= 255 {
                break;
            }
            let c = match b {
                0x20..=0x7e => b,
                0x80..=0xbf => continue, // UTF-8 continuation
                0xc0..=0xff => b'?',
                _ => b' ',
            };
            if c == b' ' && n == 0 {
                continue;
            }
            if let Some(d) = t.buf.get_mut(n) {
                *d = c;
            }
            n += 1;
        }
        while n > 0 && t.buf.get(n - 1) == Some(&b' ') {
            n -= 1;
        }
        // Clear the trimmed spaces, so equal texts are equal arrays.
        for b in t.buf.iter_mut().skip(n) {
            *b = 0;
        }
        t.len = n as u8;
        t
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.buf.get(..usize::from(self.len)).unwrap_or(&[])
    }

    pub fn as_str(&self) -> &str {
        // Only printable ASCII is ever stored.
        core::str::from_utf8(self.as_bytes()).unwrap_or("")
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }
}

/// One net.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Net {
    pub name: Text<NAME_LEN>,
    /// Dial frequency, Hz.
    pub freq_hz: u32,
    pub mode: Mode,
    /// Repeater transmit offset, Hz (0 simplex).
    pub offset_hz: i32,
    /// CTCSS tone, tenths of a Hz (0 none).
    pub tone_dhz: u16,
    pub repeat: Repeat,
    /// Start, minutes after midnight in its time zone (0..1439).
    pub start_min: u16,
    /// Length, minutes (1..1440).
    pub dur_min: u16,
    pub tz: TzSel,
    pub net_control: Text<CALL_LEN>,
    pub notes: Text<NOTES_LEN>,
    /// The operator follows this net: reminders and "starts now" events.
    pub follow: bool,
    /// Reminder this many minutes before the start (0 none; 1..1440).
    pub remind_min: u16,
}

impl Net {
    pub const EMPTY: Net = Net {
        name: Text::EMPTY,
        freq_hz: 0,
        mode: Mode::Fm,
        offset_hz: 0,
        tone_dhz: 0,
        repeat: Repeat::Daily,
        start_min: 0,
        dur_min: 60,
        tz: TzSel::Utc,
        net_control: Text::EMPTY,
        notes: Text::EMPTY,
        follow: false,
        remind_min: 0,
    };

    /// True if every field is within its range (what [`Book::put`] checks).
    pub fn is_valid(&self) -> bool {
        let rep = match self.repeat {
            Repeat::Daily => true,
            Repeat::Weekly(m) => m != 0 && m < 0x80,
            Repeat::Monthly { weeks, weekday } => weeks != 0 && weeks < 0x40 && weekday < 7,
        };
        let tz = match self.tz {
            TzSel::Utc | TzSel::Radio => true,
            TzSel::Fixed(m) => (-14 * 60..=14 * 60).contains(&m),
            TzSel::Named(id) => zones::zone(id).is_some(),
        };
        !self.name.is_empty()
            && self.freq_hz > 0
            && self.offset_hz.unsigned_abs() <= MAX_OFFSET_HZ
            && (self.tone_dhz == 0 || (MIN_TONE_DHZ..=MAX_TONE_DHZ).contains(&self.tone_dhz))
            && rep
            && self.start_min < 1440
            && (1..=1440).contains(&self.dur_min)
            && tz
            && self.remind_min <= 1440
    }
}

/// Largest repeater offset accepted, Hz.
pub const MAX_OFFSET_HZ: u32 = 100_000_000;
/// CTCSS range accepted, tenths of a Hz.
pub const MIN_TONE_DHZ: u16 = 600;
pub const MAX_TONE_DHZ: u16 = 2600;

/// Why a net could not be added or changed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum PutError {
    /// A field out of range ([`Net::is_valid`]).
    Invalid,
    /// The book holds `N` nets already.
    Full,
    /// No net at that index.
    Index,
}

/// A list of up to `N` nets.
pub struct Book<const N: usize> {
    nets: [Net; N],
    len: usize,
}

impl<const N: usize> Default for Book<N> {
    fn default() -> Self {
        Self::new()
    }
}

/// What [`Book::add`] did.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Added {
    /// A new net, at this index.
    New(usize),
    /// The same net (same name, ignoring case, and frequency) was there:
    /// replaced, at this index.
    Folded(usize),
}

impl<const N: usize> Book<N> {
    pub const fn new() -> Self {
        Book {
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

    pub fn clear(&mut self) {
        self.len = 0;
    }

    pub fn nets(&self) -> &[Net] {
        self.nets.get(..self.len).unwrap_or(&[])
    }

    pub fn get(&self, i: usize) -> Option<&Net> {
        self.nets().get(i)
    }

    /// Index of the same net (name ignoring case, and frequency).
    pub fn find_same(&self, n: &Net) -> Option<usize> {
        self.nets().iter().position(|m| {
            m.freq_hz == n.freq_hz && m.name.as_bytes().eq_ignore_ascii_case(n.name.as_bytes())
        })
    }

    /// Add a net, or replace the same net already in the book (so importing
    /// a list twice, or two lists that share nets, folds duplicates).
    pub fn add(&mut self, n: Net) -> Result<Added, PutError> {
        if !n.is_valid() {
            return Err(PutError::Invalid);
        }
        if let Some(i) = self.find_same(&n) {
            if let Some(d) = self.nets.get_mut(i) {
                *d = n;
            }
            return Ok(Added::Folded(i));
        }
        let i = self.len;
        let d = self.nets.get_mut(i).ok_or(PutError::Full)?;
        *d = n;
        self.len += 1;
        Ok(Added::New(i))
    }

    /// Add a net at the end without looking for the same net (a new net
    /// typed on the radio); its index.
    pub fn add_new(&mut self, n: Net) -> Result<usize, PutError> {
        if !n.is_valid() {
            return Err(PutError::Invalid);
        }
        let i = self.len;
        let d = self.nets.get_mut(i).ok_or(PutError::Full)?;
        *d = n;
        self.len += 1;
        Ok(i)
    }

    /// Make an empty book at `p` without building it on the stack first
    /// (it is about `N` x 140 bytes; the firmware's task stacks are small).
    ///
    /// # Safety
    /// `p` is valid for writes and aligned for `Book<N>`.
    pub unsafe fn init_at(p: *mut Self) {
        // SAFETY: as the caller promises; each field is written through a
        // raw pointer, no reference to uninitialised memory is made.
        unsafe {
            core::ptr::addr_of_mut!((*p).len).write(0);
            let nets = core::ptr::addr_of_mut!((*p).nets).cast::<Net>();
            for i in 0..N {
                nets.add(i).write(Net::EMPTY);
            }
        }
    }

    /// Replace net `i` (an edit on the radio or the web page).
    pub fn put(&mut self, i: usize, n: Net) -> Result<(), PutError> {
        if !n.is_valid() {
            return Err(PutError::Invalid);
        }
        if i >= self.len {
            return Err(PutError::Index);
        }
        let d = self.nets.get_mut(i).ok_or(PutError::Index)?;
        *d = n;
        Ok(())
    }

    /// Remove net `i`; the later ones move down.
    pub fn remove(&mut self, i: usize) -> Result<(), PutError> {
        if i >= self.len {
            return Err(PutError::Index);
        }
        if let Some(s) = self.nets.get_mut(i..self.len) {
            s.rotate_left(1);
        }
        self.len -= 1;
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn net(name: &str, f: u32) -> Net {
        Net {
            name: Text::new(name.as_bytes()),
            freq_hz: f,
            ..Net::EMPTY
        }
    }

    #[test]
    fn text_is_cleaned_and_cut() {
        assert_eq!(Text::<8>::new(b"  Ab\tc  ").as_str(), "Ab c");
        assert_eq!(Text::<4>::new(b"abcdef").as_str(), "abcd");
        assert_eq!(
            Text::<16>::new("Caf\u{e9} net".as_bytes()).as_str(),
            "Caf? net"
        );
        assert!(Text::<8>::new(b"   ").is_empty());
    }

    #[test]
    fn add_folds_same_name_and_frequency() {
        let mut b: Book<2> = Book::new();
        assert_eq!(b.add(net("Test Net", 146_520_000)), Ok(Added::New(0)));
        assert_eq!(b.add(net("TEST NET", 146_520_000)), Ok(Added::Folded(0)));
        assert_eq!(b.add(net("Test Net", 146_550_000)), Ok(Added::New(1)));
        assert_eq!(b.add(net("Other", 7_000_000)), Err(PutError::Full));
        assert_eq!(b.add(net("", 7_000_000)), Err(PutError::Invalid));
        assert_eq!(b.len(), 2);
        b.remove(0).unwrap();
        assert_eq!(b.get(0).unwrap().freq_hz, 146_550_000);
        assert_eq!(b.remove(1), Err(PutError::Index));
        assert_eq!(b.put(0, net("X", 1)), Ok(()));
        assert_eq!(b.put(1, net("X", 1)), Err(PutError::Index));
    }

    #[test]
    fn validity_ranges() {
        let ok = net("A", 1);
        assert!(ok.is_valid());
        assert!(!Net {
            start_min: 1440,
            ..ok
        }
        .is_valid());
        assert!(!Net { dur_min: 0, ..ok }.is_valid());
        assert!(!Net {
            repeat: Repeat::Weekly(0),
            ..ok
        }
        .is_valid());
        assert!(!Net {
            repeat: Repeat::Monthly {
                weeks: 1,
                weekday: 7
            },
            ..ok
        }
        .is_valid());
        assert!(!Net {
            tz: TzSel::Named(0),
            ..ok
        }
        .is_valid());
        assert!(!Net {
            tz: TzSel::Fixed(15 * 60),
            ..ok
        }
        .is_valid());
        assert!(!Net { tone_dhz: 50, ..ok }.is_valid());
        assert!(Net {
            tone_dhz: 1000,
            ..ok
        }
        .is_valid());
    }
}
