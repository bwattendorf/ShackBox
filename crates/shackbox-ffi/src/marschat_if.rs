//! C interface for MarsChat receive, and beacon frames for transmit (see
//! `include/shackbox_marschat.h`).
//!
//! MarsChat frames come out of the WSPR receiver
//! (`sbx_wsprrx_mc_frame`, `wsprrx_if`); each is given here with its
//! slot, and the messages put together are read back for the screen.
//! Integers and pointers only; one task (the caller keeps the screen's
//! reads and the decoder's writes apart).

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use marschat::frame::{classify, from_bytes, Class};
use marschat::monitor::{Monitor, What, STATIONS, TEXT};
use marschat::tx::Beacon;

struct Global(UnsafeCell<Monitor>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(Monitor::new()));

fn st() -> &'static mut Monitor {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

pub const SBX_MARSCHAT_TEXT: u8 = 0;
pub const SBX_MARSCHAT_ENCRYPTED: u8 = 1;
pub const SBX_MARSCHAT_CONTROL: u8 = 2;

pub const SBX_MARSCHAT_DONE: u8 = 1;
pub const SBX_MARSCHAT_CYRILLIC: u8 = 2;
pub const SBX_MARSCHAT_CUT: u8 = 4;

pub const SBX_MARSCHAT_ACTIVE: u8 = 1;
pub const SBX_MARSCHAT_CHAT: u8 = 2;
pub const SBX_MARSCHAT_REPORT: u8 = 4;
pub const SBX_MARSCHAT_ACKED: u8 = 8;

/// A message put together from one station's frames.
#[repr(C)]
pub struct Msg {
    /// Counts up from 1.
    pub id: u32,
    /// Its first and newest frames' slots, UTC seconds of the day.
    pub first_s: u32,
    pub last_s: u32,
    /// Audio Hz * 10 of the newest frame's lowest tone.
    pub freq_dhz: i32,
    pub snr_db: i16,
    /// The station's label (`Station::label`).
    pub station: u8,
    /// `SBX_MARSCHAT_TEXT`, `_ENCRYPTED`, `_CONTROL`.
    pub what: u8,
    pub frames: u8,
    /// Frames lost inside it (each shown as five underscores).
    pub lost: u8,
    /// `SBX_MARSCHAT_DONE`, `_CYRILLIC`, `_CUT`.
    pub flags: u8,
    pub _pad: u8,
    /// UTF-8 (Cyrillic only when turned on), NUL-terminated.
    pub text: [c_char; 100],
}

/// A station (a signal at one frequency in one half of the slots).
#[repr(C)]
pub struct Station {
    pub label: u8,
    /// 1 even slots, 2 odd, 3 both.
    pub halves: u8,
    /// `SBX_MARSCHAT_ACTIVE`, `_CHAT`, `_REPORT`, `_ACKED`.
    pub flags: u8,
    /// The other side's frame it last acknowledged (with `_ACKED`).
    pub acked: u8,
    pub freq_dhz: i32,
    pub first_s: u32,
    pub last_s: u32,
    pub frames: u32,
    pub snr_db: i16,
    pub dt_ds: i16,
    /// Its last report of the other side (with `_REPORT`): SNR dB, time
    /// offset in quarter seconds, drift as sent less 32.
    pub rep_snr_db: i8,
    pub rep_dt_qs: u8,
    pub rep_drift: i8,
    pub _pad: u8,
}

/// Forget all stations and messages.
#[no_mangle]
pub extern "C" fn sbx_marschat_reset() {
    st().clear();
}

/// Show Cyrillic letters where a frame asks for them (1, the default) or
/// keep the Latin letters sent (0, for a screen without Cyrillic glyphs).
/// From the next frame on.
#[no_mangle]
pub extern "C" fn sbx_marschat_show_cyrillic(on: c_int) {
    st().show_cyrillic = on != 0;
}

/// # Safety
/// `bits` points to 7 readable bytes.
unsafe fn read7(bits: *const u8) -> Option<u64> {
    if bits.is_null() {
        return None;
    }
    let mut b = [0u8; 7];
    b.copy_from_slice(unsafe { core::slice::from_raw_parts(bits, 7) });
    Some(from_bytes(&b))
}

