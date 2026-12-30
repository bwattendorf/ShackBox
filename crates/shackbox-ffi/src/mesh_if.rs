//! C interface for the MeshCore companion client (see
//! `include/shackbox_mesh.h` and the `meshcore` crate).
//!
//! The firmware owns the socket; the state lives in memory it lends
//! (`work.rs`). One task. Nothing here keys the radio: the LoRa board on the
//! other end of the socket does its own radio work.

use crate::work;
use core::ffi::{c_int, c_void};
use meshcore::{Client, Link, Message, SendState, Target};

const TAG: u32 = 0x4D45_5331; // "MES1"

/// C: `struct sbx_mesh_status`.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxMeshStatus {
    pub link: u8,
    pub send: u8,
    pub send_err: u8,
    pub channels: u8,
    pub nodes: u16,
    pub messages: u16,
    pub khz: u32,
    pub changes: u32,
    /// No padding in these three: the C side compares them whole.
    pub name: [u8; 36],
}

/// C: `struct sbx_mesh_message`.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxMeshMessage {
    pub mine: u8,
    /// The channel, or `SBX_MESH_DIRECT`: with `key`.
    pub channel: u8,
    pub has_snr: u8,
    pub snr4: i8,
    pub key: [u8; 6],
    pub zero: [u8; 2],
    pub time: u32,
    pub text: [u8; 168],
}

/// C: `struct sbx_mesh_node`.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxMeshNode {
    pub key: [u8; 6],
    pub kind: u8,
    pub has_pos: u8,
    pub advert: u32,
    pub lat_e6: i32,
    pub lon_e6: i32,
    pub name: [u8; 36],
}

const DIRECT: u8 = 0xFF;
const _: () = assert!(
    core::mem::size_of::<SbxMeshStatus>() == 52
        && core::mem::size_of::<SbxMeshMessage>() == 184
        && core::mem::size_of::<SbxMeshNode>() == 56
);

fn fill<const N: usize>(dst: &mut [u8; N], s: &str) {
    *dst = [0; N];
    let n = s.len().min(N - 1);
    if let (Some(d), Some(s)) = (dst.get_mut(..n), s.as_bytes().get(..n)) {
        d.copy_from_slice(s);
    }
}

/// The state in `work`, if it is ours.
unsafe fn st<'a>(work: *mut c_void) -> Option<&'a mut Client> {
    // SAFETY: as each caller below promises.
    unsafe { work::get::<Client>(work, TAG) }
}

/// Bytes the caller lends.
#[no_mangle]
pub extern "C" fn sbx_mesh_work_size() -> u32 {
    work::size::<Client>()
}

/// Make the state. 0, or -1 NULL, -2 too small.
///
/// # Safety
/// `work` is NULL or `size` writable bytes, the caller's until done.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_work_init(work: *mut c_void, size: u32) -> c_int {
    static FRESH: Client = Client::new();
    // SAFETY: place hands the closure room for a Client; FRESH is plain data
    // (no pointers, nothing to drop), so a copy of its bytes is a Client.
    unsafe {
        work::place(work, size, TAG, |p: *mut Client| {
            core::ptr::copy_nonoverlapping(&FRESH, p, 1);
        })
    }
}

/// Mark the state unused.
///
/// # Safety
/// `work` is NULL or memory given to `sbx_mesh_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<Client>(work, TAG) }
}

/// The socket is open.
///
/// # Safety
/// `work` as for `sbx_mesh_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_connected(work: *mut c_void, now_ms: u32, unix: u32) {
    // SAFETY: as the caller promises.
    if let Some(c) = unsafe { st(work) } {
        c.connected(now_ms, unix);
    }
}

/// The socket is gone.
///
/// # Safety
/// `work` as for `sbx_mesh_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_closed(work: *mut c_void) {
    // SAFETY: as the caller promises.
    if let Some(c) = unsafe { st(work) } {
        c.closed();
    }
}

