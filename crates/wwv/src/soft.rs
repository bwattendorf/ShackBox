//! Reading the minute from weak seconds: the choice is made on the whole
//! frame, over several minutes, never on one second at a time.
//!
//! Each received second leaves three small numbers ([`Ev`]): how much more
//! likely (natural log, sixteenths) its 30..200 ms, 200..500 ms and
//! 500..800 ms parts had the subcarrier on than off. A hole has none of
//! them on, a 0 the first, a 1 the first two, a marker all three. The top
//! of the minute is the place where the hole, the markers and the reserved
//! zeros fit best; the time is the minute of the day whose bits, counted
//! back minute by minute, fit best. An answer is given only when it beats
//! the next best by a clear margin.

use crate::code::{
    self, doy_to_date, is_leap, structure_score, Field, Sym, TimeCode, FRAME_LEN, MARKERS,
    RESERVED, STRUCT_SLOTS,
};

/// Minutes remembered.
pub const ROWS: usize = 8;
/// Seconds remembered.
pub const HIST: usize = ROWS * FRAME_LEN;
/// One nat in an [`Ev`]'s numbers.
pub const NAT: i32 = 16;

/// How far the top of the minute must beat every other place.
const SYNC_MARGIN: i32 = 10 * NAT;
/// How far the minute, the day and the year must beat every other value.
const VALUE_MARGIN: i32 = 7 * NAT;
/// How sure each single flag must be.
const FLAG_MARGIN: i32 = 4 * NAT;

/// One second's evidence.
#[derive(Clone, Copy, Default)]
pub struct Ev {
    pub a: i8,
    pub b: i8,
    pub c: i8,
}

/// The last [`HIST`] seconds' evidence, newest first by `back`.
pub struct Hist {
    ev: [Ev; HIST],
    at: usize,
    n: usize,
}

impl Default for Hist {
    fn default() -> Self {
        Self::new()
    }
}

impl Hist {
    pub const fn new() -> Self {
        Hist {
            ev: [Ev { a: 0, b: 0, c: 0 }; HIST],
            at: 0,
            n: 0,
        }
    }

    pub fn clear(&mut self) {
        *self = Hist::new();
    }

    pub fn push(&mut self, e: Ev) {
        self.ev[self.at] = e;
        self.at = (self.at + 1) % HIST;
        self.n = (self.n + 1).min(HIST);
    }

    /// The second `back` seconds before the newest; nothing known beyond
    /// what was heard.
    fn back(&self, back: usize) -> Ev {
        if back >= self.n {
            return Ev::default();
        }
        self.ev[(self.at + HIST - 1 - back) % HIST]
    }

    /// Which second of the minute the newest one is, when that is clear.
    pub fn second(&self) -> Option<usize> {
        if self.n < FRAME_LEN {
            return None;
        }
        // Sums by place, so that the 60 tries are 60 sums each.
        let mut a = [0i32; FRAME_LEN];
        let mut b = [0i32; FRAME_LEN];
        let mut c = [0i32; FRAME_LEN];
        for k in 0..self.n {
            let e = self.back(k);
            a[k % FRAME_LEN] += e.a as i32;
            b[k % FRAME_LEN] += e.b as i32;
            c[k % FRAME_LEN] += e.c as i32;
        }
        let (mut best, mut next, mut which) = (i32::MIN, i32::MIN, 0);
        for s in 0..FRAME_LEN {
            // place p back is second s - p
            let p = |sec: usize| (s + FRAME_LEN - sec) % FRAME_LEN;
            let mut v = -a[p(0)] - b[p(0)];
            for &m in &MARKERS {
                v += c[p(m)] + b[p(m)];
            }
            for &r in &RESERVED {
                v -= b[p(r)];
            }
            if v > best {
                next = best;
                best = v;
                which = s;
            } else if v > next {
                next = v;
            }
        }
        (best - next >= SYNC_MARGIN).then_some(which)
    }

    /// Bit `sec` of the frame `row` minutes back; the newest second is 59.
    fn bit(&self, row: usize, sec: usize) -> i32 {
        self.back(row * FRAME_LEN + FRAME_LEN - 1 - sec).b as i32
    }

    /// How well the field reads as `v` in that row.
    fn fits(&self, row: usize, field: Field, v: u16) -> i32 {
        let mut left = v;
        let mut s = 0;
        for &(sec, w) in field.iter().rev() {
            if left >= w {
                left -= w;
                s += self.bit(row, sec);
            }
        }
        s
    }

