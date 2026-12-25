//! The on-card journal: one contact is one line of ADIF 3.1.8, ended
//! `<EOR>` CR LF. A normal contact is well under [`MAX_RECORD`] (a card
//! sector); see that constant for the few records that run longer.
//!
//! The file is append only, as `contest_card.c` does it: a change is one
//! `fat_append` of a whole line, so a pulled card or a power cut loses at
//! most the line being written. A line with no `<EOR>`, a bad check, or a
//! field length that runs past it is skipped when the file is read again,
//! and the count of skips is kept.
//!
//! Each of our records carries three fields of its own: `APP_SHACKBOX_ID`
//! (the sync number), `APP_SHACKBOX_REV` (0, 1, 2 ... per edit),
//! `APP_SHACKBOX_TSRC` (the time source letter), `APP_SHACKBOX_DEL` (`Y`
//! when the contact was deleted), and, last before `<EOR>`,
//! `APP_SHACKBOX_CK`: eight hex digits, the CRC-32 of the line's bytes
//! before that field. A record from another program has no `APP_SHACKBOX_CK`
//! and is accepted when it parses whole.
//!
//! The highest `APP_SHACKBOX_REV` of an id wins; a deleted id is gone. The
//! reader only yields records; resolving the winners is
//! [`crate::index`]'s job (it has the id and revision of every record).

use crate::record::{Record, TimeSrc, CONF_CARD, CONF_EQSL, CONF_LOTW};

/// The size of the line buffer the firmware lends the writer and the
/// reader: one card sector. A normal contact is one `fat_append` well under
/// this (the design note's ~220-byte average), so a pulled card loses at
/// most one line. The writer bounds itself by the buffer it is given, not by
/// this number, so the heavy-duty LOG app can pass a bigger buffer to write
/// or read a record that carries an unusual number of award and reference
/// fields (over 512 bytes); such a record still parses whole and is skipped
/// cleanly if torn.
pub const MAX_RECORD: usize = 512;

// ------------------------------------------------------------------ CRC-32

/// CRC-32 (ISO-HDLC / zlib: reflected, polynomial 0xEDB88320, pre- and
/// post-inverted), built a chunk at a time with no table in RAM.
#[derive(Clone, Copy)]
pub struct Crc32(u32);

impl Crc32 {
    pub fn new() -> Self {
        Crc32(0xFFFF_FFFF)
    }

    pub fn update(&mut self, bytes: &[u8]) {
        let mut c = self.0;
        for &b in bytes {
            c ^= b as u32;
            for _ in 0..8 {
                let mask = (c & 1).wrapping_neg();
                c = (c >> 1) ^ (0xEDB8_8320 & mask);
            }
        }
        self.0 = c;
    }

    pub fn finish(self) -> u32 {
        self.0 ^ 0xFFFF_FFFF
    }
}

impl Default for Crc32 {
    fn default() -> Self {
        Crc32::new()
    }
}

/// CRC-32 of a slice in one call.
pub fn crc32(bytes: &[u8]) -> u32 {
    let mut c = Crc32::new();
    c.update(bytes);
    c.finish()
}

// ------------------------------------------------------------------ writer

/// A bounded writer into the caller's buffer. Overflow is remembered, not a
/// panic.
struct Out<'a> {
    buf: &'a mut [u8],
    len: usize,
    full: bool,
}

impl Out<'_> {
    fn bytes(&mut self, s: &[u8]) {
        let end = self.len.saturating_add(s.len());
        if end > self.buf.len() {
            self.full = true;
            return;
        }
        // end <= buf.len(), checked above.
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

    /// `<NAME:len>value ` (nothing if `value` is empty).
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
        let mut t = Out {
            buf: &mut tmp,
            len: 0,
            full: false,
        };
        t.number(n, 1);
        let l = t.len;
        self.field(name, &tmp[..l]);
    }
}

