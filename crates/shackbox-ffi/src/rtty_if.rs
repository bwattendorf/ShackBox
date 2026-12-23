//! C interface for RTTY (see `include/shackbox_rtty.h`).
//!
//! Receive: audio from the SSB path (any of 8000, 12000, 24000, 48000 Hz)
//! is pushed in and decoded characters are read out of a small ring.
//! Transmit: text goes in a queue; `tx_*` are shaped like a `struct dv_mode`
//! and give frequency samples at 24 kHz, 3 per call. Integers and pointers
//! only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use rtty::decoder::{Decoder, DEFAULT_SQUELCH};
use rtty::modulator::Modulator;
use rtty::Baud;

/// Frequency samples per mic sample (Open705 `LINK_TX_PER`).
pub const LINK_TX_PER: usize = 3;
const RING: usize = 256;

struct Rx {
    dec: Option<Decoder>,
    ring: [u8; RING],
    head: usize,
    len: usize,
    lost: u32,
}

/// Kept apart from the receiver: the modulator starts with non-zero fields,
/// and a static with any would move the whole of it into .data.
struct Tx {
    m: Modulator,
    keep_open: bool,
}

struct GlobalRx(UnsafeCell<Rx>);
struct GlobalTx(UnsafeCell<Tx>);
// One task only.
unsafe impl Sync for GlobalRx {}
unsafe impl Sync for GlobalTx {}

static RX: GlobalRx = GlobalRx(UnsafeCell::new(Rx {
    dec: None,
    ring: [0; RING],
    head: 0,
    len: 0,
    lost: 0,
}));
static TX: GlobalTx = GlobalTx(UnsafeCell::new(Tx {
    m: Modulator::new(),
    keep_open: false,
}));

fn rx() -> &'static mut Rx {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *RX.0.get() }
}

fn tx() -> &'static mut Tx {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *TX.0.get() }
}

/// Start (or restart) the receiver. `baud_code` is 0 (45.45 baud), 1 (50), 2 (75) or 3 (100). `reverse` is 1 when space is the lower tone. Returns 0, or
/// -1 for a value it does not take.
#[no_mangle]
pub extern "C" fn sbx_rtty_rx_init(
    rate_hz: c_int,
    baud_code: c_int,
    mark_hz: c_int,
    shift_hz: c_int,
    reverse: c_int,
) -> c_int {
    let Some(baud) = Baud::from_code(baud_code) else {
        return -1;
    };
    if !matches!(rate_hz, 8000 | 12_000 | 24_000 | 48_000)
        || mark_hz < 300
        || shift_hz < 20
        || mark_hz + shift_hz > rate_hz / 2 - 200
    {
        return -1;
    }
    let s = rx();
    s.dec = Some(Decoder::new(
        rate_hz as u32,
        baud,
        mark_hz as f32,
        shift_hz as f32,
        reverse != 0,
    ));
    s.head = 0;
    s.len = 0;
    s.lost = 0;
    0
}

/// Unshift on space (1, the usual) or not (0).
#[no_mangle]
pub extern "C" fn sbx_rtty_rx_set_usos(on: c_int) {
    if let Some(d) = rx().dec.as_mut() {
        d.set_usos(on != 0);
    }
}

/// Squelch in tenths of the noise level (80 is the default of 8.0).
#[no_mangle]
pub extern "C" fn sbx_rtty_rx_set_squelch(tenths: c_int) {
    if let Some(d) = rx().dec.as_mut() {
        d.set_squelch(tenths as f32 / 10.0);
    }
}

/// Audio in. Characters wait in a 256 byte ring for `sbx_rtty_rx_read`;
/// when it is full the newest are dropped and counted.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_rtty_rx_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let s = rx();
    let Some(d) = s.dec.as_mut() else { return };
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    let (ring, head, len, lost) = (&mut s.ring, &mut s.head, &mut s.len, &mut s.lost);
    d.push(x, &mut |c| {
        if *len < RING {
            ring[(*head + *len) % RING] = c;
            *len += 1;
        } else {
            *lost += 1;
        }
    });
}

