//! Radar view of the heard APRS stations: your own position in the middle,
//! each station at its bearing and distance, range rings, stations fading
//! with age and dropping out when old. Pure logic: it turns the station
//! table into drawable items; the drawing is the ShackBox firmware's LVGL side.
//!
//! The projection is azimuthal equidistant around your position (distance
//! from the centre is the great-circle distance, direction is the bearing),
//! so it is right at any range, across the date line and near the poles,
//! unlike the flat local map in `map.rs`. North is up.

use crate::map::{declutter, Marker};
use crate::stations::{distance_bearing, Table, MAX_STATIONS};

const DEG: i64 = 1_000_000;

/// Half the Earth's circumference: the farthest any station can be.
const MAX_RANGE_M: u64 = 20_040_000;

/// Lowest brightness a fading station gets before it expires (of 255).
pub const FADE_FLOOR: u8 = 64;

/// What the view needs to know.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Radar {
    pub own_lat_e6: i32,
    pub own_lon_e6: i32,
    /// Metres per pixel.
    pub m_per_px: u32,
    pub width: u16,
    pub height: u16,
    /// A station fades from this age (seconds) ...
    pub fade_after_s: u32,
    /// ... and is dropped at this age.
    pub expire_s: u32,
}

/// A station placed on the screen.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Item {
    /// Index in the station table (`Table::nth`).
    pub station: u16,
    pub x: i16,
    pub y: i16,
    /// Great-circle distance from you, metres.
    pub dist_m: u32,
    /// Degrees true, 0..=359.
    pub bearing_deg: u16,
    /// Seconds since last heard.
    pub age_s: u32,
    /// Brightness: 255 fresh, down to `FADE_FLOOR` just before it expires.
    pub fade: u8,
    pub symbol_table: u8,
    pub symbol_code: u8,
    /// Degrees true, 0 if unknown.
    pub course_deg: u16,
    /// Tenths of a knot, 0 if unknown.
    pub speed_dkn: u16,
    pub moving: bool,
    /// False if a more important station is within the keep-out distance.
    pub draw: bool,
}

/// A range ring.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Ring {
    pub metres: u32,
    pub radius_px: u16,
}

impl Radar {
    /// `None` for a position outside the globe, a scale outside 1..=1,000,000
    /// m/px, an empty window, or an expiry not after the fade start.
    pub fn new(
        own_lat_e6: i32,
        own_lon_e6: i32,
        m_per_px: u32,
        width: u16,
        height: u16,
        fade_after_s: u32,
        expire_s: u32,
    ) -> Option<Radar> {
        if own_lat_e6.unsigned_abs() > 90 * DEG as u32
            || own_lon_e6.unsigned_abs() > 180 * DEG as u32
            || !(1..=1_000_000).contains(&m_per_px)
            || width == 0
            || height == 0
            || expire_s <= fade_after_s
        {
            return None;
        }
        Some(Radar {
            own_lat_e6,
            own_lon_e6,
            m_per_px,
            width,
            height,
            fade_after_s,
            expire_s,
        })
    }

    pub fn zoom_in(&mut self) {
        self.m_per_px = (self.m_per_px / 2).max(1);
    }

    pub fn zoom_out(&mut self) {
        self.m_per_px = (self.m_per_px * 2).min(1_000_000);
    }

    /// Where a position falls (pixels from the top-left), or `None` outside the window.
    pub fn locate(&self, lat_e6: i32, lon_e6: i32) -> Option<(i16, i16, u32, u16)> {
        let (d_km, b) = distance_bearing(
            f64::from(self.own_lat_e6) / 1e6,
            f64::from(self.own_lon_e6) / 1e6,
            f64::from(lat_e6) / 1e6,
            f64::from(lon_e6) / 1e6,
        );
        if !d_km.is_finite() || !b.is_finite() {
            return None;
        }
        let d_m = d_km * 1000.0;
        let r_px = d_m / f64::from(self.m_per_px);
        let rad = b.to_radians();
        let x = f64::from(self.width / 2) + r_px * libm::sin(rad);
        let y = f64::from(self.height / 2) - r_px * libm::cos(rad);
        if x < 0.0 || y < 0.0 || x >= f64::from(self.width) || y >= f64::from(self.height) {
            return None;
        }
        let bearing = (libm::round(b) as u32 % 360) as u16;
        Some((
            libm::round(x) as i16,
            libm::round(y) as i16,
            d_m as u32,
            bearing,
        ))
    }

