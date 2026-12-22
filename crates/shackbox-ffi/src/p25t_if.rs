//! C interface to the P25 Phase 1 trunk follower (see
//! `include/shackbox_p25t.h`): feed the FM discriminator of whatever the
//! radio is tuned to, poll for tuning requests. Receive only: nothing here
//! keys the radio, and encrypted calls are skipped, never decrypted. US
//! cellular frequencies are never requested. One task; integers and
//! pointers only.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use p25trunk::demod::{Polarity, Receiver};
use p25trunk::trunk::{Event, Times, Trunk, TuneKind};

/// A tuning request (12 bytes).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxP25tTune {
    /// Frequency in Hz.
    pub freq_hz: u32,
    /// Talkgroup (voice only).
    pub tg: u16,
    /// 1 control channel, 2 voice channel.
    pub kind: u8,
    pub pad: u8,
    /// Source unit (voice only, 0 if unknown).
    pub src: u32,
}

/// An event for the screen (40 bytes). Fields not used by a kind are 0.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxP25tEvent {
    /// See `SBX_P25T_EV_*`.
    pub kind: u8,
    /// Grant: service options; call end: 1 clean, 0 timeout; encrypted:
    /// the algorithm ID (0 if known only from the grant).
    pub flags: u8,
    pub tg: u16,
    pub src: u32,
    pub freq_hz: u32,
    pub channel: u16,
    pub kid: u16,
    pub wacn: u32,
    pub sysid: u16,
    pub rfss: u8,
    pub site: u8,
    pub nac: u16,
    pub pad: u16,
    /// Unknown TSBK: its 12 bytes.
    pub raw: [u8; 12],
}

/// Status for the screen (52 bytes).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxP25tStatus {
    /// 0 idle, 1 hunting, 2 on the control channel, 3 on a call, 4 hang.
    pub state: u8,
    pub pad: u8,
    pub nac: u16,
    pub cc_hz: u32,
    pub voice_hz: u32,
    pub tg: u16,
    pub sysid: u16,
    pub src: u32,
    pub wacn: u32,
    pub rfss: u8,
    pub site: u8,
    pub pad2: u16,
    pub tsbk_ok: u32,
    pub tsbk_bad: u32,
    pub nid_bad: u32,
    pub nac_wrong: u32,
    pub calls: u32,
    pub encrypted: u32,
}

struct St {
    rx: Receiver,
    t: Trunk,
}

struct Global(UnsafeCell<St>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(St {
    rx: Receiver::new(),
    t: Trunk::new(),
}));

fn st() -> &'static mut St {
    // SAFETY: one task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Everything back to the start: no control channels, no talkgroups,
/// stopped.
#[no_mangle]
pub extern "C" fn sbx_p25t_init() {
    let s = st();
    s.rx = Receiver::new();
    s.t = Trunk::new();
}

/// Add a control channel (Hz). 1 if added; 0 if full, 0 Hz or blocked.
#[no_mangle]
pub extern "C" fn sbx_p25t_cc_add(freq_hz: u32) -> c_int {
    c_int::from(st().t.add_control(freq_hz))
}

/// Remove all control channels (and stop).
#[no_mangle]
pub extern "C" fn sbx_p25t_cc_clear() {
    st().t.clear_control();
}

/// Add or change a talkgroup (priority 0..255, higher wins; `lockout`
/// nonzero = never follow). 1 if done, 0 if the list is full or `tg` is
/// out of range.
#[no_mangle]
pub extern "C" fn sbx_p25t_tg_add(tg: u32, priority: c_int, lockout: c_int) -> c_int {
    let Ok(tg) = u16::try_from(tg) else { return 0 };
    let p = u8::try_from(priority.clamp(0, 255)).unwrap_or(0);
    c_int::from(st().t.add_talkgroup(tg, p, lockout != 0))
}

/// Remove all talkgroups.
#[no_mangle]
pub extern "C" fn sbx_p25t_tg_clear() {
    st().t.clear_talkgroups();
}

/// Nonzero: also follow talkgroups not in the list (never locked-out ones).
#[no_mangle]
pub extern "C" fn sbx_p25t_follow_unlisted(on: c_int) {
    st().t.set_follow_unlisted(on != 0);
}

/// Only accept this NAC (0 = any).
#[no_mangle]
pub extern "C" fn sbx_p25t_set_nac(nac: u32) {
    st().t.set_nac((nac & 0xFFF) as u16);
}

/// Times in ms: hang after a call, no-voice timeout, control channel lost,
/// hunting dwell. 0 keeps the current value.
#[no_mangle]
pub extern "C" fn sbx_p25t_set_times(hang_ms: u32, voice_ms: u32, cc_lost_ms: u32, dwell_ms: u32) {
    let s = st();
    let mut t = Times::default();
    let pick = |v: u32, d: u32| if v == 0 { d } else { v };
    t.hang_ms = pick(hang_ms, t.hang_ms);
    t.voice_timeout_ms = pick(voice_ms, t.voice_timeout_ms);
    t.cc_lost_ms = pick(cc_lost_ms, t.cc_lost_ms);
    t.hunt_dwell_ms = pick(dwell_ms, t.hunt_dwell_ms);
    s.t.set_times(t);
}

