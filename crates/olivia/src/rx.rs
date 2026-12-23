//! Olivia receiver: 12 kHz audio to text.
//!
//! 1. Mixer at the band centre, a 128-tap low-pass and a reduction to
//!    2 kHz (bands up to 1000 Hz) or 4 kHz (2000 Hz).
//! 2. Every quarter symbol, the last two symbols of baseband under a Hann
//!    window (the transmitter's burst shape, so a matched filter; tones a
//!    spacing apart do not leak into each other) are zero-padded to four
//!    times a symbol and transformed: bins a quarter tone spacing apart.
//! 3. For each frequency offset from -2 to +2 tone spacings in quarter
//!    steps, the tone energies (normalised to their sum) give one soft
//!    value per symbol bit: the energy on tones whose un-Gray-coded value
//!    has the bit clear minus that on tones where it is set.
//! 4. Every quarter symbol, every offset is tried as the end of a block:
//!    the 64 symbols' soft bits are de-interleaved, descrambled and put
//!    through the Hadamard transform. A block's score is the mean of its
//!    characters' confidences (about 0.3 on noise, 1.0 on a clean signal).
//! 5. Search: the best block above [`acquire`] that stays best for half a
//!    block is printed and sets the timing and offset. Track: then one
//!    block later (within +-2 quarter symbols and +-1 quarter spacing,
//!    which follows clock error and drift) the best block above [`track`]
//!    is printed; two misses in a row go back to search.
//!
//! NUL (idle) and CR are not printed; other control characters are
//! dropped too. Noise alone prints nothing in the tests (see
//! docs/cloud/olivia.md for the numbers).

use crate::code::{decode_char, ungray};
use crate::fft::{Fft, C, MAX as FFT_MAX};
use crate::{Mode, BLOCK, MAX_BITS, MAX_TONES};
use core::f32::consts::PI;
use core::mem::MaybeUninit;
use core::ptr::addr_of_mut;

/// The input sample rate.
pub const RATE: u32 = 12_000;
/// Decimation filter length.
const TAPS: usize = 128;
/// Frequency offsets searched on each side, in quarter tone spacings.
pub const OFF_HALF: usize = 8;
/// Offsets searched.
const OFFS: usize = 2 * OFF_HALF + 1;
/// Quarter-symbol rows kept: one block.
const ROWS: usize = 4 * BLOCK;
/// Longest analysis window (two symbols of 256 points).
const WIN: usize = 512;
/// Energy bins kept around the band: 4 per tone plus the search.
const EBINS: usize = 4 * MAX_TONES + 2 * OFF_HALF + 4;
/// Characters waiting to be read.
pub const OUT: usize = 256;
/// Quarter symbols in a block.
const QBLOCK: u64 = ROWS as u64;

/// A character's confidence on noise alone: mean and standard deviation
/// (measured by simulating noise-only tone energies through the soft-bit
/// rule and the block decoder: the same for 2 to 64 tones within 0.002;
/// checked by a test).
pub const NOISE_MEAN: f32 = 0.327;
/// See [`NOISE_MEAN`].
pub const NOISE_SD: f32 = 0.044;

/// Default sync threshold, in tenths of a standard deviation (see
/// [`acquire`]).
pub const DEFAULT_SYNC_TENTHS: u16 = 90;
/// Default squelch, in tenths of a standard deviation (see [`track`]).
pub const DEFAULT_SQUELCH_TENTHS: u16 = 54;
/// The sync threshold the receiver takes: 5.0 to 15.0 deviations.
pub const SYNC_TENTHS: core::ops::RangeInclusive<u16> = 50..=150;
/// The lowest squelch (3.0 deviations); the highest is the sync threshold.
pub const SQUELCH_MIN_TENTHS: u16 = 30;

/// True for a sync threshold and squelch the receiver takes (see
/// [`Receiver::set_thresholds`]).
pub fn thresholds_ok(sync_tenths: u16, squelch_tenths: u16) -> bool {
    SYNC_TENTHS.contains(&sync_tenths)
        && (SQUELCH_MIN_TENTHS..=sync_tenths).contains(&squelch_tenths)
}

/// A block score `tenths` / 10 standard deviations of a block's mean over
/// noise for `bits` bits a symbol.
pub fn threshold(bits: usize, tenths: u16) -> f32 {
    NOISE_MEAN + tenths as f32 / 10.0 * NOISE_SD / libm::sqrtf(bits.max(1) as f32)
}

