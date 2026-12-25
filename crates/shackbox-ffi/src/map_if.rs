//! C interface for the APRS map geometry (see `include/shackbox_map.h`).
//!
//! One map window. Positions are microdegrees, scale is metres per pixel.
//! Drawing is the ShackBox firmware's LVGL side; this says where things go and which
//! stations to leave out when they pile up. Integers and pointers only.

use aprs::map::{self, Marker, View};
use aprs::stations::MAX_STATIONS;
use core::cell::UnsafeCell;
use core::ffi::c_int;

struct Global(UnsafeCell<Option<View>>);
// One task only.
unsafe impl Sync for Global {}
static VIEW: Global = Global(UnsafeCell::new(None));

pub(crate) fn view() -> &'static mut Option<View> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *VIEW.0.get() }
}

/// Set the window: centre, metres per pixel (1..=1,000,000), size in pixels.
/// 0, or -1 for a value out of range (the old window is kept).
#[no_mangle]
pub extern "C" fn sbx_map_set_view(
    lat_e6: i32,
    lon_e6: i32,
    m_per_px: u32,
    width: u16,
    height: u16,
) -> c_int {
    match View::new(lat_e6, lon_e6, m_per_px, width, height) {
        Some(v) => {
            *view() = Some(v);
            0
        }
        None => -1,
    }
}

#[no_mangle]
pub extern "C" fn sbx_map_zoom_in() {
    if let Some(v) = view() {
        v.zoom_in();
    }
}

#[no_mangle]
pub extern "C" fn sbx_map_zoom_out() {
    if let Some(v) = view() {
        v.zoom_out();
    }
}

/// Drag the map by whole pixels (the map follows the finger).
#[no_mangle]
pub extern "C" fn sbx_map_pan(dx: i16, dy: i16) {
    if let Some(v) = view() {
        v.pan(dx, dy);
    }
}

/// The centre and scale now. 0, or -1 if no view is set.
///
/// # Safety
/// Each pointer is valid for one write, or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_map_get_view(
    lat_e6: *mut i32,
    lon_e6: *mut i32,
    m_per_px: *mut u32,
) -> c_int {
    let Some(v) = view() else {
        return -1;
    };
    unsafe {
        if let Some(p) = lat_e6.as_mut() {
            *p = v.center_lat_e6;
        }
        if let Some(p) = lon_e6.as_mut() {
            *p = v.center_lon_e6;
        }
        if let Some(p) = m_per_px.as_mut() {
            *p = v.m_per_px;
        }
    }
    0
}

/// Where a position falls. 0 and `*x`, `*y` set; -1 if outside the window or
/// no view is set.
///
/// # Safety
/// `x` and `y` are valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_map_to_screen(
    lat_e6: i32,
    lon_e6: i32,
    x: *mut i16,
    y: *mut i16,
) -> c_int {
    let (Some(v), Some(x), Some(y)) = (view().as_ref(), unsafe { x.as_mut() }, unsafe {
        y.as_mut()
    }) else {
        return -1;
    };
    match v.to_screen(lat_e6, lon_e6) {
        Some((px, py)) => {
            *x = px;
            *y = py;
            0
        }
        None => -1,
    }
}

/// The position under a pixel. 0, or -1 if no view is set.
///
/// # Safety
/// `lat_e6` and `lon_e6` are valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_map_from_screen(
    x: i16,
    y: i16,
    lat_e6: *mut i32,
    lon_e6: *mut i32,
) -> c_int {
    let (Some(v), Some(la), Some(lo)) = (view().as_ref(), unsafe { lat_e6.as_mut() }, unsafe {
        lon_e6.as_mut()
    }) else {
        return -1;
    };
    (*la, *lo) = v.from_screen(x, y);
    0
}

/// Longest 1-2-5 length (metres) that fits in `max_px` at the current scale,
/// and its length in pixels. 0, or -1 if no view or nothing fits.
///
/// # Safety
/// `metres` and `px` are valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_map_scale_bar(max_px: u16, metres: *mut u32, px: *mut u16) -> c_int {
    let (Some(v), Some(m), Some(p)) = (view().as_ref(), unsafe { metres.as_mut() }, unsafe {
        px.as_mut()
    }) else {
        return -1;
    };
    match map::scale_bar(v.m_per_px, max_px) {
        Some((a, b)) => {
            *m = a;
            *p = b;
            0
        }
        None => -1,
    }
}

/// Distance in metres between two positions (a few percent out to a few
/// hundred kilometres).
#[no_mangle]
pub extern "C" fn sbx_map_distance_m(
    lat1_e6: i32,
    lon1_e6: i32,
    lat2_e6: i32,
    lon2_e6: i32,
) -> u32 {
    map::distance_m(lat1_e6, lon1_e6, lat2_e6, lon2_e6)
}

/// Initial bearing from position 1 to position 2, whole degrees true
/// (0 north, 90 east, clockwise, 0..=359); identical points give 0.
#[no_mangle]
pub extern "C" fn sbx_map_bearing_deg(
    lat1_e6: i32,
    lon1_e6: i32,
    lat2_e6: i32,
    lon2_e6: i32,
) -> u16 {
    map::bearing_deg(lat1_e6, lon1_e6, lat2_e6, lon2_e6)
}