/// Discriminator polarity: 0 automatic, 1 normal, 2 inverted.
#[no_mangle]
pub extern "C" fn sbx_p25t_set_polarity(p: c_int) {
    st().rx.set_polarity(match p {
        1 => Polarity::Normal,
        2 => Polarity::Inverted,
        _ => Polarity::Auto,
    });
}

/// Block one more range from tuning (Hz, inclusive). The US cellular
/// blocks are always there. 1 if added.
#[no_mangle]
pub extern "C" fn sbx_p25t_block_add(lo_hz: u32, hi_hz: u32) -> c_int {
    c_int::from(st().t.add_blocked(lo_hz, hi_hz))
}

/// Add one receive range (Hz, inclusive) the radio's tuner can reach.
/// Until a range is set every unblocked frequency may be tuned; once any
/// range is set only frequencies inside one are tuned, so the firmware
/// installs the radio's real ranges (e.g. the IC-705's 0.03..200 MHz and
/// 400..470 MHz, which keeps 700/800 MHz grants off a radio that cannot
/// reach them). The cellular and other blocks still apply inside a range.
/// 1 if added; 0 when full (6) or `hi` is below `lo`.
#[no_mangle]
pub extern "C" fn sbx_p25t_rx_range_add(lo_hz: u32, hi_hz: u32) -> c_int {
    c_int::from(st().t.add_rx_range(lo_hz, hi_hz))
}

/// Remove all receive ranges (back to unrestricted; blocks still apply).
#[no_mangle]
pub extern "C" fn sbx_p25t_rx_range_clear() {
    st().t.clear_rx_ranges();
}

/// Start hunting from the first control channel (the first poll asks to
/// tune there).
#[no_mangle]
pub extern "C" fn sbx_p25t_start(now_ms: u32) {
    let s = st();
    s.rx.reset();
    s.t.start(now_ms);
}

/// Stop: no more tuning requests.
#[no_mangle]
pub extern "C" fn sbx_p25t_stop() {
    st().t.stop();
}

/// Feed `n` discriminator samples (24 kHz, 5 units a Hz) from the tuned
/// frequency. Returns the number of frames decoded.
///
/// # Safety
/// `disc` is NULL or `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25t_rx(disc: *const i16, n: c_int, now_ms: u32) -> c_int {
    if disc.is_null() || n <= 0 {
        return 0;
    }
    let len = usize::try_from(n).unwrap_or(0);
    // SAFETY: per the contract.
    let x = unsafe { core::slice::from_raw_parts(disc, len) };
    let s = st();
    let mut frames: c_int = 0;
    for &v in x {
        if let Some(f) = s.rx.push(v) {
            s.t.on_frame(f, now_ms);
            frames = frames.saturating_add(1);
        }
    }
    frames
}

/// The voice decoder's algorithm ID and key ID (header or LDU2). Anything
/// but 0x80 is encrypted: the call is left.
#[no_mangle]
pub extern "C" fn sbx_p25t_voice_algid(algid: c_int, kid: c_int, now_ms: u32) {
    st().t
        .on_voice_algid((algid & 0xFF) as u8, (kid & 0xFFFF) as u16, now_ms);
}

/// Run the timers; call every 10..50 ms. Returns 1 and fills `out` when
/// the radio must tune (the receiver is reset for the new frequency).
///
/// # Safety
/// `out` is NULL or points to one `SbxP25tTune`.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25t_poll(now_ms: u32, out: *mut SbxP25tTune) -> c_int {
    let s = st();
    s.t.poll(now_ms);
    let Some(t) = s.t.take_tune() else { return 0 };
    s.rx.reset();
    if !out.is_null() {
        let v = SbxP25tTune {
            freq_hz: t.freq_hz,
            tg: t.tg,
            kind: match t.kind {
                TuneKind::Control => 1,
                TuneKind::Voice => 2,
            },
            pad: 0,
            src: t.src,
        };
        // SAFETY: per the contract.
        unsafe { out.write(v) };
    }
    1
}

/// Event kinds.
pub const EV_GRANT: u8 = 1;
pub const EV_ENCRYPTED: u8 = 2;
pub const EV_NO_FREQ: u8 = 3;
pub const EV_PHASE2: u8 = 4;
pub const EV_BLOCKED: u8 = 5;
pub const EV_CALL_START: u8 = 6;
pub const EV_CALL_END: u8 = 7;
pub const EV_CC_FOUND: u8 = 8;
pub const EV_CC_LOST: u8 = 9;
pub const EV_SITE: u8 = 10;
pub const EV_UNKNOWN: u8 = 11;
pub const EV_OUT_OF_RANGE: u8 = 12;

