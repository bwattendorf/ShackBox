//! C interface for WSPR receive (see `include/shackbox_wsprrx.h`).
//!
//! 12 kHz audio is pushed in from the start of every even UTC minute; at
//! the end of the slot `sbx_wsprrx_finish()` decodes. The receiver (911 kB)
//! is in the receivers' shared work area (`rxmode_if`): claim it for WSPR
//! first. Integers and pointers only; one task.

use crate::rxmode_if;
use core::cell::UnsafeCell;
use core::ffi::c_int;
use wspr::rx::{RawSpot, Spot, MAX_SPOTS};

/// The last slot's spots and MarsChat frames (the receiver is in the
/// shared work area).
struct Inner {
    spots: [Option<Spot>; MAX_SPOTS],
    n: usize,
    mc: [Option<RawSpot>; MAX_SPOTS],
    n_mc: usize,
}

struct Global(UnsafeCell<Inner>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(Inner {
    spots: [None; MAX_SPOTS],
    n: 0,
    mc: [None; MAX_SPOTS],
    n_mc: 0,
}));

fn st() -> &'static mut Inner {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// One decoded signal.
#[repr(C)]
pub struct RxSpot {
    /// Callsign, NUL-terminated.
    pub call: [u8; 7],
    /// Four-character grid, NUL-terminated.
    pub grid: [u8; 5],
    pub dbm: i8,
    pub _pad: u8,
    /// Audio frequency of the lowest tone, tenths of a hertz (add the dial
    /// frequency; the signal's centre is 22 tenths higher).
    pub freq_dhz: i32,
    /// Start time against the nominal 1 s into the slot, tenths of a second.
    pub dt_ds: i16,
    /// Signal to noise in 2500 Hz, dB.
    pub snr_db: i16,
}

/// Begin a slot. Call at the start of an even UTC minute, then push audio
/// from that instant. Forgets the last slot's spots. 0, or -1 if WSPR does
/// not hold the work area (`sbx_rxmode_claim`).
#[no_mangle]
pub extern "C" fn sbx_wsprrx_start() -> c_int {
    let s = st();
    s.spots = [None; MAX_SPOTS];
    s.n = 0;
    s.mc = [None; MAX_SPOTS];
    s.n_mc = 0;
    match rxmode_if::wspr() {
        Some(rx) => {
            rx.start();
            0
        }
        None => -1,
    }
}

/// Feed 12 kHz signed 16-bit mono audio (any chunk size). Audio past the
/// end of the slot is ignored, and all of it while WSPR does not hold the
/// area.
///
/// # Safety
/// `samples` points to `n` readable values.
#[no_mangle]
pub unsafe extern "C" fn sbx_wsprrx_push(samples: *const i16, n: u32) {
    if samples.is_null() {
        return;
    }
    let x = unsafe { core::slice::from_raw_parts(samples, n as usize) };
    if let Some(rx) = rxmode_if::wspr() {
        rx.push(x);
    }
}

/// Seconds of audio taken since `sbx_wsprrx_start` (0 while WSPR does not
/// hold the area).
#[no_mangle]
pub extern "C" fn sbx_wsprrx_seconds() -> u32 {
    rxmode_if::wspr().map_or(0, |rx| rx.seconds())
}

