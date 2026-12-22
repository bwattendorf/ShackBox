//! C interface for log sync (see `include/shackbox_logsync.h`): ADIF
//! export since a marker, LoTW reports, upload bodies for Club Log, QRZ and
//! eQSL, and the PC companion's frames and pairing keys.
//!
//! Pure functions on the caller's buffers, no static state, no network
//! code. Secrets (passwords, keys) are passed in for the one call that
//! needs them and end up only in the caller's output buffer; use
//! `sbx_logsync_redact` before showing or logging a body. Integers and
//! pointers only.

use core::ffi::{c_char, c_int, c_void};

use awards::adif::Reader;
use awards::sync::export::{self, ExportError};
use awards::sync::lotw;
use awards::sync::proto::{self, FrameError, Kind};
use awards::sync::upload::{self, ClubLogReply, QrzReply};
use awards::{AwardQso, QSL_CARD, QSL_EQSL, QSL_LOTW};

use crate::awards_if::{bytes, out_buf, put_text, text, to_qso, SbxAwardQso};

fn len_or(n: Option<usize>) -> c_int {
    n.and_then(|n| c_int::try_from(n).ok()).unwrap_or(-1)
}

/// What an export wrote.
#[repr(C)]
pub struct SbxLogsyncExported {
    pub bytes: u32,
    pub records: u32,
    /// The marker to keep once the other side has acknowledged.
    pub through: u32,
    pub remaining: u32,
    pub unnumbered: u32,
}

/// From the log file's ADIF `text` (in logging order), copy the records
/// numbered above `since` into `out` (whole records only, as many as fit).
/// 0 (and `*res` filled), -1 two records with one number, -2 `out` cannot
/// hold the next record, -3 numbers out of order.
///
/// # Safety
/// `text` is `len` readable bytes, `out` `cap` writable bytes, `res` null
/// or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_export_adif(
    text: *const u8,
    len: u32,
    since: u32,
    out: *mut u8,
    cap: u32,
    res: *mut SbxLogsyncExported,
) -> c_int {
    // SAFETY: as the caller promises.
    let (t, o) = unsafe { (bytes(text, len), out_buf(out, cap)) };
    match export::export_adif(t, since, o) {
        Ok(e) => {
            if !res.is_null() {
                // SAFETY: as promised.
                unsafe {
                    res.write(SbxLogsyncExported {
                        bytes: e.bytes as u32,
                        records: e.records,
                        through: e.through,
                        remaining: e.remaining,
                        unnumbered: e.unnumbered,
                    })
                };
            }
            0
        }
        Err(ExportError::DuplicateId(_)) => -1,
        Err(ExportError::BufferTooSmall) => -2,
        Err(ExportError::OutOfOrder(_)) => -3,
    }
}

/// One confirmation of a LoTW report. Strings NUL-terminated.
#[repr(C)]
pub struct SbxLotwQsl {
    pub call: [c_char; 14],
    pub band: [c_char; 6],
    pub mode: [c_char; 9],
    pub state: [c_char; 5],
    pub grid: [c_char; 9],
    pub iota: [c_char; 8],
    pub cont: [c_char; 3],
    /// ADIF `PROP_MODE` ("SAT", "RPT", ...); empty if none.
    pub prop: [c_char; 8],
    /// ADIF `SAT_NAME` ("AO-91"); empty if not a satellite contact.
    pub sat: [c_char; 16],
    pub date: u32,
    pub time: u32,
    pub dxcc: u16,
    pub cqz: u8,
    pub ituz: u8,
}

fn fill<const N: usize>(dst: &mut [c_char; N], s: &[u8]) {
    *dst = [0; N];
    for (d, &b) in dst.iter_mut().zip(s.iter().take(N.saturating_sub(1))) {
        *d = b as c_char;
    }
}

