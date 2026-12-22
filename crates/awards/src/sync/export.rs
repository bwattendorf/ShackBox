//! ADIF export of the contacts logged since a sync marker.
//!
//! Every contact has a number (`AwardQso::id`, ADIF `APP_SHACKBOX_ID`),
//! given in increasing order as it is logged. The marker is the highest
//! number the other side has confirmed it stored. An export writes the
//! contacts above the marker in number order, whole records only, until
//! the buffer is full, and says the number of the last one written: send
//! that, wait for the other side's acknowledgement, move the marker, and
//! call again for the rest. A link that drops loses nothing: the next
//! export starts again from the marker. Contacts with no number (0) are
//! never exported; two contacts with the same number are an error.

use crate::adif::{self, Out, Reader};
use crate::AwardQso;

/// What one export call wrote.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Exported {
    /// Bytes written to the buffer.
    pub bytes: usize,
    /// Records written.
    pub records: u32,
    /// Number of the last record written (the marker after the other side
    /// acknowledges); the marker passed in when none was written.
    pub through: u32,
    /// Records above `through` still to send (another call needed).
    pub remaining: u32,
    /// Contacts skipped because they have no number.
    pub unnumbered: u32,
    /// TQSL export only: contacts above the marker left out because TQSL
    /// could not sign them ([`adif::tqsl_ready`]); `first_skipped` is the
    /// lowest such number (fix it and export again from below it).
    pub skipped: u32,
    pub first_skipped: u32,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ExportError {
    /// Two contacts carry this number.
    DuplicateId(u32),
    /// The buffer cannot hold even the next record (or the header).
    BufferTooSmall,
    /// ADIF text: a number lower than one before it (the file is not in
    /// logging order).
    OutOfOrder(u32),
}

/// Export from contacts in memory, in any order. With `header`, an ADIF
/// header comes first (for a new file; not for appending).
pub fn export(
    log: &[AwardQso],
    since: u32,
    my_call: &[u8],
    header: bool,
    out: &mut [u8],
) -> Result<Exported, ExportError> {
    export_with(log, since, my_call, header, out, false)
}

/// The same for ARRL's TQSL: only the fields LoTW uses
/// ([`adif::write_tqsl_record`]), and contacts TQSL could not sign are
/// left out and counted (`skipped`). The file goes to the operator's own
/// TQSL on the PC, which signs it with the operator's certificate and
/// uploads it; ShackBox never signs.
pub fn export_tqsl(
    log: &[AwardQso],
    since: u32,
    my_call: &[u8],
    header: bool,
    out: &mut [u8],
) -> Result<Exported, ExportError> {
    export_with(log, since, my_call, header, out, true)
}

fn export_with(
    log: &[AwardQso],
    since: u32,
    my_call: &[u8],
    header: bool,
    out: &mut [u8],
    tqsl: bool,
) -> Result<Exported, ExportError> {
    // Duplicate numbers above the marker would make "each once" ambiguous.
    for (i, a) in log.iter().enumerate() {
        if a.id > since
            && log
                .get(i + 1..)
                .is_some_and(|r| r.iter().any(|b| b.id == a.id))
        {
            return Err(ExportError::DuplicateId(a.id));
        }
    }
    let mut o = Out::new(out);
    if header {
        write_header(&mut o);
        if o.is_full() {
            return Err(ExportError::BufferTooSmall);
        }
    }
    let mut r = Exported {
        through: since,
        unnumbered: log.iter().filter(|q| q.id == 0).count() as u32,
        ..Exported::default()
    };
    let mut cursor = since;
    // The next contact by number above the cursor, each time.
    while let Some(next) = log.iter().filter(|q| q.id > cursor).min_by_key(|q| q.id) {
        if tqsl && adif::tqsl_ready(next).is_err() {
            if r.skipped == 0 {
                r.first_skipped = next.id;
            }
            r.skipped += 1;
            r.through = next.id;
            cursor = next.id;
            continue;
        }
        let before = o.len();
        let mut tmp = [0u8; 1024];
        let n = if tqsl {
            adif::write_tqsl_record(next, my_call, &mut tmp)
        } else {
            adif::write_record(next, my_call, &mut tmp)
        }
        .ok_or(ExportError::BufferTooSmall)?;
        o.bytes(tmp.get(..n).unwrap_or(&[]));
        if o.is_full() {
            if r.records == 0 {
                return Err(ExportError::BufferTooSmall);
            }
            r.bytes = before;
            break;
        }
        r.records += 1;
        r.through = next.id;
        r.bytes = o.len();
        cursor = next.id;
    }
    r.remaining = log.iter().filter(|q| q.id > r.through).count() as u32;
    Ok(r)
}

