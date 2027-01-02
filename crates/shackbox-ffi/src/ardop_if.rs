//! C interface for ARDOP ARQ (see `include/shackbox_ardop.h`).
//!
//! One session: 12 kHz receive audio in, decoded frames to the ARQ state
//! machine, data and events out; frames to send come out as 12 kHz audio
//! samples. Nothing here keys a transmitter: the firmware keys and unkeys
//! around the audio and reports when it is done. Integers and pointers
//! only; one task.

use ardop::arq::{Arq, Config, Event, State};
use ardop::frames::{Bandwidth, BandwidthSetting};
use ardop::rx::Demodulator;
use ardop::station::StationId;
use ardop::tx::Modulator;
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use core::mem::MaybeUninit;

/// Calls before giving up, about 40 s of them: a gateway that scans
/// several channels is not on ours for the first ones (ardopcf's own
/// default of 5 is over in 19 s).
const CONREQ_REPEATS: u8 = 10;

struct Session {
    /// Set up by `sbx_ardop_init` (when `arq_set`); left uninitialised
    /// before so the static is all zero.
    arq: MaybeUninit<Arq>,
    arq_set: bool,
    demod: Demodulator,
    /// A frame's audio is going out (or waiting for `tx_done`).
    transmitting: bool,
    /// Milliseconds clock widened from the caller's 32 bits.
    clock: u64,
    last_ms: u32,
    clock_set: bool,
    frames: u32,
    last_quality: u8,
    last_snr: i8,
    last_offset_dhz: i16,
    last_type: u8,
    /// The last data frame heard in this session, 0 none.
    last_data: u8,
    /// 0: the default.
    leader_ms: u16,
}

struct Global(UnsafeCell<Session>);
/// Kept apart: the modulator starts with non-zero fields, and the session
/// (about 50 kB) should start all zero so it is not in the image.
struct GlobalTx(UnsafeCell<Modulator>);
// One task only.
unsafe impl Sync for Global {}
unsafe impl Sync for GlobalTx {}

static TX: GlobalTx = GlobalTx(UnsafeCell::new(Modulator::new()));

fn modem() -> &'static mut Modulator {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *TX.0.get() }
}

static S: Global = Global(UnsafeCell::new(Session {
    arq: MaybeUninit::uninit(),
    arq_set: false,
    demod: Demodulator::new(),
    transmitting: false,
    clock: 0,
    last_ms: 0,
    clock_set: false,
    frames: 0,
    last_quality: 0,
    last_snr: 0,
    last_offset_dhz: 0,
    last_type: 0,
    last_data: 0,
    leader_ms: 0,
}));

fn s() -> &'static mut Session {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *S.0.get() }
}

impl Session {
    fn arq_mut(&mut self) -> Option<&mut Arq> {
        if self.arq_set {
            // SAFETY: written by sbx_ardop_init when arq_set was set.
            Some(unsafe { self.arq.assume_init_mut() })
        } else {
            None
        }
    }

    fn now(&mut self, ms: u32) -> u64 {
        if !self.clock_set {
            self.clock_set = true;
            self.last_ms = ms;
            self.clock = ms as u64;
        }
        self.clock += ms.wrapping_sub(self.last_ms) as u64;
        self.last_ms = ms;
        self.clock
    }
}

/// # Safety
/// `p` is null or a NUL-terminated string.
unsafe fn station(p: *const c_char) -> Option<StationId> {
    if p.is_null() {
        return None;
    }
    // SAFETY: the caller's promise.
    let c = unsafe { CStr::from_ptr(p) };
    StationId::parse(c.to_bytes()).ok()
}

/// Set up (or reset) the station: own call ("CALL" or "CALL-SSID"),
/// bandwidth 200/500/1000/2000, `forced` nonzero to accept only that
/// bandwidth. Listens for calls. Returns 0, or -1.
///
/// # Safety
/// `mycall` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_ardop_init(
    mycall: *const c_char,
    bandwidth_hz: c_int,
    forced: c_int,
) -> c_int {
    // SAFETY: the caller's promise.
    let Some(call) = (unsafe { station(mycall) }) else {
        return -1;
    };
    let Some(bw) = u16::try_from(bandwidth_hz)
        .ok()
        .and_then(Bandwidth::from_hz)
    else {
        return -1;
    };
    let g = s();
    let mut cfg = Config::new(
        call,
        BandwidthSetting {
            bandwidth: bw,
            forced: forced != 0,
        },
    );
    cfg.conreq_repeats = CONREQ_REPEATS;
    g.arq.write(Arq::new(cfg));
    g.arq_set = true;
    g.demod.reset();
    g.demod.reset_memory();
    g.demod.set_sessions(&[]);
    modem().abort();
    g.transmitting = false;
    g.frames = 0;
    g.last_data = 0;
    0
}

