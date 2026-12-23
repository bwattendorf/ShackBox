//! C interface for the Wi-Fi page's station list (see `include/shackbox_webmap.h`).
//! Integers and pointers only; one task.

use core::ffi::{c_char, c_int};

/// The heard stations as JSON (format in `crates/aprs/src/json.rs`) into
/// `out`. `has_own` 0 leaves the position out. Returns the length written
/// (always complete JSON, stations that do not fit are left out), or 0 if
/// not even the empty list fits, or -1 for a null buffer.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_webmap_stations_json(
    now: u32,
    has_own: c_int,
    own_lat_e6: i32,
    own_lon_e6: i32,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    if out.is_null() {
        return -1;
    }
    let dst = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    let own = (has_own != 0).then_some((own_lat_e6, own_lon_e6));
    aprs::json::stations_json(&crate::st().aprs.stations, now, own, dst) as c_int
}

#[cfg(test)]
mod tests {
    use super::*;
    use aprs::parse::Position;
    use core::ffi::c_char;

    #[test]
    fn the_station_list_comes_out_through_the_c_call() {
        let _g = crate::SHARED.lock().unwrap_or_else(|e| e.into_inner());
        let t = &mut crate::st().aprs.stations;
        t.clear();
        t.update(
            b"W1AW",
            Position {
                lat: 41.5,
                lon: -72.5,
                symbol_table: b'/',
                symbol_code: b'-',
                course: None,
                speed_knots: None,
                altitude_ft: None,
            },
            90,
            false,
        );
        let mut b = [0 as c_char; 300];
        let n = unsafe {
            sbx_webmap_stations_json(100, 1, 42_000_000, -71_000_000, b.as_mut_ptr(), 300)
        };
        let s = String::from_utf8(b[..n as usize].iter().map(|&c| c as u8).collect()).unwrap();
        assert_eq!(
            s,
            r#"{"now":100,"own":{"lat":42.000000,"lon":-71.000000},"stations":[{"call":"W1AW","lat":41.500000,"lon":-72.500000,"sym":"/-","age":10,"obj":false}]}"#
        );
        let n = unsafe { sbx_webmap_stations_json(100, 0, 0, 0, b.as_mut_ptr(), 300) };
        assert!(
            n > 0
                && !String::from_utf8_lossy(
                    &b[..n as usize].iter().map(|&c| c as u8).collect::<Vec<_>>()
                )
                .contains("own")
        );
        assert_eq!(
            unsafe { sbx_webmap_stations_json(100, 0, 0, 0, core::ptr::null_mut(), 300) },
            -1
        );
        assert_eq!(
            unsafe { sbx_webmap_stations_json(100, 0, 0, 0, b.as_mut_ptr(), 4) },
            0
        );
        // A comment comes through both the JSON and the C accessor.
        t.update_with_comment(
            b"K1CMT",
            Position {
                lat: 41.0,
                lon: -72.0,
                symbol_table: b'/',
                symbol_code: b'>',
                course: None,
                speed_knots: None,
                altitude_ft: None,
            },
            95,
            false,
            b"Mobile unit",
        );
        let n = unsafe { sbx_webmap_stations_json(100, 0, 0, 0, b.as_mut_ptr(), 300) };
        let s = String::from_utf8(b[..n as usize].iter().map(|&c| c as u8).collect()).unwrap();
        assert!(s.contains(r#""cmt":"Mobile unit""#), "{s}");
        let idx = (0..2)
            .find(|&i| t.nth(i).unwrap().name() == b"K1CMT")
            .unwrap();
        let mut c = [0 as c_char; 40];
        let l = unsafe { crate::sbx_aprs_station_comment(idx as i32, c.as_mut_ptr(), 40) };
        assert_eq!(l, 11);
        assert_eq!(
            unsafe { crate::sbx_aprs_station_comment(idx as i32, c.as_mut_ptr(), 4) },
            4,
            "cut to the buffer"
        );
        assert_eq!(
            unsafe { crate::sbx_aprs_station_comment(9, c.as_mut_ptr(), 40) },
            -1
        );
        t.clear();
    }
}
