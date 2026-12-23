//! The receiver: discriminator samples in, events out.
//!
//! Samples are matched-filtered (root raised cosine, alpha 0.2, as TS
//! 102 490 figure 12b; the x/sin x correction there is not applied) and
//! kept in a ring. While hunting, every sample is tested against FS1, FS4,
//! FS2 and FS3 by correlation (Pearson's, so any carrier offset and any
//! discriminator gain read the same); the best point of a peak fixes the
//! symbol timing, and the least-squares fit of the sync gives the symbol
//! levels (offset and Hz a step). Then symbols are read every 10 samples
//! for the frame that sync starts. After a payload frame pair the next FS2
//! or FS3 is looked for at the predicted place (+-3 samples), with a
//! lower threshold, so a call is followed through noise; when neither is
//! there the receiver reports `Lost` and hunts again.

use crate::coding::{cch_decode, end_decode, mi_decode};
use crate::fields::{Cch, End, Header};
use crate::{pattern_symbols, symbol_to_dibit, CHANNEL_CODES, FS1, FS2, FS3, SPS};
use libm::{cosf, sinf, sqrtf};

const TAPS: usize = 81;
const HIST: usize = 128;
const RING: usize = 1024;
const EVQ: usize = 16;

/// Hunting thresholds (Pearson correlation).
const THR_FS1: f32 = 0.85;
const THR_FS2: f32 = 0.92;
const THR_FS3: f32 = 0.92;
/// At a predicted position.
const THR_PRED: f32 = 0.6;
/// Plausible Hz per symbol step (nominal 350).
const GAIN_MIN: f32 = 60.0;
const GAIN_MAX: f32 = 1400.0;

/// Which sync started a header.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum HeaderKind {
    /// FS1: a message frame (Communications_Start, Connection_Request...).
    Message,
    /// FS4: a packet data header (HI; only the common fields are read).
    Packet,
}

/// What the receiver heard.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    Header {
        kind: HeaderKind,
        header: Header,
        /// True when at least one of the two copies passed its CRC.
        crc_ok: bool,
        /// How many of the two copies passed.
        copies_ok: u8,
        /// Channel code number, when the received code is within 4 bits of
        /// one in the table and nearer it than any other.
        cc: Option<u8>,
    },
    /// One 80 ms payload frame.
    Frame {
        /// 0..3; from the CCH when its CRC passed, else from the position.
        frame: u8,
        cch: Cch,
        cch_ok: bool,
        /// Channel code for frames 2 and 4 (None for 1 and 3: they carry
        /// FS2).
        cc: Option<u8>,
        /// The four 72-bit TCH blocks as received (voice: raw AMBE+2
        /// frames with their own FEC), first bit = MSB of byte 0.
        tch: [[u8; 9]; 4],
    },
    /// The called and calling IDs from a superframe whose four CCHs all
    /// passed their CRC (late entry).
    Ids {
        called: u32,
        calling: u32,
    },
    End {
        end: End,
        crc_ok: bool,
    },
    /// The call's next frame was not found.
    Lost,
}

