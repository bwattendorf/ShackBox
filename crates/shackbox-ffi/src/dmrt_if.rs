//! C interface to the DMR Tier III trunk follower (see
//! `include/shackbox_dmrt.h`). The firmware's existing DMR layer-2 receive
//! (`dmr_l2.c`: SYNC, Slot Type, BPTC(196,96)) produces a 12-byte CSBK on the
//! control channel; feed it to [`sbx_dmrt_csbk`]. On a payload channel, tell
//! the follower when voice is heard, when it ends, and when the embedded Link
//! Control says the call is encrypted. Poll for tuning requests, events and
//! status. Receive only: nothing here keys the radio, and encrypted calls are
//! skipped, never decrypted. US cellular frequencies are never requested. One
//! task; integers and pointers only.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use dmrtrunk::{DmrTrunk, Event};

/// A tuning request (16 bytes).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxDmrtTune {
    /// Frequency in Hz (0 = none).
    pub freq_hz: u32,
    /// Talkgroup (voice only).
    pub tg: u32,
    /// Source unit (voice only, 0 if unknown).
    pub src: u32,
    /// 1 voice channel, 0 control channel.
    pub voice: u8,
    /// Timeslot 1 or 2 (0 on a control channel).
    pub slot: u8,
    pub pad: u16,
}

/// Event kinds for [`SbxDmrtEvent::kind`].
pub const SBX_DMRT_EV_GRANT: u8 = 1;
pub const SBX_DMRT_EV_ENCRYPTED: u8 = 2;
pub const SBX_DMRT_EV_NOPLAN: u8 = 3;
pub const SBX_DMRT_EV_OUTOFRANGE: u8 = 4;
pub const SBX_DMRT_EV_CALLSTART: u8 = 5;
pub const SBX_DMRT_EV_CALLEND: u8 = 6;
pub const SBX_DMRT_EV_CONTROLFOUND: u8 = 7;
pub const SBX_DMRT_EV_CONTROLLOST: u8 = 8;

/// An event for the screen (16 bytes). Fields not used by a kind are 0.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxDmrtEvent {
    /// See `SBX_DMRT_EV_*`.
    pub kind: u8,
    /// Call end: 1 clean (terminator), 0 timeout. Slot for a grant/start.
    pub flags: u8,
    pub pad: u16,
    pub tg: u32,
    pub src: u32,
    pub freq_hz: u32,
}

/// Status for the screen (32 bytes).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxDmrtStatus {
    /// 0 idle, 1 hunting, 2 on the control channel, 3 on a call, 4 hang.
    pub state: u8,
    pub pad: u8,
    pub sysid: u16,
    pub cc_hz: u32,
    pub voice_hz: u32,
    pub tg: u32,
    pub csbk_ok: u32,
    pub csbk_bad: u32,
    pub grants: u32,
    pub calls: u32,
}

struct Global(UnsafeCell<DmrTrunk>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(DmrTrunk::new()));

fn st() -> &'static mut DmrTrunk {
    // SAFETY: one task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Everything back to the start: no control channels, no talkgroups, no plan.
#[no_mangle]
pub extern "C" fn sbx_dmrt_init() {
    *st() = DmrTrunk::new();
}

/// Add a control channel (Hz). 1 if added; 0 if full, 0 Hz or blocked.
#[no_mangle]
pub extern "C" fn sbx_dmrt_cc_add(freq_hz: u32) -> c_int {
    c_int::from(st().follow().add_control(freq_hz))
}

/// Remove all control channels (and stop).
#[no_mangle]
pub extern "C" fn sbx_dmrt_cc_clear() {
    st().follow().clear_control();
}

/// Add or change a talkgroup (priority 0..255, higher wins; `lockout`
/// nonzero = never follow). 1 if done, 0 if the list is full.
#[no_mangle]
pub extern "C" fn sbx_dmrt_tg_add(tg: u32, priority: c_int, lockout: c_int) -> c_int {
    let p = u8::try_from(priority.clamp(0, 255)).unwrap_or(0);
    c_int::from(st().follow().add_talkgroup(tg, p, lockout != 0))
}

/// Remove all talkgroups.
#[no_mangle]
pub extern "C" fn sbx_dmrt_tg_clear() {
    st().follow().clear_talkgroups();
}

