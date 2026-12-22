//! C interface for the HF propagation estimate (see
//! `include/shackbox_prop.h` and the `propagation` crate).
//!
//! Stateless: every call takes two Maidenhead locators (NUL-terminated),
//! the 10.7 cm flux in tenths of a solar flux unit, the planetary K index
//! in tenths (Kp 0..9), and a time, and returns integers. It is an
//! estimate, never measured data. No network, no transmit. Integers and
//! pointers only; safe to call from any one task.

use core::ffi::{c_char, c_int, CStr};
use propagation::{self as prop, BandState, Point, Solar};

/// One path estimate (C: `struct sbx_prop_est`). All kHz / km, no floats.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxPropEst {
    /// Ground range used, km.
    pub dist_km: u32,
    /// Hops the path takes.
    pub hops: u32,
    /// Maximum usable frequency, kHz.
    pub muf_khz: u32,
    /// Lowest usable frequency (daytime absorption), kHz; 0 at night.
    pub luf_khz: u32,
    /// Mid-point foF2 used, kHz.
    pub fof2_khz: u32,
    /// Sunspot number the flux implies (Covington).
    pub ssn: u32,
    /// 1 if the Sun is up at the path mid-point, else 0.
    pub day: u32,
}

/// Band state codes.
pub const SBX_PROP_ABSORBED: c_int = 0;
pub const SBX_PROP_OPEN: c_int = 1;
pub const SBX_PROP_CLOSED: c_int = 2;
/// A locator could not be read.
pub const SBX_PROP_BAD_GRID: c_int = -1;
/// A null or short output buffer.
pub const SBX_PROP_BAD_ARG: c_int = -2;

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
    prop::grid::to_point(s.to_bytes())
}

fn state_code(s: BandState) -> c_int {
    match s {
        BandState::Absorbed => SBX_PROP_ABSORBED,
        BandState::Open => SBX_PROP_OPEN,
        BandState::Closed => SBX_PROP_CLOSED,
    }
}

/// 1 if `grid` is a valid 4- or 6-character locator, else 0.
///
/// # Safety
/// `grid` is null or a valid NUL-terminated C string.
#[no_mangle]
pub unsafe extern "C" fn sbx_prop_grid_valid(grid: *const c_char) -> c_int {
    // SAFETY: as the caller promises.
    c_int::from(unsafe { point(grid) }.is_some())
}

/// Fill `out` with the estimate for the path from `grid_a` to `grid_b`.
/// `long_path` non-zero uses the long way round. 0 ok, `SBX_PROP_BAD_GRID`
/// for a bad locator, `SBX_PROP_BAD_ARG` for a null `out` (nothing
/// written in either case).
///
/// # Safety
/// `grid_a`, `grid_b` are null or valid C strings; `out` is null or points
/// to a writable `struct sbx_prop_est`.
#[no_mangle]
pub unsafe extern "C" fn sbx_prop_estimate(
    grid_a: *const c_char,
    grid_b: *const c_char,
    sfi_x10: u16,
    kp_x10: u16,
    utc_secs: u32,
    long_path: c_int,
    out: *mut SbxPropEst,
) -> c_int {
    if out.is_null() {
        return SBX_PROP_BAD_ARG;
    }
    // SAFETY: the caller promises valid C strings or null.
    let (Some(a), Some(b)) = (unsafe { point(grid_a) }, unsafe { point(grid_b) }) else {
        return SBX_PROP_BAD_GRID;
    };
    let s = Solar::new(sfi_x10, kp_x10);
    let e = if long_path != 0 {
        prop::estimate_long(a, b, s, utc_secs)
    } else {
        prop::estimate(a, b, s, utc_secs)
    };
    let v = SbxPropEst {
        dist_km: e.dist_km,
        hops: u32::from(e.hops),
        muf_khz: e.muf_khz,
        luf_khz: e.luf_khz,
        fof2_khz: e.fof2_khz,
        ssn: u32::from(e.ssn),
        day: u32::from(e.day),
    };
    // SAFETY: out is non-null and writable per the contract.
    unsafe { out.write(v) };
    0
}

