//! Export a tidied log to the formats operators upload (the LOG app, order
//! part 5):
//!
//! - [`Format::Full`]: plain ADIF 3.1.8, every field the contact holds.
//! - [`Format::Pota`]: the fields a POTA upload needs ([`pota_required`]
//!   checks a record carries them; the LOG app writes one file per park and
//!   UTC day and refuses the whole export, naming the field, when one is
//!   missing).
//! - [`Format::Wwff`]: the WWFF references ([`wwff_filename`] builds the
//!   `<call>@<reference><yyyymmdd>.adi` name the operator wants).
//! - [`Format::Sota`]: `MY_SOTA_REF` and `SOTA_REF`.
//! - [`Format::Tqsl`]: only the contacts and fields the ARRL's Logbook of
//!   the World takes (a contact LoTW counts for nothing is left out; a
//!   `PROP_MODE` LoTW does not know is dropped; `SAT` is kept only with its
//!   name; a mode LoTW has no name for is left out).
//!
//! Pure and allocation-free: writes ADIF bytes into a caller-lent buffer,
//! one record at a time. The LOG app loops over the tidied records (the
//! winning, non-deleted revision of each id, from [`crate::merge`]) and, for
//! the grouped formats, once per group. Each record is read back and checked
//! field by field in `tests/export.rs`.

use crate::record::{lotw_prop, lotw_sat_ok, service_mode, PropForLotw, Record};

/// Which upload format to write.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Format {
    /// Plain ADIF 3.1.8, by date range.
    Full,
    /// For POTA.
    Pota,
    /// For WWFF.
    Wwff,
    /// For SOTA.
    Sota,
    /// For the ARRL's Logbook of the World (what TQSL signs).
    Tqsl,
}

/// What writing one record for a format produced.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Written {
    /// Written; the number of bytes.
    Bytes(usize),
    /// This record does not belong in this format's file (an empty call, or
    /// a contact LoTW counts for nothing). Nothing written.
    Skipped,
    /// The buffer was too small. Nothing written (never a part record).
    TooSmall,
}

/// A required field a POTA export record was missing.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum PotaField {
    StationCall,
    Call,
    Date,
    Time,
    Band,
    Mode,
    MyPark,
}

/// Inclusive date-range test (dates are `YYYYMMDD`). A bound of 0 is open
/// (no lower, or no upper, limit).
pub fn in_range(date: u32, from: u32, to: u32) -> bool {
    (from == 0 || date >= from) && (to == 0 || date <= to)
}

/// Does a record carry every field a POTA upload needs? `my_call` fills
/// `STATION_CALLSIGN` when the record's own is empty. `Ok(())`, or the first
/// missing field so the LOG app can name it in a plain refusal.
pub fn pota_required(rec: &Record, my_call: &[u8]) -> Result<(), PotaField> {
    if rec.station_callsign.is_empty() && my_call.is_empty() {
        return Err(PotaField::StationCall);
    }
    if rec.call.is_empty() {
        return Err(PotaField::Call);
    }
    if rec.date == 0 {
        return Err(PotaField::Date);
    }
    if rec.time == 0 {
        return Err(PotaField::Time);
    }
    if rec.band.is_empty() {
        return Err(PotaField::Band);
    }
    if rec.mode.is_empty() {
        return Err(PotaField::Mode);
    }
    if rec.my_pota_ref.is_empty() {
        return Err(PotaField::MyPark);
    }
    Ok(())
}

/// Build the ideal WWFF file name `<call>@<reference><yyyymmdd>.adi` into
/// `out`. The length, or `None` if `out` is too small. The card's 8.3 names
/// cannot hold this, so the firmware writes an 8.3 name and shows the
/// operator this full name to rename the file to.
pub fn wwff_filename(call: &[u8], reference: &[u8], day: u32, out: &mut [u8]) -> Option<usize> {
    let mut o = W {
        buf: out,
        len: 0,
        full: false,
    };
    o.bytes(call);
    o.bytes(b"@");
    o.bytes(reference);
    o.number(day, 8);
    o.bytes(b".adi");
    o.done()
}

/// The header for an export file. ADIF 3.1.8. `None` if `out` is too small.
pub fn write_header(format: Format, out: &mut [u8]) -> Option<usize> {
    let mut o = W {
        buf: out,
        len: 0,
        full: false,
    };
    o.bytes(b"ShackBox log (");
    o.bytes(format_name(format));
    o.bytes(b")\n");
    o.field("ADIF_VER", b"3.1.8");
    o.field("PROGRAMID", b"shackbox-modes");
    o.bytes(b"<EOH>\n");
    o.done()
}

