//! The superframe/slot follower: feed it the two-slot burst stream (through
//! [`crate::demod`] or directly) and it tracks both logical slots, descrambles
//! each burst, reads the DUID, decodes the SACCH/FACCH signalling into MAC
//! messages and hands voice frames to a [`crate::voice::VoiceSink`]. It
//! surfaces call events (start, update, end, encrypted) and the system
//! identity. Receive only; encrypted calls are flagged and their voice is
//! passed through marked encrypted, never decrypted.
//!
//! A superframe is twelve 180-dibit bursts (360 ms). The scrambler restarts
//! at the top of each superframe and runs burst to burst. The opening ISCH
//! of a burst is split across the burst boundary, so the follower keeps the
//! previous burst to assemble it.

use crate::burst::{self, DIBITS};
use crate::fec;
use crate::mac::{self, Mac};
use crate::scramble::Scrambler;
use crate::voice::{VoiceFrame, VoiceSink};

/// Bursts in a superframe.
pub const BURSTS: usize = crate::SUPERFRAME_BURSTS;

/// Which logical slot (0 or 1) a burst index maps to. Bursts 0..9 alternate
/// by their low bit; burst 10 is slot 1 and burst 11 is slot 0.
pub fn burst_slot(index: usize) -> u8 {
    match index {
        10 => 1,
        11 => 0,
        i => (i & 1) as u8,
    }
}

/// Events the follower surfaces for the screen.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// A call started on a slot.
    CallStart {
        slot: u8,
        group: u16,
        source: u32,
        encrypted: bool,
    },
    /// The talkgroup or source on a slot changed mid-call.
    CallUpdate { slot: u8, group: u16, source: u32 },
    /// A call ended.
    CallEnd { slot: u8, group: u16 },
    /// An encrypted call was seen (algorithm and key id).
    Encrypted {
        slot: u8,
        algid: u8,
        kid: u16,
        group: u16,
    },
    /// The system identity was learned.
    System { wacn: u32, sysid: u16, color: u16 },
}

#[derive(Clone, Copy, Default)]
struct Slot {
    active: bool,
    group: u16,
    source: u32,
    encrypted: bool,
}

const EVQ: usize = 16;

/// The follower.
pub struct Follow {
    scr: Scrambler,
    have_system: bool,
    wacn: u32,
    sysid: u16,
    color: u16,
    slots: [Slot; 2],
    have_prev: bool,
    prev: [u8; DIBITS],
    // event ring
    evq: [Event; EVQ],
    evq_head: usize,
    evq_len: usize,
    // counters
    pub sacch_ok: u32,
    pub facch_ok: u32,
    pub crc_bad: u32,
    pub rs_bad: u32,
    pub voice_frames: u32,
}

impl Default for Follow {
    fn default() -> Self {
        Self::new()
    }
}

impl Follow {
    /// A follower that does not yet know the system (so it cannot descramble
    /// until [`Self::set_system`] is called or a network-status MAC is read).
    pub const fn new() -> Self {
        Follow {
            scr: Scrambler::new(0, 0, 0),
            have_system: false,
            wacn: 0,
            sysid: 0,
            color: 0,
            slots: [Slot {
                active: false,
                group: 0,
                source: 0,
                encrypted: false,
            }; 2],
            have_prev: false,
            prev: [0; DIBITS],
            evq: [Event::CallEnd { slot: 0, group: 0 }; EVQ],
            evq_head: 0,
            evq_len: 0,
            voice_frames: 0,
            sacch_ok: 0,
            facch_ok: 0,
            crc_bad: 0,
            rs_bad: 0,
        }
    }

    /// Set the system identity (from the Phase 1 control channel that
    /// granted the TDMA channel, or a network-status MAC). Needed to
    /// descramble.
    pub fn set_system(&mut self, wacn: u32, sysid: u16, color: u16) {
        self.wacn = wacn;
        self.sysid = sysid;
        self.color = color;
        self.scr = Scrambler::new(wacn, sysid, color);
        self.have_system = true;
    }

    fn push_event(&mut self, e: Event) {
        if self.evq_len < EVQ {
            let i = (self.evq_head + self.evq_len) % EVQ;
            self.evq[i] = e;
            self.evq_len += 1;
        } else {
            // drop the oldest
            self.evq[self.evq_head] = e;
            self.evq_head = (self.evq_head + 1) % EVQ;
        }
    }

    /// The learned system identity: (known, wacn, sysid, color).
    pub fn system(&self) -> (bool, u32, u16, u16) {
        (self.have_system, self.wacn, self.sysid, self.color)
    }

    /// Next event, or `None`.
    pub fn next_event(&mut self) -> Option<Event> {
        if self.evq_len == 0 {
            return None;
        }
        let e = self.evq[self.evq_head];
        self.evq_head = (self.evq_head + 1) % EVQ;
        self.evq_len -= 1;
        Some(e)
    }

    /// Process one aligned superframe: twelve consecutive 180-dibit bursts,
    /// burst 0 first. Voice frames go to `sink`.
    pub fn on_superframe<S: VoiceSink>(&mut self, bursts: &[[u8; DIBITS]; BURSTS], sink: &mut S) {
        self.scr.restart();
        for (index, b) in bursts.iter().enumerate() {
            self.on_burst_internal(b, index, sink);
        }
    }

