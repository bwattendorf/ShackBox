//! Sidetone: text to keyed sine audio, for the speaker only.
//!
//! For things like the start-up greeting ("MERRY CHRISTMAS 73" in Morse
//! through the speaker). It makes receive-side audio samples and nothing
//! else: it owns a private [`Keyer`] ticked once per audio sample and never
//! exposes its key or PTT state, so it cannot drive a key line, PTT or any
//! transmit path. The firmware plays the samples like any other local
//! audio (replay, voice memories).
//!
//! Each mark is a sine at the pitch, shaped with raised-cosine edges
//! (default 5 ms) so it does not click. The ramp up starts when the key
//! goes down and the ramp down when it goes up, so the half-amplitude
//! width of each mark is the keyer's mark length.

use crate::keyer::Keyer;
use core::f32::consts::PI;

/// Sample rates the sidetone accepts, Hz.
pub const RATES: [u32; 5] = [8000, 12000, 16000, 24000, 48000];

/// Default edge (rise and fall) time, ms.
pub const DEFAULT_RISE_MS: u32 = 5;

pub struct Sidetone {
    keyer: Keyer,
    rate: u32,
    /// Phase accumulator, a full turn is 2^32.
    phase: u32,
    phase_step: u32,
    amp: f32,
    /// Envelope position 0..=1 before the raised-cosine shaping.
    env: f32,
    env_step: f32,
}

impl Sidetone {
    /// A sidetone at `rate` Hz (one of [`RATES`], else `None`), tone
    /// `pitch_hz` (clamped to 200..=1500), speed `wpm` (5..=60) and peak
    /// `level` (0..=32767).
    pub fn new(rate: u32, pitch_hz: u32, wpm: u32, level: i16) -> Option<Self> {
        if !RATES.contains(&rate) {
            return None;
        }
        let mut keyer = Keyer::new(rate);
        let w = wpm.clamp(5, 60) as f32;
        keyer.set_speed(w, w, 50);
        let pitch = pitch_hz.clamp(200, 1500) as u64;
        let mut s = Sidetone {
            keyer,
            rate,
            phase: 0,
            phase_step: ((pitch << 32) / rate as u64) as u32,
            amp: level.max(0) as f32,
            env: 0.0,
            env_step: 1.0,
        };
        s.set_rise_ms(DEFAULT_RISE_MS);
        Some(s)
    }

    /// Trainer timing: overall `wpm` (5..=60), characters at `char_wpm`
    /// (Farnsworth when higher; at least `wpm`), `weight` 25..=75 (50
    /// standard), and extra dits in the character and word gaps (see
    /// [`Keyer::set_extra_gaps`]). Anything out of range is refused (false)
    /// and nothing changes. Applies to text queued from now on.
    pub fn set_timing(
        &mut self,
        wpm: u32,
        char_wpm: u32,
        weight: u32,
        extra_char_dits: u32,
        extra_word_dits: u32,
    ) -> bool {
        let ok = (5..=60).contains(&wpm)
            && (wpm..=60).contains(&char_wpm)
            && (25..=75).contains(&weight)
            && extra_char_dits <= 42
            && extra_word_dits <= 98;
        if !ok {
            return false;
        }
        // In range, so these cannot fail.
        let _ = self
            .keyer
            .set_extra_gaps(extra_char_dits as u8, extra_word_dits as u8);
        self.keyer
            .set_speed(wpm as f32, char_wpm as f32, weight as u8);
        true
    }

    /// Edge time, ms (0..=20; 0 is hard keying, which clicks: for tests and
    /// comparisons only).
    pub fn set_rise_ms(&mut self, ms: u32) {
        let n = (ms.min(20) * self.rate / 1000).max(1);
        self.env_step = 1.0 / n as f32;
    }

    /// Queue text ("<AR>" prosigns allowed; unknown characters skipped).
    /// Returns the bytes accepted.
    pub fn send(&mut self, text: &str) -> usize {
        self.keyer.send(text)
    }

    /// Still sounding: text queued or going out, or the last edge fading.
    pub fn busy(&self) -> bool {
        self.keyer.busy() || self.env > 0.0
    }

    /// Stop: drop the queue. The tone fades out over the edge time rather
    /// than cutting off with a click.
    pub fn stop(&mut self) {
        self.keyer.abort();
    }

