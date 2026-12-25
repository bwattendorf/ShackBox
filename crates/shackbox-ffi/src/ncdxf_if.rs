//! C interface for the NCDXF/IARU HF beacon schedule (see
//! `include/shackbox_ncdxf.h` and the `ncdxf` crate).
//!
//! Stateless: every call takes a UTC time and/or a position and returns
//! integers (or a pointer to a static C string). It reads the schedule and
//! does great-circle geometry only; nothing transmits and nothing touches
//! the network. Integers and pointers only — no float crosses this
//! interface. Safe to call from any one task.

use core::ffi::{c_char, c_int, CStr};
use ncdxf::{
    beacon_on, range_bearing, slot_at, to_point, Band, Heard, Point, BEACONS, N_BANDS, N_BEACONS,
};

/// A null or short output buffer, or an out-of-range band/beacon index.
pub const SBX_NCDXF_BAD_ARG: c_int = -2;
/// A locator could not be read.
pub const SBX_NCDXF_BAD_GRID: c_int = -1;

/// One "which did I hear" row (C: `struct sbx_ncdxf_heard`). All integers.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxNcdxfHeard {
    /// Band index 0..=4 (20, 17, 15, 12, 10 m).
    pub band: u32,
    /// Beacon index 0..=17 into the station table.
    pub beacon: u32,
    /// The operator's reported level for this band (carried through).
    pub level: i32,
    /// Great-circle distance to the beacon, km.
    pub dist_km: u32,
    /// Initial bearing to the beacon, whole degrees (0..=359).
    pub bearing_deg: u32,
}

// NUL-terminated band labels, indexed like `BANDS`.
const BAND_CNAMES: [&str; N_BANDS] = ["20m\0", "17m\0", "15m\0", "12m\0", "10m\0"];

// NUL-terminated callsigns and QTH strings, indexed like `BEACONS`. A test
// below keeps them in step with the crate's station table.
const CALLS_C: [&str; N_BEACONS] = [
    "4U1UN\0", "VE8AT\0", "W6WX\0", "KH6RS\0", "ZL6B\0", "VK6RBP\0", "JA2IGY\0", "RR9O\0",
    "VR2B\0", "4S7B\0", "ZS6DN\0", "5Z4B\0", "4X6TU\0", "OH2B\0", "CS3B\0", "LU4AA\0", "OA4B\0",
    "YV5B\0",
];
const QTH_C: [&str; N_BEACONS] = [
    "United Nations, New York\0",
    "Eureka, Nunavut\0",
    "Mt. Umunhum, California\0",
    "Laie, Hawaii\0",
    "Masterton, New Zealand\0",
    "Rolystone, Australia\0",
    "Mt. Asama, Japan\0",
    "Novosibirsk, Russia\0",
    "Hong Kong\0",
    "Colombo, Sri Lanka\0",
    "Pretoria, South Africa\0",
    "Kilifi, Kenya\0",
    "Tel Aviv, Israel\0",
    "Espoo, Finland\0",
    "Santo da Serra, Madeira\0",
    "Buenos Aires, Argentina\0",
    "Lima, Peru\0",
    "Caracas, Venezuela\0",
];

/// Read a NUL-terminated locator into a position.
///
/// # Safety
/// `grid` is null or a valid NUL-terminated C string.
unsafe fn point(grid: *const c_char) -> Option<Point> {
    if grid.is_null() {
        return None;
    }
    // SAFETY: the caller promises a NUL-terminated string.
    let s = unsafe { CStr::from_ptr(grid) };
    to_point(s.to_bytes())
}

fn band_at(i: c_int) -> Option<Band> {
    usize::try_from(i).ok().and_then(Band::from_index)
}

// --- Tables ------------------------------------------------------------

/// How many beacons the project has (18).
#[no_mangle]
pub extern "C" fn sbx_ncdxf_beacon_count() -> c_int {
    N_BEACONS as c_int
}

/// How many HF bands the project uses (5).
#[no_mangle]
pub extern "C" fn sbx_ncdxf_band_count() -> c_int {
    N_BANDS as c_int
}

