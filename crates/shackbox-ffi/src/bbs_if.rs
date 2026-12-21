//! C interface for the personal BBS (see `include/shackbox_bbs.h`).
//!
//! The BBS runs on the AX.25 link (`ax25_if`): the link's callsign is the
//! BBS's. `sbx_bbs_poll` does everything; call it every 100 ms or so from
//! the task that runs the modes.
//!
//! Safety rules built in: the BBS answers connections only while the dial
//! frequency is inside the allowed list (6 m and up unless the operator
//! sets others; an unknown frequency counts as not allowed), drops a
//! caller if the frequency moves out of it, and sends a station ID at the
//! end of each contact and at least every ten minutes while transmitting.
//!
//! Messages live behind `sbx_bbs_store_ops` (the SD card, in the radio);
//! with none set, 16 messages are kept in RAM and lost at power-off.
//! Integers and pointers only; one task, never an interrupt.

use crate::{ax25_if, axsw_if};
use aprs::ax25::{encode_ui, Addr};
use ax25link::{Event, Link, Reason};
use bbs::policy::{BandLock, IdTimer, Range, HF_AUTOMATIC, MAX_RANGES};
use bbs::session::Session;
use bbs::store::{MemStore, Message, Store};
use bbs::{parse_call, Call};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, c_void, CStr};
use core::mem::MaybeUninit;

// ---- the callback store ------------------------------------------------------

/// A message as the C side stores it. Text fields are NUL-terminated; the
/// body's lines end in CR (0x0D).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxBbsMsg {
    pub number: u16,
    pub read: u8,
    pub from: [c_char; 10],
    pub to: [c_char; 10],
    pub subject: [c_char; 41],
    pub body: [c_char; 513],
}

/// Where the C side keeps messages, oldest first. Every function returns 0
/// for success and non-zero for failure, except `count`.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxBbsStoreOps {
    pub ctx: *mut c_void,
    pub count: Option<unsafe extern "C" fn(ctx: *mut c_void) -> c_int>,
    /// Message `i` into `out`.
    pub load:
        Option<unsafe extern "C" fn(ctx: *mut c_void, i: c_int, out: *mut SbxBbsMsg) -> c_int>,
    /// Add `m` and set `m->number`.
    pub add: Option<unsafe extern "C" fn(ctx: *mut c_void, m: *mut SbxBbsMsg) -> c_int>,
    pub remove: Option<unsafe extern "C" fn(ctx: *mut c_void, i: c_int) -> c_int>,
    pub set_read: Option<unsafe extern "C" fn(ctx: *mut c_void, i: c_int) -> c_int>,
}

fn cstr_bytes(a: &[c_char]) -> &[u8] {
    // SAFETY: c_char and u8 have the same size and layout.
    let b = unsafe { core::slice::from_raw_parts(a.as_ptr() as *const u8, a.len()) };
    let n = b.iter().position(|&x| x == 0).unwrap_or(b.len());
    &b[..n]
}

fn put_cstr<const N: usize>(dst: &mut [c_char; N], src: &[u8]) {
    let n = src.len().min(N - 1);
    for (d, &s) in dst.iter_mut().zip(&src[..n]) {
        *d = s as c_char;
    }
    dst[n] = 0;
}

fn to_c(m: &Message) -> SbxBbsMsg {
    let mut c = SbxBbsMsg {
        number: m.number,
        read: m.read as u8,
        from: [0; 10],
        to: [0; 10],
        subject: [0; 41],
        body: [0; 513],
    };
    put_cstr(&mut c.from, m.from.as_bytes());
    put_cstr(&mut c.to, m.to.as_bytes());
    put_cstr(&mut c.subject, m.subject.as_bytes());
    put_cstr(&mut c.body, m.body.as_bytes());
    c
}

fn from_c(c: &SbxBbsMsg) -> Message {
    let mut m = Message::new();
    m.number = c.number;
    m.read = c.read != 0;
    m.from.set(cstr_bytes(&c.from));
    m.to.set(cstr_bytes(&c.to));
    m.subject.set(cstr_bytes(&c.subject));
    // The body keeps its CR line ends (Text::set would drop them).
    for &b in cstr_bytes(&c.body) {
        if b == b'\r' {
            m.body.push_cr();
        } else {
            m.body.push(b);
        }
    }
    m
}

struct CStore(SbxBbsStoreOps);

