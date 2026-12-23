//! Guess which digital mode is in six seconds of 12 kHz audio.
//!
//! Only a guess to offer the operator ("this looks like RTTY at 170 Hz
//! shift, switch?"): nothing switches or transmits on it. The rules look
//! at three things:
//!
//! 1. The averaged spectrum: how many strong narrow peaks there are, where,
//!    how far apart, how wide each is.
//! 2. For the strongest peak, its level over time at 1 kHz: steady, or keyed
//!    on and off, how fast, and how long the shortest marks are.
//! 3. For a pair of peaks, whether when one is up the other is down (FSK).
//!
//! Modes it knows: CW, RTTY (170, 200, 425, 850 Hz shift), packet radio /
//! APRS (AFSK 1200, tones 1000 Hz apart), Feld Hell and FT8. A steady
//! narrow tone is reported as a carrier (WSPR looks like one at this
//! resolution), and anything else as unknown. `confidence` is the margin
//! of the rules, 0 to 100, not a probability.
//!
//! About 262 kB of memory for the audio and the transforms.
#![cfg_attr(not(test), no_std)]

/// Sample rate the detector takes.
pub const RATE: u32 = 12_000;
/// Samples it looks at: six seconds.
pub const WINDOW: usize = 72_000;

const NFFT: usize = 4096;
const HOP: usize = 2048;
const BIN_HZ: f32 = RATE as f32 / NFFT as f32;
/// Bins searched: about 300 Hz (an SSB passband starts there; below it is
/// mains hum) to 3500 Hz.
const LO: usize = 102;
const HI: usize = 1195;
const ENV_RATE: usize = 1000;
const ENV_N: usize = WINDOW / (RATE as usize / ENV_RATE);
const MAX_PEAKS: usize = 4;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mode {
    /// Nothing stands above the noise.
    Noise,
    /// A steady narrow tone (also what WSPR looks like here).
    Carrier,
    Cw,
    Rtty,
    /// Bell 202 AFSK at 1200 baud: packet radio, APRS.
    Afsk1200,
    Hell,
    Ft8,
    /// BPSK at 31.25 baud.
    Psk31,
    /// BPSK at 62.5 baud.
    Psk63,
    /// WSPR: four tones 1.46 Hz apart, steady level.
    Wspr,
    /// Slow-scan TV: one tone sweeping over 1500..2300 Hz (a guess from the
    /// spectrum's shape; there is no SSTV receiver behind it).
    Sstv,
    /// Something is there; none of the rules fits.
    Unknown,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Detection {
    pub mode: Mode,
    /// 0..=100, the margin of the rules.
    pub confidence: u8,
    /// Centre of the signal, Hz (the lower tone of a pair).
    pub freq_hz: u16,
    /// Distance between the two tones for RTTY and AFSK, else 0.
    pub shift_hz: u16,
}

#[derive(Clone, Copy)]
struct Peak {
    bin: usize,
    power: f32,
    /// Width at -10 dB, Hz.
    width_hz: f32,
    /// Middle of that width, Hz.
    centre_hz: f32,
}

pub struct Detector {
    audio: [i16; WINDOW],
    n: usize,
    re: [f32; NFFT],
    im: [f32; NFFT],
    win: [f32; NFFT],
    tw: [(f32, f32); NFFT / 2],
    psd: [f32; HI + 1],
    env_a: [f32; ENV_N],
    env_b: [f32; ENV_N],
    noise_floor_cached: f32,
    ready: bool,
}

impl Default for Detector {
    fn default() -> Self {
        Self::new()
    }
}

impl Detector {
    pub const fn new() -> Self {
        Detector {
            audio: [0; WINDOW],
            n: 0,
            re: [0.0; NFFT],
            im: [0.0; NFFT],
            win: [0.0; NFFT],
            tw: [(0.0, 0.0); NFFT / 2],
            psd: [0.0; HI + 1],
            env_a: [0.0; ENV_N],
            env_b: [0.0; ENV_N],
            noise_floor_cached: 0.0,
            ready: false,
        }
    }

    /// Feed audio; when six seconds have arrived, the guess for them (and
    /// the next six start from empty).
    pub fn push(&mut self, x: &[i16]) -> Option<Detection> {
        let mut out = None;
        for &s in x {
            self.audio[self.n] = s;
            self.n += 1;
            if self.n == WINDOW {
                self.n = 0;
                out = Some(self.analyze());
            }
        }
        out
    }

    /// Start the six seconds over.
    pub fn reset(&mut self) {
        self.n = 0;
    }

    fn init(&mut self) {
        if self.ready {
            return;
        }
        for k in 0..NFFT / 2 {
            let a = -2.0 * core::f32::consts::PI * k as f32 / NFFT as f32;
            self.tw[k] = (libm::cosf(a), libm::sinf(a));
        }
        for i in 0..NFFT {
            self.win[i] =
                0.5 - 0.5 * libm::cosf(2.0 * core::f32::consts::PI * i as f32 / NFFT as f32);
        }
        self.ready = true;
    }

    /// Decide on the audio held now (all `WINDOW` samples).
    fn analyze(&mut self) -> Detection {
        self.init();
        self.spectrum();
        let floor = self.noise_floor();
        self.noise_floor_cached = floor;
        let mut peaks = [Peak {
            bin: 0,
            power: 0.0,
            width_hz: 0.0,
            centre_hz: 0.0,
        }; MAX_PEAKS];
        let np = self.find_peaks(floor, &mut peaks);
        if np == 0 {
            return Detection {
                mode: Mode::Noise,
                confidence: 80,
                freq_hz: 0,
                shift_hz: 0,
            };
        }
        if self.sstv_shape(floor) {
            return Detection {
                mode: Mode::Sstv,
                confidence: 55,
                freq_hz: 1500,
                shift_hz: 0,
            };
        }
        // Pairs: FSK needs two peaks of similar strength.
        for i in 0..np {
            for j in i + 1..np {
                if let Some(d) = self.pair(&peaks[i], &peaks[j]) {
                    return d;
                }
            }
        }
        // CW, Hell, FT8 and a carrier are one signal in one place: other
        // strong tones elsewhere (voice harmonics, several stations) mean
        // none of the single-signal rules applies.
        for q in &peaks[1..np] {
            let far = (q.centre_hz - peaks[0].centre_hz).abs() > OTHER_TONE_HZ;
            if far && q.power * OTHER_TONE_RATIO >= peaks[0].power {
                return Detection {
                    mode: Mode::Unknown,
                    confidence: 40,
                    freq_hz: peaks[0].centre_hz as u16,
                    shift_hz: 0,
                };
            }
        }
        // PSK31 idling (a reversal every symbol) is two lines 31.25 Hz apart.
        // PSK63 idles in two lines 62.5 Hz apart.
        let twin = peaks[1..np].iter().any(|q| {
            let d = (q.centre_hz - peaks[0].centre_hz).abs();
            (((d - 31.25).abs() < 8.0) && q.power * 10.0 >= peaks[0].power)
                // Idle PSK63's two lines are equal and exactly 62.5 Hz apart:
                // not two stations that happen to be near.
                || (((d - 62.5).abs() < 5.0) && q.power * 3.0 >= peaks[0].power)
        });
        self.single(&peaks[0], twin)
    }

    /// SSTV's picture tone wanders over 1500..2300 Hz, so over six seconds
    /// nearly every bin there stands above the noise while almost none
    /// does outside 1400..2400 Hz (sync pulses and the leader are lines
    /// inside the plain bins, too few to count).
    fn sstv_shape(&self, floor: f32) -> bool {
        let bin = |hz: f32| (hz / BIN_HZ) as usize;
        let up = |k: usize| self.psd[k] > SSTV_OVER_FLOOR * floor;
        let (a, b) = (bin(SSTV_LO_HZ + 50.0), bin(SSTV_HI_HZ - 50.0));
        let inside = (a..=b).filter(|&k| up(k)).count();
        if (inside as f32) < SSTV_FILL * (b - a + 1) as f32 {
            return false;
        }
        let out_bins = (LO..=bin(SSTV_LO_HZ - 100.0)).chain(bin(SSTV_HI_HZ + 100.0)..=HI);
        let (mut n, mut hot) = (0usize, 0usize);
        for k in out_bins {
            n += 1;
            hot += up(k) as usize;
        }
        (hot as f32) < SSTV_OUTSIDE * n as f32
    }

    /// Welch average of the power spectrum.
    fn spectrum(&mut self) {
        self.psd.fill(0.0);
        let mut frames = 0u32;
        let mut start = 0;
        while start + NFFT <= WINDOW {
            for i in 0..NFFT {
                self.re[i] = self.audio[start + i] as f32 * self.win[i];
                self.im[i] = 0.0;
            }
            fft(&mut self.re, &mut self.im, &self.tw);
            for k in LO - 8..=HI {
                self.psd[k] += self.re[k] * self.re[k] + self.im[k] * self.im[k];
            }
            frames += 1;
            start += HOP;
        }
        let inv = 1.0 / frames as f32;
        for p in self.psd.iter_mut() {
            *p *= inv;
        }
    }

    /// Median power over the searched bins (not thrown off by a few signals).
    fn noise_floor(&mut self) -> f32 {
        // The median by bisecting on value: 24 passes over 1160 bins.
        let (mut lo, mut hi) = (0.0f32, 0.0f32);
        for k in LO..=HI {
            hi = hi.max(self.psd[k]);
        }
        let want = (HI - LO).div_ceil(2);
        for _ in 0..40 {
            let mid = 0.5 * (lo + hi);
            let below = (LO..=HI).filter(|&k| self.psd[k] <= mid).count();
            if below >= want {
                hi = mid;
            } else {
                lo = mid;
            }
        }
        hi.max(1e-6)
    }

    fn find_peaks(&self, floor: f32, out: &mut [Peak; MAX_PEAKS]) -> usize {
        let mut n = 0;
        let thresh = floor * PEAK_OVER_FLOOR;
        for k in LO..=HI {
            let p = self.psd[k];
            if p < thresh {
                continue;
            }
            let a = k.saturating_sub(5).max(LO - 8);
            let b = (k + 5).min(HI);
            if (a..=b).any(|j| self.psd[j] > p || (self.psd[j] == p && j < k)) {
                continue;
            }
            // Width at -10 dB, walking down on each side.
            let (mut l, mut r) = (k, k);
            while l > LO - 8 && self.psd[l - 1] > 0.1 * p && k - l < 150 {
                l -= 1;
            }
            while r < HI && self.psd[r + 1] > 0.1 * p && r - k < 150 {
                r += 1;
            }
            let pk = Peak {
                bin: k,
                power: p,
                width_hz: (r - l + 1) as f32 * BIN_HZ,
                centre_hz: (l + r) as f32 * 0.5 * BIN_HZ,
            };
            // Insert by power, keeping the strongest MAX_PEAKS.
            let mut at = n.min(MAX_PEAKS);
            for (i, q) in out.iter().enumerate().take(n.min(MAX_PEAKS)) {
                if pk.power > q.power {
                    at = i;
                    break;
                }
            }
            if at < MAX_PEAKS {
                let last = n.min(MAX_PEAKS - 1);
                for i in (at + 1..=last).rev() {
                    out[i] = out[i - 1];
                }
                out[at] = pk;
                n = (n + 1).min(MAX_PEAKS);
            }
        }
        n
    }

    /// Envelope at `ENV_RATE` of the band `bw_hz` wide at `f_hz`, into `which`.
    fn envelope(&mut self, f_hz: f32, bw_hz: f32, second: bool) {
        let fs = RATE as f32;
        let w = 2.0 * core::f32::consts::PI * f_hz / fs;
        let (wc, ws) = (libm::cosf(w), libm::sinf(w));
        let a =
            1.0 - libm::expf(-2.0 * core::f32::consts::PI * (bw_hz * 0.5).clamp(20.0, 300.0) / fs);
        let (mut c, mut s) = (1.0f32, 0.0f32);
        let (mut i1, mut q1, mut i2, mut q2) = (0.0f32, 0.0f32, 0.0f32, 0.0f32);
        let dec = RATE as usize / ENV_RATE;
        let out = if second {
            &mut self.env_b
        } else {
            &mut self.env_a
        };
        for (n, &x) in self.audio.iter().enumerate() {
            let v = x as f32;
            i1 += (v * c - i1) * a;
            q1 += (-v * s - q1) * a;
            i2 += (i1 - i2) * a;
            q2 += (q1 - q2) * a;
            let nc = c * wc - s * ws;
            s = s * wc + c * ws;
            c = nc;
            if n % 4096 == 4095 {
                let r = 1.0 / libm::sqrtf(c * c + s * s);
                c *= r;
                s *= r;
            }
            if n % dec == dec - 1 {
                out[n / dec] = libm::sqrtf(i2 * i2 + q2 * q2);
            }
        }
    }

    /// Span, Hz, of the lines near `f_hz`, from a direct transform of the
    /// whole window at 0.25 Hz steps over +-10 Hz (resolution about 0.3 Hz): a
    /// carrier is a single line, WSPR's four tones spread over 4 Hz.
    fn fine_width(&self, f_hz: f32) -> f32 {
        const STEPS: usize = 81;
        let mut p = [0.0f32; STEPS];
        let fs = RATE as f32;
        for (k, pk) in p.iter_mut().enumerate() {
            let f = f_hz - 10.0 + 0.25 * k as f32;
            let w = 2.0 * core::f32::consts::PI * f / fs;
            let (wc, ws) = (libm::cosf(w), libm::sinf(w));
            let (mut c, mut s) = (1.0f32, 0.0f32);
            let (mut re, mut im) = (0.0f32, 0.0f32);
            // A Hann window by recurrence-free evaluation every 64 samples.
            let mut win = 0.0f32;
            for (n, &x) in self.audio.iter().enumerate() {
                if n % 64 == 0 {
                    win = 0.5
                        - 0.5 * libm::cosf(2.0 * core::f32::consts::PI * n as f32 / WINDOW as f32);
                }
                let v = x as f32 * win;
                re += v * c;
                im -= v * s;
                let nc = c * wc - s * ws;
                s = s * wc + c * ws;
                c = nc;
                if n % 2048 == 2047 {
                    let r = 1.0 / libm::sqrtf(c * c + s * s);
                    c *= r;
                    s *= r;
                }
            }
            *pk = re * re + im * im;
        }
        let (mut m, mut mi) = (0.0f32, 0usize);
        for (i, &v) in p.iter().enumerate() {
            if v > m {
                m = v;
                mi = i;
            }
        }
        // The span of every line above -13 dB, gaps between lines included:
        // WSPR's tones are separate lines 1.46 Hz apart.
        let _ = mi;
        let first = p.iter().position(|&v| v > 0.05 * m).unwrap_or(0);
        let last = p.iter().rposition(|&v| v > 0.05 * m).unwrap_or(0);
        (last - first + 1) as f32 * 0.25
    }

    /// A frequency far from the signal where only noise is, or `None`.
    fn quiet_frequency(&self, peak_bin: usize) -> Option<f32> {
        let floor = self.noise_floor_cached;
        (LO + 20..HI - 20)
            .step_by(7)
            .find(|&k| {
                let far = k.abs_diff(peak_bin) > 140;
                far && (LO + 20..HI - 20).contains(&k)
                    && (k.saturating_sub(15)..=k + 15).all(|j| self.psd[j] < 2.0 * floor)
            })
            .map(|k| k as f32 * BIN_HZ)
    }

    /// Two peaks of similar strength: FSK?
    fn pair(&mut self, a: &Peak, b: &Peak) -> Option<Detection> {
        let (lo, hi) = if a.bin < b.bin { (a, b) } else { (b, a) };
        let ratio = a.power.max(b.power) / a.power.min(b.power);
        if ratio > PAIR_RATIO {
            return None;
        }
        let d = (hi.bin as f32 - lo.bin as f32) * BIN_HZ;
        let f_lo = lo.bin as f32 * BIN_HZ;
        if (d - 1000.0).abs() < 90.0 {
            // Bell 202: 1200 and 2200 Hz.
            let near = (f_lo - 1200.0).abs() < 120.0;
            let conf = if near { 85 } else { 55 };
            return Some(Detection {
                mode: Mode::Afsk1200,
                confidence: conf,
                freq_hz: f_lo as u16,
                shift_hz: d as u16,
            });
        }
        let mut best: Option<f32> = None;
        for &sh in &[170.0f32, 200.0, 425.0, 850.0] {
            let e = (d - sh).abs();
            if e < 14.0 && best.is_none_or(|b| e < b) {
                best = Some(e);
            }
        }
        best?;
        // Anti-correlated envelopes: one tone up when the other is down.
        self.envelope(f_lo, 60.0, false);
        self.envelope(hi.bin as f32 * BIN_HZ, 60.0, true);
        let c = correlation(&self.env_a, &self.env_b);
        if c < RTTY_CORR {
            let conf = ((-c) * 100.0).clamp(30.0, 95.0) as u8;
            return Some(Detection {
                mode: Mode::Rtty,
                confidence: conf,
                freq_hz: f_lo as u16,
                shift_hz: d as u16,
            });
        }
        None
    }

    /// One strongest peak: carrier, CW, Hell, FT8?
    fn single(&mut self, p: &Peak, twin: bool) -> Detection {
        // Centred on the whole signal and wide enough for keying at Hell's
        // rate and for all of an FT8 signal's tones.
        let f = p.centre_hz;
        // A narrow line (CW, carrier, WSPR) is followed in a narrower band, so
        // that neighbouring stations are not in its envelope.
        let bw = if p.width_hz < NARROW_HZ {
            100.0
        } else {
            (p.width_hz + 60.0).clamp(200.0, 400.0)
        };
        self.envelope(f, bw, false);
        let st = run_stats(&self.env_a);
        let freq = f as u16;
        let mk = |mode, confidence| Detection {
            mode,
            confidence,
            freq_hz: freq,
            shift_hz: 0,
        };
        // Steady or keyed can only be told when the signal stands well above
        // what the same filter gives on a quiet part of the spectrum.
        if let Some(fr) = self.quiet_frequency(p.bin) {
            self.envelope(fr, bw, true);
            let noise = self.env_b.iter().sum::<f32>() / ENV_N as f32;
            if st.p95 < WEAK_RATIO * noise {
                return mk(Mode::Unknown, 20);
            }
        }
        // WSPR is four tones inside 6 Hz. On a busy band, noise and other
        // stations make its envelope look keyed, so a narrow line whose fine
        // span fits is called before the keying is looked at.
        let mut fine = None;
        if p.width_hz < NARROW_HZ {
            let w = self.fine_width(p.centre_hz);
            if (WSPR_MIN_HZ..=WSPR_MAX_HZ).contains(&w) {
                return mk(Mode::Wspr, if st.depth > STEADY_DEPTH { 65 } else { 50 });
            }
            // A single line that is steady in a narrow band is a carrier that
            // something else in the band makes look keyed. (A keyed signal
            // is not steady even in 16 Hz.)
            if w < WSPR_MIN_HZ && !twin {
                self.envelope(f, 16.0, false);
                let steady = run_stats(&self.env_a).depth > STEADY_DEPTH;
                self.envelope(f, bw, false);
                if steady {
                    return mk(Mode::Carrier, 70);
                }
            }
            fine = Some(w);
        }
        if st.depth > STEADY_DEPTH {
            // Not keyed.
            if p.width_hz < CARRIER_MAX_HZ {
                let w = fine.unwrap_or_else(|| self.fine_width(p.centre_hz));
                if (WSPR_MIN_HZ..=WSPR_MAX_HZ).contains(&w) {
                    return mk(Mode::Wspr, 65);
                }
                return mk(Mode::Carrier, 70);
            }
            if (FT8_MIN_HZ..=FT8_MAX_HZ).contains(&p.width_hz) {
                let conf = (40.0 + 60.0 * st.depth).min(90.0) as u8;
                return mk(Mode::Ft8, conf);
            }
            return mk(Mode::Unknown, 30);
        }
        // Keyed on and off. PSK31 and PSK63 are dips at their symbol clocks,
        // 31.25 and 62.5 Hz: the stronger line says which.
        if twin || (PSK_MIN_HZ..=PSK_MAX_HZ).contains(&p.width_hz) {
            let line31 = clock_line(&self.env_a, 31.25);
            let line63 = clock_line(&self.env_a, 62.5);
            if line63 > PSK_CLOCK && line63 > line31 {
                return mk(Mode::Psk63, (40.0 + 2.0 * line63).min(90.0) as u8);
            }
            if line31 > PSK_CLOCK {
                return mk(Mode::Psk31, (40.0 + 2.0 * line31).min(90.0) as u8);
            }
        }
        if st.short < HELL_SHORT_MS && st.rate > HELL_RATE {
            return mk(Mode::Hell, 60);
        }
        if st.rate >= 1.0 && st.morse > MORSE_FRACTION {
            let conf = (50.0 + 60.0 * (st.morse - MORSE_FRACTION)).min(95.0) as u8;
            return mk(Mode::Cw, conf);
        }
        mk(Mode::Unknown, 30)
    }
}

// Thresholds. Chosen from the measurements in tests/detect.rs; see there.
const PEAK_OVER_FLOOR: f32 = 8.0;
/// Another peak this far from the strongest and within this power ratio of it.
/// A line narrower than this at -10 dB is one narrow signal.
const NARROW_HZ: f32 = 12.0;
const OTHER_TONE_HZ: f32 = 150.0;
const OTHER_TONE_RATIO: f32 = 30.0;
const PAIR_RATIO: f32 = 16.0;
const RTTY_CORR: f32 = -0.15;
/// The 95th percentile of the signal's envelope over the mean of a quiet
/// band's: less than this and it is too weak to classify.
const WEAK_RATIO: f32 = 5.0;
/// WSPR's four tones spread 4.4 Hz; a carrier's line is under 1 Hz.
const WSPR_MIN_HZ: f32 = 2.5;
const WSPR_MAX_HZ: f32 = 9.0;
/// PSK31's width at -10 dB and how far its clock line must stand up.
const PSK_MIN_HZ: f32 = 20.0;
const PSK_MAX_HZ: f32 = 90.0;
const SSTV_LO_HZ: f32 = 1500.0;
const SSTV_HI_HZ: f32 = 2300.0;
const SSTV_OVER_FLOOR: f32 = 3.0;
/// Share of the bins in the band that must stand up, and the most that may
/// stand up outside it.
const SSTV_FILL: f32 = 0.85;
const SSTV_OUTSIDE: f32 = 0.1;
const PSK_CLOCK: f32 = 6.0;
const STEADY_DEPTH: f32 = 0.5;
/// A carrier's -10 dB width is the window's main lobe, about four bins.
const CARRIER_MAX_HZ: f32 = 2.5 * BIN_HZ + 4.0;
const FT8_MIN_HZ: f32 = 25.0;
const FT8_MAX_HZ: f32 = 90.0;
/// Hell's pixels are 8 ms; the shortest CW mark at 40 wpm is 30 ms.
const HELL_SHORT_MS: f32 = 20.0;
const HELL_RATE: f32 = 10.0;
const MORSE_FRACTION: f32 = 0.5;

struct Stats {
    /// 95th percentile of the envelope.
    p95: f32,
    /// 5th percentile over 95th: near 1 steady, near 0 keyed.
    depth: f32,
    /// Level changes a second.
    rate: f32,
    /// Share of marks (and gaps) near one or three of the shortest.
    morse: f32,
    /// Shortest typical mark, ms.
    short: f32,
}

fn run_stats(e: &[f32; ENV_N]) -> Stats {
    // Percentiles from a 64-bin histogram of the envelope.
    let mut max = 0.0f32;
    for &v in e.iter() {
        max = max.max(v);
    }
    let mut hist = [0u32; 64];
    for &v in e.iter() {
        let b = ((v / max.max(1e-6)) * 63.0) as usize;
        hist[b.min(63)] += 1;
    }
    let pct = |q: f32| -> f32 {
        let want = (q * ENV_N as f32) as u32;
        let mut acc = 0;
        for (i, &h) in hist.iter().enumerate() {
            acc += h;
            if acc >= want {
                return (i as f32 + 0.5) / 64.0 * max;
            }
        }
        max
    };
    let (p5, p95) = (pct(0.05), pct(0.95));
    let depth = p5 / p95.max(1e-6);
    let thr = 0.5 * (p5 + p95);
    // Runs above and below the threshold, ignoring one-sample flicker.
    let mut marks = [0u16; 160];
    let mut gaps = [0u16; 160];
    let (mut nm, mut ng) = (0usize, 0usize);
    let mut changes = 0u32;
    let mut state = e[0] > thr;
    let mut run = 1u16;
    for &v in &e[1..] {
        let s = if state { v > 0.8 * thr } else { v > 1.2 * thr };
        if s == state {
            run = run.saturating_add(1);
        } else {
            changes += 1;
            if state {
                if nm < marks.len() {
                    marks[nm] = run;
                    nm += 1;
                }
            } else if ng < gaps.len() {
                gaps[ng] = run;
                ng += 1;
            }
            state = s;
            run = 1;
        }
    }
    let rate = changes as f32 / (ENV_N as f32 / ENV_RATE as f32);
    // Shortest typical mark: the 20th percentile of the marks.
    let short = if nm > 0 {
        kth(&mut marks[..nm], nm / 5) as f32
    } else {
        0.0
    };
    // Morse: marks near one or three of the shortest (a dot and a dah).
    let mut near = 0;
    for &m in &marks[..nm] {
        let m = m as f32;
        let r = m / short.max(1.0);
        if (0.7..=1.4).contains(&r) || (2.2..=3.9).contains(&r) {
            near += 1;
        }
    }
    let morse = if nm >= 6 {
        near as f32 / nm as f32
    } else {
        0.0
    };
    Stats {
        p95,
        depth,
        rate,
        morse,
        short,
    }
}

/// The `k`-th smallest (0-based) by repeated selection; small arrays only.
fn kth(a: &mut [u16], k: usize) -> u16 {
    let k = k.min(a.len() - 1);
    for i in 0..=k {
        let mut m = i;
        for j in i + 1..a.len() {
            if a[j] < a[m] {
                m = j;
            }
        }
        a.swap(i, m);
    }
    a[k]
}

/// How far the envelope's power at `hz` stands above its power a fifth lower
/// and a fifth higher: a symbol clock shows as a line.
fn clock_line(e: &[f32; ENV_N], hz: f32) -> f32 {
    let power = |f: f32| -> f32 {
        let w = 2.0 * core::f32::consts::PI * f / ENV_RATE as f32;
        let (mut re, mut im) = (0.0f32, 0.0f32);
        let mean = e.iter().map(|v| v * v).sum::<f32>() / ENV_N as f32;
        for (n, &v) in e.iter().enumerate() {
            let x = v * v - mean;
            re += x * libm::cosf(w * n as f32);
            im += x * libm::sinf(w * n as f32);
        }
        re * re + im * im
    };
    let side = 0.5 * (power(hz * 0.8) + power(hz * 1.2));
    power(hz) / side.max(1e-9)
}

fn correlation(a: &[f32; ENV_N], b: &[f32; ENV_N]) -> f32 {
    let n = ENV_N as f32;
    let (mut ma, mut mb) = (0.0, 0.0);
    for i in 0..ENV_N {
        ma += a[i];
        mb += b[i];
    }
    ma /= n;
    mb /= n;
    let (mut sab, mut saa, mut sbb) = (0.0, 0.0, 0.0);
    for i in 0..ENV_N {
        let (x, y) = (a[i] - ma, b[i] - mb);
        sab += x * y;
        saa += x * x;
        sbb += y * y;
    }
    sab / libm::sqrtf((saa * sbb).max(1e-12))
}

/// In-place radix-2 FFT of `NFFT` points.
fn fft(re: &mut [f32; NFFT], im: &mut [f32; NFFT], tw: &[(f32, f32); NFFT / 2]) {
    let mut j = 0;
    for i in 1..NFFT {
        let mut bit = NFFT >> 1;
        while j & bit != 0 {
            j ^= bit;
            bit >>= 1;
        }
        j |= bit;
        if i < j {
            re.swap(i, j);
            im.swap(i, j);
        }
    }
    let mut len = 2;
    while len <= NFFT {
        let step = NFFT / len;
        let half = len / 2;
        let mut start = 0;
        while start < NFFT {
            for k in 0..half {
                let (wr, wi) = tw[k * step];
                let (a, b) = (start + k, start + k + half);
                let tr = re[b] * wr - im[b] * wi;
                let ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
            }
            start += len;
        }
        len <<= 1;
    }
}
