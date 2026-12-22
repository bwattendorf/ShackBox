//! C interface for several AX.25 connected-mode links at once (see
//! `include/shackbox_axsw.h`), on `ax25link::switch::Switch`.
//!
//! Like the single link in `ax25_if.rs` it shares the APRS modem: good
//! frames go to the switch as well as the APRS parser, and its frames go out
//! through the same modulator when `sbx_aprs_tx_pending()` is polled. Use
//! the single link OR the switch for connections, not both: both would
//! answer the same SABM. Integers and pointers only; one task.

use aprs::ax25::{Addr, MAX_DIGIS};
use ax25link::switch::Switch;
use ax25link::{Config, Event, Reason, State};
use core::cell::UnsafeCell;
use core::mem::MaybeUninit;
use core::ffi::{c_char, c_int, CStr};

/// Links in the switch.
pub const LINKS: usize = 4;

struct Inner {
    sw: Switch<LINKS>,
    channel_busy: bool,
    cfg: Config,
    /// A frame went out since the BBS last asked (for its ID timer).
    tx_flag: bool,
}

/// Starts as zero bytes (so it lives in `.bss`, not in the flash image: the
/// switch's initial value is 17 kB of non-zero bytes) and is built on first
/// use.
struct Global {
    inner: UnsafeCell<MaybeUninit<Inner>>,
    ready: UnsafeCell<bool>,
}
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global { inner: UnsafeCell::new(MaybeUninit::uninit()), ready: UnsafeCell::new(false) };

fn st() -> &'static mut Inner {
    // SAFETY: single task, no re-entry.
    unsafe {
        let ready = &mut *G.ready.get();
        let slot = &mut *G.inner.get();
        if !*ready {
            slot.write(Inner { sw: Switch::new(), channel_busy: false, cfg: Config::DEFAULT, tx_flag: false });
            *ready = true;
        }
        slot.assume_init_mut()
    }
}

unsafe fn cstr<'a>(p: *const c_char) -> Option<&'a str> {
    if p.is_null() {
        return None;
    }
    unsafe { CStr::from_ptr(p) }.to_str().ok()
}

/// Used by the APRS receive path: a good frame (FCS removed).
pub(crate) fn on_rx_frame(frame: &[u8]) {
    st().sw.rx_frame(frame);
}

/// Used by the APRS transmit path: the next frame, if any and the channel is
/// free.
pub(crate) fn take_frame(out: &mut [u8]) -> Option<usize> {
    let s = st();
    if s.channel_busy {
        return None;
    }
    let n = s.sw.poll_tx(out);
    s.tx_flag |= n.is_some();
    n
}

/// The switch's link `i`, for the BBS glue.
pub(crate) fn link(i: usize) -> Option<&'static mut ax25link::Link> {
    st().sw.link_mut(i)
}

/// The next event on any link, with its number, for the BBS glue.
pub(crate) fn poll_event() -> Option<(usize, Event)> {
    st().sw.poll_event()
}

/// Did a frame go out since the last call?
pub(crate) fn take_tx_flag() -> bool {
    core::mem::take(&mut st().tx_flag)
}

pub(crate) fn listen(on: bool) {
    st().sw.listen(on);
}

fn link_index(i: c_int) -> Option<usize> {
    usize::try_from(i).ok().filter(|&i| i < LINKS)
}

/// Number of links.
#[no_mangle]
pub extern "C" fn sbx_axsw_links() -> c_int {
    LINKS as c_int
}

/// Our callsign for every link, "W1BAW-1". Only while all are
/// disconnected. 0 or -1.
///
/// # Safety
/// `call` is NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_axsw_set_call(call: *const c_char) -> c_int {
    match unsafe { cstr(call) }.and_then(Addr::parse) {
        Some(a) if st().sw.set_call(a) => 0,
        _ => -1,
    }
}

