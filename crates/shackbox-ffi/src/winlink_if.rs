//! C interface for Winlink mail (see `include/shackbox_winlink.h`).
//!
//! One B2F session at a time, driven from the task that runs the link
//! (ARDOP ARQ or AX.25): give it the link's received bytes
//! (`sbx_wl_rx`), send what `sbx_wl_tx` returns, call `sbx_wl_tick`, and
//! disconnect the link once `sbx_wl_state` says done or failed and the
//! link has sent everything. Mail lives behind `sbx_wl_store_ops` (files
//! on the SD card in the radio).
//!
//! Also: writing a message (`sbx_wl_msg_*`), reading one
//! (`sbx_wl_read_*`), message IDs, and the LZHUF compression with a
//! 20 KB work area in `.bss` (shared by `sbx_wl_compress` and
//! `sbx_wl_decompress`, one call at a time).
//!
//! The account password is asked for through the store's `password`
//! callback only when a gateway challenges, used at once, and the copy
//! cleared; nothing here keeps or logs it. Integers and pointers only;
//! one task, never an interrupt.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, c_void, CStr};
use core::mem::MaybeUninit;
use winlink::lzhuf::{self, Lzhuf};
use winlink::mailbox::{
    BoxError, BoxStore, CardFs, Entry, FsError, Mailbox, MountReport, MsgState, PasswordLender,
    ENTRY_LEN,
};
use winlink::message::{self, Date, Head, Writer, MID_LEN};
use winlink::session::{Config, Error, Event, Role, Session, State};
use winlink::store::{Answer, Delivery, OutInfo, Store, TITLE_MAX};
use winlink::telnet::{Login, LoginError, LoginState, CMS_ACCESS_CODE};

/// An outgoing message as the C store describes it (NUL-terminated text).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxWlOutInfo {
    pub mid: [c_char; 13],
    pub size: u32,
    pub csize: u32,
    pub title: [c_char; 81],
}

type Ctx = *mut c_void;
type Mid = *const c_char;

/// The mail store's callbacks (all needed; see the header).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxWlStoreOps {
    pub ctx: Ctx,
    pub outbox_len: Option<unsafe extern "C" fn(Ctx) -> c_int>,
    pub outbox_info: Option<unsafe extern "C" fn(Ctx, c_int, *mut SbxWlOutInfo) -> c_int>,
    pub outbox_read: Option<unsafe extern "C" fn(Ctx, Mid, u32, *mut u8, c_int) -> c_int>,
    pub outbox_result: Option<unsafe extern "C" fn(Ctx, Mid, c_int)>,
    pub inbox_offer: Option<unsafe extern "C" fn(Ctx, Mid, u32, u32, *mut u32) -> c_int>,
    pub inbox_write: Option<unsafe extern "C" fn(Ctx, Mid, u32, *const u8, c_int) -> c_int>,
    pub inbox_read: Option<unsafe extern "C" fn(Ctx, Mid, u32, *mut u8, c_int) -> c_int>,
    pub inbox_done: Option<unsafe extern "C" fn(Ctx, Mid, c_int)>,
    pub password: Option<unsafe extern "C" fn(Ctx, *const c_char, *mut c_char, c_int) -> c_int>,
}

const NO_OPS: SbxWlStoreOps = SbxWlStoreOps {
    ctx: core::ptr::null_mut(),
    outbox_len: None,
    outbox_info: None,
    outbox_read: None,
    outbox_result: None,
    inbox_offer: None,
    inbox_write: None,
    inbox_read: None,
    inbox_done: None,
    password: None,
};

/// `inbox_offer` answers (as in the header; anything else, including
/// SBX_WL_DEFER, defers).
const ACCEPT: c_int = 0;
const REJECT: c_int = 1;
const RESUME: c_int = 3;

struct CStore(SbxWlStoreOps);

/// A MID as a NUL-terminated string.
fn mid_z(mid: &[u8]) -> [c_char; MID_LEN + 1] {
    let mut z = [0 as c_char; MID_LEN + 1];
    for (d, &s) in z.iter_mut().zip(mid.iter().take(MID_LEN)) {
        *d = s as c_char;
    }
    z
}

fn cap(n: usize) -> c_int {
    c_int::try_from(n).unwrap_or(c_int::MAX)
}

fn count(r: c_int, max: usize) -> usize {
    if r <= 0 {
        0
    } else {
        (r as usize).min(max)
    }
}

impl Store for CStore {
    fn outbox_len(&mut self) -> usize {
        // SAFETY: the C side's callback with its own context.
        self.0
            .outbox_len
            .map(|f| count(unsafe { f(self.0.ctx) }, usize::MAX))
            .unwrap_or(0)
    }

    fn outbox_info(&mut self, index: usize) -> Option<OutInfo> {
        let f = self.0.outbox_info?;
        let mut o = SbxWlOutInfo {
            mid: [0; 13],
            size: 0,
            csize: 0,
            title: [0; 81],
        };
        // SAFETY: `o` outlives the call.
        if unsafe { f(self.0.ctx, cap(index), &mut o) } != 1 {
            return None;
        }
        Some(OutInfo::new(
            zbytes(&o.mid),
            o.size,
            o.csize,
            zbytes(&o.title[..TITLE_MAX + 1]),
        ))
    }

    fn outbox_read(&mut self, mid: &[u8], offset: u32, buf: &mut [u8]) -> usize {
        let Some(f) = self.0.outbox_read else {
            return 0;
        };
        let z = mid_z(mid);
        // SAFETY: `buf` and `z` outlive the call; the length is buf's.
        count(
            unsafe {
                f(
                    self.0.ctx,
                    z.as_ptr(),
                    offset,
                    buf.as_mut_ptr(),
                    cap(buf.len()),
                )
            },
            buf.len(),
        )
    }

    fn outbox_result(&mut self, mid: &[u8], result: Delivery) {
        let Some(f) = self.0.outbox_result else {
            return;
        };
        let z = mid_z(mid);
        // SBX_WL_SENT, SBX_WL_ALREADY_HAD, SBX_WL_DEFERRED
        let r = match result {
            Delivery::Sent => 0,
            Delivery::AlreadyHad => 1,
            Delivery::Deferred => 2,
        };
        // SAFETY: as above.
        unsafe { f(self.0.ctx, z.as_ptr(), r) }
    }

