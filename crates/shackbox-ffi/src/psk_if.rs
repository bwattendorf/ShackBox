//! C interface for PSK31/63/125 (see `include/shackbox_psk.h`).
//!
//! Receive: audio from the SSB audio feed is pushed in and decoded text
//! waits in the receiver's ring. Transmit: text is queued and turned into
//! audio samples; this is audio only and keys nothing (the firmware's
//! transmit switch, power cap and watchdog decide that, and the SSB audio
//! transmit path does not exist yet). Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use psk::modulator::Modulator;
use psk::rx::Receiver;
use psk::Mode;

/// Counts for a quality display (C: `struct sbx_psk_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxPskCounts {
    pub symbols: u32,
    pub chars: u32,
    pub bad_codes: u32,
    pub slips: u32,
    pub lost: u32,
}

struct State {
    rx: Option<Receiver>,
    tx: Option<Modulator>,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(State { rx: None, tx: None }));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

fn uint(v: c_int) -> Option<u32> {
    u32::try_from(v).ok()
}

/// Start (or restart) the receiver: `mode` 0 PSK31, 1 PSK63, 2 PSK125;
/// `rate_hz` 8000, 12000, 16000, 24000 or 48000; `centre_hz` the audio
/// frequency of the signal (100 .. rate/2 - 200). 0, or -1 (refused).
#[no_mangle]
pub extern "C" fn sbx_psk_rx_init(mode: c_int, rate_hz: c_int, centre_hz: c_int) -> c_int {
    let (Some(m), Some(r), Some(c)) = (Mode::from_code(mode), uint(rate_hz), uint(centre_hz))
    else {
        return -1;
    };
    match Receiver::new(m, r, c) {
        Some(rx) => {
            st().rx = Some(rx);
            0
        }
        None => -1,
    }
}

/// Listen at a new audio frequency (the AFC starts again). 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_psk_rx_retune(centre_hz: c_int) -> c_int {
    let Some(r) = st().rx.as_mut() else { return -1 };
    match uint(centre_hz) {
        Some(c) if r.retune(c) => 0,
        _ => -1,
    }
}

/// Squelch level in percent of the quality scale (0..100; default 45).
#[no_mangle]
pub extern "C" fn sbx_psk_rx_set_squelch(percent: c_int) {
    if let Some(r) = st().rx.as_mut() {
        r.set_squelch(percent.clamp(0, 100) as f32 / 100.0);
    }
}

/// Audio in (signed 16-bit mono at the rate given to `rx_init`).
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rx_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let Some(r) = st().rx.as_mut() else { return };
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    r.push(x);
}

/// Copy up to `cap` decoded characters (printable ASCII and LF) out;
/// returns how many.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rx_read(out: *mut c_char, cap: c_int) -> c_int {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    let Some(r) = st().rx.as_mut() else { return 0 };
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    r.read(o) as c_int
}

/// 1 while the squelch is open (a clean signal), else 0.
#[no_mangle]
pub extern "C" fn sbx_psk_rx_open() -> c_int {
    st().rx.as_ref().map_or(0, |r| r.open() as c_int)
}

/// Signal quality 0 (noise) .. 100 (clean).
#[no_mangle]
pub extern "C" fn sbx_psk_rx_quality() -> c_int {
    st().rx.as_ref().map_or(0, |r| {
        (r.quality() * 100.0 + 0.5).clamp(0.0, 100.0) as c_int
    })
}

/// The AFC's correction in tenths of a Hz (positive: the signal is above
/// the centre); the signal is at `centre + afc / 10` Hz.
#[no_mangle]
pub extern "C" fn sbx_psk_rx_afc_dhz() -> c_int {
    st().rx.as_ref().map_or(0, |r| {
        let v = r.afc_hz() * 10.0;
        (if v < 0.0 { v - 0.5 } else { v + 0.5 }) as c_int
    })
}

/// The counts since `rx_init`.
///
/// # Safety
/// `out` points to a `struct sbx_psk_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_rx_counts(out: *mut SbxPskCounts) {
    if out.is_null() {
        return;
    }
    let c = st().rx.as_ref().map_or_else(SbxPskCounts::default, |r| {
        let s = r.stats();
        SbxPskCounts {
            symbols: s.symbols,
            chars: s.chars,
            bad_codes: s.bad_codes,
            slips: s.slips,
            lost: s.lost,
        }
    });
    unsafe { *out = c };
}

/// Set up the transmitter (forgets any queue): `mode` as `rx_init`,
/// output `rate_hz`, carrier at `freq_hz` in the audio, peak `level`
/// 0..32767. 0, or -1 (refused).
#[no_mangle]
pub extern "C" fn sbx_psk_tx_config(
    mode: c_int,
    rate_hz: c_int,
    freq_hz: c_int,
    level: c_int,
) -> c_int {
    let (Some(m), Some(r), Some(f)) = (Mode::from_code(mode), uint(rate_hz), uint(freq_hz)) else {
        return -1;
    };
    match Modulator::new(m, r, f, level.clamp(0, 32767) as i16) {
        Some(t) => {
            st().tx = Some(t);
            0
        }
        None => -1,
    }
}

/// Queue NUL-terminated text (LF goes out as CR LF; bytes above 127 as
/// '?'); returns the bytes taken (fewer when the 256-byte queue is full),
/// -1 before `tx_config`.
///
/// # Safety
/// `text` is NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_tx_send(text: *const c_char) -> c_int {
    let Some(t) = st().tx.as_mut() else { return -1 };
    if text.is_null() {
        return 0;
    }
    let s = unsafe { core::ffi::CStr::from_ptr(text) };
    t.send(s.to_bytes()) as c_int
}