    /// Fill `out` with audio. Returns how many samples were written before
    /// the sidetone went quiet (the rest of `out` is silence); `out.len()`
    /// while it is still busy.
    pub fn fill(&mut self, out: &mut [i16]) -> usize {
        let mut sounding = 0;
        for (i, o) in out.iter_mut().enumerate() {
            if !self.busy() {
                *o = 0;
                continue;
            }
            let key = self.keyer.tick();
            self.env = if key {
                (self.env + self.env_step).min(1.0)
            } else {
                (self.env - self.env_step).max(0.0)
            };
            let gain = 0.5 - 0.5 * libm::cosf(PI * self.env);
            let x = libm::sinf(self.phase as f32 * (2.0 * PI / 4_294_967_296.0));
            self.phase = self.phase.wrapping_add(self.phase_step);
            *o = (self.amp * gain * x) as i16;
            sounding = i + 1;
        }
        sounding
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::morse::code_of;

    fn render(text: &str, rate: u32, rise_ms: u32) -> Vec<i16> {
        let mut s = Sidetone::new(rate, 700, 20, 10000).unwrap();
        s.set_rise_ms(rise_ms);
        assert_eq!(s.send(text), text.len());
        let mut out = Vec::new();
        let mut buf = [0i16; 1000];
        loop {
            let n = s.fill(&mut buf);
            out.extend_from_slice(&buf[..n]);
            if n < buf.len() {
                break;
            }
        }
        assert!(!s.busy());
        out
    }

    /// Mark/space runs from the audio: envelope = peak over one tone
    /// period, threshold at half the level.
    fn runs(a: &[i16], rate: u32) -> Vec<(bool, usize)> {
        let win = (rate / 700 + 1) as usize;
        let mut v: Vec<(bool, usize)> = Vec::new();
        for i in 0..a.len() {
            let lo = i.saturating_sub(win / 2);
            let hi = (i + win / 2).min(a.len());
            let pk = a[lo..hi].iter().map(|x| x.unsigned_abs()).max().unwrap();
            let on = pk >= 5000;
            match v.last_mut() {
                Some((s, n)) if *s == on => *n += 1,
                _ => v.push((on, 1)),
            }
        }
        v
    }

    /// The marks and gaps "PARIS" timing asks for, in dits.
    fn expected(text: &str) -> Vec<(bool, usize)> {
        let mut v: Vec<(bool, usize)> = Vec::new();
        for word in text.split(' ') {
            if !v.is_empty() {
                v.push((false, 7));
            }
            for (ci, ch) in word.chars().enumerate() {
                if ci > 0 {
                    v.push((false, 3));
                }
                let c = code_of(ch).unwrap();
                for e in 0..c.len {
                    if e > 0 {
                        v.push((false, 1));
                    }
                    v.push((true, if c.dah(e) { 3 } else { 1 }));
                }
            }
        }
        // The keyer stays busy for the character gap after the last mark.
        v.push((false, 3));
        v
    }

    #[test]
    fn merry_christmas_timing_at_20_wpm_every_rate() {
        let text = "MERRY CHRISTMAS 73";
        let want = expected(text);
        for rate in RATES {
            let a = render(text, rate, DEFAULT_RISE_MS);
            let mut got = runs(&a, rate);
            // The first half of the opening edge is below half level: a
            // quiet run shorter than the edge, not a gap.
            if got
                .first()
                .is_some_and(|r| !r.0 && r.1 < rate as usize * 5 / 1000)
            {
                got.remove(0);
            }
            assert_eq!(got.len(), want.len(), "rate {rate}");
            let dit = rate as f64 * 1.2 / 20.0; // 60 ms
            let tol = rate as f64 / 700.0 + rate as f64 * 0.0015 + 2.0; // a tone period + 1.5 ms
            for (k, ((gs, gn), (ws, wn))) in got.iter().zip(&want).enumerate() {
                assert_eq!(gs, ws, "rate {rate} run {k}");
                let w = *wn as f64 * dit;
                assert!(
                    (*gn as f64 - w).abs() <= tol,
                    "rate {rate} run {k}: {gn} samples, want {w:.0}"
                );
            }
            // Whole message length: the sum of the expected units.
            let units: usize = want.iter().map(|r| r.1).sum();
            let total = units as f64 * dit;
            assert!(
                (a.len() as f64 - total).abs() <= rate as f64 * 0.01,
                "rate {rate}"
            );
        }
    }

    /// Power at `f` Hz over the whole signal (Goertzel).
    fn power(a: &[i16], rate: u32, f: f64) -> f64 {
        let w = 2.0 * std::f64::consts::PI * f / rate as f64;
        let c = 2.0 * w.cos();
        let (mut s1, mut s2) = (0.0f64, 0.0f64);
        for &x in a {
            let s0 = x as f64 + c * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        s1 * s1 + s2 * s2 - c * s1 * s2
    }

    /// Worst power 300 Hz or more from the pitch, relative to the pitch, dB.
    fn worst_splatter_db(a: &[i16], rate: u32) -> f64 {
        let p0 = power(a, rate, 700.0);
        let mut worst = f64::MIN;
        let mut f = 1000.0;
        while f < 3500.0 {
            worst = worst.max(power(a, rate, f));
            f += 25.0;
        }
        10.0 * (worst / p0).log10()
    }

    #[test]
    fn shaped_edges_do_not_click() {
        let text = "MERRY 73";
        let soft = worst_splatter_db(&render(text, 8000, 5), 8000);
        let hard = worst_splatter_db(&render(text, 8000, 0), 8000);
        // Shaped keying is far cleaner than hard keying, and its sidebands
        // 300 Hz out are well down.
        assert!(soft < hard - 20.0, "soft {soft:.1} dB, hard {hard:.1} dB");
        assert!(soft < -50.0, "soft {soft:.1} dB");
    }

    #[test]
    fn level_and_pitch() {
        let a = render("T", 48000, 5); // one dah, 180 ms
        let peak = a.iter().map(|x| x.unsigned_abs()).max().unwrap();
        assert!((9900..=10000).contains(&peak), "peak {peak}");
        // Steady middle of the mark: RMS = level / sqrt 2.
        let mid = &a[48000 * 40 / 1000..48000 * 140 / 1000];
        let rms = (mid.iter().map(|&x| (x as f64).powi(2)).sum::<f64>() / mid.len() as f64).sqrt();
        assert!((rms - 10000.0 / 2f64.sqrt()).abs() < 50.0, "rms {rms}");
        // Zero crossings give the pitch.
        let zc = mid.windows(2).filter(|w| (w[0] < 0) != (w[1] < 0)).count();
        let f = zc as f64 / 2.0 / 0.1;
        assert!((f - 700.0).abs() < 15.0, "pitch {f}");
        // Level 0 is silent but still runs the timing.
        let mut s = Sidetone::new(8000, 700, 20, 0).unwrap();
        s.send("E");
        let mut b = [1i16; 2000];
        assert!(s.fill(&mut b) > 0);
        assert!(b.iter().all(|&x| x == 0));
    }

    #[test]
    fn timing_farnsworth_and_spacing() {
        let mut s = Sidetone::new(8000, 700, 20, 10000).unwrap();
        assert!(!s.set_timing(10, 9, 50, 0, 0), "char speed below overall");
        assert!(!s.set_timing(4, 20, 50, 0, 0));
        assert!(!s.set_timing(10, 20, 80, 0, 0));
        assert!(!s.set_timing(10, 20, 50, 43, 0));
        assert!(s.set_timing(10, 20, 50, 0, 0));
        s.send("PARIS ");
        let mut n = 0usize;
        let mut b = [0i16; 800];
        loop {
            let k = s.fill(&mut b);
            n += k;
            if k < b.len() {
                break;
            }
        }
        // Farnsworth 20/10: PARIS plus its word gap takes 6 s (10 WPM).
        assert!((n as i64 - 48000).abs() < 400, "{n} samples");
        // Extra spacing lengthens it by exactly the added dits (at 20 WPM
        // characters, 60 ms each): 4 character gaps x 2 + word (2 + 5).
        let mut s2 = Sidetone::new(8000, 700, 20, 10000).unwrap();
        assert!(s2.set_timing(20, 20, 50, 2, 5));
        s2.send("PARIS ");
        let mut n2 = 0usize;
        loop {
            let k = s2.fill(&mut b);
            n2 += k;
            if k < b.len() {
                break;
            }
        }
        let want = (50 + 4 * 2 + 7) * 480; // dits x 480 samples
        assert!(
            (n2 as i64 - want as i64).abs() < 100,
            "{n2} samples, want {want}"
        );
    }

    #[test]
    fn bad_rate_refused_and_stop_fades() {
        assert!(Sidetone::new(44100, 700, 20, 1000).is_none());
        assert!(Sidetone::new(0, 700, 20, 1000).is_none());
        let mut s = Sidetone::new(8000, 700, 20, 10000).unwrap();
        s.send("TTTT");
        let mut b = [0i16; 200]; // into the first dah
        s.fill(&mut b);
        s.stop();
        assert!(s.busy(), "still fading");
        let mut tail = [0i16; 400];
        let n = s.fill(&mut tail);
        // Fades within the 5 ms edge (40 samples), no cut-off click.
        assert!(n > 0 && n <= 41, "fade {n}");
        assert!(tail[..n].iter().all(|x| x.unsigned_abs() <= 10000));
        assert!(!s.busy());
        assert!(tail[n..].iter().all(|&x| x == 0));
    }
}