/// Decode what has been heard (takes a second or two of CPU on the ARM:
/// call from a low-priority task). Returns the number of WSPR spots, 0 if
/// the slot was too short, -1 if WSPR does not hold the work area.
///
/// MarsChat frames (the text chat sent as WSPR, `shackbox_marschat.h`)
/// heard in the slot are kept apart: `sbx_wsprrx_mc_count` and
/// `sbx_wsprrx_mc_frame`. A decode that passes MarsChat's check is
/// MarsChat, not a spot, even if it would also unpack as a WSPR message
/// (about 1 real WSPR message in 350 does; MarsChat's document says so).
#[no_mangle]
pub extern "C" fn sbx_wsprrx_finish() -> c_int {
    let s = st();
    s.spots = [None; MAX_SPOTS];
    s.n = 0;
    s.mc = [None; MAX_SPOTS];
    s.n_mc = 0;
    let Some(rx) = rxmode_if::wspr() else {
        return -1;
    };
    let mut raw = [None; MAX_SPOTS];
    let n = rx.finish_raw(
        |p| marschat::frame::is_marschat(p.bits()) || wspr::unpack(p).is_some(),
        &mut raw,
    );
    for r in raw.iter().take(n).flatten() {
        if marschat::frame::is_marschat(r.packed.bits()) {
            s.mc[s.n_mc] = Some(*r);
            s.n_mc += 1;
        } else if let Some(message) = wspr::unpack(r.packed) {
            s.spots[s.n] = Some(Spot {
                message,
                freq_hz: r.freq_hz,
                dt_s: r.dt_s,
                snr_db: r.snr_db,
            });
            s.n += 1;
        }
    }
    s.n as c_int
}

/// A MarsChat frame as the WSPR receiver heard it.
#[repr(C)]
pub struct RxFrame {
    /// The 50 bits, the first sent the top bit of `bits[0]`; the low 6
    /// bits of `bits[6]` are 0 (the layout `sbx_marschat_heard` takes).
    pub bits: [u8; 7],
    pub _pad: u8,
    /// As `RxSpot`.
    pub freq_dhz: i32,
    pub dt_ds: i16,
    pub snr_db: i16,
}

/// MarsChat frames of the last `finish` (of any version: give each to
/// `sbx_marschat_heard`, which keeps version 1's).
#[no_mangle]
pub extern "C" fn sbx_wsprrx_mc_count() -> c_int {
    st().n_mc as c_int
}

/// MarsChat frame `i` of the last `finish`. 0, or -1 if there is none.
///
/// # Safety
/// `out` is valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_wsprrx_mc_frame(i: c_int, out: *mut RxFrame) -> c_int {
    let s = st();
    let (Some(o), true) = (unsafe { out.as_mut() }, i >= 0 && (i as usize) < s.n_mc) else {
        return -1;
    };
    let Some(r) = s.mc[i as usize] else {
        return -1;
    };
    o.bits = marschat::frame::to_bytes(r.packed.bits());
    o._pad = 0;
    o.freq_dhz = (r.freq_hz * 10.0) as i32;
    o.dt_ds = (r.dt_s * 10.0) as i16;
    o.snr_db = (r.snr_db + if r.snr_db < 0.0 { -0.5 } else { 0.5 }) as i16;
    0
}

