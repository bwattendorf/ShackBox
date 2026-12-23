//! The Olivia block code: 7-bit characters to 64 tone numbers and back.
//!
//! - Walsh code: character `c` (0..127) is row `c & 63` of the 64 x 64
//!   Sylvester-Hadamard matrix, `+1` where `popcount(c & 63 & n)` is even,
//!   negated as a whole when `c >= 64` (128 code words, any two at least
//!   32 bits apart). A `-1` is sent as bit 1.
//! - Scrambling: character `i` of the block is XORed, bit `n` with bit
//!   `n` of [`SCRAMBLE`] rotated right by `13 * i`.
//! - Interleaving: bit `n` of character `i` goes to symbol `n`, bit
//!   `(n + i) mod bits` of the symbol value.
//! - Gray code: symbol value `v` is sent on tone `v ^ (v >> 1)`.
//!
//! The scrambling constant, the 13-bit rotation, the interleaving rule
//! and the Gray coding are as stated in the published Olivia description.
//! The bit numbering (which end of the constant is bit 0, which bit of
//! the symbol is "bit 1", the Walsh row order and sign) is our own
//! reading and has not been checked against another implementation: see
//! docs/PROVENANCE.md.

use crate::{BLOCK, MAX_BITS};

/// The scrambling sequence from the Olivia description.
pub const SCRAMBLE: u64 = 0xE257_E6D0_2915_74EC;

/// Walsh code word of a 7-bit character as 64 bits (bit `n` set where
/// the word is `-1`).
pub fn walsh(c: u8) -> u64 {
    let row = (c & 63) as u32;
    let inv = c & 64 != 0;
    let mut w = 0u64;
    for n in 0..64u32 {
        let odd = (row & n).count_ones() & 1 == 1;
        if odd != inv {
            w |= 1 << n;
        }
    }
    w
}

/// The scrambling mask for character `i` of a block.
pub fn scramble_mask(i: usize) -> u64 {
    SCRAMBLE.rotate_right((13 * i % 64) as u32)
}

/// Gray code of `v`.
pub const fn gray(v: u8) -> u8 {
    v ^ (v >> 1)
}

/// The value whose Gray code is `g`.
pub const fn ungray(g: u8) -> u8 {
    let mut v = g;
    let mut s = g >> 1;
    while s != 0 {
        v ^= s;
        s >>= 1;
    }
    v
}

/// Encode `bits` characters (7-bit; the top bit is ignored) into 64 tone
/// numbers. `chars.len()` must be `bits` (1..=6); otherwise nothing is
/// written and `false` is returned.
pub fn encode_block(chars: &[u8], bits: usize, tones_out: &mut [u8; BLOCK]) -> bool {
    if bits == 0 || bits > MAX_BITS || chars.len() != bits {
        return false;
    }
    let mut vals = [0u8; BLOCK];
    for (i, &c) in chars.iter().enumerate() {
        let w = walsh(c & 0x7F) ^ scramble_mask(i);
        for (n, v) in vals.iter_mut().enumerate() {
            if w >> n & 1 == 1 {
                *v |= 1 << ((n + i) % bits);
            }
        }
    }
    for (t, v) in tones_out.iter_mut().zip(vals.iter()) {
        *t = gray(*v);
    }
    true
}

/// In-place fast Hadamard transform of 64 values (natural order, no
/// scaling): `out[k] = sum_n x[n] * (-1)^popcount(k & n)`.
pub fn fht64(x: &mut [f32; 64]) {
    let mut h = 1;
    while h < 64 {
        let mut i = 0;
        while i < 64 {
            for j in i..i + h {
                let a = x[j];
                let b = x[j + h];
                x[j] = a + b;
                x[j + h] = a - b;
            }
            i += 2 * h;
        }
        h *= 2;
    }
}

/// One decoded character.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Decoded {
    /// The character (0..127).
    pub ch: u8,
    /// How clearly it won: the largest Hadamard output over the root of
    /// the sum of all their squares (1.0 for a perfect code word, about
    /// 0.3 for noise).
    pub conf: f32,
}

/// Decode one character from 64 soft values already descrambled and in
/// code-word order: positive means "bit 0" (Walsh `+1`).
pub fn decode_soft(s: &[f32; 64]) -> Decoded {
    let mut f = *s;
    fht64(&mut f);
    let mut best = 0;
    let mut bmag = -1.0f32;
    let mut e = 0.0f32;
    for (k, &v) in f.iter().enumerate() {
        e += v * v;
        let a = if v < 0.0 { -v } else { v };
        if a > bmag {
            bmag = a;
            best = k;
        }
    }
    let ch = if f[best] >= 0.0 {
        best as u8
    } else {
        best as u8 | 64
    };
    let conf = if e > 0.0 { bmag / libm::sqrtf(e) } else { 0.0 };
    Decoded { ch, conf }
}

