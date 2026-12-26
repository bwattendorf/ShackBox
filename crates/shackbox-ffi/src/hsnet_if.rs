//! C interface for the P25 and NXDN reflector-network links (see
//! `include/shackbox_hsnet.h` and the `hsnet` crate's `p25` and `nxdn`
//! modules). It wraps the two session state machines so the firmware's
//! `p25net.c` and `nxdn.rs`/`nxdnnet.c` link code is a thin shim: the
//! firmware owns the one UDP socket on the Wi-Fi chip and a millisecond
//! clock, sends whatever `*_step` returns, and hands each datagram that
//! arrives to `*_on_packet`.
//!
//! This is **framing and link state only**. Nothing here opens a socket,
//! reads the clock, keys a radio or touches the transmit path. A relayed
//! P25 frame's IMBE parameter bits are handed out (the record layout is
//! published, see `hsnet::p25`); where an NXDN frame's AMBE+2 bits are is
//! not published, so none come out of it (`hsnet::nxdn::LAYOUT`). Nothing
//! is decoded to sound here. Integers and pointers only (no float by
//! value); one task, never from an interrupt.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use core::mem::MaybeUninit;

use hsnet::link::{State, Timers, Why};
use hsnet::voice::{Voice, VOICE_BYTES, VOICE_FRAMES};
use hsnet::{nxdn, p25, CallError};

// --- what an incoming datagram was (SbxHsnEvent.kind) ---
/// Nothing we recognise.
pub const SBX_HSN_JUNK: c_int = 0;
/// The reflector accepted our poll (echoed our login).
pub const SBX_HSN_ACCEPT: c_int = 1;
/// A relayed voice/data frame.
pub const SBX_HSN_DATA: c_int = 2;

// --- link state (sbx_*_state), the same numbering hs_net.c uses ---
/// Not wanted / off.
pub const SBX_HSN_OFF: c_int = 0;
/// Wanted; connecting, retrying or waiting on the network.
pub const SBX_HSN_LINKING: c_int = 1;
/// Linked.
pub const SBX_HSN_UP: c_int = 2;
/// A failure; waiting for the backoff before trying again.
pub const SBX_HSN_WAITING: c_int = 3;
/// Given up after too many failures (asks the caller to retry).
pub const SBX_HSN_GAVEUP: c_int = 4;

// --- why the link last failed (sbx_*_why) ---
/// No failure yet.
pub const SBX_HSN_WHY_NONE: c_int = 0;
/// The reflector never accepted the poll.
pub const SBX_HSN_WHY_NO_ANSWER: c_int = 1;
/// The reflector accepted us but then went silent.
pub const SBX_HSN_WHY_SILENT: c_int = 2;
/// The reflector refused the poll.
pub const SBX_HSN_WHY_REFUSED: c_int = 3;

/// What `*_on_packet` read from one datagram (C: `struct sbx_hsn_event`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxHsnEvent {
    /// One of `SBX_HSN_JUNK`, `SBX_HSN_ACCEPT`, `SBX_HSN_DATA`.
    pub kind: c_int,
    /// Talker's source id (NXDN id, or the P25 unit id from an LDU1 record);
    /// 0 when the frame carried none.
    pub source: u32,
    /// Destination talk group (NXDN; P25 only in the one record of a
    /// superframe that has it); 0 none in this frame.
    pub dest: u32,
    /// 1 for a group call, 0 otherwise (always 0 for P25).
    pub group: c_int,
    /// 1 if this frame ends the stream.
    pub end: c_int,
    /// The call is encrypted: 1 yes, 0 no, -1 this frame does not say.
    pub crypt: c_int,
    /// P25: the voice record's place in the superframe, 0..=17; -1 none.
    pub slot: c_int,
    /// Voice frames in `voice`, 0..=4.
    pub voice_n: u8,
    /// Bits in each: 88 IMBE or 49 AMBE+2, both without error correction,
    /// 72 AMBE+2 with it; the first bit on top of byte 0.
    pub voice_bits: u8,
    /// The frames.
    pub voice: [[u8; VOICE_BYTES]; VOICE_FRAMES],
}

