//! A receive-only trunk follower, shared by the DMR Tier III and NXDN
//! Type-C scanners (and usable by any single-receiver trunking mode).
//!
//! A trunked system moves its calls around a pool of channels; one control
//! channel carries the signalling that says which. This follower parks on a
//! control channel, and when the protocol layer tells it a call has been
//! granted for a talkgroup the operator wants (listed and not locked out, or
//! any talkgroup when "unlisted" is on), it asks the radio to tune to the
//! call's frequency, stays through the call and a hang time, then returns to
//! the control channel. When the control channel goes quiet it hunts through
//! the operator's list. One receiver: while on a call no other grant is seen.
//!
//! This crate holds only the *following* logic. It knows nothing about
//! C4FM, bursts, CSBKs or CAC messages: the protocol layer
//! ([`dmrtrunk`](../dmrtrunk) / [`nxdntrunk`](../nxdntrunk)) decodes those and
//! calls [`Follow::grant`], [`Follow::cc_activity`], [`Follow::voice`],
//! [`Follow::voice_end`] and [`Follow::voice_encrypted`]. That keeps the
//! follower identical across modes and testable on its own.
//!
//! Receive only. Nothing here transmits or keys the radio; it only reports
//! where to tune. A grant whose frequency is in a blocked range (by default
//! the US cellular bands, 824-849 and 869-894 MHz, 47 CFR 15.121) or outside
//! the radio's receive ranges is never tuned. An encrypted call is reported
//! and left, never decoded (the protocol layer decides what "encrypted"
//! means for its mode and passes the flag in; the follower only refuses it).
//!
//! No external source: this is ShackBox's own following logic, modelled on
//! the P25 follower in `crates/p25trunk`. Nothing here was taken from any
//! trunking decoder (OP25, SDRTrunk, DSD, trunk-recorder, GopherTrunk).
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod plan;
pub use plan::Plan;

/// Control channels kept.
pub const MAX_CC: usize = 8;
/// Talkgroups kept in the allow/deny list.
pub const MAX_TG: usize = 64;
/// Events queued for the screen.
pub const MAX_EVENTS: usize = 16;
/// Blocked frequency ranges kept.
pub const MAX_BLOCK: usize = 4;
/// Receive ranges kept (the radio's tuner limits).
pub const MAX_RX: usize = 6;
/// Recent grants remembered so a call just left is not re-followed at once.
pub const MAX_RECENT: usize = 8;

/// A tuning request. Receive only: this is where to listen, never to key.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Tune {
    /// Frequency in Hz.
    pub freq_hz: u32,
    /// A control channel (`false`) or a voice channel (`true`).
    pub voice: bool,
    /// Talkgroup (voice only, 0 on a control channel).
    pub tg: u32,
    /// Source unit (voice only, 0 when unknown).
    pub src: u32,
    /// Timeslot for a two-slot TDMA mode (DMR): 1 or 2, else 0.
    pub slot: u8,
}

/// Something to show the operator.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// A grant was seen for a wanted call.
    Grant {
        /// Talkgroup (or unit, for a private call).
        tg: u32,
        /// Source unit (0 if unknown).
        src: u32,
        /// Voice frequency (0 if the channel plan could not place it).
        freq_hz: u32,
        /// Timeslot (DMR: 1 or 2; 0 otherwise).
        slot: u8,
    },
    /// An encrypted call was skipped (the grant said so, or the voice
    /// decoder did).
    Encrypted {
        /// Talkgroup.
        tg: u32,
    },
    /// A wanted call could not be placed on a frequency (no channel plan).
    NoPlan {
        /// Talkgroup.
        tg: u32,
        /// The channel number that could not be resolved.
        channel: u32,
    },
    /// A wanted call is blocked (cellular) or outside the receive ranges.
    OutOfRange {
        /// Talkgroup.
        tg: u32,
        /// The frequency that was refused.
        freq_hz: u32,
    },
    /// Following a call now.
    CallStart {
        /// Talkgroup.
        tg: u32,
        /// Voice frequency.
        freq_hz: u32,
        /// Timeslot (DMR: 1 or 2; 0 otherwise).
        slot: u8,
    },
    /// The call ended (terminator) or was lost (timeout); back to control.
    CallEnd {
        /// Talkgroup.
        tg: u32,
        /// True if a terminator ended it, false on a timeout.
        clean: bool,
    },
    /// A control channel was found and locked.
    ControlFound {
        /// Frequency.
        freq_hz: u32,
    },
    /// The control channel went quiet; hunting the list.
    ControlLost,
}