/// Block score that starts a lock (the sync threshold), by default 9
/// standard deviations of a block's mean over noise (0.72 for 1 bit a
/// symbol, 0.56 for 3, 0.49 for 6). The confidence is a maximum of 64
/// values, so its upper tail is much longer than a normal one: 7 deviations
/// let one block through in 5 minutes of noise in 4/250 (the noise-alone
/// test).
pub fn acquire(bits: usize) -> f32 {
    threshold(bits, DEFAULT_SYNC_TENTHS)
}

/// Block score that keeps printing once locked (the squelch), by default
/// 5.4 standard deviations (0.56 for 1 bit, 0.46 for 3, 0.42 for 6); with
/// 4.2 the block after the end of a transmission sometimes printed as junk.
pub fn track(bits: usize) -> f32 {
    threshold(bits, DEFAULT_SQUELCH_TENTHS)
}

/// Counts since the receiver was set up.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    /// Blocks printed.
    pub blocks: u32,
    /// Characters decoded in those blocks (NUL and controls too).
    pub chars: u32,
    /// Expected blocks that scored too low while locked.
    pub misses: u32,
    /// Characters dropped because the output ring was full.
    pub lost: u32,
}

#[derive(Clone, Copy, Debug)]
struct Cand {
    t: u64,
    o: usize,
    score: f32,
    chars: [u8; MAX_BITS],
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Lock {
    Search,
    Track { expect: u64, o: usize, misses: u8 },
}

/// The receiver (73.8 kB, 52 kB of it the soft bits; build it in place with [`Receiver::new`]
/// and [`Receiver::configure`], or in a static).
pub struct Receiver {
    mode: Mode,
    ready: bool,
    // mixer
    osc: C,
    osc_step: C,
    osc_n: u32,
    // decimation
    taps: [f32; TAPS],
    hist: [C; TAPS],
    hpos: usize,
    decim: u32,
    dcount: u32,
    // baseband
    bb: [C; WIN],
    bpos: usize,
    win: [f32; WIN],
    n: usize,
    hop_count: usize,
    fft: Fft,
    buf: [C; FFT_MAX],
    energy: [f32; EBINS],
    // soft bits, scaled to i16
    soft: [[[i16; MAX_BITS]; OFFS]; ROWS],
    t: u64,
    // decisions
    lock: Lock,
    pend: Option<Cand>,
    trk: Option<Cand>,
    quality: f32,
    offset_q: i32,
    out: [u8; OUT],
    out_head: usize,
    out_len: usize,
    stats: Stats,
    sync_tenths: u16,
    squelch_tenths: u16,
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}

impl Receiver {
    /// An idle receiver (all zero; nothing decodes until `configure`).
    pub const fn new() -> Receiver {
        Receiver {
            mode: Mode::O8_500,
            ready: false,
            osc: C::ZERO,
            osc_step: C::ZERO,
            osc_n: 0,
            taps: [0.0; TAPS],
            hist: [C::ZERO; TAPS],
            hpos: 0,
            decim: 0,
            dcount: 0,
            bb: [C::ZERO; WIN],
            bpos: 0,
            win: [0.0; WIN],
            n: 0,
            hop_count: 0,
            fft: Fft::empty(),
            buf: [C::ZERO; FFT_MAX],
            energy: [0.0; EBINS],
            soft: [[[0; MAX_BITS]; OFFS]; ROWS],
            t: 0,
            lock: Lock::Search,
            pend: None,
            trk: None,
            quality: 0.0,
            offset_q: 0,
            out: [0; OUT],
            out_head: 0,
            out_len: 0,
            stats: Stats {
                blocks: 0,
                chars: 0,
                misses: 0,
                lost: 0,
            },
            sync_tenths: DEFAULT_SYNC_TENTHS,
            squelch_tenths: DEFAULT_SQUELCH_TENTHS,
        }
    }