impl Store for CStore {
    fn count(&self) -> usize {
        match self.0.count {
            Some(f) => unsafe { f(self.0.ctx) }.max(0) as usize,
            None => 0,
        }
    }
    fn load(&self, i: usize, out: &mut Message) -> bool {
        let Some(f) = self.0.load else { return false };
        let mut c = to_c(&Message::new());
        if unsafe { f(self.0.ctx, i as c_int, &mut c) } != 0 {
            return false;
        }
        *out = from_c(&c);
        true
    }
    fn add(&mut self, m: &mut Message) -> bool {
        let Some(f) = self.0.add else { return false };
        let mut c = to_c(m);
        if unsafe { f(self.0.ctx, &mut c) } != 0 {
            return false;
        }
        m.number = c.number;
        true
    }
    fn remove(&mut self, i: usize) -> bool {
        self.0
            .remove
            .is_some_and(|f| unsafe { f(self.0.ctx, i as c_int) } == 0)
    }
    fn set_read(&mut self, i: usize) {
        if let Some(f) = self.0.set_read {
            unsafe { f(self.0.ctx, i as c_int) };
        }
    }
}

// ---- state ---------------------------------------------------------------

const HOLD: usize = 128;
const SLOTS: usize = axsw_if::LINKS;

/// One caller's conversation: a session and the typed bytes it could not
/// take yet.
struct Slot {
    session: Option<Session>,
    hold: [u8; HOLD],
    hold_len: usize,
}

const SLOT_IDLE: Slot = Slot {
    session: None,
    hold: [0; HOLD],
    hold_len: 0,
};

struct Inner {
    enabled: bool,
    owner: Call,
    /// One slot on the single link, or one for each link of the switch.
    slots: [Slot; SLOTS],
    use_switch: bool,
    lock: BandLock,
    freq_hz: u32,
    id: IdTimer,
    id_pending: bool,
    mem: MemStore<16>,
    ops: Option<SbxBbsStoreOps>,
    ranges: [Range; MAX_RANGES],
    n_ranges: usize,
}

/// Zero bytes until first use (so it is in `.bss`, not the flash image:
/// the sessions and the RAM store start with non-zero bytes), then built.
struct Global {
    inner: UnsafeCell<MaybeUninit<Inner>>,
    ready: UnsafeCell<bool>,
}
// One task only (module comment).
unsafe impl Sync for Global {}

static G: Global = Global {
    inner: UnsafeCell::new(MaybeUninit::uninit()),
    ready: UnsafeCell::new(false),
};

fn fresh() -> Inner {
    Inner {
        enabled: false,
        owner: Call::new(),
        slots: [SLOT_IDLE; SLOTS],
        use_switch: false,
        lock: BandLock::new(),
        freq_hz: 0,
        id: IdTimer::new(),
        id_pending: false,
        mem: MemStore::new(),
        ops: None,
        ranges: [Range {
            low_hz: 0,
            high_hz: 0,
        }; MAX_RANGES],
        n_ranges: 0,
    }
}

fn st() -> &'static mut Inner {
    // SAFETY: single task, no re-entry.
    unsafe {
        let ready = &mut *G.ready.get();
        let slot = &mut *G.inner.get();
        if !*ready {
            slot.write(fresh());
            *ready = true;
        }
        slot.assume_init_mut()
    }
}

/// The store in use: the C one if set, else RAM.
fn with_store<R>(
    s: &mut Inner,
    k: usize,
    f: impl FnOnce(&mut Session, &mut dyn Store) -> R,
) -> Option<R> {
    let session = s.slots.get_mut(k)?.session.as_mut()?;
    Some(match s.ops {
        Some(ops) => f(session, &mut CStore(ops)),
        None => f(session, &mut s.mem),
    })
}

// ---- the link underneath: the single one or the switch's -----------------------

/// Slots in use.
fn n_slots(s: &Inner) -> usize {
    if s.use_switch {
        SLOTS
    } else {
        1
    }
}

fn link_of(s: &Inner, k: usize) -> Option<&'static mut Link> {
    if s.use_switch {
        axsw_if::link(k)
    } else if k == 0 {
        Some(ax25_if::link())
    } else {
        None
    }
}

fn next_event(s: &Inner) -> Option<(usize, Event)> {
    if s.use_switch {
        axsw_if::poll_event()
    } else {
        ax25_if::link().poll_event().map(|e| (0, e))
    }
}

fn take_tx_flag(s: &Inner) -> bool {
    if s.use_switch {
        axsw_if::take_tx_flag()
    } else {
        ax25_if::take_tx_flag()
    }
}

fn set_listen(s: &Inner, on: bool) {
    if s.use_switch {
        axsw_if::listen(on);
    } else {
        ax25_if::link().listen(on);
    }
}

fn addr_call(a: &Addr) -> Call {
    use core::fmt::Write;
    struct W<'a>(&'a mut Call);
    impl Write for W<'_> {
        fn write_str(&mut self, s: &str) -> core::fmt::Result {
            for &b in s.as_bytes() {
                self.0.push(b);
            }
            Ok(())
        }
    }
    let mut c = Call::new();
    let _ = write!(W(&mut c), "{a}");
    c
}

