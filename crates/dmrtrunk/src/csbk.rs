//! DMR Tier III CSBK (Control Signalling BlocK) parsing, receive side.
//!
//! A CSBK is 96 bits (12 bytes), the first bit on the air the MSB of byte 0:
//!
//! ```text
//! byte 0:  LB(1) PF(1) CSBKO(6)
//! byte 1:  FID(8)
//! bytes 2..=9: 64-bit payload, opcode specific
//! bytes 10..=11: CRC (checked in `crate::crc`)
//! ```
//!
//! Only the messages a receive-only follower needs are decoded; anything
//! else is returned raw. Nothing here keys or transmits.
//!
//! Sources (see `docs/PROVENANCE.md`): the CSBK opcode values and the common
//! grant layout from the public documentation page
//! gophertrunk.org/reference/dmr-csbk-payloads/ and the deep-dive
//! gophertrunk.org/blog/deep-dives/dmr-end-to-end-08-tier3-trunking/ (read
//! 2026-12-26), which cite ETSI TS 102 361-4 clause 7. The CSBK header layout
//! (LB/PF/CSBKO, FID) is from ETSI TS 102 361-1. No trunking decoder source
//! (OP25, SDRTrunk, DSD, trunk-recorder, GopherTrunk) was read; only those
//! documentation pages. Fields the pages do not pin down (the C_ALOHA system
//! identity octet, the C_BCAST sub-field widths) are read where documented
//! and flagged `MODELLED` in comments and in the cloud doc.

/// CSBK opcodes (CSBKO) with the standard FID 0x00 (ETSI TS 102 361-4 §7).
pub mod op {
    /// Random access / registration aloha on the TSCC.
    pub const C_ALOHA: u8 = 0x19;
    /// Ahoy (a request to a MS).
    pub const C_AHOY: u8 = 0x1C;
    /// Acknowledge a vote/attach.
    pub const C_ACKVIT: u8 = 0x1E;
    /// Random access grant for a service request.
    pub const C_RAND: u8 = 0x1F;
    /// Acknowledge downlink.
    pub const C_ACKD: u8 = 0x20;
    /// Acknowledge uplink.
    pub const C_ACKU: u8 = 0x21;
    /// Negative acknowledge.
    pub const C_NACK: u8 = 0x26;
    /// Broadcast (announcement/withdraw and site parameters).
    pub const C_BCAST: u8 = 0x28;
    /// Maintenance.
    pub const P_MAINT: u8 = 0x2A;
    /// Clear: move a MS off a payload channel back to the TSCC.
    pub const P_CLEAR: u8 = 0x2E;
    /// Protect.
    pub const P_PROTECT: u8 = 0x2F;
    /// Private voice channel grant.
    pub const PV_GRANT: u8 = 0x30;
    /// Talkgroup (group) voice channel grant.
    pub const TV_GRANT: u8 = 0x31;
    /// Broadcast talkgroup voice channel grant.
    pub const BTV_GRANT: u8 = 0x32;
    /// Private data channel grant.
    pub const PD_GRANT: u8 = 0x33;
    /// Talkgroup data channel grant.
    pub const TD_GRANT: u8 = 0x34;
    /// Move a MS to another TSCC.
    pub const C_MOVE: u8 = 0x39;
    /// CSBK preamble (a count of blocks to follow).
    pub const PREAMBLE: u8 = 0x3D;
}

/// The kind of channel grant.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum GrantKind {
    /// Group (talkgroup) voice — followed to listen.
    GroupVoice,
    /// Broadcast group voice — followed to listen.
    BroadcastVoice,
    /// Private (unit-to-unit) voice — followed to listen.
    PrivateVoice,
    /// Group data — observed, not followed.
    GroupData,
    /// Private data — observed, not followed.
    PrivateData,
}

impl GrantKind {
    /// Whether this grant carries voice a listener would follow.
    pub fn is_voice(self) -> bool {
        matches!(
            self,
            GrantKind::GroupVoice | GrantKind::BroadcastVoice | GrantKind::PrivateVoice
        )
    }
}

