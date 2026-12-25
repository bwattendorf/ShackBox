//! SELCAL decoder: a Goertzel tone bank, a per-block two-tone classifier
//! and a pulse/gap/pulse state machine.
//!
//! A SELCAL transmission is two tone pulses: pulse 1 is two of the tones
//! sounded together for about one second, then about 0.2 s of silence,
//! then pulse 2, two more tones for about one second. The four tones
//! name the four code characters (two per pulse). This decoder pushes
//! AM receive audio in and gives each decoded code out; it never
//! transmits and never connects anywhere.
//!
//! False alarms on speech and noise are kept out by three tests on every
//! block (see [`Params`]): the energy must sit almost entirely on exactly
//! two of the SELCAL tone frequencies (a voice spreads its energy and
//! wanders off the exact frequencies), the two must be comparable in
//! level (the standard sends them equal), and no third tone may be close
//! behind them; and by the timing itself: a code needs a long steady
//! two-tone pulse, a short gap and a second long steady two-tone pulse,
//! which running speech does not produce.

use crate::tables::Alphabet;
use core::f32::consts::PI;
use libm::cosf;

/// How many characters a SELCAL code has.
pub const CODE_LEN: usize = 4;
const MAX_TONES: usize = 32;

/// Thresholds the classifier and the state machine use. [`Params::default`]
/// is what the crate's tests measured; see docs/cloud/selcal.md.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Params {
    /// Block length in milliseconds. The frequency resolution is
    /// `1000 / block_ms` Hz, so this must be short enough for one-second
    /// pulses yet long enough to tell neighbouring tones apart (the
    /// closest 32-set tones are 16.6 Hz apart): 100 ms gives 10 Hz.
    pub block_ms: u32,
    /// Smallest share of a block's energy (`|X|^2 / (N * sum x^2)`) that
    /// each of the two tones must carry. A single pure tone puts about
    /// 0.5 into its own bin, so two equal tones give about 0.25 each.
    pub tone_frac: f32,
    /// Smallest combined share of the two tones together. Broadband
    /// noise and voice spread their energy and fall well short of this.
    pub pair_conc: f32,
    /// The third-strongest tone's power must be at or below this fraction
    /// of the second tone's, so a block with three or more comparable
    /// tones (noise, not a clean pair) is refused.
    pub third_frac: f32,
    /// Two-tone blocks in a row (same pair) a pulse needs. At 100 ms
    /// blocks, 6 is 0.6 s: inside the 1.0 s pulse, above a short burst.
    pub min_on: u32,
    /// Silent blocks allowed in the gap before the pulse pair is given up.
    pub max_gap: u32,
}

impl Default for Params {
    fn default() -> Self {
        Self {
            block_ms: 100,
            tone_frac: 0.12,
            pair_conc: 0.30,
            third_frac: 0.55,
            min_on: 6,
            max_gap: 4,
        }
    }
}

/// A decoded SELCAL code.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Decode {
    /// The four designation characters, pulse 1 then pulse 2, each pair
    /// in the standard's collating order (e.g. `*b"ABCD"`).
    pub code: [u8; CODE_LEN],
    /// The four tone indices into the alphabet, same order as `code`.
    pub tones: [u8; CODE_LEN],
    /// `true` if `code` equals the target set with [`Decoder::set_target`].
    pub is_target: bool,
}

/// Running counts for a status display.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    /// Two-tone pulses that reached `min_on` length.
    pub pulses: u32,
    /// Codes decoded (a pulse, a gap and a second pulse).
    pub codes: u32,
    /// Codes that matched the target.
    pub targets: u32,
}

#[derive(Clone, Copy, PartialEq)]
enum StateKind {
    Idle,
    Pulse1,
    Gap,
    Pulse2,
}

/// Streaming SELCAL decoder for one alphabet and sample rate.
pub struct Decoder {
    alpha: Alphabet,
    n_tones: usize,
    rate: u32,
    params: Params,
    block_n: u32,
    // Goertzel state, one per tone.
    coeff: [f32; MAX_TONES],
    s1: [f32; MAX_TONES],
    s2: [f32; MAX_TONES],
    energy: f32,
    pos: u32,
    // State machine.
    state: StateKind,
    cur: (u8, u8),
    on: u32,
    gap: u32,
    pair1: (u8, u8),
    target: Option<[u8; CODE_LEN]>,
    stats: Stats,
}

