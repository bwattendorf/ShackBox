//! C interface for JT65 receive, symbol encoding and transmit samples (see
//! `include/shackbox_jt65.h`).
//!
//! 12 kHz audio is pushed in from the start of every UTC minute; after
//! about 52 s `sbx_jt65_finish()` decodes. The receiver (about 900 kB) is
//! in the receivers' shared work area (`rxmode_if`): claim it for JT65
//! first. The decodes are copied out, so they stay readable after the area
//! is released. Transmit gives samples only (frequency samples for the
//! 24 kHz path, or audio); nothing here keys a radio. Integers and pointers
//! only; one task.

use crate::rxmode_if;
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use jt65::modulator::{AudioModulator, Modulator};
use jt65::rx::{Decode, MAX_DECODES};
use jt65::Submode;

/// One decoded message (C: `struct sbx_jt65_decode`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Jt65Decode {
    /// Message text, NUL-terminated.
    pub text: [u8; 24],
    /// Audio frequency of the sync tone, tenths of a hertz.
    pub freq_dhz: i32,
    /// Signal to noise in 2500 Hz, dB (estimate).
    pub snr_db: i16,
    /// Start against the nominal 1 s into the minute, hundredths of a second.
    pub dt_cs: i16,
    /// Erasures in the decoding that succeeded.
    pub erasures: u8,
    /// Hard decisions the decoder changed.
    pub changed: u8,
    pub reserved: u16,
}

const EMPTY: Jt65Decode = Jt65Decode {
    text: [0; 24],
    freq_dhz: 0,
    snr_db: 0,
    dt_cs: 0,
    erasures: 0,
    changed: 0,
    reserved: 0,
};

struct Results {
    d: [Jt65Decode; MAX_DECODES],
    n: usize,
}

/// Transmit state, apart from the results: the modulators start out
/// "finished" (non-zero), which puts their static in .data.
struct Tx {
    freq: Modulator,
    audio: AudioModulator,
}

struct GlobalResults(UnsafeCell<Results>);
struct GlobalTx(UnsafeCell<Tx>);
// One task only.
unsafe impl Sync for GlobalResults {}
unsafe impl Sync for GlobalTx {}

static RESULTS: GlobalResults = GlobalResults(UnsafeCell::new(Results {
    d: [EMPTY; MAX_DECODES],
    n: 0,
}));
static TX: GlobalTx = GlobalTx(UnsafeCell::new(Tx {
    freq: Modulator::new(),
    audio: AudioModulator::new(),
}));

fn res() -> &'static mut Results {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *RESULTS.0.get() }
}

fn txs() -> &'static mut Tx {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *TX.0.get() }
}

fn to_c(d: &Decode) -> Jt65Decode {
    let mut o = EMPTY;
    let t = d.text.as_bytes();
    let n = t.len().min(o.text.len() - 1);
    o.text[..n].copy_from_slice(&t[..n]);
    o.freq_dhz = (d.freq_hz * 10.0 + 0.5) as i32;
    let r = |v: f32| if v < 0.0 { v - 0.5 } else { v + 0.5 };
    o.snr_db = r(d.snr_db.clamp(-99.0, 99.0)) as i16;
    o.dt_cs = r(d.dt_s.clamp(-300.0, 300.0) * 100.0) as i16;
    o.erasures = d.erasures;
    o.changed = d.hard_errors;
    o
}

/// Begin a minute: sub-mode 0 A, 1 B, 2 C; the sync tone searched from
/// `fmin_hz` to `fmax_hz` (the top is lowered to keep every tone inside
/// the 2412 Hz the receiver keeps). Call at the UTC minute, then push
/// audio. Forgets the last minute's decodes. 0; -1 if JT65 does not hold
/// the work area; -2 not a sub-mode.
#[no_mangle]
pub extern "C" fn sbx_jt65_start(submode: c_int, fmin_hz: c_int, fmax_hz: c_int) -> c_int {
    let r = res();
    r.n = 0;
    let Some(mode) = Submode::from_index(submode) else {
        return -2;
    };
    match rxmode_if::jt65() {
        Some(rx) => {
            rx.configure(mode, fmin_hz.max(0) as u32, fmax_hz.max(0) as u32);
            rx.start();
            0
        }
        None => -1,
    }
}