    /// Make an idle receiver (the same as [`Receiver::new`]) in `slot`, in
    /// place: nothing of its 74 kB is built on the stack, so a task with a
    /// small stack can make one in memory it was lent.
    pub fn init_in(slot: &mut MaybeUninit<Receiver>) -> &mut Receiver {
        let p = slot.as_mut_ptr();
        // SAFETY: p points at the slot's memory, aligned for Receiver; every
        // field is written once through raw pointers (the arrays as zero
        // bytes, which are 0 and 0.0 in each element), so the whole value
        // is initialised before assume_init_mut.
        unsafe {
            addr_of_mut!((*p).mode).write(Mode::O8_500);
            addr_of_mut!((*p).ready).write(false);
            addr_of_mut!((*p).osc).write(C::ZERO);
            addr_of_mut!((*p).osc_step).write(C::ZERO);
            addr_of_mut!((*p).osc_n).write(0);
            addr_of_mut!((*p).taps).write_bytes(0, 1);
            addr_of_mut!((*p).hist).write_bytes(0, 1);
            addr_of_mut!((*p).hpos).write(0);
            addr_of_mut!((*p).decim).write(0);
            addr_of_mut!((*p).dcount).write(0);
            addr_of_mut!((*p).bb).write_bytes(0, 1);
            addr_of_mut!((*p).bpos).write(0);
            addr_of_mut!((*p).win).write_bytes(0, 1);
            addr_of_mut!((*p).n).write(0);
            addr_of_mut!((*p).hop_count).write(0);
            Fft::init_at(addr_of_mut!((*p).fft));
            addr_of_mut!((*p).buf).write_bytes(0, 1);
            addr_of_mut!((*p).energy).write_bytes(0, 1);
            addr_of_mut!((*p).soft).write_bytes(0, 1);
            addr_of_mut!((*p).t).write(0);
            addr_of_mut!((*p).lock).write(Lock::Search);
            addr_of_mut!((*p).pend).write(None);
            addr_of_mut!((*p).trk).write(None);
            addr_of_mut!((*p).quality).write(0.0);
            addr_of_mut!((*p).offset_q).write(0);
            addr_of_mut!((*p).out).write_bytes(0, 1);
            addr_of_mut!((*p).out_head).write(0);
            addr_of_mut!((*p).out_len).write(0);
            addr_of_mut!((*p).stats).write(Stats::default());
            addr_of_mut!((*p).sync_tenths).write(DEFAULT_SYNC_TENTHS);
            addr_of_mut!((*p).squelch_tenths).write(DEFAULT_SQUELCH_TENTHS);
            slot.assume_init_mut()
        }
    }

    /// Set up for `mode` with the band centred on `centre` Hz (12 kHz
    /// audio). Refused (false, receiver idle) when the band and the search
    /// do not fit: the top must stay below 5800 Hz and the mixer's image
    /// must fall in the filter's stop band.
    pub fn configure(&mut self, mode: Mode, centre: u32) -> bool {
        self.ready = false;
        let fs2 = mode.rx_rate();
        let reach = mode.bandwidth() as f32 / 2.0 + 2.0 * mode.baud();
        let cutoff = 0.45 * fs2 as f32;
        // Blackman transition, about 5.5 fs / taps wide in all
        let stop = cutoff + 0.5 * 5.5 * RATE as f32 / TAPS as f32;
        let c = centre as f32;
        if c + reach > 5800.0 || 2.0 * c - reach < stop {
            return false;
        }
        let n = mode.rx_points();
        if !self.fft.set_size(4 * n) {
            return false;
        }
        self.mode = mode;
        self.n = n;
        self.decim = RATE / fs2;
        // low-pass: windowed sinc, unity gain at DC
        let fc = cutoff / RATE as f32;
        let mid = (TAPS - 1) as f32 / 2.0;
        let mut sum = 0.0;
        for (k, h) in self.taps.iter_mut().enumerate() {
            let x = k as f32 - mid;
            let s = if x == 0.0 {
                2.0 * fc
            } else {
                libm::sinf(2.0 * PI * fc * x) / (PI * x)
            };
            let a = 2.0 * PI * k as f32 / (TAPS - 1) as f32;
            let w = 0.42 - 0.5 * libm::cosf(a) + 0.08 * libm::cosf(2.0 * a);
            *h = s * w;
            sum += *h;
        }
        for h in self.taps.iter_mut() {
            *h /= sum;
        }
        for (i, w) in self.win[..2 * n].iter_mut().enumerate() {
            let s = libm::sinf(PI * (i as f32 + 0.5) / (2 * n) as f32);
            *w = s * s;
        }
        let a = -2.0 * PI * c / RATE as f32;
        self.osc = C::new(1.0, 0.0);
        self.osc_step = C::new(libm::cosf(a), libm::sinf(a));
        self.osc_n = 0;
        self.hist = [C::ZERO; TAPS];
        self.hpos = 0;
        self.dcount = 0;
        self.bb = [C::ZERO; WIN];
        self.bpos = 0;
        self.hop_count = 0;
        self.soft = [[[0; MAX_BITS]; OFFS]; ROWS];
        self.t = 0;
        self.lock = Lock::Search;
        self.pend = None;
        self.trk = None;
        self.quality = 0.0;
        self.offset_q = 0;
        self.out_head = 0;
        self.out_len = 0;
        self.stats = Stats::default();
        self.ready = true;
        true
    }