/// Spot `i` of the last `finish`. 0, or -1 if there is none.
///
/// # Safety
/// `out` is valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_wsprrx_spot(i: c_int, out: *mut RxSpot) -> c_int {
    let s = st();
    let (Some(o), true) = (unsafe { out.as_mut() }, i >= 0 && (i as usize) < s.n) else {
        return -1;
    };
    let Some(sp) = s.spots[i as usize] else {
        return -1;
    };
    o.call = [0; 7];
    let c = sp.message.call().as_bytes();
    o.call[..c.len().min(6)].copy_from_slice(&c[..c.len().min(6)]);
    o.grid = [0; 5];
    o.grid[..4].copy_from_slice(sp.message.grid().as_bytes());
    o.dbm = sp.message.dbm;
    o._pad = 0;
    o.freq_dhz = (sp.freq_hz * 10.0) as i32;
    o.dt_ds = (sp.dt_s * 10.0) as i16;
    o.snr_db = (sp.snr_db + if sp.snr_db < 0.0 { -0.5 } else { 0.5 }) as i16;
    0
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_slot_of_audio_comes_out_as_integer_spots() {
        // A clean WSPR signal built here from the encoder.
        let sym = wspr::symbols("W1BAW", "FN42", 37).unwrap();
        // And a MarsChat beacon frame, "HI", at 1440 Hz.
        let head = (1u64 << 49) | ((8u64 << 24 | 9 << 18) << 8);
        let mc = head | marschat::frame::crc_of(head) as u64;
        let mc_sym = wspr::encode(wspr::Packed::from_bits(mc));
        let mut audio = vec![0i16; 120 * 12_000];
        for (sym, base) in [(sym, 1500.0), (mc_sym, 1440.0)] {
            let mut phase = 0.0f64;
            for (i, &t) in sym.iter().enumerate() {
                let f = base + t as f64 * 12_000.0 / 8192.0;
                for n in 0..8192 {
                    audio[12_000 + i * 8192 + n] += (3000.0 * phase.sin()) as i16;
                    phase += 2.0 * std::f64::consts::PI * f / 12_000.0;
                }
            }
        }
        let _g = rxmode_if::TEST_LOCK
            .lock()
            .unwrap_or_else(|e| e.into_inner());
        std::thread::Builder::new()
            .stack_size(16 << 20)
            .spawn(move || {
                for m in 1..=3 {
                    rxmode_if::sbx_rxmode_release(m);
                }
                // Without the work area: nothing taken, nothing decoded.
                assert_eq!(sbx_wsprrx_start(), -1);
                unsafe { sbx_wsprrx_push(audio.as_ptr(), audio.len() as u32) };
                assert_eq!(sbx_wsprrx_seconds(), 0);
                assert_eq!(sbx_wsprrx_finish(), -1);

                assert_eq!(rxmode_if::sbx_rxmode_claim(rxmode_if::SBX_RXMODE_WSPR), 0);
                assert_eq!(sbx_wsprrx_start(), 0);
                for c in audio.chunks(777) {
                    unsafe { sbx_wsprrx_push(c.as_ptr(), c.len() as u32) };
                }
                // The last frame completes at 119.98 s; the rest is ignored.
                assert_eq!(sbx_wsprrx_seconds(), 119);
                assert_eq!(sbx_wsprrx_finish(), 1);
                let mut sp = core::mem::MaybeUninit::<RxSpot>::uninit();
                assert_eq!(unsafe { sbx_wsprrx_spot(0, sp.as_mut_ptr()) }, 0);
                let sp = unsafe { sp.assume_init() };
                assert_eq!(&sp.call[..6], b"W1BAW\0");
                assert_eq!(&sp.grid, b"FN42\0");
                assert_eq!(sp.dbm, 37);
                assert!((sp.freq_dhz - 15_000).abs() <= 10, "{}", sp.freq_dhz);
                assert!(sp.dt_ds.abs() <= 3, "{}", sp.dt_ds);
                assert_eq!(unsafe { sbx_wsprrx_spot(1, sp_ptr()) }, -1);
                assert_eq!(unsafe { sbx_wsprrx_spot(-1, sp_ptr()) }, -1);
                // The MarsChat frame apart, as heard, and taken as such.
                assert_eq!(sbx_wsprrx_mc_count(), 1);
                let mut fr = core::mem::MaybeUninit::<RxFrame>::uninit();
                assert_eq!(unsafe { sbx_wsprrx_mc_frame(0, fr.as_mut_ptr()) }, 0);
                let fr = unsafe { fr.assume_init() };
                assert_eq!(fr.bits, marschat::frame::to_bytes(mc));
                assert!((fr.freq_dhz - 14_400).abs() <= 10, "{}", fr.freq_dhz);
                assert_eq!(
                    unsafe { sbx_wsprrx_mc_frame(1, core::ptr::NonNull::dangling().as_ptr()) },
                    -1
                );
                assert_eq!(
                    unsafe { crate::marschat_if::sbx_marschat_classify(fr.bits.as_ptr()) },
                    1
                );
                assert_eq!(rxmode_if::sbx_rxmode_release(rxmode_if::SBX_RXMODE_WSPR), 0);
            })
            .unwrap()
            .join()
            .unwrap();
    }

    fn sp_ptr() -> *mut RxSpot {
        core::ptr::NonNull::dangling().as_ptr()
    }
}
