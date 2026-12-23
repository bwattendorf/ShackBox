//! Solar and geomagnetic numbers from NOAA SWPC's public files (formats as
//! published on services.swpc.noaa.gov, read 2026-12-18; see
//! docs/HAMCLOCK_WEB.md): solar flux (SFI), sunspot number, planetary A and
//! K, and the GOES X-ray class. Each reader takes a whole file and returns
//! the newest values in it; [`Solar::merge`] keeps the newer of two.
//!
//! Every value carries the UTC time it is for (seconds since 1970), so the
//! page can say how old it is. A reader returns `None` for a file that is
//! not its kind, is broken, or holds no value it can use. Nothing here
//! fetches anything.

use crate::jscan::{Elems, Members, Val};
use crate::time;

/// A GOES 0.1-0.8 nm X-ray class: `C1.2` is `letter` b'C', `tenths` 12.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Xray {
    pub letter: u8,
    pub tenths: u16,
}

impl Xray {
    /// The class of a flux in W/m^2 given in units of 1e-10 W/m^2 (so
    /// A1.0 = 100, X1.0 = 1,000,000). Classes: A from 1e-8, B 1e-7, C 1e-6,
    /// M 1e-5, X 1e-4 W/m^2; below A1.0 is A0.x; X goes past X9.9.
    pub fn from_e10(v: i64) -> Option<Xray> {
        if v < 0 {
            return None;
        }
        let (letter, unit) = match v {
            1_000_000.. => (b'X', 100_000),
            100_000.. => (b'M', 10_000),
            10_000.. => (b'C', 1_000),
            1_000.. => (b'B', 100),
            _ => (b'A', 10),
        };
        // Tenths of the class, rounded down as the class letters are.
        let t = v / unit;
        Some(Xray {
            letter,
            tenths: u16::try_from(t).unwrap_or(u16::MAX),
        })
    }
}

/// One value and the UTC time it is for.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct At<T> {
    pub v: T,
    pub t: u32,
}

/// What is known. Each field is `None` until a file gave it.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Solar {
    /// 10.7 cm solar flux, tenths of a solar flux unit.
    pub sfi_x10: Option<At<u16>>,
    /// Sunspot number (SWPC's daily estimate).
    pub ssn: Option<At<u16>>,
    /// Planetary A index (daily).
    pub a: Option<At<u16>>,
    /// Planetary K index, hundredths (Kp 2.33 is 233).
    pub kp_x100: Option<At<u16>>,
    /// GOES long-band X-ray class.
    pub xray: Option<At<Xray>>,
}

fn newer<T: Copy>(a: Option<At<T>>, b: Option<At<T>>) -> Option<At<T>> {
    match (a, b) {
        (Some(x), Some(y)) => Some(if y.t >= x.t { y } else { x }),
        (x, None) => x,
        (None, y) => y,
    }
}

fn pick_newest<T: Copy>(best: &mut Option<At<T>>, v: T, t: u32) {
    if best.is_none_or(|b| t >= b.t) {
        *best = Some(At { v, t });
    }
}

impl Solar {
    pub const fn new() -> Self {
        Solar {
            sfi_x10: None,
            ssn: None,
            a: None,
            kp_x100: None,
            xray: None,
        }
    }

    /// Take each of `other`'s values that is newer than (or as new as) ours.
    pub fn merge(&mut self, other: &Solar) {
        self.sfi_x10 = newer(self.sfi_x10, other.sfi_x10);
        self.ssn = newer(self.ssn, other.ssn);
        self.a = newer(self.a, other.a);
        self.kp_x100 = newer(self.kp_x100, other.kp_x100);
        self.xray = newer(self.xray, other.xray);
    }

    pub fn is_empty(&self) -> bool {
        *self == Solar::new()
    }
}

fn u16_of(v: i64) -> Option<u16> {
    u16::try_from(v).ok()
}

/// A header row of strings (older SWPC "products" files are arrays of
/// arrays whose first row names the columns): the column of `name`.
fn column(row: &[u8], name: &[u8]) -> Option<usize> {
    Elems::new(row).position(|v| v == Val::Str(name))
}