    /// The time of the frame whose second 59 is the newest second.
    pub fn read(&self) -> Option<TimeCode> {
        let rows = self.n.div_ceil(FRAME_LEN);
        // The minute of the day: each row one minute earlier.
        let mut mu = [[0i32; 10]; ROWS];
        let mut mt = [[0i32; 6]; ROWS];
        let mut hu = [[0i32; 10]; ROWS];
        let mut ht = [[0i32; 3]; ROWS];
        for k in 0..rows {
            for (v, x) in mu[k].iter_mut().enumerate() {
                *x = self.fits(k, code::MIN_UNITS, v as u16);
            }
            for (v, x) in mt[k].iter_mut().enumerate() {
                *x = self.fits(k, code::MIN_TENS, v as u16 * 10);
            }
            for (v, x) in hu[k].iter_mut().enumerate() {
                *x = self.fits(k, code::HOUR_UNITS, v as u16);
            }
            for (v, x) in ht[k].iter_mut().enumerate() {
                *x = self.fits(k, code::HOUR_TENS, v as u16 * 10);
            }
        }
        let now = pick(0, 1440, VALUE_MARGIN, |m| {
            let mut s = 0;
            for k in 0..rows {
                let t = (m + 1440 - k) % 1440;
                let (h, mi) = (t / 60, t % 60);
                s += mu[k][mi % 10] + mt[k][mi / 10] + hu[k][h % 10] + ht[k][h / 10];
            }
            s
        })?;
        // The date and the flags: the rows of this same day.
        let day_rows = rows.min(now + 1);
        let sum = |sec: usize| (0..day_rows).map(|k| self.bit(k, sec)).sum::<i32>();
        let all = |field: Field, v: u16| (0..day_rows).map(|k| self.fits(k, field, v)).sum::<i32>();
        let yy = pick(0, 100, VALUE_MARGIN, |y| {
            all(code::YEAR_UNITS, y as u16 % 10) + all(code::YEAR_TENS, y as u16 / 10 * 10)
        })?;
        let year = 2000 + yy as u16;
        let days = if is_leap(year) { 366 } else { 365 };
        let doy = pick(1, days + 1, VALUE_MARGIN, |d| {
            let d = d as u16;
            all(code::DOY_UNITS, d % 10)
                + all(code::DOY_TENS, d / 10 % 10 * 10)
                + all(code::DOY_HUNDREDS, d / 100 * 100)
        })? as u16;
        let ut1 = pick(0, 8, FLAG_MARGIN, |v| all(code::UT1_MAG, v as u16))?;
        let flag = |sec: usize| {
            let v = sum(sec);
            (v.abs() >= FLAG_MARGIN).then_some(v > 0)
        };
        let (month, day) = doy_to_date(year, doy)?;

        // The fixed seconds as they were read, for the confidence figure.
        let mut syms = [Sym::Unknown; FRAME_LEN];
        for (sec, s) in syms.iter_mut().enumerate() {
            let (mut a, mut b, mut c) = (0i32, 0i32, 0i32);
            for k in 0..rows {
                let e = self.back(k * FRAME_LEN + FRAME_LEN - 1 - sec);
                a += e.a as i32;
                b += e.b as i32;
                c += e.c as i32;
            }
            *s = match (a > 0, b > 0, c > 0) {
                (false, false, false) => Sym::Hole,
                (true, false, false) => Sym::Zero,
                (true, true, false) => Sym::One,
                (true, true, true) => Sym::Marker,
                _ => Sym::Unknown,
            };
        }
        Some(TimeCode {
            year,
            day_of_year: doy,
            month,
            day,
            hour: (now / 60) as u8,
            minute: (now % 60) as u8,
            dst1: flag(code::DST1_BIT)?,
            dst2: flag(code::DST2_BIT)?,
            leap_warning: flag(code::LEAP_BIT)?,
            ut1_positive: flag(code::UT1_SIGN_BIT)?,
            ut1_dsec: ut1 as u8,
            confidence: (structure_score(&syms) as u32 * 100 / STRUCT_SLOTS as u32) as u8,
        })
    }
}

/// The value from `lo` up to `hi` that scores best, if it beats the next
/// best by `margin`.
fn pick(lo: usize, hi: usize, margin: i32, score: impl Fn(usize) -> i32) -> Option<usize> {
    let (mut best, mut next, mut which) = (i32::MIN / 2, i32::MIN / 2, lo);
    for v in lo..hi {
        let s = score(v);
        if s > best {
            next = best;
            best = s;
            which = v;
        } else if s > next {
            next = s;
        }
    }
    (best - next >= margin).then_some(which)
}
