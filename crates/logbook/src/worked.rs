//! "Worked this call before?" — answered two ways, both over memory the
//! caller lends (no heap):
//!
//! - [`CallFilter`], a Bloom filter of the calls worked. It gives an instant
//!   "never" with no card read, and never a false "no" (a call that was
//!   added always reads back as "maybe"). About 32 kB holds 25,000 calls
//!   with under a 1 % false "maybe"; a "maybe" is then settled by the table.
//! - [`CallTable`], the exact table: one [`Entry`] per call worked, sorted
//!   by call hash, with a band-by-mode-class bitmap of where it was worked.
//!   It is searched through a "read this sector" callback, so 50,000 calls
//!   on the card are searched with a handful of sector reads, never held in
//!   RAM.
//!
//! Both key on [`crate::index::call_hash64`], so a hash clash (very rare at
//! 32 bits) can give a false "worked"; neither ever gives a false "not
//! worked".

use crate::index::{call_hash32, call_hash64};
use crate::record::ModeClass;

// --------------------------------------------------------------- the filter

/// Hash functions set per call. Chosen for the 32 kB / 25,000 call target
/// (m/n about 10.5, so k about 7 is near the false-positive minimum).
const K: u32 = 7;

/// A Bloom filter over calls, in a bit array the caller lends.
pub struct CallFilter<'a> {
    bits: &'a mut [u8],
}

impl<'a> CallFilter<'a> {
    /// `bits` is the (zeroed) bit array; its length in bytes times eight is
    /// the filter's size. 4 kB fits a few thousand calls, 32 kB about 25,000.
    pub fn new(bits: &'a mut [u8]) -> Self {
        CallFilter { bits }
    }

    /// Forget every call.
    pub fn clear(&mut self) {
        self.bits.fill(0);
    }

    /// Record that `call` was worked.
    pub fn add(&mut self, call: &[u8]) {
        for bit in self.positions(call) {
            if let Some(byte) = self.bits.get_mut(bit / 8) {
                *byte |= 1 << (bit % 8);
            }
        }
    }

    /// `false` means the call was definitely never added; `true` means it
    /// may have been (settle a `true` with [`CallTable`]).
    pub fn maybe(&self, call: &[u8]) -> bool {
        maybe(self.bits, call)
    }

    fn positions(&self, call: &[u8]) -> [usize; K as usize] {
        positions(self.bits.len(), call)
    }
}

/// The `K` bit positions a call sets in a filter of `bytes` bytes.
fn positions(bytes: usize, call: &[u8]) -> [usize; K as usize] {
    let m = (bytes as u64) * 8;
    let mut out = [0usize; K as usize];
    if m == 0 {
        return out;
    }
    let h = call_hash64(call);
    let h1 = h & 0xFFFF_FFFF;
    let h2 = (h >> 32) | 1; // odd, so it steps through the array
    for (i, slot) in out.iter_mut().enumerate() {
        let x = h1.wrapping_add((i as u64).wrapping_mul(h2));
        *slot = (x % m) as usize;
    }
    out
}

/// Read-only "maybe" over a filter's bit array, for callers that hold the
/// bits by shared reference (the C interface). Same answer as
/// [`CallFilter::maybe`].
pub fn maybe(bits: &[u8], call: &[u8]) -> bool {
    positions(bits.len(), call).into_iter().all(|bit| {
        bits.get(bit / 8)
            .map(|b| b & (1 << (bit % 8)) != 0)
            .unwrap_or(false)
    })
}

// --------------------------------------------------------------- the table

/// Bytes a card sector holds (the read-callback's unit).
pub const SECTOR: usize = 512;
/// Bytes one table entry takes: the call hash and the 96-bit bitmap.
pub const ENTRY: usize = 16;
/// Entries per sector.
pub const PER_SECTOR: usize = SECTOR / ENTRY;

/// The band-by-mode-class bitmap for one call: one bit per (band, class).
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Worked {
    bits: [u8; 12], // band (0..COUNT) * 4 + class (0..4) = up to 96 bits
}