impl Decoder {
    /// A decoder for `rate_hz` audio (4000 to 96000) with the default
    /// [`Params`]. Returns `None` for an unusable rate.
    pub fn new(alpha: Alphabet, rate_hz: u32) -> Option<Self> {
        Self::with_params(alpha, rate_hz, Params::default())
    }

    /// As [`Decoder::new`], with chosen thresholds.
    pub fn with_params(alpha: Alphabet, rate_hz: u32, params: Params) -> Option<Self> {
        if !(4000..=96_000).contains(&rate_hz) {
            return None;
        }
        if params.block_ms == 0 || params.min_on == 0 {
            return None;
        }
        let block_n = (rate_hz as u64 * params.block_ms as u64 / 1000) as u32;
        if block_n < 64 {
            return None;
        }
        let n_tones = alpha.len();
        let mut coeff = [0.0f32; MAX_TONES];
        for (i, c) in coeff.iter_mut().enumerate().take(n_tones) {
            let f = alpha.freq_hz(i)?;
            // Nyquist guard: a tone at or above half the rate cannot be
            // resolved. The 4 kHz floor keeps every SELCAL tone (<=1558 Hz)
            // well clear, but refuse anything that is not.
            if f * 2.0 >= rate_hz as f32 {
                return None;
            }
            let w = 2.0 * PI * f / rate_hz as f32;
            *c = 2.0 * cosf(w);
        }
        Some(Self {
            alpha,
            n_tones,
            rate: rate_hz,
            params,
            block_n,
            coeff,
            s1: [0.0; MAX_TONES],
            s2: [0.0; MAX_TONES],
            energy: 0.0,
            pos: 0,
            state: StateKind::Idle,
            cur: (0, 0),
            on: 0,
            gap: 0,
            pair1: (0, 0),
            target: None,
            stats: Stats::default(),
        })
    }

    /// The sample rate this decoder was built for.
    pub fn rate(&self) -> u32 {
        self.rate
    }

    /// The alphabet (16 or 32 tones).
    pub fn alphabet(&self) -> Alphabet {
        self.alpha
    }

    /// Set, or clear (`None`), the code to alert on. The characters are
    /// taken as given; use the standard's upper-case designations.
    pub fn set_target(&mut self, code: Option<[u8; CODE_LEN]>) {
        self.target = code;
    }

    /// The counts since the decoder was made (or [`Decoder::reset`]).
    pub fn stats(&self) -> Stats {
        self.stats
    }

    /// Forget all audio and the part-built code, keeping the target and
    /// the counts.
    pub fn reset(&mut self) {
        self.s1 = [0.0; MAX_TONES];
        self.s2 = [0.0; MAX_TONES];
        self.energy = 0.0;
        self.pos = 0;
        self.state = StateKind::Idle;
        self.on = 0;
        self.gap = 0;
    }

    /// Feed audio samples; `on_decode` is called for each completed code.
    pub fn push<F: FnMut(&Decode)>(&mut self, samples: &[i16], on_decode: &mut F) {
        for &x in samples {
            let xf = x as f32;
            self.energy += xf * xf;
            for i in 0..self.n_tones {
                // Goertzel: s0 = x + coeff*s1 - s2.
                let s0 = xf + self.coeff[i] * self.s1[i] - self.s2[i];
                self.s2[i] = self.s1[i];
                self.s1[i] = s0;
            }
            self.pos += 1;
            if self.pos >= self.block_n {
                let cls = self.classify();
                self.step(cls, on_decode);
                // Reset for the next block.
                self.s1 = [0.0; MAX_TONES];
                self.s2 = [0.0; MAX_TONES];
                self.energy = 0.0;
                self.pos = 0;
            }
        }
    }

    /// Give a code whose second pulse has reached `min_on` but has not yet
    /// ended in silence (useful when a recording stops on the last tone).
    pub fn flush<F: FnMut(&Decode)>(&mut self, on_decode: &mut F) {
        if self.state == StateKind::Pulse2 && self.on >= self.params.min_on {
            let d = self.make_decode(self.pair1, self.cur);
            self.record(&d);
            on_decode(&d);
        }
        self.state = StateKind::Idle;
        self.on = 0;
        self.gap = 0;
    }

