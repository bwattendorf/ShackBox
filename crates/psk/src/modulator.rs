//! Text to PSK audio.
//!
//! Symbol k is sent as the baseband value `s_k = +-1`; a 0 bit flips the
//! sign (phase reversal), a 1 keeps it. Between the centres of symbols k
//! and k+1 the amplitude is `s_k cos(pi t / T)` when they differ (passing
//! through zero at the symbol boundary) and `s_k` when they do not. That is
//! G3PLX's cosine-filtered BPSK: idle reversals are two tones at
//! +-baud/2, and nothing spreads far beyond.
//!
//! A transmission is: half a symbol fading in, a preamble of reversals
//! (about 1.5 s), the queued text (each character's Varicode then two
//! 0s; reversals while the queue is empty), and after `finish()` a tail of
//! steady carrier (about half a second) and half a symbol fading out.
//! The output is audio only: it needs an SSB audio transmit path, and the
//! firmware's transmit switch, power cap and watchdog decide whether it is
//! ever keyed. Nothing here keys a radio.

use crate::varicode;
use crate::Mode;
use core::f32::consts::PI;

/// Bytes of text that can wait.
pub const QUEUE: usize = 256;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Phase {
    Idle,
    FadeIn,
    Preamble(u32),
    Data,
    Tail(u32),
    FadeOut,
    Done,
}

/// The modulator.
pub struct Modulator {
    sps: u32,
    rate: u32,
    step: f32,
    carrier: f32,
    amp: f32,
    pre: u32,
    tail: u32,
    q: [u8; QUEUE],
    qh: usize,
    ql: usize,
    finishing: bool,
    code: u16,
    code_bits: u32,
    sep: u32,
    phase: Phase,
    /// Sign of the current symbol.
    s: f32,
    /// Whether the segment being sent reverses.
    rev: bool,
    i: u32,
    pending_lf: bool,
}

impl Modulator {
    /// A modulator for `mode` at `rate` Hz with the carrier at `freq_hz`
    /// (audio) and peak level `level` (0..=32767). `None` for a rate the
    /// mode does not divide or a frequency outside 100..rate/2-200 Hz.
    pub fn new(mode: Mode, rate: u32, freq_hz: u32, level: i16) -> Option<Self> {
        let sps = mode.symbol_samples(rate)?;
        if freq_hz < 100 || freq_hz + 200 > rate / 2 {
            return None;
        }
        let per_s = rate / sps; // symbols a second, as a whole number of 31.25s doubled
        Some(Modulator {
            sps,
            rate,
            step: freq_hz as f32 / rate as f32,
            carrier: 0.0,
            amp: level.max(0) as f32,
            // About 1.5 s of reversals (time for a receiver's AFC and
            // squelch), half a second of carrier.
            pre: (per_s * 3 / 2).max(48),
            tail: (per_s / 2).max(16),
            q: [0; QUEUE],
            qh: 0,
            ql: 0,
            finishing: false,
            code: 0,
            code_bits: 0,
            sep: 0,
            phase: Phase::Idle,
            s: 1.0,
            rev: false,
            i: 0,
            pending_lf: false,
        })
    }

    /// Samples a second.
    pub fn rate(&self) -> u32 {
        self.rate
    }

    /// Move the carrier (takes effect at once, phase continuous). False
    /// for a frequency `new` would refuse.
    pub fn set_freq(&mut self, freq_hz: u32) -> bool {
        if freq_hz < 100 || freq_hz + 200 > self.rate / 2 {
            return false;
        }
        self.step = freq_hz as f32 / self.rate as f32;
        true
    }

    /// Queue text; returns how many bytes were taken (stops when full).
    /// Bytes above 127 are replaced by '?'. LF is sent as CR LF.
    pub fn send(&mut self, text: &[u8]) -> usize {
        let mut n = 0;
        for &c in text {
            if self.ql == QUEUE {
                break;
            }
            let c = if c > 127 { b'?' } else { c };
            self.q[(self.qh + self.ql) % QUEUE] = c;
            self.ql += 1;
            n += 1;
        }
        n
    }

    /// Bytes still waiting.
    pub fn queued(&self) -> usize {
        self.ql + self.code_bits.min(1) as usize
    }

    /// Begin a transmission (fade in, preamble). Clears a finish request.
    pub fn start(&mut self) {
        self.phase = Phase::FadeIn;
        self.i = 0;
        self.s = 1.0;
        self.finishing = false;
        self.code_bits = 0;
        self.sep = 0;
        self.pending_lf = false;
    }

