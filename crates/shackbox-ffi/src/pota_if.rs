//! C interface for the POTA activator (see `include/shackbox_pota.h`).
//!
//! The log lives in memory the caller lends (`sbx_pota_work_size`), made
//! by zeroing it (all-zero bytes are an empty log, tested in the crate).
//! The park file is read through the caller's callback and line buffer.
//! No static state. Integers and pointers only; one task.

use core::ffi::{c_char, c_int, c_void};

use pota::adif::{self, Cursor, Next};
use pota::log::{Contact, Log, MyParks, Reject, TheirParks};
use pota::parkfile::{self, Park, ParkError, ParkFile, ReadFailed, Source};
use pota::Ref;

use crate::awards_if::{bytes, out_buf, put_text, text};
use crate::work;

/// Contacts the log holds.
pub const SBX_POTA_LOG_N: usize = 200;
/// Different sets of our parks in one log.
pub const SBX_POTA_SITES: usize = 8;

type St = Log<SBX_POTA_LOG_N, SBX_POTA_SITES>;

const TAG: u32 = 0x504F_5431; // "POT1"

pub const SBX_POTA_BAD_WORK: c_int = -20;

fn reject_code(r: Reject) -> c_int {
    match r {
        Reject::BadCall => -1,
        Reject::BadDate => -2,
        Reject::BadTime => -3,
        Reject::NoMode => -4,
        Reject::NoBand => -5,
        Reject::NoSite => -6,
        Reject::SelfContact => -7,
        Reject::BadRef => -8,
        Reject::TooManyRefs => -9,
        Reject::Full => -10,
        Reject::SitesFull => -11,
    }
}

fn park_code(e: ParkError) -> c_int {
    match e {
        ParkError::Read => -30,
        ParkError::LineTooLong => -31,
        ParkError::Malformed => -32,
        ParkError::Unsorted => -33,
        ParkError::Duplicate => -34,
        ParkError::BufTooSmall => -35,
    }
}

/// # Safety
/// `work` is null or an area given to `sbx_pota_work_init`; one task.
unsafe fn on<R>(work: *mut c_void, bad: R, f: impl FnOnce(&mut St) -> R) -> R {
    // SAFETY: as the caller promises.
    match unsafe { work::get::<St>(work, TAG) } {
        Some(s) => f(s),
        None => bad,
    }
}

/// Bytes of memory `sbx_pota_work_init` needs.
#[no_mangle]
pub extern "C" fn sbx_pota_work_size() -> u32 {
    work::size::<St>()
}

/// Make an empty log in `mem` (`len` bytes, any alignment). 0, -1 null,
/// -2 too small.
///
/// # Safety
/// `mem` is null or `len` writable bytes, the caller's until
/// `sbx_pota_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; all-zero bytes are an empty log.
    unsafe { work::place::<St>(mem, len, TAG, |p| core::ptr::write_bytes(p, 0, 1)) }
}

/// Mark `work` unused; the caller may then free it.
///
/// # Safety
/// `work` is null or an area given to `sbx_pota_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<St>(work, TAG) }
}

/// Check and normalise one reference ("us-1234" -> "US-1234") into `out`
/// (`cap` bytes, NUL added): its length, or -1 if it is not a reference
/// or does not fit.
///
/// # Safety
/// `in_` is a NUL-terminated string or null; `out` has `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_ref_check(
    in_: *const c_char,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    match Ref::parse(unsafe { text(in_) }) {
        Some(r) => unsafe { put_text(r.as_bytes(), out, cap) },
        None => -1,
    }
}

/// Our call (STATION_CALLSIGN, and a contact with it is refused).
///
/// # Safety
/// As for `sbx_pota_work_done`; `call` NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_set_station(work: *mut c_void, call: *const c_char) -> c_int {
    // SAFETY: as the caller promises.
    let c = unsafe { text(call) };
    unsafe {
        on(work, SBX_POTA_BAD_WORK, |l| {
            l.set_station(c);
            0
        })
    }
}

/// The parks we are activating from now on, comma separated ("US-1234" or
/// "US-1234,US-5678" for a two-fer). Its site number, or a negative
/// SBX_POTA_E_* code.
///
/// # Safety
/// As for `sbx_pota_work_done`; `list` NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_set_parks(work: *mut c_void, list: *const c_char) -> c_int {
    // SAFETY: as the caller promises.
    let t = unsafe { text(list) };
    unsafe {
        on(work, SBX_POTA_BAD_WORK, |l| {
            match MyParks::parse(t)
                .map_err(Reject::from)
                .and_then(|p| l.set_site(&p))
            {
                Ok(s) => c_int::from(s),
                Err(e) => reject_code(e),
            }
        })
    }
}

