//! C interface for Field Day networked logging (see
//! `include/shackbox_fdnet.h`).
//!
//! One shared log of up to `CAP` entries (about 42 kB of static memory)
//! for this station; the firmware carries the messages over Wi-Fi (UDP
//! broadcast) and calls `sbx_fdnet_receive` with each one heard. Integers
//! and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, c_void, CStr};
use fdnet::wire::{entry, handle, status, MSG_MAX};
use fdnet::{Contact, Error, Log, Mode, Text, What};

/// Entries the shared log holds.
pub const CAP: usize = 1024;

/// The running score (C: `struct sbx_fdnet_tally`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxFdTally {
    pub contacts: u32,
    pub dupes: u32,
    pub voided: u32,
    pub points: u32,
    pub cw: u32,
    pub phone: u32,
    pub digital: u32,
    pub entries: u32,
    pub refused: u32,
}

/// One entry for a log screen (C: `struct sbx_fdnet_entry`).
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct SbxFdEntry {
    pub node: i32,
    pub seq: u32,
    /// 0 contact, 1 void.
    pub kind: i32,
    /// For a contact: 1 counts, 0 dupe, -1 struck out.
    pub state: i32,
    pub time: u32,
    pub khz: u32,
    pub mode: i32,
    pub call: [u8; 13],
    pub class: [u8; 5],
    pub section: [u8; 5],
    /// For a void: the entry struck out.
    pub void_node: i32,
    pub void_seq: u32,
}

/// Sends one message (C: `sbx_fdnet_send_fn`).
pub type SendFn = Option<extern "C" fn(ctx: *mut c_void, msg: *const u8, len: c_int)>;

struct Global(UnsafeCell<Log<CAP>>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(Log::new(1)));

fn st() -> &'static mut Log<CAP> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

fn err(e: Error) -> c_int {
    match e {
        Error::Full => -1,
        Error::Invalid => -2,
        Error::TooManyNodes => -3,
    }
}

fn text<const N: usize>(p: *const c_char) -> Option<Text<N>> {
    if p.is_null() {
        return None;
    }
    // SAFETY: the caller passes a NUL-terminated string.
    let s = unsafe { CStr::from_ptr(p) };
    Text::new(s.to_bytes())
}

fn contact(time: u32, khz: u32, mode: c_int, call: *const c_char, class: *const c_char, section: *const c_char) -> Option<Contact> {
    Some(Contact {
        time,
        khz,
        mode: Mode::from_code(u8::try_from(mode).ok()?)?,
        call: text(call)?,
        class: text(class)?,
        section: text(section)?,
    })
}

fn put(out: *mut u8, cap: c_int, f: impl FnOnce(&mut [u8]) -> Option<usize>) -> c_int {
    if out.is_null() || cap <= 0 {
        return -4;
    }
    // SAFETY: `out` points to `cap` bytes (checked non-null above).
    let o = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    f(o).map_or(-4, |n| n as c_int)
}

/// Start an empty shared log as node `node` (1..255): 0, or -2.
#[no_mangle]
pub extern "C" fn sbx_fdnet_init(node: c_int) -> c_int {
    let Ok(n) = u8::try_from(node) else { return -2 };
    if n == 0 {
        return -2;
    }
    *st() = Log::new(n);
    0
}

/// Log a contact made here (mode 0 CW, 1 phone, 2 digital; text upper or
/// lower case, letters, digits and '/'); the message to broadcast goes to
/// `out`. Its length, or -1 log full, -2 invalid, -4 `out` too small.
///
/// # Safety
/// The strings are NUL-terminated; `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_log(
    time: u32,
    khz: u32,
    mode: c_int,
    call: *const c_char,
    class: *const c_char,
    section: *const c_char,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    let Some(c) = contact(time, khz, mode, call, class, section) else { return -2 };
    let log = st();
    match log.log(c) {
        Ok(e) => put(out, cap, |o| entry(log.me(), &e, o)),
        Err(e) => err(e),
    }
}