    fn inbox_offer(&mut self, mid: &[u8], size: u32, csize: u32) -> Answer {
        let Some(f) = self.0.inbox_offer else {
            return Answer::Defer;
        };
        let z = mid_z(mid);
        let mut off = 0u32;
        // SAFETY: as above.
        match unsafe { f(self.0.ctx, z.as_ptr(), size, csize, &mut off) } {
            ACCEPT => Answer::Accept,
            REJECT => Answer::Reject,
            RESUME => Answer::Resume(off),
            _ => Answer::Defer,
        }
    }

    fn inbox_write(&mut self, mid: &[u8], offset: u32, data: &[u8]) -> bool {
        let Some(f) = self.0.inbox_write else {
            return false;
        };
        let z = mid_z(mid);
        // SAFETY: as above.
        unsafe {
            f(
                self.0.ctx,
                z.as_ptr(),
                offset,
                data.as_ptr(),
                cap(data.len()),
            ) == 1
        }
    }

    fn inbox_read(&mut self, mid: &[u8], offset: u32, buf: &mut [u8]) -> usize {
        let Some(f) = self.0.inbox_read else { return 0 };
        let z = mid_z(mid);
        // SAFETY: as above.
        count(
            unsafe {
                f(
                    self.0.ctx,
                    z.as_ptr(),
                    offset,
                    buf.as_mut_ptr(),
                    cap(buf.len()),
                )
            },
            buf.len(),
        )
    }

    fn inbox_done(&mut self, mid: &[u8], ok: bool) {
        let Some(f) = self.0.inbox_done else { return };
        let z = mid_z(mid);
        // SAFETY: as above.
        unsafe { f(self.0.ctx, z.as_ptr(), ok as c_int) }
    }

    fn password(&mut self, call: &[u8], out: &mut [u8]) -> usize {
        let Some(f) = self.0.password else { return 0 };
        let mut z = [0 as c_char; 17];
        for (d, &s) in z.iter_mut().zip(call.iter().take(16)) {
            *d = s as c_char;
        }
        // SAFETY: `out` outlives the call; c_char and u8 have one layout.
        let n = unsafe {
            f(
                self.0.ctx,
                z.as_ptr(),
                out.as_mut_ptr() as *mut c_char,
                cap(out.len()),
            )
        };
        count(n, out.len())
    }
}

fn zbytes(a: &[c_char]) -> &[u8] {
    // SAFETY: c_char and u8 have the same size and layout.
    let b = unsafe { core::slice::from_raw_parts(a.as_ptr() as *const u8, a.len()) };
    let n = b.iter().position(|&x| x == 0).unwrap_or(b.len());
    b.get(..n).unwrap_or(&[])
}

/// A C string as bytes (empty for NULL).
fn cbytes<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        return &[];
    }
    // SAFETY: the caller passes a NUL-terminated string.
    unsafe { CStr::from_ptr(p) }.to_bytes()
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

fn put_z(out: *mut c_char, cap: c_int, s: &[u8]) -> c_int {
    let Some(dst) = slice_mut(out as *mut u8, cap) else {
        return -1;
    };
    if dst.is_empty() {
        return -1;
    }
    let n = s.len().min(dst.len() - 1);
    if let (Some(d), Some(src)) = (dst.get_mut(..n), s.get(..n)) {
        d.copy_from_slice(src);
    }
    if let Some(z) = dst.get_mut(n) {
        *z = 0;
    }
    cap_i(n)
}

fn read_ops(ops: *const SbxWlStoreOps) -> SbxWlStoreOps {
    if ops.is_null() {
        return NO_OPS;
    }
    // SAFETY: a valid struct from the caller.
    unsafe { *ops }
}

/// Write through an optional out-pointer from the caller.
fn put<T>(p: *mut T, v: T) {
    if !p.is_null() {
        // SAFETY: NULL or a valid, aligned pointer from the caller.
        unsafe { p.write(v) };
    }
}

fn cap_i(n: usize) -> c_int {
    c_int::try_from(n).unwrap_or(c_int::MAX)
}

// ---- global state ----------------------------------------------------------------

/// Everything starts as zero bytes so the static stays in `.bss` (a
/// non-zero byte would move all of it into the firmware image's `.data`):
/// the session exists once `sbx_wl_config` has run, the writer once
/// `sbx_wl_msg_begin` has.
struct Wl {
    session: MaybeUninit<Session>,
    have_session: bool,
    ops: SbxWlStoreOps,
    /// 64-bit time from the caller's 32-bit milliseconds.
    last_ms32: u32,
    now: u64,
    // message being written
    w: MaybeUninit<Writer>,
    have_w: bool,
    buf: *mut u8,
    buf_cap: usize,
    // CMS telnet login (sbx_wlcms_*), in front of the same session
    login: MaybeUninit<Login>,
    have_login: bool,
    // the card mailbox (sbx_wlbox_*)
    bx: MaybeUninit<Mailbox<'static, CFs>>,
    have_box: bool,
    /// The session's store is the mailbox, not `ops`.
    use_box: bool,
    lend: CLend,
}

struct Global(UnsafeCell<Wl>);
// SAFETY: one task only (module comment).
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(Wl {
    session: MaybeUninit::uninit(),
    have_session: false,
    ops: NO_OPS,
    last_ms32: 0,
    now: 0,
    w: MaybeUninit::uninit(),
    have_w: false,
    buf: core::ptr::null_mut(),
    buf_cap: 0,
    login: MaybeUninit::uninit(),
    have_login: false,
    bx: MaybeUninit::uninit(),
    have_box: false,
    use_box: false,
    lend: CLend {
        f: None,
        ctx: core::ptr::null_mut(),
    },
}));

struct Work(UnsafeCell<Lzhuf>);
// SAFETY: one task only.
unsafe impl Sync for Work {}
static WORK: Work = Work(UnsafeCell::new(Lzhuf::new()));

fn st() -> &'static mut Wl {
    // SAFETY: single task, no re-entry (module comment).
    unsafe { &mut *G.0.get() }
}

fn work() -> &'static mut Lzhuf {
    // SAFETY: as above.
    unsafe { &mut *WORK.0.get() }
}

/// The session, once configured.
fn sess(s: &mut Wl) -> Option<&mut Session> {
    if s.have_session {
        // SAFETY: written by sbx_wl_config before the flag was set.
        Some(unsafe { s.session.assume_init_mut() })
    } else {
        None
    }
}

/// The session and the CMS login, once both exist.
fn cms(s: &mut Wl) -> Option<(&mut Login, &mut Session)> {
    if s.have_login && s.have_session {
        // SAFETY: each written before its flag was set.
        Some(unsafe { (s.login.assume_init_mut(), s.session.assume_init_mut()) })
    } else {
        None
    }
}

