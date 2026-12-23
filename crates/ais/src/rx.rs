//! AIS discriminator samples to messages.
//!
//! AIS bursts are short (a 24-bit training sequence, then 200 to 500 bits)
//! and every transmitter's bit clock is held to a few tens of ppm, so the
//! bit timing hardly moves within a burst. Instead of a timing loop that
//! has to settle inside the training sequence, the receiver decodes at
//! [`PHASES`] fixed timings at once and keeps whatever passes the CRC:
//!
//! 1. A windowed-sinc low-pass (edge at 0.9 x the bit rate) and a slow DC
//!    average (64 bits).
//! 2. Cubic (four-point Lagrange) interpolation to exactly `PHASES` points
//!    a bit, from any input rate of 24 kHz or more.
//! 3. For each phase: a decision threshold half-way between the averages
//!    of the points above and below it (it catches a transmitter's
//!    frequency error within the training sequence, and a run of equal
//!    levels, up to six bits after stuffing, does not drag it); NRZI
//!    decoding; `aprs::hdlc` (flags, unstuffing, CRC-16 as HDLC).
//! 4. M.1371 (Annex 2, A2-3.3.7) groups the message table's bits, most
//!    significant first, into bytes and outputs each byte least
//!    significant bit first, the order in which `aprs::hdlc` assembles
//!    bytes: its bytes are the message bytes as they are, for
//!    [`Message::decode`]. A burst found by two phases is kept once.
//!
//! The shared `g3ruh::slicer` (Gardner timing loop) was tried first: on
//! clean synthetic bursts it lost up to one burst in four at some rates
//! while its loop settled; see docs/cloud/ais.md.

use crate::msg::{Message, MSG_MAX};
use core::f32::consts::PI;

/// Timings decoded side by side, per bit.
pub const PHASES: usize = 4;
/// Messages that can wait to be read.
pub const QUEUE: usize = 8;
/// Low-pass taps at most.
const NT: usize = 41;
/// Samples kept for the interpolator.
const RING: usize = 8;

/// Counts for a status display.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    /// Bursts with a good CRC (each counted once).
    pub frames: u32,
    /// Good bursts too short for their message type.
    pub short: u32,
    /// Messages dropped because the queue was full.
    pub dropped: u32,
}

/// A received message with its bytes (most significant bit first).
#[derive(Clone, Copy, Debug)]
pub struct Received {
    pub msg: Message,
    pub len: usize,
    pub bytes: [u8; MSG_MAX],
}

impl Received {
    pub fn bytes(&self) -> &[u8] {
        self.bytes.get(..self.len).unwrap_or(&[])
    }
}

struct Phase {
    hi: f32,
    lo: f32,
    last_level: u8,
    hdlc: aprs::hdlc::Receiver,
}

impl Phase {
    const fn new() -> Self {
        Phase {
            hi: 0.0,
            lo: 0.0,
            last_level: 0,
            hdlc: aprs::hdlc::Receiver::new(),
        }
    }

    /// One point in; the frame length when a good frame ends.
    fn push(&mut self, y: f32) -> Option<usize> {
        let thr = (self.hi + self.lo) / 2.0;
        let level = (y > thr) as u8;
        if level == 1 {
            self.hi += (y - self.hi) * 0.25;
        } else {
            self.lo += (y - self.lo) * 0.25;
        }
        // NRZI: no change is a 1.
        let bit = (level == self.last_level) as u8;
        self.last_level = level;
        self.hdlc.push(bit)
    }
}

/// The receiver. About 3 kB.
pub struct Receiver {
    taps: [f32; NT],
    nt: usize,
    hist: [f32; NT],
    hpos: usize,
    dc: f32,
    dc_a: f32,
    ring: [f32; RING],
    w: usize,
    /// Input samples per output point.
    step: f32,
    /// Position of the next point relative to the newest sample.
    next: f32,
    /// Which phase the next point belongs to.
    k: usize,
    phases: [Phase; PHASES],
    /// Points since the last kept burst, and its first bytes, to keep a
    /// burst found by several phases once.
    since: u32,
    last: [u8; 8],
    q: [Option<Received>; QUEUE],
    q_head: usize,
    q_n: usize,
    counts: Counts,
}

fn sinc(x: f32) -> f32 {
    if x.abs() < 1e-6 {
        1.0
    } else {
        libm::sinf(PI * x) / (PI * x)
    }
}

impl Receiver {
    /// A receiver for discriminator samples at `rate` Hz (24000 to
    /// 192000). `None` if refused.
    pub fn new(rate: u32) -> Option<Self> {
        if !(24_000..=192_000).contains(&rate) {
            return None;
        }
        let sps = rate as f32 / crate::BAUD as f32;
        let mut r = Receiver {
            taps: [0.0; NT],
            nt: 1,
            hist: [0.0; NT],
            hpos: 0,
            dc: 0.0,
            dc_a: 1.0 / (64.0 * sps),
            ring: [0.0; RING],
            w: 0,
            step: sps / PHASES as f32,
            next: -1.5,
            k: 0,
            phases: [Phase::new(), Phase::new(), Phase::new(), Phase::new()],
            since: u32::MAX,
            last: [0; 8],
            q: [None; QUEUE],
            q_head: 0,
            q_n: 0,
            counts: Counts::default(),
        };
        let nt = (((6.0 * sps) as usize) | 1).clamp(9, NT);
        let fc = 0.9 * crate::BAUD as f32 / rate as f32;
        let mid = (nt - 1) as f32 / 2.0;
        let mut sum = 0.0;
        for (k, t) in r.taps.iter_mut().take(nt).enumerate() {
            let x = k as f32 - mid;
            let w = 0.54 - 0.46 * libm::cosf(2.0 * PI * k as f32 / (nt - 1) as f32);
            *t = 2.0 * fc * sinc(2.0 * fc * x) * w;
            sum += *t;
        }
        if sum > 0.0 {
            for t in r.taps.iter_mut().take(nt) {
                *t /= sum;
            }
        }
        r.nt = nt;
        Some(r)
    }

