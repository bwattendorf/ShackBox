//! C interface for the MQTT subscriber (see `include/shackbox_mqtt.h` and
//! the `mqtt` crate): the firmware subscribes to PSKReporter's broker to be
//! told who heard its call.
//!
//! **No network code.** The firmware owns the socket (TCP, or TLS on
//! port 1884). This is the protocol state machine only: `sbx_mqtt_service`
//! says what to do next (open the socket, send these bytes, close, or
//! wait), and `sbx_mqtt_received` is fed the bytes that arrive and hands
//! each application message back through a callback. One subscriber, a
//! static driven from the Wi-Fi task; integers and pointers only, no float.
//!
//! The client id and topic strings passed to `sbx_mqtt_init` MUST live as
//! long as the subscriber is used (the firmware passes constants); their
//! bytes are copied into this module's own static buffers, so the caller
//! need not keep them, but they must be valid UTF-8 and fit.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, c_void, CStr};

use mqtt::client::{Action, Client};

/// A NULL pointer or an argument that cannot be right.
pub const SBX_MQTT_BAD_ARG: c_int = -1;
/// The client id or topic is not valid UTF-8, or does not fit the static
/// buffer (`sbx_mqtt_max_id` / `sbx_mqtt_max_topic`).
pub const SBX_MQTT_BAD_STR: c_int = -2;
/// `sbx_mqtt_init` has not been called (no subscriber yet).
pub const SBX_MQTT_NO_CLIENT: c_int = -3;
/// A whole-stream parse error: the caller should close the socket.
pub const SBX_MQTT_STREAM_ERR: c_int = -4;

/// `sbx_mqtt_service` results (also written to its `*out_arg`).
pub const SBX_MQTT_OPEN: c_int = 0;
pub const SBX_MQTT_SEND: c_int = 1;
pub const SBX_MQTT_CLOSE: c_int = 2;
pub const SBX_MQTT_WAIT: c_int = 3;

const ID_CAP: usize = 64;
const TOPIC_CAP: usize = 160;

struct Global {
    id: UnsafeCell<[u8; ID_CAP]>,
    topic: UnsafeCell<[u8; TOPIC_CAP]>,
    client: UnsafeCell<Option<Client<'static>>>,
}
// Driven from one task only, never re-entered.
unsafe impl Sync for Global {}

static G: Global = Global {
    id: UnsafeCell::new([0; ID_CAP]),
    topic: UnsafeCell::new([0; TOPIC_CAP]),
    client: UnsafeCell::new(None),
};

/// The broker and ports the subscriber talks to (the firmware opens the
/// socket; nothing here connects).
#[no_mangle]
pub extern "C" fn sbx_mqtt_pskr_host() -> *const c_char {
    // mqtt::PSKR_HOST is a &str without a NUL; a fixed NUL-terminated copy.
    c"mqtt.pskreporter.info".as_ptr().cast()
}
#[no_mangle]
pub extern "C" fn sbx_mqtt_pskr_port_tcp() -> u16 {
    mqtt::PSKR_PORT_TCP
}
#[no_mangle]
pub extern "C" fn sbx_mqtt_pskr_port_tls() -> u16 {
    mqtt::PSKR_PORT_TLS
}

/// The longest client id / topic the static buffers hold.
#[no_mangle]
pub extern "C" fn sbx_mqtt_max_id() -> u32 {
    ID_CAP as u32
}
#[no_mangle]
pub extern "C" fn sbx_mqtt_max_topic() -> u32 {
    TOPIC_CAP as u32
}

/// # Safety
/// `p` is NULL or a NUL-terminated string.
unsafe fn cstr<'a>(p: *const c_char) -> Option<&'a [u8]> {
    if p.is_null() {
        return None;
    }
    Some(unsafe { CStr::from_ptr(p) }.to_bytes())
}

