//! Alerts and a ranked worklist built from the CW skimmer's spots.
//!
//! The skimmer ([`crate::Skimmer`]) turns received CW into spots: a
//! callsign, an audio offset, a signal-to-noise estimate, a speed and a
//! time. This module turns a stream of such spots into two things an
//! operator wants, and **only ever suggests**: it never tunes the radio
//! and never keys it.
//!
//! 1. **DX alerts.** A spot raises an alert when its call is on a
//!    wanted-call watch list, or when the call belongs to a DXCC entity
//!    that is not yet worked (a "new one"). The DXCC entity comes from
//!    [`awards`]: either the caller resolves the call and passes the entity
//!    code to [`Alert::feed`], or it passes a loaded prefix table to
//!    [`Alert::feed_lookup`] and this module resolves it. The set of
//!    entities already worked is seeded by the caller
//!    ([`Alert::mark_worked`]); an entity not in that set is "new".
//! 2. **A ranked worklist.** Every spot also updates a list of the
//!    strongest and freshest signals. Each entry scores higher the louder
//!    and the more recent it is; [`Alert::next`] returns the best entry not
//!    visited yet and marks it visited, so repeated calls walk down the
//!    list. Hearing a station again makes it un-visited (fresh) so it comes
//!    back to the top.
//!
//! **Rate limiting.** The same call does not raise a watch alert again, and
//! the same entity does not raise a new-one alert again, within a settable
//! window ([`Alert::set_window_ms`]; a window of 0 turns rate limiting
//! off). Ranking is never rate limited.
//!
//! `no_std`, no allocation, fixed sizes, receive only.

use crate::call::CALL_MAX;
use awards::table::PrefixTable;

/// Most wanted calls on the watch list.
pub const WATCH_MAX: usize = 32;
/// Signals kept in the ranked worklist.
pub const RANK_MAX: usize = 16;
/// Recent alerts remembered, for the rate-limit window.
pub const RECENT_MAX: usize = 48;
/// DXCC entity codes tracked (ADIF allows up to 9999).
pub const DXCC_MAX: u16 = 9999;
/// Default rate-limit window: ten minutes.
pub const DEFAULT_WINDOW_MS: u32 = 600_000;

/// Rank loses this much score per second of age (dB-equivalent).
const AGE_DB_PER_S: f32 = 0.5;

const DXCC_WORDS: usize = (DXCC_MAX as usize + 1).div_ceil(32);

/// Why a spot raised an alert.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(u8)]
pub enum AlertKind {
    /// The call is on the wanted-call watch list.
    Watch = 1,
    /// The call's DXCC entity is not yet worked (a "new one").
    NewEntity = 2,
}

/// A decoded signal handed in (what a [`crate::Spot`] carries).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Signal<'a> {
    /// The callsign (any case; the base call, no `/P`).
    pub call: &'a [u8],
    /// Audio offset in the passband, Hz.
    pub offset_hz: f32,
    /// Signal to noise, dB (estimate).
    pub snr_db: f32,
    /// The sender's speed, WPM.
    pub wpm: f32,
    /// When it was heard, ms since the skimmer started.
    pub t_ms: u32,
}

impl<'a> Signal<'a> {
    /// A signal built from a skimmer [`crate::Spot`].
    pub fn from_spot(s: &'a crate::Spot) -> Signal<'a> {
        Signal {
            call: s.call_bytes(),
            offset_hz: s.offset_hz,
            snr_db: s.snr_db,
            wpm: s.wpm,
            t_ms: s.t_ms,
        }
    }
}

/// An alert returned by [`Alert::feed`].
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct AlertInfo {
    call: [u8; CALL_MAX],
    call_len: u8,
    /// Why it alerted.
    pub kind: AlertKind,
    /// The DXCC entity code (0 if not known; always set for `NewEntity`).
    pub dxcc: u16,
    /// Audio offset, Hz.
    pub offset_hz: f32,
    /// Signal to noise, dB.
    pub snr_db: f32,
    /// Speed, WPM.
    pub wpm: f32,
    /// When it was heard, ms.
    pub t_ms: u32,
}

impl AlertInfo {
    /// The callsign.
    pub fn call(&self) -> &str {
        core::str::from_utf8(self.call_bytes()).unwrap_or("")
    }

    /// The callsign bytes.
    pub fn call_bytes(&self) -> &[u8] {
        self.call
            .get(..(self.call_len as usize).min(CALL_MAX))
            .unwrap_or(&[])
    }
}

/// An entry of the ranked worklist, as [`Alert::rank_entry`] and
/// [`Alert::next`] return it.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Ranked {
    call: [u8; CALL_MAX],
    call_len: u8,
    /// Audio offset, Hz.
    pub offset_hz: f32,
    /// Signal to noise, dB.
    pub snr_db: f32,
    /// Speed, WPM.
    pub wpm: f32,
    /// When it was last heard, ms.
    pub t_ms: u32,
    /// Its DXCC entity code (0 if not known).
    pub dxcc: u16,
}