    /// Set the sync threshold (the block score that starts a lock) and the
    /// squelch (the score that keeps printing once locked), each in tenths
    /// of a standard deviation over noise: sync 50..=150 (default 90),
    /// squelch 30 up to the sync threshold (default 54). Lower prints weaker
    /// signals and more junk from noise; higher prints less. Kept through
    /// [`Receiver::configure`]. False, nothing changed, out of range.
    pub fn set_thresholds(&mut self, sync_tenths: u16, squelch_tenths: u16) -> bool {
        if !thresholds_ok(sync_tenths, squelch_tenths) {
            return false;
        }
        self.sync_tenths = sync_tenths;
        self.squelch_tenths = squelch_tenths;
        true
    }

    /// The sync threshold and squelch, tenths of a standard deviation.
    pub fn thresholds(&self) -> (u16, u16) {
        (self.sync_tenths, self.squelch_tenths)
    }

    /// The mode, while set up.
    pub fn mode(&self) -> Option<Mode> {
        self.ready.then_some(self.mode)
    }

    /// Audio in: signed 16-bit mono at 12 kHz.
    pub fn push(&mut self, x: &[i16]) {
        if !self.ready {
            return;
        }
        for &s in x {
            let v = s as f32 / 32768.0;
            self.hist[self.hpos] = self.osc.scale(v);
            self.hpos = (self.hpos + 1) % TAPS;
            self.osc = self.osc * self.osc_step;
            self.osc_n += 1;
            if self.osc_n >= 1024 {
                self.osc_n = 0;
                let m = libm::sqrtf(self.osc.norm2());
                if m > 0.0 {
                    self.osc = self.osc.scale(1.0 / m);
                }
            }
            self.dcount += 1;
            if self.dcount >= self.decim {
                self.dcount = 0;
                self.baseband();
            }
        }
    }

    fn baseband(&mut self) {
        let mut y = C::ZERO;
        // hist[hpos] is the oldest sample
        for (k, &h) in self.taps.iter().enumerate() {
            y = y + self.hist[(self.hpos + k) % TAPS].scale(h);
        }
        let w = 2 * self.n;
        self.bb[self.bpos] = y;
        self.bpos = (self.bpos + 1) % w;
        self.hop_count += 1;
        if self.hop_count >= self.n / 4 {
            self.hop_count = 0;
            self.quarter_step();
        }
    }

    fn quarter_step(&mut self) {
        let n = self.n;
        let w = 2 * n;
        let size = 4 * n;
        for i in 0..w {
            self.buf[i] = self.bb[(self.bpos + i) % w].scale(self.win[i]);
        }
        for v in self.buf[w..size].iter_mut() {
            *v = C::ZERO;
        }
        self.fft.run(&mut self.buf);
        // energy at relative bin j = lo + idx
        let tones = self.mode.tones();
        let lo = -(2 * tones as i32) + 2 - OFF_HALF as i32;
        let nb = 4 * (tones - 1) + 2 * OFF_HALF + 1;
        for (idx, e) in self.energy[..nb].iter_mut().enumerate() {
            let j = (lo + idx as i32).rem_euclid(size as i32) as usize;
            *e = self.buf[j].norm2();
        }
        let bits = self.mode.bits();
        let row = (self.t % ROWS as u64) as usize;
        for o in 0..OFFS {
            let mut tot = 1e-20f32;
            let mut acc = [0.0f32; MAX_BITS];
            for k in 0..tones {
                let e = self.energy[o + 4 * k];
                tot += e;
                let v = ungray(k as u8);
                for (b, a) in acc[..bits].iter_mut().enumerate() {
                    if v >> b & 1 == 1 {
                        *a -= e;
                    } else {
                        *a += e;
                    }
                }
            }
            for (d, a) in self.soft[row][o][..bits].iter_mut().zip(acc.iter()) {
                *d = (a / tot * 32767.0) as i16;
            }
        }
        if self.t >= QBLOCK - 4 {
            self.decide();
        }
        self.t += 1;
    }