/// A decoded CSBK (the ones a follower acts on; others are [`Csbk::Other`]).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Csbk {
    /// Random-access aloha: confirms a live TSCC. `sysid` is the 16-bit
    /// system identity code (MODELLED octet, see the module note).
    Aloha {
        /// System identity code (net + site), 16 bits.
        sysid: u16,
    },
    /// A channel grant.
    Grant {
        /// What kind of call.
        kind: GrantKind,
        /// Logical physical channel number (12 bits).
        lpcn: u16,
        /// Timeslot: 1 (TS1) or 2 (TS2).
        slot: u8,
        /// Target address (talkgroup for a group call, unit for a private).
        target: u32,
        /// Source unit address (0 if the field is absent).
        source: u32,
    },
    /// Broadcast / announcement. `anncd_type` is the 5-bit announcement type
    /// (0 Ann/Withdraw TSCC, 5 channel/frequency relationship, 6 adjacent
    /// site, 7 general site parameters; MODELLED widths beyond the type).
    Broadcast {
        /// The 5-bit announcement type.
        anncd_type: u8,
        /// System identity code if the sub-type carries one (0 otherwise).
        sysid: u16,
    },
    /// Clear: a payload channel is being released.
    Clear,
    /// A CSBK preamble.
    Preamble,
    /// Anything else, given raw with its opcode and FID.
    Other {
        /// CSBKO (6 bits).
        csbko: u8,
        /// Feature set ID.
        fid: u8,
        /// The 12 bytes as received.
        bytes: [u8; 12],
    },
}

/// Read `n` bits starting at bit `off` (bit 0 = MSB of byte 0) as a u32.
fn bits(b: &[u8], off: usize, n: usize) -> u32 {
    let mut v: u32 = 0;
    for i in 0..n {
        let p = off + i;
        let byte = b.get(p >> 3).copied().unwrap_or(0);
        let bit = (byte >> (7 - (p & 7))) & 1;
        v = (v << 1) | u32::from(bit);
    }
    v
}

/// The CSBKO (6 bits) of a CSBK.
pub fn csbko(b: &[u8]) -> u8 {
    b.first().copied().unwrap_or(0) & 0x3F
}

/// The FID (byte 1).
pub fn fid(b: &[u8]) -> u8 {
    b.get(1).copied().unwrap_or(0)
}

