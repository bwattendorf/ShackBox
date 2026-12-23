//! C interface for online call lookups (see `include/shackbox_lookup.h`
//! and the `lookups` crate): request paths, answer readers, the card
//! cache record and the rules (off until credentials, heard stations
//! only, rate limits). No network code: the firmware fetches over HTTPS
//! with `sbx_lookup_user_agent()`. Integers and pointers only; one task,
//! never an interrupt. Secrets passed in are copied only into wiped
//! buffers and are never written anywhere but the path asked for.
//!
//! The rules' state (about 1 kB: the services' pacing and the stations
//! heard) and the bulk list's columns live in memory the caller lends, not
//! in a static: `sbx_lookup_work_size`, `sbx_lookup_work_init`, the `*_in`
//! calls on it, `sbx_lookup_work_done` before it is freed. Everything else
//! here keeps no state.

use core::ffi::{c_char, c_int, c_void, CStr};
use lookups::cache::{self, Entry};
use lookups::policy::{Decision, Policy, Subject};
use lookups::radioid::CsvColumns;
use lookups::record::{AprsLoc, AprsWx, CallRecord, Pos};
use lookups::secret::{ApiKey, Login, SessionKey};
use lookups::text::Text;
use lookups::url::{self, BuildError};
use lookups::{aprsfi, hamqth, qrz, radioid, Fail, Service};

use crate::work;

/// C: `struct sbx_lookup_rec`.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SbxLookupRec {
    pub lat_e6: i32,
    pub lon_e6: i32,
    pub dmr_id: u32,
    /// When it was fetched (Unix seconds); the cache's age is from this.
    pub fetched: u32,
    pub has_pos: i32,
    /// SBX_LOOKUP_QRZ ..
    pub source: i32,
    pub dxcc: u16,
    pub cq: u8,
    pub itu: u8,
    /// NUL-terminated UTF-8.
    pub call: [u8; 13],
    pub name: [u8; 41],
    pub qth: [u8; 33],
    pub state: [u8; 17],
    pub country: [u8; 33],
    pub grid: [u8; 9],
}

impl Default for SbxLookupRec {
    fn default() -> Self {
        SbxLookupRec {
            lat_e6: 0,
            lon_e6: 0,
            dmr_id: 0,
            fetched: 0,
            has_pos: 0,
            source: 0,
            dxcc: 0,
            cq: 0,
            itu: 0,
            call: [0; 13],
            name: [0; 41],
            qth: [0; 33],
            state: [0; 17],
            country: [0; 33],
            grid: [0; 9],
        }
    }
}

/// C: `struct sbx_lookup_aprs`. -1 in course/speed means none.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SbxLookupAprs {
    pub lat_e6: i32,
    pub lon_e6: i32,
    pub time: u32,
    pub lasttime: u32,
    pub course: i32,
    pub speed_kmh_x10: i32,
    pub alt_m: i32,
    pub has_alt: i32,
    pub name: [u8; 13],
    pub symbol: [u8; 3],
    pub comment: [u8; 65],
}

/// C: `struct sbx_lookup_wx`. `have` has bit SBX_LOOKUP_WX_* set for
/// each value sent.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxLookupWx {
    pub time: u32,
    pub have: u32,
    pub temp_c_x10: i32,
    pub pressure_mbar_x10: i32,
    pub humidity_pct: i32,
    pub wind_dir_deg: i32,
    pub wind_ms_x10: i32,
    pub gust_ms_x10: i32,
    pub rain_1h_mm_x10: i32,
    pub rain_24h_mm_x10: i32,
    pub rain_midnight_mm_x10: i32,
    pub luminosity_wm2: i32,
    pub name: [u8; 13],
}

/// The rules' state and the CSV columns (one task).
struct State {
    policy: Policy,
    csv: Option<CsvColumns>,
}

const TAG: u32 = 0x4c4b_5531; // "LKU1"

/// `work`'s state, if `sbx_lookup_work_init` made it.
///
/// # Safety
/// `work` is null or an area given to `sbx_lookup_work_init` (not freed);
/// one task; the reference is not kept past the call.
unsafe fn g<'a>(work: *mut c_void) -> Option<&'a mut State> {
    // SAFETY: as the caller promises.
    unsafe { work::get::<State>(work, TAG) }
}

/// Bytes `sbx_lookup_work_init` needs (about 1 kB).
#[no_mangle]
pub extern "C" fn sbx_lookup_work_size() -> u32 {
    work::size::<State>()
}