/// Window (1..7), bytes per frame, retries, T1 and T3 in ms, for every link.
/// Only while all are disconnected. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_axsw_set_params(window: c_int, paclen: c_int, n2: c_int, t1_ms: c_int, t3_ms: c_int) -> c_int {
    let cfg = Config {
        window: window.clamp(1, 7) as u8,
        paclen: paclen.clamp(1, ax25link::MAX_PACLEN as c_int) as u16,
        n2: n2.clamp(1, 30) as u8,
        t1_ms: t1_ms.clamp(500, 60_000) as u32,
        t3_ms: t3_ms.clamp(5_000, 3_600_000) as u32,
        extended: st().cfg.extended,
        xid: st().cfg.xid,
        srej: st().cfg.srej,
    };
    if st().sw.set_config(cfg) {
        st().cfg = cfg;
        0
    } else {
        -1
    }
}

/// Modulo-128 sequence numbers (AX.25 2.2) on every link: 1 asks for them
/// when calling (falling back to SABM) and accepts them when called; 0
/// (default) is version 2.0. Only while all are disconnected. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_axsw_set_extended(on: c_int) -> c_int {
    let s = st();
    let cfg = Config { extended: on != 0, ..s.cfg };
    if s.sw.set_config(cfg) {
        s.cfg = cfg;
        0
    } else {
        -1
    }
}

/// XID parameter negotiation (AX.25 2.2) on every link: 1 on, 0 (default)
/// off. Only while all are disconnected. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_axsw_set_xid(on: c_int) -> c_int {
    let s = st();
    let cfg = Config { xid: on != 0, ..s.cfg };
    if s.sw.set_config(cfg) {
        s.cfg = cfg;
        0
    } else {
        -1
    }
}

/// Selective reject (AX.25 2.2) on every link: 1 willing, 0 (default) REJ
/// only. Needs XID on and a peer that offers it. Only while all are
/// disconnected. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_axsw_set_srej(on: c_int) -> c_int {
    let s = st();
    let cfg = Config { srej: on != 0, ..s.cfg };
    if s.sw.set_config(cfg) {
        s.cfg = cfg;
        0
    } else {
        -1
    }
}

/// Accept incoming connections (1) or not (0).
#[no_mangle]
pub extern "C" fn sbx_axsw_listen(on: c_int) {
    st().sw.listen(on != 0);
}

/// The channel is busy (squelch open): hold frames until this is 0 again.
#[no_mangle]
pub extern "C" fn sbx_axsw_set_channel_busy(busy: c_int) {
    st().channel_busy = busy != 0;
}

/// Connect to `peer` through `path` ("WIDE1-1,WIDE2-1", or NULL or "" for
/// direct) on a free link. The link's number, or -1 (none free, we are
/// already linked to that station, or bad input).
///
/// # Safety
/// `peer` is NUL-terminated; `path` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_axsw_connect(peer: *const c_char, path: *const c_char) -> c_int {
    let Some(peer) = unsafe { cstr(peer) }.and_then(Addr::parse) else {
        return -1;
    };
    let mut digis = [Addr::default(); MAX_DIGIS];
    let mut n = 0;
    for part in unsafe { cstr(path) }.unwrap_or("").split(',').filter(|t| !t.is_empty()) {
        if n == MAX_DIGIS {
            return -1;
        }
        match Addr::parse(part.trim()) {
            Some(a) => digis[n] = a,
            None => return -1,
        }
        n += 1;
    }
    match st().sw.connect(peer, &digis[..n]) {
        Some(i) => i as c_int,
        None => -1,
    }
}

/// End link `i`.
#[no_mangle]
pub extern "C" fn sbx_axsw_disconnect(i: c_int) {
    if let Some(l) = link_index(i).and_then(|i| st().sw.link_mut(i)) {
        l.disconnect();
    }
}

/// Queue bytes on link `i`; returns how many were accepted.
///
/// # Safety
/// `data` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_axsw_send(i: c_int, data: *const u8, n: c_int) -> c_int {
    if data.is_null() || n <= 0 {
        return 0;
    }
    let d = unsafe { core::slice::from_raw_parts(data, n as usize) };
    link_index(i).and_then(|i| st().sw.link_mut(i)).map_or(0, |l| l.send(d) as c_int)
}

