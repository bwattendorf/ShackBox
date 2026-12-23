//! C interface for IL2P (see `include/shackbox_il2p.h`).
//!
//! Encode: an AX.25 frame (no FCS) into an IL2P packet (sync word to the
//! optional CRC), for a modulator that sends raw bytes MSB first with no
//! NRZI and no bit stuffing (the preamble is the caller's). Receive: line
//! bits, or the NRZI-decoded bits the AFSK demodulator gives, into frames.
//! Nothing here keys a transmitter. Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use il2p::rx::{Event, Levels, Receiver};
use il2p::tx::{encode, TxError};

/// What `sbx_il2p_rx_*bit` found (C: `struct sbx_il2p_event`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxIl2pEvent {
    /// 1: frame; 2: a packet with a good header failed.
    pub kind: u8,
    /// 1: type 1 (translated) header; 0: type 0.
    pub type1: u8,
    /// 1: the packet came upside down.
    pub inverted: u8,
    pub reserved: u8,
    /// Bytes the Reed-Solomon decoders repaired.
    pub corrected: u16,
    /// Frame length without FCS (kind 1).
    pub len: u16,
}

/// Receive counts (C: `struct sbx_il2p_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxIl2pCounts {
    pub syncs: u32,
    pub bad_headers: u32,
    pub frames: u32,
    pub corrected_bytes: u32,
    pub bad_payloads: u32,
    pub bad_crcs: u32,
}

struct State {
    rx: Receiver,
    levels: Levels,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(State {
    rx: Receiver::new(),
    levels: Levels::new(),
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// Encode `frame` (`len` bytes, no FCS) into `out`; `crc` non-zero adds
/// the trailing CRC. Returns the bytes written, or -1 bad arguments, -2
/// too long (over 1023 payload bytes), -3 too short, -4 `out` too small.
///
/// # Safety
/// `frame` points to `len` bytes and `out` to `out_size` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_il2p_encode(
    frame: *const u8,
    len: c_int,
    crc: c_int,
    out: *mut u8,
    out_size: c_int,
) -> c_int {
    if frame.is_null() || out.is_null() || len <= 0 || out_size <= 0 {
        return -1;
    }
    let f = unsafe { core::slice::from_raw_parts(frame, len as usize) };
    let o = unsafe { core::slice::from_raw_parts_mut(out, out_size as usize) };
    match encode(f, crc != 0, o) {
        Ok(e) => e.len as c_int,
        Err(TxError::TooLong) => -2,
        Err(TxError::TooShort) => -3,
        Err(TxError::OutTooSmall) => -4,
    }
}

/// Start (or restart) the receiver. `trailing_crc` non-zero expects the
/// CRC after each packet; `sync_errors` is the sync bits allowed wrong
/// (0..3; below 0 for the default, 1).
#[no_mangle]
pub extern "C" fn sbx_il2p_rx_init(trailing_crc: c_int, sync_errors: c_int) {
    let s = st();
    s.rx = Receiver::new();
    s.levels = Levels::new();
    s.rx.set_trailing_crc(trailing_crc != 0);
    if sync_errors >= 0 {
        s.rx.set_sync_errors(sync_errors as u32);
    }
}

fn report(e: Option<Event>, ev: *mut SbxIl2pEvent) -> c_int {
    let out = match e {
        None => return 0,
        Some(Event::Frame {
            len,
            corrected,
            type1,
            inverted,
        }) => SbxIl2pEvent {
            kind: 1,
            type1: type1 as u8,
            inverted: inverted as u8,
            corrected,
            len: len as u16,
            ..Default::default()
        },
        Some(Event::Failed) => SbxIl2pEvent {
            kind: 2,
            ..Default::default()
        },
    };
    if !ev.is_null() {
        // SAFETY: the caller passes NULL or a valid event.
        unsafe { *ev = out };
    }
    out.kind as c_int
}

/// One line bit (1 = mark tone / positive deviation). Returns 0, or the
/// event's kind with the details in `*ev` if not NULL.
///
/// # Safety
/// `ev` is NULL or points to a `struct sbx_il2p_event`.
#[no_mangle]
pub unsafe extern "C" fn sbx_il2p_rx_bit(bit: c_int, ev: *mut SbxIl2pEvent) -> c_int {
    report(st().rx.push((bit != 0) as u8), ev)
}

/// One NRZI-decoded bit (1 = no tone change), as the AX.25 AFSK
/// demodulator gives; turned back into line bits here.
///
/// # Safety
/// `ev` is NULL or points to a `struct sbx_il2p_event`.
#[no_mangle]
pub unsafe extern "C" fn sbx_il2p_rx_nrzi_bit(bit: c_int, ev: *mut SbxIl2pEvent) -> c_int {
    let s = st();
    let line = s.levels.push((bit != 0) as u8);
    report(s.rx.push(line), ev)
}

/// Copy the last frame (kind 1) into `buf`; returns the bytes copied.
/// Read it before feeding more bits.
///
/// # Safety
/// `buf` points to `size` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_il2p_rx_frame(buf: *mut u8, len: c_int, size: c_int) -> c_int {
    if buf.is_null() || len <= 0 || size <= 0 {
        return 0;
    }
    let f = st().rx.frame();
    let n = (len as usize).min(size as usize).min(f.len());
    let b = unsafe { core::slice::from_raw_parts_mut(buf, n) };
    b.copy_from_slice(&f[..n]);
    n as c_int
}

/// Receive counts since `sbx_il2p_rx_init`.
///
/// # Safety
/// `c` is NULL or points to a `struct sbx_il2p_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_il2p_counts(c: *mut SbxIl2pCounts) {
    if c.is_null() {
        return;
    }
    let k = st().rx.counts();
    unsafe {
        *c = SbxIl2pCounts {
            syncs: k.syncs,
            bad_headers: k.bad_headers,
            frames: k.frames,
            corrected_bytes: k.corrected_bytes,
            bad_payloads: k.bad_payloads,
            bad_crcs: k.bad_crcs,
        }
    };
}

