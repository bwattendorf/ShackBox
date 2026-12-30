//! FT4: the contest mode beside FT8. Receive, and a frequency-path
//! transmitter ([`Modulator`]) that keys nothing itself.
//!
//! From Franke, Somerville and Taylor, "The FT4 and FT8 Communication
//! Protocols", QEX July/August 2020 (sections 4 and 5, Tables 3 and 4,
//! Appendix A):
//!
//! - the same 77-bit messages, CRC-14 and LDPC (174,91) code as FT8;
//! - for FT4 only, the 77 message bits are XORed with a published
//!   pseudo-random sequence before the CRC and parity are computed, and
//!   the receiver XORs again to restore them ([`SCRAMBLE`]);
//! - 4-tone continuous-phase FSK, two code bits a symbol by the Gray code
//!   of Table 3 (00, 01, 11, 10 for tones 0..3), symbol length T = 0.048 s
//!   (576 samples at 12 kHz), modulation index 1 (tones 20.833 Hz apart),
//!   Gaussian-smoothed frequency pulses with BT = 1;
//! - 87 data symbols in three groups of 29, four different 4x4 Costas
//!   arrays, and a ramp symbol R of tone 0 at each end:
//!   R S1 MA S2 MB S3 MC S4 R, 105 symbols (5.04 s).
//!
//! Not in the paper, and taken from elsewhere:
//! - the 7.5 s T/R cycle: the WSJT-X User Guide ("FT4 is faster still
//!   (7.5 s T/R sequences)") and kgoba/ft8_lib (MIT, `FT4_SLOT_TIME`);
//! - the bit order within a symbol (the first of each pair of code bits is
//!   the left one of Table 3's pairs) is our reading of the paper, checked
//!   against kgoba/ft8_lib's `ft4_encode` (MIT), as are the Costas arrays,
//!   Gray code and sequence above (all the same there);
//! - **assumed**: the transmission starts 0.5 s into the cycle, as FT8's
//!   does (the paper gives 0.5 s for FT8); the receiver searches from 1 s
//!   early to 1.5 s late, so this only shifts the reported time.
//!
//! The decoder has been tested only against our own synthesised signals,
//! never against a real FT4 transmission or recording.

use crate::rx::{frames_for, samples_for, Proto, Rx, MAX_SYMBOLS};

/// Channel symbols in a transmission.
pub const SYMBOLS: usize = 105;
/// Samples in a symbol at 12 kHz (T = 0.048 s).
pub const SYMBOL_SAMPLES: usize = 576;
/// Tone spacing, Hz: 12000 / 576.
pub const TONE_HZ: f32 = 12_000.0 / SYMBOL_SAMPLES as f32;
/// The T/R cycle, milliseconds.
pub const SLOT_MS: u32 = 7_500;

/// The four Costas arrays (QEX 2020, section 4).
pub const COSTAS: [[u8; 4]; 4] = [[0, 1, 3, 2], [1, 0, 2, 3], [2, 3, 1, 0], [3, 2, 0, 1]];
/// Where each starts in the 105 symbols: after the ramp, and after each
/// group of 29 data symbols.
pub const SYNC_AT: [usize; 4] = [1, 34, 67, 100];
/// Code bits (two, as a number) to tone (QEX 2020, Table 3).
pub const GRAY: [u8; 4] = [0, 1, 3, 2];

/// The pseudo-random sequence XORed into the 77 message bits (QEX 2020,
/// Appendix A), MSB first; the last three bits of the tenth byte are not
/// message bits and are zero.
pub const SCRAMBLE: [u8; 10] = [0x4A, 0x5E, 0x89, 0xB4, 0xB0, 0x8A, 0x79, 0x55, 0xBE, 0x28];

/// The channel symbol carrying data symbol `k` (0..87).
pub fn data_symbol(k: usize) -> usize {
    // R and S1 first, then four sync symbols after every 29 data symbols.
    5 + k + 4 * (k / 29)
}

/// The 77 payload bits XORed with [`SCRAMBLE`] (doing it twice restores
/// them).
pub fn scramble(payload: &[u8; 10]) -> [u8; 10] {
    let mut p = *payload;
    for (b, m) in p.iter_mut().zip(SCRAMBLE) {
        *b ^= m;
    }
    p[9] &= 0xF8;
    p
}

