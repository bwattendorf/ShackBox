//! MAC PDU parsing: the signalling a follower needs out of the SACCH and
//! FACCH PDUs, chiefly who is talking (talkgroup and source unit), when a
//! call starts and ends, whether it is encrypted, and the system identity.
//!
//! The outer MAC opcode values and the field *widths* (service options 8,
//! group 16, source 24, ALGID 8, KID 16, WACN 20, system ID 12, colour code
//! 12) are the P25 values used throughout the air interface and shared with
//! Phase 1. The exact MAC vPDU octet framing in TIA-102.BBAC is **not**
//! public to us, so the octet offsets here are a self-consistent model
//! aligned to those widths (see `docs/cloud/p25-phase2.md`); the test
//! encoder builds PDUs the same way. A build with the standard adjusts the
//! offsets here without changing the follower.

/// Outer MAC PDU opcodes (6-bit).
pub mod op {
    /// Push-to-talk: a call begins; carries ALGID/KID/source/group.
    pub const PTT: u8 = 1;
    /// End push-to-talk: the call ends.
    pub const END_PTT: u8 = 2;
    /// Idle.
    pub const IDLE: u8 = 3;
    /// Active: carries embedded messages during a call.
    pub const ACTIVE: u8 = 4;
    /// Hangtime: carries embedded messages after a transmission.
    pub const HANGTIME: u8 = 6;
}

/// Embedded MAC message opcodes (inside IDLE/ACTIVE/HANGTIME).
pub mod msg {
    /// Group voice channel user (two forms).
    pub const GROUP_VOICE: u8 = 0x01;
    pub const GROUP_VOICE_B: u8 = 0x21;
    /// Unit-to-unit voice channel user.
    pub const UNIT_VOICE: u8 = 0x02;
    pub const UNIT_VOICE_B: u8 = 0x22;
    /// Network status broadcast.
    pub const NET_STATUS: u8 = 0x7B;
    pub const NET_STATUS_B: u8 = 0xFB;
}

/// The clear (unencrypted) algorithm ID.
pub const ALGID_CLEAR: u8 = 0x80;

/// A parsed MAC message of interest.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mac {
    /// A call began. `algid` other than [`ALGID_CLEAR`] means encrypted.
    Ptt {
        algid: u8,
        kid: u16,
        source: u32,
        group: u16,
    },
    /// A call ended (source all ones ends the whole group call).
    EndPtt { color: u16, source: u32, group: u16 },
    /// Group voice channel user: who is on the slot now.
    GroupVoice { svc: u8, group: u16, source: u32 },
    /// Unit-to-unit voice channel user.
    UnitVoice { svc: u8, dest: u32, source: u32 },
    /// Network status: the system identity (and the scrambler seed parts).
    NetStatus { wacn: u32, sysid: u16, color: u16 },
    /// A carried-but-not-parsed or unknown opcode.
    Other { opcode: u8 },
}

impl Mac {
    /// Service-options emergency bit, where present.
    pub fn emergency(svc: u8) -> bool {
        svc & 0x80 != 0
    }
    /// Service-options protected (encrypted) bit, where present.
    pub fn protected(svc: u8) -> bool {
        svc & 0x40 != 0
    }
}

/// Read bits MSB-first from a 0/1 bit slice.
struct Bits<'a> {
    b: &'a [u8],
    i: usize,
}
impl<'a> Bits<'a> {
    fn new(b: &'a [u8]) -> Self {
        Bits { b, i: 0 }
    }
    fn get(&mut self, n: usize) -> u32 {
        let mut v = 0u32;
        for _ in 0..n {
            let bit = if self.i < self.b.len() {
                u32::from(self.b[self.i] & 1)
            } else {
                0
            };
            v = (v << 1) | bit;
            self.i += 1;
        }
        v
    }
    fn remaining(&self) -> usize {
        self.b.len().saturating_sub(self.i)
    }
}

/// Parse a signalling PDU's bits into at most `out.len()` MAC messages;
/// returns how many were written. PTT/END_PTT yield one; IDLE/ACTIVE/
/// HANGTIME yield their embedded messages.
pub fn parse(pdu_bits: &[u8], out: &mut [Mac]) -> usize {
    if out.is_empty() {
        return 0;
    }
    let mut r = Bits::new(pdu_bits);
    let opcode = (r.get(8) & 0x3F) as u8;
    let mut n = 0usize;
    match opcode {
        x if x == op::PTT => {
            let algid = r.get(8) as u8;
            let kid = r.get(16) as u16;
            let source = r.get(24);
            let group = r.get(16) as u16;
            out[0] = Mac::Ptt {
                algid,
                kid,
                source,
                group,
            };
            n = 1;
        }
        x if x == op::END_PTT => {
            let color = (r.get(12) & 0xFFF) as u16;
            let source = r.get(24);
            let group = r.get(16) as u16;
            out[0] = Mac::EndPtt {
                color,
                source,
                group,
            };
            n = 1;
        }
        x if x == op::IDLE || x == op::ACTIVE || x == op::HANGTIME => {
            while n < out.len() && r.remaining() >= 8 {
                let m = r.get(8) as u8;
                if m == 0 {
                    break; // null/padding opcode ends the list
                }
                let parsed = parse_embedded(m, &mut r);
                out[n] = parsed;
                n += 1;
                if matches!(parsed, Mac::Other { .. }) {
                    break; // unknown length: cannot keep a cursor safely
                }
            }
        }
        _ => {
            out[0] = Mac::Other { opcode };
            n = 1;
        }
    }
    n
}

fn parse_embedded(m: u8, r: &mut Bits) -> Mac {
    match m {
        msg::GROUP_VOICE | msg::GROUP_VOICE_B => {
            let svc = r.get(8) as u8;
            let group = r.get(16) as u16;
            let source = r.get(24);
            Mac::GroupVoice { svc, group, source }
        }
        msg::UNIT_VOICE | msg::UNIT_VOICE_B => {
            let svc = r.get(8) as u8;
            let dest = r.get(24);
            let source = r.get(24);
            Mac::UnitVoice { svc, dest, source }
        }
        msg::NET_STATUS | msg::NET_STATUS_B => {
            let wacn = r.get(20);
            let sysid = (r.get(12) & 0xFFF) as u16;
            let color = (r.get(12) & 0xFFF) as u16;
            Mac::NetStatus { wacn, sysid, color }
        }
        _ => Mac::Other { opcode: m },
    }
}