/// How many HF bands the band calls cover.
#[no_mangle]
pub extern "C" fn sbx_prop_band_count() -> c_int {
    prop::NBANDS as c_int
}

/// The name of band `i` ("160m" ...) as a NUL-terminated C string, or ""
/// if out of range.
#[no_mangle]
pub extern "C" fn sbx_prop_band_name(i: c_int) -> *const c_char {
    usize::try_from(i)
        .ok()
        .and_then(|i| BAND_CNAMES.get(i))
        .map_or(c"".as_ptr(), |s| s.as_ptr().cast())
}

/// The representative dial frequency of band `i`, kHz (0 if out of range).
#[no_mangle]
pub extern "C" fn sbx_prop_band_khz(i: c_int) -> u32 {
    usize::try_from(i)
        .ok()
        .and_then(|i| prop::BANDS.get(i))
        .map_or(0, |b| b.khz)
}

/// NUL-terminated copies of the band names, index-aligned with
/// `propagation::BANDS`, so the C side gets a stable C string.
const BAND_CNAMES: [&str; prop::NBANDS] = [
    "160m\0", "80m\0", "60m\0", "40m\0", "30m\0", "20m\0", "17m\0", "15m\0", "12m\0", "10m\0",
];

/// The state of band `i` on this path and moment: `SBX_PROP_ABSORBED`,
/// `_OPEN` or `_CLOSED`, `SBX_PROP_BAD_GRID` for a bad locator or
/// `SBX_PROP_BAD_ARG` for a band index out of range.
///
/// # Safety
/// `grid_a`, `grid_b` are null or valid C strings.
#[no_mangle]
pub unsafe extern "C" fn sbx_prop_band_state(
    grid_a: *const c_char,
    grid_b: *const c_char,
    sfi_x10: u16,
    kp_x10: u16,
    utc_secs: u32,
    long_path: c_int,
    band: c_int,
) -> c_int {
    let Some(b) = usize::try_from(band).ok().and_then(|i| prop::BANDS.get(i)) else {
        return SBX_PROP_BAD_ARG;
    };
    // SAFETY: valid C strings or null.
    let (Some(pa), Some(pb)) = (unsafe { point(grid_a) }, unsafe { point(grid_b) }) else {
        return SBX_PROP_BAD_GRID;
    };
    let s = Solar::new(sfi_x10, kp_x10);
    let e = if long_path != 0 {
        prop::estimate_long(pa, pb, s, utc_secs)
    } else {
        prop::estimate(pa, pb, s, utc_secs)
    };
    state_code(prop::band_state(&e, b.khz))
}

