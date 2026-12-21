//! ADIF for POTA: one upload file per park per UTC day, written record by
//! record into a caller's buffer, and the same files read back.
//!
//! Fields (ADIF 3.1.4 and later; POTA's ADIF guide,
//! docs.pota.app/docs/activator_reference/ADIF_for_POTA_reference.html,
//! page last modified 2026-07-08): required STATION_CALLSIGN, CALL,
//! QSO_DATE, TIME_ON, BAND, MODE (or SUBMODE); then FREQ, SUBMODE,
//! RST_SENT, RST_RCVD, MY_SIG=POTA, MY_SIG_INFO (the park, no @location),
//! MY_POTA_REF (the park as given, @location kept: a POTARefList of one,
//! since POTA wants a separate file for each park), and for park to park
//! SIG=POTA, SIG_INFO and POTA_REF, one record per park of theirs.

use awards::adif::{Fields, Item};
use logbook::adif::parse_mhz;

use crate::log::{Contact, Log, MyParks, Reject, TheirParks};
use crate::refs::{Ref, RefList};

/// A record is never longer than this.
pub const RECORD_MAX: usize = 512;

/// The header's ADIF version: the newest field written (POTA_REF,
/// MY_POTA_REF) came in 3.1.4.
pub const ADIF_VER: &[u8] = b"3.1.4";

struct Out<'a> {
    buf: &'a mut [u8],
    len: usize,
    full: bool,
}

impl Out<'_> {
    fn bytes(&mut self, s: &[u8]) {
        match self
            .len
            .checked_add(s.len())
            .and_then(|end| self.buf.get_mut(self.len..end))
        {
            Some(d) => {
                d.copy_from_slice(s);
                self.len += s.len();
            }
            None => self.full = true,
        }
    }

    fn number(&mut self, mut n: u32, min_digits: usize) {
        let mut d = [b'0'; 10];
        let mut i = d.len();
        while (n > 0 || d.len() - i < min_digits) && i > 0 {
            i -= 1;
            if let Some(c) = d.get_mut(i) {
                *c = b'0' + (n % 10) as u8;
            }
            n /= 10;
        }
        self.bytes(d.get(i..).unwrap_or(&[]));
    }

    fn field(&mut self, name: &[u8], value: &[u8]) {
        if value.is_empty() {
            return;
        }
        self.bytes(b"<");
        self.bytes(name);
        self.bytes(b":");
        self.number(value.len() as u32, 1);
        self.bytes(b">");
        self.bytes(value);
        self.bytes(b" ");
    }

    fn done(self) -> Option<usize> {
        (!self.full).then_some(self.len)
    }
}

/// The file header. `None` if `out` is too small.
pub fn write_header(out: &mut [u8]) -> Option<usize> {
    let mut o = Out {
        buf: out,
        len: 0,
        full: false,
    };
    o.bytes(b"ShackBox POTA log\n");
    o.field(b"ADIF_VER", ADIF_VER);
    o.field(b"PROGRAMID", b"ShackBox");
    o.bytes(b"<EOH>\n");
    o.done()
}

fn digits(n: u32, w: usize, buf: &mut [u8; 16]) -> usize {
    let mut o = Out {
        buf,
        len: 0,
        full: false,
    };
    o.number(n, w);
    o.len
}

