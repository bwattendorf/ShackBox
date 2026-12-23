use crate::fft::{Fft, FftPlanner};
use crate::fx::F64Ext;
use crate::prelude::*;
use core::f64::consts::PI;
use num_complex::{Complex32, Complex64};

#[derive(Clone, Debug)]
/// The last stretch of a stream, indexed by stream position.
///
/// XARA kept it in a `Vec` that grew to `2 * keep` items and was then cut
/// back to the last `keep`; the `Vec` grew by doubling, so up to four
/// times `keep` could be allocated. ShackBox port: the same items are
/// kept (so every read gives what XARA's gave), in a ring of exactly
/// `2 * keep` slots, filled as the stream arrives.
pub struct Track<T> {
    pub base: i64,
    ring: Vec<T>,
    head: usize,
    len: usize,
    keep: usize,
    /// Keep exactly `keep` (see [`Track::exact`]).
    exact: bool,
    outside: T,
}

impl<T: Clone + Default> Track<T> {
    pub fn new(keep: usize) -> Self {
        Self {
            base: 0,
            ring: Vec::new(),
            head: 0,
            len: 0,
            keep,
            exact: false,
            outside: T::default(),
        }
    }

    /// A track that always holds the last `keep` items (once it has had
    /// them), not between `keep` and `2 * keep` as XARA's did. ShackBox
    /// port, for the receivers' sample histories only (half the memory):
    /// a read less than `keep` back finds the same item in either kind of
    /// track. The receivers look back at most a few frame spans; over all
    /// the link tests the furthest read measured was 57 445 of the 72 000
    /// samples kept (HF 24 s, FM 12 s), and the link transcripts are
    /// unchanged. A read further back than `keep` would find nothing here
    /// where XARA's track might still have held it.
    pub fn exact(keep: usize) -> Self {
        Self {
            exact: true,
            ..Self::new(keep)
        }
    }

    fn cap(&self) -> usize {
        if self.exact { self.keep } else { 2 * self.keep }
    }

    pub fn end(&self) -> i64 {
        self.base + self.len as i64
    }

    pub fn restart(&mut self, base: i64) {
        self.base = base;
        self.head = 0;
        self.len = 0;
    }

    fn push(&mut self, v: T) {
        let cap = self.cap();
        if cap == 0 {
            self.base += 1;
            return;
        }
        if self.ring.len() < cap {
            if self.ring.capacity() == 0 {
                self.ring.reserve_exact(cap);
            }
            self.ring.push(v);
        } else {
            let at = (self.head + self.len) % cap;
            if let Some(slot) = self.ring.get_mut(at) {
                *slot = v;
            }
        }
        if self.len < cap {
            self.len += 1;
        } else {
            self.head = (self.head + 1) % cap;
            self.base += 1;
        }
    }

    pub fn append(&mut self, m0: i64, v: impl IntoIterator<Item = T>) {
        if m0 != self.end() {
            self.restart(m0);
        }
        // XARA: extend, then if more than 2 * keep, keep the last keep.
        // The ring drops the oldest items as it fills, so it always holds
        // the last min(total, 2 * keep).
        let mut total = self.len;
        for x in v {
            self.push(x);
            total += 1;
        }
        if !self.exact && total > self.cap() {
            let end = self.end();
            let drop = self.len.saturating_sub(self.keep);
            self.head = (self.head + drop) % self.cap().max(1);
            self.len -= drop;
            self.base = end - self.len as i64;
        }
    }

    /// Changes every item kept, in place.
    pub fn update_each(&mut self, f: impl FnMut(&mut T)) {
        self.ring.iter_mut().for_each(f);
    }

    fn slot(&self, i: i64) -> Option<&T> {
        // i far below base (a stream position from before a restart) is
        // outside what is kept, not an overflow
        let k = i
            .checked_sub(self.base)
            .and_then(|d| usize::try_from(d).ok())
            .filter(|&k| k < self.len)?;
        self.ring.get((self.head + k) % self.cap().max(1))
    }

    /// The item at stream position `i`. ShackBox port: outside what is
    /// kept this is `T::default()` (XARA's index panicked).
    pub fn at(&self, i: i64) -> &T {
        self.slot(i).unwrap_or(&self.outside)
    }

    pub fn get(&self, a: i64, b: i64) -> Vec<T> {
        let mut v = Vec::new();
        self.fill(a, b, &mut v);
        v
    }

