use super::receiver::{Ctx, Decoded, Detection, Hint};
use super::{FS3, snr};
use crate::constellation::constellation;
use crate::decode::FrameDecoder;
use crate::demap::soft_bits;
use crate::dsp::Baseband;
use crate::dsp::{CHI_MIN, Hold, Track, argmax, thin, unit};
use crate::eq::dpsk_nvar;
use crate::hf::level::{Bandwidth, Level, Record, Waveform};
use crate::hf::psk::{pulse_taps, stagger, symbol_map};
use crate::phasor::Phasors;
use crate::prelude::*;
use core::f64::consts::PI;
use num_complex::Complex64;

const SPS: i64 = crate::hf::psk::SPS as i64;
const STEP: i64 = 2;
const MAX_DAT: usize = 1500;

struct Carrier {
    fc: f64,
    stagger: i64,
    phasors: Vec<Complex64>,
    pilots: Vec<usize>,
    data: Vec<usize>,
    data_all: Vec<usize>,
    pilot_ref: Vec<Complex64>,
    data_ref: Vec<Complex64>,
    marker_syms: Vec<usize>,
    /// ShackBox port: XARA kept the filtered carrier for a frame and more
    /// (up to twice that, about 1 MB at 500 Hz); it is read for the
    /// difference one symbol back, so only `SPS + 1` samples are held, and
    /// XARA's track range is counted (`y_base..y_end`). Decoding filters
    /// the frame again from the history (see `symbols`).
    filtered: Track<Complex64>,
    y_base: i64,
    y_end: i64,
    /// The unit differences one symbol apart. ShackBox port: XARA also
    /// kept their `order`th powers in a track as long (about 1 MB at
    /// 500 Hz); the power of the same value is the same bits, so the
    /// search takes it when it reads a difference.
    diff: Track<Complex64>,
}

pub(crate) struct PskEngine {
    pub record: Record,
    l: &'static Level,
    nsym: usize,
    order: i32,
    taps: Vec<f64>,
    delay: i64,
    pub span: i64,
    pub tail: i64,
    max_stagger: i64,
    pilot_count: usize,
    data_count: usize,
    carriers: Vec<Carrier>,
    pub(crate) filter_next: i64,
    search_next: Option<i64>,
    hold: Hold<()>,
}

impl PskEngine {
    pub fn new(bw: Bandwidth, record: Record, other: &[u16], phasors: &Phasors) -> Option<Self> {
        let l = bw.level(record);
        let Waveform::Psk {
            carriers_hz,
            pulse,
            markers,
            ..
        } = l.waveform
        else {
            return None;
        };
        let nc = carriers_hz.len();
        let nsym = l.data_symbols() as usize;
        let order = 1i32 << l.bps;
        let map = symbol_map(l, other);
        let hp = pulse_taps(pulse);
        let hs: f64 = hp.iter().sum();
        let taps: Vec<f64> = hp.iter().map(|v| v / hs).collect();
        let delay = (taps.len() as i64 - 1) / 2;
        let pilot = |c: usize, s: usize| s >= 2 && map[c][s - 2];
        let ndat_all: usize = (0..nc)
            .map(|c| (1..nsym).filter(|&s| !pilot(c, s)).count())
            .sum();
        let keep = (MAX_DAT as f64 / ndat_all.max(1) as f64).min(1.0);
        let max_stagger = (0..nc).map(|c| stagger(c, nc) as i64).max().unwrap_or(0);
        let carriers: Vec<Carrier> = carriers_hz
            .iter()
            .enumerate()
            .map(|(c, &fc)| {
                let p: Vec<Complex64> = (0..nsym).map(|k| phasors.at(c, k)).collect();
                let pilots: Vec<usize> = (1..nsym).filter(|&s| pilot(c, s)).collect();
                let data_all: Vec<usize> = (1..nsym).filter(|&s| !pilot(c, s)).collect();
                let n = ((data_all.len() as f64 * keep) as usize).max(1);
                let data = thin(data_all.clone(), n);
                let q = |s: usize| p[s] * p[s - 1].conj();
                Carrier {
                    fc: f64::from(fc),
                    stagger: stagger(c, nc) as i64,
                    pilot_ref: pilots.iter().map(|&s| q(s)).collect(),
                    data_ref: data.iter().map(|&s| q(s).powi(order)).collect(),
                    marker_syms: other[c * markers as usize..(c + 1) * markers as usize]
                        .iter()
                        .map(|&v| v as usize)
                        .collect(),
                    phasors: p,
                    pilots,
                    data,
                    data_all,
                    filtered: Track::exact(SPS as usize + 1),
                    y_base: 0,
                    y_end: 0,
                    diff: Track::new(nsym * SPS as usize + 4096),
                }
            })
            .collect();
        let span = nsym as i64 * SPS;
        Some(Self {
            record,
            l,
            nsym,
            order,
            delay,
            span,
            tail: max_stagger + delay,
            max_stagger,
            pilot_count: carriers.iter().map(|c| c.pilots.len()).sum(),
            data_count: carriers.iter().map(|c| c.data.len()).sum(),
            taps,
            carriers,
            filter_next: 0,
            search_next: None,
            hold: Hold::new(8, span - 4 * SPS),
        })
    }

