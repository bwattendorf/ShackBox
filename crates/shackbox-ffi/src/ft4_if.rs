//! C interface for FT4 receive and the FT4 frequency-path transmitter (see
//! `include/shackbox_ft4.h`). The transmitter gives samples only: it keys
//! nothing, and the firmware's transmit check decides whether they go out.
//!
//! As FT8's (`ft8_if`), with 7.5 s cycles: 12 kHz audio is pushed in from
//! the start of every cycle (UTC seconds 0, 7.5, 15, ...); at the end
//! `sbx_ft4_finish()` decodes. The receiver (370 kB) is in the receivers'
//! shared work area (`rxmode_if`): claim it for FT4 first. The decodes have
//! FT8's shape (`struct sbx_ft8_spot`). Integers and pointers only; one
//! task.

use crate::ft8_if::{finish_into, spot_of, Ft8Spot, Rx, LINK_TX_PER};
use crate::rxmode_if;
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use ft8::ft4::{self, Modulator};
use ft8::rx::MAX_SPOTS;

struct Global(UnsafeCell<Rx>);
// One task only.
unsafe impl Sync for Global {}

static RX: Global = Global(UnsafeCell::new(Rx {
    spots: [None; MAX_SPOTS],
    n: 0,
}));

fn st() -> &'static mut Rx {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *RX.0.get() }
}

/// Begin a cycle. Call at the start of a 7.5 s UTC cycle, then push audio
/// from that instant. Forgets the last cycle's decodes. 0, or -1 if FT4 does
/// not hold the work area (`sbx_rxmode_claim`).
#[no_mangle]
pub extern "C" fn sbx_ft4_start() -> c_int {
    let s = st();
    s.spots = [None; MAX_SPOTS];
    s.n = 0;
    match rxmode_if::ft4() {
        Some(rx) => {
            rx.start();
            0
        }
        None => -1,
    }
}

/// Feed 12 kHz signed 16-bit mono audio (any chunk size). Audio past the end
/// of the cycle is ignored, and all of it while FT4 does not hold the area.
///
/// # Safety
/// `samples` points to `n` readable values.
#[no_mangle]
pub unsafe extern "C" fn sbx_ft4_push(samples: *const i16, n: u32) {
    if samples.is_null() {
        return;
    }
    let x = unsafe { core::slice::from_raw_parts(samples, n as usize) };
    if let Some(rx) = rxmode_if::ft4() {
        rx.push(x);
    }
}

/// Milliseconds of audio taken since `sbx_ft4_start`, in 12 ms frames (0
/// while FT4 does not hold the area).
#[no_mangle]
pub extern "C" fn sbx_ft4_ms() -> u32 {
    rxmode_if::ft4().map_or(0, |rx| rx.frames() as u32 * 12)
}

/// Decode what has been heard, all rounds. Call a moment after the cycle
/// ends, from a low-priority task. The number of messages, or -1 if FT4
/// does not hold the work area.
#[no_mangle]
pub extern "C" fn sbx_ft4_finish() -> c_int {
    finish_into(st(), rxmode_if::ft4(), 3)
}

/// All rounds, but no longer than `go_on` allows: see
/// `sbx_ft8_finish_while`.
#[no_mangle]
pub extern "C" fn sbx_ft4_finish_while(go_on: crate::ft8_if::GoOn) -> c_int {
    crate::ft8_if::while_into(st, rxmode_if::ft4(), go_on)
}

/// One round only. Call this or `sbx_ft4_finish`, once per cycle.
#[no_mangle]
pub extern "C" fn sbx_ft4_finish_fast() -> c_int {
    finish_into(st(), rxmode_if::ft4(), 1)
}

/// Message `i` of the last `finish`. 0, or -1 if there is none.
///
/// # Safety
/// `out` is valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_ft4_spot(i: c_int, out: *mut Ft8Spot) -> c_int {
    unsafe { spot_of(st(), i, out) }
}

// ---- transmit -----------------------------------------------------------------

/// Transmit state, apart from the receiver's (as FT8's: the modulator
/// starts "finished", which would pull its neighbours into .data).
struct Tx {
    tx: Modulator,
    have_message: bool,
    symbols: [u8; ft4::SYMBOLS],
}

struct GlobalTx(UnsafeCell<Tx>);
// One task only.
unsafe impl Sync for GlobalTx {}

static TX: GlobalTx = GlobalTx(UnsafeCell::new(Tx {
    tx: Modulator::new(),
    have_message: false,
    symbols: [0; ft4::SYMBOLS],
}));

