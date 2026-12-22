//! CRC-12 on the Phase 2 signalling PDUs: generator
//! x^12 + x^11 + x^7 + x^4 + x^2 + x + 1, register preset to zero, the
//! result complemented. Bit order is most-significant first over the PDU
//! bits. Our own implementation.

/// Generator without the x^12 term (bits 11,7,4,2,1,0): 0b1000_1001_0111.
const POLY: u16 = 0x897;
const MASK: u16 = 0x0FFF;

/// CRC-12 over `bits` (each 0 or 1, most-significant first).
pub fn crc12(bits: &[u8]) -> u16 {
    let mut reg: u16 = 0;
    for &b in bits {
        let top = (reg >> 11) & 1;
        reg = (reg << 1) & MASK;
        if (top ^ (u16::from(b) & 1)) != 0 {
            reg ^= POLY;
        }
    }
    (reg ^ MASK) & MASK
}

/// True if the last 12 bits of `bits` are a correct CRC-12 over the bits
/// before them.
pub fn check(bits: &[u8]) -> bool {
    if bits.len() < 12 {
        return false;
    }
    let split = bits.len() - 12;
    let want = crc12(&bits[..split]);
    let mut got = 0u16;
    for &b in &bits[split..] {
        got = (got << 1) | (u16::from(b) & 1);
    }
    got == want
}
