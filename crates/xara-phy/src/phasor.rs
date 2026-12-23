//! Phasor tables kept as their phase indices (ShackBox port).
//!
//! XARA kept each scrambling phasor as a `Complex64` (16 bytes). Every one
//! of them is `unit(d)` for a one-byte phase index `d`, so the port keeps
//! the byte and looks the value up in a 256-entry table made with the same
//! expression: the values handed out are bit-for-bit XARA's, at a
//! sixteenth of the memory (HF: 1.0 MB became 64 kB; FM: 411 kB a key
//! became 26 kB).
use crate::prelude::*;
use num_complex::Complex64;

/// `rows` rows of `width` phasors each.
pub struct Phasors {
    idx: Vec<u8>,
    width: usize,
    unit: Vec<Complex64>,
}

impl Phasors {
    /// `unit` gives the phasor of each phase index.
    pub fn new<const N: usize>(rows: &[[u8; N]], unit: impl Fn(u8) -> Complex64) -> Self {
        Self {
            idx: rows.iter().flat_map(|r| r.iter().copied()).collect(),
            width: N,
            unit: (0..=255u8).map(unit).collect(),
        }
    }

    pub fn rows(&self) -> usize {
        self.idx.len().checked_div(self.width).unwrap_or(0)
    }

    pub fn width(&self) -> usize {
        self.width
    }

    /// Row `row`, column `k`; zero outside the table.
    pub fn at(&self, row: usize, k: usize) -> Complex64 {
        if k >= self.width {
            return Complex64::default();
        }
        self.idx
            .get(row * self.width + k)
            .and_then(|&d| self.unit.get(usize::from(d)))
            .copied()
            .unwrap_or_default()
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use core::f64::consts::PI;

    #[test]
    fn values_are_the_unit_of_each_index_and_zero_outside() {
        let rows = [[0u8, 5, 200], [127, 128, 255]];
        let unit = |d: u8| Complex64::from_polar(1.0, 2.0 * PI * f64::from(d) / 128.0);
        let p = Phasors::new(&rows, unit);
        assert_eq!((p.rows(), p.width()), (2, 3));
        for (r, row) in rows.iter().enumerate() {
            for (k, &d) in row.iter().enumerate() {
                let (a, b) = (p.at(r, k), unit(d));
                assert_eq!(
                    (a.re.to_bits(), a.im.to_bits()),
                    (b.re.to_bits(), b.im.to_bits())
                );
            }
        }
        assert_eq!(p.at(2, 0), Complex64::default());
        assert_eq!(p.at(0, 3), Complex64::default());
    }
}