fn writer(s: &mut Wl) -> Option<&mut Writer> {
    if s.have_w {
        // SAFETY: written by sbx_wl_msg_begin before the flag was set.
        Some(unsafe { s.w.assume_init_mut() })
    } else {
        None
    }
}

fn clock(s: &mut Wl, ms: u32) -> u64 {
    s.now = s.now.wrapping_add(ms.wrapping_sub(s.last_ms32) as u64);
    s.last_ms32 = ms;
    s.now
}

/// The session's store: the caller's callbacks, or the card mailbox.
enum AnyStore<'m> {
    C(CStore),
    B(BoxStore<'m, 'static, CFs, CLend>),
}

impl Store for AnyStore<'_> {
    fn outbox_len(&mut self) -> usize {
        match self {
            AnyStore::C(c) => c.outbox_len(),
            AnyStore::B(b) => b.outbox_len(),
        }
    }
    fn outbox_info(&mut self, index: usize) -> Option<OutInfo> {
        match self {
            AnyStore::C(c) => c.outbox_info(index),
            AnyStore::B(b) => b.outbox_info(index),
        }
    }
    fn outbox_read(&mut self, mid: &[u8], offset: u32, buf: &mut [u8]) -> usize {
        match self {
            AnyStore::C(c) => c.outbox_read(mid, offset, buf),
            AnyStore::B(b) => b.outbox_read(mid, offset, buf),
        }
    }
    fn outbox_result(&mut self, mid: &[u8], result: Delivery) {
        match self {
            AnyStore::C(c) => c.outbox_result(mid, result),
            AnyStore::B(b) => b.outbox_result(mid, result),
        }
    }
    fn inbox_offer(&mut self, mid: &[u8], size: u32, csize: u32) -> Answer {
        match self {
            AnyStore::C(c) => c.inbox_offer(mid, size, csize),
            AnyStore::B(b) => b.inbox_offer(mid, size, csize),
        }
    }
    fn inbox_write(&mut self, mid: &[u8], offset: u32, data: &[u8]) -> bool {
        match self {
            AnyStore::C(c) => c.inbox_write(mid, offset, data),
            AnyStore::B(b) => b.inbox_write(mid, offset, data),
        }
    }
    fn inbox_read(&mut self, mid: &[u8], offset: u32, buf: &mut [u8]) -> usize {
        match self {
            AnyStore::C(c) => c.inbox_read(mid, offset, buf),
            AnyStore::B(b) => b.inbox_read(mid, offset, buf),
        }
    }
    fn inbox_done(&mut self, mid: &[u8], ok: bool) {
        match self {
            AnyStore::C(c) => c.inbox_done(mid, ok),
            AnyStore::B(b) => b.inbox_done(mid, ok),
        }
    }
    fn password(&mut self, call: &[u8], out: &mut [u8]) -> usize {
        match self {
            AnyStore::C(c) => c.password(call, out),
            AnyStore::B(b) => b.password(call, out),
        }
    }
}

/// Run `f` with the session, the CMS login (if begun) and the store in use.
fn with_store<R>(
    s: &mut Wl,
    f: impl FnOnce(&mut Session, Option<&mut Login>, &mut AnyStore) -> R,
) -> Option<R> {
    if !s.have_session {
        return None;
    }
    // SAFETY: written by sbx_wl_config before the flag was set.
    let sn = unsafe { s.session.assume_init_mut() };
    let login = if s.have_login {
        // SAFETY: written by sbx_wlcms_begin before the flag was set.
        Some(unsafe { s.login.assume_init_mut() })
    } else {
        None
    };
    if s.use_box && s.have_box {
        // SAFETY: written by sbx_wlbox_mount before the flag was set.
        let mb = unsafe { s.bx.assume_init_mut() };
        let mut store = AnyStore::B(mb.store(s.lend));
        Some(f(sn, login, &mut store))
    } else {
        let mut store = AnyStore::C(CStore(s.ops));
        Some(f(sn, login, &mut store))
    }
}

// ---- session ---------------------------------------------------------------------

/// Set the mail store (copied). NULL clears it.
#[no_mangle]
pub extern "C" fn sbx_wl_set_store(ops: *const SbxWlStoreOps) {
    st().ops = read_ops(ops);
}

/// Configure the next session. `role` 0 client, 1 gateway; `block` data
/// bytes per block (1..250, 0 for 125); `timeout_ms` 0 for 300 s. Returns
/// 0, or -1 for a missing or too long call.
#[no_mangle]
pub extern "C" fn sbx_wl_config(
    role: c_int,
    mycall: *const c_char,
    target: *const c_char,
    locator: *const c_char,
    block: c_int,
    timeout_ms: u32,
) -> c_int {
    let me = cbytes(mycall);
    let t = cbytes(target);
    let l = cbytes(locator);
    if me.is_empty() || me.len() > 16 || t.len() > 16 || l.len() > 8 || !(0..=250).contains(&block)
    {
        return -1;
    }
    let mut c = Config::new(
        if role == 1 {
            Role::Gateway
        } else {
            Role::Client
        },
        me,
    );
    c.set_target(t);
    c.set_locator(l);
    if block > 0 {
        c.block = block as u8;
    }
    if timeout_ms > 0 {
        c.timeout_ms = timeout_ms;
    }
    let s = st();
    if let Some(sn) = sess(s) {
        sn.set_config(c);
    } else {
        s.session.write(Session::new(c));
        s.have_session = true;
    }
    0
}

/// Gateway role: the challenge for the next session (up to 8 digits;
/// empty or NULL: no secure login). Returns 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_wl_set_challenge(ch: *const c_char) -> c_int {
    let c = cbytes(ch);
    if c.len() > 8 || !c.iter().all(u8::is_ascii_digit) {
        return -1;
    }
    let Some(sn) = sess(st()) else {
        return -1;
    };
    let mut cfg = *sn.config();
    cfg.set_challenge(c);
    sn.set_config(cfg);
    0
}

/// Start the session (the link is connected).
#[no_mangle]
pub extern "C" fn sbx_wl_start(now_ms: u32) {
    let s = st();
    s.last_ms32 = now_ms;
    s.now = 0;
    with_store(s, |sn, _, store| sn.start(0, store));
}