/// Write `rec` as one journal line into `out`: every field it holds, the
/// `APP_SHACKBOX_*` fields, the CRC-32 check, and `<EOR>` CR LF. The number
/// of bytes written, or `None` if `out` is too small. A normal contact fits
/// well under [`MAX_RECORD`]; pass a bigger buffer for a record that carries
/// an unusual number of fields. `rec.id` of 0 writes no id (unnumbered).
pub fn write_record(rec: &Record, out: &mut [u8]) -> Option<usize> {
    let mut o = Out {
        buf: out,
        len: 0,
        full: false,
    };

    o.field("CALL", rec.call.as_bytes());
    o.num_field("QSO_DATE", rec.date);
    if rec.time != 0 || rec.date != 0 {
        // Always write a time when there is a date, padded to HHMMSS.
        let mut tmp = [0u8; 10];
        let mut t = Out {
            buf: &mut tmp,
            len: 0,
            full: false,
        };
        t.number(rec.time, 6);
        let l = t.len;
        o.field("TIME_ON", &tmp[..l]);
    }
    o.field("BAND", rec.band.as_bytes());
    o.field("BAND_RX", rec.band_rx.as_bytes());
    freq_field(&mut o, "FREQ", rec.freq_hz);
    freq_field(&mut o, "FREQ_RX", rec.freq_rx_hz);
    o.field("MODE", rec.mode.as_bytes());
    o.field("SUBMODE", rec.submode.as_bytes());
    o.field("RST_SENT", rec.rst_sent.as_bytes());
    o.field("RST_RCVD", rec.rst_rcvd.as_bytes());
    o.field("NAME", rec.name.as_bytes());
    o.field("GRIDSQUARE", rec.grid.as_bytes());
    o.field("VUCC_GRIDS", rec.vucc_grids.as_bytes());
    o.field("STATE", rec.state.as_bytes());
    o.field("CNTY", rec.cnty.as_bytes());
    o.num_field("DXCC", rec.dxcc as u32);
    o.num_field("CQZ", rec.cq_zone as u32);
    o.num_field("ITUZ", rec.itu_zone as u32);
    o.field("CONT", rec.cont.as_bytes());
    o.field("IOTA", rec.iota.as_bytes());

    // Their park / summit / flora-fauna. The specific ref and the generic
    // SIG/SIG_INFO pair are written exactly as the record holds them; a park
    // set with `Record::set_their_park` (and the SOTA/WWFF forms) fills both,
    // so an uploader that reads either finds it.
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
    o.field("STATION_CALLSIGN", rec.station_callsign.as_bytes());
    o.field("OPERATOR", rec.operator.as_bytes());
    o.field("MY_GRIDSQUARE", rec.my_gridsquare.as_bytes());
    o.field("MY_STATE", rec.my_state.as_bytes());
    o.field("MY_CNTY", rec.my_cnty.as_bytes());
    o.num_field("MY_DXCC", rec.my_dxcc as u32);
    o.num_field("MY_CQ_ZONE", rec.my_cq_zone as u32);
    o.num_field("MY_ITU_ZONE", rec.my_itu_zone as u32);
    o.field("MY_IOTA", rec.my_iota.as_bytes());
    o.field("CONTEST_ID", rec.contest_id.as_bytes());
    o.field("COMMENT", rec.comment.as_bytes());

    if rec.conf & CONF_CARD != 0 {
        o.field("QSL_RCVD", b"Y");
    }
    if rec.conf & CONF_LOTW != 0 {
        o.field("LOTW_QSL_RCVD", b"Y");
    }
    if rec.conf & CONF_EQSL != 0 {
        o.field("EQSL_QSL_RCVD", b"Y");
    }

    o.num_field("APP_SHACKBOX_ID", rec.id);
    // REV is written even at 0 so a record always says its revision.
    let mut rb = [0u8; 10];
    let rl = {
        let mut t = Out {
            buf: &mut rb,
            len: 0,
            full: false,
        };
        t.number(rec.rev as u32, 1);
        t.len
    };
    o.field("APP_SHACKBOX_REV", &rb[..rl]);
    o.field("APP_SHACKBOX_TSRC", &[rec.tsrc.letter()]);
    if rec.deleted {
        o.field("APP_SHACKBOX_DEL", b"Y");
    }

    if o.full {
        return None;
    }
    // The CRC covers everything written so far (the line's bytes before the
    // check field). Then the check field and the record end.
    let ck = crc32(&o.buf[..o.len]);
    let mut hex = [0u8; 8];
    hex_u32(ck, &mut hex);
    o.field("APP_SHACKBOX_CK", &hex);
    o.bytes(b"<EOR>\r\n");
    if o.full {
        None
    } else {
        Some(o.len)
    }
}

