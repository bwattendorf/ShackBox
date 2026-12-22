//! C interface for the beacon settings blocks (see
//! `include/shackbox_beacon.h`): a fixed APRS position for when there is
//! no GPS fix, SmartBeaconing tuning with documented ranges, and the WSPR
//! transmit interval and offset.
//!
//! Each block is a single global used from one task. Setters validate and
//! refuse (return -1), never clamp. `*_to_bytes` serializes into a buffer
//! the caller lends for the settings file; `*_from_bytes` loads one back
//! and is forgiving (a short or corrupt buffer defaults safely). Integers
//! and pointers only: no float crosses this interface.

use aprs::beacon::{FixedPos, SmartBeaconSettings, WsprTxSettings};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};

struct G<T>(UnsafeCell<T>);
// One task only.
unsafe impl<T> Sync for G<T> {}

static FIXED: G<FixedPos> = G(UnsafeCell::new(FixedPos::disabled()));
static SB: G<SmartBeaconSettings> = G(UnsafeCell::new(SmartBeaconSettings::CAR));
static WSPR: G<WsprTxSettings> = G(UnsafeCell::new(WsprTxSettings::DEFAULT));

fn fixed() -> &'static mut FixedPos {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *FIXED.0.get() }
}
fn sb() -> &'static mut SmartBeaconSettings {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *SB.0.get() }
}
fn wspr() -> &'static mut WsprTxSettings {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *WSPR.0.get() }
}

/// Serialize into a caller buffer, returning bytes written or -1 if the
/// pointer is null or the buffer is too small. `scratch` is a small on-stack
/// copy so we never form a slice from a null pointer.
fn write_out(out: *mut u8, cap: c_int, src: &[u8]) -> c_int {
    if out.is_null() || cap < 0 || (cap as usize) < src.len() {
        return -1;
    }
    // SAFETY: the caller promises `out` points at `cap` writable bytes.
    let dst = unsafe { core::slice::from_raw_parts_mut(out, src.len()) };
    dst.copy_from_slice(src);
    src.len() as c_int
}

/// Read a caller buffer into a slice, empty when the pointer is null.
fn read_in<'a>(buf: *const u8, len: c_int) -> &'a [u8] {
    if buf.is_null() || len <= 0 {
        return &[];
    }
    // SAFETY: the caller promises `buf` points at `len` readable bytes.
    unsafe { core::slice::from_raw_parts(buf, len as usize) }
}

// --- Fixed position ----------------------------------------------------

/// Set the fixed position from a latitude and longitude in millionths of a
/// degree (north and east positive). 0 on success, -1 if out of range.
#[no_mangle]
pub extern "C" fn sbx_beacon_fixed_set_latlon(lat_e6: i32, lon_e6: i32) -> c_int {
    match FixedPos::from_latlon_e6(lat_e6, lon_e6) {
        Ok(p) => {
            *fixed() = p;
            0
        }
        Err(_) => -1,
    }
}

/// Set the fixed position from a NUL-terminated 4- or 6-character
/// Maidenhead locator. 0 on success, -1 if the string is null or not a
/// valid locator.
///
/// # Safety
/// `grid` must be a valid NUL-terminated C string or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_beacon_fixed_set_grid(grid: *const c_char) -> c_int {
    if grid.is_null() {
        return -1;
    }
    // SAFETY: the caller promises a NUL-terminated string.
    let s = match unsafe { CStr::from_ptr(grid) }.to_str() {
        Ok(s) => s,
        Err(_) => return -1,
    };
    match FixedPos::from_grid(s) {
        Ok(p) => {
            *fixed() = p;
            0
        }
        Err(_) => -1,
    }
}

/// Clear the fixed position (back to disabled).
#[no_mangle]
pub extern "C" fn sbx_beacon_fixed_disable() {
    *fixed() = FixedPos::disabled();
}