/// Timing settings, in milliseconds.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Times {
    /// Stay on the voice channel this long after a terminator.
    pub hang_ms: u32,
    /// Leave the voice channel when no voice has been heard this long.
    pub voice_timeout_ms: u32,
    /// The control channel counts as lost after this long without signalling.
    pub cc_lost_ms: u32,
    /// Time on each control channel while hunting.
    pub hunt_dwell_ms: u32,
    /// A grant for a call just left is ignored for this long.
    pub recent_ms: u32,
}

impl Default for Times {
    fn default() -> Self {
        Self {
            hang_ms: 2000,
            voice_timeout_ms: 1500,
            cc_lost_ms: 3000,
            hunt_dwell_ms: 1500,
            recent_ms: 3000,
        }
    }
}

/// The least and most each timer may be set to (milliseconds); a value
/// outside the range is refused, never clamped, so the operator's file
/// cannot quietly disable a timer.
pub const TIME_LIMITS: Times = Times {
    hang_ms: 20_000,
    voice_timeout_ms: 20_000,
    cc_lost_ms: 30_000,
    hunt_dwell_ms: 30_000,
    recent_ms: 30_000,
};
/// The smallest any timer may be (milliseconds).
pub const TIME_MIN_MS: u32 = 200;

/// Counters for the status screen.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    /// Calls followed.
    pub calls: u32,
    /// Encrypted calls skipped.
    pub encrypted: u32,
    /// Wanted grants that no channel plan could place.
    pub no_plan: u32,
    /// Wanted grants refused (blocked or out of range).
    pub refused: u32,
}

#[derive(Clone, Copy, PartialEq, Eq)]
struct Tg {
    tg: u32,
    priority: u8,
    lockout: bool,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Mode {
    Idle,
    Hunt { idx: usize, since: u32 },
    Control { idx: usize, last_good: u32 },
    Voice(Call),
}

#[derive(Clone, Copy, PartialEq, Eq)]
struct Call {
    cc_idx: usize,
    tg: u32,
    src: u32,
    freq: u32,
    slot: u8,
    priority: u8,
    last_voice: u32,
    heard: bool,
    ended_at: Option<u32>,
}

#[derive(Clone, Copy, PartialEq, Eq)]
struct Recent {
    tg: u32,
    freq: u32,
    at: u32,
}

/// The follower.
pub struct Follow {
    cc: [u32; MAX_CC],
    n_cc: usize,
    tgs: [Tg; MAX_TG],
    n_tg: usize,
    follow_unlisted: bool,
    times: Times,
    blocked: [(u32, u32); MAX_BLOCK],
    n_blocked: usize,
    rx_range: [(u32, u32); MAX_RX],
    n_rx: usize,
    mode: Mode,
    pending: Option<Tune>,
    events: [Option<Event>; MAX_EVENTS],
    ev_head: usize,
    ev_len: usize,
    recent: [Option<Recent>; MAX_RECENT],
    counts: Counts,
}

impl Default for Follow {
    fn default() -> Self {
        Self::new()
    }
}

#[inline]
fn since(now: u32, t: u32) -> u32 {
    now.wrapping_sub(t)
}

impl Follow {
    /// Empty: no control channels, no talkgroups, US cellular bands blocked.
    pub const fn new() -> Self {
        Self {
            cc: [0; MAX_CC],
            n_cc: 0,
            tgs: [Tg {
                tg: 0,
                priority: 0,
                lockout: false,
            }; MAX_TG],
            n_tg: 0,
            follow_unlisted: false,
            times: Times {
                hang_ms: 2000,
                voice_timeout_ms: 1500,
                cc_lost_ms: 3000,
                hunt_dwell_ms: 1500,
                recent_ms: 3000,
            },
            blocked: [
                (824_000_000, 849_000_000),
                (869_000_000, 894_000_000),
                (0, 0),
                (0, 0),
            ],
            n_blocked: 2,
            rx_range: [(0, 0); MAX_RX],
            n_rx: 0,
            mode: Mode::Idle,
            pending: None,
            events: [None; MAX_EVENTS],
            ev_head: 0,
            ev_len: 0,
            recent: [None; MAX_RECENT],
            counts: Counts {
                calls: 0,
                encrypted: 0,
                no_plan: 0,
                refused: 0,
            },
        }
    }

