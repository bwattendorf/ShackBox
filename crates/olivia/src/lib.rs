//! Olivia MFSK for ShackBox.
//!
//! Olivia (Pawel Jalocha, SP9VRC) sends 7-bit characters in blocks. A
//! block is 64 symbols; each symbol is one of `tones` tones, so it carries
//! `bits = log2(tones)` bits, and a block carries `bits` characters. Each
//! character becomes a 64-bit Walsh (Hadamard) code word, is scrambled
//! with a fixed pseudo-random sequence (rotated 13 bits further for each
//! character of the block) and spread over the 64 symbols, one bit per
//! symbol, at a bit position that steps by one from symbol to symbol. The
//! symbol value is Gray coded to a tone. Tones are `bandwidth / tones` Hz
//! apart and the symbol rate is the same number in baud.
//!
//! - [`code`]: Walsh code, fast Hadamard transform, scrambling,
//!   interleaving and Gray code: characters to a block of tone numbers,
//!   and soft bits back to characters.
//! - [`modulator`]: queued text to audio; each symbol is a tone burst two
//!   symbols long with a raised-cosine (Hann) envelope, overlapping its
//!   neighbours, and a random +-90 degree phase step.
//! - [`rx`]: 12 kHz audio to text. Mixed to baseband, filtered, reduced to
//!   2 or 4 kHz, a Hann-windowed spectrum every quarter symbol, soft bits
//!   for every frequency offset in quarter tone steps over +-2 tone
//!   spacings, and the block search: every quarter symbol and every offset
//!   is tried as a block end, and a block is printed only when its Walsh
//!   decodes are clearly better than noise gives.
//!
//! What is from the published description and what is our own choice is
//! listed in docs/PROVENANCE.md. **Not shown: compatibility with any
//! other Olivia program or station**; everything here was tested against
//! itself on synthetic audio.
//!
//! `no_std`, no allocation; tested on a PC with `cargo test`.
#![cfg_attr(not(test), no_std)]

pub mod code;
pub mod fft;
pub mod modulator;
pub mod rx;

/// Symbols in a block.
pub const BLOCK: usize = 64;
/// The most tones supported.
pub const MAX_TONES: usize = 64;
/// The most bits (characters) a symbol (block) carries.
pub const MAX_BITS: usize = 6;

/// An Olivia mode: number of tones and bandwidth.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Mode {
    tones: u16,
    bandwidth: u16,
}

impl Mode {
    /// Olivia 8/500.
    pub const O8_500: Mode = Mode {
        tones: 8,
        bandwidth: 500,
    };
    /// Olivia 16/500.
    pub const O16_500: Mode = Mode {
        tones: 16,
        bandwidth: 500,
    };
    /// Olivia 32/1000.
    pub const O32_1000: Mode = Mode {
        tones: 32,
        bandwidth: 1000,
    };
    /// Olivia 8/250.
    pub const O8_250: Mode = Mode {
        tones: 8,
        bandwidth: 250,
    };
    /// Olivia 4/250.
    pub const O4_250: Mode = Mode {
        tones: 4,
        bandwidth: 250,
    };
    /// Olivia 16/1000.
    pub const O16_1000: Mode = Mode {
        tones: 16,
        bandwidth: 1000,
    };
    /// Olivia 32/2000.
    pub const O32_2000: Mode = Mode {
        tones: 32,
        bandwidth: 2000,
    };

    /// A mode from its tones (2, 4, .. 64) and bandwidth (125, 250, 500,
    /// 1000 or 2000 Hz), or `None` when the pair is not supported: the
    /// receiver takes 16 to 256 points a symbol at its reduced rate (2 kHz
    /// up to 1000 Hz wide, 4 kHz at 2000), which leaves out the very slow
    /// (64/250, 32/125, 64/125, 128 and 256 tones) and very fast pairs
    /// (2/500 and wider, 4/1000 and wider, 8/2000 is in, 4/2000 is not).
    pub const fn new(tones: u16, bandwidth: u16) -> Option<Mode> {
        if !matches!(tones, 2 | 4 | 8 | 16 | 32 | 64) {
            return None;
        }
        if !matches!(bandwidth, 125 | 250 | 500 | 1000 | 2000) {
            return None;
        }
        let m = Mode { tones, bandwidth };
        let n = m.rx_points();
        if n < 16 || n > 256 {
            return None;
        }
        // The band and the +-2 tone search must sit in the flat part of
        // the receiver's decimation filter (0.38 of the reduced rate).
        let edge = bandwidth as u32 * 50 + 2 * 100 * bandwidth as u32 / tones as u32;
        if edge > 38 * m.rx_rate() {
            return None;
        }
        Some(m)
    }

