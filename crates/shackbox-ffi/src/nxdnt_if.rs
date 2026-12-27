//! C interface to the NXDN Type-C trunk follower (see
//! `include/shackbox_nxdnt.h`). The firmware's existing NXDN receive produces
//! an 11-byte RCCH message on the control channel; feed it to
//! [`sbx_nxdnt_rcch`]. On a traffic channel, tell the follower when voice is
//! heard, when it ends, and when the signalling says the call is encrypted.
//! Poll for tuning requests, events and status. Receive only: nothing here
//! keys the radio, and encrypted calls are skipped, never decrypted. US
//! cellular frequencies are never requested. One task; integers and pointers
//! only. NXDN is single-slot FDMA, so no timeslot is carried.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use nxdntrunk::{Event, NxdnTrunk};

/// A tuning request (16 bytes).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxNxdntTune {
    /// Frequency in Hz (0 = none).
    pub freq_hz: u32,
    /// Talkgroup (voice only).
    pub tg: u32,
    /// Source unit (voice only, 0 if unknown).
    pub src: u32,
    /// 1 voice channel, 0 control channel.
    pub voice: u8,
    pub pad: u8,
    pub pad2: u16,
}

/// Event kinds for [`SbxNxdntEvent::kind`].
pub const SBX_NXDNT_EV_GRANT: u8 = 1;
pub const SBX_NXDNT_EV_ENCRYPTED: u8 = 2;
pub const SBX_NXDNT_EV_NOPLAN: u8 = 3;
pub const SBX_NXDNT_EV_OUTOFRANGE: u8 = 4;
pub const SBX_NXDNT_EV_CALLSTART: u8 = 5;
pub const SBX_NXDNT_EV_CALLEND: u8 = 6;
pub const SBX_NXDNT_EV_CONTROLFOUND: u8 = 7;
pub const SBX_NXDNT_EV_CONTROLLOST: u8 = 8;

/// An event for the screen (16 bytes). Fields not used by a kind are 0.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxNxdntEvent {
    /// See `SBX_NXDNT_EV_*`.
    pub kind: u8,
    /// Call end: 1 clean, 0 timeout.
    pub flags: u8,
    pub pad: u16,
    pub tg: u32,
    pub src: u32,
    pub freq_hz: u32,
}

/// Status for the screen (32 bytes).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxNxdntStatus {
    /// 0 idle, 1 hunting, 2 on the control channel, 3 on a call, 4 hang.
    pub state: u8,
    pub pad: u8,
    pub site: u16,
    pub cc_hz: u32,
    pub voice_hz: u32,
    pub tg: u32,
    pub msg_ok: u32,
    pub msg_bad: u32,
    pub grants: u32,
    pub calls: u32,
}

struct Global(UnsafeCell<NxdnTrunk>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(NxdnTrunk::new()));

fn st() -> &'static mut NxdnTrunk {
    // SAFETY: one task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Everything back to the start.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_init() {
    *st() = NxdnTrunk::new();
}

/// Add a control channel (Hz). 1 if added; 0 if full, 0 Hz or blocked.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_cc_add(freq_hz: u32) -> c_int {
    c_int::from(st().follow().add_control(freq_hz))
}

/// Remove all control channels (and stop).
#[no_mangle]
pub extern "C" fn sbx_nxdnt_cc_clear() {
    st().follow().clear_control();
}

/// Add or change a talkgroup (priority 0..255, higher wins; `lockout`
/// nonzero = never follow). 1 if done, 0 if the list is full.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_tg_add(tg: u32, priority: c_int, lockout: c_int) -> c_int {
    let p = u8::try_from(priority.clamp(0, 255)).unwrap_or(0);
    c_int::from(st().follow().add_talkgroup(tg, p, lockout != 0))
}

/// Remove all talkgroups.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_tg_clear() {
    st().follow().clear_talkgroups();
}

