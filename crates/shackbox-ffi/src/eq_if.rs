//! C interface for the audio EQ presets (see `include/shackbox_eq.h` and
//! the `eq` crate): design a preset at a rate into a `struct sbx_eq`
//! (coefficients plus filter state, owned by the caller), run 16-bit
//! samples through it in place, and read its response. Integers and
//! pointers only: gains in tenths of a dB, responses in thousandths.

use core::ffi::c_int;
use eq::{Biquad, Curve, Filter, Preset, MAX_SECTIONS};

/// C: `struct sbx_eq`.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxEq {
    /// Sections in use (0 for Flat).
    pub n: i32,
    pub rate: i32,
    /// Per section b0 b1 b2 a1 a2, Q2.28 (a0 = 1).
    pub coef: [[i32; 5]; MAX_SECTIONS],
    /// Filter state per section; zeroed by `sbx_eq_design` and `sbx_eq_reset`.
    pub z: [[i32; 4]; MAX_SECTIONS],
}

fn curve_of(e: &SbxEq) -> Option<Curve> {
    let n = usize::try_from(e.n).ok().filter(|n| *n <= MAX_SECTIONS)?;
    let rate = u32::try_from(e.rate)
        .ok()
        .filter(|r| eq::RATES.contains(r))?;
    let mut c = Curve {
        n,
        sections: [Biquad::default(); MAX_SECTIONS],
        rate,
    };
    for (d, s) in c.sections.iter_mut().zip(e.coef.iter()).take(n) {
        let [b0, b1, b2, a1, a2] = *s;
        *d = Biquad { b0, b1, b2, a1, a2 };
    }
    c.is_stable().then_some(c)
}

/// Design `preset` (SBX_EQ_FLAT .. SBX_EQ_USER) at `rate_hz` (8000, 12000,
/// 24000 or 48000) into `out`, state zeroed. `user_db10` is 5 gains in
/// tenths of a dB (-120..120), used only by SBX_EQ_USER (NULL = all 0).
/// 0, or -SBX_EQ_E_*.
///
/// # Safety
/// `out` points to a `struct sbx_eq`; `user_db10` is NULL or points to 5
/// values.
#[no_mangle]
pub unsafe extern "C" fn sbx_eq_design(
    preset: c_int,
    rate_hz: c_int,
    user_db10: *const i16,
    out: *mut SbxEq,
) -> c_int {
    unsafe { design_into(preset, rate_hz, user_db10, out, eq::design) }
}

/// The microphone curve: the same shape, lowered so no frequency is above
/// 0 dB. See `include/shackbox_eq.h`.
///
/// # Safety
/// `out` points to a `struct sbx_eq`; `user_db10` is NULL or points to 5
/// values.
#[no_mangle]
pub unsafe extern "C" fn sbx_eq_design_mic(
    preset: c_int,
    rate_hz: c_int,
    user_db10: *const i16,
    out: *mut SbxEq,
) -> c_int {
    unsafe { design_into(preset, rate_hz, user_db10, out, eq::design_mic) }
}

unsafe fn design_into(
    preset: c_int,
    rate_hz: c_int,
    user_db10: *const i16,
    out: *mut SbxEq,
    f: fn(Preset, u32, &[i16; 5]) -> Result<eq::Curve, eq::EqError>,
) -> c_int {
    if out.is_null() {
        return -1;
    }
    let Some(p) = u8::try_from(preset).ok().and_then(Preset::from_code) else {
        return -1;
    };
    let gains: [i16; 5] = if user_db10.is_null() {
        [0; 5]
    } else {
        unsafe { core::ptr::read(user_db10 as *const [i16; 5]) }
    };
    let rate = u32::try_from(rate_hz).unwrap_or(0);
    let c = match f(p, rate, &gains) {
        Ok(c) => c,
        Err(e) => return -(e as c_int),
    };
    let mut o = SbxEq {
        n: c.n as i32,
        rate: c.rate as i32,
        ..SbxEq::default()
    };
    for (d, q) in o.coef.iter_mut().zip(c.sections()) {
        *d = [q.b0, q.b1, q.b2, q.a1, q.a2];
    }
    unsafe { *out = o };
    0
}

/// Zero the filter state.
///
/// # Safety
/// `e` is NULL or points to a `struct sbx_eq`.
#[no_mangle]
pub unsafe extern "C" fn sbx_eq_reset(e: *mut SbxEq) {
    if let Some(e) = unsafe { e.as_mut() } {
        e.z = [[0; 4]; MAX_SECTIONS];
    }
}

/// Run `n` samples through the curve, in place. 0, or -1 (NULL, or a
/// struct that `sbx_eq_design` did not fill: bad count, rate or unstable
/// coefficients; the samples are then left as they were).
///
/// # Safety
/// `e` points to a `struct sbx_eq`; `buf` to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_eq_run(e: *mut SbxEq, buf: *mut i16, n: c_int) -> c_int {
    let Some(e) = (unsafe { e.as_mut() }) else {
        return -1;
    };
    if buf.is_null() || n < 0 {
        return -1;
    }
    let Some(c) = curve_of(e) else { return -1 };
    let mut f = Filter::with_state(c, e.z);
    let s = unsafe { core::slice::from_raw_parts_mut(buf, n as usize) };
    f.run(s);
    e.z = f.state();
    0
}

/// The curve's gain at `freq_hz`, thousandths of a dB (i32::MIN for a bad
/// struct or a frequency outside 1 Hz .. half the rate).
///
/// # Safety
/// `e` points to a `struct sbx_eq`.
#[no_mangle]
pub unsafe extern "C" fn sbx_eq_response_mdb(e: *const SbxEq, freq_hz: c_int) -> i32 {
    let Some(e) = (unsafe { e.as_ref() }) else {
        return i32::MIN;
    };
    let Some(c) = curve_of(e) else {
        return i32::MIN;
    };
    if freq_hz < 1 || freq_hz as u32 >= c.rate / 2 {
        return i32::MIN;
    }
    let db = c.response_db(f64::from(freq_hz)) * 1000.0;
    if db.is_finite() && db.abs() < 1e9 {
        libm::round(db) as i32
    } else {
        i32::MIN
    }
}

#[cfg(test)]
mod tests {
    #[test]
    fn layout_matches_the_header() {
        assert_eq!(core::mem::size_of::<super::SbxEq>(), 8 + 160 + 128);
    }
}
