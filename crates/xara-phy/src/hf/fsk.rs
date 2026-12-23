use crate::constellation::take_bits;
use crate::dsp::sine_at;
use crate::hf::level::{FSK_PILOTS, Level, Waveform};
use crate::ofdm::fall;
use crate::prelude::*;
use crate::stream::{Each, Pieces, collect};
use alloc::boxed::Box;

pub const GRAY: [u32; 16] = [0, 1, 3, 2, 7, 6, 4, 5, 15, 14, 12, 13, 8, 9, 11, 10];

pub(crate) struct Grid {
    pub symbols: usize,
    pub sps: u32,
    pub first: u32,
    nb: u32,
    step: u32,
}

impl Grid {
    pub(crate) fn of(l: &Level) -> Option<Self> {
        let Waveform::Fsk {
            symbols,
            sps,
            first,
            last,
            step,
        } = l.waveform
        else {
            return None;
        };
        Some(Self {
            symbols: symbols as usize,
            sps,
            first,
            nb: last - first + 1,
            step,
        })
    }

    pub(crate) fn bin(&self, base: u16, t: u32) -> u32 {
        self.first + (u32::from(base) + self.step * t - self.first) % self.nb
    }
}

pub fn rows(l: &Level, other: &[u16], tx: &[u8]) -> Vec<u32> {
    let Some(g) = Grid::of(l) else {
        return Vec::new();
    };
    let n = g.symbols - 1;
    let hop = &other[..n];
    let pairs = &other[n + FSK_PILOTS as usize..];
    let mut ptr = 0;
    let out = (0..n)
        .map(|i| {
            let t = if pairs[2 * i] != 0 {
                u32::from(pairs[2 * i + 1])
            } else {
                GRAY[take_bits(tx, &mut ptr, l.bps)]
            };
            g.bin(hop[i], t)
        })
        .collect();
    debug_assert_eq!(ptr, l.n() as usize);
    out
}

fn tone_bins(
    l: &Level,
    g: &Grid,
    other: &[u16],
    txs: &[Vec<u8>],
    rand: &mut dyn FnMut(u32) -> u32,
) -> Vec<u32> {
    let lead = l.lead_in() as usize;
    let mut bins = Vec::new();
    for _ in txs {
        bins = (0..lead)
            .map(|i| g.bin(other[i + 1], rand(1 << l.bps)))
            .collect();
    }
    for tx in txs {
        bins.extend(rows(l, other, tx));
    }
    bins
}

pub fn modulate(
    l: &Level,
    other: &[u16],
    txs: &[Vec<u8>],
    rand: &mut dyn FnMut(u32) -> u32,
) -> Vec<f64> {
    collect(modulate_pieces(l, other, txs, rand))
}

/// [`modulate`] a symbol at a time (ShackBox port, see [`crate::stream`]):
/// the random draws and frame bits are taken now, the tones made as sent.
pub fn modulate_pieces(
    l: &Level,
    other: &[u16],
    txs: &[Vec<u8>],
    rand: &mut dyn FnMut(u32) -> u32,
) -> Box<dyn Pieces> {
    let Some(g) = Grid::of(l) else {
        return Box::new(crate::stream::Whole::new(Vec::new()));
    };
    let bins = tone_bins(l, &g, other, txs, rand);
    let nsamp = 16 * g.sps as usize;
    let fade = nsamp / 32;
    let last = bins.len().checked_sub(1);
    let count = bins.len();
    Box::new(Each::new(
        count,
        count * nsamp,
        move |i, out: &mut Vec<f64>| {
            let Some(&k) = bins.get(i) else { return };
            let from = out.len();
            out.extend((0..nsamp).map(|n| 2.0 * sine_at(k, nsamp, n)));
            if Some(i) == last
                && let Some(tail) = out.get_mut(from + nsamp - fade..)
            {
                for (v, f) in tail.iter_mut().zip(fall(fade)) {
                    *v *= f;
                }
            }
        },
    ))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::hf::level::{Bandwidth, Record};

    /// XARA's whole-burst FSK modulator, as it was.
    fn xara_modulate(
        l: &Level,
        other: &[u16],
        txs: &[Vec<u8>],
        rand: &mut dyn FnMut(u32) -> u32,
    ) -> Vec<f64> {
        let Some(g) = Grid::of(l) else {
            return Vec::new();
        };
        let bins = tone_bins(l, &g, other, txs, rand);
        let nsamp = 16 * g.sps as usize;
        let mut x: Vec<f64> = bins
            .iter()
            .flat_map(|&k| (0..nsamp).map(move |n| 2.0 * sine_at(k, nsamp, n)))
            .collect();
        if let Some(tail) = x.len().checked_sub(nsamp / 32) {
            for (v, f) in x[tail..].iter_mut().zip(fall(nsamp / 32)) {
                *v *= f;
            }
        }
        x
    }

    #[test]
    fn pieces_give_xara_samples_to_the_bit() {
        let mut checked = 0;
        for bw in Bandwidth::ALL {
            let tables = crate::hf::tables(bw);
            for r in 1..=4 {
                let Some(rec) = Record::new(r) else { continue };
                let l = bw.level(rec);
                if Grid::of(l).is_none() {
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
                let want = xara_modulate(l, other, &txs, &mut r1);
                let p = modulate_pieces(l, other, &txs, &mut r2);
                assert_eq!(p.len(), want.len());
                let got = collect(p);
                assert!(
                    got.iter()
                        .zip(&want)
                        .all(|(a, b)| a.to_bits() == b.to_bits())
                        && got.len() == want.len()
                );
                checked += 1;
            }
        }
        assert!(checked >= 10);
    }
}
