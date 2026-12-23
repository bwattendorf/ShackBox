use crate::constellation::{constellation, take_bits};
use crate::dat::marker_map;
use crate::fx::F64Ext;
use crate::hf::level::{Level, Pulse, Waveform};
use crate::phasor::Phasors;
use crate::prelude::*;
use crate::stream::{Each, Pieces, Whole, collect};
use alloc::boxed::Box;
use core::f32::consts::TAU;
use core::f64::consts::PI;
use num_complex::Complex64;

pub const SPS: usize = 32;
pub const SCALE: f64 = 178.0;

fn f32r(x: f64) -> f64 {
    x as f32 as f64
}

pub fn pulse_taps(p: Pulse) -> Vec<f64> {
    match p {
        Pulse::Rc => {
            let t = (SPS / 2) as f64;
            (-16..=16)
                .map(|n: i32| {
                    let n = f64::from(n);
                    f32r(if n == 0.0 {
                        1.0
                    } else if n.abs() == t / 2.0 {
                        0.5 * (PI / 2.0).fsin()
                    } else {
                        let x = n / t;
                        (PI * x).fsin() * (PI * x).fcos() / (x * PI * (1.0 - 4.0 * x * x))
                    })
                })
                .collect()
        }
        Pulse::Rrc { span } => {
            let t = SPS as f64;
            let half = (t * f64::from(span)).fround() as i32;
            (-half..=half)
                .map(|n| {
                    let n = f64::from(n);
                    f32r(if n == 0.0 {
                        4.0 / PI
                    } else if n.abs() == t / 4.0 {
                        1.0 / 2f64.fsqrt()
                            * ((1.0 + 2.0 / PI) * (PI / 4.0).fsin()
                                + (1.0 - 2.0 / PI) * (PI / 4.0).fcos())
                    } else {
                        let x = n / t;
                        4.0 * x * (PI * x * 2.0).fcos() / (PI * x * (1.0 - (4.0 * x).fpowi(2)))
                    })
                })
                .collect()
        }
    }
}

pub fn tx_pulse_taps(p: Pulse) -> Vec<f64> {
    let mut h = pulse_taps(p);
    if let Some(v) = h.last_mut() {
        *v = 0.0;
    }
    h
}

pub fn interp16_taps() -> [f64; 32] {
    let f2 = 125.0 / 48000.0;
    core::array::from_fn(|i| {
        let m = i as f64 - 16.0;
        let h = if m == 0.0 {
            2.0 * f2
        } else {
            (2.0 * PI * f2 * m).fsin() / (PI * m)
        };
        let w = f32r(0.54 - 0.46 * (2.0 * PI * i as f64 / 32.0).fcos());
        f32r(h * w)
    })
}

pub const fn stagger(c: usize, nc: usize) -> usize {
    if nc == 3 {
        [0, 11, 21][c]
    } else if c % 2 == 1 {
        16
    } else {
        0
    }
}

pub fn nco_phase(fc: u32, n: usize) -> Vec<f32> {
    let step = (2.0 * PI * f64::from(fc) / 48000.0) as f32;
    let mut phi = 0.0f32;
    (0..n)
        .map(|_| {
            phi += step;
            if phi > TAU {
                phi -= TAU;
            }
            phi
        })
        .collect()
}

pub fn symbol_map(l: &Level, other: &[u16]) -> Vec<Vec<bool>> {
    marker_map(
        other,
        l.nc() as usize,
        l.markers() as usize,
        l.spf() as usize - 1,
    )
}

/// Each carrier's symbols, as XARA's modulator made them (the random
/// draws and frame bits are taken here, in XARA's order).
fn carrier_symbols(
    l: &Level,
    other: &[u16],
    phasors: &Phasors,
    txs: &[Vec<u8>],
    rand: &mut dyn FnMut(u32) -> u32,
) -> Vec<Vec<Complex64>> {
    let Waveform::Psk { carriers_hz, .. } = l.waveform else {
        return Vec::new();
    };
    let cst = constellation(l.bps);
    let m = cst.len() as u32;
    let nsym = l.data_symbols() as usize;
    let map = symbol_map(l, other);
    let nc = carriers_hz.len();
    let refs: Vec<Vec<Complex64>> = txs
        .iter()
        .map(|_| (0..nc).map(|_| cst[rand(m) as usize]).collect())
        .collect();
    let lead: Vec<Vec<Complex64>> = (0..l.lead_in())
        .map(|_| (0..nc).map(|_| cst[rand(m) as usize]).collect())
        .collect();
    let mut ptrs = vec![0usize; txs.len()];
    let xs = (0..nc)
        .map(|c| {
            let mut x: Vec<Complex64> = lead
                .iter()
                .enumerate()
                .map(|(k, v)| v[c] * phasors.at(c, k).conj() * SCALE)
                .collect();
            for ((tx, ptr), d0) in txs.iter().zip(ptrs.iter_mut()).zip(&refs) {
                let mut d = d0[c];
                x.push(d * phasors.at(c, 0).conj() * SCALE);
                for s in 1..nsym {
                    if !(s >= 2 && map[c][s - 2]) {
                        d *= cst[take_bits(tx, ptr, l.bps)];
                    }
                    x.push(d * phasors.at(c, s).conj() * SCALE);
                }
            }
            x.push(Complex64::default());
            x
        })
        .collect();
    debug_assert!(ptrs.iter().all(|&p| p == l.n() as usize));
    xs
}

