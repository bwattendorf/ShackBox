//! C interface for the IAX2 AllStar node library (see
//! `include/shackbox_iax2.h`). One call and one registration at a time (an
//! AllStar network node is half duplex), held in task-local statics like
//! the other modes. The firmware owns the one UDP socket on the Wi-Fi chip
//! and a millisecond clock; it hands each datagram that arrives to the
//! `recv` calls and sends out whatever `drain` returns. Nothing here keys a
//! radio. Integers and pointers only (no float by value); one task.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use core::mem::MaybeUninit;

use iax2::call::{Call, Config as CallConfig, Recv as CallRecv, Role, State as CallState};
use iax2::g711;
use iax2::md5;
use iax2::reg::{Config as RegConfig, Recv as RegRecv, Registrant, Registrar, State as RegState};

// --- Recv codes (shared by call and registration where they overlap) ---
pub const SBX_IAX2_IGNORED: c_int = 0;
pub const SBX_IAX2_NEWCALL: c_int = 1;
pub const SBX_IAX2_AUTH_CHALLENGED: c_int = 2;
pub const SBX_IAX2_AUTHENTICATED: c_int = 3;
pub const SBX_IAX2_AUTH_FAILED: c_int = 4;
pub const SBX_IAX2_ACCEPTED: c_int = 5;
pub const SBX_IAX2_REJECTED: c_int = 6;
pub const SBX_IAX2_ANSWERED: c_int = 7;
pub const SBX_IAX2_RINGING: c_int = 8;
pub const SBX_IAX2_HUNGUP: c_int = 9;
pub const SBX_IAX2_PING: c_int = 10;
pub const SBX_IAX2_PONG: c_int = 11;
pub const SBX_IAX2_LAG: c_int = 12;
pub const SBX_IAX2_VOICE: c_int = 13;
pub const SBX_IAX2_ACKED: c_int = 14;
pub const SBX_IAX2_REG_CHALLENGED: c_int = 15;
pub const SBX_IAX2_REG_AUTHENTICATING: c_int = 16;
pub const SBX_IAX2_REG_REGISTERED: c_int = 17;
pub const SBX_IAX2_TEXT: c_int = 18;

// --- State codes ---
pub const SBX_IAX2_STATE_IDLE: c_int = 0;
pub const SBX_IAX2_STATE_CALLING: c_int = 1;
pub const SBX_IAX2_STATE_AUTHENTICATING: c_int = 2;
pub const SBX_IAX2_STATE_RINGING: c_int = 3;
pub const SBX_IAX2_STATE_ACCEPTED: c_int = 4;
pub const SBX_IAX2_STATE_UP: c_int = 5;
pub const SBX_IAX2_STATE_HUNGUP: c_int = 6;
pub const SBX_IAX2_STATE_REJECTED: c_int = 7;
pub const SBX_IAX2_STATE_FAILED: c_int = 8;
pub const SBX_IAX2_STATE_REQUESTING: c_int = 9;
pub const SBX_IAX2_STATE_REGISTERED: c_int = 10;

/// A lazily initialised task-local slot. The accessors are free functions
/// that take no reference, so none returns a mutable reference derived from
/// a shared one. One task only; never called from an interrupt.
struct Slot<T> {
    inner: UnsafeCell<MaybeUninit<T>>,
    set: UnsafeCell<bool>,
}
unsafe impl<T> Sync for Slot<T> {}

impl<T> Slot<T> {
    const fn new() -> Self {
        Slot {
            inner: UnsafeCell::new(MaybeUninit::uninit()),
            set: UnsafeCell::new(false),
        }
    }
}

static CALL: Slot<Call> = Slot {
    inner: UnsafeCell::new(MaybeUninit::new(Call::new(
        Role::Caller,
        0,
        0,
        CallConfig {
            capability: 0,
            format: 0,
            retransmit_ms: 0,
            max_retries: 0,
        },
    ))),
    set: UnsafeCell::new(false),
};
static REGISTRANT: Slot<Registrant> = Slot::new();
static REGISTRAR: Slot<Registrar> = Slot::new();