fn class_code(c: ModeClass) -> usize {
    match c {
        ModeClass::Cw => 0,
        ModeClass::Phone => 1,
        ModeClass::Image => 2,
        ModeClass::Data => 3,
    }
}

impl Worked {
    pub fn new() -> Self {
        Worked::default()
    }

    fn bit(band: u8, class: ModeClass) -> Option<usize> {
        if band >= crate::band::COUNT {
            return None;
        }
        Some((band as usize) * 4 + class_code(class))
    }

    /// Mark this call worked on a band (a [`crate::band::id`]) and class.
    pub fn set(&mut self, band: u8, class: ModeClass) {
        if let Some(i) = Self::bit(band, class) {
            if let Some(byte) = self.bits.get_mut(i / 8) {
                *byte |= 1 << (i % 8);
            }
        }
    }

    /// Was it worked on this band and class?
    pub fn has(&self, band: u8, class: ModeClass) -> bool {
        Self::bit(band, class)
            .and_then(|i| self.bits.get(i / 8).map(|b| b & (1 << (i % 8)) != 0))
            .unwrap_or(false)
    }

    /// Worked on any band or class.
    pub fn any(&self) -> bool {
        self.bits.iter().any(|&b| b != 0)
    }

    pub fn to_bytes(self) -> [u8; 12] {
        self.bits
    }

    pub fn from_bytes(b: [u8; 12]) -> Self {
        Worked { bits: b }
    }
}

/// One row of the call table.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Entry {
    pub hash: u32,
    pub worked: Worked,
}

impl Entry {
    pub fn of(call: &[u8], worked: Worked) -> Entry {
        Entry {
            hash: call_hash32(call),
            worked,
        }
    }

    pub fn to_bytes(self) -> [u8; ENTRY] {
        let mut b = [0u8; ENTRY];
        b[0..4].copy_from_slice(&self.hash.to_le_bytes());
        b[4..16].copy_from_slice(&self.worked.to_bytes());
        b
    }

    pub fn from_bytes(b: &[u8; ENTRY]) -> Entry {
        let hash = u32::from_le_bytes([b[0], b[1], b[2], b[3]]);
        let mut w = [0u8; 12];
        w.copy_from_slice(&b[4..16]);
        Entry {
            hash,
            worked: Worked::from_bytes(w),
        }
    }
}

/// The sorted call table on the card. It holds only the entry count; the
/// bytes stay on the card and are read a sector at a time when searched.
pub struct CallTable {
    count: usize,
}

impl CallTable {
    /// `count` entries, sorted by [`Entry::hash`] ascending.
    pub fn new(count: usize) -> Self {
        CallTable { count }
    }

    pub fn len(&self) -> usize {
        self.count
    }

    pub fn is_empty(&self) -> bool {
        self.count == 0
    }

    /// Find `call`'s row by binary search, reading one sector at a time into
    /// `sector` through `read(sector_index, out)` (which fills `out` and
    /// returns false on a card error). `None` if the call is not in the
    /// table (or a read failed). A hash clash could match another call.
    pub fn find(
        &self,
        call: &[u8],
        sector: &mut [u8; SECTOR],
        mut read: impl FnMut(usize, &mut [u8; SECTOR]) -> bool,
    ) -> Option<Worked> {
        let target = call_hash32(call);
        let (mut lo, mut hi) = (0usize, self.count);
        let mut have: Option<usize> = None;
        while lo < hi {
            let mid = lo + (hi - lo) / 2;
            let s = mid / PER_SECTOR;
            if have != Some(s) {
                if !read(s, sector) {
                    return None;
                }
                have = Some(s);
            }
            let off = (mid % PER_SECTOR) * ENTRY;
            let b: &[u8; ENTRY] = sector.get(off..off + ENTRY)?.try_into().ok()?;
            let e = Entry::from_bytes(b);
            match e.hash.cmp(&target) {
                core::cmp::Ordering::Equal => return Some(e.worked),
                core::cmp::Ordering::Less => lo = mid + 1,
                core::cmp::Ordering::Greater => hi = mid,
            }
        }
        None
    }
}