/// Band `i`'s label ("20m" .. "10m") as a C string, or "" out of range.
#[no_mangle]
pub extern "C" fn sbx_ncdxf_band_name(i: c_int) -> *const c_char {
    usize::try_from(i)
        .ok()
        .and_then(|i| BAND_CNAMES.get(i))
        .map_or(c"".as_ptr(), |s| s.as_ptr().cast())
}

/// Band `i`'s beacon transmit frequency, kHz (0 out of range).
#[no_mangle]
pub extern "C" fn sbx_ncdxf_band_khz(i: c_int) -> u32 {
    band_at(i).map_or(0, Band::khz)
}

/// Beacon `i`'s callsign as a C string, or "" out of range.
#[no_mangle]
pub extern "C" fn sbx_ncdxf_call(i: c_int) -> *const c_char {
    usize::try_from(i)
        .ok()
        .and_then(|i| CALLS_C.get(i))
        .map_or(c"".as_ptr(), |s| s.as_ptr().cast())
}

/// Beacon `i`'s location as a C string, or "" out of range.
#[no_mangle]
pub extern "C" fn sbx_ncdxf_qth(i: c_int) -> *const c_char {
    usize::try_from(i)
        .ok()
        .and_then(|i| QTH_C.get(i))
        .map_or(c"".as_ptr(), |s| s.as_ptr().cast())
}

/// Beacon `i`'s latitude in millionths of a degree (0 out of range).
#[no_mangle]
pub extern "C" fn sbx_ncdxf_lat_e6(i: c_int) -> i32 {
    usize::try_from(i)
        .ok()
        .and_then(|i| BEACONS.get(i))
        .map_or(0, |b| b.point.lat_e6)
}

/// Beacon `i`'s longitude in millionths of a degree (0 out of range).
#[no_mangle]
pub extern "C" fn sbx_ncdxf_lon_e6(i: c_int) -> i32 {
    usize::try_from(i)
        .ok()
        .and_then(|i| BEACONS.get(i))
        .map_or(0, |b| b.point.lon_e6)
}

// --- Schedule ----------------------------------------------------------

/// The cycle slot (0..=17) at `utc_secs` (Unix seconds, UTC).
#[no_mangle]
pub extern "C" fn sbx_ncdxf_slot(utc_secs: u32) -> c_int {
    slot_at(utc_secs) as c_int
}

/// Seconds elapsed (0..=9) since the current beacons began their turn.
#[no_mangle]
pub extern "C" fn sbx_ncdxf_secs_into_slot(utc_secs: u32) -> c_int {
    ncdxf::secs_into_slot(utc_secs) as c_int
}

/// The beacon index (0..=17) transmitting on band `band` at `utc_secs`, or
/// `SBX_NCDXF_BAD_ARG` for a bad band index.
#[no_mangle]
pub extern "C" fn sbx_ncdxf_on_band(utc_secs: u32, band: c_int) -> c_int {
    match band_at(band) {
        Some(b) => beacon_on(utc_secs, b) as c_int,
        None => SBX_NCDXF_BAD_ARG,
    }
}

/// Fill `out` (at least `sbx_ncdxf_band_count()` entries) with the beacon
/// index on each band at `utc_secs`, in band order. Returns the count
/// written (5), or `SBX_NCDXF_BAD_ARG` for a null or short buffer.
///
/// # Safety
/// `out` is null or points to `cap` writable `uint32_t`.
#[no_mangle]
pub unsafe extern "C" fn sbx_ncdxf_on_now(utc_secs: u32, out: *mut u32, cap: c_int) -> c_int {
    if out.is_null() || cap < N_BANDS as c_int {
        return SBX_NCDXF_BAD_ARG;
    }
    let on = ncdxf::on_now(utc_secs);
    // SAFETY: the caller promises `out` points at `cap` >= N_BANDS u32s.
    let dst = unsafe { core::slice::from_raw_parts_mut(out, N_BANDS) };
    for (d, v) in dst.iter_mut().zip(on.iter()) {
        *d = *v as u32;
    }
    N_BANDS as c_int
}