fn write_header(o: &mut Out<'_>) {
    let mut h = [0u8; 96];
    if let Some(n) = adif::write_header(&mut h) {
        o.bytes(h.get(..n).unwrap_or(&[]));
    }
}

/// Export from the log file's ADIF text, which is in logging order (each
/// number higher than the one before). Records are copied as written in
/// the file, from the first above `since`.
pub fn export_adif(text: &[u8], since: u32, out: &mut [u8]) -> Result<Exported, ExportError> {
    let mut rd = Reader::new(text);
    let mut r = Exported {
        through: since,
        ..Exported::default()
    };
    let mut prev = 0u32;
    let mut start = 0usize;
    let mut len = 0usize;
    let mut full = false;
    while let Some(q) = rd.next_record() {
        let end = rd.pos();
        let rec = text.get(start..end).unwrap_or(&[]);
        start = end;
        if q.id == 0 {
            r.unnumbered += 1;
            continue;
        }
        if q.id <= prev {
            return Err(if q.id == prev {
                ExportError::DuplicateId(q.id)
            } else {
                ExportError::OutOfOrder(q.id)
            });
        }
        prev = q.id;
        if q.id <= since {
            continue;
        }
        if full {
            r.remaining += 1;
            continue;
        }
        // Trim what came before the record's first tag (a header, blank
        // lines) and end it with a newline.
        let rec = rec
            .iter()
            .position(|&b| b == b'<')
            .and_then(|i| rec.get(i..))
            .unwrap_or(rec);
        let need = rec.len() + 1;
        match out.get_mut(len..len + need) {
            Some(dst) => {
                if let Some((last, body)) = dst.split_last_mut() {
                    body.copy_from_slice(rec);
                    *last = b'\n';
                }
                len += need;
                r.records += 1;
                r.through = q.id;
            }
            None => {
                if r.records == 0 {
                    return Err(ExportError::BufferTooSmall);
                }
                full = true;
                r.remaining += 1;
            }
        }
    }
    r.bytes = len;
    Ok(r)
}

/// [`export_tqsl`] from the log file's ADIF text (in logging order): the
/// records numbered above `since`, rewritten with only the fields LoTW
/// uses, whole records, as many as fit; records TQSL could not sign are
/// left out and counted.
pub fn export_tqsl_adif(
    text: &[u8],
    since: u32,
    my_call: &[u8],
    header: bool,
    out: &mut [u8],
) -> Result<Exported, ExportError> {
    let mut rd = Reader::new(text);
    let mut o = Out::new(out);
    if header {
        write_header(&mut o);
        if o.is_full() {
            return Err(ExportError::BufferTooSmall);
        }
    }
    let mut r = Exported {
        through: since,
        ..Exported::default()
    };
    let mut prev = 0u32;
    let mut full = false;
    while let Some(q) = rd.next_record() {
        if q.id == 0 {
            r.unnumbered += 1;
            continue;
        }
        if q.id <= prev {
            return Err(if q.id == prev {
                ExportError::DuplicateId(q.id)
            } else {
                ExportError::OutOfOrder(q.id)
            });
        }
        prev = q.id;
        if q.id <= since {
            continue;
        }
        if full {
            r.remaining += 1;
            continue;
        }
        if adif::tqsl_ready(&q).is_err() {
            if r.skipped == 0 {
                r.first_skipped = q.id;
            }
            r.skipped += 1;
            r.through = q.id;
            continue;
        }
        let before = o.len();
        let mut tmp = [0u8; 512];
        let n =
            adif::write_tqsl_record(&q, my_call, &mut tmp).ok_or(ExportError::BufferTooSmall)?;
        o.bytes(tmp.get(..n).unwrap_or(&[]));
        if o.is_full() {
            if r.records == 0 {
                return Err(ExportError::BufferTooSmall);
            }
            r.bytes = before;
            full = true;
            r.remaining += 1;
            continue;
        }
        r.records += 1;
        r.through = q.id;
        r.bytes = o.len();
    }
    // As `export`: with no record written, nothing (not even a header)
    // is counted as written.
    Ok(r)
}