impl SbxHsnEvent {
    fn put_voice(&mut self, v: &Voice) {
        self.voice_n = v.n;
        self.voice_bits = v.bits;
        self.voice = v.frame;
    }
}

/// An NXDN voice layout (C: `struct sbx_nxdn_layout`, `hsnet::nxdn::Layout`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxNxdnLayout {
    /// Voice frames in a datagram, 1..=4.
    pub frames: u8,
    /// Bits in each: 49 or 72.
    pub bits: u8,
    /// Not 0: bits taken from a byte's bottom one up.
    pub lsb_first: u8,
    /// The byte that says whether there is voice.
    pub flag_at: u8,
    /// Its bits that say so.
    pub flag_mask: u8,
    /// What they are when there is.
    pub flag_value: u8,
    /// Each frame's first bit, from the start of the datagram.
    pub first_bit: [u16; VOICE_FRAMES],
}

/// Link counters for a status line (C: `struct sbx_hsn_counters`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxHsnCounters {
    /// Connects accepted.
    pub connects: u32,
    /// Keep-alive polls sent.
    pub keepalives: u32,
    /// Links lost or refused.
    pub losses: u32,
}

/// A lazily initialised task-local slot (the idiom the other modes use).
struct Slot<T> {
    inner: UnsafeCell<MaybeUninit<T>>,
    set: UnsafeCell<bool>,
}
// One task only; never from an interrupt.
unsafe impl<T> Sync for Slot<T> {}

impl<T> Slot<T> {
    const fn new() -> Self {
        Slot {
            inner: UnsafeCell::new(MaybeUninit::uninit()),
            set: UnsafeCell::new(false),
        }
    }
}

static P25: Slot<p25::Session> = Slot::new();
static NXDN: Slot<nxdn::Session> = Slot::new();
/// The NXDN voice layout in use, when it is not `nxdn::LAYOUT`.
static NXDN_LAYOUT: Slot<Option<nxdn::Layout>> = Slot::new();

fn nxdn_layout() -> Option<nxdn::Layout> {
    // SAFETY: single task, no re-entry.
    unsafe {
        if *NXDN_LAYOUT.set.get() {
            *(*NXDN_LAYOUT.inner.get()).assume_init_ref()
        } else {
            nxdn::LAYOUT
        }
    }
}

fn p25_put(v: p25::Session) {
    // SAFETY: single task, no re-entry.
    unsafe {
        (*P25.inner.get()).write(v);
        *P25.set.get() = true;
    }
}
fn p25_mut() -> Option<&'static mut p25::Session> {
    // SAFETY: single task, no re-entry.
    unsafe {
        if *P25.set.get() {
            Some((*P25.inner.get()).assume_init_mut())
        } else {
            None
        }
    }
}
fn nxdn_put(v: nxdn::Session) {
    // SAFETY: single task, no re-entry.
    unsafe {
        (*NXDN.inner.get()).write(v);
        *NXDN.set.get() = true;
    }
}
fn nxdn_mut() -> Option<&'static mut nxdn::Session> {
    // SAFETY: single task, no re-entry.
    unsafe {
        if *NXDN.set.get() {
            Some((*NXDN.inner.get()).assume_init_mut())
        } else {
            None
        }
    }
}

/// `call` as a Rust `&str`, or `None` if the pointer is null or not UTF-8.
fn call_str<'a>(call: *const c_char) -> Option<&'a str> {
    if call.is_null() {
        return None;
    }
    // SAFETY: the caller passes a NUL-terminated C string it owns.
    unsafe { CStr::from_ptr(call) }.to_str().ok()
}

fn err_code(e: CallError) -> c_int {
    match e {
        CallError::Empty => -1,
        CallError::TooLong => -2,
        CallError::BadChar => -3,
    }
}

fn state_code(s: State) -> c_int {
    match s {
        State::Off => SBX_HSN_OFF,
        State::NoNet | State::Connecting => SBX_HSN_LINKING,
        State::Up => SBX_HSN_UP,
        State::Waiting => SBX_HSN_WAITING,
        State::GaveUp => SBX_HSN_GAVEUP,
    }
}

