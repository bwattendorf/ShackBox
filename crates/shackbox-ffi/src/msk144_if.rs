//! C interface for MSK144 transmit samples and receive (see
//! `include/shackbox_msk144.h`).
//!
//! Transmit builds a burst of identical frames into a caller buffer; nothing
//! here keys a radio. Receive takes a whole slot of 12 kHz signed 16-bit
//! mono audio (the caller owns it) and returns the messages found. The
//! receiver's working state (about 70 kB) is a single global, built on first
//! use. Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use msk144::modulator;
use msk144::rx::{Decode, Decoder, MAX_DECODES};
use msk144::{encode, SPB};

/// One decoded message (C: `struct sbx_msk144_decode`).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct Msk144Decode {
    /// Message text, NUL-terminated.
    pub text: [u8; 24],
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
    text: [0; 24],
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

fn text_of<'a>(text: *const c_char) -> Option<&'a str> {
    if text.is_null() {
        return None;
    }
    // SAFETY: the caller passes a NUL-terminated string.
    unsafe { CStr::from_ptr(text) }.to_str().ok()
}

/// Samples needed for `n_frames` frames (for sizing the transmit buffer).
#[no_mangle]
pub extern "C" fn sbx_msk144_tx_len(n_frames: c_int) -> c_int {
    if n_frames <= 0 {
        return 0;
    }
    modulator::sample_len(n_frames as usize, SPB) as c_int
}

/// Build `n_frames` identical frames of `text` into `out` (room for `cap`
/// samples), 12 kHz signed 16-bit, peak amplitude `amp` (clamped 0..32767).
/// Returns the samples written, -1 on bad text, -2 if `out` is too small.
///
/// # Safety
/// `text` is a NUL-terminated string; `out` is valid for `cap` writes.
#[no_mangle]
pub unsafe extern "C" fn sbx_msk144_tx(
    text: *const c_char,
    n_frames: c_int,
    amp: c_int,
    out: *mut i16,
    cap: c_int,
) -> c_int {
    if out.is_null() || n_frames <= 0 || cap <= 0 {
        return -2;
    }
    let Some(Some(code)) = text_of(text).map(encode) else {
        return -1;
    };
    let need = modulator::sample_len(n_frames as usize, SPB);
    if need > cap as usize {
        return -2;
    }
    // SAFETY: `out` is valid for `cap` >= need writes.
    let o = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    let a = amp.clamp(0, 32767) as f32;
    modulator::modulate(&code, n_frames as usize, SPB, a, o) as c_int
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

    fn c(s: &str) -> std::ffi::CString {
        std::ffi::CString::new(s).unwrap()
    }

    #[test]
    fn tx_then_decode_round_trips_through_c() {
        let msg = c("CQ K1ABC FN42");
        let cap = sbx_msk144_tx_len(3);
        assert!(cap > 0);
        let mut sig = vec![0i16; cap as usize];
        let n = unsafe { sbx_msk144_tx(msg.as_ptr(), 3, 10000, sig.as_mut_ptr(), cap) };
        assert_eq!(n, cap);
        // place in a slot
        let mut slot = vec![0i16; 36_000];
        slot[4000..4000 + n as usize].copy_from_slice(&sig[..n as usize]);
        let mut out = [EMPTY; MAX_DECODES];
        let found = unsafe {
            sbx_msk144_decode(
                slot.as_ptr(),
                slot.len() as c_int,
                out.as_mut_ptr(),
                MAX_DECODES as c_int,
            )
        };
        assert_eq!(found, 1);
        let end = out[0].text.iter().position(|&b| b == 0).unwrap_or(24);
        assert_eq!(&out[0].text[..end], b"CQ K1ABC FN42");
        assert!(
            out[0].start_sample >= 3000 && out[0].start_sample <= 5000,
            "start {}",
            out[0].start_sample
        );
    }

    #[test]
    fn bad_text_and_small_buffer() {
        let bad = c("no@good");
        let mut buf = [0i16; 10];
        assert_eq!(
            unsafe { sbx_msk144_tx(bad.as_ptr(), 1, 10000, buf.as_mut_ptr(), 10) },
            -1
        );
        let ok = c("CQ K1ABC FN42");
        assert_eq!(
            unsafe { sbx_msk144_tx(ok.as_ptr(), 1, 10000, buf.as_mut_ptr(), 10) },
            -2
        );
    }
}