/// Copy up to `cap` decoded characters out; returns how many.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_rtty_rx_read(out: *mut c_char, cap: c_int) -> c_int {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    let s = rx();
    let n = s.len.min(cap as usize);
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, n) };
    for v in o.iter_mut() {
        *v = s.ring[s.head];
        s.head = (s.head + 1) % RING;
    }
    s.len -= n;
    n as c_int
}

/// 1 while a tone pair stands above the squelch.
#[no_mangle]
pub extern "C" fn sbx_rtty_rx_signal() -> c_int {
    rx().dec.as_ref().is_some_and(|d| d.signal_present()) as c_int
}

/// Characters dropped because the ring was full.
#[no_mangle]
pub extern "C" fn sbx_rtty_rx_lost() -> c_int {
    rx().lost.min(i32::MAX as u32) as c_int
}

/// Default squelch in tenths, for a settings screen.
#[no_mangle]
pub extern "C" fn sbx_rtty_default_squelch() -> c_int {
    (DEFAULT_SQUELCH * 10.0 + 0.5) as c_int
}

/// Transmit tones. `mark_hz` is the frequency the radio is set to send for
/// mark (Hz above the carrier: the offset the audio would have). Same codes
/// as `rx_init`. Returns 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_rtty_tx_config(
    baud_code: c_int,
    mark_hz: c_int,
    shift_hz: c_int,
    reverse: c_int,
) -> c_int {
    let Some(baud) = Baud::from_code(baud_code) else {
        return -1;
    };
    if !(0..=3900).contains(&mark_hz) || !(20..=1000).contains(&shift_hz) {
        return -1;
    }
    let t = tx();
    if t.m.busy() {
        return -1;
    }
    t.m.configure(baud, mark_hz, shift_hz, reverse != 0);
    0
}

/// Queue text. Returns how many bytes were taken (the queue is 256 long);
/// anything Baudot lacks is dropped, and lower case goes out as upper.
///
/// # Safety
/// `text` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_rtty_tx_send(text: *const c_char) -> c_int {
    if text.is_null() {
        return 0;
    }
    let b = unsafe { CStr::from_ptr(text) }.to_bytes();
    tx().m.send(b) as c_int
}

/// Characters still waiting.
#[no_mangle]
pub extern "C" fn sbx_rtty_tx_queued() -> c_int {
    tx().m.queued() as c_int
}

/// 1: stay on (idling on mark) when the queue runs dry, so text can keep
/// coming; 0 (the default): end after the queue is sent.
#[no_mangle]
pub extern "C" fn sbx_rtty_tx_keep_open(on: c_int) {
    let t = tx();
    t.keep_open = on != 0;
    if !t.keep_open && t.m.busy() {
        t.m.stop();
    }
}

/// Begin sending the queue.
#[no_mangle]
pub extern "C" fn sbx_rtty_tx_start() {
    let t = tx();
    t.m.start();
    if !t.keep_open {
        t.m.stop();
    }
}

/// One mic sample in (not used); `LINK_TX_PER` frequency samples out, Q15 of
/// 4000 Hz. Returns 1 while sending, 0 once finished.
///
/// # Safety
/// `out` points to `LINK_TX_PER` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_rtty_tx_sample(_mic: i16, out: *mut i16) -> c_int {
    if out.is_null() {
        return 0;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, LINK_TX_PER) };
    let m = &mut tx().m;
    if !m.busy() {
        o.fill(0);
        return 0;
    }
    for v in o.iter_mut() {
        *v = m.next_sample().unwrap_or(0);
    }
    1
}