impl Ranked {
    /// The callsign.
    pub fn call(&self) -> &str {
        core::str::from_utf8(self.call_bytes()).unwrap_or("")
    }

    /// The callsign bytes.
    pub fn call_bytes(&self) -> &[u8] {
        self.call
            .get(..(self.call_len as usize).min(CALL_MAX))
            .unwrap_or(&[])
    }
}

#[derive(Clone, Copy)]
struct RankRec {
    call: [u8; CALL_MAX],
    len: u8,
    offset_hz: f32,
    snr_db: f32,
    wpm: f32,
    t_ms: u32,
    dxcc: u16,
    visited: bool,
    used: bool,
}

impl RankRec {
    const EMPTY: RankRec = RankRec {
        call: [0; CALL_MAX],
        len: 0,
        offset_hz: 0.0,
        snr_db: 0.0,
        wpm: 0.0,
        t_ms: 0,
        dxcc: 0,
        visited: false,
        used: false,
    };

    /// Score at time `now`: louder and fresher scores higher.
    fn score(&self, now: u32) -> f32 {
        let age_s = now.wrapping_sub(self.t_ms) as f32 / 1000.0;
        self.snr_db - AGE_DB_PER_S * age_s
    }
}

#[derive(Clone, Copy)]
struct Recent {
    call: [u8; CALL_MAX],
    len: u8,
    kind: AlertKind,
    dxcc: u16,
    t_ms: u32,
    used: bool,
}

impl Recent {
    const EMPTY: Recent = Recent {
        call: [0; CALL_MAX],
        len: 0,
        kind: AlertKind::Watch,
        dxcc: 0,
        t_ms: 0,
        used: false,
    };
}

#[derive(Clone, Copy)]
struct Watch {
    call: [u8; CALL_MAX],
    len: u8,
}

/// The alert and worklist engine. Large enough to keep in static or
/// caller-lent memory; it allocates nothing. Make it with [`Alert::new`].
pub struct Alert {
    worked: [u32; DXCC_WORDS],
    watch: [Watch; WATCH_MAX],
    watch_len: usize,
    rank: [RankRec; RANK_MAX],
    recent: [Recent; RECENT_MAX],
    i_recent: usize,
    window_ms: u32,
}

impl Default for Alert {
    fn default() -> Self {
        Self::new()
    }
}

/// Copy a call into a fixed buffer, upper-cased, trimmed to [`CALL_MAX`].
fn norm_call(call: &[u8]) -> ([u8; CALL_MAX], u8) {
    let mut b = [0u8; CALL_MAX];
    let mut n = 0;
    for &c in call.iter().take(CALL_MAX) {
        b[n] = c.to_ascii_uppercase();
        n += 1;
    }
    (b, n as u8)
}

impl Alert {
    /// A fresh engine: no watch list, nothing worked, the default window.
    pub const fn new() -> Self {
        Alert {
            worked: [0; DXCC_WORDS],
            watch: [Watch {
                call: [0; CALL_MAX],
                len: 0,
            }; WATCH_MAX],
            watch_len: 0,
            rank: [RankRec::EMPTY; RANK_MAX],
            recent: [Recent::EMPTY; RECENT_MAX],
            i_recent: 0,
            window_ms: DEFAULT_WINDOW_MS,
        }
    }

    /// Forget the session: the ranked worklist and the recent-alert memory.
    /// The watch list, the worked set and the window are kept.
    pub fn reset(&mut self) {
        self.rank = [RankRec::EMPTY; RANK_MAX];
        self.recent = [Recent::EMPTY; RECENT_MAX];
        self.i_recent = 0;
    }

    /// The rate-limit window, ms. 0 turns rate limiting off (every spot
    /// that qualifies alerts).
    pub fn set_window_ms(&mut self, ms: u32) {
        self.window_ms = ms;
    }

    /// The rate-limit window, ms.
    pub fn window_ms(&self) -> u32 {
        self.window_ms
    }

    // --- the watch list ------------------------------------------------

    /// Add a wanted call to the watch list (upper-cased). Returns false if
    /// the list is full, the call is empty or too long, or it is already
    /// there.
    pub fn watch_add(&mut self, call: &[u8]) -> bool {
        if call.is_empty() || call.len() > CALL_MAX || self.watch_len >= WATCH_MAX {
            return false;
        }
        let (b, n) = norm_call(call);
        if self.watch_index(&b, n).is_some() {
            return false;
        }
        if let Some(slot) = self.watch.get_mut(self.watch_len) {
            slot.call = b;
            slot.len = n;
            self.watch_len += 1;
            true
        } else {
            false
        }
    }

