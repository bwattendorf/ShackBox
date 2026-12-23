//! C interface for CW-skimmer DX alerts and the ranked worklist (see
//! `include/shackbox_skimalert.h`).
//!
//! The skimmer (`skim_if`) decodes callsigns; this takes each decoded
//! signal (callsign, offset, SNR, speed, time) and raises an alert when
//! the call is on a wanted-call watch list, or when its DXCC entity is not
//! yet worked (a "new one"). It also keeps a ranked worklist of the
//! strongest and freshest signals, with a "next" pick to step through
//! them. The DXCC entity code comes from the caller (resolved with the
//! awards prefix table, `sbx_awards_lookup`); 0 means not known.
//!
//! **Receive only: nothing here tunes the radio or keys it.** It only
//! suggests. Integers and pointers only (offsets in tenths of Hz, SNR in
//! tenths of dB, speed in tenths of WPM); one task. The engine lives in
//! static memory (a few kB of .bss).

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};

use skimmer::alert::{Alert, Ranked, Signal, RANK_MAX};

/// An alert (C: `struct sbx_skimalert`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxSkimAlert {
    /// Audio offset of the signal, tenths of Hz.
    pub offset_dhz: i32,
    /// Signal to noise in 500 Hz, tenths of dB.
    pub snr_ddb: i32,
    /// When it was heard, ms since the skimmer started.
    pub t_ms: u32,
    /// Speed, tenths of WPM.
    pub wpm_x10: u16,
    /// DXCC entity code (0 if not known; always set for a new-entity alert).
    pub dxcc: u16,
    /// 1 = on the watch list, 2 = a new DXCC entity.
    pub kind: u8,
    pub reserved: [u8; 3],
    /// The callsign, NUL-terminated.
    pub call: [u8; 12],
}

/// A ranked signal or "next" suggestion (C: `struct sbx_skimalert_sig`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxSkimAlertSig {
    pub offset_dhz: i32,
    pub snr_ddb: i32,
    pub t_ms: u32,
    pub wpm_x10: u16,
    pub dxcc: u16,
    pub call: [u8; 12],
}

struct Global(UnsafeCell<Alert>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(Alert::new()));

fn st() -> &'static mut Alert {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// Tenths of `x` (an integer tenths value) back to a plain unit for the
/// engine's f32 input.
fn from_tenths(dx: i32) -> f32 {
    dx as f32 / 10.0
}

fn tenths(x: f32, lo: i32, hi: i32) -> i32 {
    if !x.is_finite() {
        return 0;
    }
    let v = x * 10.0;
    let r = if v >= 0.0 { v + 0.5 } else { v - 0.5 };
    (r as i32).clamp(lo, hi)
}

/// # Safety
/// `p` is NULL or a NUL-terminated string.
unsafe fn cstr<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        &[]
    } else {
        // SAFETY: the caller passes a NUL-terminated string.
        unsafe { CStr::from_ptr(p) }.to_bytes()
    }
}

fn put_call(dst: &mut [u8; 12], src: &[u8]) {
    *dst = [0; 12];
    for (d, &c) in dst.iter_mut().zip(src.iter().take(11)) {
        *d = c;
    }
}

/// Forget the session (the ranked worklist and recent-alert memory). The
/// watch list, the worked set and the window are kept.
#[no_mangle]
pub extern "C" fn sbx_skimalert_reset() {
    st().reset();
}

/// The rate-limit window in ms (0 = no rate limiting).
#[no_mangle]
pub extern "C" fn sbx_skimalert_set_window_ms(ms: u32) {
    st().set_window_ms(ms);
}

/// Add a wanted call to the watch list (upper-cased). 1 if added, 0 if the
/// list is full, the call is empty or too long, already there, or NULL.
///
/// # Safety
/// `call` is NULL or a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_skimalert_watch_add(call: *const c_char) -> c_int {
    // SAFETY: as promised.
    let c = unsafe { cstr(call) };
    st().watch_add(c) as c_int
}

/// Empty the watch list.
#[no_mangle]
pub extern "C" fn sbx_skimalert_watch_clear() {
    st().watch_clear();
}

/// How many calls are on the watch list.
#[no_mangle]
pub extern "C" fn sbx_skimalert_watch_len() -> c_int {
    st().watch_len() as c_int
}

/// Mark a DXCC entity (1..=9999) as already worked, so it is not a "new
/// one". 0 or out of range is ignored.
#[no_mangle]
pub extern "C" fn sbx_skimalert_mark_worked(dxcc: u16) {
    st().mark_worked(dxcc);
}

