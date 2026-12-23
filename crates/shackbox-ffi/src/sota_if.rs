//! C interface for SOTA spotting (see `include/shackbox_sota.h` and the
//! `sotaspot` crate): summit reference checks, a queue of spots waiting
//! for Wi-Fi, the request body and headers, and the spot list reader.
//!
//! **No network code, and nothing may connect yet:** SOTA's API terms
//! require the SOTA team's prior approval for software written with AI,
//! which ShackBox does not have (docs/cloud/sota-spot.md).
//!
//! The queue and the read list (about 10 kB) live in memory the caller
//! lends: `sbx_sota_work_size`, `sbx_sota_work_init`, the `*_in` calls,
//! `sbx_sota_work_done` before it is freed. The sign-in token is passed in
//! for each request and never kept. Integers and pointers only; one task.

use core::ffi::{c_char, c_int, c_void};
use sotaspot::auth;
use sotaspot::list::{self, ListSummary, ListedSpot};
use sotaspot::queue::{Failure, Handle, Lost, Outcome, Policy, Queue};
use sotaspot::reference::SummitRef;
use sotaspot::spot::{SpotRequest, BODY_MAX};
use sotaspot::text::Out;

use crate::work;

/// Spots the queue holds.
pub const QUEUE_LEN: usize = 16;
/// Spots one list read keeps.
pub const LIST_LEN: usize = 24;

/// The work area is not one `sbx_sota_work_init` made.
pub const SBX_SOTA_BAD_WORK: c_int = -9;
/// The output buffer is too small.
pub const SBX_SOTA_TOO_SMALL: c_int = -15;
/// The token is empty, too long or has a space, CR, LF or non-ASCII byte.
pub const SBX_SOTA_BAD_TOKEN: c_int = -20;
/// The handle names no spot in the queue.
pub const SBX_SOTA_NO_SPOT: c_int = -30;
/// The queue is full: the spot was not taken (the caller still has it).
pub const SBX_SOTA_FULL: c_int = -31;
/// A pointer was NULL or a text had no NUL within its limit.
pub const SBX_SOTA_BAD_ARG: c_int = -32;
/// The answer is not a spot list (not a JSON array, or broken).
pub const SBX_SOTA_BAD_LIST: c_int = -33;

/// C: `sbx_sota_spot`.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SbxSotaSpot {
    pub id: u64,
    pub freq_hz: u64,
    /// Seconds since 1970 UTC; `i64::MIN` when the time did not read.
    pub time_utc: i64,
    pub spotter: [u8; 16],
    pub activator: [u8; 16],
    pub activator_name: [u8; 32],
    /// "W1/HA-001", or "" when the two parts do not form a reference.
    pub summit: [u8; 12],
    pub assoc: [u8; 9],
    pub summit_code: [u8; 9],
    pub mode: [u8; 8],
    pub comments: [u8; 64],
    pub summit_details: [u8; 64],
    pub time: [u8; 20],
}

/// C: `sbx_sota_lost`.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub struct SbxSotaLost {
    pub freq_hz: u64,
    /// SBX_SOTA_LOST_*.
    pub reason: i32,
    pub tries: u32,
    pub activator: [u8; 16],
    pub summit: [u8; 12],
}

/// C: `sbx_sota_stats`.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub struct SbxSotaStats {
    pub waiting: u32,
    pub queued: u32,
    pub sent: u32,
    pub failures: u32,
    pub full: u32,
    pub rejected: u32,
    pub gave_up: u32,
    pub expired: u32,
}

struct State {
    q: Queue<QUEUE_LEN>,
    spots: [ListedSpot; LIST_LEN],
    sum: ListSummary,
}

const TAG: u32 = 0x534F_5441; // "SOTA"

/// # Safety
/// `work` is null or an area given to `sbx_sota_work_init` (not freed).
unsafe fn g<'a>(work: *mut c_void) -> Option<&'a mut State> {
    // SAFETY: as the caller promises.
    unsafe { work::get::<State>(work, TAG) }
}

/// The bytes of a C text, if `p` is not NULL and has a NUL within `max`
/// bytes (never reads past it).
///
/// # Safety
/// `p` is null or readable up to its NUL or `max + 1` bytes.
unsafe fn ctext<'a>(p: *const c_char, max: usize) -> Option<&'a [u8]> {
    if p.is_null() {
        return None;
    }
    let mut n = 0;
    // SAFETY: each byte read is at or before the NUL, within max + 1.
    while unsafe { *p.add(n) } != 0 {
        n += 1;
        if n > max {
            return None;
        }
    }
    // SAFETY: n bytes before the NUL are readable.
    Some(unsafe { core::slice::from_raw_parts(p.cast::<u8>(), n) })
}