    /// Empty the watch list.
    pub fn watch_clear(&mut self) {
        self.watch_len = 0;
    }

    /// How many calls are on the watch list.
    pub fn watch_len(&self) -> usize {
        self.watch_len
    }

    /// Is this call (any case) on the watch list?
    pub fn is_watched(&self, call: &[u8]) -> bool {
        let (b, n) = norm_call(call);
        self.watch_index(&b, n).is_some()
    }

    fn watch_index(&self, b: &[u8; CALL_MAX], n: u8) -> Option<usize> {
        self.watch
            .get(..self.watch_len)
            .unwrap_or(&[])
            .iter()
            .position(|w| w.len == n && w.call == *b)
    }

    // --- the worked set ------------------------------------------------

    /// Mark a DXCC entity as already worked (so it is not a "new one").
    /// Codes outside 1..=[`DXCC_MAX`] are ignored.
    pub fn mark_worked(&mut self, dxcc: u16) {
        if dxcc == 0 || dxcc > DXCC_MAX {
            return;
        }
        let (w, bit) = (dxcc as usize / 32, dxcc as usize % 32);
        if let Some(word) = self.worked.get_mut(w) {
            *word |= 1 << bit;
        }
    }

    /// Forget every worked entity (all become "new" again).
    pub fn clear_worked(&mut self) {
        self.worked = [0; DXCC_WORDS];
    }

    /// Is this DXCC entity already worked?
    pub fn is_worked(&self, dxcc: u16) -> bool {
        if dxcc == 0 || dxcc > DXCC_MAX {
            return false;
        }
        let (w, bit) = (dxcc as usize / 32, dxcc as usize % 32);
        self.worked
            .get(w)
            .is_some_and(|word| word & (1 << bit) != 0)
    }

    // --- feeding spots -------------------------------------------------

    /// Feed a spot whose DXCC entity the caller has already resolved
    /// (`dxcc` = 0 if not known). Updates the ranked worklist and returns
    /// an alert if the spot qualifies and the window allows it.
    pub fn feed(&mut self, sig: &Signal, dxcc: u16) -> Option<AlertInfo> {
        let (call, len) = norm_call(sig.call);
        if len == 0 {
            return None;
        }
        self.update_rank(&call, len, sig, dxcc);

        // A watched call wins over a new-one.
        if self.watch_index(&call, len).is_some() && !self.recent_watch(&call, len, sig.t_ms) {
            self.remember(AlertKind::Watch, &call, len, dxcc, sig.t_ms);
            return Some(self.info(AlertKind::Watch, &call, len, dxcc, sig));
        }
        if dxcc != 0
            && dxcc <= DXCC_MAX
            && !self.is_worked(dxcc)
            && !self.recent_entity(dxcc, sig.t_ms)
        {
            self.remember(AlertKind::NewEntity, &call, len, dxcc, sig.t_ms);
            return Some(self.info(AlertKind::NewEntity, &call, len, dxcc, sig));
        }
        None
    }

    /// Feed a spot, resolving its DXCC entity from a prefix table (see
    /// [`awards::table`]). A call the table cannot place is fed with entity
    /// 0 (so it can still raise a watch alert and still ranks).
    pub fn feed_lookup(&mut self, sig: &Signal, table: &PrefixTable) -> Option<AlertInfo> {
        let dxcc = table.lookup(sig.call).map(|r| r.dxcc).unwrap_or(0);
        self.feed(sig, dxcc)
    }

    fn info(
        &self,
        kind: AlertKind,
        call: &[u8; CALL_MAX],
        len: u8,
        dxcc: u16,
        sig: &Signal,
    ) -> AlertInfo {
        AlertInfo {
            call: *call,
            call_len: len,
            kind,
            dxcc,
            offset_hz: sig.offset_hz,
            snr_db: sig.snr_db,
            wpm: sig.wpm,
            t_ms: sig.t_ms,
        }
    }

    fn recent_watch(&self, call: &[u8; CALL_MAX], len: u8, now: u32) -> bool {
        if self.window_ms == 0 {
            return false;
        }
        self.recent.iter().any(|r| {
            r.used
                && r.kind == AlertKind::Watch
                && r.len == len
                && r.call == *call
                && now.wrapping_sub(r.t_ms) < self.window_ms
        })
    }

    fn recent_entity(&self, dxcc: u16, now: u32) -> bool {
        if self.window_ms == 0 {
            return false;
        }
        self.recent.iter().any(|r| {
            r.used
                && r.kind == AlertKind::NewEntity
                && r.dxcc == dxcc
                && now.wrapping_sub(r.t_ms) < self.window_ms
        })
    }

