//! Spots waiting for Wi-Fi.
//!
//! Most operators on a summit have Wi-Fi only through a phone hotspot, if
//! at all, so a spot is queued and sent when the network is there. The
//! queue never loses a spot quietly: every spot that will not be sent is
//! handed back to the caller exactly once, with why:
//!
//! - [`Queue::push`] on a full queue refuses it ([`Lost::Full`]): the
//!   caller still has its copy;
//! - [`Queue::failed`] gives it back when SOTA refused it
//!   ([`Lost::Rejected`]) or after the last try ([`Lost::GaveUp`]);
//! - [`Queue::pop_expired`] gives back spots older than the policy's
//!   maximum age ([`Lost::Expired`]); a spot hours late would send
//!   chasers to an activation that is over.
//!
//! Times are the caller's seconds counter (any start, wrapping is fine).
//! The queue holds no sign-in token.

use crate::spot::SpotRequest;

/// When to retry and when to give up.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Policy {
    /// Wait after the first failure, s; doubled after each further one.
    pub first_retry_s: u32,
    /// Longest wait between tries, s.
    pub max_retry_s: u32,
    /// Tries before giving up (1 = never retry).
    pub max_tries: u8,
    /// Oldest a spot may be and still be sent, s.
    pub max_age_s: u32,
}

impl Policy {
    /// 30 s, doubling to at most 10 min, 6 tries, spots kept 1 hour.
    pub const DEFAULT: Policy = Policy {
        first_retry_s: 30,
        max_retry_s: 600,
        max_tries: 6,
        max_age_s: 3600,
    };

    /// The policy with each value kept within sane bounds (first retry
    /// 5..=3600 s, longest wait first..=3600 s, 1..=20 tries, age
    /// 60..=86400 s).
    pub fn clamped(self) -> Policy {
        let first = self.first_retry_s.clamp(5, 3600);
        Policy {
            first_retry_s: first,
            max_retry_s: self.max_retry_s.clamp(first, 3600),
            max_tries: self.max_tries.clamp(1, 20),
            max_age_s: self.max_age_s.clamp(60, 86_400),
        }
    }
}

/// A queued spot's handle: slot and generation, so a handle to a spot
/// that has left the queue never names a newer one. Always 1..=0x7FFF_FFFF.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Handle(u32);

impl Handle {
    /// As a number (positive, fits an `int32_t`).
    pub fn raw(self) -> u32 {
        self.0
    }

    /// From [`Handle::raw`].
    pub fn from_raw(v: u32) -> Handle {
        Handle(v)
    }

    fn slot(self) -> usize {
        (self.0 & 0xFF) as usize
    }

    fn gen(self) -> u32 {
        self.0 >> 8
    }
}

/// Why a spot will not be sent.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Lost {
    /// The queue was full when it was offered.
    Full,
    /// SOTA refused it (the caller said the answer was final).
    Rejected,
    /// Every try failed.
    GaveUp,
    /// It waited longer than the policy's maximum age.
    Expired,
}

impl Lost {
    /// Code for the C interface (1..=4).
    pub fn code(self) -> i32 {
        match self {
            Lost::Full => 1,
            Lost::Rejected => 2,
            Lost::GaveUp => 3,
            Lost::Expired => 4,
        }
    }
}

/// How a try went wrong.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Failure {
    /// Worth trying again (no network, a timeout, a server error).
    Retry,
    /// Final (the server refused this spot: sending it again won't help).
    Rejected,
}

/// What [`Queue::failed`] did.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Outcome {
    /// Kept; tried again at this time.
    RetryAt(u32),
    /// Taken out of the queue and handed back.
    Lost(SpotRequest, Lost),
    /// The handle named no spot in the queue.
    Unknown,
}