/// # Safety
/// `p` is null or `len` readable bytes.
unsafe fn bytes<'a>(p: *const u8, len: u32) -> Option<&'a [u8]> {
    if p.is_null() {
        return (len == 0).then_some(&[]);
    }
    // SAFETY: as the caller promises.
    Some(unsafe { core::slice::from_raw_parts(p, len as usize) })
}

/// # Safety
/// `out` is null or `len` writable bytes.
unsafe fn out_buf<'a>(out: *mut c_char, len: u32) -> Option<&'a mut [u8]> {
    if out.is_null() || len == 0 {
        return None;
    }
    // SAFETY: as the caller promises.
    Some(unsafe { core::slice::from_raw_parts_mut(out.cast::<u8>(), len as usize) })
}

/// Copy `src` and a NUL into `dst`, cutting to fit (dst never empty).
fn fill<const N: usize>(dst: &mut [u8; N], src: &[u8]) {
    let n = src.len().min(N.saturating_sub(1));
    for (d, s) in dst.iter_mut().zip(src.iter().take(n)) {
        *d = *s;
    }
    for d in dst.iter_mut().skip(n) {
        *d = 0;
    }
}

/// Write `f`'s bytes and a NUL into `out`; their length or a refusal.
///
/// # Safety
/// `out` is null or `len` writable bytes.
unsafe fn write_c(out: *mut c_char, len: u32, f: impl FnOnce(&mut [u8]) -> Option<usize>) -> c_int {
    // SAFETY: as the caller promises.
    let Some(buf) = (unsafe { out_buf(out, len) }) else {
        return SBX_SOTA_BAD_ARG;
    };
    let room = buf.len() - 1;
    let n = match buf.get_mut(..room).and_then(f) {
        Some(n) => n,
        None => {
            if let Some(b) = buf.first_mut() {
                *b = 0;
            }
            return SBX_SOTA_TOO_SMALL;
        }
    };
    if let Some(b) = buf.get_mut(n) {
        *b = 0;
    }
    n as c_int
}

/// Bytes `sbx_sota_work_init` needs.
#[no_mangle]
pub extern "C" fn sbx_sota_work_size() -> u32 {
    work::size::<State>()
}

/// Make an empty queue (default policy) and list in `mem`. 0, -1 NULL,
/// -2 `len` short.
///
/// # Safety
/// `mem` is null or `len` writable bytes, the caller's until
/// `sbx_sota_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; each field written in place.
    unsafe {
        work::place::<State>(mem, len, TAG, |p| {
            core::ptr::addr_of_mut!((*p).q).write(Queue::new(Policy::DEFAULT));
            core::ptr::addr_of_mut!((*p).spots).write([ListedSpot::default(); LIST_LEN]);
            core::ptr::addr_of_mut!((*p).sum).write(ListSummary::default());
        })
    }
}

/// Mark `work` unused (queued spots are gone: send or save them first).
///
/// # Safety
/// `work` is null or an area given to `sbx_sota_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<State>(work, TAG) }
}

/// Check a summit reference and write it in capitals ("W1/HA-001") into
/// `out`. Its length, or -1 empty, -2 no "/", -3 association, -4 region,
/// -5 no "-", -6 number, SBX_SOTA_BAD_ARG, SBX_SOTA_TOO_SMALL (12 bytes
/// always do).
///
/// # Safety
/// `r` is null or a NUL-terminated text; `out` null or `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_ref_check(r: *const c_char, out: *mut c_char, len: u32) -> c_int {
    // SAFETY: as documented.
    let Some(r) = (unsafe { ctext(r, 64) }) else {
        return SBX_SOTA_BAD_ARG;
    };
    match SummitRef::parse(r) {
        Ok(s) => {
            let t = s.full();
            // SAFETY: as documented.
            unsafe {
                write_c(out, len, |b| {
                    let mut o = Out::new(b);
                    o.put(t.as_bytes());
                    o.done()
                })
            }
        }
        Err(e) => e.code(),
    }
}

