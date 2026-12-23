//! C interface for several AX.25 connected-mode links at once (see
//! `include/shackbox_axsw.h`), on `ax25link::switch::Switch`.
//!
//! Like the single link in `ax25_if.rs` it shares the APRS modem: good
//! frames go to the switch as well as the APRS parser, and its frames go out
//! through the same modulator when `sbx_aprs_tx_pending()` is polled. Use
//! the single link OR the switch for connections, not both: both would
//! answer the same SABM. Integers and pointers only; one task.
//!
//! **Memory the caller lends** (`work.rs`): the switch's four links (about
//! 26 KB) live in one work area the caller gives with `sbx_axsw_work_init`
//! while the switch is in use and takes back after `sbx_axsw_work_done`;
//! nothing of it sits in a static. With no area lent every call that needs
//! the links does nothing, writes nothing and gives its "none" value (-1
//! from the setters, `connect` and `state`; 0 from the rest), received
//! frames are not looked at and nothing is sent. `sbx_axsw_links` and the
//! work calls work either way.

use aprs::ax25::{Addr, MAX_DIGIS};
use ax25link::switch::Switch;
use ax25link::{Config, Event, Reason, State};
use core::ffi::{c_char, c_int, c_void, CStr};
use core::sync::atomic::{AtomicPtr, Ordering};

use crate::work;

/// Links in the switch.
pub const LINKS: usize = 4;

/// The work area's contents.
struct Inner {
    sw: Switch<LINKS>,
    channel_busy: bool,
    cfg: Config,
    /// A frame went out since the BBS last asked (for its ID timer).
    tx_flag: bool,
}

const TAG: u32 = 0x4158_5357; // "AXSW"

/// The lent work area (`sbx_axsw_work_init`), or null.
static WORK: AtomicPtr<c_void> = AtomicPtr::new(core::ptr::null_mut());

/// The switch, if a work area is lent. Not inlined: thirty-odd calls each
/// asking for it inline would cost code on the ARM.
#[inline(never)]
fn st() -> Option<&'static mut Inner> {
    // SAFETY: WORK is null or the area given to sbx_axsw_work_init, the
    // caller's until sbx_axsw_work_done (which clears WORK first); one task,
    // no re-entry (module comment), and no call keeps the reference past its
    // return or asks for a second one while it holds one.
    unsafe { work::get::<Inner>(WORK.load(Ordering::Acquire), TAG) }
}

/// Bytes of RAM the switch takes: the work area's size (lent while in use,
/// not static).
pub const RAM_BYTES: usize = work::size::<Inner>() as usize;
// Budget: the switch's work area stays under 32 KB.
const _: () = assert!(RAM_BYTES < 32 * 1024);

/// Bytes `sbx_axsw_work_init` needs (about 26 KB; any alignment: the state
/// starts at the first aligned address, which the size allows for).
#[no_mangle]
pub extern "C" fn sbx_axsw_work_size() -> u32 {
    work::size::<Inner>()
}

/// Lend `mem` (`len` bytes, the caller's until `sbx_axsw_work_done`) and
/// start the switch in it: four links disconnected, no callsign, not
/// listening, default parameters, channel free. 0; -1 `mem` NULL, -2 `len`
/// under `sbx_axsw_work_size()`, -3 an area is lent already (done it
/// first); refused, nothing is written and nothing changes.
///
/// # Safety
/// `mem` is NULL or `len` writable bytes nothing else uses until
/// `sbx_axsw_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_axsw_work_init(mem: *mut c_void, len: u32) -> c_int {
    if st().is_some() {
        return -3;
    }
    // SAFETY: the caller's memory, as promised; each field is written in
    // place (the links, 26 KB, never pass through the stack).
    let r = unsafe {
        work::place::<Inner>(mem, len, TAG, |p| {
            use core::ptr::addr_of_mut;
            Switch::init_at(addr_of_mut!((*p).sw));
            addr_of_mut!((*p).channel_busy).write(false);
            addr_of_mut!((*p).cfg).write(Config::DEFAULT);
            addr_of_mut!((*p).tx_flag).write(false);
        })
    };
    if r == 0 {
        WORK.store(mem, Ordering::Release);
    }
    r
}

