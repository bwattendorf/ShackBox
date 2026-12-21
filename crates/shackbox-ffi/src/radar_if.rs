//! C interface for the APRS radar view (see `include/shackbox_radar.h`).
//!
//! Your position in the middle, the heard stations at their bearing and
//! distance, range rings, fading with age. Drawing is the ShackBox firmware's LVGL side.
//! Integers and pointers only; one task.

use aprs::radar::{format_distance, Item, Radar, Ring};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};

struct Global(UnsafeCell<Option<Radar>>);
// One task only.
unsafe impl Sync for Global {}
static R: Global = Global(UnsafeCell::new(None));

fn radar() -> &'static mut Option<Radar> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *R.0.get() }
}

/// One station on the screen (same layout as `struct sbx_radar_item`).
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct CItem {
    /// Index for `sbx_aprs_station_get`.
    pub station: u16,
    pub x: i16,
    pub y: i16,
    pub bearing_deg: u16,
    pub dist_m: u32,
    pub age_s: u32,
    pub course_deg: u16,
    pub speed_dkn: u16,
    pub fade: u8,
    pub symbol_table: u8,
    pub symbol_code: u8,
    /// 1 if moving.
    pub moving: u8,
    /// 1 to draw it, 0 if a more important station is close.
    pub draw: u8,
    pub pad: [u8; 3],
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct CRing {
    pub metres: u32,
    pub radius_px: u16,
    pub pad: u16,
}

/// Set the view. 0, or -1 for a value out of range (the old view is kept).
#[no_mangle]
pub extern "C" fn sbx_radar_set(
    own_lat_e6: i32,
    own_lon_e6: i32,
    m_per_px: u32,
    width: u16,
    height: u16,
    fade_after_s: u32,
    expire_s: u32,
) -> c_int {
    match Radar::new(
        own_lat_e6,
        own_lon_e6,
        m_per_px,
        width,
        height,
        fade_after_s,
        expire_s,
    ) {
        Some(r) => {
            *radar() = Some(r);
            0
        }
        None => -1,
    }
}

/// Move yourself (GPS fix). 0, or -1 if out of range or no view is set.
#[no_mangle]
pub extern "C" fn sbx_radar_set_own(own_lat_e6: i32, own_lon_e6: i32) -> c_int {
    let Some(r) = radar().as_mut() else {
        return -1;
    };
    match Radar::new(
        own_lat_e6,
        own_lon_e6,
        r.m_per_px,
        r.width,
        r.height,
        r.fade_after_s,
        r.expire_s,
    ) {
        Some(n) => {
            *r = n;
            0
        }
        None => -1,
    }
}

#[no_mangle]
pub extern "C" fn sbx_radar_zoom_in() {
    if let Some(r) = radar().as_mut() {
        r.zoom_in();
    }
}

#[no_mangle]
pub extern "C" fn sbx_radar_zoom_out() {
    if let Some(r) = radar().as_mut() {
        r.zoom_out();
    }
}

/// Metres per pixel now, or 0 if no view is set.
#[no_mangle]
pub extern "C" fn sbx_radar_scale() -> u32 {
    radar().as_ref().map_or(0, |r| r.m_per_px)
}

/// The heard stations in the window and not expired, placed. `now` is the
/// clock the APRS table uses; `min_dist` the keep-out in pixels (0 draws all).
/// Returns how many were written (at most `cap`), or -1 if no view is set.
///
/// # Safety
/// `out` has room for `cap` entries.
#[no_mangle]
pub unsafe extern "C" fn sbx_radar_items(
    now: u32,
    min_dist: u16,
    out: *mut CItem,
    cap: u32,
) -> c_int {
    let Some(r) = radar().as_ref() else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    let mut tmp = [blank(); aprs::stations::MAX_STATIONS];
    let n = r
        .place(&crate::st().aprs.stations, now, min_dist, &mut tmp)
        .min(cap as usize);
    let dst = unsafe { core::slice::from_raw_parts_mut(out, n) };
    for (d, s) in dst.iter_mut().zip(tmp.iter()) {
        *d = CItem {
            station: s.station,
            x: s.x,
            y: s.y,
            bearing_deg: s.bearing_deg,
            dist_m: s.dist_m,
            age_s: s.age_s,
            course_deg: s.course_deg,
            speed_dkn: s.speed_dkn,
            fade: s.fade,
            symbol_table: s.symbol_table,
            symbol_code: s.symbol_code,
            moving: s.moving as u8,
            draw: s.draw as u8,
            pad: [0; 3],
        };
    }
    n as c_int
}

fn blank() -> Item {
    Item {
        station: 0,
        x: 0,
        y: 0,
        dist_m: 0,
        bearing_deg: 0,
        age_s: 0,
        fade: 0,
        symbol_table: 0,
        symbol_code: 0,
        course_deg: 0,
        speed_dkn: 0,
        moving: false,
        draw: false,
    }
}

/// Range rings at least `min_gap_px` apart. Returns how many were written
/// (at most `cap`), or -1 if no view is set.
///
/// # Safety
/// `out` has room for `cap` entries.
#[no_mangle]
pub unsafe extern "C" fn sbx_radar_rings(min_gap_px: u16, out: *mut CRing, cap: u32) -> c_int {
    let Some(r) = radar().as_ref() else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    let mut tmp = [Ring {
        metres: 0,
        radius_px: 0,
    }; 16];
    let n = r.rings(min_gap_px, &mut tmp).min(cap as usize);
    let dst = unsafe { core::slice::from_raw_parts_mut(out, n) };
    for (d, s) in dst.iter_mut().zip(tmp.iter()) {
        *d = CRing {
            metres: s.metres,
            radius_px: s.radius_px,
            pad: 0,
        };
    }
    n as c_int
}

/// The drawn item nearest a touch within `radius_px`: its index in `items`,
/// or -1.
///
/// # Safety
/// `items` holds `n` entries as `sbx_radar_items` wrote them.
#[no_mangle]
pub unsafe extern "C" fn sbx_radar_hit(
    items: *const CItem,
    n: u32,
    x: i16,
    y: i16,
    radius_px: u16,
) -> c_int {
    if items.is_null() {
        return -1;
    }
    let src = unsafe { core::slice::from_raw_parts(items, n as usize) };
    let r2 = i64::from(radius_px) * i64::from(radius_px);
    let mut best: Option<(i64, usize)> = None;
    for (i, it) in src.iter().enumerate() {
        if it.draw == 0 {
            continue;
        }
        let (dx, dy) = (
            i64::from(it.x) - i64::from(x),
            i64::from(it.y) - i64::from(y),
        );
        let d2 = dx * dx + dy * dy;
        if d2 <= r2 && best.is_none_or(|(b, _)| d2 < b) {
            best = Some((d2, i));
        }
    }
    best.map_or(-1, |(_, i)| i as c_int)
}

/// "850 m", "2.5 km", "42 km" into `out` (not NUL-terminated); returns the
/// length written (cut to `cap`).
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_radar_format_distance(
    metres: u32,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    if out.is_null() {
        return -1;
    }
    let dst = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    format_distance(metres, dst) as c_int
}

#[cfg(test)]
mod tests {
    use super::*;
    use aprs::parse::Position;

    fn pos(lat: f64, lon: f64, knots: Option<f32>) -> Position {
        Position {
            lat,
            lon,
            symbol_table: b'/',
            symbol_code: b'>',
            course: None,
            speed_knots: knots,
            altitude_ft: None,
        }
    }

    #[test]
    fn the_c_calls_check_input_place_stations_and_pick_a_touch() {
        let _g = crate::SHARED.lock().unwrap_or_else(|e| e.into_inner());
        assert_eq!(sbx_radar_set(91_000_000, 0, 100, 320, 240, 600, 3600), -1);
        assert_eq!(
            sbx_radar_set(42_000_000, -71_000_000, 100, 320, 240, 600, 3600),
            0
        );
        assert_eq!(sbx_radar_scale(), 100);
        assert_eq!(sbx_radar_set_own(95_000_000, 0), -1);
        let t = &mut crate::st().aprs.stations;
        t.clear();
        t.update(b"NEAR", pos(42.01, -71.0, None), 3650, false);
        t.update(b"MOVER", pos(42.0, -70.98, Some(30.0)), 3650, false);
        t.update(b"GONE", pos(42.0, -71.02, None), 1, false);
        t.update(b"FAR", pos(47.0, -71.0, None), 3650, false);
        let mut out = [CItem::default(); 8];
        let n = unsafe { sbx_radar_items(3700, 0, out.as_mut_ptr(), 8) };
        assert_eq!(n, 2, "far is outside the window and gone is expired");
        assert_eq!(
            unsafe { sbx_radar_items(10_000, 0, out.as_mut_ptr(), 8) },
            0,
            "all expired"
        );
        let n = unsafe { sbx_radar_items(3700, 0, out.as_mut_ptr(), 1) };
        assert_eq!(n, 1, "capacity respected");
        let n = unsafe { sbx_radar_items(3700, 0, out.as_mut_ptr(), 8) } as u32;
        let i = unsafe { sbx_radar_hit(out.as_ptr(), n, out[0].x + 1, out[0].y, 6) };
        assert_eq!(i, 0);
        assert_eq!(unsafe { sbx_radar_hit(out.as_ptr(), n, 0, 0, 3) }, -1);
        let mut rings = [CRing::default(); 8];
        let k = unsafe { sbx_radar_rings(40, rings.as_mut_ptr(), 8) };
        assert!(k >= 1 && rings[0].metres > 0);
        let mut b = [0 as c_char; 12];
        let l = unsafe { sbx_radar_format_distance(2500, b.as_mut_ptr(), 12) };
        assert_eq!(l, 6);
        sbx_radar_zoom_in();
        assert_eq!(sbx_radar_scale(), 50);
        sbx_radar_zoom_out();
        t.clear();
    }
}