/// `products/noaa-planetary-k-index.json`: the newest Kp. Both layouts are
/// read: an array of objects with `time_tag` and `Kp` (2026), and an array
/// of arrays whose first row names the columns (`time_tag`, `Kp`; the
/// older layout, values as strings). A Kp below 0 (missing) is skipped.
pub fn kp_json(text: &[u8]) -> Option<Solar> {
    let mut best = None;
    let mut cols: Option<(usize, usize)> = None;
    let mut it = Elems::new(text);
    for row in it.by_ref() {
        let (tag, kp) = match row {
            Val::Obj(o) => (Members::get(o, b"time_tag"), Members::get(o, b"Kp")),
            Val::Arr(a) => match cols {
                None => {
                    cols = Some((column(a, b"time_tag")?, column(a, b"Kp")?));
                    continue;
                }
                Some((ct, ck)) => (Elems::new(a).nth(ct), Elems::new(a).nth(ck)),
            },
            _ => return None,
        };
        let (Some(t), Some(k)) = (
            tag.and_then(Val::str).and_then(time::parse_tag),
            kp.and_then(|k| k.scaled(2)),
        ) else {
            continue;
        };
        if (0..=900).contains(&k) {
            pick_newest(&mut best, k as u16, t);
        }
    }
    if it.failed {
        return None;
    }
    best.map(|b| Solar {
        kp_x100: Some(b),
        ..Solar::new()
    })
}

/// `json/f107_cm_flux.json`: the newest 10.7 cm flux (objects with
/// `time_tag`, `frequency` 2800 and `flux`).
pub fn f107_json(text: &[u8]) -> Option<Solar> {
    let mut best = None;
    let mut it = Elems::new(text);
    for row in it.by_ref() {
        let Val::Obj(o) = row else { return None };
        if Members::get(o, b"frequency")
            .and_then(|f| f.scaled(0))
            .is_some_and(|f| f != 2800)
        {
            continue;
        }
        let t = Members::get(o, b"time_tag")
            .and_then(Val::str)
            .and_then(time::parse_tag);
        let f = Members::get(o, b"flux")
            .and_then(|f| f.scaled(1))
            .and_then(u16_of);
        if let (Some(t), Some(f)) = (t, f) {
            if f > 0 {
                pick_newest(&mut best, f, t);
            }
        }
    }
    if it.failed {
        return None;
    }
    best.map(|b| Solar {
        sfi_x10: Some(b),
        ..Solar::new()
    })
}

/// `json/goes/primary/xrays-6-hour.json` (and the 1-day / 3-day files):
/// the newest long-band (`energy` "0.1-0.8nm") `flux` as a class.
pub fn xray_json(text: &[u8]) -> Option<Solar> {
    let mut best = None;
    let mut it = Elems::new(text);
    for row in it.by_ref() {
        let Val::Obj(o) = row else { return None };
        if Members::get(o, b"energy") != Some(Val::Str(b"0.1-0.8nm")) {
            continue;
        }
        let t = Members::get(o, b"time_tag")
            .and_then(Val::str)
            .and_then(time::parse_tag);
        let x = Members::get(o, b"flux")
            .and_then(|f| f.scaled(10))
            .and_then(Xray::from_e10);
        if let (Some(t), Some(x)) = (t, x) {
            pick_newest(&mut best, x, t);
        }
    }
    if it.failed {
        return None;
    }
    best.map(|b| Solar {
        xray: Some(b),
        ..Solar::new()
    })
}

/// Splits a text line into fields at white space, and also before a `-`
/// that follows a non-space (SWPC's fixed-width columns run together as
/// `1-1-1-1` when values are missing).
fn fields<'a>(line: &'a [u8], out: &mut [&'a [u8]; 40]) -> usize {
    let mut n = 0;
    let mut start: Option<usize> = None;
    for (i, &c) in line.iter().enumerate() {
        let space = c == b' ' || c == b'\t' || c == b'\r';
        if let Some(s) = start {
            if space || c == b'-' {
                if n < out.len() {
                    out[n] = &line[s..i];
                }
                n += 1;
                start = None;
            }
        }
        if !space && start.is_none() {
            start = Some(i);
        }
    }
    if let Some(s) = start {
        if n < out.len() {
            out[n] = &line[s..];
        }
        n += 1;
    }
    n
}

fn int(f: &[u8]) -> Option<i64> {
    crate::num::scaled(f, 0)
}

/// The UTC time of a data line's leading `YYYY MM DD` fields.
fn line_date(f: &[&[u8]]) -> Option<u32> {
    let y = i32::try_from(int(f.first()?)?).ok()?;
    let m = u32::try_from(int(f.get(1)?)?).ok()?;
    let d = u32::try_from(int(f.get(2)?)?).ok()?;
    time::unix(y, m, d, 0, 0, 0)
}

