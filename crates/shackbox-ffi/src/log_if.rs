//! C interface for the logbook (see `include/shackbox_log.h`).
//!
//! The log lives in RAM (256 contacts). `sbx_log_record` formats one contact
//! as an ADIF record and `sbx_log_load` reads an ADIF file back. The radio's
//! on-card QSO log today is `\SHACKBOX\LOGS\APPLOG.ADI`, which `apps_card_poll`
//! (`app/apps.c`) appends to from the records card apps hand back through the
//! kit; these calls are not wired into that card path. Integers and pointers
//! only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use logbook::{adif, Log, Qso, Reject};

const CAPACITY: usize = 256;

struct Inner {
    log: Log<CAPACITY>,
    my_call: [u8; 13],
    my_call_len: usize,
}

struct Global(UnsafeCell<Inner>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(Inner {
    log: Log::new(),
    my_call: [0; 13],
    my_call_len: 0,
}));

fn st() -> &'static mut Inner {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

unsafe fn text<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        &[]
    } else {
        unsafe { CStr::from_ptr(p) }.to_bytes()
    }
}

fn code(r: Reject) -> c_int {
    match r {
        Reject::BadCall => -1,
        Reject::BadDate => -2,
        Reject::BadTime => -3,
        Reject::NoMode => -4,
        Reject::Full => -5,
    }
}

/// Our call, written into every record. Up to 13 characters.
///
/// # Safety
/// `call` is NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_log_set_call(call: *const c_char) {
    let s = st();
    let c = unsafe { text(call) };
    let n = c.len().min(s.my_call.len());
    s.my_call[..n].copy_from_slice(&c[..n]);
    s.my_call_len = n;
}

/// Forget every contact (the file on the card is not touched).
#[no_mangle]
pub extern "C" fn sbx_log_clear() {
    st().log = Log::new();
}

fn build(call: &[u8], date: u32, time: u32, freq_hz: u32, mode: &[u8]) -> Qso {
    let mut q = Qso::new();
    q.call.set_upper(call);
    q.date = date;
    q.time = time;
    q.set_freq(freq_hz);
    q.mode.set_upper(mode);
    q
}

/// A contact as C fills it in. Strings may be null (left empty).
#[repr(C)]
pub struct Entry {
    pub call: *const c_char,
    /// UTC, YYYYMMDD.
    pub date: u32,
    /// UTC, HHMMSS.
    pub time: u32,
    pub freq_hz: u32,
    pub mode: *const c_char,
    pub rst_sent: *const c_char,
    pub rst_rcvd: *const c_char,
    pub name: *const c_char,
    pub grid: *const c_char,
    /// Our park when activating ("K-1234").
    pub my_park: *const c_char,
    /// Their park, for park to park.
    pub their_park: *const c_char,
}

/// Add a contact. 0, or a negative code: -1 bad call, -2 bad date, -3 bad
/// time, -4 no mode, -5 log full. A dupe is added (it happened); see
/// `sbx_log_is_dupe` to warn before logging it.
///
/// # Safety
/// `e` points to a filled-in entry; its strings are NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_log_add(e: *const Entry) -> c_int {
    let Some(e) = (unsafe { e.as_ref() }) else {
        return -1;
    };
    unsafe {
        let mut q = build(text(e.call), e.date, e.time, e.freq_hz, text(e.mode));
        q.rst_sent.set(text(e.rst_sent));
        q.rst_rcvd.set(text(e.rst_rcvd));
        q.name.set(text(e.name));
        q.grid.set_upper(text(e.grid));
        q.my_park.set_upper(text(e.my_park));
        q.their_park.set_upper(text(e.their_park));
        match st().log.add(q) {
            Ok(()) => 0,
            Err(r) => code(r),
        }
    }
}

/// 1 if this call, band, kind of mode and UTC day is already in the log.
///
/// # Safety
/// Strings are NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_log_is_dupe(
    call: *const c_char,
    date: u32,
    freq_hz: u32,
    mode: *const c_char,
) -> c_int {
    let q = unsafe { build(text(call), date, 0, freq_hz, text(mode)) };
    st().log.is_dupe(&q) as c_int
}

/// Contacts held.
#[no_mangle]
pub extern "C" fn sbx_log_count() -> c_int {
    st().log.len() as c_int
}

