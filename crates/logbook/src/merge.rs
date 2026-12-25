//! Importing another log, merging confirmations, and tidying the journal.
//!
//! - **Import matching** ([`Record::same_import`](crate::record::Record::same_import)):
//!   a record read from an imported file counts as the same contact as one
//!   already logged when the call, band and mode class agree and the times
//!   are within 30 minutes. A match adds only the import's confirmations
//!   ([`merge_confirmations`]); it never makes a second record.
//! - **Who to trust** ([`Trust`], [`file_is_lotw`]): a LoTW confirmation is
//!   taken only from a file whose ADIF header says `PROGRAMID` `LoTW`; card
//!   and eQSL confirmations are taken from any file (the operator can turn
//!   eQSL off). So a hand-made or third-party file can never set a LoTW
//!   mark. This follows `docs/LOGSYNC.md` section 3.
//! - **Tidy** ([`Resolver`], [`keep`]): the journal keeps every revision of
//!   a contact; tidying rewrites it with only the winning revision of each
//!   id (the highest; a deleted winner drops the contact). The resolver is
//!   filled in one pass (from the records or the index), then a second pass
//!   writes the records [`keep`] accepts.

use crate::record::{Record, CONF_CARD, CONF_EQSL, CONF_LOTW};

// ------------------------------------------------------------- confirmations

/// Which confirmation kinds to accept from a file being imported.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Trust {
    pub card: bool,
    pub lotw: bool,
    pub eqsl: bool,
}

impl Trust {
    /// The default for a file: card and eQSL from anywhere, LoTW only from a
    /// LoTW file (`is_lotw` from [`file_is_lotw`]).
    pub fn default_for(is_lotw: bool) -> Trust {
        Trust {
            card: true,
            lotw: is_lotw,
            eqsl: true,
        }
    }

    fn mask(self) -> u8 {
        let mut m = 0;
        if self.card {
            m |= CONF_CARD;
        }
        if self.lotw {
            m |= CONF_LOTW;
        }
        if self.eqsl {
            m |= CONF_EQSL;
        }
        m
    }
}

/// Add the trusted confirmation bits of `incoming` to `existing`. Bits are
/// only ever added (a confirmation never un-confirms). Returns true if any
/// bit was newly set.
pub fn merge_confirmations(existing: &mut Record, incoming: &Record, trust: Trust) -> bool {
    let add = incoming.conf & trust.mask() & !existing.conf;
    existing.conf |= add;
    add != 0
}

/// Does an ADIF file's header name LoTW as its `PROGRAMID`? Only then may a
/// LoTW confirmation be trusted from it. `data` is the file's start (the
/// header, up to `<EOH>`; passing the whole file is fine).
pub fn file_is_lotw(data: &[u8]) -> bool {
    programid(data)
        .map(|p| p.eq_ignore_ascii_case(b"lotw"))
        .unwrap_or(false)
}

/// The `PROGRAMID` value in the ADIF header (the fields before `<EOH>`), or
/// `None`.
fn programid(data: &[u8]) -> Option<&[u8]> {
    let mut pos = 0;
    loop {
        let rest = data.get(pos..)?;
        let lt = rest.iter().position(|&b| b == b'<')?;
        let tag_start = pos + lt + 1;
        let tag_rest = data.get(tag_start..)?;
        let gt = tag_rest.iter().position(|&b| b == b'>')?;
        let tag = &tag_rest[..gt];
        pos = tag_start + gt + 1;
        if tag.eq_ignore_ascii_case(b"EOH") || tag.eq_ignore_ascii_case(b"EOR") {
            return None; // past the header
        }
        let mut parts = tag.split(|&b| b == b':');
        let name = parts.next().unwrap_or(&[]);
        let Some(len) = parts.next().and_then(parse_len) else {
            continue; // not a value field (e.g. a bare tag)
        };
        let end = pos.checked_add(len)?;
        let value = data.get(pos..end)?;
        pos = end;
        if name.eq_ignore_ascii_case(b"PROGRAMID") {
            return Some(value);
        }
    }
}