/// 1 if a fixed position is set and enabled, else 0.
#[no_mangle]
pub extern "C" fn sbx_beacon_fixed_enabled() -> c_int {
    fixed().is_enabled() as c_int
}

/// The fixed latitude in millionths of a degree (0 when disabled).
#[no_mangle]
pub extern "C" fn sbx_beacon_fixed_lat_e6() -> i32 {
    fixed().lat_e6()
}

/// The fixed longitude in millionths of a degree (0 when disabled).
#[no_mangle]
pub extern "C" fn sbx_beacon_fixed_lon_e6() -> i32 {
    fixed().lon_e6()
}

/// Serialize the fixed position; returns bytes written or -1.
#[no_mangle]
pub extern "C" fn sbx_beacon_fixed_to_bytes(out: *mut u8, cap: c_int) -> c_int {
    let mut b = [0u8; FixedPos::BYTES];
    let n = fixed().to_bytes(&mut b);
    write_out(out, cap, &b[..n])
}

/// Load the fixed position from a settings buffer (forgiving: a short or
/// out-of-range buffer loads as disabled).
#[no_mangle]
pub extern "C" fn sbx_beacon_fixed_from_bytes(buf: *const u8, len: c_int) {
    *fixed() = FixedPos::from_bytes(read_in(buf, len));
}

// --- SmartBeaconing ----------------------------------------------------

/// Set the SmartBeaconing tuning. Speeds in km/h, rates and times in
/// seconds, the turn angle in degrees. 0 on success, -1 if any field is
/// out of its documented range (see the header). Nothing is clamped.
#[no_mangle]
pub extern "C" fn sbx_beacon_sb_set(
    low_speed: c_int,
    high_speed: c_int,
    slow_rate: c_int,
    fast_rate: c_int,
    turn_angle: c_int,
    turn_slope: c_int,
    turn_time: c_int,
) -> c_int {
    let (Ok(low), Ok(high), Ok(slow), Ok(fast), Ok(angle), Ok(slope), Ok(time)) = (
        u16::try_from(low_speed),
        u16::try_from(high_speed),
        u16::try_from(slow_rate),
        u16::try_from(fast_rate),
        u8::try_from(turn_angle),
        u16::try_from(turn_slope),
        u16::try_from(turn_time),
    ) else {
        return -1;
    };
    match SmartBeaconSettings::new(low, high, slow, fast, angle, slope, time) {
        Ok(s) => {
            *sb() = s;
            0
        }
        Err(_) => -1,
    }
}

/// SmartBeaconing low speed, km/h.
#[no_mangle]
pub extern "C" fn sbx_beacon_sb_low_speed() -> c_int {
    sb().low_speed as c_int
}
/// SmartBeaconing high speed, km/h.
#[no_mangle]
pub extern "C" fn sbx_beacon_sb_high_speed() -> c_int {
    sb().high_speed as c_int
}
/// SmartBeaconing slow rate, seconds.
#[no_mangle]
pub extern "C" fn sbx_beacon_sb_slow_rate() -> c_int {
    sb().slow_rate as c_int
}
/// SmartBeaconing fast rate, seconds.
#[no_mangle]
pub extern "C" fn sbx_beacon_sb_fast_rate() -> c_int {
    sb().fast_rate as c_int
}
/// SmartBeaconing turn angle, degrees.
#[no_mangle]
pub extern "C" fn sbx_beacon_sb_turn_angle() -> c_int {
    sb().turn_angle as c_int
}
/// SmartBeaconing turn slope.
#[no_mangle]
pub extern "C" fn sbx_beacon_sb_turn_slope() -> c_int {
    sb().turn_slope as c_int
}
/// SmartBeaconing turn time, seconds.
#[no_mangle]
pub extern "C" fn sbx_beacon_sb_turn_time() -> c_int {
    sb().turn_time as c_int
}

