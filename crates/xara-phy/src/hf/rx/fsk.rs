use super::receiver::{Ctx, Decoded, Detection, Hint};
use super::{FS3, rot, snr};
use crate::decode::FrameDecoder;
use crate::demap::energy_llrs;
use crate::dsp::Baseband;
use crate::dsp::{Hold, Window, argmax, median};
use crate::fft::{Fft, FftPlanner};
use crate::fx::F64Ext;
use crate::hf::fsk::{GRAY, Grid};
use crate::hf::level::{Bandwidth, FSK_PILOTS, Level, Record};
use crate::prelude::*;
use alloc::collections::VecDeque;
use alloc::sync::Arc;
use num_complex::Complex64;

const HOP: i64 = 4;
const MIN_HITS: usize = 14;
const FRACTIONS: [f64; 7] = [-0.375, -0.25, -0.125, 0.0, 0.125, 0.25, 0.375];

pub(crate) struct FskEngine {
    pub record: Record,
    l: &'static Level,
    grid: Grid,
    sps: usize,
    nrow: usize,
    tones: usize,
    pub span: i64,
    hop_rows: i64,
    binhz: f64,
    base: Vec<u16>,
    is_pilot: Vec<bool>,
    pilot_rows: Vec<usize>,
    pilot_bins: Vec<usize>,
    pilot_tones: Vec<Vec<usize>>,
    fft: Arc<Fft>,
    win: Window,
    /// ShackBox port: XARA kept every search spectrum row (one row of
    /// `sps` energies every HOP samples over a whole frame, MB per
    /// level) and summed pilot energies from them per candidate. The
    /// sums are now kept instead, made as rows arrive (see [`Sums`]).
    sums: Sums,
    /// Where XARA's row track would start and end (its trimming rule,
    /// counted without the rows), for the search range.
    rows_base: i64,
    rows_end: i64,
    rows_keep: usize,
    pub(crate) stft_next: i64,
    pub(crate) search_next: i64,
    hold: Hold<i64>,
}

impl FskEngine {
    pub fn new(bw: Bandwidth, record: Record, other: &[u16]) -> Option<Self> {
        let l = bw.level(record);
        let grid = Grid::of(l)?;
        let (sps, nrow, tones) = (grid.sps as usize, grid.symbols - 1, 1usize << l.bps);
        let bin = |b: u16, t: u32| grid.bin(b, t) as usize;
        let base = other[..nrow].to_vec();
        let pairs = &other[nrow + FSK_PILOTS as usize..];
        let is_pilot: Vec<bool> = (0..nrow).map(|i| pairs[2 * i] != 0).collect();
        let pval: Vec<u16> = (0..nrow).map(|i| pairs[2 * i + 1]).collect();
        let pilot_rows: Vec<usize> = (0..nrow).filter(|&i| is_pilot[i]).collect();
        let pilot_bins = pilot_rows
            .iter()
            .map(|&i| bin(base[i], u32::from(pval[i])))
            .collect();
        let pilot_tones = pilot_rows
            .iter()
            .map(|&i| (0..tones as u32).map(|t| bin(base[i], t)).collect())
            .collect();
        let hop_rows = sps as i64 / HOP;
        Some(Self {
            record,
            l,
            grid,
            sps,
            nrow,
            tones,
            span: (nrow * sps) as i64,
            hop_rows,
            binhz: FS3 / sps as f64,
            base,
            is_pilot,
            pilot_rows,
            pilot_bins,
            pilot_tones,
            fft: FftPlanner::new().plan_fft_forward(sps),
            win: Window::new(sps),
            sums: Sums::new(dmax(super::receiver::SEARCH_HZ_MAX, FS3 / sps as f64)),
            rows_base: 0,
            rows_end: 0,
            rows_keep: nrow * hop_rows as usize + 64 * hop_rows as usize,
            stft_next: 0,
            search_next: 0,
            hold: Hold::new(4, (nrow as i64 - 2) * hop_rows),
        })
    }

