use crate::constellation::take_bits;
use crate::fft::{Fft, FftPlanner};
use crate::fx::F64Ext;
use crate::prelude::*;
use crate::sync::LazyLock;
use core::f64::consts::PI;
use num_complex::Complex64;

pub const NFFT: usize = 1024;
pub const NCP: usize = 128;
pub const NWIN: usize = 32;
pub const FS: f64 = 48000.0;
pub const BIN_HZ: f64 = FS / NFFT as f64;
pub const SYM_RATIO: f64 = (NFFT + NCP) as f64 / NFFT as f64;

pub fn fall(n: usize) -> Vec<f64> {
    (1..=n)
        .map(|k| 0.5 * (1.0 + ((k as f64 - 0.5) * PI / n as f64).fcos()))
        .collect()
}

static IFFT: LazyLock<Arc<Fft>> = LazyLock::new(|| FftPlanner::new().plan_fft_inverse(NFFT));

pub(crate) fn synth<'a>(
    first: usize,
    rows: impl ExactSizeIterator<Item = &'a [Complex64]>,
    scale: f64,
) -> Vec<f64> {
    let mut s = Synth::new(first, rows.len(), scale);
    let mut out = Vec::with_capacity(rows.len() * (NFFT + NCP));
    for row in rows {
        s.row(row, &mut out);
    }
    out
}

/// XARA's OFDM synthesis a row at a time (ShackBox port, see
/// [`crate::stream`]): each row's samples, its cross-fade with the row
/// before and the final fade are worked out as [`synth`] always did.
pub(crate) struct Synth {
    first: usize,
    scale: f64,
    rows_left: usize,
    fall: Vec<f64>,
    saved: [f64; NWIN],
    buf: Vec<Complex64>,
    scratch: Vec<Complex64>,
}

impl Synth {
    /// For `rows` rows in all.
    pub fn new(first: usize, rows: usize, scale: f64) -> Self {
        Self {
            first,
            scale,
            rows_left: rows,
            fall: fall(NWIN),
            saved: [0.0; NWIN],
            buf: vec![Complex64::default(); NFFT],
            scratch: vec![Complex64::default(); IFFT.get_inplace_scratch_len()],
        }
    }

    /// Appends the next row's NFFT + NCP samples to `out`.
    pub fn row(&mut self, row: &[Complex64], out: &mut Vec<f64>) {
        self.buf.fill(Complex64::default());
        // ShackBox port: a row past the last bin is cut (XARA panicked).
        let end = (self.first + row.len()).min(NFFT);
        if let (Some(dst), Some(src)) = (
            self.buf.get_mut(self.first..end),
            row.get(..end.saturating_sub(self.first)),
        ) {
            dst.copy_from_slice(src);
        }
        IFFT.process_with_scratch(&mut self.buf, &mut self.scratch);
        let start = out.len();
        let scale = self.scale;
        out.extend(
            self.buf[NFFT - NCP..]
                .iter()
                .chain(&self.buf)
                .map(|z| 2.0 * z.re * scale),
        );
        let piece = &mut out[start..];
        for (k, v) in piece.iter_mut().enumerate().take(NWIN) {
            *v = self.fall[NWIN - 1 - k] * *v + self.fall[k] * self.saved[k];
        }
        self.saved.copy_from_slice(&piece[NCP..NCP + NWIN]);
        self.rows_left = self.rows_left.saturating_sub(1);
        if self.rows_left == 0
            && let Some(tail) = out.len().checked_sub(NWIN)
        {
            for (v, f) in out[tail..].iter_mut().zip(&self.fall) {
                *v *= f;
            }
        }
    }
}

pub(crate) struct Layout<'a> {
    pub spf: usize,
    pub bps: u32,
    pub n: usize,
    pub qam: bool,
    pub cst: &'a [Complex64],
    pub map: &'a [Vec<bool>],
}

impl Layout<'_> {
    pub fn cells(
        &self,
        bins: impl Iterator<Item = usize>,
        pilot: impl Fn(usize, usize) -> bool,
        tx: &[u8],
        mut put: impl FnMut(usize, usize, usize, Complex64),
    ) {
        let one = Complex64::new(1.0, 0.0);
        let mut ptr = 0;
        for (bi, b) in bins.enumerate() {
            let mut cell = one;
            for s in 2..=self.spf {
                let marker = self.map[bi][s - 2];
                if self.qam {
                    cell = if pilot(b, s) {
                        one
                    } else if marker {
                        if cell.norm() > 0.0 {
                            cell / cell.norm()
                        } else {
                            one
                        }
                    } else {
                        self.cst[take_bits(tx, &mut ptr, self.bps)]
                    };
                } else if s > 2 {
                    if marker {
                        cell /= cell.norm();
                    } else {
                        cell *= self.cst[take_bits(tx, &mut ptr, self.bps)];
                    }
                }
                put(bi, b, s - 2, cell);
            }
        }
        debug_assert_eq!(ptr, self.n);
    }
}
