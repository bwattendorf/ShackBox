//! C interface for POCSAG paging receive (see `include/shackbox_pocsag.h`).
//!
//! FM discriminator samples are pushed in to one receiver per bit rate
//! (one, or all three side by side); pages wait in each receiver's queue
//! and are read as a flat struct. Receive only. Integers and pointers
//! only; one task.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use pocsag::{Kind, Receiver};

/// Longest text (C: `SBX_POCSAG_TEXT`), NUL included.
pub const TEXT: usize = pocsag::proto::MAX_TEXT + 1;

/// One page (C: `struct sbx_pocsag_msg`).
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct SbxPocsagMsg {
    pub ric: u32,
    pub function: i32,
    /// 0 tone only, 1 numeric, 2 alphanumeric.
    pub kind: i32,
    pub baud: i32,
    pub bad_codewords: i32,
    pub fixed_bits: i32,
    pub len: i32,
    pub text: [u8; TEXT],
}

/// Counts over all receivers (C: `struct sbx_pocsag_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxPocsagCounts {
    pub batches: u32,
    pub codewords: u32,
    pub bad_codewords: u32,
    pub messages: u32,
    pub dropped: u32,
}

const BAUDS: [u32; 3] = [512, 1200, 2400];

struct Global(UnsafeCell<[Option<Receiver>; 3]>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new([None, None, None]));

fn st() -> &'static mut [Option<Receiver>; 3] {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// Start receiving discriminator samples at `rate_hz` for POCSAG at
/// `baud` (512, 1200 or 2400), or 0 for all three side by side. Each bit
/// rate needs 8 to 100 samples a bit (24000 Hz suits all three). 0, or
/// -1 if refused (nothing changed).
#[no_mangle]
pub extern "C" fn sbx_pocsag_init(rate_hz: c_int, baud: c_int) -> c_int {
    let Ok(rate) = u32::try_from(rate_hz) else {
        return -1;
    };
    let mut new: [Option<Receiver>; 3] = [None, None, None];
    for (slot, &b) in new.iter_mut().zip(BAUDS.iter()) {
        if baud == 0 || baud == b as c_int {
            match Receiver::new(rate, b) {
                Some(r) => *slot = Some(r),
                None => return -1,
            }
        }
    }
    if new.iter().all(|r| r.is_none()) {
        return -1;
    }
    *st() = new;
    0
}

/// Discriminator samples in (signed 16-bit, any scale, either polarity).
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_pocsag_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    for r in st().iter_mut().flatten() {
        r.push(x);
    }
}

/// The transmission ended (squelch closed): finish pages in progress.
#[no_mangle]
pub extern "C" fn sbx_pocsag_flush() {
    for r in st().iter_mut().flatten() {
        r.flush();
    }
}

/// Take the oldest waiting page (lowest bit rate first): 1 if one was
/// read into `out`, 0 if none waits. The text is NUL-terminated ASCII
/// (non-printable characters as '.').
///
/// # Safety
/// `out` points to one `struct sbx_pocsag_msg`.
#[no_mangle]
pub unsafe extern "C" fn sbx_pocsag_read(out: *mut SbxPocsagMsg) -> c_int {
    if out.is_null() {
        return 0;
    }
    for (r, &b) in st().iter_mut().zip(BAUDS.iter()) {
        let Some(m) = r.as_mut().and_then(|r| r.read()) else {
            continue;
        };
        let mut o = SbxPocsagMsg {
            ric: m.ric,
            function: m.function as i32,
            kind: match m.kind {
                Kind::Tone => 0,
                Kind::Numeric => 1,
                Kind::Alpha => 2,
            },
            baud: b as i32,
            bad_codewords: m.bad_codewords as i32,
            fixed_bits: m.fixed_bits as i32,
            len: 0,
            text: [0; TEXT],
        };
        let t = m.text();
        let n = t.len().min(TEXT - 1);
        for (d, s) in o.text.iter_mut().zip(t.iter()).take(n) {
            *d = *s;
        }
        o.len = n as i32;
        unsafe { *out = o };
        return 1;
    }
    0
}

/// Counts over all receivers (zero before `init`).
///
/// # Safety
/// `out` points to one `struct sbx_pocsag_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_pocsag_counts(out: *mut SbxPocsagCounts) {
    if out.is_null() {
        return;
    }
    let mut v = SbxPocsagCounts::default();
    for r in st().iter().flatten() {
        let c = r.decoder().counts();
        v.batches = v.batches.wrapping_add(c.batches);
        v.codewords = v.codewords.wrapping_add(c.codewords);
        v.bad_codewords = v.bad_codewords.wrapping_add(c.bad_codewords);
        v.messages = v.messages.wrapping_add(c.messages);
        v.dropped = v.dropped.wrapping_add(c.dropped);
    }
    unsafe { *out = v };
}