    pub fn start_at(&mut self, start: i64) {
        self.filter_next = start + self.delay;
        for c in &mut self.carriers {
            c.filtered.restart(self.filter_next);
            (c.y_base, c.y_end) = (self.filter_next, self.filter_next);
            c.diff.restart(self.filter_next);
        }
    }

    fn filter(&mut self, buf: &dyn Baseband) {
        let m_hi = buf.end() - 1 - self.delay;
        if m_hi < self.filter_next {
            return;
        }
        if self.filter_next < buf.base() + self.delay {
            self.start_at(buf.base());
        }
        let a = self.filter_next - self.delay;
        let seg = buf.get(a, m_hi + self.delay + 1);
        let keep = self.nsym * SPS as usize + 4096;
        for c in &mut self.carriers {
            let v: Vec<Complex64> = super::rot(a, seg.len(), c.fc)
                .zip(&seg)
                .map(|(r, &s)| r * s)
                .collect();
            let n_new = (m_hi - self.filter_next + 1) as usize;
            // XARA's append of the filtered samples, counted.
            if self.filter_next != c.y_end {
                c.y_base = self.filter_next;
            }
            c.y_end = self.filter_next + n_new as i64;
            if (c.y_end - c.y_base) as usize > 2 * keep {
                c.y_base = c.y_end - keep as i64;
            }
            // Each difference as its sample is made (XARA made them all,
            // then differenced them against its track's range after).
            let mut diff = Vec::with_capacity(n_new);
            for i in 0..n_new {
                let n = self.filter_next + i as i64;
                let y: Complex64 = v[i..i + self.taps.len()]
                    .iter()
                    .zip(&self.taps)
                    .map(|(&x, &t)| x * t)
                    .sum();
                c.filtered.append(n, [y]);
                diff.push(if n - SPS >= c.y_base {
                    unit(y * c.filtered.at(n - SPS).conj())
                } else {
                    Complex64::default()
                });
            }
            c.diff.append(self.filter_next, diff);
        }
        self.filter_next = m_hi + 1;
    }

    fn chi(&self, t: i64) -> (f64, Complex64) {
        let mut a = Complex64::default();
        let mut b = Complex64::default();
        for c in &self.carriers {
            let base = t + c.stagger;
            for (&s, &q) in c.pilots.iter().zip(&c.pilot_ref) {
                a += *c.diff.at(base + SPS * s as i64) * q;
            }
            for (&s, &q) in c.data.iter().zip(&c.data_ref) {
                b += c.diff.at(base + SPS * s as i64).powi(self.order) * q;
            }
        }
        let mut chi = a.norm_sqr() / self.pilot_count as f64;
        if self.data_count > 0 {
            chi += b.norm_sqr() / self.data_count as f64;
        }
        (chi, a)
    }

