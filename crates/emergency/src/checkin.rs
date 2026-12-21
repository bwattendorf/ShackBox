//! The net log: check-ins, check-outs and messages, with UTC time.
//!
//! Each entry is written two ways for the card:
//!
//! - ADIF, through the `logbook` crate's record writer (CALL, QSO_DATE,
//!   TIME_ON, BAND, FREQ, MODE, STATION_CALLSIGN), plus SUBMODE for USB
//!   and LSB and a COMMENT holding the traffic type, the net, the time
//!   source and the text (digital voice mode names: see [`adif_mode`]),
//!   and `logbook::adif::Reader` reads it back.
//! - One plain text line, for reading on the radio or a phone:
//!   `2026-12-17 15:53:00Z GPS | #3 | TEST VHF | 146.940000 MHz FM | W1ABC | CHECK-IN | text`
//!
//! The log has a fixed capacity and **never overwrites**: when it is full
//! [`LogError::Full`] is returned, so the screen can say "save and clear"
//! instead of losing a record silently.

use core::mem::MaybeUninit;
use core::ptr::addr_of_mut;

use crate::netlist::Mode;
use crate::text::{valid_date, valid_hhmmss, Out, Text};
use logbook::{adif, Field, Qso};

/// Where the time came from.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum TimeSource {
    /// GPS time (the radio's receiver had a fix).
    Gps,
    /// The radio's own clock (no GPS fix): may be off.
    Clock,
}

impl TimeSource {
    pub fn name(self) -> &'static str {
        match self {
            TimeSource::Gps => "GPS",
            TimeSource::Clock => "CLK",
        }
    }
}

/// What kind of entry. The four traffic precedences follow the usual
/// amateur net practice (routine, welfare, priority, emergency).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Kind {
    CheckIn,
    CheckOut,
    Routine,
    Welfare,
    Priority,
    Emergency,
    /// A note by the net control or the operator.
    Note,
}

impl Kind {
    pub const ALL: [Kind; 7] = [
        Kind::CheckIn,
        Kind::CheckOut,
        Kind::Routine,
        Kind::Welfare,
        Kind::Priority,
        Kind::Emergency,
        Kind::Note,
    ];

    pub fn name(self) -> &'static str {
        match self {
            Kind::CheckIn => "CHECK-IN",
            Kind::CheckOut => "CHECK-OUT",
            Kind::Routine => "ROUTINE",
            Kind::Welfare => "WELFARE",
            Kind::Priority => "PRIORITY",
            Kind::Emergency => "EMERGENCY",
            Kind::Note => "NOTE",
        }
    }

    pub fn from_code(c: u8) -> Option<Kind> {
        Kind::ALL.get(c as usize).copied()
    }
}

/// One entry.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Entry {
    /// UTC date, YYYYMMDD.
    pub date: u32,
    /// UTC time, HHMMSS.
    pub time: u32,
    pub source: TimeSource,
    /// The other station's call (upper case).
    pub station: Field<13>,
    /// The net's name, from the net list (may be empty).
    pub net: Text<16>,
    /// Frequency in Hz (0 = not known).
    pub freq_hz: u32,
    pub mode: Mode,
    pub kind: Kind,
    pub text: Text<64>,
}

impl Entry {
    pub const fn new() -> Self {
        Entry {
            date: 0,
            time: 0,
            source: TimeSource::Clock,
            station: Field::new(),
            net: Text::new(),
            freq_hz: 0,
            mode: Mode::Fm,
            kind: Kind::Note,
            text: Text::new(),
        }
    }

    /// The `logbook` record for this entry (used for the call check and
    /// the ADIF writer).
    pub fn qso(&self) -> Qso {
        let mut q = Qso::new();
        q.call = self.station;
        q.date = self.date;
        q.time = self.time;
        q.set_freq(self.freq_hz);
        q.mode.set(adif_mode(self.mode).as_bytes());
        q
    }

    pub fn validate(&self) -> Result<(), LogError> {
        if !valid_date(self.date) {
            return Err(LogError::BadDate);
        }
        if !valid_hhmmss(self.time) {
            return Err(LogError::BadTime);
        }
        if self.qso().validate().is_err() {
            return Err(LogError::BadCall);
        }
        Ok(())
    }
}

impl Default for Entry {
    fn default() -> Self {
        Self::new()
    }
}