fn freq_field(o: &mut Out, name: &str, hz: u32) {
    if hz == 0 {
        return;
    }
    let mut f = [0u8; 16];
    let l = {
        let mut t = Out {
            buf: &mut f,
            len: 0,
            full: false,
        };
        t.number(hz / 1_000_000, 1);
        t.bytes(b".");
        t.number(hz % 1_000_000, 6);
        t.len
    };
    o.field(name, &f[..l]);
}

fn hex_u32(n: u32, out: &mut [u8; 8]) {
    const H: &[u8; 16] = b"0123456789ABCDEF";
    for (i, slot) in out.iter_mut().enumerate() {
        let shift = 28 - i * 4;
        *slot = H[((n >> shift) & 0xF) as usize];
    }
}

// ------------------------------------------------------------------ reader

/// Reads records from ADIF text fed a chunk at a time (a card sector, a
/// whole file, any size), with a line buffer the caller lends.
///
/// Feed bytes with [`JournalReader::feed`]; every complete, valid record is
/// handed to the callback. A record with no `<EOR>`, a failed check, or that
/// runs past the buffer is skipped and counted ([`JournalReader::skipped`]).
/// Call [`JournalReader::finish`] at the end so a record left in the buffer
/// is counted. The buffer should be at least [`MAX_RECORD`] bytes, or every
/// full record overflows it.
///
/// Reading our own journal, [`JournalReader::new`] requires every record's
/// `APP_SHACKBOX_CK`: a record without one, or with one that does not match,
/// is skipped, so a corrupted line can never be taken for a good one.
/// Reading another program's file (an import), [`JournalReader::lenient`]
/// takes a record with no check field when it parses whole.
pub struct JournalReader<'a> {
    buf: &'a mut [u8],
    len: usize,
    require_ck: bool,
    anchored: bool, // buf[0] is the current record's first '<'
    fpos: usize,    // parse cursor (next field, from the previous '<' on)
    rec: Record,
    has_ck: bool,
    ck_bad: bool, // the check field was there but not eight hex digits
    ck: u32,
    ck_at: usize, // offset of the '<' of APP_SHACKBOX_CK
    skipped: u32,
    resync: bool,
    tail: [u8; 5], // rolling last bytes, to find a boundary while resyncing
}

impl<'a> JournalReader<'a> {
    /// A reader for our own journal: every record must carry a matching
    /// `APP_SHACKBOX_CK`.
    pub fn new(buf: &'a mut [u8]) -> Self {
        JournalReader {
            buf,
            len: 0,
            require_ck: true,
            anchored: false,
            fpos: 0,
            rec: Record::new(),
            has_ck: false,
            ck_bad: false,
            ck: 0,
            ck_at: 0,
            skipped: 0,
            resync: false,
            tail: [0; 5],
        }
    }

    /// A reader for an import: a record without `APP_SHACKBOX_CK` (another
    /// program's) is taken when it parses whole; a check field that is
    /// present must still match.
    pub fn lenient(buf: &'a mut [u8]) -> Self {
        let mut r = JournalReader::new(buf);
        r.require_ck = false;
        r
    }

    /// Records skipped so far (no `<EOR>`, bad or missing check, or too long).
    pub fn skipped(&self) -> u32 {
        self.skipped
    }

    /// Feed a chunk; `on` is called for each complete, valid record.
    pub fn feed(&mut self, mut chunk: &[u8], mut on: impl FnMut(&Record)) {
        while !chunk.is_empty() {
            if self.resync {
                chunk = self.resync_scan(chunk);
                continue;
            }
            if self.len == self.buf.len() {
                // Full and nothing could be extracted last round: the record
                // is longer than the buffer. Drop it and resync.
                self.overflow();
                continue;
            }
            let space = self.buf.len() - self.len;
            let take = space.min(chunk.len());
            self.buf[self.len..self.len + take].copy_from_slice(&chunk[..take]);
            self.len += take;
            chunk = &chunk[take..];
            self.drain(&mut on);
        }
    }