    pub fn step(&mut self, ctx: &Ctx) -> Vec<Detection> {
        self.filter(ctx.buf);
        let Some(y0) = self.carriers.first() else {
            return Vec::new();
        };
        let lo_ok = y0.y_base + SPS;
        let hi = y0.y_end - 1 - self.max_stagger - SPS * (self.nsym as i64 - 1);
        let mut lo = self.search_next.unwrap_or(lo_ok).max(lo_ok);
        lo += (-lo).rem_euclid(STEP);
        let mut out = Vec::new();
        if hi < lo {
            return out;
        }
        let mut t = lo;
        while t <= hi {
            let (chi, _) = self.chi(t);
            if let Some((t, _, ())) = self.hold.offer(t, (chi >= CHI_MIN).then_some((chi, ()))) {
                out.push(Detection {
                    record: self.record,
                    t,
                    hint: Hint::Psk,
                });
            }
            t += STEP;
        }
        self.search_next = Some(t);
        out
    }

    /// The frame's symbols at `t`, filtered from the history. XARA read
    /// them from its filtered track when `df` was 0; the filter here is
    /// that one (same samples, rotation by sample position, taps and
    /// order, and `fc + 0.0` is `fc`), so the symbols are the same to the
    /// bit, and `decode` only asks inside the track's range.
    fn symbols(&self, buf: &dyn Baseband, t: i64, df: f64) -> Vec<Vec<Complex64>> {
        let idx = |c: &Carrier, k: usize| t + c.stagger + SPS * k as i64;
        let a = t - self.delay - 1;
        let b = t + self.max_stagger + SPS * (self.nsym as i64 - 1) + self.delay + 1;
        let seg = buf.get(a, b);
        self.carriers
            .iter()
            .map(|c| {
                let v: Vec<Complex64> = super::rot(a, seg.len(), c.fc + df)
                    .zip(&seg)
                    .map(|(r, &s)| r * s)
                    .collect();
                (0..self.nsym)
                    .map(|k| {
                        let i = (idx(c, k) - self.delay - a) as usize;
                        let y: Complex64 = v[i..i + self.taps.len()]
                            .iter()
                            .zip(&self.taps)
                            .map(|(&x, &t)| x * t)
                            .sum();
                        y * c.phasors[k]
                    })
                    .collect()
            })
            .collect()
    }

    fn coherence(&self, z: &[Vec<Complex64>]) -> Complex64 {
        let mut acc = Complex64::default();
        for (c, zc) in self.carriers.iter().zip(z) {
            for &s in &c.pilots {
                acc += unit(zc[s] * zc[s - 1].conj());
            }
        }
        acc
    }

    pub fn raw_snr(&self, z: &[Vec<Complex64>]) -> f64 {
        let prods: Vec<Complex64> = self
            .carriers
            .iter()
            .zip(z)
            .flat_map(|(c, zc)| c.marker_syms.iter().map(move |&p| zc[p - 1].conj() * zc[p]))
            .collect();
        snr::phase_error_snr(&prods, self.l, snr::PSK_K_DB)
    }