// -- Transmit: library only. IL2P bytes through Bell 202 AFSK (MSB
// first, no NRZI, 0x55 around) as frequency samples at 24 kHz, Q15 of
// 4000 Hz. Nothing keys a radio; a firmware hook must ask through
// tx_guard and stays locked until Bruce's bench check.

/// Bytes `sbx_il2p_tx_init` needs (8-byte aligned).
#[no_mangle]
pub extern "C" fn sbx_il2p_tx_bytes() -> u32 {
    crate::line_tx::bytes()
}

/// Build a modulator in `mem`: `dev_hz` peak deviation (500..3500),
/// `pre` and `post` 0x55 bytes (1..240). 1 done, 0 refused.
///
/// # Safety
/// `mem` must be null or point to `bytes` writable bytes kept for the
/// handle's use.
#[no_mangle]
pub unsafe extern "C" fn sbx_il2p_tx_init(
    mem: *mut core::ffi::c_void,
    bytes: u32,
    dev_hz: c_int,
    pre: c_int,
    post: c_int,
) -> c_int {
    // SAFETY: per the header.
    unsafe {
        crate::line_tx::init(
            aprs::afsk_line::Framing::Il2p,
            mem,
            bytes,
            dev_hz,
            pre,
            post,
        )
    }
}

/// Encode `frame` (`len` bytes, no FCS; `crc` non-zero adds the trailing
/// CRC) straight into the modulator and queue it. The packet's bytes, or
/// as sbx_il2p_encode's errors, or -5 busy / bad handle.
///
/// # Safety
/// `frame` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_il2p_tx_send(
    h: *mut core::ffi::c_void,
    frame: *const u8,
    len: c_int,
    crc: c_int,
) -> c_int {
    let Some(m) = crate::line_tx::get(aprs::afsk_line::Framing::Il2p, h) else {
        return -5;
    };
    if m.busy() {
        return -5;
    }
    if frame.is_null() || len <= 0 {
        return -1;
    }
    // SAFETY: the caller's frame, `len` bytes.
    let f = unsafe { core::slice::from_raw_parts(frame, len as usize) };
    let mut res = -1;
    let _ = m.load_with(|buf| match encode(f, crc != 0, buf) {
        Ok(e) => {
            res = c_int::try_from(e.len).unwrap_or(-2);
            Some(e.len)
        }
        Err(TxError::TooLong) => {
            res = -2;
            None
        }
        Err(TxError::TooShort) => {
            res = -3;
            None
        }
        Err(TxError::OutTooSmall) => {
            res = -4;
            None
        }
    });
    res
}

