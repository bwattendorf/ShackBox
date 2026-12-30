//! The C side of the Rust modes, for ShackBox's ARM program.
//!
//! The first five functions have the exact shapes of `struct dv_mode` in
//! Open705's `src/modes/modes.h`, so `c/aprs_mode.c` fills one with them.
//! No function takes or returns a float or double by value: Open705 uses
//! the soft-float calling convention and this library is built hard-float
//! (see .cargo/config.toml), and with integers and pointers only the two
//! agree. Keep it that way when adding functions.
//!
//! The rest is for the APRS screens: your call and path, sending a beacon
//! or a message, frames heard, and the station table for the map.
//!
//! Open705 runs a mode from one task, so the state is a single global used
//! from that task only. Call nothing here from an interrupt.
#![cfg_attr(target_os = "none", no_std)]

extern crate alloc;

pub mod announce_if;
pub mod aprsfreq_if;
pub mod aprsmsg_if;
pub mod ardop_if;
pub mod awards_if;
pub mod ax25_if;
pub mod axsw_if;
pub mod battery_if;
pub mod bbs_if;
pub mod beacon_if;
pub mod bugreport_if;
pub mod cardcheck_if;
pub mod chirp_if;
pub mod civ_if;
pub mod codeplug_if;
pub mod contest_if;
pub mod crossmode_if;
pub mod cw_if;
pub mod cw_sidetone_if;
pub mod dmrt_if;
pub mod dpmr_if;
pub mod dvdir_if;
pub mod echolink_if;
pub mod eq_if;
pub mod heard_if;
pub mod hsnet_if;
pub mod iax2_if;
pub mod logsync_if;
pub mod morse_if;
pub mod mqtt_if;
pub mod msk144_if;
pub mod ncdxf_if;
pub mod needed_if;
pub mod nxdnt_if;
pub mod p25p2_if;
pub mod p25t_if;
pub mod pota_if;
pub mod preset_if;
pub mod prop_if;
pub mod rotator_if;
pub mod route_if;
pub mod rptdir_if;
pub mod tq8_if;
pub mod track_if;
pub mod xara_heap;
pub mod xara_if;
/// Tests that use the shared station table or the map window take this.
#[cfg(test)]
pub(crate) static SHARED: std::sync::Mutex<()> = std::sync::Mutex::new(());

pub mod acars_if;
pub mod ais_if;
pub mod ale_if;
pub mod audio_if;
pub mod bpsk1200_if;
pub mod cwassist_if;
pub mod detect_if;
pub mod digi_if;
pub mod dsc_if;
pub mod dstar_if;
pub mod dxc_if;
pub mod emergency_if;
pub mod fdnet_if;
pub mod fmhell_if;
pub mod fst4w_if;
pub mod ft4_if;
pub mod ft8_if;
pub mod ft8pick_if;
pub mod ft8q_if;
pub mod fx25_if;
pub mod g3ruh_if;
pub mod hamclock_if;
pub mod hell_if;
pub mod hellt_if;
pub mod ids_if;
pub mod il2p_if;
pub mod js8_if;
pub mod jt65_if;
pub mod jt9_if;
pub mod kmem_if;
mod lent;
mod line_tx;
pub mod log_if;
pub mod logj_if;
pub mod lookup_if;
pub mod macro_if;
pub mod map_if;
pub mod mapfile_if;
pub mod marschat_if;
pub mod mesh_if;
pub mod navtex_if;
pub mod net_if;
pub mod nwrsame_if;
pub mod olivia_if;
pub mod pktmon_if;
pub mod pocsag_if;
pub mod psk_if;
pub mod pskrep_if;
pub mod radar_if;
pub mod rtty_if;
pub mod rxgrp_if;
pub mod rxmode_if;
pub mod sat_if;
pub mod satup_if;
pub mod sb_if;
pub mod selcal_if;
pub mod sideband_if;
pub mod skim_if;
pub mod skimalert_if;
pub mod sntp_if;
pub mod sota_if;
pub mod sstv_if;
pub mod tonesq_if;
pub mod traffic_if;
pub mod tz_if;
pub mod update_if;
pub mod vara_rx_if;
pub mod voicemem_if;
pub mod weather_if;
pub mod webmap_if;
pub mod webmic_if;
pub mod webptt_if;
pub mod wefax_if;
pub mod winlink_if;
pub mod wlgw_if;
pub mod work;
pub mod wspr_if;
pub mod wsprrx_if;
pub mod wwv_if;