/// The MODE written for a net mode. USB and LSB are SSB with a SUBMODE.
/// The digital voice modes use the same short names as the rest of the
/// ShackBox log (`logbook`, whose mode field holds 8 characters): DV,
/// DMR, C4FM, P25, NXDN, M17. These are not all ADIF enumeration values
/// (ADIF files them under a DIGITALVOICE mode), so another logging
/// program may flag them; the mode's own name is also in the COMMENT.
pub fn adif_mode(m: Mode) -> &'static str {
    match m {
        Mode::Fm | Mode::Nfm => "FM",
        Mode::Am => "AM",
        Mode::Usb | Mode::Lsb => "SSB",
        Mode::Cw => "CW",
        Mode::Rtty => "RTTY",
        Mode::Pkt => "PKT",
        Mode::Dv => "DV",
        Mode::Dmr => "DMR",
        Mode::Ysf => "C4FM",
        Mode::P25 => "P25",
        Mode::Nxdn => "NXDN",
        Mode::M17 => "M17",
    }
}

/// Why an entry was refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum LogError {
    BadDate,
    BadTime,
    /// Not a call sign (letters and digits, at least one of each, 3-13).
    BadCall,
    /// The log is full: save it and clear it.
    Full,
}

/// A fixed-size log in RAM.
#[derive(Clone, Debug)]
pub struct NetLog<const N: usize> {
    items: [Entry; N],
    len: usize,
}

impl<const N: usize> Default for NetLog<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> NetLog<N> {
    pub const fn new() -> Self {
        NetLog {
            items: [Entry::new(); N],
            len: 0,
        }
    }

    /// Make the same log as `new` in `slot`, in place: `new` builds it on
    /// the stack first (64 entries are about 8 kB). For a log in memory a
    /// caller lends.
    pub fn init_in(slot: &mut MaybeUninit<Self>) -> &mut Self {
        let p = slot.as_mut_ptr();
        // SAFETY: p points at the slot's memory, aligned for Self; every
        // field (each entry one by one) is written exactly once through raw
        // pointers, so the whole value is initialised before
        // assume_init_mut.
        unsafe {
            let items = addr_of_mut!((*p).items).cast::<Entry>();
            for i in 0..N {
                items.add(i).write(Entry::new());
            }
            addr_of_mut!((*p).len).write(0);
            slot.assume_init_mut()
        }
    }

    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub fn is_full(&self) -> bool {
        self.len == N
    }

    pub fn get(&self, i: usize) -> Option<&Entry> {
        self.items[..self.len].get(i)
    }

    pub fn iter(&self) -> impl Iterator<Item = &Entry> {
        self.items[..self.len].iter()
    }

    /// Add an entry; returns its number (1-based). A full log refuses.
    pub fn add(&mut self, e: Entry) -> Result<u32, LogError> {
        e.validate()?;
        let slot = self.items.get_mut(self.len).ok_or(LogError::Full)?;
        *slot = e;
        self.len += 1;
        Ok(self.len as u32)
    }

    /// Entries counted by kind (for the net summary).
    pub fn count(&self, kind: Kind) -> usize {
        self.iter().filter(|e| e.kind == kind).count()
    }

    pub fn clear(&mut self) {
        self.len = 0;
    }
}

fn adif_field(o: &mut Out, name: &str, value: &[u8]) {
    if value.is_empty() {
        return;
    }
    o.bytes(b"<");
    o.bytes(name.as_bytes());
    o.bytes(b":");
    o.number(value.len() as u32, 1);
    o.bytes(b">");
    o.bytes(value);
    o.bytes(b" ");
}

/// The COMMENT text: `CHECK-IN NET=TEST VHF MODE=DV TIME=GPS: text`.
fn comment(e: &Entry, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    o.bytes(e.kind.name().as_bytes());
    if !e.net.is_empty() {
        o.bytes(b" NET=");
        o.bytes(e.net.as_bytes());
    }
    o.bytes(b" MODE=");
    o.bytes(e.mode.name().as_bytes());
    o.bytes(b" TIME=");
    o.bytes(e.source.name().as_bytes());
    if !e.text.is_empty() {
        o.bytes(b": ");
        o.bytes(e.text.as_bytes());
    }
    o.done()
}

