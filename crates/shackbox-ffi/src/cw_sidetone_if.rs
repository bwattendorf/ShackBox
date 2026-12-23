//! C interface for the CW sidetone (see the sidetone part of
//! `include/shackbox_cw.h`): text to keyed sine audio for the speaker.
//!
//! Receive-side audio only. This file has its own state and never touches
//! the transmit keyer in `cw_if.rs` (no key line, no PTT, no tx_guard
//! request); a test below checks that. Integers and pointers only (soft-float
//! caller, hard-float library). Call from one task, never from an interrupt.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use cw::sidetone::Sidetone;

struct Global(UnsafeCell<Option<Sidetone>>);
// One task only (module comment).
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(None));

fn st() -> &'static mut Option<Sidetone> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Start (or restart) the sidetone: audio at `sample_rate` Hz (8000, 12000,
/// 16000, 24000 or 48000), tone `pitch_hz` (200..=1500), `wpm` (5..=60),
/// peak `level` (0..=32767). Drops anything still queued. Returns 0, or -1
/// for a sample rate not in the list (the sidetone is then off).
#[no_mangle]
pub extern "C" fn sbx_cw_sidetone_start(
    sample_rate: c_int,
    pitch_hz: c_int,
    wpm: c_int,
    level: c_int,
) -> c_int {
    let rate = u32::try_from(sample_rate).unwrap_or(0);
    let pitch = u32::try_from(pitch_hz).unwrap_or(0);
    let wpm = u32::try_from(wpm).unwrap_or(0);
    let level = level.clamp(0, i16::MAX as c_int) as i16;
    *st() = Sidetone::new(rate, pitch, wpm, level);
    if st().is_some() {
        0
    } else {
        -1
    }
}

/// Trainer timing for text queued from now on: overall `wpm` (5..=60),
/// characters at `char_wpm` (wpm..=60; higher is Farnsworth spacing),
/// `weight` 25..=75 (50 standard), and extra dits between characters
/// (0..=42) and words (0..=98). Returns 0, or -1 (nothing changed) for a
/// value out of range or no `sbx_cw_sidetone_start` yet.
#[no_mangle]
pub extern "C" fn sbx_cw_sidetone_set_timing(
    wpm: c_int,
    char_wpm: c_int,
    weight: c_int,
    extra_char_dits: c_int,
    extra_word_dits: c_int,
) -> c_int {
    let Some(s) = st().as_mut() else { return -1 };
    let v = |x: c_int| u32::try_from(x).unwrap_or(u32::MAX);
    if s.set_timing(
        v(wpm),
        v(char_wpm),
        v(weight),
        v(extra_char_dits),
        v(extra_word_dits),
    ) {
        0
    } else {
        -1
    }
}

/// Edge (rise and fall) time, ms (0..=20, default 5).
#[no_mangle]
pub extern "C" fn sbx_cw_sidetone_set_rise_ms(ms: c_int) {
    if let Some(s) = st().as_mut() {
        s.set_rise_ms(ms.clamp(0, 20) as u32);
    }
}

/// Queue text ("<AR>" prosigns allowed). Returns the bytes accepted, or -1
/// for NULL, text that is not UTF-8, or no `sbx_cw_sidetone_start` yet.
///
/// # Safety
/// `text` is NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_cw_sidetone_send(text: *const c_char) -> c_int {
    if text.is_null() {
        return -1;
    }
    let Some(s) = st().as_mut() else { return -1 };
    match unsafe { CStr::from_ptr(text) }.to_str() {
        Ok(t) => s.send(t) as c_int,
        Err(_) => -1,
    }
}

/// Write `n` samples of audio to `out`. Returns how many were written before
/// the sidetone went quiet (the rest are 0); `n` while it is still sounding,
/// 0 when idle or not started, -1 for a NULL pointer or negative `n`.
///
/// # Safety
/// `out` points to room for `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_cw_sidetone_read(out: *mut i16, n: c_int) -> c_int {
    if out.is_null() || n < 0 {
        return -1;
    }
    let buf = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    match st().as_mut() {
        Some(s) => s.fill(buf) as c_int,
        None => {
            buf.fill(0);
            0
        }
    }
}

/// 1 while text is queued or sounding (including the last fade).
#[no_mangle]
pub extern "C" fn sbx_cw_sidetone_busy() -> c_int {
    st().as_ref().is_some_and(|s| s.busy()) as c_int
}