    fn try_block(&self, o: usize) -> Cand {
        let bits = self.mode.bits();
        let t = self.t;
        let mut c = Cand {
            t,
            o,
            score: 0.0,
            chars: [0; MAX_BITS],
        };
        let mut sum = 0.0;
        for i in 0..bits {
            let d = decode_char(i, bits, |n, b| {
                let back = 4 * (BLOCK - 1 - n) as u64;
                let r = ((t - back) % ROWS as u64) as usize;
                self.soft[r][o][b] as f32
            });
            c.chars[i] = d.ch;
            sum += d.conf;
        }
        c.score = sum / bits as f32;
        c
    }

    fn decide(&mut self) {
        let t = self.t;
        match self.lock {
            Lock::Search => {
                let mut best: Option<Cand> = None;
                for o in 0..OFFS {
                    let c = self.try_block(o);
                    if best.is_none_or(|b| c.score > b.score) {
                        best = Some(c);
                    }
                }
                if let Some(c) = best {
                    if c.score >= threshold(self.mode.bits(), self.sync_tenths)
                        && self.pend.is_none_or(|p| c.score > p.score)
                    {
                        self.pend = Some(c);
                    }
                }
                if let Some(p) = self.pend {
                    if t >= p.t + QBLOCK / 2 {
                        self.emit(&p);
                        self.pend = None;
                        self.lock = Lock::Track {
                            expect: p.t + QBLOCK,
                            o: p.o,
                            misses: 0,
                        };
                    }
                }
            }
            Lock::Track { expect, o, misses } => {
                if t + 2 < expect {
                    return;
                }
                let lo = o.saturating_sub(1);
                let hi = (o + 1).min(OFFS - 1);
                for oo in lo..=hi {
                    let c = self.try_block(oo);
                    if self.trk.is_none_or(|b| c.score > b.score) {
                        self.trk = Some(c);
                    }
                }
                if t >= expect + 2 {
                    let got = self.trk.take();
                    match got {
                        Some(c) if c.score >= threshold(self.mode.bits(), self.squelch_tenths) => {
                            self.emit(&c);
                            self.lock = Lock::Track {
                                expect: c.t + QBLOCK,
                                o: c.o,
                                misses: 0,
                            };
                        }
                        _ => {
                            self.stats.misses += 1;
                            self.lock = if misses + 1 >= 2 {
                                Lock::Search
                            } else {
                                Lock::Track {
                                    expect: expect + QBLOCK,
                                    o,
                                    misses: misses + 1,
                                }
                            };
                        }
                    }
                }
            }
        }
    }

    fn emit(&mut self, c: &Cand) {
        self.quality = c.score;
        self.offset_q = c.o as i32 - OFF_HALF as i32;
        self.stats.blocks += 1;
        for &ch in &c.chars[..self.mode.bits()] {
            self.stats.chars += 1;
            if !(ch == b'\n' || (32..127).contains(&ch)) {
                continue;
            }
            if self.out_len >= OUT {
                self.stats.lost += 1;
                continue;
            }
            self.out[(self.out_head + self.out_len) % OUT] = ch;
            self.out_len += 1;
        }
    }

    /// Copy decoded text out (printable ASCII and LF); returns the bytes.
    pub fn read(&mut self, out: &mut [u8]) -> usize {
        let mut k = 0;
        while k < out.len() && self.out_len > 0 {
            out[k] = self.out[self.out_head];
            self.out_head = (self.out_head + 1) % OUT;
            self.out_len -= 1;
            k += 1;
        }
        k
    }

    /// True while locked on a signal.
    pub fn locked(&self) -> bool {
        matches!(self.lock, Lock::Track { .. })
    }

    /// Score of the last printed block (0.3 noise-like .. 1.0 clean).
    pub fn quality(&self) -> f32 {
        self.quality
    }

    /// Frequency offset of the last printed block from the centre, Hz.
    pub fn offset_hz(&self) -> f32 {
        self.offset_q as f32 * self.mode.baud() / 4.0
    }