fn parse_len(s: &[u8]) -> Option<usize> {
    if s.is_empty() || s.len() > 7 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    let mut n = 0usize;
    for &b in s {
        n = n.checked_mul(10)?.checked_add((b - b'0') as usize)?;
    }
    Some(n)
}

// -------------------------------------------------------------- tidy / winner

/// One slot of the resolver's table (open addressing on the id).
#[derive(Clone, Copy)]
pub struct Slot {
    id: u32, // 0 = empty
    rev: u16,
    deleted: bool,
}

impl Slot {
    pub const EMPTY: Slot = Slot {
        id: 0,
        rev: 0,
        deleted: false,
    };
}

impl Default for Slot {
    fn default() -> Self {
        Slot::EMPTY
    }
}

/// Works out, over a caller-lent table, which revision of each id wins and
/// whether the id ends up deleted. Fill it with one pass over the journal
/// (or the index), in any order; then ask [`Resolver::winner_rev`],
/// [`Resolver::is_gone`] and [`keep`].
pub struct Resolver<'a> {
    slots: &'a mut [Slot],
    used: usize,
}

impl<'a> Resolver<'a> {
    /// `slots` must be larger than the number of distinct ids (keep the load
    /// under about 80 % so lookups stay quick) and start all [`Slot::EMPTY`].
    pub fn new(slots: &'a mut [Slot]) -> Self {
        for s in slots.iter_mut() {
            *s = Slot::EMPTY;
        }
        Resolver { slots, used: 0 }
    }

    fn index(&self, id: u32) -> Option<usize> {
        let n = self.slots.len();
        if n == 0 {
            return None;
        }
        let mut i = (id as usize) % n;
        for _ in 0..n {
            match self.slots.get(i) {
                Some(s) if s.id == 0 || s.id == id => return Some(i),
                _ => i = (i + 1) % n,
            }
        }
        None
    }

    /// Note one record (its id, revision and whether it is a deletion). An
    /// id of 0 (unnumbered) is ignored here; such records are always kept.
    /// Returns false only if the table is full.
    pub fn observe(&mut self, id: u32, rev: u16, deleted: bool) -> bool {
        if id == 0 {
            return true;
        }
        let Some(i) = self.index(id) else {
            return false;
        };
        let Some(slot) = self.slots.get_mut(i) else {
            return false;
        };
        if slot.id == 0 {
            *slot = Slot { id, rev, deleted };
            self.used += 1;
        } else if rev > slot.rev {
            slot.rev = rev;
            slot.deleted = deleted;
        } else if rev == slot.rev && deleted {
            slot.deleted = true; // a deletion at the top revision wins
        }
        true
    }

    /// The winning revision of `id`, or `None` if the id was never observed.
    pub fn winner_rev(&self, id: u32) -> Option<u16> {
        let i = self.index(id)?;
        let s = self.slots.get(i)?;
        (s.id == id).then_some(s.rev)
    }

    /// Is `id`'s winning revision a deletion (so the contact is gone)?
    pub fn is_gone(&self, id: u32) -> bool {
        self.index(id)
            .and_then(|i| self.slots.get(i))
            .map(|s| s.id == id && s.deleted)
            .unwrap_or(false)
    }

    /// Distinct ids observed.
    pub fn len(&self) -> usize {
        self.used
    }

    pub fn is_empty(&self) -> bool {
        self.used == 0
    }
}

/// Should this record go into the tidied journal? An unnumbered record is
/// always kept; a numbered one only when it is the winning revision of its
/// id and that id is not deleted.
pub fn keep(resolver: &Resolver, rec: &Record) -> bool {
    if rec.id == 0 {
        return true;
    }
    if resolver.is_gone(rec.id) {
        return false;
    }
    resolver.winner_rev(rec.id) == Some(rec.rev) && !rec.deleted
}