fn why_code(w: Why) -> c_int {
    match w {
        Why::None => SBX_HSN_WHY_NONE,
        Why::NoAnswer => SBX_HSN_WHY_NO_ANSWER,
        Why::Silent => SBX_HSN_WHY_SILENT,
        Why::Refused => SBX_HSN_WHY_REFUSED,
    }
}

/// Copy a built packet into the caller's buffer, returning the length
/// written, or 0 if it does not fit (never a partial packet on the wire).
fn emit(src: &[u8], n: usize, out: *mut u8, cap: c_int) -> c_int {
    if out.is_null() || cap < 0 || n == 0 || n > cap as usize || n > src.len() {
        return 0;
    }
    // SAFETY: n <= cap and n <= src.len(), both checked above.
    unsafe {
        core::ptr::copy_nonoverlapping(src.as_ptr(), out, n);
    }
    n as c_int
}

/// `p`, `n` as a byte slice, or empty if the pointer is null or the length
/// is negative.
fn as_slice<'a>(p: *const u8, n: c_int) -> &'a [u8] {
    if p.is_null() || n <= 0 {
        return &[];
    }
    // SAFETY: the caller owns `n` readable bytes at `p`.
    unsafe { core::slice::from_raw_parts(p, n as usize) }
}

// ===================================================================== P25

/// Start (or restart) the P25 reflector session with our callsign. Off until
/// `sbx_p25_want(1)`. Returns 0, or a negative `CallError` code for a bad
/// callsign (the session is left unchanged on an error).
///
/// # Safety
/// `call` is a NUL-terminated C string the caller owns, or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25_start(call: *const c_char) -> c_int {
    let Some(c) = call_str(call) else {
        return -1;
    };
    match p25::Session::new(c, Timers::reflector_defaults()) {
        Ok(s) => {
            p25_put(s);
            0
        }
        Err(e) => err_code(e),
    }
}

/// Ask the P25 link on (`on != 0`) or off.
#[no_mangle]
pub extern "C" fn sbx_p25_want(on: c_int) {
    if let Some(s) = p25_mut() {
        s.want(on != 0);
    }
}

/// Advance the P25 link one tick. `net != 0` while the socket can reach the
/// reflector. Writes any packet to send into `out` (up to `cap` bytes) and
/// returns its length, 0 for nothing this tick.
///
/// # Safety
/// `out` points to at least `cap` writable bytes, or is null.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25_step(now: u32, net: c_int, out: *mut u8, cap: c_int) -> c_int {
    let Some(s) = p25_mut() else {
        return 0;
    };
    let mut buf = [0u8; p25::POLL_LEN];
    let n = s.step(now, net != 0, &mut buf);
    emit(&buf, n, out, cap)
}

/// Feed one datagram from the P25 reflector. Fills `ev` (if not null) with
/// what it was and returns the same kind code.
///
/// # Safety
/// `p` points to `n` readable bytes (or is null); `ev` is writable or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25_on_packet(
    now: u32,
    p: *const u8,
    n: c_int,
    ev: *mut SbxHsnEvent,
) -> c_int {
    let Some(s) = p25_mut() else {
        return SBX_HSN_JUNK;
    };
    let packet = as_slice(p, n);
    let what = s.on_packet(now, packet);
    let mut out = SbxHsnEvent {
        crypt: -1,
        slot: -1,
        ..SbxHsnEvent::default()
    };
    out.kind = match what {
        p25::Incoming::Accept => SBX_HSN_ACCEPT,
        p25::Incoming::Data { end, source_id } => {
            out.end = c_int::from(end);
            out.source = source_id.unwrap_or(0);
            if let Some(r) = p25::record(packet) {
                out.slot = c_int::from(r.slot);
                out.dest = r.talkgroup.map_or(0, u32::from);
                out.crypt = r.encrypted.map_or(-1, c_int::from);
                out.put_voice(&r.voice);
            }
            SBX_HSN_DATA
        }
        p25::Incoming::Junk => SBX_HSN_JUNK,
    };
    if !ev.is_null() {
        // SAFETY: ev is non-null and writable (the caller's struct).
        unsafe { *ev = out };
    }
    out.kind
}

