//! C interface for AIS receive (see `include/shackbox_ais.h`).
//!
//! FM discriminator samples are pushed in; decoded messages wait in a
//! queue and are read as a flat struct of integers and text, optionally
//! with the NMEA `!AIVDM` sentences for a chart program. Receive only.
//! Integers and pointers only; one task.

use ais::msg::{to_nmea, Message};
use ais::rx::Receiver;
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};

/// One message (C: `struct sbx_ais_msg`). Text is NUL-terminated ASCII.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxAisMsg {
    pub msg_type: i32,
    pub repeat: i32,
    pub mmsi: u32,
    pub status: i32,
    pub rot: i32,
    pub has_pos: i32,
    pub lon: i32,
    pub lat: i32,
    pub sog: i32,
    pub cog: i32,
    pub heading: i32,
    pub second: i32,
    pub accuracy: i32,
    pub part: i32,
    pub imo: u32,
    pub ship_type: i32,
    pub to_bow: i32,
    pub to_stern: i32,
    pub to_port: i32,
    pub to_starboard: i32,
    pub draught: i32,
    pub eta_month: i32,
    pub eta_day: i32,
    pub eta_hour: i32,
    pub eta_minute: i32,
    pub callsign: [u8; 8],
    pub name: [u8; 21],
    pub destination: [u8; 21],
}

/// Counts (C: `struct sbx_ais_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxAisCounts {
    pub frames: u32,
    pub short_frames: u32,
    pub dropped: u32,
}

struct Global(UnsafeCell<Option<Receiver>>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(None));

fn st() -> &'static mut Option<Receiver> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

fn copy_text<const N: usize>(dst: &mut [u8], s: &ais::msg::Text<N>) {
    let room = dst.len().saturating_sub(1);
    for (d, c) in dst.iter_mut().zip(s.as_str().bytes()).take(room) {
        *d = c;
    }
}

fn flat(m: &Message) -> SbxAisMsg {
    let mut o = SbxAisMsg {
        msg_type: m.msg_type as i32,
        repeat: m.repeat as i32,
        mmsi: m.mmsi,
        status: m.status as i32,
        rot: m.rot as i32,
        has_pos: m.has_pos as i32,
        lon: m.lon,
        lat: m.lat,
        sog: m.sog as i32,
        cog: m.cog as i32,
        heading: m.heading as i32,
        second: m.second as i32,
        accuracy: m.accuracy as i32,
        part: m.part as i32,
        imo: m.imo,
        ship_type: m.ship_type as i32,
        to_bow: m.to_bow as i32,
        to_stern: m.to_stern as i32,
        to_port: m.to_port as i32,
        to_starboard: m.to_starboard as i32,
        draught: m.draught as i32,
        eta_month: m.eta_month as i32,
        eta_day: m.eta_day as i32,
        eta_hour: m.eta_hour as i32,
        eta_minute: m.eta_minute as i32,
        ..SbxAisMsg::default()
    };
    copy_text(&mut o.callsign, &m.callsign);
    copy_text(&mut o.name, &m.name);
    copy_text(&mut o.destination, &m.destination);
    o
}

/// Start (or restart) the receiver for discriminator samples at
/// `rate_hz` (24000 to 192000). 0, or -1 (refused).
#[no_mangle]
pub extern "C" fn sbx_ais_init(rate_hz: c_int) -> c_int {
    let Ok(r) = u32::try_from(rate_hz) else {
        return -1;
    };
    match Receiver::new(r) {
        Some(rx) => {
            *st() = Some(rx);
            0
        }
        None => -1,
    }
}

/// Clear the state, the counts and the queue.
#[no_mangle]
pub extern "C" fn sbx_ais_reset() {
    if let Some(r) = st().as_mut() {
        r.reset();
    }
}

/// Discriminator samples in (signed 16-bit, any scale, either polarity).
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_ais_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let Some(r) = st().as_mut() else { return };
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    r.push(x);
}

/// Messages waiting.
#[no_mangle]
pub extern "C" fn sbx_ais_waiting() -> c_int {
    st().as_ref().map_or(0, |r| r.waiting() as c_int)
}

/// Take the oldest message: 1 if one was read into `out`, 0 if none
/// waits. If `nmea` is not NULL it gets the `!AIVDM` sentence(s) (each
/// ending CR LF, NUL-terminated; `channel` 'A' or 'B', `seq` 0..9 for a
/// message that needs several), or an empty string if they do not fit
/// in `nmea_cap`.
///
/// # Safety
/// `out` points to one `struct sbx_ais_msg`; `nmea` is NULL or points to
/// `nmea_cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_ais_read(
    out: *mut SbxAisMsg,
    nmea: *mut c_char,
    nmea_cap: c_int,
    channel: c_int,
    seq: c_int,
) -> c_int {
    if out.is_null() {
        return 0;
    }
    let Some(r) = st().as_mut() else { return 0 };
    let Some(m) = r.read() else { return 0 };
    unsafe { *out = flat(&m.msg) };
    if !nmea.is_null() && nmea_cap > 0 {
        let o = unsafe { core::slice::from_raw_parts_mut(nmea as *mut u8, nmea_cap as usize) };
        let ch = if channel == b'B' as c_int { b'B' } else { b'A' };
        let sq = seq.clamp(0, 9) as u8;
        let n = o
            .split_last_mut()
            .and_then(|(_, body)| to_nmea(m.bytes(), ch, sq, body))
            .unwrap_or(0);
        if let Some(end) = o.get_mut(n) {
            *end = 0;
        }
    }
    1
}

/// Counts (all zero before `init`).
///
/// # Safety
/// `out` points to one `struct sbx_ais_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_ais_counts(out: *mut SbxAisCounts) {
    if out.is_null() {
        return;
    }
    let v = st().as_ref().map_or(SbxAisCounts::default(), |r| {
        let c = r.counts();
        SbxAisCounts {
            frames: c.frames,
            short_frames: c.short,
            dropped: c.dropped,
        }
    });
    unsafe { *out = v };
}