use aprs::ax25::{self, Addr, SliceWriter};
use aprs::Aprs;
use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};

/// Transmit frequency samples per mic sample (Open705 `LINK_TX_PER`).
pub const LINK_TX_PER: usize = 3;
const MAX_PATH: usize = 4;

/// Called for each good frame with its TNC2 text, NUL-terminated.
pub type FrameCallback = Option<unsafe extern "C" fn(tnc2: *const c_char, len: c_int)>;

struct State {
    aprs: Aprs,
    ready: bool,
    call: Addr,
    path: [Addr; MAX_PATH],
    n_path: usize,
    on_frame: FrameCallback,
    msg_id: u16,
}

struct Global(UnsafeCell<State>);
// The firmware calls these from one task only (see the module comment).
unsafe impl Sync for Global {}

// Built when compiling, not on first use: built at run time it was a value on
// the caller's stack, larger than the radio's task stacks (Open705's "aprs"
// task overflowed). Zeros where the start value can be, to keep it out of the
// firmware image (a static with any non-zero byte moves to .data); the call
// and path are set on first use.
static G: Global = Global(UnsafeCell::new(initial()));

const fn initial() -> State {
    State {
        aprs: Aprs::new(),
        ready: false,
        call: Addr {
            call: [0; 6],
            ssid: 0,
            flag: false,
        },
        path: [Addr {
            call: [0; 6],
            ssid: 0,
            flag: false,
        }; MAX_PATH],
        n_path: 0,
        on_frame: None,
        msg_id: 0,
    }
}

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry (module comment).
    unsafe {
        let s = &mut *G.0.get();
        if !s.ready {
            s.aprs.init();
            if let Some(a) = Addr::parse("N0CALL") {
                s.call = a;
            }
            if let Some(a) = Addr::parse("WIDE1-1") {
                s.path[0] = a;
            }
            if let Some(a) = Addr::parse("WIDE2-1") {
                s.path[1] = a;
            }
            s.n_path = 2;
            s.ready = true;
        }
        s
    }
}

unsafe fn cstr<'a>(p: *const c_char) -> Option<&'a str> {
    if p.is_null() {
        return None;
    }
    unsafe { CStr::from_ptr(p) }.to_str().ok()
}

// ---- struct dv_mode -------------------------------------------------------

/// Start receiving: reset the modem (the station table is kept).
#[no_mangle]
pub extern "C" fn sbx_aprs_rx_start() {
    let s = st();
    s.aprs.demod.init();
    s.aprs.hdlc.reset();
}

/// The FM discriminator at 24 kHz, 5 units a Hz.
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_rx_samples(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let samples = unsafe { core::slice::from_raw_parts(x, n as usize) };
    let s = st();
    let cb = s.on_frame;
    digi_if::advance(samples.len());
    s.aprs.rx_samples(samples, &mut |frame| {
        ax25_if::on_rx_frame(frame);
        axsw_if::on_rx_frame(frame);
        digi_if::on_rx_frame(frame);
        if let (Some(cb), Some(f)) = (cb, ax25::Frame::decode(frame)) {
            let mut buf = [0u8; 400];
            let mut w = SliceWriter::new(&mut buf[..399]);
            let _ = f.write_tnc2(&mut w);
            let n = w.len;
            buf[n] = 0;
            unsafe { cb(buf.as_ptr() as *const c_char, n as c_int) };
        }
    });
}