/// Set the retry policy (each value kept within bounds: first retry
/// 5..3600 s, longest wait first..3600 s, 1..20 tries, age 60..86400 s).
///
/// # Safety
/// `work` as for `sbx_sota_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_set_policy_in(
    work: *mut c_void,
    first_s: u32,
    max_s: u32,
    tries: u32,
    max_age_s: u32,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    s.q.set_policy(Policy {
        first_retry_s: first_s,
        max_retry_s: max_s,
        max_tries: tries.min(255) as u8,
        max_age_s,
    });
    0
}

/// Queue a spot (to be tried when online). Its handle (> 0), or a field
/// error (-1..-6 summit, -10 activator, -11 poster, -12 frequency, -13
/// mode, -14 comment), SBX_SOTA_FULL (not taken), SBX_SOTA_BAD_ARG,
/// SBX_SOTA_BAD_WORK.
///
/// # Safety
/// `work` as for `sbx_sota_work_done`; the texts NUL-terminated
/// (`comments` may be NULL for none).
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_queue_in(
    work: *mut c_void,
    activator: *const c_char,
    summit: *const c_char,
    freq_hz: u64,
    mode: *const c_char,
    comments: *const c_char,
    poster: *const c_char,
    now_s: u32,
) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    // SAFETY: as documented.
    let texts = unsafe {
        (
            ctext(activator, 64),
            ctext(summit, 64),
            ctext(mode, 64),
            if comments.is_null() {
                Some(&b""[..])
            } else {
                ctext(comments, 256)
            },
            ctext(poster, 64),
        )
    };
    let (Some(a), Some(r), Some(m), Some(c), Some(p)) = texts else {
        return SBX_SOTA_BAD_ARG;
    };
    let spot = match SpotRequest::new(a, r, freq_hz, m, c, p) {
        Ok(sp) => sp,
        Err(e) => return e.code(),
    };
    match s.q.push(&spot, now_s) {
        Ok(h) => h.raw() as i32,
        Err(_) => SBX_SOTA_FULL,
    }
}

/// The handle of the spot to send now (0 for none; none while `online` is
/// 0). It stays queued until `sbx_sota_sent_in` or `sbx_sota_failed_in`.
///
/// # Safety
/// `work` as for `sbx_sota_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_next_in(work: *mut c_void, now_s: u32, online: c_int) -> i32 {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    s.q.next(now_s, online != 0).map_or(0, |h| h.raw() as i32)
}

/// When the next spot is due: 1 and `*at` set, or 0 when none wait.
///
/// # Safety
/// `work` as for `sbx_sota_work_done`; `at` null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_next_due_in(
    work: *mut c_void,
    now_s: u32,
    at: *mut u32,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    match s.q.next_due(now_s) {
        Some(t) => {
            if !at.is_null() {
                // SAFETY: as documented.
                unsafe { *at = t };
            }
            1
        }
        None => 0,
    }
}

fn handle(h: i32) -> Option<Handle> {
    (h > 0).then(|| Handle::from_raw(h as u32))
}

/// The JSON request body of a queued spot into `out` (NUL added; 321
/// bytes always do). Its length, SBX_SOTA_NO_SPOT, SBX_SOTA_TOO_SMALL.
///
/// # Safety
/// `work` as for `sbx_sota_work_done`; `out` null or `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_body_in(
    work: *mut c_void,
    h: i32,
    out: *mut c_char,
    len: u32,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    let Some(spot) = handle(h).and_then(|h| s.q.get(h)) else {
        return SBX_SOTA_NO_SPOT;
    };
    // SAFETY: as documented.
    unsafe { write_c(out, len, |b| spot.write_body(b).ok()) }
}

/// The two request header lines carrying the caller's token into `out`
/// (for the request ONLY: never show or log them). Length,
/// SBX_SOTA_BAD_TOKEN, SBX_SOTA_TOO_SMALL, SBX_SOTA_BAD_ARG.
///
/// # Safety
/// `token` null or `token_len` bytes; `out` null or `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_auth_headers(
    token: *const u8,
    token_len: u32,
    out: *mut c_char,
    len: u32,
) -> c_int {
    // SAFETY: as documented.
    let Some(t) = (unsafe { bytes(token, token_len) }) else {
        return SBX_SOTA_BAD_ARG;
    };
    if !auth::token_ok(t) {
        return SBX_SOTA_BAD_TOKEN;
    }
    // SAFETY: as documented.
    unsafe { write_c(out, len, |b| auth::write_headers(t, b).ok()) }
}