/// A contact as C fills it in. Strings may be null (empty).
#[repr(C)]
pub struct SbxPotaQso {
    pub call: *const c_char,
    /// UTC, YYYYMMDD and HHMMSS.
    pub date: u32,
    pub time: u32,
    /// Hz; 0 = not known (give `band` then).
    pub freq_hz: u32,
    /// ADIF band name ("20M"); used when `freq_hz` is 0 or outside a band.
    pub band: *const c_char,
    /// ADIF MODE and SUBMODE ("MFSK" and "FT4"; "CW" and null).
    pub mode: *const c_char,
    pub submode: *const c_char,
    pub rst_sent: *const c_char,
    pub rst_rcvd: *const c_char,
    /// Their parks for park to park, comma separated; null or "" if none.
    pub their_parks: *const c_char,
}

/// # Safety
/// `q`'s strings are NUL-terminated or null.
unsafe fn to_contact(q: &SbxPotaQso) -> Result<Contact, Reject> {
    let mut c = Contact::new();
    // SAFETY: as promised.
    unsafe {
        c.call.set_upper(text(q.call).trim_ascii());
        c.date = q.date;
        c.time = q.time;
        if q.freq_hz != 0 {
            c.set_freq(q.freq_hz);
        }
        if c.band.is_empty() {
            c.band.set_upper(text(q.band));
        }
        c.mode.set_upper(text(q.mode));
        c.submode.set_upper(text(q.submode));
        c.rst_sent.set(text(q.rst_sent));
        c.rst_rcvd.set(text(q.rst_rcvd));
        c.their = TheirParks::parse(text(q.their_parks))?;
    }
    Ok(c)
}

/// Log a contact at the current parks: 0 logged and new, 1 logged but a
/// duplicate (kept, not counted, not exported), or a negative
/// SBX_POTA_E_* code (not logged).
///
/// # Safety
/// As for `sbx_pota_work_done`; `q` null or a filled-in contact.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_log(work: *mut c_void, q: *const SbxPotaQso) -> c_int {
    if q.is_null() {
        return reject_code(Reject::BadCall);
    }
    // SAFETY: as the caller promises.
    let c = match unsafe { to_contact(&*q) } {
        Ok(c) => c,
        Err(e) => return reject_code(e),
    };
    unsafe {
        on(work, SBX_POTA_BAD_WORK, |l| match l.log(&c) {
            Ok(a) => c_int::from(a.dupe),
            Err(e) => reject_code(e),
        })
    }
}

/// Would this contact be a duplicate at the current parks? 1 yes, 0 no,
/// negative: a bad contact.
///
/// # Safety
/// As for `sbx_pota_log`.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_is_dupe(work: *mut c_void, q: *const SbxPotaQso) -> c_int {
    if q.is_null() {
        return reject_code(Reject::BadCall);
    }
    // SAFETY: as the caller promises.
    let c = match unsafe { to_contact(&*q) } {
        Ok(c) => c,
        Err(e) => return reject_code(e),
    };
    unsafe { on(work, SBX_POTA_BAD_WORK, |l| c_int::from(l.is_dupe(&c))) }
}

/// Contacts from `park` on UTC `date` that count toward the 10 (each
/// call, band and mode once), or SBX_POTA_E_BAD_REF.
///
/// # Safety
/// As for `sbx_pota_work_done`; `park` NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_count(
    work: *mut c_void,
    date: u32,
    park: *const c_char,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(p) = Ref::parse(unsafe { text(park) }) else {
        return reject_code(Reject::BadRef);
    };
    unsafe {
        on(work, SBX_POTA_BAD_WORK, |l| {
            c_int::try_from(l.count(date, &p)).unwrap_or(c_int::MAX)
        })
    }
}

/// Contacts in the log (duplicates included).
///
/// # Safety
/// As for `sbx_pota_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_len(work: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, SBX_POTA_BAD_WORK, |l| {
            c_int::try_from(l.len()).unwrap_or(c_int::MAX)
        })
    }
}

/// Forget every contact and the parks (the station call stays).
///
/// # Safety
/// As for `sbx_pota_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_clear(work: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, SBX_POTA_BAD_WORK, |l| {
            l.clear();
            0
        })
    }
}