/// Bytes the link received.
#[no_mangle]
pub extern "C" fn sbx_wl_rx(data: *const u8, len: c_int) {
    let Some(d) = slice(data, len) else { return };
    with_store(st(), |sn, _, store| sn.on_rx(d, store));
}

/// Up to `cap` bytes for the link; returns the count (0: nothing now).
#[no_mangle]
pub extern "C" fn sbx_wl_tx(out: *mut u8, cap: c_int) -> c_int {
    let Some(o) = slice_mut(out, cap) else {
        return 0;
    };
    with_store(st(), |sn, _, store| cap_i(sn.poll_tx(o, store))).unwrap_or(0)
}

/// Call often (every 100 ms is plenty). `link_idle`: nothing of ours is
/// waiting in the link.
#[no_mangle]
pub extern "C" fn sbx_wl_tick(now_ms: u32, link_idle: c_int) {
    let s = st();
    let now = clock(s, now_ms);
    if let Some(sn) = sess(s) {
        sn.tick(now, link_idle != 0);
    }
}

/// The link went down.
#[no_mangle]
pub extern "C" fn sbx_wl_link_lost() {
    if let Some(sn) = sess(st()) {
        sn.link_lost();
    }
}

/// 0 idle, 1 handshake, 2 waiting for an answer, 3 sending, 4 waiting
/// for proposals, 5 receiving, 6 done, 7 failed.
#[no_mangle]
pub extern "C" fn sbx_wl_state() -> c_int {
    match sess(st()).map(|sn| sn.state()).unwrap_or(State::Idle) {
        State::Idle => 0,
        State::Handshake => 1,
        State::WaitAnswer => 2,
        State::Sending => 3,
        State::WaitProposals => 4,
        State::Receiving => 5,
        State::Done => 6,
        State::Failed(_) => 7,
    }
}

fn err_code(e: Error) -> c_int {
    match e {
        Error::Timeout => 1,
        Error::LinkLost => 2,
        Error::NoB2f => 3,
        Error::LoginFailed => 4,
        Error::NoPassword => 5,
        Error::Remote => 6,
        Error::ProposalChecksum => 7,
        Error::BadData => 8,
        Error::Store => 9,
        Error::Protocol => 10,
    }
}

/// Why the session failed (SBX_WL_E_*), 0 if it has not.
#[no_mangle]
pub extern "C" fn sbx_wl_error() -> c_int {
    match sess(st()).map(|sn| sn.state()) {
        Some(State::Failed(e)) => err_code(e),
        _ => 0,
    }
}

/// The other side's `***` line (or ours), NUL-terminated; returns its length.
#[no_mangle]
pub extern "C" fn sbx_wl_error_text(out: *mut c_char, cap: c_int) -> c_int {
    let t = sess(st()).map(|sn| sn.error_text()).unwrap_or(&[]);
    put_z(out, cap, t)
}

/// Next event: returns its kind (SBX_WL_EV_*), 0 when there is none; the
/// message ID (if any) into `mid` (13 bytes), `*err` for a failure.
#[no_mangle]
pub extern "C" fn sbx_wl_event(mid: *mut c_char, err: *mut c_int) -> c_int {
    let Some(e) = sess(st()).and_then(|sn| sn.next_event()) else {
        return 0;
    };
    let (kind, m, code) = match e {
        Event::LoggedIn => (1, None, 0),
        Event::Sent(m) => (2, Some(m), 0),
        Event::AlreadyHad(m) => (3, Some(m), 0),
        Event::Deferred(m) => (4, Some(m), 0),
        Event::Received(m) => (5, Some(m), 0),
        Event::ReceiveFailed(m) => (6, Some(m), 0),
        Event::Done => (7, None, 0),
        Event::Failed(e) => (8, None, err_code(e)),
    };
    if !mid.is_null() {
        put_z(mid, 13, m.as_ref().map(|m| m.as_bytes()).unwrap_or(&[]));
    }
    put(err, code);
    kind
}

/// Compressed bytes done and in all for the message moving now.
#[no_mangle]
pub extern "C" fn sbx_wl_progress(done: *mut u32, total: *mut u32) {
    let (d, t) = sess(st()).map(|sn| sn.progress()).unwrap_or((0, 0));
    put(done, d);
    put(total, t);
}

// ---- compression -------------------------------------------------------------------

fn lz_err(e: lzhuf::Error) -> c_int {
    match e {
        lzhuf::Error::OutputFull => -1,
        lzhuf::Error::Truncated => -2,
        lzhuf::Error::BadCrc => -3,
        lzhuf::Error::Corrupt => -4,
        lzhuf::Error::TooBig => -5,
    }
}

/// Compress a message for the outbox; returns the length or a negative
/// error (-1 output too small).
#[no_mangle]
pub extern "C" fn sbx_wl_compress(input: *const u8, len: c_int, out: *mut u8, cap: c_int) -> c_int {
    let (Some(i), Some(o)) = (slice(input, len), slice_mut(out, cap)) else {
        return -6;
    };
    match lzhuf::compress(work(), i, o) {
        Ok(n) => cap_i(n),
        Err(e) => lz_err(e),
    }
}

/// The uncompressed length of compressed data (from its header), or -1.
#[no_mangle]
pub extern "C" fn sbx_wl_compressed_size(input: *const u8, len: c_int) -> c_int {
    let Some(i) = slice(input, len) else {
        return -1;
    };
    match lzhuf::header(i) {
        Some((_, n)) => c_int::try_from(n).unwrap_or(-1),
        None => -1,
    }
}

/// Decompress (CRC and length checked); returns the length or a negative
/// error (-1 too small, -2 cut short, -3 bad CRC, -4 corrupt).
#[no_mangle]
pub extern "C" fn sbx_wl_decompress(
    input: *const u8,
    len: c_int,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    let (Some(i), Some(o)) = (slice(input, len), slice_mut(out, cap)) else {
        return -6;
    };
    match lzhuf::decompress(work(), i, o) {
        Ok(n) => cap_i(n),
        Err(e) => lz_err(e),
    }
}

// ---- writing a message -------------------------------------------------------------

fn msg_err(e: message::MsgError) -> c_int {
    match e {
        message::MsgError::OutputFull => -1,
        message::MsgError::Missing(_) => -2,
        message::MsgError::TooLong(_) => -3,
        message::MsgError::BadChar(_) => -4,
        message::MsgError::Order => -5,
        message::MsgError::Files => -6,
        message::MsgError::Malformed => -7,
    }
}