/// The data lines: not `:` or `#` lines, not blank, and only whole lines
/// (a last line with no newline may be cut short, so it is not read).
fn data_lines(text: &[u8]) -> impl Iterator<Item = &[u8]> {
    let whole = text
        .iter()
        .rposition(|&c| c == b'\n')
        .map_or(&text[..0], |p| &text[..p]);
    whole.split(|&c| c == b'\n').filter(|l| {
        !l.is_empty() && l[0] != b':' && l[0] != b'#' && l.iter().any(|c| !c.is_ascii_whitespace())
    })
}

/// `text/daily-solar-indices.txt`: the newest day's 10.7 cm flux and
/// sunspot number (columns: year, month, day, flux, sunspot number, ...).
/// Negative values (missing) are skipped. `None` if a data line does not
/// start with a date and two numbers.
pub fn daily_solar_txt(text: &[u8]) -> Option<Solar> {
    let mut s = Solar::new();
    for l in data_lines(text) {
        let mut f = [&b""[..]; 40];
        let n = fields(l, &mut f);
        if n < 5 {
            return None;
        }
        let t = line_date(&f)?;
        let flux = int(f[3])?;
        let ssn = int(f[4])?;
        if let Some(v) = u16_of(flux).filter(|v| *v > 0 && *v < 6_000) {
            pick_newest(&mut s.sfi_x10, v * 10, t);
        }
        if let Some(v) = u16_of(ssn) {
            pick_newest(&mut s.ssn, v, t);
        }
    }
    (!s.is_empty()).then_some(s)
}

/// `text/daily-geomagnetic-indices.txt`: the newest planetary A and Kp
/// (columns: year, month, day; Fredericksburg A and 8 K; College A and
/// 8 K; planetary A and 8 Kp, each Kp for the 3 hours from 00, 03, ...
/// UTC, -1 when not yet known). Kp's time is the start of its 3 hours.
pub fn daily_geomag_txt(text: &[u8]) -> Option<Solar> {
    let mut s = Solar::new();
    for l in data_lines(text) {
        let mut f = [&b""[..]; 40];
        if fields(l, &mut f) != 30 {
            return None;
        }
        let t = line_date(&f)?;
        let a = int(f[21])?;
        if let Some(v) = u16_of(a).filter(|v| *v < 1000) {
            pick_newest(&mut s.a, v, t);
        }
        for (i, k) in f[22..30].iter().enumerate() {
            let k = crate::num::scaled(k, 2)?;
            if (0..=900).contains(&k) {
                pick_newest(&mut s.kp_x100, k as u16, t + 3 * 3600 * i as u32);
            }
        }
    }
    (!s.is_empty()).then_some(s)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn xray_classes() {
        let c = |v| Xray::from_e10(v).map(|x| (x.letter, x.tenths));
        assert_eq!(c(1_647), Some((b'B', 16)));
        assert_eq!(c(10), Some((b'A', 1)));
        assert_eq!(c(100), Some((b'A', 10)));
        assert_eq!(c(999), Some((b'A', 99)));
        assert_eq!(c(1_000), Some((b'B', 10)));
        assert_eq!(c(12_345), Some((b'C', 12)));
        assert_eq!(c(100_000), Some((b'M', 10)));
        assert_eq!(c(1_000_000), Some((b'X', 10)));
        assert_eq!(c(28_000_000), Some((b'X', 280)));
        assert_eq!(c(-1), None);
    }

    #[test]
    fn fields_split_run_together_negatives() {
        let mut f = [&b""[..]; 40];
        let n = fields(b"  1 1 2 0 1-1-1-1   -1.00\r", &mut f);
        assert_eq!(
            &f[..n],
            [
                &b"1"[..],
                b"1",
                b"2",
                b"0",
                b"1",
                b"-1",
                b"-1",
                b"-1",
                b"-1.00"
            ]
        );
    }

    #[test]
    fn merge_keeps_the_newer() {
        let mut a = Solar {
            kp_x100: Some(At { v: 100, t: 10 }),
            sfi_x10: Some(At { v: 900, t: 50 }),
            ..Solar::new()
        };
        let b = Solar {
            kp_x100: Some(At { v: 300, t: 20 }),
            sfi_x10: Some(At { v: 800, t: 40 }),
            ..Solar::new()
        };
        a.merge(&b);
        assert_eq!(a.kp_x100, Some(At { v: 300, t: 20 }));
        assert_eq!(a.sfi_x10, Some(At { v: 900, t: 50 }));
        assert!(!a.is_empty());
        assert!(Solar::new().is_empty());
    }
}