/// The `k`th park (0, 1, ...) with contacts on `date`: one upload file
/// each. Its length into `out`, or -1 when there is no `k`th.
///
/// # Safety
/// As for `sbx_pota_work_done`; `out` has `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_park_of_day(
    work: *mut c_void,
    date: u32,
    k: u32,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(work, SBX_POTA_BAD_WORK, |l| {
            match l.park_of_day(date, k as usize) {
                Some(p) => put_text(p.as_bytes(), out, cap),
                None => -1,
            }
        })
    }
}

/// The ADIF file header into `out`: its length, or -1 if too small.
///
/// # Safety
/// `out` has `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_adif_header(out: *mut u8, cap: u32) -> c_int {
    // SAFETY: as the caller promises.
    match adif::write_header(unsafe { out_buf(out, cap) }) {
        Some(n) => c_int::try_from(n).unwrap_or(-1),
        None => -1,
    }
}

/// The next record of `park`'s upload file for `date` into `out`: its
/// length, 0 at the end, -1 if `out` is too small (SBX_POTA_RECORD_MAX
/// always does; `*cursor` then unchanged), or SBX_POTA_E_BAD_REF. Start
/// with `cursor[0] = cursor[1] = 0`.
///
/// # Safety
/// As for `sbx_pota_work_done`; `park` NUL-terminated or null; `cursor`
/// two u32s; `out` has `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_adif_next(
    work: *mut c_void,
    date: u32,
    park: *const c_char,
    cursor: *mut u32,
    out: *mut u8,
    cap: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(p) = Ref::parse(unsafe { text(park) }) else {
        return reject_code(Reject::BadRef);
    };
    if cursor.is_null() {
        return -1;
    }
    // SAFETY: two u32s, as promised.
    let cur2 = unsafe { core::slice::from_raw_parts_mut(cursor, 2) };
    let mut cur = Cursor {
        entry: cur2.first().copied().unwrap_or(0),
        their: cur2.get(1).copied().unwrap_or(0),
    };
    // SAFETY: as the caller promises.
    let o = unsafe { out_buf(out, cap) };
    unsafe {
        on(work, SBX_POTA_BAD_WORK, |l| {
            match adif::next_record(l, date, &p, &mut cur, o) {
                Next::Record(n) => {
                    if let [a, b] = cur2 {
                        *a = cur.entry;
                        *b = cur.their;
                    }
                    c_int::try_from(n).unwrap_or(-1)
                }
                Next::End => 0,
                Next::TooSmall => -1,
            }
        })
    }
}

/// Load the next record of ADIF text (`data`, `len` bytes) from `*pos` on
/// into the log, its parks becoming the current parks: 0 logged, 1 logged
/// as a duplicate, 2 at the end (nothing read), or a negative SBX_POTA_E_*
/// code (that record skipped). `*pos` moves past the record. Set the
/// parks again (`sbx_pota_set_parks`) after loading.
///
/// # Safety
/// As for `sbx_pota_work_done`; `data` has `len` bytes; `pos` one u32.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_adif_load(
    work: *mut c_void,
    data: *const u8,
    len: u32,
    pos: *mut u32,
) -> c_int {
    if pos.is_null() {
        return 2;
    }
    // SAFETY: as the caller promises.
    let d = unsafe { bytes(data, len) };
    let mut at = unsafe { *pos } as usize;
    let r = unsafe {
        on(work, Some(Err(Reject::NoSite)), |l| {
            adif::load_one(l, d, &mut at)
        })
    };
    // SAFETY: one u32, as promised.
    unsafe { *pos = u32::try_from(at).unwrap_or(len) };
    match r {
        None => 2,
        Some(Ok(a)) => c_int::from(a.dupe),
        Some(Err(e)) => reject_code(e),
    }
}

/// Reads the park file: fill `buf` (`cap` bytes) from byte `off`; bytes
/// read (fewer only at the end of the file) or -1.
pub type SbxPotaReadFn =
    Option<unsafe extern "C" fn(ctx: *mut c_void, off: u32, buf: *mut u8, cap: u32) -> c_int>;

struct CbSource {
    f: SbxPotaReadFn,
    ctx: *mut c_void,
}

impl Source for CbSource {
    fn read_at(&mut self, off: u32, buf: &mut [u8]) -> Result<usize, ReadFailed> {
        let f = self.f.ok_or(ReadFailed)?;
        let cap = u32::try_from(buf.len()).map_err(|_| ReadFailed)?;
        // SAFETY: the caller's callback, given our buffer and its size.
        let n = unsafe { f(self.ctx, off, buf.as_mut_ptr(), cap) };
        usize::try_from(n)
            .ok()
            .filter(|&n| n <= buf.len())
            .ok_or(ReadFailed)
    }
}