// ---- setup ---------------------------------------------------------------

/// Turn the BBS on for owner `owner` ("W1BAW": who reads all the mail).
/// The BBS's own call is the AX.25 link's (`sbx_ax25_set_call`), set it
/// first. 0, or -1 for a bad call or no AX.25 call.
///
/// # Safety
/// `owner` is NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_bbs_enable(owner: *const c_char) -> c_int {
    if owner.is_null() {
        return -1;
    }
    let Some(owner) = unsafe { CStr::from_ptr(owner) }
        .to_str()
        .ok()
        .and_then(|s| parse_call(s.as_bytes()))
    else {
        return -1;
    };
    let s = st();
    let Some(link) = link_of(s, 0) else { return -1 };
    let me = addr_call(link.local());
    if me.as_bytes() == b"N0CALL" || me.is_empty() {
        return -1; // the link has no real callsign yet
    }
    s.owner = owner;
    for k in 0..n_slots(s) {
        s.slots[k] = Slot {
            session: Some(Session::new(me, owner)),
            hold: [0; HOLD],
            hold_len: 0,
        };
    }
    s.enabled = true;
    0
}

/// Turn the BBS off: no more connections are accepted, a caller is
/// disconnected.
#[no_mangle]
pub extern "C" fn sbx_bbs_disable() {
    let s = st();
    s.enabled = false;
    set_listen(s, false);
    for k in 0..n_slots(s) {
        if let Some(sess) = s.slots[k].session.as_mut() {
            sess.end();
        }
        s.slots[k].hold_len = 0;
        if let Some(l) = link_of(s, k) {
            l.disconnect();
        }
    }
}

/// Serve callers on the four-link switch (`shackbox_axsw.h`: set its call
/// and use its tick) instead of the single link, one session each. Only
/// while the BBS is off. 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_bbs_use_switch(on: c_int) -> c_int {
    let s = st();
    if s.enabled {
        return -1;
    }
    s.use_switch = on != 0;
    0
}

/// The dial frequency, Hz (0 if unknown, which counts as not allowed).
#[no_mangle]
pub extern "C" fn sbx_bbs_set_frequency(hz: u32) {
    st().freq_hz = hz;
}

/// Forget the allowed-frequency list (nothing allowed until added).
#[no_mangle]
pub extern "C" fn sbx_bbs_allow_clear() {
    let s = st();
    s.n_ranges = 0;
    s.lock.set(&[]);
}

/// Allow answering on `low_hz`..`high_hz`. The default list (no call here)
/// is 6 m and up; adding HF is the operator's responsibility: read the
/// rules for your licence class and country first. 0, or -1 if full or
/// backwards.
#[no_mangle]
pub extern "C" fn sbx_bbs_allow_add(low_hz: u32, high_hz: u32) -> c_int {
    let s = st();
    if s.n_ranges == MAX_RANGES || low_hz > high_hz {
        return -1;
    }
    s.ranges[s.n_ranges] = Range { low_hz, high_hz };
    s.n_ranges += 1;
    s.lock.set(&s.ranges[..s.n_ranges]);
    0
}

/// Add the HF segments 47 CFR 97.221(b) names for automatically controlled
/// data (nine of them; see docs/PART97.md). Off until the operator calls this:
/// check that your licence class and country allow data there. Replaces nothing:
/// call `sbx_bbs_allow_clear()` first to get HF only. 0, or -1 if there is
/// no room (nothing is added then).
#[no_mangle]
pub extern "C" fn sbx_bbs_allow_hf_automatic() -> c_int {
    let s = st();
    if s.n_ranges + HF_AUTOMATIC.len() > MAX_RANGES {
        return -1;
    }
    for r in HF_AUTOMATIC {
        s.ranges[s.n_ranges] = r;
        s.n_ranges += 1;
    }
    s.lock.set(&s.ranges[..s.n_ranges]);
    0
}

/// Use the C side's message store from now on (copied; it need not stay in
/// scope, but `ctx` must). NULL returns to RAM. Only while nobody is
/// connected. 0 or -1.
///
/// # Safety
/// `ops` is NULL or points to a valid `sbx_bbs_store_ops`.
#[no_mangle]
pub unsafe extern "C" fn sbx_bbs_set_store(ops: *const SbxBbsStoreOps) -> c_int {
    let s = st();
    if s.slots
        .iter()
        .any(|k| k.session.as_ref().is_some_and(|x| x.active()))
    {
        return -1;
    }
    s.ops = if ops.is_null() {
        None
    } else {
        Some(unsafe { *ops })
    };
    0
}