/// 1 when the P25 records we build are shown to be right on a real
/// reflector, 0 while they are not: nothing is then sent to one.
#[no_mangle]
pub extern "C" fn sbx_p25_send_proven() -> c_int {
    c_int::from(p25::SEND_PROVEN)
}

/// Build a P25 datagram into `out` (`cap` bytes): `slot` 0..=17 the voice
/// record of that place in the superframe, with the 11 bytes `voice`; -1 the
/// start record; anything else the end of the stream. Its length, 0 when it
/// can not be made.
///
/// # Safety
/// `voice` points to 11 readable bytes (or is null, for the start and the
/// end); `out` points to at least `cap` writable bytes, or is null.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25_build(
    slot: c_int,
    voice: *const u8,
    source: u32,
    tg: u32,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    let mut buf = [0u8; p25::RECORD_MAX];
    let n = match slot {
        0..=17 => {
            let Some(v) = as_slice(voice, VOICE_BYTES as c_int).first_chunk::<VOICE_BYTES>() else {
                return 0;
            };
            p25::build(slot as u8, v, source & 0xFF_FFFF, tg as u16, &mut buf)
        }
        -1 => {
            for (b, s) in buf.iter_mut().zip(p25::START) {
                *b = s;
            }
            p25::START.len()
        }
        _ => {
            buf = [0; p25::RECORD_MAX];
            if let Some(b) = buf.first_mut() {
                *b = p25::STREAM_END;
            }
            1
        }
    };
    emit(&buf, n, out, cap)
}

/// The P25 link state (`SBX_HSN_*`).
#[no_mangle]
pub extern "C" fn sbx_p25_state() -> c_int {
    p25_mut().map_or(SBX_HSN_OFF, |s| state_code(s.link().state()))
}

/// Why the P25 link last failed (`SBX_HSN_WHY_*`).
#[no_mangle]
pub extern "C" fn sbx_p25_why() -> c_int {
    p25_mut().map_or(SBX_HSN_WHY_NONE, |s| why_code(s.link().why()))
}

/// Fill the P25 link counters (if `out` is not null).
///
/// # Safety
/// `out` is writable or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25_counters(out: *mut SbxHsnCounters) {
    if out.is_null() {
        return;
    }
    let c = p25_mut().map_or(SbxHsnCounters::default(), |s| {
        let l = s.link();
        SbxHsnCounters {
            connects: l.connects,
            keepalives: l.keepalives,
            losses: l.losses,
        }
    });
    // SAFETY: out is non-null and writable.
    unsafe { *out = c };
}

// ==================================================================== NXDN

/// Start (or restart) the NXDN reflector session with our callsign and the
/// talk group to poll with. Off until `sbx_nxdn_want(1)`. Returns 0, or a
/// negative `CallError` code for a bad callsign.
///
/// # Safety
/// `call` is a NUL-terminated C string the caller owns, or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_nxdn_start(call: *const c_char, tg: u16) -> c_int {
    let Some(c) = call_str(call) else {
        return -1;
    };
    match nxdn::Session::new(c, tg, Timers::reflector_defaults()) {
        Ok(s) => {
            nxdn_put(s);
            0
        }
        Err(e) => err_code(e),
    }
}

/// Ask the NXDN link on (`on != 0`) or off.
#[no_mangle]
pub extern "C" fn sbx_nxdn_want(on: c_int) {
    if let Some(s) = nxdn_mut() {
        s.want(on != 0);
    }
}

/// The talk group the NXDN session polls with.
#[no_mangle]
pub extern "C" fn sbx_nxdn_talkgroup() -> u32 {
    nxdn_mut().map_or(0, |s| u32::from(s.talkgroup()))
}

/// Advance the NXDN link one tick (see `sbx_p25_step`).
///
/// # Safety
/// `out` points to at least `cap` writable bytes, or is null.
#[no_mangle]
pub unsafe extern "C" fn sbx_nxdn_step(now: u32, net: c_int, out: *mut u8, cap: c_int) -> c_int {
    let Some(s) = nxdn_mut() else {
        return 0;
    };
    let mut buf = [0u8; nxdn::POLL_LEN];
    let n = s.step(now, net != 0, &mut buf);
    emit(&buf, n, out, cap)
}