    pub fn fill(&self, a: i64, b: i64, out: &mut Vec<T>) {
        self.fill_with(a, b, out, T::clone);
    }

    /// [`Track::fill`], each item converted by `f`.
    pub fn fill_with<U: Default + Clone>(
        &self,
        a: i64,
        b: i64,
        out: &mut Vec<U>,
        f: impl Fn(&T) -> U,
    ) {
        out.clear();
        let b = b.max(a);
        out.reserve_exact((b - a) as usize);
        // Kept items in a..b, then copied a run of the ring at a time.
        let (lo, hi) = (a.max(self.base), b.min(self.end()));
        if lo >= hi {
            out.extend((a..b).map(|_| U::default()));
            return;
        }
        out.extend((a..lo).map(|_| U::default()));
        let cap = self.cap().max(1);
        let mut at = (self.head + (lo - self.base) as usize) % cap;
        let mut left = (hi - lo) as usize;
        while left > 0 {
            let run = left.min(cap - at);
            match self.ring.get(at..at + run) {
                Some(s) => out.extend(s.iter().map(&f)),
                None => out.extend((0..run).map(|_| U::default())),
            }
            left -= run;
            at = 0;
        }
        out.extend((hi..b).map(|_| U::default()));
    }
}

/// A receiver's sample history, read as f64 whatever it is kept in.
pub trait Baseband {
    fn base(&self) -> i64;
    fn end(&self) -> i64;
    /// The samples `a..b` (zero outside what is kept).
    fn fill(&self, a: i64, b: i64, out: &mut Vec<Complex64>);

    fn get(&self, a: i64, b: i64) -> Vec<Complex64> {
        let mut v = Vec::new();
        self.fill(a, b, &mut v);
        v
    }
}

impl Baseband for Track<Complex64> {
    fn base(&self) -> i64 {
        self.base
    }
    fn end(&self) -> i64 {
        Track::end(self)
    }
    fn fill(&self, a: i64, b: i64, out: &mut Vec<Complex64>) {
        Track::fill(self, a, b, out);
    }
}

/// ShackBox port: the HF receiver keeps its history in f32 (half the
/// memory; XARA kept f64). Read back as f64, so all the arithmetic after
/// it is XARA's; tests/rx_decode_vectors.rs checks it decodes what the
/// f64 history decoded.
impl Baseband for Track<Complex32> {
    fn base(&self) -> i64 {
        self.base
    }
    fn end(&self) -> i64 {
        Track::end(self)
    }
    fn fill(&self, a: i64, b: i64, out: &mut Vec<Complex64>) {
        self.fill_with(a, b, out, |z| {
            Complex64::new(f64::from(z.re), f64::from(z.im))
        });
    }
}

pub struct Window {
    fft: Arc<Fft>,
    buf: Vec<Complex64>,
    scratch: Vec<Complex64>,
}

impl Window {
    pub fn new(n: usize) -> Self {
        let fft = FftPlanner::new().plan_fft_forward(n);
        let scratch = vec![Complex64::default(); fft.get_inplace_scratch_len()];
        Self {
            fft,
            buf: Vec::with_capacity(n),
            scratch,
        }
    }

    pub fn at(&mut self, track: &dyn Baseband, a: i64, len: usize) -> &[Complex64] {
        track.fill(a, a + len as i64, &mut self.buf);
        self.buf.resize(self.fft.len(), Complex64::default());
        self.fft
            .process_with_scratch(&mut self.buf, &mut self.scratch);
        &self.buf
    }
}

pub const CHI_MIN: f64 = 20.0;

pub fn quantise(x: f64) -> f64 {
    const ULP_ONE: f64 = 4_503_599_627_370_496.0;
    let y = x.clamp(-1.0, 1.0) * 32767.0;
    ((y.abs() + ULP_ONE) - ULP_ONE).copysign(y) / 32767.0
}

/// `sin(2 pi k n / period)`, computed as XARA computed the entries of its
/// sine tables, so the values are the same to the bit. ShackBox port:
/// XARA kept a 2 049-entry `f64` table for every tone number it had sent
/// (16 kB each, up to 128 of them a period); only the transmitter uses
/// them, so the port works each value out as it is sent.
pub(crate) fn sine_at(k: u32, period: usize, n: usize) -> f64 {
    (2.0 * PI * f64::from(k) * n as f64 / period as f64).fsin()
}