    fn on_burst_internal<S: VoiceSink>(&mut self, raw: &[u8; DIBITS], index: usize, sink: &mut S) {
        let slot = burst_slot(index);

        // Opening ISCH (unscrambled), assembled from the previous burst tail.
        if self.have_prev {
            // Assembled and decoded on a radio to confirm superframe
            // alignment; with on_superframe the indices are already known.
            let field = burst::isch_field(&self.prev, raw);
            let _ = fec::isch_decode(field);
        }

        // DUID is unscrambled; read it to learn the burst type first.
        let Some(duid) = burst::duid(raw) else {
            // advance the scrambler past this burst anyway to stay aligned
            self.consume_scrambler();
            self.save_prev(raw);
            return;
        };
        let is_facch = duid == fec::duid::FACCH;

        // Descramble a working copy (ISCH/DUID/sync left alone).
        let mut work = *raw;
        if self.have_system {
            burst::descramble(&mut work, &mut self.scr, is_facch);
        } else {
            self.consume_scrambler_facch(is_facch);
        }

        match duid {
            d if d == fec::duid::SACCH || d == fec::duid::FACCH => {
                let pdu = burst::decode_signalling(&work, is_facch);
                if !pdu.rs_ok {
                    self.rs_bad = self.rs_bad.saturating_add(1);
                    return self.save_prev(raw);
                }
                if !pdu.crc_ok {
                    self.crc_bad = self.crc_bad.saturating_add(1);
                    return self.save_prev(raw);
                }
                if is_facch {
                    self.facch_ok = self.facch_ok.saturating_add(1);
                } else {
                    self.sacch_ok = self.sacch_ok.saturating_add(1);
                }
                let mut msgs = [Mac::Other { opcode: 0 }; 4];
                let n = mac::parse(&pdu.bits[..pdu.len], &mut msgs);
                for m in msgs.iter().take(n) {
                    self.on_mac(slot, *m);
                }
            }
            d if d == fec::duid::VOICE_4V || d == fec::duid::VOICE_2V => {
                // Only forward voice while a call is established on this slot
                // by the CRC-protected signalling; voice frames carry no
                // integrity check of their own, so this is what keeps noise
                // from producing phantom audio.
                if !self.slots[slot as usize].active {
                    return self.save_prev(raw);
                }
                let frames = if d == fec::duid::VOICE_4V { 4 } else { 2 };
                let enc = self.slots[slot as usize].encrypted;
                for i in 0..frames {
                    let vf = VoiceFrame {
                        bits: burst::voice_frame(&work, i),
                        slot,
                        encrypted: enc,
                    };
                    sink.frame(&vf);
                    self.voice_frames = self.voice_frames.saturating_add(1);
                }
            }
            _ => {}
        }
        self.save_prev(raw);
    }

    fn save_prev(&mut self, raw: &[u8; DIBITS]) {
        self.prev = *raw;
        self.have_prev = true;
    }

    fn consume_scrambler(&mut self) {
        self.scr.skip(crate::scramble::BURST_SCRAMBLE_BITS);
    }
    fn consume_scrambler_facch(&mut self, _is_facch: bool) {
        self.scr.skip(crate::scramble::BURST_SCRAMBLE_BITS);
    }

    fn on_mac(&mut self, slot: u8, m: Mac) {
        let si = (slot & 1) as usize;
        match m {
            Mac::Ptt {
                algid,
                kid,
                source,
                group,
            } => {
                let encrypted = algid != mac::ALGID_CLEAR;
                self.slots[si] = Slot {
                    active: true,
                    group,
                    source,
                    encrypted,
                };
                self.push_event(Event::CallStart {
                    slot,
                    group,
                    source,
                    encrypted,
                });
                if encrypted {
                    self.push_event(Event::Encrypted {
                        slot,
                        algid,
                        kid,
                        group,
                    });
                }
            }
            Mac::GroupVoice { svc, group, source } => {
                let encrypted = Mac::protected(svc);
                if !self.slots[si].active {
                    self.slots[si] = Slot {
                        active: true,
                        group,
                        source,
                        encrypted,
                    };
                    self.push_event(Event::CallStart {
                        slot,
                        group,
                        source,
                        encrypted,
                    });
                    if encrypted {
                        self.push_event(Event::Encrypted {
                            slot,
                            algid: 0,
                            kid: 0,
                            group,
                        });
                    }
                } else if self.slots[si].group != group || self.slots[si].source != source {
                    self.slots[si].group = group;
                    self.slots[si].source = source;
                    self.push_event(Event::CallUpdate {
                        slot,
                        group,
                        source,
                    });
                }
            }
            Mac::EndPtt { group, .. } => {
                if self.slots[si].active {
                    let g = if group != 0 {
                        group
                    } else {
                        self.slots[si].group
                    };
                    self.slots[si].active = false;
                    self.push_event(Event::CallEnd { slot, group: g });
                }
            }
            Mac::NetStatus { wacn, sysid, color } => {
                if !self.have_system || self.wacn != wacn || self.sysid != sysid {
                    self.set_system(wacn, sysid, color);
                }
                self.push_event(Event::System { wacn, sysid, color });
            }
            Mac::UnitVoice { .. } | Mac::Other { .. } => {}
        }
    }
}
