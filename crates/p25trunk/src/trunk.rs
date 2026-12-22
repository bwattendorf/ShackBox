//! Receive-only trunk follower. It sits on a control channel, keeps the
//! identifier table, and when a group voice grant names a talkgroup the
//! operator wants (listed, not locked out; unlisted only if asked), it
//! asks the radio to tune to the voice channel, stays through the call
//! and a hang time, then returns to the control channel. When the control
//! channel is lost it hunts through the operator's list. One receiver:
//! while on a call it cannot see other grants.
//!
//! Never decoded: encrypted calls (the grant's protected bit, or a voice
//! algorithm ID other than 0x80 reported by the voice decoder) are
//! reported and skipped; nothing here decrypts. Never tuned: frequencies
//! in the blocked ranges (by default the US cellular bands, 47 CFR
//! 15.121). Nothing here transmits.

use crate::demod::{duid, Frame};
use crate::tsbk::{self, Channel, Iden, Tsbk};

/// Control channels kept.
pub const MAX_CC: usize = 8;
/// Talkgroups kept.
pub const MAX_TG: usize = 64;
/// Events queued for the screen.
pub const MAX_EVENTS: usize = 16;
/// Blocked frequency ranges kept.
pub const MAX_BLOCK: usize = 4;
/// Receive ranges kept (the radio's tuner limits).
pub const MAX_RX: usize = 6;

/// An undecoded TSBK of the same manufacturer and opcode is reported
/// again only after this long.
pub const UNKNOWN_REPEAT_MS: u32 = 10_000;

/// Algorithm ID of an unencrypted call.
pub const ALGID_CLEAR: u8 = 0x80;

/// Why the radio is asked to tune.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TuneKind {
    /// A control channel (locked or being tried).
    Control,
    /// A voice channel for a call.
    Voice,
}

/// A tuning request.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Tune {
    /// Frequency in Hz.
    pub freq_hz: u32,
    /// What it is.
    pub kind: TuneKind,
    /// Talkgroup (voice only).
    pub tg: u16,
    /// Source unit (voice only, 0 when unknown).
    pub src: u32,
}

/// Something to show the operator.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// A grant was seen (first time for this talkgroup and channel lately).
    Grant {
        /// Talkgroup.
        tg: u16,
        /// Source (0 from a grant update).
        src: u32,
        /// Channel.
        channel: Channel,
        /// Frequency, 0 if unknown.
        freq_hz: u32,
        /// Service options.
        svc: u8,
    },
    /// An encrypted call was skipped.
    Encrypted {
        /// Talkgroup.
        tg: u16,
        /// Algorithm ID (0 when known only from the grant).
        algid: u8,
        /// Key ID.
        kid: u16,
    },
    /// A wanted call's channel has no identifier entry yet.
    NoFrequency {
        /// Talkgroup.
        tg: u16,
        /// Channel.
        channel: Channel,
    },
    /// A wanted call is on a Phase 2 (TDMA) channel, not supported.
    Phase2 {
        /// Talkgroup.
        tg: u16,
    },
    /// A wanted call is on a blocked frequency.
    Blocked {
        /// Talkgroup.
        tg: u16,
        /// Frequency.
        freq_hz: u32,
    },
    /// A wanted call is outside the radio's receive ranges.
    OutOfRange {
        /// Talkgroup.
        tg: u16,
        /// Frequency.
        freq_hz: u32,
    },
    /// Following a call.
    CallStart {
        /// Talkgroup.
        tg: u16,
        /// Voice frequency.
        freq_hz: u32,
    },
    /// The call ended or was lost; back to the control channel.
    CallEnd {
        /// Talkgroup.
        tg: u16,
        /// True if it ended by a terminator, false on a timeout.
        clean: bool,
    },
    /// A control channel was found.
    ControlFound {
        /// Frequency.
        freq_hz: u32,
        /// NAC.
        nac: u16,
    },
    /// The control channel was lost; hunting.
    ControlLost,
    /// Site identity changed.
    Site {
        /// WACN (0 until a network status is heard).
        wacn: u32,
        /// System ID.
        sysid: u16,
        /// RFSS ID.
        rfss: u8,
        /// Site ID.
        site: u8,
    },
    /// A TSBK this code does not decode, given raw.
    Unknown {
        /// The 12 bytes.
        bytes: [u8; 12],
    },
}

