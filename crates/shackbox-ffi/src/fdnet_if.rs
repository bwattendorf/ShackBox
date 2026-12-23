//! C interface for Field Day networked logging (see
//! `include/shackbox_fdnet.h`).
//!
//! One shared log of up to `CAP` entries (about 42 kB) for this station;
//! the firmware carries the messages over Wi-Fi (UDP broadcast) and calls
//! `sbx_fdnet_receive` with each one heard. Integers and pointers only;
//! one task.
//!
//! The log is a static built on first use, or it lives in memory the
//! caller gives instead (see `work`): `sbx_fdnet_work_size`,
//! `sbx_fdnet_work_init`, then the `*_in` functions (each the function of
//! the same name, on that log), then `sbx_fdnet_work_done`. A program that
//! uses only those links none of the static state.

use contest::fieldday::{Class, Source};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, c_void, CStr};
use core::mem::MaybeUninit;
use fdnet::export::log_json;
use fdnet::feed::{feed_json, Claim, Header, Heard, Setup};
use fdnet::wire::{entry, handle, status, MSG_MAX};
use fdnet::{Contact, Error, Log, Mode, Text, What, MAX_NODES};

use crate::work;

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

struct Global(UnsafeCell<MaybeUninit<Log<CAP>>>, UnsafeCell<bool>);
// One task only.
unsafe impl Sync for Global {}

// Built on first use, so the static is all zero (no 42 kB in .data).
static ST: Global = Global(
    UnsafeCell::new(MaybeUninit::uninit()),
    UnsafeCell::new(false),
);

/// The static log made afresh in place as node `me` (never on the stack:
/// it is about 42 kB).
fn st_make(me: u8) -> &'static mut Log<CAP> {
    // SAFETY: single task, no re-entry; init_in writes the whole log.
    unsafe {
        let log = Log::init_in(&mut *ST.0.get(), me);
        *ST.1.get() = true;
        log
    }
}

fn st() -> &'static mut Log<CAP> {
    // SAFETY: single task, no re-entry; the flag says init_in made it.
    unsafe {
        if *ST.1.get() {
            (*ST.0.get()).assume_init_mut()
        } else {
            st_make(1)
        }
    }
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