/// Gather character `i`'s 64 soft values from a block of per-symbol soft
/// bits (`soft(n, b)`: symbol `n`, bit `b` of the symbol value, positive
/// for 0), undo the scrambling and decode it.
pub fn decode_char(i: usize, bits: usize, soft: impl Fn(usize, usize) -> f32) -> Decoded {
    let m = scramble_mask(i);
    let mut s = [0.0f32; 64];
    for (n, v) in s.iter_mut().enumerate() {
        let x = soft(n, (n + i) % bits);
        *v = if m >> n & 1 == 1 { -x } else { x };
    }
    decode_soft(&s)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn hard_soft(tones: &[u8; BLOCK]) -> impl Fn(usize, usize) -> f32 + '_ {
        move |n, b| {
            if ungray(tones[n]) >> b & 1 == 1 {
                -1.0
            } else {
                1.0
            }
        }
    }

    #[test]
    fn gray_is_a_one_bit_step_and_invertible() {
        for v in 0..=255u8 {
            assert_eq!(ungray(gray(v)), v);
        }
        for v in 0..63u8 {
            assert_eq!((gray(v) ^ gray(v + 1)).count_ones(), 1);
        }
    }

    #[test]
    fn walsh_words_are_far_apart() {
        for a in 0..128u8 {
            for b in 0..a {
                let d = (walsh(a) ^ walsh(b)).count_ones();
                // biorthogonal: 32 apart, or 64 for a word and its negation
                assert!(d == 32 || (d == 64 && a ^ b == 64), "{a} {b} {d}");
            }
        }
        assert_eq!(walsh(0), 0);
        assert_eq!(walsh(64), u64::MAX);
    }

    #[test]
    fn fht_matches_the_direct_sum() {
        let mut x = [0.0f32; 64];
        for (n, v) in x.iter_mut().enumerate() {
            *v = ((n * 37 % 11) as f32) - 5.0;
        }
        let orig = x;
        fht64(&mut x);
        for (k, &got) in x.iter().enumerate() {
            let want: f32 = orig
                .iter()
                .enumerate()
                .map(|(n, &v)| if (k & n).count_ones() & 1 == 1 { -v } else { v })
                .sum();
            assert!((got - want).abs() < 1e-3);
        }
    }

    #[test]
    fn scrambling_steps_13_bits_a_character() {
        assert_eq!(scramble_mask(0), SCRAMBLE);
        for i in 0..6 {
            assert_eq!(scramble_mask(i + 1), scramble_mask(i).rotate_right(13));
        }
    }

    #[test]
    fn every_character_survives_every_block_position() {
        for bits in 1..=MAX_BITS {
            for c in 0..128u8 {
                let mut chars = [0u8; MAX_BITS];
                for (i, v) in chars[..bits].iter_mut().enumerate() {
                    *v = c.wrapping_add(i as u8 * 41) & 0x7F;
                }
                let mut t = [0u8; BLOCK];
                assert!(encode_block(&chars[..bits], bits, &mut t));
                assert!(t.iter().all(|&x| (x as usize) < 1 << bits));
                let soft = hard_soft(&t);
                for (i, &want) in chars[..bits].iter().enumerate() {
                    let d = decode_char(i, bits, &soft);
                    assert_eq!(d.ch, want);
                    assert!((d.conf - 1.0).abs() < 1e-5);
                }
            }
        }
    }

    #[test]
    fn interleaving_moves_each_character_across_symbol_bits() {
        // Character 0 alone: symbol n carries it in bit n mod bits, and
        // the other bits are the other (zero) characters' scrambled words.
        let bits = 5;
        let mut t = [0u8; BLOCK];
        assert!(encode_block(&[b'A', 0, 0, 0, 0], bits, &mut t));
        let w = walsh(b'A') ^ scramble_mask(0);
        for (n, &tn) in t.iter().enumerate() {
            let v = ungray(tn);
            assert_eq!(u64::from(v >> (n % bits) & 1), w >> n & 1, "symbol {n}");
        }
    }

    #[test]
    fn fifteen_wrong_hard_bits_are_corrected() {
        // Minimum distance 32: hard decisions with 15 of 64 flipped still
        // decode to the right character.
        let bits = 3;
        let mut t = [0u8; BLOCK];
        assert!(encode_block(b"Ok!", bits, &mut t));
        for i in 0..bits {
            let d = decode_char(i, bits, |n, b| {
                let v = if ungray(t[n]) >> b & 1 == 1 {
                    -1.0
                } else {
                    1.0
                };
                if n < 15 {
                    -v
                } else {
                    v
                }
            });
            assert_eq!(d.ch, b"Ok!"[i]);
            assert!(d.conf < 1.0);
        }
    }

    #[test]
    fn wrong_lengths_are_refused() {
        let mut t = [0u8; BLOCK];
        assert!(!encode_block(b"ab", 3, &mut t));
        assert!(!encode_block(b"", 0, &mut t));
        assert!(!encode_block(b"abcdefg", 7, &mut t));
    }
}