fn arq() -> Option<&'static mut Arq> {
    s().arq_mut()
}

fn update(f: impl FnOnce(&mut Config)) {
    if let Some(a) = arq() {
        let mut c = *a.config();
        f(&mut c);
        a.set_config(c);
    }
}

/// Answer calls (nonzero) or not.
#[no_mangle]
pub extern "C" fn sbx_ardop_listen(on: c_int) {
    update(|c| c.listen = on != 0);
}

/// Seconds without hearing the other station before giving up (10..600).
#[no_mangle]
pub extern "C" fn sbx_ardop_timeout(seconds: c_int) {
    let t = seconds.clamp(10, 600) as u32 * 1000;
    update(|c| c.timeout_ms = t);
}

/// Leader length to send, ms (120..2000; default 240).
#[no_mangle]
pub extern "C" fn sbx_ardop_leader(ms: c_int) {
    s().leader_ms = ms.clamp(120, 2000) as u16;
}

/// Call `target`. Returns 0, or -1 (bad call sign, not set up, or not
/// disconnected).
///
/// # Safety
/// `target` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_ardop_connect(target: *const c_char, now_ms: u32) -> c_int {
    // SAFETY: the caller's promise.
    let Some(t) = (unsafe { station(target) }) else {
        return -1;
    };
    let g = s();
    let now = g.now(now_ms);
    match g.arq_mut() {
        Some(a) => {
            if a.connect(&t, now) {
                0
            } else {
                -1
            }
        }
        None => -1,
    }
}

/// Polite disconnect (DISC until END).
#[no_mangle]
pub extern "C" fn sbx_ardop_disconnect(now_ms: u32) {
    let g = s();
    let now = g.now(now_ms);
    if let Some(a) = g.arq_mut() {
        a.disconnect(now);
    }
}

/// Drop the session at once and stop any frame being sent.
#[no_mangle]
pub extern "C" fn sbx_ardop_abort() {
    let g = s();
    if let Some(a) = g.arq_mut() {
        a.abort();
    }
    modem().abort();
    g.transmitting = false;
}

/// Queue data to send; returns bytes taken (queue holds 4096).
///
/// # Safety
/// `data` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ardop_send(data: *const u8, n: c_int) -> c_int {
    if data.is_null() || n <= 0 {
        return 0;
    }
    // SAFETY: the caller's promise.
    let d = unsafe { core::slice::from_raw_parts(data, n as usize) };
    arq().map_or(0, |a| a.send(d) as c_int)
}

/// Received data; returns bytes copied.
///
/// # Safety
/// `out` has room for `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ardop_read(out: *mut u8, max: c_int) -> c_int {
    if out.is_null() || max <= 0 {
        return 0;
    }
    // SAFETY: the caller's promise.
    let o = unsafe { core::slice::from_raw_parts_mut(out, max as usize) };
    arq().map_or(0, |a| a.read(o) as c_int)
}

/// Bytes queued to send, not yet acknowledged.
#[no_mangle]
pub extern "C" fn sbx_ardop_tx_pending() -> c_int {
    arq().map_or(0, |a| a.tx_pending() as c_int)
}

/// SBX_ARDOP_ST_* (see the header).
#[no_mangle]
pub extern "C" fn sbx_ardop_state() -> c_int {
    let Some(a) = arq() else { return -1 };
    match a.state() {
        State::Disc => 0,
        State::ConReq => 1,
        State::IssConAck => 2,
        State::IrsConAck => 3,
        State::Iss => 4,
        State::Idle => 5,
        State::Irs => 6,
        State::IrsToIss => 7,
        State::Disconnecting => 8,
    }
}

/// Next SBX_ARDOP_EV_* or 0. A refusal returns SBX_ARDOP_EV_REJECTED.
#[no_mangle]
pub extern "C" fn sbx_ardop_event() -> c_int {
    let Some(a) = arq() else { return 0 };
    match a.next_event() {
        None => 0,
        Some(Event::Connected { .. }) => 1,
        Some(Event::ConnectFailed) => 2,
        Some(Event::Rejected(_)) => 3,
        Some(Event::Disconnected) => 4,
        Some(Event::TimedOut) => 5,
        Some(Event::NowIss) => 6,
        Some(Event::NowIrs) => 7,
    }
}

/// The other station's call ("CALL-SSID") into `out` with a NUL; returns
/// its length, or 0 if none.
///
/// # Safety
/// `out` has room for `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ardop_remote(out: *mut c_char, max: c_int) -> c_int {
    if out.is_null() || max <= 0 {
        return 0;
    }
    let Some(r) = arq().and_then(|a| a.remote()) else {
        return 0;
    };
    let mut t = [0u8; 10];
    let n = r.write(&mut t).min(max as usize - 1);
    // SAFETY: the caller's promise.
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, n + 1) };
    o[..n].copy_from_slice(&t[..n]);
    o[n] = 0;
    n as c_int
}