/// Feed one datagram from the NXDN reflector (see `sbx_p25_on_packet`).
///
/// # Safety
/// `p` points to `n` readable bytes (or is null); `ev` is writable or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_nxdn_on_packet(
    now: u32,
    p: *const u8,
    n: c_int,
    ev: *mut SbxHsnEvent,
) -> c_int {
    let Some(s) = nxdn_mut() else {
        return SBX_HSN_JUNK;
    };
    let packet = as_slice(p, n);
    let what = s.on_packet(now, packet);
    let mut out = SbxHsnEvent {
        crypt: -1,
        slot: -1,
        ..SbxHsnEvent::default()
    };
    out.kind = match what {
        nxdn::Incoming::Accept => SBX_HSN_ACCEPT,
        nxdn::Incoming::Data {
            source,
            dest,
            group,
            end,
        } => {
            out.source = u32::from(source);
            out.dest = u32::from(dest);
            out.group = c_int::from(group);
            out.end = c_int::from(end);
            if let Some(v) = nxdn_layout().and_then(|l| l.voice(packet)) {
                out.put_voice(&v);
            }
            SBX_HSN_DATA
        }
        nxdn::Incoming::Junk => SBX_HSN_JUNK,
    };
    if !ev.is_null() {
        // SAFETY: ev is non-null and writable.
        unsafe { *ev = out };
    }
    out.kind
}

/// 1 when it is known where the voice is in an NXDN reflector's frames
/// (`hsnet::nxdn::LAYOUT`, or `sbx_nxdn_set_layout`), else 0: no voice.
#[no_mangle]
pub extern "C" fn sbx_nxdn_voice_known() -> c_int {
    c_int::from(nxdn_layout().is_some_and(|l| l.valid()))
}

/// Use another layout (a capture's, to try it, or a made-up one in the
/// tests); null: the built-in one again. 0, or -1 for one that can not be
/// (the one in use stays).
///
/// # Safety
/// `l` points to a readable layout, or is null.
#[no_mangle]
pub unsafe extern "C" fn sbx_nxdn_set_layout(l: *const SbxNxdnLayout) -> c_int {
    // SAFETY: l is null or readable (the caller's struct).
    let new = match unsafe { l.as_ref() } {
        None => nxdn::LAYOUT,
        Some(l) => {
            let v = nxdn::Layout {
                frames: l.frames,
                bits: l.bits,
                lsb_first: l.lsb_first != 0,
                first_bit: l.first_bit,
                flag_at: l.flag_at,
                flag_mask: l.flag_mask,
                flag_value: l.flag_value,
            };
            if !v.valid() {
                return -1;
            }
            Some(v)
        }
    };
    // SAFETY: single task, no re-entry.
    unsafe {
        (*NXDN_LAYOUT.inner.get()).write(new);
        *NXDN_LAYOUT.set.get() = true;
    }
    0
}

/// The NXDN link state (`SBX_HSN_*`).
#[no_mangle]
pub extern "C" fn sbx_nxdn_state() -> c_int {
    nxdn_mut().map_or(SBX_HSN_OFF, |s| state_code(s.link().state()))
}

/// Why the NXDN link last failed (`SBX_HSN_WHY_*`).
#[no_mangle]
pub extern "C" fn sbx_nxdn_why() -> c_int {
    nxdn_mut().map_or(SBX_HSN_WHY_NONE, |s| why_code(s.link().why()))
}

/// Fill the NXDN link counters (if `out` is not null).
///
/// # Safety
/// `out` is writable or null.
#[no_mangle]
pub unsafe extern "C" fn sbx_nxdn_counters(out: *mut SbxHsnCounters) {
    if out.is_null() {
        return;
    }
    let c = nxdn_mut().map_or(SbxHsnCounters::default(), |s| {
        let l = s.link();
        SbxHsnCounters {
            connects: l.connects,
            keepalives: l.keepalives,
            losses: l.losses,
        }
    });
    // SAFETY: out is non-null and writable.
    unsafe { *out = c };
}