/// Counters.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    pub headers: u32,
    pub frames: u32,
    pub cch_bad: u32,
    pub ends: u32,
    pub lost: u32,
    /// Hamming blocks corrected / beyond correction, all fields.
    pub corrected: u32,
    pub uncorrectable: u32,
    /// Events dropped: the queue was full.
    pub dropped: u32,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Sync {
    Fs1,
    Fs4,
    Fs2,
    Fs3,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Job {
    /// FS1/FS4 seen: MI0 + CC + MI1 (132 symbols).
    Header(HeaderKind),
    /// FS2 seen: CCH + 4 TCH (180), then a CC frame (192).
    Pair,
    /// FS3 seen: END (36).
    End,
}

#[derive(Clone, Copy, Debug)]
struct Candidate {
    sync: Sync,
    score: f32,
    t: u64,
    gain: f32,
    offset: f32,
    age: u32,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum State {
    Hunt,
    /// Reading `need` symbols, the next centred at `next`.
    Read {
        job: Job,
        next: u64,
    },
    /// Waiting to test FS2/FS3 whose last symbol should be centred at `t`.
    Predict {
        t: u64,
        in_call: bool,
    },
    /// Mid-pair: re-time on the channel code whose last symbol should be
    /// centred at `t`.
    AlignCc {
        t: u64,
    },
}

struct Pattern {
    sym: [f32; 24],
    len: usize,
    mean: f32,
    var: f32,
}

impl Pattern {
    const fn empty() -> Self {
        Pattern {
            sym: [0.0; 24],
            len: 1,
            mean: 0.0,
            var: 0.0,
        }
    }

    fn new(v: u64, bits: u32) -> Self {
        let mut s = [0i8; 24];
        pattern_symbols(v, bits, &mut s);
        let len = (bits / 2) as usize;
        let mut sym = [0f32; 24];
        for (d, &x) in sym.iter_mut().zip(s.iter()).take(len) {
            *d = f32::from(x);
        }
        let mean = sym.iter().take(len).sum::<f32>() / len as f32;
        let var = sym
            .iter()
            .take(len)
            .map(|x| (x - mean) * (x - mean))
            .sum::<f32>();
        Pattern {
            sym,
            len,
            mean,
            var,
        }
    }
}

/// dPMR receiver (24 kHz discriminator, 5 units a Hz).
pub struct Receiver {
    taps: [f32; TAPS],
    ready: bool,
    hist: [f32; HIST],
    hpos: usize,
    ring: [f32; RING],
    n: u64,
    invert: bool,
    fs1: Pattern,
    fs2: Pattern,
    fs3: Pattern,
    cand: Option<Candidate>,
    state: State,
    gain: f32,
    offset: f32,
    /// Symbols of the job being read.
    syms: [i8; 384],
    got: usize,
    /// IDs gathered in this superframe: bit i set when frame i's CCH ok.
    ids: [u16; 4],
    ids_have: u8,
    in_call: bool,
    /// The call's channel code once known (header or an earlier CC frame).
    known_cc: Option<u8>,
    ev: [Option<Event>; EVQ],
    ev_head: usize,
    ev_len: usize,
    pub stats: Stats,
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}

fn rrc(t: f32, a: f32) -> f32 {
    let pi = core::f32::consts::PI;
    if t.abs() < 1e-6 {
        return 1.0 - a + 4.0 * a / pi;
    }
    let edge = 1.0 / (4.0 * a);
    if (t.abs() - edge).abs() < 1e-5 {
        let s = sinf(pi / (4.0 * a));
        let c = cosf(pi / (4.0 * a));
        return a / sqrtf(2.0) * ((1.0 + 2.0 / pi) * s + (1.0 - 2.0 / pi) * c);
    }
    let num = sinf(pi * t * (1.0 - a)) + 4.0 * a * t * cosf(pi * t * (1.0 + a));
    let den = pi * t * (1.0 - (4.0 * a * t) * (4.0 * a * t));
    num / den
}

impl Receiver {
    /// A receiver. `const`, so it can be a static built at compile time
    /// (no 6.6 kB value on a task stack); the filter and sync patterns are
    /// filled in on the first `push`.
    pub const fn new() -> Self {
        Receiver {
            taps: [0.0; TAPS],
            ready: false,
            hist: [0.0; HIST],
            hpos: 0,
            ring: [0.0; RING],
            n: 0,
            invert: false,
            fs1: Pattern::empty(),
            fs2: Pattern::empty(),
            fs3: Pattern::empty(),
            cand: None,
            state: State::Hunt,
            gain: 350.0,
            offset: 0.0,
            syms: [0; 384],
            got: 0,
            ids: [0; 4],
            ids_have: 0,
            in_call: false,
            known_cc: None,
            ev: [None; EVQ],
            ev_head: 0,
            ev_len: 0,
            stats: Stats {
                headers: 0,
                frames: 0,
                cch_bad: 0,
                ends: 0,
                lost: 0,
                corrected: 0,
                uncorrectable: 0,
                dropped: 0,
            },
        }
    }

    fn prepare(&mut self) {
        let mid = (TAPS / 2) as f32;
        for (i, t) in self.taps.iter_mut().enumerate() {
            *t = rrc((i as f32 - mid) / SPS as f32, 0.2);
        }
        let sum: f32 = self.taps.iter().sum();
        for t in self.taps.iter_mut() {
            *t /= sum;
        }
        self.fs1 = Pattern::new(FS1, 48);
        self.fs2 = Pattern::new(u64::from(FS2), 24);
        self.fs3 = Pattern::new(u64::from(FS3), 24);
        self.ready = true;
    }

    /// Start again in place: forget the audio, any frame, the events and
    /// the counts (the invert setting is kept).
    pub fn restart(&mut self) {
        self.hist = [0.0; HIST];
        self.hpos = 0;
        self.ring = [0.0; RING];
        self.n = 0;
        self.cand = None;
        self.state = State::Hunt;
        self.got = 0;
        self.ids_have = 0;
        self.in_call = false;
        self.known_cc = None;
        self.ev = [None; EVQ];
        self.ev_head = 0;
        self.ev_len = 0;
        self.stats = Stats::default();
    }

    /// Reverse the discriminator's sense (if the radio's is upside down).
    pub fn set_invert(&mut self, on: bool) {
        self.invert = on;
    }

    /// Forget any frame in progress and hunt again.
    pub fn reset(&mut self) {
        self.state = State::Hunt;
        self.cand = None;
        self.in_call = false;
        self.known_cc = None;
        self.ids_have = 0;
    }

    /// Next event, oldest first.
    pub fn pop(&mut self) -> Option<Event> {
        if self.ev_len == 0 {
            return None;
        }
        let e = self.ev.get_mut(self.ev_head).and_then(|s| s.take());
        self.ev_head = (self.ev_head + 1) % EVQ;
        self.ev_len -= 1;
        e
    }

    fn emit(&mut self, e: Event) {
        if self.ev_len >= EVQ {
            self.stats.dropped = self.stats.dropped.wrapping_add(1);
            return;
        }
        let i = (self.ev_head + self.ev_len) % EVQ;
        if let Some(s) = self.ev.get_mut(i) {
            *s = Some(e);
            self.ev_len += 1;
        }
    }

    fn at(&self, t: u64) -> f32 {
        self.ring
            .get((t % RING as u64) as usize)
            .copied()
            .unwrap_or(0.0)
    }

    /// Correlation of the pattern against symbol-spaced samples whose last
    /// is at `t`: (r, gain, offset).
    fn corr(&self, p: &Pattern, t: u64) -> Option<(f32, f32, f32)> {
        let span = (SPS * (p.len - 1)) as u64;
        if t < span || self.n.saturating_sub(t) + span + 1 >= RING as u64 {
            return None;
        }
        let first = t - span;
        let mut xm = 0.0;
        for k in 0..p.len {
            xm += self.at(first + (SPS * k) as u64);
        }
        xm /= p.len as f32;
        let (mut sxy, mut sxx) = (0.0, 0.0);
        for (k, &pk) in p.sym.iter().enumerate().take(p.len) {
            let dx = self.at(first + (SPS * k) as u64) - xm;
            sxy += dx * (pk - p.mean);
            sxx += dx * dx;
        }
        if sxx <= 1e-9 || p.var <= 0.0 {
            return None;
        }
        let r = sxy / sqrtf(sxx * p.var);
        let g = sxy / p.var;
        Some((r, g, xm - g * p.mean))
    }

    /// Push discriminator samples (24 kHz, 5 units a Hz).
    pub fn push(&mut self, x: &[i16]) {
        if !self.ready {
            self.prepare();
        }
        for &s in x {
            let mut hz = f32::from(s) / crate::UNITS_PER_HZ as f32;
            if self.invert {
                hz = -hz;
            }
            self.step(hz);
        }
    }

    fn step(&mut self, hz: f32) {
        if let Some(h) = self.hist.get_mut(self.hpos) {
            *h = hz;
        }
        let mut y = 0.0;
        for (i, &c) in self.taps.iter().enumerate() {
            let j = (self.hpos + HIST - i) % HIST;
            y += c * self.hist.get(j).copied().unwrap_or(0.0);
        }
        self.hpos = (self.hpos + 1) % HIST;
        if let Some(r) = self.ring.get_mut((self.n % RING as u64) as usize) {
            *r = y;
        }
        let t = self.n;
        self.n += 1;
        match self.state {
            State::Hunt => self.hunt(t),
            State::Read { job, next } => {
                if t >= next {
                    self.read_symbol(job, next);
                }
            }
            State::Predict { t: tp, in_call } => {
                if t >= tp + 3 {
                    self.predict(tp, in_call);
                }
            }
            State::AlignCc { t: tp } => {
                if t >= tp + 3 {
                    self.align_cc(tp);
                }
            }
        }
    }

    fn hunt(&mut self, t: u64) {
        let mut best: Option<Candidate> = None;
        let mut consider = |sync: Sync, r: Option<(f32, f32, f32)>, thr: f32, sign: f32| {
            if let Some((r, g, c)) = r {
                let (r, g) = (r * sign, g * sign);
                if r >= thr
                    && (GAIN_MIN..=GAIN_MAX).contains(&g)
                    && best.is_none_or(|b| r > b.score)
                {
                    best = Some(Candidate {
                        sync,
                        score: r,
                        t,
                        gain: g,
                        offset: c,
                        age: 0,
                    });
                }
            }
        };
        let c1 = self.corr(&self.fs1, t);
        consider(Sync::Fs1, c1, THR_FS1, 1.0);
        consider(Sync::Fs4, c1, THR_FS1, -1.0);
        consider(Sync::Fs2, self.corr(&self.fs2, t), THR_FS2, 1.0);
        consider(Sync::Fs3, self.corr(&self.fs3, t), THR_FS3, 1.0);
        match (self.cand, best) {
            (None, Some(b)) => self.cand = Some(b),
            (Some(c), Some(b)) if b.score > c.score => self.cand = Some(b),
            (Some(mut c), _) => {
                c.age += 1;
                self.cand = Some(c);
                if c.age >= 4 {
                    self.cand = None;
                    self.start(c);
                }
            }
            (None, None) => {}
        }
    }

    fn start(&mut self, c: Candidate) {
        self.gain = c.gain;
        self.offset = c.offset;
        let job = match c.sync {
            Sync::Fs1 => Job::Header(HeaderKind::Message),
            Sync::Fs4 => Job::Header(HeaderKind::Packet),
            Sync::Fs2 => Job::Pair,
            Sync::Fs3 => Job::End,
        };
        // For FS4 (FS1 with every symbol negated) `hunt` already turned the
        // fit's sign round, so the gain is the signal's own.
        self.got = 0;
        self.state = State::Read {
            job,
            next: c.t + SPS as u64,
        };
    }

    fn decide(&self, x: f32) -> i8 {
        let u = (x - self.offset) / self.gain;
        if u >= 2.0 {
            3
        } else if u >= 0.0 {
            1
        } else if u >= -2.0 {
            -1
        } else {
            -3
        }
    }

    fn read_symbol(&mut self, job: Job, next: u64) {
        let s = self.decide(self.at(next));
        if let Some(d) = self.syms.get_mut(self.got) {
            *d = s;
        }
        self.got += 1;
        let need = match job {
            Job::Header(_) => 132,
            Job::Pair => 372,
            Job::End => 36,
        };
        if job == Job::Pair && self.got == 180 {
            // End of the FS2 frame: the CC frame starts with the code.
            self.state = State::AlignCc {
                t: next + (SPS * 12) as u64,
            };
            return;
        }
        if self.got < need {
            self.state = State::Read {
                job,
                next: next + SPS as u64,
            };
            return;
        }
        // The last symbol read is centred at `next`.
        match job {
            Job::Header(kind) => {
                self.finish_header(kind);
                // A superframe or an END may follow at once.
                self.state = State::Predict {
                    t: next + (SPS * 12) as u64,
                    in_call: self.in_call,
                };
            }
            Job::Pair => {
                self.state = if self.finish_pair() {
                    State::Predict {
                        t: next + (SPS * 12) as u64,
                        in_call: true,
                    }
                } else {
                    State::Hunt
                };
            }
            Job::End => {
                self.finish_end();
                self.in_call = false;
                self.known_cc = None;
                self.state = State::Hunt;
            }
        }
    }

    /// Find the channel code (any of the 64) within +-3 samples of `tp`,
    /// re-time and re-level on it, store its 12 symbols and read on.
    fn align_cc(&mut self, tp: u64) {
        let mut best: Option<(f32, u64, f32, f32, u8)> = None;
        for (i, &code) in CHANNEL_CODES.iter().enumerate() {
            if self.known_cc.is_some_and(|k| usize::from(k) != i) {
                continue;
            }
            let p = Pattern::new(u64::from(code), 24);
            for dt in 0..7u64 {
                let t = tp + dt - 3;
                if let Some((r, g, c)) = self.corr(&p, t) {
                    if r >= THR_PRED
                        && (GAIN_MIN..=GAIN_MAX).contains(&g)
                        && best.is_none_or(|b| r > b.0)
                    {
                        best = Some((r, t, g, c, i as u8));
                    }
                }
            }
        }
        let mut t_end = tp;
        if let Some((_, t, g, c, i)) = best {
            t_end = t;
            self.gain = g;
            self.offset = c;
            if self.in_call {
                self.known_cc = Some(i);
            }
        }
        for k in 0..12u64 {
            let s = self.decide(self.at(t_end - (11 - k) * SPS as u64));
            if let Some(d) = self.syms.get_mut(180 + k as usize) {
                *d = s;
            }
        }
        self.got = 192;
        self.state = State::Read {
            job: Job::Pair,
            next: t_end + SPS as u64,
        };
    }

    fn predict(&mut self, tp: u64, in_call: bool) {
        let mut best: Option<(Sync, f32, u64, f32, f32)> = None;
        for dt in 0..7u64 {
            let t = tp + dt - 3;
            for (sync, p) in [(Sync::Fs2, &self.fs2), (Sync::Fs3, &self.fs3)] {
                if let Some((r, g, c)) = self.corr(p, t) {
                    if r >= THR_PRED
                        && (GAIN_MIN..=GAIN_MAX).contains(&g)
                        && best.is_none_or(|b| r > b.1)
                    {
                        best = Some((sync, r, t, g, c));
                    }
                }
            }
        }
        match best {
            Some((sync, score, t, gain, offset)) => {
                self.start(Candidate {
                    sync,
                    score,
                    t,
                    gain,
                    offset,
                    age: 0,
                });
            }
            None => {
                if in_call {
                    self.stats.lost = self.stats.lost.wrapping_add(1);
                    self.emit(Event::Lost);
                }
                self.in_call = false;
                self.known_cc = None;
                self.ids_have = 0;
                self.state = State::Hunt;
            }
        }
    }

    fn bits_of(&self, from: usize, nsym: usize, out: &mut [u8]) {
        for k in 0..nsym {
            let d = symbol_to_dibit(self.syms.get(from + k).copied().unwrap_or(0));
            if let Some(o) = out.get_mut(2 * k) {
                *o = d >> 1;
            }
            if let Some(o) = out.get_mut(2 * k + 1) {
                *o = d & 1;
            }
        }
    }

    fn channel_code(&self, from: usize) -> Option<u8> {
        let mut b = [0u8; 24];
        self.bits_of(from, 12, &mut b);
        let v = crate::coding::get_bits(&b, 0, 24);
        let mut best = (u32::MAX, 0usize, 0u32);
        for (i, &c) in CHANNEL_CODES.iter().enumerate() {
            let d = (c ^ v).count_ones();
            if d < best.0 {
                best = (d, i, 1);
            } else if d == best.0 {
                best.2 += 1;
            }
        }
        (best.0 <= 4 && best.2 == 1).then_some(best.1 as u8)
    }

    fn finish_header(&mut self, kind: HeaderKind) {
        let mut a = [0u8; 120];
        let mut b = [0u8; 120];
        self.bits_of(0, 60, &mut a);
        self.bits_of(72, 60, &mut b);
        let cc = self.channel_code(60);
        let (da, db) = (mi_decode(&a), mi_decode(&b));
        for d in [&da, &db] {
            self.stats.corrected = self.stats.corrected.wrapping_add(d.corrected);
            self.stats.uncorrectable = self.stats.uncorrectable.wrapping_add(d.uncorrectable);
        }
        let copies_ok = u8::from(da.crc_ok) + u8::from(db.crc_ok);
        let use_bits = if da.crc_ok || !db.crc_ok {
            da.bits
        } else {
            db.bits
        };
        let header = Header::from_bits(&use_bits);
        self.stats.headers = self.stats.headers.wrapping_add(1);
        if copies_ok > 0 && kind == HeaderKind::Message && header.mt == 0 {
            self.in_call = true;
            self.known_cc = cc;
        }
        self.ids_have = 0;
        // A header neither copy of which passes is most likely noise.
        if copies_ok > 0 {
            self.emit(Event::Header {
                kind,
                header,
                crc_ok: true,
                copies_ok,
                cc,
            });
        }
    }

    /// One payload frame whose first symbol (FS2 or CC) is `from`.
    fn payload(&mut self, from: usize, odd: bool) {
        let mut c = [0u8; 72];
        self.bits_of(from + 12, 36, &mut c);
        let d = cch_decode(&c);
        self.stats.corrected = self.stats.corrected.wrapping_add(d.corrected);
        self.stats.uncorrectable = self.stats.uncorrectable.wrapping_add(d.uncorrectable);
        let cch = Cch::from_bits(&d.bits);
        let mut tch = [[0u8; 9]; 4];
        for (i, blk) in tch.iter_mut().enumerate() {
            let mut bits = [0u8; 72];
            self.bits_of(from + 48 + 36 * i, 36, &mut bits);
            for (j, byte) in blk.iter_mut().enumerate() {
                *byte = crate::coding::get_bits(&bits, j * 8, 8) as u8;
            }
        }
        let cc = if odd { self.channel_code(from) } else { None };
        // Frame number: the CCH's when it passed and agrees with the
        // position (FS2 frames are 0 or 2, CC frames 1 or 3).
        let frame = if d.crc_ok && (cch.frame & 1 == 1) == odd {
            cch.frame
        } else {
            u8::from(odd)
        };
        self.stats.frames = self.stats.frames.wrapping_add(1);
        if !d.crc_ok {
            self.stats.cch_bad = self.stats.cch_bad.wrapping_add(1);
        }
        if frame == 0 {
            self.ids_have = 0;
        }
        if d.crc_ok {
            if let Some(slot) = self.ids.get_mut(usize::from(frame)) {
                *slot = cch.id12;
                self.ids_have |= 1 << frame;
            }
        }
        self.emit(Event::Frame {
            frame,
            cch,
            cch_ok: d.crc_ok,
            cc,
            tch,
        });
        if frame == 3 && self.ids_have == 0xF {
            let called = (u32::from(self.ids[0]) << 12) | u32::from(self.ids[1]);
            let calling = (u32::from(self.ids[2]) << 12) | u32::from(self.ids[3]);
            self.emit(Event::Ids { called, calling });
            self.ids_have = 0;
        }
    }

    /// Returns false (and reports nothing) when hunting found an FS2 but
    /// neither frame's CCH passed: most likely noise.
    fn finish_pair(&mut self) -> bool {
        // Symbols 0..180: CCH + TCH after FS2 (FS2 itself not stored).
        // Shift so both frames share the layout [sync 12][CCH 36][TCH 144].
        let mut tmp = [0i8; 384];
        if let (Some(dst), Some(src)) = (tmp.get_mut(12..), self.syms.get(..372)) {
            dst.copy_from_slice(src);
        }
        self.syms = tmp;
        if !self.in_call {
            // Entering late: one CCH must pass its CRC with no block beyond
            // correction and a frame number that fits its place.
            let mut ok = false;
            for (from, odd) in [(0usize, false), (192, true)] {
                let mut c = [0u8; 72];
                self.bits_of(from + 12, 36, &mut c);
                let d = cch_decode(&c);
                let fits = (Cch::from_bits(&d.bits).frame & 1 == 1) == odd;
                ok |= d.crc_ok && d.uncorrectable == 0 && fits;
            }
            if !ok {
                return false;
            }
        }
        self.in_call = true;
        self.payload(0, false);
        self.payload(192, true);
        true
    }

    fn finish_end(&mut self) {
        let mut b = [0u8; 72];
        self.bits_of(0, 36, &mut b);
        let d = end_decode(&b);
        self.stats.corrected = self.stats.corrected.wrapping_add(d.corrected);
        self.stats.uncorrectable = self.stats.uncorrectable.wrapping_add(d.uncorrectable);
        self.stats.ends = self.stats.ends.wrapping_add(1);
        self.ids_have = 0;
        // Outside a call, an END that fails its CRC is most likely noise.
        if d.crc_ok || self.in_call {
            self.emit(Event::End {
                end: End::from_bits(&d.bits),
                crc_ok: d.crc_ok,
            });
        }
    }
}
