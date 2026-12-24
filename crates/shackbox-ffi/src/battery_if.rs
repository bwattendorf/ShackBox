//! C interface for the battery time-left estimator (see
//! `include/shackbox_battery.h` and the `battery` crate): a caller-owned
//! `struct sbx_battery`, fed one reading at a time, that answers "about how
//! many minutes are left" or says why it cannot. Integers only: millivolts,
//! milliamps (negative = charging), milliseconds, per-mille state of charge.

use battery::Estimator;
use core::ffi::c_int;

/// C: `struct sbx_battery`. The estimator state, laid out for C to hold.
pub type SbxBattery = Estimator;

/// Set up `out` for a pack of `capacity_mah` (e.g. SBX_BATT_BP272_MAH) and
/// `cutoff_mv` (the voltage treated as empty). Both are clamped to sane
/// ranges. Returns 0, or -1 if `out` is NULL.
///
/// # Safety
/// `out` points to a writable `struct sbx_battery`.
#[no_mangle]
pub unsafe extern "C" fn sbx_batt_init(
    out: *mut SbxBattery,
    capacity_mah: c_int,
    cutoff_mv: c_int,
) -> c_int {
    let Some(out) = (unsafe { out.as_mut() }) else {
        return -1;
    };
    let cap = u16::try_from(capacity_mah).unwrap_or(battery::BP272_MIN_MAH);
    let cut = u16::try_from(cutoff_mv).unwrap_or(battery::DEFAULT_CUTOFF_MV);
    *out = Estimator::new(cap, cut);
    0
}

/// Drop the smoothed history but keep the configuration.
///
/// # Safety
/// `e` is NULL or points to a `struct sbx_battery`.
#[no_mangle]
pub unsafe extern "C" fn sbx_batt_reset(e: *mut SbxBattery) {
    if let Some(e) = unsafe { e.as_mut() } {
        e.reset();
    }
}

/// Feed one reading: `t_ms` a monotonic clock, `mv` the pack voltage, `ma`
/// the draw (negative = charging), `tx` non-zero while transmitting.
/// Returns 0, -1 for a NULL pointer, or -2 if the voltage is outside a real
/// pack's range (the reading is then ignored).
///
/// # Safety
/// `e` points to a `struct sbx_battery`.
#[no_mangle]
pub unsafe extern "C" fn sbx_batt_push(
    e: *mut SbxBattery,
    t_ms: u32,
    mv: c_int,
    ma: c_int,
    tx: c_int,
) -> c_int {
    let Some(e) = (unsafe { e.as_mut() }) else {
        return -1;
    };
    match e.push(t_ms, mv, ma, tx != 0) {
        Ok(()) => 0,
        Err(_) => -2,
    }
}

/// Feed one reading taken on external DC (the 13.8 V jack or USB-C power),
/// not the pack: `t_ms` a monotonic clock, `mv` the supply voltage, `ma` the
/// draw (kept for symmetry, not used). Marks the source external. Returns 0,
/// -1 for a NULL pointer, or -2 if the voltage is outside the external range
/// (the reading is then ignored).
///
/// # Safety
/// `e` points to a `struct sbx_battery`.
#[no_mangle]
pub unsafe extern "C" fn sbx_batt_push_external(
    e: *mut SbxBattery,
    t_ms: u32,
    mv: c_int,
    ma: c_int,
) -> c_int {
    let Some(e) = (unsafe { e.as_mut() }) else {
        return -1;
    };
    match e.push_external(t_ms, mv, ma) {
        Ok(()) => 0,
        Err(_) => -2,
    }
}

/// The rate-limited minutes left to show at `now_ms`: a value >= 0, or a
/// negated reason code (-SBX_BATT_E_*). INT32_MIN if `e` is NULL.
///
/// # Safety
/// `e` points to a `struct sbx_battery`.
#[no_mangle]
pub unsafe extern "C" fn sbx_batt_minutes(e: *mut SbxBattery, now_ms: u32) -> c_int {
    let Some(e) = (unsafe { e.as_mut() }) else {
        return c_int::MIN;
    };
    e.minutes(now_ms).to_code()
}

/// The state of charge in per-mille (0..1000), or a negated reason code
/// (only -SBX_BATT_E_SPARSE, -_IMPLAUSIBLE or -_UNSETTLED; it does not
/// depend on the load). INT32_MIN if `e` is NULL.
///
/// # Safety
/// `e` points to a `struct sbx_battery`.
#[no_mangle]
pub unsafe extern "C" fn sbx_batt_soc_permille(e: *const SbxBattery) -> c_int {
    let Some(e) = (unsafe { e.as_ref() }) else {
        return c_int::MIN;
    };
    e.soc().to_code()
}

