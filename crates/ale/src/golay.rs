//! The extended Golay (24,12,8) code ALE uses for each half of a word.
//!
//! MIL-STD-188-141 Appendix A / FED-STD-1045A: a 24-bit ALE word is split
//! into two 12-bit halves, and each half is encoded with the (24,12,8)
//! extended binary Golay code into a 24-bit codeword (so 48 coded bits).
//! The code corrects any three bit errors in a codeword and detects four.
//!
//! The generator polynomial is the standard's (A.5.2.2.2):
//! `g(x) = x^11 + x^9 + x^7 + x^6 + x^5 + x + 1` (0xAE3); the worked example
//! of its figure A-8 and the matrix of figure A-6 are tests below. Until
//! 2026-12-31 this file had the other Golay generator (0xC75), which no
//! station uses: nothing on the air could be read (issue #260).
//!
//! Layout of a 24-bit codeword, most significant bit first:
//! `[ data(12) | parity(11) | overall-parity(1) ]`, i.e. the 12 data bits
//! are `word >> 12`, the (23,12) remainder is `(word >> 1) & 0x7FF`, and
//! bit 0 is the overall even-parity bit.
//!
//! No floating point, no allocation.

/// The (23,12) generator, `x^11 + x^9 + x^7 + x^6 + x^5 + x + 1`.
const G23: u32 = 0xAE3;

/// Remainder of a value (degree < 23) modulo [`G23`] (11 low bits).
const fn poly_rem(mut x: u32) -> u32 {
    let mut k = 22;
    while k >= 11 {
        if x & (1 << k) != 0 {
            x ^= G23 << (k - 11);
        }
        k -= 1;
    }
    x & 0x7FF
}

/// The 12-bit syndrome of a 24-bit word: the (23,12) remainder of its top 23
/// bits in bits 11..1 and the overall parity in bit 0. Zero for a codeword.
/// Linear, so the syndrome of an error pattern alone identifies it.
const fn syndrome(word: u32) -> u16 {
    let c23 = (word >> 1) & 0x7F_FFFF;
    let s11 = poly_rem(c23);
    let sp = (word & 0xFF_FFFF).count_ones() & 1;
    ((s11 << 1) | sp) as u16
}

/// Encode 12 data bits into a 24-bit extended-Golay codeword.
pub fn encode(data: u16) -> u32 {
    let d = (data as u32) & 0xFFF;
    let parity = poly_rem(d << 11); // (23,12) systematic remainder
    let c23 = (d << 11) | parity; // 23-bit codeword, data in the top 12
    let overall = c23.count_ones() & 1;
    (c23 << 1) | overall
}

/// The single-bit syndromes, `syndrome(1 << i)` for i = 0..24: enough to
/// find any error of weight 1, 2 or 3 by combination (the syndrome is
/// linear). Built once; 48 bytes.
pub struct Decoder {
    syn: [u16; 24],
}

/// A decode result: the 12 data bits and how many bit errors were corrected.
pub struct Decoded {
    pub data: u16,
    pub errors: u8,
}

impl Decoder {
    pub fn new() -> Self {
        let mut syn = [0u16; 24];
        let mut i = 0;
        while i < 24 {
            syn[i] = syndrome(1 << i);
            i += 1;
        }
        Decoder { syn }
    }

    /// Decode a received 24-bit word. `Some` with the data and the number of
    /// corrected bit errors (0..=3), or `None` when more than three bits are
    /// wrong (uncorrectable; four are detected).
    pub fn decode(&self, word: u32) -> Option<Decoded> {
        let s = syndrome(word);
        if s == 0 {
            return Some(Decoded {
                data: ((word >> 12) & 0xFFF) as u16,
                errors: 0,
            });
        }
        // Weight 1: s equals one single-bit syndrome.
        for (i, &si) in self.syn.iter().enumerate() {
            if si == s {
                return Some(self.fix(word, 1 << i, 1));
            }
        }
        // Weight 2: s is the sum of two single-bit syndromes.
        for i in 0..24 {
            for j in (i + 1)..24 {
                if self.syn[i] ^ self.syn[j] == s {
                    return Some(self.fix(word, (1 << i) | (1 << j), 2));
                }
            }
        }
        // Weight 3.
        for i in 0..24 {
            for j in (i + 1)..24 {
                let ij = self.syn[i] ^ self.syn[j];
                for k in (j + 1)..24 {
                    if ij ^ self.syn[k] == s {
                        return Some(self.fix(word, (1 << i) | (1 << j) | (1 << k), 3));
                    }
                }
            }
        }
        None
    }