/// Make the rules' state in `mem` (`len` bytes, any alignment; the
/// caller's until `sbx_lookup_work_done`) as `sbx_lookup_reset_in` leaves
/// it: every service off, nothing heard. 0, -1 `mem` is NULL, -2 `len` under
/// `sbx_lookup_work_size()` (nothing written).
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; the state is written whole.
    unsafe {
        work::place::<State>(mem, len, TAG, |p| {
            p.write(State {
                policy: Policy::new(),
                csv: None,
            })
        })
    }
}

/// Mark `work` unused (later calls with it are refused); the caller may
/// then free it.
///
/// # Safety
/// `work` is null or an area given to `sbx_lookup_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<State>(work, TAG) }
}

/// # Safety
/// `p` is null or a NUL-terminated string.
unsafe fn cstr<'a>(p: *const c_char) -> Option<&'a str> {
    if p.is_null() {
        return None;
    }
    // SAFETY: caller's contract.
    unsafe { CStr::from_ptr(p) }.to_str().ok()
}

/// # Safety
/// `p` is null or valid for `len` bytes.
unsafe fn bytes<'a>(p: *const u8, len: u32) -> Option<&'a [u8]> {
    if p.is_null() {
        return None;
    }
    // SAFETY: caller's contract.
    Some(unsafe { core::slice::from_raw_parts(p, len as usize) })
}

/// # Safety
/// `p` is null or valid for writing `size` bytes.
unsafe fn out_buf<'a>(p: *mut c_char, size: u32) -> Option<&'a mut [u8]> {
    if p.is_null() || size == 0 {
        return None;
    }
    // SAFETY: caller's contract.
    Some(unsafe { core::slice::from_raw_parts_mut(p.cast::<u8>(), size as usize) })
}

fn svc(s: c_int) -> Option<Service> {
    u8::try_from(s).ok().and_then(Service::from_u8)
}

/// Build into `out` leaving room for the NUL; the length or a negative
/// SBX_LOOKUP_B_* code.
fn build(out: Option<&mut [u8]>, f: impl FnOnce(&mut [u8]) -> Result<usize, BuildError>) -> c_int {
    let Some(out) = out else {
        return BuildError::TooLong.code();
    };
    let room = out.len() - 1;
    let r = match out.get_mut(..room) {
        Some(b) => f(b),
        None => Err(BuildError::TooLong),
    };
    match r {
        Ok(n) => {
            if let Some(z) = out.get_mut(n) {
                *z = 0;
            }
            c_int::try_from(n).unwrap_or(BuildError::TooLong.code())
        }
        Err(e) => {
            out.iter_mut().for_each(|b| *b = 0);
            e.code()
        }
    }
}

fn copy_text(dst: &mut [u8], s: &str) {
    dst.iter_mut().for_each(|b| *b = 0);
    let n = s.len().min(dst.len().saturating_sub(1));
    // cut at a character boundary
    let mut n2 = n;
    while n2 > 0 && !s.is_char_boundary(n2) {
        n2 -= 1;
    }
    if let (Some(d), Some(src)) = (dst.get_mut(..n2), s.as_bytes().get(..n2)) {
        d.copy_from_slice(src);
    }
}

fn read_text<const N: usize>(src: &[u8]) -> Text<N> {
    let end = src.iter().position(|&c| c == 0).unwrap_or(src.len());
    Text::from_str_lossy(core::str::from_utf8(src.get(..end).unwrap_or(&[])).unwrap_or(""))
}

fn to_c(r: &CallRecord, source: Service, fetched: u32) -> SbxLookupRec {
    let mut c = SbxLookupRec {
        dmr_id: r.dmr_id,
        fetched,
        source: source as i32,
        dxcc: r.dxcc,
        cq: r.cq,
        itu: r.itu,
        ..SbxLookupRec::default()
    };
    if let Some(p) = r.pos {
        c.has_pos = 1;
        c.lat_e6 = p.lat_e6;
        c.lon_e6 = p.lon_e6;
    }
    copy_text(&mut c.call, r.call.as_str());
    copy_text(&mut c.name, r.name.as_str());
    copy_text(&mut c.qth, r.qth.as_str());
    copy_text(&mut c.state, r.state.as_str());
    copy_text(&mut c.country, r.country.as_str());
    copy_text(&mut c.grid, r.grid.as_str());
    c
}

fn from_c(c: &SbxLookupRec) -> Option<Entry> {
    Some(Entry {
        source: svc(c.source)?,
        fetched_s: c.fetched,
        rec: CallRecord {
            call: read_text(&c.call),
            name: read_text(&c.name),
            qth: read_text(&c.qth),
            state: read_text(&c.state),
            country: read_text(&c.country),
            grid: read_text(&c.grid),
            pos: (c.has_pos != 0).then_some(Pos {
                lat_e6: c.lat_e6,
                lon_e6: c.lon_e6,
            }),
            dmr_id: c.dmr_id,
            dxcc: c.dxcc,
            cq: c.cq,
            itu: c.itu,
        },
    })
}

