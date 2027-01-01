//! The frame and the noise the tests share (not the crate's own tables).
#![allow(dead_code)]

pub const HOLE: u8 = 0;
pub const ZERO: u8 = 1;
pub const ONE: u8 = 2;
pub const MARK: u8 = 3;

/// Build the 60 per-second symbols of a WWV frame from the field values,
/// independently of the crate's decoder (SP 432 Table 3.13).
#[allow(clippy::too_many_arguments)]
pub fn symbols(
    yy: u16, // two-digit year (year - 2000)
    doy: u16,
    hour: u16,
    minute: u16,
    dst1: bool,
    dst2: bool,
    leap: bool,
    ut1_pos: bool,
    ut1_dsec: u16,
) -> [u8; 60] {
    let mut f = [ZERO; 60];
    f[0] = HOLE;
    for &m in &[9usize, 19, 29, 39, 49, 59] {
        f[m] = MARK;
    }
    // Set the One bits of a BCD field given (second, weight) pairs.
    let put = |f: &mut [u8; 60], pairs: &[(usize, u16)], mut v: u16| {
        let mut p = pairs.to_vec();
        p.sort_by_key(|&(_, w)| core::cmp::Reverse(w)); // most significant first
        for (sec, w) in p {
            if v >= w {
                f[sec] = ONE;
                v -= w;
            }
        }
    };
    put(&mut f, &[(4, 1), (5, 2), (6, 4), (7, 8)], yy % 10);
    put(
        &mut f,
        &[(51, 10), (52, 20), (53, 40), (54, 80)],
        (yy / 10) * 10,
    );
    put(&mut f, &[(10, 1), (11, 2), (12, 4), (13, 8)], minute % 10);
    put(&mut f, &[(15, 10), (16, 20), (17, 40)], (minute / 10) * 10);
    put(&mut f, &[(20, 1), (21, 2), (22, 4), (23, 8)], hour % 10);
    put(&mut f, &[(25, 10), (26, 20)], (hour / 10) * 10);
    put(&mut f, &[(30, 1), (31, 2), (32, 4), (33, 8)], doy % 10);
    put(
        &mut f,
        &[(35, 10), (36, 20), (37, 40), (38, 80)],
        (doy / 10 % 10) * 10,
    );
    put(&mut f, &[(40, 100), (41, 200)], (doy / 100) * 100);
    put(&mut f, &[(56, 1), (57, 2), (58, 4)], ut1_dsec);
    if dst1 {
        f[2] = ONE;
    }
    if leap {
        f[3] = ONE;
    }
    if ut1_pos {
        f[50] = ONE;
    }
    if dst2 {
        f[55] = ONE;
    }
    f
}

/// Simple, repeatable Gaussian-ish noise (sum of 12 uniforms).
pub struct Rng(pub u64);
impl Rng {
    pub fn next_u(&mut self) -> f64 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        ((self.0 >> 40) & 0xFFFFFF) as f64 / (0x1000000 as f64)
    }
    pub fn gauss(&mut self) -> f64 {
        let mut s = 0.0;
        for _ in 0..12 {
            s += self.next_u();
        }
        s - 6.0 // mean 0, variance 1
    }
}
