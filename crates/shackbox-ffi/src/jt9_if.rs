//! C interface for JT9 receive, symbol encoding and transmit samples (see
//! `include/shackbox_jt9.h`).
//!
//! As JT65's (`jt65_if`): 12 kHz audio from the start of each UTC minute,
//! `sbx_jt9_finish()` after about 55 s; the receiver (about 800 kB) is in
//! the receivers' shared work area (`SBX_RXMODE_JT9`); decodes are copied
//! out. Transmit gives samples only; nothing here keys a radio. Integers
//! and pointers only; one task.

use crate::rxmode_if;
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use jt9::modulator::{AudioModulator, Modulator};
use jt9::rx::{Decode, MAX_DECODES};

/// One decoded message (C: `struct sbx_jt9_decode`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Jt9Decode {
    /// Message text, NUL-terminated.
    pub text: [u8; 24],
    /// Audio frequency of the sync tone, tenths of a hertz.
    pub freq_dhz: i32,
    /// Signal to noise in 2500 Hz, dB (estimate).
    pub snr_db: i16,
    /// Start against 1 s into the minute, hundredths of a second.
    pub dt_cs: i16,
}

const EMPTY: Jt9Decode = Jt9Decode {
    text: [0; 24],
    freq_dhz: 0,
    snr_db: 0,
    dt_cs: 0,
};

struct Results {
    d: [Jt9Decode; MAX_DECODES],
    n: usize,
}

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

fn to_c(d: &Decode) -> Jt9Decode {
    let mut o = EMPTY;
    let t = d.text.as_bytes();
    let n = t.len().min(o.text.len() - 1);
    o.text[..n].copy_from_slice(&t[..n]);
    o.freq_dhz = (d.freq_hz * 10.0 + 0.5) as i32;
    let r = |v: f32| if v < 0.0 { v - 0.5 } else { v + 0.5 };
    o.snr_db = r(d.snr_db.clamp(-99.0, 99.0)) as i16;
    o.dt_cs = r(d.dt_s.clamp(-300.0, 300.0) * 100.0) as i16;
    o
}

fn text_of<'a>(text: *const c_char) -> Option<&'a str> {
    if text.is_null() {
        return None;
    }
    // SAFETY: the caller passes a NUL-terminated string.
    unsafe { CStr::from_ptr(text) }.to_str().ok()
}

/// Begin a minute, searching the sync tone from `fmin_hz` to `fmax_hz`
/// (the top is lowered to stay inside the 1778 Hz kept). 0, or -1 if JT9
/// does not hold the work area. Forgets the last minute's decodes.
#[no_mangle]
pub extern "C" fn sbx_jt9_start(fmin_hz: c_int, fmax_hz: c_int) -> c_int {
    res().n = 0;
    match rxmode_if::jt9() {
        Some(rx) => {
            rx.configure(fmin_hz.max(0) as u32, fmax_hz.max(0) as u32);
            rx.start();
            0
        }
        None => -1,
    }
}

/// The sync tone range searched, Hz: 0, or -1 if JT9 does not hold the area.
///
/// # Safety
/// `lo` and `hi` are null or valid for one write each.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt9_range(lo: *mut c_int, hi: *mut c_int) -> c_int {
    let Some(rx) = rxmode_if::jt9() else {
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

/// Fano steps per candidate (default 200000; 1000..5000000): 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_jt9_set_steps(n: c_int) -> c_int {
    match rxmode_if::jt9() {
        Some(rx) => {
            rx.set_steps(n.max(0) as u32);
            0
        }
        None => -1,
    }
}

/// Feed 12 kHz signed 16-bit mono audio. Ignored while JT9 does not hold
/// the area.
///
/// # Safety
/// `samples` points to `n` readable values.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt9_push(samples: *const i16, n: u32) {
    if samples.is_null() {
        return;
    }
    let x = unsafe { core::slice::from_raw_parts(samples, n as usize) };
    if let Some(rx) = rxmode_if::jt9() {
        rx.push(x);
    }
}

/// Whole seconds of audio taken this minute (0 without the area).
#[no_mangle]
pub extern "C" fn sbx_jt9_seconds() -> u32 {
    rxmode_if::jt9().map_or(0, |rx| rx.seconds())
}

