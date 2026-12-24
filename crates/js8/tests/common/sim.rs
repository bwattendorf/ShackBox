//! Synthetic JS8 slots for the receiver tests: frames from the crate's own
//! modulator, plus white Gaussian noise at a signal-to-noise ratio in
//! 2500 Hz. Our own.

use js8::code::{self, Frame};
use js8::rx::{Bufs, Config, Decode, Layout, Rx};
use js8::tx::Modulator;
use js8::Submode;

pub struct Rng(u64);

impl Rng {
    pub fn new(seed: u64) -> Rng {
        Rng(seed.wrapping_mul(0x9E37_79B9_7F4A_7C15) | 1)
    }
    pub fn u32(&mut self) -> u32 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        (self.0 >> 32) as u32
    }
    pub fn uniform(&mut self) -> f64 {
        (self.u32() as f64 + 0.5) / 4_294_967_296.0
    }
    pub fn gauss(&mut self) -> f64 {
        let (a, b) = (self.uniform(), self.uniform());
        (-2.0 * a.ln()).sqrt() * (2.0 * std::f64::consts::PI * b).cos()
    }
}

/// A signal: its frame, tone 0 frequency, offset from the nominal start
/// (seconds) and SNR in 2500 Hz (dB).
#[derive(Clone, Copy)]
pub struct Sig {
    pub frame: Frame,
    pub hz: f32,
    pub dt: f32,
    pub snr: f32,
}

/// Noise standard deviation (of 32767) for the slot.
pub const NOISE: f64 = 800.0;

/// One slot of audio holding `sigs` over white noise (none if `noise` is
/// false).
pub fn slot(sub: Submode, sigs: &[Sig], noise: bool, rng: &mut Rng) -> Vec<i16> {
    let n = sub.slot_samples();
    let mut x = vec![0.0f64; n];
    // Noise power in 2500 Hz of 6000.
    let pn = NOISE * NOISE * 2500.0 / 6000.0;
    for s in sigs {
        let amp = (2.0 * pn * 10f64.powf(s.snr as f64 / 10.0)).sqrt();
        let mut m = Modulator::new(sub, &code::tones(sub, &s.frame), s.hz, amp as f32);
        let start = ((sub.start_ms() as f32 / 1000.0 + s.dt) * 12_000.0).round() as i64;
        let mut i = start;
        while let Some(v) = m.next_sample() {
            if i >= 0 && (i as usize) < n {
                x[i as usize] += v as f64;
            }
            i += 1;
        }
    }
    x.iter()
        .map(|&v| {
            let w = if noise { v + NOISE * rng.gauss() } else { v };
            w.round().clamp(-32768.0, 32767.0) as i16
        })
        .collect()
}

/// Decode a slot with a receiver of `cfg`, in buffers of its layout.
pub fn decode(sub: Submode, cfg: &Config, audio: &[i16], passes: usize) -> Vec<Decode> {
    let lay = Layout::new(sub, cfg).unwrap();
    let mut a = vec![0i16; lay.audio];
    let mut w = vec![0u8; lay.wf];
    let mut f = vec![0.0f32; lay.fft];
    let mut b = Bufs {
        audio: &mut a,
        wf: &mut w,
        fft: &mut f,
    };
    let mut rx = Rx::new(sub, cfg).unwrap();
    assert!(rx.start(&mut b));
    for chunk in audio.chunks(500) {
        rx.push(&mut b, chunk);
    }
    let mut out = [Decode {
        frame: Frame::default(),
        freq_hz: 0.0,
        dt_s: 0.0,
        snr_db: 0.0,
    }; 40];
    let n = rx.finish(&mut b, &mut out, passes);
    out[..n].to_vec()
}

/// A frame of made-up text and type.
pub fn frame(i: usize) -> Frame {
    const TEXTS: [&[u8; 12]; 6] = [
        b"VocUvMCmZHaN",
        b"3zM0t15kPap0",
        b"tYuMzodwMXfN",
        b"VocUvMCmZGC0",
        b"zqCJO7++++++",
        b"BzM0t15kOap0",
    ];
    Frame::from_text(TEXTS[i % TEXTS.len()], [3, 3, 0, 3, 2, 1][i % 6]).unwrap()
}
