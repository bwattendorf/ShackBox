//! C interface for the APRS digipeater (see `include/shackbox_digi.h`).
//!
//! An unattended digipeater is a station under automatic control, so it is
//! off until enabled, and it only runs while the dial frequency is inside
//! its allowed list (the same default as the BBS: 6 m and up; an unknown
//! frequency counts as not allowed). Frames heard by the APRS modem are
//! offered to it; a frame to repeat waits for the modem to be free and the
//! channel not busy. Integers and pointers only; one task.

use crate::ax25_if;
use aprs::afsk::TX_MAX;
use aprs::ax25::Addr;
use aprs::digi::{Digipeater, Mode};
use bbs::policy::{BandLock, Range, HF_AUTOMATIC, MAX_RANGES};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};

struct Inner {
    digi: Digipeater,
    lock: BandLock,
    ranges: [Range; MAX_RANGES],
    n_ranges: usize,
    freq_hz: u32,
    /// Discriminator samples heard, for the duplicate clock.
    samples: u64,
    pending: [u8; TX_MAX],
    pending_len: usize,
}

struct Global(UnsafeCell<Inner>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(Inner {
    digi: Digipeater::new(Addr {
        call: [b' '; 6],
        ssid: 0,
        flag: false,
    }),
    lock: BandLock::new(),
    ranges: [Range {
        low_hz: 0,
        high_hz: 0,
    }; MAX_RANGES],
    n_ranges: 0,
    freq_hz: 0,
    samples: 0,
    pending: [0; TX_MAX],
    pending_len: 0,
}));

fn st() -> &'static mut Inner {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

fn allowed(s: &Inner) -> bool {
    s.freq_hz != 0 && s.lock.allows(s.freq_hz)
}

/// Used by the APRS receive path: time passing (discriminator samples).
pub(crate) fn advance(samples: usize) {
    st().samples += samples as u64;
}

/// Used by the APRS receive path: a good frame was heard.
pub(crate) fn on_rx_frame(frame: &[u8]) {
    let s = st();
    if !s.digi.enabled || !allowed(s) || s.pending_len != 0 {
        return;
    }
    let now = (s.samples / aprs::SAMPLE_RATE as u64) as u32 + 1;
    if let Some(n) = s.digi.process(frame, now, &mut s.pending) {
        s.pending_len = n;
    }
}

/// Used by the APRS transmit path: the frame to repeat, once the channel is
/// free and the frequency is still allowed.
pub(crate) fn take_frame(out: &mut [u8]) -> Option<usize> {
    let s = st();
    if s.pending_len == 0 || ax25_if::channel_busy() {
        return None;
    }
    let n = s.pending_len;
    if !s.digi.enabled || !allowed(s) || n > out.len() {
        s.pending_len = 0; // no longer allowed: drop it
        return None;
    }
    out[..n].copy_from_slice(&s.pending[..n]);
    s.pending_len = 0;
    Some(n)
}

/// Turn the digipeater on or off. On needs the station call
/// (`sbx_aprs_set_call`, "W1BAW-3": the digipeater answers to it). Mode 0
/// is fill-in (WIDE1-1 only), 1 is wide-area (WIDEn-N up to `max_n`, 1..=7,
/// 2 is the usual limit). 0, or -1 if the call is not set.
///
/// # Safety
/// `call` is NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_digi_enable(call: *const c_char, mode: c_int, max_n: c_int) -> c_int {
    let s = st();
    if call.is_null() {
        s.digi.enabled = false;
        return -1;
    }
    let Some(me) = unsafe { CStr::from_ptr(call) }
        .to_str()
        .ok()
        .and_then(Addr::parse)
    else {
        s.digi.enabled = false;
        return -1;
    };
    s.digi.me = me;
    s.digi.mode = if mode == 0 { Mode::FillIn } else { Mode::Wide };
    s.digi.max_n = max_n.clamp(1, 7) as u8;
    s.digi.enabled = true;
    s.pending_len = 0;
    0
}

/// Turn the digipeater off and forget any frame waiting.
#[no_mangle]
pub extern "C" fn sbx_digi_disable() {
    let s = st();
    s.digi.enabled = false;
    s.pending_len = 0;
}

/// The dial frequency, Hz (0 = unknown = not allowed).
#[no_mangle]
pub extern "C" fn sbx_digi_set_frequency(hz: u32) {
    st().freq_hz = hz;
}

/// Forget the allowed frequencies (nothing allowed until added).
#[no_mangle]
pub extern "C" fn sbx_digi_allow_clear() {
    let s = st();
    s.n_ranges = 0;
    s.lock.set(&[]);
}

/// Allow digipeating on `low_hz`..`high_hz` (the default, if you never call
/// the allow functions, is 6 m and up). 0, or -1 if full or backwards.
#[no_mangle]
pub extern "C" fn sbx_digi_allow_add(low_hz: u32, high_hz: u32) -> c_int {
    let s = st();
    if s.n_ranges == MAX_RANGES || low_hz > high_hz {
        return -1;
    }
    s.ranges[s.n_ranges] = Range { low_hz, high_hz };
    s.n_ranges += 1;
    s.lock.set(&s.ranges[..s.n_ranges]);
    0
}

