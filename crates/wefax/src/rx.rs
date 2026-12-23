//! The receiver: 12 kHz audio in, events out.
//!
//! 1. FM demodulation: the audio is mixed down by 1900 Hz, low-passed
//!    (31 taps, 1300 Hz), and the frequency read from the phase step between
//!    samples. Every sample's frequency goes into a ring of one long line.
//! 2. Blocks of 0.1 s are measured for the start and stop tones: the share
//!    of the frequency's variance that lies at 300, 450 or 675 Hz (a square
//!    wave puts about 81 % in its fundamental; noise almost none). Eight
//!    blocks in a row of 300 or 675 Hz start a chart; ten of 450 Hz end it.
//!    The mean frequency over the start tone is the carrier, so tuning error
//!    is taken out of every grey level.
//! 3. Phasing: each line period is searched for the 5 %-long white pulse (a
//!    running sum of that length, its peak); pulse starts against line
//!    numbers give, by a fit that ignores outliers, where each line starts
//!    and how many samples a line really lasts, which corrects slant from a
//!    sample-clock error (`slant_ppm`).
//! 4. The first line whose part after the pulse is clearly lighter than on
//!    the phasing lines is the first picture line (so black picture lines
//!    right after phasing are taken for phasing and not handed over). Lines
//!    are then cut at the fitted starts and each pixel is the mean of the
//!    samples that fall in it.
//! 5. Lines are held back 1.1 s, so the lines that turn out to be the stop
//!    tone are dropped rather than handed over. If the signal goes (the
//!    amplitude no longer steady, or silence) for 3 s, the chart ends as
//!    Lost.

use crate::{
    ioc_width, CENTRE_HZ, LPM_MAX, LPM_MIN, MAX_WIDTH, SHIFT_HZ, START_288_HZ, START_576_HZ,
    STOP_HZ,
};

const FS: f64 = 12_000.0;
const NT: usize = 31;
const FIR_CUT_HZ: f32 = 1300.0;
const RING: usize = 16_384;
const MASK: u64 = RING as u64 - 1;
const BLOCK: u32 = 1200;
const PEND: usize = 6;
const MAX_PTS: usize = 256;
/// Blocks of start tone needed, of stop tone, and of no signal for Lost.
const START_RUN: u16 = 8;
const STOP_RUN: u16 = 10;
const ABSENT_RUN: u16 = 30;
/// Phasing lines needed before the picture may start.
const MIN_PHASING: usize = 6;
/// Mean grey (0..1000) after the pulse. The first phasing lines must be
/// below `PHASING_FIRST`; once there are three, a phasing line is within
/// `PHASING_MORE` of their mean, and the first picture line more than
/// `PICTURE_MORE` above it. Measured against the phasing lines themselves,
/// noise (which lifts clamped black) does not move the decision.
const PHASING_FIRST: i64 = 250;
const PHASING_MORE: i64 = 60;
const PICTURE_MORE: i64 = 100;
/// Share of a block's variance at the tone for it to count.
const TONE_RATIO: f32 = 0.5;
/// The tone's variance must be at least this (Hz squared): a real
/// black-white square wave has 400 squared.
const TONE_VAR: f32 = 150.0 * 150.0;
/// The signal is present while the amplitude's spread over its mean stays
/// below this (steady FM carrier: near 0; noise alone: about 0.52).
const ENV_CV_MAX: f32 = 0.4;
/// Largest clock error the slant fit accepts, parts per million.
const MAX_PPM: f64 = 3000.0;
/// Lines are handed over this many samples after they end.
const HOLD: f64 = ((STOP_RUN + 1) as u32 * BLOCK) as f64;

const TONES: [f32; 3] = [START_576_HZ, STOP_HZ, START_288_HZ];