/// Fill `masks` (`len` entries, must be at least `sbx_prop_band_count()`)
/// with a 24-bit mask per band of the UTC hours it is open on day `doy`
/// (bit `h` set = open at hour `h`), short path. Returns the number of
/// bands written, `SBX_PROP_BAD_GRID` for a bad locator or
/// `SBX_PROP_BAD_ARG` for a null or short buffer (nothing written).
///
/// # Safety
/// `grid_a`, `grid_b` are null or valid C strings; `masks` is null or
/// points to `len` writable `uint32_t`.
#[no_mangle]
pub unsafe extern "C" fn sbx_prop_band_open_mask(
    grid_a: *const c_char,
    grid_b: *const c_char,
    sfi_x10: u16,
    kp_x10: u16,
    doy: u16,
    masks: *mut u32,
    len: c_int,
) -> c_int {
    if masks.is_null() || len < prop::NBANDS as c_int {
        return SBX_PROP_BAD_ARG;
    }
    // SAFETY: valid C strings or null.
    let (Some(a), Some(b)) = (unsafe { point(grid_a) }, unsafe { point(grid_b) }) else {
        return SBX_PROP_BAD_GRID;
    };
    let m = prop::band_open_mask(a, b, Solar::new(sfi_x10, kp_x10), doy);
    for (i, v) in m.iter().enumerate() {
        // SAFETY: i < NBANDS <= len, masks has len writable entries.
        unsafe { masks.add(i).write(*v) };
    }
    prop::NBANDS as c_int
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn grid_check() {
        unsafe {
            assert_eq!(sbx_prop_grid_valid(c"FN42".as_ptr()), 1);
            assert_eq!(sbx_prop_grid_valid(c"FN42hn".as_ptr()), 1);
            assert_eq!(sbx_prop_grid_valid(c"nope".as_ptr()), 0);
            assert_eq!(sbx_prop_grid_valid(core::ptr::null()), 0);
        }
    }

    #[test]
    fn estimate_and_errors() {
        let mut out = SbxPropEst::default();
        unsafe {
            // London to Sydney, moderate conditions, a fixed time.
            let r = sbx_prop_estimate(
                c"IO91".as_ptr(),
                c"QF56".as_ptr(),
                1500,
                20,
                1_781_956_800,
                0,
                &mut out,
            );
            assert_eq!(r, 0);
            assert!(out.muf_khz > 0 && out.fof2_khz > 0);
            assert!(out.hops >= 1);
            // Bad grid, nothing usable.
            assert_eq!(
                sbx_prop_estimate(c"bad".as_ptr(), c"QF56".as_ptr(), 1500, 20, 0, 0, &mut out),
                SBX_PROP_BAD_GRID
            );
            // Null out.
            assert_eq!(
                sbx_prop_estimate(
                    c"IO91".as_ptr(),
                    c"QF56".as_ptr(),
                    1500,
                    20,
                    0,
                    0,
                    core::ptr::null_mut()
                ),
                SBX_PROP_BAD_ARG
            );
            // Long path is longer.
            let mut lp = SbxPropEst::default();
            sbx_prop_estimate(
                c"IO91".as_ptr(),
                c"QF56".as_ptr(),
                1500,
                20,
                1_781_956_800,
                1,
                &mut lp,
            );
            assert!(lp.dist_km > out.dist_km);
        }
    }

    #[test]
    fn bands_and_masks() {
        assert_eq!(sbx_prop_band_count(), prop::NBANDS as c_int);
        assert_eq!(sbx_prop_band_khz(0), 1_900);
        assert_eq!(sbx_prop_band_khz(999), 0);
        unsafe {
            let n = sbx_prop_band_name(5);
            assert_eq!(CStr::from_ptr(n).to_str().unwrap(), "20m");
            let mut masks = [0u32; prop::NBANDS];
            let r = sbx_prop_band_open_mask(
                c"FN42".as_ptr(),
                c"IO91".as_ptr(),
                1300,
                20,
                81,
                masks.as_mut_ptr(),
                masks.len() as c_int,
            );
            assert_eq!(r, prop::NBANDS as c_int);
            // A short buffer is refused.
            assert_eq!(
                sbx_prop_band_open_mask(
                    c"FN42".as_ptr(),
                    c"IO91".as_ptr(),
                    1300,
                    20,
                    81,
                    masks.as_mut_ptr(),
                    2
                ),
                SBX_PROP_BAD_ARG
            );
        }
    }

    #[test]
    fn band_state_codes() {
        unsafe {
            let c = sbx_prop_band_state(
                c"IO91".as_ptr(),
                c"QF56".as_ptr(),
                1500,
                20,
                1_781_956_800,
                0,
                5,
            );
            assert!((SBX_PROP_ABSORBED..=SBX_PROP_CLOSED).contains(&c));
            assert_eq!(
                sbx_prop_band_state(c"IO91".as_ptr(), c"QF56".as_ptr(), 1500, 20, 0, 0, 99),
                SBX_PROP_BAD_ARG
            );
        }
    }
}