fn to_c(q: &AwardQso) -> SbxLotwQsl {
    let mut c = SbxLotwQsl {
        call: [0; 14],
        band: [0; 6],
        mode: [0; 9],
        state: [0; 5],
        grid: [0; 9],
        iota: [0; 8],
        cont: [0; 3],
        prop: [0; 8],
        sat: [0; 16],
        date: q.base.date,
        time: q.base.time,
        dxcc: q.dxcc,
        cqz: q.cqz,
        ituz: q.ituz,
    };
    fill(&mut c.call, q.base.call.as_bytes());
    fill(&mut c.band, q.base.band.as_bytes());
    fill(&mut c.mode, q.base.mode.as_bytes());
    fill(&mut c.state, q.state.as_bytes());
    fill(&mut c.grid, q.base.grid.as_bytes());
    fill(&mut c.iota, q.iota.as_bytes());
    fill(&mut c.cont, q.cont.as_bytes());
    fill(&mut c.prop, q.prop.as_bytes());
    fill(&mut c.sat, q.sat.as_bytes());
    c
}

fn c_bytes(s: &[c_char]) -> &[u8] {
    // SAFETY: c_char and u8 have the same size and alignment.
    let b = unsafe { core::slice::from_raw_parts(s.as_ptr().cast::<u8>(), s.len()) };
    let n = b.iter().position(|&x| x == 0).unwrap_or(b.len());
    b.get(..n).unwrap_or(&[])
}

fn from_c(c: &SbxLotwQsl) -> AwardQso {
    let mut q = AwardQso::new();
    q.base.call.set_upper(c_bytes(&c.call));
    q.base.band.set_upper(c_bytes(&c.band));
    q.base.mode.set_upper(c_bytes(&c.mode));
    q.prop.set_upper(c_bytes(&c.prop));
    q.sat.set_upper(c_bytes(&c.sat));
    q.base.date = c.date;
    q.base.time = c.time;
    q
}

/// Called with each confirmation of a report.
pub type SbxLotwCallback = Option<unsafe extern "C" fn(ctx: *mut c_void, qsl: *const SbxLotwQsl)>;

/// Read a LoTW QSL report and call `cb` with each confirmation. The
/// number of confirmations, or -1 if it is not a report (a login error
/// page, say). `last_qsl` (may be null) gets APP_LoTW_LASTQSL, the time to
/// ask from next time.
///
/// # Safety
/// `report` is `len` readable bytes; `last_qsl` null or `cap` writable
/// bytes; `cb` safe to call with `ctx`.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_lotw_read(
    report: *const u8,
    len: u32,
    cb: SbxLotwCallback,
    ctx: *mut c_void,
    last_qsl: *mut c_char,
    cap: u32,
) -> c_int {
    let mut n: c_int = 0;
    // SAFETY: as the caller promises.
    let r = lotw::read(unsafe { bytes(report, len) }, |q| {
        n = n.saturating_add(1);
        if let Some(f) = cb {
            let c = to_c(q);
            // SAFETY: as the caller promises.
            unsafe { f(ctx, &c) };
        }
    });
    match r {
        Ok(last) => {
            if !last_qsl.is_null() {
                // SAFETY: as promised.
                unsafe { put_text(last.as_bytes(), last_qsl, cap) };
            }
            n
        }
        Err(_) => -1,
    }
}

/// Is `qsl` the confirmation of this log contact (same call, band and kind
/// of mode, within 30 minutes, and the same satellite for a satellite
/// contact)? 1 or 0. `sat` is the log contact's `SAT_NAME` (null or empty
/// for a terrestrial contact); the confirmation's satellite is in
/// `qsl->sat` / `qsl->prop`.
///
/// # Safety
/// `qsl` null or valid; strings NUL-terminated or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_lotw_match(
    qsl: *const SbxLotwQsl,
    call: *const c_char,
    band: *const c_char,
    mode: *const c_char,
    sat: *const c_char,
    date: u32,
    time: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(c) = (unsafe { qsl.as_ref() }) else {
        return 0;
    };
    let mut l = AwardQso::new();
    // SAFETY: as the caller promises.
    unsafe {
        l.base.call.set_upper(text(call));
        l.base.band.set_upper(text(band));
        l.base.mode.set_upper(text(mode));
        l.sat.set_upper(text(sat));
    }
    l.base.date = date;
    l.base.time = time;
    c_int::from(lotw::matches(&from_c(c), &l))
}