    /// End of input. A record still in the buffer (no `<EOR>`) is counted.
    pub fn finish(&mut self) {
        if self.anchored || self.started_in_buf() {
            self.skipped += 1;
        }
        self.anchored = false;
        self.len = 0;
    }

    fn started_in_buf(&self) -> bool {
        self.buf[..self.len].contains(&b'<')
    }

    fn overflow(&mut self) {
        self.skipped += 1;
        self.len = 0;
        self.anchored = false;
        self.resync = true;
        self.tail = [0; 5];
    }

    /// Drop bytes until a complete `<EOR>` or `<EOH>` is seen, then resume.
    /// Returns the rest of the chunk (after the boundary).
    fn resync_scan<'c>(&mut self, chunk: &'c [u8]) -> &'c [u8] {
        for (i, &b) in chunk.iter().enumerate() {
            self.tail.rotate_left(1);
            self.tail[4] = b;
            if tail_is(&self.tail, b"<EOR>") || tail_is(&self.tail, b"<EOH>") {
                self.resync = false;
                self.tail = [0; 5];
                return &chunk[i + 1..];
            }
        }
        &[]
    }

    /// Pull every complete record from the front of the buffer.
    fn drain(&mut self, on: &mut impl FnMut(&Record)) {
        loop {
            match self.step() {
                Step::Record => {
                    on(&self.rec);
                    self.reset_after_record();
                }
                Step::Header | Step::Skipped => self.reset_after_record(),
                Step::NeedMore => return,
            }
        }
    }

    fn reset_after_record(&mut self) {
        self.anchored = false;
        self.rec = Record::new();
        self.has_ck = false;
        self.ck_bad = false;
        self.ck = 0;
        self.ck_at = 0;
        self.fpos = 0;
    }

    /// Shift `n` bytes off the front of the buffer.
    fn consume(&mut self, n: usize) {
        let n = n.min(self.len);
        self.buf.copy_within(n..self.len, 0);
        self.len -= n;
    }

    fn step(&mut self) -> Step {
        let data = &self.buf[..self.len];
        if !self.anchored {
            // Discard leading inter-record whitespace up to the first '<'.
            match data.iter().position(|&b| b == b'<') {
                Some(0) => {
                    self.anchored = true;
                    self.fpos = 0;
                }
                Some(p) => {
                    self.consume(p);
                    self.anchored = true;
                    self.fpos = 0;
                }
                None => {
                    self.consume(self.len); // all whitespace
                    return Step::NeedMore;
                }
            }
        }

        loop {
            let data = &self.buf[..self.len];
            // Find the next tag's '<', from fpos on.
            let Some(rel) = data
                .get(self.fpos..)
                .and_then(|s| s.iter().position(|&b| b == b'<'))
            else {
                return Step::NeedMore;
            };
            let lt = self.fpos + rel;
            self.fpos = lt;
            let Some(grel) = data
                .get(lt + 1..)
                .and_then(|s| s.iter().position(|&b| b == b'>'))
            else {
                return Step::NeedMore;
            };
            let gt = lt + 1 + grel;
            let tag = &data[lt + 1..gt];
            let after = gt + 1;

            // A tag with no ':' is EOR, EOH, or an unknown bare tag.
            if !tag.contains(&b':') {
                if tag.eq_ignore_ascii_case(b"EOR") {
                    // Check (CRC over buf[0..ck_at]) before the bytes move.
                    let outcome = self.finalize();
                    self.consume(after);
                    return outcome;
                }
                if tag.eq_ignore_ascii_case(b"EOH") {
                    self.consume(after);
                    return Step::Header;
                }
                self.fpos = after; // ignore the bare tag
                continue;
            }

            // NAME:LEN[:TYPE]
            let mut parts = tag.split(|&b| b == b':');
            let name = parts.next().unwrap_or(&[]);
            let Some(len) = parts.next().and_then(parse_len) else {
                self.fpos = after; // a malformed length: ignore the tag
                continue;
            };
            let Some(end) = after.checked_add(len) else {
                self.fpos = lt;
                return Step::NeedMore; // length so huge it will overflow the buffer
            };
            if end > self.len {
                self.fpos = lt; // the value runs past what we have: wait
                return Step::NeedMore;
            }
            let value = &self.buf[after..end];
            if name.eq_ignore_ascii_case(b"APP_SHACKBOX_CK") {
                if self.has_ck {
                    self.ck_bad = true; // two check fields: corrupt
                }
                self.has_ck = true;
                match parse_hex(value) {
                    Some(v) => self.ck = v,
                    None => self.ck_bad = true,
                }
                self.ck_at = lt;
            } else {
                // The check field is always last. A field after it is not
                // covered by the CRC, so corruption could sneak one in: a
                // record with a field after its check is refused.
                if self.has_ck {
                    self.ck_bad = true;
                }
                set_field(&mut self.rec, name, value);
            }
            self.fpos = end;
        }
    }

    /// At `<EOR>` (bytes already consumed): check the record and say what to
    /// report. A bad check, or an empty record, is counted as a skip.
    fn finalize(&mut self) -> Step {
        let ok = if self.has_ck {
            // The CRC is over the record's bytes before the check field.
            !self.ck_bad && crc32(self.buf.get(..self.ck_at).unwrap_or(&[])) == self.ck
        } else {
            // No check field: our journal refuses it (a corruption that
            // mangled the check), an import takes it (another program's).
            !self.require_ck
        };
        if !ok || (self.rec.call.is_empty() && self.rec.id == 0) {
            self.skipped += 1;
            Step::Skipped
        } else {
            Step::Record
        }
    }
}