/// Session bandwidth, Hz.
#[no_mangle]
pub extern "C" fn sbx_ardop_bandwidth() -> c_int {
    arq().map_or(0, |a| a.bandwidth().hz() as c_int)
}

/// Bits a second on the air of the data frames in use, every carrier
/// together and before error correction: ours while we send, the last one
/// heard while we receive. 0 when there is none yet.
#[no_mangle]
pub extern "C" fn sbx_ardop_speed() -> c_int {
    let heard = s().last_data;
    let Some(a) = arq() else { return 0 };
    let t = match a.state() {
        State::Iss | State::Idle => a.mode(),
        State::Irs | State::IrsToIss => heard,
        _ => 0,
    };
    if !ardop::frames::is_data(t) {
        return 0;
    }
    ardop::frames::info(t).map_or(0, |i| {
        i.carriers as c_int * i.baud as c_int * i.modulation.bits() as c_int
    })
}

/// Data frame type being sent (ARDOP code; 0 before connecting).
#[no_mangle]
pub extern "C" fn sbx_ardop_mode() -> c_int {
    arq().map_or(0, |a| a.mode() as c_int)
}

/// Receive audio, 12 kHz. Ignored while transmitting.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_ardop_rx_push(x: *const i16, n: c_int, now_ms: u32) {
    if x.is_null() || n <= 0 {
        return;
    }
    let g = s();
    let now = g.now(now_ms);
    if g.transmitting {
        return;
    }
    // SAFETY: the caller's promise.
    let audio = unsafe { core::slice::from_raw_parts(x, n as usize) };
    let Session {
        arq,
        arq_set,
        demod,
        frames,
        last_quality,
        last_snr,
        last_offset_dhz,
        last_type,
        last_data,
        ..
    } = g;
    if !*arq_set {
        return;
    }
    // SAFETY: written by sbx_ardop_init when arq_set was set.
    let a = unsafe { arq.assume_init_mut() };
    demod.push(audio, &mut |f| {
        *frames += 1;
        *last_quality = f.quality;
        *last_snr = f.snr_db;
        *last_offset_dhz = f.offset_dhz;
        *last_type = f.frame_type;
        if ardop::frames::is_data(f.frame_type) {
            *last_data = f.frame_type;
        }
        a.on_frame(f, now);
    });
    let ids = a.sessions();
    demod.set_sessions(&ids);
}

/// Frames heard (headers decoded) since init.
#[no_mangle]
pub extern "C" fn sbx_ardop_rx_frames() -> c_int {
    s().frames as c_int
}

/// Last frame heard: type, quality 0..100, S/N dB (3 kHz), tuning offset
/// in tenths of a hertz. Any pointer may be null.
///
/// # Safety
/// Non-null pointers point to an int each.
#[no_mangle]
pub unsafe extern "C" fn sbx_ardop_rx_last(
    frame_type: *mut c_int,
    quality: *mut c_int,
    snr_db: *mut c_int,
    offset_dhz: *mut c_int,
) {
    let g = s();
    for (p, v) in [
        (frame_type, g.last_type as c_int),
        (quality, g.last_quality as c_int),
        (snr_db, g.last_snr as c_int),
        (offset_dhz, g.last_offset_dhz as c_int),
    ] {
        if !p.is_null() {
            // SAFETY: the caller's promise.
            unsafe { *p = v };
        }
    }
}

/// Is there a frame to send? Returns 1 and starts its audio (pull it with
/// sbx_ardop_tx_audio after keying), or 0. Call often (every 10..50 ms).
#[no_mangle]
pub extern "C" fn sbx_ardop_tx_poll(now_ms: u32) -> c_int {
    let g = s();
    let now = g.now(now_ms);
    if g.transmitting {
        return 0;
    }
    let busy = g.demod.busy();
    let leader = if g.leader_ms == 0 {
        ardop::tx::DEFAULT_LEADER_MS
    } else {
        g.leader_ms
    };
    let Some(a) = g.arq_mut() else { return 0 };
    let Some(f) = a.poll(now, busy) else { return 0 };
    if modem().start(f.as_slice(), leader).is_err() {
        return 0;
    }
    g.transmitting = true;
    g.demod.reset();
    1
}