/// What a screen shows for the token: "(none)" or "********".
///
/// # Safety
/// `token` null or `token_len` bytes; `out` null or `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_mask(
    token: *const u8,
    token_len: u32,
    out: *mut c_char,
    len: u32,
) -> c_int {
    // SAFETY: as documented.
    let t = unsafe { bytes(token, token_len) }.unwrap_or(&[]);
    // SAFETY: as documented.
    unsafe { write_c(out, len, |b| auth::mask(t, b).ok()) }
}

/// The spot went out (the server took it): out of the queue. 0 or
/// SBX_SOTA_NO_SPOT.
///
/// # Safety
/// `work` as for `sbx_sota_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_sent_in(work: *mut c_void, h: i32) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    match handle(h) {
        Some(h) if s.q.sent(h) => 0,
        _ => SBX_SOTA_NO_SPOT,
    }
}

fn lost_rec(spot: &SpotRequest, why: Lost, tries: u32) -> SbxSotaLost {
    let mut l = SbxSotaLost {
        freq_hz: spot.freq_hz,
        reason: why.code(),
        tries,
        ..SbxSotaLost::default()
    };
    fill(&mut l.activator, spot.activator.as_bytes());
    fill(&mut l.summit, spot.summit.full().as_bytes());
    l
}

/// A try failed (`rejected` 1: the server refused this spot for good; 0:
/// try again later). 1 kept, `*retry_at` set; 2 taken out, `*lost` filled
/// (tell the operator); SBX_SOTA_NO_SPOT.
///
/// # Safety
/// `work` as for `sbx_sota_work_done`; `retry_at`, `lost` null or
/// writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_failed_in(
    work: *mut c_void,
    h: i32,
    now_s: u32,
    rejected: c_int,
    retry_at: *mut u32,
    lost: *mut SbxSotaLost,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    let Some(h) = handle(h) else {
        return SBX_SOTA_NO_SPOT;
    };
    let tries = s.q.tries(h).map_or(0, |t| u32::from(t) + 1);
    let why = if rejected != 0 {
        Failure::Rejected
    } else {
        Failure::Retry
    };
    match s.q.failed(h, now_s, why) {
        Outcome::RetryAt(t) => {
            if !retry_at.is_null() {
                // SAFETY: as documented.
                unsafe { *retry_at = t };
            }
            1
        }
        Outcome::Lost(spot, l) => {
            if !lost.is_null() {
                // SAFETY: as documented.
                unsafe { *lost = lost_rec(&spot, l, tries) };
            }
            2
        }
        Outcome::Unknown => SBX_SOTA_NO_SPOT,
    }
}

/// Take out one spot too old to send: 1 and `*lost` filled, 0 when none
/// (call until 0, about once a minute, online or not).
///
/// # Safety
/// `work` as for `sbx_sota_work_done`; `lost` null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_expired_in(
    work: *mut c_void,
    now_s: u32,
    lost: *mut SbxSotaLost,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    match s.q.pop_expired(now_s) {
        Some((spot, tries)) => {
            if !lost.is_null() {
                // SAFETY: as documented.
                unsafe { *lost = lost_rec(&spot, Lost::Expired, u32::from(tries)) };
            }
            1
        }
        None => 0,
    }
}

/// Take a spot out on the operator's say-so. 0 or SBX_SOTA_NO_SPOT.
///
/// # Safety
/// `work` as for `sbx_sota_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_cancel_in(work: *mut c_void, h: i32) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    match handle(h).and_then(|h| s.q.cancel(h)) {
        Some(_) => 0,
        None => SBX_SOTA_NO_SPOT,
    }
}

/// The queue's counts. 0 or SBX_SOTA_BAD_WORK / SBX_SOTA_BAD_ARG.
///
/// # Safety
/// `work` as for `sbx_sota_work_done`; `out` null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_stats_in(work: *mut c_void, out: *mut SbxSotaStats) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    if out.is_null() {
        return SBX_SOTA_BAD_ARG;
    }
    let t = s.q.stats();
    // SAFETY: as documented.
    unsafe {
        *out = SbxSotaStats {
            waiting: s.q.len() as u32,
            queued: t.queued,
            sent: t.sent,
            failures: t.failures,
            full: t.full,
            rejected: t.rejected,
            gave_up: t.gave_up,
            expired: t.expired,
        };
    }
    0
}