fn contact(
    time: u32,
    khz: u32,
    mode: c_int,
    call: *const c_char,
    class: *const c_char,
    section: *const c_char,
) -> Option<Contact> {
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

// ----------------------------------- the calls, on whichever log is given

fn node_of(node: c_int) -> Option<u8> {
    u8::try_from(node).ok().filter(|&n| n != 0)
}

fn do_log(log: &mut Log<CAP>, c: Option<Contact>, out: *mut u8, cap: c_int) -> c_int {
    let Some(c) = c else { return -2 };
    match log.log(c) {
        Ok(e) => put(out, cap, |o| entry(log.me(), &e, o)),
        Err(e) => err(e),
    }
}

fn do_void(log: &mut Log<CAP>, node: c_int, seq: u32, out: *mut u8, cap: c_int) -> c_int {
    let Ok(n) = u8::try_from(node) else { return -2 };
    match log.void(n, seq) {
        Ok(e) => put(out, cap, |o| entry(log.me(), &e, o)),
        Err(e) => err(e),
    }
}

fn do_status(log: &Log<CAP>, out: *mut u8, cap: c_int) -> c_int {
    put(out, cap, |o| status(log, o))
}

/// # Safety
/// `msg` is null or points to `len` bytes.
unsafe fn do_receive(
    log: &mut Log<CAP>,
    msg: *const u8,
    len: c_int,
    send: SendFn,
    ctx: *mut c_void,
) {
    if msg.is_null() || len <= 0 || len > 255 {
        return;
    }
    // SAFETY: `msg` points to `len` bytes.
    let m = unsafe { core::slice::from_raw_parts(msg, len as usize) };
    handle(log, m, &mut |b: &[u8]| {
        if let Some(f) = send {
            f(ctx, b.as_ptr(), b.len() as c_int);
        }
    });
}

fn do_is_dupe(log: &Log<CAP>, khz: u32, mode: c_int, call: *const c_char) -> c_int {
    let class = c"X".as_ptr();
    let Some(c) = contact(0, khz, mode, call, class, class) else {
        return -2;
    };
    log.is_dupe(&c) as c_int
}

/// # Safety
/// `out` is null or points to one `struct sbx_fdnet_tally`.
unsafe fn do_tally(log: &Log<CAP>, out: *mut SbxFdTally) {
    if out.is_null() {
        return;
    }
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

/// # Safety
/// `out` is null or points to one `struct sbx_fdnet_entry`.
unsafe fn do_entry(log: &Log<CAP>, i: c_int, out: *mut SbxFdEntry) -> c_int {
    if out.is_null() || i < 0 {
        return 0;
    }
    let Some(e) = log.entries().nth(i as usize).copied() else {
        return 0;
    };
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

/// A bonus claim (C: `struct sbx_fdnet_bonus`): kind as `sbx_fd_bonus`.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct SbxFdBonus {
    pub kind: i32,
    pub count: u32,
}

/// When a message from a node last arrived (C: `struct sbx_fdnet_heard`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct SbxFdHeard {
    pub node: i32,
    pub utc: u32,
}

/// What the web page's feed needs besides the log (C: `struct
/// sbx_fdnet_feed_in`).
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct SbxFdFeedIn {
    /// Now, seconds since 1970.
    pub utc: u32,
    /// The station's call; NULL or "" leaves it out.
    pub call: *const c_char,
    /// 1..99.
    pub transmitters: i32,
    /// 'A'..'F'.
    pub class_letter: i32,
    /// ARRL/RAC section or DX; NULL or "" leaves it out.
    pub section: *const c_char,
    /// Highest output power used, milliwatts.
    pub max_mw: u32,
    /// 1: neither mains nor a generator.
    pub natural: i32,
    pub bonus: *const SbxFdBonus,
    pub n_bonus: i32,
    pub heard: *const SbxFdHeard,
    pub n_heard: i32,
}

fn cbytes<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        return &[];
    }
    // SAFETY: the caller passes a NUL-terminated string.
    unsafe { CStr::from_ptr(p) }.to_bytes()
}

/// # Safety
/// `ptr` is null or points to `n` items.
unsafe fn items<'a, T>(ptr: *const T, n: i32) -> &'a [T] {
    match usize::try_from(n) {
        Ok(n) if n > 0 && !ptr.is_null() => {
            // SAFETY: as the caller promises.
            unsafe { core::slice::from_raw_parts(ptr, n) }
        }
        _ => &[],
    }
}

/// The feed (`feed_json`) or the log page (`log_json`).
#[derive(Clone, Copy)]
enum Answer {
    Feed,
    Log,
}

/// # Safety
/// `inp` is null or points to one `struct sbx_fdnet_feed_in` whose
/// pointers are as it says; `out` points to `cap` bytes.
unsafe fn do_feed(
    log: &Log<CAP>,
    inp: *const SbxFdFeedIn,
    from: u32,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { do_answer(log, Answer::Feed, inp, from, out, cap) }
}

/// # Safety
/// As `do_feed`.
unsafe fn do_log_page(
    log: &Log<CAP>,
    inp: *const SbxFdFeedIn,
    from: u32,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { do_answer(log, Answer::Log, inp, from, out, cap) }
}