/// Nonzero: also follow talkgroups not in the list (never locked-out ones).
#[no_mangle]
pub extern "C" fn sbx_nxdnt_follow_unlisted(on: c_int) {
    st().follow().set_follow_unlisted(on != 0);
}

/// Set the band plan's linear part. 1 if set, 0 if `base_hz` is 0.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_plan_linear(base_hz: u32, spacing_hz: u32, offset: u32) -> c_int {
    c_int::from(st().plan().set_linear(base_hz, spacing_hz, offset))
}

/// Add an exact channel-to-frequency entry. 1 if added, 0 if full or 0 Hz.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_plan_entry(channel: u32, freq_hz: u32) -> c_int {
    c_int::from(st().plan().add_entry(channel, freq_hz))
}

/// Clear the band plan.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_plan_clear() {
    st().plan().clear();
}

/// Times in ms: hang, no-voice timeout, control lost, hunt dwell, recent. 0
/// keeps the current value. 1 if accepted (every field within range).
#[no_mangle]
pub extern "C" fn sbx_nxdnt_set_times(
    hang_ms: u32,
    voice_ms: u32,
    cc_lost_ms: u32,
    dwell_ms: u32,
    recent_ms: u32,
) -> c_int {
    let s = st();
    let cur = s.follow().times();
    let pick = |v: u32, d: u32| if v == 0 { d } else { v };
    let t = nxdntrunk::Times {
        hang_ms: pick(hang_ms, cur.hang_ms),
        voice_timeout_ms: pick(voice_ms, cur.voice_timeout_ms),
        cc_lost_ms: pick(cc_lost_ms, cur.cc_lost_ms),
        hunt_dwell_ms: pick(dwell_ms, cur.hunt_dwell_ms),
        recent_ms: pick(recent_ms, cur.recent_ms),
    };
    c_int::from(s.follow().set_times(t))
}

/// Use a different RCCH CRC initial value (nonzero sets it; 0 keeps 0xFFFF).
#[no_mangle]
pub extern "C" fn sbx_nxdnt_set_crc_init(init: u32) {
    if init != 0 {
        st().set_crc_init((init & 0xFFFF) as u16);
    }
}

/// Block one more range from tuning (Hz, inclusive). Cellular always blocked.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_block_add(lo_hz: u32, hi_hz: u32) -> c_int {
    c_int::from(st().follow().add_blocked(lo_hz, hi_hz))
}

/// Add one receive range (Hz, inclusive) the radio can reach.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_rx_range_add(lo_hz: u32, hi_hz: u32) -> c_int {
    c_int::from(st().follow().add_rx_range(lo_hz, hi_hz))
}

/// Remove all receive ranges.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_rx_range_clear() {
    st().follow().clear_rx_ranges();
}

/// Start hunting from the first control channel.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_start(now_ms: u32) {
    st().follow().start(now_ms);
}

/// Stop: no more tuning requests.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_stop() {
    st().follow().stop();
}

/// Feed one 11-byte RCCH message decoded on the control channel. The CRC is
/// checked inside; a bad CRC is counted and ignored.
///
/// # Safety
/// `rcch` is NULL or at least 11 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_nxdnt_rcch(rcch: *const u8, now_ms: u32) {
    if rcch.is_null() {
        return;
    }
    let mut b = [0u8; 11];
    for (i, dst) in b.iter_mut().enumerate() {
        // SAFETY: per the contract.
        *dst = unsafe { *rcch.add(i) };
    }
    st().on_rcch(&b, now_ms);
}

/// A voice frame was heard on the traffic channel.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_voice(now_ms: u32) {
    st().on_voice(now_ms);
}

/// The transmission ended: begin the hang time.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_terminator(now_ms: u32) {
    st().on_terminator(now_ms);
}

/// The traffic channel's signalling says the call is encrypted: leave at once.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_encrypted(now_ms: u32) {
    st().voice_encrypted(now_ms);
}