    /// Start again (queue, counts and state cleared).
    pub fn reset(&mut self) {
        self.hist = [0.0; NT];
        self.ring = [0.0; RING];
        self.dc = 0.0;
        self.next = -1.5;
        self.k = 0;
        self.phases = [Phase::new(), Phase::new(), Phase::new(), Phase::new()];
        self.since = u32::MAX;
        self.q = [None; QUEUE];
        self.q_n = 0;
        self.counts = Counts::default();
    }

    pub fn counts(&self) -> Counts {
        self.counts
    }

    /// The DC level being removed (input units): a frequency error.
    pub fn dc(&self) -> f32 {
        self.dc
    }

    /// Messages waiting.
    pub fn waiting(&self) -> usize {
        self.q_n
    }

    /// The oldest waiting message, taken off the queue.
    pub fn read(&mut self) -> Option<Received> {
        if self.q_n == 0 {
            return None;
        }
        let r = self.q.get_mut(self.q_head)?.take();
        self.q_head = (self.q_head + 1) % QUEUE;
        self.q_n -= 1;
        r
    }

    fn at(&self, pos: i32) -> f32 {
        let k = (self.w as i32 - 1 + pos).rem_euclid(RING as i32) as usize;
        self.ring.get(k).copied().unwrap_or(0.0)
    }

    fn interp(&self, p: f32) -> f32 {
        let i0 = libm::floorf(p);
        let mu = p - i0;
        let i0 = i0 as i32;
        let (ym1, y0, y1, y2) = (
            self.at(i0 - 1),
            self.at(i0),
            self.at(i0 + 1),
            self.at(i0 + 2),
        );
        let a = -mu * (mu - 1.0) * (mu - 2.0) / 6.0;
        let b = (mu + 1.0) * (mu - 1.0) * (mu - 2.0) / 2.0;
        let c = -(mu + 1.0) * mu * (mu - 2.0) / 2.0;
        let d = (mu + 1.0) * mu * (mu - 1.0) / 6.0;
        a * ym1 + b * y0 + c * y1 + d * y2
    }

    /// Discriminator samples in (signed 16-bit, any scale, either
    /// polarity: NRZI looks only at changes).
    pub fn push(&mut self, x: &[i16]) {
        for &s in x {
            self.sample(s as f32);
        }
    }

    fn sample(&mut self, x: f32) {
        if let Some(h) = self.hist.get_mut(self.hpos) {
            *h = x;
        }
        self.hpos = (self.hpos + 1) % self.nt;
        let (new, old) = self.hist.split_at(self.hpos);
        let mut y = 0.0;
        for (t, v) in self.taps.iter().zip(
            old.iter()
                .take(self.nt.saturating_sub(self.hpos))
                .chain(new.iter()),
        ) {
            y += t * v;
        }
        self.dc += (y - self.dc) * self.dc_a;
        if let Some(r) = self.ring.get_mut(self.w) {
            *r = y - self.dc;
        }
        self.w = (self.w + 1) % RING;
        self.next -= 1.0;
        while self.next < -1.0 {
            let v = self.interp(self.next);
            self.next += self.step;
            let k = self.k;
            self.k = (self.k + 1) % PHASES;
            if k == 0 {
                self.since = self.since.saturating_add(1);
            }
            let found = self.phases.get_mut(k).and_then(|p| p.push(v));
            if let Some(n) = found {
                self.frame(k, n);
            }
        }
    }

    fn frame(&mut self, k: usize, n: usize) {
        let Some(src) = self.phases.get(k).and_then(|p| p.hdlc.frame().get(..n)) else {
            return;
        };
        let mut r = Received {
            msg: Message::default(),
            len: 0,
            bytes: [0; MSG_MAX],
        };
        let len = n.min(MSG_MAX);
        for (d, s) in r.bytes.iter_mut().zip(src.iter()).take(len) {
            *d = *s;
        }
        r.len = len;
        // The same burst from a neighbouring phase ends within a bit or two.
        let mut head = [0u8; 8];
        for (d, s) in head.iter_mut().zip(r.bytes().iter()) {
            *d = *s;
        }
        if self.since <= 2 && head == self.last {
            return;
        }
        self.since = 0;
        self.last = head;
        self.counts.frames = self.counts.frames.wrapping_add(1);
        let Some(m) = Message::decode(r.bytes()) else {
            self.counts.short = self.counts.short.wrapping_add(1);
            return;
        };
        r.msg = m;
        if self.q_n >= QUEUE {
            self.counts.dropped = self.counts.dropped.wrapping_add(1);
            return;
        }
        let at = (self.q_head + self.q_n) % QUEUE;
        if let Some(slot) = self.q.get_mut(at) {
            *slot = Some(r);
            self.q_n += 1;
        }
    }
}
