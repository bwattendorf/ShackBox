//! A fixed-size store of recent spots with dedup and age-out.
//!
//! The caller supplies a monotonic time in seconds on every [`add`]; the
//! store never reads a clock itself. A spot is a duplicate of one already
//! held when it has the same spotter and DX call and a frequency within a
//! tolerance, and the earlier one was last seen within the dedup window:
//! then that entry is refreshed (its last-seen time and count move) and no
//! new entry is made. Entries older than the maximum age are dropped; when
//! the store is full, the oldest entry is replaced.
//!
//! [`add`]: SpotStore::add

use crate::line::Spot;

/// One held spot with its timing.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Entry {
    /// The spot.
    pub spot: Spot,
    /// When it was first seen (seconds, caller's clock).
    pub first: i64,
    /// When it was last seen.
    pub last: i64,
    /// How many times it has been reported (1 on first add).
    pub count: u16,
}

/// What [`SpotStore::add`] did.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum AddResult {
    /// A new entry was stored at this index.
    Added(usize),
    /// An existing entry at this index was refreshed (a duplicate).
    Refreshed(usize),
    /// A new entry replaced the oldest one at this index (store was full).
    Replaced(usize),
}

/// A store of up to `N` recent spots.
#[derive(Clone, Debug)]
pub struct SpotStore<const N: usize> {
    entries: [Option<Entry>; N],
    /// Dedup window in seconds (a report within this of the last refreshes).
    dedup_window: i64,
    /// Drop entries last seen more than this many seconds ago (0 = never).
    max_age: i64,
    /// Frequency tolerance in Hz for calling two spots the same.
    freq_tol: u32,
}

impl<const N: usize> SpotStore<N> {
    /// A store with a dedup window and a maximum age, both in seconds
    /// (`max_age` 0 = no age-out), and an exact-frequency dedup.
    pub fn new(dedup_window_s: i64, max_age_s: i64) -> SpotStore<N> {
        SpotStore {
            entries: [None; N],
            dedup_window: dedup_window_s.max(0),
            max_age: max_age_s.max(0),
            freq_tol: 0,
        }
    }

    /// Set how far apart two frequencies may be (Hz) and still count as the
    /// same spot for dedup.
    pub fn set_freq_tol(&mut self, hz: u32) {
        self.freq_tol = hz;
    }

    /// Set the dedup window in seconds (negatives clamped to 0).
    pub fn set_dedup_window(&mut self, s: i64) {
        self.dedup_window = s.max(0);
    }

    /// Set the maximum age in seconds (0 = never age out; negatives clamped).
    pub fn set_max_age(&mut self, s: i64) {
        self.max_age = s.max(0);
    }

    /// Empty the store.
    pub fn clear(&mut self) {
        self.entries = [None; N];
    }

    /// Number of entries held.
    pub fn len(&self) -> usize {
        self.entries.iter().filter(|e| e.is_some()).count()
    }

    /// Whether the store is empty.
    pub fn is_empty(&self) -> bool {
        self.entries.iter().all(|e| e.is_none())
    }

    /// The entries held, in no particular order.
    pub fn iter(&self) -> impl Iterator<Item = &Entry> {
        self.entries.iter().filter_map(|e| e.as_ref())
    }

    /// The `i`-th held entry (0-based over occupied slots), newest first.
    pub fn get_newest(&self, i: usize) -> Option<&Entry> {
        // Collect indices sorted by last seen, descending; small N.
        let mut order = [usize::MAX; N];
        let mut k = 0;
        for (idx, e) in self.entries.iter().enumerate() {
            if e.is_some() {
                if let Some(slot) = order.get_mut(k) {
                    *slot = idx;
                }
                k += 1;
            }
        }
        let order = order.get(..k)?;
        // insertion sort by last, descending (k is small)
        let mut sorted = [usize::MAX; N];
        let sorted_slice = sorted.get_mut(..k)?;
        sorted_slice.copy_from_slice(order);
        for a in 1..k {
            let mut b = a;
            while b > 0 {
                let (lo, hi) = (
                    *sorted_slice.get(b - 1)?,
                    *sorted_slice.get(b)?,
                );
                let la = self.entries.get(lo)?.as_ref()?.last;
                let lb = self.entries.get(hi)?.as_ref()?.last;
                if lb > la {
                    sorted_slice.swap(b - 1, b);
                    b -= 1;
                } else {
                    break;
                }
            }
        }
        let idx = *sorted_slice.get(i)?;
        self.entries.get(idx)?.as_ref()
    }

    /// Drop entries last seen more than `max_age` seconds before `now`.
    pub fn prune(&mut self, now: i64) {
        if self.max_age == 0 {
            return;
        }
        for e in self.entries.iter_mut() {
            if let Some(ent) = e {
                if now.saturating_sub(ent.last) > self.max_age {
                    *e = None;
                }
            }
        }
    }

    /// Add a spot seen at time `now` (seconds). Ages out old entries first.
    pub fn add(&mut self, spot: Spot, now: i64) -> AddResult {
        self.prune(now);
        let (tol, win) = (self.freq_tol, self.dedup_window);

        // Refresh a duplicate within the window.
        for (i, e) in self.entries.iter_mut().enumerate() {
            if let Some(ent) = e {
                if same(&ent.spot, &spot, tol) && now.saturating_sub(ent.last) <= win {
                    ent.last = now;
                    ent.count = ent.count.saturating_add(1);
                    ent.spot.comment = spot.comment;
                    ent.spot.mode = spot.mode;
                    if spot.utc_min >= 0 {
                        ent.spot.utc_min = spot.utc_min;
                    }
                    return AddResult::Refreshed(i);
                }
            }
        }

        let entry = Entry {
            spot,
            first: now,
            last: now,
            count: 1,
        };

        // A free slot?
        for (i, e) in self.entries.iter_mut().enumerate() {
            if e.is_none() {
                *e = Some(entry);
                return AddResult::Added(i);
            }
        }

        // Full: replace the oldest.
        let mut oldest = 0usize;
        let mut oldest_last = i64::MAX;
        for (i, e) in self.entries.iter().enumerate() {
            if let Some(ent) = e {
                if ent.last < oldest_last {
                    oldest_last = ent.last;
                    oldest = i;
                }
            }
        }
        if let Some(slot) = self.entries.get_mut(oldest) {
            *slot = Some(entry);
        }
        AddResult::Replaced(oldest)
    }
}

/// Two spots are the same for dedup: same spotter and DX call, and
/// frequencies within `tol` Hz.
fn same(a: &Spot, b: &Spot, tol: u32) -> bool {
    a.spotter.as_bytes() == b.spotter.as_bytes()
        && a.dx.as_bytes() == b.dx.as_bytes()
        && a.freq_hz.abs_diff(b.freq_hz) <= tol
}