    /// Counts since `configure`.
    pub fn stats(&self) -> Stats {
        self.stats
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The noise statistics the thresholds are built on: noise-only tone
    /// energies (exponentially distributed) through the soft-bit rule and
    /// the block decoder.
    #[test]
    fn noise_confidence_matches_the_constants() {
        let mut s: u64 = 12345;
        let mut u = || {
            s ^= s << 13;
            s ^= s >> 7;
            s ^= s << 17;
            ((s >> 11) as f64 + 0.5) / (1u64 << 53) as f64
        };
        for tones in [2usize, 4, 8, 16, 32, 64] {
            let bits = tones.trailing_zeros() as usize;
            let mut confs = Vec::new();
            for _ in 0..3000 {
                let mut soft = vec![[0f32; MAX_BITS]; BLOCK];
                for row in soft.iter_mut() {
                    let e: Vec<f64> = (0..tones).map(|_| -u().ln()).collect();
                    let tot: f64 = e.iter().sum();
                    for (b, v) in row[..bits].iter_mut().enumerate() {
                        let a: f64 = e
                            .iter()
                            .enumerate()
                            .map(|(k, &x)| if ungray(k as u8) >> b & 1 == 1 { -x } else { x })
                            .sum();
                        *v = (a / tot) as f32;
                    }
                }
                for i in 0..bits {
                    confs.push(decode_char(i, bits, |n, b| soft[n][b]).conf);
                }
            }
            let m = confs.iter().sum::<f32>() / confs.len() as f32;
            let sd =
                (confs.iter().map(|c| (c - m) * (c - m)).sum::<f32>() / confs.len() as f32).sqrt();
            assert!((m - NOISE_MEAN).abs() < 0.005, "{tones}: mean {m}");
            assert!((sd - NOISE_SD).abs() < 0.002, "{tones}: sd {sd}");
        }
        assert!(acquire(3) > track(3) && track(3) > NOISE_MEAN);
    }

    /// A receiver made in place over memory full of junk is the same as
    /// `new()`: the same text, counts, quality and offset from the same
    /// audio, and the same refusal before `configure`.
    #[test]
    fn made_in_place_over_junk_is_the_same_as_new() {
        let mut slot: Box<MaybeUninit<Receiver>> = Box::new(MaybeUninit::uninit());
        // SAFETY: the slot is its own memory; bytes, not a Receiver yet.
        unsafe {
            slot.as_mut_ptr()
                .cast::<u8>()
                .write_bytes(0xA5, core::mem::size_of::<Receiver>())
        };
        let a = Receiver::init_in(&mut slot);
        let mut b = Box::new(Receiver::new());
        assert_eq!(a.mode(), b.mode());
        assert_eq!(a.locked(), b.locked());
        assert_eq!(a.stats(), b.stats());
        assert_eq!(a.thresholds(), b.thresholds());
        assert_eq!(
            a.thresholds(),
            (DEFAULT_SYNC_TENTHS, DEFAULT_SQUELCH_TENTHS)
        );

        let mut t = crate::modulator::Modulator::new(Mode::O16_500, RATE, 1530, 8000).unwrap();
        t.send(b"CQ DE K1ABC K\n");
        t.start();
        t.finish();
        let mut audio = vec![0i16; 12_000];
        let mut buf = [0i16; 600];
        loop {
            let n = t.fill(&mut buf);
            audio.extend_from_slice(&buf[..n]);
            if n < buf.len() {
                break;
            }
        }
        audio.extend(vec![0i16; 12_000 * 5]);
        let mut out = [Vec::new(), Vec::new()];
        for (r, o) in [&mut *a, &mut *b].into_iter().zip(out.iter_mut()) {
            assert!(r.configure(Mode::O16_500, 1500));
            for c in audio.chunks(400) {
                r.push(c);
                let mut x = [0u8; 64];
                let n = r.read(&mut x);
                o.extend_from_slice(&x[..n]);
            }
        }
        assert_eq!(out[0], b"CQ DE K1ABC K\n");
        assert_eq!(out[0], out[1]);
        assert_eq!(a.stats(), b.stats());
        assert_eq!(a.quality().to_bits(), b.quality().to_bits());
        assert_eq!(a.offset_hz().to_bits(), b.offset_hz().to_bits());
    }

    #[test]
    fn refusals() {
        let mut r = Box::new(Receiver::new());
        assert!(!r.configure(Mode::O8_500, 5600));
        assert!(!r.configure(Mode::O32_1000, 300));
        assert!(
            !r.configure(Mode::O32_2000, 1500),
            "image too close for 2000 Hz at 1500"
        );
        assert!(r.configure(Mode::O32_2000, 1800));
        assert!(r.configure(Mode::O8_500, 1500));
        assert_eq!(r.mode(), Some(Mode::O8_500));
        // silence prints nothing
        let z = vec![0i16; 12_000 * 20];
        r.push(&z);
        let mut b = [0u8; 8];
        assert_eq!(r.read(&mut b), 0);
        assert!(!r.locked());
    }
}