/// The resting (open-circuit) pack voltage in mV, corrected for the receive
/// load, or -1 before any receive reading. INT32_MIN if `e` is NULL.
///
/// # Safety
/// `e` points to a `struct sbx_battery`.
#[no_mangle]
pub unsafe extern "C" fn sbx_batt_resting_mv(e: *const SbxBattery) -> c_int {
    let Some(e) = (unsafe { e.as_ref() }) else {
        return c_int::MIN;
    };
    e.resting_mv().unwrap_or(-1)
}

/// The internal resistance in use (measured if learned, else the default),
/// milliohms. INT32_MIN if `e` is NULL.
///
/// # Safety
/// `e` points to a `struct sbx_battery`.
#[no_mangle]
pub unsafe extern "C" fn sbx_batt_r_mohm(e: *const SbxBattery) -> c_int {
    match unsafe { e.as_ref() } {
        Some(e) => c_int::from(e.r_mohm()),
        None => c_int::MIN,
    }
}

/// Confidence in the current estimate: 0 low, 1 medium, 2 high, or -1 when
/// there is no number to rate (the estimate is a refusal). INT32_MIN if `e`
/// is NULL.
///
/// # Safety
/// `e` points to a `struct sbx_battery`.
#[no_mangle]
pub unsafe extern "C" fn sbx_batt_confidence(e: *const SbxBattery) -> c_int {
    let Some(e) = (unsafe { e.as_ref() }) else {
        return c_int::MIN;
    };
    match e.confidence() {
        Some(c) => c.to_code(),
        None => -1,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn layout_matches_the_header() {
        // 17 four-byte fields, 2 two-byte, 4 one-byte: see shackbox_battery.h.
        assert_eq!(core::mem::size_of::<SbxBattery>(), 68 + 4 + 4);
        assert_eq!(core::mem::align_of::<SbxBattery>(), 4);
    }

    #[test]
    fn a_short_discharge_gives_a_number_or_a_reason() {
        let mut e = Estimator::bp272();
        let mut null: *mut SbxBattery = core::ptr::null_mut();
        // NULL handling.
        assert_eq!(unsafe { sbx_batt_minutes(null, 0) }, c_int::MIN);
        assert_eq!(unsafe { sbx_batt_push(null, 0, 7_600, 300, 0) }, -1);
        let _ = &mut null;

        // Too little data yet.
        unsafe { sbx_batt_push(&mut e, 0, 7_600, 300, 0) };
        assert_eq!(unsafe { sbx_batt_minutes(&mut e, 0) }, -1); // sparse

        let mut t = 1_000u32;
        while t <= 25_000 {
            unsafe { sbx_batt_push(&mut e, t, 7_600, 300, 0) };
            t += 1_000;
        }
        let m = unsafe { sbx_batt_minutes(&mut e, t) };
        assert!(m >= 0, "expected minutes, got {m}");
        let soc = unsafe { sbx_batt_soc_permille(&e) };
        assert!((0..=1_000).contains(&soc));
        assert!(unsafe { sbx_batt_resting_mv(&e) } > 7_000);
        // A produced number gets a confidence of 0..2.
        let conf = unsafe { sbx_batt_confidence(&e) };
        assert!((0..=2).contains(&conf), "conf {conf}");
        assert_eq!(unsafe { sbx_batt_push(&mut e, t, 3_000, 300, 0) }, -2);
    }

    #[test]
    fn external_dc_through_the_c_interface() {
        let mut e = Estimator::bp272();
        let null: *mut SbxBattery = core::ptr::null_mut();
        assert_eq!(
            unsafe { sbx_batt_push_external(null, 0, 13_800, 1_500) },
            -1
        );
        assert_eq!(
            unsafe { sbx_batt_confidence(core::ptr::null()) },
            c_int::MIN
        );
        // Out of the external range is ignored.
        assert_eq!(unsafe { sbx_batt_push_external(&mut e, 0, 3_000, 500) }, -2);
        let mut t = 0u32;
        while t <= 25_000 {
            assert_eq!(
                unsafe { sbx_batt_push_external(&mut e, t, 13_800, 1_500) },
                0
            );
            t += 1_000;
        }
        assert_eq!(unsafe { sbx_batt_minutes(&mut e, t) }, -6); // external
        assert_eq!(unsafe { sbx_batt_confidence(&e) }, -1); // no number to rate
    }
}
