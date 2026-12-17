//! C interface for Olivia MFSK (see `include/shackbox_olivia.h`).
//!
//! Receive: 12 kHz audio from the SSB audio feed is pushed in and decoded
//! text waits in the receiver's ring. Transmit: text is queued and turned
//! into audio samples; this is audio only and keys nothing (the firmware's
//! transmit switch, power cap and watchdog decide that, and the SSB audio
//! transmit path does not exist yet). Integers and pointers only; one task.
//!
//! The receiver (74 kB) is a static that starts all zero, so it sits in
//! .bss and costs no flash.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use olivia::modulator::Modulator;
use olivia::rx::Receiver;
use olivia::Mode;

/// Counts for a quality display (C: `struct sbx_olivia_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxOliviaCounts {
    pub blocks: u32,
    pub chars: u32,
    pub misses: u32,
    pub lost: u32,
}

struct State {
    rx: Receiver,
    tx: Option<Modulator>,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(State { rx: Receiver::new(), tx: None }));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

fn uint(v: c_int) -> Option<u32> {
    u32::try_from(v).ok()
}

/// Start (or restart) the receiver for `tones` (2..64) and
/// `bandwidth_hz` (125..2000) with the band centred on `centre_hz` in
/// 12 kHz audio. 0, or -1 (refused: a bad mode leaves the receiver as
/// it was, a band that does not fit turns it off).
#[no_mangle]
pub extern "C" fn sbx_olivia_rx_init(tones: c_int, bandwidth_hz: c_int, centre_hz: c_int) -> c_int {
    let (Some(m), Some(c)) = (Mode::from_c(tones, bandwidth_hz), uint(centre_hz)) else {
        return -1;
    };
    if st().rx.configure(m, c) {
        0
    } else {
        -1
    }
}

/// Audio in (signed 16-bit mono at 12 kHz).
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_olivia_rx_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    st().rx.push(x);
}

/// Copy up to `cap` decoded characters (printable ASCII and LF) out;
/// returns how many.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_olivia_rx_read(out: *mut c_char, cap: c_int) -> c_int {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    st().rx.read(o) as c_int
}

/// 1 while locked on a signal, else 0.
#[no_mangle]
pub extern "C" fn sbx_olivia_rx_locked() -> c_int {
    st().rx.locked() as c_int
}

/// Score of the last printed block, 0..100 (about 33 is what noise
/// gives, 100 a clean signal).
#[no_mangle]
pub extern "C" fn sbx_olivia_rx_quality() -> c_int {
    (st().rx.quality() * 100.0 + 0.5).clamp(0.0, 100.0) as c_int
}

/// The last printed block's frequency offset from the centre, tenths of
/// a Hz (positive: the signal is above the centre).
#[no_mangle]
pub extern "C" fn sbx_olivia_rx_offset_dhz() -> c_int {
    let v = st().rx.offset_hz() * 10.0;
    (if v < 0.0 { v - 0.5 } else { v + 0.5 }) as c_int
}

/// The counts since `rx_init`.
///
/// # Safety
/// `out` points to a `struct sbx_olivia_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_olivia_rx_counts(out: *mut SbxOliviaCounts) {
    if out.is_null() {
        return;
    }
    let s = st().rx.stats();
    let c = SbxOliviaCounts { blocks: s.blocks, chars: s.chars, misses: s.misses, lost: s.lost };
    unsafe { *out = c };
}