    pub fn decode(
        &self,
        buf: &dyn Baseband,
        dec: &FrameDecoder,
        t0: i64,
        index: usize,
    ) -> Option<Decoded> {
        let refine = 3;
        let y0 = self.carriers.first()?;
        if t0 + self.max_stagger + SPS * (self.nsym as i64 - 1) + refine > y0.y_end - 1
            || t0 - refine - SPS < y0.y_base
        {
            return None;
        }
        let cands: Vec<(f64, Complex64)> =
            (t0 - refine..=t0 + refine).map(|t| self.chi(t)).collect();
        let i = argmax(&cands.iter().map(|c| c.0).collect::<Vec<_>>());
        let t = t0 - refine + i as i64;
        let df = cands[i].1.arg() * FS3 / (2.0 * PI * SPS as f64);
        let df = if df.abs() > 1.0 { df } else { 0.0 };
        let z = self.symbols(buf, t, df);
        let acc = self.coherence(&z);
        let r = unit(acc.conj());
        let df_tot = df - r.arg() * FS3 / (2.0 * PI * SPS as f64);
        let mut ds: Vec<Vec<Complex64>> = z
            .iter()
            .map(|zc| zc.windows(2).map(|w| w[1] * w[0].conj() * r).collect())
            .collect();
        let marks = self
            .carriers
            .iter()
            .enumerate()
            .flat_map(|(i, c)| c.pilots.iter().map(move |&s| (i, s - 1)));
        let nvar = dpsk_nvar(&mut ds, 0.0, marks);
        let cst = constellation(self.l.bps);
        let mut llr = Vec::with_capacity(self.l.n() as usize);
        for (c, d) in self.carriers.iter().zip(&ds) {
            let obs: Vec<Complex64> = c.data_all.iter().map(|&s| d[s - 1]).collect();
            soft_bits(&obs, cst, nvar, &mut llr);
        }
        let out = dec.decode(self.record, &llr);
        let raw = self.raw_snr(&z);
        Some(Decoded {
            record: self.record,
            index,
            t,
            t_end: t + self.max_stagger + self.span,
            ok: out.ok,
            bytes: out.bytes,
            raw_snr_db: raw,
            snr_db: snr::normalise(raw, self.l),
            snr_avg_db: None,
            afc_res: df_tot,
            iterations: out.iterations,
            metric: cands[i].0,
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use num_complex::Complex32;

    /// XARA's filter: each carrier's filtered samples, differences and
    /// their powers, all held in tracks of a frame and more.
    struct Xara {
        next: i64,
        y: Vec<Track<Complex64>>,
        d: Vec<Track<Complex64>>,
        dp: Vec<Track<Complex64>>,
    }

    impl Xara {
        fn new(e: &PskEngine) -> Self {
            let keep = e.nsym * SPS as usize + 4096;
            let t = || {
                e.carriers
                    .iter()
                    .map(|_| Track::new(keep))
                    .collect::<Vec<_>>()
            };
            Self {
                next: 0,
                y: t(),
                d: t(),
                dp: t(),
            }
        }

        fn filter(&mut self, e: &PskEngine, buf: &dyn Baseband) {
            let m_hi = buf.end() - 1 - e.delay;
            if m_hi < self.next {
                return;
            }
            if self.next < buf.base() + e.delay {
                self.next = buf.base() + e.delay;
                for t in self.y.iter_mut().chain(&mut self.d).chain(&mut self.dp) {
                    t.restart(self.next);
                }
            }
            let a = self.next - e.delay;
            let seg = buf.get(a, m_hi + e.delay + 1);
            for (i, c) in e.carriers.iter().enumerate() {
                let v: Vec<Complex64> = super::super::rot(a, seg.len(), c.fc)
                    .zip(&seg)
                    .map(|(r, &s)| r * s)
                    .collect();
                let y: Vec<Complex64> = (0..=(m_hi - self.next) as usize)
                    .map(|i| {
                        v[i..i + e.taps.len()]
                            .iter()
                            .zip(&e.taps)
                            .map(|(&x, &t)| x * t)
                            .sum()
                    })
                    .collect();
                let f = &mut self.y[i];
                f.append(self.next, y);
                let diff: Vec<Complex64> = (self.next..=m_hi)
                    .map(|n| {
                        if n - SPS >= f.base {
                            unit(*f.at(n) * f.at(n - SPS).conj())
                        } else {
                            Complex64::default()
                        }
                    })
                    .collect();
                self.dp[i].append(self.next, diff.iter().map(|p| p.powi(e.order)));
                self.d[i].append(self.next, diff);
            }
            self.next = m_hi + 1;
        }
    }

    impl Xara {
        /// XARA's search metric, from its held differences and powers.
        fn chi(&self, e: &PskEngine, t: i64) -> (f64, Complex64) {
            let mut a = Complex64::default();
            let mut b = Complex64::default();
            for (i, c) in e.carriers.iter().enumerate() {
                let base = t + c.stagger;
                for (&s, &q) in c.pilots.iter().zip(&c.pilot_ref) {
                    a += *self.d[i].at(base + SPS * s as i64) * q;
                }
                for (&s, &q) in c.data.iter().zip(&c.data_ref) {
                    b += *self.dp[i].at(base + SPS * s as i64) * q;
                }
            }
            let mut chi = a.norm_sqr() / e.pilot_count as f64;
            if e.data_count > 0 {
                chi += b.norm_sqr() / e.data_count as f64;
            }
            (chi, a)
        }
    }

    fn same(a: &Track<Complex64>, b: &Track<Complex64>) -> bool {
        a.base == b.base
            && a.end() == b.end()
            && (a.base..a.end()).all(|n| {
                a.at(n).re.to_bits() == b.at(n).re.to_bits()
                    && a.at(n).im.to_bits() == b.at(n).im.to_bits()
            })
    }

    #[test]
    fn filtered_samples_made_again_give_xaras_differences_and_symbols_to_the_bit() {
        let mut seed = 7u32;
        let mut rnd = move || {
            seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12_345);
            (seed >> 8) as f32 / (1u32 << 24) as f32 - 0.5
        };
        let mut checked = 0;
        for bw in Bandwidth::ALL {
            for rec in bw.levels() {
                let Some(mut e) = PskEngine::new(
                    bw,
                    rec,
                    &crate::hf::tables(bw)[rec.index()].other,
                    crate::hf::psk_phasors(),
                ) else {
                    continue;
                };
                let mut x = Xara::new(&e);
                let mut buf: Track<Complex32> = Track::exact(72000);
                let chunks = [
                    1usize, 7, 300, 4000, 20_000, 2, 60_000, 333, 9000, 1, 45_000, 30_000, 5,
                ];
                for (k, &n) in chunks.iter().cycle().take(40).enumerate() {
                    // A gap now and then: the history starts again.
                    let at = if k == 17 { buf.end() + 5000 } else { buf.end() };
                    buf.append(at, (0..n).map(|_| Complex32::new(rnd(), rnd())));
                    e.filter(&buf);
                    x.filter(&e, &buf);
                    for (i, c) in e.carriers.iter().enumerate() {
                        assert!(same(&c.diff, &x.d[i]), "{bw:?} {rec} chunk {k}");
                        let pow_same = (c.diff.base..c.diff.end()).all(|n| {
                            let (u, v) = (c.diff.at(n).powi(e.order), *x.dp[i].at(n));
                            u.re.to_bits() == v.re.to_bits() && u.im.to_bits() == v.im.to_bits()
                        });
                        assert!(
                            pow_same && x.dp[i].base == c.diff.base,
                            "{bw:?} {rec} chunk {k}"
                        );
                        assert_eq!(
                            (c.y_base, c.y_end),
                            (x.y[i].base, x.y[i].end()),
                            "{bw:?} {rec} chunk {k}"
                        );
                    }
                    let lo = x.y[0].base + SPS + 3;
                    let hi_chi = x.y[0].end() - 1 - e.max_stagger - SPS * (e.nsym as i64 - 1);
                    for t in (lo - 3..=hi_chi + 3).step_by(97) {
                        let ((u, a), (v, b)) = (e.chi(t), x.chi(&e, t));
                        assert!(
                            u.to_bits() == v.to_bits()
                                && a.re.to_bits() == b.re.to_bits()
                                && a.im.to_bits() == b.im.to_bits()
                        );
                    }
                    let hi = x.y[0].end() - 1 - e.max_stagger - SPS * (e.nsym as i64 - 1) - 3;
                    for t in [lo, (lo + hi) / 2, hi].into_iter().filter(|_| lo <= hi) {
                        let z = e.symbols(&buf, t, 0.0);
                        for (i, (c, zc)) in e.carriers.iter().zip(&z).enumerate() {
                            for (k, v) in zc.iter().enumerate() {
                                let w = *x.y[i].at(t + c.stagger + SPS * k as i64) * c.phasors[k];
                                assert!(
                                    v.re.to_bits() == w.re.to_bits()
                                        && v.im.to_bits() == w.im.to_bits()
                                );
                            }
                        }
                        checked += 1;
                    }
                }
            }
        }
        assert!(checked > 50, "{checked}");
    }
}
