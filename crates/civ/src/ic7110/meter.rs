//! The IC-7110's meter numbers (0..=255) in units, by straight lines between
//! the points Icom prints in its CI-V guide. Between the points it is an
//! estimate; the guide says nothing about them.

/// `x` on the line through the points, times whatever the points use. Past
/// the last point: the last value.
fn line(points: &[(u16, u16)], x: u16) -> u16 {
    let mut prev = (0u16, 0u16);
    for &(px, py) in points {
        if x <= px {
            let dx = u32::from(px.saturating_sub(prev.0));
            if dx == 0 {
                return py;
            }
            let up = u32::from(py.saturating_sub(prev.1)) * u32::from(x.saturating_sub(prev.0));
            return prev.1.saturating_add(((up + dx / 2) / dx) as u16);
        }
        prev = (px, py);
    }
    prev.1
}

/// An S-meter reading.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct S {
    /// 0..=9
    pub units: u8,
    /// dB over S9, 0 below it.
    pub over_db: u8,
}

/// `15 02`: 0 is S0, 120 S9, 241 S9+60 dB.
pub fn s(raw: u16) -> S {
    if raw <= 120 {
        S {
            units: line(&[(0, 0), (120, 9)], raw) as u8,
            over_db: 0,
        }
    } else {
        S {
            units: 9,
            over_db: line(&[(120, 0), (241, 60)], raw) as u8,
        }
    }
}

/// `15 11`: percent of the radio's full power (0, 143 = 50 %, 213 = 100 %).
pub fn power_percent(raw: u16) -> u8 {
    line(&[(0, 0), (143, 50), (213, 100)], raw) as u8
}

/// `15 12`: SWR times 100. `None` above 3.0, where Icom gives no point: show
/// "over 3", never a number.
pub fn swr_x100(raw: u16) -> Option<u16> {
    (raw <= 120).then(|| 100 + line(&[(0, 0), (48, 50), (80, 100), (120, 200)], raw))
}

/// `15 15`: supply voltage in tenths of a volt (13 = 10 V, 241 = 16 V).
/// `None` below 10 V: the scale is squeezed into 13 steps there.
pub fn volts_x10(raw: u16) -> Option<u16> {
    (raw >= 13).then(|| line(&[(13, 100), (241, 160)], raw))
}
