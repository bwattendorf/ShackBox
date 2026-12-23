//! C interface for AX.25 connected mode (see `include/shackbox_ax25.h`): the
//! link under the packet terminal and the BBS.
//!
//! It shares the APRS modem: good frames from the demodulator are given to
//! the link as well as to the APRS parser, and the link's frames go out
//! through the same modulator when `sbx_aprs_tx_pending()` is polled and
//! the channel is not busy. Integers and pointers only; one task, never an
//! interrupt.

use aprs::ax25::{Addr, MAX_DIGIS};
use ax25link::{Config, Event, Link, Reason, State};
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};

struct Global(UnsafeCell<Inner>);
// One task only (module comment).
unsafe impl Sync for Global {}

struct Inner {
    link: Link,
    cfg: Config,
    channel_busy: bool,
    /// A frame went out since the BBS last asked (for its ID timer).
    tx_flag: bool,
}

static G: Global = Global(UnsafeCell::new(Inner {
    link: Link::new(ax25link::BLANK, Config::DEFAULT),
    cfg: Config::DEFAULT,
    channel_busy: false,
    tx_flag: false,
}));

fn st() -> &'static mut Inner {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

unsafe fn cstr<'a>(p: *const c_char) -> Option<&'a str> {
    if p.is_null() {
        return None;
    }
    unsafe { CStr::from_ptr(p) }.to_str().ok()
}

/// Used by the APRS receive path: a good frame (FCS removed).
pub(crate) fn on_rx_frame(frame: &[u8]) {
    st().link.rx_frame(frame);
}

/// Used by the APRS transmit path: the link's next frame, if there is one
/// and the channel is free.
pub(crate) fn take_frame(out: &mut [u8]) -> Option<usize> {
    let s = st();
    if s.channel_busy {
        return None;
    }
    let n = s.link.poll_tx(out);
    s.tx_flag |= n.is_some();
    n
}

#[cfg(test)]
pub(crate) fn set_busy_for_test(b: bool) {
    st().channel_busy = b;
}

/// Is the channel marked busy (squelch open)?
pub(crate) fn channel_busy() -> bool {
    st().channel_busy
}

/// The link, for the BBS glue.
pub(crate) fn link() -> &'static mut Link {
    &mut st().link
}

/// Did a link frame go out since the last call?
pub(crate) fn take_tx_flag() -> bool {
    core::mem::take(&mut st().tx_flag)
}

/// Our callsign, "W1BAW-1". Only while disconnected. 0 or -1.
///
/// # Safety
/// `call` is NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_ax25_set_call(call: *const c_char) -> c_int {
    match unsafe { cstr(call) }.and_then(Addr::parse) {
        Some(a) if st().link.set_call(a) => 0,
        _ => -1,
    }
}

/// Window (1..7), bytes per frame (1..256), retries, T1 and T3 in ms. Only
/// while disconnected. 0 or -1. 1200 baud wants a T1 of 4000 or more.
#[no_mangle]
pub extern "C" fn sbx_ax25_set_params(
    window: c_int,
    paclen: c_int,
    n2: c_int,
    t1_ms: c_int,
    t3_ms: c_int,
) -> c_int {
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
    let s = st();
    if s.link.set_config(cfg) {
        s.cfg = cfg;
        0
    } else {
        -1
    }
}

/// Modulo-128 sequence numbers (AX.25 2.2): 1 asks for them when calling
/// (SABME, falling back to SABM) and accepts them when called; 0 (default)
/// is version 2.0. Only while disconnected. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_ax25_set_extended(on: c_int) -> c_int {
    let s = st();
    let cfg = Config {
        extended: on != 0,
        ..s.cfg
    };
    if s.link.set_config(cfg) {
        s.cfg = cfg;
        0
    } else {
        -1
    }
}

/// 1 if the current link runs with modulo 128.
#[no_mangle]
pub extern "C" fn sbx_ax25_extended() -> c_int {
    st().link.is_extended() as c_int
}

/// XID parameter negotiation (AX.25 2.2): 1 sends an XID command once the
/// link is up (and answers one) to agree the window, I-field length, T1, N2
/// and whether SREJ is used; 0 (default) sends no XID and ignores one. Only
/// while disconnected. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_ax25_set_xid(on: c_int) -> c_int {
    let s = st();
    let cfg = Config {
        xid: on != 0,
        ..s.cfg
    };
    if s.link.set_config(cfg) {
        s.cfg = cfg;
        0
    } else {
        -1
    }
}

/// Selective reject (AX.25 2.2): 1 is willing to use SREJ (needs XID on and
/// a peer that also offers it); 0 (default) uses implicit reject only. Only
/// while disconnected. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_ax25_set_srej(on: c_int) -> c_int {
    let s = st();
    let cfg = Config {
        srej: on != 0,
        ..s.cfg
    };
    if s.link.set_config(cfg) {
        s.cfg = cfg;
        0
    } else {
        -1
    }
}

/// 1 if XID has agreed that the current link uses selective reject.
#[no_mangle]
pub extern "C" fn sbx_ax25_uses_srej() -> c_int {
    st().link.uses_srej() as c_int
}

