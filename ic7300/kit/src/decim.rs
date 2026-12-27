//! 48 kHz to 12 kHz, in whole numbers: it runs in the radio's audio
//! interrupt, where floating point is not allowed. No block copies either,
//! as the C library's may use the floating-point registers.
//!
//! A 48-tap filter (Kaiser window), flat within 0.1 dB to 4 kHz and 59 dB
//! down from 8 kHz up, where sounds would fold back below 4 kHz.

/// Samples the radio gives a call.
pub const BLOCK: usize = 36;
/// Samples that come out of one call.
pub const OUT: usize = BLOCK / 4;

/// Half of the filter (it is symmetric), 32768 = 1.
const HALF: [i16; 24] = [
    -2, -10, -17, -11, 17, 60, 84, 47, -62, -196, -252, -132, 166, 500, 620, 318, -393, -1183,
    -1492, -797, 1069, 3730, 6349, 7971,
];

/// All zeros is a valid, silent start.
#[derive(Default)]
pub struct Decimator {
    h: Hist,
    p: usize,
}

struct Hist([i16; 64]);
impl Default for Hist {
    fn default() -> Self {
        Hist([0; 64])
    }
}

impl Decimator {
    /// One block in, every fourth sample to `out`.
    #[inline(always)]
    pub fn push(&mut self, x: &[i16; BLOCK], mut out: impl FnMut(i16)) {
        for (k, &v) in x.iter().enumerate() {
            self.h.0[self.p & 63] = v;
            self.p = self.p.wrapping_add(1);
            if k & 3 != 3 {
                continue;
            }
            let newest = self.p.wrapping_sub(1);
            let mut acc = 1 << 14;
            for (j, &c) in HALF.iter().enumerate() {
                let a = self.h.0[newest.wrapping_sub(j) & 63] as i32;
                let b = self.h.0[newest.wrapping_sub(47 - j) & 63] as i32;
                acc += c as i32 * (a + b);
            }
            let y = acc >> 15;
            out(if y > 32767 {
                32767
            } else if y < -32768 {
                -32768
            } else {
                y as i16
            });
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::f64::consts::PI;

    /// The level out of a tone in, dB.
    fn gain(hz: f64) -> f64 {
        let mut d = Decimator::default();
        let (mut sum, mut n) = (0.0, 0);
        for b in 0..400 {
            let x: [i16; BLOCK] = core::array::from_fn(|i| {
                (10_000.0 * (2.0 * PI * hz * (b * BLOCK + i) as f64 / 48_000.0).sin()).round()
                    as i16
            });
            d.push(&x, |y| {
                if b > 2 {
                    sum += (y as f64).powi(2);
                    n += 1;
                }
            });
        }
        10.0 * (sum / n as f64 / 5e7).log10()
    }

    #[test]
    fn flat_where_the_modes_are_and_no_aliases() {
        for f in [100.0, 980.0, 1500.0, 2700.0, 3900.0] {
            assert!(gain(f).abs() < 0.1, "{f} Hz: {}", gain(f));
        }
        for f in [8_100.0, 10_500.0, 13_000.0, 20_000.0, 23_900.0] {
            assert!(gain(f) < -55.0, "{f} Hz: {}", gain(f));
        }
    }

    #[test]
    fn the_loudest_input_does_not_wrap() {
        // The input that adds up worst: each sample's sign the tap's own.
        for sign in [1i32, -1] {
            let mut d = Decimator::default();
            let mut far = 0i32;
            for shift in 0..48usize {
                for b in 0..4usize {
                    let x: [i16; BLOCK] = core::array::from_fn(|i| {
                        let t = (b * BLOCK + i + shift) % 48;
                        let c = HALF[t.min(47 - t)] as i32 * sign;
                        if c > 0 {
                            32767
                        } else {
                            -32768
                        }
                    });
                    d.push(&x, |y| {
                        far = if sign > 0 {
                            far.max(y as i32)
                        } else {
                            far.min(y as i32)
                        }
                    });
                }
            }
            assert_eq!(far, if sign > 0 { 32767 } else { -32768 });
        }
    }
}
