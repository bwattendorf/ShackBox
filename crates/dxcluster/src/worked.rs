//! "Needed" marks against the log's worked list.
//!
//! A spot is worth flagging when it is a DXCC entity (on a band and mode)
//! the operator has not worked. The firmware builds the worked list from
//! the logbook; this crate asks it through the [`WorkedList`] trait, so it
//! needs no logbook dependency. A ready-made [`WorkedSet`] holds the worked
//! `(entity, band, mode)` triples in a fixed array for callers that want
//! one.
//!
//! A spot whose call does not resolve to a DXCC entity is [`Needed::new`]
//! unknown: never flagged, so there is no false "needed".

use crate::line::Spot;
use crate::mode::ModeClass;
use crate::prefix;

/// How a spot stands against the worked list.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Needed {
    /// The call could not be resolved to a DXCC entity.
    Unknown,
    /// The entity is worked on this band and mode already.
    Worked,
    /// The entity is worked, but not on this band and mode.
    NewSlot,
    /// The entity has not been worked at all.
    NewEntity,
}

impl Needed {
    /// Is this a spot the operator still needs (a new entity or slot)?
    pub fn is_needed(self) -> bool {
        matches!(self, Needed::NewSlot | Needed::NewEntity)
    }
}

/// The log's worked list, as the firmware answers it.
pub trait WorkedList {
    /// Has the operator worked `dxcc` on `band` (a band index, 0xFF if the
    /// spot's frequency was out of band) with `mode`?
    fn worked(&self, dxcc: u16, band: u8, mode: ModeClass) -> bool;

    /// Has the operator worked `dxcc` on any band and mode?
    fn worked_entity(&self, dxcc: u16) -> bool;
}

/// Where a spot stands against `list`.
pub fn mark(spot: &Spot, list: &impl WorkedList) -> Needed {
    let loc = match prefix::lookup(spot.dx.as_bytes()) {
        Some(l) if l.dxcc != 0 => l,
        _ => return Needed::Unknown,
    };
    let band = spot.band.unwrap_or(0xFF);
    if list.worked(loc.dxcc, band, spot.mode) {
        Needed::Worked
    } else if list.worked_entity(loc.dxcc) {
        Needed::NewSlot
    } else {
        Needed::NewEntity
    }
}

/// Is `spot` one the operator still needs?
pub fn needed(spot: &Spot, list: &impl WorkedList) -> bool {
    mark(spot, list).is_needed()
}

/// A fixed-size worked list: up to `M` `(dxcc, band, mode)` triples. A
/// `band` of 0xFF matches any band; a `mode` of [`ModeClass::Unknown`]
/// matches any mode (for logging an entity as worked without pinning the
/// band or mode).
#[derive(Clone, Debug)]
pub struct WorkedSet<const M: usize> {
    items: [(u16, u8, u8); M],
    len: usize,
}

impl<const M: usize> WorkedSet<M> {
    /// An empty set.
    pub fn new() -> WorkedSet<M> {
        WorkedSet {
            items: [(0, 0, 0); M],
            len: 0,
        }
    }

    /// Number of triples held.
    pub fn len(&self) -> usize {
        self.len
    }

    /// Whether the set is empty.
    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// Forget everything.
    pub fn clear(&mut self) {
        self.len = 0;
    }

    /// Record `(dxcc, band, mode)` as worked. Returns `false` if the set is
    /// full (nothing added) or the triple is already present.
    pub fn insert(&mut self, dxcc: u16, band: u8, mode: ModeClass) -> bool {
        if dxcc == 0 {
            return false;
        }
        let triple = (dxcc, band, mode as u8);
        if self
            .items
            .get(..self.len)
            .is_some_and(|s| s.contains(&triple))
        {
            return false;
        }
        if let Some(slot) = self.items.get_mut(self.len) {
            *slot = triple;
            self.len += 1;
            true
        } else {
            false
        }
    }
}

impl<const M: usize> Default for WorkedSet<M> {
    fn default() -> WorkedSet<M> {
        WorkedSet::new()
    }
}

impl<const M: usize> WorkedList for WorkedSet<M> {
    fn worked(&self, dxcc: u16, band: u8, mode: ModeClass) -> bool {
        self.items.get(..self.len).is_some_and(|s| {
            s.iter().any(|&(d, b, m)| {
                d == dxcc
                    && (b == 0xFF || b == band)
                    && (m == ModeClass::Unknown as u8 || m == mode as u8)
            })
        })
    }

    fn worked_entity(&self, dxcc: u16) -> bool {
        self.items
            .get(..self.len)
            .is_some_and(|s| s.iter().any(|&(d, _, _)| d == dxcc))
    }
}
