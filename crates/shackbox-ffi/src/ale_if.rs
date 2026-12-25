//! C interface for 2G ALE receive (see `include/shackbox_ale.h`).
//!
//! SSB audio (a multiple of 125 Hz: 8000, 12000, 16000 or 24000) is pushed
//! in; the heard-stations list, the counts and the last decoded word are
//! read out. Receive only: nothing here transmits. The receiver's state
//! lives in memory the caller lends (`sbx_ale_work_init`), not a static, so
//! it costs no RAM while the ALE page is closed. Integers and pointers only;
//! one task.

use core::ffi::{c_char, c_int, c_void};
use core::sync::atomic::{AtomicPtr, Ordering};

use crate::work;
use ale::word::WordType;
use ale::Receiver;

/// One heard station (C: `struct sbx_ale_heard`). The call sign is taken
/// separately with `sbx_ale_heard_get`.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxAleHeard {
    /// Word type that carried the address: 2 TO, 5 THIS-IS, 3 THIS-WAS,
    /// 4 FROM (see the SBX_ALE_* defines).
    pub kind: u8,
    /// 1 if the station was sounding (identifying with no call to anyone).
    pub sounding: u8,
    /// 0..=31, higher is a cleaner copy.
    pub quality: u8,
    pub reserved: u8,
    /// Times this address was heard.
    pub count: u16,
    pub reserved2: u16,
    /// Seconds since `rx_init` when last heard.
    pub last_seconds: u32,
}

struct State {
    rx: Option<Receiver>,
}

const TAG: u32 = 0x414C_4530; // "ALE0"

/// The lent work area holding the state, or null.
static WORK: AtomicPtr<c_void> = AtomicPtr::new(core::ptr::null_mut());

/// Bytes of RAM the state takes while the ALE page is open (lent, not
/// static).
pub const RAM_BYTES: usize = work::size::<State>() as usize;

#[inline(never)]
fn st() -> Option<&'static mut State> {
    // SAFETY: WORK is null or the area given to sbx_ale_work_init, the
    // caller's until sbx_ale_work_done (which clears WORK first); one task.
    unsafe { work::get::<State>(WORK.load(Ordering::Acquire), TAG) }
}

/// Bytes `sbx_ale_work_init` needs (any alignment).
#[no_mangle]
pub extern "C" fn sbx_ale_work_size() -> u32 {
    work::size::<State>()
}

/// Lend `mem` (`len` bytes) for the ALE state: no receiver yet (call
/// `sbx_ale_rx_init`). 0; -1 NULL, -2 too small, -3 one is lent already.
///
/// # Safety
/// `mem` is NULL or `len` writable bytes nothing else uses until
/// `sbx_ale_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_ale_work_init(mem: *mut c_void, len: u32) -> c_int {
    if st().is_some() {
        return -3;
    }
    // SAFETY: the caller's memory, as promised.
    let r = unsafe {
        work::place::<State>(mem, len, TAG, |p| {
            use core::ptr::addr_of_mut;
            addr_of_mut!((*p).rx).write(None);
        })
    };
    if r == 0 {
        WORK.store(mem, Ordering::Release);
    }
    r
}

/// Take the ALE work area back: every call after this does nothing until the
/// next `sbx_ale_work_init`.
#[no_mangle]
pub extern "C" fn sbx_ale_work_done() {
    let mem = WORK.swap(core::ptr::null_mut(), Ordering::AcqRel);
    // SAFETY: mem is null or the area given to sbx_ale_work_init.
    unsafe { work::done::<State>(mem, TAG) };
}

/// Start (or restart) the receiver at `rate_hz`. Everything heard so far is
/// forgotten. 0, or -1 for a rate it does not take or no work area lent.
#[no_mangle]
pub extern "C" fn sbx_ale_rx_init(rate_hz: c_int) -> c_int {
    if rate_hz <= 0 {
        return -1;
    }
    let Some(r) = Receiver::new(rate_hz as u32) else {
        return -1;
    };
    let Some(s) = st() else { return -1 };
    s.rx = Some(r);
    0
}

/// Audio in.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_ale_rx_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let Some(State { rx: Some(r) }) = st() else {
        return;
    };
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    r.push(x);
}

/// Flush any open address section (end of a transmission). Done
/// automatically after the signal goes idle.
#[no_mangle]
pub extern "C" fn sbx_ale_flush() {
    if let Some(State { rx: Some(r) }) = st() {
        r.flush();
    }
}