/// The LoTW report query string (holds the password). Length, or -1.
///
/// # Safety
/// Strings NUL-terminated or null; `out` `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_lotw_query(
    login: *const c_char,
    password: *const c_char,
    since: *const c_char,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        nul_term(out, cap, |o| {
            lotw::query(text(login), text(password), text(since), o)
        })
    }
}

/// Run `f` on `out` less one byte, then add a NUL.
unsafe fn nul_term(
    out: *mut c_char,
    cap: u32,
    f: impl FnOnce(&mut [u8]) -> Option<usize>,
) -> c_int {
    // SAFETY: as the caller promises.
    let o = unsafe { out_buf(out.cast(), cap) };
    let Some((_, body)) = o.split_last_mut() else {
        return -1;
    };
    match f(body) {
        Some(n) => {
            if let Some(z) = o.get_mut(n) {
                *z = 0;
            }
            len_or(Some(n))
        }
        None => -1,
    }
}

/// Club Log real-time upload body. Length, or -1.
///
/// # Safety
/// Strings NUL-terminated or null; `q` valid; `out` `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_clublog(
    email: *const c_char,
    app_password: *const c_char,
    callsign: *const c_char,
    api_key: *const c_char,
    q: *const SbxAwardQso,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        let Some(q) = q.as_ref() else { return -1 };
        let a = to_qso(q);
        nul_term(out, cap, |o| {
            upload::clublog_realtime(
                text(email),
                text(app_password),
                text(callsign),
                text(api_key),
                &a,
                o,
            )
        })
    }
}

/// What Club Log's reply means: 0 stored, 1 duplicate (success), 2 stored
/// with changes, 3 rejected (fix, do not resend), 4 forbidden (stop all
/// uploads, ask for new details), 5 retry later, 6 unknown.
///
/// # Safety
/// `body` is `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_clublog_reply(
    status: u32,
    body: *const u8,
    len: u32,
) -> c_int {
    let st = u16::try_from(status).unwrap_or(0);
    // SAFETY: as promised.
    match upload::clublog_reply(st, unsafe { bytes(body, len) }) {
        ClubLogReply::Ok => 0,
        ClubLogReply::Duplicate => 1,
        ClubLogReply::Modified => 2,
        ClubLogReply::Rejected => 3,
        ClubLogReply::Forbidden => 4,
        ClubLogReply::Retry => 5,
        ClubLogReply::Unknown => 6,
    }
}

/// QRZ Logbook insert body. Length, or -1.
///
/// # Safety
/// As for `sbx_logsync_clublog`.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_qrz(
    key: *const c_char,
    my_call: *const c_char,
    q: *const SbxAwardQso,
    replace: c_int,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        let Some(q) = q.as_ref() else { return -1 };
        let a = to_qso(q);
        nul_term(out, cap, |o| {
            upload::qrz_insert(text(key), text(my_call), &a, replace != 0, o)
        })
    }
}

/// QRZ's reply: 0 inserted, 1 replaced (`*logid` set, may be null), 2
/// failed, 3 unknown.
///
/// # Safety
/// `body` is `len` readable bytes; `logid` null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_qrz_reply(
    body: *const u8,
    len: u32,
    logid: *mut u64,
) -> c_int {
    // SAFETY: as promised.
    let (r, id) = match upload::qrz_reply(unsafe { bytes(body, len) }) {
        QrzReply::Inserted { logid } => (0, logid),
        QrzReply::Replaced { logid } => (1, logid),
        QrzReply::Failed { .. } => (2, 0),
        QrzReply::Unknown => (3, 0),
    };
    if !logid.is_null() {
        // SAFETY: as promised.
        unsafe { logid.write(id) };
    }
    r
}

/// eQSL upload body (format UNVERIFIED against eQSL's documentation).
/// Length, or -1.
///
/// # Safety
/// As for `sbx_logsync_clublog`.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_eqsl(
    user: *const c_char,
    password: *const c_char,
    q: *const SbxAwardQso,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        let Some(q) = q.as_ref() else { return -1 };
        let a = to_qso(q);
        nul_term(out, cap, |o| {
            upload::eqsl_import(text(user), text(password), &a, o)
        })
    }
}

