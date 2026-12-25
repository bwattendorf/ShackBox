//! 8-FSK audio to tribit tone values (MIL-STD-188-141 Appendix A).
//!
//! Eight tones 750..2500 Hz, 250 Hz apart, each 8 ms long (125 symbols a
//! second). A Goertzel at each of the eight frequencies over one symbol
//! gives its energy; the strongest tone is the symbol, mapped back to its
//! tribit (octal) value through [`crate::code::FREQ_HZ`]. The sample rate is
//! a multiple of 125 so a symbol is a whole number of samples and each tone
//! lands on an exact Goertzel bin (no leakage).
//!
//! Symbol timing: the bank is evaluated several times across each symbol and
//! the best-aligned window (the one whose strongest tone holds the largest
//! share of the energy) is taken, which tracks the symbol clock of a
//! continuous ALE transmission. No floating point crosses the C interface;
//! inside, `f32` and `libm` are used. No allocation.

use crate::code::FREQ_HZ;

/// Longest symbol supported: 8 ms at 24000 Hz.
pub const LMAX: usize = 192;

/// One demodulated symbol.
#[derive(Clone, Copy, Debug, Default)]
pub struct Sym {
    /// The tribit (octal) value 0..=7 of the strongest tone.
    pub tone: u8,
    /// The strongest tone's share of the total tone energy, 0..=255
    /// (255 = all energy in one tone): a soft confidence.
    pub conf: u8,
}

pub struct Demod {
    l: usize,          // samples a symbol
    hop: usize,        // samples between evaluations
    coeff: [f32; 8],   // Goertzel coefficients
    ring: [f32; LMAX], // the last `l` samples
    widx: usize,       // next write position in the ring
    filled: usize,     // samples held (up to l)
    since: usize,      // samples since the last symbol decision
    to_hop: usize,     // samples until the next evaluation
    best_e: f32,       // best window's strongest-tone energy this symbol
    best_tot: f32,     // that window's total energy
    best_tone: u8,
    have: bool,
}

impl Demod {
    /// A demodulator for `rate` Hz (a multiple of 125, so that a symbol is a
    /// whole number of samples, 24..=192). `None` otherwise.
    pub fn new(rate: u32) -> Option<Demod> {
        if rate == 0 || !rate.is_multiple_of(125) {
            return None;
        }
        let l = (rate / 125) as usize;
        if !(24..=LMAX).contains(&l) {
            return None;
        }
        let mut coeff = [0.0f32; 8];
        for (c, &f) in coeff.iter_mut().zip(FREQ_HZ.iter()) {
            let k = (f as usize * l) / rate as usize; // exact integer bin
            let w = 2.0 * core::f32::consts::PI * k as f32 / l as f32;
            *c = 2.0 * libm::cosf(w);
        }
        let hop = (l / 8).max(1);
        Some(Demod {
            l,
            hop,
            coeff,
            ring: [0.0; LMAX],
            widx: 0,
            filled: 0,
            since: 0,
            to_hop: hop,
            best_e: -1.0,
            best_tot: 0.0,
            best_tone: 0,
            have: false,
        })
    }

    pub fn reset(&mut self) {
        self.ring = [0.0; LMAX];
        self.widx = 0;
        self.filled = 0;
        self.since = 0;
        self.to_hop = self.hop;
        self.best_e = -1.0;
        self.best_tot = 0.0;
        self.best_tone = 0;
        self.have = false;
    }

    /// Push audio samples; `emit` is called once per symbol, in order.
    pub fn push(&mut self, x: &[i16], emit: &mut impl FnMut(Sym)) {
        for &s in x {
            self.ring[self.widx] = s as f32;
            self.widx = if self.widx + 1 == self.l {
                0
            } else {
                self.widx + 1
            };
            if self.filled < self.l {
                self.filled += 1;
            }
            self.since += 1;
            self.to_hop -= 1;
            if self.to_hop == 0 {
                self.to_hop = self.hop;
                if self.filled >= self.l {
                    self.evaluate();
                }
            }
            if self.since >= self.l {
                self.since -= self.l;
                if self.have {
                    let conf = if self.best_tot > 0.0 {
                        (255.0 * self.best_e / self.best_tot).min(255.0) as u8
                    } else {
                        0
                    };
                    emit(Sym {
                        tone: self.best_tone,
                        conf,
                    });
                }
                self.best_e = -1.0;
                self.best_tot = 0.0;
                self.have = false;
            }
        }
    }

    /// One Goertzel-bank evaluation over the trailing `l` samples; keeps the
    /// most concentrated window seen in the current symbol.
    fn evaluate(&mut self) {
        // Read the ring oldest-first.
        let start = self.widx; // oldest sample is at widx (ring is full)
        let mut energies = [0.0f32; 8];
        for (t, &c) in self.coeff.iter().enumerate() {
            let mut s0 = 0.0f32;
            let mut s1 = 0.0f32;
            let mut idx = start;
            for _ in 0..self.l {
                let x = self.ring[idx];
                let s = x + c * s0 - s1;
                s1 = s0;
                s0 = s;
                idx = if idx + 1 == self.l { 0 } else { idx + 1 };
            }
            energies[t] = s0 * s0 + s1 * s1 - c * s0 * s1;
        }
        let mut best = 0usize;
        let mut tot = 0.0f32;
        for (t, &e) in energies.iter().enumerate() {
            tot += e;
            if e > energies[best] {
                best = t;
            }
        }
        let e = energies[best];
        // Most concentrated window wins the symbol: highest strongest-tone
        // share of the window energy.
        let share = if tot > 0.0 { e / tot } else { 0.0 };
        let best_share = if self.best_tot > 0.0 {
            self.best_e / self.best_tot
        } else {
            -1.0
        };
        if !self.have || share > best_share {
            self.best_e = e;
            self.best_tot = tot;
            self.best_tone = best as u8;
            self.have = true;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tone_audio(tones: &[u8], rate: u32, amp: f32) -> Vec<i16> {
        let l = (rate / 125) as usize;
        let mut out = Vec::new();
        let mut ph = 0.0f32;
        for &t in tones {
            let f = FREQ_HZ[t as usize] as f32;
            for _ in 0..l {
                ph += 2.0 * core::f32::consts::PI * f / rate as f32;
                out.push((amp * libm::sinf(ph)) as i16);
            }
        }
        out
    }

    #[test]
    fn reads_clean_tones_at_every_rate() {
        for &rate in &[8000u32, 12000, 16000, 24000] {
            let seq: Vec<u8> = (0..49).map(|i| (i % 8) as u8).collect();
            let audio = tone_audio(&seq, rate, 8000.0);
            let mut d = Demod::new(rate).unwrap();
            let mut got = Vec::new();
            d.push(&audio, &mut |s| got.push(s.tone));
            // Allow a lead-in symbol before timing settles; match the tail.
            assert!(got.len() >= 48, "rate {rate}: only {} symbols", got.len());
            let tail = &got[got.len() - 48..];
            let want = &seq[1..49];
            assert_eq!(tail, want, "rate {rate}");
        }
    }

    #[test]
    fn refuses_bad_rate() {
        assert!(Demod::new(11_025).is_none());
        assert!(Demod::new(0).is_none());
        assert!(Demod::new(2000).is_none()); // l = 16, too short
    }
}