/// Room for more bytes on link `i`.
#[no_mangle]
pub extern "C" fn sbx_axsw_send_room(i: c_int) -> c_int {
    link_index(i).and_then(|i| st().sw.link(i)).map_or(0, |l| l.send_room() as c_int)
}

/// Read bytes received on link `i`, in order. Returns how many.
///
/// # Safety
/// `out` points to `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_axsw_read(i: c_int, out: *mut u8, max: c_int) -> c_int {
    if out.is_null() || max <= 0 {
        return 0;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, max as usize) };
    link_index(i).and_then(|i| st().sw.link_mut(i)).map_or(0, |l| l.read(o) as c_int)
}

/// Bytes waiting on link `i`.
#[no_mangle]
pub extern "C" fn sbx_axsw_available(i: c_int) -> c_int {
    link_index(i).and_then(|i| st().sw.link(i)).map_or(0, |l| l.available() as c_int)
}

/// 0 disconnected, 1 connecting, 2 connected, 3 disconnecting (-1 for a bad
/// link number).
#[no_mangle]
pub extern "C" fn sbx_axsw_state(i: c_int) -> c_int {
    match link_index(i).and_then(|i| st().sw.link(i)).map(|l| l.state()) {
        None => -1,
        Some(State::Disconnected) => 0,
        Some(State::Connecting) => 1,
        Some(State::Connected) => 2,
        Some(State::Disconnecting) => 3,
    }
}

/// 1 when everything sent on link `i` has been acknowledged.
#[no_mangle]
pub extern "C" fn sbx_axsw_idle(i: c_int) -> c_int {
    link_index(i).and_then(|i| st().sw.link(i)).is_some_and(|l| l.idle()) as c_int
}

/// Links in use (not disconnected).
#[no_mangle]
pub extern "C" fn sbx_axsw_in_use() -> c_int {
    st().sw.in_use() as c_int
}

/// The next event on any link: 0 none, 1 connected (we called), 2 connected
/// (they called), 11 closed by us, 12 by them, 13 refused, 14 timed out. The
/// link's number goes to `*link` (if not NULL).
///
/// # Safety
/// `link` is NULL or points to an int.
#[no_mangle]
pub unsafe extern "C" fn sbx_axsw_poll_event(link: *mut c_int) -> c_int {
    let Some((i, e)) = st().sw.poll_event() else { return 0 };
    if !link.is_null() {
        unsafe { *link = i as c_int };
    }
    match e {
        Event::Connected { incoming: false } => 1,
        Event::Connected { incoming: true } => 2,
        Event::Disconnected(Reason::Local) => 11,
        Event::Disconnected(Reason::Remote) => 12,
        Event::Disconnected(Reason::Refused) => 13,
        Event::Disconnected(Reason::Timeout) => 14,
    }
}

/// The other station of link `i` into `out` (NUL-terminated, "N0CALL-1");
/// returns its length, or 0 if disconnected.
///
/// # Safety
/// `out` points to `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_axsw_peer(i: c_int, out: *mut c_char, max: c_int) -> c_int {
    use core::fmt::Write;
    if out.is_null() || max < 2 {
        return 0;
    }
    let Some(l) = link_index(i).and_then(|i| st().sw.link(i)) else { return 0 };
    if l.state() == State::Disconnected {
        return 0;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, max as usize) };
    let mut w = aprs::ax25::SliceWriter::new(&mut o[..max as usize - 1]);
    let _ = write!(w, "{}", l.peer());
    let n = w.len;
    o[n] = 0;
    n as c_int
}

/// Time passing: call every 100 ms or so with the milliseconds since the
/// last call.
#[no_mangle]
pub extern "C" fn sbx_axsw_tick(dt_ms: c_int) {
    if dt_ms > 0 {
        st().sw.tick(dt_ms as u32);
    }
}

/// 1 if a link has a frame to send (poll `sbx_aprs_tx_pending`).
#[no_mangle]
pub extern "C" fn sbx_axsw_has_tx() -> c_int {
    let s = st();
    (!s.channel_busy && s.sw.has_tx()) as c_int
}