/// The 105 tones (0..=3) of a payload.
pub fn symbols(payload: &[u8; 10]) -> [u8; SYMBOLS] {
    let cw = crate::codeword(&crate::add_crc(&scramble(payload)));
    let mut s = [0u8; SYMBOLS];
    for (blk, at) in SYNC_AT.iter().enumerate() {
        s[*at..*at + 4].copy_from_slice(&COSTAS[blk]);
    }
    for k in 0..crate::N / 2 {
        let v = (cw[2 * k] << 1) | cw[2 * k + 1];
        s[data_symbol(k)] = GRAY[v as usize];
    }
    // s[0] and s[104], the ramp symbols, stay tone 0.
    s
}

pub(crate) fn tones(p: &[u8; 10]) -> [u8; MAX_SYMBOLS] {
    let mut t = [0u8; MAX_SYMBOLS];
    t[..SYMBOLS].copy_from_slice(&symbols(p));
    t
}

/// FT4 as the receiver sees it.
pub static FT4: Proto = Proto {
    sym: SYMBOL_SAMPLES,
    tones: 4,
    bits: 2,
    symbols: SYMBOLS,
    sync: &[
        (SYNC_AT[0], &COSTAS[0]),
        (SYNC_AT[1], &COSTAS[1]),
        (SYNC_AT[2], &COSTAS[2]),
        (SYNC_AT[3], &COSTAS[3]),
    ],
    gray: &GRAY,
    ft4: true,
    scramble: Some(SCRAMBLE),
    fft_n1: 128,
    fft_n2: 9,
    // 10 bins of 10.42 Hz: from 104 Hz.
    bin0: 10,
    // Frames are 12 ms: starts from 0.5 s before the cycle (1 s early) to
    // 2 s into it (1.5 s late; the signal then ends at 7.04 s).
    min_start: -42,
    max_start: 167,
    // Half of FT8's: a cycle is half as long, and with noise alone most of
    // a round is candidates failing the LDPC decoder. On the PC this made a
    // round 0.4-0.5 of FT8's (from 0.7-1.1) with the same single-signal
    // sensitivity; a band with more than 60 sync peaks loses its weakest.
    candidates: 60,
};

/// Frames in a cycle (7.5 s), samples kept, bins kept (104 to 3104 Hz),
/// transform size.
pub const FRAMES: usize = frames_for(90_000, SYMBOL_SAMPLES);
const SAMPLES: usize = samples_for(FRAMES, SYMBOL_SAMPLES);
pub const BINS: usize = 288;
const FFT: usize = 2 * SYMBOL_SAMPLES;

/// The FT4 receiver: [`crate::rx::Rx`] with FT4's sizes (about 370 kB).
pub type Receiver = Rx<SAMPLES, FRAMES, BINS, FFT>;

impl Receiver {
    pub const fn new() -> Self {
        Rx::with(&FT4)
    }
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}

// ---- transmit ---------------------------------------------------------------

/// Frequency samples in an FT4 symbol at Open705's 24 kHz transmit rate
/// (576 at 12 kHz).
pub const TX_SAMPLES_PER_SYMBOL: u32 = 2 * SYMBOL_SAMPLES as u32;
/// Frequency samples in a transmission (5.04 s at 24 kHz). A multiple of
/// 3, so a transmission ends on a whole call of `LINK_TX_PER` samples.
pub const TX_TOTAL_SAMPLES: u32 = SYMBOLS as u32 * TX_SAMPLES_PER_SYMBOL;

/// Table steps per symbol: 1152 / 64 = 18 samples a step.
const TX_STEPS: usize = 64;
const TX_STEP_SAMPLES: u32 = TX_SAMPLES_PER_SYMBOL / TX_STEPS as u32;
const TX_TABLE: usize = 3 * TX_STEPS + 1;
/// The paper's bandwidth-time product for FT4's frequency pulses.
const TX_BT: f32 = 1.0;

/// Tone `k` (0..=3) above the lowest, Q15 of 4000 Hz: 20.833 Hz is
/// 512/3 = 170.67 units, rounded to the nearest unit (under 0.05 Hz off).
pub const fn tone_q15(k: u32) -> i32 {
    ((k * 512 + 1) / 3) as i32
}

/// FT4's transmitter for Open705's frequency path: the 105 channel symbols
/// ([`symbols`]) to frequency samples at 24 kHz, Q15 of 4000 Hz (8.192
/// units a hertz), as the SHARC's digital-mode FM modulator takes them
/// (in USB that is a carrier at dial + the frequency: the same signal as
/// an FT4 audio tone).
///
/// The frequency is the sum of Gaussian-smoothed pulses with BT = 1, as
/// the paper describes (each pulse spans three symbols; ends repeat the
/// end tones), so it is continuous-phase 4-GFSK. The paper's raised-cosine
/// *amplitude* ramp over the first and last symbol cannot be made on this
/// path (it sets frequency, not level): the transmitter's own keying ramp
/// is all there is, which is one thing the bench check must look at.
///
/// Samples only: nothing here keys a radio. Whether they ever go out is
/// the firmware's transmit check (SET > Function > Transmit, OFF by
/// default; the power ceiling, 1 % by default; the SWR trip; the
/// watchdog). Not checked against a real FT4 receiver or on the air.
#[derive(Clone, Debug)]
pub struct Modulator {
    symbols: [u8; SYMBOLS],
    pos: u32,
    offset_q15: i32,
    /// The Gaussian pulse, Q15, over -1.5..1.5 symbols.
    pulse: [i32; TX_TABLE],
    built: bool,
}