/// The service's host (HTTPS, port 443), or "" for an unknown service.
#[no_mangle]
pub extern "C" fn sbx_lookup_host(service: c_int) -> *const c_char {
    let s: &'static CStr = match svc(service) {
        Some(Service::Qrz) => c"xmldata.qrz.com",
        Some(Service::HamQth) => c"www.hamqth.com",
        Some(Service::RadioId) => c"radioid.net",
        Some(Service::AprsFi) => c"api.aprs.fi",
        None => c"",
    };
    debug_assert!(svc(service).is_none_or(|v| s.to_bytes() == v.host().as_bytes()));
    s.as_ptr()
}

/// The service's short name for screens, or "?".
#[no_mangle]
pub extern "C" fn sbx_lookup_name(service: c_int) -> *const c_char {
    let s: &'static CStr = match svc(service) {
        Some(Service::Qrz) => c"QRZ",
        Some(Service::HamQth) => c"HamQTH",
        Some(Service::RadioId) => c"RadioID",
        Some(Service::AprsFi) => c"aprs.fi",
        None => c"?",
    };
    s.as_ptr()
}

/// The User-Agent header value for every request.
#[no_mangle]
pub extern "C" fn sbx_lookup_user_agent() -> *const c_char {
    const UA: &CStr = c"ShackBox/0.1 (+https://github.com/bwattendorf/ShackBox)";
    debug_assert_eq!(UA.to_bytes(), lookups::USER_AGENT.as_bytes());
    UA.as_ptr()
}

/// The credit line to show with aprs.fi's data.
#[no_mangle]
pub extern "C" fn sbx_lookup_aprsfi_credit() -> *const c_char {
    c"Data: aprs.fi (https://aprs.fi/)".as_ptr()
}

/// The login path for QRZ or HamQTH into `out` (NUL-terminated): its
/// length, or SBX_LOOKUP_B_*. It holds the password: send over TLS only,
/// never log it (log `sbx_lookup_redact`'s copy).
///
/// # Safety
/// Strings NUL-terminated or null; `out` valid for `size` bytes or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_login_path(
    service: c_int,
    user: *const c_char,
    pass: *const c_char,
    out: *mut c_char,
    size: u32,
) -> c_int {
    // SAFETY: caller's contract.
    let (user, pass, out) = unsafe { (cstr(user), cstr(pass), out_buf(out, size)) };
    let login = match (user, pass) {
        (Some(u), Some(p)) => Login::new(u, p).unwrap_or_default(),
        _ => Login::default(),
    };
    match svc(service) {
        Some(Service::Qrz) => build(out, |b| qrz::login_path(&login, b)),
        Some(Service::HamQth) => build(out, |b| hamqth::login_path(&login, b)),
        _ => build(out, |_| Err(BuildError::NotOffered)),
    }
}

/// One station's lookup path: QRZ and HamQTH take the session key, aprs.fi
/// the API key (position), RadioID none (`secret` may be null). Its
/// length, or SBX_LOOKUP_B_*. TLS only; log only the redacted copy.
///
/// # Safety
/// Strings NUL-terminated or null; `out` valid for `size` bytes or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_call_path(
    service: c_int,
    secret: *const c_char,
    call: *const c_char,
    out: *mut c_char,
    size: u32,
) -> c_int {
    // SAFETY: caller's contract.
    let (secret, call, out) =
        unsafe { (cstr(secret), cstr(call).unwrap_or(""), out_buf(out, size)) };
    let key = secret.and_then(SessionKey::parse).unwrap_or_default();
    match svc(service) {
        Some(Service::Qrz) => build(out, |b| qrz::call_path(&key, call, b)),
        Some(Service::HamQth) => build(out, |b| hamqth::call_path(&key, call, b)),
        Some(Service::AprsFi) => build(out, |b| aprsfi::path(aprsfi::What::Loc, &key, call, b)),
        Some(Service::RadioId) => build(out, |b| radioid::call_path(call, b)),
        None => build(out, |_| Err(BuildError::NotOffered)),
    }
}

/// aprs.fi's weather path for one station.
///
/// # Safety
/// As `sbx_lookup_call_path`.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_wx_path(
    api_key: *const c_char,
    call: *const c_char,
    out: *mut c_char,
    size: u32,
) -> c_int {
    // SAFETY: caller's contract.
    let (key, call, out) = unsafe { (cstr(api_key), cstr(call).unwrap_or(""), out_buf(out, size)) };
    let key = key.and_then(ApiKey::parse).unwrap_or_default();
    build(out, |b| aprsfi::path(aprsfi::What::Wx, &key, call, b))
}

