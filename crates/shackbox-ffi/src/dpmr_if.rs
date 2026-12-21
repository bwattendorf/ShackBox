//! C interface for dPMR receive (see `include/shackbox_dpmr.h`).
//!
//! Feed the FM discriminator (24 kHz, 5 units a Hz) and read events:
//! headers, payload frames (CCH fields and the four raw 72-bit TCH voice
//! blocks for a vocoder), the IDs of a superframe, END frames and a lost
//! call. Receive only. Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::c_int;
use dpmr::{Event, HeaderKind, Receiver};

pub const SBX_DPMR_HEADER: i32 = 1;
pub const SBX_DPMR_FRAME: i32 = 2;
pub const SBX_DPMR_IDS: i32 = 3;
pub const SBX_DPMR_END: i32 = 4;
pub const SBX_DPMR_LOST: i32 = 5;

/// One event (C: `struct sbx_dpmr_event`). Fields not used by an event's
/// kind are 0 (`cc` -1).
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SbxDpmrEvent {
    pub kind: i32,
    /// Header: 0 message frame (FS1), 1 packet data header (FS4).
    pub header_kind: i32,
    /// Header: a copy passed its CRC (always 1: failed headers are not
    /// reported). Frame: the CCH passed. End: the END passed.
    pub crc_ok: i32,
    pub copies_ok: i32,
    /// Channel code 0..63, -1 unknown or not in this frame.
    pub cc: i32,
    pub mt: i32,
    pub mode: i32,
    pub version: i32,
    pub format: i32,
    pub emergency: i32,
    pub mi_type: i32,
    pub mi_det: i32,
    pub called: u32,
    pub calling: u32,
    /// Frame: 0..3.
    pub frame: i32,
    pub id12: u32,
    pub sld: u32,
    pub end_type: i32,
    pub arq: i32,
    pub tx_wait: i32,
    pub status: i32,
    /// Header: the 72 MI bits, first bit = MSB of raw[0].
    pub raw: [u8; 9],
    /// Frame: four 72-bit TCH blocks as received.
    pub tch: [[u8; 9]; 4],
    pub _pad: [u8; 3],
}

const EMPTY: SbxDpmrEvent = SbxDpmrEvent {
    kind: 0,
    header_kind: 0,
    crc_ok: 0,
    copies_ok: 0,
    cc: -1,
    mt: 0,
    mode: 0,
    version: 0,
    format: 0,
    emergency: 0,
    mi_type: 0,
    mi_det: 0,
    called: 0,
    calling: 0,
    frame: 0,
    id12: 0,
    sld: 0,
    end_type: 0,
    arq: 0,
    tx_wait: 0,
    status: 0,
    raw: [0; 9],
    tch: [[0; 9]; 4],
    _pad: [0; 3],
};

/// Counters (C: `struct sbx_dpmr_counts`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxDpmrCounts {
    pub headers: u32,
    pub frames: u32,
    pub cch_bad: u32,
    pub ends: u32,
    pub lost: u32,
    pub corrected: u32,
    pub uncorrectable: u32,
    pub dropped: u32,
}

struct Global(UnsafeCell<Receiver>);
// One task only.
unsafe impl Sync for Global {}

// Built at compile time (no large value on a task stack).
static G: Global = Global(UnsafeCell::new(Receiver::new()));

fn rx() -> &'static mut Receiver {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

fn cc(v: Option<u8>) -> i32 {
    v.map_or(-1, i32::from)
}

fn convert(e: Event) -> SbxDpmrEvent {
    let mut o = EMPTY;
    match e {
        Event::Header {
            kind,
            header: h,
            crc_ok,
            copies_ok,
            cc: c,
        } => {
            o.kind = SBX_DPMR_HEADER;
            o.header_kind = i32::from(kind == HeaderKind::Packet);
            o.crc_ok = i32::from(crc_ok);
            o.copies_ok = i32::from(copies_ok);
            o.cc = cc(c);
            o.mt = i32::from(h.mt);
            o.mode = i32::from(h.mode);
            o.version = i32::from(h.version);
            o.format = i32::from(h.format);
            o.emergency = i32::from(h.emergency);
            o.mi_type = i32::from(h.mi_type);
            o.mi_det = i32::from(h.mi_det);
            o.called = h.called;
            o.calling = h.calling;
            o.raw = h.raw;
        }
        Event::Frame {
            frame,
            cch,
            cch_ok,
            cc: c,
            tch,
        } => {
            o.kind = SBX_DPMR_FRAME;
            o.frame = i32::from(frame);
            o.crc_ok = i32::from(cch_ok);
            o.cc = cc(c);
            o.id12 = u32::from(cch.id12);
            o.mode = i32::from(cch.mode);
            o.version = i32::from(cch.version);
            o.format = i32::from(cch.format);
            o.emergency = i32::from(cch.emergency);
            o.sld = cch.sld;
            o.tch = tch;
        }
        Event::Ids { called, calling } => {
            o.kind = SBX_DPMR_IDS;
            o.called = called;
            o.calling = calling;
        }
        Event::End { end, crc_ok } => {
            o.kind = SBX_DPMR_END;
            o.crc_ok = i32::from(crc_ok);
            o.end_type = i32::from(end.end_type);
            o.arq = i32::from(end.arq);
            o.tx_wait = i32::from(end.tx_wait);
            o.status = i32::from(end.status);
        }
        Event::Lost => o.kind = SBX_DPMR_LOST,
    }
    o
}

/// Start (or restart) the receiver. Returns 0.
#[no_mangle]
pub extern "C" fn sbx_dpmr_init() -> c_int {
    rx().restart();
    0
}

/// 1: the radio's discriminator is upside down.
#[no_mangle]
pub extern "C" fn sbx_dpmr_set_invert(on: c_int) {
    rx().set_invert(on != 0);
}

/// Discriminator samples (24 kHz, 5 units a Hz).
///
/// # Safety
/// `x` points to `n` samples.
#[no_mangle]
pub unsafe extern "C" fn sbx_dpmr_push(x: *const i16, n: c_int) {
    if x.is_null() || n <= 0 {
        return;
    }
    let x = unsafe { core::slice::from_raw_parts(x, n as usize) };
    rx().push(x);
}

/// Take the oldest event into `out`: 1, or 0 when there is none.
///
/// # Safety
/// `out` points to a `struct sbx_dpmr_event`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dpmr_read(out: *mut SbxDpmrEvent) -> c_int {
    if out.is_null() {
        return 0;
    }
    match rx().pop() {
        Some(e) => {
            unsafe { *out = convert(e) };
            1
        }
        None => 0,
    }
}

/// Counters since `init`.
///
/// # Safety
/// `out` points to a `struct sbx_dpmr_counts`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dpmr_counts(out: *mut SbxDpmrCounts) {
    if out.is_null() {
        return;
    }
    let s = rx().stats;
    unsafe {
        *out = SbxDpmrCounts {
            headers: s.headers,
            frames: s.frames,
            cch_bad: s.cch_bad,
            ends: s.ends,
            lost: s.lost,
            corrected: s.corrected,
            uncorrectable: s.uncorrectable,
            dropped: s.dropped,
        }
    };
}

/// The channel code for a channel centre frequency: 0..63, or -1 when the
/// frequency is not on the raster (`raster_6k25` 1: 6.25 kHz, 0: 12.5 kHz).
#[no_mangle]
pub extern "C" fn sbx_dpmr_cc_for_freq(hz: u32, raster_6k25: c_int) -> c_int {
    dpmr::channel_code_for(u64::from(hz), raster_6k25 != 0).map_or(-1, c_int::from)
}
