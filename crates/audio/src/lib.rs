//! Receive audio from Open705's remote-audio feed (8, 9.6, 12, 16, 24 or
//! 48 kHz, one sample at a time) to several consumers that each want their
//! own rate (the decoders take 8, 12 or 24 kHz). No allocation.
#![cfg_attr(not(test), no_std)]

/// Filter length in input samples (half-width `HALF` each side).
const TAPS: usize = 64;
const HALF: usize = TAPS / 2;
/// Most phases a conversion may need (`out / gcd(in, out)`).
pub const MAX_PHASES: usize = 8;

fn gcd(a: u32, b: u32) -> u32 {
    if b == 0 {
        a
    } else {
        gcd(b, a % b)
    }
}

/// Streaming rational resampler: a windowed-sinc low-pass cut at 0.45 of the
/// lower of the two rates, one polyphase table. An output sample stands for
/// the input `HALF` samples earlier than the sample that completed it.
pub struct Resampler {
    l: u32,
    m: u32,
    table: [[f32; TAPS]; MAX_PHASES],
    hist: [f32; TAPS],
    /// Input count times `l`, and the time of the next output, both in
    /// units of 1/l input samples.
    now: u64,
    next: u64,
    ok: bool,
}

impl Resampler {
    pub const fn new() -> Self {
        Resampler {
            l: 0,
            m: 0,
            table: [[0.0; TAPS]; MAX_PHASES],
            hist: [0.0; TAPS],
            now: 0,
            next: 0,
            ok: false,
        }
    }

    /// Set the two rates. `false` (and no output) if the ratio needs more than
    /// `MAX_PHASES` phases or a rate is zero.
    pub fn configure(&mut self, in_hz: u32, out_hz: u32) -> bool {
        self.ok = false;
        self.hist = [0.0; TAPS];
        self.now = 0;
        self.next = 0;
        if in_hz == 0 || out_hz == 0 {
            return false;
        }
        let g = gcd(in_hz, out_hz);
        let (l, m) = (out_hz / g, in_hz / g);
        if l as usize > MAX_PHASES {
            return false;
        }
        self.l = l;
        self.m = m;
        // Cutoff in cycles per input sample.
        let fc = 0.45
            * if out_hz < in_hz {
                out_hz as f32 / in_hz as f32
            } else {
                1.0
            };
        for d in 0..l as usize {
            let mut sum = 0.0f32;
            for j in 0..TAPS {
                let u = HALF as f32 - j as f32 + d as f32 / l as f32;
                let w = if u.abs() < HALF as f32 {
                    0.5 + 0.5 * libm::cosf(core::f32::consts::PI * u / HALF as f32)
                } else {
                    0.0
                };
                let x = 2.0 * core::f32::consts::PI * fc * u;
                let s = if x.abs() < 1e-6 {
                    1.0
                } else {
                    libm::sinf(x) / x
                };
                let v = 2.0 * fc * s * w;
                self.table[d][j] = v;
                sum += v;
            }
            for j in 0..TAPS {
                self.table[d][j] /= sum;
            }
        }
        self.ok = true;
        true
    }

    /// Feed one input sample; `out` gets each output sample it completes.
    pub fn push(&mut self, x: i16, mut out: impl FnMut(i16)) {
        if !self.ok {
            return;
        }
        self.hist.copy_within(0..TAPS - 1, 1);
        self.hist[0] = x as f32;
        let l = self.l as u64;
        while self.next <= self.now {
            let d = (self.now - self.next) as usize;
            let mut y = 0.0f32;
            for (h, c) in self.hist.iter().zip(self.table[d].iter()) {
                y += h * c;
            }
            out(y.clamp(-32768.0, 32767.0) as i16);
            self.next += self.m as u64;
        }
        self.now += l;
    }
}

impl Default for Resampler {
    fn default() -> Self {
        Self::new()
    }
}

/// Samples gathered for a consumer before it is called.
pub const BLOCK: usize = 64;

/// A consumer: gets blocks of audio at its own rate.
pub type Sink = extern "C" fn(*const i16, i32);

struct Slot {
    sink: Option<Sink>,
    rs: Resampler,
    convert: bool,
    buf: [i16; BLOCK],
    n: usize,
    on: bool,
}

/// One feed, `N` consumers.
pub struct Fanout<const N: usize> {
    in_hz: u32,
    slots: [Slot; N],
}

impl<const N: usize> Fanout<N> {
    pub const fn new() -> Self {
        const S: Slot = Slot {
            sink: None,
            rs: Resampler::new(),
            convert: false,
            buf: [0; BLOCK],
            n: 0,
            on: false,
        };
        Fanout {
            in_hz: 0,
            slots: [S; N],
        }
    }

    /// The rate the feed arrives at. Consumers added before are dropped (their
    /// conversion was made for the old rate): add them again.
    pub fn set_input_rate(&mut self, hz: u32) {
        self.in_hz = hz;
        for s in self.slots.iter_mut() {
            s.n = 0;
            // A converted consumer's filter was made for the old rate.
            if s.on {
                s.on = false;
                s.sink = None;
            }
        }
    }

    /// Add a consumer wanting `out_hz`; its index, or `None` if all are
    /// taken or the conversion is not possible.
    pub fn add(&mut self, out_hz: u32, sink: Sink) -> Option<usize> {
        let in_hz = self.in_hz;
        let i = self.slots.iter().position(|s| !s.on)?;
        let s = &mut self.slots[i];
        s.convert = in_hz != out_hz;
        if s.convert && !s.rs.configure(in_hz, out_hz) {
            return None;
        }
        s.sink = Some(sink);
        s.n = 0;
        s.on = true;
        Some(i)
    }

    pub fn remove(&mut self, i: usize) {
        if let Some(s) = self.slots.get_mut(i) {
            s.on = false;
            s.sink = None;
            s.n = 0;
        }
    }

    /// One sample of the feed to every consumer.
    pub fn feed(&mut self, x: i16) {
        for s in self.slots.iter_mut() {
            if !s.on {
                continue;
            }
            let Some(sink) = s.sink else { continue };
            if !s.convert {
                s.buf[s.n] = x;
                s.n += 1;
                if s.n == BLOCK {
                    sink(s.buf.as_ptr(), BLOCK as i32);
                    s.n = 0;
                }
            } else {
                let (buf, n) = (&mut s.buf, &mut s.n);
                s.rs.push(x, |y| {
                    buf[*n] = y;
                    *n += 1;
                    if *n == BLOCK {
                        sink(buf.as_ptr(), BLOCK as i32);
                        *n = 0;
                    }
                });
            }
        }
    }
}

impl<const N: usize> Default for Fanout<N> {
    fn default() -> Self {
        Self::new()
    }
}
