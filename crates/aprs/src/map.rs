//! Map geometry for the APRS station map: where a position falls on the
//! screen, and which stations to hide when they pile up. Pure logic; the
//! drawing is the ShackBox firmware's LVGL side.
//!
//! Integers only. Positions are microdegrees (degrees times 1,000,000);
//! scale is metres per pixel. The projection is equirectangular around the
//! view centre (east-west distances shrink with the cosine of the latitude),
//! which is accurate for the tens-to-hundreds of kilometres an APRS map
//! shows and drifts at continental scales or near the poles. It is not a
//! world map. The cosine table is `round(cos(d degrees) * 32768)`, generated
//! once (see docs/PROVENANCE.md).

/// Metres per degree of latitude (6,371 km mean Earth radius).
const M_PER_DEG: i64 = 111_195;
const DEG: i64 = 1_000_000;

/// cos(0..=90 degrees) in Q15.
const COS_Q15: [u16; 91] = [
    32768, 32763, 32748, 32723, 32688, 32643, 32588, 32524, 32449, 32365, 32270, 32166, 32052,
    31928, 31795, 31651, 31499, 31336, 31164, 30983, 30792, 30592, 30382, 30163, 29935, 29698,
    29452, 29197, 28932, 28660, 28378, 28088, 27789, 27482, 27166, 26842, 26510, 26170, 25822,
    25466, 25102, 24730, 24351, 23965, 23571, 23170, 22763, 22348, 21926, 21498, 21063, 20622,
    20174, 19720, 19261, 18795, 18324, 17847, 17364, 16877, 16384, 15886, 15384, 14876, 14365,
    13848, 13328, 12803, 12275, 11743, 11207, 10668, 10126, 9580, 9032, 8481, 7927, 7371, 6813,
    6252, 5690, 5126, 4560, 3993, 3425, 2856, 2286, 1715, 1144, 572, 0,
];

/// Q15 cosine of a latitude given in microdegrees (any sign), linearly
/// interpolated between whole degrees.
pub fn cos_q15(lat_e6: i32) -> u32 {
    let a = i64::from(lat_e6).unsigned_abs().min(90 * DEG as u64);
    let d = (a / DEG as u64) as usize;
    let frac = (a % DEG as u64) as i64;
    let lo = i64::from(COS_Q15[d]);
    let hi = i64::from(COS_Q15[(d + 1).min(90)]);
    (lo + (hi - lo) * frac / DEG) as u32
}

/// A map window.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct View {
    pub center_lat_e6: i32,
    pub center_lon_e6: i32,
    /// Metres per pixel, 1..=1,000,000.
    pub m_per_px: u32,
    pub width: u16,
    pub height: u16,
    cos: u32,
}

/// Smallest and largest scale the view allows.
pub const MIN_M_PER_PX: u32 = 1;
pub const MAX_M_PER_PX: u32 = 1_000_000;

impl View {
    /// `None` for a latitude past +-90, a longitude past +-180, a scale
    /// outside the limits, or an empty window.
    pub fn new(lat_e6: i32, lon_e6: i32, m_per_px: u32, width: u16, height: u16) -> Option<View> {
        if lat_e6.unsigned_abs() > 90 * DEG as u32
            || lon_e6.unsigned_abs() > 180 * DEG as u32
            || !(MIN_M_PER_PX..=MAX_M_PER_PX).contains(&m_per_px)
            || width == 0
            || height == 0
        {
            return None;
        }
        Some(View {
            center_lat_e6: lat_e6,
            center_lon_e6: lon_e6,
            m_per_px,
            width,
            height,
            // Never zero, so a view at the pole can still be inverted.
            cos: cos_q15(lat_e6).max(1),
        })
    }

    /// Pixels from the top-left corner, or `None` if the point is outside
    /// the window.
    pub fn to_screen(&self, lat_e6: i32, lon_e6: i32) -> Option<(i16, i16)> {
        let (x, y) = self.to_screen_unclipped(lat_e6, lon_e6)?;
        let inside =
            (0..i64::from(self.width)).contains(&x) && (0..i64::from(self.height)).contains(&y);
        inside.then_some((x as i16, y as i16))
    }