/// Decode the minute: the number of messages, or -1 without the area.
#[no_mangle]
pub extern "C" fn sbx_jt9_finish() -> c_int {
    let r = res();
    r.n = 0;
    let Some(rx) = rxmode_if::jt9() else {
        return -1;
    };
    rx.finish();
    for (o, d) in r.d.iter_mut().zip(rx.decodes()) {
        *o = to_c(d);
        r.n += 1;
    }
    r.n as c_int
}

/// Decode `i` of the last `sbx_jt9_finish`: 0, or -1.
///
/// # Safety
/// `out` is null or valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt9_decode(i: c_int, out: *mut Jt9Decode) -> c_int {
    let r = res();
    let (Some(o), true) = (unsafe { out.as_mut() }, i >= 0 && (i as usize) < r.n) else {
        return -1;
    };
    *o = r.d[i as usize];
    0
}

/// The 85 tone numbers of a message: 0 sync, 1..=8 data, 1.736 Hz apart,
/// 0.576 s each. 0, or -1 if the text cannot be sent (see
/// `sbx_jt65_check`: JT9 sends the same messages).
///
/// # Safety
/// `text` is a NUL-terminated string; `out` has room for 85 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt9_encode(text: *const c_char, out: *mut u8) -> c_int {
    if out.is_null() {
        return -1;
    }
    let Some(Ok(t)) = text_of(text).map(jt9::tones_for) else {
        return -1;
    };
    // SAFETY: `out` has room for 85 bytes.
    unsafe { core::ptr::copy_nonoverlapping(t.as_ptr(), out, t.len()) };
    0
}

/// Begin frequency samples (24 kHz, Q15 of 4000 Hz), sync tone
/// `offset_hz` from the dial (+-3000). Samples only; nothing keys. 0, or -1.
///
/// # Safety
/// `text` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt9_tx_start(text: *const c_char, offset_hz: c_int) -> c_int {
    let Some(Ok(t)) = text_of(text).map(jt9::tones_for) else {
        return -1;
    };
    let tx = txs();
    tx.freq.set_offset_hz(offset_hz);
    tx.freq.start(&t);
    0
}

/// Up to `n` next frequency samples: how many were written (0 when over).
///
/// # Safety
/// `out` has room for `n` values.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt9_tx_next(out: *mut i16, n: c_int) -> c_int {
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
pub extern "C" fn sbx_jt9_tx_busy() -> c_int {
    c_int::from(txs().freq.busy())
}

/// Symbols sent (0..=85; 85 once finished or aborted).
#[no_mangle]
pub extern "C" fn sbx_jt9_tx_symbols() -> c_int {
    txs().freq.symbols_sent() as c_int
}

/// End the frequency samples now.
#[no_mangle]
pub extern "C" fn sbx_jt9_tx_abort() {
    txs().freq.abort();
}

/// Begin audio samples at `rate_hz` (12000, 24000, ... 96000), sync tone at
/// `base_dhz` tenths of a hertz, peak `amplitude`. 0, -1 bad text, -2 bad
/// rate.
///
/// # Safety
/// `text` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt9_audio_start(
    text: *const c_char,
    rate_hz: c_int,
    base_dhz: c_int,
    amplitude: c_int,
) -> c_int {
    if rate_hz <= 0 || rate_hz % 12_000 != 0 || rate_hz > 96_000 {
        return -2;
    }
    let Some(Ok(t)) = text_of(text).map(jt9::tones_for) else {
        return -1;
    };
    let amp = amplitude.clamp(0, 32767) as i16;
    txs()
        .audio
        .start(&t, (rate_hz / 12_000) as u32, base_dhz as f32 / 10.0, amp);
    0
}