/// The sync tone range actually searched, Hz (after `sbx_jt65_start`):
/// 0, or -1 if JT65 does not hold the area.
///
/// # Safety
/// `lo` and `hi` are null or valid for one write each.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt65_range(lo: *mut c_int, hi: *mut c_int) -> c_int {
    let Some(rx) = rxmode_if::jt65() else {
        return -1;
    };
    let (a, b) = rx.search_range_hz();
    if let Some(p) = unsafe { lo.as_mut() } {
        *p = a as c_int;
    }
    if let Some(p) = unsafe { hi.as_mut() } {
        *p = b as c_int;
    }
    0
}

/// Random erasure patterns tried per candidate (default 3000; 0..=100000).
/// Fewer is faster and finds fewer weak signals. -1 if JT65 does not hold
/// the area, else 0.
#[no_mangle]
pub extern "C" fn sbx_jt65_set_trials(n: c_int) -> c_int {
    match rxmode_if::jt65() {
        Some(rx) => {
            rx.set_trials(n.max(0) as u32);
            0
        }
        None => -1,
    }
}

/// Feed 12 kHz signed 16-bit mono audio (any chunk size). Ignored while
/// JT65 does not hold the area, and after 51.9 s of the minute.
///
/// # Safety
/// `samples` points to `n` readable values.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt65_push(samples: *const i16, n: u32) {
    if samples.is_null() {
        return;
    }
    let x = unsafe { core::slice::from_raw_parts(samples, n as usize) };
    if let Some(rx) = rxmode_if::jt65() {
        rx.push(x);
    }
}

/// Whole seconds of audio taken since `sbx_jt65_start` (0 while JT65 does
/// not hold the area).
#[no_mangle]
pub extern "C" fn sbx_jt65_seconds() -> u32 {
    rxmode_if::jt65().map_or(0, |rx| rx.seconds())
}

/// Decode the minute: the number of messages (0 before a whole
/// transmission's worth of audio), or -1 if JT65 does not hold the area.
/// Heavy: call from a low-priority task.
#[no_mangle]
pub extern "C" fn sbx_jt65_finish() -> c_int {
    let r = res();
    r.n = 0;
    let Some(rx) = rxmode_if::jt65() else {
        return -1;
    };
    rx.finish();
    for (o, d) in r.d.iter_mut().zip(rx.decodes()) {
        *o = to_c(d);
        r.n += 1;
    }
    r.n as c_int
}

/// Decode `i` of the last `sbx_jt65_finish`: 0, or -1 if there is none.
///
/// # Safety
/// `out` is null or valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt65_decode(i: c_int, out: *mut Jt65Decode) -> c_int {
    let r = res();
    let (Some(o), true) = (unsafe { out.as_mut() }, i >= 0 && (i as usize) < r.n) else {
        return -1;
    };
    *o = r.d[i as usize];
    0
}

fn text_of<'a>(text: *const c_char) -> Option<&'a str> {
    if text.is_null() {
        return None;
    }
    // SAFETY: the caller passes a NUL-terminated string.
    unsafe { CStr::from_ptr(text) }.to_str().ok()
}

/// How `text` will be sent: written NUL-terminated to `out` (at most
/// `cap - 1` characters) as the receiver will read it. 1 a standard message
/// (calls and a grid or report), 0 free text (13 characters of
/// "0-9A-Z +-./?"), -1 it cannot be sent (nothing written).
///
/// # Safety
/// `text` is a NUL-terminated string; `out` is null or has room for `cap`
/// bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt65_check(text: *const c_char, out: *mut u8, cap: c_int) -> c_int {
    let Some(t) = text_of(text) else {
        return -1;
    };
    let Ok(p) = jt65::message::pack(t) else {
        return -1;
    };
    let Ok(back) = jt65::message::unpack(p) else {
        return -1;
    };
    if !out.is_null() && cap > 0 {
        let b = back.as_bytes();
        let n = b.len().min(cap as usize - 1);
        // SAFETY: `out` has room for `cap` bytes.
        unsafe {
            core::ptr::copy_nonoverlapping(b.as_ptr(), out, n);
            *out.add(n) = 0;
        }
    }
    if p.is_text() {
        0
    } else {
        1
    }
}