/// A message ID from `seed` (call, time and a counter) into `out` (13 bytes).
#[no_mangle]
pub extern "C" fn sbx_wl_make_mid(seed: *const u8, len: c_int, out: *mut c_char) {
    let Some(s) = slice(seed, len) else { return };
    put_z(out, 13, &message::make_mid(s));
}

fn with_writer(f: impl FnOnce(&mut Writer, &mut [u8]) -> Result<(), message::MsgError>) -> c_int {
    let s = st();
    let Some(buf) = slice_mut(s.buf, cap(s.buf_cap)) else {
        return -5;
    };
    let Some(w) = writer(s) else { return -5 };
    match f(w, buf) {
        Ok(()) => 0,
        Err(e) => msg_err(e),
    }
}

/// Start writing a message into `buf` (kept until `sbx_wl_msg_finish`).
/// Date in UTC. Returns 0 or a negative error (SBX_WL_M_*).
#[no_mangle]
pub extern "C" fn sbx_wl_msg_begin(
    buf: *mut u8,
    cap_: c_int,
    mid: *const c_char,
    year: c_int,
    month: c_int,
    day: c_int,
    hour: c_int,
    minute: c_int,
    from: *const c_char,
    subject: *const c_char,
    mbo: *const c_char,
) -> c_int {
    let s = st();
    s.have_w = false;
    let Some(out) = slice_mut(buf, cap_) else {
        return -1;
    };
    let fits = |v: c_int, max: c_int| (0..=max).contains(&v);
    if !fits(year, 9999)
        || !fits(month, 12)
        || !fits(day, 31)
        || !fits(hour, 23)
        || !fits(minute, 59)
    {
        return -4;
    }
    let date = Date {
        year: year as u16,
        month: month as u8,
        day: day as u8,
        hour: hour as u8,
        minute: minute as u8,
    };
    let head = Head {
        mid: cbytes(mid),
        date,
        from: cbytes(from),
        subject: cbytes(subject),
        mbo: cbytes(mbo),
    };
    match Writer::begin(out, &head) {
        Ok(w) => {
            s.w.write(w);
            s.have_w = true;
            s.buf = buf;
            s.buf_cap = out.len();
            0
        }
        Err(e) => msg_err(e),
    }
}

/// Add a recipient.
#[no_mangle]
pub extern "C" fn sbx_wl_msg_to(addr: *const c_char) -> c_int {
    let a = cbytes(addr);
    with_writer(|w, b| w.to(b, a))
}

/// Add a copy recipient.
#[no_mangle]
pub extern "C" fn sbx_wl_msg_cc(addr: *const c_char) -> c_int {
    let a = cbytes(addr);
    with_writer(|w, b| w.cc(b, a))
}

/// Declare an attachment (before the body).
#[no_mangle]
pub extern "C" fn sbx_wl_msg_file(name: *const c_char, size: u32) -> c_int {
    let n = cbytes(name);
    with_writer(|w, b| w.file(b, n, size))
}

/// The body (ends the header).
#[no_mangle]
pub extern "C" fn sbx_wl_msg_body(data: *const u8, len: c_int) -> c_int {
    let Some(d) = slice(data, len) else { return -7 };
    with_writer(|w, b| w.body(b, d))
}

/// The next attachment's bytes (after the body, in declared order).
#[no_mangle]
pub extern "C" fn sbx_wl_msg_file_data(data: *const u8, len: c_int) -> c_int {
    let Some(d) = slice(data, len) else { return -7 };
    with_writer(|w, b| w.file_data(b, d))
}

/// Finish: returns the message length or a negative error.
#[no_mangle]
pub extern "C" fn sbx_wl_msg_finish() -> c_int {
    let s = st();
    let Some(w) = writer(s) else { return -5 };
    let r = match w.finish() {
        Ok(n) => cap_i(n),
        Err(e) => msg_err(e),
    };
    s.have_w = false;
    s.buf = core::ptr::null_mut();
    s.buf_cap = 0;
    r
}

// ---- reading a message -------------------------------------------------------------

fn parsed<'a>(raw: *const u8, len: c_int) -> Option<message::Message<'a>> {
    message::parse(slice(raw, len)?).ok()
}

/// Is this a well-formed message? 0 yes, else a negative error.
#[no_mangle]
pub extern "C" fn sbx_wl_read_check(raw: *const u8, len: c_int) -> c_int {
    let Some(r) = slice(raw, len) else { return -7 };
    match message::parse(r) {
        Ok(_) => 0,
        Err(e) => msg_err(e),
    }
}

/// The `index`th header called `name` (any case), NUL-terminated into
/// `out`; returns its length or -1 if there is none.
#[no_mangle]
pub extern "C" fn sbx_wl_read_header(
    raw: *const u8,
    len: c_int,
    name: *const c_char,
    index: c_int,
    out: *mut c_char,
    cap_: c_int,
) -> c_int {
    let Some(m) = parsed(raw, len) else { return -1 };
    let Ok(i) = usize::try_from(index) else {
        return -1;
    };
    let n = cbytes(name);
    match m.all(n).nth(i) {
        Some(v) => put_z(out, cap_, v),
        None => -1,
    }
}

/// Where the body is: its offset in `raw` into `*off`; returns its length
/// or -1.
#[no_mangle]
pub extern "C" fn sbx_wl_read_body(raw: *const u8, len: c_int, off: *mut c_int) -> c_int {
    let Some(m) = parsed(raw, len) else { return -1 };
    let b = m.body();
    // the body lies inside raw
    put(off, cap_i(b.as_ptr() as usize - raw as usize));
    cap_i(b.len())
}

/// The `index`th attachment: its name into `name`, its offset in `raw`
/// into `*off`; returns its length or -1 if there is none.
#[no_mangle]
pub extern "C" fn sbx_wl_read_file(
    raw: *const u8,
    len: c_int,
    index: c_int,
    name: *mut c_char,
    name_cap: c_int,
    off: *mut c_int,
) -> c_int {
    let Some(m) = parsed(raw, len) else { return -1 };
    let Ok(i) = usize::try_from(index) else {
        return -1;
    };
    let Some((n, data)) = m.files().nth(i) else {
        return -1;
    };
    if !name.is_null() {
        put_z(name, name_cap, n);
    }
    put(off, cap_i(data.as_ptr() as usize - raw as usize));
    cap_i(data.len())
}

// ---- CMS over the internet ("telnet") --------------------------------------------

