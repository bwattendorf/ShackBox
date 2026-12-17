//! C interface for the GPS track logger's input side (see
//! `include/shackbox_nmea.h`): NMEA bytes in, checked fixes out, and the
//! rule for when a track file is full. The fixes use the units of
//! `shackbox_track.h` (branch cloud/gps-track). One task; integers and
//! pointers only.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use nmea::{Assembler, Filter, FilterCfg, Fix, Place, SplitRule, Splitter};

/// One fix for C. `course_cdeg` -1, `hdop_x100` 0xFFFF and `sats` 0xFF
/// mean unknown; `flags` bit 0 valid, bit 1 has altitude; `verdict` from
/// the filter (0 accept, 1 no fix, 2 poor, 3 old, 4 jump).
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct SbxNmeaFix {
    pub t: u32,
    pub lat_e7: i32,
    pub lon_e7: i32,
    pub alt_dm: i32,
    pub speed_cms: u32,
    pub ms: u16,
    pub course_cdeg: i16,
    pub hdop_x100: u16,
    pub sats: u8,
    pub flags: u8,
    pub verdict: u8,
    pub pad: [u8; 3],
}

struct St {
    asm: Assembler,
    filter: Filter,
    split: Splitter,
}

struct Global(UnsafeCell<St>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(St {
    asm: Assembler::new(),
    filter: Filter::new(FilterCfg::DEFAULT),
    split: Splitter::new(SplitRule::DEFAULT, *b"GPX"),
}));

fn st() -> &'static mut St {
    // SAFETY: one task, no re-entry.
    unsafe { &mut *G.0.get() }
}

fn to_c(f: &Fix, verdict: u8) -> SbxNmeaFix {
    SbxNmeaFix {
        t: f.t,
        lat_e7: f.lat_e7,
        lon_e7: f.lon_e7,
        alt_dm: f.alt_dm.unwrap_or(0),
        speed_cms: f.speed_cms,
        ms: f.ms,
        course_cdeg: f
            .course_cdeg
            .and_then(|c| i16::try_from(c).ok())
            .unwrap_or(-1),
        hdop_x100: f.hdop_x100.unwrap_or(u16::MAX),
        sats: f.sats.unwrap_or(u8::MAX),
        flags: u8::from(f.valid) | (u8::from(f.alt_dm.is_some()) << 1),
        verdict,
        pad: [0; 3],
    }
}

/// Start again with these limits (each < 0 takes the default: HDOP 5.00,
/// 4 satellites, 10000 cm/s).
#[no_mangle]
pub extern "C" fn sbx_nmea_init(max_hdop_x100: c_int, min_sats: c_int, max_speed_cms: c_int) {
    let d = FilterCfg::DEFAULT;
    let cfg = FilterCfg {
        max_hdop_x100: u16::try_from(max_hdop_x100).unwrap_or(d.max_hdop_x100),
        min_sats: u8::try_from(min_sats).unwrap_or(d.min_sats),
        max_speed_cms: u32::try_from(max_speed_cms).unwrap_or(d.max_speed_cms),
        reanchor_after: d.reanchor_after,
    };
    let s = st();
    s.asm = Assembler::new();
    s.filter = Filter::new(cfg);
}

/// Feed `n` bytes; up to `cap` fixes (each with the filter's verdict) go
/// to `out`. Stops early when `out` is full; `*used` (may be NULL) gets the
/// bytes taken. Returns the fixes written, -1 for a bad argument.
///
/// # Safety
/// `bytes` holds `n` bytes, `out` room for `cap` fixes.
#[no_mangle]
pub unsafe extern "C" fn sbx_nmea_push(
    bytes: *const u8,
    n: c_int,
    used: *mut c_int,
    out: *mut SbxNmeaFix,
    cap: c_int,
) -> c_int {
    let (Ok(n), Ok(cap)) = (usize::try_from(n), usize::try_from(cap)) else {
        return -1;
    };
    if bytes.is_null() || out.is_null() {
        return -1;
    }
    // SAFETY: per the contract above.
    let (inp, out) = unsafe {
        (
            core::slice::from_raw_parts(bytes, n),
            core::slice::from_raw_parts_mut(out, cap),
        )
    };
    let s = st();
    let mut k = 0usize;
    let mut taken = 0usize;
    for &b in inp {
        if k >= cap {
            break;
        }
        taken += 1;
        if let Some(f) = s.asm.push(b) {
            let v = s.filter.check(&f) as u8;
            if let Some(o) = out.get_mut(k) {
                *o = to_c(&f, v);
            }
            k += 1;
        }
    }
    if !used.is_null() {
        // SAFETY: the caller's int.
        unsafe { *used = c_int::try_from(taken).unwrap_or(c_int::MAX) };
    }
    c_int::try_from(k).unwrap_or(-1)
}

