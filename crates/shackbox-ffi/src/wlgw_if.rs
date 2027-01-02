//! C interface for the Winlink gateway list (see
//! `include/shackbox_wlgw.h` and the `wlgw` crate): turn the web API's
//! answer into the card file as it downloads (`sbx_wlgw_import_*`), then
//! search the card file nearest-first (`sbx_wlgw_query_*`, the 16
//! nearest kept). Integers and pointers only; one task, never an
//! interrupt. Nothing here connects or transmits.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, c_void, CStr};
use core::mem::MaybeUninit;
use wlgw::file::{self, FileError, Reader, Writer, HEADER_LEN, RECORD_LEN};
use wlgw::query::{Filter, Nearest};
use wlgw::status::{StatusError, StatusReader};
use wlgw::{catalog, modem, Channel, CALL_LEN, MODEM_LEN};

pub const SBX_WLGW_MAX: usize = 16;

/// C: `struct sbx_wlgw`.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxWlgw {
    pub lat_e7: i32,
    pub lon_e7: i32,
    /// As listed.
    pub freq_hz: u32,
    /// What to set the dial to.
    pub dial_hz: u32,
    /// Unix seconds, 0 unknown.
    pub last_seen: u32,
    pub dist_m: u32,
    pub bearing: i32,
    /// SBX_WLGW_PACKET ..
    pub family: i32,
    pub param: i32,
    pub mode_code: i32,
    pub flags: i32,
    /// -1 unknown.
    pub hour_from: i32,
    pub hour_to: i32,
    /// NUL-terminated.
    pub call: [u8; CALL_LEN + 1],
    pub grid: [u8; 7],
    /// The modem's name as the list gives it, NUL-terminated.
    pub modem: [u8; MODEM_LEN + 1],
}

/// Called with each 56-byte record to append to the card file.
pub type Emit = Option<unsafe extern "C" fn(*mut c_void, *const u8, c_int)>;

struct Import {
    status: StatusReader,
    writer: Writer,
}

struct Query {
    reader: Reader,
    near: Nearest<SBX_WLGW_MAX>,
    done: bool,
}

/// Everything starts as zero bytes (`.bss`); each part is built when its
/// `_begin` runs.
struct Gw {
    import: MaybeUninit<Import>,
    have_import: bool,
    query: MaybeUninit<Query>,
    have_query: bool,
}

struct Global(UnsafeCell<Gw>);
// SAFETY: one task only (module comment).
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(Gw {
    import: MaybeUninit::uninit(),
    have_import: false,
    query: MaybeUninit::uninit(),
    have_query: false,
}));

fn g() -> &'static mut Gw {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

fn import() -> Option<&'static mut Import> {
    let s = g();
    if s.have_import {
        // SAFETY: written by sbx_wlgw_import_begin before the flag was set.
        Some(unsafe { s.import.assume_init_mut() })
    } else {
        None
    }
}

fn query() -> Option<&'static mut Query> {
    let s = g();
    if s.have_query {
        // SAFETY: written by sbx_wlgw_query_begin before the flag was set.
        Some(unsafe { s.query.assume_init_mut() })
    } else {
        None
    }
}

fn slice<'a>(p: *const u8, n: c_int) -> Option<&'a [u8]> {
    if n < 0 || (p.is_null() && n > 0) {
        return None;
    }
    if n == 0 {
        return Some(&[]);
    }
    // SAFETY: the caller passes `n` readable bytes.
    Some(unsafe { core::slice::from_raw_parts(p, n as usize) })
}

fn slice_mut<'a>(p: *mut u8, n: c_int) -> Option<&'a mut [u8]> {
    if n < 0 || (p.is_null() && n > 0) {
        return None;
    }
    if n == 0 {
        return Some(&mut []);
    }
    // SAFETY: the caller passes `n` writable bytes.
    Some(unsafe { core::slice::from_raw_parts_mut(p, n as usize) })
}

fn put<T>(p: *mut T, v: T) {
    if !p.is_null() {
        // SAFETY: NULL or a valid, aligned pointer from the caller.
        unsafe { p.write(v) };
    }
}

/// NUL-terminated copy, cut to fit; the length written.
fn put_z(out: *mut c_char, cap: c_int, s: &[u8]) -> c_int {
    let Some(dst) = slice_mut(out as *mut u8, cap) else {
        return -1;
    };
    let Some(room) = dst.len().checked_sub(1) else {
        return -1;
    };
    let n = s.len().min(room);
    if let (Some(d), Some(src)) = (dst.get_mut(..n), s.get(..n)) {
        d.copy_from_slice(src);
    }
    if let Some(z) = dst.get_mut(n) {
        *z = 0;
    }
    n as c_int
}

// ---- import ----------------------------------------------------------------

/// Start reading a new answer from the web API.
#[no_mangle]
pub extern "C" fn sbx_wlgw_import_begin() {
    let s = g();
    s.import.write(Import {
        status: StatusReader::new(),
        writer: Writer::new(),
    });
    s.have_import = true;
}