/// What 50 decoded bits (7 bytes, the first bit the top of the first
/// byte) are: 1 a MarsChat frame, 2 MarsChat of a later version (to be
/// dropped), 0 not MarsChat (try WSPR).
///
/// # Safety
/// `bits` points to 7 readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_marschat_classify(bits: *const u8) -> c_int {
    match unsafe { read7(bits) }.map(classify) {
        Some(Class::MarsChat(_)) => 1,
        Some(Class::Later) => 2,
        _ => 0,
    }
}

/// A frame heard in the slot starting at `slot_s` (UTC seconds of the
/// day): its 7 bytes, audio Hz * 10, SNR, dt in tenths. Returns the
/// station's label (1..255), or 0 if the bits are not a version 1
/// MarsChat frame (nothing kept).
///
/// # Safety
/// `bits` points to 7 readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_marschat_heard(
    bits: *const u8,
    freq_dhz: i32,
    snr_db: i16,
    dt_ds: i16,
    slot_s: u32,
) -> c_int {
    let Some(v) = (unsafe { read7(bits) }) else {
        return 0;
    };
    match classify(v) {
        Class::MarsChat(f) => st().heard(&f, v, freq_dhz, snr_db, dt_ds, slot_s) as c_int,
        _ => 0,
    }
}

/// Call after each slot's frames (`slot_s` its start): stations unheard
/// for 20 minutes are no longer active.
#[no_mangle]
pub extern "C" fn sbx_marschat_slot_end(slot_s: u32) {
    st().slot_end(slot_s);
}

/// Goes up whenever anything shown changes.
#[no_mangle]
pub extern "C" fn sbx_marschat_changes() -> u32 {
    st().changes()
}

/// Messages kept (at most 16).
#[no_mangle]
pub extern "C" fn sbx_marschat_count() -> c_int {
    st().len() as c_int
}

/// Message `i`, the newest first. 0, or -1 if there is none.
///
/// # Safety
/// `out` is valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_marschat_msg(i: c_int, out: *mut Msg) -> c_int {
    let Some(o) = (unsafe { out.as_mut() }) else {
        return -1;
    };
    let Some(m) = usize::try_from(i).ok().and_then(|i| st().message(i)) else {
        return -1;
    };
    o.id = m.id;
    o.first_s = m.first_s;
    o.last_s = m.last_s;
    o.freq_dhz = m.freq_dhz;
    o.snr_db = m.snr_db;
    o.station = m.station;
    o.what = match m.what {
        What::Text => SBX_MARSCHAT_TEXT,
        What::Encrypted => SBX_MARSCHAT_ENCRYPTED,
        What::Control => SBX_MARSCHAT_CONTROL,
    };
    o.frames = m.frames;
    o.lost = m.lost;
    o.flags = if m.done { SBX_MARSCHAT_DONE } else { 0 }
        | if m.cyrillic { SBX_MARSCHAT_CYRILLIC } else { 0 }
        | if m.text.cut { SBX_MARSCHAT_CUT } else { 0 };
    o._pad = 0;
    o.text = [0; 100];
    for (d, &s) in o.text.iter_mut().zip(m.text.as_bytes().iter().take(TEXT)) {
        *d = s as c_char;
    }
    0
}

/// Station place `i` (0..8; places are reused, the longest unheard
/// first). 0, or -1 if the place is empty.
///
/// # Safety
/// `out` is valid for one write.
#[no_mangle]
pub unsafe extern "C" fn sbx_marschat_station(i: c_int, out: *mut Station) -> c_int {
    let Some(o) = (unsafe { out.as_mut() }) else {
        return -1;
    };
    if !(0..STATIONS as c_int).contains(&i) {
        return -1;
    }
    let Some(s) = st().stations().nth(i as usize) else {
        return -1;
    };
    o.label = s.label;
    o.halves = s.halves;
    o.flags = if s.active { SBX_MARSCHAT_ACTIVE } else { 0 }
        | if s.chat { SBX_MARSCHAT_CHAT } else { 0 }
        | if s.report.is_some() {
            SBX_MARSCHAT_REPORT
        } else {
            0
        }
        | if s.acked.is_some() {
            SBX_MARSCHAT_ACKED
        } else {
            0
        };
    o.acked = s.acked.unwrap_or(0);
    o.freq_dhz = s.freq_dhz;
    o.first_s = s.first_s;
    o.last_s = s.last_s;
    o.frames = s.frames;
    o.snr_db = s.snr_db;
    o.dt_ds = s.dt_ds;
    let r = s.report.unwrap_or(marschat::frame::Report {
        snr_db: 0,
        dt_quarter_s: 0,
        drift: 0,
    });
    o.rep_snr_db = r.snr_db;
    o.rep_dt_qs = r.dt_quarter_s;
    o.rep_drift = r.drift;
    o._pad = 0;
    0
}