/// Parse a 12-byte CSBK whose CRC has already been checked. The CRC is not
/// re-checked here; use [`crate::crc::check`] first.
pub fn parse(b: &[u8; 12]) -> Csbk {
    let o = csbko(b);
    let f = fid(b);
    // Only the standard feature set is decoded; a manufacturer FID is raw.
    if f != 0x00 {
        return Csbk::Other {
            csbko: o,
            fid: f,
            bytes: *b,
        };
    }
    // The 64-bit payload starts at bit 16 (byte 2). Payload-relative bit 0 is
    // air bit 16.
    const P: usize = 16;
    match o {
        op::TV_GRANT | op::PV_GRANT | op::BTV_GRANT | op::TD_GRANT | op::PD_GRANT => {
            let kind = match o {
                op::TV_GRANT => GrantKind::GroupVoice,
                op::BTV_GRANT => GrantKind::BroadcastVoice,
                op::PV_GRANT => GrantKind::PrivateVoice,
                op::TD_GRANT => GrantKind::GroupData,
                _ => GrantKind::PrivateData,
            };
            let lpcn = bits(b, P, 12) as u16;
            let slot = if bits(b, P + 12, 1) == 0 { 1 } else { 2 };
            // Target address octets 2..=4 of the payload (air bytes 4..=6),
            // source octets 5..=7 (air bytes 7..=9).
            let target = bits(b, P + 16, 24);
            let source = bits(b, P + 40, 24);
            Csbk::Grant {
                kind,
                lpcn,
                slot,
                target,
                source,
            }
        }
        op::C_ALOHA => {
            // MODELLED: the system identity code is 16 bits; public pages
            // disagree whether it is at payload octets 2..=3 or 3..=4. We take
            // octets 3..=4 (air bytes 5..=6); a radio capture can correct the
            // offset without changing the logic.
            let sysid = bits(b, P + 24, 16) as u16;
            Csbk::Aloha { sysid }
        }
        op::C_BCAST => {
            let anncd_type = bits(b, P, 5) as u8;
            // A 16-bit system identity code sits in payload octets 3..=4 for
            // the site-bearing sub-types (air bytes 5..=6). MODELLED offset.
            let sysid = bits(b, P + 24, 16) as u16;
            Csbk::Broadcast { anncd_type, sysid }
        }
        op::P_CLEAR => Csbk::Clear,
        op::PREAMBLE => Csbk::Preamble,
        _ => Csbk::Other {
            csbko: o,
            fid: f,
            bytes: *b,
        },
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn put_bits(b: &mut [u8; 12], off: usize, n: usize, v: u32) {
        for i in 0..n {
            let p = off + i;
            let bit = ((v >> (n - 1 - i)) & 1) as u8;
            let idx = p >> 3;
            let mask = 1u8 << (7 - (p & 7));
            if let Some(byte) = b.get_mut(idx) {
                if bit != 0 {
                    *byte |= mask;
                } else {
                    *byte &= !mask;
                }
            }
        }
    }

    fn header(b: &mut [u8; 12], csbko: u8, fid: u8) {
        b[0] = csbko & 0x3F; // LB=0, PF=0
        b[1] = fid;
    }

    #[test]
    fn group_voice_grant() {
        let mut b = [0u8; 12];
        header(&mut b, op::TV_GRANT, 0);
        const P: usize = 16;
        put_bits(&mut b, P, 12, 1234); // LPCN
        put_bits(&mut b, P + 12, 1, 1); // TS2
        put_bits(&mut b, P + 16, 24, 9001); // talkgroup
        put_bits(&mut b, P + 40, 24, 42); // source
        match parse(&b) {
            Csbk::Grant {
                kind,
                lpcn,
                slot,
                target,
                source,
            } => {
                assert_eq!(kind, GrantKind::GroupVoice);
                assert!(kind.is_voice());
                assert_eq!(lpcn, 1234);
                assert_eq!(slot, 2);
                assert_eq!(target, 9001);
                assert_eq!(source, 42);
            }
            other => panic!("expected grant, got {other:?}"),
        }
    }

    #[test]
    fn private_voice_and_data_grants() {
        let mut b = [0u8; 12];
        header(&mut b, op::PV_GRANT, 0);
        put_bits(&mut b, 16 + 12, 1, 0); // TS1
        assert!(matches!(
            parse(&b),
            Csbk::Grant {
                kind: GrantKind::PrivateVoice,
                slot: 1,
                ..
            }
        ));
        header(&mut b, op::TD_GRANT, 0);
        match parse(&b) {
            Csbk::Grant { kind, .. } => {
                assert_eq!(kind, GrantKind::GroupData);
                assert!(!kind.is_voice());
            }
            _ => panic!("data grant"),
        }
    }

    #[test]
    fn aloha_and_broadcast() {
        let mut b = [0u8; 12];
        header(&mut b, op::C_ALOHA, 0);
        put_bits(&mut b, 16 + 24, 16, 0xBEEF);
        assert!(matches!(parse(&b), Csbk::Aloha { sysid: 0xBEEF }));
        let mut c = [0u8; 12];
        header(&mut c, op::C_BCAST, 0);
        put_bits(&mut c, 16, 5, 6); // adjacent site
        assert!(matches!(parse(&c), Csbk::Broadcast { anncd_type: 6, .. }));
    }

    #[test]
    fn clear_preamble_other_and_mfid() {
        let mut b = [0u8; 12];
        header(&mut b, op::P_CLEAR, 0);
        assert!(matches!(parse(&b), Csbk::Clear));
        header(&mut b, op::PREAMBLE, 0);
        assert!(matches!(parse(&b), Csbk::Preamble));
        header(&mut b, 0x3F, 0); // unknown opcode
        assert!(matches!(parse(&b), Csbk::Other { csbko: 0x3F, .. }));
        header(&mut b, op::TV_GRANT, 0x10); // manufacturer FID -> raw
        assert!(matches!(parse(&b), Csbk::Other { fid: 0x10, .. }));
    }

    #[test]
    fn lb_pf_ignored_in_opcode() {
        let mut b = [0u8; 12];
        b[0] = 0xC0 | op::TV_GRANT; // LB=1, PF=1 set
        b[1] = 0;
        assert_eq!(csbko(&b), op::TV_GRANT);
        assert!(matches!(parse(&b), Csbk::Grant { .. }));
    }
}