/// Bytes still to send.
#[no_mangle]
pub extern "C" fn sbx_psk_tx_queued() -> c_int {
    st().tx.as_ref().map_or(0, |t| t.queued() as c_int)
}

/// Begin: fade in, about 1.5 s of reversals, then the queue (idle
/// reversals while it is empty).
#[no_mangle]
pub extern "C" fn sbx_psk_tx_start() {
    if let Some(t) = st().tx.as_mut() {
        t.start();
    }
}

/// End once the queue is sent: carrier tail and fade out.
#[no_mangle]
pub extern "C" fn sbx_psk_tx_finish() {
    if let Some(t) = st().tx.as_mut() {
        t.finish();
    }
}

/// Stop at once and drop the queue.
#[no_mangle]
pub extern "C" fn sbx_psk_tx_stop() {
    if let Some(t) = st().tx.as_mut() {
        t.stop();
    }
}

/// 1 from `tx_start` until the fade out is done.
#[no_mangle]
pub extern "C" fn sbx_psk_tx_active() -> c_int {
    st().tx.as_ref().map_or(0, |t| t.active() as c_int)
}

/// Fill `out` with up to `n` audio samples; returns how many (fewer than
/// `n` only at the end, 0 when not active).
///
/// # Safety
/// `out` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_psk_tx_audio(out: *mut i16, n: c_int) -> c_int {
    if out.is_null() || n <= 0 {
        return 0;
    }
    let Some(t) = st().tx.as_mut() else { return 0 };
    let o = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    t.fill(o) as c_int
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    fn run_tx() -> Vec<i16> {
        let mut a = vec![0i16; 6000];
        let mut b = [0i16; 500];
        loop {
            let n = unsafe { sbx_psk_tx_audio(b.as_mut_ptr(), 500) };
            a.extend_from_slice(&b[..n as usize]);
            if n < 500 {
                break;
            }
        }
        a.extend(vec![0i16; 6000]);
        a
    }

    fn rx_all(a: &[i16]) -> String {
        let mut s = Vec::new();
        for c in a.chunks(300) {
            unsafe { sbx_psk_rx_push(c.as_ptr(), c.len() as c_int) };
            let mut b = [0 as c_char; 64];
            let n = unsafe { sbx_psk_rx_read(b.as_mut_ptr(), 64) };
            s.extend(b[..n as usize].iter().map(|&c| c as u8));
        }
        String::from_utf8(s).unwrap()
    }

    #[test]
    fn text_through_the_c_interface_each_mode() {
        let _g = LOCK.lock().unwrap();
        for mode in 0..3 {
            assert_eq!(sbx_psk_tx_config(mode, 12_000, 1030, 8000), 0);
            let msg = c"CQ DE W1BAW\nK";
            assert_eq!(unsafe { sbx_psk_tx_send(msg.as_ptr()) }, 13);
            assert!(sbx_psk_tx_queued() > 0);
            sbx_psk_tx_start();
            assert_eq!(sbx_psk_tx_active(), 1);
            sbx_psk_tx_finish();
            let a = run_tx();
            assert_eq!(sbx_psk_tx_active(), 0);
            assert_eq!(sbx_psk_rx_init(mode, 12_000, 1000), 0);
            assert_eq!(rx_all(&a), "CQ DE W1BAW\nK", "mode {mode}");
            assert!(
                (sbx_psk_rx_afc_dhz() - 300).abs() < 20,
                "afc {}",
                sbx_psk_rx_afc_dhz()
            );
            let mut c = SbxPskCounts::default();
            unsafe { sbx_psk_rx_counts(&mut c) };
            assert_eq!((c.chars, c.bad_codes, c.lost), (14, 0, 0)); // CR counted, not printed
            assert!(c.symbols > 50);
        }
    }

    #[test]
    fn refusals_and_null_pointers() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_psk_rx_init(3, 12_000, 1000), -1);
        assert_eq!(sbx_psk_rx_init(0, 11_025, 1000), -1);
        assert_eq!(sbx_psk_rx_init(0, -12_000, 1000), -1);
        assert_eq!(sbx_psk_rx_init(0, 12_000, 20), -1);
        assert_eq!(sbx_psk_tx_config(0, 12_000, -5, 100), -1);
        assert_eq!(sbx_psk_rx_init(0, 8000, 1000), 0);
        assert_eq!(sbx_psk_rx_retune(5000), -1);
        assert_eq!(sbx_psk_rx_retune(1200), 0);
        sbx_psk_rx_set_squelch(500);
        assert_eq!(sbx_psk_rx_open(), 0);
        assert_eq!(sbx_psk_rx_quality(), 0);
        unsafe {
            sbx_psk_rx_push(core::ptr::null(), 10);
            assert_eq!(sbx_psk_rx_read(core::ptr::null_mut(), 10), 0);
            sbx_psk_rx_counts(core::ptr::null_mut());
            assert_eq!(sbx_psk_tx_audio(core::ptr::null_mut(), 10), 0);
        }
        assert_eq!(sbx_psk_tx_config(1, 8000, 1000, 100), 0);
        assert_eq!(unsafe { sbx_psk_tx_send(core::ptr::null()) }, 0);
        let mut b = [0i16; 10];
        assert_eq!(
            unsafe { sbx_psk_tx_audio(b.as_mut_ptr(), 10) },
            0,
            "not started"
        );
        sbx_psk_tx_start();
        sbx_psk_tx_stop();
        assert_eq!(sbx_psk_tx_active(), 0);
    }
}