/// One record: contact `c` made from `park`, row `theirs` (park to park)
/// or `None`. `None` back if `out` is too small.
pub fn write_record(
    c: &Contact,
    station: &[u8],
    park: &Ref,
    theirs: Option<&Ref>,
    out: &mut [u8],
) -> Option<usize> {
    let mut o = Out {
        buf: out,
        len: 0,
        full: false,
    };
    let mut t = [0u8; 16];
    o.field(b"STATION_CALLSIGN", station);
    o.field(b"CALL", c.call.as_bytes());
    let l = digits(c.date, 8, &mut t);
    o.field(b"QSO_DATE", t.get(..l).unwrap_or(&[]));
    let l = digits(c.time, 6, &mut t);
    o.field(b"TIME_ON", t.get(..l).unwrap_or(&[]));
    o.field(b"BAND", c.band.as_bytes());
    if c.freq_hz != 0 {
        let mut f = [0u8; 20];
        let mut w = Out {
            buf: &mut f,
            len: 0,
            full: false,
        };
        w.number(c.freq_hz / 1_000_000, 1);
        w.bytes(b".");
        w.number(c.freq_hz % 1_000_000, 6);
        let l = w.len;
        o.field(b"FREQ", f.get(..l).unwrap_or(&[]));
    }
    o.field(b"MODE", c.mode.as_bytes());
    o.field(b"SUBMODE", c.submode.as_bytes());
    o.field(b"RST_SENT", c.rst_sent.as_bytes());
    o.field(b"RST_RCVD", c.rst_rcvd.as_bytes());
    o.field(b"MY_SIG", b"POTA");
    o.field(b"MY_SIG_INFO", park.park());
    o.field(b"MY_POTA_REF", park.as_bytes());
    if let Some(r) = theirs {
        o.field(b"SIG", b"POTA");
        o.field(b"SIG_INFO", r.park());
        o.field(b"POTA_REF", r.as_bytes());
    }
    o.bytes(b"<EOR>\n");
    o.done()
}

/// Where an export has got to. Start from `Cursor::default()`.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Cursor {
    pub entry: u32,
    pub their: u32,
}

/// What `next_record` gives.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Next {
    /// A record of this many bytes was written; the cursor moved on.
    Record(usize),
    /// No more records.
    End,
    /// `out` is too small; the cursor did not move.
    TooSmall,
}

/// The next record of `park`'s upload file for UTC `date`: every contact
/// of the day made from a site with `park`, one record per park of theirs
/// (or one), duplicate rows left out, in the order logged.
pub fn next_record<const N: usize, const S: usize>(
    log: &Log<N, S>,
    date: u32,
    park: &Ref,
    cur: &mut Cursor,
    out: &mut [u8],
) -> Next {
    loop {
        let i = cur.entry as usize;
        let Some(e) = log.get(i) else {
            return Next::End;
        };
        let here =
            e.c.date == date && log.site_parks(e.site).is_some_and(|s| s.contains(park));
        let rows = e.c.their.len().max(1);
        let j = cur.their as usize;
        if !here || j >= rows {
            cur.entry += 1;
            cur.their = 0;
            continue;
        }
        let theirs = e.c.their.as_slice().get(j);
        if log.row_is_dupe(i, park, theirs) {
            cur.their += 1;
            continue;
        }
        return match write_record(&e.c, log.station(), park, theirs, out) {
            Some(n) => {
                cur.their += 1;
                Next::Record(n)
            }
            None => Next::TooSmall,
        };
    }
}

/// One record read back.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Imported {
    pub c: Contact,
    /// Our parks (MY_POTA_REF, else MY_SIG_INFO when MY_SIG is POTA).
    pub mine: MyParks,
}

/// Reads POTA records from ADIF text in memory.
pub struct Reader<'a> {
    f: Fields<'a>,
}

fn parse_u32(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 9 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(s.iter().fold(0, |n, b| n * 10 + u32::from(b - b'0')))
}

impl<'a> Reader<'a> {
    pub fn new(data: &'a [u8]) -> Self {
        Reader {
            f: Fields::new(data),
        }
    }

    /// Bytes read so far.
    pub fn pos(&self) -> usize {
        self.f.pos()
    }