/// The next piece of the answer (the HTTP body, any size). `emit` gets
/// each finished record (56 bytes) to append to the card file after a
/// 32-byte gap for the header. Returns the records emitted by this call,
/// or -1 when the text is not a gateway list (or no import is running).
///
/// # Safety
/// `data` points to `len` bytes; `emit` is NULL or a function that takes
/// `ctx` back.
#[no_mangle]
pub unsafe extern "C" fn sbx_wlgw_import_feed(
    data: *const u8,
    len: c_int,
    emit: Emit,
    ctx: *mut c_void,
) -> c_int {
    let (Some(d), Some(im)) = (slice(data, len), import()) else {
        return -1;
    };
    let mut n: c_int = 0;
    let writer = &mut im.writer;
    let r = im.status.feed(d, &mut |c: &Channel| {
        if let Some(rec) = writer.record(c) {
            if let Some(f) = emit {
                // SAFETY: the caller's callback with its own context.
                unsafe { f(ctx, rec.as_ptr(), RECORD_LEN as c_int) };
            }
            n = n.saturating_add(1);
        }
    });
    match r {
        Ok(()) => n,
        Err(_) => -1,
    }
}

/// The answer is complete: write `header` (32 bytes) at the start of the
/// file. Returns the record count, or -1 not a whole JSON answer, -2 no
/// gateway list in it, -3 the API answered with an error
/// (`sbx_wlgw_api_error`). `gateways`, `dropped` may be NULL.
///
/// # Safety
/// `header` points to 32 writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_wlgw_import_finish(
    fetched_unix: u32,
    header: *mut u8,
    gateways: *mut c_int,
    dropped: *mut c_int,
) -> c_int {
    let Some(im) = import() else { return -1 };
    let st = match im.status.finish() {
        Ok(st) => st,
        Err(StatusError::Json(_)) => return -1,
        Err(StatusError::NoList) => return -2,
        Err(StatusError::Api) => return -3,
    };
    let Some(h) = slice_mut(header, HEADER_LEN as c_int) else {
        return -1;
    };
    h.copy_from_slice(&im.writer.header(fetched_unix, file::SOURCE_API));
    put(gateways, st.gateways as c_int);
    put(dropped, st.dropped as c_int);
    im.writer.count() as c_int
}

/// The API's error code and message ("code: message"), NUL-terminated;
/// returns the length.
#[no_mangle]
pub extern "C" fn sbx_wlgw_api_error(out: *mut c_char, cap: c_int) -> c_int {
    let mut buf = [0u8; 96];
    let mut n = 0;
    if let Some(im) = import() {
        let (code, msg) = im.status.api_error();
        for &b in code.iter().chain(b": ".iter()).chain(msg) {
            if let Some(s) = buf.get_mut(n) {
                *s = b;
                n += 1;
            }
        }
    }
    put_z(out, cap, buf.get(..n).unwrap_or(&[]))
}

// ---- query -----------------------------------------------------------------

/// Start a search of the card file at the radio's position (1e-7
/// degrees). `max_km` 0 no limit; `band_mask` bits of SBX_WLGW_BAND_*
/// (0 any); `family_mask` 1 << SBX_WLGW_* (0 any); `now_unix` and
/// `max_age_s` drop gateways not heard from for longer (0: no limit);
/// `public_only` drops the channels not open to everybody. 0, or -1 bad
/// position.
#[no_mangle]
pub extern "C" fn sbx_wlgw_query_begin(
    lat_e7: i32,
    lon_e7: i32,
    max_km: u32,
    band_mask: u32,
    family_mask: u32,
    now_unix: u32,
    max_age_s: u32,
    public_only: c_int,
) -> c_int {
    if lat_e7.unsigned_abs() > 900_000_000 || lon_e7.unsigned_abs() > 1_800_000_000 {
        return -1;
    }
    let f = Filter {
        lat_e7,
        lon_e7,
        max_km,
        bands: band_mask,
        families: family_mask,
        now: now_unix,
        max_age_s,
        public_only: public_only != 0,
        modem: [0; MODEM_LEN],
    };
    let s = g();
    s.query.write(Query {
        reader: Reader::new(),
        near: Nearest::new(f),
        done: false,
    });
    s.have_query = true;
    0
}

/// After `sbx_wlgw_query_begin`, before the file: only the modem of this
/// name (e.g. "MERCURY"; NULL or "": any). 0, or -1 no search begun, or
/// not a name.
///
/// # Safety
/// `name` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_wlgw_query_modem(name: *const c_char) -> c_int {
    let Some(q) = query() else { return -1 };
    let t = if name.is_null() {
        &[]
    } else {
        // SAFETY: the caller passes a NUL-terminated string.
        unsafe { CStr::from_ptr(name) }.to_bytes()
    };
    let m = modem(t);
    if !t.is_empty() && m == [0; MODEM_LEN] {
        return -1;
    }
    q.near.filter.modem = m;
    0
}

