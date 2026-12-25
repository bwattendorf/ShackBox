//! The search index (`LOG.IDX`): a 16-byte entry per journal record, a
//! cache the LOG app can rebuild from the journal whenever it is missing,
//! short, or its check fails. It lets the radio find a contact by call,
//! date, band or mode with a few sector reads instead of scanning 50,000
//! records.
//!
//! An entry holds the record's file offset, a hash of the call, the date,
//! the minute of the day, the band, the mode class and a few flags. It does
//! not try to resolve edits and deletes: the deleted flag marks a deletion
//! record, and the winner of an id is worked out by [`crate::merge`] when
//! the log is read.
//!
//! The file is a [`HEADER_LEN`]-byte header (`SBIX`, the entry count and a
//! CRC-32 of the entries) then the entries. [`check`] refuses a file whose
//! magic, length, count or CRC is wrong, so a stale or truncated index is
//! never trusted.

use crate::journal::crc32;
use crate::record::{ModeClass, Record, CONF_CARD, CONF_EQSL, CONF_LOTW};

/// Bytes in one index entry.
pub const ENTRY_LEN: usize = 16;
/// Bytes in the file header.
pub const HEADER_LEN: usize = 16;

const MAGIC: [u8; 4] = *b"SBIX";

// Flags in the packed byte (bits 2..6; bits 0..2 are the mode class).
const F_DELETED: u8 = 1 << 0;
const F_CARD: u8 = 1 << 1;
const F_LOTW: u8 = 1 << 2;
const F_EQSL: u8 = 1 << 3;

/// A FNV-1a 64-bit hash of a call (upper-cased), shared by the index and the
/// "worked before?" structures so both agree on what a call hashes to.
pub fn call_hash64(call: &[u8]) -> u64 {
    let mut h: u64 = 0xcbf2_9ce4_8422_2325;
    for &b in call {
        h ^= b.to_ascii_uppercase() as u64;
        h = h.wrapping_mul(0x0000_0100_0000_01b3);
    }
    h
}

/// The 32-bit call hash the index entry stores.
pub fn call_hash32(call: &[u8]) -> u32 {
    let h = call_hash64(call);
    (h ^ (h >> 32)) as u32
}

/// One index entry (16 bytes on the card).
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct IndexEntry {
    /// Byte offset of the record in the journal file.
    pub offset: u32,
    /// [`call_hash32`] of the record's call.
    pub call_hash: u32,
    /// UTC date `YYYYMMDD`.
    pub date: u32,
    /// Minute of the UTC day (0..1440), or 0xFFFF if the time is not a clock.
    pub minute: u16,
    /// Band index ([`crate::band::id`]; 0xFF for none).
    pub band: u8,
    /// Mode class.
    pub class: ModeClass,
    /// This record is a deletion marker.
    pub deleted: bool,
    pub conf_card: bool,
    pub conf_lotw: bool,
    pub conf_eqsl: bool,
}

fn class_code(c: ModeClass) -> u8 {
    match c {
        ModeClass::Cw => 0,
        ModeClass::Phone => 1,
        ModeClass::Image => 2,
        ModeClass::Data => 3,
    }
}

fn class_of(code: u8) -> ModeClass {
    match code & 0x3 {
        0 => ModeClass::Cw,
        1 => ModeClass::Phone,
        2 => ModeClass::Image,
        _ => ModeClass::Data,
    }
}

impl IndexEntry {
    /// The index entry for a record at `offset` in the journal.
    pub fn of(rec: &Record, offset: u32) -> IndexEntry {
        let minute = {
            let (h, m, s) = (rec.time / 10_000, rec.time / 100 % 100, rec.time % 100);
            if h < 24 && m < 60 && s < 60 {
                (h * 60 + m) as u16
            } else {
                0xFFFF
            }
        };
        IndexEntry {
            offset,
            call_hash: call_hash32(rec.call.as_bytes()),
            date: rec.date,
            minute,
            band: crate::band::id(rec.band.as_bytes()),
            class: rec.class(),
            deleted: rec.deleted,
            conf_card: rec.conf & CONF_CARD != 0,
            conf_lotw: rec.conf & CONF_LOTW != 0,
            conf_eqsl: rec.conf & CONF_EQSL != 0,
        }
    }

    pub fn to_bytes(self) -> [u8; ENTRY_LEN] {
        let mut flags = class_code(self.class);
        if self.deleted {
            flags |= F_DELETED << 2;
        }
        if self.conf_card {
            flags |= F_CARD << 2;
        }
        if self.conf_lotw {
            flags |= F_LOTW << 2;
        }
        if self.conf_eqsl {
            flags |= F_EQSL << 2;
        }
        let mut b = [0u8; ENTRY_LEN];
        b[0..4].copy_from_slice(&self.offset.to_le_bytes());
        b[4..8].copy_from_slice(&self.call_hash.to_le_bytes());
        b[8..12].copy_from_slice(&self.date.to_le_bytes());
        b[12..14].copy_from_slice(&self.minute.to_le_bytes());
        b[14] = self.band;
        b[15] = flags;
        b
    }

