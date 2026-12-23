//! C interface for 9600 baud G3RUH packet receive (see
//! `include/shackbox_g3ruh.h`).
//!
//! FM discriminator samples are pushed in; AX.25 frames with a good FCS
//! wait in a small queue, read raw or as TNC2 text. Receive only. Needs a
//! wide discriminator the firmware does not give yet (see the header).
//! Integers and pointers only; one task.

use aprs::ax25::{Frame, SliceWriter};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use g3ruh::rx::{Receiver, FRAME_MAX};

/// Counts and slicer state (C: `struct sbx_g3ruh_status`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxG3ruhStatus {
    pub bits: u32,
    pub frames: u32,
    pub dropped: u32,
    /// 1 while the eye is open (data carrier detect).
    pub dcd: i32,
    /// Eye opening, 0..100.
    pub eye_pct: i32,
    /// Bit clock correction, ppm (positive: the sender is slow).
    pub clock_ppm: i32,
    /// DC removed, input units (a frequency error between the stations).
    pub dc: i32,
}

struct Global(UnsafeCell<Option<Receiver>>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(None));

fn st() -> &'static mut Option<Receiver> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

fn round(v: f32) -> i32 {
    if !v.is_finite() {
        0
    } else if v < 0.0 {
        (v - 0.5) as i32
    } else {
        (v + 0.5) as i32
    }
}

/// Start (or restart) the receiver for discriminator samples at
/// `rate_hz` (24000 or more). 0, or -1 (refused).
#[no_mangle]
pub extern "C" fn sbx_g3ruh_init(rate_hz: c_int) -> c_int {
    let Ok(r) = u32::try_from(rate_hz) else {
        return -1;
    };
    match Receiver::new(r) {
        Some(rx) => {
            *st() = Some(rx);
            0
        }
        None => -1,
    }
}

/// Clear the loops, the counts and the frame queue.
#[no_mangle]
pub extern "C" fn sbx_g3ruh_reset() {
    if let Some(r) = st().as_mut() {
        r.reset();
    }
}

/// Discriminator samples in (signed 16-bit, any scale, either polarity).
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_g3ruh_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let Some(r) = st().as_mut() else { return };
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    r.push(x);
}

/// Frames waiting to be read.
#[no_mangle]
pub extern "C" fn sbx_g3ruh_waiting() -> c_int {
    st().as_ref().map_or(0, |r| r.frames_waiting() as c_int)
}

/// Copy the oldest waiting frame (address field first, FCS removed) into
/// `out`; its length, or 0 if none waits (cut to `cap` if longer).
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_g3ruh_read_frame(out: *mut u8, cap: c_int) -> c_int {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    let Some(r) = st().as_mut() else { return 0 };
    let o = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    r.read_frame(o).map_or(0, |n| n as c_int)
}

/// Take the oldest waiting frame as NUL-terminated TNC2 text (bytes
/// outside printable ASCII as '.'); its length, 0 if none waits, -1 if it
/// was not AX.25 or did not fit (the frame is used up either way).
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_g3ruh_read_tnc2(out: *mut c_char, cap: c_int) -> c_int {
    if out.is_null() || cap <= 1 {
        return 0;
    }
    let Some(r) = st().as_mut() else { return 0 };
    let mut buf = [0u8; FRAME_MAX];
    let Some(n) = r.read_frame(&mut buf) else {
        return 0;
    };
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    let Some((last, text)) = o.split_last_mut() else {
        return -1;
    };
    *last = 0;
    let Some(f) = buf.get(..n).and_then(Frame::decode) else {
        if let Some(b) = text.first_mut() {
            *b = 0;
        }
        return -1;
    };
    let mut w = SliceWriter::new(text);
    let ok = f.write_tnc2(&mut w).is_ok();
    let len = w.len;
    for b in text.iter_mut().take(len) {
        if !(0x20..0x7F).contains(b) {
            *b = b'.';
        }
    }
    if let Some(end) = text.get_mut(len) {
        *end = 0;
    }
    if ok {
        len as c_int
    } else {
        -1
    }
}

/// Counts and slicer state (all zero before `init`).
///
/// # Safety
/// `out` points to one `struct sbx_g3ruh_status`.
#[no_mangle]
pub unsafe extern "C" fn sbx_g3ruh_status(out: *mut SbxG3ruhStatus) {
    if out.is_null() {
        return;
    }
    let v = st().as_ref().map_or(SbxG3ruhStatus::default(), |r| {
        let c = r.counts();
        let s = r.slicer();
        SbxG3ruhStatus {
            bits: c.bits,
            frames: c.frames,
            dropped: c.dropped,
            dcd: s.dcd() as i32,
            eye_pct: round(s.eye() * 100.0),
            clock_ppm: round(s.clock_ppm()),
            dc: round(s.dc()),
        }
    });
    unsafe { *out = v };
}