    // ---- settings ----

    /// Remove all control channels (and stop).
    pub fn clear_control(&mut self) {
        self.n_cc = 0;
        self.mode = Mode::Idle;
        self.pending = None;
    }

    /// Add a control channel frequency. False if the list is full, the
    /// frequency is 0, it is blocked, or it is outside the receive ranges.
    pub fn add_control(&mut self, freq_hz: u32) -> bool {
        if freq_hz == 0 || !self.is_tunable(freq_hz) {
            return false;
        }
        match self.cc.get_mut(self.n_cc) {
            Some(c) => {
                *c = freq_hz;
                self.n_cc += 1;
                true
            }
            None => false,
        }
    }

    /// How many control channels are in the list.
    pub fn control_count(&self) -> usize {
        self.n_cc
    }

    /// Remove all talkgroups.
    pub fn clear_talkgroups(&mut self) {
        self.n_tg = 0;
    }

    /// Add or change a talkgroup: higher priority wins when two calls are
    /// granted at once; a locked-out group is never followed. False when the
    /// list is full.
    pub fn add_talkgroup(&mut self, tg: u32, priority: u8, lockout: bool) -> bool {
        let entry = Tg {
            tg,
            priority,
            lockout,
        };
        let n = self.n_tg;
        if let Some(t) = self.tgs.iter_mut().take(n).find(|t| t.tg == tg) {
            *t = entry;
            return true;
        }
        match self.tgs.get_mut(n) {
            Some(t) => {
                *t = entry;
                self.n_tg += 1;
                true
            }
            None => false,
        }
    }

    /// Follow talkgroups not in the list too (locked-out ones never).
    pub fn set_follow_unlisted(&mut self, on: bool) {
        self.follow_unlisted = on;
    }

    /// Change the times. Every field must be within [`TIME_MIN_MS`] and the
    /// matching field of [`TIME_LIMITS`]; otherwise nothing changes and this
    /// returns false (the file's value is refused, not clamped).
    pub fn set_times(&mut self, t: Times) -> bool {
        let ok = |v: u32, hi: u32| v >= TIME_MIN_MS && v <= hi;
        if ok(t.hang_ms, TIME_LIMITS.hang_ms)
            && ok(t.voice_timeout_ms, TIME_LIMITS.voice_timeout_ms)
            && ok(t.cc_lost_ms, TIME_LIMITS.cc_lost_ms)
            && ok(t.hunt_dwell_ms, TIME_LIMITS.hunt_dwell_ms)
            && ok(t.recent_ms, TIME_LIMITS.recent_ms)
        {
            self.times = t;
            true
        } else {
            false
        }
    }

    /// The times in use.
    pub fn times(&self) -> Times {
        self.times
    }

    /// Block one more frequency range (Hz, inclusive). The default cellular
    /// blocks cannot be removed. False when full.
    pub fn add_blocked(&mut self, a: u32, b: u32) -> bool {
        match self.blocked.get_mut(self.n_blocked) {
            Some(s) => {
                *s = (a.min(b), a.max(b));
                self.n_blocked += 1;
                true
            }
            None => false,
        }
    }