/// Bytes to send now into `out`: how many, 0 none, -1 `out` too small.
///
/// # Safety
/// `work` as for `sbx_mesh_work_done`; `out` NULL or `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_poll(
    work: *mut c_void,
    now_ms: u32,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(c) = (unsafe { st(work) }) else {
        return -1;
    };
    if out.is_null() || cap < SBX_MESH_OUT as c_int {
        return -1;
    }
    let Some(b) = c.poll(now_ms) else {
        return 0;
    };
    if b.len() > SBX_MESH_OUT {
        return -1;
    }
    // SAFETY: out has cap >= SBX_MESH_OUT >= b.len() writable bytes.
    unsafe { core::ptr::copy_nonoverlapping(b.as_ptr(), out, b.len()) };
    b.len() as c_int
}

/// The most `sbx_mesh_poll` gives.
pub const SBX_MESH_OUT: usize = meshcore::frame::HEAD + meshcore::FRAME_MAX;

/// Bytes from the socket.
///
/// # Safety
/// `work` as for `sbx_mesh_work_done`; `data` NULL or `n` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_received(
    work: *mut c_void,
    now_ms: u32,
    data: *const u8,
    n: c_int,
) {
    if data.is_null() || n <= 0 {
        return;
    }
    // SAFETY: as the caller promises.
    if let Some(c) = unsafe { st(work) } {
        // SAFETY: n > 0 readable bytes.
        c.received(now_ms, unsafe {
            core::slice::from_raw_parts(data, n as usize)
        });
    }
}

/// How it stands. 0, or -1.
///
/// # Safety
/// `work` as for `sbx_mesh_work_done`; `out` NULL or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_status(work: *mut c_void, out: *mut SbxMeshStatus) -> c_int {
    // SAFETY: as the caller promises.
    let (Some(c), false) = (unsafe { st(work) }, out.is_null()) else {
        return -1;
    };
    let (send, send_err) = match c.send {
        SendState::None => (0, 0),
        SendState::Queued => (1, 0),
        SendState::Sent => (2, 0),
        SendState::Confirmed => (3, 0),
        SendState::Refused(e) => (4, e),
        SendState::Unsure => (5, 0),
    };
    let mut s = SbxMeshStatus {
        link: match c.link {
            Link::Off => 0,
            Link::Starting => 1,
            Link::Ready => 2,
            Link::NoAnswer => 3,
            Link::NotMeshCore => 4,
        },
        send,
        send_err,
        channels: c.channels().len() as u8,
        nodes: c.nodes().len() as u16,
        messages: c.messages().len() as u16,
        khz: c.khz,
        changes: c.changes,
        name: [0; 36],
    };
    fill(&mut s.name, c.name.as_str());
    // SAFETY: out is not NULL and writable.
    unsafe { out.write(s) };
    0
}

/// Channel `i`'s name ("" unused). 0, or -1 no such channel.
///
/// # Safety
/// `work` as for `sbx_mesh_work_done`; `name` NULL or 33 writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_channel(
    work: *mut c_void,
    i: c_int,
    name: *mut [u8; 33],
) -> c_int {
    // SAFETY: as the caller promises.
    let c = unsafe { st(work) };
    let ch = c.and_then(|c| usize::try_from(i).ok().and_then(|i| c.channels().get(i)));
    let (Some(ch), false) = (ch, name.is_null()) else {
        return -1;
    };
    let mut b = [0; 33];
    fill(&mut b, ch.as_str());
    // SAFETY: name has 33 writable bytes.
    unsafe { name.write(b) };
    0
}

/// Node `i`, the one heard last first. 0, or -1.
///
/// # Safety
/// `work` as for `sbx_mesh_work_done`; `out` NULL or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_node(
    work: *mut c_void,
    i: c_int,
    out: *mut SbxMeshNode,
) -> c_int {
    // SAFETY: as the caller promises.
    let c = unsafe { st(work) };
    let n = c.and_then(|c| usize::try_from(i).ok().and_then(|i| c.nodes().get(i)));
    let (Some(n), false) = (n, out.is_null()) else {
        return -1;
    };
    let good = n.lat.unsigned_abs() <= 90_000_000 && n.lon.unsigned_abs() <= 180_000_000;
    let mut o = SbxMeshNode {
        key: n.key,
        kind: n.kind,
        has_pos: u8::from(good && (n.lat != 0 || n.lon != 0)),
        advert: n.advert,
        lat_e6: n.lat,
        lon_e6: n.lon,
        name: [0; 36],
    };
    fill(&mut o.name, n.name.as_str());
    // SAFETY: out is writable.
    unsafe { out.write(o) };
    0
}

