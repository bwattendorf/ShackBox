//! C interface for 1200 bit/s BPSK satellite telemetry receive (see
//! `include/shackbox_bpsk1200.h`).
//!
//! SSB receive audio is pushed in; AX.25 frames with a good FCS wait in a
//! small queue, read raw or as TNC2 text. Receive only: nothing here can
//! key the radio. Integers and pointers only; one task.

use aprs::ax25::{Frame, SliceWriter};
use bpsk1200::rx::{Receiver, FRAME_MAX};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};

/// Counts for a status display (C: `struct sbx_bpsk1200_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxBpsk1200Counts {
    pub symbols: u32,
    pub frames: u32,
    pub dropped: u32,
    pub locks: u32,
}

struct Global(UnsafeCell<Option<Receiver>>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(None));

fn st() -> &'static mut Option<Receiver> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// Start (or restart) the receiver: `rate_hz` 8000, 12000, 16000, 24000 or
/// 48000; `centre_hz` the carrier's audio frequency (1000 .. rate/2 -
/// 1900); `scrambled` 1 for G3RUH descrambling (most satellites), 0 for
/// plain NRZI. 0, or -1 (refused).
#[no_mangle]
pub extern "C" fn sbx_bpsk1200_init(rate_hz: c_int, centre_hz: c_int, scrambled: c_int) -> c_int {
    let (Ok(r), Ok(c)) = (u32::try_from(rate_hz), u32::try_from(centre_hz)) else {
        return -1;
    };
    match Receiver::new(r, c, scrambled != 0) {
        Some(rx) => {
            *st() = Some(rx);
            0
        }
        None => -1,
    }
}

/// Carrier loop bandwidth in Hz (10..200, default 40): wider follows a
/// faster Doppler change, narrower copes with more noise.
#[no_mangle]
pub extern "C" fn sbx_bpsk1200_set_loop_bw(hz: c_int) {
    if let Some(r) = st().as_mut() {
        r.set_loop_bw(hz.clamp(10, 200) as u32);
    }
}

/// Clear the loops and the frame queue (settings kept).
#[no_mangle]
pub extern "C" fn sbx_bpsk1200_reset() {
    if let Some(r) = st().as_mut() {
        r.reset();
    }
}

/// Audio in (signed 16-bit mono at the rate given to `init`).
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_bpsk1200_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let Some(r) = st().as_mut() else { return };
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    r.push(x);
}

/// Frames waiting to be read.
#[no_mangle]
pub extern "C" fn sbx_bpsk1200_waiting() -> c_int {
    st().as_ref().map_or(0, |r| r.frames_waiting() as c_int)
}

/// Copy the oldest waiting frame (address field first, FCS removed) into
/// `out`; returns its length, or 0 if none waits. A longer frame is cut to
/// `cap` bytes.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_bpsk1200_read_frame(out: *mut u8, cap: c_int) -> c_int {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    let Some(r) = st().as_mut() else { return 0 };
    let o = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    r.read_frame(o).map_or(0, |n| n as c_int)
}

/// Take the oldest waiting frame and write it as TNC2 text
/// ("SRC>DST,PATH:info", NUL-terminated, non-printable bytes as '.'),
/// returning the text's length; 0 if none waits, -1 if the frame was not
/// AX.25 (it is dropped) or the text did not fit in `cap`.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_bpsk1200_read_tnc2(out: *mut c_char, cap: c_int) -> c_int {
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

/// 1 while the carrier loop holds the carrier, else 0.
#[no_mangle]
pub extern "C" fn sbx_bpsk1200_locked() -> c_int {
    st().as_ref().map_or(0, |r| r.locked() as c_int)
}

/// The carrier's offset from the centre in tenths of a Hz (positive:
/// above). The satellite page can add it to its Doppler correction.
#[no_mangle]
pub extern "C" fn sbx_bpsk1200_offset_dhz() -> c_int {
    st().as_ref().map_or(0, |r| {
        let v = r.offset_hz() * 10.0;
        if v.is_finite() {
            (if v < 0.0 { v - 0.5 } else { v + 0.5 }) as c_int
        } else {
            0
        }
    })
}

/// Counts so far (all zero before `init`).
///
/// # Safety
/// `out` points to one `struct sbx_bpsk1200_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_bpsk1200_counts(out: *mut SbxBpsk1200Counts) {
    if out.is_null() {
        return;
    }
    let c = st().as_ref().map(|r| r.counts()).unwrap_or_default();
    let v = SbxBpsk1200Counts {
        symbols: c.symbols,
        frames: c.frames,
        dropped: c.dropped,
        locks: c.locks,
    };
    unsafe { *out = v };
}