fn txs() -> &'static mut Tx {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *TX.0.get() }
}

/// Set the message to send, as FT8's (`sbx_ft8_encode` takes the same
/// texts). 0, or -1 if it cannot be sent (the previous message is kept).
///
/// # Safety
/// `text` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_ft4_set_message(text: *const c_char) -> c_int {
    if text.is_null() {
        return -1;
    }
    let Ok(t) = unsafe { CStr::from_ptr(text) }.to_str() else {
        return -1;
    };
    let Ok(p) = ft8::message::pack(t) else {
        return -1;
    };
    let s = txs();
    s.symbols = ft4::symbols(&p);
    s.have_message = true;
    0
}

/// Audio frequency of the lowest tone above the dial frequency, Hz
/// (0..2937: the four tones span 63 Hz and stay under 3 kHz).
#[no_mangle]
pub extern "C" fn sbx_ft4_set_offset_hz(hz: c_int) {
    txs().tx.set_offset_hz(hz);
}

/// Milliseconds from `ms` (of the UTC minute or day) to the next 7.5 s
/// cycle start, 0 if one starts now. Start sending 0.5 s into the cycle.
#[no_mangle]
pub extern "C" fn sbx_ft4_ms_to_cycle(ms: u32) -> u32 {
    ft4::ms_to_cycle(ms)
}

/// Symbols sent so far in this transmission (0..=105).
#[no_mangle]
pub extern "C" fn sbx_ft4_symbols_sent() -> c_int {
    txs().tx.symbols_sent() as c_int
}

/// 1 while a transmission is going out.
#[no_mangle]
pub extern "C" fn sbx_ft4_tx_pending() -> c_int {
    c_int::from(txs().tx.busy())
}

/// Begin the transmission from symbol 0. Without a message set, nothing
/// is sent (`tx_sample` returns 0 at once).
#[no_mangle]
pub extern "C" fn sbx_ft4_tx_start() {
    let s = txs();
    if s.have_message {
        let syms = s.symbols;
        s.tx.start(&syms);
    } else {
        s.tx.abort();
    }
}

/// One mic sample in (not used); `LINK_TX_PER` frequency samples out, Q15
/// of 4000 Hz, for Open705's 24 kHz path. 1 while sending, 0 once the 105
/// symbols are out (120960 samples: it ends on a whole call).
///
/// # Safety
/// `out` points to `LINK_TX_PER` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_ft4_tx_sample(_mic: i16, out: *mut i16) -> c_int {
    if out.is_null() {
        return 0;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, LINK_TX_PER) };
    let m = &mut txs().tx;
    if !m.busy() {
        o.fill(0);
        return 0;
    }
    for v in o.iter_mut() {
        *v = m.next_sample().unwrap_or(0);
    }
    1
}

/// End the transmission now.
#[no_mangle]
pub extern "C" fn sbx_ft4_tx_stop() {
    txs().tx.abort();
}

#[cfg(test)]
mod tests {
    use super::*;

    /// One FT4 transmission, plain 4-FSK (no smoothing), 1000 Hz, 0.5 s in.
    fn cycle(text: &str) -> Vec<i16> {
        let sym = ft8::ft4::symbols(&ft8::message::pack(text).unwrap());
        let mut a = vec![0i16; 90_000];
        let mut phase = 0.0f64;
        for (k, &t) in sym.iter().enumerate() {
            let w = 2.0 * std::f64::consts::PI * (1000.0 + ft8::ft4::TONE_HZ as f64 * t as f64)
                / 12_000.0;
            for i in 0..576 {
                a[6000 + k * 576 + i] = (3000.0 * phase.sin()) as i16;
                phase += w;
            }
        }
        a
    }