    /// Codes used by the C interface: tones and bandwidth in Hz.
    pub fn from_c(tones: i32, bandwidth: i32) -> Option<Mode> {
        let t = u16::try_from(tones).ok()?;
        let b = u16::try_from(bandwidth).ok()?;
        Mode::new(t, b)
    }

    /// Number of tones.
    pub const fn tones(self) -> usize {
        self.tones as usize
    }

    /// Bandwidth in Hz.
    pub const fn bandwidth(self) -> u32 {
        self.bandwidth as u32
    }

    /// Bits a symbol, which is also characters a block.
    pub const fn bits(self) -> usize {
        self.tones.trailing_zeros() as usize
    }

    /// Symbols a second, which is also the tone spacing in Hz.
    pub fn baud(self) -> f32 {
        self.bandwidth as f32 / self.tones as f32
    }

    /// Samples in one symbol at `rate`, or `None` when that is not whole.
    pub fn symbol_samples(self, rate: u32) -> Option<u32> {
        let num = rate.checked_mul(self.tones as u32)?;
        if rate == 0 || num % self.bandwidth as u32 != 0 {
            return None;
        }
        Some(num / self.bandwidth as u32)
    }

    /// The receiver's reduced sample rate (2000 or 4000 Hz).
    pub const fn rx_rate(self) -> u32 {
        if self.bandwidth <= 1000 {
            2000
        } else {
            4000
        }
    }

    /// Points a symbol at the receiver's reduced rate.
    pub const fn rx_points(self) -> usize {
        (self.rx_rate() * self.tones as u32 / self.bandwidth as u32) as usize
    }

    /// Audio frequency of tone `k` for a signal centred on `centre` Hz:
    /// the tones fill the band with half a spacing left at each edge.
    pub fn tone_hz(self, centre: f32, k: usize) -> f32 {
        centre - self.bandwidth as f32 / 2.0 + self.baud() * (k as f32 + 0.5)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn common_modes_are_supported_with_whole_symbols() {
        for m in [
            Mode::O8_500,
            Mode::O16_500,
            Mode::O32_1000,
            Mode::O8_250,
            Mode::O4_250,
            Mode::O16_1000,
            Mode::O32_2000,
        ] {
            assert_eq!(Mode::new(m.tones, m.bandwidth), Some(m));
            for r in [8000u32, 12_000, 16_000, 24_000, 48_000] {
                let n = m.symbol_samples(r).unwrap();
                assert!((n as f32 * m.baud() - r as f32).abs() < 1e-3);
            }
            assert_eq!(1usize << m.bits(), m.tones());
            // spacing equals the symbol rate
            assert!((m.tone_hz(1500.0, 1) - m.tone_hz(1500.0, 0) - m.baud()).abs() < 1e-3);
            // the band is centred
            let lo = m.tone_hz(1500.0, 0);
            let hi = m.tone_hz(1500.0, m.tones() - 1);
            assert!(((lo + hi) / 2.0 - 1500.0).abs() < 1e-3);
            assert!((hi - lo + m.baud() - m.bandwidth() as f32).abs() < 1e-3);
        }
    }

    #[test]
    fn refusals() {
        assert_eq!(Mode::new(3, 500), None);
        assert_eq!(Mode::new(8, 600), None);
        assert_eq!(Mode::new(128, 1000), None);
        assert_eq!(Mode::new(64, 250), None);
        assert_eq!(Mode::new(4, 2000), None);
        assert_eq!(Mode::from_c(-8, 500), None);
        assert_eq!(Mode::O8_500.symbol_samples(11_025), None);
        assert_eq!(Mode::O8_500.symbol_samples(0), None);
    }
}
