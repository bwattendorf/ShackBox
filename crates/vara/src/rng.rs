//! The generator VARA draws its tables from (see [`crate::format`]).
//!
//! A draw is `floor(single(state / 2^24) * m)` with the product rounded to
//! single precision, done here in integers so that it is exact on every
//! machine.

use crate::format::{LCG_ADD, LCG_MASK, LCG_MUL, LCG_RESET};

/// Generator state (24 bits).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Rnd {
    pub state: u32,
}

impl Rnd {
    /// A generator at a given state.
    pub const fn at(state: u32) -> Self {
        Rnd {
            state: state & LCG_MASK,
        }
    }

    /// The state the runtime's seeding routine gives for the whole number
    /// `n`: the reset value's low byte, and sixteen bits mixed from the
    /// upper half of `n` as a double.
    pub fn seeded(n: u32) -> Self {
        let hi = ((n as f64).to_bits() >> 32) as u32;
        let mix = ((hi & 0xFFFF) ^ (hi >> 16)) & 0xFFFF;
        Rnd {
            state: (LCG_RESET & 0xFF) | (mix << 8),
        }
    }

    /// Advance one step.
    #[inline]
    pub fn step(&mut self) {
        self.state = self.state.wrapping_mul(LCG_MUL).wrapping_add(LCG_ADD) & LCG_MASK;
    }

    /// Advance, then a whole number in `0..m` (`m` up to 2^16).
    #[inline]
    pub fn draw(&mut self, m: u32) -> u32 {
        self.step();
        let product = self.state as u64 * m as u64;
        let bits = 64 - product.leading_zeros();
        let shift = bits.saturating_sub(24);
        let mut rounded = product >> shift;
        if shift > 0 {
            let rest = product & ((1u64 << shift) - 1);
            let half = 1u64 << (shift - 1);
            if rest > half || (rest == half && rounded & 1 == 1) {
                rounded += 1;
            }
        }
        ((rounded << shift) >> 24) as u32
    }
}

/// The smallest whole number below 65,536 whose seeding gives `state`, if
/// any. Used to choose between seed states that the received frames cannot
/// tell apart.
pub fn smallest_seeding_number(state: u32) -> Option<u32> {
    (0..1u32 << 16).find(|&n| Rnd::seeded(n).state == state)
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The exact draw, by rational arithmetic: the single-precision product
    /// is the real product rounded to 24 significant bits, ties to even.
    fn reference(state: u32, m: u32) -> u32 {
        let p = state as u128 * m as u128;
        if p == 0 {
            return 0;
        }
        let bits = 128 - p.leading_zeros();
        let shift = bits.saturating_sub(24);
        let q = p >> shift;
        let r = p - (q << shift);
        let up =
            shift > 0 && (2 * r > (1u128 << shift) || (2 * r == (1u128 << shift) && q & 1 == 1));
        let q = q + up as u128;
        ((q << shift) >> 24) as u32
    }

    #[test]
    fn draws_stay_in_range_and_match_the_rational_reference() {
        let mut r = Rnd::at(0x12_3456);
        for m in [1u32, 2, 3, 7, 8, 11, 21, 96, 300, 612, 7150, 65535] {
            for _ in 0..2000 {
                let before = r.state;
                let v = r.draw(m);
                let mut s = Rnd::at(before);
                s.step();
                assert!(v < m, "{v} of {m}");
                assert_eq!(v, reference(s.state, m));
            }
        }
    }

    #[test]
    fn rounding_to_single_precision_never_reaches_m() {
        // The largest state times m is m short of m * 2^24, never within
        // half a single-precision step of it, so no draw equals m (a
        // permutation drawn by rejection relies on that).
        for m in 1..=65535u32 {
            assert!(reference(LCG_MASK, m) < m, "{m}");
        }
    }

    #[test]
    fn draw_of_two_is_the_top_bit() {
        let mut r = Rnd::at(0x00_0001);
        for _ in 0..5000 {
            let v = r.draw(2);
            assert_eq!(v, r.state >> 23);
        }
    }

    #[test]
    fn the_generator_has_full_period() {
        // a - 1 divisible by 4 and c odd: period 2^24 (Hull-Dobell).
        assert_eq!((LCG_MUL - 1) % 4, 0);
        assert_eq!(LCG_ADD % 2, 1);
        let mut r = Rnd::at(0);
        let mut n = 0u32;
        loop {
            r.step();
            n += 1;
            if r.state == 0 {
                break;
            }
        }
        assert_eq!(n, 1 << 24);
    }

    #[test]
    fn seeding_keeps_the_low_byte_and_is_found_again() {
        for n in [0u32, 1, 2, 3, 100, 12345, 65535] {
            let s = Rnd::seeded(n).state;
            assert_eq!(s & 0xFF, LCG_RESET & 0xFF);
            let first = smallest_seeding_number(s);
            assert!(first.is_some_and(|f| f <= n));
            assert_eq!(first.map(|f| Rnd::seeded(f).state), Some(s));
        }
    }
}