/// # Safety
/// As `do_feed`.
unsafe fn do_answer(
    log: &Log<CAP>,
    what: Answer,
    inp: *const SbxFdFeedIn,
    from: u32,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    if inp.is_null() || out.is_null() || cap <= 0 {
        return -4;
    }
    // SAFETY: as the caller promises.
    let i = unsafe { *inp };
    let (Ok(transmitters), Some(class)) = (
        u8::try_from(i.transmitters),
        u8::try_from(i.class_letter)
            .ok()
            .and_then(Class::from_letter),
    ) else {
        return -2;
    };
    if !(1..=99).contains(&transmitters) {
        return -2;
    }
    // One claim per kind (the last), one time per node (the last).
    let mut claims = [Claim::default(); 19];
    let mut nc = 0usize;
    // SAFETY: as the caller promises.
    for b in unsafe { items(i.bonus, i.n_bonus) } {
        let Ok(kind) = u8::try_from(b.kind) else {
            continue;
        };
        let c = Claim {
            kind,
            count: u16::try_from(b.count).unwrap_or(u16::MAX),
        };
        if let Some(k) = claims.iter().take(nc).position(|x| x.kind == kind) {
            if let Some(d) = claims.get_mut(k) {
                *d = c;
            }
        } else if let Some(d) = claims.get_mut(nc) {
            *d = c;
            nc += 1;
        }
    }
    let mut heard = [Heard::default(); MAX_NODES];
    let mut nh = 0usize;
    // SAFETY: as the caller promises.
    for h in unsafe { items(i.heard, i.n_heard) } {
        let Some(node) = node_of(h.node) else {
            continue;
        };
        let x = Heard { node, utc: h.utc };
        if let Some(k) = heard.iter().take(nh).position(|y| y.node == node) {
            if let Some(d) = heard.get_mut(k) {
                *d = x;
            }
        } else if let Some(d) = heard.get_mut(nh) {
            *d = x;
            nh += 1;
        }
    }
    let h = Header {
        utc: i.utc,
        setup: Setup {
            call: cbytes(i.call),
            transmitters,
            class,
            section: cbytes(i.section),
            max_mw: i.max_mw,
            source: if i.natural != 0 {
                Source::Natural
            } else {
                Source::Commercial
            },
        },
        bonus: claims.get(..nc).unwrap_or(&[]),
        heard: heard.get(..nh).unwrap_or(&[]),
    };
    // SAFETY: `out` points to `cap` bytes (checked non-null above).
    let o = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    let n = match what {
        Answer::Feed => feed_json(log, &h, from as usize, o),
        Answer::Log => log_json(log, &h, from as usize, o),
    };
    c_int::try_from(n).unwrap_or(0)
}

/// The sender node of a good message (1..255), or -1 if it is not one.
///
/// # Safety
/// `msg` is null or points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_sender(msg: *const u8, len: c_int) -> c_int {
    // SAFETY: as the caller promises.
    let m = unsafe { items(msg, len) };
    fdnet::wire::sender(m).map_or(-1, c_int::from)
}

// ------------------------------------------------------ the static log

/// Start an empty shared log as node `node` (1..255): 0, or -2.
#[no_mangle]
pub extern "C" fn sbx_fdnet_init(node: c_int) -> c_int {
    let Some(n) = node_of(node) else { return -2 };
    st_make(n);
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
    do_log(
        st(),
        contact(time, khz, mode, call, class, section),
        out,
        cap,
    )
}

/// Strike out entry `seq` of `node`; the message to broadcast goes to
/// `out`. Its length, or a negative error as for `sbx_fdnet_log`.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_void(node: c_int, seq: u32, out: *mut u8, cap: c_int) -> c_int {
    do_void(st(), node, seq, out, cap)
}

/// This node's STATUS message (broadcast it every few seconds). Its
/// length, or -4.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_status(out: *mut u8, cap: c_int) -> c_int {
    do_status(st(), out, cap)
}

/// A message heard from the network; `send` is called with each answer to
/// broadcast (it may be NULL to stay silent).
///
/// # Safety
/// `msg` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_receive(
    msg: *const u8,
    len: c_int,
    send: SendFn,
    ctx: *mut c_void,
) {
    // SAFETY: as the caller promises.
    unsafe { do_receive(st(), msg, len, send, ctx) }
}