    pub fn start_at(&mut self, start: i64) {
        self.stft_next = start.div_euclid(HOP);
        self.search_next = self.stft_next;
    }

    fn stft(&mut self, buf: &dyn Baseband) {
        let j_hi = (buf.end() - self.sps as i64).div_euclid(HOP);
        if j_hi < self.stft_next {
            return;
        }
        self.stft_next = self.stft_next.max((buf.base() + HOP - 1).div_euclid(HOP));
        let m0 = self.stft_next;
        let n = (j_hi + 1 - m0) as usize;
        // XARA's Track::append, counted: a gap restarts the rows, and more
        // than twice keep cuts them back to keep.
        if m0 != self.rows_end || !self.sums.started() {
            self.rows_base = m0;
            self.sums.restart(m0);
        }
        let mut len = (m0 - self.rows_base) as usize + n;
        if len > 2 * self.rows_keep {
            self.rows_base += (len - self.rows_keep) as i64;
            len = self.rows_keep;
        }
        self.rows_end = self.rows_base + len as i64;
        let mut row = Vec::with_capacity(self.sps);
        for j in m0..=j_hi {
            row.clear();
            row.extend(
                self.win
                    .at(buf, j * HOP, self.sps)
                    .iter()
                    .map(|v| v.norm_sqr()),
            );
            self.add_row(j, &row);
        }
        self.stft_next = j_hi + 1;
    }

    /// Adds row `r`'s pilot energies to the sums of every candidate it
    /// belongs to: candidate j takes pilot n from row j + i_n * hop_rows,
    /// so the rows reach each candidate in pilot order, as XARA summed.
    fn add_row(&mut self, r: i64, row: &[f64]) {
        let last = self.sps as i64 - 1;
        let w = self.sums.w as i64;
        let first = self.sums.first;
        for (n, &i) in self.pilot_rows.iter().enumerate() {
            let j = r - i as i64 * self.hop_rows;
            if j < first {
                continue;
            }
            let (Some(&pb), Some(tones)) = (self.pilot_bins.get(n), self.pilot_tones.get(n)) else {
                continue;
            };
            let Some(at) = self.sums.slot(j) else {
                continue;
            };
            for di in 0..self.sums.width() {
                let d = di as i64 - w;
                let clip = |k: usize| (k as i64 + d).clamp(0, last) as usize;
                let p = row.get(clip(pb)).copied().unwrap_or(0.0);
                let mut cmax = f64::NEG_INFINITY;
                if let Some(ce) = self.sums.ce.get_mut(at + di) {
                    for &k in tones {
                        let v = row.get(clip(k)).copied().unwrap_or(0.0);
                        *ce += v;
                        cmax = cmax.max(v);
                    }
                }
                if let Some(pe) = self.sums.pe.get_mut(at + di) {
                    *pe += p;
                }
                if p >= cmax
                    && p > 1e-9
                    && let Some(h) = self.sums.hits.get_mut(at + di)
                {
                    *h = h.saturating_add(1);
                }
            }
        }
    }

    fn metric(&self, j: i64, d: i64) -> (f64, usize) {
        match self.sums.get(j, d) {
            Some((pe, ce, hits)) => (pe / (ce + 1e-30), usize::from(hits)),
            None => (0.0, 0),
        }
    }