    fn remember(&mut self, kind: AlertKind, call: &[u8; CALL_MAX], len: u8, dxcc: u16, now: u32) {
        if let Some(slot) = self.recent.get_mut(self.i_recent) {
            *slot = Recent {
                call: *call,
                len,
                kind,
                dxcc,
                t_ms: now,
                used: true,
            };
        }
        self.i_recent = (self.i_recent + 1) % RECENT_MAX;
    }

    // --- the ranked worklist -------------------------------------------

    /// Insert or refresh a station in the ranked worklist. Hearing a known
    /// station again un-visits it (it is fresh), so [`Alert::next`] offers
    /// it again.
    fn update_rank(&mut self, call: &[u8; CALL_MAX], len: u8, sig: &Signal, dxcc: u16) {
        if let Some(r) = self
            .rank
            .iter_mut()
            .find(|r| r.used && r.len == len && r.call == *call)
        {
            r.offset_hz = sig.offset_hz;
            r.snr_db = sig.snr_db;
            r.wpm = sig.wpm;
            r.t_ms = sig.t_ms;
            if dxcc != 0 {
                r.dxcc = dxcc;
            }
            r.visited = false;
            return;
        }
        let rec = RankRec {
            call: *call,
            len,
            offset_hz: sig.offset_hz,
            snr_db: sig.snr_db,
            wpm: sig.wpm,
            t_ms: sig.t_ms,
            dxcc,
            visited: false,
            used: true,
        };
        if let Some(slot) = self.rank.iter_mut().find(|r| !r.used) {
            *slot = rec;
            return;
        }
        // Full: replace the weakest, but only if the new one beats it.
        let now = sig.t_ms;
        let mut worst = 0usize;
        for (j, r) in self.rank.iter().enumerate() {
            if r.score(now) < self.rank[worst].score(now) {
                worst = j;
            }
        }
        if let Some(slot) = self.rank.get_mut(worst) {
            if rec.score(now) > slot.score(now) {
                *slot = rec;
            }
        }
    }

    /// How many stations are in the worklist.
    pub fn rank_len(&self) -> usize {
        self.rank.iter().filter(|r| r.used).count()
    }

    /// Entry `i` of the worklist in rank order at time `now` (0 = best),
    /// visited or not.
    pub fn rank_entry(&self, i: usize, now: u32) -> Option<Ranked> {
        let idx = self.order(now);
        idx.get(i)
            .and_then(|&(j, used)| used.then(|| self.rank.get(j)).flatten())
            .map(|r| self.ranked(r))
    }

    /// The best station not visited yet, marked visited (so the next call
    /// returns the one after it). `None` when every station has been
    /// visited.
    pub fn next(&mut self, now: u32) -> Option<Ranked> {
        let mut best: Option<usize> = None;
        for (j, r) in self.rank.iter().enumerate() {
            if !r.used || r.visited {
                continue;
            }
            let better = best
                .is_none_or(|b| r.score(now) > self.rank.get(b).map_or(f32::MIN, |o| o.score(now)));
            if better {
                best = Some(j);
            }
        }
        let j = best?;
        let out = self.rank.get(j).map(|r| self.ranked(r));
        if let Some(r) = self.rank.get_mut(j) {
            r.visited = true;
        }
        out
    }

    /// Mark every station un-visited, so [`Alert::next`] walks the whole
    /// list again.
    pub fn reset_visited(&mut self) {
        for r in self.rank.iter_mut() {
            r.visited = false;
        }
    }

    fn ranked(&self, r: &RankRec) -> Ranked {
        Ranked {
            call: r.call,
            call_len: r.len,
            offset_hz: r.offset_hz,
            snr_db: r.snr_db,
            wpm: r.wpm,
            t_ms: r.t_ms,
            dxcc: r.dxcc,
        }
    }

    /// Indices of the worklist sorted best-first at time `now` (unused
    /// slots sort last).
    fn order(&self, now: u32) -> [(usize, bool); RANK_MAX] {
        let mut idx = [(0usize, false); RANK_MAX];
        for (k, s) in idx.iter_mut().enumerate() {
            *s = (k, self.rank.get(k).is_some_and(|r| r.used));
        }
        // Selection sort (RANK_MAX is small): used before unused, then by
        // score descending.
        for a in 0..RANK_MAX {
            let mut best = a;
            for b in (a + 1)..RANK_MAX {
                if self.ranks_before(idx[b], idx[best], now) {
                    best = b;
                }
            }
            idx.swap(a, best);
        }
        idx
    }

    fn ranks_before(&self, x: (usize, bool), y: (usize, bool), now: u32) -> bool {
        match (x.1, y.1) {
            (true, false) => true,
            (false, true) => false,
            (false, false) => false,
            (true, true) => {
                let sx = self.rank.get(x.0).map_or(f32::MIN, |r| r.score(now));
                let sy = self.rank.get(y.0).map_or(f32::MIN, |r| r.score(now));
                sx > sy
            }
        }
    }
}