/// Would this contact be a dupe in the shared log now? 1, 0, or -2.
///
/// # Safety
/// `call` is NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_is_dupe(khz: u32, mode: c_int, call: *const c_char) -> c_int {
    do_is_dupe(st(), khz, mode, call)
}

/// The running score.
///
/// # Safety
/// `out` points to one `struct sbx_fdnet_tally`.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_tally(out: *mut SbxFdTally) {
    // SAFETY: as the caller promises.
    unsafe { do_tally(st(), out) }
}

/// Entry `i` (0 .. entries - 1, in arrival order): 1 if it was filled
/// in, 0 if there is no such entry.
///
/// # Safety
/// `out` points to one `struct sbx_fdnet_entry`.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_entry(i: c_int, out: *mut SbxFdEntry) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { do_entry(st(), i, out) }
}

/// After a restart (`sbx_fdnet_init`), number this node's next entry above
/// `last`: the highest number of its own entries used before, kept on the
/// card from `sbx_fdnet_last_own`. Never lowers the number. Without it the
/// number still goes on once a STATUS or ENTRY from the others shows this
/// node's entries they hold.
#[no_mangle]
pub extern "C" fn sbx_fdnet_resume(last: u32) {
    st().resume(last)
}

/// The highest number of this node's own entries in use (held, seen on
/// the network or given to `sbx_fdnet_resume`); 0 if none. Keep it on the
/// card after each contact.
#[no_mangle]
pub extern "C" fn sbx_fdnet_last_own() -> u32 {
    st().last_own()
}

/// The Field Day web page's JSON feed (docs/cloud/fd-web.md) into `out`,
/// the worked calls from entry `from` on (0, then each page's `next`). Its
/// length; 0 if `cap` is too small for the board (at most
/// `SBX_FDNET_FEED_HEAD_MAX` bytes) and an empty call list; -2 bad
/// transmitters or class letter; -4 `inp` or `out` NULL. Not
/// NUL-terminated.
///
/// # Safety
/// `inp` points to one `struct sbx_fdnet_feed_in` (its arrays and strings
/// as it says); `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_feed_json(
    inp: *const SbxFdFeedIn,
    from: u32,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { do_feed(st(), inp, from, out, cap) }
}

/// The log for download (docs/FIELDDAY_ENDPOINTS.md, `/fieldday/log.json`)
/// into `out`: the live contacts from entry `from` on (0, then each page's
/// `next`), never half a contact. Its length; 0 if `cap` is too small for
/// the head and one contact (`SBX_FDNET_LOG_HEAD_MAX` +
/// `SBX_FDNET_LOG_QSO_MAX` + 20 always is); -2 / -4 as the feed. Uses the
/// feed's `struct sbx_fdnet_feed_in` (`heard` is not used). Not
/// NUL-terminated.
///
/// # Safety
/// As `sbx_fdnet_feed_json`.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_log_json(
    inp: *const SbxFdFeedIn,
    from: u32,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { do_log_page(st(), inp, from, out, cap) }
}

/// Longest message (for buffers): `SBX_FDNET_MSG_MAX`.
pub const MSG: usize = MSG_MAX;

// ------------------------------------------------- in caller memory

/// What the `*_in` functions returning an int give for a `work` not made by
/// `sbx_fdnet_work_init` (or after `sbx_fdnet_work_done`), except
/// `sbx_fdnet_entry_in`, which gives 0 (no entry) so that a loop over the
/// entries ends; `sbx_fdnet_last_own_in` gives 0; those returning nothing
/// do nothing.
pub const SBX_FDNET_BAD_WORK: c_int = -9;

const TAG: u32 = 0x4644_4e31; // "FDN1"

/// Run `f` on `work`'s log, or give `bad`.
///
/// # Safety
/// `work` is null or an area given to `sbx_fdnet_work_init`; one task.
unsafe fn on<R>(work: *mut c_void, bad: R, f: impl FnOnce(&mut Log<CAP>) -> R) -> R {
    // SAFETY: as the caller promises.
    match unsafe { work::get::<Log<CAP>>(work, TAG) } {
        Some(log) => f(log),
        None => bad,
    }
}

