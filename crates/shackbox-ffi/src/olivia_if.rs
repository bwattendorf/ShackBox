//! C interface for Olivia MFSK (see `include/shackbox_olivia.h`).
//!
//! Receive: 12 kHz audio from the SSB audio feed is pushed in and decoded
//! text waits in the receiver's ring. Transmit: text is queued and turned
//! into audio samples (for an SSB audio transmit path) or the transmitter's
//! frequency samples (Open705's digital path); it keys nothing (the
//! firmware's transmit switch, power cap and watchdog decide that).
//! Integers and pointers only; one task.
//!
//! The receiver (74 kB) lives in the receivers' shared work area
//! (`rxmode_if`): claim it with `sbx_rxmode_claim(SBX_RXMODE_OLIVIA)`
//! first; the `sbx_olivia_rx_*` calls do nothing (and `rx_init` returns
//! -1) unless Olivia holds it. The transmitter is its own small static
//! (under 1 kB), apart from the receiver, so a firmware that only sends
//! links none of the receiver.

use crate::rxmode_if;
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use olivia::modulator::Modulator;
use olivia::rx::{thresholds_ok, DEFAULT_SQUELCH_TENTHS, DEFAULT_SYNC_TENTHS};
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

struct GlobalTx(UnsafeCell<Option<Modulator>>);
// One task only.
unsafe impl Sync for GlobalTx {}

/// The transmitter: all the transmit calls touch, so they link without the
/// receiver.
static TX: GlobalTx = GlobalTx(UnsafeCell::new(None));

fn tx() -> &'static mut Option<Modulator> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *TX.0.get() }
}

/// The sync threshold and squelch (tenths of a standard deviation), kept
/// here because each claim of the work area makes a new receiver: applied
/// at every `sbx_olivia_rx_init`.
struct GlobalThr(UnsafeCell<(u16, u16)>);
// One task only.
unsafe impl Sync for GlobalThr {}

static THR: GlobalThr = GlobalThr(UnsafeCell::new((
    DEFAULT_SYNC_TENTHS,
    DEFAULT_SQUELCH_TENTHS,
)));

fn thr() -> &'static mut (u16, u16) {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *THR.0.get() }
}

fn uint(v: c_int) -> Option<u32> {
    u32::try_from(v).ok()
}

/// Start (or restart) the receiver for `tones` (2..64) and
/// `bandwidth_hz` (125..2000) with the band centred on `centre_hz` in
/// 12 kHz audio. 0, or -1 (refused: a bad mode leaves the receiver as
/// it was, a band that does not fit turns it off; also -1 while Olivia
/// does not hold the receivers' work area).
#[no_mangle]
pub extern "C" fn sbx_olivia_rx_init(tones: c_int, bandwidth_hz: c_int, centre_hz: c_int) -> c_int {
    let (Some(m), Some(c), Some(rx)) = (
        Mode::from_c(tones, bandwidth_hz),
        uint(centre_hz),
        rxmode_if::olivia(),
    ) else {
        return -1;
    };
    let (sync, squelch) = *thr();
    if rx.set_thresholds(sync, squelch) && rx.configure(m, c) {
        0
    } else {
        -1
    }
}

/// Sync threshold (the block score that starts a lock, 50..150, default 90)
/// and squelch (the score that keeps printing once locked, 30 up to the
/// sync threshold, default 54), both in tenths of a standard deviation of
/// a block's score over noise. Lower prints weaker signals and more junk.
/// Kept for every later `sbx_olivia_rx_init` and applied at once to a
/// running receiver. 0, or -1 (out of range, nothing changed).
#[no_mangle]
pub extern "C" fn sbx_olivia_rx_thresholds(sync_tenths: c_int, squelch_tenths: c_int) -> c_int {
    let (Ok(sync), Ok(squelch)) = (u16::try_from(sync_tenths), u16::try_from(squelch_tenths))
    else {
        return -1;
    };
    if !thresholds_ok(sync, squelch) {
        return -1;
    }
    *thr() = (sync, squelch);
    if let Some(rx) = rxmode_if::olivia() {
        rx.set_thresholds(sync, squelch);
    }
    0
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
    let Some(rx) = rxmode_if::olivia() else {
        return;
    };
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    rx.push(x);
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
    let Some(rx) = rxmode_if::olivia() else {
        return 0;
    };
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    rx.read(o) as c_int
}

/// 1 while locked on a signal, else 0.
#[no_mangle]
pub extern "C" fn sbx_olivia_rx_locked() -> c_int {
    rxmode_if::olivia().is_some_and(|rx| rx.locked()) as c_int
}