pub fn db_amp(db: f64) -> f64 {
    10f64.fpowf(db / 20.0)
}

pub struct Hold<X: Copy> {
    hold: i64,
    dead: i64,
    best: Option<(i64, f64, X)>,
    block: i64,
}

impl<X: Copy> Hold<X> {
    pub fn new(hold: i64, dead: i64) -> Self {
        Self {
            hold,
            dead,
            best: None,
            block: i64::MIN / 2,
        }
    }

    fn push(&mut self, pos: i64, metric: f64, extra: X) -> Option<(i64, f64, X)> {
        let out = self.flush_before(pos);
        if out.is_none() && pos >= self.block && self.best.is_none_or(|b| metric > b.1) {
            self.best = Some((pos, metric, extra));
        }
        out
    }

    fn flush_before(&mut self, pos: i64) -> Option<(i64, f64, X)> {
        self.best.take_if(|b| pos - b.0 > self.hold)
    }

    pub fn retain(&mut self, f: impl FnOnce(&mut X) -> bool) {
        self.best.take_if(|b| !f(&mut b.2));
    }

    pub fn offer(&mut self, pos: i64, candidate: Option<(f64, X)>) -> Option<(i64, f64, X)> {
        let out = match candidate {
            Some((metric, extra)) => self.push(pos, metric, extra),
            None => self.flush_before(pos),
        };
        if let Some(b) = out {
            self.block = b.0 + self.dead;
        }
        out
    }
}

pub fn median(v: &[f64]) -> f64 {
    let mut a = v.to_vec();
    a.sort_by(f64::total_cmp);
    let n = a.len();
    // ShackBox port: the median of nothing is 0, not a panic.
    if n == 0 {
        return 0.0;
    }
    if n % 2 == 1 {
        a[n / 2]
    } else {
        0.5 * (a[n / 2 - 1] + a[n / 2])
    }
}

pub fn peak_mid(vals: &[f64], i: usize, rel: f64) -> usize {
    let tol = if vals.len() > 2 {
        rel * (vals[i] - median(vals))
    } else {
        0.0
    };
    let (mut j0, mut j1) = (i, i);
    while j0 > 0 && vals[j0 - 1] >= vals[i] - tol {
        j0 -= 1;
    }
    while j1 + 1 < vals.len() && vals[j1 + 1] >= vals[i] - tol {
        j1 += 1;
    }
    (j0 + j1) / 2
}

pub fn unit(z: Complex64) -> Complex64 {
    z / (z.norm() + 1e-30)
}

pub fn argmax(v: &[f64]) -> usize {
    let mut b = 0;
    for (i, &x) in v.iter().enumerate() {
        if x > v[b] {
            b = i;
        }
    }
    b
}

pub fn thin<T: Copy>(v: Vec<T>, max: usize) -> Vec<T> {
    if v.len() <= max {
        return v;
    }
    (0..max).map(|i| v[i * v.len() / max]).collect()
}

fn bessel_i0(x: f64) -> f64 {
    let (mut sum, mut term, mut k) = (1.0, 1.0, 1.0);
    while term > 1e-17 * sum {
        term *= (x / (2.0 * k)).fpowi(2);
        sum += term;
        k += 1.0;
    }
    sum
}

pub fn kaiser_lowpass(n: usize, cutoff: f64, fs: f64, beta: f64) -> Vec<f64> {
    let fc = cutoff / (fs / 2.0);
    let mid = (n - 1) as f64 / 2.0;
    let h: Vec<f64> = (0..n)
        .map(|i| {
            let m = i as f64 - mid;
            let sinc = if m == 0.0 {
                1.0
            } else {
                (PI * fc * m).fsin() / (PI * fc * m)
            };
            let r = 2.0 * i as f64 / (n - 1) as f64 - 1.0;
            fc * sinc * bessel_i0(beta * (1.0 - r * r).max(0.0).fsqrt()) / bessel_i0(beta)
        })
        .collect();
    let s: f64 = h.iter().sum();
    h.iter().map(|v| v / s).collect()
}