/// Message `i`, the newest first. 0, or -1.
///
/// # Safety
/// `work` as for `sbx_mesh_work_done`; `out` NULL or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_message(
    work: *mut c_void,
    i: c_int,
    out: *mut SbxMeshMessage,
) -> c_int {
    // SAFETY: as the caller promises.
    let c = unsafe { st(work) };
    let m = c.and_then(|c| {
        usize::try_from(i)
            .ok()
            .and_then(|i| c.messages().iter().rev().nth(i))
    });
    let (Some(m), false) = (m, out.is_null()) else {
        return -1;
    };
    let (channel, key) = match m.with {
        Target::Channel(c) => (c, [0; 6]),
        Target::Node(k) => (DIRECT, k),
    };
    let mut o = SbxMeshMessage {
        mine: u8::from(m.mine),
        channel,
        has_snr: u8::from(m.snr4.is_some()),
        snr4: m.snr4.unwrap_or(0),
        key,
        zero: [0; 2],
        time: m.time,
        text: [0; 168],
    };
    fill(&mut o.text, m.text.as_str());
    // SAFETY: out is writable.
    unsafe { out.write(o) };
    0
}

/// A message kept from before (the card's), older than all put back after it.
/// 0, or -1.
///
/// # Safety
/// `work` as for `sbx_mesh_work_done`; `m` NULL or readable.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_restore(work: *mut c_void, m: *const SbxMeshMessage) -> c_int {
    // SAFETY: as the caller promises.
    let (Some(c), false) = (unsafe { st(work) }, m.is_null()) else {
        return -1;
    };
    // SAFETY: m is readable.
    let m = unsafe { m.read() };
    c.restore(Message {
        mine: m.mine != 0,
        with: if m.channel == DIRECT {
            Target::Node(m.key)
        } else {
            Target::Channel(m.channel)
        },
        snr4: (m.has_snr != 0).then_some(m.snr4),
        time: m.time,
        text: meshcore::Text::from_wire(&m.text),
    });
    0
}

/// All messages forgotten.
///
/// # Safety
/// `work` as for `sbx_mesh_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_clear(work: *mut c_void) {
    // SAFETY: as the caller promises.
    if let Some(c) = unsafe { st(work) } {
        c.clear();
    }
}

/// The operator's text (`n` bytes, UTF-8) to `channel`, or with
/// `SBX_MESH_DIRECT` to the node `key`. 1 taken, 0 not (not ready, one still
/// under way, empty, too long, no such place, `unix` 0), -1.
///
/// # Safety
/// `work` as for `sbx_mesh_work_done`; `key` NULL or 6 readable bytes;
/// `text` NULL or `n` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_mesh_send(
    work: *mut c_void,
    channel: u8,
    key: *const [u8; 6],
    text: *const u8,
    n: c_int,
    unix: u32,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(c) = (unsafe { st(work) }) else {
        return -1;
    };
    if text.is_null() || n <= 0 || (channel == DIRECT && key.is_null()) {
        return -1;
    }
    let to = if channel == DIRECT {
        // SAFETY: key is not NULL: 6 readable bytes.
        Target::Node(unsafe { key.read() })
    } else {
        Target::Channel(channel)
    };
    // SAFETY: n > 0 readable bytes.
    let t = unsafe { core::slice::from_raw_parts(text, n as usize) };
    let Ok(t) = core::str::from_utf8(t) else {
        return 0;
    };
    c_int::from(c.send(to, t, unix))
}
