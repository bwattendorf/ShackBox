//! A receive-only NXDN Type-C trunk follower: RCCH control-channel messages
//! in, a generic [`trunkfollow::Follow`] driving the radio.
//!
//! Receive only. Nothing here keys or transmits. NXDN is single-slot FDMA, so
//! no timeslot is carried (the follower's `slot` is 0). A grant whose cipher
//! field is set is reported and skipped; the voice channel's own encryption
//! indicator also leaves the call through [`NxdnTrunk::voice_encrypted`]. Data
//! grants are observed, not followed. Every voice frequency is gated by the
//! follower's blocked and receive ranges.

use crate::rcch::{self, Rcch};
use trunkfollow::{Follow, Plan};

/// Counters for the status screen.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct NxdnCounts {
    /// RCCH messages with a good CRC.
    pub msg_ok: u32,
    /// RCCH messages with a bad CRC.
    pub msg_bad: u32,
    /// Voice grants seen.
    pub grants: u32,
    /// Data grants seen (observed, never followed).
    pub data_grants: u32,
}

/// The NXDN Type-C follower.
pub struct NxdnTrunk {
    follow: Follow,
    plan: Plan,
    counts: NxdnCounts,
    site: u16,
    crc_init: u16,
}

impl Default for NxdnTrunk {
    fn default() -> Self {
        Self::new()
    }
}

impl NxdnTrunk {
    /// Empty: no control channels, no talkgroups, no plan, cellular blocked.
    pub const fn new() -> Self {
        Self {
            follow: Follow::new(),
            plan: Plan::new(),
            counts: NxdnCounts {
                msg_ok: 0,
                msg_bad: 0,
                grants: 0,
                data_grants: 0,
            },
            site: 0,
            crc_init: 0xFFFF,
        }
    }

    /// The follower (control list, talkgroups, ranges, timers, running state).
    pub fn follow(&mut self) -> &mut Follow {
        &mut self.follow
    }

    /// The channel plan (channel number to frequency).
    pub fn plan(&mut self) -> &mut Plan {
        &mut self.plan
    }

    /// Use a different RCCH CRC initial value (see [`crate::crc`]); the
    /// firmware sets this after a radio capture. Default 0xFFFF.
    pub fn set_crc_init(&mut self, init: u16) {
        self.crc_init = init;
    }

    /// Counters.
    pub fn counts(&self) -> NxdnCounts {
        self.counts
    }

    /// The last site id heard (0 until a SITE_INFO).
    pub fn site(&self) -> u16 {
        self.site
    }

    /// A raw 11-byte RCCH message from the control-channel decoder (after its
    /// FEC). The CRC is checked here; a bad CRC is counted and ignored.
    pub fn on_rcch(&mut self, bytes: &[u8; 11], now: u32) {
        if !crate::crc::check_with(bytes, self.crc_init) {
            self.counts.msg_bad = self.counts.msg_bad.wrapping_add(1);
            return;
        }
        self.counts.msg_ok = self.counts.msg_ok.wrapping_add(1);
        self.follow.cc_activity(now);
        match rcch::parse(bytes) {
            Rcch::SiteInfo { site } => {
                if site != 0 {
                    self.site = site;
                }
            }
            Rcch::VoiceGrant {
                dest,
                source,
                channel,
                group: _,
                encrypted,
            } => {
                self.counts.grants = self.counts.grants.wrapping_add(1);
                let freq = self.plan.freq(u32::from(channel)).unwrap_or(0);
                self.follow.grant(
                    now,
                    u32::from(dest),
                    u32::from(source),
                    freq,
                    u32::from(channel),
                    0, // single-slot FDMA
                    encrypted,
                );
            }
            Rcch::DataGrant { .. } => {
                self.counts.data_grants = self.counts.data_grants.wrapping_add(1);
            }
            Rcch::SrvInfo | Rcch::Signalling | Rcch::Other { .. } => {}
        }
    }

    /// A voice frame was heard on the traffic channel.
    pub fn on_voice(&mut self, now: u32) {
        self.follow.voice(now);
    }

    /// The transmission ended (end-of-transmission): begin the hang time.
    pub fn on_terminator(&mut self, now: u32) {
        self.follow.voice_end(now);
    }

    /// The traffic channel's signalling says the call is encrypted: leave it.
    pub fn voice_encrypted(&mut self, now: u32) {
        self.follow.voice_encrypted(now);
    }

    /// Advance the timers (pass a monotonic millisecond clock).
    pub fn poll(&mut self, now: u32) {
        self.follow.poll(now);
    }
}