#[cfg(test)]
mod tests {
    use super::*;

    // These tests touch the module's two statics, so they run under the
    // crate-wide SHARED lock like the other stateful interfaces.
    fn poll_echo_p25(call: &str) -> ([u8; p25::POLL_LEN], usize) {
        let mut f = [0u8; 10];
        hsnet::call10(call, &mut f).unwrap();
        let mut e = [0u8; p25::POLL_LEN];
        p25::poll_packet(&mut e, &f);
        (e, p25::POLL_LEN)
    }

    #[test]
    fn p25_full_link_round_trip() {
        let _g = crate::SHARED.lock().unwrap();
        let call = b"K1ABC\0";
        assert_eq!(unsafe { sbx_p25_start(call.as_ptr() as *const c_char) }, 0);
        assert_eq!(sbx_p25_state(), SBX_HSN_OFF);
        sbx_p25_want(1);
        // First tick sends the poll.
        let mut out = [0u8; 32];
        let n = unsafe { sbx_p25_step(0, 1, out.as_mut_ptr(), out.len() as c_int) };
        assert_eq!(n as usize, p25::POLL_LEN);
        assert_eq!(out[0], p25::POLL);
        assert_eq!(sbx_p25_state(), SBX_HSN_LINKING);
        // Reflector accepts (echoes our poll).
        let (echo, en) = poll_echo_p25("K1ABC");
        let mut ev = SbxHsnEvent::default();
        let k = unsafe { sbx_p25_on_packet(100, echo.as_ptr(), en as c_int, &mut ev) };
        assert_eq!(k, SBX_HSN_ACCEPT);
        assert_eq!(ev.kind, SBX_HSN_ACCEPT);
        assert_eq!(sbx_p25_state(), SBX_HSN_UP);
        // An LDU1 data frame reports the unit id and keeps the link alive.
        let ldu1 = [0x66u8, 0x00, 0x12, 0x34, 0xAA];
        let k = unsafe { sbx_p25_on_packet(200, ldu1.as_ptr(), ldu1.len() as c_int, &mut ev) };
        assert_eq!(k, SBX_HSN_DATA);
        assert_eq!(ev.source, 0x001234);
        assert_eq!(ev.dest, 0);
        assert_eq!(ev.end, 0);
        // A stream-end frame.
        let endf = [0x80u8, 0, 0];
        unsafe { sbx_p25_on_packet(300, endf.as_ptr(), endf.len() as c_int, &mut ev) };
        assert_eq!(ev.end, 1);
        // Counters.
        let mut c = SbxHsnCounters::default();
        unsafe { sbx_p25_counters(&mut c) };
        assert_eq!(c.connects, 1);
        // Unlink on want(0).
        sbx_p25_want(0);
        let n = unsafe { sbx_p25_step(400, 1, out.as_mut_ptr(), out.len() as c_int) };
        assert_eq!(n, 1);
        assert_eq!(out[0], p25::UNLINK);
        assert_eq!(sbx_p25_state(), SBX_HSN_OFF);
    }