/// Advance the timers.
#[no_mangle]
pub extern "C" fn sbx_nxdnt_poll(now_ms: u32) {
    st().poll(now_ms);
}

/// Take the pending tuning request. 1 if `out` was filled, 0 if none.
///
/// # Safety
/// `out` is NULL or a valid `SbxNxdntTune`.
#[no_mangle]
pub unsafe extern "C" fn sbx_nxdnt_take_tune(out: *mut SbxNxdntTune) -> c_int {
    let Some(t) = st().follow().take_tune() else {
        return 0;
    };
    if out.is_null() {
        return 0;
    }
    let v = SbxNxdntTune {
        freq_hz: t.freq_hz,
        tg: t.tg,
        src: t.src,
        voice: u8::from(t.voice),
        pad: 0,
        pad2: 0,
    };
    // SAFETY: per the contract.
    unsafe { *out = v };
    1
}

/// Take the next screen event. 1 if `out` was filled, 0 if none.
///
/// # Safety
/// `out` is NULL or a valid `SbxNxdntEvent`.
#[no_mangle]
pub unsafe extern "C" fn sbx_nxdnt_next_event(out: *mut SbxNxdntEvent) -> c_int {
    let Some(e) = st().follow().next_event() else {
        return 0;
    };
    if out.is_null() {
        return 0;
    }
    let mut v = SbxNxdntEvent {
        kind: 0,
        flags: 0,
        pad: 0,
        tg: 0,
        src: 0,
        freq_hz: 0,
    };
    match e {
        Event::Grant {
            tg, src, freq_hz, ..
        } => {
            v.kind = SBX_NXDNT_EV_GRANT;
            v.tg = tg;
            v.src = src;
            v.freq_hz = freq_hz;
        }
        Event::Encrypted { tg } => {
            v.kind = SBX_NXDNT_EV_ENCRYPTED;
            v.tg = tg;
        }
        Event::NoPlan { tg, channel } => {
            v.kind = SBX_NXDNT_EV_NOPLAN;
            v.tg = tg;
            v.freq_hz = channel;
        }
        Event::OutOfRange { tg, freq_hz } => {
            v.kind = SBX_NXDNT_EV_OUTOFRANGE;
            v.tg = tg;
            v.freq_hz = freq_hz;
        }
        Event::CallStart { tg, freq_hz, .. } => {
            v.kind = SBX_NXDNT_EV_CALLSTART;
            v.tg = tg;
            v.freq_hz = freq_hz;
        }
        Event::CallEnd { tg, clean } => {
            v.kind = SBX_NXDNT_EV_CALLEND;
            v.flags = u8::from(clean);
            v.tg = tg;
        }
        Event::ControlFound { freq_hz } => {
            v.kind = SBX_NXDNT_EV_CONTROLFOUND;
            v.freq_hz = freq_hz;
        }
        Event::ControlLost => {
            v.kind = SBX_NXDNT_EV_CONTROLLOST;
        }
    }
    // SAFETY: per the contract.
    unsafe { *out = v };
    1
}

/// Fill the status.
///
/// # Safety
/// `out` is NULL or a valid `SbxNxdntStatus`.
#[no_mangle]
pub unsafe extern "C" fn sbx_nxdnt_status(out: *mut SbxNxdntStatus) {
    if out.is_null() {
        return;
    }
    let s = st();
    let c = s.counts();
    let fc = s.follow().counts();
    let call = s.follow().call();
    let v = SbxNxdntStatus {
        state: s.follow().state(),
        pad: 0,
        site: s.site(),
        cc_hz: s.follow().control_freq(),
        voice_hz: call.map(|c| c.2).unwrap_or(0),
        tg: call.map(|c| c.0).unwrap_or(0),
        msg_ok: c.msg_ok,
        msg_bad: c.msg_bad,
        grants: c.grants,
        calls: fc.calls,
    };
    // SAFETY: per the contract.
    unsafe { *out = v };
}