/// Set up the transmitter (forgets any queue): `tones` and
/// `bandwidth_hz` as `rx_init`, output `rate_hz` (the symbol must be a
/// whole number of samples: 8000, 12000, 16000, 24000, 48000 all work),
/// band centre `centre_hz`, peak `level` 0..32767. 0, or -1 (refused).
#[no_mangle]
pub extern "C" fn sbx_olivia_tx_config(
    tones: c_int,
    bandwidth_hz: c_int,
    rate_hz: c_int,
    centre_hz: c_int,
    level: c_int,
) -> c_int {
    let (Some(m), Some(r), Some(c)) = (Mode::from_c(tones, bandwidth_hz), uint(rate_hz), uint(centre_hz)) else {
        return -1;
    };
    match Modulator::new(m, r, c, level.clamp(0, 32767) as i16) {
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
pub unsafe extern "C" fn sbx_olivia_tx_send(text: *const c_char) -> c_int {
    let Some(t) = st().tx.as_mut() else { return -1 };
    if text.is_null() {
        return 0;
    }
    let s = unsafe { core::ffi::CStr::from_ptr(text) };
    t.send(s.to_bytes()) as c_int
}

/// Bytes still to send (CR LF counts two).
#[no_mangle]
pub extern "C" fn sbx_olivia_tx_queued() -> c_int {
    st().tx.as_ref().map_or(0, |t| t.queued() as c_int)
}

/// Begin: blocks of the queue (NUL blocks while it is empty).
#[no_mangle]
pub extern "C" fn sbx_olivia_tx_start() {
    if let Some(t) = st().tx.as_mut() {
        t.start();
    }
}

/// End once the queue is sent: the last block is padded and the last
/// tone fades out.
#[no_mangle]
pub extern "C" fn sbx_olivia_tx_finish() {
    if let Some(t) = st().tx.as_mut() {
        t.finish();
    }
}

/// Stop at once and drop the queue.
#[no_mangle]
pub extern "C" fn sbx_olivia_tx_stop() {
    if let Some(t) = st().tx.as_mut() {
        t.stop();
    }
}

/// 1 from `tx_start` until the last tone has faded, else 0.
#[no_mangle]
pub extern "C" fn sbx_olivia_tx_active() -> c_int {
    st().tx.as_ref().map_or(0, |t| t.active() as c_int)
}

/// Fill `out` with up to `n` audio samples; returns how many (fewer than
/// `n` only at the end, 0 when not active).
///
/// # Safety
/// `out` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_olivia_tx_audio(out: *mut i16, n: c_int) -> c_int {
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
        let mut a = vec![0i16; 12_000];
        let mut b = [0i16; 500];
        loop {
            let n = unsafe { sbx_olivia_tx_audio(b.as_mut_ptr(), 500) };
            a.extend_from_slice(&b[..n as usize]);
            if n < 500 {
                break;
            }
        }
        a.extend(vec![0i16; 12_000 * 5]);
        a
    }

    fn rx_all(a: &[i16]) -> String {
        let mut s = Vec::new();
        for c in a.chunks(300) {
            unsafe { sbx_olivia_rx_push(c.as_ptr(), c.len() as c_int) };
            let mut b = [0 as c_char; 64];
            let n = unsafe { sbx_olivia_rx_read(b.as_mut_ptr(), 64) };
            s.extend(b[..n as usize].iter().map(|&c| c as u8));
        }
        String::from_utf8(s).unwrap()
    }

    #[test]
    fn text_through_the_c_interface() {
        let _g = LOCK.lock().unwrap();
        for (tones, bw) in [(8, 500), (32, 1000), (8, 250)] {
            assert_eq!(sbx_olivia_tx_config(tones, bw, 12_000, 1530, 8000), 0);
            let msg = c"CQ DE W1BAW\nK";
            assert_eq!(unsafe { sbx_olivia_tx_send(msg.as_ptr()) }, 13);
            assert_eq!(sbx_olivia_tx_queued(), 14);
            sbx_olivia_tx_start();
            assert_eq!(sbx_olivia_tx_active(), 1);
            sbx_olivia_tx_finish();
            let a = run_tx();
            assert_eq!(sbx_olivia_tx_active(), 0);
            assert_eq!(sbx_olivia_rx_init(tones, bw, 1500), 0);
            assert_eq!(rx_all(&a), "CQ DE W1BAW\nK", "{tones}/{bw}");
            let quarter = 10 * bw / tones / 4;
            assert!((sbx_olivia_rx_offset_dhz() - 300).abs() <= quarter / 2 + 1, "offset {}", sbx_olivia_rx_offset_dhz());
            assert!(sbx_olivia_rx_quality() > 80);
            let mut c = SbxOliviaCounts::default();
            unsafe { sbx_olivia_rx_counts(&mut c) };
            let bits = (tones as u32).trailing_zeros();
            assert_eq!(c.blocks, 14u32.div_ceil(bits));
            assert_eq!(c.chars, c.blocks * bits);
            assert_eq!(c.lost, 0);
        }
    }

    #[test]
    fn refusals_and_null_pointers() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_olivia_rx_init(3, 500, 1500), -1);
        assert_eq!(sbx_olivia_rx_init(8, 600, 1500), -1);
        assert_eq!(sbx_olivia_rx_init(8, 500, -1500), -1);
        assert_eq!(sbx_olivia_rx_init(8, 500, 5700), -1);
        assert_eq!(sbx_olivia_rx_locked(), 0);
        assert_eq!(sbx_olivia_tx_config(8, 500, 11_025, 1500, 100), -1);
        assert_eq!(sbx_olivia_tx_config(8, 500, 12_000, -5, 100), -1);
        unsafe {
            sbx_olivia_rx_push(core::ptr::null(), 10);
            assert_eq!(sbx_olivia_rx_read(core::ptr::null_mut(), 10), 0);
            sbx_olivia_rx_counts(core::ptr::null_mut());
            assert_eq!(sbx_olivia_tx_audio(core::ptr::null_mut(), 10), 0);
        }
        assert_eq!(sbx_olivia_tx_config(16, 500, 8000, 1500, 100), 0);
        assert_eq!(unsafe { sbx_olivia_tx_send(core::ptr::null()) }, 0);
        let mut b = [0i16; 10];
        assert_eq!(unsafe { sbx_olivia_tx_audio(b.as_mut_ptr(), 10) }, 0, "not started");
        sbx_olivia_tx_start();
        assert_eq!(unsafe { sbx_olivia_tx_audio(b.as_mut_ptr(), 10) }, 10);
        sbx_olivia_tx_stop();
        assert_eq!(sbx_olivia_tx_active(), 0);
    }
}