/// Start transmitting what is queued (`sbx_aprs_send_*`).
#[no_mangle]
pub extern "C" fn sbx_aprs_tx_start() {
    st().aprs.modulator.clear_done();
}

/// One mic sample in (not used); `LINK_TX_PER` frequency samples out,
/// Q15 of 4000 Hz. Returns 0 once the frame and its tail flags are sent
/// (the transmitter can drop), else 1.
///
/// # Safety
/// `out` points to `LINK_TX_PER` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_tx_sample(_mic: i16, out: *mut i16) -> c_int {
    let s = st();
    let m = &mut s.aprs.modulator;
    let o = unsafe { core::slice::from_raw_parts_mut(out, LINK_TX_PER) };
    if !m.busy() {
        o.fill(0);
        return 0;
    }
    for v in o.iter_mut() {
        *v = m.next_sample();
    }
    m.busy() as c_int
}

/// End of transmission asked for: a frame under way is finished first.
#[no_mangle]
pub extern "C" fn sbx_aprs_tx_stop() {}

// ---- station setup and sending ----------------------------------------------

/// Your callsign, "W1BAW-9". Returns 0, or -1 if it isn't a callsign.
///
/// # Safety
/// `call` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_set_call(call: *const c_char) -> c_int {
    match unsafe { cstr(call) }.and_then(Addr::parse) {
        Some(a) => {
            st().call = a;
            0
        }
        None => -1,
    }
}

/// The digipeater path, "WIDE1-1,WIDE2-1" ("" for none). 0 or -1.
///
/// # Safety
/// `path` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_set_path(path: *const c_char) -> c_int {
    let Some(p) = (unsafe { cstr(path) }) else {
        return -1;
    };
    let mut list = [Addr::default(); MAX_PATH];
    let mut n = 0;
    for part in p.split(',').filter(|t| !t.is_empty()) {
        if n == MAX_PATH {
            return -1;
        }
        match Addr::parse(part.trim()) {
            Some(a) => list[n] = a,
            None => return -1,
        }
        n += 1;
    }
    let s = st();
    s.path = list;
    s.n_path = n;
    0
}

/// Send a ready-made frame (no FCS) through the modem; false if busy.
pub(crate) fn send_raw_frame(frame: &[u8]) -> bool {
    st().aprs.modulator.send(frame)
}

fn queue(s: &mut State, info: &[u8]) -> c_int {
    let dst = Addr::parse("APZ705").unwrap_or_default(); // experimental tocall
    let mut frame = [0u8; 330];
    let Some(n) = ax25::encode_ui(&dst, &s.call, &s.path[..s.n_path], info, &mut frame) else {
        return -1;
    };
    if s.aprs.modulator.send(&frame[..n]) {
        0
    } else {
        -1
    }
}

/// Queue a position beacon. Latitude and longitude in millionths of a
/// degree (north and east positive): integers, so the call is the same
/// under Open705's soft-float convention and Rust's hard-float one.
/// `table` and `code` are the APRS symbol ('/' '>' car, '/' 'R' RV).
/// `comment` may be NULL. Returns 0, or -1 if a frame is still waiting or
/// the input is bad.
///
/// # Safety
/// `comment` is NULL or a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_send_position(
    lat_udeg: i32,
    lon_udeg: i32,
    table: c_char,
    code: c_char,
    comment: *const c_char,
) -> c_int {
    let lat = lat_udeg as f64 / 1e6;
    let lon = lon_udeg as f64 / 1e6;
    if !(-90.0..=90.0).contains(&lat) || !(-180.0..=180.0).contains(&lon) {
        return -1;
    }
    let comment = unsafe { cstr(comment) }.unwrap_or("");
    let mut info = [0u8; 300];
    let mut w = SliceWriter::new(&mut info);
    let (ns, la) = if lat < 0.0 { ('S', -lat) } else { ('N', lat) };
    let (ew, lo) = if lon < 0.0 { ('W', -lon) } else { ('E', lon) };
    // Minutes rounded to hundredths, carried into degrees at 60.
    let mut lat_d = la as u32;
    let mut lat_c = ((la - lat_d as f64) * 6000.0 + 0.5) as u32;
    if lat_c >= 6000 {
        lat_d += 1;
        lat_c -= 6000;
    }
    let mut lon_d = lo as u32;
    let mut lon_c = ((lo - lon_d as f64) * 6000.0 + 0.5) as u32;
    if lon_c >= 6000 {
        lon_d += 1;
        lon_c -= 6000;
    }
    let ok = core::fmt::Write::write_fmt(
        &mut w,
        format_args!(
            "={:02}{:02}.{:02}{}{}{:03}{:02}.{:02}{}{}{}",
            lat_d,
            lat_c / 100,
            lat_c % 100,
            ns,
            table as u8 as char,
            lon_d,
            lon_c / 100,
            lon_c % 100,
            ew,
            code as u8 as char,
            comment
        ),
    );
    if ok.is_err() {
        return -1;
    }
    let n = w.len;
    queue(st(), &info[..n])
}

