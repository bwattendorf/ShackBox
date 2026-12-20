//! C interface for PSKReporter spotting (see `include/shackbox_pskreport.h`).
//!
//! The decoders' results go in with `sbx_psk_rep_add`; the network task
//! calls `sbx_psk_rep_poll` and sends what it returns as one UDP datagram
//! to report.pskreporter.info port 4739 (always from the same source
//! port). OFF until `sbx_psk_rep_enable(1, ..)`. Integers and pointers
//! only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use pskreport::encode;
use pskreport::grid;
use pskreport::report::{Heard, Mode, Refused, Reporter};

struct Global(UnsafeCell<Reporter>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(Reporter::new(0)));

fn st() -> &'static mut Reporter {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// No SNR measured (for `snr_db`).
pub const SBX_PSK_REP_NO_SNR: c_int = -1000;

fn code(r: Refused) -> c_int {
    match r {
        Refused::Off => -1,
        Refused::NoStation => -2,
        Refused::BadCall => -3,
        Refused::BadGrid => -4,
        Refused::BadFreq => -5,
        Refused::BadTime => -6,
        Refused::Duplicate => -7,
        Refused::Full => -8,
        Refused::BadText => -10,
    }
}

/// # Safety
/// `p` is NULL or NUL-terminated.
unsafe fn text<'a>(p: *const c_char) -> Option<&'a str> {
    if p.is_null() {
        return None;
    }
    // SAFETY: NUL-terminated.
    unsafe { CStr::from_ptr(p) }.to_str().ok()
}

/// Reset everything (OFF, no station) with a seed from the radio's random
/// source.
#[no_mangle]
pub extern "C" fn sbx_psk_rep_init(seed: u32) {
    *st() = Reporter::new(seed);
}

/// The operator's call, locator (4 or 6 characters), antenna text (NULL
/// or "" for none, at most 64) and software name and version (at most
/// 32). 0, or -3 bad call, -4 bad locator, -10 bad text.
///
/// # Safety
/// Each pointer is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_set_station(
    call: *const c_char,
    grid: *const c_char,
    antenna: *const c_char,
    software: *const c_char,
) -> c_int {
    // SAFETY: as documented.
    let (Some(c), Some(g), Some(s)) = (unsafe { text(call) }, unsafe { text(grid) }, unsafe {
        text(software)
    }) else {
        return -10;
    };
    // SAFETY: as documented.
    let a = unsafe { text(antenna) }.unwrap_or("");
    match st().set_station(c, g, a, s) {
        Ok(()) => 0,
        Err(e) => code(e),
    }
}

/// Turn reporting on (1) or off (0). Off drops everything waiting.
#[no_mangle]
pub extern "C" fn sbx_psk_rep_enable(on: c_int, mono_s: u32) {
    st().enable(on != 0, mono_s);
}

/// 1 while reporting is on.
#[no_mangle]
pub extern "C" fn sbx_psk_rep_enabled() -> c_int {
    c_int::from(st().enabled())
}

/// Mark records as test transmissions (1) or not (0).
#[no_mangle]
pub extern "C" fn sbx_psk_rep_set_test(on: c_int) {
    st().set_test(on != 0);
}

/// Send SNRs with the non-standard descriptor (1). Only with PSKReporter's
/// agreement; 0 by default.
#[no_mangle]
pub extern "C" fn sbx_psk_rep_set_snr_template(on: c_int) {
    st().set_snr_template(on != 0);
}

/// Send the record format descriptors again (new socket or network).
#[no_mangle]
pub extern "C" fn sbx_psk_rep_force_templates() {
    st().force_templates();
}

