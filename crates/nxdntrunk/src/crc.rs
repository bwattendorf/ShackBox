//! The RCCH (control-channel) message CRC.
//!
//! An NXDN RCCH signalling message is 88 bits: an 8-bit opcode, a 64-bit
//! payload, then a 16-bit CRC. The CRC is CRC-CCITT (generator x^16 + x^12 +
//! x^5 + 1 = 0x1021) computed over the first 72 bits (opcode and payload)
//! with an initial value of 0xFFFF; the 16-bit remainder is the stored CRC.
//!
//! The exact convention (initial value, and whether the result is
//! complemented) is from a public documentation page, not re-checked against
//! a real control channel; it is flagged as a radio check in
//! `docs/cloud/rc1-19-trunking.md`. Our own encoder uses the same convention,
//! so the host tests pass regardless, and the follower's check can be set to
//! the right convention once a capture settles it.

/// Information bits in an RCCH message (opcode + payload), before the CRC.
pub const INFO_BITS: usize = 72;
/// Total bits in an RCCH message.
pub const MSG_BITS: usize = 88;
/// Bytes in an RCCH message (88 bits padded to 11 bytes).
pub const MSG_BYTES: usize = 11;

/// CRC-CCITT (0x1021), initial value `init`, over the first `nbits` bits of
/// `data` (bit 0 = MSB of `data[0]`).
pub fn ccitt(data: &[u8], nbits: usize, init: u16) -> u16 {
    let mut crc = init;
    for i in 0..nbits {
        let byte = data.get(i >> 3).copied().unwrap_or(0);
        let bit = (byte >> (7 - (i & 7))) & 1;
        let top = (crc >> 15) & 1;
        crc <<= 1;
        if (top ^ u16::from(bit)) != 0 {
            crc ^= 0x1021;
        }
    }
    crc
}

/// The 16-bit CRC stored in an 11-byte RCCH message (bits 72..87).
pub fn stored(msg: &[u8]) -> u16 {
    let hi = msg.get(9).copied().unwrap_or(0);
    let lo = msg.get(10).copied().unwrap_or(0);
    (u16::from(hi) << 8) | u16::from(lo)
}

/// True if an 11-byte RCCH message's stored CRC matches the CRC computed over
/// its 72 information bits with the given initial value.
pub fn check_with(msg: &[u8], init: u16) -> bool {
    ccitt(msg, INFO_BITS, init) == stored(msg)
}

/// True if an RCCH message's CRC checks with the default initial value.
pub fn check(msg: &[u8]) -> bool {
    check_with(msg, 0xFFFF)
}

/// Fill the two CRC bytes of `msg` (an 11-byte buffer whose first 72 bits are
/// the information bits) with the given initial value. For the tests' encoder.
pub fn make(msg: &mut [u8; MSG_BYTES], init: u16) {
    let crc = ccitt(msg, INFO_BITS, init);
    msg[9] = (crc >> 8) as u8;
    msg[10] = (crc & 0xFF) as u8;
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn round_trip() {
        let mut m = [0u8; MSG_BYTES];
        m[0] = 0x04;
        m[1] = 0x12;
        m[4] = 0xCD;
        make(&mut m, 0xFFFF);
        assert!(check(&m));
        m[2] ^= 0x01;
        assert!(!check(&m));
    }

    #[test]
    fn distinct_init() {
        let mut m = [0u8; MSG_BYTES];
        m[0] = 0x3C;
        make(&mut m, 0x0000);
        assert!(check_with(&m, 0x0000));
        // a different init generally disagrees
        assert!(!check_with(&m, 0xFFFF));
    }
}