/// Add the HF segments 47 CFR 97.221(b) names for automatically controlled
/// data (nine of them; see docs/PART97.md). Off until the operator calls this:
/// check that your licence class and country allow data there. Replaces nothing:
/// call `sbx_digi_allow_clear()` first to get HF only. 0, or -1 if there is
/// no room (nothing is added then).
#[no_mangle]
pub extern "C" fn sbx_digi_allow_hf_automatic() -> c_int {
    let s = st();
    if s.n_ranges + HF_AUTOMATIC.len() > MAX_RANGES {
        return -1;
    }
    for r in HF_AUTOMATIC {
        s.ranges[s.n_ranges] = r;
        s.n_ranges += 1;
    }
    s.lock.set(&s.ranges[..s.n_ranges]);
    0
}

/// 1 if a frame is waiting to be repeated.
#[no_mangle]
pub extern "C" fn sbx_digi_pending() -> c_int {
    (st().pending_len != 0) as c_int
}

#[cfg(test)]
mod tests {
    use super::*;
    use aprs::ax25::encode_ui;

    fn frame(path: &[&str], text: &[u8]) -> Vec<u8> {
        let digis: Vec<Addr> = path.iter().map(|p| Addr::parse(p).unwrap()).collect();
        let mut b = [0u8; 200];
        let n = encode_ui(
            &Addr::parse("APRS").unwrap(),
            &Addr::parse("K1ABC").unwrap(),
            &digis,
            text,
            &mut b,
        )
        .unwrap();
        b[..n].to_vec()
    }

    #[test]
    fn hf_is_allowed_only_in_the_automatic_segments_and_only_when_asked() {
        let _g = crate::SHARED.lock().unwrap_or_else(|e| e.into_inner());
        sbx_digi_allow_clear();
        for (f, ok) in [(14_097_000, false), (146_520_000, false)] {
            sbx_digi_set_frequency(f);
            assert_eq!(allowed(st()), ok, "{f} with nothing allowed");
        }
        assert_eq!(sbx_digi_allow_hf_automatic(), 0);
        for (f, ok) in [
            (14_097_000, true),
            (7_102_000, true),
            (14_100_000, false),
            (14_200_000, false),
            (146_520_000, false),
        ] {
            sbx_digi_set_frequency(f);
            assert_eq!(allowed(st()), ok, "{f}");
        }
        // Asking twice must not overflow the list; it says no and keeps it.
        assert_eq!(sbx_digi_allow_hf_automatic(), -1);
        sbx_digi_set_frequency(14_097_000);
        assert!(allowed(st()));
        // Back to the defaults for the other test.
        sbx_digi_allow_clear();
        for r in bbs::policy::DEFAULT_ALLOWED {
            assert_eq!(sbx_digi_allow_add(r.low_hz, r.high_hz), 0);
        }
    }

    #[test]
    fn repeats_only_when_enabled_in_band_and_the_channel_is_free() {
        let _g = crate::SHARED.lock().unwrap_or_else(|e| e.into_inner());
        let mut out = [0u8; TX_MAX];
        sbx_digi_disable();
        sbx_digi_set_frequency(144_390_000);
        on_rx_frame(&frame(&["WIDE1-1"], b"first"));
        assert_eq!(sbx_digi_pending(), 0, "off by default");

        assert_eq!(unsafe { sbx_digi_enable(c"W1BAW-3".as_ptr(), 0, 2) }, 0);
        sbx_digi_set_frequency(0);
        on_rx_frame(&frame(&["WIDE1-1"], b"first"));
        assert_eq!(sbx_digi_pending(), 0, "unknown frequency is not allowed");
        sbx_digi_set_frequency(14_100_000);
        on_rx_frame(&frame(&["WIDE1-1"], b"first"));
        assert_eq!(sbx_digi_pending(), 0, "HF is not in the default list");

        sbx_digi_set_frequency(144_390_000);
        on_rx_frame(&frame(&["WIDE1-1"], b"first"));
        assert_eq!(sbx_digi_pending(), 1);
        // A busy channel holds it; a frequency change drops it.
        ax25_if::set_busy_for_test(true);
        assert!(take_frame(&mut out).is_none());
        assert_eq!(sbx_digi_pending(), 1);
        ax25_if::set_busy_for_test(false);
        sbx_digi_set_frequency(14_100_000);
        assert!(take_frame(&mut out).is_none());
        assert_eq!(sbx_digi_pending(), 0, "no longer allowed, dropped");

        sbx_digi_set_frequency(144_390_000);
        on_rx_frame(&frame(&["WIDE1-1"], b"second"));
        let n = take_frame(&mut out).unwrap();
        let f = aprs::ax25::Frame::decode(&out[..n]).unwrap();
        assert_eq!(f.digis[0].call_str(), "W1BAW");
        assert!(f.digis[0].flag);
        assert_eq!(sbx_digi_pending(), 0);
        sbx_digi_disable();
    }
}