    fn fix(&self, word: u32, err: u32, errors: u8) -> Decoded {
        let corrected = word ^ err;
        Decoded {
            data: ((corrected >> 12) & 0xFFF) as u16,
            errors,
        }
    }
}

impl Default for Decoder {
    fn default() -> Self {
        Self::new()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// MIL-STD-188-141B figure A-8, and figure A-6's P matrix row by row.
    #[test]
    fn the_standards_own_examples() {
        assert_eq!(encode(0b110_100_010_101) & 0xFFF, 0b010_101_100_110);
        let p: [u32; 12] = [
            0b101_011_100_011,
            0b111_110_010_010,
            0b110_100_101_011,
            0b110_001_110_110,
            0b110_011_011_001,
            0b011_001_101_101,
            0b001_100_110_111,
            0b101_101_111_000,
            0b010_110_111_100,
            0b001_011_011_110,
            0b101_110_001_101,
            0b010_111_000_111,
        ];
        for (i, want) in p.iter().enumerate() {
            assert_eq!(encode(0x800 >> i) & 0xFFF, *want, "row {}", i + 1);
        }
    }

    #[test]
    fn round_trip_clean() {
        let d = Decoder::new();
        for data in 0u16..4096 {
            let c = encode(data);
            assert_eq!(syndrome(c), 0, "codeword {data:#05x} has non-zero syndrome");
            let r = d.decode(c).expect("clean decodes");
            assert_eq!(r.data, data);
            assert_eq!(r.errors, 0);
        }
    }

    #[test]
    fn corrects_up_to_three_errors() {
        let d = Decoder::new();
        let data = 0xA3C;
        let c = encode(data);
        // every single-bit error
        for i in 0..24 {
            let r = d.decode(c ^ (1 << i)).expect("1 error corrects");
            assert_eq!(r.data, data);
            assert_eq!(r.errors, 1);
        }
        // every two-bit error
        for i in 0..24 {
            for j in (i + 1)..24 {
                let r = d.decode(c ^ (1 << i) ^ (1 << j)).expect("2 errors correct");
                assert_eq!(r.data, data);
                assert_eq!(r.errors, 2);
            }
        }
        // a sample of three-bit errors
        for i in 0..24 {
            for j in (i + 1)..24 {
                for k in (j + 1)..24 {
                    let r = d
                        .decode(c ^ (1 << i) ^ (1 << j) ^ (1 << k))
                        .expect("3 errors correct");
                    assert_eq!(r.data, data, "3-bit {i},{j},{k}");
                    assert_eq!(r.errors, 3);
                }
            }
        }
    }

    #[test]
    fn four_errors_never_decode_to_the_sent_word() {
        // The code detects (does not miscorrect to the sent word) weight-4
        // errors: either None, or a different data word.
        let d = Decoder::new();
        let data = 0x555;
        let c = encode(data);
        let mut detected = 0;
        let mut miscorrected_elsewhere = 0;
        for i in 0..24 {
            for j in (i + 1)..24 {
                for k in (j + 1)..24 {
                    for l in (k + 1)..24 {
                        let r = c ^ (1 << i) ^ (1 << j) ^ (1 << k) ^ (1 << l);
                        match d.decode(r) {
                            None => detected += 1,
                            Some(x) => {
                                assert_ne!(
                                    x.data, data,
                                    "4-bit error must not yield the sent word"
                                );
                                miscorrected_elsewhere += 1;
                            }
                        }
                    }
                }
            }
        }
        // The extended Golay detects all weight-4 errors (none decode at all).
        assert_eq!(miscorrected_elsewhere, 0);
        assert!(detected > 0);
    }
}