pub fn modulate(
    l: &Level,
    other: &[u16],
    phasors: &Phasors,
    txs: &[Vec<u8>],
    rand: &mut dyn FnMut(u32) -> u32,
) -> Vec<f64> {
    collect(modulate_pieces(l, other, phasors, txs, rand))
}

/// [`modulate`] a block at a time (ShackBox port, see [`crate::stream`]).
///
/// XARA made each carrier's whole signal (symbols spread SPS apart and
/// filtered by the pulse, `y3`; then interpolated by 16 and mixed up by
/// an `f32` oscillator) and added the carriers. Here each carrier's `y3`
/// values are made in rising order as the output needs them, each the
/// same sum in the same order as XARA's, and the carriers are added in
/// XARA's order, so every sample is the same to the bit.
pub fn modulate_pieces(
    l: &Level,
    other: &[u16],
    phasors: &Phasors,
    txs: &[Vec<u8>],
    rand: &mut dyn FnMut(u32) -> u32,
) -> Box<dyn Pieces> {
    let Waveform::Psk {
        carriers_hz, pulse, ..
    } = l.waveform
    else {
        return Box::new(Whole::new(Vec::new()));
    };
    let xs = carrier_symbols(l, other, phasors, txs, rand);
    let (hp, hi) = (tx_pulse_taps(pulse), interp16_taps());
    let nc = xs.len();
    let carriers: Vec<Carrier> = xs
        .into_iter()
        .enumerate()
        .map(|(c, x)| Carrier::new(x, carriers_hz[c], stagger(c, nc), hp.len()))
        .collect();
    let len = carriers.iter().map(|c| c.n).max().unwrap_or(0);
    let mut t = 0;
    let count = len.div_ceil(BLOCK);
    let mut carriers = carriers;
    Box::new(Each::new(count, len, move |_, out: &mut Vec<f64>| {
        let end = (t + BLOCK).min(len);
        for tt in t..end {
            let mut total = 0.0;
            for c in carriers.iter_mut().filter(|c| tt < c.n) {
                total += c.sample(tt, &hp, &hi);
            }
            out.push(total);
        }
        t = end;
    }))
}

/// Output samples made per piece.
const BLOCK: usize = 4096;

/// One carrier's signal, made in time order.
struct Carrier {
    x: Vec<Complex64>,
    delay: usize,
    /// Length of `y3` (XARA's, after its resize).
    ylen: usize,
    /// Samples in this carrier's signal.
    n: usize,
    step: f32,
    phi: f32,
    /// `y3[base..]`, made so far and still needed.
    y: alloc::collections::VecDeque<Complex64>,
    base: usize,
}

impl Carrier {
    fn new(x: Vec<Complex64>, fc: u32, delay: usize, taps: usize) -> Self {
        let ylen = x.len() * SPS + delay + taps - 1;
        // 32: the interpolator's taps (interp16_taps).
        let n = ylen * 16 + 32 - 1;
        let step = (2.0 * PI * f64::from(fc) / 48000.0) as f32;
        Self {
            x,
            delay,
            ylen,
            n,
            step,
            phi: 0.0,
            y: alloc::collections::VecDeque::new(),
            base: 0,
        }
    }

    /// XARA's `scatter`: y3[i] is the sum, over the symbols k in rising
    /// order that are not zero, of x[k] * hp[i - delay - k * SPS].
    fn y3(&self, i: usize, hp: &[f64]) -> Complex64 {
        let mut v = Complex64::default();
        let Some(r) = i.checked_sub(self.delay) else {
            return v;
        };
        let k_lo = (r + 1).saturating_sub(hp.len()).div_ceil(SPS);
        let k_hi = (r / SPS).min(self.x.len().saturating_sub(1));
        for k in k_lo..=k_hi {
            let (Some(&xk), Some(&h)) = (self.x.get(k), hp.get(r - k * SPS)) else {
                continue;
            };
            if xk != Complex64::default() {
                v += xk * h;
            }
        }
        v
    }