/// Drop the queue; the tone fades out over the edge time (keep reading
/// until `sbx_cw_sidetone_busy` is 0, or just stop playing).
#[no_mangle]
pub extern "C" fn sbx_cw_sidetone_stop() {
    if let Some(s) = st().as_mut() {
        s.stop();
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::cw_if;
    use std::sync::Mutex;

    static LOCK: Mutex<()> = Mutex::new(());

    #[test]
    fn greeting_plays_and_ends() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_cw_sidetone_start(12000, 600, 20, 8000), 0);
        let msg = c"MERRY CHRISTMAS 73";
        assert_eq!(unsafe { sbx_cw_sidetone_send(msg.as_ptr()) }, 18);
        let mut total = 0usize;
        let mut peak = 0u16;
        let mut buf = [0i16; 480];
        loop {
            let n = unsafe { sbx_cw_sidetone_read(buf.as_mut_ptr(), 480) };
            assert!(n >= 0);
            total += n as usize;
            peak = peak.max(buf.iter().map(|x| x.unsigned_abs()).max().unwrap());
            if n < 480 {
                break;
            }
        }
        assert_eq!(sbx_cw_sidetone_busy(), 0);
        // "MERRY CHRISTMAS 73" is 170 dits including the trailing character
        // gap, 60 ms each at 20 WPM: 10.2 s.
        let secs = total as f64 / 12000.0;
        assert!((secs - 170.0 * 0.06).abs() < 0.05, "{secs} s");
        assert!((7900..=8000).contains(&peak), "peak {peak}");
    }

    #[test]
    fn never_touches_the_transmit_keyer() {
        let _g = LOCK.lock().unwrap();
        // cw_if's own tests drive the transmit keyer: not at the same time.
        let _k = cw_if::tests::LOCK.lock().unwrap_or_else(|e| e.into_inner());
        cw_if::sbx_cw_abort();
        // Behaviour: playing the sidetone leaves the transmit keyer idle,
        // key up and PTT released at every step.
        assert_eq!(sbx_cw_sidetone_start(8000, 700, 25, 5000), 0);
        unsafe { sbx_cw_sidetone_send(c"CQ 73".as_ptr()) };
        let mut buf = [0i16; 80];
        while sbx_cw_sidetone_busy() == 1 {
            unsafe { sbx_cw_sidetone_read(buf.as_mut_ptr(), 80) };
            assert_eq!(cw_if::sbx_cw_busy(), 0);
            assert_eq!(cw_if::sbx_cw_ptt(), 0);
        }
        // Source: this file's code (before its tests) names no transmit
        // keyer, key line, PTT or transmit request.
        let src = include_str!("cw_sidetone_if.rs");
        let code: String = src
            .split("#[cfg(test)]")
            .next()
            .unwrap()
            .lines()
            .filter(|l| !l.trim_start().starts_with("//"))
            .collect();
        for bad in [
            "cw_if",
            "sbx_cw_tick",
            "ptt",
            "tx_guard",
            "radio_tx",
            "Keyer",
        ] {
            assert!(!code.contains(bad), "sidetone code mentions {bad}");
        }
    }

    #[test]
    fn bad_input() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_cw_sidetone_start(44100, 700, 20, 1000), -1);
        assert_eq!(unsafe { sbx_cw_sidetone_send(c"E".as_ptr()) }, -1);
        let mut b = [7i16; 4];
        assert_eq!(unsafe { sbx_cw_sidetone_read(b.as_mut_ptr(), 4) }, 0);
        assert_eq!(b, [0; 4]);
        assert_eq!(
            unsafe { sbx_cw_sidetone_read(core::ptr::null_mut(), 4) },
            -1
        );
        assert_eq!(unsafe { sbx_cw_sidetone_read(b.as_mut_ptr(), -1) }, -1);
        assert_eq!(sbx_cw_sidetone_start(8000, 700, 20, 1000), 0);
        assert_eq!(unsafe { sbx_cw_sidetone_send(core::ptr::null()) }, -1);
        unsafe { sbx_cw_sidetone_send(c"TT".as_ptr()) };
        assert_eq!(sbx_cw_sidetone_busy(), 1);
        sbx_cw_sidetone_stop();
        let mut tail = [0i16; 800];
        unsafe { sbx_cw_sidetone_read(tail.as_mut_ptr(), 800) };
        assert_eq!(sbx_cw_sidetone_busy(), 0);
    }

    #[test]
    fn timing_is_checked() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_cw_sidetone_start(8000, 700, 20, 1000), 0);
        assert_eq!(sbx_cw_sidetone_set_timing(10, 20, 50, 0, 0), 0);
        assert_eq!(sbx_cw_sidetone_set_timing(20, 10, 50, 0, 0), -1);
        assert_eq!(sbx_cw_sidetone_set_timing(-1, 20, 50, 0, 0), -1);
        assert_eq!(sbx_cw_sidetone_set_timing(20, 20, 50, 43, 0), -1);
    }
}