    /// Like `to_screen` but without the window test (a point just off the
    /// edge, for an arrow pointing at it). `None` only if it is so far off
    /// the screen that it does not fit in 32 bits.
    pub fn to_screen_unclipped(&self, lat_e6: i32, lon_e6: i32) -> Option<(i64, i64)> {
        // East-west difference wrapped to +-180 degrees.
        let mut dlon = i64::from(lon_e6) - i64::from(self.center_lon_e6);
        if dlon > 180 * DEG {
            dlon -= 360 * DEG;
        } else if dlon < -180 * DEG {
            dlon += 360 * DEG;
        }
        let dlat = i64::from(lat_e6) - i64::from(self.center_lat_e6);
        let m = i64::from(self.m_per_px);
        let east_m = dlon * M_PER_DEG * i64::from(self.cos) / (DEG << 15);
        let north_m = dlat * M_PER_DEG / DEG;
        // Round to the nearest pixel (halves away from zero).
        let px = |v: i64| (2 * v + v.signum() * m) / (2 * m);
        let x = i64::from(self.width) / 2 + px(east_m);
        let y = i64::from(self.height) / 2 - px(north_m);
        (i32::try_from(x).is_ok() && i32::try_from(y).is_ok()).then_some((x, y))
    }

    /// The position under a pixel (microdegrees), clamped to the globe.
    pub fn from_screen(&self, x: i16, y: i16) -> (i32, i32) {
        let m = i64::from(self.m_per_px);
        let east_m = (i64::from(x) - i64::from(self.width) / 2) * m;
        let north_m = (i64::from(self.height) / 2 - i64::from(y)) * m;
        let lat = i64::from(self.center_lat_e6) + north_m * DEG / M_PER_DEG;
        let mut lon = i64::from(self.center_lon_e6)
            + (east_m * (DEG << 15)) / (M_PER_DEG * i64::from(self.cos));
        if lon > 180 * DEG {
            lon -= 360 * DEG;
        } else if lon < -180 * DEG {
            lon += 360 * DEG;
        }
        (
            lat.clamp(-90 * DEG, 90 * DEG) as i32,
            lon.clamp(-180 * DEG, 180 * DEG) as i32,
        )
    }

    /// Zoom in (a smaller number of metres per pixel) by a factor of two,
    /// stopping at the limit.
    pub fn zoom_in(&mut self) {
        self.m_per_px = (self.m_per_px / 2).max(MIN_M_PER_PX);
    }

    pub fn zoom_out(&mut self) {
        self.m_per_px = (self.m_per_px * 2).min(MAX_M_PER_PX);
    }

    /// Move the centre by whole pixels (dragging the map).
    pub fn pan(&mut self, dx: i16, dy: i16) {
        let (lat, lon) = self.from_screen(
            (i32::from(self.width) / 2 - i32::from(dx)).clamp(-32_768, 32_767) as i16,
            (i32::from(self.height) / 2 - i32::from(dy)).clamp(-32_768, 32_767) as i16,
        );
        self.center_lat_e6 = lat;
        self.center_lon_e6 = lon;
        self.cos = cos_q15(lat).max(1);
    }
}

/// Distance between two positions in metres, same projection as the view
/// (good to a few percent out to a few hundred kilometres).
pub fn distance_m(lat1_e6: i32, lon1_e6: i32, lat2_e6: i32, lon2_e6: i32) -> u32 {
    let mut dlon = i64::from(lon2_e6) - i64::from(lon1_e6);
    if dlon > 180 * DEG {
        dlon -= 360 * DEG;
    } else if dlon < -180 * DEG {
        dlon += 360 * DEG;
    }
    let mid = ((i64::from(lat1_e6) + i64::from(lat2_e6)) / 2) as i32;
    let east = dlon * M_PER_DEG * i64::from(cos_q15(mid)) / (DEG << 15);
    let north = (i64::from(lat2_e6) - i64::from(lat1_e6)) * M_PER_DEG / DEG;
    isqrt((east * east + north * north) as u64) as u32
}