/// The `i`-th name (from 0) of the list's modems that are SBX_WLGW_OTHER,
/// from a finished search, whatever its filters found: its length, or -1
/// past the last (8 at most).
#[no_mangle]
pub extern "C" fn sbx_wlgw_query_other(i: c_int, out: *mut c_char, cap: c_int) -> c_int {
    let (Some(q), Ok(i)) = (query(), usize::try_from(i)) else {
        return -1;
    };
    match q.near.others().nth(i) {
        Some(m) if q.done => {
            let n = m.iter().position(|&c| c == 0).unwrap_or(MODEM_LEN);
            put_z(out, cap, m.get(..n).unwrap_or(&[]))
        }
        _ => -1,
    }
}

/// The next piece of the card file, header first. 0, or -1 when the file
/// is bad (stop reading).
#[no_mangle]
pub extern "C" fn sbx_wlgw_query_feed(data: *const u8, len: c_int) -> c_int {
    let (Some(d), Some(q)) = (slice(data, len), query()) else {
        return -1;
    };
    let near = &mut q.near;
    match q.reader.feed(d, &mut |c: &Channel| near.offer(c)) {
        Ok(()) => 0,
        Err(_) => -1,
    }
}

/// The file is read: the number found (0..16), or -1 cut short, -2 not a
/// gateway file (or damaged header), -3 damaged (CRC), -4 longer than its
/// header says; on any failure nothing is kept. `fetched` (the file's
/// fetch time, Unix s) and `total` (records in the file) may be NULL.
///
/// # Safety
/// `fetched` and `total` are NULL or valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_wlgw_query_finish(fetched: *mut u32, total: *mut c_int) -> c_int {
    let Some(q) = query() else { return -1 };
    match q.reader.finish() {
        Ok(h) => {
            q.done = true;
            put(fetched, h.fetched);
            put(total, h.count as c_int);
            q.near.count() as c_int
        }
        Err(e) => {
            q.done = false;
            match e {
                FileError::Truncated => -1,
                FileError::BadHeader => -2,
                FileError::BadCrc => -3,
                FileError::TooLong => -4,
            }
        }
    }
}

/// The `i`-th nearest (0 = closest) of a finished search: 0, or -1.
///
/// # Safety
/// `out` points to a `struct sbx_wlgw`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wlgw_get(i: c_int, out: *mut SbxWlgw) -> c_int {
    let Some(q) = query() else { return -1 };
    if out.is_null() || i < 0 || !q.done {
        return -1;
    }
    let Some(f) = q.near.get(i as usize) else {
        return -1;
    };
    let c = f.ch;
    let hour = |h: u8| if h < 24 { i32::from(h) } else { -1 };
    let mut o = SbxWlgw {
        lat_e7: c.lat_e7,
        lon_e7: c.lon_e7,
        freq_hz: c.freq_hz,
        dial_hz: c.dial_hz(),
        last_seen: c.last_seen,
        dist_m: f.dist_m,
        bearing: i32::from(f.bearing),
        family: c.family as i32,
        param: i32::from(c.param),
        mode_code: if c.mode_code == 0xFFFF {
            -1
        } else {
            i32::from(c.mode_code)
        },
        flags: i32::from(c.flags),
        hour_from: hour(c.hours[0]),
        hour_to: hour(c.hours[1]),
        ..Default::default()
    };
    if let Some(d) = o.call.get_mut(..CALL_LEN) {
        d.copy_from_slice(&c.call);
    }
    if let Some(d) = o.grid.get_mut(..6) {
        d.copy_from_slice(&c.grid);
    }
    if let Some(d) = o.modem.get_mut(..MODEM_LEN) {
        d.copy_from_slice(&c.modem);
    }
    put(out, o);
    0
}

// ---- catalog request ---------------------------------------------------------

/// The body of a catalog request message for one item (e.g.
/// "PUB_PACTOR"), to send as a message To "INQUIRY", subject "REQUEST"
/// (SBX_WLGW_INQUIRY, SBX_WLGW_REQUEST). Returns its length (no NUL
/// added), or -1 not an item code, -2 `out` too small.
///
/// # Safety
/// `item` is NULL or NUL-terminated; `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_wlgw_catalog_body(
    item: *const c_char,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    if item.is_null() {
        return -1;
    }
    // SAFETY: the caller passes a NUL-terminated string.
    let it = unsafe { CStr::from_ptr(item) }.to_bytes();
    let Some(o) = slice_mut(out, cap) else {
        return -2;
    };
    match catalog::request_body(&[it], o) {
        Ok(n) => n as c_int,
        Err(catalog::CatalogError::Full) => -2,
        Err(_) => -1,
    }
}

#[cfg(test)]
mod tests {
    #[test]
    fn layout_matches_the_header() {
        assert_eq!(core::mem::size_of::<super::SbxWlgw>(), 88);
    }
}