impl Modulator {
    pub const fn new() -> Self {
        Modulator {
            symbols: [0; SYMBOLS],
            pos: TX_TOTAL_SAMPLES, // finished until `start`
            offset_q15: 0,
            pulse: [0; TX_TABLE],
            built: false,
        }
    }

    /// Frequency of the lowest tone above the dial frequency, in Hz
    /// (0..=3000 less the 63 Hz the four tones span).
    pub fn set_offset_hz(&mut self, hz: i32) {
        self.offset_q15 = hz.clamp(0, 3000 - 63) * 8192 / 1000;
    }

    fn build(&mut self) {
        if self.built {
            return;
        }
        // g(t) = (erf(c (t + 1/2)) - erf(c (t - 1/2))) / 2, c = pi sqrt(2/ln2) BT
        let c = core::f32::consts::PI * libm::sqrtf(2.0 / core::f32::consts::LN_2) * TX_BT;
        for (i, p) in self.pulse.iter_mut().enumerate() {
            let t = i as f32 / TX_STEPS as f32 - 1.5;
            let g = 0.5 * (libm::erff(c * (t + 0.5)) - libm::erff(c * (t - 0.5)));
            *p = libm::roundf(g * 32768.0) as i32;
        }
        self.built = true;
    }

    /// Begin a transmission of `symbols` (from [`symbols`]) from the first.
    pub fn start(&mut self, symbols: &[u8; SYMBOLS]) {
        self.build();
        self.symbols = *symbols;
        self.pos = 0;
    }

    /// Stop now: no more samples.
    pub fn abort(&mut self) {
        self.pos = TX_TOTAL_SAMPLES;
    }

    /// Still has samples to give.
    pub fn busy(&self) -> bool {
        self.pos < TX_TOTAL_SAMPLES
    }

    /// Symbols finished so far (0..=105).
    pub fn symbols_sent(&self) -> usize {
        (self.pos / TX_SAMPLES_PER_SYMBOL) as usize
    }

    fn tone_at(&self, i: i32) -> i32 {
        let j = i.clamp(0, SYMBOLS as i32 - 1) as usize;
        let s = self.symbols.get(j).copied().unwrap_or(0);
        tone_q15(u32::from(s & 3))
    }

    fn weight(&self, idx: usize, frac: i32) -> i32 {
        let a = self.pulse.get(idx).copied().unwrap_or(0);
        let b = self.pulse.get(idx + 1).copied().unwrap_or(0);
        (a * (TX_STEP_SAMPLES as i32 - frac) + b * frac) / TX_STEP_SAMPLES as i32
    }

    /// The next frequency sample, or `None` when the transmission is done.
    pub fn next_sample(&mut self) -> Option<i16> {
        if self.pos >= TX_TOTAL_SAMPLES {
            return None;
        }
        let i = (self.pos / TX_SAMPLES_PER_SYMBOL) as i32;
        let s = self.pos % TX_SAMPLES_PER_SYMBOL;
        self.pos += 1;
        let step = (s / TX_STEP_SAMPLES) as usize;
        let frac = (s % TX_STEP_SAMPLES) as i32;
        let mut acc = 0i32;
        // The pulse centred on symbol i+d, at the time of this sample.
        for d in -1i32..=1 {
            let idx = step + TX_STEPS * (1 - d) as usize;
            acc += self.weight(idx, frac) * self.tone_at(i + d);
        }
        // The three weights sum to 32768 up to the table's rounding.
        Some((self.offset_q15 + ((acc + 16384) >> 15)) as i16)
    }
}

impl Default for Modulator {
    fn default() -> Self {
        Self::new()
    }
}