/// Contacts that count for a POTA activation of `park` on `date`.
///
/// # Safety
/// `park` is NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_log_unique(date: u32, park: *const c_char) -> c_int {
    let mut p = logbook::Field::<10>::new();
    p.set_upper(unsafe { text(park) });
    st().log.count_unique(date, p.as_bytes()) as c_int
}

/// The ADIF file header into `out`. Bytes written, or -1 if `cap` is too small.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_log_header(out: *mut u8, cap: u32) -> c_int {
    if out.is_null() {
        return -1;
    }
    let buf = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    adif::write_header(buf).map_or(-1, |n| n as c_int)
}

/// Contact `index` (0 = oldest) as one ADIF record into `out`. Bytes
/// written, or -1 if there is no such contact or `cap` is too small (500
/// is always enough).
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_log_record(index: u32, out: *mut u8, cap: u32) -> c_int {
    let s = st();
    let (Some(q), false) = (s.log.get(index as usize), out.is_null()) else {
        return -1;
    };
    let buf = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    adif::write_record(q, &s.my_call[..s.my_call_len], buf).map_or(-1, |n| n as c_int)
}

/// Read ADIF text (a whole file, or the part held in memory) and add every
/// record that is valid. Returns how many were added; records that fail
/// the checks or do not fit are skipped.
///
/// # Safety
/// `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_log_load(data: *const u8, len: u32) -> c_int {
    if data.is_null() {
        return 0;
    }
    let bytes = unsafe { core::slice::from_raw_parts(data, len as usize) };
    let mut r = adif::Reader::new(bytes);
    let mut added = 0;
    while let Some(q) = r.next_record() {
        if st().log.add(q).is_ok() {
            added += 1;
        }
    }
    added
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;

    /// The log is one global: tests that use it take this lock.
    pub(crate) static LOG_LOCK: std::sync::Mutex<()> = std::sync::Mutex::new(());

    #[test]
    fn a_log_saved_as_adif_loads_back_the_same() {
        let _g = LOG_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        sbx_log_clear();
        unsafe { sbx_log_set_call(c"W1BAW".as_ptr()) };
        let none = core::ptr::null();
        let entry = |call: &'static core::ffi::CStr, hz, mode: &'static core::ffi::CStr| Entry {
            call: call.as_ptr(),
            date: 20261215,
            time: 120000,
            freq_hz: hz,
            mode: mode.as_ptr(),
            rst_sent: none,
            rst_rcvd: none,
            name: c"Pat".as_ptr(),
            grid: c"fn42".as_ptr(),
            my_park: c"k-1234".as_ptr(),
            their_park: none,
        };
        for e in [
            entry(c"K1ABC", 14_062_000, c"CW"),
            entry(c"N0CALL", 144_489_000, c"WSPR"),
        ] {
            assert_eq!(unsafe { sbx_log_add(&e) }, 0);
        }
        assert_eq!(
            unsafe { sbx_log_is_dupe(c"k1abc".as_ptr(), 20261215, 14_030_000, c"cw".as_ptr()) },
            1
        );
        assert_eq!(unsafe { sbx_log_unique(20261215, c"K-1234".as_ptr()) }, 2);

        let mut file = [0u8; 2000];
        let mut n = unsafe { sbx_log_header(file.as_mut_ptr(), 2000) } as usize;
        for i in 0..2 {
            let m = unsafe { sbx_log_record(i, file[n..].as_mut_ptr(), (2000 - n) as u32) };
            assert!(m > 0);
            n += m as usize;
        }
        assert_eq!(
            unsafe { sbx_log_record(2, file[n..].as_mut_ptr(), 500) },
            -1
        );
        assert_eq!(
            unsafe { sbx_log_record(0, file.as_mut_ptr(), 10) },
            -1,
            "too small"
        );

        sbx_log_clear();
        assert_eq!(sbx_log_count(), 0);
        assert_eq!(unsafe { sbx_log_load(file.as_ptr(), n as u32) }, 2);
        assert_eq!(unsafe { sbx_log_unique(20261215, c"K-1234".as_ptr()) }, 2);
        let bad = entry(c"K1", 0, c"CW");
        assert_eq!(unsafe { sbx_log_add(&bad) }, -1);
        assert_eq!(unsafe { sbx_log_add(core::ptr::null()) }, -1);
        sbx_log_clear();
    }
}