/// What the receiver reports.
#[derive(Debug)]
pub enum Event<'a> {
    /// A start tone: a chart with this IOC (576 or 288) begins.
    Start { ioc: u16 },
    /// Picture line `y` (from 0): `grey` is `width` bytes, 0 black, 255
    /// white, valid during the call only.
    Line { y: u32, grey: &'a [u8] },
    /// The stop tone ended the chart.
    End,
    /// The signal went (or phasing was never found): the chart is cut short.
    Lost,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum St {
    Idle,
    Tone,
    Phasing,
    Image,
}

pub struct Decoder {
    // Settings.
    lpm: u16,
    width_cfg: u16,
    clock_ppm: i32,
    auto_slant: bool,
    shift: f32,
    // Demodulator.
    fir: [f32; NT],
    hre: [f32; NT],
    him: [f32; NT],
    hpos: usize,
    mix: [(f32, f32); 120],
    mix_i: usize,
    prev: (f32, f32),
    n: u64,
    ring: [i16; RING],
    // Block measurements.
    b_n: u32,
    b_start: u64,
    b_s: f64,
    b_s2: f64,
    b_ref: f32,
    g: [(f32, f32); 3],
    g_coeff: [f32; 3],
    e_s: f64,
    e_s2: f64,
    // State.
    st: St,
    run: [u16; 2],
    run_sum: [f64; 2],
    ioc: u16,
    tone_i: usize,
    centre: f32,
    c_sum: f64,
    c_cnt: u32,
    tone_blocks: u32,
    absent: u16,
    absent_first: u64,
    stop: u16,
    stop_first: u64,
    // Phasing.
    l0: f64,
    w: u64,
    boxsum: i64,
    k: u32,
    exp: f64,
    win_start: u64,
    win_end: u64,
    best: i64,
    best_n: u64,
    pts: [(u32, f64); MAX_PTS],
    npts: usize,
    fit: Option<(f64, f64)>,
    rest_sum: i64,
    rest_n: i64,
    // Picture.
    width: usize,
    k0: u32,
    y: u32,
    line_start: f64,
    line_next: f64,
    sums: [f32; MAX_WIDTH],
    cnt: [u16; MAX_WIDTH],
    pend: [[u8; MAX_WIDTH]; PEND],
    pend_end: [f64; PEND],
    pend_y: [u32; PEND],
    pend_head: usize,
    pend_len: usize,
}

impl Default for Decoder {
    fn default() -> Self {
        Self::new()
    }
}

impl Decoder {
    pub fn new() -> Self {
        let mut fir = [0.0f32; NT];
        let fc = FIR_CUT_HZ / FS as f32;
        let mid = (NT / 2) as f32;
        let mut sum = 0.0;
        for (i, h) in fir.iter_mut().enumerate() {
            let x = i as f32 - mid;
            let sinc = if x == 0.0 {
                2.0 * fc
            } else {
                libm::sinf(core::f32::consts::TAU * fc * x) / (core::f32::consts::PI * x)
            };
            let win = 0.54 - 0.46 * libm::cosf(core::f32::consts::TAU * i as f32 / (NT - 1) as f32);
            *h = sinc * win;
            sum += *h;
        }
        for h in fir.iter_mut() {
            *h /= sum;
        }
        // 1900 Hz at 12 kHz is 19 turns in 120 samples.
        let mut mix = [(0.0f32, 0.0f32); 120];
        for (i, m) in mix.iter_mut().enumerate() {
            let a = core::f64::consts::TAU * 19.0 * i as f64 / 120.0;
            *m = (libm::cos(a) as f32, -libm::sin(a) as f32);
        }
        let mut g_coeff = [0.0f32; 3];
        for (c, f) in g_coeff.iter_mut().zip(TONES) {
            *c = 2.0 * libm::cosf(core::f32::consts::TAU * f / FS as f32);
        }
        Decoder {
            lpm: 120,
            width_cfg: 0,
            clock_ppm: 0,
            auto_slant: true,
            shift: SHIFT_HZ,
            fir,
            hre: [0.0; NT],
            him: [0.0; NT],
            hpos: 0,
            mix,
            mix_i: 0,
            prev: (0.0, 0.0),
            n: 0,
            ring: [CENTRE_HZ as i16; RING],
            b_n: 0,
            b_start: 0,
            b_s: 0.0,
            b_s2: 0.0,
            b_ref: CENTRE_HZ,
            g: [(0.0, 0.0); 3],
            g_coeff,
            e_s: 0.0,
            e_s2: 0.0,
            st: St::Idle,
            run: [0; 2],
            run_sum: [0.0; 2],
            ioc: 0,
            tone_i: 0,
            centre: CENTRE_HZ,
            c_sum: 0.0,
            c_cnt: 0,
            tone_blocks: 0,
            absent: 0,
            absent_first: 0,
            stop: 0,
            stop_first: 0,
            l0: 6000.0,
            w: 300,
            boxsum: 0,
            k: 0,
            exp: 0.0,
            win_start: 0,
            win_end: 0,
            best: -1,
            best_n: 0,
            pts: [(0, 0.0); MAX_PTS],
            npts: 0,
            fit: None,
            rest_sum: 0,
            rest_n: 0,
            width: MAX_WIDTH,
            k0: 0,
            y: 0,
            line_start: 0.0,
            line_next: 0.0,
            sums: [0.0; MAX_WIDTH],
            cnt: [0; MAX_WIDTH],
            pend: [[0; MAX_WIDTH]; PEND],
            pend_end: [0.0; PEND],
            pend_y: [0; PEND],
            pend_head: 0,
            pend_len: 0,
        }
    }

    /// Lines a minute of the charts to receive (60..=240; 120 at start).
    /// The signal does not carry it. Takes effect at the next start tone.
    pub fn set_lpm(&mut self, lpm: u16) -> bool {
        if (LPM_MIN..=LPM_MAX).contains(&lpm) {
            self.lpm = lpm;
            true
        } else {
            false
        }
    }

    pub fn lpm(&self) -> u16 {
        self.lpm
    }

    /// Pixels in a line handed over: 0 (at start) for pi x IOC (1810 for
    /// IOC 576, 905 for IOC 288), else 1..=`MAX_WIDTH`. Takes effect at the
    /// next start tone.
    pub fn set_width(&mut self, w: u16) {
        self.width_cfg = w.min(MAX_WIDTH as u16);
    }

    /// The width of the lines of the chart in progress (or the next one).
    pub fn width(&self) -> usize {
        self.width
    }

    /// A known error of the receiver's sample clock, parts per million (the
    /// audio runs `ppm` fast: a line lasts that many more samples). Used as
    /// the starting point, and as the answer when the slant fit is off.
    /// Refused beyond +-3000.
    pub fn set_clock_ppm(&mut self, ppm: i32) -> bool {
        if f64::from(ppm).abs() <= MAX_PPM {
            self.clock_ppm = ppm;
            true
        } else {
            false
        }
    }

    /// Measure the line length from the phasing signal (on at start). Off,
    /// the line length is the nominal one corrected by `set_clock_ppm`.
    pub fn set_auto_slant(&mut self, on: bool) {
        self.auto_slant = on;
    }

    /// Black-to-white shift in Hz (800 at start; 850 for stations with
    /// +-425 Hz). 100..=1200.
    pub fn set_shift(&mut self, hz: u16) -> bool {
        if (100..=1200).contains(&hz) {
            self.shift = f32::from(hz);
            true
        } else {
            false
        }
    }

    /// Give up any chart in progress and listen for a start tone. Settings
    /// are kept.
    pub fn reset(&mut self) {
        self.go_idle();
    }

    /// True from the start tone to End or Lost.
    pub fn busy(&self) -> bool {
        self.st != St::Idle
    }

    /// True once the picture lines have begun.
    pub fn in_picture(&self) -> bool {
        self.st == St::Image
    }

    /// IOC of the chart in progress (or the last one), 0 before any.
    pub fn ioc(&self) -> u16 {
        self.ioc
    }

    /// Tuning error measured on the start tone, Hz (carrier minus 1900).
    pub fn tuning_hz(&self) -> i32 {
        libm::roundf(self.centre - CENTRE_HZ) as i32
    }

    /// The sample-clock error the line length was set from (measured on the
    /// phasing signal, or the one set), parts per million.
    pub fn slant_ppm(&self) -> i32 {
        let nominal = FS * 60.0 / f64::from(self.lpm);
        match self.fit {
            Some((_, slope)) => libm::round((slope / nominal - 1.0) * 1e6) as i32,
            None => self.clock_ppm,
        }
    }

    fn go_idle(&mut self) {
        self.st = St::Idle;
        self.run = [0; 2];
        self.run_sum = [0.0; 2];
        self.absent = 0;
        self.stop = 0;
        self.pend_len = 0;
    }

    /// Feed audio at 12 kHz; `f` receives the events.
    pub fn push<F: FnMut(Event)>(&mut self, x: &[i16], mut f: F) {
        for &s in x {
            let (hz, env) = self.demod(f32::from(s));
            let n = self.n;
            if let Some(r) = self.ring.get_mut((n & MASK) as usize) {
                *r = hz as i16;
            }
            match self.st {
                St::Phasing => self.phasing_sample(n, &mut f),
                St::Image => self.image_sample(n, hz, &mut f),
                St::Idle | St::Tone => {}
            }
            self.block_add(hz, env);
            if self.b_n >= BLOCK {
                self.block_end(&mut f);
            }
            self.n += 1;
        }
    }

    /// Frequency (Hz, held to 1100..2700) and amplitude of one sample.
    fn demod(&mut self, x: f32) -> (f32, f32) {
        let (c, s) = self.mix.get(self.mix_i).copied().unwrap_or((1.0, 0.0));
        self.mix_i = (self.mix_i + 1) % 120;
        if let (Some(r), Some(i)) = (self.hre.get_mut(self.hpos), self.him.get_mut(self.hpos)) {
            *r = x * c;
            *i = x * s;
        }
        let mut re = 0.0;
        let mut im = 0.0;
        // History is a ring: the oldest sample is just after the newest.
        let (r1, r0) = self.hre.split_at((self.hpos + 1) % NT);
        let (i1, i0) = self.him.split_at((self.hpos + 1) % NT);
        let hist = r0.iter().chain(r1.iter()).zip(i0.iter().chain(i1.iter()));
        for ((a, b), h) in hist.zip(self.fir.iter()) {
            re += a * h;
            im += b * h;
        }
        self.hpos = (self.hpos + 1) % NT;
        let (pr, pi) = self.prev;
        self.prev = (re, im);
        let dr = re * pr + im * pi;
        let di = im * pr - re * pi;
        let dphi = libm::atan2f(di, dr);
        let hz = CENTRE_HZ + dphi * FS as f32 / core::f32::consts::TAU;
        (hz.clamp(1100.0, 2700.0), libm::sqrtf(re * re + im * im))
    }

    fn block_add(&mut self, hz: f32, env: f32) {
        if self.b_n == 0 {
            self.b_start = self.n;
        }
        self.b_n += 1;
        self.b_s += f64::from(hz);
        self.b_s2 += f64::from(hz) * f64::from(hz);
        let v = hz - self.b_ref;
        for (g, c) in self.g.iter_mut().zip(self.g_coeff) {
            let s0 = v + c * g.0 - g.1;
            g.1 = g.0;
            g.0 = s0;
        }
        self.e_s += f64::from(env);
        self.e_s2 += f64::from(env) * f64::from(env);
    }

    fn block_end<F: FnMut(Event)>(&mut self, f: &mut F) {
        let b = f64::from(self.b_n);
        let mean = (self.b_s / b) as f32;
        let var = (self.b_s2 / b - (self.b_s / b) * (self.b_s / b)).max(0.0) as f32;
        let mut r = [0.0f32; 3];
        for ((ri, g), c) in r.iter_mut().zip(self.g).zip(self.g_coeff) {
            let p = g.0 * g.0 + g.1 * g.1 - c * g.0 * g.1;
            if var > 0.0 {
                *ri = 2.0 * p / (b as f32 * b as f32 * var);
            }
        }
        let em = self.e_s / b;
        let ev = (self.e_s2 / b - em * em).max(0.0);
        let present = em > 1.0 && libm::sqrt(ev) / em < f64::from(ENV_CV_MAX);
        let start = self.b_start;
        self.b_n = 0;
        self.b_s = 0.0;
        self.b_s2 = 0.0;
        self.b_ref = mean;
        self.g = [(0.0, 0.0); 3];
        self.e_s = 0.0;
        self.e_s2 = 0.0;
        let tone = |i: usize| r.get(i).is_some_and(|&v| v > TONE_RATIO) && var > TONE_VAR;

        if self.st != St::Idle {
            if present {
                self.absent = 0;
            } else {
                if self.absent == 0 {
                    self.absent_first = start;
                }
                self.absent += 1;
                if self.absent >= ABSENT_RUN {
                    let upto = self.absent_first as f64;
                    self.flush(upto, f);
                    f(Event::Lost);
                    self.go_idle();
                    return;
                }
            }
        }
        match self.st {
            St::Idle => {
                for (j, &ti) in [0usize, 2].iter().enumerate() {
                    let (Some(run), Some(sum)) = (self.run.get_mut(j), self.run_sum.get_mut(j))
                    else {
                        continue;
                    };
                    if tone(ti) && present {
                        *run += 1;
                        *sum += f64::from(mean);
                    } else {
                        *run = 0;
                        *sum = 0.0;
                    }
                    if *run >= START_RUN {
                        self.c_sum = *sum;
                        self.c_cnt = u32::from(*run);
                        self.ioc = if ti == 0 { 576 } else { 288 };
                        self.tone_i = ti;
                        self.st = St::Tone;
                        self.tone_blocks = 0;
                        self.absent = 0;
                        self.centre = (self.c_sum / f64::from(self.c_cnt)) as f32;
                        f(Event::Start { ioc: self.ioc });
                        break;
                    }
                }
            }
            St::Tone => {
                self.tone_blocks += 1;
                if tone(self.tone_i) {
                    self.c_sum += f64::from(mean);
                    self.c_cnt += 1;
                    self.centre = (self.c_sum / f64::from(self.c_cnt)) as f32;
                } else if r.get(self.tone_i).is_some_and(|&v| v < 0.3) {
                    self.begin_phasing();
                } else if self.tone_blocks > 300 {
                    f(Event::Lost);
                    self.go_idle();
                }
            }
            St::Phasing | St::Image => {
                if tone(1) {
                    if self.stop == 0 {
                        self.stop_first = start;
                    }
                    self.stop += 1;
                } else {
                    self.stop = 0;
                }
                if self.stop >= STOP_RUN {
                    if self.st == St::Image {
                        let upto = self.stop_first as f64 + f64::from(BLOCK / 2);
                        self.flush(upto, f);
                        f(Event::End);
                    } else {
                        f(Event::Lost);
                    }
                    self.go_idle();
                } else if self.st == St::Image {
                    // While the signal may be going, hold the lines since.
                    let mut upto = self.n as f64 - HOLD;
                    if self.absent > 0 {
                        upto = upto.min(self.absent_first as f64);
                    }
                    self.flush(upto, f);
                }
            }
        }
    }

    /// Grey level of a frequency, 0 black .. 1000 white.
    fn q(&self, hz: i16) -> i64 {
        let black = self.centre - self.shift / 2.0;
        ((f32::from(hz) - black) / self.shift * 1000.0).clamp(0.0, 1000.0) as i64
    }

    fn ring_at(&self, m: u64) -> i16 {
        self.ring.get((m & MASK) as usize).copied().unwrap_or(0)
    }

    fn begin_phasing(&mut self) {
        let nominal = FS * 60.0 / f64::from(self.lpm);
        self.l0 = nominal * (1.0 + f64::from(self.clock_ppm) * 1e-6);
        self.w = libm::round(self.l0 / 20.0) as u64;
        self.width = if self.width_cfg == 0 {
            ioc_width(self.ioc)
        } else {
            usize::from(self.width_cfg)
        };
        self.st = St::Phasing;
        self.npts = 0;
        self.fit = None;
        self.rest_sum = 0;
        self.rest_n = 0;
        self.k = 0;
        self.stop = 0;
        let n0 = self.n + 1;
        self.boxsum = (n0.saturating_sub(self.w)..n0)
            .map(|m| self.q(self.ring_at(m)))
            .sum();
        self.exp = n0 as f64 + self.l0 / 2.0 - self.w as f64 + 1.0;
        self.win_start = n0;
        self.win_end = n0 + self.l0 as u64 - 1;
        self.best = -1;
    }

    fn phasing_sample<F: FnMut(Event)>(&mut self, n: u64, f: &mut F) {
        let q_in = self.q(self.ring_at(n));
        let q_out = if n >= self.w {
            self.q(self.ring_at(n - self.w))
        } else {
            0
        };
        self.boxsum += q_in - q_out;
        if n >= self.win_start && self.boxsum > self.best {
            self.best = self.boxsum;
            self.best_n = n;
        }
        if n >= self.win_end {
            self.close_window(n, f);
        }
    }

    fn close_window<F: FnMut(Event)>(&mut self, n: u64, f: &mut F) {
        let w = self.w as f64;
        let a = self.best_n as f64 - w + 1.0;
        let start_ref = if self.fit.is_some() { self.exp } else { a };
        let from = (start_ref + w + w / 4.0).max(0.0) as u64;
        let from = from.max(n.saturating_sub(RING as u64 - 1));
        let (mut rs, mut rc) = (0i64, 0i64);
        for m in from..=n {
            rs += self.q(self.ring_at(m));
            rc += 1;
        }
        let rest = if rc > 0 { rs / rc } else { 0 };
        let smean = self.best / self.w.max(1) as i64;
        let near = self.fit.is_none() || libm::fabs(a - self.exp) < self.l0 / 8.0;
        let base = if self.rest_n >= 3 {
            Some(self.rest_sum / self.rest_n)
        } else {
            None
        };
        let black = base.map_or(rest < PHASING_FIRST, |b| rest < b + PHASING_MORE);
        if smean > 600 && black && near && self.npts < MAX_PTS {
            self.rest_sum += rest;
            self.rest_n += 1;
            if let Some(p) = self.pts.get_mut(self.npts) {
                *p = (self.k, a);
                self.npts += 1;
            }
            if self.npts >= 4 {
                self.fit = Some(self.fit_lines());
            }
        }
        if let Some((c, s)) = self.fit {
            if self.npts >= MIN_PHASING && base.is_some_and(|b| rest > b + PICTURE_MORE) {
                self.begin_image(self.k, c, s, n, f);
                return;
            }
        }
        // Phasing should last 30 s: give it three times that.
        let limit = u32::from(self.lpm) * 3 / 2;
        if self.k + 1 >= limit {
            if let (Some((c, s)), true) = (self.fit, self.npts >= MIN_PHASING) {
                self.begin_image(self.k + 1, c, s, n, f);
            } else {
                f(Event::Lost);
                self.go_idle();
            }
            return;
        }
        self.k += 1;
        self.exp = match (
            self.fit,
            self.npts.checked_sub(1).and_then(|i| self.pts.get(i)),
        ) {
            (Some((c, s)), _) => c + s * f64::from(self.k),
            (None, Some(&(kl, al))) => al + f64::from(self.k - kl) * self.l0,
            (None, None) => self.exp + self.l0,
        };
        let centre = self.exp + w - 1.0;
        self.win_start = ((centre - self.l0 / 2.0).max(0.0) as u64).max(n + 1);
        self.win_end = ((centre + self.l0 / 2.0) as u64).max(self.win_start);
        self.best = -1;
    }

    /// Line start = c + slope x line number, from the phasing pulses.
    fn fit_lines(&self) -> (f64, f64) {
        let pts = self.pts.get(..self.npts).unwrap_or(&[]);
        let mut tmp = [0.0f64; MAX_PTS];
        let mut slope = self.l0;
        if self.auto_slant {
            let mut m = 0;
            for (p, q) in pts.iter().zip(pts.iter().skip(1)) {
                if let Some(t) = tmp.get_mut(m) {
                    *t = (q.1 - p.1) / f64::from(q.0 - p.0);
                    m += 1;
                }
            }
            slope = median(tmp.get_mut(..m).unwrap_or(&mut []));
        }
        let lo = self.l0 * (1.0 - MAX_PPM * 1e-6) / (1.0 + f64::from(self.clock_ppm) * 1e-6);
        let hi = self.l0 * (1.0 + MAX_PPM * 1e-6) / (1.0 + f64::from(self.clock_ppm) * 1e-6);
        if !(lo..=hi).contains(&slope) {
            slope = self.l0;
        }
        for (t, p) in tmp.iter_mut().zip(pts) {
            *t = p.1 - slope * f64::from(p.0);
        }
        let c = median(tmp.get_mut(..pts.len()).unwrap_or(&mut []));
        if !self.auto_slant {
            return (c, slope);
        }
        // Least squares on the points near that line.
        let tol = (self.w as f64 / 10.0).max(3.0);
        let (mut sn, mut sk, mut sa, mut skk, mut ska) = (0.0, 0.0, 0.0, 0.0, 0.0);
        for p in pts {
            let k = f64::from(p.0);
            if libm::fabs(p.1 - c - slope * k) < tol {
                sn += 1.0;
                sk += k;
                sa += p.1;
                skk += k * k;
                ska += k * p.1;
            }
        }
        let den = sn * skk - sk * sk;
        if sn < 4.0 || den <= 0.0 {
            return (c, slope);
        }
        let s2 = (sn * ska - sk * sa) / den;
        if !(lo..=hi).contains(&s2) {
            return (c, slope);
        }
        ((sa - s2 * sk) / sn, s2)
    }

    fn begin_image<F: FnMut(Event)>(&mut self, k: u32, c: f64, s: f64, n: u64, f: &mut F) {
        self.st = St::Image;
        self.fit = Some((c, s));
        self.k0 = k;
        self.y = 0;
        self.stop = 0;
        self.pend_len = 0;
        self.line_start = c + s * f64::from(k);
        self.line_next = self.line_start + s;
        self.sums = [0.0; MAX_WIDTH];
        self.cnt = [0; MAX_WIDTH];
        let from = (self.line_start.max(0.0) as u64).max(n.saturating_sub(RING as u64 - 1));
        for m in from..=n {
            let hz = self.ring_at(m);
            self.image_sample(m, f32::from(hz), f);
        }
    }

    fn image_sample<F: FnMut(Event)>(&mut self, m: u64, hz: f32, f: &mut F) {
        let t = m as f64;
        if t < self.line_start {
            return;
        }
        while t >= self.line_next {
            self.finish_line(f);
        }
        let period = self.line_next - self.line_start;
        let x = ((t + 0.5 - self.line_start) / period * self.width as f64) as usize;
        let x = x.min(self.width.saturating_sub(1));
        let black = self.centre - self.shift / 2.0;
        let lvl = ((hz - black) / self.shift * 255.0).clamp(-64.0, 319.0);
        if let (Some(s), Some(c)) = (self.sums.get_mut(x), self.cnt.get_mut(x)) {
            *s += lvl;
            *c += 1;
        }
    }

    fn finish_line<F: FnMut(Event)>(&mut self, f: &mut F) {
        if self.pend_len >= PEND {
            // Cannot happen with lines of 3000 samples or more; hand over the
            // oldest rather than lose it.
            let upto = self.pend_end.get(self.pend_head).copied().unwrap_or(0.0);
            self.flush(upto, f);
        }
        let slot = (self.pend_head + self.pend_len) % PEND;
        let wdt = self.width;
        let mut last = None;
        if let Some(out) = self.pend.get_mut(slot) {
            for (o, (s, c)) in out
                .iter_mut()
                .zip(self.sums.iter().zip(self.cnt.iter()))
                .take(wdt)
            {
                if *c > 0 {
                    let v = libm::roundf(*s / f32::from(*c)).clamp(0.0, 255.0) as u8;
                    *o = v;
                    last = Some(v);
                } else {
                    *o = last.unwrap_or(255);
                }
            }
        }
        if let Some(e) = self.pend_end.get_mut(slot) {
            *e = self.line_next;
        }
        if let Some(e) = self.pend_y.get_mut(slot) {
            *e = self.y;
        }
        self.pend_len += 1;
        self.sums = [0.0; MAX_WIDTH];
        self.cnt = [0; MAX_WIDTH];
        self.y += 1;
        let (c, s) = self.fit.unwrap_or((self.line_next, self.l0));
        self.line_start = self.line_next;
        self.line_next = c + s * f64::from(self.k0 + self.y + 1);
    }

    /// Hand over the held lines that end by `upto` (a sample number).
    fn flush<F: FnMut(Event)>(&mut self, upto: f64, f: &mut F) {
        while self.pend_len > 0 {
            let h = self.pend_head;
            let end = self.pend_end.get(h).copied().unwrap_or(0.0);
            if end > upto {
                break;
            }
            let y = self.pend_y.get(h).copied().unwrap_or(0);
            if let Some(line) = self.pend.get(h).and_then(|l| l.get(..self.width)) {
                f(Event::Line { y, grey: line });
            }
            self.pend_head = (h + 1) % PEND;
            self.pend_len -= 1;
        }
    }
}

/// Median of `v` (sorted in place); 0 when empty.
fn median(v: &mut [f64]) -> f64 {
    for i in 1..v.len() {
        let mut j = i;
        while j > 0 && v.get(j - 1) > v.get(j) {
            v.swap(j - 1, j);
            j -= 1;
        }
    }
    let n = v.len();
    if n == 0 {
        return 0.0;
    }
    let a = v.get((n - 1) / 2).copied().unwrap_or(0.0);
    let b = v.get(n / 2).copied().unwrap_or(0.0);
    (a + b) / 2.0
}
