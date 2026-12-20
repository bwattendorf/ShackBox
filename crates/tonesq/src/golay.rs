//! The binary Golay (23,12) code as DCS uses it.
//!
//! A 23-bit word, bit 0 sent first: bits 0..11 carry the 12 data bits,
//! bits 12..22 the 11 check bits. Read as a polynomial (bit i the
//! coefficient of x^i), every codeword is a multiple of the generator
//! g(x) = x^11 + x^10 + x^6 + x^5 + x^4 + x^2 + 1 (0xC75), so the check
//! bits are x^11 d(x) mod g(x). The code is cyclic (a rotation of a
//! codeword is a codeword) and contains the all-ones word (so does the
//! complement of every codeword), and it is perfect: every 23-bit word
//! lies within three bits of exactly one codeword, so up to three wrong
//! bits are always put right, and a word with more is "corrected" to a
//! wrong codeword without warning.
//!
//! Which of the two Golay generators (0xC75 or its mirror 0xAE3) and
//! which layout DCS uses was settled by published code equivalences:
//! with this layout and 0xC75, DCS 023 is the same bit stream as 047
//! inverted and as 375 and 707, and 413 is 054 inverted, as the sources
//! in docs/PROVENANCE.md say; with 0xAE3 neither holds.

/// The generator polynomial.
pub const POLY: u32 = 0xC75;
/// All 23 bits.
pub const MASK: u32 = (1 << 23) - 1;

/// v(x) mod g(x) for a value of up to 23 bits.
const fn rem(mut v: u32) -> u32 {
    let mut k = 22;
    while k >= 11 {
        if (v >> k) & 1 == 1 {
            v ^= POLY << (k - 11);
        }
        k -= 1;
    }
    v
}

/// The 11-bit syndrome of a 23-bit word (0 for a codeword).
pub const fn syndrome(w: u32) -> u32 {
    rem(w & MASK)
}

/// The codeword for 12 data bits.
pub const fn encode(data: u32) -> u32 {
    let d = data & 0xFFF;
    d | (rem(d << 11) << 12)
}

/// Every error pattern of up to three bits, by its syndrome.
static LEADERS: [u32; 2048] = build();

const fn build() -> [u32; 2048] {
    let mut t = [0u32; 2048];
    let mut i = 0;
    while i < 23 {
        let a = 1u32 << i;
        t[syndrome(a) as usize] = a;
        let mut j = i + 1;
        while j < 23 {
            let b = a | (1 << j);
            t[syndrome(b) as usize] = b;
            let mut k = j + 1;
            while k < 23 {
                let c = b | (1 << k);
                t[syndrome(c) as usize] = c;
                k += 1;
            }
            j += 1;
        }
        i += 1;
    }
    t
}

/// The nearest codeword to `w` and how many bits were changed (0 to 3).
pub fn correct(w: u32) -> (u32, u32) {
    let w = w & MASK;
    let e = LEADERS.get(syndrome(w) as usize).copied().unwrap_or(0);
    (w ^ e, e.count_ones())
}

/// `w` rotated so that bit `r` comes first (bit r becomes bit 0).
pub fn rotate(w: u32, r: u32) -> u32 {
    let r = r % 23;
    let w = w & MASK;
    if r == 0 {
        w
    } else {
        ((w >> r) | (w << (23 - r))) & MASK
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn leaders_fill_every_syndrome_once() {
        // 1 + 23 + 253 + 1771 = 2048: the code is perfect, so each
        // syndrome has exactly one leader of weight 3 or less.
        let mut seen = [false; 2048];
        seen[0] = true;
        let mut n = 1;
        for (s, &e) in LEADERS.iter().enumerate() {
            if s == 0 {
                assert_eq!(e, 0);
                continue;
            }
            assert!(e != 0 && e.count_ones() <= 3, "syndrome {s}");
            assert_eq!(syndrome(e) as usize, s);
            if !seen[s] {
                seen[s] = true;
                n += 1;
            }
        }
        assert_eq!(n, 2048);
    }

    #[test]
    fn codewords_are_cyclic_and_closed_under_complement() {
        for d in [0u32, 1, 0x813, 0xFFF, 0x5A5] {
            let c = encode(d);
            assert_eq!(syndrome(c), 0);
            assert_eq!(syndrome(!c & MASK), 0);
            for r in 0..23 {
                assert_eq!(syndrome(rotate(c, r)), 0);
            }
        }
        assert_eq!(syndrome(MASK), 0);
    }

    #[test]
    fn minimum_distance_is_seven() {
        let mut min = 23;
        for d in 1..4096u32 {
            min = min.min(encode(d).count_ones());
        }
        assert_eq!(min, 7);
    }
}