/// One status line for a screen or the log, e.g. "SOTA: 2 waiting, 5 sent,
/// 1 lost; login ********" (the token masked, never shown). Length or an
/// error.
///
/// # Safety
/// `work` as for `sbx_sota_work_done`; `token` null or `token_len` bytes;
/// `out` null or `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_status_in(
    work: *mut c_void,
    token: *const u8,
    token_len: u32,
    out: *mut c_char,
    len: u32,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    // SAFETY: as documented.
    let t = unsafe { bytes(token, token_len) }.unwrap_or(&[]);
    let st = s.q.stats();
    let lost =
        u64::from(st.full) + u64::from(st.rejected) + u64::from(st.gave_up) + u64::from(st.expired);
    let waiting = s.q.len() as u64;
    // SAFETY: as documented.
    unsafe {
        write_c(out, len, |b| {
            let mut m = [0u8; 8];
            let mn = auth::mask(t, &mut m).ok()?;
            let mut o = Out::new(b);
            o.put(b"SOTA: ");
            o.num(waiting);
            o.put(b" waiting, ");
            o.num(u64::from(st.sent));
            o.put(b" sent, ");
            o.num(lost);
            o.put(b" lost; login ");
            o.put(m.get(..mn)?);
            o.done()
        })
    }
}

/// Read a spot list answer (the whole body). The spots kept (up to 24;
/// earlier ones are replaced), or SBX_SOTA_BAD_LIST (none kept).
/// `*skipped` / `*more` (either may be NULL): entries that were not spots,
/// spots past the 24.
///
/// # Safety
/// `work` as for `sbx_sota_work_done`; `json` null or `len` bytes;
/// `skipped`, `more` null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_list_read_in(
    work: *mut c_void,
    json: *const u8,
    len: u32,
    skipped: *mut u32,
    more: *mut u32,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    // SAFETY: as documented.
    let Some(j) = (unsafe { bytes(json, len) }) else {
        return SBX_SOTA_BAD_ARG;
    };
    match list::read(j, &mut s.spots) {
        Ok(sum) => {
            s.sum = sum;
            // SAFETY: as documented.
            unsafe {
                if !skipped.is_null() {
                    *skipped = sum.skipped as u32;
                }
                if !more.is_null() {
                    *more = sum.more as u32;
                }
            }
            sum.count as c_int
        }
        Err(_) => {
            s.sum = ListSummary::default();
            SBX_SOTA_BAD_LIST
        }
    }
}

/// Spot `i` of the last list read into `*out`: 0, or SBX_SOTA_NO_SPOT
/// past the end.
///
/// # Safety
/// `work` as for `sbx_sota_work_done`; `out` null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sota_list_get_in(
    work: *mut c_void,
    i: u32,
    out: *mut SbxSotaSpot,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_SOTA_BAD_WORK;
    };
    if out.is_null() {
        return SBX_SOTA_BAD_ARG;
    }
    let i = i as usize;
    if i >= s.sum.count {
        return SBX_SOTA_NO_SPOT;
    }
    let Some(sp) = s.spots.get(i) else {
        return SBX_SOTA_NO_SPOT;
    };
    let mut c = SbxSotaSpot {
        id: sp.id,
        freq_hz: sp.freq_hz,
        time_utc: sp.time_utc().unwrap_or(i64::MIN),
        spotter: [0; 16],
        activator: [0; 16],
        activator_name: [0; 32],
        summit: [0; 12],
        assoc: [0; 9],
        summit_code: [0; 9],
        mode: [0; 8],
        comments: [0; 64],
        summit_details: [0; 64],
        time: [0; 20],
    };
    fill(&mut c.spotter, sp.spotter.as_bytes());
    fill(&mut c.activator, sp.activator.as_bytes());
    fill(&mut c.activator_name, sp.activator_name.as_bytes());
    if let Some(r) = sp.summit() {
        fill(&mut c.summit, r.full().as_bytes());
    }
    fill(&mut c.assoc, sp.assoc.as_bytes());
    fill(&mut c.summit_code, sp.summit_code.as_bytes());
    fill(&mut c.mode, sp.mode.as_bytes());
    fill(&mut c.comments, sp.comments.as_bytes());
    fill(&mut c.summit_details, sp.summit_details.as_bytes());
    fill(&mut c.time, sp.time.as_bytes());
    // SAFETY: as documented.
    unsafe { *out = c };
    0
}

/// Bytes a body may need, NUL included.
#[no_mangle]
pub extern "C" fn sbx_sota_body_max() -> u32 {
    BODY_MAX as u32 + 1
}