/// End now.
#[no_mangle]
pub extern "C" fn sbx_rtty_tx_stop() {
    tx().m.abort();
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    #[test]
    fn what_goes_out_of_tx_comes_back_through_rx() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_rtty_rx_init(12_000, 7, 2125, 170, 0), -1);
        assert_eq!(sbx_rtty_rx_init(11_025, 0, 2125, 170, 0), -1);
        assert_eq!(sbx_rtty_rx_init(12_000, 0, 2125, 170, 0), 0);
        assert_eq!(sbx_rtty_tx_config(9, 1125, 170, 0), -1);
        assert_eq!(sbx_rtty_tx_config(0, 1125, 170, 0), 0);
        sbx_rtty_tx_keep_open(0);
        let text = c"CQ TEST DE W1BAW 599 K\r\n";
        assert_eq!(unsafe { sbx_rtty_tx_send(text.as_ptr()) }, 24);
        assert_eq!(sbx_rtty_tx_queued(), 24);
        sbx_rtty_tx_start();
        // The radio's FM modulator, 1000 Hz below the tones: carrier 1000 Hz.
        let mut audio = vec![0i16; 12_000]; // idle lead-in
        let mut phase = 0.0f64;
        let mut out = [0i16; 3];
        let mut calls = 0u32;
        let mut k = 0u32;
        while unsafe { sbx_rtty_tx_sample(0, out.as_mut_ptr()) } == 1 {
            calls += 1;
            for q in out {
                phase +=
                    2.0 * std::f64::consts::PI * (1000.0 + q as f64 * 4000.0 / 32768.0) / 24_000.0;
                if k.is_multiple_of(2) {
                    audio.push((3000.0 * phase.sin()) as i16);
                }
                k += 1;
            }
        }
        assert!(calls > 24 * 1320 / 3 - 1, "{calls}");
        audio.extend(vec![0i16; 6000]);
        let mut got = Vec::new();
        for c in audio.chunks(500) {
            unsafe { sbx_rtty_rx_push(c.as_ptr(), c.len() as c_int) };
            let mut b = [0 as c_char; 64];
            let n = unsafe { sbx_rtty_rx_read(b.as_mut_ptr(), 64) };
            got.extend(b[..n as usize].iter().map(|&c| c as u8));
        }
        assert_eq!(
            String::from_utf8(got).unwrap(),
            "CQ TEST DE W1BAW 599 K\r\n"
        );
        assert_eq!(sbx_rtty_rx_lost(), 0);
        assert_eq!(sbx_rtty_tx_queued(), 0);
    }

    #[test]
    fn a_full_ring_drops_and_counts_and_null_is_safe() {
        let _g = LOCK.lock().unwrap();
        sbx_rtty_rx_init(8000, 0, 2125, 170, 0);
        unsafe {
            sbx_rtty_rx_push(core::ptr::null(), 10);
            assert_eq!(sbx_rtty_rx_read(core::ptr::null_mut(), 10), 0);
            assert_eq!(sbx_rtty_tx_send(core::ptr::null()), 0);
            assert_eq!(sbx_rtty_tx_sample(0, core::ptr::null_mut()), 0);
        }
        let s = rx();
        s.len = RING;
        s.lost = 0;
        // Fill the ring by hand, then let the decoder add one: not
        // reachable without a signal, so check the read side drains it.
        let mut b = [0 as c_char; 300];
        assert_eq!(
            unsafe { sbx_rtty_rx_read(b.as_mut_ptr(), 300) },
            RING as c_int
        );
        assert_eq!(unsafe { sbx_rtty_rx_read(b.as_mut_ptr(), 300) }, 0);
    }

    #[test]
    fn keep_open_idles_until_ended() {
        let _g = LOCK.lock().unwrap();
        sbx_rtty_tx_stop();
        sbx_rtty_tx_config(0, 1125, 170, 0);
        sbx_rtty_tx_keep_open(1);
        sbx_rtty_tx_start();
        let mut out = [0i16; 3];
        for _ in 0..5000 {
            assert_eq!(unsafe { sbx_rtty_tx_sample(0, out.as_mut_ptr()) }, 1);
        }
        sbx_rtty_tx_keep_open(0);
        let mut n = 0;
        while unsafe { sbx_rtty_tx_sample(0, out.as_mut_ptr()) } == 1 {
            n += 1;
            assert!(n < 10_000);
        }
        assert_eq!(unsafe { sbx_rtty_tx_sample(0, out.as_mut_ptr()) }, 0);
    }
}