/// RadioID's path for one DMR ID.
///
/// # Safety
/// `out` valid for `size` bytes or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_id_path(dmr_id: u32, out: *mut c_char, size: u32) -> c_int {
    // SAFETY: caller's contract.
    let out = unsafe { out_buf(out, size) };
    build(out, |b| radioid::id_path(dmr_id, b))
}

/// A copy of `path` with every secret replaced by `***` (NUL-terminated,
/// cut to fit): the only form of a path that may be logged or shown.
/// Returns its length, or -1.
///
/// # Safety
/// `path` NUL-terminated or null; `out` valid for `size` bytes or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_redact(
    service: c_int,
    path: *const c_char,
    out: *mut c_char,
    size: u32,
) -> c_int {
    // SAFETY: caller's contract.
    let (path, out) = unsafe { (cstr(path), out_buf(out, size)) };
    let (Some(s), Some(path), Some(out)) = (svc(service), path, out) else {
        return -1;
    };
    let room = out.len() - 1;
    let n = out
        .get_mut(..room)
        .map_or(0, |b| url::redact(s, path.as_bytes(), b));
    if let Some(z) = out.get_mut(n) {
        *z = 0;
    }
    c_int::try_from(n).unwrap_or(-1)
}

/// A QRZ or HamQTH login answer: 0 and the session key in `key` (keep it
/// secret), or SBX_LOOKUP_E_*. `msg` (may be null) gets the service's
/// words for the operator: QRZ's Error or Message, HamQTH's error.
///
/// # Safety
/// `body` valid for `len` bytes; `key`/`msg` valid for their sizes or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_parse_session(
    service: c_int,
    body: *const u8,
    len: u32,
    key: *mut c_char,
    key_size: u32,
    msg: *mut c_char,
    msg_size: u32,
) -> c_int {
    // SAFETY: caller's contract.
    let (body, key, msg) = unsafe {
        (
            bytes(body, len),
            out_buf(key, key_size),
            out_buf(msg, msg_size),
        )
    };
    let Some(body) = body else {
        return Fail::Malformed.code();
    };
    let (r, words): (Result<SessionKey, Fail>, Text<96>) = match svc(service) {
        Some(Service::Qrz) => match qrz::parse_session(body) {
            Ok(s) => {
                let words = if s.error.is_empty() {
                    s.message
                } else {
                    s.error
                };
                match s.fail() {
                    None => (Ok(s.key), words),
                    Some(f) => (Err(f), words),
                }
            }
            Err(f) => (Err(f), Text::new()),
        },
        Some(Service::HamQth) => match hamqth::parse_session(body) {
            Ok(k) => (Ok(k), Text::new()),
            Err((f, e)) => (Err(f), e),
        },
        _ => (Err(Fail::Malformed), Text::new()),
    };
    if let Some(m) = msg {
        copy_text(m, words.as_str());
    }
    match r {
        Ok(k) => match key {
            Some(dst) if k.expose().len() < dst.len() => {
                copy_text(dst, k.expose());
                0
            }
            Some(dst) => {
                dst.iter_mut().for_each(|b| *b = 0);
                Fail::Malformed.code()
            }
            None => Fail::Malformed.code(),
        },
        Err(f) => {
            if let Some(dst) = key {
                dst.iter_mut().for_each(|b| *b = 0);
            }
            f.code()
        }
    }
}

/// A lookup's answer as a record (QRZ, HamQTH, RadioID's first user,
/// aprs.fi's position): 0, or SBX_LOOKUP_E_*. `fetched` is now, for the
/// cache.
///
/// # Safety
/// `body` valid for `len` bytes; `out` valid or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_parse_call(
    service: c_int,
    body: *const u8,
    len: u32,
    now: u32,
    out: *mut SbxLookupRec,
) -> c_int {
    // SAFETY: caller's contract.
    let body = unsafe { bytes(body, len) };
    let (Some(body), Some(s)) = (body, svc(service)) else {
        return Fail::Malformed.code();
    };
    if out.is_null() {
        return Fail::Malformed.code();
    }
    let r = match s {
        Service::Qrz => qrz::parse_call(body),
        Service::HamQth => hamqth::parse_call(body),
        Service::AprsFi => aprsfi::parse_loc(body).map(|l| l.to_record()),
        Service::RadioId => {
            let mut one = [CallRecord::default(); 1];
            radioid::parse_users(body, &mut one).map(|_| one[0])
        }
    };
    match r {
        Ok(rec) => {
            // SAFETY: checked non-null; caller's contract.
            unsafe { *out = to_c(&rec, s, now) };
            0
        }
        Err(f) => f.code(),
    }
}

