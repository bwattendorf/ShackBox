//! C interface for "who heard my call" (see `include/shackbox_heard.h`
//! and the `heardmap` crate): build the query the firmware sends to
//! wspr.live or PSKReporter, pace the queries, and read the answer into
//! map spots.
//!
//! **No network code.** These functions build a request target and parse a
//! reply the firmware gives back; the firmware owns the socket and sets the
//! `User-Agent: ShackBox` header. The query carries only the operator's own
//! call. Integers and pointers only; no float crosses this interface.

use core::ffi::c_void;

use heardmap::plan::{PSK_MIN_INTERVAL_S, WSPR_MIN_INTERVAL_S};
use heardmap::query;
use heardmap::spot::{Collector, Spot};
use heardmap::{psk, wspr};

/// A NULL pointer, or a length that cannot be right.
pub const SBX_HEARD_BAD_ARG: i32 = -1;
/// The callsign is not a plain callsign (letters, digits, `/`, 3..=12).
pub const SBX_HEARD_BAD_CALL: i32 = -2;
/// A time window or row limit was out of range.
pub const SBX_HEARD_BAD_RANGE: i32 = -3;
/// The output buffer was too small for the query.
pub const SBX_HEARD_TOO_SMALL: i32 = -4;

/// One spot, laid out exactly as C's `sbx_heard_spot`. Same fields and
/// order as `heardmap::spot::Spot`.
pub type SbxHeardSpot = Spot;

/// # Safety
/// `p` is null or `len` readable bytes.
unsafe fn in_bytes<'a>(p: *const u8, len: u32) -> Option<&'a [u8]> {
    if p.is_null() {
        return None;
    }
    // SAFETY: caller promises len readable bytes at p.
    Some(unsafe { core::slice::from_raw_parts(p, len as usize) })
}

/// # Safety
/// `p` is null or `len` writable bytes.
unsafe fn out_bytes<'a>(p: *mut u8, len: u32) -> Option<&'a mut [u8]> {
    if p.is_null() {
        return None;
    }
    // SAFETY: caller promises len writable bytes at p.
    Some(unsafe { core::slice::from_raw_parts_mut(p, len as usize) })
}

/// The longest callsign accepted (12).
#[no_mangle]
pub extern "C" fn sbx_heard_max_call() -> u32 {
    heardmap::callsign::MAX_CALL as u32
}

/// The wspr.live query host, NUL-terminated (open HTTPS to it).
#[no_mangle]
pub extern "C" fn sbx_heard_wspr_host() -> *const core::ffi::c_char {
    c"db1.wspr.live".as_ptr()
}

/// The PSKReporter retrieve host, NUL-terminated.
#[no_mangle]
pub extern "C" fn sbx_heard_psk_host() -> *const core::ffi::c_char {
    c"retrieve.pskreporter.info".as_ptr()
}

/// Build the wspr.live request target into `out` (`out_cap` bytes). Who
/// heard `call` in the last `hours` (1..=168), newest first, up to `limit`
/// (1..=1000) rows. Returns the bytes written, or a negative error.
///
/// # Safety
/// `call` is `call_len` readable bytes; `out` is `out_cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_heard_wspr_query(
    call: *const u8,
    call_len: u32,
    hours: u32,
    limit: u32,
    out: *mut u8,
    out_cap: u32,
) -> i32 {
    // SAFETY: as the caller promises.
    let (Some(call), Some(out)) = (unsafe { in_bytes(call, call_len) }, unsafe {
        out_bytes(out, out_cap)
    }) else {
        return SBX_HEARD_BAD_ARG;
    };
    if !heardmap::callsign::is_valid(call) {
        return SBX_HEARD_BAD_CALL;
    }
    if !(1..=168).contains(&hours) || !(1..=1000).contains(&limit) {
        return SBX_HEARD_BAD_RANGE;
    }
    match query::wspr_live(call, hours, limit, out) {
        Some(n) => i32::try_from(n).unwrap_or(SBX_HEARD_TOO_SMALL),
        None => SBX_HEARD_TOO_SMALL,
    }
}

