//! C interface for antenna rotator control (see `include/shackbox_rotator.h`
//! and the `rotator` crate): build GS-232A/B and SPID ROT2PROG command
//! bytes, parse a controller's position reply, and run the az/el tracker.
//! Integers and pointers only; one task. All angles are centidegrees.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use rotator::track::{Limits, Plan, Reason, Tracker};
use rotator::{gs232, spid, AzEl};

/// Mutable buffer from a caller pointer and capacity, or `None`.
fn out_slice<'a>(out: *mut u8, cap: c_int) -> Option<&'a mut [u8]> {
    if out.is_null() || cap <= 0 {
        return None;
    }
    // SAFETY: the caller's buffer of `cap` bytes.
    Some(unsafe { core::slice::from_raw_parts_mut(out, cap as usize) })
}

/// Read-only slice from a caller pointer and length, or `None`.
fn in_slice<'a>(p: *const u8, len: c_int) -> Option<&'a [u8]> {
    if p.is_null() || len < 0 {
        return None;
    }
    // SAFETY: the caller's buffer of `len` bytes.
    Some(unsafe { core::slice::from_raw_parts(p, len as usize) })
}

fn ret(n: Option<usize>) -> c_int {
    n.map_or(-1, |n| n as c_int)
}

// ---- GS-232A / GS-232B ---------------------------------------------------

/// Build a GS-232 `Waaa eee` (turn to azimuth and elevation) command.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_rot_gs232_set(
    az_cdeg: i32,
    el_cdeg: i32,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    let Some(o) = out_slice(out, cap) else {
        return -1;
    };
    ret(gs232::set_azel(AzEl { az_cdeg, el_cdeg }, o))
}

/// Build a GS-232 `Maaa` (turn to azimuth) command.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_rot_gs232_set_az(az_cdeg: i32, out: *mut u8, cap: c_int) -> c_int {
    let Some(o) = out_slice(out, cap) else {
        return -1;
    };
    ret(gs232::set_az(az_cdeg, o))
}

/// Build a GS-232 `Xn` azimuth-speed command, `n` 1..=4 (clamped).
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_rot_gs232_speed(n: c_int, out: *mut u8, cap: c_int) -> c_int {
    let Some(o) = out_slice(out, cap) else {
        return -1;
    };
    ret(gs232::speed(n.clamp(1, 4) as u8, o))
}

/// Build one of the fixed GS-232 commands by `code` (see the header for the
/// `SBX_ROT_GS232_*` numbers). Length, or -1 on a bad code or small buffer.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_rot_gs232_cmd(code: c_int, out: *mut u8, cap: c_int) -> c_int {
    let Some(o) = out_slice(out, cap) else {
        return -1;
    };
    let n = match code {
        0 => gs232::stop(o),
        1 => gs232::stop_az(o),
        2 => gs232::stop_el(o),
        3 => gs232::az_cw(o),
        4 => gs232::az_ccw(o),
        5 => gs232::el_up(o),
        6 => gs232::el_down(o),
        7 => gs232::read_az(o),
        8 => gs232::read_el(o),
        9 => gs232::read_azel(o),
        10 => gs232::range_360(o),
        11 => gs232::range_450(o),
        _ => return -1,
    };
    ret(n)
}

/// Parse a GS-232A/B position reply. When azimuth is present `*az_cdeg` is
/// set and bit 0 of the return value is 1; when elevation is present
/// `*el_cdeg` is set and bit 1 is 1. A bare untagged reply is reported as
/// azimuth (bit 0). Returns 0 when nothing parsed.
///
/// # Safety
/// `reply` points to `len` bytes; `az_cdeg` and `el_cdeg` are NULL or point
/// to one `int32_t` each.
#[no_mangle]
pub unsafe extern "C" fn sbx_rot_gs232_parse(
    reply: *const u8,
    len: c_int,
    az_cdeg: *mut i32,
    el_cdeg: *mut i32,
) -> c_int {
    let Some(r) = in_slice(reply, len) else {
        return 0;
    };
    let p = gs232::parse(r);
    let mut flags = 0;
    if let Some(az) = p.az_cdeg {
        if !az_cdeg.is_null() {
            unsafe { *az_cdeg = az };
        }
        flags |= 1;
    }
    if let Some(el) = p.el_cdeg {
        if !el_cdeg.is_null() {
            unsafe { *el_cdeg = el };
        }
        flags |= 2;
    }
    flags
}

// ---- SPID ROT2PROG -------------------------------------------------------

/// A [`spid::Res`] from the C `res`/`ph`/`pv` arguments. `res` 0 =
/// standard (0.1 deg, `ph`/`pv` pulses per degree, 0 takes the default 10),
/// anything else = high resolution (0.01 deg).
fn spid_res(res: c_int, ph: c_int, pv: c_int) -> spid::Res {
    if res == 0 {
        let d = |v: c_int| u8::try_from(v).ok().filter(|p| *p != 0).unwrap_or(10);
        spid::Res::Std {
            ph: d(ph),
            pv: d(pv),
        }
    } else {
        spid::Res::Hi
    }
}

/// Build a SPID ROT2PROG `SET` frame. `res` 0 = standard, else high-res;
/// `ph`/`pv` are the azimuth/elevation resolution for the standard frame
/// (0 takes 10). Length (13) or -1.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_rot_spid_set(
    az_cdeg: i32,
    el_cdeg: i32,
    res: c_int,
    ph: c_int,
    pv: c_int,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    let Some(o) = out_slice(out, cap) else {
        return -1;
    };
    ret(spid::set(
        AzEl { az_cdeg, el_cdeg },
        spid_res(res, ph, pv),
        o,
    ))
}