/// Forget every worked entity (all become "new" again).
#[no_mangle]
pub extern "C" fn sbx_skimalert_clear_worked() {
    st().clear_worked();
}

/// Feed one decoded signal. `dxcc` is its DXCC entity code (0 if the
/// caller could not resolve it). The ranked worklist is always updated;
/// if the signal raises an alert and the window allows it, `*out` is
/// filled. Returns 1 if an alert was written, 0 if none, -1 for a NULL
/// call or NULL out.
///
/// # Safety
/// `call` is a NUL-terminated string, `out` points to a
/// `struct sbx_skimalert`.
#[no_mangle]
pub unsafe extern "C" fn sbx_skimalert_feed(
    call: *const c_char,
    dxcc: u16,
    offset_dhz: i32,
    snr_ddb: i32,
    wpm_x10: u16,
    t_ms: u32,
    out: *mut SbxSkimAlert,
) -> c_int {
    if call.is_null() || out.is_null() {
        return -1;
    }
    // SAFETY: checked non-NULL above.
    let c = unsafe { cstr(call) };
    if c.is_empty() {
        return -1;
    }
    let sig = Signal {
        call: c,
        offset_hz: from_tenths(offset_dhz),
        snr_db: from_tenths(snr_ddb),
        wpm: from_tenths(wpm_x10 as i32),
        t_ms,
    };
    match st().feed(&sig, dxcc) {
        Some(a) => {
            let mut r = SbxSkimAlert {
                offset_dhz: tenths(a.offset_hz, 0, 100_000),
                snr_ddb: tenths(a.snr_db, -990, 990),
                t_ms: a.t_ms,
                wpm_x10: tenths(a.wpm, 0, 999) as u16,
                dxcc: a.dxcc,
                kind: a.kind as u8,
                reserved: [0; 3],
                call: [0; 12],
            };
            put_call(&mut r.call, a.call_bytes());
            // SAFETY: checked non-NULL; the caller gives a valid struct.
            unsafe { *out = r };
            1
        }
        None => 0,
    }
}

fn fill_sig(s: &Ranked) -> SbxSkimAlertSig {
    let mut r = SbxSkimAlertSig {
        offset_dhz: tenths(s.offset_hz, 0, 100_000),
        snr_ddb: tenths(s.snr_db, -990, 990),
        t_ms: s.t_ms,
        wpm_x10: tenths(s.wpm, 0, 999) as u16,
        dxcc: s.dxcc,
        call: [0; 12],
    };
    put_call(&mut r.call, s.call_bytes());
    r
}

/// The best signal not visited yet, at time `now_ms`, into `*out`; it is
/// marked visited so the next call returns the one after it. 1 if written,
/// 0 if every signal has been visited (or the list is empty), -1 for NULL.
///
/// Receive only: this only suggests a signal to tune to; it never tunes.
///
/// # Safety
/// `out` points to a `struct sbx_skimalert_sig`.
#[no_mangle]
pub unsafe extern "C" fn sbx_skimalert_next(now_ms: u32, out: *mut SbxSkimAlertSig) -> c_int {
    if out.is_null() {
        return -1;
    }
    match st().next(now_ms) {
        Some(s) => {
            // SAFETY: checked non-NULL.
            unsafe { *out = fill_sig(&s) };
            1
        }
        None => 0,
    }
}

/// Mark every ranked signal un-visited, so `sbx_skimalert_next` walks the
/// whole list again.
#[no_mangle]
pub extern "C" fn sbx_skimalert_reset_visited() {
    st().reset_visited();
}

/// How many signals are in the ranked worklist.
#[no_mangle]
pub extern "C" fn sbx_skimalert_rank_len() -> c_int {
    st().rank_len() as c_int
}