/// Build the PSKReporter request target into `out`. Who heard `call` in the
/// last `seconds_back` (1..=86400), up to `limit` (1..=1000) reports.
/// `appcontact` (may be NULL / 0 length) is the contact the site asks heavy
/// users to give. Returns the bytes written, or a negative error.
///
/// # Safety
/// `call`/`appcontact` are their lengths of readable bytes (or NULL);
/// `out` is `out_cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_heard_psk_query(
    call: *const u8,
    call_len: u32,
    seconds_back: u32,
    limit: u32,
    appcontact: *const u8,
    appcontact_len: u32,
    out: *mut u8,
    out_cap: u32,
) -> i32 {
    // SAFETY: as the caller promises.
    let (Some(call), Some(out)) = (unsafe { in_bytes(call, call_len) }, unsafe {
        out_bytes(out, out_cap)
    }) else {
        return SBX_HEARD_BAD_ARG;
    };
    let contact: &[u8] = if appcontact.is_null() || appcontact_len == 0 {
        &[]
    } else {
        // SAFETY: as the caller promises.
        match unsafe { in_bytes(appcontact, appcontact_len) } {
            Some(c) => c,
            None => return SBX_HEARD_BAD_ARG,
        }
    };
    if !heardmap::callsign::is_valid(call) {
        return SBX_HEARD_BAD_CALL;
    }
    if !(1..=86_400).contains(&seconds_back) || !(1..=1000).contains(&limit) {
        return SBX_HEARD_BAD_RANGE;
    }
    match query::pskreporter(call, seconds_back, limit, contact, out) {
        Some(n) => i32::try_from(n).unwrap_or(SBX_HEARD_TOO_SMALL),
        None => SBX_HEARD_TOO_SMALL,
    }
}

/// PSKReporter's requested minimum seconds between queries (300).
#[no_mangle]
pub extern "C" fn sbx_heard_psk_min_interval_s() -> u32 {
    PSK_MIN_INTERVAL_S
}

/// A polite minimum spacing for wspr.live queries (60; its stated limit is
/// 20 a minute).
#[no_mangle]
pub extern "C" fn sbx_heard_wspr_min_interval_s() -> u32 {
    WSPR_MIN_INTERVAL_S
}

/// Seconds to wait before the next query is allowed: `last_query_s` was the
/// last query's time, `now_s` is now, `min_interval_s` the spacing. 0 means
/// a query is allowed now.
#[no_mangle]
pub extern "C" fn sbx_heard_wait_s(last_query_s: i64, now_s: i64, min_interval_s: u32) -> u32 {
    let ready = last_query_s.saturating_add(i64::from(min_interval_s));
    let left = ready.saturating_sub(now_s);
    if left <= 0 {
        0
    } else {
        u32::try_from(left).unwrap_or(u32::MAX)
    }
}

/// 1 if a query is allowed now, else 0.
#[no_mangle]
pub extern "C" fn sbx_heard_due(last_query_s: i64, now_s: i64, min_interval_s: u32) -> i32 {
    i32::from(sbx_heard_wait_s(last_query_s, now_s, min_interval_s) == 0)
}

/// # Safety
/// `out` is null or room for `out_cap` `SbxHeardSpot`s (output only).
unsafe fn spots_out<'a>(out: *mut c_void, out_cap: u32) -> Option<&'a mut [SbxHeardSpot]> {
    if out.is_null() {
        return None;
    }
    // SAFETY: caller promises out_cap spots of writable memory. Spot is
    // plain integers, so any bit pattern is a valid value and the collector
    // only reads slots it has written.
    Some(unsafe { core::slice::from_raw_parts_mut(out.cast::<SbxHeardSpot>(), out_cap as usize) })
}

/// Parse a wspr.live `JSONEachRow` answer into `out` (`out_cap` spots),
/// newest first, dropping anything older than `now_utc - max_age_s`
/// (`max_age_s` 0 keeps all). `own_lat_e6`/`own_lon_e6` is where distance
/// and bearing are measured from. Returns the number of spots placed, or a
/// negative error.
///
/// # Safety
/// `body` is `body_len` readable bytes; `out` has room for `out_cap` spots.
#[no_mangle]
pub unsafe extern "C" fn sbx_heard_parse_wspr(
    body: *const u8,
    body_len: u32,
    own_lat_e6: i32,
    own_lon_e6: i32,
    now_utc: i64,
    max_age_s: u32,
    out: *mut c_void,
    out_cap: u32,
) -> i32 {
    // SAFETY: as the caller promises.
    let (Some(body), Some(out)) = (unsafe { in_bytes(body, body_len) }, unsafe {
        spots_out(out, out_cap)
    }) else {
        return SBX_HEARD_BAD_ARG;
    };
    let mut c = Collector::new(out, own_lat_e6, own_lon_e6, now_utc, max_age_s);
    let _ = wspr::parse(body, &mut c);
    i32::try_from(c.len()).unwrap_or(i32::MAX)
}