/// The 126 tone numbers of a message: 0 the sync tone, 2..=65 data. Tone
/// `t` is `t` steps (2.6917 Hz for A, x2 for B, x4 for C) above the sync
/// tone, 4096/11025 s each. 0, or -1 if the text cannot be sent.
///
/// # Safety
/// `text` is a NUL-terminated string; `out` has room for 126 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt65_encode(text: *const c_char, out: *mut u8) -> c_int {
    if out.is_null() {
        return -1;
    }
    let Some(Ok(t)) = text_of(text).map(jt65::tones_for) else {
        return -1;
    };
    // SAFETY: `out` has room for 126 bytes.
    unsafe { core::ptr::copy_nonoverlapping(t.as_ptr(), out, t.len()) };
    0
}

/// Begin the frequency samples of a transmission (24 kHz, Q15 of 4000 Hz,
/// for Open705's transmit path): sub-mode 0..2, sync tone `offset_hz` from
/// the dial (+-3000). Produces samples only; it keys nothing. 0, -1 bad
/// text, -2 bad sub-mode.
///
/// # Safety
/// `text` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt65_tx_start(
    text: *const c_char,
    submode: c_int,
    offset_hz: c_int,
) -> c_int {
    let Some(mode) = Submode::from_index(submode) else {
        return -2;
    };
    let Some(Ok(t)) = text_of(text).map(jt65::tones_for) else {
        return -1;
    };
    let tx = txs();
    tx.freq.set_offset_hz(offset_hz);
    tx.freq.start(&t, mode);
    0
}

/// Up to `n` next frequency samples into `out`: how many were written (0
/// when the transmission is over).
///
/// # Safety
/// `out` has room for `n` values.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt65_tx_next(out: *mut i16, n: c_int) -> c_int {
    if out.is_null() || n <= 0 {
        return 0;
    }
    // SAFETY: `out` has room for `n` values.
    let o = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    let tx = txs();
    let mut k = 0;
    for v in o.iter_mut() {
        match tx.freq.next_sample() {
            Some(s) => {
                *v = s;
                k += 1;
            }
            None => break,
        }
    }
    k
}

/// 1 while frequency samples remain.
#[no_mangle]
pub extern "C" fn sbx_jt65_tx_busy() -> c_int {
    c_int::from(txs().freq.busy())
}

/// Symbols sent so far (0..=126; 126 once finished or aborted).
#[no_mangle]
pub extern "C" fn sbx_jt65_tx_symbols() -> c_int {
    txs().freq.symbols_sent() as c_int
}

/// End the frequency samples now.
#[no_mangle]
pub extern "C" fn sbx_jt65_tx_abort() {
    txs().freq.abort();
}

/// Begin audio samples of a transmission (for a sound card or a test):
/// sub-mode 0..2, `rate_hz` 8000..96000, sync tone at `base_dhz` tenths of
/// a hertz, peak `amplitude` 0..32767. 0, -1 bad text, -2 bad sub-mode.
///
/// # Safety
/// `text` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt65_audio_start(
    text: *const c_char,
    submode: c_int,
    rate_hz: c_int,
    base_dhz: c_int,
    amplitude: c_int,
) -> c_int {
    let Some(mode) = Submode::from_index(submode) else {
        return -2;
    };
    let Some(Ok(t)) = text_of(text).map(jt65::tones_for) else {
        return -1;
    };
    let amp = amplitude.clamp(0, 32767) as i16;
    txs()
        .audio
        .start(&t, mode, rate_hz.max(0) as u32, base_dhz as f32 / 10.0, amp);
    0
}