/// Queue an APRS message to `to` ("W1BAW-7"), with a message number so the
/// other station acknowledges it. Returns the number (1..=999) or -1.
///
/// # Safety
/// `to` and `text` are NUL-terminated strings.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_send_message(to: *const c_char, text: *const c_char) -> c_int {
    let (Some(to), Some(text)) = (unsafe { cstr(to) }, unsafe { cstr(text) }) else {
        return -1;
    };
    if to.is_empty() || to.len() > 9 || text.len() > 67 {
        return -1;
    }
    let s = st();
    s.msg_id = s.msg_id % 999 + 1;
    let id = s.msg_id;
    let mut info = [0u8; 100];
    let mut w = SliceWriter::new(&mut info);
    if core::fmt::Write::write_fmt(&mut w, format_args!(":{:<9}:{}{{{}", to, text, id)).is_err() {
        return -1;
    }
    let n = w.len;
    if queue(s, &info[..n]) == 0 {
        id as c_int
    } else {
        -1
    }
}

/// Queue a ready-made APRS info field (from `sbx_aprs_msg_tick`) as a UI
/// frame from your call over your path. 0, or -1 if busy or too long.
/// Like every send here it only queues: the firmware decides, through its
/// transmit guard, whether the radio keys.
///
/// # Safety
/// `info` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_send_info(info: *const u8, len: c_int) -> c_int {
    if info.is_null() || !(1..=256).contains(&len) {
        return -1;
    }
    // SAFETY: the caller gives `len` readable bytes.
    let b = unsafe { core::slice::from_raw_parts(info, len as usize) };
    queue(st(), b)
}

/// 1 while a frame is queued or going out: key the transmitter.
#[no_mangle]
pub extern "C" fn sbx_aprs_tx_pending() -> c_int {
    let s = st();
    // A connected-mode frame goes out when the modem is free.
    if !s.aprs.modulator.busy() {
        let mut frame = [0u8; aprs::afsk::TX_MAX];
        let n = ax25_if::take_frame(&mut frame)
            .or_else(|| axsw_if::take_frame(&mut frame))
            .or_else(|| digi_if::take_frame(&mut frame));
        if let Some(n) = n {
            s.aprs.modulator.send(&frame[..n]);
        }
    }
    s.aprs.modulator.busy() as c_int
}

/// Peak deviation of the tones, Hz (default 3000, 500..=4000).
#[no_mangle]
pub extern "C" fn sbx_aprs_set_deviation(hz: c_int) {
    st().aprs.modulator.deviation_hz = hz.clamp(500, 4000) as f32;
}

/// TXDELAY in flags (6.67 ms each; default 30 = 200 ms).
#[no_mangle]
pub extern "C" fn sbx_aprs_set_txdelay(flags: c_int) {
    st().aprs.modulator.preamble_flags = flags.clamp(1, 300) as u16;
}