/// The call made anew where it is: never on the caller's stack.
fn call_restart(role: Role, local_call: u16, now_ms: u32, cfg: CallConfig) {
    // SAFETY: single task, no re-entry; CALL is initialised from the start.
    unsafe {
        (*CALL.inner.get())
            .assume_init_mut()
            .restart(role, local_call, now_ms, cfg);
        *CALL.set.get() = true;
    }
}
fn call_mut() -> Option<&'static mut Call> {
    // SAFETY: single task, no re-entry.
    unsafe {
        if *CALL.set.get() {
            Some((*CALL.inner.get()).assume_init_mut())
        } else {
            None
        }
    }
}
fn registrant_put(v: Registrant) {
    // SAFETY: single task, no re-entry.
    unsafe {
        (*REGISTRANT.inner.get()).write(v);
        *REGISTRANT.set.get() = true;
    }
}
fn registrant_mut() -> Option<&'static mut Registrant> {
    // SAFETY: single task, no re-entry.
    unsafe {
        if *REGISTRANT.set.get() {
            Some((*REGISTRANT.inner.get()).assume_init_mut())
        } else {
            None
        }
    }
}
fn registrar_put(v: Registrar) {
    // SAFETY: single task, no re-entry.
    unsafe {
        (*REGISTRAR.inner.get()).write(v);
        *REGISTRAR.set.get() = true;
    }
}
fn registrar_mut() -> Option<&'static mut Registrar> {
    // SAFETY: single task, no re-entry.
    unsafe {
        if *REGISTRAR.set.get() {
            Some((*REGISTRAR.inner.get()).assume_init_mut())
        } else {
            None
        }
    }
}

fn call_state_code(s: CallState) -> c_int {
    match s {
        CallState::Idle => SBX_IAX2_STATE_IDLE,
        CallState::Calling => SBX_IAX2_STATE_CALLING,
        CallState::Authenticating => SBX_IAX2_STATE_AUTHENTICATING,
        CallState::Ringing => SBX_IAX2_STATE_RINGING,
        CallState::Accepted => SBX_IAX2_STATE_ACCEPTED,
        CallState::Up => SBX_IAX2_STATE_UP,
        CallState::Hungup => SBX_IAX2_STATE_HUNGUP,
        CallState::Rejected => SBX_IAX2_STATE_REJECTED,
        CallState::Failed => SBX_IAX2_STATE_FAILED,
    }
}

fn reg_state_code(s: RegState) -> c_int {
    match s {
        RegState::Idle => SBX_IAX2_STATE_IDLE,
        RegState::Requesting => SBX_IAX2_STATE_REQUESTING,
        RegState::Authenticating => SBX_IAX2_STATE_AUTHENTICATING,
        RegState::Registered => SBX_IAX2_STATE_REGISTERED,
        RegState::Rejected => SBX_IAX2_STATE_REJECTED,
    }
}

/// # Safety
/// `p` points to `len` readable bytes (or is null when `len` is 0).
unsafe fn slice<'a>(p: *const u8, len: u32) -> &'a [u8] {
    if p.is_null() || len == 0 {
        &[]
    } else {
        unsafe { core::slice::from_raw_parts(p, len as usize) }
    }
}

// =====================================================================
// Call
// =====================================================================

/// Create the single call. `role` is 0 for the caller (places the call) or
/// 1 for the answerer. Any earlier call is replaced.
#[no_mangle]
pub extern "C" fn sbx_iax2_call_new(
    role: c_int,
    local_call: u16,
    now_ms: u32,
    capability: u32,
    format: u32,
    retransmit_ms: u32,
    max_retries: u32,
) {
    let role = if role == 0 {
        Role::Caller
    } else {
        Role::Answerer
    };
    let cfg = CallConfig {
        capability,
        format,
        retransmit_ms,
        max_retries: max_retries.min(255) as u8,
    };
    call_restart(role, local_call, now_ms, cfg);
}

/// Set the MD5 password this end uses to answer or verify a challenge.
///
/// # Safety
/// `pw` points to `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_call_set_password(pw: *const u8, len: u32) {
    if let Some(c) = call_mut() {
        c.set_password(unsafe { slice(pw, len) });
    }
}

/// Place a call (caller). Returns 0, or -1 on error (wrong role, no call,
/// queue full).
///
/// # Safety
/// `user`/`called` point to their byte counts.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_new_call(
    now_ms: u32,
    user: *const u8,
    user_len: u32,
    called: *const u8,
    called_len: u32,
) -> c_int {
    match call_mut() {
        Some(c) => c
            .new_call(now_ms, unsafe { slice(user, user_len) }, unsafe {
                slice(called, called_len)
            })
            .map(|_| 0)
            .unwrap_or(-1),
        None => -1,
    }
}