/// Nonzero: also follow talkgroups not in the list (never locked-out ones).
#[no_mangle]
pub extern "C" fn sbx_dmrt_follow_unlisted(on: c_int) {
    st().follow().set_follow_unlisted(on != 0);
}

/// Set the band plan's linear part: `base_hz` is the frequency of channel
/// `offset`, each channel step adds `spacing_hz`. 1 if set, 0 if `base_hz` 0.
#[no_mangle]
pub extern "C" fn sbx_dmrt_plan_linear(base_hz: u32, spacing_hz: u32, offset: u32) -> c_int {
    c_int::from(st().plan().set_linear(base_hz, spacing_hz, offset))
}

/// Add an exact channel-to-frequency entry (tried before the linear part).
/// 1 if added, 0 if the table is full or `freq_hz` is 0.
#[no_mangle]
pub extern "C" fn sbx_dmrt_plan_entry(channel: u32, freq_hz: u32) -> c_int {
    c_int::from(st().plan().add_entry(channel, freq_hz))
}

/// Clear the band plan.
#[no_mangle]
pub extern "C" fn sbx_dmrt_plan_clear() {
    st().plan().clear();
}

/// Times in ms: hang, no-voice timeout, control lost, hunt dwell, recent. 0
/// keeps the current value. 1 if accepted (every field within range), else 0
/// and nothing changes.
#[no_mangle]
pub extern "C" fn sbx_dmrt_set_times(
    hang_ms: u32,
    voice_ms: u32,
    cc_lost_ms: u32,
    dwell_ms: u32,
    recent_ms: u32,
) -> c_int {
    let s = st();
    let cur = s.follow().times();
    let pick = |v: u32, d: u32| if v == 0 { d } else { v };
    let t = dmrtrunk::Times {
        hang_ms: pick(hang_ms, cur.hang_ms),
        voice_timeout_ms: pick(voice_ms, cur.voice_timeout_ms),
        cc_lost_ms: pick(cc_lost_ms, cur.cc_lost_ms),
        hunt_dwell_ms: pick(dwell_ms, cur.hunt_dwell_ms),
        recent_ms: pick(recent_ms, cur.recent_ms),
    };
    c_int::from(s.follow().set_times(t))
}

/// Use the alternative CSBK CRC mask (nonzero) or the default (0).
#[no_mangle]
pub extern "C" fn sbx_dmrt_set_crc_alt(alt: c_int) {
    let mask = if alt != 0 {
        dmrtrunk::crc::MASK_CSBK_ALT
    } else {
        dmrtrunk::crc::MASK_CSBK
    };
    st().set_crc_mask(mask);
}

/// Block one more range from tuning (Hz, inclusive). Cellular always blocked.
#[no_mangle]
pub extern "C" fn sbx_dmrt_block_add(lo_hz: u32, hi_hz: u32) -> c_int {
    c_int::from(st().follow().add_blocked(lo_hz, hi_hz))
}

/// Add one receive range (Hz, inclusive) the radio can reach.
#[no_mangle]
pub extern "C" fn sbx_dmrt_rx_range_add(lo_hz: u32, hi_hz: u32) -> c_int {
    c_int::from(st().follow().add_rx_range(lo_hz, hi_hz))
}

/// Remove all receive ranges (back to unrestricted; blocks still apply).
#[no_mangle]
pub extern "C" fn sbx_dmrt_rx_range_clear() {
    st().follow().clear_rx_ranges();
}

/// Start hunting from the first control channel.
#[no_mangle]
pub extern "C" fn sbx_dmrt_start(now_ms: u32) {
    st().follow().start(now_ms);
}

/// Stop: no more tuning requests.
#[no_mangle]
pub extern "C" fn sbx_dmrt_stop() {
    st().follow().stop();
}

/// Feed one 12-byte CSBK decoded on the control channel (after BPTC). The CRC
/// is checked inside; a bad CRC is counted and ignored.
///
/// # Safety
/// `csbk` is NULL or at least 12 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_dmrt_csbk(csbk: *const u8, now_ms: u32) {
    if csbk.is_null() {
        return;
    }
    // SAFETY: per the contract.
    let mut b = [0u8; 12];
    for (i, dst) in b.iter_mut().enumerate() {
        *dst = unsafe { *csbk.add(i) };
    }
    st().on_csbk(&b, now_ms);
}