// ---- what was heard ---------------------------------------------------------

/// Called for each good frame with its TNC2 text. NULL to stop.
#[no_mangle]
pub extern "C" fn sbx_aprs_on_frame(cb: FrameCallback) {
    st().on_frame = cb;
}

/// A station on the map.
#[repr(C)]
pub struct SbxAprsStation {
    /// "W1BAW-9" or an object's name, NUL-terminated.
    pub name: [c_char; 10],
    pub lat: f64,
    pub lon: f64,
    pub symbol_table: c_char,
    pub symbol_code: c_char,
    /// -1 unknown.
    pub course: i16,
    /// -1 unknown.
    pub speed_knots: f32,
    /// NaN unknown.
    pub altitude_ft: f32,
    /// `sbx_aprs_seconds()` when last heard.
    pub heard: u32,
    pub packets: u32,
    pub is_object: u8,
}

/// Stations in the table.
#[no_mangle]
pub extern "C" fn sbx_aprs_station_count() -> c_int {
    st().aprs.stations.len() as c_int
}

/// Copy station `i` (0..count) into `out`. 0, or -1 if there is none.
///
/// # Safety
/// `out` points to an `SbxAprsStation`.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_station_get(i: c_int, out: *mut SbxAprsStation) -> c_int {
    if out.is_null() || i < 0 {
        return -1;
    }
    let Some(sn) = st().aprs.stations.nth(i as usize) else {
        return -1;
    };
    let mut name = [0 as c_char; 10];
    for (d, &c) in name.iter_mut().zip(sn.name()) {
        *d = c as c_char;
    }
    let o = SbxAprsStation {
        name,
        lat: sn.pos.lat,
        lon: sn.pos.lon,
        symbol_table: sn.pos.symbol_table as c_char,
        symbol_code: sn.pos.symbol_code as c_char,
        course: sn.pos.course.map_or(-1, |c| c as i16),
        speed_knots: sn.pos.speed_knots.unwrap_or(-1.0),
        altitude_ft: sn.pos.altitude_ft.unwrap_or(f32::NAN),
        heard: sn.heard,
        packets: sn.packets,
        is_object: sn.is_object as u8,
    };
    unsafe { out.write(o) };
    0
}

/// The comment of the i-th heard station (as for `sbx_aprs_station_get`):
/// printable ASCII, not NUL-terminated, cut to `cap`. Returns the length
/// written, or -1 for a bad index or buffer.
///
/// # Safety
/// `out` has room for `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_station_comment(i: c_int, out: *mut c_char, cap: u32) -> c_int {
    if out.is_null() || i < 0 {
        return -1;
    }
    let Some(sn) = st().aprs.stations.nth(i as usize) else {
        return -1;
    };
    let c = sn.comment();
    let n = c.len().min(cap as usize);
    let dst = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, n) };
    dst.copy_from_slice(&c[..n]);
    n as c_int
}

/// Put a station into the table by a position it gave outside APRS (D-STAR's
/// D-PRS): degrees x 10^6, the APRS symbol's table and code, heard `age_s`
/// seconds ago. 0; -1 if the place is not one, or newer news is there.
///
/// # Safety
/// `name` points to a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_station_place(
    name: *const c_char,
    lat_udeg: i32,
    lon_udeg: i32,
    table: c_char,
    code: c_char,
    age_s: u32,
) -> c_int {
    if name.is_null() || lat_udeg.abs() > 90_000_000 || lon_udeg.abs() > 180_000_000 {
        return -1;
    }
    let name = unsafe { core::ffi::CStr::from_ptr(name) }.to_bytes();
    let a = &mut st().aprs;
    let heard = a.seconds().saturating_sub(age_s);
    let pos = aprs::parse::Position {
        lat: lat_udeg as f64 / 1e6,
        lon: lon_udeg as f64 / 1e6,
        symbol_table: table as u8,
        symbol_code: code as u8,
        course: None,
        speed_knots: None,
        altitude_ft: None,
    };
    if a.stations.place(name, pos, heard) {
        0
    } else {
        -1
    }
}