/// Copy `src` into the static buffer `buf` and return a `'static` str over
/// the copy, or `None` if it is empty-allowed-but-invalid UTF-8 or does not
/// fit. (The client id may be empty; the topic may not.)
///
/// # Safety
/// `buf` is one of this module's own statics with `cap` bytes.
unsafe fn store<'s>(buf: *mut u8, cap: usize, src: &[u8]) -> Option<&'s str> {
    if src.len() > cap {
        return None;
    }
    // Reject anything but valid UTF-8 up front (MQTT strings are UTF-8).
    let s = core::str::from_utf8(src).ok()?;
    // SAFETY: buf has cap bytes; src fits.
    unsafe {
        core::ptr::copy_nonoverlapping(src.as_ptr(), buf, src.len());
    }
    // A reference into the static buffer is genuinely 'static.
    // SAFETY: buf is a static of cap bytes; we wrote src.len() valid UTF-8.
    let kept = unsafe { core::slice::from_raw_parts(buf as *const u8, s.len()) };
    core::str::from_utf8(kept).ok()
}

/// Create (or replace) the subscriber for `topic`, announcing `client_id`
/// (may be empty) and keeping alive every `keep_alive_s` seconds. Returns
/// 0, or a negative error (SBX_MQTT_BAD_ARG / SBX_MQTT_BAD_STR). The
/// strings are copied into this module's buffers.
///
/// # Safety
/// `client_id` and `topic` are NUL-terminated strings (`client_id` may be
/// NULL for an empty id).
#[no_mangle]
pub unsafe extern "C" fn sbx_mqtt_init(
    client_id: *const c_char,
    topic: *const c_char,
    keep_alive_s: u16,
    seed: u32,
) -> c_int {
    // An empty/NULL client id is allowed; a topic is required.
    let id_src = unsafe { cstr(client_id) }.unwrap_or(&[]);
    let Some(topic_src) = (unsafe { cstr(topic) }) else {
        return SBX_MQTT_BAD_ARG;
    };
    if topic_src.is_empty() {
        return SBX_MQTT_BAD_ARG;
    }
    // SAFETY: the module's own statics; single task.
    let Some(id) = (unsafe { store(G.id.get().cast::<u8>(), ID_CAP, id_src) }) else {
        return SBX_MQTT_BAD_STR;
    };
    let Some(topic) = (unsafe { store(G.topic.get().cast::<u8>(), TOPIC_CAP, topic_src) }) else {
        return SBX_MQTT_BAD_STR;
    };
    // SAFETY: single task, no re-entry.
    unsafe {
        *G.client.get() = Some(Client::new(id, topic, keep_alive_s, seed));
    }
    0
}

/// # Safety: single task, no re-entry.
unsafe fn client() -> Option<&'static mut Client<'static>> {
    unsafe { (*G.client.get()).as_mut() }
}

/// Begin the first connection attempt (allowed at once). 0, or
/// SBX_MQTT_NO_CLIENT.
#[no_mangle]
pub extern "C" fn sbx_mqtt_start(now_s: u32) -> c_int {
    // SAFETY: single task.
    match unsafe { client() } {
        Some(c) => {
            c.start(now_s);
            0
        }
        None => SBX_MQTT_NO_CLIENT,
    }
}

/// The firmware opened the socket. 0 or SBX_MQTT_NO_CLIENT.
#[no_mangle]
pub extern "C" fn sbx_mqtt_socket_opened(now_s: u32) -> c_int {
    // SAFETY: single task.
    match unsafe { client() } {
        Some(c) => {
            c.socket_opened(now_s);
            0
        }
        None => SBX_MQTT_NO_CLIENT,
    }
}

/// The socket closed (by us or the far end). 0 or SBX_MQTT_NO_CLIENT.
#[no_mangle]
pub extern "C" fn sbx_mqtt_socket_closed(now_s: u32) -> c_int {
    // SAFETY: single task.
    match unsafe { client() } {
        Some(c) => {
            c.socket_closed(now_s);
            0
        }
        None => SBX_MQTT_NO_CLIENT,
    }
}

