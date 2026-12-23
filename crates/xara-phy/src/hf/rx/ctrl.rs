use super::FS3;
use super::snr::SNR_REF_DB;
use crate::dsp::Baseband;
use crate::dsp::{Hold, Track, Window};
use crate::fx::F64Ext;
use crate::hf::ctrl::{COMB, Codeword, Fmt, family, family_comb};
use crate::hf::level::Bandwidth;
use crate::prelude::*;

pub const HOP: i64 = 16;
pub const NS: usize = 128;
pub const ROWS: i64 = NS as i64 / HOP;
const COMB_TONES: usize = COMB as usize;
pub const NFFT: usize = 256;
pub const NBLK: usize = NFFT - 26;
pub const HB_HZ: f64 = FS3 / NFFT as f64;
pub const MIN_SCORE: f64 = 0.15;
const REF_2500_DB: f64 = 13.8;

pub(super) fn clamp_bin(i: i64, n: usize) -> usize {
    i.clamp(0, n as i64 - 1) as usize
}

#[derive(Clone, Debug)]
pub struct CtrlEntry {
    pub code: u32,
    pub fmt: Fmt,
    pub tag: usize,
    pub codeword: Codeword,
}

struct Entry {
    code: u32,
    tag: usize,
    tones: Vec<Vec<usize>>,
    blocks: Vec<Vec<usize>>,
    cells: Vec<(usize, i64, i64)>,
}

#[derive(Clone, Copy)]
struct Held {
    offset: i64,
    entry: usize,
    hits: usize,
}

struct Table {
    symbols: usize,
    tones: usize,
    min_hits: usize,
    entries: Vec<Entry>,
}

#[derive(Clone, Debug)]
pub struct CtrlDetection {
    pub code: u32,
    pub fmt: Fmt,
    pub hits: usize,
    pub tag: usize,
    pub t_end: i64,
    pub df_hz: f64,
    pub snr: f64,
    pub snr_norm: f64,
}

/// One spectrum row. ShackBox port: XARA also kept each comb block's sum
/// and maximum (`NBLK` of each, nearly two thirds of the row); they are
/// taken from the powers when read instead ([`Spectra::comb`]), with the
/// same additions in the same order.
#[derive(Clone)]
pub(crate) struct Spectra {
    pub power: [f32; NFFT],
}

impl Spectra {
    /// Comb block `h`'s powers (`h`, `h + 2`, ...; `COMB_TONES` of them).
    fn block(&self, h: usize) -> impl Iterator<Item = &f32> {
        self.power.iter().skip(h).step_by(2).take(COMB_TONES)
    }

    /// Comb block `h`'s sum, added as XARA added it; `h` below `NBLK`.
    pub fn comb_sum(&self, h: usize) -> f32 {
        self.block(h).fold(0.0f32, |su, &v| su + v)
    }

    /// Whether `v` is at least comb block `h`'s maximum (XARA's
    /// `v >= max`, with the maximum taken by `f32::max`, which passes over
    /// NaN): stops at the first larger power.
    pub fn at_comb_max(&self, h: usize, v: f32) -> bool {
        self.block(h).all(|&p| p.is_nan() || v >= p)
    }
}

impl Default for Spectra {
    fn default() -> Self {
        Self { power: [0.0; NFFT] }
    }
}

pub(crate) struct Stft {
    win: Window,
    pub spec: Track<Spectra>,
    stft_next: i64,
}

impl Stft {
    pub fn new(keep: usize) -> Self {
        Self {
            win: Window::new(NFFT),
            spec: Track::new(keep),
            stft_next: 0,
        }
    }

    pub fn start_at(&mut self, start: i64) {
        self.stft_next = start.div_euclid(HOP);
    }

    pub fn update(&mut self, buf: &dyn Baseband) {
        let j_hi = (buf.end() - NS as i64).div_euclid(HOP);
        self.stft_next = self.stft_next.max((buf.base() + HOP - 1).div_euclid(HOP));
        if j_hi < self.stft_next {
            return;
        }
        let rows: Vec<Spectra> = (self.stft_next..=j_hi)
            .map(|j| spectra(&mut self.win, buf, j))
            .collect();
        self.spec.append(self.stft_next, rows);
        self.stft_next = j_hi + 1;
    }
}

