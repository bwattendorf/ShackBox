//! C interface for the SELCAL decoder (see `include/shackbox_selcal.h`).
//!
//! AM receive audio is pushed in; each decoded four-character code waits
//! in a small queue until taken, with a flag for the one code the
//! operator set as the alert target. Receive only: nothing here
//! transmits or keys a radio. Integers and pointers only (no float by
//! value); one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use selcal::{Alphabet, Decode, Decoder, CODE_LEN};

const QUEUE: usize = 8;

/// A decoded code (C: `struct sbx_selcal_code`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxSelcalCode {
    /// The four designation characters then a NUL.
    pub code: [u8; CODE_LEN + 1],
    /// The four tone indices into the alphabet, same order as `code`.
    pub tones: [u8; CODE_LEN],
    /// 1 if this code equals the alert target, else 0.
    pub is_target: u8,
    pub reserved: u8,
    /// Counts codes since `sbx_selcal_init`.
    pub seq: u32,
}

/// Counts for a status display (C: `struct sbx_selcal_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxSelcalCounts {
    pub pulses: u32,
    pub codes: u32,
    pub targets: u32,
    pub lost: u32,
}

const EMPTY: SbxSelcalCode = SbxSelcalCode {
    code: [0; CODE_LEN + 1],
    tones: [0; CODE_LEN],
    is_target: 0,
    reserved: 0,
    seq: 0,
};

struct Queue {
    items: [SbxSelcalCode; QUEUE],
    head: usize,
    len: usize,
    seq: u32,
    lost: u32,
}

impl Queue {
    fn put(&mut self, d: &Decode) {
        if self.len == QUEUE {
            self.head = (self.head + 1) % QUEUE;
            self.len -= 1;
            self.lost = self.lost.wrapping_add(1);
        }
        let i = (self.head + self.len) % QUEUE;
        self.seq = self.seq.wrapping_add(1);
        if let Some(slot) = self.items.get_mut(i) {
            let mut code = [0u8; CODE_LEN + 1];
            code[..CODE_LEN].copy_from_slice(&d.code);
            *slot = SbxSelcalCode {
                code,
                tones: d.tones,
                is_target: d.is_target as u8,
                reserved: 0,
                seq: self.seq,
            };
            self.len += 1;
        }
    }
}

struct State {
    dec: Option<Decoder>,
    q: Queue,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(State {
    dec: None,
    q: Queue {
        items: [EMPTY; QUEUE],
        head: 0,
        len: 0,
        seq: 0,
        lost: 0,
    },
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// Start (or restart) the decoder. `tones` is 16 for SELCAL-16 or 32 for
/// SELCAL-32; `rate_hz` is the audio rate (4000..96000, 12000 for the
/// firmware feed). Everything, including the target, is forgotten.
/// Returns 0, or -1 for a bad alphabet or rate.
#[no_mangle]
pub extern "C" fn sbx_selcal_init(tones: c_int, rate_hz: c_int) -> c_int {
    let alpha = match tones {
        16 => Alphabet::Tones16,
        32 => Alphabet::Tones32,
        _ => return -1,
    };
    if rate_hz <= 0 {
        return -1;
    }
    let Some(d) = Decoder::new(alpha, rate_hz as u32) else {
        return -1;
    };
    let s = st();
    s.dec = Some(d);
    s.q.head = 0;
    s.q.len = 0;
    s.q.seq = 0;
    s.q.lost = 0;
    0
}

/// Set the alert target to the four characters at `code` (not
/// NUL-terminated; exactly four read), or clear it when `code` is NULL.
/// Returns 0, or -1 if the decoder is not started or a character is not a
/// tone of the current alphabet.
///
/// # Safety
/// When not NULL, `code` points to at least four bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_selcal_set_target(code: *const c_char) -> c_int {
    let s = st();
    let Some(d) = s.dec.as_mut() else { return -1 };
    if code.is_null() {
        d.set_target(None);
        return 0;
    }
    let bytes = unsafe { core::slice::from_raw_parts(code as *const u8, CODE_LEN) };
    let alpha = d.alphabet();
    let mut t = [0u8; CODE_LEN];
    for (o, &c) in t.iter_mut().zip(bytes.iter()) {
        // Accept a lower-case letter as its upper-case designation.
        let c = if c.is_ascii_lowercase() { c - 32 } else { c };
        if alpha.index_of(c).is_none() {
            return -1;
        }
        *o = c;
    }
    d.set_target(Some(t));
    0
}

/// AM audio in.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_selcal_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let State { dec, q } = st();
    let Some(d) = dec.as_mut() else { return };
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    d.push(x, &mut |dec| q.put(dec));
}

/// Give a code whose second pulse has reached length but has not yet
/// ended in silence (useful at the end of a recording).
#[no_mangle]
pub extern "C" fn sbx_selcal_flush() {
    let State { dec, q } = st();
    if let Some(d) = dec.as_mut() {
        d.flush(&mut |dec| q.put(dec));
    }
}

/// The counts since `sbx_selcal_init`.
///
/// # Safety
/// `out` points to a `struct sbx_selcal_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_selcal_counts(out: *mut SbxSelcalCounts) {
    if out.is_null() {
        return;
    }
    let s = st();
    let mut c = SbxSelcalCounts {
        lost: s.q.lost,
        ..Default::default()
    };
    if let Some(d) = s.dec.as_ref() {
        let t = d.stats();
        c.pulses = t.pulses;
        c.codes = t.codes;
        c.targets = t.targets;
    }
    unsafe { *out = c };
}