    #[test]
    fn nxdn_full_link_round_trip() {
        let _g = crate::SHARED.lock().unwrap();
        let call = b"K1ABC\0";
        assert_eq!(
            unsafe { sbx_nxdn_start(call.as_ptr() as *const c_char, 65000) },
            0
        );
        assert_eq!(sbx_nxdn_talkgroup(), 65000);
        sbx_nxdn_want(1);
        let mut out = [0u8; 32];
        let n = unsafe { sbx_nxdn_step(0, 1, out.as_mut_ptr(), out.len() as c_int) };
        assert_eq!(n as usize, nxdn::POLL_LEN);
        assert_eq!(&out[0..5], nxdn::POLL);
        // Accept: an NXDNP echo of our call and talk group.
        let mut f = [0u8; 10];
        hsnet::call10("K1ABC", &mut f).unwrap();
        let mut echo = [0u8; nxdn::POLL_LEN];
        nxdn::poll_packet(&mut echo, &f, 65000);
        let mut ev = SbxHsnEvent::default();
        let k = unsafe { sbx_nxdn_on_packet(100, echo.as_ptr(), echo.len() as c_int, &mut ev) };
        assert_eq!(k, SBX_HSN_ACCEPT);
        assert_eq!(sbx_nxdn_state(), SBX_HSN_UP);
        // A data frame for our talk group reports source and dest.
        let mut d = [0u8; nxdn::DATA_LEN];
        d[0..5].copy_from_slice(nxdn::DATA);
        d[5] = 0x00;
        d[6] = 0x64; // source 100
        d[7] = 0xFD;
        d[8] = 0xE8; // dest 65000
        d[9] = nxdn::FLAG_GROUP | nxdn::FLAG_END;
        let k = unsafe { sbx_nxdn_on_packet(200, d.as_ptr(), d.len() as c_int, &mut ev) };
        assert_eq!(k, SBX_HSN_DATA);
        assert_eq!(ev.source, 100);
        assert_eq!(ev.dest, 65000);
        assert_eq!(ev.group, 1);
        assert_eq!(ev.end, 1);
        // A data frame for a different talk group is junk.
        d[7] = 0xEE;
        d[8] = 0x48; // dest 61000
        let k = unsafe { sbx_nxdn_on_packet(250, d.as_ptr(), d.len() as c_int, &mut ev) };
        assert_eq!(k, SBX_HSN_JUNK);
        // Unlink.
        sbx_nxdn_want(0);
        let n = unsafe { sbx_nxdn_step(300, 1, out.as_mut_ptr(), out.len() as c_int) };
        assert_eq!(n as usize, nxdn::POLL_LEN);
        assert_eq!(&out[0..5], nxdn::UNLINK);
    }

    #[test]
    fn bad_callsign_is_refused_and_leaves_state() {
        let _g = crate::SHARED.lock().unwrap();
        // A good start, then a bad one must not wipe the good session.
        assert_eq!(
            unsafe { sbx_p25_start(b"K1ABC\0".as_ptr() as *const c_char) },
            0
        );
        assert!(unsafe { sbx_p25_start(b"\0".as_ptr() as *const c_char) } < 0);
        assert!(unsafe { sbx_p25_start(core::ptr::null()) } < 0);
        // The session from the good start still answers.
        sbx_p25_want(1);
        let mut out = [0u8; 32];
        assert!(unsafe { sbx_p25_step(0, 1, out.as_mut_ptr(), out.len() as c_int) } > 0);
        sbx_p25_want(0);
        let _ = unsafe { sbx_p25_step(10, 1, out.as_mut_ptr(), out.len() as c_int) };
    }

    #[test]
    fn step_refuses_a_too_small_buffer() {
        let _g = crate::SHARED.lock().unwrap();
        assert_eq!(
            unsafe { sbx_nxdn_start(b"K1ABC\0".as_ptr() as *const c_char, 1) },
            0
        );
        sbx_nxdn_want(1);
        let mut tiny = [0u8; 3];
        // The poll is 17 bytes: it does not fit, so nothing is written.
        assert_eq!(
            unsafe { sbx_nxdn_step(0, 1, tiny.as_mut_ptr(), tiny.len() as c_int) },
            0
        );
        sbx_nxdn_want(0);
    }

    #[test]
    fn junk_and_null_never_panic() {
        let _g = crate::SHARED.lock().unwrap();
        assert_eq!(
            unsafe { sbx_p25_start(b"K1ABC\0".as_ptr() as *const c_char) },
            0
        );
        let mut ev = SbxHsnEvent::default();
        assert_eq!(
            unsafe { sbx_p25_on_packet(0, core::ptr::null(), 0, &mut ev) },
            SBX_HSN_JUNK
        );
        let junk = [0xAAu8; 7];
        unsafe { sbx_p25_on_packet(0, junk.as_ptr(), junk.len() as c_int, core::ptr::null_mut()) };
        // A negative length is treated as empty, not read.
        unsafe { sbx_p25_on_packet(0, junk.as_ptr(), -5, &mut ev) };
    }