    /// The next record: `None` at the end (or where the text is cut short),
    /// `Some(Err)` for a record with a bad park reference (skipped; read
    /// on). Other checks are the log's (`Log::check`).
    pub fn next_record(&mut self) -> Option<Result<Imported, Reject>> {
        let mut c = Contact::new();
        let mut band_text: logbook::Field<6> = logbook::Field::new();
        let (mut my_sig, mut sig) = (false, false);
        let mut my_info: &[u8] = &[];
        let mut info: &[u8] = &[];
        let mut my_ref: &[u8] = &[];
        let mut their_ref: &[u8] = &[];
        loop {
            match self.f.next()? {
                Item::Eoh => {
                    c = Contact::new();
                    band_text = logbook::Field::new();
                    (my_sig, sig) = (false, false);
                    (my_info, info, my_ref, their_ref) = (&[], &[], &[], &[]);
                }
                Item::Field(name, v) => {
                    let is = |s: &[u8]| name.eq_ignore_ascii_case(s);
                    if is(b"CALL") {
                        c.call.set_upper(v);
                    } else if is(b"QSO_DATE") {
                        c.date = parse_u32(v).unwrap_or(0);
                    } else if is(b"TIME_ON") {
                        c.time = match parse_u32(v) {
                            Some(t) if v.len() == 4 => t * 100,
                            Some(t) if v.len() == 6 => t,
                            _ => 0,
                        };
                    } else if is(b"FREQ") {
                        if let Some(hz) = parse_mhz(v) {
                            c.set_freq(hz);
                        }
                    } else if is(b"BAND") {
                        band_text.set_upper(v);
                    } else if is(b"MODE") {
                        c.mode.set_upper(v);
                    } else if is(b"SUBMODE") {
                        c.submode.set_upper(v);
                    } else if is(b"RST_SENT") {
                        c.rst_sent.set(v);
                    } else if is(b"RST_RCVD") {
                        c.rst_rcvd.set(v);
                    } else if is(b"MY_SIG") {
                        my_sig = v.eq_ignore_ascii_case(b"POTA");
                    } else if is(b"MY_SIG_INFO") {
                        my_info = v;
                    } else if is(b"SIG") {
                        sig = v.eq_ignore_ascii_case(b"POTA");
                    } else if is(b"SIG_INFO") {
                        info = v;
                    } else if is(b"MY_POTA_REF") {
                        my_ref = v;
                    } else if is(b"POTA_REF") {
                        their_ref = v;
                    }
                }
                Item::Eor => {
                    if c.band.is_empty() {
                        c.band = band_text;
                    }
                    let mine_text = if !my_ref.is_empty() {
                        my_ref
                    } else if my_sig {
                        my_info
                    } else {
                        &[]
                    };
                    let theirs_text = if !their_ref.is_empty() {
                        their_ref
                    } else if sig {
                        info
                    } else {
                        &[]
                    };
                    let mine = match RefList::parse(mine_text) {
                        Ok(m) => m,
                        Err(e) => return Some(Err(e.into())),
                    };
                    let their: TheirParks = match RefList::parse(theirs_text) {
                        Ok(t) => t,
                        Err(e) => return Some(Err(e.into())),
                    };
                    c.their = their;
                    return Some(Ok(Imported { c, mine }));
                }
            }
        }
    }
}

/// Read one record from `data` at `*pos` into `log` (its site set from the
/// record's parks): how the page loads the day's files at start. `None` at
/// the end; else what `Log::log` said (a record with no park of ours is
/// refused as `NoSite`). `*pos` moves past the record either way.
pub fn load_one<const N: usize, const S: usize>(
    log: &mut Log<N, S>,
    data: &[u8],
    pos: &mut usize,
) -> Option<Result<crate::log::Added, Reject>> {
    let rest = data.get(*pos..)?;
    let mut r = Reader::new(rest);
    let got = r.next_record();
    *pos = pos.saturating_add(r.pos());
    let rec = got?;
    Some(rec.and_then(|imp| {
        if imp.mine.is_empty() {
            return Err(Reject::NoSite);
        }
        log.set_site(&imp.mine)?;
        log.log(&imp.c)
    }))
}