/// Next event for the screen: 1 and `out` filled, or 0 when none.
///
/// # Safety
/// `out` is NULL or points to one `SbxP25tEvent`.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25t_event(out: *mut SbxP25tEvent) -> c_int {
    let Some(e) = st().t.next_event() else {
        return 0;
    };
    let mut v = SbxP25tEvent {
        kind: 0,
        flags: 0,
        tg: 0,
        src: 0,
        freq_hz: 0,
        channel: 0,
        kid: 0,
        wacn: 0,
        sysid: 0,
        rfss: 0,
        site: 0,
        nac: 0,
        pad: 0,
        raw: [0; 12],
    };
    match e {
        Event::Grant {
            tg,
            src,
            channel,
            freq_hz,
            svc,
        } => {
            v.kind = EV_GRANT;
            v.tg = tg;
            v.src = src;
            v.channel = channel.0;
            v.freq_hz = freq_hz;
            v.flags = svc;
        }
        Event::Encrypted { tg, algid, kid } => {
            v.kind = EV_ENCRYPTED;
            v.tg = tg;
            v.flags = algid;
            v.kid = kid;
        }
        Event::NoFrequency { tg, channel } => {
            v.kind = EV_NO_FREQ;
            v.tg = tg;
            v.channel = channel.0;
        }
        Event::Phase2 { tg } => {
            v.kind = EV_PHASE2;
            v.tg = tg;
        }
        Event::Blocked { tg, freq_hz } => {
            v.kind = EV_BLOCKED;
            v.tg = tg;
            v.freq_hz = freq_hz;
        }
        Event::OutOfRange { tg, freq_hz } => {
            v.kind = EV_OUT_OF_RANGE;
            v.tg = tg;
            v.freq_hz = freq_hz;
        }
        Event::CallStart { tg, freq_hz } => {
            v.kind = EV_CALL_START;
            v.tg = tg;
            v.freq_hz = freq_hz;
        }
        Event::CallEnd { tg, clean } => {
            v.kind = EV_CALL_END;
            v.tg = tg;
            v.flags = u8::from(clean);
        }
        Event::ControlFound { freq_hz, nac } => {
            v.kind = EV_CC_FOUND;
            v.freq_hz = freq_hz;
            v.nac = nac;
        }
        Event::ControlLost => v.kind = EV_CC_LOST,
        Event::Site {
            wacn,
            sysid,
            rfss,
            site,
        } => {
            v.kind = EV_SITE;
            v.wacn = wacn;
            v.sysid = sysid;
            v.rfss = rfss;
            v.site = site;
        }
        Event::Unknown { bytes } => {
            v.kind = EV_UNKNOWN;
            v.raw = bytes;
        }
    }
    if !out.is_null() {
        // SAFETY: per the contract.
        unsafe { out.write(v) };
    }
    1
}

/// Fill the status.
///
/// # Safety
/// `out` is NULL or points to one `SbxP25tStatus`.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25t_status(out: *mut SbxP25tStatus) {
    if out.is_null() {
        return;
    }
    let s = st();
    let site = s.t.site();
    let c = s.t.counts();
    let call = s.t.call();
    let v = SbxP25tStatus {
        state: s.t.state(),
        pad: 0,
        nac: site.nac,
        cc_hz: s.t.control_freq(),
        voice_hz: call.map(|x| x.2).unwrap_or(0),
        tg: call.map(|x| x.0).unwrap_or(0),
        sysid: site.sysid,
        src: call.map(|x| x.1).unwrap_or(0),
        wacn: site.wacn,
        rfss: site.rfss,
        site: site.site,
        pad2: 0,
        tsbk_ok: c.tsbk_ok,
        tsbk_bad: c.tsbk_bad,
        nid_bad: c.nid_bad,
        nac_wrong: c.nac_wrong,
        calls: c.calls,
        encrypted: c.encrypted,
    };
    // SAFETY: per the contract.
    unsafe { out.write(v) };
}

/// Identifier table entry `i` (0..15): 1 and the base and spacing (Hz),
/// or 0 when not heard yet.
///
/// # Safety
/// Outputs are NULL or point to one `uint32_t` each.
#[no_mangle]
pub unsafe extern "C" fn sbx_p25t_iden(i: c_int, base_hz: *mut u32, spacing_hz: *mut u32) -> c_int {
    let Ok(i) = u8::try_from(i) else { return 0 };
    let Some(e) = st().t.iden(i) else { return 0 };
    // SAFETY: per the contract.
    unsafe {
        if !base_hz.is_null() {
            base_hz.write(e.base_hz);
        }
        if !spacing_hz.is_null() {
            spacing_hz.write(e.spacing_hz);
        }
    }
    1
}