/// A voice frame was heard on the payload channel.
#[no_mangle]
pub extern "C" fn sbx_dmrt_voice(now_ms: u32) {
    st().on_voice(now_ms);
}

/// A terminator was heard: begin the hang time.
#[no_mangle]
pub extern "C" fn sbx_dmrt_terminator(now_ms: u32) {
    st().on_terminator(now_ms);
}

/// The voice channel's Link Control says the call is encrypted: leave at once.
#[no_mangle]
pub extern "C" fn sbx_dmrt_encrypted(now_ms: u32) {
    st().voice_encrypted(now_ms);
}

/// Advance the timers.
#[no_mangle]
pub extern "C" fn sbx_dmrt_poll(now_ms: u32) {
    st().poll(now_ms);
}

/// Take the pending tuning request. 1 if `out` was filled, 0 if none.
///
/// # Safety
/// `out` is NULL or a valid `SbxDmrtTune`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dmrt_take_tune(out: *mut SbxDmrtTune) -> c_int {
    let Some(t) = st().follow().take_tune() else {
        return 0;
    };
    if out.is_null() {
        return 0;
    }
    let v = SbxDmrtTune {
        freq_hz: t.freq_hz,
        tg: t.tg,
        src: t.src,
        voice: u8::from(t.voice),
        slot: t.slot,
        pad: 0,
    };
    // SAFETY: per the contract.
    unsafe { *out = v };
    1
}

/// Take the next screen event. 1 if `out` was filled, 0 if none.
///
/// # Safety
/// `out` is NULL or a valid `SbxDmrtEvent`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dmrt_next_event(out: *mut SbxDmrtEvent) -> c_int {
    let Some(e) = st().follow().next_event() else {
        return 0;
    };
    if out.is_null() {
        return 0;
    }
    let mut v = SbxDmrtEvent {
        kind: 0,
        flags: 0,
        pad: 0,
        tg: 0,
        src: 0,
        freq_hz: 0,
    };
    match e {
        Event::Grant {
            tg,
            src,
            freq_hz,
            slot,
        } => {
            v.kind = SBX_DMRT_EV_GRANT;
            v.flags = slot;
            v.tg = tg;
            v.src = src;
            v.freq_hz = freq_hz;
        }
        Event::Encrypted { tg } => {
            v.kind = SBX_DMRT_EV_ENCRYPTED;
            v.tg = tg;
        }
        Event::NoPlan { tg, channel } => {
            v.kind = SBX_DMRT_EV_NOPLAN;
            v.tg = tg;
            v.freq_hz = channel;
        }
        Event::OutOfRange { tg, freq_hz } => {
            v.kind = SBX_DMRT_EV_OUTOFRANGE;
            v.tg = tg;
            v.freq_hz = freq_hz;
        }
        Event::CallStart { tg, freq_hz, slot } => {
            v.kind = SBX_DMRT_EV_CALLSTART;
            v.flags = slot;
            v.tg = tg;
            v.freq_hz = freq_hz;
        }
        Event::CallEnd { tg, clean } => {
            v.kind = SBX_DMRT_EV_CALLEND;
            v.flags = u8::from(clean);
            v.tg = tg;
        }
        Event::ControlFound { freq_hz } => {
            v.kind = SBX_DMRT_EV_CONTROLFOUND;
            v.freq_hz = freq_hz;
        }
        Event::ControlLost => {
            v.kind = SBX_DMRT_EV_CONTROLLOST;
        }
    }
    // SAFETY: per the contract.
    unsafe { *out = v };
    1
}

/// Fill the status.
///
/// # Safety
/// `out` is NULL or a valid `SbxDmrtStatus`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dmrt_status(out: *mut SbxDmrtStatus) {
    if out.is_null() {
        return;
    }
    let s = st();
    let c = s.counts();
    let fc = s.follow().counts();
    let call = s.follow().call();
    let v = SbxDmrtStatus {
        state: s.follow().state(),
        pad: 0,
        sysid: s.sysid(),
        cc_hz: s.follow().control_freq(),
        voice_hz: call.map(|c| c.2).unwrap_or(0),
        tg: call.map(|c| c.0).unwrap_or(0),
        csbk_ok: c.csbk_ok,
        csbk_bad: c.csbk_bad,
        grants: c.grants,
        calls: fc.calls,
    };
    // SAFETY: per the contract.
    unsafe { *out = v };
}