fn rx() -> Option<&'static Receiver> {
    st().and_then(|s| s.rx.as_ref())
}

/// Words decoded since `rx_init`.
#[no_mangle]
pub extern "C" fn sbx_ale_words() -> u32 {
    rx().map_or(0, |r| r.words())
}

/// Soundings seen.
#[no_mangle]
pub extern "C" fn sbx_ale_soundings() -> u32 {
    rx().map_or(0, |r| r.soundings())
}

/// Address sections decoded.
#[no_mangle]
pub extern "C" fn sbx_ale_sections() -> u32 {
    rx().map_or(0, |r| r.sections())
}

/// Seconds of audio processed.
#[no_mangle]
pub extern "C" fn sbx_ale_seconds() -> u32 {
    rx().map_or(0, |r| r.seconds())
}

/// How many stations are in the heard list.
#[no_mangle]
pub extern "C" fn sbx_ale_heard_count() -> c_int {
    rx().map_or(0, |r| r.heard().len() as c_int)
}

/// Copy heard station `i` into `out`, and its call sign (NUL-terminated, cut
/// to `cap - 1`) into `call`. Returns 1, or 0 when there is no such station.
///
/// # Safety
/// `out` points to a `struct sbx_ale_heard`; `call` to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ale_heard_get(
    i: c_int,
    out: *mut SbxAleHeard,
    call: *mut c_char,
    cap: c_int,
) -> c_int {
    if out.is_null() || call.is_null() || cap <= 0 || i < 0 {
        return 0;
    }
    let Some(r) = rx() else { return 0 };
    let list = r.heard();
    let Some(h) = list.get(i as usize) else {
        return 0;
    };
    let name = h.call();
    let n = name.len().min(cap as usize - 1);
    // SAFETY: call points to cap bytes; n + 1 <= cap.
    let o = unsafe { core::slice::from_raw_parts_mut(call as *mut u8, n + 1) };
    o[..n].copy_from_slice(&name[..n]);
    o[n] = 0;
    let rec = SbxAleHeard {
        kind: h.kind.code(),
        sounding: h.sounding as u8,
        quality: h.quality,
        reserved: 0,
        count: h.count,
        reserved2: 0,
        last_seconds: h.last_seconds,
    };
    // SAFETY: out points to a writable record.
    unsafe { *out = rec };
    1
}

/// The most recently decoded word: its type (0..=7, SBX_ALE_*) into `kind`
/// and its three characters into `chars` (3 bytes, printable ASCII).
/// Returns 1, or 0 when nothing has decoded yet.
///
/// # Safety
/// `kind` points to one `int`; `chars` to at least 3 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ale_last_word(kind: *mut c_int, chars: *mut c_char) -> c_int {
    if kind.is_null() || chars.is_null() {
        return 0;
    }
    let Some(w) = rx().and_then(|r| r.last_word()) else {
        return 0;
    };
    // SAFETY: the caller's pointers, as promised.
    unsafe {
        *kind = w.kind.code() as c_int;
        let c = core::slice::from_raw_parts_mut(chars as *mut u8, 3);
        for (dst, &src) in c.iter_mut().zip(w.chars.iter()) {
            *dst = ale::word::printable(src);
        }
    }
    1
}