/// aprs.fi's `what=loc` answer in full: 0, or SBX_LOOKUP_E_*.
///
/// # Safety
/// `body` valid for `len` bytes; `out` valid or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_parse_aprs_loc(
    body: *const u8,
    len: u32,
    out: *mut SbxLookupAprs,
) -> c_int {
    // SAFETY: caller's contract.
    let Some(body) = (unsafe { bytes(body, len) }) else {
        return Fail::Malformed.code();
    };
    if out.is_null() {
        return Fail::Malformed.code();
    }
    match aprsfi::parse_loc(body) {
        Ok(l) => {
            // SAFETY: checked non-null.
            unsafe { *out = aprs_to_c(&l) };
            0
        }
        Err(f) => f.code(),
    }
}

fn aprs_to_c(l: &AprsLoc) -> SbxLookupAprs {
    let mut c = SbxLookupAprs {
        lat_e6: l.pos.lat_e6,
        lon_e6: l.pos.lon_e6,
        time: l.time,
        lasttime: l.lasttime,
        course: l.course.map_or(-1, i32::from),
        speed_kmh_x10: l
            .speed_kmh_x10
            .and_then(|s| i32::try_from(s).ok())
            .unwrap_or(-1),
        alt_m: l.alt_m.unwrap_or(0),
        has_alt: i32::from(l.alt_m.is_some()),
        name: [0; 13],
        symbol: [0; 3],
        comment: [0; 65],
    };
    copy_text(&mut c.name, l.name.as_str());
    copy_text(&mut c.symbol, l.symbol.as_str());
    copy_text(&mut c.comment, l.comment.as_str());
    c
}

/// aprs.fi's `what=wx` answer: 0, or SBX_LOOKUP_E_*.
///
/// # Safety
/// `body` valid for `len` bytes; `out` valid or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_parse_aprs_wx(
    body: *const u8,
    len: u32,
    out: *mut SbxLookupWx,
) -> c_int {
    // SAFETY: caller's contract.
    let Some(body) = (unsafe { bytes(body, len) }) else {
        return Fail::Malformed.code();
    };
    if out.is_null() {
        return Fail::Malformed.code();
    }
    match aprsfi::parse_wx(body) {
        Ok(w) => {
            // SAFETY: checked non-null.
            unsafe { *out = wx_to_c(&w) };
            0
        }
        Err(f) => f.code(),
    }
}

fn wx_to_c(w: &AprsWx) -> SbxLookupWx {
    let vals = [
        w.temp_c_x10,
        w.pressure_mbar_x10,
        w.humidity_pct,
        w.wind_dir_deg,
        w.wind_ms_x10,
        w.gust_ms_x10,
        w.rain_1h_mm_x10,
        w.rain_24h_mm_x10,
        w.rain_midnight_mm_x10,
        w.luminosity_wm2,
    ];
    let have = vals
        .iter()
        .enumerate()
        .fold(0u32, |h, (i, v)| h | (u32::from(v.is_some()) << i));
    let mut c = SbxLookupWx {
        time: w.time,
        have,
        temp_c_x10: w.temp_c_x10.unwrap_or(0),
        pressure_mbar_x10: w.pressure_mbar_x10.unwrap_or(0),
        humidity_pct: w.humidity_pct.unwrap_or(0),
        wind_dir_deg: w.wind_dir_deg.unwrap_or(0),
        wind_ms_x10: w.wind_ms_x10.unwrap_or(0),
        gust_ms_x10: w.gust_ms_x10.unwrap_or(0),
        rain_1h_mm_x10: w.rain_1h_mm_x10.unwrap_or(0),
        rain_24h_mm_x10: w.rain_24h_mm_x10.unwrap_or(0),
        rain_midnight_mm_x10: w.rain_midnight_mm_x10.unwrap_or(0),
        luminosity_wm2: w.luminosity_wm2.unwrap_or(0),
        name: [0; 13],
    };
    copy_text(&mut c.name, w.name.as_str());
    c
}

/// The bulk user list's header line: 0 (kept in `work` for the rows), or
/// -1 (also for a bad work).
///
/// # Safety
/// `work` as for `sbx_lookup_work_done`; `line` valid for `len` bytes or
/// null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_csv_header_in(
    work: *mut c_void,
    line: *const u8,
    len: u32,
) -> c_int {
    // SAFETY: caller's contract.
    let Some(st) = (unsafe { g(work) }) else {
        return -1;
    };
    // SAFETY: caller's contract.
    let line = unsafe { bytes(line, len) };
    st.csv = line.and_then(CsvColumns::from_header);
    if st.csv.is_some() {
        0
    } else {
        -1
    }
}