/// A copy of a form body with every secret value as `***`. Length, or -1.
///
/// # Safety
/// `body` is NUL-terminated or null; `out` `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_redact(
    body: *const c_char,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { nul_term(out, cap, |o| upload::redact(text(body), o)) }
}

/// The User-Agent to send with every request ("ShackBox/x.y.z").
#[no_mangle]
pub extern "C" fn sbx_logsync_user_agent() -> *const c_char {
    concat!("ShackBox/", env!("CARGO_PKG_VERSION"), "\0")
        .as_ptr()
        .cast()
}

// ------------------------------------------------------ companion frames

fn frame_err(e: FrameError) -> c_int {
    match e {
        FrameError::NeedMore => 0,
        FrameError::Bad => -1,
        FrameError::BadTag => -2,
        FrameError::NoSession => -3,
        FrameError::Replay => -4,
        FrameError::TooBig => -5,
    }
}

unsafe fn key32<'a>(k: *const u8) -> Option<&'a [u8; 32]> {
    // SAFETY: the caller passes null or 32 readable bytes.
    unsafe { k.cast::<[u8; 32]>().as_ref() }
}

/// Encode a frame (`key` null: before the session). Its length, or -5 if
/// `out` is too small or the payload too long, -1 an unknown kind.
///
/// # Safety
/// `payload` `len` readable bytes; `key` null or 32 bytes; `out` `cap`
/// writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_frame_encode(
    kind: u32,
    seq: u32,
    payload: *const u8,
    len: u32,
    key: *const u8,
    out: *mut u8,
    cap: u32,
) -> c_int {
    let Some(k) = u8::try_from(kind).ok().and_then(Kind::from_u8) else {
        return -1;
    };
    // SAFETY: as the caller promises.
    let r = unsafe { proto::encode(k, seq, bytes(payload, len), key32(key), out_buf(out, cap)) };
    match r {
        Ok(n) => len_or(Some(n)),
        Err(e) => frame_err(e),
    }
}

/// Receive state of one direction (the caller keeps it, zeroed to start).
#[repr(C)]
pub struct SbxLogsyncRx {
    pub key: [u8; 32],
    pub has_key: u8,
    pub has_last: u8,
    pub last: u32,
}

/// Open the session on `rx` with the session key (32 bytes).
///
/// # Safety
/// `rx` null or writable; `key` 32 readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_rx_open(rx: *mut SbxLogsyncRx, key: *const u8) {
    // SAFETY: as the caller promises.
    unsafe {
        if let (Some(r), Some(k)) = (rx.as_mut(), key32(key)) {
            r.key = *k;
            r.has_key = 1;
            r.has_last = 0;
            r.last = 0;
        }
    }
}

/// Take the next frame from `buf`: the bytes it used (> 0) with `*kind`,
/// `*seq`, `*off` and `*plen` (the payload's place in `buf`) set; 0 more
/// bytes needed; -1 not a frame, -2 bad tag, -3 no session or wrong kind
/// for the state, -4 a replay. On a negative answer close the connection.
///
/// # Safety
/// `rx` valid; `buf` `len` readable bytes; out pointers null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_rx_take(
    rx: *mut SbxLogsyncRx,
    buf: *const u8,
    len: u32,
    kind: *mut u32,
    seq: *mut u32,
    off: *mut u32,
    plen: *mut u32,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        let Some(r) = rx.as_mut() else { return -1 };
        let b = bytes(buf, len);
        // The replay check, with the caller's last sequence number.
        let res = proto::decode(b, (r.has_key != 0).then_some(&r.key));
        match res {
            Ok((f, n)) => {
                if f.authenticated {
                    if r.has_last != 0 && f.seq <= r.last {
                        return frame_err(FrameError::Replay);
                    }
                    r.has_last = 1;
                    r.last = f.seq;
                }
                let o = f.payload.as_ptr() as usize - b.as_ptr() as usize;
                for (p, v) in [
                    (kind, f.kind as u32),
                    (seq, f.seq),
                    (off, o as u32),
                    (plen, f.payload.len() as u32),
                ] {
                    if !p.is_null() {
                        p.write(v);
                    }
                }
                len_or(Some(n))
            }
            Err(e) => frame_err(e),
        }
    }
}

