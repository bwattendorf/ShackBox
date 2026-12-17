//! C interface for the CW skimmer (see `include/shackbox_skim.h`).
//!
//! 12 kHz receive audio (the SSB/CW passband) is pushed in; up to 16 CW
//! signals are decoded at once and callsign spots wait in a queue (16)
//! until taken. Receive only: nothing here transmits. Integers and
//! pointers only (offsets in tenths of Hz, SNR in tenths of dB, speed in
//! tenths of WPM); one task. The skimmer lives in static memory (about
//! 65 kB of .bss).

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use skimmer::{Skimmer, CHANNELS, FS, TEXT};

/// A spot (C: `struct sbx_skim_spot`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxSkimSpot {
    /// Audio offset of the signal, tenths of Hz.
    pub offset_dhz: i32,
    /// Signal (key down) to noise in 500 Hz, tenths of dB (estimate).
    pub snr_ddb: i32,
    /// When it was spotted, ms of audio since `sbx_skim_start`.
    pub t_ms: u32,
    /// Speed, tenths of WPM.
    pub wpm_x10: u16,
    pub reserved: u16,
    /// The callsign, NUL-terminated.
    pub call: [u8; 12],
}

/// A channel (C: `struct sbx_skim_channel`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxSkimChannel {
    pub offset_dhz: i32,
    pub snr_ddb: i32,
    pub wpm_x10: u16,
    /// 1: keying heard now (the decoder's squelch is open).
    pub keying: u8,
    pub reserved: u8,
}