/// One data line of the list after its header: 0 and the user, or -1
/// (also for a bad work).
///
/// # Safety
/// `work` as for `sbx_lookup_work_done`; `line` valid for `len` bytes or
/// null; `out` valid or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_csv_row_in(
    work: *mut c_void,
    line: *const u8,
    len: u32,
    out: *mut SbxLookupRec,
) -> c_int {
    // SAFETY: caller's contract.
    let Some(st) = (unsafe { g(work) }) else {
        return -1;
    };
    // SAFETY: caller's contract.
    let line = unsafe { bytes(line, len) };
    let (Some(cols), Some(line)) = (st.csv, line) else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    match cols.row(line) {
        Some(u) => {
            // SAFETY: checked non-null.
            unsafe { *out = to_c(&u, Service::RadioId, 0) };
            0
        }
        None => -1,
    }
}

/// A record as the card cache's 192 bytes: SBX_LOOKUP_CACHE_LEN, or -1.
///
/// # Safety
/// `rec` valid or null; `buf` valid for `size` bytes or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_cache_pack(
    rec: *const SbxLookupRec,
    buf: *mut u8,
    size: u32,
) -> c_int {
    if rec.is_null() || buf.is_null() || (size as usize) < cache::RECORD_LEN {
        return -1;
    }
    // SAFETY: checked non-null; caller's contract.
    let Some(e) = from_c(unsafe { &*rec }) else {
        return -1;
    };
    if e.rec.call.is_empty() {
        return -1;
    }
    // SAFETY: caller's contract, size checked.
    let dst = unsafe { core::slice::from_raw_parts_mut(buf, cache::RECORD_LEN) };
    dst.copy_from_slice(&e.pack());
    cache::RECORD_LEN as c_int
}

/// 192 cache bytes back as a record: 0, or -1 (not a good record).
///
/// # Safety
/// `buf` valid for `len` bytes or null; `out` valid or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_cache_unpack(
    buf: *const u8,
    len: u32,
    out: *mut SbxLookupRec,
) -> c_int {
    // SAFETY: caller's contract.
    let Some(b) = (unsafe { bytes(buf, len) }) else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    match Entry::unpack(b) {
        Some(e) => {
            // SAFETY: checked non-null.
            unsafe { *out = to_c(&e.rec, e.source, e.fetched_s) };
            0
        }
        None => -1,
    }
}

/// 1 if a cached record is still fresh at `now`, else 0.
///
/// # Safety
/// `rec` valid or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_cache_fresh(rec: *const SbxLookupRec, now: u32) -> c_int {
    if rec.is_null() {
        return 0;
    }
    // SAFETY: checked non-null.
    from_c(unsafe { &*rec }).is_some_and(|e| e.is_fresh(now)) as c_int
}

/// The freshest good record for `call` from `service` in a cache file's
/// bytes: 0 and the record, or -1 none.
///
/// # Safety
/// `file` valid for `len` bytes or null; `call` NUL-terminated or null;
/// `out` valid or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_cache_find(
    file: *const u8,
    len: u32,
    service: c_int,
    call: *const c_char,
    out: *mut SbxLookupRec,
) -> c_int {
    // SAFETY: caller's contract.
    let (file, call) = unsafe { (bytes(file, len), cstr(call)) };
    let (Some(file), Some(call), Some(s)) = (file, call, svc(service)) else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    match cache::find(file, s, call) {
        Some(e) => {
            // SAFETY: checked non-null.
            unsafe { *out = to_c(&e.rec, e.source, e.fetched_s) };
            0
        }
        None => -1,
    }
}

/// Which slot (0..slots) of a cache file a new answer for `call` from
/// `service` goes to; -1 on bad arguments.
///
/// # Safety
/// `file` valid for `len` bytes or null; `call` NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_cache_slot(
    file: *const u8,
    len: u32,
    slots: u32,
    service: c_int,
    call: *const c_char,
) -> c_int {
    // SAFETY: caller's contract.
    let (file, call) = unsafe { (bytes(file, len).unwrap_or(&[]), cstr(call)) };
    let (Some(call), Some(s)) = (call, svc(service)) else {
        return -1;
    };
    if slots == 0 {
        return -1;
    }
    c_int::try_from(cache::slot_for(file, slots as usize, s, call)).unwrap_or(-1)
}

/// Back to the start: every service off, nothing heard (a bad work: nothing).
///
/// # Safety
/// `work` as for `sbx_lookup_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_reset_in(work: *mut c_void) {
    // SAFETY: caller's contract.
    if let Some(st) = unsafe { g(work) } {
        st.policy = Policy::new();
        st.csv = None;
    }
}