macro_rules! arr {
    ($p:expr, $n:literal) => {
        // SAFETY: the caller passes $n readable bytes.
        unsafe { $p.cast::<[u8; $n]>().as_ref() }
    };
}

/// The PC's proof of the pairing code (16 bytes into `out`). 0, or -1 for
/// a null pointer.
///
/// # Safety
/// `code` NUL-terminated; nonces 16 bytes; `out` 16 writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_pair_proof(
    code: *const c_char,
    radio_nonce: *const u8,
    pc_nonce: *const u8,
    out: *mut u8,
) -> c_int {
    let (Some(rn), Some(pn)) = (arr!(radio_nonce, 16), arr!(pc_nonce, 16)) else {
        return -1;
    };
    if out.is_null() || code.is_null() {
        return -1;
    }
    // SAFETY: as the caller promises.
    unsafe {
        out.cast::<[u8; 16]>()
            .write(proto::pair_proof(text(code), rn, pn))
    };
    0
}

/// The pairing key (32 bytes into `out`). 0 or -1.
///
/// # Safety
/// `code` NUL-terminated; ids 8 bytes, nonces 16; `out` 32 writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_pair_key(
    code: *const c_char,
    radio_id: *const u8,
    pc_id: *const u8,
    radio_nonce: *const u8,
    pc_nonce: *const u8,
    out: *mut u8,
) -> c_int {
    let (Some(ri), Some(pi), Some(rn), Some(pn)) = (
        arr!(radio_id, 8),
        arr!(pc_id, 8),
        arr!(radio_nonce, 16),
        arr!(pc_nonce, 16),
    ) else {
        return -1;
    };
    if out.is_null() || code.is_null() {
        return -1;
    }
    // SAFETY: as the caller promises.
    unsafe {
        out.cast::<[u8; 32]>()
            .write(proto::pair_key(text(code), ri, pi, rn, pn))
    };
    0
}

/// The radio's proof after pairing (16 bytes). 0 or -1.
///
/// # Safety
/// `key` 32 bytes, `pc_nonce` 16; `out` 16 writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_paired_proof(
    key: *const u8,
    pc_nonce: *const u8,
    out: *mut u8,
) -> c_int {
    let (Some(k), Some(pn)) = (arr!(key, 32), arr!(pc_nonce, 16)) else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    // SAFETY: as the caller promises.
    unsafe { out.cast::<[u8; 16]>().write(proto::paired_proof(k, pn)) };
    0
}

/// The PC's proof in a later session (16 bytes). 0 or -1.
///
/// # Safety
/// `key` 32 bytes, nonces 16; `out` 16 writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_auth_proof(
    key: *const u8,
    radio_nonce: *const u8,
    pc_nonce: *const u8,
    out: *mut u8,
) -> c_int {
    let (Some(k), Some(rn), Some(pn)) = (arr!(key, 32), arr!(radio_nonce, 16), arr!(pc_nonce, 16))
    else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    // SAFETY: as the caller promises.
    unsafe { out.cast::<[u8; 16]>().write(proto::auth_proof(k, rn, pn)) };
    0
}

/// The session key (32 bytes). 0 or -1.
///
/// # Safety
/// `key` 32 bytes, nonces 16; `out` 32 writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_session_key(
    key: *const u8,
    radio_nonce: *const u8,
    pc_nonce: *const u8,
    out: *mut u8,
) -> c_int {
    let (Some(k), Some(rn), Some(pn)) = (arr!(key, 32), arr!(radio_nonce, 16), arr!(pc_nonce, 16))
    else {
        return -1;
    };
    if out.is_null() {
        return -1;
    }
    // SAFETY: as the caller promises.
    unsafe { out.cast::<[u8; 32]>().write(proto::session_key(k, rn, pn)) };
    0
}

/// Compare two 16-byte proofs without an early exit: 1 same, 0 not.
///
/// # Safety
/// Both null or 16 readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_same16(a: *const u8, b: *const u8) -> c_int {
    match (arr!(a, 16), arr!(b, 16)) {
        (Some(a), Some(b)) => c_int::from(proto::check_proof(a, b)),
        _ => 0,
    }
}