enum Step {
    Record,
    Header,
    Skipped,
    NeedMore,
}

fn tail_is(tail: &[u8; 5], want: &[u8; 5]) -> bool {
    tail.eq_ignore_ascii_case(want)
}

fn parse_len(s: &[u8]) -> Option<usize> {
    if s.is_empty() || s.len() > 7 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    let mut n: usize = 0;
    for &b in s {
        n = n.checked_mul(10)?.checked_add((b - b'0') as usize)?;
    }
    Some(n)
}

fn parse_num(s: &[u8]) -> u32 {
    let mut n: u32 = 0;
    for &b in s {
        if b.is_ascii_digit() {
            n = n.saturating_mul(10).saturating_add((b - b'0') as u32);
        } else {
            break;
        }
    }
    n
}

fn parse_hex(s: &[u8]) -> Option<u32> {
    if s.len() != 8 {
        return None;
    }
    let mut n: u32 = 0;
    for &b in s {
        let d = (b as char).to_digit(16)?;
        n = (n << 4) | d;
    }
    Some(n)
}

/// Frequency from ADIF MHz text ("14.074000"), whole Hz. Shared with the
/// small `adif` reader's rule.
fn parse_mhz(s: &[u8]) -> u32 {
    crate::adif::parse_mhz(s).unwrap_or(0)
}