fn spectra(win: &mut Window, buf: &dyn Baseband, j: i64) -> Spectra {
    let seg = win.at(buf, j * HOP, NS);
    Spectra {
        power: core::array::from_fn(|k| seg[k].norm_sqr() as f32),
    }
}

/// Rows XARA's detector kept: `ROWS * 40` (up to twice that).
const KEEP_ROWS: usize = ROWS as usize * 40;

/// How far back the search reads: the longest format's symbols, plus the
/// rows a hold (2) can delay a detection by.
const READ_ROWS: usize = ROWS as usize * (MAX_NSYM - 2) + 4;

const MAX_NSYM: usize = {
    let mut m = 0;
    let mut i = 0;
    while i < Fmt::ALL.len() {
        let n = Fmt::ALL[i].params().nsym as usize;
        if n > m {
            m = n;
        }
        i += 1;
    }
    m
};

/// The control search's spectrum rows. XARA kept a frame's worth more
/// than it read (and the whole batch at once). ShackBox port: the rows
/// are searched as each is made, so only the last [`READ_ROWS`] are held;
/// the range XARA's track would have held (its `base`, by its trimming
/// rule) is still counted, so the search covers the same rows and a read
/// below that base still finds nothing.
struct Rows {
    win: Window,
    held: Track<Spectra>,
    /// XARA's track range.
    base: i64,
    end: i64,
    stft_next: i64,
}

impl Rows {
    fn new() -> Self {
        Self {
            win: Window::new(NFFT),
            held: Track::exact(READ_ROWS),
            base: 0,
            end: 0,
            stft_next: 0,
        }
    }

    fn at(&self, i: i64) -> &Spectra {
        if i < self.base {
            // XARA's track had dropped it.
            return self.held.at(i64::MIN);
        }
        self.held.at(i)
    }

    /// The rows still to make (`m0..m0 + n`), counted into XARA's range.
    fn plan(&mut self, buf: &dyn Baseband) -> (i64, usize) {
        let j_hi = (buf.end() - NS as i64).div_euclid(HOP);
        self.stft_next = self.stft_next.max((buf.base() + HOP - 1).div_euclid(HOP));
        if j_hi < self.stft_next {
            return (self.stft_next, 0);
        }
        let m0 = self.stft_next;
        let n = (j_hi + 1 - m0) as usize;
        if m0 != self.end {
            self.base = m0;
        }
        self.end = m0 + n as i64;
        if (self.end - self.base) as usize > 2 * KEEP_ROWS {
            self.base = self.end - KEEP_ROWS as i64;
        }
        self.stft_next = j_hi + 1;
        (m0, n)
    }

    fn make(&mut self, buf: &dyn Baseband, j: i64) {
        let r = spectra(&mut self.win, buf, j);
        self.held.append(j, [r]);
    }
}

pub struct CtrlDetector {
    bw: Bandwidth,
    tabs: Vec<Table>,
    rows: Rows,
    search_next: [Option<i64>; 3],
    holds: [Hold<Held>; 3],
}

impl CtrlDetector {
    pub fn new(bw: Bandwidth, entries: &[CtrlEntry]) -> Self {
        let mut d = Self {
            bw,
            tabs: Vec::new(),
            rows: Rows::new(),
            search_next: [None; 3],
            holds: Fmt::ALL.map(|f| Hold::new(2, 4 * (f.params().nsym as i64 - 1))),
        };
        d.set_entries(entries);
        d
    }