    pub fn step(&mut self, ctx: &Ctx) -> Vec<Detection> {
        self.stft(ctx.buf);
        let need = (self.nrow as i64 - 1) * self.hop_rows;
        let c_hi = self.rows_end - 1 - need;
        let lo = self.search_next.max(self.rows_base);
        // Never wider than the sums kept (SEARCH_HZ_MAX covers every width).
        let dmax = dmax(ctx.search_hz, self.binhz).min(self.sums.w as i64);
        let mut out = Vec::new();
        if c_hi < lo {
            return out;
        }
        for j in lo..=c_hi {
            let mut best: Option<(f64, i64)> = None;
            for d in -dmax..=dmax {
                let (frac, hits) = self.metric(j, d);
                if hits >= MIN_HITS && best.is_none_or(|b| frac > b.0) {
                    best = Some((frac, d));
                }
            }
            if let Some((j, _, d)) = self.hold.offer(j, best.filter(|b| b.0 > 0.0)) {
                out.push(Detection {
                    record: self.record,
                    t: j * HOP,
                    hint: Hint::Fsk(d),
                });
            }
        }
        self.search_next = c_hi + 1;
        self.sums.drop_below(self.search_next);
        out
    }

    /// Row `r`'s energies for a frame at `t`, shifted by `shift_hz`.
    /// ShackBox port: XARA took the whole frame and made every row for
    /// each look (several hundred kB); a row is made here when read, from
    /// the same samples and rotation (`rot` is by sample position), so it
    /// is the same row to the bit.
    fn row(
        &self,
        at: (&dyn Baseband, i64, f64),
        r: usize,
        seg: &mut Vec<Complex64>,
        out: &mut Vec<f64>,
    ) {
        let (buf, t, shift_hz) = at;
        let a = t + (r * self.sps) as i64;
        buf.fill(a, a + self.sps as i64, seg);
        if shift_hz != 0.0 {
            for (v, z) in seg.iter_mut().zip(rot(a, self.sps, shift_hz)) {
                *v *= z;
            }
        }
        self.fft.process(seg);
        out.clear();
        out.extend(seg.iter().map(|v| v.norm_sqr()));
    }

    fn pilot_frac(&self, at: (&dyn Baseband, i64, f64)) -> f64 {
        let (mut seg, mut row) = (Vec::new(), Vec::new());
        let mut pe = 0.0;
        let mut ce = 0.0;
        for (n, &i) in self.pilot_rows.iter().enumerate() {
            self.row(at, i, &mut seg, &mut row);
            pe += row[self.pilot_bins[n]];
            ce += self.pilot_tones[n].iter().map(|&k| row[k]).sum::<f64>();
        }
        pe / (ce + 1e-30)
    }

    fn tone(&self, row: usize, t: u32) -> usize {
        self.grid.bin(self.base[row], t) as usize
    }

    /// XARA's demapper, from the rows' low bins (for the noise) and each
    /// data row's tones, which is all it read.
    fn demap(&self, at: (&dyn Baseband, i64, f64)) -> Vec<f64> {
        let (mut seg, mut row) = (Vec::new(), Vec::new());
        let first = self.grid.first as usize;
        let mut below = Vec::with_capacity(self.nrow * first);
        let mut tones = Vec::with_capacity(self.nrow * self.tones);
        for r in 0..self.nrow {
            self.row(at, r, &mut seg, &mut row);
            below.extend_from_slice(&row[..first]);
            if !self.is_pilot[r] {
                tones.extend((0..self.tones).map(|v| row[self.tone(r, GRAY[v])]));
            }
        }
        let noise = median(&below) + 1e-12;
        drop(below);
        let mut llr = Vec::with_capacity(self.l.n() as usize);
        let mut m = vec![0.0; self.tones];
        for t in tones.chunks_exact(self.tones) {
            for (mv, &e) in m.iter_mut().zip(t) {
                *mv = e / (noise * 10.0);
            }
            energy_llrs(&m, self.l.bps, &mut llr);
        }
        llr
    }

    fn raw_snr(&self, at: (&dyn Baseband, i64, f64)) -> f64 {
        let (mut seg, mut row) = (Vec::new(), Vec::new());
        let ratios: Vec<f64> = self
            .pilot_rows
            .iter()
            .enumerate()
            .map(|(n, &i)| {
                self.row(at, i, &mut seg, &mut row);
                let p = row[self.pilot_bins[n]];
                let other = (self.pilot_tones[n].iter().map(|&k| row[k]).sum::<f64>() - p)
                    / (self.tones - 1) as f64;
                if other > 0.0 { p / other } else { 0.0 }
            })
            .collect();
        10.0 * snr::lg(median(&ratios)) + 10.0 * snr::lg(64.0 / self.sps as f64) - snr::FSK_K_DB
    }

