//! The ARDOP receiver: 12 kHz audio in, decoded frames out.
//!
//! Written for this crate (ardopcf's receiver was read for what it
//! measures, not ported):
//!
//! 1. Leader search. The audio is mixed down from 1500 Hz and decimated to
//!    1500 Hz complex. Every 20 ms the last 80 ms are transformed at 6.25 Hz
//!    spacing over +-225 Hz, and a pair of lines 50 Hz apart (the two-tone
//!    leader, offset by up to the tuning range) well above the median bin
//!    is looked for, twice running.
//! 2. Fine tuning and symbol timing from the same 80 ms: the frequency
//!    from the phase between samples one symbol apart, the symbol edges
//!    from the phase of the leader's 25 Hz envelope.
//! 3. Sync: leader symbols are correlated one by one (half-sine matched
//!    window); they alternate in sign until the sync symbol, which does not.
//! 4. Header: the ten 50 baud 4FSK symbols, decided by minimum distance
//!    over every frame type and the session IDs being listened for (the
//!    type is sent twice, once XORed with the session ID, plus parity).
//! 5. Data: 4FSK by the strongest tone; PSK/QAM by the phase difference
//!    between half-sine matched symbols, with the frequency tracked from
//!    the decision errors; Reed-Solomon and CRC per carrier. Carriers that
//!    decoded are kept when the same frame is repeated ("memory ARQ").
//!
//! Quality (0..100, sent back in ACK/NAK) is computed the way ardopcf
//! computes it (`Update4FSKConstellation`, `UpdatePhaseConstellation`).

use crate::encode::{self, MAX_DATA};
use crate::frames::{self, Modulation};
use crate::tx::{psk_freq, FSK100, FSK50, RATE};
use core::f32::consts::PI;
use libm::{atan2f, cosf, log10f, sinf, sqrtf};

/// Raw audio kept, samples (0.68 s at 12 kHz).
const RING: usize = 8192;
/// Decimated (1500 Hz complex) samples kept.
const DRING: usize = 512;
const DECIM: usize = 8;
const TAPS: usize = 64;
/// Leader search window, decimated samples (80 ms).
const WIN: usize = 120;
/// Search bins either side of 1500 Hz at 6.25 Hz (+-225 Hz).
const BINS: usize = 36;
const NB: usize = 2 * BINS + 1;
/// Most bytes on one carrier (16QAM: 128 + 3 + 64).
const MAX_CAR_BYTES: usize = 195;
/// The longest leader followed, 20 ms symbols.
const LEADER_SYMS: usize = 200;
/// Early/late offset of the leader timing tracker, samples.
const EL: u64 = 40;

#[derive(Clone, Copy, Default, Debug)]
struct C {
    re: f32,
    im: f32,
}

impl C {
    const ZERO: C = C { re: 0.0, im: 0.0 };
    fn new(re: f32, im: f32) -> C {
        C { re, im }
    }
    fn mul(self, o: C) -> C {
        C::new(
            self.re * o.re - self.im * o.im,
            self.re * o.im + self.im * o.re,
        )
    }
    fn conj(self) -> C {
        C::new(self.re, -self.im)
    }
    fn add(self, o: C) -> C {
        C::new(self.re + o.re, self.im + o.im)
    }
    fn scale(self, k: f32) -> C {
        C::new(self.re * k, self.im * k)
    }
    fn norm2(self) -> f32 {
        self.re * self.re + self.im * self.im
    }
    fn arg(self) -> f32 {
        atan2f(self.im, self.re)
    }
    fn expj(a: f32) -> C {
        C::new(cosf(a), sinf(a))
    }
}

/// A received frame.
#[derive(Clone)]
pub struct RxFrame {
    pub frame_type: u8,
    /// The session ID the header matched (0xFF for unconnected frames).
    pub session: u8,
    /// Everything the frame carries came through (CRC/RS good, ConAck copies
    /// agreeing); always true for header-only frames.
    pub ok: bool,
    /// Data frames: the user bytes of the carriers that decoded, in carrier
    /// order (all of them when `ok`). ConReq, Ping, ID: the 12 field bytes.
    /// ConAck, PingAck: the one agreed byte.
    pub data: [u8; MAX_DATA],
    pub len: usize,
    /// Decode quality 0..100 as ardopcf reports it.
    pub quality: u8,
    /// Signal to noise in 3 kHz, dB, from the leader.
    pub snr_db: i8,
    /// Tuning offset found, tenths of a hertz.
    pub offset_dhz: i16,
    /// Leader heard, ms (for the ConAck timing byte).
    pub leader_ms: u16,
    /// Bytes the Reed-Solomon decoder corrected (all carriers).
    pub rs_fixed: u16,
    /// Bit per carrier that decoded (data frames).
    pub carriers_ok: u8,
}