/// Up to `n` next audio samples: how many were written (0 when over).
///
/// # Safety
/// `out` has room for `n` values.
#[no_mangle]
pub unsafe extern "C" fn sbx_jt9_audio_next(out: *mut i16, n: c_int) -> c_int {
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

    /// Outside the shared work area JT9 keeps only the last minute's
    /// decodes and its transmitters (a program that only sends links the
    /// transmitters alone): under 1 kB, a sliver of the receiver.
    #[test]
    fn only_small_state_outside_the_work_area() {
        let results = core::mem::size_of::<GlobalResults>();
        let tx = core::mem::size_of::<GlobalTx>();
        let rx = core::mem::size_of::<Jt9Rx>();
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
    fn the_jt9_receiver_does_not_grow_the_work_area() {
        assert!(core::mem::size_of::<Jt9Rx>() <= core::mem::size_of::<WsprRx>());
    }

    #[test]
    fn nothing_without_the_work_area() {
        let _g = lock();
        free();
        assert_eq!(sbx_jt9_start(1000, 2500), -1);
        assert_eq!(sbx_jt9_finish(), -1);
        assert_eq!(sbx_jt9_set_steps(5000), -1);
        let mut d = EMPTY;
        assert_eq!(unsafe { sbx_jt9_decode(0, &mut d) }, -1);
        // JT65 holding the area keeps JT9 out.
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_JT65), 0);
        assert_eq!(sbx_jt9_start(1000, 2500), -1);
        free();
    }

    #[test]
    fn audio_from_the_c_modulator_decodes_through_the_c_receiver() {
        let _g = lock();
        free();
        let mut a = vec![0i16; 60 * 12_000];
        let m = c("CQ K1ABC FN20");
        assert_eq!(
            unsafe { sbx_jt9_audio_start(m.as_ptr(), 11_000, 15000, 3000) },
            -2
        );
        assert_eq!(
            unsafe { sbx_jt9_audio_start(m.as_ptr(), 12_000, 15000, 2000) },
            0
        );
        let mut k = 12_000;
        let mut buf = [0i16; 700];
        loop {
            let n = unsafe { sbx_jt9_audio_next(buf.as_mut_ptr(), 700) };
            if n == 0 {
                break;
            }
            a[k..k + n as usize].copy_from_slice(&buf[..n as usize]);
            k += n as usize;
        }
        assert_eq!(k - 12_000, 85 * 6912);
        let mut x = 7u32;
        for v in a.iter_mut() {
            x = x.wrapping_mul(1_103_515_245).wrapping_add(12345);
            *v = v.saturating_add(((x >> 16) % 2000) as i16 - 1000);
        }
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_JT9), 0);
        assert_eq!(sbx_jt9_start(1000, 2500), 0);
        let (mut lo, mut hi) = (0, 0);
        assert_eq!(unsafe { sbx_jt9_range(&mut lo, &mut hi) }, 0);
        assert!(lo <= 1000 && hi >= 2400, "{lo} {hi}");
        for ch in a.chunks(960) {
            unsafe { sbx_jt9_push(ch.as_ptr(), ch.len() as u32) };
        }
        assert_eq!(sbx_jt9_finish(), 1);
        assert_eq!(sbx_rxmode_release(SBX_RXMODE_JT9), 0);
        let mut d = EMPTY;
        assert_eq!(unsafe { sbx_jt9_decode(0, &mut d) }, 0);
        let n = d.text.iter().position(|&b| b == 0).unwrap();
        assert_eq!(&d.text[..n], b"CQ K1ABC FN20");
        assert!((d.freq_dhz - 15000).abs() <= 6, "{}", d.freq_dhz);
        assert!(d.dt_cs.abs() <= 10, "{}", d.dt_cs);
        free();
    }

    #[test]
    fn encode_and_frequency_samples() {
        let mut t = [0u8; 85];
        assert_eq!(
            unsafe { sbx_jt9_encode(c("CQ K1ABC FN42").as_ptr(), t.as_mut_ptr()) },
            0
        );
        assert_eq!(t, jt9::tones_for("CQ K1ABC FN42").unwrap());
        assert_eq!(
            unsafe { sbx_jt9_encode(c("BAD@").as_ptr(), t.as_mut_ptr()) },
            -1
        );
        assert_eq!(
            unsafe { sbx_jt9_tx_start(c("CQ K1ABC FN42").as_ptr(), 1000) },
            0
        );
        let mut buf = vec![0i16; 5000];
        let (mut total, mut first) = (0usize, None);
        loop {
            let n = unsafe { sbx_jt9_tx_next(buf.as_mut_ptr(), 5000) } as usize;
            if n == 0 {
                break;
            }
            first.get_or_insert(buf[0]);
            total += n;
        }
        assert_eq!(total, jt9::modulator::TOTAL_SAMPLES as usize);
        assert_eq!(first, Some(8192)); // symbol 0 is sync: the offset alone
        assert_eq!(sbx_jt9_tx_busy(), 0);
        assert_eq!(sbx_jt9_tx_symbols(), 85);
        assert_eq!(
            unsafe { sbx_jt9_tx_start(c("CQ K1ABC FN42").as_ptr(), 0) },
            0
        );
        sbx_jt9_tx_abort();
        assert_eq!(unsafe { sbx_jt9_tx_next(buf.as_mut_ptr(), 10) }, 0);
    }
}