    pub fn decode(
        &self,
        buf: &dyn Baseband,
        dec: &FrameDecoder,
        t0: i64,
        d: i64,
        index: usize,
    ) -> Option<Decoded> {
        let refine = HOP;
        if t0 + self.span + refine > buf.end() || t0 - refine < buf.base() {
            return None;
        }
        let sh0 = d as f64 * self.binhz;
        let ts: Vec<i64> = (t0 - refine + 1..t0 + refine).collect();
        let vals: Vec<f64> = ts.iter().map(|&t| self.pilot_frac((buf, t, sh0))).collect();
        let t = ts[argmax(&vals)];
        let (mut metric, mut sh) = (f64::NEG_INFINITY, sh0);
        for f in FRACTIONS {
            let s = sh0 + f * self.binhz;
            let v = self.pilot_frac((buf, t, s));
            if v > metric || (v == metric && s > sh) {
                (metric, sh) = (v, s);
            }
        }
        let llr = self.demap((buf, t, sh));
        let out = dec.decode(self.record, &llr);
        let raw = self.raw_snr((buf, t, sh));
        let norm = |r: f64| snr::normalise(r, self.l);
        let sv: f64 = [-2, -1, 1]
            .iter()
            .map(|&dd| norm(self.raw_snr((buf, t + dd, sh))))
            .sum::<f64>()
            + norm(raw);
        Some(Decoded {
            record: self.record,
            index,
            t,
            t_end: t + self.span,
            ok: out.ok,
            bytes: out.bytes,
            raw_snr_db: raw,
            snr_db: norm(raw),
            snr_avg_db: Some(sv / 4.0),
            afc_res: sh,
            iterations: out.iterations,
            metric,
        })
    }
}

/// Bins searched either side for `search_hz` (XARA's rule).
fn dmax(search_hz: f64, binhz: f64) -> i64 {
    ((search_hz / binhz).fceil() as i64).max(1)
}

/// Running pilot sums for each candidate start row still to be searched,
/// for every offset -w..=w: pilot energy, comb energy and hits, each in
/// its own queue (18 bytes a sum, not 24 as one struct).
struct Sums {
    w: usize,
    /// Candidate of the first entry; candidates before it are done.
    first: i64,
    pe: VecDeque<f64>,
    ce: VecDeque<f64>,
    hits: VecDeque<u16>,
}

impl Sums {
    fn new(w: i64) -> Self {
        Self {
            w: w.max(0) as usize,
            first: i64::MIN,
            pe: VecDeque::new(),
            ce: VecDeque::new(),
            hits: VecDeque::new(),
        }
    }

    fn started(&self) -> bool {
        self.first != i64::MIN
    }

    fn width(&self) -> usize {
        2 * self.w + 1
    }

    /// The rows start (again) at `first`: no earlier candidate is searched.
    fn restart(&mut self, first: i64) {
        self.pe.clear();
        self.ce.clear();
        self.hits.clear();
        self.first = first;
    }

    /// Index of candidate `j`'s first sum, made if new; None before `first`.
    fn slot(&mut self, j: i64) -> Option<usize> {
        let k = usize::try_from(j - self.first).ok()?;
        let width = self.width();
        let n = (k + 1) * width;
        if self.pe.len() < n {
            self.pe.resize(n, 0.0);
            self.ce.resize(n, 0.0);
            self.hits.resize(n, 0);
        }
        Some(k * width)
    }