/// Serialize the SmartBeaconing block; returns bytes written or -1.
#[no_mangle]
pub extern "C" fn sbx_beacon_sb_to_bytes(out: *mut u8, cap: c_int) -> c_int {
    let mut b = [0u8; SmartBeaconSettings::BYTES + 2];
    let n = sb().to_bytes(&mut b);
    write_out(out, cap, &b[..n])
}

/// Load the SmartBeaconing block (forgiving: short or out-of-range defaults
/// to the car tuning).
#[no_mangle]
pub extern "C" fn sbx_beacon_sb_from_bytes(buf: *const u8, len: c_int) {
    *sb() = SmartBeaconSettings::from_bytes(read_in(buf, len));
}

// --- WSPR transmit -----------------------------------------------------

/// Set the WSPR transmit interval (minutes; 0 = manual, else even and
/// at most 120) and offset (Hz within the 200 Hz sub-band, 0..=200). 0 on
/// success, -1 if out of range.
#[no_mangle]
pub extern "C" fn sbx_beacon_wspr_set(interval_min: c_int, offset_hz: c_int) -> c_int {
    let (Ok(iv), Ok(off)) = (u16::try_from(interval_min), u16::try_from(offset_hz)) else {
        return -1;
    };
    match WsprTxSettings::new(iv, off) {
        Ok(s) => {
            *wspr() = s;
            0
        }
        Err(_) => -1,
    }
}

/// The WSPR transmit interval in minutes (0 = manual).
#[no_mangle]
pub extern "C" fn sbx_beacon_wspr_interval_min() -> c_int {
    wspr().interval_min as c_int
}

/// The WSPR transmit offset in hertz within the sub-band.
#[no_mangle]
pub extern "C" fn sbx_beacon_wspr_offset_hz() -> c_int {
    wspr().offset_hz as c_int
}

/// Serialize the WSPR transmit block; returns bytes written or -1.
#[no_mangle]
pub extern "C" fn sbx_beacon_wspr_to_bytes(out: *mut u8, cap: c_int) -> c_int {
    let mut b = [0u8; WsprTxSettings::BYTES];
    let n = wspr().to_bytes(&mut b);
    write_out(out, cap, &b[..n])
}