/// 12 kHz samples of the frame being sent; returns how many were written,
/// fewer than `n` (0 at the end) when the frame is complete.
///
/// # Safety
/// `out` has room for `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_ardop_tx_audio(out: *mut i16, n: c_int) -> c_int {
    if out.is_null() || n <= 0 {
        return 0;
    }
    // SAFETY: the caller's promise.
    let o = unsafe { core::slice::from_raw_parts_mut(out, n as usize) };
    let g = s();
    if !g.transmitting {
        return 0;
    }
    modem().fill(o) as c_int
}

/// The frame's audio has left the transmitter (unkeyed): listening
/// resumes and repeat timing starts.
#[no_mangle]
pub extern "C" fn sbx_ardop_tx_done(now_ms: u32) {
    let g = s();
    let now = g.now(now_ms);
    if !g.transmitting {
        return;
    }
    g.transmitting = false;
    modem().abort();
    if let Some(a) = g.arq_mut() {
        a.sent(now);
    }
}

/// Samples in the frame being sent (for keying ahead), 0 if none.
#[no_mangle]
pub extern "C" fn sbx_ardop_tx_samples() -> c_int {
    let g = s();
    if g.transmitting {
        modem().frame_samples() as c_int
    } else {
        0
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    fn audio_of_frame(now: u32) -> Vec<i16> {
        assert_eq!(sbx_ardop_tx_poll(now), 1);
        let mut out = vec![];
        let mut buf = [0i16; 500];
        loop {
            let n = unsafe { sbx_ardop_tx_audio(buf.as_mut_ptr(), 500) } as usize;
            out.extend_from_slice(&buf[..n]);
            if n < 500 {
                break;
            }
        }
        assert_eq!(sbx_ardop_tx_samples() as usize, out.len());
        sbx_ardop_tx_done(now + (out.len() / 12) as u32);
        out
    }

    #[test]
    fn call_answer_through_the_c_interface() {
        let _g = LOCK.lock().unwrap();
        assert_eq!(unsafe { sbx_ardop_init(c"W1BAW".as_ptr(), 300, 0) }, -1);
        assert_eq!(unsafe { sbx_ardop_init(c"W1BAW".as_ptr(), 500, 0) }, 0);
        assert_eq!(sbx_ardop_state(), 0);
        assert_eq!(unsafe { sbx_ardop_connect(c"bad call!".as_ptr(), 0) }, -1);
        assert_eq!(unsafe { sbx_ardop_connect(c"N0CALL".as_ptr(), 0) }, 0);
        assert_eq!(sbx_ardop_state(), 1);
        let conreq = audio_of_frame(0);
        // Now be the called station and hear that ConReq.
        assert_eq!(unsafe { sbx_ardop_init(c"N0CALL".as_ptr(), 2000, 0) }, 0);
        let mut a = vec![0i16; 3000];
        a.extend_from_slice(&conreq);
        a.extend(vec![0i16; 3000]);
        for (i, c) in a.chunks(240).enumerate() {
            unsafe { sbx_ardop_rx_push(c.as_ptr(), c.len() as c_int, 10_000 + i as u32 * 20) };
        }
        assert_eq!(sbx_ardop_rx_frames(), 1);
        let (mut t, mut q) = (0, 0);
        unsafe { sbx_ardop_rx_last(&mut t, &mut q, core::ptr::null_mut(), core::ptr::null_mut()) };
        assert_eq!(t, 0x32);
        assert!(q > 80);
        assert_eq!(sbx_ardop_state(), 3);
        assert_eq!(sbx_ardop_bandwidth(), 500);
        let mut name = [0 as c_char; 12];
        assert_eq!(unsafe { sbx_ardop_remote(name.as_mut_ptr(), 12) }, 5);
        let ack = audio_of_frame(20_000);
        assert!(ack.len() > 12_000 / 4);
        assert_eq!(sbx_ardop_tx_poll(21_000), 0);
        sbx_ardop_abort();
        assert_eq!(sbx_ardop_state(), 0);
        // a call nobody answers: long enough for a scanning gateway
        let (mut t, mut calls) = (100_000u32, 0);
        unsafe {
            assert_eq!(sbx_ardop_init(c"W1BAW".as_ptr(), 500, 0), 0);
            assert_eq!(sbx_ardop_connect(c"N0CALL-10".as_ptr(), t), 0);
        }
        let t0 = t;
        while sbx_ardop_state() != 0 && t - t0 < 120_000 {
            if sbx_ardop_tx_poll(t) == 1 {
                calls += 1;
                t += sbx_ardop_tx_samples() as u32 / 12;
                sbx_ardop_tx_done(t);
            }
            t += 10;
        }
        assert_eq!(calls, 10);
        assert!((30_000..60_000).contains(&(t - t0)), "{} ms", t - t0);
        assert_eq!(sbx_ardop_event(), 2);
    }
}