impl RxFrame {
    const fn new() -> Self {
        RxFrame {
            frame_type: 0,
            session: 0,
            ok: false,
            data: [0; MAX_DATA],
            len: 0,
            quality: 0,
            snr_db: 0,
            offset_dhz: 0,
            leader_ms: 0,
            rs_fixed: 0,
            carriers_ok: 0,
        }
    }

    pub fn payload(&self) -> &[u8] {
        &self.data[..self.len]
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum St {
    Search,
    Leader,
    Header,
    Fsk,
    PskRef,
    Psk,
}

/// Counters for tests and the screen.
#[derive(Clone, Copy, Default, Debug, PartialEq, Eq)]
pub struct RxStats {
    pub leaders: u32,
    pub syncs: u32,
    pub headers: u32,
    pub header_fails: u32,
    pub frames_ok: u32,
    pub frames_bad: u32,
}

/// The receiver. About 40 kB, no heap; call [`Demodulator::push`] with
/// 12 kHz audio.
pub struct Demodulator {
    ready: bool,
    ring: [i16; RING],
    written: u64,
    // decimator
    taps: [f32; TAPS],
    hist: [C; TAPS],
    dring: [C; DRING],
    dwritten: u64,
    tw: [C; 240],
    win240: [f32; 240],
    win120: [f32; 120],
    // search
    hits: u8,
    last_bin: i32,
    search_from: u64,
    snr_db: i8,
    tuning_bins: i32,
    // frame
    st: St,
    pos: u64,
    nsym: usize,
    count: usize,
    delta: f32,
    phi: f32,
    prev: C,
    good_run: u32,
    leader_start: u64,
    lead_mag: f32,
    lead_z: C,
    hdr: [[f32; 4]; 10],
    /// Session IDs accepted besides 0xFF.
    extra: [u8; 2],
    nextra: usize,
    frame_type: u8,
    session: u8,
    per: usize,
    bytes: [[u8; MAX_CAR_BYTES]; 8],
    psk_prev: [C; 8],
    qam_thr: [f32; 8],
    qsum: f32,
    qn: u32,
    // per carrier phase errors / magnitudes for the quality figure
    perr: f32,
    mags_in: (f32, u32),
    mags_out: (f32, u32),
    rad_err_in: f32,
    rad_err_out: f32,
    mags_buf_max: f32,
    leader_ms: u16,
    // memory ARQ
    mem_type: u8,
    mem_session: u8,
    mem_ok: u8,
    mem_len: [u8; 8],
    mem: [[u8; 128]; 8],
    out: RxFrame,
    stats: RxStats,
}

impl Demodulator {
    pub const fn new() -> Self {
        Demodulator {
            ready: false,
            ring: [0; RING],
            written: 0,
            taps: [0.0; TAPS],
            hist: [C::ZERO; TAPS],
            dring: [C::ZERO; DRING],
            dwritten: 0,
            tw: [C::ZERO; 240],
            win240: [0.0; 240],
            win120: [0.0; 120],
            hits: 0,
            last_bin: 0,
            search_from: 0,
            snr_db: 0,
            tuning_bins: 0,
            st: St::Search,
            pos: 0,
            nsym: 0,
            count: 0,
            delta: 0.0,
            phi: 0.0,
            prev: C::ZERO,
            good_run: 0,
            leader_start: 0,
            lead_mag: 0.0,
            lead_z: C::ZERO,
            hdr: [[0.0; 4]; 10],
            extra: [0; 2],
            nextra: 0,
            frame_type: 0,
            session: 0,
            per: 0,
            bytes: [[0; MAX_CAR_BYTES]; 8],
            psk_prev: [C::ZERO; 8],
            qam_thr: [0.0; 8],
            qsum: 0.0,
            qn: 0,
            perr: 0.0,
            mags_in: (0.0, 0),
            mags_out: (0.0, 0),
            rad_err_in: 0.0,
            rad_err_out: 0.0,
            mags_buf_max: 0.0,
            leader_ms: 0,
            mem_type: 0,
            mem_session: 0,
            mem_ok: 0,
            mem_len: [0; 8],
            mem: [[0; 128]; 8],
            out: RxFrame::new(),
            stats: RxStats {
                leaders: 0,
                syncs: 0,
                headers: 0,
                header_fails: 0,
                frames_ok: 0,
                frames_bad: 0,
            },
        }
    }

    /// Fill the tables (done by the first `push` if not called).
    pub fn init(&mut self) {
        // Low-pass for the decimator: Blackman-windowed sinc, cutoff 450 Hz.
        let fc = 450.0 / RATE as f32;
        let mut sum = 0.0;
        for i in 0..TAPS {
            let m = i as f32 - (TAPS as f32 - 1.0) / 2.0;
            let s = if m == 0.0 {
                2.0 * fc
            } else {
                sinf(2.0 * PI * fc * m) / (PI * m)
            };
            let x = 2.0 * PI * i as f32 / (TAPS as f32 - 1.0);
            let w = 0.42 - 0.5 * cosf(x) + 0.08 * cosf(2.0 * x);
            self.taps[i] = s * w;
            sum += s * w;
        }
        for t in self.taps.iter_mut() {
            *t /= sum;
        }
        for i in 0..240 {
            self.tw[i] = C::expj(-2.0 * PI * i as f32 / 240.0);
            self.win240[i] = sinf(PI * i as f32 / 240.0);
        }
        for i in 0..120 {
            self.win120[i] = sinf(PI * i as f32 / 119.0);
        }
        self.ready = true;
    }

    /// Session IDs whose frames to accept, besides 0xFF (always): the
    /// current session and, if any, a pending or previous one.
    pub fn set_sessions(&mut self, ids: &[u8]) {
        self.extra = [0; 2];
        self.nextra = 0;
        for &id in ids.iter().take(2) {
            if id != 0xFF {
                self.extra[self.nextra] = id;
                self.nextra += 1;
            }
        }
    }

    /// Tuning range searched, Hz either side of 1500 (25..=200).
    pub fn set_tuning_range(&mut self, hz: u16) {
        self.tuning_bins = (hz.clamp(25, 200) as f32 / 6.25) as i32;
    }

    /// Forget carriers kept from earlier copies of a data frame.
    pub fn reset_memory(&mut self) {
        self.mem_ok = 0;
        self.mem_type = 0;
    }

    pub fn stats(&self) -> RxStats {
        self.stats
    }

    /// True while a frame is being received (after its leader was found).
    pub fn busy(&self) -> bool {
        self.st != St::Search
    }

    /// Drop any frame in progress and look for a new leader.
    pub fn reset(&mut self) {
        self.st = St::Search;
        self.hits = 0;
    }

    /// Audio in (12 kHz); `on_frame` is called for each frame whose header
    /// decoded, good or not.
    pub fn push(&mut self, x: &[i16], on_frame: &mut dyn FnMut(&RxFrame)) {
        if !self.ready {
            self.init();
        }
        for &s in x {
            let n = self.written;
            self.ring[(n % RING as u64) as usize] = s;
            self.written = n + 1;
            self.decimate(n, s);
            while self.st != St::Search && self.pos + self.need() as u64 <= self.written {
                self.step(on_frame);
            }
        }
    }

    fn need(&self) -> usize {
        match self.st {
            St::Leader => 240 + EL as usize,
            St::Header => 240,
            St::Fsk => {
                let b = frames::info(self.frame_type).map_or(50, |i| i.baud) as usize;
                RATE as usize / b
            }
            _ => 120,
        }
    }

    fn at(&self, i: u64) -> f32 {
        self.ring[(i % RING as u64) as usize] as f32
    }

    // ---- 1. decimator and leader search ----------------------------

    fn decimate(&mut self, n: u64, s: i16) {
        // 1500 Hz is 1/8 of the rate: the mixer is an 8-step table.
        const COS8: [f32; 8] = [
            1.0,
            0.707_106_77,
            0.0,
            -0.707_106_77,
            -1.0,
            -0.707_106_77,
            0.0,
            0.707_106_77,
        ];
        let k = (n % 8) as usize;
        let v = s as f32;
        self.hist[(n % TAPS as u64) as usize] = C::new(v * COS8[k], -v * COS8[(k + 6) % 8]);
        if n % DECIM as u64 != DECIM as u64 - 1 {
            return;
        }
        let mut acc = C::ZERO;
        for i in 0..TAPS {
            let h = self.hist[((n + TAPS as u64 - i as u64) % TAPS as u64) as usize];
            acc = acc.add(h.scale(self.taps[i]));
        }
        let d = self.dwritten;
        self.dring[(d % DRING as u64) as usize] = acc;
        self.dwritten = d + 1;
        if self.st == St::Search && self.dwritten >= WIN as u64 && self.dwritten.is_multiple_of(30)
        {
            self.search();
        }
    }

    /// Raw-sample time of decimated sample `k` (centre of the filter).
    fn dtime(k: u64) -> f64 {
        (k * DECIM as u64) as f64 + (DECIM as f64 - 1.0) - (TAPS as f64 - 1.0) / 2.0
    }

    fn search(&mut self) {
        let k0 = self.dwritten - WIN as u64;
        if k0 < self.search_from {
            return;
        }
        let mut w = [C::ZERO; WIN];
        for (i, v) in w.iter_mut().enumerate() {
            *v = self.dring[((k0 + i as u64) % DRING as u64) as usize];
        }
        let mut p = [0.0f32; NB];
        for (b, pb) in p.iter_mut().enumerate() {
            let m = b as i32 - BINS as i32;
            let step = m.rem_euclid(240) as usize;
            let mut acc = C::ZERO;
            let mut idx = 0usize;
            for &x in w.iter() {
                acc = acc.add(x.mul(self.tw[idx]));
                idx += step;
                if idx >= 240 {
                    idx -= 240;
                }
            }
            *pb = acc.norm2();
        }
        let med = median(&p);
        if med <= 0.0 {
            self.hits = 0;
            return;
        }
        let mut best = (0.0f32, 0i32);
        // 0: not set, the full 200 Hz.
        let bins = if self.tuning_bins == 0 {
            32
        } else {
            self.tuning_bins
        };
        let r = bins.min(BINS as i32 - 4);
        for c in -r..=r {
            let a = p[(c - 4 + BINS as i32) as usize];
            let b = p[(c + 4 + BINS as i32) as usize];
            let (lo, hi) = if a < b { (a, b) } else { (b, a) };
            if lo < 0.2 * hi {
                continue;
            }
            let s = a + b;
            if s > best.0 {
                best = (s, c);
            }
        }
        // Both lines together at least 2 x 9 times the median bin.
        if best.0 < 18.0 * med {
            self.hits = 0;
            return;
        }
        if self.hits > 0 && (best.1 - self.last_bin).abs() > 1 {
            self.hits = 0;
        }
        self.hits += 1;
        self.last_bin = best.1;
        if self.hits < 2 {
            return;
        }
        self.hits = 0;
        // S/N in 3 kHz: bins are 12.5 Hz wide; the median of exponential
        // noise is ln 2 of its mean.
        let noise = med / core::f32::consts::LN_2;
        let sig = (best.0 - 2.0 * noise).max(noise * 0.01);
        self.snr_db = (10.0 * log10f(sig / noise * 12.5 / 3000.0)).clamp(-30.0, 60.0) as i8;
        self.acquire(&w, k0, best.1 as f32 * 6.25);
    }

    // ---- 2. fine tuning and timing ---------------------------------

    fn acquire(&mut self, w: &[C; WIN], k0: u64, coarse: f32) {
        let fs_d = RATE as f32 / DECIM as f32;
        let mut e = [C::ZERO; WIN];
        for (k, v) in e.iter_mut().enumerate() {
            *v = w[k].mul(C::expj(-2.0 * PI * coarse * k as f32 / fs_d));
        }
        let mut z = C::ZERO;
        for k in 30..WIN {
            z = z.add(e[k].mul(e[k - 30].conj()));
        }
        let fine = C::new(-z.re, -z.im).arg() / (2.0 * PI * 0.02);
        let delta = coarse + fine;
        let (mut pp, mut qq) = (C::ZERO, C::ZERO);
        for (k, v) in e.iter().enumerate() {
            let f = v.mul(C::expj(-2.0 * PI * fine * k as f32 / fs_d));
            let a = 2.0 * PI * k as f32 / 60.0;
            pp = pp.add(f.scale(sinf(a)));
            qq = qq.add(f.scale(cosf(a)));
        }
        let qp = qq.mul(pp.conj());
        let two = atan2f(-2.0 * qp.re, pp.norm2() - qq.norm2());
        let mut t0 = two / (2.0 * 2.0 * PI * 25.0); // seconds, mod 20 ms
        if t0 < 0.0 {
            t0 += 0.02;
        }
        let start = Self::dtime(k0) + (t0 * RATE as f32) as f64;
        let start = libm::round(start).max(0.0) as u64;
        if start + (RING as u64) < self.written + 480 {
            return;
        }
        self.stats.leaders += 1;
        self.delta = delta;
        self.phi = 0.0;
        self.pos = start;
        self.st = St::Leader;
        self.count = 0;
        self.good_run = 0;
        self.lead_mag = 0.0;
        self.lead_z = C::ZERO;
        self.prev = C::ZERO;
        self.leader_start = start;
    }

    /// Correlate `len` samples from `start` against a tone at `freq` Hz
    /// (plus the tuning offset, whose phase runs on in `self.phi`), with an
    /// optional window.
    fn corr(&self, start: u64, len: usize, freq: f32, win: Option<&[f32]>) -> C {
        let f = freq + self.delta;
        // Phase of the tone part at `start` (absolute time, so symbols can
        // be compared across any shift), plus the accumulated offset.
        let cyc = (freq as f64) * (start as f64) / RATE as f64;
        let frac = (cyc - libm::floor(cyc)) as f32;
        let ph0 = 2.0 * PI * frac + self.phi;
        let rot = C::expj(-2.0 * PI * f / RATE as f32);
        let mut p = C::expj(-ph0);
        let mut acc = C::ZERO;
        for i in 0..len {
            let x = self.at(start + i as u64) * win.map_or(1.0, |w| w[i]);
            acc = acc.add(p.scale(x));
            p = p.mul(rot);
        }
        acc
    }

    /// Move the tuning offset's phase on by `len` samples.
    fn advance_phi(&mut self, len: usize) {
        self.phi += 2.0 * PI * self.delta * len as f32 / RATE as f32;
        self.phi %= 2.0 * PI;
    }

    // ---- 3..5. symbol by symbol -------------------------------------

    fn step(&mut self, on_frame: &mut dyn FnMut(&RxFrame)) {
        if self.pos + (RING as u64) < self.written {
            // fell too far behind (never expected): drop the frame
            self.st = St::Search;
            return;
        }
        match self.st {
            St::Search => {}
            St::Leader => self.leader_symbol(),
            St::Header => self.header_symbol(on_frame),
            St::Fsk => self.fsk_symbol(on_frame),
            St::PskRef | St::Psk => self.psk_symbol(on_frame),
        }
    }

    fn leader_symbol(&mut self) {
        let win = self.win240;
        let c = self.corr(self.pos, 240, 1500.0, Some(&win));
        // Early-late timing: |c| goes as |cos(pi tau / 240)| with tau the
        // error, so the two side correlations give tau directly.
        let early = if self.pos >= EL {
            sqrtf(self.corr(self.pos - EL, 240, 1500.0, Some(&win)).norm2())
        } else {
            0.0
        };
        let late = sqrtf(self.corr(self.pos + EL, 240, 1500.0, Some(&win)).norm2());
        let mut shift = 0i64;
        if early + late > 0.0 {
            let r = (late - early) / (late + early);
            let tau = -(240.0 / PI) * libm::atanf(r / libm::tanf(PI * EL as f32 / 240.0));
            shift = libm::roundf(0.6 * tau).clamp(-60.0, 60.0) as i64;
        }
        self.advance_phi(240);
        self.pos += 240;
        if shift != 0 && self.pos as i64 > shift {
            self.pos = (self.pos as i64 - shift) as u64;
            self.phi -= 2.0 * PI * self.delta * shift as f32 / RATE as f32;
        }
        self.count += 1;
        let m = sqrtf(c.norm2());
        // No leader here after all; but one that goes on is heard out, as a
        // scanning gateway's may be (ardopcf's LEADER: up to 2500 ms).
        if self.count > LEADER_SYMS || (self.count > 60 && self.good_run < 10) {
            self.st = St::Search;
            return;
        }
        if self.count == 1 {
            self.prev = c;
            self.lead_mag = m;
            return;
        }
        let pm = sqrtf(self.prev.norm2());
        let d = c.mul(self.prev.conj());
        let s = if m * pm > 0.0 { d.re / (m * pm) } else { 0.0 };
        if s < -0.5 && m > 0.3 * self.lead_mag {
            if self.good_run == 0 {
                self.leader_start = self.pos.saturating_sub(480);
            }
            self.good_run += 1;
            self.lead_z = self.lead_z.add(C::new(-d.re, -d.im));
            self.lead_mag = if self.good_run == 1 {
                m
            } else {
                0.8 * self.lead_mag + 0.2 * m
            };
        } else if self.good_run >= 2 && s > 0.3 && m > 0.4 * self.lead_mag {
            // Sync symbol: same sign as the one before.
            let corr = self.lead_z.arg() / (2.0 * PI * 0.02);
            if corr.abs() < 10.0 {
                self.delta += corr;
            }
            self.leader_ms = (self.pos.saturating_sub(self.leader_start) / 12).min(65_535) as u16;
            self.stats.syncs += 1;
            self.st = St::Header;
            self.count = 0;
            self.qsum = 0.0;
            self.qn = 0;
            return;
        } else {
            self.good_run = 0;
            self.lead_z = C::ZERO;
            self.lead_mag = m.max(self.lead_mag * 0.5);
        }
        self.prev = c;
    }

    fn tone_energies(&mut self, len: usize, tones: &[f32; 4]) -> [f32; 4] {
        let mut e = [0.0f32; 4];
        for (k, ek) in e.iter_mut().enumerate() {
            *ek = self.corr(self.pos, len, tones[k], None).norm2();
        }
        self.advance_phi(len);
        self.pos += len as u64;
        e
    }

    /// ardopcf's 4FSK quality contribution of one symbol (42 = perfect).
    fn fsk_quality(&mut self, e: &[f32; 4], sym: usize) {
        let sum: f32 = e.iter().sum();
        if sum > 0.0 {
            let others = sum - e[sym];
            let rad = (42.0 - 80.0 * others / sum).max(5.0);
            self.qsum += 42.0 - rad;
            self.qn += 1;
        }
    }

    fn fsk_quality_value(&self) -> u8 {
        if self.qn == 0 {
            return 0;
        }
        (100.0 - 2.7 * self.qsum / self.qn as f32).clamp(0.0, 100.0) as u8
    }

    fn header_symbol(&mut self, on_frame: &mut dyn FnMut(&RxFrame)) {
        let e = self.tone_energies(240, &FSK50);
        self.hdr[self.count] = e;
        let best = argmax(&e);
        self.fsk_quality(&e, best);
        self.count += 1;
        if self.count < 10 {
            return;
        }
        let Some((t, sid)) = self.decide_type() else {
            self.stats.header_fails += 1;
            self.st = St::Search;
            return;
        };
        self.stats.headers += 1;
        self.frame_type = t;
        self.session = sid;
        let Some(info) = frames::info(t) else {
            self.st = St::Search;
            return;
        };
        self.per = info.bytes_per_carrier(t);
        self.count = 0;
        self.out.rs_fixed = 0;
        self.out.carriers_ok = 0;
        if self.per == 0 {
            let q = self.fsk_quality_value();
            self.emit(on_frame, true, 0, q);
            return;
        }
        if info.baud == 600 || self.per > MAX_CAR_BYTES {
            // 600 baud FM frames are not demodulated.
            let q = self.fsk_quality_value();
            self.emit(on_frame, false, 0, q);
            return;
        }
        for b in self.bytes.iter_mut() {
            b.fill(0);
        }
        match info.modulation {
            Modulation::Fsk4 => {
                self.st = St::Fsk;
                self.nsym = self.per * 4;
            }
            _ => {
                self.st = St::PskRef;
                self.nsym = self.per * 8 / info.modulation.bits();
                self.perr = 0.0;
                self.mags_in = (0.0, 0);
                self.mags_out = (0.0, 0);
                self.rad_err_in = 0.0;
                self.rad_err_out = 0.0;
                self.mags_buf_max = 0.0;
                self.qsum = 0.0;
                self.qn = 0;
            }
        }
    }

    /// Minimum-distance decision on the ten header symbols (ardopcf's
    /// `ComputeDecodeDistance` / `MinimalDistanceFrameType`, simplified):
    /// the type from the first five symbols and from the last five under
    /// each session ID must agree, one of them clearly.
    fn decide_type(&self) -> Option<(u8, u8)> {
        let dist = |off: usize, byte: u8, parity: u8| -> f32 {
            let mut d = 0.0;
            for j in 0..5 {
                let e = &self.hdr[off + j];
                let sum: f32 = e.iter().sum::<f32>().max(1e-9);
                let want = if j < 4 {
                    (byte >> (6 - 2 * j)) & 3
                } else {
                    parity
                };
                d += 1.0 - e[want as usize] / sum;
            }
            d / 5.0
        };
        let mut best1 = (f32::MAX, 0u8);
        let mut best2 = [(f32::MAX, 0u8); 3];
        for t in frames::all_types() {
            let p = frames::type_parity(t);
            let d1 = dist(0, t, p);
            if d1 < best1.0 {
                best1 = (d1, t);
            }
            for (s, b2) in best2.iter_mut().enumerate().take(1 + self.nextra) {
                let d2 = dist(5, t ^ self.session_id(s), p);
                if d2 < b2.0 {
                    *b2 = (d2, t);
                }
            }
        }
        // Prefer the session with the closest second byte.
        let mut pick: Option<(f32, u8, u8)> = None;
        for (s, b2) in best2.iter().enumerate().take(1 + self.nextra) {
            if b2.1 != best1.1 {
                continue;
            }
            let t = best1.1;
            let limit = if frames::is_data(t)
                || frames::is_con_req(t)
                || t == frames::PING
                || t == frames::ID_FRAME
            {
                0.4
            } else {
                0.3
            };
            if (best1.0 < limit || b2.0 < limit) && pick.is_none_or(|p| b2.0 < p.0) {
                pick = Some((b2.0, t, self.session_id(s)));
            }
        }
        pick.map(|(_, t, s)| (t, s))
    }

    /// Accepted session `s`: 0xFF, then the extra ones.
    fn session_id(&self, s: usize) -> u8 {
        if s == 0 {
            0xFF
        } else {
            self.extra.get(s - 1).copied().unwrap_or(0xFF)
        }
    }

    fn fsk_symbol(&mut self, on_frame: &mut dyn FnMut(&RxFrame)) {
        let Some(info) = frames::info(self.frame_type) else {
            return;
        };
        let (len, tones) = if info.baud == 50 {
            (240, &FSK50)
        } else {
            (120, &FSK100)
        };
        let e = self.tone_energies(len, tones);
        let s = argmax(&e);
        self.fsk_quality(&e, s);
        let byte = self.count / 4;
        if byte < MAX_CAR_BYTES {
            self.bytes[0][byte] |= (s as u8) << (6 - 2 * (self.count % 4));
        }
        self.count += 1;
        if self.count >= self.nsym {
            let q = self.fsk_quality_value();
            self.finish(on_frame, q);
        }
    }

    fn psk_symbol(&mut self, on_frame: &mut dyn FnMut(&RxFrame)) {
        let Some(info) = frames::info(self.frame_type) else {
            return;
        };
        let n = info.carriers as usize;
        let mut c = [C::ZERO; 8];
        let win = self.win120;
        for (i, ci) in c.iter_mut().enumerate().take(n) {
            *ci = self.corr(self.pos, 120, psk_freq(info.carriers, i), Some(&win));
        }
        self.advance_phi(120);
        self.pos += 120;
        if self.st == St::PskRef {
            for (i, ci) in c.iter().enumerate().take(n) {
                self.psk_prev[i] = *ci;
                self.qam_thr[i] = 0.75 * sqrtf(ci.norm2());
            }
            self.st = St::Psk;
            self.count = 0;
            return;
        }
        let bps = info.modulation.bits();
        let (step, nph) = match info.modulation {
            Modulation::Psk4 => (PI / 2.0, 4),
            _ => (PI / 4.0, 8),
        };
        let mut err_sum = 0.0f32;
        for (i, &ci) in c.iter().enumerate().take(n) {
            let d = ci.mul(self.psk_prev[i].conj());
            let ang = d.arg();
            let k = libm::roundf(ang / step) as i32;
            let err = ang - k as f32 * step;
            err_sum += err;
            self.perr += err.abs();
            let ph = k.rem_euclid(nph) as u8;
            let mut v = ph;
            let mag = sqrtf(ci.norm2());
            if info.modulation == Modulation::Qam16 {
                // ardopcf's tracking threshold between the two rings.
                if mag < self.qam_thr[i] {
                    v |= 8;
                    self.qam_thr[i] = 0.9 * self.qam_thr[i] + 0.15 * mag;
                    self.mags_in.0 += mag;
                    self.mags_in.1 += 1;
                } else {
                    self.qam_thr[i] = 0.9 * self.qam_thr[i] + 0.075 * mag;
                    self.mags_out.0 += mag;
                    self.mags_out.1 += 1;
                }
                let full = self.qam_thr[i] / 0.75;
                if v & 8 != 0 {
                    self.rad_err_in += (mag - 0.5 * full).abs() / (0.5 * full).max(1e-6);
                } else {
                    self.rad_err_out += (mag - full).abs() / full.max(1e-6);
                }
            }
            put_bits(&mut self.bytes[i], self.count * bps, bps, v);
            self.psk_prev[i] = ci;
        }
        self.qn += n as u32;
        // Track the tuning from the decision errors (first-order loop).
        let mean_err = err_sum / n as f32;
        self.delta += 0.05 * mean_err / (2.0 * PI * 0.01);
        self.count += 1;
        if self.count >= self.nsym {
            let step_f = 2.0 * PI / nph as f32;
            let mean = if self.qn > 0 {
                self.perr / self.qn as f32
            } else {
                0.0
            };
            let mut q = 100.0 - 200.0 * mean / step_f;
            if info.modulation == Modulation::Qam16 {
                let ri = if self.mags_in.1 > 0 {
                    self.rad_err_in / self.mags_in.1 as f32
                } else {
                    0.0
                };
                let ro = if self.mags_out.1 > 0 {
                    self.rad_err_out / self.mags_out.1 as f32
                } else {
                    0.0
                };
                q *= 1.0 - (ri + ro);
            }
            self.finish(on_frame, q.clamp(0.0, 100.0) as u8);
        }
    }

    /// The data is in: check it and pass the frame on.
    fn finish(&mut self, on_frame: &mut dyn FnMut(&RxFrame), quality: u8) {
        let Some(info) = frames::info(self.frame_type) else {
            self.st = St::Search;
            return;
        };
        let t = self.frame_type;
        let per = self.per;
        if frames::is_data(t) {
            if self.mem_type != t || self.mem_session != self.session {
                self.mem_ok = 0;
                self.mem_type = t;
                self.mem_session = self.session;
            }
            let mut fixed = 0usize;
            let ncar = info.carriers as usize;
            for c in 0..ncar {
                if self.mem_ok & (1 << c) != 0 {
                    continue;
                }
                let blk = &mut self.bytes[c][..per];
                if let Some((n, f)) = encode::check_carrier(t, &info, blk) {
                    self.mem[c][..n].copy_from_slice(&blk[1..1 + n]);
                    self.mem_len[c] = n as u8;
                    self.mem_ok |= 1 << c;
                    fixed += f;
                }
            }
            let mut len = 0;
            for c in 0..ncar {
                if self.mem_ok & (1 << c) != 0 {
                    let n = self.mem_len[c] as usize;
                    self.out.data[len..len + n].copy_from_slice(&self.mem[c][..n]);
                    len += n;
                }
            }
            let mask = ((1u16 << ncar) - 1) as u8;
            let all = self.mem_ok == mask;
            self.out.carriers_ok = self.mem_ok;
            self.out.rs_fixed = fixed as u16;
            if all {
                // Delivered: a later copy is decoded afresh.
                self.mem_ok = 0;
                self.mem_type = 0;
            }
            self.emit(on_frame, all, len, quality);
        } else if per == 16 {
            let mut blk = [0u8; 16];
            blk.copy_from_slice(&self.bytes[0][..16]);
            match encode::check_fields(&mut blk) {
                Some((a, b, f)) => {
                    self.out.data[..6].copy_from_slice(&a);
                    self.out.data[6..12].copy_from_slice(&b);
                    self.out.rs_fixed = f as u16;
                    self.emit(on_frame, true, 12, quality);
                }
                None => self.emit(on_frame, false, 0, quality),
            }
        } else {
            match encode::vote3(&self.bytes[0][..per]) {
                Some(v) => {
                    self.out.data[0] = v;
                    self.emit(on_frame, true, 1, quality);
                }
                None => self.emit(on_frame, false, 0, quality),
            }
        }
    }

    fn emit(&mut self, on_frame: &mut dyn FnMut(&RxFrame), ok: bool, len: usize, quality: u8) {
        self.out.frame_type = self.frame_type;
        self.out.session = self.session;
        self.out.ok = ok;
        self.out.len = len;
        self.out.quality = quality;
        self.out.snr_db = self.snr_db;
        self.out.offset_dhz = (self.delta * 10.0).clamp(-32_000.0, 32_000.0) as i16;
        self.out.leader_ms = self.leader_ms;
        if ok {
            self.stats.frames_ok += 1;
        } else {
            self.stats.frames_bad += 1;
        }
        self.st = St::Search;
        self.hits = 0;
        // Search only audio after this frame.
        self.search_from = self.dwritten;
        on_frame(&self.out);
    }
}

impl Default for Demodulator {
    fn default() -> Self {
        Self::new()
    }
}

fn argmax(e: &[f32; 4]) -> usize {
    let mut b = 0;
    for k in 1..4 {
        if e[k] > e[b] {
            b = k;
        }
    }
    b
}

/// Write `n` bits of `v` at bit `at` of `buf`, most significant first.
fn put_bits(buf: &mut [u8], at: usize, n: usize, v: u8) {
    for i in 0..n {
        let b = at + i;
        if b / 8 >= buf.len() {
            return;
        }
        if (v >> (n - 1 - i)) & 1 != 0 {
            buf[b / 8] |= 0x80 >> (b % 8);
        }
    }
}

fn median(p: &[f32; NB]) -> f32 {
    let mut s = *p;
    // insertion sort, 73 values
    for i in 1..NB {
        let v = s[i];
        let mut j = i;
        while j > 0 && s[j - 1] > v {
            s[j] = s[j - 1];
            j -= 1;
        }
        s[j] = v;
    }
    s[NB / 2]
}