/// Counts since the queue was made.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Stats {
    /// Spots taken in.
    pub queued: u32,
    /// Spots sent.
    pub sent: u32,
    /// Failed tries (each one).
    pub failures: u32,
    /// Spots handed back because the queue was full.
    pub full: u32,
    /// Spots handed back as refused by SOTA.
    pub rejected: u32,
    /// Spots handed back after the last try.
    pub gave_up: u32,
    /// Spots handed back as too old.
    pub expired: u32,
}

#[derive(Clone, Copy)]
struct Entry {
    spot: SpotRequest,
    gen: u32,
    queued_at: u32,
    next_at: u32,
    tries: u8,
    seq: u32,
}

/// Up to `N` spots (`N` at most 255).
pub struct Queue<const N: usize> {
    slots: [Option<Entry>; N],
    gen: u32,
    seq: u32,
    policy: Policy,
    stats: Stats,
}

impl<const N: usize> Default for Queue<N> {
    fn default() -> Self {
        Self::new(Policy::DEFAULT)
    }
}

/// `a` is at or after `b` on a wrapping seconds counter.
fn at_or_after(a: u32, b: u32) -> bool {
    a.wrapping_sub(b) < 0x8000_0000
}

impl<const N: usize> Queue<N> {
    const CAP: usize = if N > 255 { 255 } else { N };

    /// Empty, with `policy` (clamped, see [`Policy::clamped`]).
    pub fn new(policy: Policy) -> Self {
        Self {
            slots: [None; N],
            gen: 0,
            seq: 0,
            policy: policy.clamped(),
            stats: Stats::default(),
        }
    }

    /// The policy in use.
    pub fn policy(&self) -> Policy {
        self.policy
    }

    /// Change the policy (clamped); waiting spots keep their next time.
    pub fn set_policy(&mut self, p: Policy) {
        self.policy = p.clamped();
    }

    /// Counts.
    pub fn stats(&self) -> Stats {
        self.stats
    }

    /// Spots waiting.
    pub fn len(&self) -> usize {
        self.slots.iter().filter(|s| s.is_some()).count()
    }

    /// True if none wait.
    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    /// Room for this many spots.
    pub fn capacity(&self) -> usize {
        Self::CAP
    }

    fn next_gen(&mut self) -> u32 {
        self.gen = if self.gen >= 0x7F_FFFF {
            1
        } else {
            self.gen + 1
        };
        self.gen
    }

    /// Add a copy of `spot`, to be tried at once. A full queue refuses it
    /// (`Err(Lost::Full)`; the caller's copy is the only one).
    pub fn push(&mut self, spot: &SpotRequest, now: u32) -> Result<Handle, Lost> {
        let free = self.slots.iter().take(Self::CAP).position(Option::is_none);
        let Some(i) = free else {
            self.stats.full = self.stats.full.saturating_add(1);
            return Err(Lost::Full);
        };
        let gen = self.next_gen();
        self.seq = self.seq.wrapping_add(1);
        let e = Entry {
            spot: *spot,
            gen,
            queued_at: now,
            next_at: now,
            tries: 0,
            seq: self.seq,
        };
        let Some(slot) = self.slots.get_mut(i) else {
            self.stats.full = self.stats.full.saturating_add(1);
            return Err(Lost::Full);
        };
        *slot = Some(e);
        self.stats.queued = self.stats.queued.saturating_add(1);
        Ok(Handle((gen << 8) | i as u32))
    }

    fn entry(&self, h: Handle) -> Option<&Entry> {
        self.slots
            .get(h.slot())?
            .as_ref()
            .filter(|e| e.gen == h.gen())
    }

    fn take(&mut self, h: Handle) -> Option<Entry> {
        let slot = self.slots.get_mut(h.slot())?;
        if slot.as_ref().is_some_and(|e| e.gen == h.gen()) {
            slot.take()
        } else {
            None
        }
    }

    fn too_old(&self, e: &Entry, now: u32) -> bool {
        now.wrapping_sub(e.queued_at) > self.policy.max_age_s && at_or_after(now, e.queued_at)
    }

