//! NXDN Type-C control-channel (RCCH) message parsing, receive side.
//!
//! On the control channel the RCCH carries the trunking messages. The message
//! layer is an 8-bit opcode, a 64-bit payload and a 16-bit CRC (88 bits, 11
//! bytes, the first bit on the air the MSB of byte 0). Only the messages a
//! receive-only follower needs are decoded; anything else is returned raw.
//! Nothing here keys or transmits.
//!
//! Sources (see `docs/PROVENANCE.md`): the opcode values and the 8/64/16
//! message structure from the public documentation page
//! gophertrunk.org/reference/nxdn-cac/ (read 2026-12-26), which cites the NXDN
//! Technical Specification Part 1 (NXDN TS 1-A §4.5.1.1 / §6.4). No trunking
//! decoder source was read; only that documentation page. The page gives no
//! bit widths for the grant fields, so the grant and site payload layouts
//! here are **MODELLED** (self-consistent stand-ins, flagged below and in the
//! cloud doc): a build with the specification can substitute the real field
//! positions without touching the follower logic. The channel-to-frequency
//! relationship is not published, so the band plan is configured (the
//! scanner's own file), not inferred over the air.

/// RCCH message opcodes (the subset a trunking follower acts on).
pub mod op {
    /// Voice call request.
    pub const VCALL: u8 = 0x01;
    /// Voice call acknowledge.
    pub const VCALL_ACK: u8 = 0x02;
    /// Voice channel assignment (grant).
    pub const VCALL_ASSGN: u8 = 0x04;
    /// Data call request.
    pub const DCALL: u8 = 0x09;
    /// Data call acknowledge.
    pub const DCALL_ACK: u8 = 0x0A;
    /// Data channel assignment (grant).
    pub const DCALL_ASSGN: u8 = 0x0D;
    /// Short data call.
    pub const SDCALL: u8 = 0x38;
    /// Site information broadcast.
    pub const SITE_INFO: u8 = 0x3C;
    /// Service information broadcast.
    pub const SRV_INFO: u8 = 0x3D;
    /// Control-channel idle / structure.
    pub const CCH: u8 = 0x3F;
}

/// A decoded RCCH message (the ones a follower acts on; others are raw).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Rcch {
    /// A voice channel assignment. MODELLED field positions (see module note).
    VoiceGrant {
        /// Destination (talkgroup for a group call, unit for an individual).
        dest: u16,
        /// Source unit ID (0 if absent).
        source: u16,
        /// Channel number (resolved to a frequency by the band plan).
        channel: u16,
        /// Timeslot: NXDN is single-slot FDMA, so always 0.
        group: bool,
        /// The call is encrypted (cipher type non-zero). MODELLED bit.
        encrypted: bool,
    },
    /// A data channel assignment — observed, not followed.
    DataGrant {
        /// Channel number.
        channel: u16,
    },
    /// Site information broadcast: confirms a live control channel.
    SiteInfo {
        /// Location / site identifier (MODELLED field).
        site: u16,
    },
    /// Service information broadcast.
    SrvInfo,
    /// A voice call request / acknowledge (control activity, not a grant).
    Signalling,
    /// Anything else, given raw with its opcode.
    Other {
        /// Message opcode.
        opcode: u8,
        /// The 11 bytes as received.
        bytes: [u8; 11],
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

/// The opcode (byte 0).
pub fn opcode(b: &[u8]) -> u8 {
    b.first().copied().unwrap_or(0)
}

/// Parse an 11-byte RCCH message whose CRC has already been checked (see
/// [`crate::crc::check`]). The payload is bits 8..=71 (bytes 1..=8).
pub fn parse(b: &[u8; 11]) -> Rcch {
    // Payload-relative bit 0 is air bit 8 (byte 1).
    const P: usize = 8;
    match opcode(b) {
        op::VCALL_ASSGN => {
            // MODELLED layout: options(8), source(16), dest(16), channel(16).
            let options = bits(b, P, 8);
            let source = bits(b, P + 8, 16) as u16;
            let dest = bits(b, P + 24, 16) as u16;
            let channel = bits(b, P + 40, 16) as u16;
            let group = (options & 0x20) != 0; // MODELLED: bit 5 = group
            let encrypted = (options & 0x40) != 0; // MODELLED: bit 6 = cipher
            Rcch::VoiceGrant {
                dest,
                source,
                channel,
                group,
                encrypted,
            }
        }
        op::DCALL_ASSGN => {
            let channel = bits(b, P + 40, 16) as u16;
            Rcch::DataGrant { channel }
        }
        op::SITE_INFO => {
            let site = bits(b, P, 16) as u16; // MODELLED
            Rcch::SiteInfo { site }
        }
        op::SRV_INFO | op::CCH => Rcch::SrvInfo,
        op::VCALL | op::VCALL_ACK | op::DCALL | op::DCALL_ACK | op::SDCALL => Rcch::Signalling,
        other => Rcch::Other {
            opcode: other,
            bytes: *b,
        },
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn put_bits(b: &mut [u8; 11], off: usize, n: usize, v: u32) {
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

    #[test]
    fn voice_grant_fields() {
        let mut b = [0u8; 11];
        b[0] = op::VCALL_ASSGN;
        const P: usize = 8;
        put_bits(&mut b, P, 8, 0x20); // group, not encrypted
        put_bits(&mut b, P + 8, 16, 1001); // source
        put_bits(&mut b, P + 24, 16, 60000); // dest (talkgroup)
        put_bits(&mut b, P + 40, 16, 7); // channel
        match parse(&b) {
            Rcch::VoiceGrant {
                dest,
                source,
                channel,
                group,
                encrypted,
            } => {
                assert_eq!(dest, 60000);
                assert_eq!(source, 1001);
                assert_eq!(channel, 7);
                assert!(group);
                assert!(!encrypted);
            }
            other => panic!("expected grant, got {other:?}"),
        }
    }

    #[test]
    fn encrypted_grant_bit() {
        let mut b = [0u8; 11];
        b[0] = op::VCALL_ASSGN;
        put_bits(&mut b, 8, 8, 0x40); // cipher bit
        assert!(matches!(
            parse(&b),
            Rcch::VoiceGrant {
                encrypted: true,
                ..
            }
        ));
    }

    #[test]
    fn site_srv_data_signalling_other() {
        let mut b = [0u8; 11];
        b[0] = op::SITE_INFO;
        put_bits(&mut b, 8, 16, 0x1234);
        assert!(matches!(parse(&b), Rcch::SiteInfo { site: 0x1234 }));
        b[0] = op::SRV_INFO;
        assert!(matches!(parse(&b), Rcch::SrvInfo));
        b[0] = op::DCALL_ASSGN;
        put_bits(&mut b, 8 + 40, 16, 9);
        assert!(matches!(parse(&b), Rcch::DataGrant { channel: 9 }));
        b[0] = op::VCALL;
        assert!(matches!(parse(&b), Rcch::Signalling));
        b[0] = 0x2A;
        assert!(matches!(parse(&b), Rcch::Other { opcode: 0x2A, .. }));
    }
}
