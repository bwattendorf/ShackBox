//! C interface for the web page's microphone (see
//! `include/shackbox_webmic.h`, crates/webmic, docs/WEB_MIC_DV.md).
//!
//! The web server passes the page's mic packets in; the samples come out
//! at 8 kHz for the DV encoder (an RF mode's `tx_sample`, or Network
//! Terminal mode's ring). Every packet must be signed with the web PTT
//! gate's logged-in session, and nothing flows unless the gate says PTT
//! is on now (`webptt_if`'s gate, asked here on every call). This never
//! keys anything: the transmit code still checks the Transmit switch, the
//! power cap, the SWR trip and the watchdog. Integers and pointers only;
//! the same task as the web PTT gate (the Wi-Fi task).

use core::cell::UnsafeCell;
use core::ffi::c_int;
use webmic::{build_packet, Config, EndWhy, Refused, State, Stream};

/// The jitter buffer: 400 ms at 8 kHz (6400 bytes).
const BUF: usize = 3200;

struct Global(UnsafeCell<Stream<BUF>>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(Stream::new(Config::DEFAULT)));

fn st() -> &'static mut Stream<BUF> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// The gate's session and PTT now, given to the stream.
fn gate(now: u32) -> bool {
    let g = crate::webptt_if::st();
    let ptt = g.ptt(now);
    st().set_session(g.session());
    ptt
}

fn code(r: Refused) -> c_int {
    match r {
        Refused::Length => -1,
        Refused::Format => -2,
        Refused::Count => -3,
        Refused::NoSession => -4,
        Refused::Wrong => -5,
        Refused::OldSeq => -6,
        Refused::Late => -7,
        Refused::Full => -9,
        Refused::NotTalking => -10,
        Refused::Ended => -11,
    }
}

fn state_code(s: State) -> c_int {
    match s {
        State::Idle => 0,
        State::Filling => 1,
        State::Talking => 2,
        State::Ended(w) => {
            10 + match w {
                EndWhy::PttDropped => 0,
                EndWhy::Gap => 1,
                EndWhy::AuthFailed => 2,
                EndWhy::Lost => 3,
                EndWhy::OverLimit => 4,
                EndWhy::PageEnded => 5,
            }
        }
    }
}

/// Start again with these settings (each clamped to its range): gain Q8
/// (256 = 1, at most 1024), prefill (20..1000 ms), gap limit (60..2000
/// ms), longest over (1000..120000 ms). An over in progress ends.
#[no_mangle]
pub extern "C" fn sbx_webmic_init(gain_q8: u32, prefill_ms: u32, gap_ms: u32, max_over_ms: u32) {
    let cfg = Config {
        gain_q8: u16::try_from(gain_q8.min(1024)).unwrap_or(1024),
        prefill_ms,
        gap_ms,
        max_over_ms,
    };
    st().set_config(cfg);
}

/// A packet from the page (`len` bytes). The samples taken in, or a
/// negative code (header file).
///
/// # Safety
/// `pkt` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_webmic_push(now_ms: u32, pkt: *const u8, len: u32) -> c_int {
    if pkt.is_null() {
        return -8;
    }
    let ptt = gate(now_ms);
    // SAFETY: as documented.
    let p = unsafe { core::slice::from_raw_parts(pkt, len as usize) };
    match st().push(now_ms, ptt, p) {
        Ok(n) => c_int::try_from(n).unwrap_or(0),
        Err(e) => code(e),
    }
}

/// Up to `n` samples (8 kHz) for the encoder into `out`: how many were
/// written. Call `sbx_webmic_state` after: while it is 1 or 2 feed silence
/// for what is missing; at 0 or 10 and above, the over is not going (stop
/// asking for transmit, end the network stream).
///
/// # Safety
/// `out` points to `n` writable samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_webmic_pull(now_ms: u32, out: *mut i16, n: u32) -> c_int {
    if out.is_null() {
        return -8;
    }
    let ptt = gate(now_ms);
    // SAFETY: as documented.
    let o = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    let (k, _) = st().pull(now_ms, ptt, o);
    c_int::try_from(k).unwrap_or(0)
}

/// 0 idle, 1 filling, 2 talking; 10 + why for an ended over (10 PTT
/// dropped, 11 gap, 12 bad signature, 13 lost, 14 longest over, 15 the
/// page ended it). Ended stays until the page's PTT is released.
#[no_mangle]
pub extern "C" fn sbx_webmic_state() -> c_int {
    state_code(st().state())
}

/// The level bar: the highest absolute sample since the last call, and
/// the samples the limiter has cut. 0, or -8.
///
/// # Safety
/// `peak` and `clipped` are NULL or point to a u32 each.
#[no_mangle]
pub unsafe extern "C" fn sbx_webmic_level(peak: *mut u32, clipped: *mut u32) -> c_int {
    let (p, c) = st().level();
    if !peak.is_null() {
        // SAFETY: as documented.
        unsafe { *peak = p.unsigned_abs() as u32 };
    }
    if !clipped.is_null() {
        // SAFETY: as documented.
        unsafe { *clipped = c };
    }
    0
}

/// Times the buffer ran dry while talking, and packets refused.
///
/// # Safety
/// Each is NULL or points to a u32.
#[no_mangle]
pub unsafe extern "C" fn sbx_webmic_counters(underruns: *mut u32, refused: *mut u32) {
    let (u, r) = st().counters();
    if !underruns.is_null() {
        // SAFETY: as documented.
        unsafe { *underruns = u };
    }
    if !refused.is_null() {
        // SAFETY: as documented.
        unsafe { *refused = r };
    }
}

/// A packet's numbers, for `sbx_webmic_build`.
#[repr(C)]
pub struct SbxWebmicHdr {
    pub flags: u32,
    pub seq: u32,
    pub index: u32,
}

/// The page side, for tests and tools: build a packet of `n` samples
/// signed with `key` (32 bytes) and `challenge` (16). Its length, or -8.
///
/// # Safety
/// `key` 32 bytes, `challenge` 16, `hdr` one header, `samples` `n`, `out`
/// `size` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_webmic_build(
    key: *const u8,
    challenge: *const u8,
    hdr: *const SbxWebmicHdr,
    samples: *const i16,
    n: u32,
    out: *mut u8,
    size: u32,
) -> c_int {
    if key.is_null() || challenge.is_null() || hdr.is_null() || samples.is_null() || out.is_null() {
        return -8;
    }
    let mut k = [0u8; 32];
    let mut c = [0u8; 16];
    // SAFETY: as documented.
    unsafe {
        k.copy_from_slice(core::slice::from_raw_parts(key, 32));
        c.copy_from_slice(core::slice::from_raw_parts(challenge, 16));
    }
    // SAFETY: as documented.
    let s = unsafe { core::slice::from_raw_parts(samples, n as usize) };
    // SAFETY: as documented.
    let o = unsafe { core::slice::from_raw_parts_mut(out, size as usize) };
    // SAFETY: as documented.
    let h = unsafe { &*hdr };
    let f = u8::try_from(h.flags & 0xFF).unwrap_or(0);
    match build_packet(&k, &c, f, h.seq, h.index, s, o) {
        Some(len) => c_int::try_from(len).unwrap_or(-8),
        None => -8,
    }
}