/// What to do next. Returns an SBX_MQTT_* action and writes its argument to
/// `*out_arg` (SEND: the number of bytes written to `out`; WAIT: the
/// seconds to wait; OPEN/CLOSE: 0), or SBX_MQTT_NO_CLIENT / SBX_MQTT_BAD_ARG.
///
/// # Safety
/// `out` has `out_cap` writable bytes; `out_arg` is a valid `uint32_t*`.
#[no_mangle]
pub unsafe extern "C" fn sbx_mqtt_service(
    now_s: u32,
    out: *mut u8,
    out_cap: u32,
    out_arg: *mut u32,
) -> c_int {
    if out.is_null() || out_arg.is_null() {
        return SBX_MQTT_BAD_ARG;
    }
    // SAFETY: single task.
    let Some(c) = (unsafe { client() }) else {
        return SBX_MQTT_NO_CLIENT;
    };
    // SAFETY: out has out_cap writable bytes.
    let buf = unsafe { core::slice::from_raw_parts_mut(out, out_cap as usize) };
    let (code, arg) = match c.service(now_s, buf) {
        Action::Open => (SBX_MQTT_OPEN, 0),
        Action::Send(n) => (SBX_MQTT_SEND, n as u32),
        Action::Close => (SBX_MQTT_CLOSE, 0),
        Action::Wait(s) => (SBX_MQTT_WAIT, s),
    };
    // SAFETY: out_arg checked non-null.
    unsafe {
        *out_arg = arg;
    }
    code
}

/// A callback for each application message: `ctx` is passed through
/// unchanged, `topic`/`payload` point into the parser's buffer for the
/// call only (do not keep the pointers).
pub type PublishCb = extern "C" fn(
    ctx: *mut c_void,
    topic: *const u8,
    topic_len: u32,
    payload: *const u8,
    payload_len: u32,
);

/// Feed received bytes. Parses every whole packet at the front of `buf`,
/// drives the state and calls `cb` for each PUBLISH. Returns the number of
/// bytes consumed (keep the rest and call again with more), or a negative
/// error: SBX_MQTT_STREAM_ERR means a malformed stream (close the socket).
///
/// # Safety
/// `buf` points to `len` readable bytes; `cb` is a valid function pointer;
/// `ctx` is whatever `cb` expects.
#[no_mangle]
pub unsafe extern "C" fn sbx_mqtt_received(
    now_s: u32,
    buf: *const u8,
    len: u32,
    cb: Option<PublishCb>,
    ctx: *mut c_void,
) -> c_int {
    if buf.is_null() {
        return SBX_MQTT_BAD_ARG;
    }
    // SAFETY: single task.
    let Some(c) = (unsafe { client() }) else {
        return SBX_MQTT_NO_CLIENT;
    };
    // SAFETY: buf has len readable bytes.
    let bytes = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    match c.received(now_s, bytes, |topic, payload| {
        if let Some(cb) = cb {
            cb(
                ctx,
                topic.as_ptr(),
                topic.len() as u32,
                payload.as_ptr(),
                payload.len() as u32,
            );
        }
    }) {
        Ok(n) => c_int::try_from(n).unwrap_or(c_int::MAX),
        Err(_) => SBX_MQTT_STREAM_ERR,
    }
}

/// 1 once the subscription is confirmed (messages are flowing), else 0.
#[no_mangle]
pub extern "C" fn sbx_mqtt_is_ready() -> c_int {
    // SAFETY: single task.
    match unsafe { client() } {
        Some(c) => c_int::from(c.is_ready()),
        None => 0,
    }
}

/// 1 while a socket should be open (anything but waiting to retry), else 0.
#[no_mangle]
pub extern "C" fn sbx_mqtt_is_connected() -> c_int {
    // SAFETY: single task.
    match unsafe { client() } {
        Some(c) => c_int::from(c.is_connected()),
        None => 0,
    }
}