/// A park as C reads it.
#[repr(C)]
pub struct SbxPotaPark {
    pub reference: [c_char; 18],
    pub name: [c_char; 49],
    pub location: [c_char; 25],
    pub grid: [c_char; 9],
    pub has_pos: u8,
    /// Micro-degrees, north and east positive.
    pub lat_e6: i32,
    pub lon_e6: i32,
}

/// `s` into `dst`, cut to leave room for the NUL, the rest zero.
fn fill(dst: &mut [c_char], s: &[u8]) {
    let room = dst.len().saturating_sub(1);
    for (i, d) in dst.iter_mut().enumerate() {
        *d = match s.get(i) {
            Some(&b) if i < room => b as c_char,
            _ => 0,
        };
    }
}

fn to_c(p: &Park, out: &mut SbxPotaPark) {
    fill(&mut out.reference, p.reference.as_bytes());
    fill(&mut out.name, p.name.as_bytes());
    fill(&mut out.location, p.location.as_bytes());
    fill(&mut out.grid, p.grid.as_bytes());
    out.has_pos = u8::from(p.has_pos);
    out.lat_e6 = p.lat_e6;
    out.lon_e6 = p.lon_e6;
}

/// # Safety
/// `buf` has `cap` bytes.
unsafe fn open<'a>(
    src: &mut CbSource,
    len: u32,
    buf: *mut u8,
    cap: u32,
) -> Result<(ParkFile, &'a mut [u8]), c_int> {
    // SAFETY: as the caller promises.
    let b = unsafe { out_buf(buf, cap) };
    let pf = ParkFile::open(src, len, b).map_err(park_code)?;
    Ok((pf, b))
}

/// Look up `reference` in the park file (`file_len` bytes, read through
/// `read`/`ctx`, one line at a time into `buf`, SBX_POTA_LINE_MAX bytes
/// is enough): 1 found (into `*out`), 0 not in the file, or a negative
/// SBX_POTA_E_PARK_* code (SBX_POTA_E_BAD_REF: not a reference).
///
/// # Safety
/// `buf` has `cap` writable bytes; `reference` NUL-terminated or null;
/// `out` null or a park to fill; `read` honours its contract.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_park_find(
    read: SbxPotaReadFn,
    ctx: *mut c_void,
    file_len: u32,
    buf: *mut u8,
    cap: u32,
    reference: *const c_char,
    out: *mut SbxPotaPark,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(key) = Ref::parse(unsafe { text(reference) }) else {
        return reject_code(Reject::BadRef);
    };
    let mut src = CbSource { f: read, ctx };
    // SAFETY: as the caller promises.
    let (pf, b) = match unsafe { open(&mut src, file_len, buf, cap) } {
        Ok(x) => x,
        Err(e) => return e,
    };
    match pf.find(&mut src, &key, b) {
        Ok(Some(p)) => {
            // SAFETY: null or a park to fill, as promised.
            if let Some(o) = unsafe { out.as_mut() } {
                to_c(&p, o);
            }
            1
        }
        Ok(None) => 0,
        Err(e) => park_code(e),
    }
}

/// Where to read from for the first park at or after `reference` (park
/// order) into `*off`, for a list that starts there: 0, or a negative
/// code.
///
/// # Safety
/// As for `sbx_pota_park_find`; `off` one u32.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_park_from(
    read: SbxPotaReadFn,
    ctx: *mut c_void,
    file_len: u32,
    buf: *mut u8,
    cap: u32,
    reference: *const c_char,
    off: *mut u32,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(key) = Ref::parse(unsafe { text(reference) }) else {
        return reject_code(Reject::BadRef);
    };
    if off.is_null() {
        return -1;
    }
    let mut src = CbSource { f: read, ctx };
    // SAFETY: as the caller promises.
    let (pf, b) = match unsafe { open(&mut src, file_len, buf, cap) } {
        Ok(x) => x,
        Err(e) => return e,
    };
    match pf.lower_bound(&mut src, &key, b) {
        Ok(o) => {
            // SAFETY: one u32, as promised.
            unsafe { *off = o };
            0
        }
        Err(e) => park_code(e),
    }
}