/// The ADIF header (from `logbook`).
pub fn write_adif_header(out: &mut [u8]) -> Option<usize> {
    adif::write_header(out)
}

/// One ADIF record, ending with `<EOR>` and a newline. `my_call` is the
/// operator's call. `None` if `out` is too small.
pub fn write_adif(e: &Entry, my_call: &[u8], out: &mut [u8]) -> Option<usize> {
    let n = adif::write_record(&e.qso(), my_call, out)?;
    // Take the record's end off, add ours, put it back.
    let end = b"<EOR>\n";
    let body = n.checked_sub(end.len())?;
    if out.get(body..n)? != end {
        return None;
    }
    let mut c = [0u8; 128];
    let cl = comment(e, &mut c)?;
    let rest = out.get_mut(body..)?;
    let mut o = Out::new(rest);
    match e.mode {
        Mode::Usb => adif_field(&mut o, "SUBMODE", b"USB"),
        Mode::Lsb => adif_field(&mut o, "SUBMODE", b"LSB"),
        _ => {}
    }
    adif_field(&mut o, "COMMENT", c.get(..cl)?);
    o.bytes(end);
    Some(body + o.done()?)
}

/// One plain text line ending with a newline. `None` if `out` is too
/// small.
pub fn write_text(e: &Entry, number: u32, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    o.number(e.date / 10_000, 4);
    o.bytes(b"-");
    o.number(e.date / 100 % 100, 2);
    o.bytes(b"-");
    o.number(e.date % 100, 2);
    o.bytes(b" ");
    o.number(e.time / 10_000, 2);
    o.bytes(b":");
    o.number(e.time / 100 % 100, 2);
    o.bytes(b":");
    o.number(e.time % 100, 2);
    o.bytes(b"Z ");
    o.bytes(e.source.name().as_bytes());
    o.bytes(b" | #");
    o.number(number, 1);
    o.bytes(b" | ");
    o.bytes(if e.net.is_empty() {
        b"-"
    } else {
        e.net.as_bytes()
    });
    o.bytes(b" | ");
    if e.freq_hz == 0 {
        o.bytes(b"? MHz ");
    } else {
        o.number(e.freq_hz / 1_000_000, 1);
        o.bytes(b".");
        o.number(e.freq_hz % 1_000_000, 6);
        o.bytes(b" MHz ");
    }
    o.bytes(e.mode.name().as_bytes());
    o.bytes(b" | ");
    o.bytes(e.station.as_bytes());
    o.bytes(b" | ");
    o.bytes(e.kind.name().as_bytes());
    if !e.text.is_empty() {
        o.bytes(b" | ");
        o.bytes(e.text.as_bytes());
    }
    o.bytes(b"\n");
    o.done()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn entry(call: &str, kind: Kind, mode: Mode, text: &str) -> Entry {
        let mut e = Entry::new();
        e.date = 20261217;
        e.time = 155300;
        e.source = TimeSource::Gps;
        e.station.set_upper(call.as_bytes());
        assert!(e.net.try_set(b"TEST VHF").is_ok());
        e.freq_hz = 146_940_000;
        e.mode = mode;
        e.kind = kind;
        assert!(e.text.try_set(text.as_bytes()).is_ok());
        e
    }

    #[test]
    fn refuses_bad_entries() {
        let good = entry("w1aw", Kind::CheckIn, Mode::Fm, "");
        assert_eq!(good.validate(), Ok(()));
        assert_eq!(good.station.as_str(), "W1AW");
        let mut e = good;
        e.date = 20260230;
        assert_eq!(e.validate(), Err(LogError::BadDate));
        let mut e = good;
        e.time = 156000;
        assert_eq!(e.validate(), Err(LogError::BadTime));
        for bad in ["", "EOC", "12345", "W1 AW"] {
            let mut e = good;
            e.station.set_upper(bad.as_bytes());
            assert_eq!(e.validate(), Err(LogError::BadCall), "{bad:?}");
        }
    }

    #[test]
    fn full_log_refuses_and_keeps_what_it_has() {
        let mut log: NetLog<3> = NetLog::new();
        let calls = ["K1ABC", "N1XYZ", "W1BAW"];
        for (i, c) in calls.iter().enumerate() {
            assert_eq!(
                log.add(entry(c, Kind::CheckIn, Mode::Fm, "")),
                Ok(i as u32 + 1)
            );
        }
        assert!(log.is_full());
        assert_eq!(
            log.add(entry("KC1AAA", Kind::Priority, Mode::Fm, "x")),
            Err(LogError::Full)
        );
        assert_eq!(log.len(), 3);
        let kept: Vec<&str> = log.iter().map(|e| e.station.as_str()).collect();
        assert_eq!(kept, calls, "oldest entries not overwritten");
        assert_eq!(log.count(Kind::CheckIn), 3);
        log.clear();
        assert!(log.is_empty());
        assert!(log
            .add(entry("KC1AAA", Kind::Priority, Mode::Fm, "x"))
            .is_ok());
    }

    #[test]
    fn invalid_entry_does_not_take_a_slot() {
        let mut log: NetLog<2> = NetLog::new();
        let mut e = entry("K1ABC", Kind::CheckIn, Mode::Fm, "");
        e.date = 0;
        assert_eq!(log.add(e), Err(LogError::BadDate));
        assert!(log.is_empty());
    }

    /// The ADIF written here reads back through logbook's reader with the
    /// same call, date, time, frequency, band and mode, record by record.
    #[test]
    fn adif_reads_back_with_logbook() {
        let entries = [
            entry("K1ABC", Kind::CheckIn, Mode::Fm, ""),
            entry(
                "N1XYZ",
                Kind::Priority,
                Mode::Lsb,
                "Shelter 2 needs water <urgent>",
            ),
            entry("KC1AAA/M", Kind::Welfare, Mode::Dv, "All well at 12 Elm"),
            entry("W1BAW", Kind::CheckOut, Mode::Dmr, ""),
        ];
        let mut file = vec![0u8; 0];
        let mut buf = [0u8; 512];
        let n = write_adif_header(&mut buf).unwrap_or(0);
        assert!(n > 0);
        file.extend_from_slice(&buf[..n]);
        for e in &entries {
            let n = write_adif(e, b"W1BAW", &mut buf);
            let n = match n {
                Some(n) => n,
                None => panic!("record did not fit"),
            };
            assert!(buf[..n].ends_with(b"<EOR>\n"));
            file.extend_from_slice(&buf[..n]);
        }
        let mut r = adif::Reader::new(&file);
        for e in &entries {
            let q = match r.next_record() {
                Some(q) => q,
                None => panic!("missing record"),
            };
            assert_eq!(q.call, e.station);
            assert_eq!(q.date, e.date);
            assert_eq!(q.time, e.time);
            assert_eq!(q.freq_hz, e.freq_hz);
            assert_eq!(q.band.as_str(), "2M");
            assert_eq!(q.mode.as_str(), adif_mode(e.mode));
            assert_eq!(q.validate(), Ok(()));
        }
        assert!(r.next_record().is_none());
        let text = String::from_utf8_lossy(&file);
        assert!(text.contains("<SUBMODE:3>LSB"));
        assert!(text
            .contains("PRIORITY NET=TEST VHF MODE=LSB TIME=GPS: Shelter 2 needs water <urgent>"));
        assert!(text.contains("MODE=DV"));
    }

    /// Each net mode's ADIF MODE and SUBMODE, from ADIF 3.1.8 III.B.10 and
    /// III.B.25 (https://adif.org/318/ADIF_318.htm): D-STAR's DV is
    /// DIGITALVOICE/DSTAR, Fusion is DIGITALVOICE/C4FM, USB/LSB are SSB with
    /// a SUBMODE, and no record carries SUBMODE twice.
    #[test]
    fn adif_mode_and_submode_follow_the_spec() {
        let cases = [
            (Mode::Fm, "FM", None),
            (Mode::Nfm, "FM", None),
            (Mode::Am, "AM", None),
            (Mode::Usb, "SSB", Some("USB")),
            (Mode::Lsb, "SSB", Some("LSB")),
            (Mode::Cw, "CW", None),
            (Mode::Rtty, "RTTY", None),
            (Mode::Pkt, "PKT", None),
            (Mode::Dv, "DIGITALVOICE", Some("DSTAR")),
            (Mode::Dmr, "DIGITALVOICE", Some("DMR")),
            (Mode::Ysf, "DIGITALVOICE", Some("C4FM")),
            (Mode::M17, "DIGITALVOICE", Some("M17")),
            (Mode::P25, "DIGITALVOICE", Some("P25")),
            (Mode::Nxdn, "DIGITALVOICE", Some("NXDN")),
        ];
        for (m, mode, sub) in cases {
            let e = entry("K1ABC", Kind::CheckIn, m, "");
            let mut buf = [0u8; 512];
            let n = write_adif(&e, b"W1BAW", &mut buf).unwrap_or(0);
            let text = String::from_utf8_lossy(&buf[..n]).to_string();
            let want = format!("<MODE:{}>{mode} ", mode.len());
            assert!(text.contains(&want), "{m:?}: {text}");
            assert!(text.matches("<SUBMODE:").count() <= 1, "{m:?}: {text}");
            match sub {
                Some(s) => assert!(text.contains(&format!("<SUBMODE:{}>{s} ", s.len())), "{m:?}: {text}"),
                None => assert!(!text.contains("<SUBMODE:"), "{m:?}: {text}"),
            }
        }
    }

    /// Every mode's written name fits the log's 8-character mode field,
    /// so nothing is cut on the way to the card or back.
    #[test]
    fn mode_names_fit_the_log() {
        for m in Mode::ALL {
            let e = entry("K1ABC", Kind::CheckIn, m, "");
            assert_eq!(e.qso().mode.as_str(), adif_mode(m));
            assert_eq!(e.validate(), Ok(()));
        }
    }

    /// Each COMMENT's declared length matches its value exactly (a `<`
    /// inside the text must not confuse a reader).
    #[test]
    fn comment_length_is_exact() {
        let e = entry("N1XYZ", Kind::Note, Mode::Fm, "a<b>c:d");
        let mut buf = [0u8; 512];
        let n = write_adif(&e, b"W1BAW", &mut buf).unwrap_or(0);
        let s = String::from_utf8_lossy(&buf[..n]).to_string();
        let at = s.find("<COMMENT:").unwrap_or(0) + "<COMMENT:".len();
        let gt = at + s[at..].find('>').unwrap_or(0);
        let len: usize = s[at..gt].parse().unwrap_or(0);
        let value = &s[gt + 1..gt + 1 + len];
        assert_eq!(value, "NOTE NET=TEST VHF MODE=FM TIME=GPS: a<b>c:d");
        assert_eq!(&s[gt + 1 + len..], " <EOR>\n");
    }

    #[test]
    fn small_buffers_give_none_not_garbage() {
        let e = entry("N1XYZ", Kind::Priority, Mode::Usb, "text");
        let mut big = [0u8; 512];
        let full = write_adif(&e, b"W1BAW", &mut big).unwrap_or(0);
        for cap in 0..full {
            let mut b = vec![0u8; cap];
            assert_eq!(write_adif(&e, b"W1BAW", &mut b), None, "cap {cap}");
        }
        let full_t = write_text(&e, 1, &mut big).unwrap_or(0);
        for cap in 0..full_t {
            let mut b = vec![0u8; cap];
            assert_eq!(write_text(&e, 1, &mut b), None);
        }
    }

    #[test]
    fn text_line() {
        let mut e = entry(
            "K1ABC",
            Kind::Emergency,
            Mode::Usb,
            "Injury at checkpoint 3",
        );
        e.freq_hz = 3_940_000;
        let mut b = [0u8; 200];
        let n = write_text(&e, 12, &mut b).unwrap_or(0);
        assert_eq!(
            &b[..n],
            &b"2026-12-17 15:53:00Z GPS | #12 | TEST VHF | 3.940000 MHz USB | K1ABC | EMERGENCY | Injury at checkpoint 3\n"[..]
        );
        let mut e2 = entry("K1ABC", Kind::CheckIn, Mode::Fm, "");
        e2.source = TimeSource::Clock;
        e2.freq_hz = 0;
        e2.net = Text::new();
        e2.time = 70501;
        let n = write_text(&e2, 1, &mut b).unwrap_or(0);
        assert_eq!(
            &b[..n],
            &b"2026-12-17 07:05:01Z CLK | #1 | - | ? MHz FM | K1ABC | CHECK-IN\n"[..]
        );
    }

    #[test]
    fn kind_codes() {
        for (i, k) in Kind::ALL.iter().enumerate() {
            assert_eq!(Kind::from_code(i as u8), Some(*k));
        }
        assert_eq!(Kind::from_code(7), None);
    }
}