/// [`sbx_iax2_new_call`] with the calling number (this node's own). 0 or -1.
///
/// # Safety
/// `user`, `called` and `calling` point to their byte counts.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_new_call_from(
    now_ms: u32,
    user: *const u8,
    user_len: u32,
    called: *const u8,
    called_len: u32,
    calling: *const u8,
    calling_len: u32,
) -> c_int {
    let (u, d, g) = unsafe {
        (
            slice(user, user_len),
            slice(called, called_len),
            slice(calling, calling_len),
        )
    };
    match call_mut() {
        Some(c) => c.new_call_from(now_ms, u, d, g).map(|_| 0).unwrap_or(-1),
        None => -1,
    }
}

/// Send a text frame once the call is up. 0 or -1.
///
/// # Safety
/// `text` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_send_text(now_ms: u32, text: *const u8, len: u32) -> c_int {
    match call_mut() {
        Some(c) => c
            .send_text(now_ms, unsafe { slice(text, len) })
            .map(|_| 0)
            .unwrap_or(-1),
        None => -1,
    }
}

/// Is the datagram a `NEW`? 1, with its called (`which` 0) or calling
/// (`which` 1) number, or login (`which` 2), NUL-ended in `out` ("" when it
/// has none or it does not fit); else 0. Touches no call.
///
/// # Safety
/// `dg` points to `dg_len` bytes; `out` to `out_len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_new_info(
    dg: *const u8,
    dg_len: u32,
    which: c_int,
    out: *mut u8,
    out_len: u32,
) -> c_int {
    let d = unsafe { slice(dg, dg_len) };
    if out.is_null() || out_len == 0 {
        return 0;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, out_len as usize) };
    o[0] = 0;
    if !matches!(iax2::frames::classify(d), Ok(iax2::frames::Kind::Full)) {
        return 0;
    }
    let Ok((h, payload)) = iax2::frames::parse_full(d) else {
        return 0;
    };
    if h.frametype != iax2::frames::frametype::IAX || h.subclass != iax2::frames::iax::NEW {
        return 0;
    }
    let id = match which {
        0 => iax2::ie::id::CALLED_NUMBER,
        1 => iax2::ie::id::CALLING_NUMBER,
        _ => iax2::ie::id::USERNAME,
    };
    if let Ok(Some(e)) = iax2::ie::Elements::find(payload, id) {
        if e.data.len() < o.len() && !e.data.contains(&0) {
            o[..e.data.len()].copy_from_slice(e.data);
            o[e.data.len()] = 0;
        }
    }
    1
}

/// Accept an incoming call (answerer). 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_iax2_accept(now_ms: u32) -> c_int {
    match call_mut() {
        Some(c) => c.accept(now_ms).map(|_| 0).unwrap_or(-1),
        None => -1,
    }
}

/// Send an authentication challenge (answerer). 0 or -1.
///
/// # Safety
/// `challenge` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_auth_request(
    now_ms: u32,
    challenge: *const u8,
    len: u32,
) -> c_int {
    match call_mut() {
        Some(c) => c
            .auth_request(now_ms, unsafe { slice(challenge, len) })
            .map(|_| 0)
            .unwrap_or(-1),
        None => -1,
    }
}

/// Answer the call (answerer). 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_iax2_answer(now_ms: u32) -> c_int {
    match call_mut() {
        Some(c) => c.answer(now_ms).map(|_| 0).unwrap_or(-1),
        None => -1,
    }
}

/// Reject the call (answerer). 0 or -1.
///
/// # Safety
/// `cause` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_reject(now_ms: u32, cause: *const u8, len: u32) -> c_int {
    match call_mut() {
        Some(c) => c
            .reject(now_ms, unsafe { slice(cause, len) })
            .map(|_| 0)
            .unwrap_or(-1),
        None => -1,
    }
}

/// Hang up the call (either side). 0 or -1.
///
/// # Safety
/// `cause` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_hangup(now_ms: u32, cause: *const u8, len: u32) -> c_int {
    match call_mut() {
        Some(c) => c
            .hangup(now_ms, unsafe { slice(cause, len) })
            .map(|_| 0)
            .unwrap_or(-1),
        None => -1,
    }
}

/// Send a keep-alive PING. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_iax2_ping(now_ms: u32) -> c_int {
    match call_mut() {
        Some(c) => c.ping(now_ms).map(|_| 0).unwrap_or(-1),
        None => -1,
    }
}

/// Send a lag request LAGRQ (round-trip measurement). 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_iax2_lagrq(now_ms: u32) -> c_int {
    match call_mut() {
        Some(c) => c.lagrq(now_ms).map(|_| 0).unwrap_or(-1),
        None => -1,
    }
}