/// Score of the last printed block, 0..100 (about 33 is what noise
/// gives, 100 a clean signal).
#[no_mangle]
pub extern "C" fn sbx_olivia_rx_quality() -> c_int {
    rxmode_if::olivia().map_or(0, |rx| {
        (rx.quality() * 100.0 + 0.5).clamp(0.0, 100.0) as c_int
    })
}

/// The last printed block's frequency offset from the centre, tenths of
/// a Hz (positive: the signal is above the centre).
#[no_mangle]
pub extern "C" fn sbx_olivia_rx_offset_dhz() -> c_int {
    let Some(rx) = rxmode_if::olivia() else {
        return 0;
    };
    let v = rx.offset_hz() * 10.0;
    (if v < 0.0 { v - 0.5 } else { v + 0.5 }) as c_int
}

/// The counts since `rx_init` (all 0 while Olivia does not hold the work
/// area).
///
/// # Safety
/// `out` points to a `struct sbx_olivia_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_olivia_rx_counts(out: *mut SbxOliviaCounts) {
    if out.is_null() {
        return;
    }
    let s = rxmode_if::olivia().map_or(Default::default(), |rx| rx.stats());
    let c = SbxOliviaCounts {
        blocks: s.blocks,
        chars: s.chars,
        misses: s.misses,
        lost: s.lost,
    };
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
    let (Some(m), Some(r), Some(c)) = (
        Mode::from_c(tones, bandwidth_hz),
        uint(rate_hz),
        uint(centre_hz),
    ) else {
        return -1;
    };
    match Modulator::new(m, r, c, level.clamp(0, 32767) as i16) {
        Some(t) => {
            *tx() = Some(t);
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
    let Some(t) = tx().as_mut() else { return -1 };
    if text.is_null() {
        return 0;
    }
    let s = unsafe { core::ffi::CStr::from_ptr(text) };
    t.send(s.to_bytes()) as c_int
}

/// Bytes still to send (CR LF counts two).
#[no_mangle]
pub extern "C" fn sbx_olivia_tx_queued() -> c_int {
    tx().as_ref().map_or(0, |t| t.queued() as c_int)
}

/// Begin: blocks of the queue (NUL blocks while it is empty).
#[no_mangle]
pub extern "C" fn sbx_olivia_tx_start() {
    if let Some(t) = tx().as_mut() {
        t.start();
    }
}

/// End once the queue is sent: the last block is padded and the last
/// tone fades out.
#[no_mangle]
pub extern "C" fn sbx_olivia_tx_finish() {
    if let Some(t) = tx().as_mut() {
        t.finish();
    }
}

/// Stop at once and drop the queue.
#[no_mangle]
pub extern "C" fn sbx_olivia_tx_stop() {
    if let Some(t) = tx().as_mut() {
        t.stop();
    }
}

/// 1 from `tx_start` until the last tone has faded, else 0.
#[no_mangle]
pub extern "C" fn sbx_olivia_tx_active() -> c_int {
    tx().as_ref().map_or(0, |t| t.active() as c_int)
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
    let Some(t) = tx().as_mut() else { return 0 };
    let o = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    t.fill(o) as c_int
}

/// As `sbx_olivia_tx_audio`, but frequency samples for Open705's transmit
/// path (Q15 of 4000 Hz): one tone at a time, the same symbols at the same
/// times as the audio. Needs `tx_config` with `rate_hz` 24000 and the
/// band's top at most 3900 Hz; else 0. Use this or `tx_audio` for a
/// transmission, not both. Samples only: nothing here keys.
///
/// # Safety
/// `out` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_olivia_tx_freq(out: *mut i16, n: c_int) -> c_int {
    if out.is_null() || n <= 0 {
        return 0;
    }
    let Some(t) = tx().as_mut() else { return 0 };
    // SAFETY: the caller promises n samples.
    let o = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    t.fill_freq(o) as c_int
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::rxmode_if::*;

    /// The receivers' work area is shared by every module's tests: one at
    /// a time, and Olivia holds it for the whole test.
    struct Held {
        _lock: std::sync::MutexGuard<'static, ()>,
    }
    impl Drop for Held {
        fn drop(&mut self) {
            sbx_rxmode_release(SBX_RXMODE_OLIVIA);
        }
    }
    fn hold() -> Held {
        let g = TEST_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        for m in SBX_RXMODE_FT8..=SBX_RXMODE_OLIVIA {
            sbx_rxmode_release(m);
        }
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_OLIVIA), 0);
        Held { _lock: g }
    }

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
        let _g = hold();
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
            assert!(
                (sbx_olivia_rx_offset_dhz() - 300).abs() <= quarter / 2 + 1,
                "offset {}",
                sbx_olivia_rx_offset_dhz()
            );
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
        let _g = hold();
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
        assert_eq!(
            unsafe { sbx_olivia_tx_audio(b.as_mut_ptr(), 10) },
            0,
            "not started"
        );
        sbx_olivia_tx_start();
        assert_eq!(unsafe { sbx_olivia_tx_audio(b.as_mut_ptr(), 10) }, 10);
        sbx_olivia_tx_stop();
        assert_eq!(sbx_olivia_tx_active(), 0);
    }

    #[test]
    fn text_as_the_transmitters_frequency() {
        let _g = hold();
        let mut f = [7i16; 300];
        // Not at 24 kHz: no frequency output.
        assert_eq!(sbx_olivia_tx_config(8, 500, 12_000, 1500, 8000), 0);
        sbx_olivia_tx_start();
        // SAFETY (the tx_freq calls): f is 300 samples; null is refused.
        assert_eq!(unsafe { sbx_olivia_tx_freq(f.as_mut_ptr(), 300) }, 0);
        sbx_olivia_tx_stop();
        // A band past 3900 Hz: none either.
        assert_eq!(sbx_olivia_tx_config(8, 500, 24_000, 3700, 8000), 0);
        sbx_olivia_tx_start();
        assert_eq!(unsafe { sbx_olivia_tx_freq(f.as_mut_ptr(), 300) }, 0);
        sbx_olivia_tx_stop();
        assert_eq!(unsafe { sbx_olivia_tx_freq(core::ptr::null_mut(), 300) }, 0);

        assert_eq!(sbx_olivia_tx_config(8, 500, 24_000, 1530, 8000), 0);
        assert_eq!(
            unsafe { sbx_olivia_tx_send(c"CQ DE K1ABC\nK".as_ptr()) },
            13
        );
        sbx_olivia_tx_start();
        sbx_olivia_tx_finish();
        // FM the frequency as the radio would, every other sample to 12 kHz.
        let mut a = vec![0i16; 12_000];
        let mut phase = 0.0f64;
        let mut n = 0usize;
        loop {
            let got = unsafe { sbx_olivia_tx_freq(f.as_mut_ptr(), 300) } as usize;
            for &q in &f[..got] {
                phase += core::f64::consts::TAU * (f64::from(q) * 4000.0 / 32768.0) / 24_000.0;
                if n.is_multiple_of(2) {
                    a.push((8000.0 * phase.sin()) as i16);
                }
                n += 1;
            }
            if got < 300 {
                break;
            }
        }
        assert_eq!(sbx_olivia_tx_active(), 0);
        a.extend(vec![0i16; 12_000 * 5]);
        assert_eq!(sbx_olivia_rx_init(8, 500, 1500), 0);
        assert_eq!(rx_all(&a), "CQ DE K1ABC\nK");
        assert!(
            (sbx_olivia_rx_offset_dhz() - 300).abs() <= 625 / 4 / 2 + 1,
            "offset {}",
            sbx_olivia_rx_offset_dhz()
        );
    }

    /// The transmitter is its own small static: the transmit calls link
    /// none of the receiver, which is in the shared work area.
    #[test]
    fn the_transmitter_is_small_and_apart_from_the_receiver() {
        let tx = core::mem::size_of::<GlobalTx>();
        let rx = core::mem::size_of::<OliviaRx>();
        assert!(tx <= 1024, "transmitter static {tx} B");
        assert!(tx * 64 < rx, "transmitter {tx} B against receiver {rx} B");
        assert!(
            rx <= sbx_rxmode_bytes() as usize,
            "the receiver grows the work area"
        );
    }

    /// Without the work area the receive calls do nothing and transmit
    /// still works; while another mode holds it Olivia cannot use it.
    #[test]
    fn receive_needs_the_work_area_and_transmit_does_not() {
        let _g = TEST_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        for m in SBX_RXMODE_FT8..=SBX_RXMODE_OLIVIA {
            sbx_rxmode_release(m);
        }
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_JT9), 0);
        assert_eq!(sbx_olivia_rx_init(8, 500, 1500), -1);
        let z = [0i16; 300];
        let mut b = [0 as c_char; 8];
        unsafe { sbx_olivia_rx_push(z.as_ptr(), 300) };
        assert_eq!(unsafe { sbx_olivia_rx_read(b.as_mut_ptr(), 8) }, 0);
        assert_eq!(sbx_olivia_rx_locked(), 0);
        assert_eq!(sbx_olivia_rx_quality(), 0);
        assert_eq!(sbx_olivia_rx_offset_dhz(), 0);
        let mut c = SbxOliviaCounts {
            blocks: 9,
            chars: 9,
            misses: 9,
            lost: 9,
        };
        unsafe { sbx_olivia_rx_counts(&mut c) };
        assert_eq!(c, SbxOliviaCounts::default());
        assert_eq!(sbx_rxmode_release(SBX_RXMODE_JT9), 0);

        // Transmit with no one holding the area.
        assert_eq!(sbx_rxmode_owner(), SBX_RXMODE_NONE);
        assert_eq!(sbx_olivia_tx_config(8, 500, 12_000, 1530, 8000), 0);
        assert_eq!(unsafe { sbx_olivia_tx_send(c"CQ".as_ptr()) }, 2);
        sbx_olivia_tx_start();
        let mut a = [0i16; 500];
        assert_eq!(unsafe { sbx_olivia_tx_audio(a.as_mut_ptr(), 500) }, 500);
        assert!(a.iter().any(|&v| v != 0));
        sbx_olivia_tx_stop();
        assert_eq!(sbx_rxmode_owner(), SBX_RXMODE_NONE);
    }

    /// A claim gives a new receiver: what an earlier claim decoded, and
    /// another mode's bytes over the same memory, are gone.
    #[test]
    fn thresholds_are_checked_kept_for_every_init_and_applied_at_once() {
        let _g = hold();
        for (sy, sq) in [
            (49, 30),
            (151, 54),
            (90, 29),
            (90, 91),
            (-1, 54),
            (90, 70_000),
        ] {
            assert_eq!(sbx_olivia_rx_thresholds(sy, sq), -1, "{sy}/{sq}");
        }
        assert_eq!(*thr(), (90, 54));
        assert_eq!(sbx_olivia_rx_init(8, 500, 1500), 0);
        assert_eq!(rxmode_if::olivia().map(|r| r.thresholds()), Some((90, 54)));
        // Applied to the running receiver at once.
        assert_eq!(sbx_olivia_rx_thresholds(120, 60), 0);
        assert_eq!(rxmode_if::olivia().map(|r| r.thresholds()), Some((120, 60)));
        // A new claim makes a new receiver; init gives it the setting again.
        assert_eq!(sbx_rxmode_release(SBX_RXMODE_OLIVIA), 0);
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_OLIVIA), 0);
        assert_eq!(rxmode_if::olivia().map(|r| r.thresholds()), Some((90, 54)));
        assert_eq!(sbx_olivia_rx_init(8, 500, 1500), 0);
        assert_eq!(rxmode_if::olivia().map(|r| r.thresholds()), Some((120, 60)));
        // Back to the defaults for the other tests.
        assert_eq!(sbx_olivia_rx_thresholds(90, 54), 0);
    }

    #[test]
    fn each_claim_gives_a_new_receiver() {
        let _g = hold();
        assert_eq!(sbx_olivia_tx_config(8, 500, 12_000, 1530, 8000), 0);
        assert_eq!(
            unsafe { sbx_olivia_tx_send(c"CQ DE K1ABC\nK".as_ptr()) },
            13
        );
        sbx_olivia_tx_start();
        sbx_olivia_tx_finish();
        let a = run_tx();
        assert_eq!(sbx_olivia_rx_init(8, 500, 1500), 0);
        assert_eq!(rx_all(&a), "CQ DE K1ABC\nK");
        let mut first = SbxOliviaCounts::default();
        unsafe { sbx_olivia_rx_counts(&mut first) };
        assert!(first.blocks > 0);
        assert_eq!(sbx_rxmode_release(SBX_RXMODE_OLIVIA), 0);

        // JT9 makes its receiver over the same memory.
        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_JT9), 0);
        assert_eq!(crate::jt9_if::sbx_jt9_start(300, 2400), 0);
        assert_eq!(sbx_rxmode_release(SBX_RXMODE_JT9), 0);

        assert_eq!(sbx_rxmode_claim(SBX_RXMODE_OLIVIA), 0);
        let mut c = SbxOliviaCounts {
            blocks: 9,
            chars: 9,
            misses: 9,
            lost: 9,
        };
        unsafe { sbx_olivia_rx_counts(&mut c) };
        assert_eq!(c, SbxOliviaCounts::default(), "a new receiver");
        assert_eq!(sbx_olivia_rx_locked(), 0);
        assert_eq!(sbx_olivia_rx_init(8, 500, 1500), 0);
        assert_eq!(rx_all(&a), "CQ DE K1ABC\nK");
        let mut again = SbxOliviaCounts::default();
        unsafe { sbx_olivia_rx_counts(&mut again) };
        assert_eq!(again, first);
    }
}
