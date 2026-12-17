//! C interface for FX.25 (see `include/shackbox_fx25.h`).
//!
//! Encode: an AX.25 frame (no FCS) into the correlation tag and the
//! codeblock, for a modulator that sends raw bytes LSB first with NRZI
//! (preamble and postamble flags are the caller's). Receive: the data bits
//! the AFSK demodulator gives (after NRZI), into frames from a plain AX.25
//! receiver and an FX.25 receiver running side by side, each frame given
//! once. Nothing here keys a transmitter. Integers and pointers only; one
//! task.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use fx25::rx::{Combined, CombinedEvent};
use fx25::tx::{encode, max_frame, TxError};

/// What `sbx_fx25_rx_bit` found (C: `struct sbx_fx25_event`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxFx25Event {
    /// 1: plain AX.25 frame; 2: FX.25 frame; 3: FX.25 block failed.
    pub kind: u8,
    /// FX.25 tag number (kinds 2 and 3).
    pub tag: u8,
    /// Bytes the Reed-Solomon decoder corrected (kind 2).
    pub corrected: u8,
    pub reserved: u8,
    /// Frame length without FCS (kinds 1 and 2).
    pub len: u16,
    pub reserved2: u16,
}

/// FX.25 receive counts (C: `struct sbx_fx25_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxFx25Counts {
    pub tags: u32,
    pub frames: u32,
    pub corrected_bytes: u32,
    pub uncorrectable: u32,
    pub no_frame: u32,
}

struct Global(UnsafeCell<Combined>);
// One task only.
unsafe impl Sync for Global {}

static RX: Global = Global(UnsafeCell::new(Combined::new()));

fn rx() -> &'static mut Combined {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *RX.0.get() }
}

/// Encode `frame` (`len` bytes, no FCS) with `check` (16, 32 or 64) check
/// bytes into `out`. Returns the bytes written (8 tag bytes, then the
/// codeblock), or -1 bad arguments / check count, -2 too long, -3 too
/// short, -4 `out` too small.
///
/// # Safety
/// `frame` points to `len` bytes and `out` to `out_size` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fx25_encode(
    frame: *const u8,
    len: c_int,
    check: c_int,
    out: *mut u8,
    out_size: c_int,
) -> c_int {
    if frame.is_null() || out.is_null() || len <= 0 || out_size <= 0 || check <= 0 {
        return -1;
    }
    let f = unsafe { core::slice::from_raw_parts(frame, len as usize) };
    let o = unsafe { core::slice::from_raw_parts_mut(out, out_size as usize) };
    match encode(f, check as usize, o) {
        Ok(e) => e.len as c_int,
        Err(TxError::BadCheck) => -1,
        Err(TxError::TooLong) => -2,
        Err(TxError::TooShort) => -3,
        Err(TxError::OutTooSmall) => -4,
    }
}

/// The longest frame (no FCS) that always fits with `check` check bytes;
/// 0 for a check count FX.25 does not have.
#[no_mangle]
pub extern "C" fn sbx_fx25_max_frame(check: c_int) -> c_int {
    if check <= 0 {
        return 0;
    }
    max_frame(check as usize) as c_int
}

/// Start (or restart) the receiver; `tag_errors` is the number of tag
/// bits allowed wrong (0..12; below 0 means the default, 8).
#[no_mangle]
pub extern "C" fn sbx_fx25_rx_init(tag_errors: c_int) {
    let r = rx();
    *r = Combined::new();
    if tag_errors >= 0 {
        r.fx25().set_tag_errors(tag_errors as u32);
    }
}

/// One received data bit (after NRZI). Returns 0 when nothing was found,
/// else the event's kind, with the details in `*ev` if not NULL.
///
/// # Safety
/// `ev` is NULL or points to a `struct sbx_fx25_event`.
#[no_mangle]
pub unsafe extern "C" fn sbx_fx25_rx_bit(bit: c_int, ev: *mut SbxFx25Event) -> c_int {
    let Some(e) = rx().push((bit != 0) as u8) else {
        return 0;
    };
    let out = match e {
        CombinedEvent::Plain { len } => SbxFx25Event {
            kind: 1,
            len: len as u16,
            ..Default::default()
        },
        CombinedEvent::Fx25 {
            len,
            corrected,
            tag,
        } => SbxFx25Event {
            kind: 2,
            tag,
            corrected,
            len: len as u16,
            ..Default::default()
        },
        CombinedEvent::Fx25Failed { tag } => SbxFx25Event {
            kind: 3,
            tag,
            ..Default::default()
        },
    };
    if !ev.is_null() {
        unsafe { *ev = out };
    }
    out.kind as c_int
}