/// Up to `n` frequency samples into `out`; the count, fewer only at the
/// end (0 idle or bad handle).
///
/// # Safety
/// `out` has room for `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_il2p_tx_read(
    h: *mut core::ffi::c_void,
    out: *mut i16,
    n: c_int,
) -> c_int {
    // SAFETY: per the header.
    unsafe { crate::line_tx::read(aprs::afsk_line::Framing::Il2p, h, out, n) }
}

/// 1 while a packet is queued or going out.
#[no_mangle]
pub extern "C" fn sbx_il2p_tx_busy(h: *mut core::ffi::c_void) -> c_int {
    crate::line_tx::busy(aprs::afsk_line::Framing::Il2p, h)
}

/// Drop what is left.
#[no_mangle]
pub extern "C" fn sbx_il2p_tx_abort(h: *mut core::ffi::c_void) {
    crate::line_tx::abort(aprs::afsk_line::Framing::Il2p, h);
}

#[cfg(test)]
mod tests {
    use super::*;

    // The specification's AX.25 I-frame example (typed from it).
    const I_FRAME: [u8; 25] = [
        0x96, 0x82, 0x64, 0x88, 0x8A, 0xAE, 0xE4, 0x96, 0x96, 0x68, 0x90, 0x8A, 0x94, 0x65, 0xB8,
        0xCF, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38,
    ];

    // One test only: the receiver is a single static.
    #[test]
    fn encode_and_receive_through_the_c_interface() {
        let mut out = [0u8; 128];
        let n = unsafe { sbx_il2p_encode(I_FRAME.as_ptr(), 25, 1, out.as_mut_ptr(), 128) };
        assert_eq!(n, 3 + 15 + 9 + 16 + 4);
        assert_eq!(out[..5], [0xF1, 0x5E, 0x48, 0x26, 0x13]);
        assert_eq!(
            unsafe { sbx_il2p_encode(I_FRAME.as_ptr(), 10, 1, out.as_mut_ptr(), 128) },
            -3
        );
        assert_eq!(
            unsafe { sbx_il2p_encode(I_FRAME.as_ptr(), 25, 1, out.as_mut_ptr(), 40) },
            -4
        );

        // Line bits with three bad payload bytes: repaired.
        sbx_il2p_rx_init(1, -1);
        let mut bad = out;
        for p in [20usize, 25, 30] {
            bad[p] ^= 0x81;
        }
        let mut got = None;
        for &b in [0x55u8; 4].iter().chain(&bad[..n as usize]) {
            for i in (0..8).rev() {
                let mut ev = SbxIl2pEvent::default();
                if unsafe { sbx_il2p_rx_bit(((b >> i) & 1) as c_int, &mut ev) } != 0 {
                    got = Some(ev);
                    let mut f = [0u8; 64];
                    assert_eq!(
                        unsafe { sbx_il2p_rx_frame(f.as_mut_ptr(), ev.len as c_int, 64) },
                        25
                    );
                    assert_eq!(f[..25], I_FRAME);
                }
            }
        }
        let ev = got.unwrap();
        assert_eq!(
            (ev.kind, ev.type1, ev.inverted, ev.corrected, ev.len),
            (1, 1, 0, 3, 25)
        );

        // The same packet as NRZI-decoded bits (1 = no change).
        let mut last = 0u8;
        let mut kinds = 0;
        for &b in [0x55u8; 4].iter().chain(&out[..n as usize]) {
            for i in (0..8).rev() {
                let line = (b >> i) & 1;
                let nrzi = (line == last) as c_int;
                last = line;
                if unsafe { sbx_il2p_rx_nrzi_bit(nrzi, core::ptr::null_mut()) } == 1 {
                    kinds += 1;
                }
            }
        }
        assert_eq!(kinds, 1);
        let mut c = SbxIl2pCounts::default();
        unsafe { sbx_il2p_counts(&mut c) };
        assert_eq!((c.frames, c.corrected_bytes), (2, 3));
    }
}
