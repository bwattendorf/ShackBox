//! C interface for the audio scope (see `include/shackbox_ascope.h`).
//!
//! Receive audio is pushed in; spectrum lines of 0..255 come out for a
//! spectrum display and a waterfall. Integers and pointers only; one task.

use ascope::{Config, Scope};
use core::cell::UnsafeCell;
use core::ffi::c_int;

struct Global(UnsafeCell<Option<Scope>>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(None));

fn st() -> &'static mut Option<Scope> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// Start (or restart) the scope: audio at `rate_hz` (8000..48000), span
/// 0..`span_hz` (500..rate/2) over `width` columns (16..512), `top_db`
/// (-40..20, dB of a full-scale sine shown as 255), `range_db` (20..120,
/// dB down to 0), `avg` lines averaged (1..32). 0, or -1 (refused).
#[no_mangle]
pub extern "C" fn sbx_ascope_init(
    rate_hz: c_int,
    span_hz: c_int,
    width: c_int,
    top_db: c_int,
    range_db: c_int,
    avg: c_int,
) -> c_int {
    let (Ok(rate), Ok(span), Ok(width), Ok(avg)) = (
        u32::try_from(rate_hz),
        u32::try_from(span_hz),
        usize::try_from(width),
        u32::try_from(avg),
    ) else {
        return -1;
    };
    match Scope::new(Config {
        rate,
        span_hz: span,
        width,
        top_db,
        range_db,
        avg,
    }) {
        Some(s) => {
            *st() = Some(s);
            0
        }
        None => -1,
    }
}

/// Audio in (signed 16-bit mono at the rate given to `init`).
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_ascope_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let Some(s) = st().as_mut() else { return };
    // SAFETY: `x` points to `n` samples.
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    s.push(x);
}

/// The newest line if one was made since the last call: copies up to
/// `cap` values and returns how many; 0 if no new line.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ascope_read_line(out: *mut u8, cap: c_int) -> c_int {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    let Some(s) = st().as_mut() else { return 0 };
    // SAFETY: `out` points to `cap` bytes.
    let o = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    s.read_line(o).map_or(0, |n| n as c_int)
}

/// The audio frequency at the centre of column `col`, Hz (0 before
/// `init`).
#[no_mangle]
pub extern "C" fn sbx_ascope_column_hz(col: c_int) -> c_int {
    let Ok(c) = usize::try_from(col) else {
        return 0;
    };
    st().as_ref().map_or(0, |s| s.column_hz(c) as c_int)
}