struct State {
    on: bool,
    sk: Skimmer,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(State {
    on: false,
    sk: Skimmer::new(),
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

fn tenths(x: f32, lo: i32, hi: i32) -> i32 {
    if !x.is_finite() {
        return 0;
    }
    let v = x * 10.0;
    let r = if v >= 0.0 { v + 0.5 } else { v - 0.5 };
    (r as i32).clamp(lo, hi)
}

/// Start (or restart) on audio at `sample_rate` Hz. Only 12000 is taken.
/// Returns 0, or -1 for another rate.
#[no_mangle]
pub extern "C" fn sbx_skim_start(sample_rate: c_int) -> c_int {
    if sample_rate != FS as c_int {
        return -1;
    }
    let s = st();
    s.sk.reset();
    s.on = true;
    0
}

/// Stop: samples are ignored until the next start.
#[no_mangle]
pub extern "C" fn sbx_skim_stop() {
    st().on = false;
}

/// Feed audio (12 kHz, signed 16-bit mono).
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_skim_samples(x: *const i16, n: c_int) {
    let s = st();
    if x.is_null() || n <= 0 || !s.on {
        return;
    }
    // SAFETY: the caller gives n samples at x.
    let v = unsafe { core::slice::from_raw_parts(x, n as usize) };
    s.sk.push(v);
}

/// Take the next spot into `out`: 1 if there was one, 0 if none, -1 for
/// NULL or not started.
///
/// # Safety
/// `out` is NULL or points to a `struct sbx_skim_spot`.
#[no_mangle]
pub unsafe extern "C" fn sbx_skim_spot(out: *mut SbxSkimSpot) -> c_int {
    let s = st();
    if out.is_null() || !s.on {
        return -1;
    }
    let Some(p) = s.sk.spot() else {
        return 0;
    };
    let mut call = [0u8; 12];
    for (d, &c) in call.iter_mut().zip(p.call_bytes().iter().take(11)) {
        *d = c;
    }
    let r = SbxSkimSpot {
        offset_dhz: tenths(p.offset_hz, 0, 100_000),
        snr_ddb: tenths(p.snr_db, -990, 990),
        t_ms: p.t_ms,
        wpm_x10: tenths(p.wpm, 0, 999) as u16,
        reserved: 0,
        call,
    };
    // SAFETY: checked non-NULL; the caller gives a valid struct.
    unsafe { *out = r };
    1
}

/// Spots dropped because the queue was full.
#[no_mangle]
pub extern "C" fn sbx_skim_spots_lost() -> u32 {
    st().sk.spots_lost()
}

/// How many channels there are (signals decoded at once).
#[no_mangle]
pub extern "C" fn sbx_skim_max_channels() -> c_int {
    CHANNELS as c_int
}

/// Channel `i` into `out`: 1 if it is following a signal, 0 if idle, -1
/// for NULL, a bad index or not started.
///
/// # Safety
/// `out` is NULL or points to a `struct sbx_skim_channel`.
#[no_mangle]
pub unsafe extern "C" fn sbx_skim_channel(i: c_int, out: *mut SbxSkimChannel) -> c_int {
    let s = st();
    if out.is_null() || !s.on || i < 0 || i as usize >= CHANNELS {
        return -1;
    }
    let r = match s.sk.channel(i as usize) {
        Some(c) => SbxSkimChannel {
            offset_dhz: tenths(c.offset_hz, 0, 100_000),
            snr_ddb: tenths(c.snr_db, -990, 990),
            wpm_x10: tenths(c.wpm, 0, 999) as u16,
            keying: c.keying as u8,
            reserved: 0,
        },
        None => SbxSkimChannel::default(),
    };
    // SAFETY: checked non-NULL; the caller gives a valid struct.
    unsafe { *out = r };
    (s.sk.channel(i as usize).is_some()) as c_int
}

/// Channel `i`'s recent text (up to 48 characters, oldest first) into
/// `buf` of `len` bytes, NUL-terminated. Returns the characters written
/// (0 for an idle channel), or -1 for NULL, len < 1, a bad index or not
/// started.
///
/// # Safety
/// `buf` is NULL or points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_skim_channel_text(i: c_int, buf: *mut c_char, len: c_int) -> c_int {
    let s = st();
    if buf.is_null() || len < 1 || !s.on || i < 0 || i as usize >= CHANNELS {
        return -1;
    }
    let mut t = [0u8; TEXT];
    let room = (len as usize - 1).min(TEXT);
    let n = s.sk.channel_text(i as usize, &mut t[..room]);
    // SAFETY: the caller gives len bytes at buf; n + 1 <= len.
    let out = unsafe { core::slice::from_raw_parts_mut(buf as *mut u8, n + 1) };
    out[..n].copy_from_slice(&t[..n]);
    out[n] = 0;
    n as c_int
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;

    static LOCK: Mutex<()> = Mutex::new(());

    #[test]
    fn refuses_other_rates_and_bad_arguments() {
        let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        assert_eq!(sbx_skim_start(8000), -1);
        sbx_skim_stop();
        let mut sp = SbxSkimSpot::default();
        assert_eq!(unsafe { sbx_skim_spot(&mut sp) }, -1);
        assert_eq!(sbx_skim_start(12000), 0);
        assert_eq!(unsafe { sbx_skim_spot(core::ptr::null_mut()) }, -1);
        assert_eq!(unsafe { sbx_skim_spot(&mut sp) }, 0);
        let mut ch = SbxSkimChannel::default();
        assert_eq!(unsafe { sbx_skim_channel(-1, &mut ch) }, -1);
        assert_eq!(unsafe { sbx_skim_channel(16, &mut ch) }, -1);
        assert_eq!(unsafe { sbx_skim_channel(0, &mut ch) }, 0);
        let mut b = [0 as c_char; 4];
        assert_eq!(unsafe { sbx_skim_channel_text(0, b.as_mut_ptr(), 0) }, -1);
        assert_eq!(unsafe { sbx_skim_channel_text(0, b.as_mut_ptr(), 4) }, 0);
        assert_eq!(b[0], 0);
        unsafe { sbx_skim_samples(core::ptr::null(), 100) };
        assert_eq!(sbx_skim_max_channels(), 16);
        sbx_skim_stop();
    }

    #[test]
    fn layout_matches_the_header() {
        assert_eq!(core::mem::size_of::<SbxSkimSpot>(), 28);
        assert_eq!(core::mem::offset_of!(SbxSkimSpot, wpm_x10), 12);
        assert_eq!(core::mem::offset_of!(SbxSkimSpot, call), 16);
        assert_eq!(core::mem::size_of::<SbxSkimChannel>(), 12);
    }

    #[test]
    fn tenths_round_and_clamp() {
        assert_eq!(tenths(1234.56, 0, 100_000), 12346);
        assert_eq!(tenths(-3.04, -990, 990), -30);
        assert_eq!(tenths(500.0, -990, 990), 990);
        assert_eq!(tenths(f32::NAN, 0, 10), 0);
    }
}