    fn sample(&mut self, t: usize, hp: &[f64], hi: &[f64]) -> f64 {
        self.phi += self.step;
        if self.phi > TAU {
            self.phi -= TAU;
        }
        let lo = (t + 1).saturating_sub(hi.len()).div_ceil(16);
        let top = (t / 16).min(self.ylen.saturating_sub(1));
        while self.base < lo && !self.y.is_empty() {
            self.y.pop_front();
            self.base += 1;
        }
        if self.y.is_empty() {
            self.base = lo;
        }
        while self.base + self.y.len() <= top {
            let i = self.base + self.y.len();
            self.y.push_back(self.y3(i, hp));
        }
        let mut v = Complex64::default();
        for i in lo..=top {
            let (Some(&y), Some(&h)) = (self.y.get(i - self.base), hi.get(t - 16 * i)) else {
                continue;
            };
            if y != Complex64::default() {
                v += y * h;
            }
        }
        let p = f64::from(self.phi);
        v.re * p.fcos() - v.im * p.fsin()
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dsp::par_map;
    use crate::hf::level::{Bandwidth, Record};

    fn scatter(x: &[Complex64], stride: usize, offset: usize, h: &[f64]) -> Vec<Complex64> {
        let mut y = vec![Complex64::default(); (x.len() - 1) * stride + offset + 1 + h.len() - 1];
        for (i, &v) in x.iter().enumerate() {
            if v == Complex64::default() {
                continue;
            }
            let base = offset + i * stride;
            for (j, &t) in h.iter().enumerate() {
                y[base + j] += v * t;
            }
        }
        y
    }

    fn carrier_audio(
        symbols: &[Complex64],
        fc: u32,
        delay: usize,
        hp: &[f64],
        hi: &[f64],
    ) -> Vec<f64> {
        let len3 = symbols.len() * SPS + delay;
        let mut y3 = scatter(symbols, SPS, delay, hp);
        y3.resize(len3 + hp.len() - 1, Complex64::default());
        let n = y3.len() * 16 + hi.len() - 1;
        nco_phase(fc, n)
            .into_iter()
            .enumerate()
            .map(|(t, p)| {
                let mut v = Complex64::default();
                for i in (t + 1).saturating_sub(hi.len()).div_ceil(16)..=(t / 16).min(y3.len() - 1)
                {
                    if y3[i] != Complex64::default() {
                        v += y3[i] * hi[t - 16 * i];
                    }
                }
                v.re * f64::from(p).fcos() - v.im * f64::from(p).fsin()
            })
            .collect()
    }

    /// XARA's whole-burst PSK modulator, as it was.
    fn xara_modulate(
        l: &Level,
        other: &[u16],
        phasors: &Phasors,
        txs: &[Vec<u8>],
        rand: &mut dyn FnMut(u32) -> u32,
    ) -> Vec<f64> {
        let Waveform::Psk {
            carriers_hz, pulse, ..
        } = l.waveform
        else {
            return Vec::new();
        };
        let xs: Vec<(usize, Vec<Complex64>)> = carrier_symbols(l, other, phasors, txs, rand)
            .into_iter()
            .enumerate()
            .collect();
        let nc = xs.len();
        let (hp, hi) = (tx_pulse_taps(pulse), interp16_taps());
        let sigs = par_map(&xs, |(c, x)| {
            carrier_audio(x, carriers_hz[*c], stagger(*c, nc), &hp, &hi)
        });
        let mut total: Vec<f64> = Vec::new();
        for sig in sigs {
            if sig.len() > total.len() {
                total.resize(sig.len(), 0.0);
            }
            for (t, s) in total.iter_mut().zip(sig) {
                *t += s;
            }
        }
        total
    }

    #[test]
    fn pieces_give_xara_samples_to_the_bit() {
        let mut checked = 0;
        for bw in Bandwidth::ALL {
            let tables = crate::hf::tables(bw);
            for r in 1..=8 {
                let Some(rec) = Record::new(r) else { continue };
                let l = bw.level(rec);
                if !matches!(l.waveform, Waveform::Psk { .. }) {
                    continue;
                }
                let other = &tables[rec.index()].other;
                let txs: Vec<Vec<u8>> = (0..2)
                    .map(|f| {
                        (0..l.n())
                            .map(|i| ((i * 7 + f * 3) % 5 % 2) as u8)
                            .collect()
                    })
                    .collect();
                let mut s1 = 1u32;
                let mut s2 = 1u32;
                let mut r1 = |n: u32| {
                    s1 = s1.wrapping_mul(69069).wrapping_add(1);
                    (s1 >> 16) % n
                };
                let mut r2 = |n: u32| {
                    s2 = s2.wrapping_mul(69069).wrapping_add(1);
                    (s2 >> 16) % n
                };
                let ph = crate::hf::psk_phasors();
                let want = xara_modulate(l, other, ph, &txs, &mut r1);
                let p = modulate_pieces(l, other, ph, &txs, &mut r2);
                assert_eq!(p.len(), want.len());
                let got = collect(p);
                assert_eq!(got.len(), want.len());
                assert!(
                    got.iter()
                        .zip(&want)
                        .all(|(a, b)| a.to_bits() == b.to_bits()),
                    "{bw:?} {r}"
                );
                checked += 1;
            }
        }
        assert!(checked >= 3);
    }
}