    pub fn set_entries(&mut self, entries: &[CtrlEntry]) {
        let old = core::mem::take(&mut self.tabs);
        self.tabs = Fmt::ALL
            .iter()
            .map(|&f| {
                let fm = f.params();
                let mut seen: Vec<(u32, Vec<Vec<usize>>)> = Vec::new();
                let mut list = Vec::new();
                let mut sorted: Vec<&CtrlEntry> = entries.iter().filter(|e| e.fmt == f).collect();
                sorted.sort_by_key(|e| e.code);
                for e in sorted {
                    let tones: Vec<Vec<usize>> = e
                        .codeword
                        .iter()
                        .map(|s| {
                            let mut v: Vec<usize> = s.iter().map(|&k| k as usize).collect();
                            v.sort_unstable();
                            v
                        })
                        .collect();
                    if seen
                        .iter()
                        .any(|(c, seen_tones)| *c == e.code && *seen_tones == tones)
                    {
                        continue;
                    }
                    seen.push((e.code, tones.clone()));
                    let comb0 = family_comb(family(e.code, self.bw)).1 as usize;
                    let blocks: Vec<Vec<usize>> = tones
                        .iter()
                        .map(|s| {
                            s.iter()
                                .map(|&k| comb0 + COMB_TONES * ((k - comb0) / COMB_TONES))
                                .collect()
                        })
                        .collect();
                    let cells = (0..tones.len())
                        .flat_map(|k| (0..tones[k].len()).map(move |i| (k, i)))
                        .map(|(k, i)| (k, 2 * tones[k][i] as i64, 2 * blocks[k][i] as i64))
                        .collect();
                    list.push(Entry {
                        code: e.code,
                        tag: e.tag,
                        tones,
                        blocks,
                        cells,
                    });
                }
                Table {
                    symbols: fm.nsym as usize - 1,
                    tones: fm.ntones,
                    min_hits: fm.min_hits as usize,
                    entries: list,
                }
            })
            .collect();
        for (f, tb) in old.iter().enumerate() {
            let new = &self.tabs[f].entries;
            self.holds[f].retain(|x| {
                let e = &tb.entries[x.entry];
                match new
                    .iter()
                    .position(|n| n.code == e.code && n.tones == e.tones)
                {
                    Some(i) => {
                        x.entry = i;
                        true
                    }
                    None => false,
                }
            });
        }
    }

    pub fn start_at(&mut self, start: i64) {
        self.rows.stft_next = start.div_euclid(HOP);
        self.search_next = [None; 3];
    }

    /// XARA made every new row, then searched each format over its rows in
    /// turn and reported the detections format by format. Here each format
    /// is searched up to each row as it is made (a search at row j reads
    /// no row after j); the detections come out in XARA's order.
    pub fn step(&mut self, buf: &dyn Baseband, linked: bool) -> Vec<CtrlDetection> {
        let (m0, n) = self.rows.plan(buf);
        let hi = self.rows.end - 1;
        let mut lo = [None; 3];
        for fmt in Fmt::ALL {
            let f = fmt.index();
            let tb = &self.tabs[f];
            if tb.entries.is_empty() {
                continue;
            }
            let lo_ok = self.rows.base + ROWS * (tb.symbols as i64 - 1);
            let l = self.search_next[f].unwrap_or(lo_ok).max(lo_ok);
            if hi >= l {
                lo[f] = Some(l);
                self.search_next[f] = Some(hi + 1);
            }
        }
        let mut found: [Vec<CtrlDetection>; 3] = Default::default();
        // Rows made before this step first (only after start_at).
        for fmt in Fmt::ALL {
            if let Some(l) = lo[fmt.index()] {
                for j in l..m0.min(hi + 1) {
                    self.search(fmt, j, linked, &mut found);
                }
            }
        }
        for j in m0..m0 + n as i64 {
            self.rows.make(buf, j);
            for fmt in Fmt::ALL {
                if lo[fmt.index()].is_some_and(|l| j >= l) {
                    self.search(fmt, j, linked, &mut found);
                }
            }
        }
        found.into_iter().flatten().collect()
    }

    fn search(&mut self, fmt: Fmt, j: i64, linked: bool, found: &mut [Vec<CtrlDetection>; 3]) {
        let max_offset = if linked { 3 } else { 10 };
        let f = fmt.index();
        let tb = &self.tabs[f];
        let rows: Vec<&Spectra> = (0..tb.symbols)
            .map(|k| self.rows.at(j - ROWS * (tb.symbols - 1 - k) as i64))
            .collect();
        let mut best: Option<(f64, Held)> = None;
        for offset in -max_offset..=max_offset {
            for (index, e) in tb.entries.iter().enumerate() {
                if !enough_hits(&rows, tb, offset, e) {
                    continue;
                }
                let (sc, hits, _) = score(&self.rows, tb, j, offset, e);
                if hits >= tb.min_hits && sc >= MIN_SCORE && best.is_none_or(|b| sc > b.0) {
                    best = Some((
                        sc,
                        Held {
                            offset,
                            entry: index,
                            hits,
                        },
                    ));
                }
            }
        }
        if let Some(e) = self.holds[f].offer(j, best.filter(|b| b.0 > 0.0)) {
            let d = self.emit(fmt, e);
            if let Some(v) = found.get_mut(f) {
                v.push(d);
            }
        }
    }