/// Timing settings, in milliseconds.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Times {
    /// Stay on the voice channel this long after a terminator.
    pub hang_ms: u32,
    /// Leave the voice channel when no voice frame has been heard for this long.
    pub voice_timeout_ms: u32,
    /// The control channel counts as lost after this long without a good TSBK.
    pub cc_lost_ms: u32,
    /// Time on each control channel while hunting.
    pub hunt_dwell_ms: u32,
    /// A grant update for a call just left is ignored for this long.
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

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct Tg {
    tg: u16,
    priority: u8,
    lockout: bool,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Mode {
    Idle,
    Hunt { idx: usize, since: u32 },
    Control { idx: usize, last_good: u32 },
    Voice(Call),
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct Call {
    cc_idx: usize,
    tg: u16,
    src: u32,
    channel: Channel,
    freq: u32,
    since: u32,
    last_voice: u32,
    heard: bool,
    ended_at: Option<u32>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct Recent {
    tg: u16,
    channel: Channel,
    at: u32,
    encrypted: bool,
}

/// Counters for the status screen.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    /// TSBKs with a good CRC.
    pub tsbk_ok: u32,
    /// TSBKs with a bad CRC.
    pub tsbk_bad: u32,
    /// Syncs whose NID failed.
    pub nid_bad: u32,
    /// Frames dropped for a wrong NAC.
    pub nac_wrong: u32,
    /// Calls followed.
    pub calls: u32,
    /// Encrypted calls skipped.
    pub encrypted: u32,
}

/// Site identity as heard.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SiteInfo {
    /// NAC of the control channel.
    pub nac: u16,
    /// WACN.
    pub wacn: u32,
    /// System ID.
    pub sysid: u16,
    /// RFSS ID.
    pub rfss: u8,
    /// Site ID.
    pub site: u8,
}

/// The follower.
pub struct Trunk {
    cc: [u32; MAX_CC],
    n_cc: usize,
    tgs: [Tg; MAX_TG],
    n_tg: usize,
    follow_unlisted: bool,
    nac_filter: u16,
    times: Times,
    blocked: [(u32, u32); MAX_BLOCK],
    n_blocked: usize,
    rx_range: [(u32, u32); MAX_RX],
    n_rx: usize,
    idens: [Option<Iden>; 16],
    mode: Mode,
    pending: Option<Tune>,
    events: [Option<Event>; MAX_EVENTS],
    ev_head: usize,
    ev_len: usize,
    recent: [Option<Recent>; 8],
    seen: [Option<Recent>; 16],
    counts: Counts,
    site: SiteInfo,
    drop_tsbk: bool,
    unknown: [Option<(u8, u8, u32)>; 8],
}

impl Default for Trunk {
    fn default() -> Self {
        Self::new()
    }
}

fn since(now: u32, t: u32) -> u32 {
    now.wrapping_sub(t)
}

impl Trunk {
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
            nac_filter: 0,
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
            idens: [None; 16],
            mode: Mode::Idle,
            pending: None,
            events: [None; MAX_EVENTS],
            ev_head: 0,
            ev_len: 0,
            recent: [None; 8],
            seen: [None; 16],
            counts: Counts {
                tsbk_ok: 0,
                tsbk_bad: 0,
                nid_bad: 0,
                nac_wrong: 0,
                calls: 0,
                encrypted: 0,
            },
            site: SiteInfo {
                nac: 0,
                wacn: 0,
                sysid: 0,
                rfss: 0,
                site: 0,
            },
            drop_tsbk: false,
            unknown: [None; 8],
        }
    }

    // ---- settings ----

    /// Remove all control channels (and stop).
    pub fn clear_control(&mut self) {
        self.n_cc = 0;
        self.mode = Mode::Idle;
    }

    /// Add a control channel frequency. False if the list is full, the
    /// frequency is 0, it is blocked, or it is outside the radio's
    /// receive ranges (when any have been set).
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

    /// Remove all talkgroups.
    pub fn clear_talkgroups(&mut self) {
        self.n_tg = 0;
    }

    /// Add or change a talkgroup: higher priority wins when two calls are
    /// granted at once; a locked-out group is never followed. False when
    /// the list is full.
    pub fn add_talkgroup(&mut self, tg: u16, priority: u8, lockout: bool) -> bool {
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

    /// Only accept frames with this NAC (0 = any).
    pub fn set_nac(&mut self, nac: u16) {
        self.nac_filter = nac & 0xFFF;
    }

    /// Change the times.
    pub fn set_times(&mut self, t: Times) {
        self.times = t;
    }

    /// Block one more frequency range (Hz, inclusive) from tuning. The
    /// default US cellular blocks cannot be removed. False when full.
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

    /// Remove all receive ranges (back to unrestricted: every frequency
    /// that is not blocked may be tuned). The blocked ranges are untouched.
    pub fn clear_rx_ranges(&mut self) {
        self.n_rx = 0;
    }

    /// Add one receive range (Hz, inclusive) the radio's tuner can reach.
    /// While the list is empty every frequency is in range; once a range
    /// is added only frequencies inside one of the ranges are tuned, so
    /// the firmware installs the radio's real ranges (e.g. the IC-705's
    /// 0.03..200 MHz and 400..470 MHz, which keeps 700/800 MHz grants off
    /// a radio that cannot reach them). This only narrows what is tuned:
    /// the blocked ranges are refused regardless. False when the list is
    /// full or the range is empty (`hi` below `lo`).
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

    /// True when `f` is within the radio's receive ranges (always true
    /// while no range has been set).
    pub fn in_rx_range(&self, f: u32) -> bool {
        self.n_rx == 0
            || self
                .rx_range
                .iter()
                .take(self.n_rx)
                .any(|&(a, b)| f >= a && f <= b)
    }

    /// True when `f` may be tuned: not blocked and within the receive
    /// ranges.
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
            kind: TuneKind::Control,
            tg: 0,
            src: 0,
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
            // full: the oldest is dropped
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

    /// Site identity.
    pub fn site(&self) -> SiteInfo {
        self.site
    }

    /// Identifier table entry.
    pub fn iden(&self, i: u8) -> Option<Iden> {
        self.idens.get(usize::from(i)).copied().flatten()
    }

    /// 0 idle, 1 hunting, 2 on the control channel, 3 on a call, 4 hang.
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

    /// The call being followed: (talkgroup, source, frequency).
    pub fn call(&self) -> Option<(u16, u32, u32)> {
        match self.mode {
            Mode::Voice(c) => Some((c.tg, c.src, c.freq)),
            _ => None,
        }
    }

    /// Frequency of a channel from the identifier table.
    pub fn channel_freq(&self, ch: Channel) -> Option<u32> {
        self.iden(ch.iden()).and_then(|i| i.freq(ch.number()))
    }

    /// Feed a frame from the receiver.
    pub fn on_frame(&mut self, f: Frame, now: u32) {
        match f {
            Frame::NidFail => {
                self.counts.nid_bad = self.counts.nid_bad.wrapping_add(1);
                self.drop_tsbk = true;
            }
            Frame::Nid { nac, duid: d, .. } => {
                // the TSBKs that follow belong to this NID
                self.drop_tsbk = self.nac_filter != 0 && nac != self.nac_filter;
                if self.drop_tsbk {
                    self.counts.nac_wrong = self.counts.nac_wrong.wrapping_add(1);
                    return;
                }
                if let Mode::Voice(mut c) = self.mode {
                    match d {
                        duid::HDU | duid::LDU1 | duid::LDU2 => {
                            if !c.heard {
                                c.heard = true;
                                self.counts.calls = self.counts.calls.wrapping_add(1);
                                self.event(Event::CallStart {
                                    tg: c.tg,
                                    freq_hz: c.freq,
                                });
                            }
                            c.last_voice = now;
                            c.ended_at = None;
                        }
                        duid::TDU | duid::TDULC if c.ended_at.is_none() => {
                            c.ended_at = Some(now);
                        }
                        _ => {}
                    }
                    self.mode = Mode::Voice(c);
                } else if d == duid::TSDU {
                    self.site.nac = nac;
                }
            }
            Frame::Tsbk { bytes, ok, .. } => {
                if self.drop_tsbk {
                    return;
                }
                if !ok {
                    self.counts.tsbk_bad = self.counts.tsbk_bad.wrapping_add(1);
                    return;
                }
                self.counts.tsbk_ok = self.counts.tsbk_ok.wrapping_add(1);
                self.on_tsbk(&bytes, now);
            }
        }
    }

    /// The voice decoder's encryption fields (from the header or LDU2).
    pub fn on_voice_algid(&mut self, algid: u8, kid: u16, now: u32) {
        if let Mode::Voice(c) = self.mode {
            if algid != ALGID_CLEAR {
                self.counts.encrypted = self.counts.encrypted.wrapping_add(1);
                self.event(Event::Encrypted {
                    tg: c.tg,
                    algid,
                    kid,
                });
                self.leave_call(c, now, false, true);
            }
        }
    }

    fn on_tsbk(&mut self, b: &[u8; 12], now: u32) {
        // A good TSBK while hunting locks the control channel.
        match self.mode {
            Mode::Hunt { idx, .. } => {
                self.mode = Mode::Control {
                    idx,
                    last_good: now,
                };
                self.event(Event::ControlFound {
                    freq_hz: self.cc_freq(idx),
                    nac: self.site.nac,
                });
            }
            Mode::Control { idx, .. } => {
                self.mode = Mode::Control {
                    idx,
                    last_good: now,
                };
            }
            Mode::Idle => {}
            Mode::Voice(_) => {
                // a control channel on the voice frequency: not ours to act on
                return;
            }
        }
        let t = tsbk::parse(b);
        match t {
            Tsbk::Iden(i) => {
                if let Some(s) = self.idens.get_mut(usize::from(i.iden & 15)) {
                    *s = Some(i);
                }
            }
            Tsbk::Network { wacn, sysid, .. } => {
                if self.site.wacn != wacn || self.site.sysid != sysid {
                    self.site.wacn = wacn;
                    self.site.sysid = sysid;
                    self.site_event();
                }
            }
            Tsbk::Rfss(s) => {
                if self.site.rfss != s.rfss
                    || self.site.site != s.site
                    || self.site.sysid != s.sysid
                {
                    self.site.rfss = s.rfss;
                    self.site.site = s.site;
                    self.site.sysid = s.sysid;
                    self.site_event();
                }
            }
            Tsbk::Adjacent(_) => {}
            Tsbk::Grant {
                svc,
                channel,
                group,
                source,
            } => self.grants(&[(svc, channel, group, source)], true, now),
            Tsbk::GrantUpdate { a, b } => {
                self.grants(&[(0, a.0, a.1, 0), (0, b.0, b.1, 0)], false, now)
            }
            Tsbk::GrantUpdateExplicit { svc, tx, group, .. } => {
                self.grants(&[(svc, tx, group, 0)], false, now)
            }
            Tsbk::Raw => self.unknown_event(b, now),
        }
    }

    /// Report a TSBK this code does not decode, once per manufacturer and
    /// opcode every [`UNKNOWN_REPEAT_MS`] (control channels repeat them).
    fn unknown_event(&mut self, b: &[u8; 12], now: u32) {
        let key = (tsbk::mfid(b), b[0] & 0x7F);
        let mut slot = 0usize;
        let mut age = 0u32;
        for (i, u) in self.unknown.iter_mut().enumerate() {
            match u {
                Some((m, o, at)) if (*m, *o) == key => {
                    if since(now, *at) < UNKNOWN_REPEAT_MS {
                        return;
                    }
                    *at = now;
                    self.event(Event::Unknown { bytes: *b });
                    return;
                }
                Some((_, _, at)) => {
                    if since(now, *at) > age {
                        age = since(now, *at);
                        slot = i;
                    }
                }
                None => {
                    age = u32::MAX;
                    slot = i;
                }
            }
        }
        if let Some(u) = self.unknown.get_mut(slot) {
            *u = Some((key.0, key.1, now));
        }
        self.event(Event::Unknown { bytes: *b });
    }

    fn site_event(&mut self) {
        self.event(Event::Site {
            wacn: self.site.wacn,
            sysid: self.site.sysid,
            rfss: self.site.rfss,
            site: self.site.site,
        });
    }

    fn tg_entry(&self, tg: u16) -> Option<Tg> {
        self.tgs
            .iter()
            .take(self.n_tg)
            .find(|t| t.tg == tg)
            .copied()
    }

    /// True (and remembered) the first time a (tg, channel) is seen lately.
    fn fresh(&mut self, tg: u16, channel: Channel, now: u32) -> bool {
        let win = self.times.recent_ms;
        for s in self.seen.iter_mut().flatten() {
            if s.tg == tg && s.channel == channel && since(now, s.at) < win {
                s.at = now;
                return false;
            }
        }
        // replace the oldest slot
        let mut best = 0usize;
        let mut age = 0u32;
        for (i, s) in self.seen.iter().enumerate() {
            let a = match s {
                None => u32::MAX,
                Some(r) => since(now, r.at),
            };
            if a > age {
                age = a;
                best = i;
            }
        }
        if let Some(s) = self.seen.get_mut(best) {
            *s = Some(Recent {
                tg,
                channel,
                at: now,
                encrypted: false,
            });
        }
        true
    }

    /// A call on this talkgroup and channel was left lately: Some(true)
    /// if it was left for being encrypted.
    fn recently_left(&self, tg: u16, channel: Channel, now: u32) -> Option<bool> {
        self.recent
            .iter()
            .flatten()
            .find(|r| r.tg == tg && r.channel == channel && since(now, r.at) < self.times.recent_ms)
            .map(|r| r.encrypted)
    }

    fn grants(&mut self, list: &[(u8, Channel, u16, u32)], fresh_grant: bool, now: u32) {
        let mut best: Option<(u8, u16, u32, Channel, u32)> = None;
        for &(svc, channel, tg, src) in list {
            if tg == 0 {
                continue;
            }
            let freq = self.channel_freq(channel);
            let new = self.fresh(tg, channel, now);
            if new {
                self.event(Event::Grant {
                    tg,
                    src,
                    channel,
                    freq_hz: freq.unwrap_or(0),
                    svc,
                });
            }
            let wanted = match self.tg_entry(tg) {
                Some(e) => (!e.lockout).then_some(e.priority),
                None => self.follow_unlisted.then_some(0),
            };
            let Some(prio) = wanted else { continue };
            if svc & tsbk::SVC_PROTECTED != 0 {
                // grant updates carry no service options: remember it
                self.remember(tg, channel, now, true);
                if new {
                    self.counts.encrypted = self.counts.encrypted.wrapping_add(1);
                    self.event(Event::Encrypted {
                        tg,
                        algid: 0,
                        kid: 0,
                    });
                }
                continue;
            }
            if self.iden(channel.iden()).map(|i| i.tdma).unwrap_or(false) {
                if new {
                    self.event(Event::Phase2 { tg });
                }
                continue;
            }
            let Some(f) = freq else {
                if new {
                    self.event(Event::NoFrequency { tg, channel });
                }
                continue;
            };
            if self.is_blocked(f) {
                if new {
                    self.event(Event::Blocked { tg, freq_hz: f });
                }
                continue;
            }
            if !self.in_rx_range(f) {
                if new {
                    self.event(Event::OutOfRange { tg, freq_hz: f });
                }
                continue;
            }
            match self.recently_left(tg, channel, now) {
                // left for encryption: skip it while it is still granted
                Some(true) => continue,
                // ended: only a new grant brings us back
                Some(false) if !fresh_grant => continue,
                _ => {}
            }
            if best.map(|b| prio > b.0).unwrap_or(true) {
                best = Some((prio, tg, src, channel, f));
            }
        }
        let Some((_, tg, src, channel, f)) = best else {
            return;
        };
        let Mode::Control { idx, .. } = self.mode else {
            return;
        };
        self.mode = Mode::Voice(Call {
            cc_idx: idx,
            tg,
            src,
            channel,
            freq: f,
            since: now,
            last_voice: now,
            heard: false,
            ended_at: None,
        });
        self.pending = Some(Tune {
            freq_hz: f,
            kind: TuneKind::Voice,
            tg,
            src,
        });
    }

    /// Note a call left (or refused for encryption) on this talkgroup and
    /// channel; an existing note for the same pair is refreshed.
    fn remember(&mut self, tg: u16, channel: Channel, now: u32, encrypted: bool) {
        let mut slot = 0usize;
        let mut age = 0u32;
        for (i, r) in self.recent.iter().enumerate() {
            let a = match r {
                Some(r) if r.tg == tg && r.channel == channel => u32::MAX,
                None => u32::MAX - 1,
                Some(r) => since(now, r.at),
            };
            if a > age {
                age = a;
                slot = i;
            }
        }
        if let Some(s) = self.recent.get_mut(slot) {
            *s = Some(Recent {
                tg,
                channel,
                at: now,
                encrypted,
            });
        }
    }

    fn leave_call(&mut self, c: Call, now: u32, clean: bool, encrypted: bool) {
        if !encrypted {
            self.event(Event::CallEnd { tg: c.tg, clean });
        }
        // remember it so repeated grant updates do not pull us straight back
        self.remember(c.tg, c.channel, now, encrypted);
        self.mode = Mode::Control {
            idx: c.cc_idx,
            last_good: now,
        };
        self.pending = Some(Tune {
            freq_hz: self.cc_freq(c.cc_idx),
            kind: TuneKind::Control,
            tg: 0,
            src: 0,
        });
    }

    /// Run the timers. Call often (every few tens of ms).
    pub fn poll(&mut self, now: u32) {
        match self.mode {
            Mode::Idle => {}
            Mode::Hunt { idx, since: t } => {
                if since(now, t) >= self.times.hunt_dwell_ms {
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
                if let Some(e) = c.ended_at {
                    if since(now, e) >= self.times.hang_ms {
                        self.leave_call(c, now, true, false);
                    }
                } else if since(now, c.last_voice) >= self.times.voice_timeout_ms {
                    self.leave_call(c, now, false, false);
                }
            }
        }
    }
}