    /// Classify the block just finished: the two dominant tone indices
    /// (ascending), or `None` for silence, noise or voice.
    fn classify(&self) -> Option<(u8, u8)> {
        let ne = self.block_n as f32 * self.energy;
        if ne <= 0.0 {
            return None;
        }
        // Goertzel power for each tone.
        let mut top = (usize::MAX, 0.0f32); // (index, power)
        let mut second = (usize::MAX, 0.0f32);
        let mut third_p = 0.0f32;
        for i in 0..self.n_tones {
            let p = self.s1[i] * self.s1[i] + self.s2[i] * self.s2[i]
                - self.coeff[i] * self.s1[i] * self.s2[i];
            let p = if p > 0.0 { p } else { 0.0 };
            if p > top.1 {
                third_p = second.1;
                second = top;
                top = (i, p);
            } else if p > second.1 {
                third_p = second.1;
                second = (i, p);
            } else if p > third_p {
                third_p = p;
            }
        }
        if top.0 == usize::MAX || second.0 == usize::MAX {
            return None;
        }
        let fa = top.1 / ne;
        let fb = second.1 / ne;
        if fa < self.params.tone_frac || fb < self.params.tone_frac {
            return None;
        }
        if fa + fb < self.params.pair_conc {
            return None;
        }
        // A clean pair: the third tone must be well below the second.
        if third_p > self.params.third_frac * second.1 {
            return None;
        }
        let (a, b) = (top.0 as u8, second.0 as u8);
        Some(if a <= b { (a, b) } else { (b, a) })
    }

    fn step<F: FnMut(&Decode)>(&mut self, cls: Option<(u8, u8)>, on_decode: &mut F) {
        match self.state {
            StateKind::Idle => {
                if let Some(p) = cls {
                    self.cur = p;
                    self.on = 1;
                    self.state = StateKind::Pulse1;
                }
            }
            StateKind::Pulse1 => match cls {
                Some(p) if p == self.cur => self.on += 1,
                Some(p) => {
                    // A different pair without a gap: start over on it.
                    self.cur = p;
                    self.on = 1;
                }
                None => {
                    if self.on >= self.params.min_on {
                        self.stats.pulses = self.stats.pulses.wrapping_add(1);
                        self.pair1 = self.cur;
                        self.gap = 1;
                        self.state = StateKind::Gap;
                    } else {
                        self.state = StateKind::Idle;
                    }
                }
            },
            StateKind::Gap => match cls {
                None => {
                    self.gap += 1;
                    if self.gap > self.params.max_gap {
                        self.state = StateKind::Idle;
                    }
                }
                Some(p) => {
                    self.cur = p;
                    self.on = 1;
                    self.state = StateKind::Pulse2;
                }
            },
            StateKind::Pulse2 => match cls {
                Some(p) if p == self.cur => self.on += 1,
                Some(p) => {
                    // The pair changed: abandon this code, treat the new
                    // pair as a fresh first pulse.
                    self.cur = p;
                    self.on = 1;
                    self.state = StateKind::Pulse1;
                }
                None => {
                    if self.on >= self.params.min_on {
                        self.stats.pulses = self.stats.pulses.wrapping_add(1);
                        let d = self.make_decode(self.pair1, self.cur);
                        self.record(&d);
                        on_decode(&d);
                    }
                    self.state = StateKind::Idle;
                }
            },
        }
    }

    fn record(&mut self, d: &Decode) {
        self.stats.codes = self.stats.codes.wrapping_add(1);
        if d.is_target {
            self.stats.targets = self.stats.targets.wrapping_add(1);
        }
    }

    fn make_decode(&self, p1: (u8, u8), p2: (u8, u8)) -> Decode {
        let tones = [p1.0, p1.1, p2.0, p2.1];
        let mut code = [0u8; CODE_LEN];
        for (c, &t) in code.iter_mut().zip(tones.iter()) {
            *c = self.alpha.designation(t as usize).unwrap_or(b'?');
        }
        let is_target = self.target.map(|t| t == code).unwrap_or(false);
        Decode {
            code,
            tones,
            is_target,
        }
    }
}
