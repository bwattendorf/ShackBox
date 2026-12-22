//! C interface for tone squelch (see `include/shackbox_tonesq.h`).
//!
//! One CTCSS detector, one DCS detector, one CTCSS encoder and one DCS
//! encoder, each a static. Receive audio or FM discriminator samples
//! (signed 16-bit) go in; the detected tone or code comes out. The
//! encoders only make samples: nothing here keys the radio. Integers and
//! pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use tonesq::dcs::Code;
use tonesq::{freq, Ctcss, CtcssTx, Dcs, DcsTx, CTCSS_DHZ, DCS_CODES};

struct State {
    ctcss: Option<Ctcss>,
    dcs: Option<Dcs>,
    ctx: Option<CtcssTx>,
    dtx: Option<DcsTx>,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(State {
    ctcss: None,
    dcs: None,
    ctx: None,
    dtx: None,
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

fn rate(r: c_int) -> Option<u32> {
    u32::try_from(r).ok()
}

/// # Safety
/// `x` points to `n` samples (or is null).
unsafe fn samples<'a>(x: *const i16, n: c_int) -> Option<&'a [i16]> {
    if x.is_null() || n <= 0 {
        return None;
    }
    Some(unsafe { core::slice::from_raw_parts(x, n as usize) })
}

/// Number of CTCSS tones (50).
#[no_mangle]
pub extern "C" fn sbx_tonesq_ctcss_count() -> c_int {
    CTCSS_DHZ.len() as c_int
}

/// Tone `i` in tenths of a hertz (670 for 67.0 Hz), or -1.
#[no_mangle]
pub extern "C" fn sbx_tonesq_ctcss_dhz(i: c_int) -> c_int {
    usize::try_from(i)
        .ok()
        .and_then(|i| CTCSS_DHZ.get(i))
        .map_or(-1, |&v| c_int::from(v))
}

/// Number of standard DCS codes (104).
#[no_mangle]
pub extern "C" fn sbx_tonesq_dcs_count() -> c_int {
    DCS_CODES.len() as c_int
}

/// Standard DCS code `i` as its 9-bit value (C octal literal 023 for
/// "DCS 023"), or -1.
#[no_mangle]
pub extern "C" fn sbx_tonesq_dcs_code(i: c_int) -> c_int {
    usize::try_from(i)
        .ok()
        .and_then(|i| DCS_CODES.get(i))
        .map_or(-1, |&v| c_int::from(v))
}

/// Start the CTCSS detector at `rate_hz` (8000 to 96000). 0, or -1 if
/// refused (nothing changed).
#[no_mangle]
pub extern "C" fn sbx_tonesq_ctcss_init(rate_hz: c_int) -> c_int {
    match rate(rate_hz).and_then(Ctcss::new) {
        Some(d) => {
            st().ctcss = Some(d);
            0
        }
        None => -1,
    }
}

/// Hang time in ms (cut to 5000; default 250).
#[no_mangle]
pub extern "C" fn sbx_tonesq_ctcss_set_hang_ms(ms: c_int) {
    if let Some(d) = st().ctcss.as_mut() {
        d.set_hang_ms(u32::try_from(ms).unwrap_or(0));
    }
}

/// Forget the channel (after tuning); the hang time is kept.
#[no_mangle]
pub extern "C" fn sbx_tonesq_ctcss_reset() {
    if let Some(d) = st().ctcss.as_mut() {
        d.reset();
    }
}

/// Samples in.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_tonesq_ctcss_push(x: *const i16, n: c_int) {
    if let (Some(d), Some(x)) = (st().ctcss.as_mut(), unsafe { samples(x, n) }) {
        d.push(x);
    }
}

/// Index of the tone detected now (see `sbx_tonesq_ctcss_dhz`), or -1.
#[no_mangle]
pub extern "C" fn sbx_tonesq_ctcss_tone() -> c_int {
    st().ctcss
        .as_ref()
        .and_then(|d| d.tone())
        .map_or(-1, |t| t as c_int)
}

/// Start the DCS detector at `rate_hz` (8000 to 96000), searching the
/// standard codes. 0, or -1 if refused.
#[no_mangle]
pub extern "C" fn sbx_tonesq_dcs_init(rate_hz: c_int) -> c_int {
    match rate(rate_hz).and_then(Dcs::new) {
        Some(d) => {
            st().dcs = Some(d);
            0
        }
        None => -1,
    }
}

/// Open only for `code` (0..0777, standard or not), `inverted` 0 or 1;
/// `code` -1 searches the standard codes. 0, or -1 if refused.
#[no_mangle]
pub extern "C" fn sbx_tonesq_dcs_set_target(code: c_int, inverted: c_int) -> c_int {
    let Some(d) = st().dcs.as_mut() else {
        return -1;
    };
    if code == -1 {
        d.set_target(None);
        return 0;
    }
    match u16::try_from(code) {
        Ok(c) if c <= 0o777 => {
            d.set_target(Some(Code {
                code: c,
                inverted: inverted != 0,
            }));
            0
        }
        _ => -1,
    }
}

/// Hang time in ms (cut to 5000; default 250).
#[no_mangle]
pub extern "C" fn sbx_tonesq_dcs_set_hang_ms(ms: c_int) {
    if let Some(d) = st().dcs.as_mut() {
        d.set_hang_ms(u32::try_from(ms).unwrap_or(0));
    }
}

/// Forget the channel; target and hang are kept.
#[no_mangle]
pub extern "C" fn sbx_tonesq_dcs_reset() {
    if let Some(d) = st().dcs.as_mut() {
        d.reset();
    }
}

/// Samples in.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_tonesq_dcs_push(x: *const i16, n: c_int) {
    if let (Some(d), Some(x)) = (st().dcs.as_mut(), unsafe { samples(x, n) }) {
        d.push(x);
    }
}

/// The code detected now (9-bit value), or -1; `*inverted` (if not null)
/// set to 0 or 1.
///
/// # Safety
/// `inverted` is null or points to one int.
#[no_mangle]
pub unsafe extern "C" fn sbx_tonesq_dcs_detected(inverted: *mut c_int) -> c_int {
    match st().dcs.as_ref().and_then(|d| d.code()) {
        Some(c) => {
            if !inverted.is_null() {
                unsafe { *inverted = c_int::from(c.inverted) };
            }
            c_int::from(c.code)
        }
        None => -1,
    }
}

/// CTCSS encoder: tone `dhz` (one of the 50, tenths of a hertz) at
/// `rate_hz`, peak `amplitude` (0..32767). 0, or -1 if refused.
#[no_mangle]
pub extern "C" fn sbx_tonesq_ctcss_tx_init(rate_hz: c_int, dhz: c_int, amplitude: c_int) -> c_int {
    let (Some(r), Ok(t), Ok(a)) = (rate(rate_hz), u16::try_from(dhz), i16::try_from(amplitude))
    else {
        return -1;
    };
    match CtcssTx::new(r, t, a) {
        Some(e) => {
            st().ctx = Some(e);
            0
        }
        None => -1,
    }
}

/// Next `n` samples of the tone (zeros before `init`).
///
/// # Safety
/// `out` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_tonesq_ctcss_tx_fill(out: *mut i16, n: c_int) {
    if out.is_null() || n <= 0 {
        return;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    match st().ctx.as_mut() {
        Some(e) => e.fill(o),
        None => o.fill(0),
    }
}

/// Turn the tone's phase 180 degrees (send about 180 ms more, then stop).
#[no_mangle]
pub extern "C" fn sbx_tonesq_ctcss_tx_reverse() {
    if let Some(e) = st().ctx.as_mut() {
        e.reverse();
    }
}

/// DCS encoder: `code` (0..0777), `inverted` 0/1, at `rate_hz`, peak
/// `amplitude`. 0, or -1 if refused.
#[no_mangle]
pub extern "C" fn sbx_tonesq_dcs_tx_init(
    rate_hz: c_int,
    code: c_int,
    inverted: c_int,
    amplitude: c_int,
) -> c_int {
    let (Some(r), Ok(c), Ok(a)) = (rate(rate_hz), u16::try_from(code), i16::try_from(amplitude))
    else {
        return -1;
    };
    if c > 0o777 {
        return -1;
    }
    match DcsTx::new(
        r,
        Code {
            code: c,
            inverted: inverted != 0,
        },
        a,
    ) {
        Some(e) => {
            st().dtx = Some(e);
            0
        }
        None => -1,
    }
}

/// Next `n` samples of the code stream (zeros before `init`).
///
/// # Safety
/// `out` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_tonesq_dcs_tx_fill(out: *mut i16, n: c_int) {
    if out.is_null() || n <= 0 {
        return;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    match st().dtx.as_mut() {
        Some(e) => e.fill(o),
        None => o.fill(0),
    }
}

/// Switch to the turn-off code; send `SBX_TONESQ_TURN_OFF_MS` of it,
/// then stop.
#[no_mangle]
pub extern "C" fn sbx_tonesq_dcs_tx_turn_off() {
    if let Some(e) = st().dtx.as_mut() {
        e.turn_off();
    }
}

/// The Open705 FM frequency sample rate the FM encoders use (24000).
#[no_mangle]
pub extern "C" fn sbx_tonesq_fm_rate() -> c_int {
    freq::LINK_RATE as c_int
}

/// The default sub-audible peak deviation, tenths of a hertz (7500 =
/// 750 Hz). Use less on a narrow channel.
#[no_mangle]
pub extern "C" fn sbx_tonesq_fm_default_dev_dhz() -> c_int {
    c_int::from(freq::DEFAULT_DEV_DHZ)
}

/// CTCSS encoder for the FM frequency path: tone `dhz` (one of the 50,
/// tenths of a hertz) at `dev_dhz` tenths of a hertz peak deviation
/// (`sbx_tonesq_fm_default_dev_dhz()` is the usual value). The output
/// then comes from `sbx_tonesq_ctcss_tx_fill` (and `..._reverse`) as
/// `sbx_tonesq_fm_rate()` Q15-of-4000-Hz frequency samples, three to each
/// 8 kHz mic sample. 0, or -1 if refused (nothing changed). Replaces any
/// CTCSS encoder set by `sbx_tonesq_ctcss_tx_init`.
#[no_mangle]
pub extern "C" fn sbx_tonesq_ctcss_fm_init(dhz: c_int, dev_dhz: c_int) -> c_int {
    let (Ok(t), Ok(d)) = (u16::try_from(dhz), u16::try_from(dev_dhz)) else {
        return -1;
    };
    match freq::ctcss_fm(t, d) {
        Some(e) => {
            st().ctx = Some(e);
            0
        }
        None => -1,
    }
}

/// DCS encoder for the FM frequency path: `code` (0..0777), `inverted`
/// 0/1, at `dev_dhz` tenths of a hertz peak deviation. The output then
/// comes from `sbx_tonesq_dcs_tx_fill` (and `..._turn_off`) as
/// `sbx_tonesq_fm_rate()` Q15-of-4000-Hz frequency samples. 0, or -1 if
/// refused. Replaces any DCS encoder set by `sbx_tonesq_dcs_tx_init`.
#[no_mangle]
pub extern "C" fn sbx_tonesq_dcs_fm_init(code: c_int, inverted: c_int, dev_dhz: c_int) -> c_int {
    let (Ok(c), Ok(d)) = (u16::try_from(code), u16::try_from(dev_dhz)) else {
        return -1;
    };
    if c > 0o777 {
        return -1;
    }
    match freq::dcs_fm(
        Code {
            code: c,
            inverted: inverted != 0,
        },
        d,
    ) {
        Some(e) => {
            st().dtx = Some(e);
            0
        }
        None => -1,
    }
}