/// Load the WSPR transmit block (forgiving: short or out-of-range defaults
/// to every 10 minutes, centred).
#[no_mangle]
pub extern "C" fn sbx_beacon_wspr_from_bytes(buf: *const u8, len: c_int) {
    *wspr() = WsprTxSettings::from_bytes(read_in(buf, len));
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fixed_set_get_and_round_trip() {
        assert_eq!(sbx_beacon_fixed_set_latlon(42_360_000, -71_060_000), 0);
        assert_eq!(sbx_beacon_fixed_enabled(), 1);
        assert_eq!(sbx_beacon_fixed_lat_e6(), 42_360_000);
        assert_eq!(sbx_beacon_fixed_lon_e6(), -71_060_000);
        // Out of range refused, state unchanged.
        assert_eq!(sbx_beacon_fixed_set_latlon(91_000_000, 0), -1);
        assert_eq!(sbx_beacon_fixed_lat_e6(), 42_360_000);

        let mut buf = [0u8; FixedPos::BYTES];
        assert_eq!(
            sbx_beacon_fixed_to_bytes(buf.as_mut_ptr(), buf.len() as c_int),
            FixedPos::BYTES as c_int
        );
        sbx_beacon_fixed_disable();
        assert_eq!(sbx_beacon_fixed_enabled(), 0);
        sbx_beacon_fixed_from_bytes(buf.as_ptr(), buf.len() as c_int);
        assert_eq!(sbx_beacon_fixed_enabled(), 1);
        assert_eq!(sbx_beacon_fixed_lat_e6(), 42_360_000);

        // Null and too-small buffers are safe.
        assert_eq!(sbx_beacon_fixed_to_bytes(core::ptr::null_mut(), 9), -1);
        assert_eq!(
            sbx_beacon_fixed_to_bytes(buf.as_mut_ptr(), 3),
            -1
        );
        sbx_beacon_fixed_from_bytes(core::ptr::null(), 0);
        assert_eq!(sbx_beacon_fixed_enabled(), 0);

        // Grid setter (same global, so kept in this one test to avoid a
        // cross-test race).
        assert_eq!(unsafe { sbx_beacon_fixed_set_grid(c"FN42".as_ptr()) }, 0);
        assert_eq!(sbx_beacon_fixed_lat_e6(), 42_500_000);
        assert_eq!(sbx_beacon_fixed_lon_e6(), -71_000_000);
        assert_eq!(unsafe { sbx_beacon_fixed_set_grid(c"ZZ99".as_ptr()) }, -1);
        assert_eq!(unsafe { sbx_beacon_fixed_set_grid(core::ptr::null()) }, -1);
    }

    #[test]
    fn sb_set_get_round_trip_and_refuse() {
        assert_eq!(sbx_beacon_sb_set(8, 100, 1200, 30, 30, 200, 20), 0);
        assert_eq!(sbx_beacon_sb_low_speed(), 8);
        assert_eq!(sbx_beacon_sb_high_speed(), 100);
        assert_eq!(sbx_beacon_sb_slow_rate(), 1200);
        assert_eq!(sbx_beacon_sb_fast_rate(), 30);
        assert_eq!(sbx_beacon_sb_turn_angle(), 30);
        assert_eq!(sbx_beacon_sb_turn_slope(), 200);
        assert_eq!(sbx_beacon_sb_turn_time(), 20);
        // Out of range and negative both refused, unchanged.
        assert_eq!(sbx_beacon_sb_set(0, 100, 1200, 30, 30, 200, 20), -1);
        assert_eq!(sbx_beacon_sb_set(-1, 100, 1200, 30, 30, 200, 20), -1);
        assert_eq!(sbx_beacon_sb_low_speed(), 8);

        let mut buf = [0u8; SmartBeaconSettings::BYTES + 2];
        let n = sbx_beacon_sb_to_bytes(buf.as_mut_ptr(), buf.len() as c_int);
        assert_eq!(n, (SmartBeaconSettings::BYTES + 2) as c_int);
        assert_eq!(sbx_beacon_sb_set(5, 90, 1800, 60, 28, 255, 15), 0);
        sbx_beacon_sb_from_bytes(buf.as_ptr(), n);
        assert_eq!(sbx_beacon_sb_low_speed(), 8);
        assert_eq!(sbx_beacon_sb_turn_slope(), 200);
    }

    #[test]
    fn wspr_set_get_round_trip_and_refuse() {
        assert_eq!(sbx_beacon_wspr_set(4, 150), 0);
        assert_eq!(sbx_beacon_wspr_interval_min(), 4);
        assert_eq!(sbx_beacon_wspr_offset_hz(), 150);
        assert_eq!(sbx_beacon_wspr_set(0, 0), 0); // manual
        assert_eq!(sbx_beacon_wspr_set(3, 0), -1); // odd
        assert_eq!(sbx_beacon_wspr_set(10, 201), -1); // offset
        assert_eq!(sbx_beacon_wspr_set(-2, 0), -1); // negative
        assert_eq!(sbx_beacon_wspr_set(4, 150), 0);
        let mut buf = [0u8; WsprTxSettings::BYTES];
        assert_eq!(
            sbx_beacon_wspr_to_bytes(buf.as_mut_ptr(), buf.len() as c_int),
            WsprTxSettings::BYTES as c_int
        );
        sbx_beacon_wspr_from_bytes(core::ptr::null(), 0); // defaults
        assert_eq!(sbx_beacon_wspr_interval_min(), 10);
        sbx_beacon_wspr_from_bytes(buf.as_ptr(), buf.len() as c_int);
        assert_eq!(sbx_beacon_wspr_offset_hz(), 150);
    }
}