/// Entry `i` of the worklist in rank order at time `now_ms` (0 = best),
/// visited or not, into `*out`. 1 if written, 0 if `i` is past the end,
/// -1 for NULL or a bad index.
///
/// # Safety
/// `out` points to a `struct sbx_skimalert_sig`.
#[no_mangle]
pub unsafe extern "C" fn sbx_skimalert_ranked(
    i: c_int,
    now_ms: u32,
    out: *mut SbxSkimAlertSig,
) -> c_int {
    if out.is_null() || i < 0 || i as usize >= RANK_MAX {
        return -1;
    }
    match st().rank_entry(i as usize, now_ms) {
        Some(s) => {
            // SAFETY: checked non-NULL.
            unsafe { *out = fill_sig(&s) };
            1
        }
        None => 0,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;

    static LOCK: Mutex<()> = Mutex::new(());

    fn reset_all() {
        sbx_skimalert_watch_clear();
        sbx_skimalert_clear_worked();
        sbx_skimalert_set_window_ms(skimmer::alert::DEFAULT_WINDOW_MS);
        sbx_skimalert_reset();
    }

    fn feed(call: &CStr, dxcc: u16, off: i32, snr: i32, wpm: u16, t: u32) -> (c_int, SbxSkimAlert) {
        let mut a = SbxSkimAlert::default();
        let r = unsafe { sbx_skimalert_feed(call.as_ptr(), dxcc, off, snr, wpm, t, &mut a) };
        (r, a)
    }

    #[test]
    fn watch_and_new_entity_through_c() {
        let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        reset_all();
        let w1baw = c"W1BAW";
        let ve3 = c"VE3XYZ";
        assert_eq!(unsafe { sbx_skimalert_watch_add(w1baw.as_ptr()) }, 1);
        assert_eq!(sbx_skimalert_watch_len(), 1);
        sbx_skimalert_mark_worked(291);

        // Watch hit, offset carried through as tenths.
        let (r, a) = feed(w1baw, 0, 7000, 150, 200, 2000);
        assert_eq!(r, 1);
        assert_eq!(a.kind, 1);
        assert_eq!(a.offset_dhz, 7000);
        assert_eq!(a.snr_ddb, 150);
        assert_eq!(&a.call[..5], b"W1BAW");

        // New entity.
        let (r, a) = feed(ve3, 1, 8000, 120, 240, 3000);
        assert_eq!(r, 1);
        assert_eq!(a.kind, 2);
        assert_eq!(a.dxcc, 1);

        // Worked entity, not watched: no alert.
        let k1 = c"K1ABC";
        assert_eq!(feed(k1, 291, 5000, 180, 250, 4000).0, 0);
        reset_all();
    }

    #[test]
    fn next_and_ranked_through_c() {
        let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        reset_all();
        let a = c"K1AAA";
        let b = c"K2BBB";
        feed(a, 0, 5000, 100, 200, 1000);
        feed(b, 0, 6000, 250, 200, 1000);
        assert_eq!(sbx_skimalert_rank_len(), 2);
        let mut s = SbxSkimAlertSig::default();
        assert_eq!(unsafe { sbx_skimalert_ranked(0, 1000, &mut s) }, 1);
        assert_eq!(&s.call[..5], b"K2BBB"); // strongest first
        assert_eq!(unsafe { sbx_skimalert_next(1000, &mut s) }, 1);
        assert_eq!(&s.call[..5], b"K2BBB");
        assert_eq!(unsafe { sbx_skimalert_next(1000, &mut s) }, 1);
        assert_eq!(&s.call[..5], b"K1AAA");
        assert_eq!(unsafe { sbx_skimalert_next(1000, &mut s) }, 0); // all visited
        reset_all();
    }

    #[test]
    fn null_and_bad_arguments() {
        let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        reset_all();
        let w = c"W1BAW";
        let mut a = SbxSkimAlert::default();
        assert_eq!(
            unsafe { sbx_skimalert_feed(core::ptr::null(), 0, 0, 0, 0, 0, &mut a) },
            -1
        );
        assert_eq!(
            unsafe { sbx_skimalert_feed(w.as_ptr(), 0, 0, 0, 0, 0, core::ptr::null_mut()) },
            -1
        );
        assert_eq!(unsafe { sbx_skimalert_watch_add(core::ptr::null()) }, 0);
        let mut s = SbxSkimAlertSig::default();
        assert_eq!(unsafe { sbx_skimalert_next(0, core::ptr::null_mut()) }, -1);
        assert_eq!(unsafe { sbx_skimalert_ranked(-1, 0, &mut s) }, -1);
        assert_eq!(
            unsafe { sbx_skimalert_ranked(RANK_MAX as c_int, 0, &mut s) },
            -1
        );
        reset_all();
    }

    #[test]
    fn layout_matches_the_header() {
        assert_eq!(core::mem::size_of::<SbxSkimAlert>(), 32);
        assert_eq!(core::mem::offset_of!(SbxSkimAlert, wpm_x10), 12);
        assert_eq!(core::mem::offset_of!(SbxSkimAlert, dxcc), 14);
        assert_eq!(core::mem::offset_of!(SbxSkimAlert, kind), 16);
        assert_eq!(core::mem::offset_of!(SbxSkimAlert, call), 20);
        assert_eq!(core::mem::size_of::<SbxSkimAlertSig>(), 28);
        assert_eq!(core::mem::offset_of!(SbxSkimAlertSig, dxcc), 14);
        assert_eq!(core::mem::offset_of!(SbxSkimAlertSig, call), 16);
    }
}