/// Start a CMS session on a TCP connection the caller has just opened to
/// SBX_WLCMS_HOST:SBX_WLCMS_PORT. First configure the session with
/// `sbx_wl_config(SBX_WL_CLIENT, mycall, "WL2K", locator, 0, 0)` and set
/// the store. `access_code`: NULL for the CMS's public one ("CMSTelnet");
/// another telnet server may have its own (at most 32 characters). Then
/// drive it with `sbx_wlcms_rx/tx/tick` instead of `sbx_wl_rx/tx/tick`;
/// events, errors and progress of the mail itself come from `sbx_wl_*`.
/// Returns 0, or -1 (no session configured, or a bad access code).
#[no_mangle]
pub extern "C" fn sbx_wlcms_begin(access_code: *const c_char, now_ms: u32) -> c_int {
    let code = if access_code.is_null() {
        CMS_ACCESS_CODE
    } else {
        cbytes(access_code)
    };
    if code.is_empty() || code.len() > 32 || !code.iter().all(|c| (0x21..0x7F).contains(c)) {
        return -1;
    }
    let s = st();
    if !s.have_session {
        return -1;
    }
    s.login.write(Login::new(code));
    s.have_login = true;
    s.last_ms32 = now_ms;
    s.now = 0;
    if let Some((l, sn)) = cms(s) {
        l.start(sn, 0);
    }
    0
}

/// Bytes from the TCP connection.
#[no_mangle]
pub extern "C" fn sbx_wlcms_rx(data: *const u8, len: c_int) {
    let Some(d) = slice(data, len) else { return };
    with_store(st(), |sn, l, store| {
        if let Some(l) = l {
            l.rx(sn, d, store);
        }
    });
}

/// Up to `cap` bytes for the TCP connection; the count (0: none now).
#[no_mangle]
pub extern "C" fn sbx_wlcms_tx(out: *mut u8, cap: c_int) -> c_int {
    let Some(o) = slice_mut(out, cap) else {
        return 0;
    };
    with_store(st(), |sn, l, store| l.map(|l| cap_i(l.tx(sn, o, store))))
        .flatten()
        .unwrap_or(0)
}

/// Call often. `link_idle`: everything sent has left the socket.
#[no_mangle]
pub extern "C" fn sbx_wlcms_tick(now_ms: u32, link_idle: c_int) {
    let s = st();
    let now = clock(s, now_ms);
    if let Some((l, sn)) = cms(s) {
        l.tick(sn, now, link_idle != 0);
    }
}

/// The TCP connection closed.
#[no_mangle]
pub extern "C" fn sbx_wlcms_link_lost() {
    if let Some((l, sn)) = cms(st()) {
        l.link_lost(sn);
    }
}

/// 0 idle, 1 logging in, 2 mail session running (sbx_wl_state says
/// where), 3 done, 4 failed (sbx_wlcms_login_error, or sbx_wl_error once
/// the session had started). Close the connection at 3 or 4 once
/// sbx_wlcms_tx has nothing left.
#[no_mangle]
pub extern "C" fn sbx_wlcms_state() -> c_int {
    match cms(st()).map(|(l, sn)| l.state(sn)) {
        None | Some(LoginState::Idle) => 0,
        Some(LoginState::Login) => 1,
        Some(LoginState::Session(State::Done)) => 3,
        Some(LoginState::Session(State::Failed(_))) | Some(LoginState::Failed(_)) => 4,
        Some(LoginState::Session(_)) => 2,
    }
}

/// Why the login failed (SBX_WLCMS_E_*), 0 if it has not.
#[no_mangle]
pub extern "C" fn sbx_wlcms_login_error() -> c_int {
    match cms(st()).map(|(l, sn)| l.state(sn)) {
        Some(LoginState::Failed(e)) => match e {
            LoginError::Timeout => 1,
            LoginError::LinkLost => 2,
            LoginError::Remote => 3,
            LoginError::BadConfig => 4,
        },
        _ => 0,
    }
}

/// The CMS's `***` line that refused the login, NUL-terminated; returns
/// its length.
#[no_mangle]
pub extern "C" fn sbx_wlcms_error_text(out: *mut c_char, cap: c_int) -> c_int {
    let t = cms(st()).map(|(l, _)| l.error_text()).unwrap_or(&[]);
    put_z(out, cap, t)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn clock_survives_the_32_bit_wrap() {
        let s = st();
        s.last_ms32 = u32::MAX - 5;
        s.now = 1000;
        assert_eq!(clock(s, 10), 1016);
    }
}

// ---- card mailbox (sbx_wlbox_*) ---------------------------------------------------

/// The firmware's file callbacks, names inside `\SHACKBOX\WINLINK`.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxWlboxFsOps {
    pub ctx: Ctx,
    pub read: Option<unsafe extern "C" fn(Ctx, *const c_char, u32, *mut u8, c_int) -> c_int>,
    pub write: Option<unsafe extern "C" fn(Ctx, *const c_char, u32, *const u8, c_int) -> c_int>,
    pub size: Option<unsafe extern "C" fn(Ctx, *const c_char) -> i32>,
    pub remove: Option<unsafe extern "C" fn(Ctx, *const c_char) -> c_int>,
}

#[derive(Clone, Copy)]
pub struct CFs(SbxWlboxFsOps);

fn name_z(name: &[u8]) -> [c_char; 13] {
    let mut z = [0 as c_char; 13];
    for (d, &b) in z.iter_mut().zip(name.iter().take(12)) {
        *d = b as c_char;
    }
    z
}

impl CardFs for CFs {
    fn read(&mut self, name: &[u8], offset: u32, buf: &mut [u8]) -> Result<usize, FsError> {
        let f = self.0.read.ok_or(FsError)?;
        let z = name_z(name);
        // SAFETY: `buf` outlives the call; the name is NUL-terminated.
        let n = unsafe {
            f(
                self.0.ctx,
                z.as_ptr(),
                offset,
                buf.as_mut_ptr(),
                cap_i(buf.len()),
            )
        };
        if n < 0 {
            return Err(FsError);
        }
        Ok((n as usize).min(buf.len()))
    }
    fn write(&mut self, name: &[u8], offset: u32, data: &[u8]) -> Result<(), FsError> {
        let f = self.0.write.ok_or(FsError)?;
        let z = name_z(name);
        // SAFETY: as above.
        let r = unsafe {
            f(
                self.0.ctx,
                z.as_ptr(),
                offset,
                data.as_ptr(),
                cap_i(data.len()),
            )
        };
        if r == 0 {
            Ok(())
        } else {
            Err(FsError)
        }
    }
    fn size(&mut self, name: &[u8]) -> Option<u32> {
        let f = self.0.size?;
        let z = name_z(name);
        // SAFETY: as above.
        let n = unsafe { f(self.0.ctx, z.as_ptr()) };
        u32::try_from(n).ok()
    }
    fn remove(&mut self, name: &[u8]) -> Result<(), FsError> {
        let f = self.0.remove.ok_or(FsError)?;
        let z = name_z(name);
        // SAFETY: as above.
        if unsafe { f(self.0.ctx, z.as_ptr()) } == 0 {
            Ok(())
        } else {
            Err(FsError)
        }
    }
}