// ---- beacon transmit ----------------------------------------------------------

struct BeaconCell(UnsafeCell<Option<Beacon>>);
// One task only.
unsafe impl Sync for BeaconCell {}

static BEACON: BeaconCell = BeaconCell(UnsafeCell::new(None));

fn beacon() -> &'static mut Option<Beacon> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *BEACON.0.get() }
}

/// Make `text` (A-Z, a-z, 0-9 and space; up to 40 characters) a beacon
/// whose first frame has sequence number `seq` (0..7). The number of
/// frames (one a two-minute WSPR slot), or -1 if it cannot be sent (no
/// beacon is then held). Nothing is sent here: each frame's symbols come
/// from `sbx_marschat_beacon_next`, for the WSPR transmitter
/// (`sbx_wspr_set_symbols`); the firmware's transmit check decides whether
/// they go out, and the station must key its callsign in CW after them.
///
/// # Safety
/// `text` is a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_marschat_beacon_start(text: *const c_char, seq: c_int) -> c_int {
    *beacon() = None;
    if text.is_null() || !(0..=7).contains(&seq) {
        return -1;
    }
    // SAFETY: the caller promises a NUL-terminated string.
    let t = unsafe { core::ffi::CStr::from_ptr(text) }.to_bytes();
    match Beacon::new(t, seq as u8) {
        Ok(b) => {
            let n = b.frames() as c_int;
            *beacon() = Some(b);
            n
        }
        Err(_) => -1,
    }
}

/// The next frame's 162 WSPR channel symbols (0..3) into `out`: 1, or 0
/// when all are out or no beacon is held (`out` untouched).
///
/// # Safety
/// `out` points to 162 writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_marschat_beacon_next(out: *mut u8) -> c_int {
    if out.is_null() {
        return 0;
    }
    let Some(bits) = beacon().as_mut().and_then(Beacon::next_bits) else {
        return 0;
    };
    let sym = marschat::tx::symbols(bits);
    // SAFETY: the caller promises 162 bytes.
    unsafe { core::ptr::copy_nonoverlapping(sym.as_ptr(), out, sym.len()) };
    1
}

/// The sequence number the station's next beacon should start from, or
/// -1 if no beacon is held.
#[no_mangle]
pub extern "C" fn sbx_marschat_beacon_next_seq() -> c_int {
    beacon().as_ref().map_or(-1, |b| c_int::from(b.next_seq()))
}

