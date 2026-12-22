//! C interface for the FST4W-style beacon modem (see
//! `include/shackbox_fst4w.h`).
//!
//! Transmit side: `sbx_fst4w_tones` turns a message into the 160 channel
//! tone numbers (0..=3) a transmit hook would key; nothing here keys a
//! radio. Receive side (FST4W-120 only): feed 12 kHz audio for a slot, then
//! `sbx_fst4w_finish` and read the spots, which carry the same fields WSPR's
//! spots do so a "who heard me" feature takes them unchanged.
//!
//! The receiver is about 0.9 MB; it is a static here. Integers and pointers
//! only (soft-float caller); one task, never an interrupt.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use fst4w::rx::{Receiver, MAX_SPOTS};
use fst4w::{Message, SYMBOLS};
use wspr::rx::Spot;

struct Inner {
    rx: Receiver,
    spots: [Option<Spot>; MAX_SPOTS],
    n: usize,
}

struct Global(UnsafeCell<Inner>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(Inner {
    rx: Receiver::new(),
    spots: [None; MAX_SPOTS],
    n: 0,
}));

fn st() -> &'static mut Inner {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// The 160 channel tone numbers (0..=3) of a message: callsign, 4-character
/// grid and power in dBm (0, 3, 7, 10 ... 60). Returns 0, or -1 if any field
/// is bad (then `out` is left untouched).
///
/// # Safety
/// `call` and `grid` are NUL-terminated strings; `out` is 160 writable
/// bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fst4w_tones(
    call: *const c_char,
    grid: *const c_char,
    dbm: c_int,
    out: *mut u8,
) -> c_int {
    if call.is_null() || grid.is_null() || out.is_null() || !(0..=60).contains(&dbm) {
        return -1;
    }
    let (Ok(c), Ok(g)) = (
        unsafe { CStr::from_ptr(call) }.to_str(),
        unsafe { CStr::from_ptr(grid) }.to_str(),
    ) else {
        return -1;
    };
    match fst4w::tones_for(c, g, dbm as i8) {
        Ok(t) => {
            let dst = unsafe { core::slice::from_raw_parts_mut(out, SYMBOLS) };
            dst.copy_from_slice(&t);
            0
        }
        Err(_) => -1,
    }
}

/// One decoded signal (the layout WSPR's receive spots use).
#[repr(C)]
pub struct RxSpot {
    /// Callsign, NUL-terminated.
    pub call: [u8; 7],
    /// Four-character grid, NUL-terminated.
    pub grid: [u8; 5],
    pub dbm: i8,
    pub _pad: u8,
    /// Audio frequency of the lowest tone, tenths of a hertz (add the dial
    /// frequency).
    pub freq_dhz: i32,
    /// Start time against the nominal 1 s into the slot, tenths of a second.
    pub dt_ds: i16,
    /// Signal to noise in 2500 Hz, dB.
    pub snr_db: i16,
}

/// Begin a slot (FST4W-120). Call at the start of the slot's UTC minute, then
/// push audio from that instant. Forgets the last slot's spots. Returns 0.
#[no_mangle]
pub extern "C" fn sbx_fst4w_start() -> c_int {
    let s = st();
    s.spots = [None; MAX_SPOTS];
    s.n = 0;
    s.rx.start();
    0
}

/// Feed 12 kHz signed 16-bit mono audio (any chunk size). Audio past the end
/// of the slot is ignored.
///
/// # Safety
/// `samples` points to `n` readable values.
#[no_mangle]
pub unsafe extern "C" fn sbx_fst4w_push(samples: *const i16, n: u32) {
    if samples.is_null() {
        return;
    }
    let x = unsafe { core::slice::from_raw_parts(samples, n as usize) };
    st().rx.push(x);
}

/// Seconds of audio taken since `sbx_fst4w_start`.
#[no_mangle]
pub extern "C" fn sbx_fst4w_seconds() -> u32 {
    st().rx.seconds()
}

/// Decode what has been heard (takes a moment of CPU: call from a
/// low-priority task). Returns the number of spots.
#[no_mangle]
pub extern "C" fn sbx_fst4w_finish() -> c_int {
    let s = st();
    let mut out = [None; MAX_SPOTS];
    let n = s.rx.finish(&mut out);
    s.spots = out;
    s.n = n;
    n as c_int
}

fn put(o: &mut RxSpot, sp: &Spot) {
    put_message(o, &sp.message);
    o.freq_dhz = (sp.freq_hz * 10.0) as i32;
    o.dt_ds = (sp.dt_s * 10.0) as i16;
    o.snr_db = (sp.snr_db + if sp.snr_db < 0.0 { -0.5 } else { 0.5 }) as i16;
}

fn put_message(o: &mut RxSpot, m: &Message) {
    o.call = [0; 7];
    let c = m.call().as_bytes();
    let n = c.len().min(6);
    o.call[..n].copy_from_slice(&c[..n]);
    o.grid = [0; 5];
    o.grid[..4].copy_from_slice(m.grid().as_bytes());
    o.dbm = m.dbm;
    o._pad = 0;
}

/// Spot `i` of the last `finish`. 0, or -1 if there is none.
///
/// # Safety
/// `out` is valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_fst4w_spot(i: c_int, out: *mut RxSpot) -> c_int {
    let s = st();
    let (Some(o), true) = (unsafe { out.as_mut() }, i >= 0 && (i as usize) < s.n) else {
        return -1;
    };
    let Some(sp) = s.spots[i as usize] else {
        return -1;
    };
    put(o, &sp);
    0
}