/// Take the work area back: every call after this refuses (as with none
/// lent) until the next `sbx_axsw_work_init`; the caller may then free it.
/// Links still up are dropped without a word to the other station
/// (disconnect them and let the frames go out first). Nothing lent:
/// nothing.
#[no_mangle]
pub extern "C" fn sbx_axsw_work_done() {
    let mem = WORK.swap(core::ptr::null_mut(), Ordering::AcqRel);
    // SAFETY: mem is null or the area given to sbx_axsw_work_init, still the
    // caller's (they free it only after this call).
    unsafe { work::done::<Inner>(mem, TAG) };
}

unsafe fn cstr<'a>(p: *const c_char) -> Option<&'a str> {
    if p.is_null() {
        return None;
    }
    unsafe { CStr::from_ptr(p) }.to_str().ok()
}

/// Used by the APRS receive path: a good frame (FCS removed). Not looked at
/// with no area lent.
pub(crate) fn on_rx_frame(frame: &[u8]) {
    let Some(s) = st() else { return };
    s.sw.rx_frame(frame);
}

/// Used by the APRS transmit path: the next frame, if any and the channel is
/// free (none with no area lent).
pub(crate) fn take_frame(out: &mut [u8]) -> Option<usize> {
    let s = st()?;
    if s.channel_busy {
        return None;
    }
    let n = s.sw.poll_tx(out);
    s.tx_flag |= n.is_some();
    n
}

/// The switch's link `i`, for the BBS glue (none with no area lent).
pub(crate) fn link(i: usize) -> Option<&'static mut ax25link::Link> {
    st()?.sw.link_mut(i)
}

/// The next event on any link, with its number, for the BBS glue.
pub(crate) fn poll_event() -> Option<(usize, Event)> {
    st()?.sw.poll_event()
}

/// Did a frame go out since the last call?
pub(crate) fn take_tx_flag() -> bool {
    st().is_some_and(|s| core::mem::take(&mut s.tx_flag))
}

pub(crate) fn listen(on: bool) {
    let Some(s) = st() else { return };
    s.sw.listen(on);
}

fn link_index(i: c_int) -> Option<usize> {
    usize::try_from(i).ok().filter(|&i| i < LINKS)
}

/// Number of links.
#[no_mangle]
pub extern "C" fn sbx_axsw_links() -> c_int {
    LINKS as c_int
}

/// Set `cfg` on every link (only while all are disconnected); 0 or -1.
fn set_cfg(s: &mut Inner, cfg: Config) -> c_int {
    if s.sw.set_config(cfg) {
        s.cfg = cfg;
        0
    } else {
        -1
    }
}

/// Our callsign for every link, "W1BAW-1". Only while all are
/// disconnected. 0 or -1.
///
/// # Safety
/// `call` is NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_axsw_set_call(call: *const c_char) -> c_int {
    let Some(s) = st() else { return -1 };
    match unsafe { cstr(call) }.and_then(Addr::parse) {
        Some(a) if s.sw.set_call(a) => 0,
        _ => -1,
    }
}

/// Window (1..7), bytes per frame, retries, T1 and T3 in ms, for every link.
/// Only while all are disconnected. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_axsw_set_params(
    window: c_int,
    paclen: c_int,
    n2: c_int,
    t1_ms: c_int,
    t3_ms: c_int,
) -> c_int {
    let Some(s) = st() else { return -1 };
    let cfg = Config {
        window: window.clamp(1, 7) as u8,
        paclen: paclen.clamp(1, ax25link::MAX_PACLEN as c_int) as u16,
        n2: n2.clamp(1, 30) as u8,
        t1_ms: t1_ms.clamp(500, 60_000) as u32,
        t3_ms: t3_ms.clamp(5_000, 3_600_000) as u32,
        extended: s.cfg.extended,
        xid: s.cfg.xid,
        srej: s.cfg.srej,
    };
    set_cfg(s, cfg)
}

/// Modulo-128 sequence numbers (AX.25 2.2) on every link: 1 asks for them
/// when calling (falling back to SABM) and accepts them when called; 0
/// (default) is version 2.0. Only while all are disconnected. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_axsw_set_extended(on: c_int) -> c_int {
    let Some(s) = st() else { return -1 };
    let cfg = Config {
        extended: on != 0,
        ..s.cfg
    };
    set_cfg(s, cfg)
}