/// Build a SPID ROT2PROG `STOP` frame. Length (13) or -1.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_rot_spid_stop(out: *mut u8, cap: c_int) -> c_int {
    let Some(o) = out_slice(out, cap) else {
        return -1;
    };
    ret(spid::stop(o))
}

/// Build a SPID ROT2PROG `STATUS` frame. `res` 0 = standard (0x1F), else
/// high-res (0x6F). Length (13) or -1.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_rot_spid_status(res: c_int, out: *mut u8, cap: c_int) -> c_int {
    let Some(o) = out_slice(out, cap) else {
        return -1;
    };
    ret(spid::status(spid_res(res, 10, 10), o))
}

/// Parse a SPID ROT2PROG position reply (12 bytes; the resolution is told
/// from its start byte). On success sets `*az_cdeg` and `*el_cdeg` and
/// returns 1; returns 0 on a bad frame.
///
/// # Safety
/// `frame` points to `len` bytes; `az_cdeg`/`el_cdeg` are NULL or point to
/// one `int32_t` each.
#[no_mangle]
pub unsafe extern "C" fn sbx_rot_spid_parse(
    frame: *const u8,
    len: c_int,
    az_cdeg: *mut i32,
    el_cdeg: *mut i32,
) -> c_int {
    let Some(f) = in_slice(frame, len) else {
        return 0;
    };
    match spid::parse(f) {
        Some(p) => {
            if !az_cdeg.is_null() {
                unsafe { *az_cdeg = p.az_cdeg };
            }
            if !el_cdeg.is_null() {
                unsafe { *el_cdeg = p.el_cdeg };
            }
            1
        }
        None => 0,
    }
}

// ---- Tracker (stateful, one task) ---------------------------------------

struct Global(UnsafeCell<Tracker>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(Tracker::new(Limits::AZ450, 20)));

fn g() -> &'static mut Tracker {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Set the tracker's soft limits (centidegrees) and deadband, and forget
/// the last command. A value `< 0` for a limit takes the default
/// (az 0..=45000, el 0..=18000); `deadband_cdeg < 0` takes 20.
#[no_mangle]
pub extern "C" fn sbx_rot_track_init(
    az_min_cdeg: i32,
    az_max_cdeg: i32,
    el_min_cdeg: i32,
    el_max_cdeg: i32,
    deadband_cdeg: i32,
) {
    let d = Limits::AZ450;
    let pick = |v: i32, def: i32| if v < 0 { def } else { v };
    let limits = Limits {
        az_min_cdeg: pick(az_min_cdeg, d.az_min_cdeg),
        az_max_cdeg: pick(az_max_cdeg, d.az_max_cdeg),
        el_min_cdeg: pick(el_min_cdeg, d.el_min_cdeg),
        el_max_cdeg: pick(el_max_cdeg, d.el_max_cdeg),
    };
    let db = if deadband_cdeg < 0 { 20 } else { deadband_cdeg };
    *g() = Tracker::new(limits, db);
}

/// Forget the last command (call at the start of a new pass).
#[no_mangle]
pub extern "C" fn sbx_rot_track_reset() {
    g().reset();
}

/// Feed one bearing (compass azimuth, centidegrees, reduced to 0..360) and
/// elevation. Returns 1 and sets `*az_cdeg`/`*el_cdeg` to the resolved
/// target when a new command is due; 0 when inside the deadband (send
/// nothing); -1 elevation below the minimum; -2 elevation above the
/// maximum; -3 no azimuth in range reaches the bearing.
///
/// # Safety
/// `az_cdeg`/`el_cdeg` are NULL or point to one `int32_t` each.
#[no_mangle]
pub unsafe extern "C" fn sbx_rot_track_step(
    bearing_cdeg: i32,
    el_cdeg: i32,
    az_cdeg: *mut i32,
    el_out_cdeg: *mut i32,
) -> c_int {
    match g().step(bearing_cdeg, el_cdeg) {
        Plan::Move(t) => {
            if !az_cdeg.is_null() {
                unsafe { *az_cdeg = t.az_cdeg };
            }
            if !el_out_cdeg.is_null() {
                unsafe { *el_out_cdeg = t.el_cdeg };
            }
            1
        }
        Plan::Hold => 0,
        Plan::Blocked(Reason::ElBelowMin) => -1,
        Plan::Blocked(Reason::ElAboveMax) => -2,
        Plan::Blocked(Reason::AzUnreachable) => -3,
    }
}

/// The last position commanded. Returns 1 and sets `*az_cdeg`/`*el_cdeg`,
/// or 0 if nothing has been commanded.
///
/// # Safety
/// `az_cdeg`/`el_cdeg` are NULL or point to one `int32_t` each.
#[no_mangle]
pub unsafe extern "C" fn sbx_rot_track_last(az_cdeg: *mut i32, el_cdeg: *mut i32) -> c_int {
    match g().last() {
        Some(t) => {
            if !az_cdeg.is_null() {
                unsafe { *az_cdeg = t.az_cdeg };
            }
            if !el_cdeg.is_null() {
                unsafe { *el_cdeg = t.el_cdeg };
            }
            1
        }
        None => 0,
    }
}