/// Up to `n` next audio samples into `out`: how many were written (0 when
/// over).
///
/// # Safety
/// `out` has room for `n` values.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt65_audio_next(out: *mut i16, n: c_int) -> c_int {
    if out.is_null() || n <= 0 {
        return 0;
    }
    // SAFETY: `out` has room for `n` values.
    let o = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    let a = &mut txs().audio;
    let mut k = 0;
    for v in o.iter_mut() {
        match a.next_sample() {
            Some(s) => {
                *v = s;
                k += 1;
            }
            None => break,
        }
    }
    k
}

/// Seconds from `unix_seconds` to the next JT65 start (1 s into a minute).
#[no_mangle]
pub extern "C" fn sbx_jt65_seconds_to_start(unix_seconds: u32) -> u32 {
    jt65::modulator::seconds_to_start(unix_seconds)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::rxmode_if::*;

    fn lock() -> std::sync::MutexGuard<'static, ()> {
        TEST_LOCK.lock().unwrap_or_else(|e| e.into_inner())
    }

    fn free() {
        for m in SBX_RXMODE_FT8..=SBX_RXMODE_OLIVIA {
            sbx_rxmode_release(m);
        }
    }

    fn c(s: &str) -> std::ffi::CString {
        std::ffi::CString::new(s).unwrap()
    }

    /// Outside the shared work area JT65 keeps only the last minute's
    /// decodes and its transmitters (a program that only sends links the
    /// transmitters alone): under 1 kB, a sliver of the receiver.
    #[test]
    fn only_small_state_outside_the_work_area() {
        let results = core::mem::size_of::<GlobalResults>();
        let tx = core::mem::size_of::<GlobalTx>();
        let rx = core::mem::size_of::<Jt65Rx>();
        assert!(
            results + tx <= 1024,
            "results {results} B, transmitters {tx} B"
        );
        assert!(
            (results + tx) * 512 < rx,
            "{results} + {tx} B against the receiver's {rx} B"
        );
    }

    #[test]
    fn the_jt65_receiver_does_not_grow_the_work_area() {
        assert!(core::mem::size_of::<Jt65Rx>() <= core::mem::size_of::<WsprRx>());
    }

    #[test]
    fn nothing_without_the_work_area() {
        let _g = lock();
        free();
        assert_eq!(sbx_jt65_start(0, 300, 2400), -1);
        assert_eq!(sbx_jt65_finish(), -1);
        assert_eq!(sbx_jt65_set_trials(10), -1);
        assert_eq!(sbx_jt65_seconds(), 0);
        let mut d = EMPTY;
        assert_eq!(unsafe { sbx_jt65_decode(0, &mut d) }, -1);
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_JT65), 0);
        assert_eq!(sbx_jt65_start(3, 300, 2400), -2);
        free();
    }

    #[test]
    fn audio_from_the_c_modulator_decodes_through_the_c_receiver() {
        let _g = lock();
        free();
        // Audio: start 1 s into the minute, sync tone 1234.5 Hz, plus noise.
        let mut a = vec![0i16; 60 * 12_000];
        let m = c("W9XYZ K1ABC R-12");
        assert_eq!(
            unsafe { sbx_jt65_audio_start(m.as_ptr(), 0, 12_000, 12345, 3000) },
            0
        );
        let mut k = 12_000;
        let mut buf = [0i16; 500];
        loop {
            let n = unsafe { sbx_jt65_audio_next(buf.as_mut_ptr(), 500) };
            if n == 0 {
                break;
            }
            a[k..k + n as usize].copy_from_slice(&buf[..n as usize]);
            k += n as usize;
        }
        assert_eq!(k - 12_000, jt65::modulator::samples_at(12_000) as usize);
        let mut x = 99u32;
        for v in a.iter_mut() {
            x = x.wrapping_mul(1_103_515_245).wrapping_add(12345);
            *v = v.saturating_add(((x >> 16) % 2000) as i16 - 1000);
        }
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_JT65), 0);
        assert_eq!(sbx_jt65_start(0, 300, 2400), 0);
        let (mut lo, mut hi) = (0, 0);
        assert_eq!(unsafe { sbx_jt65_range(&mut lo, &mut hi) }, 0);
        assert!(lo <= 300 && hi >= 2300, "{lo} {hi}");
        for ch in a.chunks(960) {
            unsafe { sbx_jt65_push(ch.as_ptr(), ch.len() as u32) };
        }
        assert!(sbx_jt65_seconds() >= 51);
        assert_eq!(sbx_jt65_finish(), 1);
        // Released: the decode is still there.
        assert_eq!(sbx_rxmode_release(SBX_RXMODE_JT65), 0);
        let mut d = EMPTY;
        assert_eq!(unsafe { sbx_jt65_decode(0, &mut d) }, 0);
        let n = d.text.iter().position(|&b| b == 0).unwrap();
        assert_eq!(&d.text[..n], b"W9XYZ K1ABC R-12");
        assert!((d.freq_dhz - 12345).abs() <= 10, "{}", d.freq_dhz);
        assert!(d.dt_cs.abs() <= 7, "{}", d.dt_cs);
        assert_eq!(unsafe { sbx_jt65_decode(1, &mut d) }, -1);
        free();
    }

    #[test]
    fn encode_check_and_frequency_samples() {
        let mut t = [0u8; 126];
        assert_eq!(
            unsafe { sbx_jt65_encode(c("CQ K1ABC FN42").as_ptr(), t.as_mut_ptr()) },
            0
        );
        assert_eq!(t, jt65::tones_for("CQ K1ABC FN42").unwrap());
        assert_eq!(
            unsafe { sbx_jt65_encode(c("HELLO@").as_ptr(), t.as_mut_ptr()) },
            -1
        );
        assert_eq!(
            unsafe { sbx_jt65_encode(core::ptr::null(), t.as_mut_ptr()) },
            -1
        );

        let mut out = [0u8; 32];
        assert_eq!(
            unsafe { sbx_jt65_check(c("cq k1abc fn42").as_ptr(), out.as_mut_ptr(), 32) },
            1
        );
        assert_eq!(&out[..14], b"CQ K1ABC FN42\0");
        assert_eq!(
            unsafe { sbx_jt65_check(c("tnx 73").as_ptr(), out.as_mut_ptr(), 32) },
            0
        );
        assert_eq!(&out[..7], b"TNX 73\0");
        assert_eq!(
            unsafe { sbx_jt65_check(c("TOO LONG FOR TEXT").as_ptr(), out.as_mut_ptr(), 32) },
            -1
        );
        assert_eq!(
            unsafe { sbx_jt65_check(c("CQ K1ABC FN42").as_ptr(), out.as_mut_ptr(), 4) },
            1
        );
        assert_eq!(&out[..4], b"CQ \0");

        assert_eq!(
            unsafe { sbx_jt65_tx_start(c("CQ K1ABC FN42").as_ptr(), 5, 0) },
            -2
        );
        assert_eq!(
            unsafe { sbx_jt65_tx_start(c("CQ K1ABC FN42").as_ptr(), 1, 1000) },
            0
        );
        assert_eq!(sbx_jt65_tx_busy(), 1);
        let mut buf = vec![0i16; 3000];
        let mut total = 0usize;
        let mut first = None;
        loop {
            let n = unsafe { sbx_jt65_tx_next(buf.as_mut_ptr(), 3000) } as usize;
            if n == 0 {
                break;
            }
            first.get_or_insert(buf[0]);
            total += n;
        }
        assert_eq!(total, jt65::modulator::TOTAL_SAMPLES as usize);
        // The first symbol is sync: the offset alone (1000 Hz = 8192 units).
        assert_eq!(first, Some(8192));
        assert_eq!(sbx_jt65_tx_busy(), 0);
        assert_eq!(sbx_jt65_tx_symbols(), 126);
        assert_eq!(
            unsafe { sbx_jt65_tx_start(c("CQ K1ABC FN42").as_ptr(), 0, 0) },
            0
        );
        sbx_jt65_tx_abort();
        assert_eq!(unsafe { sbx_jt65_tx_next(buf.as_mut_ptr(), 10) }, 0);
        assert_eq!(sbx_jt65_seconds_to_start(120), 1);
    }
}