type PwFn = unsafe extern "C" fn(Ctx, *const c_char, *mut c_char, c_int) -> c_int;

/// The password lender for the mailbox store.
#[derive(Clone, Copy)]
pub struct CLend {
    f: Option<PwFn>,
    ctx: Ctx,
}

impl PasswordLender for CLend {
    fn lend(&mut self, call: &[u8], out: &mut [u8]) -> usize {
        let Some(f) = self.f else { return 0 };
        let mut z = [0 as c_char; 17];
        for (d, &s) in z.iter_mut().zip(call.iter().take(16)) {
            *d = s as c_char;
        }
        // SAFETY: `out` outlives the call; c_char and u8 have one layout.
        let n = unsafe {
            f(
                self.ctx,
                z.as_ptr(),
                out.as_mut_ptr() as *mut c_char,
                cap_i(out.len()),
            )
        };
        count(n, out.len())
    }
}

/// What a mount found (see the header).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxWlboxReport {
    pub fresh: c_int,
    pub index_copy_bad: c_int,
    pub index_lost: c_int,
    pub recovered: c_int,
    pub damaged: c_int,
    pub orphans: c_int,
}

/// One message as listed (NUL-terminated text).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxWlboxInfo {
    pub state: c_int,
    pub precedence: c_int,
    pub summarized: c_int,
    pub size: u32,
    pub csize: u32,
    pub seq: u32,
    pub mid: [c_char; 13],
    pub date: [c_char; 17],
    pub from: [c_char; 25],
    pub subject: [c_char; 81],
}

fn box_err(e: BoxError) -> c_int {
    match e {
        BoxError::Fs => -1,
        BoxError::Full => -2,
        BoxError::Duplicate => -3,
        BoxError::Malformed(_) => -4,
        BoxError::TooBig => -5,
        BoxError::BadSlot => -6,
        BoxError::Data => -7,
        BoxError::Capacity => -8,
    }
}

/// Not mounted, or a bad argument.
const BOX_NONE: c_int = -9;

fn state_of(v: c_int) -> Option<MsgState> {
    Some(match v {
        1 => MsgState::Draft,
        2 => MsgState::Outbox,
        3 => MsgState::Sent,
        4 => MsgState::Unread,
        5 => MsgState::Read,
        6 => MsgState::Partial,
        7 => MsgState::Recovered,
        0 => MsgState::Free,
        _ => return None,
    })
}

fn mbox(s: &mut Wl) -> Option<&mut Mailbox<'static, CFs>> {
    if s.have_box {
        // SAFETY: written by sbx_wlbox_mount before the flag was set.
        Some(unsafe { s.bx.assume_init_mut() })
    } else {
        None
    }
}

fn slot_of(slot: c_int) -> usize {
    usize::try_from(slot).unwrap_or(usize::MAX)
}

/// Mount the mailbox: `entries` is the caller's RAM for the index
/// (`bytes` / SBX_WLBOX_ENTRY_BYTES slots, at most 1000), which must stay
/// valid until sbx_wlbox_unmount. Not while a session uses the mailbox.
/// Returns the number of slots, or a negative SBX_WLBOX_E_*.
#[no_mangle]
pub extern "C" fn sbx_wlbox_mount(
    ops: *const SbxWlboxFsOps,
    entries: *mut u8,
    bytes: c_int,
    report: *mut SbxWlboxReport,
) -> c_int {
    let s = st();
    s.have_box = false;
    s.use_box = false;
    let (Some(ops), Some(ents)) = (read_fs_ops(ops), lent_entries(entries, bytes)) else {
        return BOX_NONE;
    };
    match Mailbox::mount(CFs(ops), ents) {
        Ok((mb, rep)) => {
            put(report, report_c(rep));
            let slots = mb.slots();
            s.bx.write(mb);
            s.have_box = true;
            cap_i(slots)
        }
        Err(e) => box_err(e),
    }
}

fn read_fs_ops(ops: *const SbxWlboxFsOps) -> Option<SbxWlboxFsOps> {
    if ops.is_null() {
        return None;
    }
    // SAFETY: a valid struct from the caller.
    Some(unsafe { *ops })
}

/// The caller's index RAM as entries (bytes / 160 of them, at most 1000).
fn lent_entries(entries: *mut u8, bytes: c_int) -> Option<&'static mut [Entry]> {
    if entries.is_null() || bytes < ENTRY_LEN as c_int {
        return None;
    }
    let n = (bytes as usize / ENTRY_LEN).min(winlink::mailbox::MAX_SLOTS);
    // SAFETY: the caller lends `bytes` writable bytes until unmount; Entry
    // is 160 plain bytes (repr(C), alignment 1), so any buffer will do.
    Some(unsafe { core::slice::from_raw_parts_mut(entries as *mut Entry, n) })
}

fn report_c(r: MountReport) -> SbxWlboxReport {
    SbxWlboxReport {
        fresh: r.fresh as c_int,
        index_copy_bad: r.index_copy_bad as c_int,
        index_lost: r.index_lost as c_int,
        recovered: r.recovered as c_int,
        damaged: r.damaged as c_int,
        orphans: r.orphans as c_int,
    }
}

/// Forget the mailbox (the entries buffer is the caller's again).
#[no_mangle]
pub extern "C" fn sbx_wlbox_unmount() {
    let s = st();
    s.have_box = false;
    s.use_box = false;
}

/// The password lender used when the session's store is the mailbox:
/// copy the password of `call` into `out`, return its length (0: none).
/// Never stored on the card or logged.
#[no_mangle]
pub extern "C" fn sbx_wlbox_set_password(f: Option<PwFn>, ctx: *mut c_void) {
    st().lend = CLend { f, ctx };
}