    fn get(&self, j: i64, d: i64) -> Option<(f64, f64, u16)> {
        let k = usize::try_from(j - self.first).ok()?;
        let di = usize::try_from(d + self.w as i64)
            .ok()
            .filter(|&di| di < self.width())?;
        let i = k * self.width() + di;
        Some((*self.pe.get(i)?, *self.ce.get(i)?, *self.hits.get(i)?))
    }

    /// Candidates before `j` are done.
    fn drop_below(&mut self, j: i64) {
        if !self.started() || j <= self.first {
            return;
        }
        let n = usize::try_from(j - self.first)
            .unwrap_or(0)
            .saturating_mul(self.width());
        if n >= self.pe.len() {
            self.pe.clear();
            self.ce.clear();
            self.hits.clear();
        } else {
            self.pe.drain(..n);
            self.ce.drain(..n);
            self.hits.drain(..n);
        }
        self.first = j;
    }
}

/// XARA's decode-time rows: the whole frame, every row at once.
#[cfg(test)]
impl FskEngine {
    fn power(&self, seg: &mut [Complex64]) -> Vec<f64> {
        self.fft.process(seg);
        seg.iter().map(|v| v.norm_sqr()).collect()
    }

    fn rows_at(&self, buf: &dyn Baseband, t: i64, shift_hz: f64) -> Vec<Vec<f64>> {
        let mut seg = buf.get(t, t + self.span);
        if shift_hz != 0.0 {
            for (v, r) in seg.iter_mut().zip(rot(t, self.span as usize, shift_hz)) {
                *v *= r;
            }
        }
        seg.chunks_mut(self.sps).map(|c| self.power(c)).collect()
    }

    fn pilot_frac_rows(&self, rows: &[Vec<f64>]) -> f64 {
        let mut pe = 0.0;
        let mut ce = 0.0;
        for (n, &i) in self.pilot_rows.iter().enumerate() {
            pe += rows[i][self.pilot_bins[n]];
            ce += self.pilot_tones[n].iter().map(|&k| rows[i][k]).sum::<f64>();
        }
        pe / (ce + 1e-30)
    }

    fn demap_rows(&self, rows: &[Vec<f64>]) -> Vec<f64> {
        let below: Vec<f64> = rows
            .iter()
            .flat_map(|r| r[..self.grid.first as usize].iter().copied())
            .collect();
        let noise = median(&below) + 1e-12;
        let mut llr = Vec::with_capacity(self.l.n() as usize);
        let mut m = vec![0.0; self.tones];
        for (r, row) in rows.iter().enumerate() {
            if self.is_pilot[r] {
                continue;
            }
            for (v, mv) in m.iter_mut().enumerate() {
                *mv = row[self.tone(r, GRAY[v])] / (noise * 10.0);
            }
            energy_llrs(&m, self.l.bps, &mut llr);
        }
        llr
    }