/// Set one ADIF field on a record from a file's `NAME` and `value`.
fn set_field(rec: &mut Record, name: &[u8], value: &[u8]) {
    let is = |s: &str| name.eq_ignore_ascii_case(s.as_bytes());
    if is("CALL") {
        rec.call.set_upper(value);
    } else if is("QSO_DATE") {
        rec.date = parse_num(value);
    } else if is("TIME_ON") {
        rec.time = match value.len() {
            4 => parse_num(value) * 100,
            6 => parse_num(value),
            _ => rec.time,
        };
    } else if is("FREQ") {
        rec.set_freq(parse_mhz(value));
    } else if is("FREQ_RX") {
        rec.set_freq_rx(parse_mhz(value));
    } else if is("BAND") {
        rec.band.set_upper(value);
    } else if is("BAND_RX") {
        rec.band_rx.set_upper(value);
    } else if is("MODE") {
        rec.mode.set_upper(value);
    } else if is("SUBMODE") {
        rec.submode.set_upper(value);
    } else if is("RST_SENT") {
        rec.rst_sent.set(value);
    } else if is("RST_RCVD") {
        rec.rst_rcvd.set(value);
    } else if is("NAME") {
        rec.name.set(value);
    } else if is("GRIDSQUARE") {
        rec.grid.set_upper(value);
    } else if is("VUCC_GRIDS") {
        rec.vucc_grids.set_upper(value);
    } else if is("STATE") {
        rec.state.set_upper(value);
    } else if is("CNTY") {
        rec.cnty.set(value);
    } else if is("DXCC") {
        rec.dxcc = parse_num(value) as u16;
    } else if is("CQZ") {
        rec.cq_zone = parse_num(value) as u8;
    } else if is("ITUZ") {
        rec.itu_zone = parse_num(value) as u8;
    } else if is("CONT") {
        rec.cont.set_upper(value);
    } else if is("IOTA") {
        rec.iota.set_upper(value);
    } else if is("POTA_REF") {
        rec.pota_ref.set_upper(value);
    } else if is("MY_POTA_REF") {
        rec.my_pota_ref.set_upper(value);
    } else if is("SOTA_REF") {
        rec.sota_ref.set_upper(value);
    } else if is("MY_SOTA_REF") {
        rec.my_sota_ref.set_upper(value);
    } else if is("WWFF_REF") {
        rec.wwff_ref.set_upper(value);
    } else if is("MY_WWFF_REF") {
        rec.my_wwff_ref.set_upper(value);
    } else if is("SIG") {
        rec.sig.set_upper(value);
    } else if is("SIG_INFO") {
        rec.sig_info.set_upper(value);
    } else if is("MY_SIG") {
        rec.my_sig.set_upper(value);
    } else if is("MY_SIG_INFO") {
        rec.my_sig_info.set_upper(value);
    } else if is("PROP_MODE") {
        rec.prop_mode.set_upper(value);
    } else if is("SAT_NAME") {
        rec.sat_name.set_upper(value);
    } else if is("TX_PWR") {
        rec.tx_pwr.set(value);
    } else if is("STATION_CALLSIGN") {
        rec.station_callsign.set_upper(value);
    } else if is("OPERATOR") {
        rec.operator.set_upper(value);
    } else if is("MY_GRIDSQUARE") {
        rec.my_gridsquare.set_upper(value);
    } else if is("MY_STATE") {
        rec.my_state.set_upper(value);
    } else if is("MY_CNTY") {
        rec.my_cnty.set(value);
    } else if is("MY_DXCC") {
        rec.my_dxcc = parse_num(value) as u16;
    } else if is("MY_CQ_ZONE") {
        rec.my_cq_zone = parse_num(value) as u8;
    } else if is("MY_ITU_ZONE") {
        rec.my_itu_zone = parse_num(value) as u8;
    } else if is("MY_IOTA") {
        rec.my_iota.set_upper(value);
    } else if is("CONTEST_ID") {
        rec.contest_id.set_upper(value);
    } else if is("COMMENT") {
        rec.comment.set(value);
    } else if is("APP_SHACKBOX_ID") {
        rec.id = parse_num(value);
    } else if is("APP_SHACKBOX_REV") {
        rec.rev = parse_num(value) as u16;
    } else if is("APP_SHACKBOX_TSRC") {
        rec.tsrc = TimeSrc::from_letter(value.first().copied().unwrap_or(b'M'));
    } else if is("APP_SHACKBOX_DEL") {
        rec.deleted = value.eq_ignore_ascii_case(b"Y");
    } else if is("QSL_RCVD") {
        if qsl_yes(value) {
            rec.conf |= CONF_CARD;
        }
    } else if is("LOTW_QSL_RCVD") {
        if qsl_yes(value) {
            rec.conf |= CONF_LOTW;
        }
    } else if is("EQSL_QSL_RCVD") && qsl_yes(value) {
        rec.conf |= CONF_EQSL;
    }
}

/// ADIF QSL_RCVD: Y (yes) or V (verified) mean confirmed.
fn qsl_yes(value: &[u8]) -> bool {
    value.eq_ignore_ascii_case(b"Y") || value.eq_ignore_ascii_case(b"V")
}