    fn emit(&self, f: Fmt, held: (i64, f64, Held)) -> CtrlDetection {
        detection(&self.rows, &self.tabs[f.index()], f, held)
    }
}

/// Spectrum rows by position.
trait RowsAt {
    fn row(&self, i: i64) -> &Spectra;
}

impl RowsAt for Rows {
    fn row(&self, i: i64) -> &Spectra {
        self.at(i)
    }
}

impl RowsAt for Track<Spectra> {
    fn row(&self, i: i64) -> &Spectra {
        self.at(i)
    }
}

fn detection(rows: &impl RowsAt, tb: &Table, f: Fmt, (j, _, x): (i64, f64, Held)) -> CtrlDetection {
    let (offset, e) = (x.offset, &tb.entries[x.entry]);
    let y: Vec<f64> = (offset - 1..=offset + 1)
        .map(|trial| score(rows, tb, j, trial, e).2)
        .collect();
    let den = y[0] - 2.0 * y[1] + y[2];
    let dlt = if den < 0.0 {
        0.5 * (y[0] - y[2]) / den
    } else {
        0.0
    };
    let df = (offset as f64 + dlt.clamp(-0.5, 0.5)) * HB_HZ;
    let mut ratio = 0.0;
    for k in 0..tb.symbols {
        let row = rows.row(j - ROWS * (tb.symbols - 1 - k) as i64);
        for i in 0..tb.tones {
            let et = f64::from(row.power[clamp_bin(2 * e.tones[k][i] as i64 + offset, NFFT)]);
            let bs = f64::from(row.comb_sum(clamp_bin(2 * e.blocks[k][i] as i64 + offset, NBLK)));
            ratio += et / ((bs - et) / f64::from(COMB - 1) + 1e-30);
        }
    }
    ratio /= (tb.symbols * tb.tones) as f64;
    let snr = 10.0 * ratio.max(1e-12).flog10()
        + 10.0 * (tb.tones as f64).flog10()
        + 10.0 * 0.5f64.flog10()
        - REF_2500_DB;
    CtrlDetection {
        code: e.code,
        fmt: f,
        hits: x.hits,
        tag: e.tag,
        t_end: j * HOP + NS as i64,
        df_hz: df,
        snr,
        snr_norm: snr - (SNR_REF_DB - f64::from(f.params().k_db)),
    }
}

fn enough_hits(rows: &[&Spectra], tb: &Table, offset: i64, e: &Entry) -> bool {
    let mut misses = (tb.symbols * tb.tones).saturating_sub(tb.min_hits);
    for &(k, t2, b2) in &e.cells {
        let row = rows[k];
        let v = row.power[clamp_bin(t2 + offset, NFFT)];
        if !(row.at_comb_max(clamp_bin(b2 + offset, NBLK), v) && v > 1e-9) {
            if misses == 0 {
                return false;
            }
            misses -= 1;
        }
    }
    true
}

fn score(spec: &impl RowsAt, tb: &Table, j: i64, offset: i64, e: &Entry) -> (f64, usize, f64) {
    let (mut q, mut hits, mut en) = (0.0, 0, 0.0);
    for k in 0..tb.symbols {
        let row = spec.row(j - ROWS * (tb.symbols - 1 - k) as i64);
        for i in 0..tb.tones {
            let ht = clamp_bin(2 * e.tones[k][i] as i64 + offset, NFFT);
            let hb = clamp_bin(2 * e.blocks[k][i] as i64 + offset, NBLK);
            let v = row.power[ht];
            q += f64::from(v / (row.comb_sum(hb) + 1e-30));
            if v > 1e-9 && row.at_comb_max(hb, v) {
                hits += 1;
            }
            en += f64::from(v);
        }
    }
    (q / (tb.symbols * tb.tones) as f64, hits, en)
}