/// Build a voice mini frame carrying `audio` into `out`. Returns the
/// datagram length, or -1.
///
/// # Safety
/// `audio` points to `audio_len` bytes; `out` to `out_len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_send_voice(
    now_ms: u32,
    audio: *const u8,
    audio_len: u32,
    out: *mut u8,
    out_len: u32,
) -> c_int {
    let Some(c) = call_mut() else { return -1 };
    if out.is_null() {
        return -1;
    }
    let a = unsafe { slice(audio, audio_len) };
    let o = unsafe { core::slice::from_raw_parts_mut(out, out_len as usize) };
    c.send_voice(now_ms, a, o).map(|n| n as c_int).unwrap_or(-1)
}

/// The next datagram to transmit, copied into `out`. Returns its length
/// (>0), 0 if nothing is due, or -1 (no call / null). Call in a loop.
///
/// # Safety
/// `out` points to `out_len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_drain(now_ms: u32, out: *mut u8, out_len: u32) -> c_int {
    let Some(c) = call_mut() else { return -1 };
    if out.is_null() {
        return -1;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, out_len as usize) };
    match c.drain(now_ms, o) {
        Some(n) => n as c_int,
        None => 0,
    }
}

/// Take a received datagram. Returns an `SBX_IAX2_*` recv code. For
/// `SBX_IAX2_VOICE` the media bytes are in `media_out` and the count is
/// written to `*out_media_len`; for `SBX_IAX2_LAG` the round trip in ms is
/// written to `*out_rtt`. Both out pointers may be null. Drain afterwards.
///
/// # Safety
/// `dg` points to `dg_len` bytes; `media_out` to `media_len` writable
/// bytes; `out_media_len` and `out_rtt`, when not null, to one `uint32_t`.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_recv(
    dg: *const u8,
    dg_len: u32,
    now_ms: u32,
    media_out: *mut u8,
    media_len: u32,
    out_media_len: *mut u32,
    out_rtt: *mut u32,
) -> c_int {
    let Some(c) = call_mut() else {
        return SBX_IAX2_IGNORED;
    };
    let d = unsafe { slice(dg, dg_len) };
    let mut media_buf = [0u8; iax2::call::MAX_VOICE];
    let r = c.recv(d, now_ms, &mut media_buf);
    match r {
        CallRecv::Voice(n) | CallRecv::Text(n) => {
            let n = n.min(iax2::call::MAX_VOICE);
            if !media_out.is_null() && media_len > 0 {
                let m = n.min(media_len as usize);
                let o = unsafe { core::slice::from_raw_parts_mut(media_out, m) };
                o.copy_from_slice(&media_buf[..m]);
                if !out_media_len.is_null() {
                    unsafe { *out_media_len = m as u32 };
                }
            } else if !out_media_len.is_null() {
                unsafe { *out_media_len = 0 };
            }
            if matches!(r, CallRecv::Text(_)) {
                SBX_IAX2_TEXT
            } else {
                SBX_IAX2_VOICE
            }
        }
        CallRecv::Lag(rtt) => {
            if !out_rtt.is_null() {
                unsafe { *out_rtt = rtt };
            }
            SBX_IAX2_LAG
        }
        CallRecv::Ignored => SBX_IAX2_IGNORED,
        CallRecv::NewCall => SBX_IAX2_NEWCALL,
        CallRecv::AuthChallenged => SBX_IAX2_AUTH_CHALLENGED,
        CallRecv::Authenticated => SBX_IAX2_AUTHENTICATED,
        CallRecv::AuthFailed => SBX_IAX2_AUTH_FAILED,
        CallRecv::Accepted => SBX_IAX2_ACCEPTED,
        CallRecv::Rejected => SBX_IAX2_REJECTED,
        CallRecv::Answered => SBX_IAX2_ANSWERED,
        CallRecv::Ringing => SBX_IAX2_RINGING,
        CallRecv::Hungup => SBX_IAX2_HUNGUP,
        CallRecv::Ping => SBX_IAX2_PING,
        CallRecv::Pong => SBX_IAX2_PONG,
        CallRecv::Acked => SBX_IAX2_ACKED,
    }
}

/// The call state (`SBX_IAX2_STATE_*`), or -1 if there is no call.
#[no_mangle]
pub extern "C" fn sbx_iax2_call_state() -> c_int {
    match call_mut() {
        Some(c) => call_state_code(c.state()),
        None => -1,
    }
}