    /// Place the stations that are inside the window and not expired, newest
    /// information first for the keep-out: moving stations, then ones heard
    /// in the last ten minutes, then the rest. `min_dist` is the keep-out
    /// in pixels (0 draws all). At most `out.len()` are written; returns how
    /// many. `now` is the same clock the table's `heard` uses.
    pub fn place(&self, table: &Table, now: u32, min_dist: u16, out: &mut [Item]) -> usize {
        let mut items = [None::<Item>; MAX_STATIONS];
        let mut markers = [Marker {
            x: 0,
            y: 0,
            priority: 0,
        }; MAX_STATIONS];
        let mut n = 0;
        for (i, s) in table.iter().enumerate() {
            let age = now.saturating_sub(s.heard);
            if age >= self.expire_s {
                continue;
            }
            let lat = (s.pos.lat * 1e6) as i32;
            let lon = (s.pos.lon * 1e6) as i32;
            let Some((x, y, dist_m, bearing_deg)) = self.locate(lat, lon) else {
                continue;
            };
            let moving = s.pos.speed_knots.is_some_and(|k| k >= 1.0);
            let priority = if moving {
                3
            } else if age <= 600 {
                2
            } else {
                1
            };
            items[n] = Some(Item {
                station: i as u16,
                x,
                y,
                dist_m,
                bearing_deg,
                age_s: age,
                fade: self.fade(age),
                symbol_table: s.pos.symbol_table,
                symbol_code: s.pos.symbol_code,
                course_deg: s.pos.course.unwrap_or(0),
                speed_dkn: s
                    .pos
                    .speed_knots
                    .map_or(0, |k| (k * 10.0).clamp(0.0, 65_535.0) as u16),
                moving,
                draw: true,
            });
            markers[n] = Marker { x, y, priority };
            n += 1;
        }
        let mut keep = [true; MAX_STATIONS];
        if min_dist > 0 {
            declutter(&markers[..n], min_dist, &mut keep[..n]);
        }
        let mut w = 0;
        for (it, k) in items[..n].iter().zip(keep.iter()) {
            if w == out.len() {
                break;
            }
            if let Some(mut it) = *it {
                it.draw = *k;
                out[w] = it;
                w += 1;
            }
        }
        w
    }

    /// Brightness for an age: full until `fade_after_s`, then a straight line
    /// down to `FADE_FLOOR` at `expire_s`.
    pub fn fade(&self, age_s: u32) -> u8 {
        if age_s <= self.fade_after_s {
            return 255;
        }
        if age_s >= self.expire_s {
            return FADE_FLOOR;
        }
        let span = u64::from(self.expire_s - self.fade_after_s);
        let into = u64::from(age_s - self.fade_after_s);
        (255 - (255 - u64::from(FADE_FLOOR)) * into / span) as u8
    }

    /// Range rings every 1-2-5 step: the smallest step that is at least
    /// `min_gap_px` wide, out to the edge of the shorter side. At most
    /// `out.len()` rings.
    pub fn rings(&self, min_gap_px: u16, out: &mut [Ring]) -> usize {
        let min_m = u64::from(self.m_per_px) * u64::from(min_gap_px.max(1));
        let mut step = 0u64;
        let mut decade = 1u64;
        'find: while decade <= 10_000_000_000 {
            for lead in [1u64, 2, 5] {
                if decade * lead >= min_m {
                    step = decade * lead;
                    break 'find;
                }
            }
            decade *= 10;
        }
        if step == 0 {
            return 0;
        }
        let limit = u64::from(self.width.min(self.height) / 2);
        let mut n = 0;
        let mut k = 1u64;
        while n < out.len() {
            let m = step * k;
            let r = m / u64::from(self.m_per_px);
            // Nothing on Earth is farther than half the way round.
            if r > limit || m > MAX_RANGE_M {
                break;
            }
            out[n] = Ring {
                metres: m as u32,
                radius_px: r as u16,
            };
            n += 1;
            k += 1;
        }
        n
    }

    /// The drawn item nearest to a touch, within `radius_px`.
    pub fn hit(&self, items: &[Item], x: i16, y: i16, radius_px: u16) -> Option<usize> {
        let r2 = i64::from(radius_px) * i64::from(radius_px);
        let mut best: Option<(i64, usize)> = None;
        for (i, it) in items.iter().enumerate() {
            if !it.draw {
                continue;
            }
            let dx = i64::from(it.x) - i64::from(x);
            let dy = i64::from(it.y) - i64::from(y);
            let d2 = dx * dx + dy * dy;
            if d2 <= r2 && best.is_none_or(|(b, _)| d2 < b) {
                best = Some((d2, i));
            }
        }
        best.map(|(_, i)| i)
    }
}

/// A distance as text for a ring or a station: "850 m", "2.5 km", "42 km".
/// Returns the length written (the buffer is cut if it is too short).
pub fn format_distance(metres: u32, out: &mut [u8]) -> usize {
    let mut w = crate::ax25::SliceWriter::new(out);
    let _ = if metres < 1000 {
        core::fmt::Write::write_fmt(&mut w, format_args!("{} m", metres))
    } else if metres < 10_000 {
        core::fmt::Write::write_fmt(
            &mut w,
            format_args!("{}.{} km", metres / 1000, (metres % 1000) / 100),
        )
    } else {
        core::fmt::Write::write_fmt(&mut w, format_args!("{} km", metres / 1000))
    };
    w.len
}