// --- Range and bearing -------------------------------------------------

/// Distance (km) and initial bearing (degrees) from a position in
/// micro-degrees to beacon `beacon`. Writes `*dist_km` and `*bearing_deg`.
/// 0 on success, `SBX_NCDXF_BAD_ARG` for a bad beacon index or a null
/// output (nothing written then).
///
/// # Safety
/// `dist_km` and `bearing_deg` are null or point to writable values.
#[no_mangle]
pub unsafe extern "C" fn sbx_ncdxf_range_bearing_e6(
    lat_e6: i32,
    lon_e6: i32,
    beacon: c_int,
    dist_km: *mut u32,
    bearing_deg: *mut u32,
) -> c_int {
    if dist_km.is_null() || bearing_deg.is_null() {
        return SBX_NCDXF_BAD_ARG;
    }
    let Ok(idx) = usize::try_from(beacon) else {
        return SBX_NCDXF_BAD_ARG;
    };
    match range_bearing(Point::new(lat_e6, lon_e6), idx) {
        Some((d, b)) => {
            // SAFETY: both pointers checked non-null above.
            unsafe {
                *dist_km = d;
                *bearing_deg = u32::from(b);
            }
            0
        }
        None => SBX_NCDXF_BAD_ARG,
    }
}

/// As `sbx_ncdxf_range_bearing_e6` but from a NUL-terminated Maidenhead
/// locator. `SBX_NCDXF_BAD_GRID` for a bad locator.
///
/// # Safety
/// `grid` is null or a valid C string; the outputs are null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_ncdxf_range_bearing_grid(
    grid: *const c_char,
    beacon: c_int,
    dist_km: *mut u32,
    bearing_deg: *mut u32,
) -> c_int {
    if dist_km.is_null() || bearing_deg.is_null() {
        return SBX_NCDXF_BAD_ARG;
    }
    // SAFETY: as the caller promises.
    let Some(p) = (unsafe { point(grid) }) else {
        return SBX_NCDXF_BAD_GRID;
    };
    let Ok(idx) = usize::try_from(beacon) else {
        return SBX_NCDXF_BAD_ARG;
    };
    match range_bearing(p, idx) {
        Some((d, b)) => {
            // SAFETY: both pointers checked non-null above.
            unsafe {
                *dist_km = d;
                *bearing_deg = u32::from(b);
            }
            0
        }
        None => SBX_NCDXF_BAD_ARG,
    }
}

// --- Which did I hear --------------------------------------------------

/// Fill `out` (at least `sbx_ncdxf_band_count()` entries) with the "which
/// did I hear" table at `utc_secs` from the position `lat_e6`/`lon_e6`:
/// one row per band with the beacon that was on it, the matching
/// `levels[band]`, and the distance and bearing to it. `levels` must have
/// at least `sbx_ncdxf_band_count()` entries. Returns the count written
/// (5), or `SBX_NCDXF_BAD_ARG` for a null or short buffer.
///
/// # Safety
/// `levels` points to `n_levels` readable `int32_t`; `out` points to `cap`
/// writable `struct sbx_ncdxf_heard`; or either is null.
#[no_mangle]
pub unsafe extern "C" fn sbx_ncdxf_heard(
    utc_secs: u32,
    lat_e6: i32,
    lon_e6: i32,
    levels: *const i32,
    n_levels: c_int,
    out: *mut SbxNcdxfHeard,
    cap: c_int,
) -> c_int {
    if levels.is_null() || out.is_null() || n_levels < N_BANDS as c_int || cap < N_BANDS as c_int {
        return SBX_NCDXF_BAD_ARG;
    }
    // SAFETY: the caller promises the lengths above.
    let lv = unsafe { core::slice::from_raw_parts(levels, N_BANDS) };
    let from = Point::new(lat_e6, lon_e6);
    let mut lv16 = [0i16; N_BANDS];
    for (d, s) in lv16.iter_mut().zip(lv.iter()) {
        // Carry the level through, clamped to i16 so a wild input can't
        // overflow; it is the operator's own figure, not interpreted.
        *d = (*s).clamp(i32::from(i16::MIN), i32::from(i16::MAX)) as i16;
    }
    let mut rows = [Heard {
        band: 0,
        beacon: 0,
        level: 0,
        dist_km: 0,
        bearing_deg: 0,
    }; N_BANDS];
    ncdxf::heard_table(utc_secs, from, &lv16, &mut rows);
    // SAFETY: out points at cap >= N_BANDS entries.
    let dst = unsafe { core::slice::from_raw_parts_mut(out, N_BANDS) };
    for (d, r) in dst.iter_mut().zip(rows.iter()) {
        *d = SbxNcdxfHeard {
            band: r.band as u32,
            beacon: r.beacon as u32,
            level: i32::from(r.level),
            dist_km: r.dist_km,
            bearing_deg: u32::from(r.bearing_deg),
        };
    }
    N_BANDS as c_int
}

