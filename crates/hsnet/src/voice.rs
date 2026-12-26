//! The voice frames a relayed reflector datagram carries, as plain codec
//! parameter bits (no decoding here: the firmware's vocoders do that).

/// The most voice frames one datagram carries.
pub const VOICE_FRAMES: usize = 4;
/// The longest voice frame, bytes (IMBE's 88 bits).
pub const VOICE_BYTES: usize = 11;

/// The voice frames of one datagram, in the order they are spoken.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct Voice {
    /// How many of `frame` are filled (0..=[`VOICE_FRAMES`]).
    pub n: u8,
    /// Bits in each: 88 IMBE without error correction, 49 AMBE+2 without,
    /// 72 AMBE+2 in the DMR/NXDN air form.
    pub bits: u8,
    /// Each frame's bits, the first bit the top one of byte 0; the spare
    /// bits at the end are 0.
    pub frame: [[u8; VOICE_BYTES]; VOICE_FRAMES],
}

/// Copy `n` bits of `p`, from bit `first` on (bit 0 the top bit of byte 0,
/// or its bottom one when `lsb_first`), to the start of `out`. False, and
/// `out` as it was, when they are not all there or do not fit.
pub fn copy_bits(p: &[u8], first: usize, n: usize, lsb_first: bool, out: &mut [u8]) -> bool {
    let Some(end) = first.checked_add(n) else {
        return false;
    };
    if end > p.len().saturating_mul(8) || n > out.len().saturating_mul(8) {
        return false;
    }
    out.fill(0);
    for k in 0..n {
        let at = first + k;
        let Some(&b) = p.get(at / 8) else {
            return false;
        };
        let bit = if lsb_first {
            b >> (at % 8)
        } else {
            b >> (7 - at % 8)
        } & 1;
        if let Some(o) = out.get_mut(k / 8) {
            *o |= bit << (7 - k % 8);
        }
    }
    true
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn bits_out_of_any_place() {
        let p = [0b1010_0101u8, 0b1100_0011];
        let mut o = [0xFFu8; 2];
        assert!(copy_bits(&p, 4, 8, false, &mut o));
        assert_eq!(o, [0b0101_1100, 0]);
        assert!(copy_bits(&p, 0, 4, true, &mut o));
        assert_eq!(o, [0b1010_0000, 0]);
        // past the end, or too many for the output
        assert!(!copy_bits(&p, 9, 8, false, &mut o));
        assert!(!copy_bits(&p, usize::MAX, 8, false, &mut o));
        assert!(!copy_bits(&p, 0, 16, false, &mut o[..1]));
        assert_eq!(o, [0b1010_0000, 0]);
    }
}
