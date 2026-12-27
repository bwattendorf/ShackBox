//! A receive-only DMR Tier III trunk follower: control-channel CSBKs in, a
//! generic [`trunkfollow::Follow`] driving the radio. The protocol layer (this
//! crate) turns CSBKs and voice-channel state into the follower's calls; the
//! follower decides what to tune.
//!
//! Receive only. Nothing here keys or transmits. Encrypted calls are left to
//! the voice decoder: a DMR grant carries no privacy bit (it lives in the
//! voice channel's embedded Link Control), so the firmware calls
//! [`DmrTrunk::voice_encrypted`] when its `dmr_lc_privacy` reports a protected
//! call, and the follower leaves at once. Data grants are observed, not
//! followed. Every voice frequency is gated by the follower's blocked and
//! receive ranges.

use crate::csbk::{self, Csbk, GrantKind};
use trunkfollow::{Follow, Plan};

/// Counters for the status screen (the follower keeps the rest).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct DmrCounts {
    /// CSBKs with a good CRC.
    pub csbk_ok: u32,
    /// CSBKs with a bad CRC.
    pub csbk_bad: u32,
    /// Voice grants seen (any talkgroup).
    pub grants: u32,
    /// Data grants seen (observed, never followed).
    pub data_grants: u32,
}

/// The DMR Tier III follower.
pub struct DmrTrunk {
    follow: Follow,
    plan: Plan,
    counts: DmrCounts,
    sysid: u16,
    crc_mask: u16,
}

impl Default for DmrTrunk {
    fn default() -> Self {
        Self::new()
    }
}

impl DmrTrunk {
    /// Empty: no control channels, no talkgroups, no plan, cellular blocked.
    pub const fn new() -> Self {
        Self {
            follow: Follow::new(),
            plan: Plan::new(),
            counts: DmrCounts {
                csbk_ok: 0,
                csbk_bad: 0,
                grants: 0,
                data_grants: 0,
            },
            sysid: 0,
            crc_mask: crate::crc::MASK_CSBK,
        }
    }

    /// The follower (for the control-channel list, talkgroups, ranges, timers
    /// and running state; see [`trunkfollow::Follow`]).
    pub fn follow(&mut self) -> &mut Follow {
        &mut self.follow
    }

    /// The channel plan (logical channel number to frequency).
    pub fn plan(&mut self) -> &mut Plan {
        &mut self.plan
    }

    /// Use the alternative CSBK CRC mask (see [`crate::crc`]). Default is the
    /// common value; the firmware switches this after a radio capture.
    pub fn set_crc_mask(&mut self, mask: u16) {
        self.crc_mask = mask;
    }

    /// Counters.
    pub fn counts(&self) -> DmrCounts {
        self.counts
    }

    /// The last system identity code heard (0 until an Aloha/Broadcast).
    pub fn sysid(&self) -> u16 {
        self.sysid
    }

    /// A raw 12-byte CSBK from the control-channel decoder (after BPTC). The
    /// CRC is checked here; a bad CRC is counted and ignored.
    pub fn on_csbk(&mut self, bytes: &[u8; 12], now: u32) {
        if !crate::crc::check_with(bytes, self.crc_mask) {
            self.counts.csbk_bad = self.counts.csbk_bad.wrapping_add(1);
            return;
        }
        self.counts.csbk_ok = self.counts.csbk_ok.wrapping_add(1);
        // Any good CSBK is control-channel activity.
        self.follow.cc_activity(now);
        match csbk::parse(bytes) {
            Csbk::Aloha { sysid } => {
                if sysid != 0 {
                    self.sysid = sysid;
                }
            }
            Csbk::Broadcast { sysid, .. } => {
                if sysid != 0 {
                    self.sysid = sysid;
                }
            }
            Csbk::Grant {
                kind,
                lpcn,
                slot,
                target,
                source,
            } => {
                if kind.is_voice() {
                    self.counts.grants = self.counts.grants.wrapping_add(1);
                    let freq = self.plan.freq(u32::from(lpcn)).unwrap_or(0);
                    // A DMR grant has no privacy bit; encryption is found on
                    // the voice channel, so `encrypted` is false here.
                    self.follow
                        .grant(now, target, source, freq, u32::from(lpcn), slot, false);
                    let _ = kind; // GroupVoice/BroadcastVoice/PrivateVoice all followed
                } else if matches!(kind, GrantKind::GroupData | GrantKind::PrivateData) {
                    self.counts.data_grants = self.counts.data_grants.wrapping_add(1);
                }
            }
            Csbk::Clear | Csbk::Preamble | Csbk::Other { .. } => {}
        }
    }

    /// A voice frame was heard on the payload channel (the follower counts the
    /// call and cancels any hang).
    pub fn on_voice(&mut self, now: u32) {
        self.follow.voice(now);
    }

    /// A terminator was heard: begin the hang time.
    pub fn on_terminator(&mut self, now: u32) {
        self.follow.voice_end(now);
    }

    /// The voice channel's Link Control says the call is encrypted (the
    /// privacy bit of the service options): leave it at once.
    pub fn voice_encrypted(&mut self, now: u32) {
        self.follow.voice_encrypted(now);
    }

    /// Advance the timers (pass a monotonic millisecond clock).
    pub fn poll(&mut self, now: u32) {
        self.follow.poll(now);
    }
}