    pub fn from_bytes(b: &[u8; ENTRY_LEN]) -> IndexEntry {
        let u32_at = |i: usize| u32::from_le_bytes([b[i], b[i + 1], b[i + 2], b[i + 3]]);
        let flags = b[15];
        let fl = flags >> 2;
        IndexEntry {
            offset: u32_at(0),
            call_hash: u32_at(4),
            date: u32_at(8),
            minute: u16::from_le_bytes([b[12], b[13]]),
            band: b[14],
            class: class_of(flags),
            deleted: fl & F_DELETED != 0,
            conf_card: fl & F_CARD != 0,
            conf_lotw: fl & F_LOTW != 0,
            conf_eqsl: fl & F_EQSL != 0,
        }
    }
}

/// Builds an index file into a caller-lent buffer, one entry at a time, then
/// writes the header. The same bytes result whether the entries are pushed
/// as each record is logged or all at once from a rebuild.
pub struct Builder<'a> {
    buf: &'a mut [u8],
    count: u32,
    full: bool,
}

impl<'a> Builder<'a> {
    /// `buf` must hold the header and however many entries are expected.
    pub fn new(buf: &'a mut [u8]) -> Self {
        let full = buf.len() < HEADER_LEN;
        Builder {
            buf,
            count: 0,
            full,
        }
    }

    /// Add one entry. Returns false (and records "full") if there is no room.
    pub fn push(&mut self, e: IndexEntry) -> bool {
        let at = HEADER_LEN + (self.count as usize) * ENTRY_LEN;
        let Some(slot) = self.buf.get_mut(at..at + ENTRY_LEN) else {
            self.full = true;
            return false;
        };
        slot.copy_from_slice(&e.to_bytes());
        self.count += 1;
        true
    }

    /// Write the header and return the whole file length, or `None` if a
    /// push overflowed the buffer.
    pub fn finish(self) -> Option<usize> {
        if self.full {
            return None;
        }
        let entries_end = HEADER_LEN + (self.count as usize) * ENTRY_LEN;
        let crc = crc32(self.buf.get(HEADER_LEN..entries_end)?);
        let head = self.buf.get_mut(..HEADER_LEN)?;
        head[0..4].copy_from_slice(&MAGIC);
        head[4..8].copy_from_slice(&self.count.to_le_bytes());
        head[8..12].copy_from_slice(&crc.to_le_bytes());
        head[12..16].copy_from_slice(&0u32.to_le_bytes());
        Some(entries_end)
    }
}

/// Why an index file was refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Bad {
    /// Not an index file (wrong magic or shorter than a header).
    NotIndex,
    /// The byte length does not match the header's count.
    Short,
    /// The entry count is not what the log has now (the index is stale).
    Stale,
    /// The CRC of the entries does not match the header.
    Crc,
}

/// Check an index file against the number of records the log holds now.
/// `Ok(entries)` gives the entry bytes (a multiple of [`ENTRY_LEN`]); the
/// caller reads them with [`IndexEntry::from_bytes`]. A stale (wrong count),
/// short or corrupt index is refused so it is never trusted.
pub fn check(file: &[u8], records_now: u32) -> Result<&[u8], Bad> {
    let head = file.get(..HEADER_LEN).ok_or(Bad::NotIndex)?;
    if head.get(0..4) != Some(&MAGIC) {
        return Err(Bad::NotIndex);
    }
    let count = u32::from_le_bytes([head[4], head[5], head[6], head[7]]);
    let crc = u32::from_le_bytes([head[8], head[9], head[10], head[11]]);
    let want_len = HEADER_LEN + (count as usize) * ENTRY_LEN;
    let entries = file.get(HEADER_LEN..want_len).ok_or(Bad::Short)?;
    if file.len() != want_len {
        return Err(Bad::Short);
    }
    if count != records_now {
        return Err(Bad::Stale);
    }
    if crc32(entries) != crc {
        return Err(Bad::Crc);
    }
    Ok(entries)
}

/// Read entry `i` from checked entry bytes.
pub fn entry(entries: &[u8], i: usize) -> Option<IndexEntry> {
    let at = i * ENTRY_LEN;
    let b: &[u8; ENTRY_LEN] = entries.get(at..at + ENTRY_LEN)?.try_into().ok()?;
    Some(IndexEntry::from_bytes(b))
}