fn isqrt(n: u64) -> u64 {
    if n < 2 {
        return n;
    }
    let mut x = n;
    let mut y = x.div_ceil(2);
    while y < x {
        x = y;
        y = (x + n / x) / 2;
    }
    x
}

/// Initial bearing from position 1 to position 2, in whole degrees true
/// (0 north, 90 east, clockwise), same equirectangular projection as
/// `distance_m` (good to a degree or two out to a few hundred kilometres).
/// Returns 0..=359; two identical points give 0. The angle is worked out in
/// a float that never crosses the C interface.
pub fn bearing_deg(lat1_e6: i32, lon1_e6: i32, lat2_e6: i32, lon2_e6: i32) -> u16 {
    let mut dlon = i64::from(lon2_e6) - i64::from(lon1_e6);
    if dlon > 180 * DEG {
        dlon -= 360 * DEG;
    } else if dlon < -180 * DEG {
        dlon += 360 * DEG;
    }
    let mid = ((i64::from(lat1_e6) + i64::from(lat2_e6)) / 2) as i32;
    // Metres east and north, the same shape as `distance_m`.
    let east = (dlon * M_PER_DEG * i64::from(cos_q15(mid)) / (DEG << 15)) as f64;
    let north = ((i64::from(lat2_e6) - i64::from(lat1_e6)) * M_PER_DEG / DEG) as f64;
    if east == 0.0 && north == 0.0 {
        return 0;
    }
    // Compass bearing: angle of (east, north) measured clockwise from north.
    let deg = libm::atan2(east, north).to_degrees();
    let mut d = libm::round(deg) as i32 % 360;
    if d < 0 {
        d += 360;
    }
    d as u16
}

/// A scale bar for the corner of the map: the longest 1-2-5 length (in
/// metres) that fits in `max_px` pixels, and its length in pixels.
pub fn scale_bar(m_per_px: u32, max_px: u16) -> Option<(u32, u16)> {
    if m_per_px == 0 || max_px == 0 {
        return None;
    }
    let max_m = u64::from(m_per_px) * u64::from(max_px);
    let mut best = None;
    let mut decade = 1u64;
    while decade <= max_m {
        for step in [1u64, 2, 5] {
            let m = decade * step;
            if m <= max_m {
                best = Some(m);
            }
        }
        decade *= 10;
    }
    let m = best?;
    Some((m as u32, (m / u64::from(m_per_px)) as u16))
}

/// A station to place: its screen position and how much it matters (a
/// moving station, a message, the selected one: higher wins).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Marker {
    pub x: i16,
    pub y: i16,
    pub priority: u8,
}

/// Decide which markers to draw so that no two drawn markers are closer
/// than `min_dist` pixels (in both axes: a square keep-out). The most
/// important marker is kept first; equal priority goes to the earlier one in
/// the list. `keep[i]` is set for the markers to draw. Returns how many.
/// Only the first `keep.len()` markers are considered.
pub fn declutter(markers: &[Marker], min_dist: u16, keep: &mut [bool]) -> usize {
    let n = markers.len().min(keep.len());
    for k in keep.iter_mut() {
        *k = false;
    }
    let near = |a: &Marker, b: &Marker| {
        (i32::from(a.x) - i32::from(b.x)).unsigned_abs() < u32::from(min_dist)
            && (i32::from(a.y) - i32::from(b.y)).unsigned_abs() < u32::from(min_dist)
    };
    let mut kept = 0;
    // Highest priority first, ties by list order, without sorting in place.
    for rank in (0..=255u8).rev() {
        for i in 0..n {
            if markers[i].priority != rank {
                continue;
            }
            let blocked = (0..n).any(|j| keep[j] && near(&markers[i], &markers[j]));
            if !blocked {
                keep[i] = true;
                kept += 1;
            }
        }
    }
    kept
}