/// A station heard: its call, its locator (NULL or "" if the decode had
/// none), frequency in Hz, mode (SBX_PSK_REP_*), SNR in dB or
/// SBX_PSK_REP_NO_SNR, and the Unix time the transmission STARTED (the
/// slot start). 0, or -1 off, -2 no station, -3 bad call, -4 bad
/// locator, -5 bad frequency, -6 bad time, -7 duplicate, -8 full,
/// -9 bad mode, -10 bad text.
///
/// # Safety
/// `call` is NUL-terminated; `grid` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_add(
    mono_s: u32,
    call: *const c_char,
    grid: *const c_char,
    freq_hz: u32,
    mode: c_int,
    snr_db: c_int,
    start_unix: u32,
) -> c_int {
    let Some(mode) = Mode::from_code(mode) else {
        return -9;
    };
    // SAFETY: as documented.
    let Some(call) = (unsafe { text(call) }) else {
        return -10;
    };
    let grid = if grid.is_null() {
        None
    } else {
        // SAFETY: as documented.
        match unsafe { text(grid) } {
            Some(g) => Some(g),
            None => return -10,
        }
    };
    let snr = if snr_db == SBX_PSK_REP_NO_SNR {
        None
    } else {
        Some(snr_db.clamp(i32::from(i16::MIN), i32::from(i16::MAX)) as i16)
    };
    let h = Heard {
        call,
        grid,
        freq_hz,
        mode,
        snr,
        start: start_unix,
    };
    match st().add(mono_s, &h) {
        Ok(()) => 0,
        Err(e) => code(e),
    }
}

/// When a datagram is due, write it to `out` (at most `cap` bytes; give
/// 1400) and return its length: send it as one UDP datagram. 0: nothing
/// now. -11: `cap` too small, -10 bad arguments. `unix_s` is the radio's
/// real time; while it is unknown (before 2024) nothing is sent.
///
/// # Safety
/// `out` points to `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_poll(
    mono_s: u32,
    unix_s: u32,
    out: *mut u8,
    cap: u32,
) -> c_int {
    if out.is_null() {
        return -10;
    }
    let Ok(cap) = usize::try_from(cap) else {
        return -10;
    };
    // SAFETY: `out` points to `cap` bytes.
    let buf = unsafe { core::slice::from_raw_parts_mut(out, cap) };
    match st().poll(mono_s, unix_s, buf) {
        Ok(n) => c_int::try_from(n).unwrap_or(-11),
        Err(encode::Error::TooSmall) => -11,
        Err(encode::Error::BadString) => -10,
    }
}

/// Seconds until the next send may happen (0 when due), -1 while off.
#[no_mangle]
pub extern "C" fn sbx_psk_rep_due_in(mono_s: u32) -> c_int {
    match st().due_in(mono_s) {
        Some(s) => c_int::try_from(s).unwrap_or(c_int::MAX),
        None => -1,
    }
}

/// Counters (layout in the header).
#[repr(C)]
pub struct SbxPskRepStats {
    pub queued: u32,
    pub accepted: u32,
    pub duplicates: u32,
    pub dropped_full: u32,
    pub dropped_old: u32,
    pub sent_records: u32,
    pub datagrams: u32,
}

/// Fill `out` with the counters. 0, or -10.
///
/// # Safety
/// `out` is NULL or points to an `sbx_psk_rep_stats`.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_stats(out: *mut SbxPskRepStats) -> c_int {
    if out.is_null() {
        return -10;
    }
    let s = st().stats();
    // SAFETY: as documented.
    unsafe {
        out.write(SbxPskRepStats {
            queued: s.queued,
            accepted: s.accepted,
            duplicates: s.duplicates,
            dropped_full: s.dropped_full,
            dropped_old: s.dropped_old,
            sent_records: s.sent_records,
            datagrams: s.datagrams,
        });
    }
    0
}

/// The locator of a position (millionths of a degree, north and east
/// positive), 4 or 6 characters, into `out` (7 bytes, NUL-terminated).
/// Only for an operator who picked "locator from GPS". 0, or -4, -10.
///
/// # Safety
/// `out` is NULL or points to 7 writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rep_grid_from_e6(
    lat_e6: i32,
    lon_e6: i32,
    chars: c_int,
    out: *mut c_char,
) -> c_int {
    if out.is_null() {
        return -10;
    }
    let Ok(chars) = u8::try_from(chars) else {
        return -4;
    };
    let Some(g) = grid::from_e6(lat_e6, lon_e6, chars) else {
        return -4;
    };
    // SAFETY: `out` points to 7 bytes.
    let dst = unsafe { core::slice::from_raw_parts_mut(out.cast::<u8>(), 7) };
    dst.fill(0);
    let b = g.as_str().as_bytes();
    if let Some(d) = dst.get_mut(..b.len()) {
        d.copy_from_slice(b);
    }
    0
}