    #[test]
    fn receive_through_the_c_functions_only_while_ft4_holds_the_area() {
        let _g = rxmode_if::TEST_LOCK
            .lock()
            .unwrap_or_else(|e| e.into_inner());
        let audio = cycle("CQ K1ABC FN42");
        std::thread::Builder::new()
            .stack_size(16 << 20)
            .spawn(move || {
                for m in 1..=3 {
                    rxmode_if::sbx_rxmode_release(m);
                }
                assert_eq!(sbx_ft4_start(), -1);
                unsafe { sbx_ft4_push(audio.as_ptr(), audio.len() as u32) };
                assert_eq!(sbx_ft4_ms(), 0);
                assert_eq!(sbx_ft4_finish(), -1);
                // FT8 holding it is no better.
                assert_eq!(rxmode_if::sbx_rxmode_claim(rxmode_if::SBX_RXMODE_FT8), 0);
                assert_eq!(
                    rxmode_if::sbx_rxmode_claim(rxmode_if::SBX_RXMODE_FT4),
                    rxmode_if::SBX_RXMODE_BUSY
                );
                assert_eq!(sbx_ft4_start(), -1);
                assert_eq!(rxmode_if::sbx_rxmode_release(rxmode_if::SBX_RXMODE_FT8), 0);

                assert_eq!(rxmode_if::sbx_rxmode_claim(rxmode_if::SBX_RXMODE_FT4), 0);
                assert_eq!(sbx_ft4_start(), 0);
                for c in audio.chunks(333) {
                    unsafe { sbx_ft4_push(c.as_ptr(), c.len() as u32) };
                }
                assert!(sbx_ft4_ms() >= 7_400, "{}", sbx_ft4_ms());
                assert_eq!(sbx_ft4_finish(), 1);
                let mut sp = core::mem::MaybeUninit::<Ft8Spot>::uninit();
                assert_eq!(unsafe { sbx_ft4_spot(0, sp.as_mut_ptr()) }, 0);
                let sp = unsafe { sp.assume_init() };
                assert_eq!(&sp.text[..14], b"CQ K1ABC FN42\0");
                assert!((sp.freq_dhz - 10_000).abs() <= 105, "{}", sp.freq_dhz);
                assert!(sp.dt_ds.abs() <= 1, "{}", sp.dt_ds);
                let none = core::ptr::NonNull::<Ft8Spot>::dangling().as_ptr();
                assert_eq!(unsafe { sbx_ft4_spot(1, none) }, -1);
                assert_eq!(unsafe { sbx_ft4_spot(-1, none) }, -1);
                assert_eq!(rxmode_if::sbx_rxmode_release(rxmode_if::SBX_RXMODE_FT4), 0);
            })
            .unwrap()
            .join()
            .unwrap();
    }

    #[test]
    fn transmit_through_the_c_functions() {
        let _g = rxmode_if::TEST_LOCK
            .lock()
            .unwrap_or_else(|e| e.into_inner());
        let mut out = [0i16; LINK_TX_PER];
        // Nothing set: nothing sent.
        sbx_ft4_tx_stop();
        sbx_ft4_tx_start();
        assert_eq!(sbx_ft4_tx_pending(), 0);
        assert_eq!(unsafe { sbx_ft4_tx_sample(0, out.as_mut_ptr()) }, 0);
        assert_eq!(
            unsafe { sbx_ft4_set_message(c"NOT A MESSAGE AT ALL".as_ptr()) },
            -1
        );
        assert_eq!(unsafe { sbx_ft4_set_message(core::ptr::null()) }, -1);

        assert_eq!(unsafe { sbx_ft4_set_message(c"CQ N0XYZ FN42".as_ptr()) }, 0);
        sbx_ft4_set_offset_hz(1000);
        sbx_ft4_tx_start();
        assert_eq!(sbx_ft4_tx_pending(), 1);
        let mut f = Vec::new();
        while unsafe { sbx_ft4_tx_sample(0, out.as_mut_ptr()) } == 1 {
            f.extend_from_slice(&out);
        }
        assert_eq!(f.len() as u32, ft4::TX_TOTAL_SAMPLES);
        assert_eq!(sbx_ft4_symbols_sent(), ft4::SYMBOLS as c_int);
        // The same samples as the library's modulator.
        let mut m = Modulator::new();
        m.set_offset_hz(1000);
        m.start(&ft4::symbols(&ft8::message::pack("CQ N0XYZ FN42").unwrap()));
        let lib: Vec<i16> = std::iter::from_fn(|| m.next_sample()).collect();
        assert_eq!(f, lib);
        // Stopped partway: nothing more.
        sbx_ft4_tx_start();
        assert_eq!(unsafe { sbx_ft4_tx_sample(0, out.as_mut_ptr()) }, 1);
        sbx_ft4_tx_stop();
        assert_eq!(unsafe { sbx_ft4_tx_sample(0, out.as_mut_ptr()) }, 0);
        assert_eq!(out, [0; LINK_TX_PER]);
        assert_eq!(sbx_ft4_ms_to_cycle(7_000), 500);
        assert_eq!(sbx_ft4_ms_to_cycle(15_000), 0);
    }
}