/// Accept incoming connections (1) or not (0).
#[no_mangle]
pub extern "C" fn sbx_ax25_listen(on: c_int) {
    st().link.listen(on != 0);
}

/// Tell the link the channel is busy (squelch open / carrier heard): it
/// holds its frames until this is 0 again.
#[no_mangle]
pub extern "C" fn sbx_ax25_set_channel_busy(busy: c_int) {
    st().channel_busy = busy != 0;
}

/// Connect to `peer` ("N0CALL-1") through `path` ("WIDE1-1,WIDE2-1", or
/// NULL or "" for direct). 0, or -1 if a link exists or the input is bad.
///
/// # Safety
/// `peer` is NUL-terminated; `path` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_ax25_connect(peer: *const c_char, path: *const c_char) -> c_int {
    let Some(peer) = unsafe { cstr(peer) }.and_then(Addr::parse) else {
        return -1;
    };
    let mut digis = [Addr::default(); MAX_DIGIS];
    let mut n = 0;
    for part in unsafe { cstr(path) }
        .unwrap_or("")
        .split(',')
        .filter(|t| !t.is_empty())
    {
        if n == MAX_DIGIS {
            return -1;
        }
        match Addr::parse(part.trim()) {
            Some(a) => digis[n] = a,
            None => return -1,
        }
        n += 1;
    }
    if st().link.connect(peer, &digis[..n]) {
        0
    } else {
        -1
    }
}

/// End the link.
#[no_mangle]
pub extern "C" fn sbx_ax25_disconnect() {
    st().link.disconnect();
}

/// Queue bytes to send; returns how many were accepted (0 if not
/// connected).
///
/// # Safety
/// `data` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ax25_send(data: *const u8, n: c_int) -> c_int {
    if data.is_null() || n <= 0 {
        return 0;
    }
    let d = unsafe { core::slice::from_raw_parts(data, n as usize) };
    st().link.send(d) as c_int
}

/// Room for more bytes in `sbx_ax25_send`.
#[no_mangle]
pub extern "C" fn sbx_ax25_send_room() -> c_int {
    st().link.send_room() as c_int
}

/// Read received bytes, in order. Returns how many.
///
/// # Safety
/// `out` points to `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ax25_read(out: *mut u8, max: c_int) -> c_int {
    if out.is_null() || max <= 0 {
        return 0;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, max as usize) };
    st().link.read(o) as c_int
}

/// Bytes waiting to be read.
#[no_mangle]
pub extern "C" fn sbx_ax25_available() -> c_int {
    st().link.available() as c_int
}

/// 0 disconnected, 1 connecting, 2 connected, 3 disconnecting.
#[no_mangle]
pub extern "C" fn sbx_ax25_state() -> c_int {
    match st().link.state() {
        State::Disconnected => 0,
        State::Connecting => 1,
        State::Connected => 2,
        State::Disconnecting => 3,
    }
}

/// 1 when everything sent has been acknowledged.
#[no_mangle]
pub extern "C" fn sbx_ax25_idle() -> c_int {
    st().link.idle() as c_int
}

/// The next event: 0 none, 1 connected (we called), 2 connected (they
/// called), 11 disconnected by us, 12 by them, 13 refused, 14 timed out.
#[no_mangle]
pub extern "C" fn sbx_ax25_poll_event() -> c_int {
    match st().link.poll_event() {
        None => 0,
        Some(Event::Connected { incoming: false }) => 1,
        Some(Event::Connected { incoming: true }) => 2,
        Some(Event::Disconnected(Reason::Local)) => 11,
        Some(Event::Disconnected(Reason::Remote)) => 12,
        Some(Event::Disconnected(Reason::Refused)) => 13,
        Some(Event::Disconnected(Reason::Timeout)) => 14,
    }
}

/// The other station's call into `out` (NUL-terminated, "N0CALL-1");
/// returns its length, or 0 if disconnected.
///
/// # Safety
/// `out` points to `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ax25_peer(out: *mut c_char, max: c_int) -> c_int {
    use core::fmt::Write;
    if out.is_null() || max < 2 || st().link.state() == State::Disconnected {
        return 0;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, max as usize) };
    let mut w = aprs::ax25::SliceWriter::new(&mut o[..max as usize - 1]);
    let _ = write!(w, "{}", st().link.peer());
    let n = w.len;
    o[n] = 0;
    n as c_int
}

/// Time passing: call every 100 ms or so with the milliseconds since the
/// last call.
#[no_mangle]
pub extern "C" fn sbx_ax25_tick(dt_ms: c_int) {
    if dt_ms > 0 {
        st().link.tick(dt_ms as u32);
    }
}

/// 1 if the link has a frame to send (it goes out through the APRS modem:
/// poll `sbx_aprs_tx_pending`).
#[no_mangle]
pub extern "C" fn sbx_ax25_has_tx() -> c_int {
    let s = st();
    (!s.channel_busy && s.link.has_tx()) as c_int
}