    /// True when `f` is in a blocked range.
    pub fn is_blocked(&self, f: u32) -> bool {
        self.blocked
            .iter()
            .take(self.n_blocked)
            .any(|&(a, b)| f >= a && f <= b)
    }

    /// Remove all receive ranges (unrestricted again; blocks stay).
    pub fn clear_rx_ranges(&mut self) {
        self.n_rx = 0;
    }

    /// Add one receive range (Hz, inclusive). While the list is empty every
    /// frequency is in range; once a range is added only frequencies inside a
    /// range are tuned, so the firmware installs the radio's real ranges.
    /// This only narrows what is tuned; the blocks are refused regardless.
    /// False when full or the range is empty (`hi` below `lo`).
    pub fn add_rx_range(&mut self, lo: u32, hi: u32) -> bool {
        if hi < lo {
            return false;
        }
        match self.rx_range.get_mut(self.n_rx) {
            Some(s) => {
                *s = (lo, hi);
                self.n_rx += 1;
                true
            }
            None => false,
        }
    }

    /// True when `f` is within the receive ranges (always true while none set).
    pub fn in_rx_range(&self, f: u32) -> bool {
        self.n_rx == 0
            || self
                .rx_range
                .iter()
                .take(self.n_rx)
                .any(|&(a, b)| f >= a && f <= b)
    }

    /// True when `f` may be tuned: not blocked and within the receive ranges.
    pub fn is_tunable(&self, f: u32) -> bool {
        !self.is_blocked(f) && self.in_rx_range(f)
    }

    // ---- running ----

    /// Start hunting from the first control channel.
    pub fn start(&mut self, now: u32) {
        if self.n_cc == 0 {
            self.mode = Mode::Idle;
            return;
        }
        self.hunt(0, now);
    }

    /// Stop; no more tuning requests.
    pub fn stop(&mut self) {
        self.mode = Mode::Idle;
        self.pending = None;
    }

    fn cc_freq(&self, idx: usize) -> u32 {
        self.cc.get(idx).copied().unwrap_or(0)
    }

    fn hunt(&mut self, idx: usize, now: u32) {
        let idx = if self.n_cc == 0 { 0 } else { idx % self.n_cc };
        self.mode = Mode::Hunt { idx, since: now };
        self.pending = Some(Tune {
            freq_hz: self.cc_freq(idx),
            voice: false,
            tg: 0,
            src: 0,
            slot: 0,
        });
    }

    fn event(&mut self, e: Event) {
        let i = (self.ev_head + self.ev_len) % MAX_EVENTS;
        if let Some(s) = self.events.get_mut(i) {
            *s = Some(e);
        }
        if self.ev_len < MAX_EVENTS {
            self.ev_len += 1;
        } else {
            self.ev_head = (self.ev_head + 1) % MAX_EVENTS;
        }
    }

    /// Next event for the screen.
    pub fn next_event(&mut self) -> Option<Event> {
        if self.ev_len == 0 {
            return None;
        }
        let e = self.events.get_mut(self.ev_head).and_then(Option::take);
        self.ev_head = (self.ev_head + 1) % MAX_EVENTS;
        self.ev_len -= 1;
        e
    }

    /// The tuning request, if any (taken once).
    pub fn take_tune(&mut self) -> Option<Tune> {
        self.pending.take()
    }

    /// Counters.
    pub fn counts(&self) -> Counts {
        self.counts
    }

    /// 0 idle, 1 hunting, 2 on the control channel, 3 on a call, 4 hang time.
    pub fn state(&self) -> u8 {
        match self.mode {
            Mode::Idle => 0,
            Mode::Hunt { .. } => 1,
            Mode::Control { .. } => 2,
            Mode::Voice(c) if c.ended_at.is_some() => 4,
            Mode::Voice(_) => 3,
        }
    }