/// Parse a PSKReporter XML answer into `out`, as [`sbx_heard_parse_wspr`].
///
/// # Safety
/// `body` is `body_len` readable bytes; `out` has room for `out_cap` spots.
#[no_mangle]
pub unsafe extern "C" fn sbx_heard_parse_psk(
    body: *const u8,
    body_len: u32,
    own_lat_e6: i32,
    own_lon_e6: i32,
    now_utc: i64,
    max_age_s: u32,
    out: *mut c_void,
    out_cap: u32,
) -> i32 {
    // SAFETY: as the caller promises.
    let (Some(body), Some(out)) = (unsafe { in_bytes(body, body_len) }, unsafe {
        spots_out(out, out_cap)
    }) else {
        return SBX_HEARD_BAD_ARG;
    };
    let mut c = Collector::new(out, own_lat_e6, own_lon_e6, now_utc, max_age_s);
    let _ = psk::parse(body, &mut c);
    i32::try_from(c.len()).unwrap_or(i32::MAX)
}

/// Build the MQTT topic filter the firmware subscribes to on
/// `mqtt.pskreporter.info` to be told who heard `call`
/// (`pskr/filter/v2/+/+/CALL/#`, the call normalised and any `/` shown as
/// `.`). Writes it into `out` (`out_cap` bytes, not NUL-terminated) and
/// returns its length, or a negative error.
///
/// # Safety
/// `call` is `call_len` readable bytes; `out` has room for `out_cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_heard_mqtt_topic(
    call: *const u8,
    call_len: u32,
    out: *mut u8,
    out_cap: u32,
) -> i32 {
    // SAFETY: as the caller promises.
    let (Some(call), Some(out)) = (unsafe { in_bytes(call, call_len) }, unsafe {
        out_bytes(out, out_cap)
    }) else {
        return SBX_HEARD_BAD_ARG;
    };
    match heardmap::mqtt::subscribe_topic(call, out) {
        Some(n) => i32::try_from(n).unwrap_or(SBX_HEARD_TOO_SMALL),
        // Either the call is not a plain callsign or the buffer is too
        // small; tell the two apart with a throwaway large buffer.
        None => {
            let mut scratch = [0u8; 64];
            if heardmap::mqtt::subscribe_topic(call, &mut scratch).is_some() {
                SBX_HEARD_TOO_SMALL
            } else {
                SBX_HEARD_BAD_CALL
            }
        }
    }
}

/// Parse one MQTT spot from `mqtt.pskreporter.info` (its `topic` and flat
/// JSON `payload`, as [`sbx_heard_parse_psk`] takes a whole XML answer)
/// into `out`. Returns the number of spots placed (0 or 1) or a negative
/// error. Spots carry `SBX_HEARD_SRC_PSKREPORTER` (the MQTT feed is the
/// same service, a different transport).
///
/// # Safety
/// `topic`/`payload` are their lengths of readable bytes (either may be
/// NULL only with a 0 length); `out` has room for `out_cap` spots.
#[no_mangle]
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn sbx_heard_parse_mqtt(
    topic: *const u8,
    topic_len: u32,
    payload: *const u8,
    payload_len: u32,
    own_lat_e6: i32,
    own_lon_e6: i32,
    now_utc: i64,
    max_age_s: u32,
    out: *mut c_void,
    out_cap: u32,
) -> i32 {
    // An empty topic or payload (NULL with length 0) is read as empty, not
    // an error; a non-NULL pointer must carry its bytes.
    let topic = if topic.is_null() && topic_len == 0 {
        Some(&[][..])
    } else {
        unsafe { in_bytes(topic, topic_len) }
    };
    let payload = if payload.is_null() && payload_len == 0 {
        Some(&[][..])
    } else {
        unsafe { in_bytes(payload, payload_len) }
    };
    let (Some(topic), Some(payload), Some(out)) =
        (topic, payload, unsafe { spots_out(out, out_cap) })
    else {
        return SBX_HEARD_BAD_ARG;
    };
    let mut c = Collector::new(out, own_lat_e6, own_lon_e6, now_utc, max_age_s);
    let _ = heardmap::mqtt::parse(topic, payload, &mut c);
    i32::try_from(c.len()).unwrap_or(i32::MAX)
}