    /// The spot a handle names, while it is queued.
    pub fn get(&self, h: Handle) -> Option<&SpotRequest> {
        self.entry(h).map(|e| &e.spot)
    }

    /// Tries made for it so far.
    pub fn tries(&self, h: Handle) -> Option<u8> {
        self.entry(h).map(|e| e.tries)
    }

    /// The spot to send now: none while `online` is false; otherwise the
    /// oldest one due and not too old (too-old ones wait for
    /// [`Queue::pop_expired`]). It stays queued until [`Queue::sent`] or
    /// [`Queue::failed`]; asking again before then names it again.
    pub fn next(&self, now: u32, online: bool) -> Option<Handle> {
        if !online {
            return None;
        }
        let mut best: Option<(u32, Handle)> = None;
        for (i, e) in self.slots.iter().enumerate().take(Self::CAP) {
            let Some(e) = e else { continue };
            if !at_or_after(now, e.next_at) || self.too_old(e, now) {
                continue;
            }
            let age = self.seq.wrapping_sub(e.seq);
            if best.is_none_or(|(a, _)| age > a) {
                best = Some((age, Handle((e.gen << 8) | i as u32)));
            }
        }
        best.map(|(_, h)| h)
    }

    /// The soonest time any spot is due (to sleep until), if any wait.
    pub fn next_due(&self, now: u32) -> Option<u32> {
        self.slots
            .iter()
            .flatten()
            .map(|e| {
                if at_or_after(now, e.next_at) {
                    now
                } else {
                    e.next_at
                }
            })
            .min_by_key(|t| t.wrapping_sub(now))
    }

    /// It went out: take it out of the queue. False for a stale handle.
    pub fn sent(&mut self, h: Handle) -> bool {
        if self.take(h).is_some() {
            self.stats.sent = self.stats.sent.saturating_add(1);
            true
        } else {
            false
        }
    }

    /// A try failed: keep it with a longer wait, or hand it back.
    pub fn failed(&mut self, h: Handle, now: u32, why: Failure) -> Outcome {
        let p = self.policy;
        let Some(e) = self
            .slots
            .get_mut(h.slot())
            .and_then(Option::as_mut)
            .filter(|e| e.gen == h.gen())
        else {
            return Outcome::Unknown;
        };
        self.stats.failures = self.stats.failures.saturating_add(1);
        e.tries = e.tries.saturating_add(1);
        let lost = match why {
            Failure::Rejected => Some(Lost::Rejected),
            Failure::Retry if e.tries >= p.max_tries => Some(Lost::GaveUp),
            Failure::Retry => None,
        };
        if let Some(l) = lost {
            let spot = e.spot;
            let _ = self.take(h);
            match l {
                Lost::Rejected => self.stats.rejected = self.stats.rejected.saturating_add(1),
                _ => self.stats.gave_up = self.stats.gave_up.saturating_add(1),
            }
            return Outcome::Lost(spot, l);
        }
        let shift = u32::from(e.tries.saturating_sub(1)).min(16);
        let wait = p
            .first_retry_s
            .saturating_mul(1 << shift)
            .min(p.max_retry_s);
        e.next_at = now.wrapping_add(wait);
        Outcome::RetryAt(e.next_at)
    }

    /// Hand back one spot that is too old to send (call until `None`).
    pub fn pop_expired(&mut self, now: u32) -> Option<(SpotRequest, u8)> {
        let i = self
            .slots
            .iter()
            .position(|s| s.as_ref().is_some_and(|e| self.too_old(e, now)))?;
        let e = self.slots.get_mut(i)?.take()?;
        self.stats.expired = self.stats.expired.saturating_add(1);
        Some((e.spot, e.tries))
    }

    /// Take a spot out on the operator's say-so (not counted as lost).
    pub fn cancel(&mut self, h: Handle) -> Option<SpotRequest> {
        self.take(h).map(|e| e.spot)
    }
}