/// The oldest waiting code into `out`. Returns 1, or 0 when none waits.
/// Each code is given once.
///
/// # Safety
/// `out` points to a `struct sbx_selcal_code`.
#[no_mangle]
pub unsafe extern "C" fn sbx_selcal_take(out: *mut SbxSelcalCode) -> c_int {
    if out.is_null() {
        return 0;
    }
    let q = &mut st().q;
    if q.len == 0 {
        return 0;
    }
    let i = q.head;
    q.head = (q.head + 1) % QUEUE;
    q.len -= 1;
    let Some(item) = q.items.get(i) else {
        return 0;
    };
    unsafe { *out = *item };
    1
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::f64::consts::PI;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    // A small SELCAL transmitter for the C side (equal to the crate's own
    // test generator); receive only, nothing keys a radio.
    fn tones_of(alpha: Alphabet, ch: u8) -> f64 {
        alpha.freq_hz(alpha.index_of(ch).unwrap()).unwrap() as f64
    }

    fn pulse(out: &mut Vec<i16>, f1: f64, f2: f64, secs: f64, rate: u32) {
        let n = (secs * rate as f64) as usize;
        let base = out.len();
        for k in 0..n {
            let t = (base + k) as f64 / rate as f64;
            let s = 6000.0 * ((2.0 * PI * f1 * t).sin() + (2.0 * PI * f2 * t).sin());
            out.push(s as i16);
        }
    }

    fn silence(out: &mut Vec<i16>, secs: f64, rate: u32) {
        out.extend(core::iter::repeat_n(0i16, (secs * rate as f64) as usize));
    }

    fn tx(alpha: Alphabet, code: &[u8; 4], rate: u32) -> Vec<i16> {
        let f: Vec<f64> = code.iter().map(|&c| tones_of(alpha, c)).collect();
        let mut out = Vec::new();
        silence(&mut out, 0.3, rate);
        pulse(&mut out, f[0], f[1], 1.0, rate);
        silence(&mut out, 0.2, rate);
        pulse(&mut out, f[2], f[3], 1.0, rate);
        silence(&mut out, 0.3, rate);
        out
    }

    #[test]
    fn codes_through_the_c_interface() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_selcal_init(12, 12_000), -1, "only 16 or 32");
        assert_eq!(sbx_selcal_init(16, 2000), -1, "bad rate");
        assert_eq!(sbx_selcal_init(16, 12_000), 0);
        // Set the alert on the second code, lower case accepted.
        assert_eq!(unsafe { sbx_selcal_set_target(b"jkps".as_ptr().cast()) }, 0);

        let mut a = tx(Alphabet::Tones16, b"ABCD", 12_000);
        a.extend(tx(Alphabet::Tones16, b"JKPS", 12_000));
        for c in a.chunks(160) {
            unsafe { sbx_selcal_push(c.as_ptr(), c.len() as c_int) };
        }

        let mut out = SbxSelcalCode::default();
        assert_eq!(unsafe { sbx_selcal_take(&mut out) }, 1);
        assert_eq!(&out.code, b"ABCD\0");
        assert_eq!(out.tones, [0, 1, 2, 3]);
        assert_eq!((out.is_target, out.seq), (0, 1));

        assert_eq!(unsafe { sbx_selcal_take(&mut out) }, 1);
        assert_eq!(&out.code, b"JKPS\0");
        assert_eq!((out.is_target, out.seq), (1, 2), "the target alerts");

        assert_eq!(unsafe { sbx_selcal_take(&mut out) }, 0, "queue empty");

        let mut c = SbxSelcalCounts::default();
        unsafe { sbx_selcal_counts(&mut c) };
        assert_eq!((c.codes, c.targets, c.pulses, c.lost), (2, 1, 4, 0));
    }

    #[test]
    fn target_rejects_an_out_of_alphabet_char_and_null_is_safe() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_selcal_init(16, 12_000), 0);
        // 'T' is a 32-set tone, not in the 16-set.
        assert_eq!(
            unsafe { sbx_selcal_set_target(b"TUVW".as_ptr().cast()) },
            -1
        );
        assert_eq!(
            unsafe { sbx_selcal_set_target(core::ptr::null()) },
            0,
            "clear"
        );
        unsafe {
            sbx_selcal_push(core::ptr::null(), 10);
            assert_eq!(sbx_selcal_take(core::ptr::null_mut()), 0);
            sbx_selcal_counts(core::ptr::null_mut());
        }
    }

    #[test]
    fn queue_overflow_counts_lost() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(sbx_selcal_init(32, 12_000), 0);
        // Ten codes, nobody taking them: the queue holds eight.
        for _ in 0..10 {
            let a = tx(Alphabet::Tones32, b"AT19", 12_000);
            for c in a.chunks(200) {
                unsafe { sbx_selcal_push(c.as_ptr(), c.len() as c_int) };
            }
        }
        let mut c = SbxSelcalCounts::default();
        unsafe { sbx_selcal_counts(&mut c) };
        assert_eq!(c.codes, 10);
        assert_eq!(c.lost, 2);
    }

    #[test]
    fn struct_layout_matches_the_header() {
        assert_eq!(core::mem::size_of::<SbxSelcalCode>(), 16);
        assert_eq!(core::mem::offset_of!(SbxSelcalCode, tones), 5);
        assert_eq!(core::mem::offset_of!(SbxSelcalCode, is_target), 9);
        assert_eq!(core::mem::offset_of!(SbxSelcalCode, seq), 12);
        assert_eq!(core::mem::size_of::<SbxSelcalCounts>(), 16);
    }
}