/// One station placed on the screen.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct Placed {
    /// Index for `sbx_aprs_station_get`.
    pub station: u16,
    pub x: i16,
    pub y: i16,
    /// 1 to draw it, 0 to leave it out because a more important station is
    /// within `min_dist` pixels.
    pub draw: u8,
    pub _pad: u8,
}

/// Place the heard stations that fall inside the window, and decide which to
/// draw so none are closer than `min_dist` pixels. Moving stations rank
/// first, then the ones heard in the last ten minutes, then the rest. At most
/// `cap` are written. Returns how many were written, or -1 if no view is set.
///
/// # Safety
/// `out` has room for `cap` entries.
#[no_mangle]
pub unsafe extern "C" fn sbx_map_stations(min_dist: u16, out: *mut Placed, cap: u32) -> c_int {
    let Some(v) = view().as_ref() else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    let table = &crate::st().aprs.stations;
    let newest = table.iter().map(|s| s.heard).max().unwrap_or(0);
    let mut placed = [Placed::default(); MAX_STATIONS];
    let mut markers = [Marker {
        x: 0,
        y: 0,
        priority: 0,
    }; MAX_STATIONS];
    let mut n = 0;
    for (i, s) in table.iter().enumerate() {
        let Some((x, y)) = v.to_screen((s.pos.lat * 1e6) as i32, (s.pos.lon * 1e6) as i32) else {
            continue;
        };
        let moving = s.pos.speed_knots.is_some_and(|k| k >= 1.0);
        let recent = newest.saturating_sub(s.heard) <= 600;
        placed[n] = Placed {
            station: i as u16,
            x,
            y,
            draw: 0,
            _pad: 0,
        };
        markers[n] = Marker {
            x,
            y,
            priority: if moving {
                3
            } else if recent {
                2
            } else {
                1
            },
        };
        n += 1;
    }
    let mut keep = [false; MAX_STATIONS];
    map::declutter(&markers[..n], min_dist, &mut keep[..n]);
    let n = n.min(cap as usize);
    let dst = unsafe { core::slice::from_raw_parts_mut(out, n) };
    for i in 0..n {
        placed[i].draw = keep[i] as u8;
        dst[i] = placed[i];
    }
    n as c_int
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
    fn view_calls_check_their_input_and_stations_are_placed_and_decluttered() {
        let _g = crate::SHARED.lock().unwrap_or_else(|e| e.into_inner());
        assert_eq!(sbx_map_set_view(91_000_000, 0, 10, 320, 240), -1);
        assert_eq!(sbx_map_set_view(42_000_000, -71_000_000, 100, 320, 240), 0);
        let (mut x, mut y) = (0i16, 0i16);
        assert_eq!(
            unsafe { sbx_map_to_screen(42_000_000, -71_000_000, &mut x, &mut y) },
            0
        );
        assert_eq!((x, y), (160, 120));
        assert_eq!(
            unsafe { sbx_map_to_screen(45_000_000, -71_000_000, &mut x, &mut y) },
            -1
        );
        let (mut la, mut lo) = (0i32, 0i32);
        assert_eq!(
            unsafe { sbx_map_from_screen(160, 120, &mut la, &mut lo) },
            0
        );
        assert!((la - 42_000_000).abs() < 1000 && (lo + 71_000_000).abs() < 1000);
        let (mut m, mut px) = (0u32, 0u16);
        assert_eq!(unsafe { sbx_map_scale_bar(100, &mut m, &mut px) }, 0);
        assert_eq!((m, px), (10_000, 100));

        let t = &mut crate::st().aprs.stations;
        t.clear();
        t.update(b"PARKED", pos(42.0, -71.0, None), 1000, false);
        t.update(b"MOVING", pos(42.0003, -71.0003, Some(30.0)), 1000, false); // ~40 m away
        t.update(b"FAR", pos(42.05, -71.0, None), 1000, false);
        t.update(b"OFFMAP", pos(50.0, -71.0, None), 1000, false);
        let mut out = [Placed::default(); 8];
        let n = unsafe { sbx_map_stations(10, out.as_mut_ptr(), 8) };
        assert_eq!(n, 3, "the off-map station is not placed");
        let drawn = |i: u16| out[..3].iter().find(|p| p.station == i).unwrap().draw;
        assert_eq!(
            (drawn(0), drawn(1), drawn(2)),
            (0, 1, 1),
            "the mover beats the parked one"
        );
        // A small buffer is respected.
        assert_eq!(unsafe { sbx_map_stations(10, out.as_mut_ptr(), 2) }, 2);
        t.clear();
    }

    #[test]
    fn bearing_call_matches_the_library() {
        assert_eq!(
            sbx_map_bearing_deg(42_000_000, -71_000_000, 43_000_000, -71_000_000),
            0
        );
        assert_eq!(
            sbx_map_bearing_deg(42_000_000, -71_000_000, 42_000_000, -70_000_000),
            90
        );
        assert_eq!(
            sbx_map_bearing_deg(42_000_000, -71_000_000, 42_000_000, -71_000_000),
            0
        );
    }
}