#[cfg(test)]
mod tests {
    use super::*;
    use ncdxf::{distance_km, BANDS};

    #[test]
    fn c_strings_match_crate_table() {
        // The FFI's NUL-terminated callsigns/QTH mirror the crate's table.
        assert_eq!(CALLS_C.len(), N_BEACONS);
        assert_eq!(QTH_C.len(), N_BEACONS);
        for i in 0..N_BEACONS {
            assert_eq!(CALLS_C[i].trim_end_matches('\0'), BEACONS[i].call);
            assert_eq!(QTH_C[i].trim_end_matches('\0'), BEACONS[i].qth);
        }
        for (i, b) in BANDS.iter().enumerate() {
            assert_eq!(BAND_CNAMES[i].trim_end_matches('\0'), b.name());
        }
    }

    #[test]
    fn tables_and_lookups() {
        assert_eq!(sbx_ncdxf_beacon_count(), 18);
        assert_eq!(sbx_ncdxf_band_count(), 5);
        assert_eq!(sbx_ncdxf_band_khz(0), 14_100);
        assert_eq!(sbx_ncdxf_band_khz(4), 28_200);
        assert_eq!(sbx_ncdxf_band_khz(5), 0);
        unsafe {
            assert_eq!(
                CStr::from_ptr(sbx_ncdxf_band_name(0)).to_str().unwrap(),
                "20m"
            );
            assert_eq!(CStr::from_ptr(sbx_ncdxf_call(0)).to_str().unwrap(), "4U1UN");
            assert_eq!(CStr::from_ptr(sbx_ncdxf_call(13)).to_str().unwrap(), "OH2B");
            assert_eq!(
                CStr::from_ptr(sbx_ncdxf_qth(0)).to_str().unwrap(),
                "United Nations, New York"
            );
            assert_eq!(CStr::from_ptr(sbx_ncdxf_call(99)).to_bytes().len(), 0);
            assert_eq!(CStr::from_ptr(sbx_ncdxf_qth(-1)).to_bytes().len(), 0);
        }
        assert_eq!(sbx_ncdxf_lat_e6(0), 40_750_000);
        assert_eq!(sbx_ncdxf_lon_e6(0), -73_966_667);
        assert_eq!(sbx_ncdxf_lat_e6(99), 0);
    }

    #[test]
    fn slot_and_on_band() {
        assert_eq!(sbx_ncdxf_slot(0), 0);
        assert_eq!(sbx_ncdxf_slot(179), 17);
        assert_eq!(sbx_ncdxf_slot(180), 0);
        assert_eq!(sbx_ncdxf_secs_into_slot(7), 7);
        // Slot 0, 20 m is beacon 0; 10 m is beacon 14.
        assert_eq!(sbx_ncdxf_on_band(0, 0), 0);
        assert_eq!(sbx_ncdxf_on_band(0, 4), 14);
        assert_eq!(sbx_ncdxf_on_band(0, 5), SBX_NCDXF_BAD_ARG);
        assert_eq!(sbx_ncdxf_on_band(0, -1), SBX_NCDXF_BAD_ARG);
    }