/// Forget every station.
#[no_mangle]
pub extern "C" fn sbx_aprs_stations_clear() {
    st().aprs.stations.clear();
}

/// Seconds of receive since start: the clock `heard` uses.
#[no_mangle]
pub extern "C" fn sbx_aprs_seconds() -> u32 {
    st().aprs.seconds()
}

/// Frames received with a good FCS.
#[no_mangle]
pub extern "C" fn sbx_aprs_frames_ok() -> u32 {
    st().aprs.frames_ok()
}

#[cfg(all(not(test), target_os = "none"))]
#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    loop {}
}

#[cfg(test)]
mod abi_guard {
    /// The C interface must not pass floats by value (see the module
    /// comment): fail the build's tests if a signature does.
    #[test]
    fn no_float_arguments_or_returns() {
        let srcs = [
            include_str!("lib.rs"),
            include_str!("cw_if.rs"),
            include_str!("cw_sidetone_if.rs"),
            include_str!("morse_if.rs"),
            include_str!("skim_if.rs"),
            include_str!("skimalert_if.rs"),
            include_str!("ax25_if.rs"),
            include_str!("axsw_if.rs"),
            include_str!("sb_if.rs"),
            include_str!("digi_if.rs"),
            include_str!("log_if.rs"),
            include_str!("awards_if.rs"),
            include_str!("pota_if.rs"),
            include_str!("logsync_if.rs"),
            include_str!("contest_if.rs"),
            include_str!("emergency_if.rs"),
            include_str!("traffic_if.rs"),
            include_str!("map_if.rs"),
            include_str!("rxmode_if.rs"),
            include_str!("wsprrx_if.rs"),
            include_str!("marschat_if.rs"),
            include_str!("vara_rx_if.rs"),
            include_str!("ft4_if.rs"),
            include_str!("ft8_if.rs"),
            include_str!("ft8q_if.rs"),
            include_str!("rtty_if.rs"),
            include_str!("psk_if.rs"),
            include_str!("ais_if.rs"),
            include_str!("g3ruh_if.rs"),
            include_str!("bpsk1200_if.rs"),
            include_str!("fdnet_if.rs"),
            include_str!("kmem_if.rs"),
            include_str!("cwassist_if.rs"),
            include_str!("macro_if.rs"),
            include_str!("pocsag_if.rs"),
            include_str!("tonesq_if.rs"),
            include_str!("rxgrp_if.rs"),
            include_str!("tz_if.rs"),
            include_str!("webptt_if.rs"),
            include_str!("pskrep_if.rs"),
            include_str!("sota_if.rs"),
            include_str!("update_if.rs"),
            include_str!("webmic_if.rs"),
            include_str!("olivia_if.rs"),
            include_str!("navtex_if.rs"),
            include_str!("nwrsame_if.rs"),
            include_str!("dsc_if.rs"),
            include_str!("acars_if.rs"),
            include_str!("selcal_if.rs"),
            include_str!("ale_if.rs"),
            include_str!("fx25_if.rs"),
            include_str!("il2p_if.rs"),
            include_str!("line_tx.rs"),
            include_str!("lent.rs"),
            include_str!("jt65_if.rs"),
            include_str!("jt9_if.rs"),
            include_str!("js8_if.rs"),
            include_str!("hell_if.rs"),
            include_str!("hellt_if.rs"),
            include_str!("fmhell_if.rs"),
            include_str!("detect_if.rs"),
            include_str!("webmap_if.rs"),
            include_str!("mapfile_if.rs"),
            include_str!("radar_if.rs"),
            include_str!("sat_if.rs"),
            include_str!("satup_if.rs"),
            include_str!("sideband_if.rs"),
            include_str!("dstar_if.rs"),
            include_str!("voicemem_if.rs"),
            include_str!("audio_if.rs"),
            include_str!("sstv_if.rs"),
            include_str!("wefax_if.rs"),
            include_str!("bbs_if.rs"),
            include_str!("bugreport_if.rs"),
            include_str!("wspr_if.rs"),
            include_str!("ardop_if.rs"),
            include_str!("aprsfreq_if.rs"),
            include_str!("beacon_if.rs"),
            include_str!("aprsmsg_if.rs"),
            include_str!("ft8pick_if.rs"),
            include_str!("rptdir_if.rs"),
            include_str!("preset_if.rs"),
            include_str!("route_if.rs"),
            include_str!("chirp_if.rs"),
            include_str!("eq_if.rs"),
            include_str!("battery_if.rs"),
            include_str!("track_if.rs"),
            include_str!("rotator_if.rs"),
            include_str!("civ_if.rs"),
            include_str!("dpmr_if.rs"),
            include_str!("crossmode_if.rs"),
            include_str!("sntp_if.rs"),
            include_str!("winlink_if.rs"),
            include_str!("hamclock_if.rs"),
            include_str!("weather_if.rs"),
            include_str!("wlgw_if.rs"),
            include_str!("lookup_if.rs"),
            include_str!("xara_if.rs"),
            include_str!("xara_heap.rs"),
            include_str!("dmrt_if.rs"),
            include_str!("nxdnt_if.rs"),
            include_str!("p25t_if.rs"),
            include_str!("p25p2_if.rs"),
            include_str!("net_if.rs"),
            include_str!("heard_if.rs"),
            include_str!("msk144_if.rs"),
            include_str!("iax2_if.rs"),
            include_str!("echolink_if.rs"),
            include_str!("cardcheck_if.rs"),
            include_str!("codeplug_if.rs"),
            include_str!("wwv_if.rs"),
            include_str!("announce_if.rs"),
        ];
        let mut sig = String::new();
        let mut in_sig = false;
        for line in srcs.iter().flat_map(|s| s.lines()) {
            if line.contains("extern \"C\" fn") {
                in_sig = true;
                sig.clear();
            }
            if in_sig {
                sig.push_str(line);
                if line.contains('{') {
                    in_sig = false;
                    assert!(
                        !sig.contains("f32") && !sig.contains("f64"),
                        "float in C signature: {sig}"
                    );
                }
            }
        }
        let hs = [
            include_str!("../include/shackbox_aprs.h"),
            include_str!("../include/shackbox_codeplug.h"),
            include_str!("../include/shackbox_aprsmsg.h"),
            include_str!("../include/shackbox_cw.h"),
            include_str!("../include/shackbox_morse.h"),
            include_str!("../include/shackbox_skim.h"),
            include_str!("../include/shackbox_ax25.h"),
            include_str!("../include/shackbox_axsw.h"),
            include_str!("../include/shackbox_smartbeacon.h"),
            include_str!("../include/shackbox_digi.h"),
            include_str!("../include/shackbox_log.h"),
            include_str!("../include/shackbox_contest.h"),
            include_str!("../include/shackbox_emergency.h"),
            include_str!("../include/shackbox_traffic.h"),
            include_str!("../include/shackbox_map.h"),
            include_str!("../include/shackbox_rxmode.h"),
            include_str!("../include/shackbox_wsprrx.h"),
            include_str!("../include/shackbox_marschat.h"),
            include_str!("../include/shackbox_vara_rx.h"),
            include_str!("../include/shackbox_ft4.h"),
            include_str!("../include/shackbox_ft8.h"),
            include_str!("../include/shackbox_ft8q.h"),
            include_str!("../include/shackbox_rtty.h"),
            include_str!("../include/shackbox_psk.h"),
            include_str!("../include/shackbox_ais.h"),
            include_str!("../include/shackbox_g3ruh.h"),
            include_str!("../include/shackbox_bpsk1200.h"),
            include_str!("../include/shackbox_fdnet.h"),
            include_str!("../include/shackbox_kmem.h"),
            include_str!("../include/shackbox_cwassist.h"),
            include_str!("../include/shackbox_macro.h"),
            include_str!("../include/shackbox_pocsag.h"),
            include_str!("../include/shackbox_tonesq.h"),
            include_str!("../include/shackbox_rxgrp.h"),
            include_str!("../include/shackbox_tz.h"),
            include_str!("../include/shackbox_netfinder.h"),
            include_str!("../include/shackbox_webptt.h"),
            include_str!("../include/shackbox_update.h"),
            include_str!("../include/shackbox_webmic.h"),
            include_str!("../include/shackbox_olivia.h"),
            include_str!("../include/shackbox_navtex.h"),
            include_str!("../include/shackbox_nwrsame.h"),
            include_str!("../include/shackbox_dsc.h"),
            include_str!("../include/shackbox_acars.h"),
            include_str!("../include/shackbox_ale.h"),
            include_str!("../include/shackbox_fx25.h"),
            include_str!("../include/shackbox_il2p.h"),
            include_str!("../include/shackbox_jt65.h"),
            include_str!("../include/shackbox_jt9.h"),
            include_str!("../include/shackbox_js8.h"),
            include_str!("../include/shackbox_hell.h"),
            include_str!("../include/shackbox_hellt.h"),
            include_str!("../include/shackbox_fmhell.h"),
            include_str!("../include/shackbox_detect.h"),
            include_str!("../include/shackbox_webmap.h"),
            include_str!("../include/shackbox_mapfile.h"),
            include_str!("../include/shackbox_radar.h"),
            include_str!("../include/shackbox_sat.h"),
            include_str!("../include/shackbox_satup.h"),
            include_str!("../include/shackbox_audio.h"),
            include_str!("../include/shackbox_sstv.h"),
            include_str!("../include/shackbox_wefax.h"),
            include_str!("../include/shackbox_bbs.h"),
            include_str!("../include/shackbox_wspr.h"),
            include_str!("../include/shackbox_ardop.h"),
            include_str!("../include/shackbox_aprsfreq.h"),
            include_str!("../include/shackbox_beacon.h"),
            include_str!("../include/shackbox_ft8pick.h"),
            include_str!("../include/shackbox_rptdir.h"),
            include_str!("../include/shackbox_presets.h"),
            include_str!("../include/shackbox_route.h"),
            include_str!("../include/shackbox_chirp.h"),
            include_str!("../include/shackbox_eq.h"),
            include_str!("../include/shackbox_battery.h"),
            include_str!("../include/shackbox_track.h"),
            include_str!("../include/shackbox_civ.h"),
            include_str!("../include/shackbox_dpmr.h"),
            include_str!("../include/shackbox_awards.h"),
            include_str!("../include/shackbox_pota.h"),
            include_str!("../include/shackbox_logsync.h"),
            include_str!("../include/shackbox_winlink.h"),
            include_str!("../include/shackbox_hamclock.h"),
            include_str!("../include/shackbox_weather.h"),
            include_str!("../include/shackbox_wlgw.h"),
            include_str!("../include/shackbox_p25t.h"),
            include_str!("../include/shackbox_p25p2.h"),
            include_str!("../include/shackbox_lookup.h"),
            include_str!("../include/shackbox_sota.h"),
            include_str!("../include/shackbox_sntp.h"),
            include_str!("../include/shackbox_heard.h"),
            include_str!("../include/shackbox_msk144.h"),
            include_str!("../include/shackbox_iax2.h"),
            include_str!("../include/shackbox_echolink.h"),
            include_str!("../include/shackbox_cardcheck.h"),
            include_str!("../include/shackbox_announce.h"),
        ];
        for line in hs
            .iter()
            .flat_map(|h| h.lines())
            .filter(|l| l.contains("sbx_") && l.contains('('))
        {
            assert!(
                !line.contains("float") && !line.contains("double"),
                "float in C prototype: {line}"
            );
        }
    }
}