/// `f` over every item, in order. XARA shared the items out between
/// threads; the radio has one task, so the port maps them one after
/// another (same results: each item is independent).
pub(crate) fn par_map<T, R>(items: &[T], f: impl Fn(&T) -> R) -> Vec<R> {
    items.iter().map(f).collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    /// XARA's sine tables, built as it built them.
    fn xara_sine_table(k: u32, period: usize) -> Vec<f64> {
        (0..=period)
            .map(|n| (2.0 * PI * f64::from(k) * n as f64 / period as f64).fsin())
            .collect()
    }

    #[test]
    fn sine_at_gives_xara_table_values_to_the_bit() {
        for period in [512, 1024, 2048] {
            for k in 0..128 {
                let t = xara_sine_table(k, period);
                assert!(
                    t.iter()
                        .enumerate()
                        .all(|(n, v)| sine_at(k, period, n).to_bits() == v.to_bits()),
                    "{k}/{period}"
                );
            }
        }
    }

    /// XARA's track, as it was.
    struct VecTrack {
        base: i64,
        buf: Vec<u32>,
        keep: usize,
    }

    impl VecTrack {
        fn append(&mut self, m0: i64, v: &[u32]) {
            if m0 != self.base + self.buf.len() as i64 {
                self.base = m0;
                self.buf.clear();
            }
            self.buf.extend_from_slice(v);
            if self.buf.len() > 2 * self.keep {
                let drop = self.buf.len() - self.keep;
                self.buf.drain(..drop);
                self.base += drop as i64;
            }
        }
    }

    #[test]
    fn ring_track_keeps_what_xara_kept_in_at_most_twice_keep() {
        let mut seed = 12345u32;
        let mut rnd = |n: u32| {
            seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12345);
            (seed >> 8) % n
        };
        for keep in [0usize, 1, 7, 64] {
            let mut t = Track::<u32>::new(keep);
            let mut x = VecTrack {
                base: 0,
                buf: Vec::new(),
                keep,
            };
            let mut next = 0u32;
            for step in 0..400 {
                let n = rnd(3 * keep as u32 + 4) as usize;
                let v: Vec<u32> = (0..n).map(|k| next + k as u32).collect();
                next += n as u32;
                let m0 = if step % 37 == 36 {
                    x.base + x.buf.len() as i64 + 5
                } else {
                    x.base + x.buf.len() as i64
                };
                x.append(m0, &v);
                t.append(m0, v.iter().copied());
                assert_eq!(
                    (t.base, t.end()),
                    (x.base, x.base + x.buf.len() as i64),
                    "keep {keep} step {step}"
                );
                let (a, b) = (x.base - 3, x.base + x.buf.len() as i64 + 3);
                let want: Vec<u32> = (a..b)
                    .map(|i| {
                        usize::try_from(i - x.base)
                            .ok()
                            .and_then(|k| x.buf.get(k))
                            .copied()
                            .unwrap_or_default()
                    })
                    .collect();
                assert_eq!(t.get(a, b), want);
                assert!((a..b).all(|i| *t.at(i) == want[(i - a) as usize]));
                assert!(t.ring.capacity() <= 2 * keep);
            }
        }
    }

    #[test]
    fn exact_track_holds_the_last_keep_items() {
        let mut t = Track::<u32>::exact(5);
        t.append(0, 0..3);
        assert_eq!((t.base, t.end(), t.get(0, 3)), (0, 3, vec![0, 1, 2]));
        t.append(3, 3..12);
        assert_eq!(
            (t.base, t.end(), t.get(7, 12)),
            (7, 12, vec![7, 8, 9, 10, 11])
        );
        assert_eq!(*t.at(6), 0);
        assert!(t.ring.capacity() <= 5);
        t.append(40, [40]);
        assert_eq!((t.base, t.end(), *t.at(40)), (40, 41, 40));
    }

    #[test]
    fn quantise_matches_round_ties_even() {
        let edges = [
            0.0,
            -0.0,
            1e-300,
            -1e-300,
            1.0,
            -1.0,
            3.0,
            -3.0,
            f64::MAX,
            f64::MIN,
        ];
        let grid = (-140_000..=140_000).flat_map(|i| {
            [0.0, 1e-9, 0.25, 0.499_999_999, 0.5, 0.75].map(|f| (f64::from(i) + f) / 65_534.0)
        });
        for x in edges.into_iter().chain(grid).flat_map(|x| [x, -x]) {
            let want = (x.clamp(-1.0, 1.0) * 32767.0).round_ties_even() / 32767.0;
            assert_eq!(quantise(x).to_bits(), want.to_bits(), "{x}");
        }
    }
}
