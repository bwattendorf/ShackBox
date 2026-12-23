//! PSK31 Varicode (G3PLX), as standardised in ITU-R M.2034.
//!
//! Every code starts and ends with a 1 and never holds two 0s in a row, so
//! "00" marks the gap between characters. The table was typed for this
//! project and checked entry by entry against the table of ITU-R M.2034
//! (see docs/PROVENANCE.md); the tests also check its structure: all 88
//! valid patterns of up to nine bits are used once, and 40 ten-bit ones.

/// The code for each ASCII value 0..=127. The bit length is the position
/// of the highest 1 (every code starts with a 1), sent most significant
/// bit first.
pub const TABLE: [u16; 128] = [
    0b1010101011,
    0b1011011011,
    0b1011101101,
    0b1101110111, // NUL SOH STX ETX
    0b1011101011,
    0b1101011111,
    0b1011101111,
    0b1011111101, // EOT ENQ ACK BEL
    0b1011111111,
    0b11101111,
    0b11101,
    0b1101101111, // BS HT LF VT
    0b1011011101,
    0b11111,
    0b1101110101,
    0b1110101011, // FF CR SO SI
    0b1011110111,
    0b1011110101,
    0b1110101101,
    0b1110101111, // DLE DC1 DC2 DC3
    0b1101011011,
    0b1101101011,
    0b1101101101,
    0b1101010111, // DC4 NAK SYN ETB
    0b1101111011,
    0b1101111101,
    0b1110110111,
    0b1101010101, // CAN EM SUB ESC
    0b1101011101,
    0b1110111011,
    0b1011111011,
    0b1101111111, // FS GS RS US
    0b1,
    0b111111111,
    0b101011111,
    0b111110101, // space ! " #
    0b111011011,
    0b1011010101,
    0b1010111011,
    0b101111111, // $ % & '
    0b11111011,
    0b11110111,
    0b101101111,
    0b111011111, // ( ) * +
    0b1110101,
    0b110101,
    0b1010111,
    0b110101111, // , - . /
    0b10110111,
    0b10111101,
    0b11101101,
    0b11111111, // 0 1 2 3
    0b101110111,
    0b101011011,
    0b101101011,
    0b110101101, // 4 5 6 7
    0b110101011,
    0b110110111,
    0b11110101,
    0b110111101, // 8 9 : ;
    0b111101101,
    0b1010101,
    0b111010111,
    0b1010101111, // < = > ?
    0b1010111101,
    0b1111101,
    0b11101011,
    0b10101101, // @ A B C
    0b10110101,
    0b1110111,
    0b11011011,
    0b11111101, // D E F G
    0b101010101,
    0b1111111,
    0b111111101,
    0b101111101, // H I J K
    0b11010111,
    0b10111011,
    0b11011101,
    0b10101011, // L M N O
    0b11010101,
    0b111011101,
    0b10101111,
    0b1101111, // P Q R S
    0b1101101,
    0b101010111,
    0b110110101,
    0b101011101, // T U V W
    0b101110101,
    0b101111011,
    0b1010101101,
    0b111110111, // X Y Z [
    0b111101111,
    0b111111011,
    0b1010111111,
    0b101101101, // \ ] ^ _
    0b1011011111,
    0b1011,
    0b1011111,
    0b101111, // ` a b c
    0b101101,
    0b11,
    0b111101,
    0b1011011, // d e f g
    0b101011,
    0b1101,
    0b111101011,
    0b10111111, // h i j k
    0b11011,
    0b111011,
    0b1111,
    0b111, // l m n o
    0b111111,
    0b110111111,
    0b10101,
    0b10111, // p q r s
    0b101,
    0b110111,
    0b1111011,
    0b1101011, // t u v w
    0b11011111,
    0b1011101,
    0b111010101,
    0b1010110111, // x y z {
    0b110111011,
    0b1010110101,
    0b1011010111,
    0b1110110101, // | } ~ DEL
];

/// Longest code, bits.
pub const MAX_BITS: u32 = 10;

/// Bits in a code.
pub const fn bits(code: u16) -> u32 {
    16 - code.leading_zeros()
}

/// The code for a byte, or `None` above 127.
pub fn encode(c: u8) -> Option<u16> {
    TABLE.get(c as usize).copied()
}

const fn build_reverse() -> [u8; 1024] {
    // 0xFF: not a code.
    let mut r = [0xFFu8; 1024];
    let mut i = 0;
    while i < 128 {
        r[TABLE[i] as usize] = i as u8;
        i += 1;
    }
    r
}

static REVERSE: [u8; 1024] = build_reverse();

/// The byte for a code (without the two 0s after it), or `None`.
pub fn decode(code: u16) -> Option<u8> {
    match REVERSE.get(code as usize) {
        Some(&b) if b != 0xFF => Some(b),
        _ => None,
    }
}

/// Bits in, characters out: a code ends at the first "00".
#[derive(Clone, Copy, Debug, Default)]
pub struct Decoder {
    acc: u32,
    /// Bits since the last "00"; above `MAX_BITS + 2` the run is junk.
    n: u32,
}

impl Decoder {
    pub const fn new() -> Self {
        Decoder { acc: 0, n: 0 }
    }

    /// Forget a half-received character.
    pub fn reset(&mut self) {
        *self = Decoder::new();
    }

    /// True when one more 0 would end a pattern (in the table or not).
    pub fn pending_code(&self) -> bool {
        self.acc & 1 == 0 && self.acc >> 1 != 0
    }

    /// One bit (true = 1 = no phase reversal). Returns the character a
    /// "00" has just finished, if it is in the table.
    pub fn push(&mut self, bit: bool) -> Option<u8> {
        self.acc = (self.acc << 1 | bit as u32) & 0xFFF;
        self.n = self.n.saturating_add(1);
        if self.acc & 3 != 0 {
            return None;
        }
        // "00": whatever came before it is a code (or nothing).
        let code = self.acc >> 2;
        let n = self.n;
        self.acc = 0;
        self.n = 0;
        if code == 0 || n > MAX_BITS + 2 {
            return None;
        }
        decode(code as u16)
    }
}