/// 1: the session (sbx_wl_* and sbx_wlcms_*) uses the mailbox as its
/// store; 0: the callbacks of sbx_wl_set_store. Returns 0, or -9 when not
/// mounted. Change it only between sessions.
#[no_mangle]
pub extern "C" fn sbx_wlbox_use(on: c_int) -> c_int {
    let s = st();
    if on != 0 && !s.have_box {
        return BOX_NONE;
    }
    s.use_box = on != 0;
    0
}

/// Largest compressed message taken (default 120000).
#[no_mangle]
pub extern "C" fn sbx_wlbox_set_max(csize: u32) {
    if let Some(mb) = mbox(st()) {
        mb.set_max_csize(csize);
    }
}

#[no_mangle]
pub extern "C" fn sbx_wlbox_slots() -> c_int {
    mbox(st()).map(|m| cap_i(m.slots())).unwrap_or(BOX_NONE)
}

/// How many messages in `state` (SBX_WLBOX_*).
#[no_mangle]
pub extern "C" fn sbx_wlbox_count(state: c_int) -> c_int {
    match (mbox(st()), state_of(state)) {
        (Some(m), Some(st)) => cap_i(m.count(st)),
        _ => BOX_NONE,
    }
}

/// The slot of a MID, or -6.
#[no_mangle]
pub extern "C" fn sbx_wlbox_find(mid: *const c_char) -> c_int {
    let Some(m) = mbox(st()) else { return BOX_NONE };
    m.find(cbytes(mid))
        .map(cap_i)
        .unwrap_or(box_err(BoxError::BadSlot))
}

/// The `index`th outbox message in sending order, or -6.
#[no_mangle]
pub extern "C" fn sbx_wlbox_outbox_slot(index: c_int) -> c_int {
    let Some(m) = mbox(st()) else { return BOX_NONE };
    m.outbox_slot(slot_of(index))
        .map(cap_i)
        .unwrap_or(box_err(BoxError::BadSlot))
}

fn fill_z<const N: usize>(dst: &mut [c_char; N], s: &[u8]) {
    *dst = [0; N];
    for (d, &b) in dst.iter_mut().zip(s.iter().take(N - 1)) {
        *d = b as c_char;
    }
}

/// A slot's listing into *out; returns its state, or a negative error.
#[no_mangle]
pub extern "C" fn sbx_wlbox_info(slot: c_int, out: *mut SbxWlboxInfo) -> c_int {
    let Some(m) = mbox(st()) else { return BOX_NONE };
    let Some(e) = m.entry(slot_of(slot)) else {
        return box_err(BoxError::BadSlot);
    };
    let mut i = SbxWlboxInfo {
        state: e.state() as c_int,
        precedence: e.precedence() as c_int,
        summarized: e.summarized() as c_int,
        size: e.size(),
        csize: e.csize(),
        seq: e.seq(),
        mid: [0; 13],
        date: [0; 17],
        from: [0; 25],
        subject: [0; 81],
    };
    fill_z(&mut i.mid, e.mid());
    fill_z(&mut i.date, e.date());
    fill_z(&mut i.from, e.from());
    fill_z(&mut i.subject, e.subject());
    put(out, i);
    i.state
}

/// Add a message written with sbx_wl_msg_* (`raw`) as a draft (1) or to
/// the outbox (2); `cbuf` holds the compressed copy meanwhile (the message
/// length plus a little is plenty). Uses the shared 20 KB work area.
/// Returns the slot, or a negative SBX_WLBOX_E_*.
#[no_mangle]
pub extern "C" fn sbx_wlbox_add(
    raw: *const u8,
    len: c_int,
    state: c_int,
    cbuf: *mut u8,
    cap: c_int,
) -> c_int {
    let (Some(r), Some(c), Some(stt)) = (slice(raw, len), slice_mut(cbuf, cap), state_of(state))
    else {
        return BOX_NONE;
    };
    let Some(m) = mbox(st()) else { return BOX_NONE };
    m.add(r, stt, work(), c).map(cap_i).unwrap_or_else(box_err)
}

fn done(r: Result<(), BoxError>) -> c_int {
    r.map(|_| 0).unwrap_or_else(box_err)
}

/// send 1: draft to outbox; 0: outbox back to drafts.
#[no_mangle]
pub extern "C" fn sbx_wlbox_set_outbox(slot: c_int, send: c_int) -> c_int {
    let Some(m) = mbox(st()) else { return BOX_NONE };
    done(m.set_outbox(slot_of(slot), send != 0))
}

#[no_mangle]
pub extern "C" fn sbx_wlbox_set_read(slot: c_int, read: c_int) -> c_int {
    let Some(m) = mbox(st()) else { return BOX_NONE };
    done(m.set_read(slot_of(slot), read != 0))
}

#[no_mangle]
pub extern "C" fn sbx_wlbox_delete(slot: c_int) -> c_int {
    let Some(m) = mbox(st()) else { return BOX_NONE };
    done(m.delete(slot_of(slot)))
}

/// A whole message, decompressed into `out`; returns its length.
#[no_mangle]
pub extern "C" fn sbx_wlbox_read(
    slot: c_int,
    cbuf: *mut u8,
    ccap: c_int,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    let (Some(c), Some(o)) = (slice_mut(cbuf, ccap), slice_mut(out, cap)) else {
        return BOX_NONE;
    };
    let Some(m) = mbox(st()) else { return BOX_NONE };
    m.read(slot_of(slot), work(), c, o)
        .map(cap_i)
        .unwrap_or_else(box_err)
}

/// Fill a received message's list fields (after SBX_WL_EV_RECEIVED).
#[no_mangle]
pub extern "C" fn sbx_wlbox_summarize(
    slot: c_int,
    cbuf: *mut u8,
    ccap: c_int,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    let (Some(c), Some(o)) = (slice_mut(cbuf, ccap), slice_mut(out, cap)) else {
        return BOX_NONE;
    };
    let Some(m) = mbox(st()) else { return BOX_NONE };
    done(m.summarize(slot_of(slot), work(), c, o))
}

/// A recovered message back as a draft (see the header).
#[no_mangle]
pub extern "C" fn sbx_wlbox_recover(
    slot: c_int,
    cbuf: *mut u8,
    ccap: c_int,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    let (Some(c), Some(o)) = (slice_mut(cbuf, ccap), slice_mut(out, cap)) else {
        return BOX_NONE;
    };
    let Some(m) = mbox(st()) else { return BOX_NONE };
    done(m.recover(slot_of(slot), work(), c, o))
}