// -- Transmit: library only. These make frequency samples; nothing keys a
// radio. A firmware hook must ask through tx_guard (Transmit OFF by
// default, the power cap, the SWR trip, the watchdog) and stays locked
// until Bruce's bench check. Memory is the caller's (`crate::lent`).

const G3RUH_TX_TAG: u32 = 0x3952_5458; // "9RTX"

/// Bytes `sbx_g3ruh_tx_init` needs (8-byte aligned).
#[no_mangle]
pub extern "C" fn sbx_g3ruh_tx_bytes() -> u32 {
    crate::lent::bytes::<g3ruh::tx::Modulator>()
}

/// Build a modulator in `mem` (`bytes` long) for frequency samples at
/// `rate_hz` (24000..96000), `dev_hz` deviation of a steady level
/// (1000..3500), `pre`/`post` flags around each frame (1..400). 1 done,
/// 0 refused (then `mem` is not a handle).
///
/// # Safety
/// `mem` must be null or point to `bytes` writable bytes kept for the
/// handle's use.
#[no_mangle]
pub unsafe extern "C" fn sbx_g3ruh_tx_init(
    mem: *mut core::ffi::c_void,
    bytes: u32,
    rate_hz: c_int,
    dev_hz: c_int,
    pre: c_int,
    post: c_int,
) -> c_int {
    let make = || {
        let mut m = g3ruh::tx::Modulator::new(u32::try_from(rate_hz).ok()?)?;
        m.configure(
            u16::try_from(pre).ok()?,
            u16::try_from(post).ok()?,
            u16::try_from(dev_hz).ok()?,
        )
        .ok()?;
        Some(m)
    };
    // SAFETY: the caller's buffer, per the header.
    c_int::from(unsafe { crate::lent::place(mem, bytes, G3RUH_TX_TAG, make) }.is_some())
}

fn g3ruh_tx<'a>(h: *mut core::ffi::c_void) -> Option<&'a mut g3ruh::tx::Modulator> {
    // SAFETY: a handle from sbx_g3ruh_tx_init, checked by its tag.
    unsafe { crate::lent::get(h, G3RUH_TX_TAG) }
}

/// Queue an AX.25 frame (`len` bytes, no FCS; 1..330). 1 queued, 0
/// refused (busy, length, bad handle).
///
/// # Safety
/// `frame` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_g3ruh_tx_send(
    h: *mut core::ffi::c_void,
    frame: *const u8,
    len: c_int,
) -> c_int {
    let Some(m) = g3ruh_tx(h) else { return 0 };
    let Ok(n) = usize::try_from(len) else {
        return 0;
    };
    if frame.is_null() || n == 0 {
        return 0;
    }
    // SAFETY: the caller's frame, `len` bytes.
    let f = unsafe { core::slice::from_raw_parts(frame, n) };
    c_int::from(m.send(f).is_ok())
}

/// Up to `n` frequency samples (Q15 of 4000 Hz) into `out`; the count
/// written, fewer than `n` only at the frame's end (0 when idle).
///
/// # Safety
/// `out` has room for `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_g3ruh_tx_read(
    h: *mut core::ffi::c_void,
    out: *mut i16,
    n: c_int,
) -> c_int {
    let Some(m) = g3ruh_tx(h) else { return 0 };
    let Ok(n) = usize::try_from(n) else { return 0 };
    if out.is_null() || n == 0 {
        return 0;
    }
    // SAFETY: the caller's buffer, `n` samples.
    let o = unsafe { core::slice::from_raw_parts_mut(out, n) };
    c_int::try_from(m.fill(o)).unwrap_or(0)
}

/// 1 while a frame is queued or going out.
#[no_mangle]
pub extern "C" fn sbx_g3ruh_tx_busy(h: *mut core::ffi::c_void) -> c_int {
    g3ruh_tx(h).map_or(0, |m| c_int::from(m.busy()))
}

/// Drop what is left of the frame.
#[no_mangle]
pub extern "C" fn sbx_g3ruh_tx_abort(h: *mut core::ffi::c_void) {
    if let Some(m) = g3ruh_tx(h) {
        m.abort();
    }
}