/// A short fingerprint of a pairing key, to show on both screens.
///
/// # Safety
/// `key` null or 32 readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_fingerprint(key: *const u8) -> u32 {
    arr!(key, 32).map_or(0, proto::fingerprint)
}

/// Called with each confirmation of an ADIF download and how it was
/// confirmed (SBX_QSL_* bits, already limited to `accept`).
pub type SbxConfirmCallback =
    Option<unsafe extern "C" fn(ctx: *mut c_void, qsl: *const SbxLotwQsl, how: u32)>;

/// Read any ADIF download (Club Log or QRZ export, another logger's file,
/// with or without a header) and call `cb` with each record confirmed in
/// a kind `accept` takes (SBX_QSL_CARD, SBX_QSL_LOTW, SBX_QSL_EQSL; Y or V
/// in QSL_RCVD, LOTW_QSL_RCVD, EQSL_QSL_RCVD). Match each to the log with
/// `sbx_logsync_lotw_match` and add the bits (never remove). The number
/// of such records.
///
/// # Safety
/// `text` is `len` readable bytes; `cb` safe to call with `ctx`.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_confirm_read(
    text: *const u8,
    len: u32,
    accept: u32,
    cb: SbxConfirmCallback,
    ctx: *mut c_void,
) -> c_int {
    let accept = (accept as u8) & (QSL_CARD | QSL_LOTW | QSL_EQSL);
    // SAFETY: as the caller promises.
    let mut rd = Reader::new(unsafe { bytes(text, len) });
    let mut n: c_int = 0;
    while let Some(q) = rd.next_record() {
        let how = q.qsl & accept;
        if how == 0 {
            continue;
        }
        n = n.saturating_add(1);
        if let Some(f) = cb {
            let c = to_c(&q);
            // SAFETY: as the caller promises.
            unsafe { f(ctx, &c, u32::from(how)) };
        }
    }
    n
}

/// What a TQSL export wrote.
#[repr(C)]
pub struct SbxLogsyncTqsl {
    pub bytes: u32,
    pub records: u32,
    /// The marker to keep once the file is safely with TQSL.
    pub through: u32,
    pub remaining: u32,
    pub unnumbered: u32,
    /// Left out because TQSL could not sign them (no valid call, date,
    /// time, band or mode, or a satellite contact with no SAT_NAME); the
    /// lowest such number in `first_skipped`.
    pub skipped: u32,
    pub first_skipped: u32,
}

/// From the log file's ADIF text (`log`, `len` bytes), write the records
/// numbered above `since` for ARRL's TQSL to sign (only the fields LoTW uses;
/// STATION_CALLSIGN = `my_call`, may be null; an ADIF header first when
/// `header` is non-zero). ShackBox never signs: the operator's own TQSL
/// on the PC does. Returns as `sbx_logsync_export_adif`.
///
/// # Safety
/// `log` is `len` readable bytes, `my_call` NUL-terminated or null, `out`
/// `cap` writable bytes, `res` null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_logsync_export_tqsl(
    log: *const u8,
    len: u32,
    since: u32,
    my_call: *const c_char,
    header: c_int,
    out: *mut u8,
    cap: u32,
    res: *mut SbxLogsyncTqsl,
) -> c_int {
    // SAFETY: as the caller promises.
    let (t, call, o) = unsafe { (bytes(log, len), text(my_call), out_buf(out, cap)) };
    match export::export_tqsl_adif(t, since, call, header != 0, o) {
        Ok(e) => {
            if !res.is_null() {
                // SAFETY: as promised.
                unsafe {
                    res.write(SbxLogsyncTqsl {
                        bytes: e.bytes as u32,
                        records: e.records,
                        through: e.through,
                        remaining: e.remaining,
                        unnumbered: e.unnumbered,
                        skipped: e.skipped,
                        first_skipped: e.first_skipped,
                    })
                };
            }
            0
        }
        Err(ExportError::DuplicateId(_)) => -1,
        Err(ExportError::BufferTooSmall) => -2,
        Err(ExportError::OutOfOrder(_)) => -3,
    }
}