    /// Control channel frequency in use or being tried (0 when idle).
    pub fn control_freq(&self) -> u32 {
        match self.mode {
            Mode::Idle => 0,
            Mode::Hunt { idx, .. } | Mode::Control { idx, .. } => self.cc_freq(idx),
            Mode::Voice(c) => self.cc_freq(c.cc_idx),
        }
    }

    /// The call being followed: (talkgroup, source, frequency, slot).
    pub fn call(&self) -> Option<(u32, u32, u32, u8)> {
        match self.mode {
            Mode::Voice(c) => Some((c.tg, c.src, c.freq, c.slot)),
            _ => None,
        }
    }

    /// Whether a talkgroup is wanted: in the list and not locked out, or any
    /// talkgroup when "unlisted" is on (but a listed lockout always wins).
    /// Returns its priority when wanted.
    fn want(&self, tg: u32) -> Option<u8> {
        match self.tgs.iter().take(self.n_tg).find(|t| t.tg == tg) {
            Some(t) if t.lockout => None,
            Some(t) => Some(t.priority),
            None if self.follow_unlisted => Some(0),
            None => None,
        }
    }

    fn recent_has(&self, tg: u32, freq: u32, now: u32) -> bool {
        self.recent
            .iter()
            .flatten()
            .any(|r| r.tg == tg && r.freq == freq && since(now, r.at) < self.times.recent_ms)
    }

    fn remember(&mut self, tg: u32, freq: u32, now: u32) {
        // Replace the oldest slot.
        let mut oldest = 0usize;
        let mut oldest_at = u32::MAX;
        for (i, slot) in self.recent.iter().enumerate() {
            match slot {
                None => {
                    oldest = i;
                    break;
                }
                Some(r) => {
                    let age = since(now, r.at);
                    if age >= oldest_at {
                        oldest_at = age;
                        oldest = i;
                    }
                }
            }
        }
        if let Some(s) = self.recent.get_mut(oldest) {
            *s = Some(Recent { tg, freq, at: now });
        }
    }

    /// Signalling arrived on the control channel (a good, CRC-checked block).
    /// While hunting this locks the channel; while on it this keeps it alive.
    pub fn cc_activity(&mut self, now: u32) {
        match self.mode {
            Mode::Hunt { idx, .. } => {
                self.mode = Mode::Control {
                    idx,
                    last_good: now,
                };
                self.event(Event::ControlFound {
                    freq_hz: self.cc_freq(idx),
                });
            }
            Mode::Control { idx, .. } => {
                self.mode = Mode::Control {
                    idx,
                    last_good: now,
                };
            }
            Mode::Idle | Mode::Voice(_) => {}
        }
    }

    /// A channel grant decoded on the control channel. `freq_hz` is the voice
    /// frequency the channel plan resolved (0 if it could not be placed, with
    /// `channel` the unresolved channel number). `slot` is 1 or 2 for DMR, 0
    /// otherwise. `encrypted` is true when the grant itself says the call is
    /// protected. Only acted on while parked on the control channel.
    #[allow(clippy::too_many_arguments)]
    pub fn grant(
        &mut self,
        now: u32,
        tg: u32,
        src: u32,
        freq_hz: u32,
        channel: u32,
        slot: u8,
        encrypted: bool,
    ) {
        let idx = match self.mode {
            Mode::Control { idx, .. } => idx,
            _ => return,
        };
        let prio = match self.want(tg) {
            Some(p) => p,
            None => return,
        };
        if encrypted {
            self.counts.encrypted = self.counts.encrypted.wrapping_add(1);
            self.event(Event::Encrypted { tg });
            return;
        }
        if freq_hz == 0 {
            self.counts.no_plan = self.counts.no_plan.wrapping_add(1);
            self.event(Event::NoPlan { tg, channel });
            return;
        }
        if !self.is_tunable(freq_hz) {
            self.counts.refused = self.counts.refused.wrapping_add(1);
            self.event(Event::OutOfRange { tg, freq_hz });
            return;
        }
        if self.recent_has(tg, freq_hz, now) {
            return;
        }
        self.event(Event::Grant {
            tg,
            src,
            freq_hz,
            slot,
        });
        self.mode = Mode::Voice(Call {
            cc_idx: idx,
            tg,
            src,
            freq: freq_hz,
            slot,
            priority: prio,
            last_voice: now,
            heard: false,
            ended_at: None,
        });
        self.pending = Some(Tune {
            freq_hz,
            voice: true,
            tg,
            src,
            slot,
        });
    }