fn format_name(f: Format) -> &'static [u8] {
    match f {
        Format::Full => b"full",
        Format::Pota => b"POTA",
        Format::Wwff => b"WWFF",
        Format::Sota => b"SOTA",
        Format::Tqsl => b"TQSL",
    }
}

/// Write one record for `format` into `out`, ending with a newline.
/// `my_call` fills `STATION_CALLSIGN`/`OPERATOR` when the record's own is
/// empty. See [`Written`].
pub fn write_record(rec: &Record, format: Format, my_call: &[u8], out: &mut [u8]) -> Written {
    if rec.call.is_empty() {
        return Written::Skipped;
    }
    let mut o = W {
        buf: out,
        len: 0,
        full: false,
    };
    let station = if rec.station_callsign.is_empty() {
        my_call
    } else {
        rec.station_callsign.as_bytes()
    };
    match format {
        Format::Tqsl => {
            if !write_tqsl(rec, station, &mut o) {
                return Written::Skipped;
            }
        }
        _ => write_general(rec, format, station, &mut o),
    }
    o.bytes(b"<EOR>\n");
    match o.done() {
        Some(n) => Written::Bytes(n),
        None => Written::TooSmall,
    }
}

/// The common contact fields (Full, POTA, WWFF, SOTA), with the activity
/// references each format cares about. POTA and WWFF keep the generic
/// `SIG`/`MY_SIG` pair (what the uploaders read); the specific `*_REF`
/// fields go in the Full and SOTA files.
fn write_general(rec: &Record, format: Format, station: &[u8], o: &mut W) {
    o.field("CALL", rec.call.as_bytes());
    o.num_field("QSO_DATE", rec.date);
    time_field(o, rec.time, rec.date);
    o.field("BAND", rec.band.as_bytes());
    freq_field(o, "FREQ", rec.freq_hz);
    o.field("MODE", rec.mode.as_bytes());
    o.field("SUBMODE", rec.submode.as_bytes());
    o.field("RST_SENT", rec.rst_sent.as_bytes());
    o.field("RST_RCVD", rec.rst_rcvd.as_bytes());

    match format {
        Format::Full => {
            o.field("NAME", rec.name.as_bytes());
            o.field("GRIDSQUARE", rec.grid.as_bytes());
            o.field("STATE", rec.state.as_bytes());
            o.num_field("DXCC", rec.dxcc as u32);
            o.field("POTA_REF", rec.pota_ref.as_bytes());
            o.field("SOTA_REF", rec.sota_ref.as_bytes());
            o.field("WWFF_REF", rec.wwff_ref.as_bytes());
            o.field("SIG", rec.sig.as_bytes());
            o.field("SIG_INFO", rec.sig_info.as_bytes());
            o.field("MY_POTA_REF", rec.my_pota_ref.as_bytes());
            o.field("MY_SOTA_REF", rec.my_sota_ref.as_bytes());
            o.field("MY_WWFF_REF", rec.my_wwff_ref.as_bytes());
            o.field("MY_SIG", rec.my_sig.as_bytes());
            o.field("MY_SIG_INFO", rec.my_sig_info.as_bytes());
            o.field("PROP_MODE", rec.prop_mode.as_bytes());
            o.field("SAT_NAME", rec.sat_name.as_bytes());
            o.field("TX_PWR", rec.tx_pwr.as_bytes());
            o.field("COMMENT", rec.comment.as_bytes());
            o.field("MY_GRIDSQUARE", rec.my_gridsquare.as_bytes());
        }
        Format::Pota => {
            o.field("MY_SIG", rec.my_sig.as_bytes());
            o.field("MY_SIG_INFO", rec.my_sig_info.as_bytes());
            o.field("SIG", rec.sig.as_bytes());
            o.field("SIG_INFO", rec.sig_info.as_bytes());
        }
        Format::Wwff => {
            o.field("MY_SIG", rec.my_sig.as_bytes());
            o.field("MY_SIG_INFO", rec.my_sig_info.as_bytes());
            o.field("SIG", rec.sig.as_bytes());
            o.field("SIG_INFO", rec.sig_info.as_bytes());
        }
        Format::Sota => {
            o.field("MY_SOTA_REF", rec.my_sota_ref.as_bytes());
            o.field("SOTA_REF", rec.sota_ref.as_bytes());
        }
        Format::Tqsl => {}
    }
    o.field("STATION_CALLSIGN", station);
    if !rec.operator.is_empty() {
        o.field("OPERATOR", rec.operator.as_bytes());
    }
    if format == Format::Full {
        o.field("MY_STATE", rec.my_state.as_bytes());
    }
}

