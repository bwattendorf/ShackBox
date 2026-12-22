//! The 72-bit message: two callsigns and a grid or report, or free text.
//!
//! The MSK144 paper says the user message is "packed into exactly 72 bits".
//! That is the same JT message packing used by JT4/JT9/JT65, so this module
//! reuses the [`jt65`] crate's packer rather than duplicate it. The 72 bits
//! are the twelve 6-bit JT symbols, most significant bit first.

use crate::MSG_BITS;
pub use jt65::message::Text;

/// Pack message text into 72 bits (0/1, most significant first), or `None`
/// if it cannot be packed (bad callsign, unsupported field, and so on).
pub fn pack(text: &str) -> Option<[u8; MSG_BITS]> {
    let packed = jt65::message::pack(text).ok()?;
    let symbols = packed.symbols(); // [u8; 12], each a 6-bit value
    let mut bits = [0u8; MSG_BITS];
    for (i, &sym) in symbols.iter().enumerate() {
        for b in 0..6 {
            bits[i * 6 + b] = (sym >> (5 - b)) & 1;
        }
    }
    Some(bits)
}

/// Unpack 72 bits back into message text, or `None` if the bits are not a
/// valid message.
pub fn unpack(bits: &[u8; MSG_BITS]) -> Option<Text> {
    let mut symbols = [0u8; 12];
    for (i, sym) in symbols.iter_mut().enumerate() {
        let mut v = 0u8;
        for b in 0..6 {
            v = (v << 1) | (bits[i * 6 + b] & 1);
        }
        *sym = v;
    }
    let packed = jt65::message::Packed::from_symbols(&symbols);
    jt65::message::unpack(packed).ok()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn pack_unpack_round_trips() {
        for text in [
            "CQ K1ABC FN42",
            "K1ABC W9XYZ -11",
            "W9XYZ K1ABC RRR",
            "TNX 73 GL",
        ] {
            let bits = pack(text).unwrap_or_else(|| panic!("pack {text}"));
            assert_eq!(bits.len(), 72);
            let out = unpack(&bits).unwrap_or_else(|| panic!("unpack {text}"));
            assert_eq!(out.as_str().trim_end(), text);
        }
    }

    #[test]
    fn bad_text_does_not_pack() {
        assert!(pack("not@a*call").is_none());
    }
}