    fn raw_snr_rows(&self, rows: &[Vec<f64>]) -> f64 {
        let ratios: Vec<f64> = self
            .pilot_rows
            .iter()
            .enumerate()
            .map(|(n, &i)| {
                let p = rows[i][self.pilot_bins[n]];
                let other = (self.pilot_tones[n].iter().map(|&k| rows[i][k]).sum::<f64>() - p)
                    / (self.tones - 1) as f64;
                if other > 0.0 { p / other } else { 0.0 }
            })
            .collect();
        10.0 * snr::lg(median(&ratios)) + 10.0 * snr::lg(64.0 / self.sps as f64) - snr::FSK_K_DB
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dsp::Track;

    /// XARA's metric, from every row kept.
    fn xara_metric(e: &FskEngine, rows: &[Vec<f64>], j: i64, d: i64) -> (f64, usize) {
        let clip = |k: usize| (k as i64 + d).clamp(0, e.sps as i64 - 1) as usize;
        let (mut pe, mut ce, mut hits) = (0.0, 0.0, 0);
        for (n, &i) in e.pilot_rows.iter().enumerate() {
            let row = &rows[(j + i as i64 * e.hop_rows) as usize];
            let p = row[clip(e.pilot_bins[n])];
            let mut cmax = f64::NEG_INFINITY;
            for &k in &e.pilot_tones[n] {
                let v = row[clip(k)];
                ce += v;
                cmax = cmax.max(v);
            }
            pe += p;
            if p >= cmax && p > 1e-9 {
                hits += 1;
            }
        }
        (pe / (ce + 1e-30), hits)
    }

    #[test]
    fn running_sums_give_xara_metric_to_the_bit() {
        let mut seed = 99u32;
        let mut rnd = || {
            seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12_345);
            f64::from(seed >> 8) / f64::from(1u32 << 24)
        };
        let mut checked = 0;
        for bw in Bandwidth::ALL {
            for r in 1..=4 {
                let Some(rec) = Record::new(r) else { continue };
                let Some(mut e) =
                    FskEngine::new(bw, rec, &crate::hf::tables(bw)[rec.index()].other)
                else {
                    continue;
                };
                let need = (e.nrow as i64 - 1) * e.hop_rows;
                let n = (need + 40) as usize;
                // Some strong pilots so hits are counted too.
                let rows: Vec<Vec<f64>> = (0..n)
                    .map(|_| {
                        (0..e.sps)
                            .map(|_| {
                                let x = rnd();
                                if x > 0.9 { 50.0 * x } else { x }
                            })
                            .collect()
                    })
                    .collect();
                e.sums.restart(0);
                for (r, row) in rows.iter().enumerate() {
                    e.add_row(r as i64, row);
                }
                let w = e.sums.w as i64;
                for j in 0..=(n as i64 - 1 - need) {
                    for d in -w..=w {
                        let (a, b) = (xara_metric(&e, &rows, j, d), e.metric(j, d));
                        assert!(
                            a.0.to_bits() == b.0.to_bits() && a.1 == b.1,
                            "{bw:?} {r} j {j} d {d}"
                        );
                    }
                }
                e.sums.drop_below(5);
                assert_eq!(e.metric(4, 0), (0.0, 0));
                assert_eq!(e.metric(5, 0), xara_metric(&e, &rows, 5, 0));
                checked += 1;
            }
        }
        assert!(checked >= 10);
    }

    #[test]
    fn rows_made_when_read_give_xaras_decode_numbers_to_the_bit() {
        let mut seed = 3u32;
        let mut rnd = || {
            seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12_345);
            f64::from(seed >> 8) / f64::from(1u32 << 24) - 0.5
        };
        let mut buf: Track<num_complex::Complex32> = Track::exact(72000);
        buf.append(
            0,
            (0..60_000).map(|_| num_complex::Complex32::new(rnd() as f32, rnd() as f32)),
        );
        let mut checked = 0;
        for bw in Bandwidth::ALL {
            for r in 1..=4 {
                let Some(rec) = Record::new(r) else { continue };
                let Some(e) = FskEngine::new(bw, rec, &crate::hf::tables(bw)[rec.index()].other)
                else {
                    continue;
                };
                for (t, sh) in [(100, 0.0), (2345, 11.7), (7000, -36.25)] {
                    let rows = e.rows_at(&buf, t, sh);
                    let at = (&buf as &dyn Baseband, t, sh);
                    assert_eq!(
                        e.pilot_frac(at).to_bits(),
                        e.pilot_frac_rows(&rows).to_bits(),
                        "{bw:?} {r}"
                    );
                    assert_eq!(
                        e.raw_snr(at).to_bits(),
                        e.raw_snr_rows(&rows).to_bits(),
                        "{bw:?} {r}"
                    );
                    let (a, b) = (e.demap(at), e.demap_rows(&rows));
                    assert!(
                        a.len() == b.len()
                            && a.iter().zip(&b).all(|(x, y)| x.to_bits() == y.to_bits()),
                        "{bw:?} {r}"
                    );
                    checked += 1;
                }
            }
        }
        assert!(checked >= 30);
    }
}