/// Milliseconds from `ms` until the next FT4 cycle starts, 0 when one
/// starts now. `ms` is any millisecond count whose zero is a cycle start:
/// the milliseconds of the UTC minute or of the UTC day (both whole
/// numbers of 7.5 s cycles). Transmission starts 0.5 s into the cycle
/// (assumed as FT8's: see the module notes); the caller adds that.
pub const fn ms_to_cycle(ms: u32) -> u32 {
    (SLOT_MS - ms % SLOT_MS) % SLOT_MS
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The sequence as printed in the paper's Appendix A.
    const PAPER: &str = "0100101001011110100010\
                         0110110100101100001000\
                         1010011110010101010110\
                         11111000101";

    #[test]
    fn the_scrambling_sequence_is_the_papers() {
        assert_eq!(PAPER.len(), 77);
        for (i, c) in PAPER.bytes().enumerate() {
            let bit = (SCRAMBLE[i / 8] >> (7 - i % 8)) & 1;
            assert_eq!(bit, c - b'0', "bit {i}");
        }
        assert_eq!(SCRAMBLE[9] & 0x07, 0, "only 77 bits");
    }

    #[test]
    fn scrambling_twice_restores_the_message() {
        let p = crate::message::pack("CQ K1ABC FN42").unwrap();
        assert_ne!(scramble(&p), p);
        assert_eq!(scramble(&scramble(&p)), p);
    }

    #[test]
    fn the_layout_is_ramp_sync_data_and_the_costas_arrays_differ() {
        let s = symbols(&crate::message::pack("CQ K1ABC FN42").unwrap());
        assert_eq!((s[0], s[104]), (0, 0));
        for (blk, at) in SYNC_AT.iter().enumerate() {
            assert_eq!(&s[*at..*at + 4], &COSTAS[blk]);
        }
        // Every symbol is ramp, sync or data, exactly once.
        let mut used = [0u8; SYMBOLS];
        used[0] += 1;
        used[104] += 1;
        for at in SYNC_AT {
            for u in &mut used[at..at + 4] {
                *u += 1;
            }
        }
        for k in 0..87 {
            used[data_symbol(k)] += 1;
        }
        assert!(used.iter().all(|&u| u == 1), "{used:?}");
        assert!(s.iter().all(|&t| t < 4));
        // Each array uses each tone once, and no two are the same.
        for (i, a) in COSTAS.iter().enumerate() {
            let mut t = *a;
            t.sort_unstable();
            assert_eq!(t, [0, 1, 2, 3]);
            assert!(COSTAS[i + 1..].iter().all(|b| b != a));
        }
    }

    #[test]
    fn the_gray_code_is_table_3_and_neighbouring_tones_differ_in_one_bit() {
        // Table 3: symbol 0 = 00, 1 = 01, 2 = 11, 3 = 10.
        let bits_of_tone = [0b00u8, 0b01, 0b11, 0b10];
        for (bits, &tone) in GRAY.iter().enumerate() {
            assert_eq!(bits_of_tone[tone as usize] as usize, bits);
        }
        for t in 0..3 {
            assert_eq!((bits_of_tone[t] ^ bits_of_tone[t + 1]).count_ones(), 1);
        }
    }

    #[test]
    fn the_data_tones_carry_the_codeword_of_the_scrambled_message_two_bits_each() {
        for text in ["CQ K1ABC FN42", "K1ABC W1AW -15", "W1AW K1ABC RR73"] {
            let p = crate::message::pack(text).unwrap();
            let s = symbols(&p);
            let cw = crate::codeword(&crate::add_crc(&scramble(&p)));
            let inverse = [0u8, 1, 3, 2]; // tone to bits
            for k in 0..87 {
                let v = inverse[s[data_symbol(k)] as usize];
                assert_eq!(
                    (v >> 1, v & 1),
                    (cw[2 * k], cw[2 * k + 1]),
                    "{text} symbol {k}"
                );
            }
            // And the CRC is over the scrambled bits: the plain ones fail it.
            let a91 = crate::add_crc(&scramble(&p));
            assert_eq!(crate::check_crc(&a91), Some(scramble(&p)));
        }
    }

    #[test]
    fn the_sizes_fit_a_cycle() {
        assert_eq!(FRAMES, 622);
        assert_eq!(SAMPLES, 90_000);
        assert_eq!(FFT, FT4.fft_n1 * FT4.fft_n2);
        // The bins kept reach 3 kHz plus a signal's width.
        assert!((FT4.bin0 + BINS) as f32 * FT4.bin_hz() >= 3000.0 + 4.0 * TONE_HZ);
        // The latest start still ends inside the cycle.
        let end = FT4.max_start as usize * SYMBOL_SAMPLES / 4 + SYMBOLS * SYMBOL_SAMPLES;
        assert!(end <= SAMPLES);
        assert!((TONE_HZ - 20.833).abs() < 0.001);
    }
}