/// Copy the last frame (kinds 1 and 2) into `buf`; returns the bytes
/// copied (cut to `size`).
///
/// # Safety
/// `buf` points to `size` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fx25_rx_frame(buf: *mut u8, len: c_int, size: c_int) -> c_int {
    if buf.is_null() || len <= 0 || size <= 0 {
        return 0;
    }
    let f = rx().frame();
    let n = (len as usize).min(size as usize).min(f.len());
    let b = unsafe { core::slice::from_raw_parts_mut(buf, n) };
    b.copy_from_slice(&f[..n]);
    n as c_int
}

/// The FX.25 receive counts since `sbx_fx25_rx_init`.
///
/// # Safety
/// `c` is NULL or points to a `struct sbx_fx25_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_fx25_counts(c: *mut SbxFx25Counts) {
    if c.is_null() {
        return;
    }
    let k = rx().fx25().counts();
    unsafe {
        *c = SbxFx25Counts {
            tags: k.tags,
            frames: k.frames,
            corrected_bytes: k.corrected_bytes,
            uncorrectable: k.uncorrectable,
            no_frame: k.no_frame,
        }
    };
}

#[cfg(test)]
mod tests {
    use super::*;

    fn frame() -> [u8; 40] {
        let mut f = [0u8; 40];
        // Addresses: "APZ705" / "W1BAW 9", shifted left one bit.
        for (i, c) in b"APZ705W1BAW ".iter().enumerate() {
            f[i + (i >= 6) as usize] = c << 1;
        }
        f[6] = 0x60;
        f[13] = 0x61 | (9 << 1);
        f[14] = 0x03;
        f[15] = 0xF0;
        for (i, b) in f.iter_mut().enumerate().skip(16) {
            *b = b'a' + (i % 26) as u8;
        }
        f
    }

    fn feed(bytes: &[u8]) -> ([SbxFx25Event; 4], usize) {
        let mut evs = [SbxFx25Event::default(); 4];
        let mut n = 0;
        let flags = [0x7Eu8; 4];
        for &b in flags.iter().chain(bytes).chain(flags.iter()) {
            for i in 0..8 {
                let mut ev = SbxFx25Event::default();
                let k = unsafe { sbx_fx25_rx_bit(((b >> i) & 1) as c_int, &mut ev) };
                if k != 0 && n < 4 {
                    assert_eq!(k, ev.kind as c_int);
                    evs[n] = ev;
                    n += 1;
                }
            }
        }
        (evs, n)
    }

    // One test only: the receiver is a single static.
    #[test]
    fn encode_and_receive_through_the_c_interface() {
        let f = frame();
        let mut out = [0u8; 300];
        let n = unsafe { sbx_fx25_encode(f.as_ptr(), 40, 16, out.as_mut_ptr(), 300) };
        assert_eq!(n, 8 + 80);
        assert_eq!(
            unsafe { sbx_fx25_encode(f.as_ptr(), 40, 12, out.as_mut_ptr(), 300) },
            -1
        );
        assert_eq!(
            unsafe { sbx_fx25_encode(f.as_ptr(), 40, 16, out.as_mut_ptr(), 50) },
            -4
        );
        assert_eq!(
            unsafe { sbx_fx25_encode(f.as_ptr(), 10, 16, out.as_mut_ptr(), 300) },
            -3
        );
        assert!(sbx_fx25_max_frame(16) > 150);
        assert_eq!(sbx_fx25_max_frame(10), 0);

        // Clean: the plain receiver gives it, once.
        sbx_fx25_rx_init(-1);
        let (evs, k) = feed(&out[..n as usize]);
        assert_eq!(k, 1);
        assert_eq!(evs[0].kind, 1);
        assert_eq!(evs[0].len, 40);
        let mut got = [0u8; 64];
        assert_eq!(unsafe { sbx_fx25_rx_frame(got.as_mut_ptr(), 40, 64) }, 40);
        assert_eq!(got[..40], f);

        // Damaged inside the frame: only FX.25 gets it.
        let mut bad = out;
        for p in [12usize, 20, 30, 40, 50, 60] {
            bad[p] ^= 0xA5;
        }
        let (evs, k) = feed(&bad[..n as usize]);
        assert_eq!(k, 1);
        assert_eq!((evs[0].kind, evs[0].tag, evs[0].corrected), (2, 3, 6));
        got.fill(0);
        assert_eq!(unsafe { sbx_fx25_rx_frame(got.as_mut_ptr(), 40, 64) }, 40);
        assert_eq!(got[..40], f);

        // Too many: reported failed.
        for p in [13usize, 21, 31] {
            bad[p] ^= 0x3C;
        }
        let (evs, k) = feed(&bad[..n as usize]);
        assert_eq!(k, 1);
        assert_eq!((evs[0].kind, evs[0].tag), (3, 3));

        let mut c = SbxFx25Counts::default();
        unsafe { sbx_fx25_counts(&mut c) };
        assert_eq!(c.tags, 3);
        assert_eq!(c.frames, 2);
        assert_eq!(c.corrected_bytes, 6);
        assert_eq!(c.uncorrectable, 1);
    }
}
