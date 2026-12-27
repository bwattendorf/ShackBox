//! C interface for MSK144 receive (see `include/shackbox_msk144.h`).
//!
//! Receive only: there is no transmit half. Receive takes a whole slot of 12 kHz signed 16-bit
//! mono audio (the caller owns it) and returns the messages found. The
//! receiver's working state (about 80 kB) is a single global, built on first
//! use. Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use msk144::rx::{Decode, Decoder, MAX_DECODES};

/// One decoded message (C: `struct sbx_msk144_decode`).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Msk144Decode {
    /// Message text, NUL-terminated.
    pub text: [u8; 32],
    /// First frame start, samples from the slot start.
    pub start_sample: i32,
    /// Audio frequency offset from 1500 Hz, Hz.
    pub freq_off_hz: i16,
    /// Frames coherently averaged.
    pub frames: i16,
    /// Rough signal-to-noise estimate, dB.
    pub snr_db: i16,
}

const EMPTY: Msk144Decode = Msk144Decode {
    text: [0; 32],
    start_sample: 0,
    freq_off_hz: 0,
    frames: 0,
    snr_db: 0,
};

struct GlobalDec(UnsafeCell<Option<Decoder>>);
// One task only; never called from an interrupt.
unsafe impl Sync for GlobalDec {}
static DEC: GlobalDec = GlobalDec(UnsafeCell::new(None));

fn dec() -> &'static mut Decoder {
    // SAFETY: single task, no re-entry.
    let slot = unsafe { &mut *DEC.0.get() };
    slot.get_or_insert_with(Decoder::new)
}

/// Set the frequency-offset search about 1500 Hz, Hz (min <= 0 <= max).
#[no_mangle]
pub extern "C" fn sbx_msk144_set_search(min_hz: c_int, max_hz: c_int, step_hz: c_int) {
    dec().set_search(min_hz as f32, max_hz as f32, step_hz.max(1) as f32);
}

/// Decode a slot of 12 kHz signed 16-bit mono audio. Writes up to `max`
/// (capped at 4) messages into `out` and returns how many.
///
/// # Safety
/// `samples` points to `n` readable values; `out` to `max` writable structs.
#[no_mangle]
pub unsafe extern "C" fn sbx_msk144_decode(
    samples: *const i16,
    n: c_int,
    out: *mut Msk144Decode,
    max: c_int,
) -> c_int {
    if samples.is_null() || out.is_null() || n <= 0 || max <= 0 {
        return 0;
    }
    // SAFETY: the caller promises `n` readable samples.
    let x = unsafe { core::slice::from_raw_parts(samples, n as usize) };
    let mut res = [Decode::default(); MAX_DECODES];
    let found = dec().decode(x, &mut res);
    let want = found.min(max as usize).min(MAX_DECODES);
    // SAFETY: `out` is valid for `max` >= want writes.
    let o = unsafe { core::slice::from_raw_parts_mut(out, max as usize) };
    for (slot, d) in o.iter_mut().zip(res.iter()).take(want) {
        let mut c = EMPTY;
        let t = d.text().as_bytes();
        let k = t.len().min(c.text.len() - 1);
        c.text[..k].copy_from_slice(&t[..k]);
        c.start_sample = d.start_sample as i32;
        c.freq_off_hz = d.freq_off_hz;
        c.frames = d.frames as i16;
        c.snr_db = d.snr_db;
        *slot = c;
    }
    want as c_int
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn bad_arguments_and_silence_give_nothing() {
        let mut out = [EMPTY; MAX_DECODES];
        let x = [0i16; 2000];
        let o = out.as_mut_ptr();
        // SAFETY: the pointers are null (refused) or good for the lengths.
        unsafe {
            assert_eq!(sbx_msk144_decode(core::ptr::null(), 10, o, 4), 0);
            assert_eq!(
                sbx_msk144_decode(x.as_ptr(), 2000, core::ptr::null_mut(), 4),
                0
            );
            assert_eq!(sbx_msk144_decode(x.as_ptr(), -1, o, 4), 0);
            assert_eq!(sbx_msk144_decode(x.as_ptr(), 2000, o, 0), 0);
            assert_eq!(sbx_msk144_decode(x.as_ptr(), 2000, o, 4), 0);
        }
    }
}