/// The far end's call number, or 0 if not yet known / no call.
#[no_mangle]
pub extern "C" fn sbx_iax2_remote_call() -> c_int {
    match call_mut() {
        Some(c) => c.remote_call() as c_int,
        None => 0,
    }
}

/// 1 if a reliable frame is still awaiting acknowledgement, else 0.
#[no_mangle]
pub extern "C" fn sbx_iax2_has_unacked() -> c_int {
    match call_mut() {
        Some(c) if c.has_unacked() => 1,
        _ => 0,
    }
}

// =====================================================================
// Registration: registrant (node) side
// =====================================================================

/// Create the single registrant.
#[no_mangle]
pub extern "C" fn sbx_iax2_reg_new(
    local_call: u16,
    now_ms: u32,
    retransmit_ms: u32,
    max_retries: u32,
    refresh_s: u16,
) {
    let cfg = RegConfig {
        retransmit_ms,
        max_retries: max_retries.min(255) as u8,
        refresh_s,
    };
    registrant_put(Registrant::new(local_call, now_ms, cfg));
}

/// Set the registrant's login name and MD5 password.
///
/// # Safety
/// `user`/`pw` point to their byte counts.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_reg_set_credentials(
    user: *const u8,
    user_len: u32,
    pw: *const u8,
    pw_len: u32,
) {
    if let Some(r) = registrant_mut() {
        r.set_credentials(unsafe { slice(user, user_len) }, unsafe {
            slice(pw, pw_len)
        });
    }
}

/// Begin registering (send the first REGREQ). 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_iax2_reg_start(now_ms: u32) -> c_int {
    match registrant_mut() {
        Some(r) => r.start(now_ms).map(|_| 0).unwrap_or(-1),
        None => -1,
    }
}

/// Unregister (send REGREL). 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_iax2_reg_release(now_ms: u32) -> c_int {
    match registrant_mut() {
        Some(r) => r.release(now_ms).map(|_| 0).unwrap_or(-1),
        None => -1,
    }
}

/// Take a received datagram (registrant). Returns a recv code; on
/// `SBX_IAX2_REG_REGISTERED` the refresh interval (seconds) is written to
/// `*out_refresh` when it is not null. Drain afterwards.
///
/// # Safety
/// `dg` points to `dg_len` bytes; `out_refresh`, when not null, to a
/// `uint16_t`.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_reg_recv(
    dg: *const u8,
    dg_len: u32,
    now_ms: u32,
    out_refresh: *mut u16,
) -> c_int {
    let Some(r) = registrant_mut() else {
        return SBX_IAX2_IGNORED;
    };
    let d = unsafe { slice(dg, dg_len) };
    reg_recv_code(r.recv(d, now_ms), out_refresh)
}

/// The next datagram to transmit (registrant). Length, 0, or -1.
///
/// # Safety
/// `out` points to `out_len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_reg_drain(now_ms: u32, out: *mut u8, out_len: u32) -> c_int {
    let Some(r) = registrant_mut() else { return -1 };
    if out.is_null() {
        return -1;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, out_len as usize) };
    match r.drain(now_ms, o) {
        Some(n) => n as c_int,
        None => 0,
    }
}

/// The registrant state (`SBX_IAX2_STATE_*`), or -1.
#[no_mangle]
pub extern "C" fn sbx_iax2_reg_state() -> c_int {
    match registrant_mut() {
        Some(r) => reg_state_code(r.state()),
        None => -1,
    }
}

/// 1 if the registrant has an unacknowledged frame, else 0.
#[no_mangle]
pub extern "C" fn sbx_iax2_reg_has_unacked() -> c_int {
    match registrant_mut() {
        Some(r) if r.has_unacked() => 1,
        _ => 0,
    }
}

// =====================================================================
// Registration: registrar (server) side
// =====================================================================

/// Create the single registrar with the shared secret it checks against.
///
/// # Safety
/// `pw` points to `pw_len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_registrar_new(
    local_call: u16,
    now_ms: u32,
    retransmit_ms: u32,
    max_retries: u32,
    refresh_s: u16,
    pw: *const u8,
    pw_len: u32,
) {
    let cfg = RegConfig {
        retransmit_ms,
        max_retries: max_retries.min(255) as u8,
        refresh_s,
    };
    registrar_put(Registrar::new(local_call, now_ms, cfg, unsafe {
        slice(pw, pw_len)
    }));
}

