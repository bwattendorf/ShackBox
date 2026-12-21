//! C interface for the mode detector (see `include/shackbox_detect.h`).
//!
//! 12 kHz audio goes in; every six seconds a guess comes out. The detector
//! itself (262 kB) lives in the receivers' shared work area
//! (`rxmode_if.rs`): claim `SBX_RXMODE_DETECT` first. While another mode
//! holds the area, push does nothing and returns 0. Integers and pointers
//! only; one task.

use crate::rxmode_if;
use core::cell::UnsafeCell;
use core::ffi::c_int;
use detect::{Detection, Mode};

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

/// The last answer, kept outside the work area so it is still there after
/// the area is let go. All zeros at start (no `Option`: its `None` is a
/// non-zero niche value, and a static with any non-zero byte moves into
/// .data and into the firmware image).
struct State {
    last: Detection,
    have: bool,
}

static G: Global = Global(UnsafeCell::new(State {
    last: Detection {
        mode: Mode::Noise,
        confidence: 0,
        freq_hz: 0,
        shift_hz: 0,
    },
    have: false,
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

fn code(m: Mode) -> c_int {
    match m {
        Mode::Noise => 0,
        Mode::Carrier => 1,
        Mode::Cw => 2,
        Mode::Rtty => 3,
        Mode::Afsk1200 => 4,
        Mode::Hell => 5,
        Mode::Ft8 => 6,
        Mode::Unknown => 7,
        Mode::Psk31 => 8,
        Mode::Wspr => 9,
        Mode::Psk63 => 10,
        Mode::Sstv => 11,
    }
}

/// Audio in (12 kHz). Returns 1 when this call finished a six second window
/// and a new answer is ready for `sbx_detect_result`, else 0 (also when the
/// detector does not hold the work area: nothing is taken).
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_detect_push(x: *const i16, n: c_int) -> c_int {
    if x.is_null() || n <= 0 {
        return 0;
    }
    let Some(d) = rxmode_if::detector() else {
        return 0;
    };
    let s = st();
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    match d.push(x) {
        Some(r) => {
            s.last = r;
            s.have = true;
            1
        }
        None => 0,
    }
}

/// Start the six seconds over (after a frequency or mode change) and forget
/// the last answer. A new claim of the work area also starts them over.
#[no_mangle]
pub extern "C" fn sbx_detect_reset() {
    if let Some(d) = rxmode_if::detector() {
        d.reset();
    }
    st().have = false;
}

/// The latest answer: returns the mode code (0 noise, 1 carrier, 2 CW, 3 RTTY,
/// 4 AFSK 1200, 5 Hell, 6 FT8, 7 unknown, 8 PSK31, 9 WSPR, 10 PSK63, 11 SSTV),
/// or -1 when there is none yet. Each
/// pointer may be null.
///
/// # Safety
/// The pointers, when not null, point to an `int`.
#[no_mangle]
pub unsafe extern "C" fn sbx_detect_result(
    confidence: *mut c_int,
    freq_hz: *mut c_int,
    shift_hz: *mut c_int,
) -> c_int {
    let s = st();
    if !s.have {
        return -1;
    }
    let r = s.last;
    unsafe {
        if !confidence.is_null() {
            *confidence = r.confidence as c_int;
        }
        if !freq_hz.is_null() {
            *freq_hz = r.freq_hz as c_int;
        }
        if !shift_hz.is_null() {
            *shift_hz = r.shift_hz as c_int;
        }
    }
    code(r.mode)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::rxmode_if::*;

    fn lock() -> std::sync::MutexGuard<'static, ()> {
        TEST_LOCK.lock().unwrap_or_else(|e| e.into_inner())
    }

    fn free() {
        for m in SBX_RXMODE_FT8..=SBX_RXMODE_DETECT {
            sbx_rxmode_release(m);
        }
    }

    /// 700 Hz keyed at 60 ms dots and 180 ms dahs: "K" and gaps repeated,
    /// a little over seven seconds.
    fn morse() -> Vec<i16> {
        let unit = 12 * 60; // 60 ms
        let pat = [
            1, 0, 3, 0, 1, 0, 0, 0, 3, 0, 1, 0, 3, 0, 0, 0, 1, 0, 1, 0, 3, 0, 0, 0,
        ];
        let mut audio = Vec::new();
        let mut ph = 0.0f64;
        'o: loop {
            for &p in &pat {
                for _ in 0..unit * p.max(1) {
                    ph += 2.0 * std::f64::consts::PI * 700.0 / 12_000.0;
                    audio.push(if p > 0 { (6000.0 * ph.sin()) as i16 } else { 0 });
                }
                if audio.len() > 12_000 * 7 {
                    break 'o;
                }
            }
        }
        audio
    }

    fn push_all(audio: &[i16]) -> c_int {
        audio
            .chunks(1000)
            .map(|c| unsafe { sbx_detect_push(c.as_ptr(), c.len() as c_int) })
            .sum()
    }

    #[test]
    fn without_the_work_area_nothing_is_taken() {
        let _g = lock();
        free();
        sbx_detect_reset();
        assert_eq!(push_all(&morse()), 0);
        assert_eq!(
            unsafe {
                sbx_detect_result(
                    core::ptr::null_mut(),
                    core::ptr::null_mut(),
                    core::ptr::null_mut(),
                )
            },
            -1
        );
        // Nor while FT8 holds it: FT8's receiver is not written over.
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_FT8), 0);
        assert_eq!(push_all(&morse()), 0);
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_DETECT), SBX_RXMODE_BUSY);
        free();
    }

    #[test]
    fn the_answer_outlives_the_claim_and_a_new_claim_starts_afresh() {
        let _g = lock();
        free();
        sbx_detect_reset();
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_DETECT), 0);
        let audio = morse();
        assert_eq!(push_all(&audio), 1);
        assert_eq!(sbx_rxmode_release(SBX_RXMODE_DETECT), 0);
        let mut f = 0;
        assert_eq!(
            unsafe { sbx_detect_result(core::ptr::null_mut(), &mut f, core::ptr::null_mut()) },
            2
        );
        // Another mode used the memory meanwhile; the next claim starts
        // the six seconds from empty: half a window gives no answer.
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_WSPR), 0);
        assert_eq!(sbx_rxmode_release(SBX_RXMODE_WSPR), 0);
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_DETECT), 0);
        assert_eq!(push_all(&audio[..36_000]), 0);
        assert_eq!(push_all(&audio[36_000..]), 1);
        free();
    }

    #[test]
    fn a_tone_keyed_like_morse_is_named_through_the_c_calls() {
        let _g = lock();
        free();
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_DETECT), 0);
        sbx_detect_reset();
        assert_eq!(
            unsafe {
                sbx_detect_result(
                    core::ptr::null_mut(),
                    core::ptr::null_mut(),
                    core::ptr::null_mut(),
                )
            },
            -1
        );
        assert_eq!(unsafe { sbx_detect_push(core::ptr::null(), 10) }, 0);
        assert_eq!(push_all(&morse()), 1);
        let (mut conf, mut f, mut sh) = (0, 0, 0);
        assert_eq!(
            unsafe { sbx_detect_result(&mut conf, &mut f, &mut sh) },
            2,
            "CW"
        );
        assert!(
            (f - 700).abs() < 15 && sh == 0 && conf >= 50,
            "freq {f} shift {sh} conf {conf}"
        );
        free();
    }
}