pub fn rx_entries(cb: &crate::hf::ctrl::Codebook, tag: usize) -> Vec<CtrlEntry> {
    Fmt::ALL
        .into_iter()
        .flat_map(|fmt| {
            (1..=crate::hf::ctrl::NUM_CODES as u32).map(move |code| CtrlEntry {
                code,
                fmt,
                tag,
                codeword: cb.rx(fmt, code).clone(),
            })
        })
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::call::call_hash;
    use crate::hf::ctrl::{Codebook, Role, leadin_grids, leadin_symbols, synth};
    use crate::hf::rx::frontend::FrontEnd;
    use num_complex::Complex64;

    #[test]
    fn comb_taken_when_read_is_xaras_stored_comb_to_the_bit() {
        let mut seed = 3u32;
        let mut rnd = move || {
            seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12_345);
            seed >> 8
        };
        // Odd values too: NaN, zeros of both signs, infinity, ties.
        let odd = [f32::NAN, 0.0, -0.0, f32::INFINITY, 1.0, 1e-10];
        let mut tried = 0;
        for n in 0..300 {
            let mut v = || {
                let r = rnd();
                if n % 3 == 0 && r % 7 == 0 {
                    odd[r as usize % odd.len()]
                } else {
                    (r % 64) as f32 / 16.0
                }
            };
            let row = Spectra {
                power: core::array::from_fn(|_| v()),
            };
            for h in 0..NBLK {
                // XARA's: summed once as the row was made, then kept.
                let (sum, max) = (0..COMB_TONES)
                    .map(|i| row.power[h + 2 * i])
                    .fold((0.0f32, f32::NEG_INFINITY), |(su, mx), v| {
                        (su + v, mx.max(v))
                    });
                assert_eq!(sum.to_bits(), row.comb_sum(h).to_bits(), "{h}");
                for x in row.power.iter().copied().chain(odd).chain([max, sum, v()]) {
                    assert_eq!(
                        x >= max && x > 1e-9,
                        x > 1e-9 && row.at_comb_max(h, x),
                        "{h} {x} {max}"
                    );
                    tried += 1;
                }
            }
        }
        assert!(tried > 1_000_000);
    }

    /// XARA's search: every new row made and kept (`Stft`), then each
    /// format searched over its rows in turn.
    struct Batch {
        stft: Stft,
        search_next: [Option<i64>; 3],
        holds: [Hold<Held>; 3],
    }

    impl Batch {
        fn new() -> Self {
            Self {
                stft: Stft::new(KEEP_ROWS),
                search_next: [None; 3],
                holds: Fmt::ALL.map(|f| Hold::new(2, 4 * (f.params().nsym as i64 - 1))),
            }
        }

        fn start_at(&mut self, start: i64) {
            self.stft.start_at(start);
            self.search_next = [None; 3];
        }

        fn step(&mut self, tabs: &[Table], buf: &dyn Baseband, linked: bool) -> Vec<CtrlDetection> {
            self.stft.update(buf);
            let max_offset = if linked { 3 } else { 10 };
            let mut found = Vec::new();
            for fmt in Fmt::ALL {
                let f = fmt.index();
                let tb = &tabs[f];
                if tb.entries.is_empty() {
                    continue;
                }
                let lo_ok = self.stft.spec.base + ROWS * (tb.symbols as i64 - 1);
                let hi = self.stft.spec.end() - 1;
                let lo = self.search_next[f].unwrap_or(lo_ok).max(lo_ok);
                if hi < lo {
                    continue;
                }
                for j in lo..=hi {
                    let rows: Vec<&Spectra> = (0..tb.symbols)
                        .map(|k| self.stft.spec.at(j - ROWS * (tb.symbols - 1 - k) as i64))
                        .collect();
                    let mut best: Option<(f64, Held)> = None;
                    for offset in -max_offset..=max_offset {
                        for (index, e) in tb.entries.iter().enumerate() {
                            if !enough_hits(&rows, tb, offset, e) {
                                continue;
                            }
                            let (sc, hits, _) = score(&self.stft.spec, tb, j, offset, e);
                            if hits >= tb.min_hits
                                && sc >= MIN_SCORE
                                && best.is_none_or(|b| sc > b.0)
                            {
                                best = Some((
                                    sc,
                                    Held {
                                        offset,
                                        entry: index,
                                        hits,
                                    },
                                ));
                            }
                        }
                    }
                    if let Some(e) = self.holds[f].offer(j, best.filter(|b| b.0 > 0.0)) {
                        found.push((fmt, e));
                    }
                }
                self.search_next[f] = Some(hi + 1);
            }
            found
                .into_iter()
                .map(|(f, e)| detection(&self.stft.spec, &tabs[f.index()], f, e))
                .collect()
        }
    }

    #[test]
    fn row_by_row_search_finds_what_xaras_batch_search_found() {
        let mut seed = 7u32;
        let mut rnd = move || {
            seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12_345);
            f64::from(seed >> 8) / f64::from(1u32 << 24) - 0.5
        };
        let grids = leadin_grids();
        let mut total = 0;
        for bw in Bandwidth::ALL {
            let mut cb = Codebook::new(
                call_hash(b"N1CALL"),
                [call_hash(b"N2CALL"), 0, 0, 0, 0],
                Role::Caller,
                bw,
            );
            cb.set_connect_codes(call_hash(b"N2CALL"), Role::Caller);
            let entries = rx_entries(&cb, 0);
            let mut x = vec![0.0; 30000];
            let frames = [
                (Fmt::F0, 1),
                (Fmt::F1, 7),
                (Fmt::F2, 49),
                (Fmt::F0, 12),
                (Fmt::F2, 5),
                (Fmt::F1, 3),
            ];
            for (fmt, code) in frames.into_iter().cycle().take(5 * frames.len()) {
                let lead = &grids[fmt.index()][..leadin_symbols(fmt, code, 0) as usize];
                let y = synth(lead, cb.rx(fmt, code));
                let rms = (y.iter().map(|v| v * v).sum::<f64>() / y.len() as f64).sqrt();
                x.extend(y.iter().map(|v| 0.12 * v / (rms + 1e-12)));
                x.extend(vec![0.0; 20000]);
            }
            let x: Vec<f64> = x.iter().map(|v| v + 0.01 * rnd()).collect();
            let mut new = CtrlDetector::new(bw, &entries);
            let mut old = Batch::new();
            let mut fe = FrontEnd::new();
            let mut buf: Track<Complex64> = Track::exact(72000);
            // Chunks from 10 ms to 4 s (more rows than XARA's track kept, so
            // it cut them back), a gap in the stream, linked and not, and
            // a restart.
            let sizes = [480, 4800, 960, 9600, 2400, 25_000, 4800, 1920];
            let (mut at, mut i, mut gap) = (0, 0usize, 0i64);
            while at < x.len() {
                let n = match i {
                    60 => 200_000,
                    100 => 100_000,
                    _ => sizes[i % sizes.len()],
                }
                .min(x.len() - at);
                let (m0, b3) = fe.process(&x[at..at + n]);
                let w = -2.0 * core::f64::consts::PI * 12.0 / FS3;
                let v: Vec<Complex64> = b3
                    .iter()
                    .enumerate()
                    .map(|(k, &b)| b * Complex64::from_polar(1.0, w * (m0 + k as i64) as f64))
                    .collect();
                if i == 140 {
                    gap = 3000;
                }
                if !v.is_empty() {
                    buf.append(m0 + gap, v);
                }
                if i == 180 {
                    let start = buf.base().max(buf.end() - 40 * 128);
                    new.start_at(start);
                    old.start_at(start);
                }
                let linked = i % 3 == 1;
                let a = new.step(&buf, linked);
                let b = old.step(&new.tabs, &buf, linked);
                assert_eq!(format!("{a:?}"), format!("{b:?}"), "{bw:?} chunk {i}");
                total += a.len();
                at += n;
                i += 1;
            }
        }
        assert!(total >= 40, "only {total} detections");
    }
}