/// Callers connected (0 or 1 on the single link, up to 4 on the switch).
#[no_mangle]
pub extern "C" fn sbx_bbs_busy() -> c_int {
    st().slots
        .iter()
        .filter(|k| k.session.as_ref().is_some_and(|x| x.active()))
        .count() as c_int
}

/// 1 if the dial frequency is inside the allowed list.
#[no_mangle]
pub extern "C" fn sbx_bbs_allowed() -> c_int {
    let s = st();
    (s.freq_hz != 0 && s.lock.allows(s.freq_hz)) as c_int
}

// ---- the work ----------------------------------------------------------------

/// Run the BBS for `dt_ms` of time. Call every 100 ms or so.
#[no_mangle]
pub extern "C" fn sbx_bbs_poll(dt_ms: c_int) {
    let s = st();
    if !s.enabled {
        return;
    }
    s.id.tick(dt_ms.max(0) as u32);
    if take_tx_flag(s) {
        s.id.note_transmission(); // before the events: a contact's last frames count
    }
    let allowed = s.freq_hz != 0 && s.lock.allows(s.freq_hz);
    set_listen(s, allowed);

    while let Some((k, ev)) = next_event(s) {
        let Some(link) = link_of(s, k) else { continue };
        match ev {
            Event::Connected { incoming: true } => {
                let caller = addr_call(link.peer());
                if allowed && k < n_slots(s) {
                    s.slots[k].hold_len = 0;
                    with_store(s, k, |sess, store| sess.start(store, caller));
                } else {
                    link.disconnect();
                }
            }
            Event::Connected { incoming: false } => link.disconnect(), // never ours
            Event::Disconnected(reason) => {
                if let Some(slot) = s.slots.get_mut(k) {
                    if let Some(sess) = slot.session.as_mut() {
                        sess.end();
                    }
                    slot.hold_len = 0;
                }
                if s.id.due_at_end() && reason != Reason::Refused {
                    s.id_pending = true;
                }
            }
        }
    }

    for k in 0..n_slots(s) {
        let active = s.slots[k].session.as_ref().is_some_and(|x| x.active());
        if !active {
            continue;
        }
        if !allowed {
            // The radio moved out of the allowed band: let go of the caller.
            if let Some(link) = link_of(s, k) {
                link.disconnect();
            }
        } else {
            pump(s, k);
        }
    }

    if (s.id_pending || s.id.due()) && send_id(s) {
        s.id.id_sent();
        s.id_pending = false;
    }
}

/// Caller's bytes in, replies out, and bye honoured, for slot `k`.
fn pump(s: &mut Inner, k: usize) {
    let Some(link) = link_of(s, k) else { return };
    // Bytes held back last time, then new ones.
    loop {
        if s.slots[k].hold_len == 0 {
            let n = link.read(&mut s.slots[k].hold);
            if n == 0 {
                break;
            }
            s.slots[k].hold_len = n;
        }
        let (hold, len) = (s.slots[k].hold, s.slots[k].hold_len);
        let used = with_store(s, k, |sess, store| sess.feed(store, &hold[..len])).unwrap_or(len);
        let slot = &mut s.slots[k];
        slot.hold.copy_within(used..len, 0);
        slot.hold_len = len - used;
        if slot.hold_len > 0 {
            break; // the session wants its output sent first
        }
    }
    // Replies, as the link has room.
    let mut buf = [0u8; 128];
    while link.send_room() > 0 {
        let room = link.send_room().min(buf.len());
        let Some(sess) = s.slots[k].session.as_mut() else {
            return;
        };
        let n = sess.take_output(&mut buf[..room]);
        if n == 0 {
            break;
        }
        link.send(&buf[..n]);
    }
    if let Some(sess) = s.slots[k].session.as_ref() {
        if sess.wants_close() && sess.output_len() == 0 && link.idle() {
            link.disconnect();
        }
    }
}

/// The ID: a UI frame from our callsign saying who we are. False if the
/// modem is busy (try again next poll).
fn send_id(s: &mut Inner) -> bool {
    let Some(link) = link_of(s, 0) else {
        return false;
    };
    let Some(dst) = Addr::parse("ID") else {
        return false;
    };
    let mut text = [0u8; 40];
    let me = addr_call(link.local());
    let n = {
        let t = b"BBS ";
        text[..t.len()].copy_from_slice(t);
        let c = me.as_bytes();
        text[t.len()..t.len() + c.len()].copy_from_slice(c);
        t.len() + c.len()
    };
    let mut frame = [0u8; 120];
    let Some(len) = encode_ui(&dst, link.local(), &[], &text[..n], &mut frame) else {
        return false;
    };
    crate::send_raw_frame(&frame[..len])
}
