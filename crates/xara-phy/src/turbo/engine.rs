use super::{CrcCheck, Decoded, Split};
use crate::prelude::*;
use alloc::borrow::Cow;

pub(crate) const LEN: usize = 1024;
pub(crate) const SEGMENTS: usize = 4;

pub(crate) trait Kernel {
    type V: Copy + Default + PartialOrd;
    type S: Copy;
    type C: Copy;
    fn term(&self) -> Self::S;
    fn zero(&self) -> Self::S;
    fn cell(&self) -> Self::C;
    fn quant<'a>(&self, v: &'a [f64]) -> Cow<'a, [Self::V]>;
    fn add(&self, a: Self::V, b: Self::V) -> Self::V;
    fn alpha(&self, x: &[Self::V], p: &[Self::V], a: Self::S, cells: &mut [Self::C]) -> Self::S;
    fn beta(
        &self,
        x: &[Self::V],
        p: &[Self::V],
        b: Self::S,
        cells: &[Self::C],
        out: &mut [Self::V],
    ) -> Self::S;
}

/// One stretch of the trellis for [`segment`]: the window ends it reads
/// from the previous pass and writes for the next, and its outputs.
struct Seg<'a, K: Kernel> {
    x: &'a [K::V],
    lp: &'a [K::V],
    pb_old: &'a [K::S],
    pb_new: &'a mut [K::S],
    out: &'a mut [K::V],
    cells: &'a mut [K::C],
}

fn segment<K: Kernel>(
    kern: &K,
    k: usize,
    t_len: usize,
    (s0, s1): (usize, usize),
    mut a: K::S,
    io: Seg<'_, K>,
) -> K::S {
    let Seg {
        x,
        lp,
        pb_old,
        pb_new,
        out,
        cells,
    } = io;
    let mut s = s0;
    while s < s1 {
        let e = (s + LEN).min(s1);
        let (xw, pw, cw) = (&x[s - s0..e - s0], &lp[s - s0..e - s0], &mut cells[..e - s]);
        let next = kern.alpha(xw, pw, a, cw);
        let b = if e == t_len {
            kern.term()
        } else {
            pb_old[e / LEN]
        };
        let o = (s - s0).min(out.len());
        let kk = k.min(e).saturating_sub(s);
        pb_new[(s - s0) / LEN] = kern.beta(xw, pw, b, cw, &mut out[o..o + kk]);
        a = next;
        s = e;
    }
    a
}

/// The two halves of a pair: the one at `old` to read, the other to write.
fn old_new<T>(pair: &mut [Vec<T>; 2], old: usize) -> (&[T], &mut [T]) {
    let [a, b] = pair;
    if old == 0 { (a, b) } else { (b, a) }
}

/// Turbo decoding, max-log-MAP with the trellis cut into windows of
/// [`LEN`] and into up to [`SEGMENTS`] segments whose start and end states
/// come from the previous iteration.
///
/// XARA ran the segments on several threads, with barriers between the
/// two half-iterations; each segment reads only what the previous
/// half-iteration wrote, so running them one after another, as here on
/// the radio's single task, gives the same numbers (ShackBox port).
pub(crate) fn run<K: Kernel>(
    kern: &K,
    sp: &Split,
    perm: &[u32],
    iters: usize,
    early: Option<(usize, &CrcCheck)>,
) -> Decoded {
    let k = perm.len();
    let t_len = k + 3;
    let ls = [kern.quant(&sp.ls), kern.quant(&sp.ls2)];
    let lp = [kern.quant(&sp.lp1), kern.quant(&sp.lp2)];
    let nwin = t_len.div_ceil(LEN);
    let seg = nwin.div_ceil(SEGMENTS) * LEN;
    let nseg = t_len.div_ceil(seg);
    let mut inv = vec![0u32; k];
    for (i, &j) in perm.iter().enumerate() {
        if let Some(v) = inv.get_mut(j as usize) {
            *v = i as u32;
        }
    }
    let zero = K::V::default();
    let mut ext = [vec![zero; k], vec![zero; k]];
    let mut le21 = vec![zero; k];
    let mut bits = vec![0u8; k];
    let mut pb: [[Vec<K::S>; 2]; 2] =
        core::array::from_fn(|_| core::array::from_fn(|_| vec![kern.zero(); nwin + 1]));
    let mut ap: [[Vec<K::S>; 2]; 2] =
        core::array::from_fn(|_| core::array::from_fn(|_| vec![kern.zero(); nseg + 1]));
    let mut x = vec![zero; seg];
    let mut cells = vec![kern.cell(); LEN];
    let mut ran = 0;
    for it in 1..=iters {
        let old = (it + 1) % 2;
        for d in 0..2 {
            let [e0, e1] = &mut ext;
            let (src, dst): (&[K::V], &mut [K::V]) = if d == 0 { (&le21, e0) } else { (e0, e1) };
            let (pb_old, pb_new) = old_new(&mut pb[d], old);
            let (ap_old, ap_new) = old_new(&mut ap[d], old);
            for i in 0..nseg {
                let (s0, s1) = (i * seg, ((i + 1) * seg).min(t_len));
                let xs = &mut x[..s1 - s0];
                for (t, v) in (s0..s1).zip(xs.iter_mut()) {
                    *v = if t >= k {
                        ls[d][t]
                    } else if d == 0 {
                        kern.add(ls[0][t], src[t])
                    } else {
                        kern.add(ls[1][t], src[perm[t] as usize])
                    };
                }
                let a0 = if i == 0 { kern.term() } else { ap_old[i] };
                let io = Seg {
                    x: xs,
                    lp: &lp[d][s0..s1],
                    pb_old,
                    pb_new: &mut pb_new[s0 / LEN..s1.div_ceil(LEN)],
                    out: &mut dst[s0.min(k)..s1.min(k)],
                    cells: &mut cells,
                };
                let a = segment(kern, k, t_len, (s0, s1), a0, io);
                if i + 1 < nseg {
                    ap_new[i + 1] = a;
                }
            }
        }
        let mut changed = false;
        for (j, (le, bt)) in le21.iter_mut().zip(bits.iter_mut()).enumerate() {
            *le = ext[1][inv[j] as usize];
            let b = u8::from(kern.add(kern.add(ls[0][j], ext[0][j]), *le) < zero);
            changed |= b != *bt;
            *bt = b;
        }
        ran = it;
        let done = early
            .is_some_and(|(min, check)| it >= min && it < iters && !changed && check.ok(&bits));
        if done {
            break;
        }
    }
    Decoded {
        bits,
        iterations: ran,
    }
}