/// Take a received datagram (registrar). `challenge` is the string to put in
/// the REGAUTH when a first REGREQ arrives. Returns a recv code; on
/// `SBX_IAX2_REG_REGISTERED` the refresh interval is written to
/// `*out_refresh` when not null. Drain afterwards.
///
/// # Safety
/// `dg`/`challenge` point to their byte counts; `out_refresh`, when not
/// null, to a `uint16_t`.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_registrar_recv(
    dg: *const u8,
    dg_len: u32,
    now_ms: u32,
    challenge: *const u8,
    challenge_len: u32,
    out_refresh: *mut u16,
) -> c_int {
    let Some(r) = registrar_mut() else {
        return SBX_IAX2_IGNORED;
    };
    let d = unsafe { slice(dg, dg_len) };
    let ch = unsafe { slice(challenge, challenge_len) };
    reg_recv_code(r.recv(d, now_ms, ch), out_refresh)
}

/// The next datagram to transmit (registrar). Length, 0, or -1.
///
/// # Safety
/// `out` points to `out_len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_registrar_drain(
    now_ms: u32,
    out: *mut u8,
    out_len: u32,
) -> c_int {
    let Some(r) = registrar_mut() else { return -1 };
    if out.is_null() {
        return -1;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, out_len as usize) };
    match r.drain(now_ms, o) {
        Some(n) => n as c_int,
        None => 0,
    }
}

/// The registrar state (`SBX_IAX2_STATE_*`), or -1.
#[no_mangle]
pub extern "C" fn sbx_iax2_registrar_state() -> c_int {
    match registrar_mut() {
        Some(r) => reg_state_code(r.state()),
        None => -1,
    }
}

/// # Safety
/// `out_refresh`, when not null, points to one `uint16_t`.
unsafe fn reg_recv_code(r: RegRecv, out_refresh: *mut u16) -> c_int {
    match r {
        RegRecv::Ignored => SBX_IAX2_IGNORED,
        RegRecv::Challenged => SBX_IAX2_REG_CHALLENGED,
        RegRecv::Authenticating => SBX_IAX2_REG_AUTHENTICATING,
        RegRecv::Registered(refresh) => {
            if !out_refresh.is_null() {
                unsafe { *out_refresh = refresh };
            }
            SBX_IAX2_REG_REGISTERED
        }
        RegRecv::Rejected => SBX_IAX2_REJECTED,
        RegRecv::AuthFailed => SBX_IAX2_AUTH_FAILED,
    }
}

// =====================================================================
// Stateless helpers: G.711 mu-law and the MD5 challenge response
// =====================================================================

/// Encode `n` 16-bit linear samples to mu-law bytes. Returns the count.
///
/// # Safety
/// `pcm` points to `n` `int16_t`; `out` to `out_len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_ulaw_encode(
    pcm: *const i16,
    n: u32,
    out: *mut u8,
    out_len: u32,
) -> c_int {
    if pcm.is_null() || out.is_null() {
        return -1;
    }
    let p = unsafe { core::slice::from_raw_parts(pcm, n as usize) };
    let o = unsafe { core::slice::from_raw_parts_mut(out, out_len as usize) };
    g711::encode(p, o) as c_int
}

/// Decode `n` mu-law bytes to 16-bit linear samples. Returns the count.
///
/// # Safety
/// `ulaw` points to `n` bytes; `out` to `out_len` `int16_t`.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_ulaw_decode(
    ulaw: *const u8,
    n: u32,
    out: *mut i16,
    out_len: u32,
) -> c_int {
    if ulaw.is_null() || out.is_null() {
        return -1;
    }
    let u = unsafe { core::slice::from_raw_parts(ulaw, n as usize) };
    let o = unsafe { core::slice::from_raw_parts_mut(out, out_len as usize) };
    g711::decode(u, o) as c_int
}

/// Write the 32-character lower-case hex MD5 challenge response
/// (`MD5(challenge || password)`) into `out32` (32 bytes). 0 or -1.
///
/// # Safety
/// `challenge`/`pw` point to their byte counts; `out32` to 32 writable
/// bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_iax2_md5_challenge(
    challenge: *const u8,
    challenge_len: u32,
    pw: *const u8,
    pw_len: u32,
    out32: *mut u8,
) -> c_int {
    if out32.is_null() {
        return -1;
    }
    let ch = unsafe { slice(challenge, challenge_len) };
    let p = unsafe { slice(pw, pw_len) };
    let mut hex = [0u8; 32];
    md5::challenge_response(ch, p, &mut hex);
    let o = unsafe { core::slice::from_raw_parts_mut(out32, 32) };
    o.copy_from_slice(&hex);
    0
}