/// Bytes of memory `sbx_fdnet_work_init` needs (about 42 kB on the ARM).
#[no_mangle]
pub extern "C" fn sbx_fdnet_work_size() -> u32 {
    work::size::<Log<CAP>>()
}

/// Make a shared log in `mem` (`len` bytes, any alignment; the caller's
/// until `sbx_fdnet_work_done`), as the static one starts: empty, node 1
/// (set the node with `sbx_fdnet_init_in`). 0, -1 `mem` is null, -2 `len`
/// is under `sbx_fdnet_work_size()` (nothing written).
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; init_in writes the whole log in place.
    unsafe {
        work::place::<Log<CAP>>(mem, len, TAG, |p| {
            Log::init_in(&mut *p.cast::<MaybeUninit<Log<CAP>>>(), 1);
        })
    }
}

/// Mark `work` unused (later calls with it are refused); the caller may then
/// free it. The log in it is gone.
///
/// # Safety
/// `work` is null or an area given to `sbx_fdnet_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<Log<CAP>>(work, TAG) }
}

// Each `*_in` is the function of the same name on the log in `work` (see
// `sbx_fdnet_work_init`); for a bad `work` see `SBX_FDNET_BAD_WORK`.
//
// # Safety (every one)
// `work` is null or an area given to `sbx_fdnet_work_init`; the other
// pointers as for the function of the same name.

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_init_in(work: *mut c_void, node: c_int) -> c_int {
    let Some(n) = node_of(node) else {
        // SAFETY: as the caller promises.
        return unsafe { on(work, SBX_FDNET_BAD_WORK, |_| -2) };
    };
    // SAFETY: as the caller promises; the log is remade in place.
    unsafe {
        on(work, SBX_FDNET_BAD_WORK, |log| {
            Log::init_in(
                &mut *(log as *mut Log<CAP>).cast::<MaybeUninit<Log<CAP>>>(),
                n,
            );
            0
        })
    }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_log_in(
    work: *mut c_void,
    time: u32,
    khz: u32,
    mode: c_int,
    call: *const c_char,
    class: *const c_char,
    section: *const c_char,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    let c = contact(time, khz, mode, call, class, section);
    unsafe { on(work, SBX_FDNET_BAD_WORK, |log| do_log(log, c, out, cap)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_void_in(
    work: *mut c_void,
    node: c_int,
    seq: u32,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    unsafe {
        on(work, SBX_FDNET_BAD_WORK, |log| {
            do_void(log, node, seq, out, cap)
        })
    }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_status_in(work: *mut c_void, out: *mut u8, cap: c_int) -> c_int {
    unsafe { on(work, SBX_FDNET_BAD_WORK, |log| do_status(log, out, cap)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_receive_in(
    work: *mut c_void,
    msg: *const u8,
    len: c_int,
    send: SendFn,
    ctx: *mut c_void,
) {
    unsafe { on(work, (), |log| do_receive(log, msg, len, send, ctx)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_is_dupe_in(
    work: *mut c_void,
    khz: u32,
    mode: c_int,
    call: *const c_char,
) -> c_int {
    unsafe {
        on(work, SBX_FDNET_BAD_WORK, |log| {
            do_is_dupe(log, khz, mode, call)
        })
    }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_tally_in(work: *mut c_void, out: *mut SbxFdTally) {
    unsafe { on(work, (), |log| do_tally(log, out)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_resume_in(work: *mut c_void, last: u32) {
    unsafe { on(work, (), |log| log.resume(last)) }
}

/// # Safety
/// See above. 0 for a bad `work`.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_last_own_in(work: *mut c_void) -> u32 {
    unsafe { on(work, 0, |log| log.last_own()) }
}

/// # Safety
/// See above. 0 for a bad `work`, like "no such entry".
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_entry_in(
    work: *mut c_void,
    i: c_int,
    out: *mut SbxFdEntry,
) -> c_int {
    unsafe { on(work, 0, |log| do_entry(log, i, out)) }
}

/// # Safety
/// See above.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_feed_json_in(
    work: *mut c_void,
    inp: *const SbxFdFeedIn,
    from: u32,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    unsafe {
        on(work, SBX_FDNET_BAD_WORK, |log| {
            do_feed(log, inp, from, out, cap)
        })
    }
}

/// `sbx_fdnet_log_json` on the log in `work`.
///
/// # Safety
/// As `sbx_fdnet_feed_json_in`.
#[no_mangle]
pub unsafe extern "C" fn sbx_fdnet_log_json_in(
    work: *mut c_void,
    inp: *const SbxFdFeedIn,
    from: u32,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    unsafe {
        on(work, SBX_FDNET_BAD_WORK, |log| {
            do_log_page(log, inp, from, out, cap)
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn feed_in(bonus: &[SbxFdBonus], heard: &[SbxFdHeard]) -> SbxFdFeedIn {
        SbxFdFeedIn {
            utc: 1_797_600_000,
            call: c"n0call".as_ptr(),
            transmitters: 2,
            class_letter: b'B' as i32,
            section: c"ct".as_ptr(),
            max_mw: 5_000,
            natural: 1,
            bonus: bonus.as_ptr(),
            n_bonus: bonus.len() as i32,
            heard: heard.as_ptr(),
            n_heard: heard.len() as i32,
        }
    }

    #[test]
    fn the_feed_through_the_c_calls_on_lent_memory() {
        let mut mem = vec![0u8; sbx_fdnet_work_size() as usize + 16];
        let w = mem.as_mut_ptr().cast::<c_void>();
        let mut m = [0u8; MSG_MAX];
        let mut out = vec![0u8; 8192];
        unsafe {
            assert_eq!(sbx_fdnet_work_init(w, mem.len() as u32), 0);
            assert_eq!(sbx_fdnet_init_in(w, 3), 0);
            assert!(
                sbx_fdnet_log_in(
                    w,
                    1000,
                    14_030,
                    0,
                    c"K1ABC".as_ptr(),
                    c"2A".as_ptr(),
                    c"CT".as_ptr(),
                    m.as_mut_ptr(),
                    m.len() as c_int
                ) > 0
            );
            assert!(
                sbx_fdnet_log_in(
                    w,
                    1100,
                    7_200,
                    1,
                    c"K1ABC".as_ptr(),
                    c"2A".as_ptr(),
                    c"CT".as_ptr(),
                    m.as_mut_ptr(),
                    m.len() as c_int
                ) > 0
            );
            // Youth twice (the second counts: 2 for class B), an unknown kind,
            // node 7 heard twice (the second counts), node 0 left out.
            let bonus = [
                SbxFdBonus { kind: 15, count: 1 },
                SbxFdBonus { kind: 15, count: 4 },
                SbxFdBonus { kind: 40, count: 1 },
            ];
            let heard = [
                SbxFdHeard { node: 7, utc: 10 },
                SbxFdHeard { node: 0, utc: 11 },
                SbxFdHeard { node: 7, utc: 12 },
            ];
            let i = feed_in(&bonus, &heard);
            let n = sbx_fdnet_feed_json_in(w, &i, 0, out.as_mut_ptr(), out.len() as c_int);
            assert!(n > 0);
            let s = core::str::from_utf8(&out[..n as usize]).unwrap();
            assert!(
                s.starts_with("{\"v\":1,\"utc\":1797600000,\"me\":3,"),
                "{s}"
            );
            assert!(
                s.contains("\"call\":\"N0CALL\",\"class\":\"2B\",\"section\":\"CT\""),
                "{s}"
            );
            // 2 CW + 1 phone = 3 points, x5 (5 W natural), + youth 2 x 20.
            assert!(
                s.contains("\"points\":3,\"mult\":5,\"bonus\":40,\"total\":55"),
                "{s}"
            );
            assert!(
                s.contains(
                    "{\"kind\":15,\"name\":\"Youth participation\",\"count\":4,\"points\":40}"
                ),
                "{s}"
            );
            assert!(!s.contains("\"kind\":40"));
            assert!(s.contains("{\"node\":7,\"entries\":0,\"contacts\":0,\"dupes\":0,\"voided\":0,\"points\":0,\"rate10\":0,\"rate60\":0,\"heard\":12}"), "{s}");
            assert!(
                s.ends_with(
                    "\"worked\":{\"from\":0,\"calls\":[[\"K1ABC\",\"40m PH\",\"20m CW\"]]}}"
                ),
                "{s}"
            );
            // Bad class, transmitters, pointers.
            let mut bad = feed_in(&[], &[]);
            bad.class_letter = b'G' as i32;
            assert_eq!(
                sbx_fdnet_feed_json_in(w, &bad, 0, out.as_mut_ptr(), out.len() as c_int),
                -2
            );
            bad = feed_in(&[], &[]);
            bad.transmitters = 0;
            assert_eq!(
                sbx_fdnet_feed_json_in(w, &bad, 0, out.as_mut_ptr(), out.len() as c_int),
                -2
            );
            assert_eq!(
                sbx_fdnet_feed_json_in(
                    w,
                    core::ptr::null(),
                    0,
                    out.as_mut_ptr(),
                    out.len() as c_int
                ),
                -4
            );
            assert_eq!(
                sbx_fdnet_feed_json_in(w, &i, 0, core::ptr::null_mut(), 100),
                -4
            );
            // NULL arrays and strings with counts: left out, no crash.
            let mut nulls = feed_in(&[], &[]);
            nulls.bonus = core::ptr::null();
            nulls.n_bonus = 5;
            nulls.heard = core::ptr::null();
            nulls.n_heard = 5;
            nulls.call = core::ptr::null();
            let n = sbx_fdnet_feed_json_in(w, &nulls, 0, out.as_mut_ptr(), out.len() as c_int);
            let s = core::str::from_utf8(&out[..n as usize]).unwrap();
            assert!(
                s.contains("\"bonus\":[]") && !s.contains("\"call\":\"N"),
                "{s}"
            );
            // Too small: 0, never part.
            assert_eq!(sbx_fdnet_feed_json_in(w, &i, 0, out.as_mut_ptr(), 100), 0);
            // A bad work.
            sbx_fdnet_work_done(w);
            assert_eq!(
                sbx_fdnet_feed_json_in(w, &i, 0, out.as_mut_ptr(), out.len() as c_int),
                SBX_FDNET_BAD_WORK
            );
        }
    }

    #[test]
    fn the_log_pages_through_the_c_calls_on_lent_memory() {
        let mut mem = vec![0u8; sbx_fdnet_work_size() as usize + 16];
        let w = mem.as_mut_ptr().cast::<c_void>();
        let mut m = [0u8; MSG_MAX];
        let mut out = vec![0u8; 4096];
        unsafe {
            assert_eq!(sbx_fdnet_work_init(w, mem.len() as u32), 0);
            assert_eq!(sbx_fdnet_init_in(w, 3), 0);
            let calls = [c"K1ABC", c"K2ABC", c"K3ABC", c"K1ABC"];
            for (k, call) in calls.iter().enumerate() {
                assert!(
                    sbx_fdnet_log_in(
                        w,
                        1000 + k as u32,
                        14_030,
                        0,
                        call.as_ptr(),
                        c"2A".as_ptr(),
                        c"CT".as_ptr(),
                        m.as_mut_ptr(),
                        m.len() as c_int
                    ) > 0
                );
            }
            assert!(sbx_fdnet_void_in(w, 3, 2, m.as_mut_ptr(), m.len() as c_int) > 0);
            let i = feed_in(&[], &[]);
            // One page: K1ABC, K3ABC, K1ABC (a dupe); K2ABC struck out.
            let n = sbx_fdnet_log_json_in(w, &i, 0, out.as_mut_ptr(), out.len() as c_int);
            let s = core::str::from_utf8(&out[..n as usize]).unwrap();
            assert!(
                s.starts_with("{\"v\":1,\"utc\":1797600000,\"me\":3,"),
                "{s}"
            );
            assert!(s.contains("\"total\":20,\"entries\":5,\"from\":0,"), "{s}");
            assert!(
                s.ends_with("[3,4,1003,14030,\"CW\",\"K1ABC\",\"2A\",\"CT\",0]]}"),
                "{s}"
            );
            assert!(!s.contains("K2ABC"));
            // The smallest buffer that holds the head and one contact: a
            // page of one, with next.
            let small = fdnet::export::LOG_HEAD_MAX + fdnet::export::QSO_MAX + 20;
            let n = sbx_fdnet_log_json_in(w, &i, 0, out.as_mut_ptr(), small as c_int);
            assert!(n > 0, "the head and one contact always fit");
            assert_eq!(sbx_fdnet_log_json_in(w, &i, 0, out.as_mut_ptr(), 50), 0);
            assert_eq!(
                sbx_fdnet_log_json_in(w, core::ptr::null(), 0, out.as_mut_ptr(), 100),
                -4
            );
            let mut bad = feed_in(&[], &[]);
            bad.class_letter = b'Z' as i32;
            assert_eq!(sbx_fdnet_log_json_in(w, &bad, 0, out.as_mut_ptr(), 100), -2);
            sbx_fdnet_work_done(w);
            assert_eq!(
                sbx_fdnet_log_json_in(w, &i, 0, out.as_mut_ptr(), out.len() as c_int),
                SBX_FDNET_BAD_WORK
            );
        }
    }

    #[test]
    fn the_header_sizes_are_the_library_s() {
        // Line by line: a Windows checkout has CR LF endings.
        let h = include_str!("../include/shackbox_fdnet.h");
        let has = |want: String| h.lines().any(|l| l.trim_end() == want);
        assert!(has(format!(
            "#define SBX_FDNET_FEED_HEAD_MAX {}",
            fdnet::feed::HEAD_MAX
        )));
        assert!(has(format!(
            "#define SBX_FDNET_FEED_CALL_MAX {}",
            fdnet::feed::CALL_MAX
        )));
        assert!(has(format!(
            "#define SBX_FDNET_LOG_HEAD_MAX {}",
            fdnet::export::LOG_HEAD_MAX
        )));
        assert!(has(format!(
            "#define SBX_FDNET_LOG_QSO_MAX {}",
            fdnet::export::QSO_MAX
        )));
        assert_eq!(core::mem::size_of::<SbxFdBonus>(), 8);
        assert_eq!(core::mem::size_of::<SbxFdHeard>(), 8);
    }

    #[test]
    fn the_sender_of_a_message() {
        let mut mem = vec![0u8; sbx_fdnet_work_size() as usize + 16];
        let w = mem.as_mut_ptr().cast::<c_void>();
        let mut m = [0u8; MSG_MAX];
        unsafe {
            assert_eq!(sbx_fdnet_work_init(w, mem.len() as u32), 0);
            assert_eq!(sbx_fdnet_init_in(w, 42), 0);
            let n = sbx_fdnet_status_in(w, m.as_mut_ptr(), m.len() as c_int);
            assert_eq!(sbx_fdnet_sender(m.as_ptr(), n), 42);
            m[0] = b'X';
            assert_eq!(sbx_fdnet_sender(m.as_ptr(), n), -1);
            assert_eq!(sbx_fdnet_sender(core::ptr::null(), 10), -1);
            assert_eq!(sbx_fdnet_sender(m.as_ptr(), -3), -1);
        }
    }
}