/// Strike out entry `seq` of `node`; the message to broadcast goes to
/// `out`. Its length, or a negative error as for `sbx_fdnet_log`.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_void(node: c_int, seq: u32, out: *mut u8, cap: c_int) -> c_int {
    let Ok(n) = u8::try_from(node) else { return -2 };
    let log = st();
    match log.void(n, seq) {
        Ok(e) => put(out, cap, |o| entry(log.me(), &e, o)),
        Err(e) => err(e),
    }
}

/// This node's STATUS message (broadcast it every few seconds). Its
/// length, or -4.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_status(out: *mut u8, cap: c_int) -> c_int {
    let log = st();
    put(out, cap, |o| status(log, o))
}

/// A message heard from the network; `send` is called with each answer to
/// broadcast (it may be NULL to stay silent).
///
/// # Safety
/// `msg` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_receive(msg: *const u8, len: c_int, send: SendFn, ctx: *mut c_void) {
    if msg.is_null() || len <= 0 || len > 255 {
        return;
    }
    // SAFETY: `msg` points to `len` bytes.
    let m = unsafe { core::slice::from_raw_parts(msg, len as usize) };
    handle(st(), m, &mut |b: &[u8]| {
        if let Some(f) = send {
            f(ctx, b.as_ptr(), b.len() as c_int);
        }
    });
}

/// Would this contact be a dupe in the shared log now? 1, 0, or -2.
///
/// # Safety
/// `call` is NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_is_dupe(khz: u32, mode: c_int, call: *const c_char) -> c_int {
    let class = c"X".as_ptr();
    let Some(c) = contact(0, khz, mode, call, class, class) else { return -2 };
    st().is_dupe(&c) as c_int
}

/// The running score.
///
/// # Safety
/// `out` points to one `struct sbx_fdnet_tally`.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_tally(out: *mut SbxFdTally) {
    if out.is_null() {
        return;
    }
    let log = st();
    let t = log.tally();
    let v = SbxFdTally {
        contacts: t.contacts,
        dupes: t.dupes,
        voided: t.voided,
        points: t.points,
        cw: t.by_mode[0],
        phone: t.by_mode[1],
        digital: t.by_mode[2],
        entries: log.len() as u32,
        refused: log.refused,
    };
    // SAFETY: `out` is non-null and points to one struct.
    unsafe { *out = v };
}

fn copy(dst: &mut [u8], s: &[u8]) {
    let room = dst.len().saturating_sub(1);
    for (d, c) in dst.iter_mut().zip(s.iter()).take(room) {
        *d = *c;
    }
}

/// Entry `i` (0 .. entries - 1, in arrival order): 1 if it was filled
/// in, 0 if there is no such entry.
///
/// # Safety
/// `out` points to one `struct sbx_fdnet_entry`.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_entry(i: c_int, out: *mut SbxFdEntry) -> c_int {
    if out.is_null() || i < 0 {
        return 0;
    }
    let log = st();
    let Some(e) = log.entries().nth(i as usize).copied() else { return 0 };
    let mut v = SbxFdEntry {
        node: e.node as i32,
        seq: e.seq,
        kind: 0,
        state: -1,
        time: 0,
        khz: 0,
        mode: 0,
        call: [0; 13],
        class: [0; 5],
        section: [0; 5],
        void_node: 0,
        void_seq: 0,
    };
    match e.what {
        What::Contact(c) => {
            v.state = match log.counts(&e) {
                Some(true) => 1,
                Some(false) => 0,
                None => -1,
            };
            v.time = c.time;
            v.khz = c.khz;
            v.mode = c.mode.code() as i32;
            copy(&mut v.call, c.call.as_bytes());
            copy(&mut v.class, c.class.as_bytes());
            copy(&mut v.section, c.section.as_bytes());
        }
        What::Void { node, seq } => {
            v.kind = 1;
            v.void_node = node as i32;
            v.void_seq = seq;
        }
    }
    // SAFETY: `out` is non-null and points to one struct.
    unsafe { *out = v };
    1
}

/// Longest message (for buffers): `SBX_FDNET_MSG_MAX`.
pub const MSG: usize = MSG_MAX;