    #[test]
    fn p25_voice_out_and_back() {
        let _g = crate::SHARED.lock().unwrap();
        assert_eq!(unsafe { sbx_p25_start(c"K1ABC".as_ptr()) }, 0);
        let v: [u8; 11] = [
            0xCC, 0xFF, 0xFB, 0xAE, 0x82, 0xC6, 0, 0x0E, 0xE5, 0xAC, 0x38,
        ];
        let mut out = [0u8; 32];
        let mut ev = SbxHsnEvent::default();
        for slot in 0..18 {
            let n =
                unsafe { sbx_p25_build(slot, v.as_ptr(), 0x12_3456, 777, out.as_mut_ptr(), 32) };
            assert!(n > 0);
            let k = unsafe { sbx_p25_on_packet(5, out.as_ptr(), n, &mut ev) };
            assert_eq!((k, ev.slot, ev.end), (SBX_HSN_DATA, slot, 0));
            assert_eq!((ev.voice_n, ev.voice_bits, ev.voice[0]), (1, 88, v));
            assert_eq!(ev.dest, if slot == 3 { 777 } else { 0 });
            assert_eq!(ev.source, if slot == 4 { 0x12_3456 } else { 0 });
            assert_eq!(ev.crypt, if slot == 2 || slot == 14 { 0 } else { -1 });
        }
        // the start and the end carry no voice; too small a buffer, no voice
        let n = unsafe { sbx_p25_build(-1, core::ptr::null(), 1, 1, out.as_mut_ptr(), 32) };
        assert_eq!(n, 10);
        unsafe { sbx_p25_on_packet(5, out.as_ptr(), n, &mut ev) };
        assert_eq!((ev.voice_n, ev.slot, ev.end), (0, -1, 0));
        let n = unsafe { sbx_p25_build(99, core::ptr::null(), 1, 1, out.as_mut_ptr(), 32) };
        assert_eq!((n, out[0]), (1, 0x80));
        assert_eq!(
            unsafe { sbx_p25_build(0, core::ptr::null(), 1, 1, out.as_mut_ptr(), 32) },
            0
        );
        assert_eq!(
            unsafe { sbx_p25_build(0, v.as_ptr(), 1, 1, out.as_mut_ptr(), 21) },
            0
        );
        // not until it is shown on a real reflector
        assert_eq!(sbx_p25_send_proven(), 0);
    }

    #[test]
    fn nxdn_voice_only_with_a_layout() {
        let _g = crate::SHARED.lock().unwrap();
        assert_eq!(unsafe { sbx_nxdn_set_layout(core::ptr::null()) }, 0);
        assert_eq!(sbx_nxdn_voice_known(), 0);
        assert_eq!(unsafe { sbx_nxdn_start(c"K1ABC".as_ptr(), 7) }, 0);
        let mut d = [0x5Au8; nxdn::DATA_LEN];
        d[0..5].copy_from_slice(b"NXDND");
        d[5..10].copy_from_slice(&[0, 9, 0, 7, 1]);
        let mut ev = SbxHsnEvent::default();
        let k = unsafe { sbx_nxdn_on_packet(5, d.as_ptr(), 43, &mut ev) };
        assert_eq!((k, ev.source, ev.voice_n), (SBX_HSN_DATA, 9, 0));
        let mut l = SbxNxdnLayout {
            frames: 2,
            bits: 49,
            first_bit: [80, 129, 0, 0],
            ..SbxNxdnLayout::default()
        };
        assert_eq!(unsafe { sbx_nxdn_set_layout(&l) }, 0);
        assert_eq!(sbx_nxdn_voice_known(), 1);
        unsafe { sbx_nxdn_on_packet(5, d.as_ptr(), 43, &mut ev) };
        assert_eq!((ev.voice_n, ev.voice_bits, ev.voice[0][0]), (2, 49, 0x5A));
        l.bits = 50; // refused, the last one stays
        assert_eq!(unsafe { sbx_nxdn_set_layout(&l) }, -1);
        assert_eq!(sbx_nxdn_voice_known(), 1);
        assert_eq!(unsafe { sbx_nxdn_set_layout(core::ptr::null()) }, 0);
        assert_eq!(sbx_nxdn_voice_known(), 0);
    }
}