    /// End after the queue is sent: tail of carrier, then fade out.
    pub fn finish(&mut self) {
        self.finishing = true;
    }

    /// Drop the queue (what is half sent finishes its character).
    pub fn clear(&mut self) {
        self.ql = 0;
    }

    /// True from `start` until the fade out is done.
    pub fn active(&self) -> bool {
        !matches!(self.phase, Phase::Idle | Phase::Done)
    }

    /// Stop at once (no fade: the caller drops the transmitter itself).
    pub fn stop(&mut self) {
        self.phase = Phase::Done;
        self.ql = 0;
        self.code_bits = 0;
    }

    fn next_char(&mut self) -> Option<u8> {
        if self.pending_lf {
            self.pending_lf = false;
            return Some(b'\n');
        }
        if self.ql == 0 {
            return None;
        }
        let c = self.q[self.qh];
        self.qh = (self.qh + 1) % QUEUE;
        self.ql -= 1;
        if c == b'\n' {
            self.pending_lf = true;
            return Some(b'\r');
        }
        Some(c)
    }

    /// The next data bit, or `None` when the tail should start.
    fn data_bit(&mut self) -> Option<bool> {
        if self.code_bits > 0 {
            self.code_bits -= 1;
            return Some(self.code >> self.code_bits & 1 == 1);
        }
        if self.sep > 0 {
            self.sep -= 1;
            return Some(false);
        }
        match self.next_char().and_then(varicode::encode) {
            Some(code) => {
                self.code = code;
                self.code_bits = varicode::bits(code) - 1;
                self.sep = 2;
                Some(true) // every code starts with a 1
            }
            None if self.finishing => None,
            None => Some(false), // idle: reversals
        }
    }

    /// Decide the next centre-to-centre segment.
    fn next_segment(&mut self) {
        self.i = 0;
        match self.phase {
            Phase::FadeIn => self.phase = Phase::Preamble(self.pre),
            Phase::Preamble(n) => {
                // The previous segment's reversal has been applied already.
                if n <= 1 {
                    self.phase = Phase::Data;
                } else {
                    self.phase = Phase::Preamble(n - 1);
                }
            }
            Phase::Tail(n) => {
                self.phase = if n <= 1 {
                    Phase::FadeOut
                } else {
                    Phase::Tail(n - 1)
                };
            }
            Phase::FadeOut => {
                self.phase = Phase::Done;
                return;
            }
            Phase::Data | Phase::Idle | Phase::Done => {}
        }
        self.rev = match self.phase {
            Phase::Preamble(_) => true,
            Phase::Data => match self.data_bit() {
                Some(b) => !b,
                None => {
                    self.phase = Phase::Tail(self.tail);
                    false
                }
            },
            _ => false,
        };
    }

    /// One audio sample, or `None` when the transmission is over.
    pub fn next_sample(&mut self) -> Option<i16> {
        let t = self.sps;
        let a = loop {
            match self.phase {
                Phase::Idle | Phase::Done => return None,
                Phase::FadeIn => {
                    let h = t / 2;
                    if self.i >= h {
                        self.next_segment();
                        continue;
                    }
                    break self.s * libm::sinf(0.5 * PI * self.i as f32 / h as f32);
                }
                Phase::FadeOut => {
                    let h = t / 2;
                    if self.i >= h {
                        self.next_segment();
                        continue;
                    }
                    break self.s * libm::cosf(0.5 * PI * self.i as f32 / h as f32);
                }
                _ => {
                    if self.i >= t {
                        if self.rev {
                            self.s = -self.s;
                        }
                        self.next_segment();
                        continue;
                    }
                    break if self.rev {
                        self.s * libm::cosf(PI * self.i as f32 / t as f32)
                    } else {
                        self.s
                    };
                }
            }
        };
        self.i += 1;
        let v = a * self.amp * libm::cosf(2.0 * PI * self.carrier);
        self.carrier += self.step;
        if self.carrier >= 1.0 {
            self.carrier -= 1.0;
        }
        Some(v as i16)
    }

    /// Fill `out`; returns how many samples were written (fewer only at
    /// the end of the transmission).
    pub fn fill(&mut self, out: &mut [i16]) -> usize {
        let mut n = 0;
        for o in out.iter_mut() {
            match self.next_sample() {
                Some(v) => {
                    *o = v;
                    n += 1;
                }
                None => break,
            }
        }
        n
    }
}