#[cfg(test)]
pub(crate) static TEST_LOCK: std::sync::Mutex<()> = std::sync::Mutex::new(());

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_beacon_through_the_c_functions_is_heard_back() {
        let _g = TEST_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        let mut sym = [9u8; 162];
        assert_eq!(unsafe { sbx_marschat_beacon_start(c"HI!".as_ptr(), 0) }, -1);
        assert_eq!(unsafe { sbx_marschat_beacon_next(sym.as_mut_ptr()) }, 0);
        assert_eq!(sym, [9u8; 162], "untouched");
        assert_eq!(sbx_marschat_beacon_next_seq(), -1);
        assert_eq!(
            unsafe { sbx_marschat_beacon_start(c"N0CALL".as_ptr(), 8) },
            -1
        );
        assert_eq!(
            unsafe { sbx_marschat_beacon_start(c"cq de n0call test".as_ptr(), 6) },
            4
        );
        assert_eq!(sbx_marschat_beacon_next_seq(), 2);
        // The same symbols as the library's frames, and the frames read
        // back as the text.
        let mut lib = Beacon::new(b"cq de n0call test", 6).unwrap();
        let mut m = Monitor::new();
        let mut slot = 50;
        while unsafe { sbx_marschat_beacon_next(sym.as_mut_ptr()) } == 1 {
            let bits = lib.next_bits().unwrap();
            assert_eq!(sym, marschat::tx::symbols(bits));
            let Class::MarsChat(f) = classify(bits) else {
                panic!("{bits:#x}")
            };
            m.heard(&f, bits, 15_000, -20, 0, slot * 120);
            slot += 2;
        }
        assert!(lib.next_bits().is_none());
        assert_eq!(m.message(0).unwrap().text.as_str(), "CQ DE N0CALL TEST");
        assert_eq!(
            unsafe { sbx_marschat_beacon_next(core::ptr::null_mut()) },
            0
        );
    }

    /// "HI THERE" as two beacon frames, written here from the format.
    fn frames() -> [[u8; 7]; 2] {
        let crc = |b: &[u8]| {
            let mut r = 0xFFu8;
            for &d in b {
                r ^= d;
                for _ in 0..8 {
                    r = if r & 0x80 != 0 {
                        (r << 1) ^ 0x2F
                    } else {
                        r << 1
                    };
                }
            }
            !r
        };
        let one = |seq: u64, more: u64, codes: [u64; 5]| {
            let mut v = (1u64 << 2) << 3 | seq; // marker, beacon, seq
            v = (v << 3) << 3 | more << 1; // ack 0; flags: encrypted, more, Cyrillic
            for c in codes {
                v = v << 6 | c;
            }
            let b = v << 6;
            let head: Vec<u8> = (0..6).map(|i| (b >> (40 - 8 * i)) as u8).collect();
            let all = ((v << 8) | crc(&head) as u64) << 6;
            let mut o = [0u8; 7];
            for (i, x) in o.iter_mut().enumerate() {
                *x = (all >> (48 - 8 * i)) as u8;
            }
            o
        };
        [one(0, 1, [8, 9, 37, 20, 8]), one(1, 0, [5, 18, 5, 0, 0])]
    }

    #[test]
    fn frames_in_messages_out() {
        let _g = TEST_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        sbx_marschat_reset();
        let [a, b] = frames();
        assert_eq!(unsafe { sbx_marschat_classify(a.as_ptr()) }, 1);
        let c0 = sbx_marschat_changes();
        let s = unsafe { sbx_marschat_heard(a.as_ptr(), 15_012, -25, 3, 3600) };
        assert!(s > 0);
        assert_ne!(sbx_marschat_changes(), c0);
        assert_eq!(
            unsafe { sbx_marschat_heard(b.as_ptr(), 15_015, -23, 2, 3720) },
            s
        );
        sbx_marschat_slot_end(3720);
        assert_eq!(sbx_marschat_count(), 1);
        let mut m = core::mem::MaybeUninit::<Msg>::uninit();
        assert_eq!(unsafe { sbx_marschat_msg(0, m.as_mut_ptr()) }, 0);
        let m = unsafe { m.assume_init() };
        let text: Vec<u8> = m
            .text
            .iter()
            .take_while(|&&c| c != 0)
            .map(|&c| c as u8)
            .collect();
        assert_eq!(text, b"HI THERE");
        assert_eq!(
            (m.first_s, m.last_s, m.snr_db, m.station as c_int),
            (3600, 3720, -23, s)
        );
        assert_eq!(
            (m.what, m.frames, m.lost, m.flags),
            (SBX_MARSCHAT_TEXT, 2, 0, SBX_MARSCHAT_DONE)
        );
        let mut x = core::mem::MaybeUninit::<Station>::uninit();
        assert_eq!(unsafe { sbx_marschat_station(0, x.as_mut_ptr()) }, 0);
        let x = unsafe { x.assume_init() };
        assert_eq!(
            (x.label as c_int, x.halves, x.frames, x.freq_dhz),
            (s, 3, 2, 15_015)
        );
        assert_eq!(x.flags, SBX_MARSCHAT_ACTIVE);
        assert_eq!(unsafe { sbx_marschat_station(1, x_ptr()) }, -1);
        assert_eq!(unsafe { sbx_marschat_msg(1, m_ptr()) }, -1);
        assert_eq!(unsafe { sbx_marschat_msg(-1, m_ptr()) }, -1);
        // A corrupted frame is not taken.
        let mut bad = a;
        bad[3] ^= 0x10;
        assert_eq!(unsafe { sbx_marschat_classify(bad.as_ptr()) }, 0);
        assert_eq!(
            unsafe { sbx_marschat_heard(bad.as_ptr(), 15_000, -20, 0, 4080) },
            0
        );
        assert_eq!(
            unsafe { sbx_marschat_heard(core::ptr::null(), 15_000, -20, 0, 4080) },
            0
        );
        assert_eq!(sbx_marschat_count(), 1);
        sbx_marschat_reset();
        assert_eq!(sbx_marschat_count(), 0);
    }

    fn m_ptr() -> *mut Msg {
        core::ptr::NonNull::dangling().as_ptr()
    }

    fn x_ptr() -> *mut Station {
        core::ptr::NonNull::dangling().as_ptr()
    }
}