/// The park at or after `*off` into `*out`, `*off` moved past it: 1, 0 at
/// the end, or a negative code.
///
/// # Safety
/// As for `sbx_pota_park_from`.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_park_next(
    read: SbxPotaReadFn,
    ctx: *mut c_void,
    file_len: u32,
    buf: *mut u8,
    cap: u32,
    off: *mut u32,
    out: *mut SbxPotaPark,
) -> c_int {
    if off.is_null() {
        return -1;
    }
    let mut src = CbSource { f: read, ctx };
    // SAFETY: as the caller promises.
    let (pf, b) = match unsafe { open(&mut src, file_len, buf, cap) } {
        Ok(x) => x,
        Err(e) => return e,
    };
    // SAFETY: one u32, as promised.
    let at = unsafe { *off };
    match pf.next(&mut src, at, b) {
        Ok(Some((p, next))) => {
            // SAFETY: as promised.
            unsafe {
                *off = next;
                if let Some(o) = out.as_mut() {
                    to_c(&p, o);
                }
            }
            1
        }
        Ok(None) => 0,
        Err(e) => park_code(e),
    }
}

/// Read the whole park file: the number of parks, or a negative code with
/// the faulty line (from 1) in `*line`.
///
/// # Safety
/// As for `sbx_pota_park_find`; `line` null or one u32.
#[no_mangle]
pub unsafe extern "C" fn sbx_pota_park_check(
    read: SbxPotaReadFn,
    ctx: *mut c_void,
    file_len: u32,
    buf: *mut u8,
    cap: u32,
    line: *mut u32,
) -> c_int {
    let mut src = CbSource { f: read, ctx };
    // SAFETY: as the caller promises.
    let b = unsafe { out_buf(buf, cap) };
    match parkfile::check(&mut src, file_len, b) {
        Ok(n) => c_int::try_from(n).unwrap_or(c_int::MAX),
        Err((e, l)) => {
            // SAFETY: null or one u32, as promised.
            if let Some(x) = unsafe { line.as_mut() } {
                *x = l;
            }
            park_code(e)
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The header's numbers are the library's.
    #[test]
    fn header_constants_match() {
        let h = include_str!("../include/shackbox_pota.h");
        let def = |name: &str| -> i64 {
            let line = h
                .lines()
                .find(|l| l.starts_with(&format!("#define {name} ")))
                .unwrap_or_else(|| panic!("{name} missing"));
            let v = line.split_whitespace().nth(2).unwrap();
            v.trim_matches(|c| c == '(' || c == ')').parse().unwrap()
        };
        assert_eq!(def("SBX_POTA_NEEDED"), pota::NEEDED as i64);
        assert_eq!(def("SBX_POTA_LOG_N"), SBX_POTA_LOG_N as i64);
        assert_eq!(def("SBX_POTA_REF_MAX"), pota::refs::REF_MAX as i64);
        assert_eq!(def("SBX_POTA_MY_PARKS"), pota::log::MY_REFS as i64);
        assert_eq!(def("SBX_POTA_THEIR_PARKS"), pota::log::THEIR_REFS as i64);
        assert_eq!(def("SBX_POTA_RECORD_MAX"), pota::adif::RECORD_MAX as i64);
        assert_eq!(def("SBX_POTA_BAD_WORK"), i64::from(SBX_POTA_BAD_WORK));
        let codes = [
            ("SBX_POTA_E_BAD_CALL", Reject::BadCall),
            ("SBX_POTA_E_BAD_DATE", Reject::BadDate),
            ("SBX_POTA_E_BAD_TIME", Reject::BadTime),
            ("SBX_POTA_E_NO_MODE", Reject::NoMode),
            ("SBX_POTA_E_NO_BAND", Reject::NoBand),
            ("SBX_POTA_E_NO_PARK", Reject::NoSite),
            ("SBX_POTA_E_SELF", Reject::SelfContact),
            ("SBX_POTA_E_BAD_REF", Reject::BadRef),
            ("SBX_POTA_E_TOO_MANY", Reject::TooManyRefs),
            ("SBX_POTA_E_FULL", Reject::Full),
            ("SBX_POTA_E_SITES_FULL", Reject::SitesFull),
        ];
        for (n, r) in codes {
            assert_eq!(def(n), i64::from(reject_code(r)), "{n}");
        }
        let pcodes = [
            ("SBX_POTA_E_PARK_READ", ParkError::Read),
            ("SBX_POTA_E_PARK_LONG", ParkError::LineTooLong),
            ("SBX_POTA_E_PARK_BAD", ParkError::Malformed),
            ("SBX_POTA_E_PARK_UNSORTED", ParkError::Unsorted),
            ("SBX_POTA_E_PARK_DUP", ParkError::Duplicate),
            ("SBX_POTA_E_PARK_BUF", ParkError::BufTooSmall),
        ];
        for (n, e) in pcodes {
            assert_eq!(def(n), i64::from(park_code(e)), "{n}");
        }
    }
}