/// The operator's setting for `service` and whether its credentials are
/// entered (both from the radio's settings).
///
/// # Safety
/// `work` as for `sbx_lookup_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_configure_in(
    work: *mut c_void,
    service: c_int,
    on: c_int,
    have_credentials: c_int,
) {
    // SAFETY: caller's contract.
    if let (Some(st), Some(s)) = (unsafe { g(work) }, svc(service)) {
        st.policy.configure(s, on != 0, have_credentials != 0);
    }
}

/// A decoder heard `call` at `now`.
///
/// # Safety
/// `work` as for `sbx_lookup_work_done`; `call` NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_heard_call_in(
    work: *mut c_void,
    call: *const c_char,
    now: u32,
) {
    // SAFETY: caller's contract.
    if let (Some(st), Some(c)) = (unsafe { g(work) }, unsafe { cstr(call) }) {
        st.policy.heard_call(c, now);
    }
}

/// A DMR decoder heard `dmr_id` at `now`.
///
/// # Safety
/// `work` as for `sbx_lookup_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_heard_id_in(work: *mut c_void, dmr_id: u32, now: u32) {
    // SAFETY: caller's contract.
    if let Some(st) = unsafe { g(work) } {
        st.policy.heard_id(dmr_id, now);
    }
}

/// May `service` be asked about `call` (or, with `call` null, the DMR ID)
/// now? SBX_LOOKUP_GO (0) or the reason; with SBX_LOOKUP_WAIT,
/// `*wait_s` (if not null) gets the seconds left. `cached` is the cache's
/// record for it (or null). A bad work: SBX_LOOKUP_OFF, never GO.
///
/// # Safety
/// `work` as for `sbx_lookup_work_done`; `call` NUL-terminated or null;
/// `cached`, `wait_s` valid or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_check_in(
    work: *mut c_void,
    service: c_int,
    call: *const c_char,
    dmr_id: u32,
    now: u32,
    have_tls: c_int,
    cached: *const SbxLookupRec,
    wait_s: *mut u32,
) -> c_int {
    if !wait_s.is_null() {
        // SAFETY: checked non-null.
        unsafe { *wait_s = 0 };
    }
    // SAFETY: caller's contract.
    let Some(st) = (unsafe { g(work) }) else {
        return Decision::Off.code();
    };
    let Some(s) = svc(service) else {
        return Decision::Off.code();
    };
    // SAFETY: caller's contract.
    let subject = match unsafe { cstr(call) } {
        Some(c) => Subject::Call(c),
        None => Subject::DmrId(dmr_id),
    };
    // SAFETY: caller's contract.
    let entry = if cached.is_null() {
        None
    } else {
        from_c(unsafe { &*cached })
    };
    let d = st
        .policy
        .check(s, subject, now, have_tls != 0, entry.as_ref());
    if !wait_s.is_null() {
        // SAFETY: checked non-null.
        unsafe { *wait_s = if let Decision::Wait(w) = d { w } else { 0 } };
    }
    d.code()
}

/// Words for a SBX_LOOKUP_GO.. code.
#[no_mangle]
pub extern "C" fn sbx_lookup_decision_text(code: c_int) -> *const c_char {
    let s: &'static CStr = match code {
        0 => c"ready",
        1 => c"off",
        2 => c"no login entered",
        3 => c"needs HTTPS",
        4 => c"only stations heard are looked up",
        5 => c"from the card",
        6 => c"today's lookups used up",
        7 => c"waiting",
        _ => c"?",
    };
    s.as_ptr()
}

/// A request to `service` went out at `now` (after SBX_LOOKUP_GO).
///
/// # Safety
/// `work` as for `sbx_lookup_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_sent_in(work: *mut c_void, service: c_int, now: u32) {
    // SAFETY: caller's contract.
    if let (Some(st), Some(s)) = (unsafe { g(work) }, svc(service)) {
        st.policy.sent(s, now);
    }
}