/// A fix still waiting for its GGA (end of input). 1 if one was written.
///
/// # Safety
/// `out` is NULL or room for one fix.
#[no_mangle]
pub unsafe extern "C" fn sbx_nmea_flush(out: *mut SbxNmeaFix) -> c_int {
    if out.is_null() {
        return 0;
    }
    let s = st();
    match s.asm.flush() {
        Some(f) => {
            let v = s.filter.check(&f) as u8;
            // SAFETY: the caller's struct.
            unsafe { *out = to_c(&f, v) };
            1
        }
        None => 0,
    }
}

/// Counters: lines, bad checksum, bad field, other sentences, too long,
/// fixes.
///
/// # Safety
/// `c` is NULL or room for 6 values.
#[no_mangle]
pub unsafe extern "C" fn sbx_nmea_counts(c: *mut u32) {
    if c.is_null() {
        return;
    }
    let k = st().asm.counts();
    let v = [
        k.lines,
        k.bad_checksum,
        k.bad_field,
        k.other,
        k.too_long,
        k.fixes,
    ];
    // SAFETY: the caller's array of 6.
    let c = unsafe { core::slice::from_raw_parts_mut(c, 6) };
    c.copy_from_slice(&v);
}

/// File rule: files up to `max_bytes` with `reserve` kept for the end
/// tags, a new file each UTC day if `per_day`; names end .CSV if `csv`,
/// else .GPX. Forgets any open file.
#[no_mangle]
pub extern "C" fn sbx_gpslog_split_init(max_bytes: u32, reserve: u32, per_day: c_int, csv: c_int) {
    let ext = if csv != 0 { *b"CSV" } else { *b"GPX" };
    st().split = Splitter::new(
        SplitRule {
            max_bytes,
            reserve,
            per_day: per_day != 0,
        },
        ext,
    );
}

/// A piece of `len` bytes at time `t` is next. 0: append it to the open
/// file. 1: close the open file (write the end tags), start the file named
/// in `name` (13 bytes: 8.3 and NUL), write its header and report the
/// header's size with sbx_gpslog_split_wrote, then the piece. -1: bad
/// argument.
///
/// # Safety
/// `name` is room for 13 bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_gpslog_split_place(t: u32, len: u32, name: *mut c_char) -> c_int {
    if name.is_null() {
        return -1;
    }
    match st().split.place(t, len) {
        Place::Append => 0,
        Place::NewFile { name: nm } => {
            // SAFETY: the caller's 13 bytes.
            let out = unsafe { core::slice::from_raw_parts_mut(name.cast::<u8>(), 13) };
            if let Some(a) = out.get_mut(..12) {
                a.copy_from_slice(&nm);
            }
            if let Some(e) = out.get_mut(12) {
                *e = 0;
            }
            1
        }
    }
}

/// Bytes written that were not a placed piece (a file's header).
#[no_mangle]
pub extern "C" fn sbx_gpslog_split_wrote(n: u32) {
    st().split.wrote(n);
}

/// The caller closed the file; the next piece starts the next name.
#[no_mangle]
pub extern "C" fn sbx_gpslog_split_close() {
    st().split.close();
}

/// After a restart: the file of `t`'s day with index `index` (0..35) is
/// open with `bytes` in it.
#[no_mangle]
pub extern "C" fn sbx_gpslog_split_resume(t: u32, index: c_int, bytes: u32) {
    st().split
        .resume(t, u8::try_from(index.clamp(0, 35)).unwrap_or(0), bytes);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn layout_is_fixed() {
        assert_eq!(core::mem::size_of::<SbxNmeaFix>(), 32);
        assert_eq!(core::mem::offset_of!(SbxNmeaFix, ms), 20);
        assert_eq!(core::mem::offset_of!(SbxNmeaFix, verdict), 28);
    }
}
