//! CI-V BCD fields.
//!
//! Frequency: 5 bytes, least significant first; each byte holds two
//! decimal digits, the lower digit in the low nibble (byte 0 = 10 Hz and
//! 1 Hz, byte 4 = 1 GHz and 100 MHz). Levels (`14 xx`) and memory
//! group/channel numbers: 2 bytes, most significant first ("0255" is
//! `02 55`).

/// Largest frequency 5 BCD bytes hold.
pub const FREQ_MAX: u64 = 9_999_999_999;

fn digit_pair(b: u8) -> Option<u8> {
    let (hi, lo) = (b >> 4, b & 0x0F);
    if hi > 9 || lo > 9 {
        None
    } else {
        Some(hi * 10 + lo)
    }
}

fn pack_pair(v: u8) -> u8 {
    ((v / 10) << 4) | (v % 10)
}

/// Hz to 5 BCD bytes, least significant first. `None` above [`FREQ_MAX`].
pub fn freq_to_bcd(hz: u64) -> Option<[u8; 5]> {
    if hz > FREQ_MAX {
        return None;
    }
    let mut out = [0u8; 5];
    let mut v = hz;
    for b in out.iter_mut() {
        *b = pack_pair((v % 100) as u8);
        v /= 100;
    }
    Some(out)
}

/// 5 BCD bytes (least significant first) to Hz; `None` on a bad digit or
/// a slice that is not 5 bytes.
pub fn bcd_to_freq(b: &[u8]) -> Option<u64> {
    if b.len() != 5 {
        return None;
    }
    let mut v: u64 = 0;
    for &x in b.iter().rev() {
        v = v * 100 + u64::from(digit_pair(x)?);
    }
    Some(v)
}

/// 0..=9999 to 2 BCD bytes, most significant first.
pub fn u16_to_bcd2(v: u16) -> Option<[u8; 2]> {
    if v > 9999 {
        return None;
    }
    Some([pack_pair((v / 100) as u8), pack_pair((v % 100) as u8)])
}

/// 2 BCD bytes, most significant first, to 0..=9999.
pub fn bcd2_to_u16(b: &[u8]) -> Option<u16> {
    match b {
        [hi, lo] => Some(u16::from(digit_pair(*hi)?) * 100 + u16::from(digit_pair(*lo)?)),
        _ => None,
    }
}

/// One BCD byte (00..99) to its value.
pub fn bcd1(b: u8) -> Option<u8> {
    digit_pair(b)
}

/// 0..=99 to one BCD byte.
pub fn to_bcd1(v: u8) -> Option<u8> {
    if v > 99 {
        None
    } else {
        Some(pack_pair(v))
    }
}