    /// A voice frame was heard on the voice channel (the first one counts the
    /// call and raises [`Event::CallStart`]). Cancels any pending hang.
    pub fn voice(&mut self, now: u32) {
        if let Mode::Voice(mut c) = self.mode {
            if !c.heard {
                c.heard = true;
                self.counts.calls = self.counts.calls.wrapping_add(1);
                self.event(Event::CallStart {
                    tg: c.tg,
                    freq_hz: c.freq,
                    slot: c.slot,
                });
            }
            c.last_voice = now;
            c.ended_at = None;
            self.mode = Mode::Voice(c);
        }
    }

    /// A terminator was heard: start the hang timer.
    pub fn voice_end(&mut self, now: u32) {
        if let Mode::Voice(mut c) = self.mode {
            if c.ended_at.is_none() {
                c.ended_at = Some(now);
                self.mode = Mode::Voice(c);
            }
        }
    }

    /// The voice decoder found the call is encrypted: leave it at once.
    pub fn voice_encrypted(&mut self, now: u32) {
        if let Mode::Voice(c) = self.mode {
            self.counts.encrypted = self.counts.encrypted.wrapping_add(1);
            self.event(Event::Encrypted { tg: c.tg });
            self.leave(c, now, false);
        }
    }

    fn leave(&mut self, c: Call, now: u32, clean: bool) {
        self.remember(c.tg, c.freq, now);
        self.event(Event::CallEnd { tg: c.tg, clean });
        // Back to the control channel this call came from.
        let idx = if self.n_cc == 0 {
            0
        } else {
            c.cc_idx % self.n_cc
        };
        self.mode = Mode::Control {
            idx,
            last_good: now,
        };
        self.pending = Some(Tune {
            freq_hz: self.cc_freq(idx),
            voice: false,
            tg: 0,
            src: 0,
            slot: 0,
        });
    }

    /// Advance the timers. Call it regularly with a monotonic millisecond
    /// clock. On the control channel: lost after `cc_lost_ms` without
    /// signalling -> hunt the next. While hunting: move on after
    /// `hunt_dwell_ms`. On a call: return after a terminator + `hang_ms`, or
    /// after `voice_timeout_ms` with no voice.
    pub fn poll(&mut self, now: u32) {
        match self.mode {
            Mode::Hunt { idx, since: s } => {
                if since(now, s) >= self.times.hunt_dwell_ms && self.n_cc > 1 {
                    self.hunt(idx + 1, now);
                }
            }
            Mode::Control { idx, last_good } => {
                if since(now, last_good) >= self.times.cc_lost_ms {
                    self.event(Event::ControlLost);
                    self.hunt(idx + 1, now);
                }
            }
            Mode::Voice(c) => {
                let done = match c.ended_at {
                    Some(end) => since(now, end) >= self.times.hang_ms,
                    None => since(now, c.last_voice) >= self.times.voice_timeout_ms,
                };
                if done {
                    let clean = c.ended_at.is_some();
                    self.leave(c, now, clean);
                }
            }
            Mode::Idle => {}
        }
    }

    /// The priority of the call being followed (for a higher-priority grant
    /// to pre-empt it; the protocol layer may compare before calling
    /// [`Follow::grant`], which does not pre-empt by itself).
    pub fn call_priority(&self) -> Option<u8> {
        match self.mode {
            Mode::Voice(c) => Some(c.priority),
            _ => None,
        }
    }
}