/// XID parameter negotiation (AX.25 2.2) on every link: 1 on, 0 (default)
/// off. Only while all are disconnected. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_axsw_set_xid(on: c_int) -> c_int {
    let Some(s) = st() else { return -1 };
    let cfg = Config {
        xid: on != 0,
        ..s.cfg
    };
    set_cfg(s, cfg)
}

/// Selective reject (AX.25 2.2) on every link: 1 willing, 0 (default) REJ
/// only. Needs XID on and a peer that offers it. Only while all are
/// disconnected. 0 or -1.
#[no_mangle]
pub extern "C" fn sbx_axsw_set_srej(on: c_int) -> c_int {
    let Some(s) = st() else { return -1 };
    let cfg = Config {
        srej: on != 0,
        ..s.cfg
    };
    set_cfg(s, cfg)
}

/// Accept incoming connections (1) or not (0).
#[no_mangle]
pub extern "C" fn sbx_axsw_listen(on: c_int) {
    let Some(s) = st() else { return };
    s.sw.listen(on != 0);
}

/// The channel is busy (squelch open): hold frames until this is 0 again.
#[no_mangle]
pub extern "C" fn sbx_axsw_set_channel_busy(busy: c_int) {
    let Some(s) = st() else { return };
    s.channel_busy = busy != 0;
}

/// Connect to `peer` through `path` ("WIDE1-1,WIDE2-1", or NULL or "" for
/// direct) on a free link. The link's number, or -1 (none free, we are
/// already linked to that station, or bad input).
///
/// # Safety
/// `peer` is NUL-terminated; `path` is NULL or NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_axsw_connect(peer: *const c_char, path: *const c_char) -> c_int {
    let Some(s) = st() else { return -1 };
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
    match s.sw.connect(peer, &digis[..n]) {
        Some(i) => i as c_int,
        None => -1,
    }
}

/// End link `i`.
#[no_mangle]
pub extern "C" fn sbx_axsw_disconnect(i: c_int) {
    let Some(s) = st() else { return };
    if let Some(l) = link_index(i).and_then(|i| s.sw.link_mut(i)) {
        l.disconnect();
    }
}

/// Queue bytes on link `i`; returns how many were accepted.
///
/// # Safety
/// `data` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_axsw_send(i: c_int, data: *const u8, n: c_int) -> c_int {
    let Some(s) = st() else { return 0 };
    if data.is_null() || n <= 0 {
        return 0;
    }
    let d = unsafe { core::slice::from_raw_parts(data, n as usize) };
    link_index(i)
        .and_then(|i| s.sw.link_mut(i))
        .map_or(0, |l| l.send(d) as c_int)
}

/// Room for more bytes on link `i`.
#[no_mangle]
pub extern "C" fn sbx_axsw_send_room(i: c_int) -> c_int {
    let Some(s) = st() else { return 0 };
    link_index(i)
        .and_then(|i| s.sw.link(i))
        .map_or(0, |l| l.send_room() as c_int)
}

/// Read bytes received on link `i`, in order. Returns how many.
///
/// # Safety
/// `out` points to `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_axsw_read(i: c_int, out: *mut u8, max: c_int) -> c_int {
    let Some(s) = st() else { return 0 };
    if out.is_null() || max <= 0 {
        return 0;
    }
    let o = unsafe { core::slice::from_raw_parts_mut(out, max as usize) };
    link_index(i)
        .and_then(|i| s.sw.link_mut(i))
        .map_or(0, |l| l.read(o) as c_int)
}

/// Bytes waiting on link `i`.
#[no_mangle]
pub extern "C" fn sbx_axsw_available(i: c_int) -> c_int {
    let Some(s) = st() else { return 0 };
    link_index(i)
        .and_then(|i| s.sw.link(i))
        .map_or(0, |l| l.available() as c_int)
}