/// Its outcome: `answered` 1 for any answer from the service (a record,
/// not found, a refused login), 0 for none or a server error.
///
/// # Safety
/// `work` as for `sbx_lookup_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_lookup_done_in(
    work: *mut c_void,
    service: c_int,
    answered: c_int,
    now: u32,
) {
    // SAFETY: caller's contract.
    if let (Some(st), Some(s)) = (unsafe { g(work) }, svc(service)) {
        st.policy.done(s, answered != 0, now);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn s(p: *const c_char) -> &'static str {
        // SAFETY: the functions return static C strings.
        unsafe { CStr::from_ptr(p) }.to_str().unwrap_or("")
    }

    #[test]
    fn static_strings_match_the_crate() {
        for v in Service::ALL {
            assert_eq!(s(sbx_lookup_host(v as c_int)), v.host());
            assert_eq!(s(sbx_lookup_name(v as c_int)), v.name());
        }
        assert_eq!(s(sbx_lookup_host(9)), "");
        assert_eq!(s(sbx_lookup_user_agent()), lookups::USER_AGENT);
        assert_eq!(s(sbx_lookup_aprsfi_credit()), aprsfi::CREDIT);
        for d in [
            Decision::Go,
            Decision::Off,
            Decision::NoCredentials,
            Decision::NoTls,
            Decision::NotHeard,
            Decision::Fresh,
            Decision::DailyCap,
            Decision::Wait(3),
        ] {
            assert_eq!(s(sbx_lookup_decision_text(d.code())), d.text());
        }
    }

    #[test]
    fn record_round_trip_through_c() {
        let r = CallRecord {
            call: Text::from_str_lossy("K1ABC"),
            name: Text::from_str_lossy("Pat \u{e9}xample with a long name over forty"),
            pos: Some(Pos {
                lat_e6: 1,
                lon_e6: -2,
            }),
            ..CallRecord::default()
        };
        let c = to_c(&r, Service::HamQth, 77);
        let e = from_c(&c).expect("back");
        assert_eq!(e.rec, r);
        assert_eq!((e.source, e.fetched_s), (Service::HamQth, 77));
    }

    /// A work never made, done, NULL or short is refused by every call
    /// (a check says OFF, never GO), never a panic; a made one at an odd
    /// address keeps the rules: a heard call may be looked up.
    #[test]
    fn lent_state_refused_until_made_and_after_done() {
        let need = sbx_lookup_work_size();
        let mut m = vec![0u8; need as usize + 3];
        let p = m[3..].as_mut_ptr().cast::<c_void>();
        assert_eq!(
            unsafe { sbx_lookup_work_init(core::ptr::null_mut(), need) },
            work::WORK_NULL
        );
        assert_eq!(
            unsafe { sbx_lookup_work_init(p, need - 1) },
            work::WORK_SMALL
        );
        let q = Service::HamQth as c_int;
        let t = 1_798_000_000u32;
        let mut wait = 9u32;
        for w in [p, core::ptr::null_mut()] {
            unsafe {
                sbx_lookup_reset_in(w);
                sbx_lookup_configure_in(w, q, 1, 1);
                sbx_lookup_heard_call_in(w, c"K1ABC".as_ptr(), t);
                sbx_lookup_heard_id_in(w, 3_100_000, t);
                sbx_lookup_sent_in(w, q, t);
                sbx_lookup_done_in(w, q, 1, t);
                assert_eq!(
                    sbx_lookup_check_in(
                        w,
                        q,
                        c"K1ABC".as_ptr(),
                        0,
                        t,
                        1,
                        core::ptr::null(),
                        &mut wait
                    ),
                    Decision::Off.code()
                );
                assert_eq!(wait, 0);
                assert_eq!(
                    sbx_lookup_csv_header_in(w, b"RADIO_ID,CALLSIGN".as_ptr(), 17),
                    -1
                );
            }
        }
        assert_eq!(unsafe { sbx_lookup_work_init(p, need) }, 0);
        unsafe {
            assert_eq!(
                sbx_lookup_check_in(
                    p,
                    q,
                    c"K1ABC".as_ptr(),
                    0,
                    t,
                    1,
                    core::ptr::null(),
                    &mut wait
                ),
                Decision::Off.code()
            );
            sbx_lookup_configure_in(p, q, 1, 1);
            assert_eq!(
                sbx_lookup_check_in(
                    p,
                    q,
                    c"K1ABC".as_ptr(),
                    0,
                    t,
                    1,
                    core::ptr::null(),
                    &mut wait
                ),
                Decision::NotHeard.code()
            );
            sbx_lookup_heard_call_in(p, c"K1ABC".as_ptr(), t);
            assert_eq!(
                sbx_lookup_check_in(
                    p,
                    q,
                    c"K1ABC".as_ptr(),
                    0,
                    t,
                    1,
                    core::ptr::null(),
                    &mut wait
                ),
                Decision::Go.code()
            );
            sbx_lookup_work_done(p);
            assert_eq!(
                sbx_lookup_check_in(
                    p,
                    q,
                    c"K1ABC".as_ptr(),
                    0,
                    t,
                    1,
                    core::ptr::null(),
                    &mut wait
                ),
                Decision::Off.code()
            );
        }
    }

    #[test]
    fn copy_text_cuts_at_a_character_boundary() {
        let mut d = [0xFFu8; 5];
        copy_text(&mut d, "abc\u{e9}");
        assert_eq!(&d, b"abc\0\0");
    }
}