/// The name of a word type (0..=7), NUL-terminated into `out` (cut to
/// `cap - 1`); returns the length.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ale_type_name(kind: c_int, out: *mut c_char, cap: c_int) -> c_int {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    let name: &[u8] = match WordType::from_code(kind as u8) {
        WordType::Data => b"DATA",
        WordType::Thru => b"THRU",
        WordType::To => b"TO",
        WordType::Twas => b"TWAS",
        WordType::From => b"FROM",
        WordType::Tis => b"TIS",
        WordType::Cmd => b"CMD",
        WordType::Rep => b"REP",
    };
    let n = name.len().min(cap as usize - 1);
    // SAFETY: out points to cap bytes.
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, n + 1) };
    o[..n].copy_from_slice(&name[..n]);
    o[n] = 0;
    n as c_int
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    fn lend() -> Vec<u8> {
        let mut mem = vec![0u8; sbx_ale_work_size() as usize];
        assert_eq!(
            unsafe { sbx_ale_work_init(mem.as_mut_ptr().cast(), mem.len() as u32) },
            0
        );
        mem
    }

    #[test]
    fn with_no_work_area_every_call_does_nothing() {
        let _g = LOCK.lock().unwrap();
        sbx_ale_work_done();
        assert_eq!(sbx_ale_rx_init(12000), -1);
        assert_eq!(sbx_ale_words(), 0);
        assert_eq!(sbx_ale_heard_count(), 0);
        let buf = [0i16; 8];
        unsafe { sbx_ale_rx_push(buf.as_ptr(), 8) };
        // a pure helper still works
        let mut b = [0 as c_char; 8];
        assert_eq!(unsafe { sbx_ale_type_name(2, b.as_mut_ptr(), 8) }, 2);
    }

    #[test]
    fn work_init_refuses_second_small_or_null() {
        let _g = LOCK.lock().unwrap();
        sbx_ale_work_done();
        assert_eq!(
            unsafe { sbx_ale_work_init(core::ptr::null_mut(), 1 << 20) },
            -1
        );
        let need = sbx_ale_work_size();
        let mut small = vec![0u8; (need - 1) as usize];
        assert_eq!(
            unsafe { sbx_ale_work_init(small.as_mut_ptr().cast(), small.len() as u32) },
            -2
        );
        let mut mem = vec![0u8; need as usize];
        assert_eq!(
            unsafe { sbx_ale_work_init(mem.as_mut_ptr().cast(), mem.len() as u32) },
            0
        );
        let mut m2 = vec![0u8; need as usize];
        assert_eq!(
            unsafe { sbx_ale_work_init(m2.as_mut_ptr().cast(), m2.len() as u32) },
            -3
        );
        sbx_ale_work_done();
    }

    /// A whole ALE call as audio (the crate's modulator), decoded through
    /// the C interface.
    fn ale_audio(words: &[(WordType, [u8; 3])], rate: u32) -> Vec<i16> {
        use ale::code::{encode, FREQ_HZ};
        use ale::word::Word;
        let l = (rate / 125) as usize;
        let mut tones: Vec<u8> = (0..24).map(|i| (i % 8) as u8).collect();
        for &(k, c) in words {
            tones.extend_from_slice(&encode(Word::to_bits(k, c)));
        }
        let mut out = Vec::new();
        let mut ph = 0.0f32;
        for &t in &tones {
            let f = FREQ_HZ[t as usize] as f32;
            for _ in 0..l {
                ph += core::f32::consts::TAU * f / rate as f32;
                out.push((9000.0 * ph.sin()) as i16);
            }
        }
        out.extend(core::iter::repeat_n(0i16, l * 70));
        out
    }

    #[test]
    fn a_call_through_the_c_interface() {
        let _g = LOCK.lock().unwrap();
        sbx_ale_work_done();
        let mut _mem = lend();
        assert_eq!(sbx_ale_rx_init(11_025), -1);
        assert_eq!(sbx_ale_rx_init(12000), 0);
        let audio = ale_audio(
            &[
                (WordType::To, *b"W1A"),
                (WordType::Tis, *b"K0B"),
                (WordType::Twas, *b"K0B"),
            ],
            12000,
        );
        unsafe { sbx_ale_rx_push(audio.as_ptr(), audio.len() as c_int) };
        sbx_ale_flush();
        assert!(sbx_ale_words() >= 3);
        let n = sbx_ale_heard_count();
        assert!(n >= 2, "heard {n}");
        let mut found_w1a = false;
        let mut found_k0b = false;
        for i in 0..n {
            let mut rec = SbxAleHeard::default();
            let mut call = [0 as c_char; 16];
            assert_eq!(
                unsafe { sbx_ale_heard_get(i, &mut rec, call.as_mut_ptr(), 16) },
                1
            );
            let s = unsafe { core::ffi::CStr::from_ptr(call.as_ptr()) }
                .to_str()
                .unwrap()
                .to_owned();
            if s == "W1A" {
                found_w1a = true;
                assert_eq!(rec.kind, 2); // TO
            }
            if s == "K0B" {
                found_k0b = true;
            }
        }
        assert!(found_w1a && found_k0b);
        let mut kind = 0;
        let mut chars = [0 as c_char; 3];
        assert_eq!(
            unsafe { sbx_ale_last_word(&mut kind, chars.as_mut_ptr()) },
            1
        );
        // null arguments are safe
        unsafe {
            sbx_ale_rx_push(core::ptr::null(), 10);
            assert_eq!(
                sbx_ale_heard_get(0, core::ptr::null_mut(), chars.as_mut_ptr(), 3),
                0
            );
            assert_eq!(
                sbx_ale_last_word(core::ptr::null_mut(), chars.as_mut_ptr()),
                0
            );
        }
        sbx_ale_work_done(); // release before _mem drops
    }
}