/// 0 disconnected, 1 connecting, 2 connected, 3 disconnecting (-1 for a bad
/// link number or no area lent).
#[no_mangle]
pub extern "C" fn sbx_axsw_state(i: c_int) -> c_int {
    let Some(s) = st() else { return -1 };
    match link_index(i).and_then(|i| s.sw.link(i)).map(|l| l.state()) {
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
    let Some(s) = st() else { return 0 };
    link_index(i)
        .and_then(|i| s.sw.link(i))
        .is_some_and(|l| l.idle()) as c_int
}

/// Links in use (not disconnected).
#[no_mangle]
pub extern "C" fn sbx_axsw_in_use() -> c_int {
    let Some(s) = st() else { return 0 };
    s.sw.in_use() as c_int
}

/// The next event on any link: 0 none, 1 connected (we called), 2 connected
/// (they called), 11 closed by us, 12 by them, 13 refused, 14 timed out. The
/// link's number goes to `*link` (if not NULL).
///
/// # Safety
/// `link` is NULL or points to an int.
#[no_mangle]
pub unsafe extern "C" fn sbx_axsw_poll_event(link: *mut c_int) -> c_int {
    let Some(s) = st() else { return 0 };
    let Some((i, e)) = s.sw.poll_event() else {
        return 0;
    };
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
    let Some(s) = st() else { return 0 };
    use core::fmt::Write;
    if out.is_null() || max < 2 {
        return 0;
    }
    let Some(l) = link_index(i).and_then(|i| s.sw.link(i)) else {
        return 0;
    };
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
    let Some(s) = st() else { return };
    if dt_ms > 0 {
        s.sw.tick(dt_ms as u32);
    }
}

/// 1 if a link has a frame to send (poll `sbx_aprs_tx_pending`).
#[no_mangle]
pub extern "C" fn sbx_axsw_has_tx() -> c_int {
    let Some(s) = st() else { return 0 };
    (!s.channel_busy && s.sw.has_tx()) as c_int
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;

    /// The lent area is one per program: tests that lend or take it back
    /// run one at a time.
    static LOCK: Mutex<()> = Mutex::new(());

    /// Every call that needs the links, with no area lent: nothing done,
    /// nothing written, the "none" values.
    fn refuses_everything() {
        let mut out = [0x55 as c_char; 16];
        let mut buf = [0x55u8; 16];
        let mut which: c_int = 77;
        unsafe {
            assert_eq!(sbx_axsw_set_call(c"W1BAW-1".as_ptr()), -1);
            assert_eq!(sbx_axsw_connect(c"N0CALL".as_ptr(), core::ptr::null()), -1);
            assert_eq!(sbx_axsw_send(0, b"x".as_ptr(), 1), 0);
            assert_eq!(sbx_axsw_read(0, buf.as_mut_ptr(), 16), 0);
            assert_eq!(sbx_axsw_peer(0, out.as_mut_ptr(), 16), 0);
            assert_eq!(sbx_axsw_poll_event(&mut which), 0);
        }
        assert_eq!(sbx_axsw_set_params(4, 128, 10, 3000, 180_000), -1);
        assert_eq!(sbx_axsw_set_extended(1), -1);
        assert_eq!(sbx_axsw_set_xid(1), -1);
        assert_eq!(sbx_axsw_set_srej(1), -1);
        sbx_axsw_listen(1);
        sbx_axsw_set_channel_busy(1);
        sbx_axsw_disconnect(0);
        sbx_axsw_tick(100);
        for i in 0..LINKS as c_int {
            assert_eq!(sbx_axsw_state(i), -1);
            assert_eq!(sbx_axsw_send_room(i), 0);
            assert_eq!(sbx_axsw_available(i), 0);
            assert_eq!(sbx_axsw_idle(i), 0);
        }
        assert_eq!(sbx_axsw_in_use(), 0);
        assert_eq!(sbx_axsw_has_tx(), 0);
        assert!(
            out.iter().all(|&c| c == 0x55) && buf.iter().all(|&b| b == 0x55) && which == 77,
            "an output written with no work area"
        );
        // The glue the APRS modem and the BBS call: nothing in, nothing out.
        on_rx_frame(&[0x96; 20]);
        let mut frame = [0u8; 400];
        assert_eq!(take_frame(&mut frame), None);
        assert!(link(0).is_none());
        assert!(poll_event().is_none());
        assert!(!take_tx_flag());
        listen(true);
        // What needs no state works either way.
        assert_eq!(sbx_axsw_links(), LINKS as c_int);
        assert_eq!(sbx_axsw_work_size() as usize, RAM_BYTES);
    }

    #[test]
    fn no_work_area_every_call_refuses() {
        let _k = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        sbx_axsw_work_done();
        refuses_everything();
    }

    #[test]
    fn lent_works_and_done_refuses_again() {
        let _k = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        sbx_axsw_work_done();
        let n = sbx_axsw_work_size() as usize;
        assert!(n > core::mem::size_of::<Switch<LINKS>>());
        let mut mem = vec![0u8; n + 1];
        assert_eq!(
            unsafe { sbx_axsw_work_init(core::ptr::null_mut(), n as u32) },
            -1
        );
        assert_eq!(
            unsafe { sbx_axsw_work_init(mem.as_mut_ptr().cast(), n as u32 - 1) },
            -2
        );
        refuses_everything();
        // Any alignment: an odd address works.
        let p = mem[1..].as_mut_ptr().cast::<c_void>();
        assert_eq!(unsafe { sbx_axsw_work_init(p, n as u32) }, 0);
        let mut other = vec![0u8; n];
        assert_eq!(
            unsafe { sbx_axsw_work_init(other.as_mut_ptr().cast(), n as u32) },
            -3
        );
        // Works: a call set, a connect queued and its SABM sent.
        assert_eq!(unsafe { sbx_axsw_set_call(c"W1BAW-1".as_ptr()) }, 0);
        assert_eq!(sbx_axsw_set_xid(1), 0);
        let l = unsafe { sbx_axsw_connect(c"N0CALL".as_ptr(), core::ptr::null()) };
        assert!((0..LINKS as c_int).contains(&l));
        assert_eq!(sbx_axsw_state(l), 1);
        assert_eq!(sbx_axsw_in_use(), 1);
        assert_eq!(sbx_axsw_has_tx(), 1);
        let mut frame = [0u8; 400];
        assert!(take_frame(&mut frame).is_some());
        assert!(take_tx_flag());
        sbx_axsw_work_done();
        // The memory is the caller's again: spoil it; nothing reads it.
        mem.fill(0xEE);
        refuses_everything();
        sbx_axsw_work_done(); // twice: nothing
                              // A fresh area starts from the defaults (no call, nothing linked).
        assert_eq!(
            unsafe { sbx_axsw_work_init(other.as_mut_ptr().cast(), n as u32) },
            0
        );
        assert_eq!(sbx_axsw_in_use(), 0);
        assert_eq!(
            (0..LINKS as c_int)
                .map(|i| sbx_axsw_state(i))
                .collect::<Vec<_>>(),
            vec![0; LINKS]
        );
        assert_eq!(sbx_axsw_has_tx(), 0);
        assert!(!take_tx_flag());
        sbx_axsw_work_done();
    }

    #[test]
    fn every_call_that_uses_the_state_checks_for_it_first() {
        // Source: each exported function that reaches the state does so
        // through the let-else as its first statement, and nothing reaches
        // it another way.
        let src = include_str!("axsw_if.rs");
        let code = src.split("#[cfg(test)]").next().unwrap_or("");
        let mut checked = 0;
        for f in code.split("extern \"C\" fn ").skip(1) {
            let name = f.split('(').next().unwrap_or("");
            if name.starts_with("sbx_axsw_work_") {
                continue; // lending itself
            }
            let body = &f[f.find("{\n").map_or(0, |i| i + 2)..];
            let body = &body[..body.find("\n}\n").unwrap_or(body.len())];
            let uses = body.matches("st()").count();
            if uses > 0 {
                assert_eq!(uses, 1, "{name}: the state asked for more than once");
                let first = body.trim_start();
                assert!(
                    first.starts_with("let Some(s) = st() else"),
                    "{name}: the state used without the check first"
                );
                checked += 1;
            }
            assert!(
                !body.contains("WORK.load"),
                "{name}: the area reached around st()"
            );
        }
        assert!(checked >= 20, "only {checked} functions checked");
    }
}
