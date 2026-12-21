//! C interface for frequencies in APRS packets ("QSY from beacons"; see
//! `include/shackbox_aprsfreq.h` and `aprs::freq`). It only reads a packet:
//! whether the radio tunes is the screen's choice, and nothing here can
//! key or change anything about transmitting.

use aprs::ax25::{Addr, Frame, MAX_DIGIS};
use aprs::freq::{self, Qsy, Source, Tone};
use aprs::parse::parse;
use core::ffi::{c_char, c_int, CStr};

pub const SBX_AFREQ_COMMENT: c_int = 1;
pub const SBX_AFREQ_OBJECT: c_int = 2;
pub const SBX_AFREQ_STATUS: c_int = 3;
pub const SBX_AFREQ_QSY: c_int = 4;

/// C: `struct sbx_aprs_freq`.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxAprsFreq {
    /// SBX_AFREQ_*.
    pub source: i32,
    /// QSY message: 1 now ("!"), 2 ask ("?"), 3 on TUNE ("." or none).
    pub qsy_mode: i32,
    pub khz: u32,
    /// Alternate receive frequency, 0 = none.
    pub rx_khz: u32,
    /// 0 none, 1 CTCSS, 2 DCS, 3 1750 Hz burst, 4 off.
    pub tone_kind: i32,
    /// CTCSS in tenths of a Hz, or the DCS code.
    pub tone: i32,
    pub narrow: i32,
    /// 1 when an offset was sent (0 kHz = forced simplex); 0 = use the
    /// region's standard offset.
    pub offset_known: i32,
    pub offset_khz: i32,
    /// Range, 0 = none.
    pub range: i32,
    pub range_km: i32,
    pub dstar: i32,
    /// Object name, or the QSY message's addressee; NUL-terminated.
    pub name: [u8; 10],
    /// D-STAR access repeater (8 characters), NUL-terminated, or empty.
    pub dstar_rpt: [u8; 9],
    pub _pad: u8,
}

fn copy_name(dst: &mut [u8], s: &[u8]) {
    let n = s.len().min(dst.len().saturating_sub(1));
    if let (Some(d), Some(src)) = (dst.get_mut(..n), s.get(..n)) {
        d.copy_from_slice(src);
    }
}

/// Look for a frequency in one APRS packet: `dst` is the AX.25
/// destination call (needed for Mic-E; may be NULL otherwise), `info` the
/// information field (what follows the ':' of a TNC2 line). Returns the
/// SBX_AFREQ_* source and fills `out`, or 0 when there is none.
///
/// # Safety
/// `dst` is NULL or a NUL-terminated string; `info` points to `n` bytes;
/// `out` points to a `struct sbx_aprs_freq`.
#[no_mangle]
pub unsafe extern "C" fn sbx_aprs_freq(
    dst: *const c_char,
    info: *const u8,
    n: c_int,
    out: *mut SbxAprsFreq,
) -> c_int {
    if info.is_null() || n <= 0 || out.is_null() {
        return 0;
    }
    let info = unsafe { core::slice::from_raw_parts(info, n as usize) };
    let dst_addr = if dst.is_null() {
        Addr::default()
    } else {
        unsafe { CStr::from_ptr(dst) }
            .to_str()
            .ok()
            .and_then(Addr::parse)
            .unwrap_or_default()
    };
    let f = Frame {
        dst: dst_addr,
        src: Addr::default(),
        digis: [Addr::default(); MAX_DIGIS],
        n_digis: 0,
        control: 0x03,
        pid: Some(0xF0),
        info,
    };
    let Some(p) = parse(&f) else { return 0 };
    let Some((fi, src)) = freq::from_packet(&p) else {
        return 0;
    };
    let mut o = SbxAprsFreq {
        khz: fi.khz,
        rx_khz: fi.rx_khz.unwrap_or(0),
        ..Default::default()
    };
    (o.tone_kind, o.tone) = match fi.tone {
        Tone::None => (0, 0),
        Tone::Ctcss(d) => (1, i32::from(d)),
        Tone::Dcs(c) => (2, i32::from(c)),
        Tone::Burst1750 => (3, 0),
        Tone::Off => (4, 0),
    };
    o.narrow = i32::from(fi.narrow);
    if let Some(k) = fi.offset_khz {
        o.offset_known = 1;
        o.offset_khz = k;
    }
    if let Some(r) = fi.range {
        o.range = i32::from(r.value);
        o.range_km = i32::from(r.km);
    }
    o.dstar = i32::from(fi.dstar);
    if let Some(r) = fi.dstar_rpt {
        copy_name(&mut o.dstar_rpt, &r);
    }
    o.source = match src {
        Source::Comment => SBX_AFREQ_COMMENT,
        Source::Object { name } => {
            copy_name(&mut o.name, name);
            SBX_AFREQ_OBJECT
        }
        Source::Status => SBX_AFREQ_STATUS,
        Source::QsyMessage { addressee, mode } => {
            copy_name(&mut o.name, addressee);
            o.qsy_mode = match mode {
                Qsy::Now => 1,
                Qsy::Ask => 2,
                Qsy::Manual => 3,
            };
            SBX_AFREQ_QSY
        }
    };
    unsafe { *out = o };
    o.source
}