/// The fields the ARRL's Logbook of the World uses to match a contact.
/// Returns false (write nothing) when LoTW counts the contact for nothing:
/// a mode it has no name for, or a `PROP_MODE` that excludes the contact.
fn write_tqsl(rec: &Record, station: &[u8], o: &mut W) -> bool {
    let mode = match service_mode(rec.mode.as_bytes(), rec.submode.as_bytes()) {
        Some(m) => m,
        None => return false,
    };
    // Repeater / internet / EchoLink / IRLP count for no award.
    let prop = match lotw_prop(rec.prop_mode.as_bytes()) {
        PropForLotw::ExcludeContact => return false,
        // Drop a prop mode LoTW does not know, keep the contact.
        PropForLotw::Drop => &b""[..],
        PropForLotw::Keep => rec.prop_mode.as_bytes(),
    };
    // SAT is kept only paired with its name; an unpaired SAT (or a stray
    // SAT_NAME) is dropped so the contact still uploads as a plain one.
    let paired = lotw_sat_ok(rec.prop_mode.as_bytes(), rec.sat_name.as_bytes());
    let (prop, sat) = if paired {
        (prop, rec.sat_name.as_bytes())
    } else {
        (&b""[..], &b""[..])
    };

    o.field("CALL", rec.call.as_bytes());
    o.num_field("QSO_DATE", rec.date);
    time_field(o, rec.time, rec.date);
    o.field("BAND", rec.band.as_bytes());
    freq_field(o, "FREQ", rec.freq_hz);
    o.field("MODE", mode);
    o.field("GRIDSQUARE", rec.grid.as_bytes());
    o.field("PROP_MODE", prop);
    o.field("SAT_NAME", sat);
    o.field("STATION_CALLSIGN", station);
    true
}

// A time field padded to HHMMSS when there is a date (as the journal does).
fn time_field(o: &mut W, time: u32, date: u32) {
    if time == 0 && date == 0 {
        return;
    }
    let mut tmp = [0u8; 10];
    let mut t = W {
        buf: &mut tmp,
        len: 0,
        full: false,
    };
    t.number(time, 6);
    let l = t.len;
    o.field("TIME_ON", &tmp[..l]);
}

fn freq_field(o: &mut W, name: &str, hz: u32) {
    if hz == 0 {
        return;
    }
    let mut f = [0u8; 16];
    let mut t = W {
        buf: &mut f,
        len: 0,
        full: false,
    };
    t.number(hz / 1_000_000, 1);
    t.bytes(b".");
    t.number(hz % 1_000_000, 6);
    let l = t.len;
    o.field(name, &f[..l]);
}

/// A bounded ADIF writer into the caller's buffer. Overflow is remembered,
/// never a panic; the same shape as the writer in `journal.rs`.
struct W<'a> {
    buf: &'a mut [u8],
    len: usize,
    full: bool,
}

impl W<'_> {
    fn bytes(&mut self, s: &[u8]) {
        let end = self.len.saturating_add(s.len());
        if end > self.buf.len() {
            self.full = true;
            return;
        }
        self.buf[self.len..end].copy_from_slice(s);
        self.len = end;
    }

    fn number(&mut self, mut n: u32, min_digits: usize) {
        let mut d = [b'0'; 10];
        let mut i = d.len();
        while n > 0 || d.len() - i < min_digits {
            i -= 1;
            d[i] = b'0' + (n % 10) as u8;
            n /= 10;
        }
        self.bytes(&d[i..]);
    }

    fn field(&mut self, name: &str, value: &[u8]) {
        if value.is_empty() {
            return;
        }
        self.bytes(b"<");
        self.bytes(name.as_bytes());
        self.bytes(b":");
        self.number(value.len() as u32, 1);
        self.bytes(b">");
        self.bytes(value);
        self.bytes(b" ");
    }

    fn num_field(&mut self, name: &str, n: u32) {
        if n == 0 {
            return;
        }
        let mut tmp = [0u8; 10];
        let mut t = W {
            buf: &mut tmp,
            len: 0,
            full: false,
        };
        t.number(n, 1);
        let l = t.len;
        self.field(name, &tmp[..l]);
    }

    fn done(self) -> Option<usize> {
        (!self.full).then_some(self.len)
    }
}