    #[test]
    fn on_now_fills_and_refuses() {
        let mut buf = [99u32; 5];
        assert_eq!(unsafe { sbx_ncdxf_on_now(0, buf.as_mut_ptr(), 5) }, 5);
        assert_eq!(buf, [0, 17, 16, 15, 14]);
        // Short buffer and null refused, nothing written.
        let mut two = [7u32; 2];
        assert_eq!(
            unsafe { sbx_ncdxf_on_now(0, two.as_mut_ptr(), 2) },
            SBX_NCDXF_BAD_ARG
        );
        assert_eq!(two, [7, 7]);
        assert_eq!(
            unsafe { sbx_ncdxf_on_now(0, core::ptr::null_mut(), 5) },
            SBX_NCDXF_BAD_ARG
        );
    }

    #[test]
    fn range_bearing_grid_and_e6() {
        let mut d = 0u32;
        let mut b = 0u32;
        // From FN42 to beacon 0 (4U1UN, New York).
        assert_eq!(
            unsafe { sbx_ncdxf_range_bearing_grid(c"FN42".as_ptr(), 0, &mut d, &mut b) },
            0
        );
        assert!((200..=500).contains(&d), "dist {d}");
        assert!(b < 360);
        // Same via the e6 entry point (FN42 centre).
        let mut d2 = 0u32;
        let mut b2 = 0u32;
        assert_eq!(
            unsafe { sbx_ncdxf_range_bearing_e6(42_500_000, -71_000_000, 0, &mut d2, &mut b2) },
            0
        );
        assert_eq!((d, b), (d2, b2));
        // Bad grid, bad beacon, null output.
        assert_eq!(
            unsafe { sbx_ncdxf_range_bearing_grid(c"nope".as_ptr(), 0, &mut d, &mut b) },
            SBX_NCDXF_BAD_GRID
        );
        assert_eq!(
            unsafe { sbx_ncdxf_range_bearing_grid(c"FN42".as_ptr(), 99, &mut d, &mut b) },
            SBX_NCDXF_BAD_ARG
        );
        assert_eq!(
            unsafe { sbx_ncdxf_range_bearing_e6(0, 0, 0, core::ptr::null_mut(), &mut b) },
            SBX_NCDXF_BAD_ARG
        );
    }

    #[test]
    fn heard_table_fills_and_refuses() {
        let levels = [5i32, 3, 9, 0, -1];
        let mut out = [SbxNcdxfHeard::default(); 5];
        let n = unsafe {
            sbx_ncdxf_heard(
                20,
                42_500_000,
                -71_000_000,
                levels.as_ptr(),
                5,
                out.as_mut_ptr(),
                5,
            )
        };
        assert_eq!(n, 5);
        // Slot 2: 15 m is beacon 0 (4U1UN).
        assert_eq!(out[2].beacon, 0);
        for i in 0..5 {
            assert_eq!(out[i].band, i as u32);
            assert_eq!(out[i].level, levels[i]);
            assert_eq!(out[i].beacon as usize, beacon_on(20, BANDS[i]));
            assert_eq!(
                out[i].dist_km,
                distance_km(
                    Point::new(42_500_000, -71_000_000),
                    BEACONS[out[i].beacon as usize].point
                )
            );
        }
        // Short levels, short out, nulls all refused.
        assert_eq!(
            unsafe { sbx_ncdxf_heard(20, 0, 0, levels.as_ptr(), 3, out.as_mut_ptr(), 5) },
            SBX_NCDXF_BAD_ARG
        );
        assert_eq!(
            unsafe { sbx_ncdxf_heard(20, 0, 0, levels.as_ptr(), 5, out.as_mut_ptr(), 2) },
            SBX_NCDXF_BAD_ARG
        );
        assert_eq!(
            unsafe { sbx_ncdxf_heard(20, 0, 0, core::ptr::null(), 5, out.as_mut_ptr(), 5) },
            SBX_NCDXF_BAD_ARG
        );
    }
}
